/*
 * ==============================================================================
 * Custom ESP32-S3 MIDI Controller & Chiptune Synth Firmware
 * Designed for Waveshare ESP32-S3-Zero Mini Dev Board
 * 
 * Hardware Features:
 *   - 7x Capacitive Touch Piano Keys (TOUCH1-TOUCH7 on GPIO1-GPIO5, GPIO13, GPIO6)
 *   - 3x3 Diode Matrix Mechanical Switches (SW6-SW14 scanned via PCF8574AP I2C)
 *   - 1x Clickable Rotary Encoder (SW4: A=GPIO9, B=GPIO10, Push=PCF8574AP P6)
 *   - 2x Analog Linear Slide Potentiometers (RV1=GPIO7, RV2=GPIO8)
 *   - 16x Daisy-Chained SK6812MINI-E Addressable RGB LEDs (Data=GPIO43 / TX)
 *   - 1x Passive Piezo Buzzer Chiptune Synthesizer (BZ1=GPIO44 / RX via PWM)
 *   - Native Class-Compliant USB MIDI over USB-C (USB-OTG)
 * ==============================================================================
 */

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_NeoPixel.h>

// ESP32-S3 Native USB MIDI Support
#if __has_include("USBMIDI.h")
  #include "USB.h"
  #include "USBMIDI.h"
  USBMIDI usbMIDI;
  #define HAS_USB_MIDI 1
#else
  #define HAS_USB_MIDI 0
#endif

// ==============================================================================
// PIN DEFINITIONS & CONSTANTS
// ==============================================================================

// I2C Bus for PCF8574AP Port Expander
#define PIN_I2C_SDA         11
#define PIN_I2C_SCL         12
#define PCF8574_ADDR_A      0x38  // PCF8574AP with A0=GND, A1=GND, A2=GND
#define PCF8574_ADDR_STD    0x20  // Standard PCF8574 fallback address

// Rotary Encoder Quadrature Pins
#define PIN_ENC_A           9
#define PIN_ENC_B           10

// Analog Slide Potentiometers (ADC1)
#define PIN_SLIDE1          7     // RV1: Modulation Wheel (CC #1) / Pitch Bend
#define PIN_SLIDE2          8     // RV2: Channel Volume (CC #7) / Filter Cutoff

// Addressable RGB LEDs (16x SK6812MINI-E)
#define PIN_NEOPIXEL        43    // TX pin on Waveshare ESP32-S3-Zero
#define NUM_LEDS            16    // 7 for Touch Keys + 9 for Matrix Switches
#define LED_BRIGHTNESS      45    // Balanced brightness for USB power (0-255)

// Passive Piezo Buzzer
#define PIN_BUZZER          44    // RX pin on Waveshare ESP32-S3-Zero
#define BUZZER_PWM_CHANNEL  0
#define BUZZER_PWM_RES      8     // 8-bit resolution

// Capacitive Touch Hardware Pins
// Touch keys 1..7 mapping based on schematic & routing:
const uint8_t TOUCH_PINS[7] = {
  1,   // TOUCH1 -> GPIO 1 (Note C4 = 60)
  2,   // TOUCH2 -> GPIO 2 (Note D4 = 62)
  3,   // TOUCH3 -> GPIO 3 (Note E4 = 64)
  4,   // TOUCH4 -> GPIO 4 (Note F4 = 65)
  5,   // TOUCH5 -> GPIO 5 (Note G4 = 67)
  13,  // TOUCH6 -> GPIO 13 (Note A4 = 69)
  6    // TOUCH7 -> GPIO 6 (Note B4 = 71)
};

// Base MIDI Notes for Touch Piano Keys (C Major Scale in Octave 4)
const uint8_t TOUCH_NOTES[7] = { 60, 62, 64, 65, 67, 69, 71 };

// Base MIDI Notes for 3x3 Macro Switch Matrix (General MIDI Drum Kit / Trigger Pad)
// Layout:
//   Row 0: SW6 (Col 0), SW9 (Col 1), SW12 (Col 2)
//   Row 1: SW7 (Col 0), SW10 (Col 1), SW13 (Col 2)
//   Row 2: SW8 (Col 0), SW11 (Col 1), SW14 (Col 2)
const uint8_t MATRIX_NOTES[3][3] = {
  { 36, 38, 42 },  // Bass Drum 1, Acoustic Snare, Closed Hi-Hat
  { 46, 41, 45 },  // Open Hi-Hat, Low Floor Tom, Low Tom
  { 48, 49, 51 }   // Hi-Mid Tom, Crash Cymbal 1, Ride Cymbal 1
};

// LED index mapping:
// LEDs 0..6:   Touch Pads 1 to 7 (D1, D2, D3, D4, D5, D25, D15)
// LEDs 7..15:  3x3 Switches (D16 to D24)
const uint8_t TOUCH_LED_INDEX[7] = { 0, 1, 2, 3, 4, 5, 6 };
const uint8_t MATRIX_LED_INDEX[3][3] = {
  { 7,  8,  9  },
  { 10, 11, 12 },
  { 13, 14, 15 }
};

// ==============================================================================
// GLOBAL STATE & OBJECTS
// ==============================================================================

Adafruit_NeoPixel strip(NUM_LEDS, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

uint8_t pcfAddress = PCF8574_ADDR_A;
bool pcfDetected = false;

// Octave shift (-2 to +2 octaves, modified via rotary encoder)
int8_t octaveShift = 0;

// Standalone Synthesizer Mode (buzzer sound on/off)
bool buzzerEnabled = true;

// Calibration baselines for capacitive touch pads
uint32_t touchBaseline[7] = { 0 };
bool touchActive[7] = { false };
#define TOUCH_SAMPLES 25
#define TOUCH_HYSTERESIS 4000  // Sensitivity threshold delta

// 3x3 Matrix Key States for debouncing
bool matrixState[3][3] = { { false } };
uint32_t lastMatrixDebounce[3][3] = { { 0 } };

// Rotary Encoder Push Button (SW4 on PCF8574 P6)
bool encButtonState = false;
uint32_t encButtonPressTime = 0;

// Rotary Encoder Quadrature Decoding State
int lastEncA = HIGH;

// Slide Potentiometer Filters (prevent MIDI CC jitter)
int lastSlide1CC = -1;
int lastSlide2CC = -1;

// Note Frequencies for Piezo Chiptune Synthesizer
float midiNoteToFreq(uint8_t note) {
  return 440.0f * powf(2.0f, (float)(note - 69) / 12.0f);
}

// Active tone tracker for buzzer
int activeToneNote = -1;

// Forward declarations
void restoreIdleLeds();

// ==============================================================================
// MIDI COMMUNICATION HELPERS
// ==============================================================================

void sendMIDINoteOn(uint8_t note, uint8_t velocity, uint8_t channel = 1) {
#if HAS_USB_MIDI
  usbMIDI.noteOn(note, velocity, channel);
#endif
  Serial.printf("[MIDI OUT] Note ON:  Note=%d, Vel=%d, Ch=%d\n", note, velocity, channel);
}

void sendMIDINoteOff(uint8_t note, uint8_t velocity = 0, uint8_t channel = 1) {
#if HAS_USB_MIDI
  usbMIDI.noteOff(note, velocity, channel);
#endif
  Serial.printf("[MIDI OUT] Note OFF: Note=%d, Vel=%d, Ch=%d\n", note, velocity, channel);
}

void sendMIDICC(uint8_t control, uint8_t value, uint8_t channel = 1) {
#if HAS_USB_MIDI
  usbMIDI.controlChange(control, value, channel);
#endif
  Serial.printf("[MIDI OUT] CC:       Ctrl=%d, Val=%d, Ch=%d\n", control, value, channel);
}

// ==============================================================================
// BUZZER SYNTHESIZER
// ==============================================================================

void buzzerPlayNote(uint8_t note) {
  if (!buzzerEnabled) return;
  activeToneNote = note;
  float freq = midiNoteToFreq(note);
  ledcWriteTone(PIN_BUZZER, (uint32_t)freq);
}

void buzzerStopNote(uint8_t note) {
  if (activeToneNote == note) {
    ledcWriteTone(PIN_BUZZER, 0);
    activeToneNote = -1;
  }
}

void buzzerChirp(uint16_t freq, uint16_t durationMs) {
  if (!buzzerEnabled) return;
  ledcWriteTone(PIN_BUZZER, freq);
  delay(durationMs);
  ledcWriteTone(PIN_BUZZER, 0);
}

// ==============================================================================
// PCF8574AP I2C PORT EXPANDER & MATRIX DRIVER
// ==============================================================================

bool initPCF8574() {
  // Test primary PCF8574AP address (0x38)
  Wire.beginTransmission(PCF8574_ADDR_A);
  if (Wire.endTransmission() == 0) {
    pcfAddress = PCF8574_ADDR_A;
    pcfDetected = true;
    Serial.printf("[PCF8574] Found PCF8574AP at 0x%02X\n", pcfAddress);
    return true;
  }
  
  // Test fallback standard PCF8574 address (0x20)
  Wire.beginTransmission(PCF8574_ADDR_STD);
  if (Wire.endTransmission() == 0) {
    pcfAddress = PCF8574_ADDR_STD;
    pcfDetected = true;
    Serial.printf("[PCF8574] Found PCF8574 at 0x%02X\n", pcfAddress);
    return true;
  }

  Serial.println("[PCF8574] Expander NOT detected on I2C bus!");
  return false;
}

uint8_t pcfReadWrite(uint8_t outByte) {
  if (!pcfDetected) return 0xFF;
  Wire.beginTransmission(pcfAddress);
  Wire.write(outByte);
  Wire.endTransmission();
  
  Wire.requestFrom((uint8_t)pcfAddress, (uint8_t)1);
  if (Wire.available()) {
    return Wire.read();
  }
  return 0xFF;
}

void scanMatrixAndEncoderButton() {
  if (!pcfDetected) return;

  uint32_t now = millis();

  // Scan 3 rows (P0, P1, P2 driven LOW one at a time)
  // P3..P5 are COL0..COL2 inputs (kept HIGH with weak internal pull-up)
  // P6 is SWITCH10 (Rotary Encoder push button, kept HIGH with pull-up)
  // P7 is unused (kept HIGH)
  for (uint8_t r = 0; r < 3; r++) {
    // Set active row bit to 0, all other bits to 1
    uint8_t outByte = 0xFF & ~(1 << r);
    uint8_t inByte = pcfReadWrite(outByte);

    // Read columns 0..2 (Bits 3, 4, 5)
    for (uint8_t c = 0; c < 3; c++) {
      bool isPressed = !((inByte >> (3 + c)) & 0x01);
      
      // Debounce logic (20ms)
      if (isPressed != matrixState[r][c] && (now - lastMatrixDebounce[r][c] > 20)) {
        lastMatrixDebounce[r][c] = now;
        matrixState[r][c] = isPressed;

        uint8_t note = MATRIX_NOTES[r][c];
        uint8_t ledIdx = MATRIX_LED_INDEX[r][c];

        if (isPressed) {
          sendMIDINoteOn(note, 110, 10); // Channel 10 for GM Drums
          buzzerPlayNote(note);
          strip.setPixelColor(ledIdx, strip.Color(255, 60, 0)); // Bright Amber/Orange
          strip.show();
        } else {
          sendMIDINoteOff(note, 0, 10);
          buzzerStopNote(note);
          strip.setPixelColor(ledIdx, strip.Color(10, 0, 20));  // Idle Deep Purple
          strip.show();
        }
      }
    }

    // Read Encoder Push Button (Bit 6 / P6)
    bool btnPressed = !((inByte >> 6) & 0x01);
    if (btnPressed != encButtonState) {
      encButtonState = btnPressed;
      if (btnPressed) {
        encButtonPressTime = now;
      } else {
        uint32_t pressDuration = now - encButtonPressTime;
        if (pressDuration >= 600) {
          // Long press: Toggle Piezo Buzzer On/Off
          buzzerEnabled = !buzzerEnabled;
          if (buzzerEnabled) {
            buzzerChirp(880, 80);
            buzzerChirp(1760, 120);
          }
          Serial.printf("[SYSTEM] Buzzer Standalone Sound: %s\n", buzzerEnabled ? "ENABLED" : "MUTED");
        } else if (pressDuration > 30) {
          // Short press: Reset octave shift to 0
          octaveShift = 0;
          buzzerChirp(600, 50);
          Serial.println("[SYSTEM] Octave reset to neutral (0)");
          // Flash LEDs briefly to acknowledge
          strip.fill(strip.Color(0, 180, 255));
          strip.show();
          delay(40);
          restoreIdleLeds();
        }
      }
    }
  }
}

// ==============================================================================
// ROTARY ENCODER
// ==============================================================================

void scanRotaryEncoder() {
  int currentA = digitalRead(PIN_ENC_A);
  if (currentA != lastEncA && currentA == LOW) {
    // Pin A transitioned HIGH -> LOW, check Pin B for direction
    if (digitalRead(PIN_ENC_B) != currentA) {
      // Clockwise (CW): Octave Up
      if (octaveShift < 2) {
        octaveShift++;
        buzzerChirp(1200 + octaveShift * 200, 30);
      }
    } else {
      // Counter-Clockwise (CCW): Octave Down
      if (octaveShift > -2) {
        octaveShift--;
        buzzerChirp(800 + octaveShift * 200, 30);
      }
    }
    Serial.printf("[ENCODER] Octave Shift = %+d\n", octaveShift);
  }
  lastEncA = currentA;
}

// ==============================================================================
// CAPACITIVE TOUCH PIANO KEYS
// ==============================================================================

void calibrateTouchKeys() {
  Serial.println("[TOUCH] Calibrating capacitive touch baseline...");
  for (int s = 0; s < TOUCH_SAMPLES; s++) {
    for (int k = 0; k < 7; k++) {
      touchBaseline[k] += touchRead(TOUCH_PINS[k]);
    }
    delay(10);
  }
  for (int k = 0; k < 7; k++) {
    touchBaseline[k] /= TOUCH_SAMPLES;
    Serial.printf("  TOUCH%d (GPIO%d): Baseline=%u\n", k + 1, TOUCH_PINS[k], touchBaseline[k]);
  }
  Serial.println("[TOUCH] Calibration complete.");
}

void scanTouchKeys() {
  for (int k = 0; k < 7; k++) {
    uint32_t val = touchRead(TOUCH_PINS[k]);
    // Touch detection: capacitance increase causes significant reading delta
    // In ESP32-S3 touchRead, touched state produces a notable drop or change from baseline
    bool isTouched = false;
    if (touchBaseline[k] > TOUCH_HYSTERESIS && val < (touchBaseline[k] - TOUCH_HYSTERESIS)) {
      isTouched = true;
    }

    if (isTouched != touchActive[k]) {
      touchActive[k] = isTouched;
      int note = TOUCH_NOTES[k] + (octaveShift * 12);
      note = constrain(note, 0, 127);
      uint8_t ledIdx = TOUCH_LED_INDEX[k];

      if (isTouched) {
        sendMIDINoteOn(note, 100, 1);
        buzzerPlayNote(note);
        strip.setPixelColor(ledIdx, strip.Color(0, 240, 255)); // Bright Electric Cyan
        strip.show();
      } else {
        sendMIDINoteOff(note, 0, 1);
        buzzerStopNote(note);
        strip.setPixelColor(ledIdx, strip.Color(0, 10, 25));   // Subtle Cyan Idle Glow
        strip.show();
      }
    }
  }
}

// ==============================================================================
// ANALOG SLIDE POTENTIOMETERS (RV1, RV2)
// ==============================================================================

void scanSliders() {
  // Read 12-bit ADC (0..4095)
  int raw1 = analogRead(PIN_SLIDE1);
  int raw2 = analogRead(PIN_SLIDE2);

  // Map to 7-bit MIDI range (0..127)
  int cc1 = map(raw1, 0, 4095, 0, 127);
  int cc2 = map(raw2, 0, 4095, 0, 127);
  cc1 = constrain(cc1, 0, 127);
  cc2 = constrain(cc2, 0, 127);

  // Send MIDI CC with deadband hysteresis to prevent jitter
  if (abs(cc1 - lastSlide1CC) >= 2) {
    lastSlide1CC = cc1;
    sendMIDICC(1, cc1, 1); // CC #1: Modulation Wheel / Expression
  }

  if (abs(cc2 - lastSlide2CC) >= 2) {
    lastSlide2CC = cc2;
    sendMIDICC(7, cc2, 1); // CC #7: Master Volume
  }
}

// ==============================================================================
// LED LIGHTING & STARTUP ANIMATION
// ==============================================================================

void restoreIdleLeds() {
  // Touch keys: soft cyan ambient
  for (int i = 0; i < 7; i++) {
    strip.setPixelColor(TOUCH_LED_INDEX[i], strip.Color(0, 8, 20));
  }
  // Macro keys: soft purple ambient
  for (int r = 0; r < 3; r++) {
    for (int c = 0; c < 3; c++) {
      strip.setPixelColor(MATRIX_LED_INDEX[r][c], strip.Color(8, 0, 16));
    }
  }
  strip.show();
}

void playStartupAnimation() {
  // Rainbow wipe across all 16 LEDs
  for (int j = 0; j < 256; j += 16) {
    for (int i = 0; i < strip.numPixels(); i++) {
      strip.setPixelColor(i, strip.gamma32(strip.ColorHSV((i * 65536 / strip.numPixels()) + (j * 256))));
    }
    strip.show();
    delay(15);
  }
  
  // Quick startup chime
  buzzerChirp(523, 60);  // C5
  buzzerChirp(659, 60);  // E5
  buzzerChirp(784, 80);  // G5
  buzzerChirp(1046, 120); // C6

  restoreIdleLeds();
}

// ==============================================================================
// ARDUINO SETUP & MAIN LOOP
// ==============================================================================

void setup() {
  Serial.begin(115200);
  delay(500); // Allow USB-Serial connection to stabilize
  Serial.println("\n========================================================");
  Serial.println(" Waveshare ESP32-S3-Zero Custom MIDI Keyboard Controller");
  Serial.println("========================================================");

  // Initialize Native USB MIDI
#if HAS_USB_MIDI
  USB.productName("Custom ESP32-S3 MIDI Controller");
  USB.manufacturerName("Hack Club Half Life");
  usbMIDI.begin();
  USB.begin();
  Serial.println("[USB] Native USB MIDI initialized successfully.");
#else
  Serial.println("[USB] Serial MIDI mode (Compile with USB OTG for Native MIDI)");
#endif

  // Initialize Addressable RGB LEDs
  strip.begin();
  strip.setBrightness(LED_BRIGHTNESS);
  strip.clear();
  strip.show();

  // Initialize Passive Piezo Buzzer PWM
  ledcAttach(PIN_BUZZER, 1000, BUZZER_PWM_RES);
  ledcWriteTone(PIN_BUZZER, 0);

  // Initialize Rotary Encoder pins with internal pull-up
  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);

  // Initialize I2C Bus for PCF8574AP Expander
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 100000);
  initPCF8574();

  // Calibrate Capacitive Touch Baseline
  calibrateTouchKeys();

  // Run startup lighting animation & audio chime
  playStartupAnimation();

  Serial.println("[READY] Keyboard and synthesizer engine online!\n");
}

void loop() {
  // 1. Scan 7-Key Capacitive Touch Piano
  scanTouchKeys();

  // 2. Scan 3x3 Mechanical Switch Matrix & Encoder Push Button via PCF8574
  scanMatrixAndEncoderButton();

  // 3. Scan Rotary Encoder Quadrature Knobs
  scanRotaryEncoder();

  // 4. Scan Slide Potentiometers
  scanSliders();

  // Short delay for power efficiency and loop pacing
  delay(2);
}
