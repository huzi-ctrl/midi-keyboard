"""
Custom ESP32-S3 MIDI Controller & Chiptune Synthesizer
CircuitPython Firmware for Waveshare ESP32-S3-Zero
"""

import time
import board
import busio
import digitalio
import analogio
import rotaryio
import touchio
import pwmio
import neopixel
import usb_midi
import adafruit_midi
from adafruit_midi.note_on import NoteOn
from adafruit_midi.note_off import NoteOff
from adafruit_midi.control_change import ControlChange

# ==============================================================================
# PIN DEFINITIONS
# ==============================================================================
# RGB LEDs (16x SK6812MINI-E on TX / IO43)
PIXEL_PIN = board.TX  # GPIO 43
NUM_PIXELS = 16
BRIGHTNESS = 0.2

# Buzzer (Piezo Buzzer on RX / IO44)
BUZZER_PIN = board.RX  # GPIO 44

# Rotary Encoder (A=GPIO9, B=GPIO10)
ENC_A = board.IO9
ENC_B = board.IO10

# Slide Potentiometers
SLIDE1_PIN = board.IO7
SLIDE2_PIN = board.IO8

# I2C Pins for PCF8574AP Expander
I2C_SDA = board.IO11
I2C_SCL = board.IO12
PCF_ADDR = 0x38  # PCF8574AP base address

# Touch Pins
TOUCH_PINS = [
    board.IO1,   # TOUCH1 -> C4 (60)
    board.IO2,   # TOUCH2 -> D4 (62)
    board.IO3,   # TOUCH3 -> E4 (64)
    board.IO4,   # TOUCH4 -> F4 (65)
    board.IO5,   # TOUCH5 -> G4 (67)
    board.IO13,  # TOUCH6 -> A4 (69)
    board.IO6,   # TOUCH7 -> B4 (71)
]

TOUCH_NOTES = [60, 62, 64, 65, 67, 69, 71]

# 3x3 Matrix Notes (GM Drums: Channel 10)
# Row 0: SW6, SW9, SW12
# Row 1: SW7, SW10, SW13
# Row 2: SW8, SW11, SW14
MATRIX_NOTES = [
    [36, 38, 42],  # Kick, Snare, Closed Hi-Hat
    [46, 41, 45],  # Open Hi-Hat, Low Floor Tom, Low Tom
    [48, 49, 51],  # Mid Tom, Crash, Ride
]

TOUCH_LED_MAP = [0, 1, 2, 3, 4, 5, 6]
MATRIX_LED_MAP = [
    [7, 8, 9],
    [10, 11, 12],
    [13, 14, 15]
]

# ==============================================================================
# HARDWARE INITIALIZATION
# ==============================================================================

# USB MIDI
midi = adafruit_midi.MIDI(midi_out=usb_midi.ports[1], out_channel=0)

# NeoPixels
pixels = neopixel.NeoPixel(PIXEL_PIN, NUM_PIXELS, brightness=BRIGHTNESS, auto_write=False)

# Touch Inputs
touch_pads = []
for p in TOUCH_PINS:
    try:
        t = touchio.TouchIn(p)
        touch_pads.append(t)
    except Exception as e:
        print(f"Touch init error on {p}: {e}")
        touch_pads.append(None)

# Rotary Encoder
try:
    encoder = rotaryio.IncrementalEncoder(ENC_A, ENC_B)
    last_encoder_pos = encoder.position
except Exception as e:
    print(f"Rotary encoder init error: {e}")
    encoder = None
    last_encoder_pos = 0

# Slide Potentiometers (ADC)
slider1 = analogio.AnalogIn(SLIDE1_PIN)
slider2 = analogio.AnalogIn(SLIDE2_PIN)
last_cc1 = -1
last_cc2 = -1

# Buzzer PWM
try:
    buzzer_pwm = pwmio.PWMOut(BUZZER_PIN, frequency=440, duty_cycle=0, variable_frequency=True)
except Exception as e:
    print(f"Buzzer init error: {e}")
    buzzer_pwm = None

# I2C Bus for PCF8574AP
i2c = busio.I2C(I2C_SCL, I2C_SDA, frequency=100000)
while not i2c.try_lock():
    pass
devices = i2c.scan()
i2c.unlock()

pcf_addr = PCF_ADDR if PCF_ADDR in devices else (0x20 if 0x20 in devices else None)
print(f"Found PCF8574 at address: {hex(pcf_addr) if pcf_addr else 'None'}")

# State tracking
touch_state = [False] * 7
matrix_state = [[False, False, False] for _ in range(3)]
octave_shift = 0
buzzer_enabled = True

def midi_to_freq(note):
    return int(440.0 * (2.0 ** ((note - 69) / 12.0)))

def play_buzzer(note):
    if buzzer_pwm and buzzer_enabled:
        freq = midi_to_freq(note)
        if 50 <= freq <= 15000:
            buzzer_pwm.frequency = freq
            buzzer_pwm.duty_cycle = 32768

def stop_buzzer():
    if buzzer_pwm:
        buzzer_pwm.duty_cycle = 0

def set_idle_leds():
    for i in range(7):
        pixels[TOUCH_LED_MAP[i]] = (0, 10, 30)
    for r in range(3):
        for c in range(3):
            pixels[MATRIX_LED_MAP[r][c]] = (15, 0, 30)
    pixels.show()

# Startup wipe
for i in range(NUM_PIXELS):
    pixels[i] = (0, 150, 255)
    pixels.show()
    time.sleep(0.02)
set_idle_leds()

print("ESP32-S3 MIDI Controller Online!")

# ==============================================================================
# MAIN SCAN LOOP
# ==============================================================================
while True:
    # 1. Scan Capacitive Touch Piano Keys
    for i, t in enumerate(touch_pads):
        if t is None:
            continue
        try:
            is_touched = t.value
            if is_touched != touch_state[i]:
                touch_state[i] = is_touched
                note = TOUCH_NOTES[i] + (octave_shift * 12)
                led_idx = TOUCH_LED_MAP[i]
                if is_touched:
                    midi.send(NoteOn(note, 100))
                    play_buzzer(note)
                    pixels[led_idx] = (0, 255, 255)
                else:
                    midi.send(NoteOff(note, 0))
                    stop_buzzer()
                    pixels[led_idx] = (0, 10, 30)
                pixels.show()
        except Exception:
            pass

    # 2. Scan PCF8574 Switch Matrix
    if pcf_addr and i2c.try_lock():
        try:
            for r in range(3):
                out_byte = bytearray([0xFF & ~(1 << r)])
                in_byte = bytearray(1)
                i2c.writeto(pcf_addr, out_byte)
                i2c.readfrom_into(pcf_addr, in_byte)
                val = in_byte[0]
                
                # Check columns (Bits 3, 4, 5)
                for c in range(3):
                    pressed = not bool((val >> (3 + c)) & 0x01)
                    if pressed != matrix_state[r][c]:
                        matrix_state[r][c] = pressed
                        note = MATRIX_NOTES[r][c]
                        led_idx = MATRIX_LED_MAP[r][c]
                        if pressed:
                            midi.send(NoteOn(note, 115), channel=9)  # Ch 10 drums
                            play_buzzer(note)
                            pixels[led_idx] = (255, 80, 0)
                        else:
                            midi.send(NoteOff(note, 0), channel=9)
                            stop_buzzer()
                            pixels[led_idx] = (15, 0, 30)
                        pixels.show()
        finally:
            i2c.unlock()

    # 3. Scan Rotary Encoder
    if encoder:
        pos = encoder.position
        if pos != last_encoder_pos:
            diff = pos - last_encoder_pos
            if diff > 0 and octave_shift < 2:
                octave_shift += 1
            elif diff < 0 and octave_shift > -2:
                octave_shift -= 1
            last_encoder_pos = pos

    # 4. Scan Sliders
    cc1 = slider1.value >> 9  # 16-bit to 7-bit (0..127)
    cc2 = slider2.value >> 9
    if abs(cc1 - last_cc1) >= 2:
        last_cc1 = cc1
        midi.send(ControlChange(1, cc1))  # CC #1: Mod Wheel
    if abs(cc2 - last_cc2) >= 2:
        last_cc2 = cc2
        midi.send(ControlChange(7, cc2))  # CC #7: Volume

    time.sleep(0.005)
