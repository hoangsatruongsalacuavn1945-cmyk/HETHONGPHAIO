#include "config_pins.h"

// =========================================================================
// 2B. HỆ THỐNG ĐÈN LED RGB WS2812 THÔNG MINH TRÊN ESP32-S3 (GPIO 48)
// Cho phép quan sát toàn bộ trạng thái hoạt động của phao bằng mắt thường:
//   1. XANH LÁ (Nhịp tim êm dịu 1.2s): Hệ thống hoạt động tốt, nước đạt chuẩn (WQI >= 50), Pin đầy
//   2. XANH DƯƠNG (Chớp 70ms): Vừa phát gói tin LoRa Telemetry về Trạm Bờ
//   3. XANH CYAN (Chớp 100ms): Vừa nhận lệnh điều khiển (Ga/Lái/Tời) từ Trạm Bờ
//   4. XANH CYAN (Sáng liên tục): Động cơ đẩy L298N đang chạy (curMotor != 0)
//   5. VÀNG (Chớp 400ms): Tời đang cuộn/hạ (Cảnh báo cơ khí) HOẶC nước ô nhiễm nhẹ (WQI 35-50)
//   6. ĐỎ (Chớp nhanh 180ms): BÁO ĐỘNG NGUY HIỂM (Nước ô nhiễm nặng / Pin < 10.6V / Lật phao > 45° / Kẹt chân vịt)
//   7. TÍM MAGENTA (Chớp 600ms): CẢNH BÁO THIẾU LINH KIỆN chính (DS18B20, pH, hoặc Pin chưa cắm)
//   8. TRẮNG (Sáng liên tục): Đang khởi động & Tự kiểm tra phần cứng
// =========================================================================
uint8_t  ledFlashR = 0, ledFlashG = 0, ledFlashB = 0;
unsigned long ledFlashUntilMs = 0;
unsigned long lastLedUpdateMs = 0;

void setBuoyRgbLed(uint8_t r, uint8_t g, uint8_t b) {
#if defined(USE_SAFE_ALT_PINOUT) && (PIN_CO2_TRIGGER == 48)
  (void)r; (void)g; (void)b;
  return;
#elif defined(PIN_DHT11) && (PIN_DHT11 == 48)
  (void)r; (void)g; (void)b;
  return;
#elif defined(RGB_BUILTIN)
  if ((int)RGB_BUILTIN == PIN_CT1_BOTTOM || (int)RGB_BUILTIN == PIN_CT2_TOP_HOME || (int)RGB_BUILTIN == PIN_CO2_TRIGGER || (int)RGB_BUILTIN == PIN_DHT11) {
    (void)r; (void)g; (void)b;
    return;
  }
  neopixelWrite(RGB_BUILTIN, r, g, b);
#else
  if (48 == PIN_CT1_BOTTOM || 48 == PIN_CT2_TOP_HOME || 48 == PIN_CO2_TRIGGER || 48 == PIN_DHT11) {
    (void)r; (void)g; (void)b;
    return;
  }
  neopixelWrite(48, r, g, b);
#endif
}

void triggerLedFlash(uint8_t r, uint8_t g, uint8_t b, uint16_t durationMs) {
  ledFlashR = r;
  ledFlashG = g;
  ledFlashB = b;
  unsigned long until = millis() + durationMs;
  ledFlashUntilMs = (until == 0) ? 1UL : until;
  setBuoyRgbLed(r, g, b);
}

void updateBuoyStatusLed() {
  unsigned long now = millis();
  if (now - lastLedUpdateMs < 30) return;
  lastLedUpdateMs = now;

  // Ưu tiên 0: Flash xung truyền thông tức thời hoặc chớp đèn Strobe Trắng đồng bộ còi Tìm Phao / SOS / Rò nước
  uint8_t sPat = getActiveSirenPattern();
  if ((sPat == SIREN_PAT_FIND_BUOY || sPat == SIREN_PAT_SOS || sPat == SIREN_PAT_LEAK_ALARM) &&
      digitalRead(PIN_SIREN_BUZZER) == HIGH) {
    if (sPat == SIREN_PAT_FIND_BUOY) setBuoyRgbLed(60, 60, 60); // Strobe trắng cường độ cao tìm phao ban đêm
    else setBuoyRgbLed(60, 0, 0);
    return;
  }
  if (ledFlashUntilMs != 0 && (long)(now - ledFlashUntilMs) < 0) {
    setBuoyRgbLed(ledFlashR, ledFlashG, ledFlashB);
    return;
  }
  ledFlashUntilMs = 0;

  // Ưu tiên 1: BÁO ĐỘNG NGUY HIỂM (Chớp ĐỎ nhịp nhanh 180ms)
  // - Góc nghiêng lật > 45°
  // - Kẹt chân vịt (Jam Overcurrent)
  // - Pin yếu (ngưỡng mỗi cell < 3.35V, tự nhận diện 1S/2S/3S)
  // - Nước ô nhiễm nghiêm trọng (pH < 5.5 hoặc > 9.5, hoặc DO < 4.0mg/L)
  bool isSeriousAlarm = false;
  if (abs(valRoll) > 45.0f || abs(valPitch) > 45.0f) isSeriousAlarm = true;
  if (jamState != JAM_NORMAL) isSeriousAlarm = true;
  if (batValid && isBatteryLow(valVolt3S, forcedBatteryCells)) isSeriousAlarm = true;
  if (valPH > 0.0f && (valPH < 5.5f || valPH > 9.5f)) isSeriousAlarm = true;

  if (isSeriousAlarm) {
    bool onPhase = (now % 360) < 180;
    if (onPhase) setBuoyRgbLed(45, 0, 0); // Đỏ cảnh báo nguy hiểm
    else         setBuoyRgbLed(0, 0, 0);
    return;
  }

  // Ưu tiên 2: CẢNH BÁO THIẾU LINH KIỆN QUAN TRỌNG (Chớp TÍM MAGENTA 600ms)
  // Khi các cảm biến cơ bản hoặc pin chưa được cắm (chân hở mạch)
  bool isMissingMajorHw = (!ds18b20Valid || !phValid || !batValid);
  if (isMissingMajorHw) {
    bool onPhase = (now % 600) < 300;
    if (onPhase) setBuoyRgbLed(35, 0, 35); // Tím Magenta
    else         setBuoyRgbLed(0, 0, 0);
    return;
  }

  // Ưu tiên 3: TỜI ĐANG HOẠT ĐỘNG (Chớp VÀNG 400ms cảnh báo cơ khí)
  if (winchMode != 0) {
    bool onPhase = (now % 400) < 200;
    if (onPhase) setBuoyRgbLed(40, 30, 0); // Vàng cơ khí
    else         setBuoyRgbLed(0, 0, 0);
    return;
  }

  // Ưu tiên 4: ĐỘNG CƠ ĐẨY L298N ĐANG CHẠY (Sáng XANH CYAN liên tục)
  if (curMotor != 0 || curMotorMaxAbs != 0) {
    setBuoyRgbLed(0, 35, 35); // Cyan
    return;
  }

  // Ưu tiên 5: CHẤT LƯỢNG NƯỚC CẢNH BÁO NHẸ (Chớp CAM 1s)
  if (valWQI > 0 && valWQI < 50) {
    bool onPhase = (now % 1000) < 400;
    if (onPhase) setBuoyRgbLed(40, 18, 0); // Cam
    else         setBuoyRgbLed(0, 0, 0);
    return;
  }

  // Ưu tiên 6: HOẠT ĐỘNG BÌNH THƯỜNG - NHỊP TIM XANH LÁ (Green Heartbeat 1.2s)
  bool beatPhase = (now % 1200) < 140;
  if (beatPhase) {
    setBuoyRgbLed(0, 35, 0); // Xanh lá dịu
  } else {
    setBuoyRgbLed(0, 0, 0);
  }
}


bool ina219ReadReg16(uint8_t addr, uint8_t reg, uint16_t &outVal) {
  Wire.beginTransmission(addr);
  if (Wire.endTransmission(true) != 0) return false;
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (size_t)2, true) != 2) return false;
  outVal = ((uint16_t)Wire.read() << 8) | Wire.read();
  return true;
}

bool ina219WriteReg16(uint8_t addr, uint8_t reg, uint16_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write((uint8_t)(val >> 8));
  Wire.write((uint8_t)(val & 0xFF));
  return Wire.endTransmission(true) == 0;
}

void autoDetectPowerMonitors() {
  if (!hasInaSolar) {
    uint16_t cfg = 0;
    if (ina219ReadReg16(INA219_SOLAR_I2C_ADDR, 0x00, cfg) && cfg != 0x0000 && cfg != 0xFFFF) {
      ina219WriteReg16(INA219_SOLAR_I2C_ADDR, 0x00, 0x399F); // 32V, ±320mV, 12-bit, continuous
      hasInaSolar = true;
      Serial.println(F("[USV-POWER] Phat hien cam bien Pin Mat Troi INA219 (I2C 0x40)!"));
    }
  }
  if (!hasInaBoost) {
    uint16_t cfg = 0;
    if (ina219ReadReg16(INA219_BOOST_I2C_ADDR, 0x00, cfg) && cfg != 0x0000 && cfg != 0xFFFF) {
      ina219WriteReg16(INA219_BOOST_I2C_ADDR, 0x00, 0x399F);
      hasInaBoost = true;
      Serial.println(F("[USV-POWER] Phat hien cam bien Mach Tang Ap INA219 (I2C 0x41)!"));
    }
  }
}

void updateSolarAndBoostPower() {
  unsigned long now = millis();
  static unsigned long lastPwrScanMs = 0;
  if ((!hasInaSolar || !hasInaBoost) && (now - lastPwrScanMs >= 4000UL)) {
    lastPwrScanMs = now;
    autoDetectPowerMonitors();
  }

  // 1. Đọc Pin Mặt Trời từ INA219 (0x40) — nếu chưa gắn INA219 thì xét dòng sạc âm từ ACS712
  if (hasInaSolar) {
    uint16_t busRaw = 0, shuntRaw = 0;
    if (ina219ReadReg16(INA219_SOLAR_I2C_ADDR, 0x02, busRaw) &&
        ina219ReadReg16(INA219_SOLAR_I2C_ADDR, 0x01, shuntRaw)) {
      float vBus = (float)(busRaw >> 3) * 0.004f;
      float shuntMv = (float)((int16_t)shuntRaw) * 0.01f;
      float iSolar = fabsf(shuntMv / 100.0f); // Shunt mặc định 0.1 Ohm (100 mOhm)
      valSolarVolt = vBus;
      valSolarAmp  = iSolar;
      valSolarWatt = vBus * iSolar;
      solarChargingActive = (vBus >= 5.0f && (iSolar >= 0.05f || (batValid && vBus > valVolt3S + 0.3f)));
    } else {
      hasInaSolar = false;
      valSolarVolt = 0.0f; valSolarAmp = 0.0f; valSolarWatt = 0.0f;
      solarChargingActive = false;
    }
  } else {
    #ifdef ENABLE_SOLAR_BOOST_ADC
      float mvSol = readMilliVoltsFiltered(PIN_SOLAR_ADC, 9);
      valSolarVolt = (mvSol > 80.0f) ? (mvSol * 0.001f * 6.60f) : 0.0f;
      solarChargingActive = (valSolarVolt >= 5.5f && (!batValid || valSolarVolt > valVolt3S + 0.4f));
      valSolarWatt = (solarChargingActive && acs712Valid && valSignedAmp < -0.10f)
                     ? (valVolt3S * (-valSignedAmp)) : 0.0f;
    #else
      valSolarVolt = 0.0f;
      if (acs712Valid && batValid && valVolt3S >= 3.0f && valSignedAmp < -0.15f && valSignedAmp > -12.0f &&
          curMotor == 0 && curMotorMaxAbs == 0 && winchMode == 0) {
        solarChargingActive = true;
        valSolarAmp  = -valSignedAmp;
        valSolarWatt = valVolt3S * valSolarAmp;
      } else {
        solarChargingActive = false;
        valSolarAmp  = 0.0f;
        valSolarWatt = 0.0f;
      }
    #endif
  }

  // 2. Đọc đầu ra Mạch Tăng Áp Boost Converter từ INA219 (0x41)
  if (hasInaBoost) {
    uint16_t busRaw = 0, shuntRaw = 0;
    if (ina219ReadReg16(INA219_BOOST_I2C_ADDR, 0x02, busRaw) &&
        ina219ReadReg16(INA219_BOOST_I2C_ADDR, 0x01, shuntRaw)) {
      float vBoost = (float)(busRaw >> 3) * 0.004f;
      float shuntMv = (float)((int16_t)shuntRaw) * 0.01f;
      valBoostVolt = vBoost;
      valBoostAmp  = fabsf(shuntMv / 100.0f);
      boostHealthy = isBoostVoltageHealthy(vBoost, valVolt3S);
    } else {
      hasInaBoost = false;
      valBoostVolt = 0.0f; valBoostAmp = 0.0f;
      boostHealthy = false;
    }
  } else {
    #ifdef ENABLE_SOLAR_BOOST_ADC
      float mvBst = readMilliVoltsFiltered(PIN_BOOST_ADC, 9);
      valBoostVolt = (mvBst > 80.0f) ? (mvBst * 0.001f * 6.60f) : 0.0f;
      boostHealthy = isBoostVoltageHealthy(valBoostVolt, valVolt3S);
    #else
      valBoostVolt = 0.0f;
      boostHealthy = false;
    #endif
  }
}


// =========================================================================
// 6. MÁY TRẠNG THÁI CHỐNG KẸT CHÂN VỊT & QUẢN LÝ TỜI / AUTO 3 TẦNG
// =========================================================================
void updateAntiJamProtection() {
  unsigned long now = millis();

  int effMotorAbs = max(abs(curMotor), curMotorMaxAbs);

  switch (jamState) {
    case JAM_NORMAL:
      if (valAmp > CURRENT_JAM_LIMIT_A && effMotorAbs > 30) {
        if (overAmpStart == 0) {
          overAmpStart = now;
        } else if (now - overAmpStart >= 250) {
          jamConsecutiveStrikes++;
          Serial.printf("[USV-WARN] Phat hien ket chan vit (>2.8A, lan #%u)! Kich hoat dao chieu go rac...\n", jamConsecutiveStrikes);
          driveMotor(0);
          curMotor = 0;
          curMotorMaxAbs = 0;
          if (jamConsecutiveStrikes >= 3) {
            // Khóa bảo vệ cấp 3: Đã thử gỡ 3 lần không thành công -> Khóa cứng ngắt động cơ để bảo vệ cuộn dây và L298N
            jamState = JAM_LOCKED_WAIT_RELEASE;
            jamTimerTick = now; // Fix #C2: lưu mốc hiện tại (tránh now + offset gây tràn số unsigned long!)
            cmdMotor = 0;
            returnHomeActive = false;
            headingHoldActive = false;
            virtualAnchorActive = false;
            triggerSirenPattern(SIREN_PAT_SOS, 90000UL, false); // Còi SOS Morse cứu hộ
            Serial.println(F("[USV-ERR] *** KHOA AN TOAN DONG CO: Ket chan vit 3 lan lien tiep! BAT COI HU SOS & Cat nguon tranh chay mach. ***"));
          } else {
            jamState = JAM_STOP_WAIT;
            jamTimerTick = now;
          }
        }
      } else {
        overAmpStart = 0;
        if (effMotorAbs > 30 && valAmp <= CURRENT_JAM_LIMIT_A) {
          if (lastNormalRunTick == 0) lastNormalRunTick = now;
          else if (now - lastNormalRunTick >= 5000UL) {
            jamConsecutiveStrikes = 0; // Đã chạy bình thường > 5s -> reset số lần kẹt
          }
        } else {
          lastNormalRunTick = 0;
        }
      }
      break;

    case JAM_STOP_WAIT:
      if (now - jamTimerTick >= 500) {
        // Đảo chiều quay chân vịt trong giới hạn an toàn MOTOR_MAX_SAFE_PWM trong 1.5 giây
        int revSpeed = (cmdMotor >= 0) ? -MOTOR_MAX_SAFE_PWM : MOTOR_MAX_SAFE_PWM;
        driveMotor(revSpeed);
        jamState = JAM_REVERSE_CLEARING;
        jamTimerTick = now;
      }
      break;

    case JAM_REVERSE_CLEARING:
      if (now - jamTimerTick >= 1500) { // Xung lực 1.5 giây để văng rác
        driveMotor(0);
        curMotor = 0;
        curMotorMaxAbs = 0;
        jamState = JAM_NORMAL;
        overAmpStart = 0;
      }
      break;

    case JAM_LOCKED_WAIT_RELEASE:
      driveMotor(0);
      curMotor = 0;
      curMotorMaxAbs = 0;
      // Bắt buộc người lái phải trả cần ga về 0 (Neutral) VÀ chờ ít nhất 5 giây để tránh tự khởi động lại khi chưa an toàn
      if (cmdMotor == 0 && (now - jamTimerTick >= 5000UL)) {
        jamState = JAM_NORMAL;
        overAmpStart = 0;
        jamConsecutiveStrikes = 0;
      }
      break;
  }
}


// Bảo vệ đa tầng Pin LiPo: Tier 1 (Cảnh báo + Giảm ga), Tier 2 (Auto Return-To-Home GPS), Tier 3 (Ngắt khẩn cấp + Solar Hysteresis #P4)
void updateMultiTierBatteryFailsafes() {
  bool batValidSnap = false;
  float vBatSnap = 0.0f;
  portENTER_CRITICAL(&dataMux);
  batValidSnap = batValid;
  vBatSnap = valVolt3S;
  portEXIT_CRITICAL(&dataMux);

  if (!batValidSnap || vBatSnap < 2.0f) {
    lowBatTier2Start        = 0;
    lowBatTier3Start        = 0;
    lowBatProEcoStart       = 0;
    lowBatProRthStart       = 0;
    tier3RecoverHoldStartMs = 0;
    return; // Giữ nguyên batTier3CutoffActive nếu đã chốt để tránh nhấp nháy batValid làm mở lại tải
  }

  unsigned long now = millis();
  float cellV = calcBatteryCellVolt(vBatSnap, forcedBatteryCells);

  // PRO 4-Tier 3S Thresholds (khi không đang sạc Solar)
  if (!solarChargingActive && !batTier3CutoffActive && cellV < BAT_PRO_T2_ECO_CELL_V) {
    if (lowBatProEcoStart == 0) {
      lowBatProEcoStart = now;
    } else if (now - lowBatProEcoStart >= 5000UL) {
      if (!proEcoDerateActive) {
        proEcoDerateActive = true;
        Serial.printf("[USV-BAT-PRO] Tier 2 ECO: Pin %.2fV (%.2fV/cell < %.2fV >5s) -> Giam 30%% cong suat day!\n",
                      vBatSnap, cellV, BAT_PRO_T2_ECO_CELL_V);
      }
    }
  } else if (cellV >= BAT_PRO_T1_FULL_CELL_V || (solarChargingActive && cellV >= BAT_PRO_T2_ECO_CELL_V + 0.08f)) {
    lowBatProEcoStart = 0;
    if (proEcoDerateActive) {
      proEcoDerateActive = false;
      Serial.println(F("[USV-BAT-PRO] Tier 1 FULL: Pin hoi phuc -> Mo lai 100% cong suat day."));
    }
  } else {
    lowBatProEcoStart = 0;
  }

  static bool proTier3RthTriggered = false;
  if (!solarChargingActive && !batTier3CutoffActive && cellV < BAT_PRO_T3_RTH_CELL_V) {
    if (lowBatProRthStart == 0) {
      lowBatProRthStart = now;
    } else if ((now - lowBatProRthStart >= 5000UL) && !proTier3RthTriggered) {
      proTier3RthTriggered = true;
      if (gridMissionActive) {
        abortGridMission();
      }
      if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud && digitalRead(PIN_CT2_TOP_HOME) != LOW) {
        driveWinch(WINCH_CMD_HOME);
      }
      if (!returnHomeActive && (gpsFixValid || drActive) && (homeGpsLat != 0.0 || homeGpsLng != 0.0) && homeDistanceM > 4.0f) {
        batTier2RthTriggered = true;
        virtualAnchorActive  = false;
        returnHomeActive     = true;
        headingHoldActive    = true;
        pidHeadingIntegral   = 0.0f;
        lastPidTickMs        = 0;
        cmdMotor             = RETURN_HOME_MOTOR_PWM;
      }
      Serial.printf("[USV-BAT-PRO] Tier 3 RTH: Pin %.2fV (%.2fV/cell < %.2fV >5s) -> Huy luoi, thu toi CT2 & RTH!\n",
                    vBatSnap, cellV, BAT_PRO_T3_RTH_CELL_V);
    }
  } else if (cellV >= BAT_PRO_T3_RTH_CELL_V + 0.12f) {
    lowBatProRthStart = 0;
    proTier3RthTriggered = false;
  } else {
    lowBatProRthStart = 0;
  }

  // Tier 3: Khẩn cấp cắt toàn bộ động cơ & tời (< 3.15V/cell trong 2s)
  if (cellV < BAT_CELL_TIER3_CUTOFF_V) {
    tier3RecoverHoldStartMs = 0;
    if (lowBatTier3Start == 0) {
      lowBatTier3Start = now;
    } else if (now - lowBatTier3Start >= BAT_TIER3_CUTOFF_HOLD_MS) {
      if (!batTier3CutoffActive) {
        batTier3CutoffActive = true;
        cmdMotor = 0;
        curMotor = 0;
        curMotorMaxAbs = 0;
        driveMotor(0);
        driveWinch(WINCH_CMD_STOP);
        returnHomeActive = false;
        headingHoldActive = false;
        portENTER_CRITICAL(&dataMux);
        systemAlertFlags |= ALERT_LOW_BATTERY;
        portEXIT_CRITICAL(&dataMux);
        Serial.printf("[USV-BAT] *** TIER 3 KHAN CAP ***: Pin %.2fV (%.2fV/cell) duoi nguong an toan! CAT DONG CO & TOI de duy tri 3.3V LoRa/GPS beacon!\n",
                      vBatSnap, cellV);
      }
    }
  } else {
    lowBatTier3Start = 0;
    // Fix #P4 (Solar Hysteresis): Pin phải phục hồi > +0.25V/cell LIÊN TỤC 6 giây mới mở lại động cơ (tránh Boost rút sụt áp lặp)
    if (batTier3CutoffActive) {
      if (cellV > BAT_CELL_TIER3_CUTOFF_V + 0.25f) {
        if (tier3RecoverHoldStartMs == 0) {
          tier3RecoverHoldStartMs = now;
        } else if (now - tier3RecoverHoldStartMs >= BAT_TIER3_RECOVER_HOLD_MS) {
          batTier3CutoffActive    = false;
          tier3RecoverHoldStartMs = 0;
          tier3RecoveredAtMs      = now;
          Serial.println(F("[USV-BAT] Dien ap pin on dinh > 6s, mo lai dong co voi gioi han Boost Inrush 15s."));
        }
      } else {
        tier3RecoverHoldStartMs = 0;
      }
    }
  }

  // Tier 2: Tự hành quay về Home GPS (< 3.26V/cell trong 4s)
  if (!batTier3CutoffActive && cellV < BAT_CELL_TIER2_RTH_V) {
    if (lowBatTier2Start == 0) {
      lowBatTier2Start = now;
    } else if (now - lowBatTier2Start >= BAT_TIER2_RTH_HOLD_MS) {
      if (!batTier2RthTriggered && !returnHomeActive) {
        if (gpsFixValid && (homeGpsLat != 0.0 || homeGpsLng != 0.0) && homeDistanceM > 4.0f) {
          batTier2RthTriggered = true;
          returnHomeActive = true;
          headingHoldActive = true;
          pidHeadingIntegral = 0.0f;
          lastPidTickMs = 0;
          cmdMotor = RETURN_HOME_MOTOR_PWM;
          if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) {
            driveWinch(WINCH_CMD_HOME);
          }
          Serial.printf("[USV-BAT] *** TIER 2 AUTO-RTH ***: Pin yeu %.2fV (%.2fV/cell)! Tu dong Return-To-Home GPS ve (%.5f, %.5f), cach %.1fm\n",
                        valVolt3S, cellV, homeGpsLat, homeGpsLng, homeDistanceM);
        }
      }
    }
  } else if (cellV >= BAT_CELL_TIER2_RTH_V + 0.10f) {
    lowBatTier2Start = 0;
    batTier2RthTriggered = false;
  }
}


void updateSmartPowerManagement() {
  unsigned long now = millis();
  // Chỉ Deep Sleep khi ĐÃ CẮM PIN và điện áp MỖI CELL thực sự kiệt (< 3.10V/cell).
  if (batValid && isBatteryCritical(valVolt3S, forcedBatteryCells)) {
    if (lowBatDangerStart == 0) {
      lowBatDangerStart = now;
      Serial.printf("[USV-POWER] Phat hien pin kiet: %.2fV (%.2fV/cell). Cho %lu giay...\n",
                    valVolt3S, calcBatteryCellVolt(valVolt3S, forcedBatteryCells),
                    (unsigned long)(BAT_DEEP_SLEEP_HOLD_MS / 1000));
    } else if (now - lowBatDangerStart >= BAT_DEEP_SLEEP_HOLD_MS) {
      reqEnterDeepSleep = true;
    }
  } else {
    lowBatDangerStart = 0;
  }
}


// =========================================================================
// 6B. BỘ PHÁT CÒI ĐA KỊCH BẢN NON-BLOCKING (TÌM PHAO / MORSE SOS / CHIMES)
// =========================================================================
static uint8_t activeSirenPattern = SIREN_PAT_OFF;
static unsigned long sirenPatStartMs = 0;
static unsigned long sirenPatMaxDurMs = 60000UL;
static unsigned long sirenStepTickMs = 0;
static uint8_t sirenStepIdx = 0;
static unsigned long lastLowBatChirpMs = 0;

struct SirenSeqDef {
  const uint16_t* stepsMs; // Xen ke: [ON, OFF, ON, OFF...]
  uint8_t count;
  bool loop;
};

static const uint16_t SEQ_FIND_BUOY[]   = {120, 100, 120, 100, 120, 2600};
static const uint16_t SEQ_SOS_MORSE[]   = {150, 110, 150, 110, 150, 260, 420, 130, 420, 130, 420, 260, 150, 110, 150, 110, 150, 1500};
static const uint16_t SEQ_OBSTACLE[]    = {110, 90, 110};
static const uint16_t SEQ_LOW_BAT[]     = {220, 7780};
static const uint16_t SEQ_ANCHOR[]      = {130, 100, 130, 100, 130, 100, 130};
static const uint16_t SEQ_ACK[]         = {85, 75, 145};
static const uint16_t SEQ_LEAK[]        = {260, 120};
static const uint16_t SEQ_MISSION_DONE[]= {100, 70, 100, 70, 320};
static const uint16_t SEQ_WATER_ALARM[] = {180, 90, 180, 90, 420};
static const uint16_t SEQ_LOST_LINK[]   = {280, 160, 280};

static const SirenSeqDef SIREN_TABLES[] = {
  { nullptr,          0, false }, // 0: OFF
  { SEQ_FIND_BUOY,    sizeof(SEQ_FIND_BUOY)/sizeof(uint16_t),    true  }, // 1: FIND_BUOY
  { SEQ_SOS_MORSE,    sizeof(SEQ_SOS_MORSE)/sizeof(uint16_t),    true  }, // 2: SOS
  { SEQ_OBSTACLE,     sizeof(SEQ_OBSTACLE)/sizeof(uint16_t),     false }, // 3: OBSTACLE
  { SEQ_LOW_BAT,      sizeof(SEQ_LOW_BAT)/sizeof(uint16_t),      false }, // 4: LOW_BAT
  { SEQ_ANCHOR,       sizeof(SEQ_ANCHOR)/sizeof(uint16_t),       false }, // 5: ANCHOR_DRIFT
  { SEQ_ACK,          sizeof(SEQ_ACK)/sizeof(uint16_t),          false }, // 6: ACK
  { nullptr,          0, true  }, // 7: CONTINUOUS
  { SEQ_LEAK,         sizeof(SEQ_LEAK)/sizeof(uint16_t),         true  }, // 8: LEAK_ALARM
  { SEQ_MISSION_DONE, sizeof(SEQ_MISSION_DONE)/sizeof(uint16_t), false }, // 9: MISSION_DONE
  { SEQ_WATER_ALARM,  sizeof(SEQ_WATER_ALARM)/sizeof(uint16_t),  false }, // 10: WATER_ALARM
  { SEQ_LOST_LINK,    sizeof(SEQ_LOST_LINK)/sizeof(uint16_t),    false }  // 11: LOST_LINK
};

void triggerSirenPattern(uint8_t pattern, unsigned long maxDurMs, bool isAutoEvent) {
  if (pattern == SIREN_PAT_OFF) {
    activeSirenPattern = SIREN_PAT_OFF;
    digitalWrite(PIN_SIREN_BUZZER, LOW);
    sirenOnSinceMs = 0;
    return;
  }
  if (isAutoEvent && !sirenAutoEventsEnabled &&
      pattern != SIREN_PAT_SOS && pattern != SIREN_PAT_LEAK_ALARM) {
    return;
  }
  // Khong de am nhe de len bao dong khan cap (SOS/LEAK/CONTINUOUS)
  if (isAutoEvent && (activeSirenPattern == SIREN_PAT_SOS ||
                      activeSirenPattern == SIREN_PAT_LEAK_ALARM ||
                      activeSirenPattern == SIREN_PAT_CONTINUOUS)) {
    return;
  }
  if (pattern > SIREN_PAT_LOST_LINK) pattern = SIREN_PAT_ACK;
  activeSirenPattern = pattern;
  sirenPatStartMs    = millis();
  sirenStepTickMs    = sirenPatStartMs;
  sirenStepIdx       = 0;
  sirenOnSinceMs     = sirenPatStartMs;
  sirenPatMaxDurMs   = (maxDurMs > 0) ? maxDurMs :
                       ((pattern == SIREN_PAT_FIND_BUOY) ? 120000UL :
                        (pattern == SIREN_PAT_LEAK_ALARM ? 180000UL : 60000UL));
  digitalWrite(PIN_SIREN_BUZZER, HIGH);
}

void stopSirenPattern() {
  triggerSirenPattern(SIREN_PAT_OFF, 0, false);
}

void updateSirenFsm() {
  if (activeSirenPattern == SIREN_PAT_OFF) {
    if (sirenOnSinceMs > 0) {
      digitalWrite(PIN_SIREN_BUZZER, LOW);
      sirenOnSinceMs = 0;
    }
    return;
  }
  unsigned long now = millis();
  if ((now - sirenPatStartMs) >= sirenPatMaxDurMs) {
    stopSirenPattern();
    Serial.println(F("[USV-SIREN] Het thoi gian phat coi tu dong -> Ngat tiet kiem pin."));
    return;
  }
  if (activeSirenPattern == SIREN_PAT_CONTINUOUS) {
    digitalWrite(PIN_SIREN_BUZZER, HIGH);
    return;
  }
  const SirenSeqDef &def = SIREN_TABLES[activeSirenPattern];
  if (!def.stepsMs || def.count == 0) {
    stopSirenPattern();
    return;
  }
  uint16_t stepDur = def.stepsMs[sirenStepIdx];
  if (now - sirenStepTickMs >= (unsigned long)stepDur) {
    sirenStepTickMs = now;
    sirenStepIdx++;
    if (sirenStepIdx >= def.count) {
      if (def.loop) {
        sirenStepIdx = 0;
      } else {
        stopSirenPattern();
        return;
      }
    }
    digitalWrite(PIN_SIREN_BUZZER, ((sirenStepIdx % 2) == 0) ? HIGH : LOW);
  }
}

uint8_t getActiveSirenPattern() {
  return activeSirenPattern;
}

// =========================================================================
// 6C. ĐẾM COULOMB & PHÂN TẦNG TIẾT KIỆM ĐIỆN (<30% CẮT CAM, <20% AUTO RTH)
// =========================================================================
void updateCoulombAndTieredPower() {
  static unsigned long lastCoulombMs = 0;
  unsigned long now = millis();
  if (lastCoulombMs == 0) {
    lastCoulombMs = now;
    if (batValid && valVolt3S > 2.5f) {
      coulombState.initFromVoltage(valVolt3S, forcedBatteryCells);
    }
    return;
  }
  unsigned long dtMs = now - lastCoulombMs;
  if (dtMs < 200UL) return;
  lastCoulombMs = now;

  if (!batValid || valVolt3S < 2.5f) {
    camCutoffActive = false;
    simActivePushIntervalMs = GSHEETS_PUSH_INTERVAL_MS;
    return;
  }

  float idleFloorA = (curMotor != 0 || curMotorMaxAbs > 0) ? 0.35f : 0.0f;
  float loadA  = acs712Valid
    ? (max(0.0f, valSignedAmp) + idleFloorA)
    : (((curMotor != 0 || curMotorMaxAbs > 0) ? ((float)max(abs(curMotor), curMotorMaxAbs) / 255.0f * 1.4f + 0.35f) : 0.0f));
  float chargeA = solarChargingActive ? max(0.0f, valSolarAmp) : 0.0f;
  coulombState.updateSample(valVolt3S, loadA, chargeA, dtMs, forcedBatteryCells);

  int effSoc = coulombState.socPct;
  // Tầng 1 Power-Saving (< 30% SOC): Cắt nguồn ESP32-CAM, giới hạn ga 60%, giãn chu kỳ 4G 15s
  if (effSoc < BAT_SOC_CAM_CUTOFF_PCT) {
    if (!camCutoffActive) {
      camCutoffActive = true;
      if (PIN_CAM_PWR_EN >= 0) digitalWrite(PIN_CAM_PWR_EN, LOW);
      simActivePushIntervalMs = 15000UL;
      Serial.printf("[USV-POWER] Pin SOC=%d%% (<%d%%) -> Cat nguon ESP32-CAM, gioi han ga 60%% & gian 4G 15s!\n",
                    effSoc, BAT_SOC_CAM_CUTOFF_PCT);
    }
    if (now - lastLowBatChirpMs >= 30000UL) {
      lastLowBatChirpMs = now;
      portENTER_CRITICAL(&dataMux);
      reqSirenPat   = SIREN_PAT_LOW_BAT;
      reqSirenDurMs = 1000UL;
      reqSirenAuto  = true;
      portEXIT_CRITICAL(&dataMux);
    }
  } else if (camCutoffActive && effSoc >= (BAT_SOC_CAM_CUTOFF_PCT + 5) && !leakAlertActive) {
    camCutoffActive = false;
    if (PIN_CAM_PWR_EN >= 0) digitalWrite(PIN_CAM_PWR_EN, HIGH);
    simActivePushIntervalMs = GSHEETS_PUSH_INTERVAL_MS;
    Serial.printf("[USV-POWER] Pin hoi phuc SOC=%d%% -> Khoi phuc nguon CAM & chu ky 4G 5s.\n", effSoc);
  }

  // Tầng 2 Forced Return-to-Home (< 20% SOC): Yêu cầu Core 1 thu tời & quay về Home GPS
  if (!batTier3CutoffActive && !returnHomeActive && effSoc < BAT_SOC_FORCE_RTH_PCT) {
    bool homeOk = false;
    bool fixOk = false;
    float hDist = 0.0f;
    portENTER_CRITICAL(&dataMux);
    fixOk  = gpsFixValid;
    homeOk = (homeGpsLat != 0.0 || homeGpsLng != 0.0);
    hDist  = homeDistanceM;
    portEXIT_CRITICAL(&dataMux);
    if (fixOk && homeOk && hDist > 4.0f) {
      reqForceRth = true;
    }
  }
}

// =========================================================================
// 6D. CẢM BIẾN RÒ RỈ NƯỚC TRONG KHOANG IP67 (LEAK GUARD KHẨN CẤP)
// =========================================================================
void triggerLeakAlarm(const char* reason) {
  if (!leakAlertActive) {
    Serial.printf("[USV-LEAK-CRITICAL] *** PHAT HIEN RO NUOC KHOANG IP67 (%s)! ***\n",
                  reason ? reason : "SENSOR");
  }
  leakAlertActive = true;
  camCutoffActive = true;
  if (PIN_CAM_PWR_EN >= 0) digitalWrite(PIN_CAM_PWR_EN, LOW);
  if (PIN_CLEAN_PUMP >= 0) digitalWrite(PIN_CLEAN_PUMP, LOW);
  if (PIN_SAMPLE_PUMP >= 0) digitalWrite(PIN_SAMPLE_PUMP, LOW);
  if (PIN_PH_PWR_EN >= 0)  digitalWrite(PIN_PH_PWR_EN, LOW);
  if (PIN_TDS_PWR_EN >= 0) digitalWrite(PIN_TDS_PWR_EN, LOW);
  // Ủy thác Servo/Motor/Winch/Siren về Core 1 để đảm bảo an toàn luồng
  reqLeakFailsafe = true;
}

void updateLeakDetection() {
  if (PIN_LEAK_SENSOR < 0) return;
  static unsigned long leakLowSinceMs = 0;
  unsigned long now = millis();
  if (digitalRead(PIN_LEAK_SENSOR) == LOW) {
    if (leakLowSinceMs == 0) leakLowSinceMs = now;
    else if (now - leakLowSinceMs >= 1500UL) {
      triggerLeakAlarm("GPIO_IP67_ELECTRODE");
    }
  } else {
    leakLowSinceMs = 0;
  }
}
