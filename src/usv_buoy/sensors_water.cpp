#include "config_pins.h"

// =========================================================================
// 4b. DRIVER CẢM BIẾN ĐỘ SÂU THỦY TĨNH MS5837 (0x76) & ENCODER AS5600 (0x36)
// =========================================================================
static uint8_t ms5837Crc4(const uint16_t n_prom[8]) {
  uint16_t prom[8];
  memcpy(prom, n_prom, sizeof(prom));
  prom[0] = (prom[0] & 0x0FFF);
  prom[7] = 0;
  uint16_t n_rem = 0;
  for (uint8_t cnt = 0; cnt < 16; cnt++) {
    if (cnt & 1) n_rem ^= (prom[cnt >> 1] & 0x00FF);
    else         n_rem ^= (prom[cnt >> 1] >> 8);
    for (uint8_t n_bit = 8; n_bit > 0; n_bit--) {
      if (n_rem & 0x8000) n_rem = (uint16_t)((n_rem << 1) ^ 0x3000);
      else                n_rem = (uint16_t)(n_rem << 1);
    }
  }
  return (uint8_t)((n_rem >> 12) & 0x000F);
}

void autoDetectDepthSensors() {
  // 1. Kiểm tra cảm biến áp suất thủy tĩnh MS5837-02BA / MS5837-30BA
  Wire.beginTransmission(MS5837_I2C_ADDR);
  if (Wire.endTransmission(true) == 0) {
    Wire.beginTransmission(MS5837_I2C_ADDR);
    Wire.write(0x1E); // Reset MS5837
    Wire.endTransmission(true);
    delay(10);
    bool promOk = true;
    memset(ms5837_C, 0, sizeof(ms5837_C));
    for (uint8_t i = 0; i < 7; i++) {
      Wire.beginTransmission(MS5837_I2C_ADDR);
      Wire.write(0xA0 + (i * 2));
      if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)MS5837_I2C_ADDR, (size_t)2, true) == 2) {
        ms5837_C[i] = ((uint16_t)Wire.read() << 8) | Wire.read();
      } else {
        promOk = false;
        break;
      }
    }
    uint8_t crcExpected = (uint8_t)((ms5837_C[0] >> 12) & 0x0F);
    uint8_t crcCalc     = ms5837Crc4(ms5837_C);
    if (promOk && ms5837_C[1] != 0 && ms5837_C[2] != 0 && crcCalc == crcExpected) {
      uint8_t ver  = (uint8_t)((ms5837_C[0] >> 5) & 0x7F);
      ms5837Is02BA = (ver == 0x00 || ver == 0x15);
      hasMS5837    = true;
      Serial.printf("[USV-DEPTH] Phat hien MS5837-%s (0x76, ver=0x%02X, CRC=OK)! DO DO SAU THAT 100%%.\n",
                    ms5837Is02BA ? "02BA" : "30BA", ver);
    } else if (promOk) {
      Serial.printf("[USV-DEPTH-WARN] MS5837 PROM CRC4 loi (calc=0x%X != exp=0x%X) -> Bo qua.\n", crcCalc, crcExpected);
    }
  }

  // 2. Kiểm tra Encoder từ tính AS5600 đếm vòng rulo tời
  Wire.beginTransmission(AS5600_I2C_ADDR);
  if (Wire.endTransmission(true) == 0) {
    Wire.beginTransmission(AS5600_I2C_ADDR);
    Wire.write(0x0E);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)AS5600_I2C_ADDR, (size_t)2, true) == 2) {
      as5600LastRaw    = ((Wire.read() & 0x0F) << 8) | Wire.read();
      hasAS5600        = true;
      as5600TotalTicks = 0;
      as5600Sign       = 0;
      Serial.println(F("[USV-DEPTH] Phat hien Encoder tu tinh AS5600 (0x36) tren rulo toi! Chuyen sang DEM VONG THAT."));
    }
  }
}

void updateMS5837() {
  unsigned long now = millis();
  if (ms5837Step == 0 && (now - ms5837LastReadMs >= 50)) {
    Wire.beginTransmission(MS5837_I2C_ADDR);
    Wire.write(0x48); // D1 conversion (OSR 4096)
    if (Wire.endTransmission(true) == 0) {
      ms5837Step = 1;
      ms5837StepTick = now;
    }
  } else if (ms5837Step == 1 && (now - ms5837StepTick >= 10)) {
    Wire.beginTransmission(MS5837_I2C_ADDR);
    Wire.write(0x00);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)MS5837_I2C_ADDR, (size_t)3, true) == 3) {
      ms5837D1 = ((uint32_t)Wire.read() << 16) | ((uint32_t)Wire.read() << 8) | Wire.read();
      Wire.beginTransmission(MS5837_I2C_ADDR);
      Wire.write(0x58); // D2 conversion (OSR 4096)
      if (Wire.endTransmission(true) == 0) {
        ms5837Step = 2;
        ms5837StepTick = now;
      } else {
        ms5837Step = 0;
      }
    } else {
      ms5837Step = 0;
    }
  } else if (ms5837Step == 2 && (now - ms5837StepTick >= 10)) {
    Wire.beginTransmission(MS5837_I2C_ADDR);
    Wire.write(0x00);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)MS5837_I2C_ADDR, (size_t)3, true) == 3) {
      ms5837D2 = ((uint32_t)Wire.read() << 16) | ((uint32_t)Wire.read() << 8) | Wire.read();
      int32_t dT   = (int32_t)ms5837D2 - ((int32_t)ms5837_C[5] * 256);
      int64_t temp = 2000LL + ((int64_t)dT * (int64_t)ms5837_C[6]) / 8388608LL;
      int64_t off = 0, sens = 0;
      int64_t ti = 0, offi = 0, sensi = 0;

      if (ms5837Is02BA) {
        // MS5837-02BA datasheet coefficients (2^17, 2^6, 2^16, 2^7)
        off  = (int64_t)ms5837_C[2] * 131072LL + ((int64_t)ms5837_C[4] * dT) / 64LL;
        sens = (int64_t)ms5837_C[1] * 65536LL  + ((int64_t)ms5837_C[3] * dT) / 128LL;
        if (temp < 2000LL) {
          int64_t tDiff = temp - 2000LL;
          ti    = (11LL * (int64_t)dT * (int64_t)dT) / 34359738368LL;
          offi  = (31LL * tDiff * tDiff) / 8LL;
          sensi = (63LL * tDiff * tDiff) / 32LL;
        }
        temp -= ti;
        off  -= offi;
        sens -= sensi;
        int32_t press = (int32_t)((((int64_t)ms5837D1 * sens) / 2097152LL - off) / 32768LL);
        ms5837PressureMbar = press / 100.0f; // 02BA: 0.01 mbar resolution
      } else {
        // MS5837-30BA datasheet coefficients (2^16, 2^7, 2^15, 2^8)
        off  = (int64_t)ms5837_C[2] * 65536LL + ((int64_t)ms5837_C[4] * dT) / 128LL;
        sens = (int64_t)ms5837_C[1] * 32768LL + ((int64_t)ms5837_C[3] * dT) / 256LL;
        int64_t tDiff = temp - 2000LL;
        if (temp < 2000LL) {
          ti    = (3LL * (int64_t)dT * (int64_t)dT) / 8589934592LL;
          offi  = (3LL * tDiff * tDiff) / 2LL;
          sensi = (5LL * tDiff * tDiff) / 8LL;
          if (temp < -1500LL) {
            int64_t tDiff2 = temp + 1500LL;
            offi  += 7LL * tDiff2 * tDiff2;
            sensi += 4LL * tDiff2 * tDiff2;
          }
        } else {
          ti    = (2LL * (int64_t)dT * (int64_t)dT) / 137438953472LL;
          offi  = (tDiff * tDiff) / 16LL;
          sensi = 0;
        }
        temp -= ti;
        off  -= offi;
        sens -= sensi;
        int32_t press = (int32_t)((((int64_t)ms5837D1 * sens) / 2097152LL - off) / 8192LL);
        ms5837PressureMbar = press / 10.0f; // 30BA: 0.1 mbar resolution
      }
      ms5837TempC = temp / 100.0f;
      portENTER_CRITICAL(&dataMux);
      if (!ms5837Tared && ms5837PressureMbar > 500.0f) {
        ms5837SurfaceMbar = ms5837PressureMbar;
        ms5837Tared = true;
      }
      portEXIT_CRITICAL(&dataMux);
    }
    ms5837Step = 0;
    ms5837LastReadMs = now;
  }
}

void updateAS5600() {
  static unsigned long lastAs5600ReadMs = 0;
  unsigned long now = millis();
  if (now - lastAs5600ReadMs < 20) return;
  lastAs5600ReadMs = now;

  Wire.beginTransmission(AS5600_I2C_ADDR);
  Wire.write(0x0E);
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)AS5600_I2C_ADDR, (size_t)2, true) == 2) {
    uint16_t curAngle = ((Wire.read() & 0x0F) << 8) | Wire.read();
    int16_t diff = (int16_t)curAngle - (int16_t)as5600LastRaw;
    if (diff > 2048) diff -= 4096;
    else if (diff < -2048) diff += 4096;
    as5600LastRaw = curAngle;

    if (winchMode == 0 && abs(diff) <= 2) return; // ±2 tick idle deadband
    portENTER_CRITICAL(&dataMux);
    if (winchMode == 1 && as5600Sign == 0 && abs(diff) > 4) {
      as5600Sign = (diff > 0) ? 1 : -1;
    }
    int32_t signedDelta = (as5600Sign != 0)
                            ? ((int32_t)diff * (int32_t)as5600Sign)
                            : ((winchMode == 2) ? -abs(diff) : abs(diff));
    as5600TotalTicks += signedDelta;
    if (as5600TotalTicks < 0) as5600TotalTicks = 0;
    portEXIT_CRITICAL(&dataMux);
  }
}

void updateWinchDepthEstimate() {
  unsigned long now = millis();
  if (lastDepthCalcMs == 0) {
    lastDepthCalcMs = now;
    return;
  }
  float dtSec = (now - lastDepthCalcMs) * 0.001f;
  lastDepthCalcMs = now;

  bool atHomeSwitch = (digitalRead(PIN_CT2_TOP_HOME) == LOW);

  // 1. Tự động Tare điểm 0 khi chạm công tắc Home trên mặt nước (CT2)
  if (atHomeSwitch) {
    portENTER_CRITICAL(&dataMux);
    if (hasMS5837 && ms5837PressureMbar > 500.0f) {
      ms5837SurfaceMbar = ms5837PressureMbar;
      ms5837Tared = true;
    }
    if (hasAS5600) {
      as5600TotalTicks = 0;
      as5600Sign       = 0;
    }
    if (winchMode == 2 || winchMode == 0) {
      winchDepthM = 0.00f;
    }
    portEXIT_CRITICAL(&dataMux);
  }

  // 2. ƯU TIÊN 1: CẢM BIẾN ÁP SUẤT THỦY TĨNH MS5837 (ĐỘ SÂU THẬT 100%)
  bool msTaredSnap = false;
  float deltaP = 0.0f;
  portENTER_CRITICAL(&dataMux);
  msTaredSnap = hasMS5837 && ms5837Tared;
  if (msTaredSnap) deltaP = ms5837PressureMbar - ms5837SurfaceMbar;
  portEXIT_CRITICAL(&dataMux);
  if (msTaredSnap) {
    ms5837DepthM = (deltaP > 0.0f) ? constrain(deltaP * 0.01022f, 0.00f, 3.50f) : 0.00f;
    winchDepthM = ms5837DepthM;
    depthSourceFlags = FLAG2_DEPTH_REAL_MS5837;
    return;
  }

  // 3. ƯU TIÊN 2: ENCODER TỪ TÍNH AS5600 ĐẾM VÒNG RULO TỜI (ĐỘ SÂU THẬT 100%)
  if (hasAS5600) {
    int32_t ticksSnap = 0;
    portENTER_CRITICAL(&dataMux);
    ticksSnap = as5600TotalTicks;
    portEXIT_CRITICAL(&dataMux);
    float turns = (float)ticksSnap / 4096.0f;
    as5600DepthM = constrain(turns * WINCH_SPOOL_CIRCUM_M, 0.00f, 3.50f);
    winchDepthM = as5600DepthM;
    depthSourceFlags = FLAG2_DEPTH_REAL_ENCODER;
    return;
  }

  // 4. ƯU TIÊN 3: DỰ PHÒNG ƯỚC LƯỢNG THỜI GIAN (BÙ ĐIỆN ÁP PIN 3S)
  depthSourceFlags = FLAG2_DEPTH_ESTIMATED;

  if (atHomeSwitch && winchMode == 2) {
    winchDepthM = 0.00f;
    return;
  }
  float vFactor = (valVolt3S >= 8.0f) ? constrain(valVolt3S / 11.8f, 0.80f, 1.15f) : 1.0f;
  if (winchMode == 1) {
    winchDepthM = constrain(winchDepthM + 0.22f * vFactor * dtSec, 0.00f, 2.50f);
  } else if (winchMode == 2) {
    winchDepthM = constrain(winchDepthM - 0.24f * vFactor * dtSec, 0.00f, 2.50f);
  }
}

unsigned long getVoltageCompensatedDuration(unsigned long nominalMs) {
  if (valVolt3S < 8.0f) return nominalMs;
  float factor = constrain(11.8f / valVolt3S, 0.88f, 1.22f);
  return (unsigned long)(nominalMs * factor);
}

// =========================================================================
// 4c. DRIVER 3 CẢM BIẾN KHOẢNG CÁCH (3x HC-SR04 ISR / VL53L0X) & SOLAR/BOOST (INA219)
// =========================================================================
static inline void IRAM_ATTR handleSonarEchoIsr(uint8_t idx) {
  SonarChannel &ch = sonarCh[idx];
  ch.isrEdgeCnt++;
  if (ch.echoPin < 0) return;
  unsigned long nowUs = (unsigned long)esp_timer_get_time();
  if (gpio_get_level((gpio_num_t)ch.echoPin) == 1) {
    ch.echoStartUs = nowUs;
    ch.echoHigh    = true;
  } else if (ch.echoHigh) {
    unsigned long dt = nowUs - ch.echoStartUs;
    ch.lastRawUs = dt;
    ch.echoHigh  = false;
    if (dt >= 120UL && dt <= 36000UL) {
      portENTER_CRITICAL_ISR(&sonarMux);
      ch.echoWidthUs = dt;
      ch.echoReady   = true;
      portEXIT_CRITICAL_ISR(&sonarMux);
    }
  }
}

void IRAM_ATTR isrDistEchoFront() { handleSonarEchoIsr(SONAR_FRONT); }
void IRAM_ATTR isrDistEchoLeft()  { handleSonarEchoIsr(SONAR_LEFT); }
void IRAM_ATTR isrDistEchoRight() { handleSonarEchoIsr(SONAR_RIGHT); }

static void (*const SONAR_ISRS[SONAR_COUNT])() = {
  isrDistEchoFront, isrDistEchoLeft, isrDistEchoRight
};

void initSonarEchoInterrupts() {
  for (uint8_t i = 0; i < SONAR_COUNT; i++) {
    if (sonarCh[i].trigPin >= 0) {
      pinMode(sonarCh[i].trigPin, OUTPUT);
      digitalWrite(sonarCh[i].trigPin, LOW);
    }
    if (sonarCh[i].echoPin >= 0) {
      gpio_reset_pin((gpio_num_t)sonarCh[i].echoPin);
      pinMode(sonarCh[i].echoPin, INPUT); // Tránh tải kéo xuống nội làm sụt cầu phân áp 10k/20k
      attachInterrupt(digitalPinToInterrupt(sonarCh[i].echoPin), SONAR_ISRS[i], CHANGE);
    }
  }
}

static bool vlWriteReg8(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(VL53L0X_I2C_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission(true) == 0;
}

static bool vlReadReg8(uint8_t reg, uint8_t &outVal) {
  Wire.beginTransmission(VL53L0X_I2C_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)VL53L0X_I2C_ADDR, (size_t)1, true) != 1) {
    return false;
  }
  outVal = Wire.read();
  return true;
}

void autoDetectVL53L0X() {
  Wire.beginTransmission(VL53L0X_I2C_ADDR);
  if (Wire.endTransmission(true) == 0) {
    uint8_t id = 0;
    if (vlReadReg8(0xC0, id) && (id == 0xEE || id == 0xEA)) {
      // Khởi tạo chế độ I2C chuẩn & đọc stop_variable của VL53L0X
      bool initOk = vlWriteReg8(0x88, 0x00) &&
                    vlWriteReg8(0x80, 0x01) &&
                    vlWriteReg8(0xFF, 0x01) &&
                    vlWriteReg8(0x00, 0x00) &&
                    vlReadReg8(0x91, vl53StopVar) &&
                    vlWriteReg8(0x00, 0x01) &&
                    vlWriteReg8(0xFF, 0x00) &&
                    vlWriteReg8(0x80, 0x00);
      if (initOk) {
        hasVL53L0X = true;
        Serial.printf("[USV-DIST] Phat hien & khoi tao Laser ToF VL53L0X (0x29, ID=0x%02X, stop=0x%02X)!\n", id, vl53StopVar);
      }
    }
  }
}

// Đọc khung I2C 9 byte chuẩn TFmini-Plus IP65 (0x10): 0x59 0x59 DistL DistH StrL StrH TempL TempH Checksum
static bool readTFminiPlusCm(float &outCm) {
  static const uint8_t trigCmd[5] = {0x5A, 0x05, 0x00, 0x01, 0x60};
  Wire.beginTransmission((uint8_t)TFMINI_I2C_ADDR);
  Wire.write(trigCmd, sizeof(trigCmd));
  if (Wire.endTransmission(true) != 0) return false;
  delayMicroseconds(1200);
  if (Wire.requestFrom((uint8_t)TFMINI_I2C_ADDR, (size_t)9, true) != 9) return false;
  uint8_t b[9];
  uint8_t sum = 0;
  for (int i = 0; i < 9; i++) {
    b[i] = Wire.read();
    if (i < 8) sum = (uint8_t)(sum + b[i]);
  }
  if (b[0] != 0x59 || b[1] != 0x59 || sum != b[8]) return false;
  uint16_t distCm = (uint16_t)b[2] | ((uint16_t)b[3] << 8);
  uint16_t strength = (uint16_t)b[4] | ((uint16_t)b[5] << 8);
  if (strength < 100 || strength == 0xFFFF || distCm < 10 || distCm > 1200) return false;
  outCm = (float)distCm;
  return true;
}

void autoDetectTFminiPlus() {
  Wire.beginTransmission((uint8_t)TFMINI_I2C_ADDR);
  if (Wire.endTransmission(true) == 0) {
    float dummyCm = 0.0f;
    if (readTFminiPlusCm(dummyCm)) {
      hasTFminiPlus = true;
      Serial.printf("[USV-DIST] Phat hien LiDAR chong nuoc TFmini-Plus IP65 (I2C 0x10, dist=%.0fcm)!\n", dummyCm);
    }
  }
}

void updateDistanceSensor() {
  unsigned long now = millis();
  static unsigned long lastVlCheckMs = 0;
  static unsigned long lastTfCheckMs = 0;
  static unsigned long lastTfReadMs  = 0;
  static bool vlMeasuring = false;
  static unsigned long vlStartMs = 0;

  float tempAir = (ds18b20Valid && valTemp > 0.0f && valTemp < 60.0f) ? valTemp : 28.0f;
  float soundSpeedCmPerUs = (331.3f + 0.606f * tempAir) * 0.0001f;

  // 1. Xử lý 3 kênh siêu âm chống nước JSN-SR04T (Trước / Trái / Phải)
  for (uint8_t i = 0; i < SONAR_COUNT; i++) {
    SonarChannel &ch = sonarCh[i];
    if (ch.echoPin < 0 || ch.trigPin < 0) {
      ch.valid  = false;
      ch.distCm = 0.0f;
      continue;
    }

    if (ch.echoReady) {
      portENTER_CRITICAL(&sonarMux);
      unsigned long wUs = ch.echoWidthUs;
      ch.echoReady = false;
      portEXIT_CRITICAL(&sonarMux);

      float rawCm = (wUs * soundSpeedCmPerUs) * 0.5f;
      if (rawCm >= SONAR_MIN_VALID_CM && rawCm <= 550.0f) {
        ch.hist[0] = ch.hist[1]; ch.hist[1] = ch.hist[2]; ch.hist[2] = rawCm;
        if (ch.histCnt < 3) ch.histCnt++;
        float medCm = rawCm;
        if (ch.histCnt >= 3) {
          medCm = max(min(ch.hist[0], ch.hist[1]), min(max(ch.hist[0], ch.hist[1]), ch.hist[2]));
        }
        ch.distCm      = ch.kalman.update(medCm);
        ch.valid       = true;
        ch.lastValidMs = now;
      }
    }

    // Phục hồi nếu chân ECHO của HC-SR04 bị treo mức HIGH quá 120ms (chỉ kích khi đã từng thấy xung ISR)
    if (digitalRead(ch.echoPin) == HIGH) {
      if (ch.echoHighSinceMs == 0) {
        ch.echoHighSinceMs = now;
      } else if (ch.isrEdgeCnt > 0 && (now - ch.echoHighSinceMs >= 120UL)) {
        detachInterrupt(digitalPinToInterrupt(ch.echoPin));
        pinMode(ch.echoPin, OUTPUT);
        digitalWrite(ch.echoPin, LOW);
        delayMicroseconds(100);
        pinMode(ch.echoPin, INPUT);
        attachInterrupt(digitalPinToInterrupt(ch.echoPin), SONAR_ISRS[i], CHANGE);
        ch.echoHighSinceMs = 0;
        ch.echoStartUs     = 0;
        ch.echoHigh        = false;
      }
    } else {
      ch.echoHighSinceMs = 0;
    }

    // Timeout 3000ms nếu rút cảm biến -> trả về 0.0 (Không báo ảo & chống rớt 1 nhịp khi Wi-Fi scan/OTA)!
    if (ch.valid && (now - ch.lastValidMs > 3000UL)) {
      ch.valid       = false;
      ch.distCm      = 0.0f;
      ch.kalman.init = false;
      ch.histCnt     = 0;
    }
  }

  // Phát xung TRIG: dùng chung 1 xung >= 65ms (90ms) nếu chung TRIG, hoặc xoay vòng >= 65ms nếu tách TRIG
  bool isSharedTrig = true;
  for (uint8_t i = 0; i < SONAR_COUNT; i++) {
    if (sonarCh[i].echoPin >= 0 && sonarCh[i].trigPin != PIN_DIST_TRIG) {
      isSharedTrig = false;
      break;
    }
  }
  if (isSharedTrig) {
    if (now - lastDistPingMs >= 90UL) {
      lastDistPingMs = now;
      digitalWrite(PIN_DIST_TRIG, LOW);
      delayMicroseconds(2);
      digitalWrite(PIN_DIST_TRIG, HIGH);
      delayMicroseconds(20);
      digitalWrite(PIN_DIST_TRIG, LOW);
    }
  } else if (now - lastDistPingMs >= 65UL) {
    lastDistPingMs = now;
    for (uint8_t k = 0; k < SONAR_COUNT; k++) {
      uint8_t idx = (uint8_t)((sonarRrIdx + k) % SONAR_COUNT);
      if (sonarCh[idx].trigPin >= 0 && sonarCh[idx].echoPin >= 0) {
        sonarRrIdx = (uint8_t)((idx + 1) % SONAR_COUNT);
        digitalWrite(sonarCh[idx].trigPin, LOW);
        delayMicroseconds(2);
        digitalWrite(sonarCh[idx].trigPin, HIGH);
        delayMicroseconds(20);
        digitalWrite(sonarCh[idx].trigPin, LOW);
        break;
      }
    }
  }

  // 2. LiDAR TFmini-Plus IP65 (I2C 0x10) + Dự phòng VL53L0X (0x29) hợp nhất kênh Trước (lấp vùng mù < 20cm của JSN-SR04T)
  SonarChannel &frontCh = sonarCh[SONAR_FRONT];
  if (!hasTFminiPlus && (now - lastTfCheckMs >= 3000UL)) {
    lastTfCheckMs = now;
    autoDetectTFminiPlus();
  }
  if (hasTFminiPlus && (now - lastTfReadMs >= 80UL)) {
    lastTfReadMs = now;
    float tfCm = 0.0f;
    if (readTFminiPlusCm(tfCm)) {
      valLidarFrontCm = tfCm;
      if (!frontCh.valid || tfCm < frontCh.distCm) {
        frontCh.distCm      = frontCh.kalman.update(tfCm);
        frontCh.valid       = true;
        frontCh.lastValidMs = now;
      }
    }
  }
  if (!frontCh.valid && !hasTFminiPlus && !hasVL53L0X && (now - lastVlCheckMs >= 3000UL)) {
    lastVlCheckMs = now;
    autoDetectVL53L0X();
  }
  if (hasVL53L0X && !hasTFminiPlus && (frontCh.isrEdgeCnt == 0) && (now - frontCh.lastValidMs >= 120UL || !frontCh.valid)) {
    if (!vlMeasuring) {
      bool startOk = vlWriteReg8(0x80, 0x01) && vlWriteReg8(0xFF, 0x01) && vlWriteReg8(0x00, 0x00) &&
                     vlWriteReg8(0x91, vl53StopVar) && vlWriteReg8(0x00, 0x01) && vlWriteReg8(0xFF, 0x00) &&
                     vlWriteReg8(0x80, 0x00) && vlWriteReg8(0x00, 0x01);
      if (startOk) {
        vlMeasuring = true;
        vlStartMs = now;
      }
    } else if (now - vlStartMs >= 40UL) {
      vlMeasuring = false;
      Wire.beginTransmission(VL53L0X_I2C_ADDR);
      Wire.write(0x14); // RESULT_RANGE_STATUS .. 0x1F
      if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)VL53L0X_I2C_ADDR, (size_t)12, true) == 12) {
        uint8_t buf[12];
        for (int b = 0; b < 12; b++) buf[b] = Wire.read();
        uint8_t rangeStatus = (buf[0] & 0x78) >> 3;
        uint16_t mm = ((uint16_t)buf[10] << 8) | buf[11];
        vlWriteReg8(0x0B, 0x01); // Clear interrupt
        if (rangeStatus == 11 && mm >= 40 && mm <= 2000) {
          frontCh.distCm      = frontCh.kalman.update(mm * 0.1f);
          frontCh.valid       = true;
          frontCh.lastValidMs = now;
        }
      }
    }
  }

  // 3. Tổng hợp khoảng cách từng hướng & khoảng cách gần nhất an toàn
  float minDist = 0.0f;
  bool anyValid = false;
  for (uint8_t i = 0; i < SONAR_COUNT; i++) {
    if (sonarCh[i].valid && sonarCh[i].distCm > 0.0f) {
      if (!anyValid || sonarCh[i].distCm < minDist) {
        minDist = sonarCh[i].distCm;
      }
      anyValid = true;
    }
  }
  portENTER_CRITICAL(&dataMux);
  distFrontValid = sonarCh[SONAR_FRONT].valid;
  distLeftValid  = sonarCh[SONAR_LEFT].valid;
  distRightValid = sonarCh[SONAR_RIGHT].valid;
  valDistFrontCm = distFrontValid ? sonarCh[SONAR_FRONT].distCm : 0.0f;
  valDistLeftCm  = distLeftValid  ? sonarCh[SONAR_LEFT].distCm  : 0.0f;
  valDistRightCm = distRightValid ? sonarCh[SONAR_RIGHT].distCm : 0.0f;
  distValid      = anyValid;
  valDistCm      = anyValid ? minDist : 0.0f;
  portEXIT_CRITICAL(&dataMux);
}


// =========================================================================
// 5. GIẢI CỨU BUS I2C, KIỂM TRA TRỞ KHÁNG CHÂN ADC & LỌC KALMAN 1D
// =========================================================================
void recoverI2CBus9Clocks(int sda, int scl) {
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, OUTPUT);
  for (int i = 0; i < 9; i++) {
    if (digitalRead(sda) == HIGH) break;
    digitalWrite(scl, LOW);
    delayMicroseconds(10);
    digitalWrite(scl, HIGH);
    delayMicroseconds(10);
  }
  pinMode(sda, OUTPUT);
  digitalWrite(sda, LOW);
  delayMicroseconds(10);
  digitalWrite(scl, HIGH);
  delayMicroseconds(10);
  digitalWrite(sda, HIGH);
  delayMicroseconds(10);
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, INPUT_PULLUP);
}

// Đọc điện áp mV đã hiệu chuẩn eFuse nhà máy kèm lọc trung vị cắt biên (Trimmed Mean)
float readMilliVoltsFiltered(int pin, int samples) {
  uint32_t buf[15];
  if (samples > 15) samples = 15;
  for (int i = 0; i < samples; i++) {
    buf[i] = analogReadMilliVolts(pin);
    delayMicroseconds(50);
  }
  for (int i = 0; i < samples - 1; i++) {
    for (int j = i + 1; j < samples; j++) {
      if (buf[i] > buf[j]) {
        uint32_t tmp = buf[i];
        buf[i] = buf[j];
        buf[j] = tmp;
      }
    }
  }
  uint32_t sum = 0;
  int count = 0;
  int trim = (samples >= 7) ? 2 : 0;
  for (int i = trim; i < samples - trim; i++) {
    sum += buf[i];
    count++;
  }
  return (float)sum / (float)max(1, count);
}

// Kiểm tra trở kháng và phân biệt chính xác 100% giữa CHÂN HỞ MẠCH (CHƯA CẮM) và CẢM BIẾN THẬT:
// - Cảm biến TDS khi để khô ngoài không khí hoặc trong nước siêu tinh khiết có điện áp cực thấp (0..15mV).
//   Nếu kiểm tra bằng trở xả thông thường sẽ bị nhầm là hở mạch -> Báo "CHƯA CẮM" giả tạo!
// - Bằng phương pháp xung trở kéo tích cực (Active Impedance Test):
//   + Khi chân hở mạch (không cắm dây): Điện dung ký sinh chỉ ~10pF, khi bật trở kéo Pull-up 45k áp vọt ngay lên >2000mV.
//   + Khi cắm cảm biến thật (TDS, pH, ACS, Pin, NTU): Trở kháng ngõ ra của Op-amp hoặc cầu phân áp rất thấp,
//     giữ điện áp ổn định (độ lệch < 350mV), lập tức nhận diện là ĐÃ CẮM!
//   + Sau khi kiểm tra, tắt toàn bộ trở kéo (High-Z) để đảm bảo độ chính xác đo lường tuyệt đối 100%.
bool readAdcWithFloatingCheck(int pin, float &outMv, AdcDiag *dg) {
  gpio_num_t gpin = (gpio_num_t)pin;
  int8_t chIdx = digitalPinToAnalogChannel(pin);
  adc1_channel_t ch = (adc1_channel_t)((chIdx >= 0) ? chIdx : 0);

  // 1. Luôn ngắt mọi trở kéo nội ở trạng thái bình thường để đo High-Z trung thực 100%
  adcAttachPin(pin);
  rtc_gpio_pullup_dis(gpin);
  rtc_gpio_pulldown_dis(gpin);
  gpio_pullup_dis(gpin);
  gpio_pulldown_dis(gpin);
  delayMicroseconds(150);

  // Đọc bỏ 2 mẫu mồi (Dummy Reads) để xả sạch điện tích dư trên tụ S&H của SAR ADC1 từ kênh trước (chống nhảy số chéo kênh!)
  (void)analogReadMilliVolts(pin);
  delayMicroseconds(80);
  (void)analogReadMilliVolts(pin);
  delayMicroseconds(80);

  // Đo 12 mẫu High-Z tự nhiên kèm loại bỏ 3 mẫu thấp nhất + 3 mẫu cao nhất (Trimmed Mean 6 mẫu giữa, Fix #P5 chống nhiễu xung Boost)
  uint32_t buf[12];
  for (int i = 0; i < 12; i++) {
    buf[i] = analogReadMilliVolts(pin);
    delayMicroseconds(120);
  }
  uint16_t raw_hz = (chIdx >= 0) ? (uint16_t)adc1_get_raw(ch) : (uint16_t)analogRead(pin);

  for (int i = 0; i < 11; i++) {
    for (int j = i + 1; j < 12; j++) {
      if (buf[i] > buf[j]) {
        uint32_t tmp = buf[i]; buf[i] = buf[j]; buf[j] = tmp;
      }
    }
  }
  uint32_t sum = 0;
  for (int i = 3; i < 9; i++) sum += buf[i];
  float natMv = (float)sum / 6.0f;
  uint32_t trimmedSpan = buf[8] - buf[3];

  // 2. Kiểm tra trở kháng xung siêu ngắn mỗi 500ms/kênh (Fix #P5: tránh phóng/nạp liên tục lên tụ lọc RC)
  unsigned long nowMs = millis();
  bool runProbe = (dg == nullptr) || (dg->lastImpedanceTestMs == 0) || (nowMs - dg->lastImpedanceTestMs >= 500UL);
  uint16_t raw_pu = raw_hz;
  uint16_t raw_pd = raw_hz;
  uint16_t probeSwing = dg ? dg->swing : 0;
  bool isConnected = dg ? dg->lastImpedanceOk : true;
  uint8_t fault = ADC_OK;

  if (runProbe && chIdx >= 0) {
    rtc_gpio_pullup_en(gpin);
    gpio_pullup_en(gpin);
    delayMicroseconds(45);
    raw_pu = (uint16_t)adc1_get_raw(ch);
    rtc_gpio_pullup_dis(gpin);
    gpio_pullup_dis(gpin);

    rtc_gpio_pulldown_en(gpin);
    gpio_pulldown_en(gpin);
    delayMicroseconds(45);
    raw_pd = (uint16_t)adc1_get_raw(ch);
    rtc_gpio_pulldown_dis(gpin);
    gpio_pulldown_dis(gpin);
    delayMicroseconds(80);

    uint16_t rawSwing = (raw_pu > raw_pd) ? (raw_pu - raw_pd) : 0;
    probeSwing = (uint16_t)((rawSwing * 3100UL) / 4095UL);
    isConnected = true;

    if (natMv < 90.0f && raw_pu >= 2200) {
      isConnected = false;
      fault = ADC_OPEN;
    } else if (natMv >= 3050.0f && raw_pd < 800) {
      isConnected = false;
      fault = ADC_OPEN;
    } else if (raw_pu >= 3400 && raw_pd <= 600 && probeSwing >= 1800) {
      isConnected = false;
      fault = ADC_OPEN;
    }
    if (dg) {
      dg->lastImpedanceTestMs = nowMs;
      dg->lastImpedanceOk     = isConnected;
    }
  } else if (!isConnected && natMv >= 220.0f && natMv <= 2950.0f) {
    // Nếu điện áp ổn định trong dải đo hợp lệ thì kích kiểm tra lại ngay ở chu kỳ sau
    if (dg) dg->lastImpedanceTestMs = 0;
  }

  if (isConnected) {
    if (natMv >= 3060.0f || raw_hz >= 4040) {
      fault = ADC_SATURATED;
    } else if (trimmedSpan > 280) {
      fault = ADC_NOISY;
    }
  } else {
    fault = ADC_OPEN;
  }

  if (dg) {
    dg->mv    = (uint16_t)natMv;
    dg->swing = probeSwing;
    dg->span  = (uint16_t)trimmedSpan;
    dg->raw   = raw_hz;
    dg->fault = fault;
  }

  if (!isConnected) {
    outMv = 0.0f;
    return false;
  }

  outMv = natMv;
  return true;
}

// Bộ lọc cửa sổ trượt 8 mẫu có trễ chống nhấp nháy ĐÃ CẮM <-> CHƯA CẮM:
// Chuyển sang ĐÃ CẮM khi >= 5/8 mẫu OK, chuyển về CHƯA CẮM khi <= 2/8 mẫu OK.
bool updateAdcPresence(AdcDiag &d, bool sampleOk) {
  d.hist = ((d.hist << 1) | (sampleOk ? 1 : 0)) & 0xFF;
  int okCnt = __builtin_popcount(d.hist);
  if (!d.valid && okCnt >= 5)      d.valid = true;
  else if (d.valid && okCnt <= 2)  d.valid = false;
  return d.valid;
}

const char* adcStateText(const AdcDiag &d) {
  if (d.valid) return "OK";
  if (d.fault == ADC_NOISY) return "NHIEU";
  if (d.fault == ADC_SATURATED) return "VUOT_DAI_ADC";
  return "CHUA_CAM";
}

struct WaterProfileBlob {
  uint32_t         magic;
  WaterLayerSample layers[3];
};
static const uint32_t PRF_BLOB_MAGIC = 0x50524631UL;

void saveWaterLayerSample(WaterLayerSample &slot, const char* nvsKeyPrefix) {
  (void)nvsKeyPrefix;
  portENTER_CRITICAL(&dataMux);
  slot.ph    = valPH;
  slot.tds   = valTDS;
  slot.ntu   = valNTU;
  slot.temp  = valTemp;
  slot.doMgL = valDO;
  slot.valid = true;
  portEXIT_CRITICAL(&dataMux);
}

void saveWaterProfileBlobToNvs() {
  WaterProfileBlob blob;
  blob.magic = PRF_BLOB_MAGIC;
  portENTER_CRITICAL(&dataMux);
  blob.layers[0] = layerSurface;
  blob.layers[1] = layerMiddle;
  blob.layers[2] = layerBottom;
  portEXIT_CRITICAL(&dataMux);
  nvsPrefs.putBytes("prf_blob", &blob, sizeof(blob));
}

// Nạp lại 1 tầng nước đã lưu trong NVS. Chỉ coi là hợp lệ khi có đủ khóa "_ok" và "_ph".
// Tuyệt đối không tạo số liệu ảo nếu người dùng chưa từng đo.
bool loadWaterLayerSample(WaterLayerSample &slot, const char* nvsKeyPrefix) {
  char k[16];
  snprintf(k, sizeof(k), "%s_ok", nvsKeyPrefix);
  if (!nvsPrefs.getBool(k, false)) {
    slot = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};
    return false;
  }
  snprintf(k, sizeof(k), "%s_ph", nvsKeyPrefix);  slot.ph    = nvsPrefs.getFloat(k, 0.0f);
  snprintf(k, sizeof(k), "%s_tds", nvsKeyPrefix); slot.tds   = nvsPrefs.getFloat(k, 0.0f);
  snprintf(k, sizeof(k), "%s_ntu", nvsKeyPrefix); slot.ntu   = nvsPrefs.getFloat(k, 0.0f);
  snprintf(k, sizeof(k), "%s_tmp", nvsKeyPrefix); slot.temp  = nvsPrefs.getFloat(k, 0.0f);
  snprintf(k, sizeof(k), "%s_do", nvsKeyPrefix);  slot.doMgL = nvsPrefs.getFloat(k, 0.0f);
  if (!isfinite(slot.ph)) slot.ph = 0.0f;
  if (!isfinite(slot.tds)) slot.tds = 0.0f;
  if (!isfinite(slot.ntu)) slot.ntu = 0.0f;
  if (!isfinite(slot.temp)) slot.temp = 0.0f;
  if (!isfinite(slot.doMgL)) slot.doMgL = 0.0f;
  slot.valid = (slot.ph > 0.0f || slot.tds > 0.0f || slot.ntu > 0.0f || slot.temp > 0.0f);
  return slot.valid;
}

void loadWaterProfileBlobFromNvs() {
  WaterProfileBlob blob;
  memset(&blob, 0, sizeof(blob));
  if (nvsPrefs.isKey("prf_blob") &&
      nvsPrefs.getBytes("prf_blob", &blob, sizeof(blob)) == sizeof(blob) &&
      blob.magic == PRF_BLOB_MAGIC) {
    for (int i = 0; i < 3; i++) {
      if (!isfinite(blob.layers[i].ph)) blob.layers[i].ph = 0.0f;
      if (!isfinite(blob.layers[i].tds)) blob.layers[i].tds = 0.0f;
      if (!isfinite(blob.layers[i].ntu)) blob.layers[i].ntu = 0.0f;
      if (!isfinite(blob.layers[i].temp)) blob.layers[i].temp = 0.0f;
      if (!isfinite(blob.layers[i].doMgL)) blob.layers[i].doMgL = 0.0f;
    }
    layerSurface = blob.layers[0];
    layerMiddle  = blob.layers[1];
    layerBottom  = blob.layers[2];
    return;
  }
  loadWaterLayerSample(layerSurface, "l1");
  loadWaterLayerSample(layerMiddle,  "l2");
  loadWaterLayerSample(layerBottom,  "l3");
}


bool wakeMPU6050At(uint8_t addr, uint8_t* outWhoAmI) {
  Wire.beginTransmission(addr);
  if (Wire.endTransmission(true) != 0) return false;

  Wire.beginTransmission(addr);
  Wire.write(0x75);
  if (Wire.endTransmission(true) != 0) return false;
  if (Wire.requestFrom(addr, (size_t)1, true) != 1) return false;
  uint8_t who = Wire.read();
  if (who == 0x00 || who == 0xFF) return false;
  if (outWhoAmI) *outWhoAmI = who;

  Wire.beginTransmission(addr);
  Wire.write(0x6B);
  Wire.write(0x00);
  if (Wire.endTransmission(true) != 0) return false;

  Wire.beginTransmission(addr);
  Wire.write(0x1A);
  Wire.write(0x03);
  Wire.endTransmission(true);

  Wire.beginTransmission(addr);
  Wire.write(0x1B);
  Wire.write(0x00);
  Wire.endTransmission(true);

  Wire.beginTransmission(addr);
  Wire.write(0x1C);
  Wire.write(0x00);
  Wire.endTransmission(true);
  return true;
}

void autoDetectAndInitCompass();

void scanAndRecoverI2C(bool fullBootScan) {
  // CHỈ dùng cặp chân I2C chuyên dụng (GPIO 1 SDA, GPIO 2 SCL).
  // Trong runtime (!fullBootScan), không gọi Wire.end() để tránh ngắt giao dịch MS5837/GY271/ADS1115;
  // chỉ kích xung 9 clock khi đường SDA đang bị kẹt mức LOW.
  uint8_t testAddrs[2] = {0x68, 0x69};
  if (fullBootScan) {
    Wire.end();
    pinMode(I2C_SDA_PIN, INPUT_PULLUP);
    pinMode(I2C_SCL_PIN, INPUT_PULLUP);
    delayMicroseconds(200);
    if (digitalRead(I2C_SDA_PIN) == LOW) {
      recoverI2CBus9Clocks(I2C_SDA_PIN, I2C_SCL_PIN);
    }
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
    Wire.setTimeOut(15);
  } else if (digitalRead(I2C_SDA_PIN) == LOW) {
    recoverI2CBus9Clocks(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
    Wire.setTimeOut(15);
  }

  for (int i = 0; i < 2; i++) {
    uint8_t who = 0;
    if (wakeMPU6050At(testAddrs[i], &who)) {
      hasMPU6050    = true;
      mpuAddr       = testAddrs[i];
      curSdaPin     = I2C_SDA_PIN;
      curSclPin     = I2C_SCL_PIN;
      lastMpuReadUs = micros();
      Serial.printf("[USV-I2C] TIM THAY MPU6050 (WHO_AM_I=0x%02X) tai 0x%02X tren SDA=%d, SCL=%d!\n",
                    who, mpuAddr, curSdaPin, curSclPin);
      break;
    }
  }

  if (fullBootScan) {
    autoDetectAndInitCompass();
    autoDetectThermalCamera();
  }
}

static uint8_t amg8833Addr = 0;

static bool initAmg8833At(uint8_t addr) {
  Wire.beginTransmission(addr);
  if (Wire.endTransmission(true) != 0) return false;

  // Power control: Normal mode (0x00 = 0x00) & Frame rate: 10 FPS (0x02 = 0x00)
  Wire.beginTransmission(addr);
  Wire.write(0x00);
  Wire.write(0x00);
  if (Wire.endTransmission(true) != 0) return false;

  Wire.beginTransmission(addr);
  Wire.write(0x02);
  Wire.write(0x00);
  if (Wire.endTransmission(true) != 0) return false;

  delay(2);
  // Read thermistor register (0x0E..0x0F) to verify real AMG8833 response
  Wire.beginTransmission(addr);
  Wire.write(0x0E);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (size_t)2, true) != 2) return false;
  uint8_t lo = Wire.read();
  uint8_t hi = Wire.read();
  if (lo == 0xFF && hi == 0xFF) return false;
  return true;
}

void autoDetectThermalCamera() {
  hasThermalCam     = false;
  thermalSensorKind = 0;
  amg8833Addr       = 0;

  if (!(hasMPU6050 && mpuAddr == AMG8833_I2C_ADDR)) {
    if (initAmg8833At(AMG8833_I2C_ADDR)) {
      amg8833Addr       = AMG8833_I2C_ADDR;
      hasThermalCam     = true;
      thermalSensorKind = 1;
      Serial.printf("[USV-THERMAL] Phat hien Camera nhiet AMG8833 8x8 tai 0x%02X (10FPS)!\n", amg8833Addr);
      return;
    }
  }
  if (!hasMPU6050) {
    if (initAmg8833At(AMG8833_ALT_I2C_ADDR)) {
      amg8833Addr       = AMG8833_ALT_I2C_ADDR;
      hasThermalCam     = true;
      thermalSensorKind = 1;
      Serial.printf("[USV-THERMAL] Phat hien Camera nhiet AMG8833 8x8 tai 0x%02X (10FPS)!\n", amg8833Addr);
      return;
    }
  }
  Wire.beginTransmission(MLX90640_I2C_ADDR);
  if (Wire.endTransmission(true) == 0) {
    hasThermalCam     = true;
    thermalSensorKind = 2;
    Serial.println(F("[USV-THERMAL] Phat hien Camera nhiet MLX90640 tai 0x33!"));
  }
}

void updateThermalCamera() {
  static unsigned long lastThermalReadMs = 0;
  static uint8_t thermalErrCnt = 0;
  unsigned long now = millis();
  if (now - lastThermalReadMs < 250UL) return;
  lastThermalReadMs = now;

  if (!hasThermalCam || thermalSensorKind != 1 || amg8833Addr == 0) return;

  float grid[64];
  float tMin = 999.0f;
  float tMax = -999.0f;
  float tSum = 0.0f;
  uint8_t hotCnt = 0;

  for (uint8_t chunk = 0; chunk < 4; chunk++) {
    uint8_t reg = (uint8_t)(0x80 + chunk * 32);
    Wire.beginTransmission(amg8833Addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(amg8833Addr, (size_t)32, true) != 32) {
      if (++thermalErrCnt >= 5) {
        thermalErrCnt = 0;
        hasThermalCam     = false;
        thermalSensorKind = 0;
        amg8833Addr       = 0;
        portENTER_CRITICAL(&dataMux);
        thermalMinC = 0.0f;
        thermalMaxC = 0.0f;
        thermalAvgC = 0.0f;
        thermalHotspotPct = 0;
        memset(thermalGrid8x8, 0, sizeof(thermalGrid8x8));
        portEXIT_CRITICAL(&dataMux);
      }
      return;
    }
    for (uint8_t p = 0; p < 16; p++) {
      uint8_t lo = Wire.read();
      uint8_t hi = Wire.read();
      uint16_t raw12 = ((uint16_t)hi << 8) | lo;
      int16_t s12 = (raw12 & 0x0800U) ? (int16_t)(raw12 | 0xF000U) : (int16_t)(raw12 & 0x0FFFU);
      float c = (float)s12 * 0.25f;
      uint8_t idx = (uint8_t)(chunk * 16 + p);
      grid[idx] = c;
      if (c < tMin) tMin = c;
      if (c > tMax) tMax = c;
      tSum += c;
      if (c >= 31.5f && c <= 42.5f) hotCnt++;
    }
  }

  thermalErrCnt = 0;
  float tAvg = tSum / 64.0f;
  uint8_t hpPct = (uint8_t)((hotCnt * 100U) / 64U);
  portENTER_CRITICAL(&dataMux);
  thermalMinC       = tMin;
  thermalMaxC       = tMax;
  thermalAvgC       = tAvg;
  thermalHotspotPct = hpPct;
  memcpy(thermalGrid8x8, grid, sizeof(grid));
  portEXIT_CRITICAL(&dataMux);
}

// Chẩn đoán từng linh kiện phần cứng thực tế 100% (11 bit độc lập - Tuyệt đối không gộp ảo!)
void autoDetectAndInitCompass() {
  if (digitalRead(I2C_SDA_PIN) == LOW) {
    recoverI2CBus9Clocks(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
    Wire.setTimeOut(20);
  }
  // 1. Thu do QMC5883L (0x0D)
  Wire.beginTransmission(0x0D);
  if (Wire.endTransmission(true) == 0) {
    gy271Addr = 0x0D;
    Wire.beginTransmission(0x0D); Wire.write(0x0B); Wire.write(0x01); Wire.endTransmission(true);
    Wire.beginTransmission(0x0D); Wire.write(0x09); Wire.write(0x1D);
    if (Wire.endTransmission(true) == 0) {
      hasGY271 = true;
      Serial.println(F("[USV-COMPASS] Phat hien va khoi tao thanh cong QMC5883L (0x0D)!"));
      return;
    }
  }
  // 2. Thu do HMC5883L (0x1E)
  Wire.beginTransmission(0x1E);
  if (Wire.endTransmission(true) == 0) {
    gy271Addr = 0x1E;
    Wire.beginTransmission(0x1E); Wire.write(0x00); Wire.write(0x70); Wire.endTransmission(true);
    Wire.beginTransmission(0x1E); Wire.write(0x01); Wire.write(0xA0); Wire.endTransmission(true);
    Wire.beginTransmission(0x1E); Wire.write(0x02); Wire.write(0x00);
    if (Wire.endTransmission(true) == 0) {
      hasGY271 = true;
      Serial.println(F("[USV-COMPASS] Phat hien va khoi tao thanh cong HMC5883L (0x1E)!"));
      return;
    }
  }
}

void updateHardwareSelfDiagnosis() {
  uint16_t mask = 0;
  if (ds18b20Valid)   mask |= HW_OK_DS18B20; // Bit 0: DS18B20 (GPIO 6)
  if (phValid)        mask |= HW_OK_PH;      // Bit 1: Cảm biến pH (GPIO 7)
  if (tdsValid)       mask |= HW_OK_TDS;     // Bit 2: Cảm biến TDS (GPIO 4)
  if (ntuValid)       mask |= HW_OK_NTU;     // Bit 3: Cảm biến Độ đục NTU (GPIO 5)
  if (acs712Valid)    mask |= HW_OK_ACS712;  // Bit 4: Cảm biến dòng ACS712 (GPIO 8)
  if (batValid)       mask |= HW_OK_BAT3S;   // Bit 5: Đo áp Pin (GPIO 3)
  if (hasMPU6050)     mask |= HW_OK_MPU6050; // Bit 6: MPU6050 (I2C 0x68)
  if (hasGY271)       mask |= HW_OK_GY271;   // Bit 7: La bàn số GY-271 (I2C 0x0D)
  if (loraReady)      mask |= HW_OK_LORA;    // Bit 8: LoRa Ra-02 (SPI NSS=15)
  if (simModemOnline) mask |= HW_OK_SIM4G;   // Bit 9: SIM 4G A7680C (UART2)
  if (hasGPS)         mask |= HW_OK_GPS;     // Bit 10: GPS NEO-6M (UART1)
  if (distValid)      mask |= HW_OK_DIST;    // Bit 11: Cảm biến khoảng cách (JSN-SR04T/VL53L0X)
  if (hasInaSolar || solarChargingActive) mask |= HW_OK_SOLAR; // Bit 12: Pin Mặt Trời Solar
  if (hasInaBoost || boostHealthy)        mask |= HW_OK_BOOST; // Bit 13: Mạch Tăng Áp Boost
  hwHealthMask = mask;

  // Mặt nạ kênh ADC lỗi bão hòa kẹp trần (CHỈ KHI CẢM BIẾN ĐANG CẮM mà bị bão hòa vượt ngưỡng thực)
  uint16_t afMask = 0;
  if (phValid && diagPH.fault == ADC_SATURATED && (diagPH.raw >= 4093 || valPH < 3.5f || valPH > 11.5f)) afMask |= HW_OK_PH;
  if (tdsValid && diagTDS.fault == ADC_SATURATED) afMask |= HW_OK_TDS;
  if (ntuValid && diagNTU.fault == ADC_SATURATED) afMask |= HW_OK_NTU;
  if (acs712Valid && diagACS.fault == ADC_SATURATED) afMask |= HW_OK_ACS712;
  if (batValid && valVolt3S > 14.8f && diagBAT.fault == ADC_SATURATED) afMask |= HW_OK_BAT3S;
  adcFaultMask = afMask;

  // Định kỳ 5 giây in báo cáo chi tiết từng linh kiện ĐÃ CẮM và CHƯA CẮM ra Serial
  if (millis() - lastDiagPrintMs >= 5000) {
    lastDiagPrintMs = millis();
    Serial.printf("[USV-HW-CHECK] Mask=0x%04X | DS18B20:%s | pH:%s | TDS:%s | NTU:%s | ACS712:%s | PIN:%s(%.2fV) | MPU:%s | GY:%s | LoRa:%s | SIM:%s | GPS:%s | DIST:%s(F:%.0f/L:%.0f/R:%.0fcm) | SOLAR:%s(%.1fV/%.1fW) | BOOST:%s(%.1fV)\n",
                  (unsigned int)mask,
                  ds18b20Valid   ? "OK" : "CHUA_CAM",
                  phValid        ? "OK" : "CHUA_CAM",
                  tdsValid       ? "OK" : "CHUA_CAM",
                  ntuValid       ? "OK" : "CHUA_CAM",
                  acs712Valid    ? "OK" : "CHUA_CAM",
                  batValid       ? "OK" : "CHUA_CAM", valVolt3S,
                  hasMPU6050     ? "OK" : "CHUA_CAM",
                  hasGY271       ? "OK" : "CHUA_CAM",
                  loraReady      ? "OK" : "LOI",
                  simModemOnline ? "OK" : "CHUA_CAM",
                  hasGPS         ? "OK" : "CHUA_CAM",
                  distValid      ? "OK" : "CHUA_CAM", valDistFrontCm, valDistLeftCm, valDistRightCm,
                  (mask & HW_OK_SOLAR) ? "OK" : "OFF", valSolarVolt, valSolarWatt,
                  (mask & HW_OK_BOOST) ? "OK" : "CHUA_CAM", valBoostVolt);
    // Số liệu thô từng chân ADC để kiểm chứng (mV trung vị / dp=PU_PD / độ lệch thử kéo sw / raw 12-bit / số mẫu OK trong 8)
    Serial.printf("[USV-ADC-DIAG] pH(G7):%umV dp%02u sw%u raw%u ok%d/8 | TDS(G4):%umV dp%02u sw%u raw%u ok%d/8 | NTU(G5):%umV dp%02u sw%u raw%u ok%d/8 | ACS(G8):%umV dp%02u sw%u raw%u ok%d/8 | BAT(G3):%umV dp%02u sw%u raw%u ok%d/8 x%.3f\n",
                  diagPH.mv,  diagPH.span,  diagPH.swing,  diagPH.raw,  __builtin_popcount(diagPH.hist),
                  diagTDS.mv, diagTDS.span, diagTDS.swing, diagTDS.raw, __builtin_popcount(diagTDS.hist),
                  diagNTU.mv, diagNTU.span, diagNTU.swing, diagNTU.raw, __builtin_popcount(diagNTU.hist),
                  diagACS.mv, diagACS.span, diagACS.swing, diagACS.raw, __builtin_popcount(diagACS.hist),
                  diagBAT.mv, diagBAT.span, diagBAT.swing, diagBAT.raw, __builtin_popcount(diagBAT.hist),
                  batDividerRatio);
    if (phValid && diagPH.mv >= 3050) {
      Serial.printf("[USV-PH-DIAG] Cam bien pH (GPIO 7) DA KET NOI (%umV, Vref7=%.2fV -> pH=%.2f). Neu den do thu 2 tren mach PH-4502C dang sang (ap Po > 3.08V), hay xoay nhe bien tro xanh sat giac BNC nguoc chieu kim dong ho ~3-5 vong de ha Po ve ~2500mV!\n",
                    diagPH.mv, phRefVolt7, valPH);
    } else if (phValid && diagPH.mv >= 120 && diagPH.mv < 2200) {
      Serial.printf("[USV-PH-DIAG] Cam bien pH (GPIO 7) dang o Po=%umV -> pH=%.2f (Chua cam dau do BNC hoac can chinh bien tro xanh sat giac BNC ve ~2500mV trong dung dich chuan pH 7.0).\n",
                    diagPH.mv, valPH);
    }
    Serial.printf("[USV-PH-DRIFT] Neutral=%.2f V7=%.3fV Init=%.3fV Drift=%.1fmV (%s) | AcidSlp=%.4f AlkSlp=%.4f | RF_auth_fail=%lu\n",
                  phRefNeutralVal, phRefVolt7, phRefVolt7Init, phDriftMv, phDriftWarning ? "WARN" : "OK",
                  phSlopeVPerUnit, phSlopeAlk, (unsigned long)rfAuthFailCount);
    if (hasMPU6050) {
      const char* mountLabel = "BI_NGHIENG";
      if (mpuAzG >= 0.85f) {
        mountLabel = "NAM_NGANG_CHUAN";
      } else if (mpuAzG <= -0.50f) {
        mountLabel = "LAT_NGUOC_Z";
      } else if (fabsf(mpuAxG) >= 0.70f || fabsf(mpuAyG) >= 0.70f) {
        mountLabel = "DAT_DUNG_CAN_XOAY_NGANG";
      }
      Serial.printf("[USV-MPU-DIAG] G=(%+.2f,%+.2f,%+.2f)g | Raw=(R:%+.1f,P:%+.1f) | Ofs=(%+.1f,%+.1f) | Final=(R:%+.1f,P:%+.1f) | Tilt=%.1fd | Mount=%s\n",
                    mpuAxG, mpuAyG, mpuAzG, rawRollUncomp, rawPitchUncomp,
                    rollTareOffset, pitchTareOffset, valRoll, valPitch, mpuTiltDeg, mountLabel);
    }
    if (!distFrontValid || !distLeftValid || !distRightValid) {
      int rLvl = (sonarCh[SONAR_RIGHT].echoPin >= 0) ? digitalRead(sonarCh[SONAR_RIGHT].echoPin) : -1;
      Serial.printf("[USV-DIST-DIAG] TRIG=%d | F(G%d):%d/%lu/%.0f | L(G%d):%d/%lu/%.0f | R(G%d):%d/%lu/%.0f | TFmini=%d(%.0f) | VL53=%d\n",
                    PIN_DIST_TRIG,
                    (int)sonarCh[SONAR_FRONT].echoPin, digitalRead(sonarCh[SONAR_FRONT].echoPin),
                    (unsigned long)sonarCh[SONAR_FRONT].isrEdgeCnt, valDistFrontCm,
                    (int)sonarCh[SONAR_LEFT].echoPin, digitalRead(sonarCh[SONAR_LEFT].echoPin),
                    (unsigned long)sonarCh[SONAR_LEFT].isrEdgeCnt, valDistLeftCm,
                    (int)sonarCh[SONAR_RIGHT].echoPin, rLvl,
                    (unsigned long)sonarCh[SONAR_RIGHT].isrEdgeCnt, valDistRightCm,
                    (int)hasTFminiPlus, valLidarFrontCm, (int)hasVL53L0X);
    }
    if (ntuValid && diagNTU.mv < 50) {
      Serial.printf("[USV-NTU-DIAG] GPIO 5 = %umV (0V -> Khong bao ao 1200 NTU). Kiem tra cong tac gat A/D tren mach do duc phai o muc 'A' (Analog) va giac cam dau do quang!\n",
                    diagNTU.mv);
    }
    const char* batDiagTxt = "OK (DANG DO PIN CHUAN)";
    if (diagBAT.fault == ADC_SATURATED) batDiagTxt = "KEP TRAN ADC (>3.05V) -> Kiem tra: da cam qua mach chia ap chua? Chan '+' de trong chua? Day '-' da noi GND chua?";
    else if (!batValid) batDiagTxt = "CHUA CAM PIN (0V) -> Kiem tra: Pin da noi vao coc VCC/GND cua mach chia ap chua?";
    Serial.printf("[USV-BAT-DIAG] Pin GPIO 3: %umV (raw: %u) | He so: %.2f | %s\n",
                  diagBAT.mv, diagBAT.raw, batDividerRatio, batDiagTxt);
  }
}

void updateAllSensors() {
  unsigned long now = millis();

  // 1. Nhiệt độ nước DS18B20 BẤT ĐỒNG BỘ (GPIO 6) — Nếu không thấy cảm biến -> Báo CHƯA CẮM (0.0°C)
  if (now - lastTempReqTick >= 750) {
    float t = ds18b20.getTempCByIndex(0);
    if (t > -20.0f && t < 85.0f && t != DEVICE_DISCONNECTED_C) {
      valTemp      = ds18b20Valid ? (valTemp * 0.72f + t * 0.28f) : t;
      ds18b20Valid = true;
    } else {
      ds18b20Valid = false;
      valTemp      = 0.0f; // Không báo nhiệt độ ảo khi rút DS18B20!
    }
    ds18b20.requestTemperatures();
    lastTempReqTick = now;
  }

  // 2 & 3. LỊCH LUÂN PHIÊN CÁCH LY VÒNG ĐẤT pH <-> TDS (GROUND-LOOP ISOLATION SCHEDULER)
  // Tuyệt đối không cấp nguồn kích thích pH và TDS cùng lúc vào chung khối nước!
  // Chu kỳ: Phase 0 (Đo pH 800ms) -> Phase 1 (Nghỉ xả 150ms) -> Phase 2 (Đo TDS 600ms) -> Phase 3 (Nghỉ xả 150ms)
  static uint8_t muxPhase = 0;
  static unsigned long muxTickMs = 0;
  static float holdFiltPH = 0.0f, holdFiltTDS = 0.0f, holdFiltEC = 0.0f;
  static float holdMvPH = 0.0f, holdMvTDS = 0.0f;
  if (muxTickMs == 0) muxTickMs = now;
  unsigned long muxDur = (muxPhase == 0) ? 800UL : ((muxPhase == 2) ? 600UL : 150UL);
  if (now - muxTickMs >= muxDur) {
    muxTickMs = now;
    muxPhase = (uint8_t)((muxPhase + 1) % 4);
  }
  if (PIN_PH_PWR_EN >= 0)  digitalWrite(PIN_PH_PWR_EN,  (muxPhase == 0) ? HIGH : LOW);
  if (PIN_TDS_PWR_EN >= 0) digitalWrite(PIN_TDS_PWR_EN, (muxPhase == 2) ? HIGH : LOW);

  float mvPH = holdMvPH;
  float filtPH = holdFiltPH;
  if (muxPhase == 0 && (now - muxTickMs >= 100UL)) {
    float adsMv = 0.0f;
    bool phReadOk = false;
    if (hasADS1115 && readAds1115MilliVolts(0, adsMv)) {
      mvPH = max(0.0f, adsMv);
      phReadOk = (mvPH >= 120.0f);
      diagPH.mv = (uint16_t)mvPH;
      diagPH.fault = phReadOk ? ADC_OK : ADC_OPEN;
    } else {
      phReadOk = readAdcWithFloatingCheck(PIN_PH, mvPH, &diagPH);
    }
    phValid = updateAdcPresence(diagPH, phReadOk && mvPH >= 120.0f);
    if (phValid && mvPH >= 120.0f) {
      float vPH         = mvPH * 0.001f;
      lastRawPhVolt     = vPH;
      float acidSlope   = (phSlopeVPerUnit > 0.05f && phSlopeVPerUnit < 0.40f) ? phSlopeVPerUnit : 0.18f;
      float alkSlope    = (phSlopeAlk > 0.05f && phSlopeAlk < 0.40f) ? phSlopeAlk : acidSlope;
      float refNeutral  = (phRefNeutralVal >= 6.50f && phRefNeutralVal <= 7.20f) ? phRefNeutralVal : 6.86f;
      float activeSlope = (vPH >= phRefVolt7) ? acidSlope : alkSlope;
      float rawPH       = 0.0f;
      bool use3PtPh     = ph3PtCalReady && (phCalMv401 > 100.0f) && (phCalMv686 > 100.0f) && (phCalMv918 > 100.0f);
      if (use3PtPh) {
        float refTemp   = ds18b20Valid ? valTemp : 25.0f;
        rawPH           = constrain(evalPh3PointQuadraticNernst(mvPH, phCalMv401, phCalMv686, phCalMv918, refTemp, phCalTempC) + phCalibOffset, 0.0f, 14.0f);
        PhElectrodeHealth phH = diagnosePhElectrode(phCalMv401, phCalMv686, phCalMv918, refTemp);
        phElectrodeSlopePct = phH.slopePct;
        phZeroOffsetMv      = phH.zeroOffsetMv;
        if (phH.agingWarn) {
          phDriftWarning = true;
          static unsigned long lastPhHealthLogMs = 0;
          if (lastPhHealthLogMs == 0 || (now - lastPhHealthLogMs >= 10000UL)) {
            lastPhHealthLogMs = now;
            Serial.printf("[USV-PH-HEALTH] Dien cuc pH lao hoa! Slope=%.1f%%, ZeroOffset=%.1fmV\n",
                          phElectrodeSlopePct, phZeroOffsetMv);
          }
        }
      } else {
        rawPH = constrain(refNeutral + ((phRefVolt7 - vPH) / activeSlope) + phCalibOffset, 0.0f, 14.0f);
      }
      lastRawPhVal      = rawPH;
      filtPH            = kalmanPH.update(rawPH);
      filtPH            = rtcaPH.pushAndEvaluateAdaptive(filtPH, rtcaPhInst, rtcaPhCum, gpsSpeedKmph, abs(curMotor), rtcaPhStreak);
      holdMvPH          = mvPH;
    } else {
      kalmanPH.init = false;
      rtcaPH.reset();
      lastRawPhVal = 0.0f;
      filtPH = 0.0f;
    }
    holdFiltPH = filtPH;
  }

  float mvTDS = holdMvTDS;
  float filtTDS = holdFiltTDS;
  float filtEC  = holdFiltEC;
  if (muxPhase == 2 && (now - muxTickMs >= 100UL)) {
    float adsTdsMv = 0.0f;
    bool tdsReadOk = false;
    if (hasADS1115 && readAds1115MilliVolts(1, adsTdsMv)) {
      mvTDS = max(0.0f, adsTdsMv);
      tdsReadOk = true; // Tin cậy điện áp ADS1115 trực tiếp (kể cả nước sạch mV thấp)
      diagTDS.mv = (uint16_t)mvTDS;
      diagTDS.fault = ADC_OK;
    } else {
      tdsReadOk = readAdcWithFloatingCheck(PIN_TDS, mvTDS, &diagTDS);
    }
    tdsValid = updateAdcPresence(diagTDS, tdsReadOk);
    if (tdsValid) {
      bool tdsDryHum = (mvTDS < 190.0f && diagTDS.span >= 85);
      if (mvTDS >= 55.0f && !tdsDryHum) {
        float vTDS    = mvTDS * 0.001f;
        float refTemp = ds18b20Valid ? valTemp : 25.0f;
        float vComp   = vTDS / (1.0f + 0.02f * (refTemp - 25.0f));
        float rawTDS  = max(0.0f, (float)((133.42f * pow(vComp, 3) - 255.86f * pow(vComp, 2) + 857.39f * vComp) * 0.5f));
        rawTDS       *= constrain(tdsCalibFactor, 0.50f, 2.00f);
        lastRawTdsVal = rawTDS;
        filtTDS       = kalmanTDS.update(rawTDS);
        filtTDS       = rtcaTDS.pushAndEvaluateAdaptive(filtTDS, rtcaTdsInst, rtcaTdsCum, gpsSpeedKmph, abs(curMotor), 3);
      } else {
        lastRawTdsVal = 0.0f;
        filtTDS       = kalmanTDS.update(0.0f);
        if (filtTDS < 1.5f) filtTDS = 0.0f;
      }
      filtEC = calcECuScm(filtTDS);
    } else {
      kalmanTDS.init = false;
      rtcaTDS.reset();
      lastRawTdsVal = 0.0f;
      filtTDS = 0.0f;
      filtEC  = 0.0f;
    }
    holdMvTDS   = mvTDS;
    holdFiltTDS = filtTDS;
    holdFiltEC  = filtEC;
  }

  // 4. Cảm biến Độ đục NTU (GPIO 5 hoặc ADS1115 Kênh 2)
  float mvNTU = 0.0f;
  float adsNtuMv = 0.0f;
  bool ntuReadOk = false;
  if (hasADS1115 && readAds1115MilliVolts(2, adsNtuMv)) {
    mvNTU = max(0.0f, adsNtuMv);
    ntuReadOk = true; // Tin cậy ADS1115 trực tiếp, không rơi về chân ADC trôi nổi
    diagNTU.mv = (uint16_t)mvNTU;
    diagNTU.fault = ADC_OK;
  } else {
    ntuReadOk = readAdcWithFloatingCheck(PIN_TURBIDITY, mvNTU, &diagNTU);
  }
  ntuValid = updateAdcPresence(diagNTU, ntuReadOk);
  float filtNTU = 0.0f;
  if (ntuValid && mvNTU >= 50.0f) {
    float rawNTU = 0.0f;
    if (mvNTU >= 2250.0f) {
      rawNTU = (float)map((long)constrain(mvNTU, 2250.0f, 3084.0f), 3084, 2250, 0, 5) + ntuCalibOffset;
    } else {
      rawNTU = (float)map((long)constrain(mvNTU, 480.0f, 2250.0f), 2250, 480, 5, 1200) + ntuCalibOffset;
    }
    rawNTU        = max(0.0f, rawNTU);
    lastRawNtuVal = rawNTU;
    filtNTU       = kalmanNTU.update(rawNTU);
    filtNTU       = rtcaNTU.pushAndEvaluateAdaptive(filtNTU, rtcaNtuInst, rtcaNtuCum, gpsSpeedKmph, abs(curMotor), 3);
  } else {
    kalmanNTU.init = false;
    rtcaNTU.reset();
    lastRawNtuVal = 0.0f;
    filtNTU = 0.0f;
  }

  rtcaWaterAnomaly = rtcaPH.confirmed || rtcaTDS.confirmed || rtcaNTU.confirmed;
  static unsigned long lastRawRtcaLogMs = 0;
  if (rawRtcaLogEnabled && (now - lastRawRtcaLogMs >= 1000UL)) {
    lastRawRtcaLogMs = now;
    Serial.printf("RAW_RTCA,%lu,%.1f,%.3f,%.3f,%d,%.1f,%.1f,%.1f,%d,%.1f,%.1f,%.1f,%d,%u\n",
                  now,
                  mvPH, lastRawPhVal, filtPH, rtcaPH.confirmed ? 1 : 0,
                  mvTDS, lastRawTdsVal, filtTDS, rtcaTDS.confirmed ? 1 : 0,
                  mvNTU, lastRawNtuVal, filtNTU, rtcaNTU.confirmed ? 1 : 0,
                  (unsigned int)muxPhase);
  }
  // 5. Oxy hòa tan ảo (DO), VN-WQI & Phân hạng QCVN 08:2023/BTNMT (yêu cầu >= 2 cảm biến nước hoạt động)
  float calcDO = 0.0f;
  int   wqi    = 0;
  int waterAdcCnt = (phValid ? 1 : 0) + (tdsValid ? 1 : 0) + (ntuValid ? 1 : 0);
  if (waterAdcCnt >= 2) {
    calcDO = estimateVirtualDO(valTemp, filtTDS, filtPH, filtNTU);
    wqi    = calcWaterQualityIndex(filtPH, calcDO, filtTDS, filtNTU, valTemp);
    valQcvnGrade = calcQcvn08Grade(filtPH, calcDO, filtNTU, filtTDS);
  } else {
    valQcvnGrade = QCVN_UNRANKED;
  }

  // 6. Cảm biến dòng ACS712 20A (GPIO 8) — Hỗ trợ dòng có dấu (Âm = Sạc Solar, Dương = Xả tải) & chống trôi 0A (Fix #P3)
  float mvACS = 0.0f;
  bool acsSampleOk = readAdcWithFloatingCheck(PIN_ACS712, mvACS, &diagACS) && (mvACS >= 400.0f && mvACS <= 3150.0f);
  acs712Valid = updateAdcPresence(diagACS, acsSampleOk);
  static bool acsZeroInitDone = false;
  static int acsInitSamples = 0;
  static float acsInitSumMv = 0.0f;
  float filtAmp = 0.0f;
  float filtSignedAmp = 0.0f;
  if (acs712Valid) {
    if (acsSampleOk) {
      float vACS = mvACS * 0.001f;
      if (!acsZeroInitDone) {
        if (curMotor == 0 && winchMode == 0 && mvACS >= 1200.0f && mvACS <= 2700.0f) {
          acsInitSumMv += vACS;
          acsInitSamples++;
          if (acsInitSamples >= 20) {
            acsZeroVolt        = acsInitSumMv / 20.0f;
            acsNominalZeroVolt = acsZeroVolt;
            acsZeroInitDone    = true;
            kalmanAmp.reset(0.0f);
            Serial.printf("[USV-ACS] Da chot diem 0A on dinh: %.3f V (20 mau)\n", acsZeroVolt);
          }
        }
      } else {
        // Chỉ bù trôi điểm 0 rất nhẹ khi KHÔNG chạy động cơ VÀ KHÔNG đang sạc Solar (tránh học nhầm dòng nạp Solar thành 0A!)
        if (curMotor == 0 && winchMode == 0 && !solarChargingActive) {
          float nextZero = acsZeroVolt * 0.997f + vACS * 0.003f;
          acsZeroVolt = constrain(nextZero, acsNominalZeroVolt - 0.035f, acsNominalZeroVolt + 0.035f);
        }
      }
      // ACS712-20A cấp 5V: 100 mV/A, điểm 0 = 2.5V. Qua cầu chia 10k/20k (x2/3) -> 66.7 mV/A, điểm 0 ≈ 1.667V
      float signedAmp = (vACS - acsZeroVolt) / 0.0667f;
      float fSigned   = kalmanAmp.update(signedAmp);
      filtSignedAmp   = fSigned;
      filtAmp         = (fSigned > 0.0f) ? fSigned : 0.0f;
      float deadzone  = (curMotor == 0 && winchMode == 0) ? 0.45f : 0.12f;
      if (filtAmp < deadzone) filtAmp = 0.0f;
      if (fabsf(filtSignedAmp) < 0.12f) filtSignedAmp = 0.0f;
    } else {
      filtAmp       = valAmp;
      filtSignedAmp = valSignedAmp;
    }
  } else {
    acsZeroInitDone = false;
    acsInitSamples  = 0;
    acsInitSumMv    = 0.0f;
    kalmanAmp.init  = false;
    filtAmp         = 0.0f;
    filtSignedAmp   = 0.0f;
  }
  valSignedAmp = filtSignedAmp;

  // 7. Đo áp Pin Chính Xác tại GPIO 3 (Hỗ trợ Pin 1S: 2.8..4.35V | Pin 2S: 5.8..8.7V | Pin 3S: 9.0..13.2V)
  // Tuyệt đối không gán số ảo nếu chưa cắm Pin vào cảm biến hoặc chưa cắm dây GPIO 3!
  float mvBat = 0.0f;
  bool batAdcOk = readAdcWithFloatingCheck(PIN_BAT_3S, mvBat, &diagBAT);
  // ĐIỀU KIỆN PIN HỢP LỆ (Hỗ trợ cả Pin 1S, 2S, 3S qua cầu phân áp):
  // 1. Phải có điện áp thực tế >= 65mV (tránh nhầm với áp trôi nổi khi rút pin).
  // 2. Kể cả khi kẹp trần bão hòa (>3.07V khi pin đầy hoặc sạc), vẫn ghi nhận pin đang cắm và đo chính xác!
  bool batSampleOk = batAdcOk && (mvBat >= 65.0f);
  bool nextBatValid = updateAdcPresence(diagBAT, batSampleOk);
  bool doBatReset = false;
  float resetBatVal = 0.0f;
  float divRatioSnap = 4.30f;
  portENTER_CRITICAL(&dataMux);
  batValid = nextBatValid;
  divRatioSnap = batDividerRatio;
  if (reqKalmanBatReset) {
    doBatReset = true;
    resetBatVal = valVolt3S;
    reqKalmanBatReset = false;
  }
  portEXIT_CRITICAL(&dataMux);
  if (doBatReset) {
    kalmanBat.reset(resetBatVal);
  }
  float filtBat = 0.0f;
  if (nextBatValid) {
    lastRawBatPinV = mvBat * 0.001f;
    float rawBat   = lastRawBatPinV * divRatioSnap;
    filtBat        = kalmanBat.update(rawBat);
  } else {
    lastRawBatPinV = 0.0f;
    kalmanBat.init = false;
    filtBat        = 0.0f;
  }

  sensorsInitialized = true;

  // 8. Đọc 14 thanh ghi MPU6050 (Accel + Die Temp + Gyro) & Bộ lọc Bù 6 Trục (Complementary Filter)
  if (!hasMPU6050 && (now - lastI2cCheckTick >= 2500)) {
    lastI2cCheckTick = now;
    scanAndRecoverI2C();
  }

  float newRoll     = 0.0f;
  float newPitch    = 0.0f;
  float newMpuTemp  = 0.0f;
  float newHeading  = valHeading;
  float curGyroYawRate = 0.0f;

  if (hasMPU6050) {
    Wire.beginTransmission(mpuAddr);
    Wire.write(0x3B);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)mpuAddr, (size_t)14, true) == 14) {
      int16_t ax   = (Wire.read() << 8) | Wire.read();
      int16_t ay   = (Wire.read() << 8) | Wire.read();
      int16_t az   = (Wire.read() << 8) | Wire.read();
      int16_t tRaw = (Wire.read() << 8) | Wire.read();
      int16_t gx   = (Wire.read() << 8) | Wire.read();
      int16_t gy   = (Wire.read() << 8) | Wire.read();
      int16_t gz   = (Wire.read() << 8) | Wire.read();

      if (ax == 0 && ay == 0 && az == 0) {
        wakeMPU6050At(mpuAddr);
      } else {
        unsigned long nowUs = micros();
        float dt = (lastMpuReadUs > 0) ? ((nowUs - lastMpuReadUs) * 1e-6f) : 0.05f;
        lastMpuReadUs = nowUs;
        if (dt <= 0.0f || dt > 0.5f) dt = 0.05f;

        float dieTemp = ((float)tRaw / 340.0f) + 36.53f;
        if (dieTemp > 5.0f && dieTemp < 85.0f) {
          newMpuTemp = (valMpuTemp > 1.0f) ? (valMpuTemp * 0.8f + dieTemp * 0.2f) : dieTemp;
        }

        float axG  = (float)ax / 16384.0f;
        float ayG  = (float)ay / 16384.0f;
        float azG  = (float)az / 16384.0f;
        float gMag = sqrtf(axG * axG + ayG * ayG + azG * azG);
        mpuAxG = axG;
        mpuAyG = ayG;
        mpuAzG = azG;

        float accRoll  = atan2f(ayG, azG) * 57.29578f;
        float accPitch = atan2f(-axG, sqrtf(ayG * ayG + azG * azG)) * 57.29578f;
        mpuTiltDeg     = (gMag > 0.25f) ? (acosf(constrain(azG / gMag, -1.0f, 1.0f)) * 57.29578f) : 0.0f;

        float gyroRollRate  = ((float)gx - gyroBiasX) / 131.0f;
        float gyroPitchRate = ((float)gy - gyroBiasY) / 131.0f;
        // C5: MPU6050 Z-up quy ước CCW dương, đảo dấu để CW dương khớp La bàn & D-term PID (-kd * yawRate)
        float gyroYawRate   = -((float)gz - gyroBiasZ) / 131.0f;

        if (!imuBootTareDone) {
          imuWarmupSamples++;
          if (imuWarmupSamples == 1) {
            rawRollUncomp   = accRoll;
            rawPitchUncomp  = accPitch;
            gyroBiasSumX    = 0.0f;
            gyroBiasSumY    = 0.0f;
            gyroBiasSumZ    = 0.0f;
            imuBootRollSum  = 0.0f;
            imuBootPitchSum = 0.0f;
          }
          gyroBiasSumX    += (float)gx;
          gyroBiasSumY    += (float)gy;
          gyroBiasSumZ    += (float)gz;
          imuBootRollSum  += accRoll;
          imuBootPitchSum += accPitch;

          float dWarmR = wrapAngle180(accRoll - rawRollUncomp);
          rawRollUncomp = wrapAngle180(rawRollUncomp + 0.08f * dWarmR);
          rawPitchUncomp = 0.92f * rawPitchUncomp + 0.08f * accPitch;

          if (imuWarmupSamples >= 25) {
            gyroBiasX        = gyroBiasSumX / 25.0f;
            gyroBiasY        = gyroBiasSumY / 25.0f;
            gyroBiasZ        = gyroBiasSumZ / 25.0f;
            imuGyroCalibDone = true;
            imuBootTareDone  = true;

            float avgBootRoll  = imuBootRollSum / 25.0f;
            float avgBootPitch = imuBootPitchSum / 25.0f;
            rawRollUncomp      = avgBootRoll;
            rawPitchUncomp     = avgBootPitch;
            if (rollTareOffset == 0.0f && pitchTareOffset == 0.0f) {
              if (fabsf(avgBootRoll) <= 20.0f && fabsf(avgBootPitch) <= 20.0f && azG >= 0.85f) {
                rollTareOffset  = avgBootRoll;
                pitchTareOffset = avgBootPitch;
              }
            }
          }
        } else {
          float predRoll = rawRollUncomp + gyroRollRate * dt;
          float dRoll = wrapAngle180(accRoll - predRoll);
          rawRollUncomp = wrapAngle180(predRoll + 0.08f * dRoll);

          rawPitchUncomp = 0.92f * (rawPitchUncomp + gyroPitchRate * dt) + 0.08f * accPitch;
        }

        newRoll         = wrapAngle180(rawRollUncomp - rollTareOffset);
        newPitch        = constrain(rawPitchUncomp - pitchTareOffset, -90.0f, 90.0f);
        curGyroYawRate  = gyroYawRate;

        if (!hasGY271 && fabsf(gyroYawRate) > 0.35f) {
          newHeading = wrapAngle360(newHeading + gyroYawRate * dt);
        }
      }
    } else {
      hasMPU6050 = false;
    }
  }

  // 9. Đọc La bàn số GY-271 thực tế (Tự động hỗ trợ cả QMC5883L 0x0D & HMC5883L 0x1E)
  static unsigned long lastCompassCheckMs = 0;
  if (!hasGY271 && (now - lastCompassCheckMs >= 2000)) {
    lastCompassCheckMs = now;
    autoDetectAndInitCompass();
  }
  static unsigned long lastCompassReadUs = 0;
  if (hasGY271) {
    int16_t mx = 0, my = 0, mz = 0;
    bool magReadOk = false;

    Wire.beginTransmission(gy271Addr);
    if (gy271Addr == 0x0D) {
      Wire.write(0x00);
      if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)0x0D, (size_t)6, true) == 6) {
        mx = (int16_t)(Wire.read() | (Wire.read() << 8));
        my = (int16_t)(Wire.read() | (Wire.read() << 8));
        mz = (int16_t)(Wire.read() | (Wire.read() << 8));
        magReadOk = true;
      }
    } else {
      Wire.write(0x03);
      if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)0x1E, (size_t)6, true) == 6) {
        mx = (int16_t)((Wire.read() << 8) | Wire.read());
        mz = (int16_t)((Wire.read() << 8) | Wire.read());
        my = (int16_t)((Wire.read() << 8) | Wire.read());
        magReadOk = true;
      }
    }

    if (magReadOk && (mx != 0 || my != 0 || mz != 0)) {
      if (magAutoCalibActive) {
        if (!magCalHasSample) {
          magCalMinX = magCalMaxX = (float)mx;
          magCalMinY = magCalMaxY = (float)my;
          magCalMinZ = magCalMaxZ = (float)mz;
          magCalHasSample = true;
        } else {
          if ((float)mx < magCalMinX) magCalMinX = (float)mx;
          if ((float)mx > magCalMaxX) magCalMaxX = (float)mx;
          if ((float)my < magCalMinY) magCalMinY = (float)my;
          if ((float)my > magCalMaxY) magCalMaxY = (float)my;
          if ((float)mz < magCalMinZ) magCalMinZ = (float)mz;
          if ((float)mz > magCalMaxZ) magCalMaxZ = (float)mz;
        }
        // Theo dõi sự tương quan chiều xoay giữa La bàn dọc & Con quay MPU6050 để tự phát hiện lộn ngược chân (Pins UP/DOWN)
        if (hasMPU6050 && imuBootTareDone && fabsf(curGyroYawRate) > 8.0f) {
          float tbX = 0, tbY = 0, tbZ = 0;
          float mOx, mOy, mOz;
          portENTER_CRITICAL(&dataMux);
          mOx = magOffsetX; mOy = magOffsetY; mOz = magOffsetZ;
          portEXIT_CRITICAL(&dataMux);
          mapCompassSensorToBody((float)mx - mOx, (float)my - mOy, (float)mz - mOz,
                                 magMountMode, tbX, tbY, tbZ, magInvertDir);
          float curSpinDeg = atan2f(tbY, tbX) * 57.29578f;
          if (magPrevSpinDeg > -500.0f) {
            float dMag = wrapAngle180(curSpinDeg - magPrevSpinDeg);
            if (fabsf(dMag) < 45.0f) magSpinGyroCorr += dMag * curGyroYawRate;
          }
          magPrevSpinDeg = curSpinDeg;
        }
        if ((long)(now - magCalibEndMs) >= 0) {
          magAutoCalibActive = false;
          float sx = magCalMaxX - magCalMinX;
          float sy = magCalMaxY - magCalMinY;
          float sz = magCalMaxZ - magCalMinZ;
          if (max(sx, max(sy, sz)) > 120.0f) {
            float newOx = (magCalMaxX + magCalMinX) * 0.5f;
            float newOy = (magCalMaxY + magCalMinY) * 0.5f;
            float newOz = (magCalMaxZ + magCalMinZ) * 0.5f;
            float newSx = 1.0f, newSy = 1.0f, newSz = 1.0f;
            float avgHoriz = 1.0f;
            if (sz <= sx && sz <= sy) {
              magMountMode = MAG_MOUNT_FLAT;
              avgHoriz = (sx + sy) * 0.5f;
              newSx = constrain(avgHoriz / max(sx, 50.0f), 0.4f, 2.5f);
              newSy = constrain(avgHoriz / max(sy, 50.0f), 0.4f, 2.5f);
              newSz = 1.0f;
            } else if (sy <= sx && sy <= sz) {
              if (magMountMode != MAG_MOUNT_VERT_Z_RIGHT) magMountMode = MAG_MOUNT_VERT_Z_FWD;
              avgHoriz = (sx + sz) * 0.5f;
              newSx = constrain(avgHoriz / max(sx, 50.0f), 0.4f, 2.5f);
              newSz = constrain(avgHoriz / max(sz, 50.0f), 0.4f, 2.5f);
              newSy = 1.0f;
            } else {
              if (magMountMode != MAG_MOUNT_VERT_EDGE_SIDE) magMountMode = MAG_MOUNT_VERT_EDGE_FWD;
              avgHoriz = (sy + sz) * 0.5f;
              newSy = constrain(avgHoriz / max(sy, 50.0f), 0.4f, 2.5f);
              newSz = constrain(avgHoriz / max(sz, 50.0f), 0.4f, 2.5f);
              newSx = 1.0f;
            }
            if (magSpinGyroCorr < -35.0f) {
              magInvertDir = !magInvertDir;
              Serial.printf("[USV-COMPASS] Phat hien chieu xoay nguoc voi Gyro (corr=%.1f) -> Tu dong dao chieu Invert=%d!\n",
                            magSpinGyroCorr, (int)magInvertDir);
            }
            headingFilterInit = false;
            portENTER_CRITICAL(&dataMux);
            magOffsetX = newOx; magOffsetY = newOy; magOffsetZ = newOz;
            magScaleX  = newSx; magScaleY  = newSy; magScaleZ  = newSz;
            reqSaveNvsCalib = true;
            reqSirenPat   = SIREN_PAT_ACK;
            reqSirenDurMs = 0;
            reqSirenAuto  = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.printf("[USV-COMPASS] HOAN TAT QUAY 360°! Mode=%u Inv=%d | Ofs(%.1f,%.1f,%.1f) | Span(%.0f,%.0f,%.0f)\n",
                          (unsigned)magMountMode, (int)magInvertDir, newOx, newOy, newOz, sx, sy, sz);
          } else {
            Serial.println(F("[USV-COMPASS] Bien do tu truong qua nho khi quay -> Giu nguyen hieu chuan cu."));
          }
        }
      }

      unsigned long nowUs = micros();
      float dtMag = (lastCompassReadUs > 0) ? ((nowUs - lastCompassReadUs) * 1e-6f) : 0.05f;
      lastCompassReadUs = nowUs;
      if (dtMag <= 0.0f || dtMag > 0.5f) dtMag = 0.05f;

      // S-09: Hiệu chuẩn Hard-Iron & Soft-Iron, sau đó ánh xạ trục Theo Kiểu Đặt Dọc/Ngang + Invert -> Hệ Tọa Độ Thân Phao
      float mOx, mOy, mOz, mSx, mSy, mSz;
      portENTER_CRITICAL(&dataMux);
      mOx = magOffsetX; mOy = magOffsetY; mOz = magOffsetZ;
      mSx = magScaleX;  mSy = magScaleY;  mSz = magScaleZ;
      portEXIT_CRITICAL(&dataMux);
      float cmx = ((float)mx - mOx) * mSx;
      float cmy = ((float)my - mOy) * mSy;
      float cmz = ((float)mz - mOz) * mSz;
      float bx = 0.0f, by = 0.0f, bz = 0.0f;
      mapCompassSensorToBody(cmx, cmy, cmz, magMountMode, bx, by, bz, magInvertDir);

      float rawMagDeg = 0.0f;
      if (hasMPU6050 && imuBootTareDone) {
        // Bù nghiêng 3D bằng Roll & Pitch từ MPU6050 (Tilt Compensation) trên hệ trục Thân Phao (bx, by, bz)
        float phi   = newRoll  * 0.0174532925f;
        float theta = newPitch * 0.0174532925f;
        float sinP  = sinf(phi),   cosP = cosf(phi);
        float sinT  = sinf(theta), cosT = cosf(theta);

        float Xh = bx * cosT + by * sinP * sinT + bz * cosP * sinT;
        float Yh = by * cosP - bz * sinP;
        rawMagDeg = atan2f(Yh, Xh) * 57.29578f;
      } else {
        rawMagDeg = atan2f(by, bx) * 57.29578f;
      }
      lastRawMagAzimDeg = rawMagDeg;
      float h = wrapAngle360(rawMagDeg + magYawOffsetDeg);

      // Bộ lọc bù kết hợp (Complementary Fusion) giữa La bàn GY-271 & Con quay Gyro Yaw Rate
      if (!headingFilterInit) {
        newHeading = h;
        headingFilterInit = true;
      } else {
        float dH = wrapAngle180(h - newHeading);
        float gyroInteg = hasMPU6050 ? (curGyroYawRate * dtMag) : 0.0f;
        newHeading = wrapAngle360(newHeading + 0.15f * dH + gyroInteg);
      }
    }
  }

  // 11. Đọc Cảm biến áp suất thủy tĩnh MS5837 (I2C 0x76) & Encoder AS5600 (I2C 0x36)
  static unsigned long lastDepthSensorCheckMs = 0;
  if (!hasMS5837 && !hasAS5600 && (now - lastDepthSensorCheckMs >= 3000)) {
    lastDepthSensorCheckMs = now;
    autoDetectDepthSensors();
  }
  if (hasMS5837) {
    updateMS5837();
  }
  if (hasAS5600) {
    updateAS5600();
  }

  // 10. Đọc GPS NEO-6M tại UART1 (GPIO 17, 18) thực tế (Phân biệt rõ: Giao tiếp UART OK vs Có FIX vệ tinh)
  int maxGpsBytes = 256;
  while (Serial1.available() > 0 && maxGpsBytes-- > 0) {
    char c = (char)Serial1.read();
    lastGpsUartMs = now;
    hasGPS        = true; // Nhận được byte NMEA từ module -> Phần cứng GPS kết nối bình thường!
    if (gps.encode(c)) {
      if (gps.location.isValid() && gps.location.age() < 4000 && gps.satellites.value() >= 4) {
        double rawLat = gps.location.lat();
        double rawLng = gps.location.lng();
        // S-07: Bộ lọc vị trí GPS Median-3 + EMA (alpha = 0.25) chống nhảy tọa độ 2..5m khi giữ Neo Ảo DP
        static double latHist[3] = {0.0, 0.0, 0.0};
        static double lngHist[3] = {0.0, 0.0, 0.0};
        static uint8_t gpsHistCnt = 0;
        latHist[0] = latHist[1]; latHist[1] = latHist[2]; latHist[2] = rawLat;
        lngHist[0] = lngHist[1]; lngHist[1] = lngHist[2]; lngHist[2] = rawLng;
        if (gpsHistCnt < 3) gpsHistCnt++;
        double medLat = rawLat, medLng = rawLng;
        if (gpsHistCnt >= 3) {
          double a = latHist[0], b = latHist[1], c0 = latHist[2];
          medLat = max(min(a, b), min(max(a, b), c0));
          double x = lngHist[0], y = lngHist[1], z = lngHist[2];
          medLng = max(min(x, y), min(max(x, y), z));
        }
        filtGpsLat = (filtGpsLat == 0.0) ? medLat : (0.75 * filtGpsLat + 0.25 * medLat);
        filtGpsLng = (filtGpsLng == 0.0) ? medLng : (0.75 * filtGpsLng + 0.25 * medLng);

        portENTER_CRITICAL(&dataMux);
        gpsLat = filtGpsLat;
        gpsLng = filtGpsLng;
        gpsFixValid = true;
        lastGpsFixMs = now;
        portEXIT_CRITICAL(&dataMux);
      }
      gpsSpeedKmph = gps.speed.isValid() ? gps.speed.kmph() : 0.0f;
      gpsAltM      = gps.altitude.isValid() ? gps.altitude.meters() : 0.0f;
      gpsSats      = gps.satellites.isValid() ? (uint8_t)constrain(gps.satellites.value(), 0UL, 99UL) : 0;
      gpsHdop      = (gps.hdop.isValid() && gps.hdop.hdop() > 0.1f) ? gps.hdop.hdop() : 1.5f;
    }
  }

  // Quá 5 giây không nhận được byte nào từ UART1 -> Coi như đứt dây/hỏng module
  if (now - lastGpsUartMs > 5000) {
    hasGPS = false;
  }

  // Mất tín hiệu vệ tinh quá 5 giây (hoặc đang test trong phòng kín):
  // Hủy cờ gpsFixValid để không điều khiển Autopilot theo tọa độ cũ, nhưng VẪN GIỮ hasGPS = true!
  if (gpsFixValid && (now - lastGpsFixMs > 5000)) {
    portENTER_CRITICAL(&dataMux);
    gpsFixValid = false;
    portEXIT_CRITICAL(&dataMux);
  }

  // Kiểm tra timeout module SIM 4G thực tế & reset trạng thái chống va chạm khi kết nối lại
  if (simModemOnline && (now - lastSimOkMs > 25000)) {
    simModemOnline = false;
    simNetOpen     = false;
    simGsState     = SIM_GS_IDLE;
    simSmsState    = SMS_IDLE;
  }

  // 10B. Đọc nhiệt độ chip nội ESP32-S3 (On-die Temperature Sensor)
  float curS3T = temperatureRead();
  if (curS3T > -30.0f && curS3T < 115.0f) {
    valS3ChipTemp = (valS3ChipTemp > 1.0f) ? (valS3ChipTemp * 0.90f + curS3T * 0.10f) : curS3T;
  }

  // 11b. Cập nhật Cảm biến Khoảng Cách (JSN-SR04T ISR / VL53L0X), Nguồn Solar / Tăng Áp (INA219) & Camera nhiệt AMG8833
  updateDistanceSensor();
  updateSolarAndBoostPower();
  updateThermalCamera();

  // 11. Tự chẩn đoán phần cứng 14 linh kiện thực tế
  updateHardwareSelfDiagnosis();

  uint8_t alerts = ALERT_NONE;
  if (jamState != JAM_NORMAL)                                           alerts |= ALERT_MOTOR_JAM;
  if (batValid && isBatteryLow(filtBat, forcedBatteryCells))            alerts |= ALERT_LOW_BATTERY;
  if (hasMPU6050 && imuBootTareDone && (mpuTiltDeg > 45.0f || fabsf(newRoll) > 45.0f || fabsf(newPitch) > 45.0f)) alerts |= ALERT_HIGH_TILT;

  // Auto-Inflation Lifebuoy (Bung phao cứu sinh CO2 chống chìm khẩn cấp khi lật > 60 độ liên tục quá 3 giây)
  static unsigned long capsizeStartMs = 0;
  static unsigned long co2PulseStartMs = 0;
  bool brownoutSafe = (brownoutCooldownUntil == 0 || (long)(now - brownoutCooldownUntil) >= 0);
  if (hasMPU6050 && imuBootTareDone && (mpuTiltDeg > 60.0f || fabsf(newRoll) > 60.0f || fabsf(newPitch) > 60.0f)) {
    uprightRecoveryStartMs = 0;
    if (capsizeStartMs == 0) {
      capsizeStartMs = now;
    } else if (!co2Triggered && brownoutSafe && (now - capsizeStartMs >= 3000UL)) {
      co2Triggered = true;
      co2PulseStartMs = now;
      digitalWrite(PIN_CO2_TRIGGER, HIGH);  // Kích Rơ-le Solenoid đâm kim bình CO2 16g
      portENTER_CRITICAL(&dataMux);
      reqSirenPat   = SIREN_PAT_SOS;
      reqSirenDurMs = 90000UL;
      reqSirenAuto  = false;
      portEXIT_CRITICAL(&dataMux);
      Serial.println(F("[USV-ALERT-CRITICAL] *** PHAO BI LAT UP (>60 DEG >3S)! KICH HOAT PHAO CUU SINH CO2 CHONG CHIM! ***"));
    }
  } else {
    capsizeStartMs = 0;
    if (co2Triggered && hasMPU6050 && imuBootTareDone && mpuTiltDeg < 20.0f && fabsf(newRoll) < 20.0f && fabsf(newPitch) < 20.0f) {
      if (uprightRecoveryStartMs == 0) uprightRecoveryStartMs = now;
      else if (now - uprightRecoveryStartMs >= 10000UL) {
        co2Triggered = false; // Cho phép vũ trang lại nếu thuyền đã tự lật lại an toàn > 10s
      }
    } else {
      uprightRecoveryStartMs = 0;
    }
  }
  if (reqSarRescuePulse && brownoutSafe) {
    reqSarRescuePulse = false;
    if (co2PulseStartMs == 0) {
      co2PulseStartMs = now;
      digitalWrite(PIN_CO2_TRIGGER, HIGH);
    }
    portENTER_CRITICAL(&dataMux);
    reqSirenPat   = SIREN_PAT_SOS;
    reqSirenDurMs = 90000UL;
    reqSirenAuto  = false;
    portEXIT_CRITICAL(&dataMux);
  }
  if (co2PulseStartMs > 0 && (now - co2PulseStartMs >= 600UL)) {
    digitalWrite(PIN_CO2_TRIGGER, LOW); // Ngắt điện cuộn Solenoid sau 600ms bất kể thuyền đã tự cân bằng hay chưa
    co2PulseStartMs = 0;
  }
  bool probesDryOnBench = (tdsValid && filtTDS < 2.0f && filtNTU < 1.0f && winchDepthM < 0.05f);
  float evalPH = (probesDryOnBench && (mvPH < 2150.0f || mvPH >= 2950.0f)) ? 7.0f : filtPH;
  int rawWqAlert = evaluateWaterQuality(evalPH, filtTDS, filtNTU, valTemp);
  // RTCA Dual-Threshold Anti-Bubble: chặn báo giả do 1 xung bọt khí ngắn trừ khi lỗi nghiêm trọng kéo dài hoặc QCVN <= C/D bền vững
  static unsigned long lastWaterSirenMs = 0;
  if (rawWqAlert >= 2 || (rawWqAlert > 0 && rtcaWaterAnomaly)) {
    alerts |= ALERT_WATER_QUAL;
    if (lastWaterSirenMs == 0 || (now - lastWaterSirenMs >= 45000UL)) {
      lastWaterSirenMs = now;
      portENTER_CRITICAL(&dataMux);
      reqSirenPat   = SIREN_PAT_WATER_ALARM;
      reqSirenDurMs = 1500UL;
      reqSirenAuto  = true;
      portEXIT_CRITICAL(&dataMux);
    }
  }
  if (leakAlertActive || winchFaultActive)                     alerts |= ALERT_SENSOR_FAULT;
  if (mudBottomLatched)                                    alerts |= ALERT_WINCH_LIMIT;
  int waterSensorCount = (ds18b20Valid ? 1 : 0) + (phValid ? 1 : 0) +
                         (tdsValid ? 1 : 0) + (ntuValid ? 1 : 0);
  if (!ds18b20Valid || !hasMPU6050 || waterSensorCount < 2) alerts |= ALERT_SENSOR_FAULT;
  if (headingHoldActive)                                   alerts |= ALERT_HEADING_HOLD;
  if (is4GFallback)                                        alerts |= ALERT_4G_FALLBACK;

  double latSnap, lngSnap, hLatSnap, hLngSnap;
  bool fixSnap;
  portENTER_CRITICAL(&dataMux);
  latSnap  = gpsLat;
  lngSnap  = gpsLng;
  fixSnap  = gpsFixValid;
  hLatSnap = homeGpsLat;
  hLngSnap = homeGpsLng;
  portEXIT_CRITICAL(&dataMux);

  homeDistanceM = calcGpsDistanceMeters(latSnap, lngSnap, hLatSnap, hLngSnap);

  uint16_t nextFlags2 = FLAG2_NONE;
  if (returnHomeActive)                         nextFlags2 |= FLAG2_RETURN_HOME;
  if (fixSnap)                                  nextFlags2 |= FLAG2_GPS_FIX;
  if (hLatSnap != 0.0 || hLngSnap != 0.0)       nextFlags2 |= FLAG2_HOME_SAVED;
  if (simModemOnline)                           nextFlags2 |= FLAG2_SIM_ONLINE;
  if (autoStage != AUTO_STAGE_OFF && autoStage != AUTO_STAGE_COMPLETED)
                                                nextFlags2 |= FLAG2_AUTO_RUNNING;
  if (mudBottomLatched)                         nextFlags2 |= FLAG2_MUD_LATCHED;
  if (isBatteryCritical(filtBat, forcedBatteryCells)) nextFlags2 |= FLAG2_LOW_BAT_CRIT;
  if (nvsCalibrated)                            nextFlags2 |= FLAG2_CALIBRATED;
  if (virtualAnchorActive)                      nextFlags2 |= FLAG2_VIRTUAL_ANCHOR;
  if (headingHoldActive)                        nextFlags2 |= FLAG2_HEADING_HOLD;
  nextFlags2 |= depthSourceFlags; // Fix #C4: Gộp nguyên tử cờ độ sâu do Core 1 ghi
  if (distValid && obstacleWarnActive)          nextFlags2 |= FLAG2_OBSTACLE_ALERT;
  if (solarChargingActive)                      nextFlags2 |= FLAG2_SOLAR_CHARGING;
  if (boostHealthy)                             nextFlags2 |= FLAG2_BOOST_OK;

  uint8_t nextPwrState = PWR_NORMAL;
  if (batTier3CutoffActive)                     nextPwrState = PWR_TIER3_CUTOFF;
  else if (obsState >= OBS_AVOID_BRAKE)         nextPwrState = PWR_OBSTACLE_AVOID;
  else if (returnHomeActive && batTier2RthTriggered) nextPwrState = PWR_TIER2_RTH;
  else if (solarEcoMode)                        nextPwrState = PWR_SOLAR_ECO;
  else if (solarChargingActive) {
    float cV = calcBatteryCellVolt(filtBat, forcedBatteryCells);
    nextPwrState = (cV >= 4.12f) ? PWR_SOLAR_FLOAT : PWR_SOLAR_CHARGING;
  } else if (boostHealthy)                      nextPwrState = PWR_BOOST_ACTIVE;

  portENTER_CRITICAL(&dataMux);
  valPH            = filtPH;
  valTDS           = filtTDS;
  valNTU           = filtNTU;
  valDO            = calcDO;
  valEC            = filtEC;
  valWQI           = wqi;
  valAmp           = filtAmp;
  valVolt3S        = filtBat;
  valRoll          = newRoll;
  valPitch         = newPitch;
  valHeading       = newHeading;
  valMpuTemp       = newMpuTemp;
  lastGyroYawRate  = curGyroYawRate;
  systemAlertFlags = alerts;
  flags2           = nextFlags2;
  powerSystemState = nextPwrState;
  portEXIT_CRITICAL(&dataMux);
}


// =========================================================================
// 5B. DRIVER ADC NGOÀI 16-BIT ADS1115 (0x48) & HỘP ĐEN LITTLEFS STORE-AND-FORWARD
// =========================================================================
void autoDetectADS1115() {
  Wire.beginTransmission(ADS1115_I2C_ADDR);
  if (Wire.endTransmission(true) != 0) {
    hasADS1115 = false;
    return;
  }
  Wire.beginTransmission(ADS1115_I2C_ADDR);
  Wire.write(0x01); // Config register
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)ADS1115_I2C_ADDR, (size_t)2, true) == 2) {
    (void)Wire.read();
    (void)Wire.read();
    hasADS1115 = true;
    Serial.println(F("[USV-ADC] Phat hien ADC 16-bit I2C ADS1115 (0x48) -> Che do do sieu chuan phi tuyen = 0!"));
  }
}

bool readAds1115MilliVolts(uint8_t channel, float &outMv) {
  if (!hasADS1115 || channel > 3) return false;
  static uint8_t adsConsecErr = 0;
  uint16_t cfg = 0x8000 | ((uint16_t)(4 + channel) << 12) | 0x0200 | 0x0100 | 0x0080 | 0x0003; // OS=1, MUX=AINx, PGA=4.096V, 128SPS
  Wire.beginTransmission(ADS1115_I2C_ADDR);
  Wire.write(0x01);
  Wire.write((uint8_t)(cfg >> 8));
  Wire.write((uint8_t)(cfg & 0xFF));
  if (Wire.endTransmission(true) != 0) {
    if (++adsConsecErr >= 5) { hasADS1115 = false; adsConsecErr = 0; }
    return false;
  }
  // Short poll OS bit (bit 15) thay cho delay(9) để tránh block dài trên Core 0
  bool convReady = false;
  for (int tries = 0; tries < 24; tries++) {
    delayMicroseconds(500);
    Wire.beginTransmission(ADS1115_I2C_ADDR);
    Wire.write(0x01);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)ADS1115_I2C_ADDR, (size_t)2, true) == 2) {
      uint16_t st = ((uint16_t)Wire.read() << 8) | Wire.read();
      if (st & 0x8000) { convReady = true; break; }
    }
  }
  if (!convReady) {
    if (++adsConsecErr >= 5) { hasADS1115 = false; adsConsecErr = 0; }
    return false;
  }
  Wire.beginTransmission(ADS1115_I2C_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)ADS1115_I2C_ADDR, (size_t)2, true) != 2) {
    if (++adsConsecErr >= 5) { hasADS1115 = false; adsConsecErr = 0; }
    return false;
  }
  int16_t raw = (int16_t)(((uint16_t)Wire.read() << 8) | Wire.read());
  outMv = (float)raw * 0.125f; // 4.096V / 32768
  if (!isfinite(outMv) || outMv < -10.0f) {
    if (++adsConsecErr >= 5) { hasADS1115 = false; adsConsecErr = 0; }
    return false;
  }
  adsConsecErr = 0;
  return true;
}

static bool blackboxMounted = false;
static size_t blackboxQueuedCount = 0;
static size_t blackboxReadOffset = 0;
static uint8_t bbPopSinceCheckpoint = 0;
static const char* BLACKBOX_FILE     = "/blackbox.log";
static const char* BLACKBOX_OFF_FILE = "/bb_off.dat";

static size_t readBlackboxOffsetFile() {
  if (!blackboxMounted || !LittleFS.exists(BLACKBOX_OFF_FILE)) return 0;
  File f = LittleFS.open(BLACKBOX_OFF_FILE, "r");
  if (!f) return 0;
  uint32_t off = 0;
  if (f.read((uint8_t*)&off, sizeof(off)) != sizeof(off)) off = 0;
  f.close();
  return (size_t)off;
}

static void writeBlackboxOffsetFile(size_t off) {
  if (!blackboxMounted) return;
  File f = LittleFS.open(BLACKBOX_OFF_FILE, "w");
  if (!f) return;
  uint32_t v = (uint32_t)off;
  f.write((const uint8_t*)&v, sizeof(v));
  f.close();
}

static size_t recountBlackboxLinesFrom(size_t startOffset) {
  if (!blackboxMounted || !LittleFS.exists(BLACKBOX_FILE)) return 0;
  File f = LittleFS.open(BLACKBOX_FILE, "r");
  if (!f) return 0;
  if (startOffset >= f.size()) {
    f.close();
    return 0;
  }
  f.seek(startOffset);
  size_t cnt = 0;
  char lineBuf[200];
  while (f.available()) {
    size_t n = f.readBytesUntil('\n', lineBuf, sizeof(lineBuf) - 1);
    lineBuf[n] = '\0';
    if (n > 8) cnt++;
  }
  f.close();
  return cnt;
}

void initBlackboxStore() {
  blackboxMounted = LittleFS.begin(true);
  if (blackboxMounted) {
    blackboxReadOffset = readBlackboxOffsetFile();
    if (!LittleFS.exists(BLACKBOX_FILE)) {
      if (LittleFS.exists(BLACKBOX_OFF_FILE)) LittleFS.remove(BLACKBOX_OFF_FILE);
      blackboxReadOffset  = 0;
      blackboxQueuedCount = 0;
    } else {
      blackboxQueuedCount = recountBlackboxLinesFrom(blackboxReadOffset);
      if (blackboxQueuedCount == 0) {
        LittleFS.remove(BLACKBOX_FILE);
        if (LittleFS.exists(BLACKBOX_OFF_FILE)) LittleFS.remove(BLACKBOX_OFF_FILE);
        blackboxReadOffset   = 0;
        bbPopSinceCheckpoint = 0;
      }
    }
    Serial.printf("[USV-BBOX] LittleFS Blackbox san sang (%u ban ghi, off=%uB).\n",
                  (unsigned int)blackboxQueuedCount, (unsigned int)blackboxReadOffset);
  }
}

void recordBlackboxIfOffline(bool forceNow) {
  if (!blackboxMounted) return;
  static unsigned long lastBbMs = 0;
  unsigned long now = millis();
  bool bothOffline = (now - lastCmdRxTime > 6000UL) && !simModemOnline;
  if (!forceNow && (!bothOffline || (now - lastBbMs < 6000UL))) return;
  lastBbMs = now;

  File chk = LittleFS.open(BLACKBOX_FILE, "r");
  size_t sz = chk ? chk.size() : 0;
  if (chk) chk.close();
  if (sz > 120000UL) {
    LittleFS.remove(BLACKBOX_FILE);
    if (LittleFS.exists(BLACKBOX_OFF_FILE)) LittleFS.remove(BLACKBOX_OFF_FILE);
    blackboxReadOffset   = 0;
    blackboxQueuedCount  = 0;
    bbPopSinceCheckpoint = 0;
  }

  File f = LittleFS.open(BLACKBOX_FILE, "a");
  if (!f) return;
  float phS, doS, tdsS, ntuS, tS, depS, batS;
  double latS, lngS;
  int wqiS;
  portENTER_CRITICAL(&dataMux);
  phS = valPH; doS = valDO; tdsS = valTDS; ntuS = valNTU;
  tS = valTemp; depS = winchDepthM; batS = valVolt3S;
  latS = gpsLat; lngS = gpsLng; wqiS = valWQI;
  portEXIT_CRITICAL(&dataMux);
  f.printf("seq=%lu&ph=%.2f&do=%.2f&tds=%.0f&ntu=%.0f&temp=%.1f&dep=%.2f&bat=%.2f&lat=%.5f&lng=%.5f&wqi=%d&src=BLACKBOX\n",
           (unsigned long)usvTxSeq, phS, doS, tdsS, ntuS, tS, depS, batS, latS, lngS, wqiS);
  f.close();
  blackboxQueuedCount++;
}

bool hasBlackboxRecords() {
  return blackboxMounted && blackboxQueuedCount > 0;
}

size_t getBlackboxCount() {
  return blackboxQueuedCount;
}

bool peekNextBlackboxPayload(char* outBuf, size_t maxLen, size_t* outNextOffset) {
  if (!blackboxMounted || !outBuf || maxLen < 32 || !LittleFS.exists(BLACKBOX_FILE)) {
    blackboxQueuedCount = 0;
    return false;
  }
  File f = LittleFS.open(BLACKBOX_FILE, "r");
  if (!f) return false;
  if (blackboxReadOffset >= f.size()) {
    f.close();
    LittleFS.remove(BLACKBOX_FILE);
    if (LittleFS.exists(BLACKBOX_OFF_FILE)) LittleFS.remove(BLACKBOX_OFF_FILE);
    blackboxReadOffset  = 0;
    blackboxQueuedCount = 0;
    return false;
  }
  f.seek(blackboxReadOffset);
  bool found = false;
  size_t nextOff = blackboxReadOffset;
  char lineBuf[220];
  while (f.available()) {
    size_t n = f.readBytesUntil('\n', lineBuf, sizeof(lineBuf) - 1);
    lineBuf[n] = '\0';
    while (n > 0 && (lineBuf[n - 1] == '\r' || lineBuf[n - 1] == ' ')) {
      lineBuf[--n] = '\0';
    }
    nextOff = f.position();
    if (n >= 8) {
      copyStringSafe(outBuf, maxLen, lineBuf);
      found = true;
      break;
    }
  }
  f.close();

  if (!found) {
    LittleFS.remove(BLACKBOX_FILE);
    if (LittleFS.exists(BLACKBOX_OFF_FILE)) LittleFS.remove(BLACKBOX_OFF_FILE);
    blackboxReadOffset  = 0;
    blackboxQueuedCount = 0;
    return false;
  }
  if (outNextOffset) *outNextOffset = nextOff;
  return true;
}

void commitBlackboxPop(size_t nextOffset) {
  if (!blackboxMounted) return;
  blackboxReadOffset = nextOffset;
  if (blackboxQueuedCount > 0) blackboxQueuedCount--;

  size_t fileSize = 0;
  if (LittleFS.exists(BLACKBOX_FILE)) {
    File f = LittleFS.open(BLACKBOX_FILE, "r");
    if (f) { fileSize = f.size(); f.close(); }
  }
  if (blackboxQueuedCount == 0 || blackboxReadOffset >= fileSize) {
    LittleFS.remove(BLACKBOX_FILE);
    if (LittleFS.exists(BLACKBOX_OFF_FILE)) LittleFS.remove(BLACKBOX_OFF_FILE);
    blackboxReadOffset   = 0;
    blackboxQueuedCount  = 0;
    bbPopSinceCheckpoint = 0;
  } else {
    bbPopSinceCheckpoint++;
    if (bbPopSinceCheckpoint >= 5) {
      bbPopSinceCheckpoint = 0;
      writeBlackboxOffsetFile(blackboxReadOffset);
    }
  }
}
