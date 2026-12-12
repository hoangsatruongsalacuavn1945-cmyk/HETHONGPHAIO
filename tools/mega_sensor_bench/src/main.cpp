#include <Arduino.h>
#include <stdint.h>

// =============================================================================
// YDS2MD-3-1 Lossless Binary Passthrough Bridge for Arduino Mega 2560 (COM15)
// - Serial1 (Pin 19 RX1): 115200 bps raw AA55 binary stream from YDS2MD-3-1
// - Serial  (USB)       : 250000 bps lossless binary forwarder to PC 3D Server
// - Pin 9   (OC2B PWM)  : 31.37 kHz PWM for Motor Control (M-C), default 180
// - Control from PC     : 2-byte frame [0xFE, <pwm 0..255>] on USB Serial
// =============================================================================

static const uint8_t PIN_MOTOR_PWM = 9;
static uint8_t ioBuf[64];
static bool expectingPwm = false;

void setup() {
  Serial.begin(250000);
  pinMode(19, INPUT);
  pinMode(PIN_MOTOR_PWM, OUTPUT);
  TCCR2B = (TCCR2B & 0xF8) | 0x01; // Timer 2 prescaler=1 -> 31.37 kHz PWM on Pin 9
  analogWrite(PIN_MOTOR_PWM, 180);

  Serial1.begin(115200);
  while (Serial1.available() > 0) {
    (void)Serial1.read();
  }
}

void loop() {
  int avail = Serial1.available();
  if (avail > 0) {
    if (avail > (int)sizeof(ioBuf)) {
      avail = (int)sizeof(ioBuf);
    }
    int n = 0;
    while (n < avail) {
      int ch = Serial1.read();
      if (ch < 0) break;
      ioBuf[n++] = (uint8_t)ch;
    }
    if (n > 0) {
      Serial.write(ioBuf, n);
    }
  }

  while (Serial.available() > 0) {
    uint8_t cmd = (uint8_t)Serial.read();
    if (expectingPwm) {
      analogWrite(PIN_MOTOR_PWM, cmd);
      expectingPwm = false;
    } else if (cmd == 0xFE) {
      expectingPwm = true;
    }
  }
}
