/**
 * Bench Test Doc Lap cho Arduino Mega 2560:
 *  1) GY-ADS1115 (16-bit I2C ADC 0x48): SDA = Pin 20, SCL = Pin 21, VDD = 5V/3.3V, ADDR -> GND
 *     AIN0 = pH | AIN1 = TDS | AIN2 = NTU | AIN3 = ACS712 / Aux
 *  2) Cam bien sieu am chong nuoc JSN-SR04T / AJ-SR04M: TRIG = Pin 7, ECHO = Pin 6, VCC = 5V
 *  Build/Flash: pio run -d tools/mega_sensor_bench -e mega_ads_sonar -t upload
 */
#include <Arduino.h>
#include <Wire.h>
#include <math.h>

static const uint8_t ADS1115_ADDR = 0x48;
static const uint8_t PIN_SONAR_TRIG = 7;
static const uint8_t PIN_SONAR_ECHO = 6;
static const float   AIR_TEMP_C     = 28.0f;

static bool adsDetected = false;

static float median3f(float a, float b, float c) {
  return max(min(a, b), min(max(a, b), c));
}

static bool detectAds1115() {
  Wire.beginTransmission(ADS1115_ADDR);
  if (Wire.endTransmission(true) != 0) {
    adsDetected = false;
    return false;
  }
  Wire.beginTransmission(ADS1115_ADDR);
  Wire.write(0x01);
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)ADS1115_ADDR, (uint8_t)2, (uint8_t)true) == 2) {
    (void)Wire.read();
    (void)Wire.read();
    adsDetected = true;
    return true;
  }
  adsDetected = false;
  return false;
}

static bool readAdsSingleMv(uint8_t ch, float &outMv) {
  if (ch > 3) return false;
  // OS=1, MUX=4+ch, PGA=±4.096V (0.125 mV/LSB), Single-shot, 475SPS (0x00C0), COMP_QUE=disabled
  uint16_t cfg = 0x8000 | ((uint16_t)(4 + ch) << 12) | 0x0200 | 0x0100 | 0x00C0 | 0x0003;
  Wire.beginTransmission(ADS1115_ADDR);
  Wire.write(0x01);
  Wire.write((uint8_t)(cfg >> 8));
  Wire.write((uint8_t)(cfg & 0xFF));
  if (Wire.endTransmission(true) != 0) return false;

  bool ready = false;
  for (uint8_t i = 0; i < 16; i++) {
    delayMicroseconds(250);
    Wire.beginTransmission(ADS1115_ADDR);
    Wire.write(0x01);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)ADS1115_ADDR, (uint8_t)2, (uint8_t)true) == 2) {
      uint16_t st = ((uint16_t)Wire.read() << 8) | Wire.read();
      if (st & 0x8000) { ready = true; break; }
    }
  }
  if (!ready) return false;

  Wire.beginTransmission(ADS1115_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)ADS1115_ADDR, (uint8_t)2, (uint8_t)true) != 2) {
    return false;
  }
  int16_t raw = (int16_t)(((uint16_t)Wire.read() << 8) | Wire.read());
  float mv = (float)raw * 0.125f;
  if (!isfinite(mv) || mv < -10.0f) return false;
  outMv = (mv < 0.0f) ? 0.0f : mv;
  return true;
}

static bool readAdsMedianMv(uint8_t ch, float &outMv) {
  float s[3] = {0.0f, 0.0f, 0.0f};
  uint8_t ok = 0;
  for (uint8_t i = 0; i < 3; i++) {
    float v = 0.0f;
    if (readAdsSingleMv(ch, v)) s[ok++] = v;
  }
  if (ok == 0) return false;
  if (ok == 1) outMv = s[0];
  else if (ok == 2) outMv = 0.5f * (s[0] + s[1]);
  else outMv = median3f(s[0], s[1], s[2]);
  return true;
}

static bool readSonarJsnCm(float &outCm) {
  const float soundCmPerUs = (331.3f + 0.606f * AIR_TEMP_C) * 0.0001f;
  float s[3] = {0.0f, 0.0f, 0.0f};
  uint8_t ok = 0;
  for (uint8_t i = 0; i < 3; i++) {
    digitalWrite(PIN_SONAR_TRIG, LOW);
    delayMicroseconds(2);
    digitalWrite(PIN_SONAR_TRIG, HIGH);
    delayMicroseconds(20);
    digitalWrite(PIN_SONAR_TRIG, LOW);
    unsigned long dur = pulseIn(PIN_SONAR_ECHO, HIGH, 36000UL);
    if (dur >= 120UL && dur <= 36000UL) {
      float cm = (dur * soundCmPerUs) * 0.5f;
      if (cm >= 20.0f && cm <= 550.0f) s[ok++] = cm;
    }
    if (i < 2) delay(60);
  }
  if (ok == 0) return false;
  if (ok == 1) outCm = s[0];
  else if (ok == 2) outCm = 0.5f * (s[0] + s[1]);
  else outCm = median3f(s[0], s[1], s[2]);
  return true;
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  Wire.setClock(400000UL);
  pinMode(PIN_SONAR_TRIG, OUTPUT);
  digitalWrite(PIN_SONAR_TRIG, LOW);
  pinMode(PIN_SONAR_ECHO, INPUT);
  detectAds1115();
  Serial.println(F("{\"bench\":\"mega_ads_sonar\",\"i2c\":\"0x48(20/21)\",\"sonar\":\"TRIG7/ECHO6\"}"));
}

void loop() {
  static unsigned long lastPrintMs = 0;
  unsigned long now = millis();
  if (now - lastPrintMs < 250UL) return;
  lastPrintMs = now;

  if (!adsDetected) detectAds1115();

  float ain[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  uint8_t mask = 0;
  if (adsDetected) {
    for (uint8_t ch = 0; ch < 4; ch++) {
      if (readAdsMedianMv(ch, ain[ch])) mask |= (1U << ch);
    }
    if (mask == 0) adsDetected = false;
  }

  float sonarCm = 0.0f;
  bool sonarOk = readSonarJsnCm(sonarCm);

  Serial.print(F("{\"ads1115\":"));
  Serial.print(adsDetected ? F("true") : F("false"));
  Serial.print(F(",\"ads_mask\":"));
  Serial.print(mask);
  Serial.print(F(",\"ain_mv\":["));
  for (uint8_t ch = 0; ch < 4; ch++) {
    if (ch > 0) Serial.print(',');
    Serial.print(ain[ch], 1);
  }
  Serial.print(F("],\"sonar_ok\":"));
  Serial.print(sonarOk ? F("true") : F("false"));
  Serial.print(F(",\"sonar_cm\":"));
  Serial.print(sonarOk ? sonarCm : 0.0f, 1);
  Serial.println('}');
}
