# ESP32-S3 MIDI Controller & Chiptune Pad Firmware

This directory contains the firmware for the **Waveshare ESP32-S3-Zero** powering the custom MIDI Keyboard & Chiptune Pad. Both an **Arduino (C++)** sketch and a **CircuitPython** implementation are included.

## Directory Structure

- [`arduino/midi_keyboard/midi_keyboard.ino`](arduino/midi_keyboard/midi_keyboard.ino) — Main Arduino C++ firmware using ESP32-S3 Native USB MIDI (`USBMIDI`), hardware capacitive touch, I2C PCF8574AP matrix scanning, NeoPixel RGB feedback, and LEDC piezo buzzer chiptune synthesis.
- [`circuitpython/code.py`](circuitpython/code.py) — Alternative CircuitPython implementation for drag-and-drop deployment onto a `CIRCUITPY` drive.
- [`platformio.ini`](platformio.ini) — PlatformIO configuration for building and flashing the Arduino firmware from VS Code or CLI.

---

## Hardware Pinout (Matched to KiCad PCB)

### Waveshare ESP32-S3-Zero (`U1`)

| ESP32-S3 Pin | Net Name | Function |
| :--- | :--- | :--- |
| `GPIO 1` | `/TOUCH1` | Capacitive Touch Key 1 (C4 / MIDI 60) |
| `GPIO 2` | `/TOUCH2` | Capacitive Touch Key 2 (D4 / MIDI 62) |
| `GPIO 3` | `/TOUCH3` | Capacitive Touch Key 3 (E4 / MIDI 64) |
| `GPIO 4` | `/TOUCH4` | Capacitive Touch Key 4 (F4 / MIDI 65) |
| `GPIO 5` | `/TOUCH5` | Capacitive Touch Key 5 (G4 / MIDI 67) |
| `GPIO 13` | `/TOUCH6` | Capacitive Touch Key 6 (A4 / MIDI 69) |
| `GPIO 6` | `/TOUCH7` | Capacitive Touch Key 7 (B4 / MIDI 71) |
| `GPIO 7` | `/SLIDE1` | Slide Potentiometer `RV1` (MIDI CC #1 — Mod Wheel) |
| `GPIO 8` | `/SLIDE2` | Slide Potentiometer `RV2` (MIDI CC #7 — Volume) |
| `GPIO 9` | `/RENC_A` | Rotary Encoder `SW4` Channel A |
| `GPIO 10` | `/RENC_B` | Rotary Encoder `SW4` Channel B |
| `GPIO 11` | `/SDA` | I2C SDA to `PCF8574AP` |
| `GPIO 12` | `/SCL` | I2C SCL to `PCF8574AP` |
| `GPIO 43` (`TX`) | `/LED` | Data line for 16x `SK6812MINI-E` RGB LEDs |
| `GPIO 44` (`RX`) | `/BUZZER` | PWM output for Passive Piezo Buzzer `BZ1` |

### `PCF8574AP` I2C I/O Expander (`U2`, Address `0x38`)

`A0`, `A1`, and `A2` are tied to `GND`, giving 7-bit I2C address `0x38` (the firmware also falls back to `0x20` if a standard `PCF8574` is installed).

| PCF8574AP Pin | Net Name | Function |
| :--- | :--- | :--- |
| `P0` (Pin 4) | `/ROW0` | Matrix Row 0 (`SW6`, `SW9`, `SW12`) |
| `P1` (Pin 5) | `/ROW1` | Matrix Row 1 (`SW7`, `SW10`, `SW13`) |
| `P2` (Pin 6) | `/ROW2` | Matrix Row 2 (`SW8`, `SW11`, `SW14`) |
| `P3` (Pin 7) | `/COL0` | Matrix Column 0 (`SW6`, `SW7`, `SW8`) |
| `P4` (Pin 9) | `/COL1` | Matrix Column 1 (`SW9`, `SW10`, `SW11`) |
| `P5` (Pin 10) | `/COL2` | Matrix Column 2 (`SW12`, `SW13`, `SW14`) |
| `P6` (Pin 11) | `/SWITCH10` | Rotary Encoder Pushbutton (`SW4`) |

---

## Controls & MIDI Mapping

- **Capacitive Touch Piano (`TOUCH1`–`TOUCH7`)**: Plays a C-major scale (MIDI Channel 1) shifted by the active octave offset.
- **3x3 Mechanical Macro Pad (`SW6`–`SW14`)**: Sends General MIDI Drum notes (Channel 10: Kick, Snare, Hi-Hats, Toms, Crash, Ride).
- **Rotary Encoder (`SW4`)**:
  - **Rotate CW / CCW**: Shift touch piano octave (`-2` to `+2`).
  - **Short Press**: Reset octave shift to `0`.
  - **Long Press (≥ 600 ms)**: Toggle standalone piezo buzzer audio on/off (switch between silent DAW controller mode and standalone chiptune mode).
- **Slide Potentiometers**:
  - `RV1`: MIDI CC #1 (Modulation Wheel)
  - `RV2`: MIDI CC #7 (Master Volume)

---

## Flashing Instructions

### Option 1: Arduino IDE (Recommended)
1. Install the **esp32** board package by Espressif Systems (v3.x recommended) via Boards Manager.
2. Install the **Adafruit NeoPixel** library via Library Manager.
3. Open `firmware/arduino/midi_keyboard/midi_keyboard.ino`.
4. Under **Tools**:
   - **Board**: `ESP32S3 Dev Module` (or `Waveshare ESP32-S3-Zero`)
   - **USB Mode**: `USB-OTG (TinyUSB)` (required for native USB MIDI)
   - **USB CDC On Boot**: `Enabled` (optional, for Serial debug monitor)
5. Connect the ESP32-S3-Zero via USB-C and click **Upload**.

### Option 2: PlatformIO
```bash
cd firmware
pio run --target upload
```

### Option 3: CircuitPython
1. Flash CircuitPython for the **Waveshare ESP32-S3-Zero** from [circuitpython.org](https://circuitpython.org/).
2. Install `adafruit_midi` and `neopixel` into the `CIRCUITPY/lib/` folder from the Adafruit CircuitPython Library Bundle.
3. Copy `firmware/circuitpython/code.py` to the root of the `CIRCUITPY` drive.
