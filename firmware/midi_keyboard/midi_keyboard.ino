#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_NeoPixel.h>

#if __has_include("USBMIDI.h")
  #include "USB.h"
  #include "USBMIDI.h"
  USBMIDI usbMIDI;
  #define HAS_USB_MIDI 1
#else
  #define HAS_USB_MIDI 0
#endif

// Pins (Waveshare ESP32-S3-Zero)
#define I2C_SDA        11
#define I2C_SCL        12
#define PCF_ADDR       0x38 // PCF8574AP (A0-A2 = GND)
#define PCF_ALT_ADDR   0x20

#define ENC_A          9
#define ENC_B          10
#define SLIDE1_PIN     7
#define SLIDE2_PIN     8
#define LED_PIN        43 // TX
#define BUZZER_PIN     44 // RX

#define NUM_LEDS       16
#define LED_BRIGHTNESS 45
#define TOUCH_THRESH   4000

const uint8_t touchPins[7] = { 1, 2, 3, 4, 5, 13, 6 };
const uint8_t touchNotes[7] = { 60, 62, 64, 65, 67, 69, 71 }; // C4 - B4

// 3x3 matrix (SW6-SW14) mapped to GM drums
const uint8_t matrixNotes[3][3] = {
  { 36, 38, 42 },
  { 46, 41, 45 },
  { 48, 49, 51 }
};

const uint8_t matrixLeds[3][3] = {
  { 7,  8,  9  },
  { 10, 11, 12 },
  { 13, 14, 15 }
};

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

uint8_t pcfAddr = PCF_ADDR;
bool pcfOk = false;
int8_t octave = 0;
bool buzzerOn = true;
int activeNote = -1;

uint32_t touchBase[7] = { 0 };
bool touchDown[7] = { false };

bool matrixDown[3][3] = { { false } };
uint32_t matrixDebounce[3][3] = { { 0 } };

bool encBtnDown = false;
uint32_t encBtnTime = 0;
int lastEncA = HIGH;

int lastCC1 = -1;
int lastCC2 = -1;

void setIdleLeds();

float noteToFreq(uint8_t note) {
  return 440.0f * powf(2.0f, (note - 69) / 12.0f);
}

void sendNoteOn(uint8_t note, uint8_t vel, uint8_t ch = 1) {
#if HAS_USB_MIDI
  usbMIDI.noteOn(note, vel, ch);
#endif
}

void sendNoteOff(uint8_t note, uint8_t ch = 1) {
#if HAS_USB_MIDI
  usbMIDI.noteOff(note, 0, ch);
#endif
}

void sendCC(uint8_t cc, uint8_t val, uint8_t ch = 1) {
#if HAS_USB_MIDI
  usbMIDI.controlChange(cc, val, ch);
#endif
}

void playTone(uint8_t note) {
  if (!buzzerOn) return;
  activeNote = note;
  ledcWriteTone(BUZZER_PIN, (uint32_t)noteToFreq(note));
}

void stopTone(uint8_t note) {
  if (activeNote == note) {
    ledcWriteTone(BUZZER_PIN, 0);
    activeNote = -1;
  }
}

void beep(uint16_t freq, uint16_t ms) {
  if (!buzzerOn) return;
  ledcWriteTone(BUZZER_PIN, freq);
  delay(ms);
  ledcWriteTone(BUZZER_PIN, 0);
}

bool initPCF() {
  for (uint8_t addr : { (uint8_t)PCF_ADDR, (uint8_t)PCF_ALT_ADDR }) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      pcfAddr = addr;
      pcfOk = true;
      return true;
    }
  }
  return false;
}

uint8_t pcfTransfer(uint8_t outByte) {
  Wire.beginTransmission(pcfAddr);
  Wire.write(outByte);
  Wire.endTransmission();

  Wire.requestFrom(pcfAddr, (uint8_t)1);
  return Wire.available() ? Wire.read() : 0xFF;
}

void scanMatrix() {
  if (!pcfOk) return;
  uint32_t now = millis();

  // P0-P2: rows, P3-P5: cols, P6: encoder switch
  for (uint8_t r = 0; r < 3; r++) {
    uint8_t inByte = pcfTransfer(0xFF & ~(1 << r));

    for (uint8_t c = 0; c < 3; c++) {
      bool pressed = !((inByte >> (3 + c)) & 0x01);
      if (pressed != matrixDown[r][c] && (now - matrixDebounce[r][c] > 20)) {
        matrixDebounce[r][c] = now;
        matrixDown[r][c] = pressed;

        uint8_t note = matrixNotes[r][c];
        uint8_t led = matrixLeds[r][c];
        if (pressed) {
          sendNoteOn(note, 110, 10);
          playTone(note);
          strip.setPixelColor(led, strip.Color(255, 60, 0));
        } else {
          sendNoteOff(note, 10);
          stopTone(note);
          strip.setPixelColor(led, strip.Color(10, 0, 20));
        }
        strip.show();
      }
    }

    bool btn = !((inByte >> 6) & 0x01);
    if (btn != encBtnDown) {
      encBtnDown = btn;
      if (btn) {
        encBtnTime = now;
      } else {
        uint32_t held = now - encBtnTime;
        if (held >= 600) {
          buzzerOn = !buzzerOn;
          if (buzzerOn) beep(1200, 80);
        } else if (held > 30) {
          octave = 0;
          beep(600, 40);
          strip.fill(strip.Color(0, 180, 255));
          strip.show();
          delay(40);
          setIdleLeds();
        }
      }
    }
  }
}

void scanEncoder() {
  int a = digitalRead(ENC_A);
  if (a != lastEncA && a == LOW) {
    if (digitalRead(ENC_B) != a) {
      if (octave < 2) octave++;
    } else {
      if (octave > -2) octave--;
    }
    beep(900 + octave * 150, 25);
  }
  lastEncA = a;
}

void calibrateTouch() {
  for (int s = 0; s < 25; s++) {
    for (int k = 0; k < 7; k++) {
      touchBase[k] += touchRead(touchPins[k]);
    }
    delay(10);
  }
  for (int k = 0; k < 7; k++) {
    touchBase[k] /= 25;
  }
}

void scanTouch() {
  for (int k = 0; k < 7; k++) {
    uint32_t val = touchRead(touchPins[k]);
    bool touched = (touchBase[k] > TOUCH_THRESH) && (val < touchBase[k] - TOUCH_THRESH);

    if (touched != touchDown[k]) {
      touchDown[k] = touched;
      int note = constrain(touchNotes[k] + octave * 12, 0, 127);

      if (touched) {
        sendNoteOn(note, 100, 1);
        playTone(note);
        strip.setPixelColor(k, strip.Color(0, 240, 255));
      } else {
        sendNoteOff(note, 1);
        stopTone(note);
        strip.setPixelColor(k, strip.Color(0, 10, 25));
      }
      strip.show();
    }
  }
}

void scanSliders() {
  int cc1 = constrain(map(analogRead(SLIDE1_PIN), 0, 4095, 0, 127), 0, 127);
  int cc2 = constrain(map(analogRead(SLIDE2_PIN), 0, 4095, 0, 127), 0, 127);

  if (abs(cc1 - lastCC1) >= 2) {
    lastCC1 = cc1;
    sendCC(1, cc1);
  }
  if (abs(cc2 - lastCC2) >= 2) {
    lastCC2 = cc2;
    sendCC(7, cc2);
  }
}

void setIdleLeds() {
  for (int i = 0; i < 7; i++) {
    strip.setPixelColor(i, strip.Color(0, 8, 20));
  }
  for (int i = 7; i < NUM_LEDS; i++) {
    strip.setPixelColor(i, strip.Color(8, 0, 16));
  }
  strip.show();
}

void setup() {
  Serial.begin(115200);

#if HAS_USB_MIDI
  USB.productName("ESP32-S3 MIDI Controller");
  usbMIDI.begin();
  USB.begin();
#endif

  strip.begin();
  strip.setBrightness(LED_BRIGHTNESS);
  strip.clear();
  strip.show();

  ledcAttach(BUZZER_PIN, 1000, 8);
  ledcWriteTone(BUZZER_PIN, 0);

  pinMode(ENC_A, INPUT_PULLUP);
  pinMode(ENC_B, INPUT_PULLUP);

  Wire.begin(I2C_SDA, I2C_SCL, 100000);
  initPCF();
  calibrateTouch();

  setIdleLeds();
  beep(880, 60);
}

void loop() {
  scanTouch();
  scanMatrix();
  scanEncoder();
  scanSliders();
  delay(2);
}
