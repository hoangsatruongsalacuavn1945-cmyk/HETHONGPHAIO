#include "config_pins.h"

// =========================================================================
// 3. NGẮT PHẦN CỨNG 2 CÔNG TẮC HÀNH TRÌNH T125 (GPIO 38 & GPIO 39 - ACTIVE LOW)
// =========================================================================
void IRAM_ATTR isrBottomMud() {
  uint64_t nowUs = (uint64_t)esp_timer_get_time();
  if ((nowUs - lastIsrMudUs) > 45000ULL) {
    lastIsrMudUs = nowUs;
    if (winchMode == 1 && gpio_get_level((gpio_num_t)PIN_CT1_BOTTOM) == 0) {
      trigBottomMud = true;
    }
  }
}

void IRAM_ATTR isrTopHome() {
  uint64_t nowUs = (uint64_t)esp_timer_get_time();
  if ((nowUs - lastIsrHomeUs) > 45000ULL) {
    lastIsrHomeUs = nowUs;
    if (winchMode == 2 && gpio_get_level((gpio_num_t)PIN_CT2_TOP_HOME) == 0) {
      trigTopHome = true;
    }
  }
}


void driveWinchVariable(int action, int speedDelta) {
  // 1. Tier 3: Cắt tải tời khẩn cấp khi pin kiệt
  if (batValid && valVolt3S > 1.0f && (calcBatteryCellVolt(valVolt3S, forcedBatteryCells) < BAT_CELL_TIER3_CUTOFF_V || batTier3CutoffActive)) {
    winchServo.write(90);
    winchMode = 0;
    return;
  }
  // Khóa tời trong thời gian làm mát sau Brownout Reset
  if ((action == 1 || action == 2) && brownoutCooldownUntil != 0 && (long)(millis() - brownoutCooldownUntil) < 0) {
    winchServo.write(90);
    winchMode = 0;
    return;
  }
  speedDelta = constrain(speedDelta, 12, 60);
  if (action == 1) {
    // 2. An toàn góc nghiêng: Không hạ tời khi thuyền nghiêng lớn (>40°) tránh quấn cáp vào chân vịt
    if (abs(valRoll) > 40.0f || abs(valPitch) > 40.0f) {
      winchServo.write(90);
      winchMode = 0;
      Serial.println(F("[USV-WINCH] Tu choi ha toi: Thuyen dang nghieng > 40 do!"));
      return;
    }
    // 3. Giới hạn độ sâu an toàn 2.40m: Chống tời hết dây làm đứt/đảo chiều cuộn cáp
    if (winchDepthM >= 2.40f) {
      winchServo.write(90);
      winchMode = 0;
      Serial.println(F("[USV-WINCH] Da dat do sau toi da 2.40m! Tu dong dung ha toi."));
      return;
    }
    if (mudBottomLatched) {
      winchServo.write(90);
      winchMode = 0;
      return;
    }
    if (winchMode != 1) winchStartTick = millis();
    winchMode = 1;
    winchServo.write(90 + speedDelta); // Nhả cáp hạ lồng
  } else if (action == 2) {
    mudBottomLatched = false;
    unsigned long now = millis();
    if (digitalRead(PIN_CT2_TOP_HOME) == LOW) {
      winchServo.write(90);
      winchMode        = 0;
      winchDepthM      = 0.00f;
      winchFaultActive = false;
      return;
    }
    if (winchMode != 2) {
      winchStartTick = now;
      winchMode = 2;
    }
    // 4. Giới hạn thu tời kép (Dual-Redundancy Home Stop): chỉ kích khi ĐANG thu (winchMode == 2) >= 1500ms
    if (winchMode == 2 && winchDepthM <= 0.02f && (now - winchStartTick >= 1500UL)) {
      winchServo.write(90);
      winchMode   = 0;
      winchDepthM = 0.00f;
      return;
    }
    winchServo.write(90 - speedDelta); // Cuốn cáp thu lồng
  } else {
    winchMode = 0;
    winchServo.write(90);
  }
}

void driveWinch(int action) {
  driveWinchVariable(action, 45);
}



void startAutoProfiling() {
  if (autoStage != AUTO_STAGE_OFF && autoStage != AUTO_STAGE_COMPLETED) return;
  Serial.println("[USV-AUTO] Bat dau quy trinh Auto do 3 tang nuoc (Co bu ap & giam toc mem)...");
  mudBottomLatched = false;
  autoStage        = AUTO_STAGE_HOMING_START;
  autoStageTick    = millis();
  driveWinch(WINCH_CMD_HOME);
}

void stopAutoProfiling() {
  autoCmdLatched = false;
  if (autoStage != AUTO_STAGE_OFF) {
    autoStage = AUTO_STAGE_OFF;
    driveWinch(WINCH_CMD_STOP);
    Serial.println("[USV-AUTO] Da dung che do Auto do 3 tang.");
  }
}

void updateWinchAndAutoProfile() {
  unsigned long now = millis();
  updateWinchDepthEstimate();

  // 1. Xác nhận ngắt CT1 (Active-LOW: Khi đang hạ tời mà CT1 chạm đáy đóng xuống GND -> Nhấc nhẹ 5cm)
  if (trigBottomMud) {
    trigBottomMud = false;
    if (winchMode == 1 && digitalRead(PIN_CT1_BOTTOM) == LOW) {
      mudBottomLatched   = true;
      winchServo.write(45);
      winchMode          = 0;
      isReliftingFromMud = true;
      reliftStart        = now;
      triggerSirenPattern(SIREN_PAT_ACK, 0, true);
      Serial.println("[USV-WINCH] CT1(38) Cham bun day! Dang nhac nhe 5cm...");

      if (autoStage == AUTO_STAGE_MOVE_BOT) {
        autoStage     = AUTO_STAGE_LIFT_BOT;
        autoStageTick = now;
      }
    }
  }

  if (isReliftingFromMud) {
    if (digitalRead(PIN_CT2_TOP_HOME) == LOW || (now - reliftStart >= MUD_RELIFT_TIME_MS)) {
      isReliftingFromMud = false;
      winchServo.write(90);
      winchMode = 0;
      if (digitalRead(PIN_CT2_TOP_HOME) == LOW) {
        winchDepthM      = 0.00f;
        winchFaultActive = false;
      }
    }
  }

  // 2. Xác nhận ngắt CT2 (Về sát gầm sàn Home -> Phanh dừng ngay & Reset mốc 0.00m)
  if (trigTopHome || (winchMode == 2 && digitalRead(PIN_CT2_TOP_HOME) == LOW)) {
    bool wasRunning = (winchMode != 0);
    trigTopHome = false;
    winchHomingLatched = false;
    winchFaultActive   = false;
    winchServo.write(90);
    winchMode   = 0;
    winchDepthM = 0.00f;
    if (wasRunning && autoStage == AUTO_STAGE_OFF) triggerSirenPattern(SIREN_PAT_ACK, 0, true);
  }

  // 3. Bảo vệ chống chạy tời quá thời gian tối đa (25 giây)
  if (winchMode != 0 && (now - winchStartTick >= WINCH_MAX_RUN_TIME_MS)) {
    Serial.println("[USV-WARN] Qua thoi gian chay toi an toan (25s)! Tu dong dung toi.");
    winchHomingLatched = false;
    bool wasHoming = (winchMode == 2);
    driveWinch(WINCH_CMD_STOP);
    if (wasHoming && digitalRead(PIN_CT2_TOP_HOME) != LOW) {
      winchFaultActive = true;
      Serial.println("[USV-WINCH-FAULT] Timeout 25s thu toi nhung CT2 chua kich hoat!");
    }
    if (autoStage != AUTO_STAGE_OFF) {
      if (autoStage != AUTO_STAGE_RETURN_HOME) {
        autoStage     = AUTO_STAGE_RETURN_HOME;
        autoStageTick = now;
        driveWinch(WINCH_CMD_HOME);
      } else {
        autoStage      = AUTO_STAGE_COMPLETED;
        autoCmdLatched = true;
      }
    }
  }

  // Toi tung nac do phan giai cao 10cm
  if (winchInchUntilMs != 0 && (long)(now - winchInchUntilMs) >= 0) {
    winchInchUntilMs = 0;
    driveWinch(WINCH_CMD_STOP);
    Serial.println("[USV-WINCH] Hoan tat nac ha/thu toi 10cm.");
  }

  // Tự động giữ vị trí Neo Ảo Điện tử (Dynamic Positioning - Marine Station Keeping - S-07)
  // Ma trận ưu tiên: Manual < Auto 3 tầng < DP < RTH < Low-battery derating < E-Stop
  static bool anchorCorrecting = false;
  if (virtualAnchorActive) {
    double latSnap, lngSnap;
    bool fixSnap;
    float hdgSnap;
    portENTER_CRITICAL(&dataMux);
    latSnap = gpsLat;
    lngSnap = gpsLng;
    fixSnap = gpsFixValid;
    hdgSnap = valHeading;
    portEXIT_CRITICAL(&dataMux);

    bool gpsQualityOk = fixSnap && (gpsSats >= 6) && (gpsHdop <= 2.5f);
    if (!gpsQualityOk) {
      // Mất GPS FIX hoặc độ chính xác thấp (sats < 6 hoặc HDOP > 2.5) -> dừng động cơ an toàn thay vì chạy mù.
      cmdMotor = 0;
      anchorCorrecting = false;
      headingHoldActive = false;
    } else if (!returnHomeActive && obsState < OBS_AVOID_BRAKE && (autoStage == AUTO_STAGE_OFF || autoStage == AUTO_STAGE_COMPLETED)) {
      float anchorDist = calcGpsDistanceMeters(latSnap, lngSnap, virtualAnchorLat, virtualAnchorLng);
      // Vùng trễ Hysteresis: kích hoạt khi trôi > dpActivateRadiusM (2.5m), dừng đẩy khi vào bán kính an toàn <= dpSafeRadiusM (1.5m)
      if (anchorDist > dpActivateRadiusM) {
        anchorCorrecting = true;
        static unsigned long lastAnchorSirenMs = 0;
        if (anchorDist > dpActivateRadiusM * 1.4f && (lastAnchorSirenMs == 0 || (now - lastAnchorSirenMs >= 25000UL))) {
          lastAnchorSirenMs = now;
          triggerSirenPattern(SIREN_PAT_ANCHOR_DRIFT, 1000UL, true);
        }
      } else if (anchorDist <= dpSafeRadiusM) {
        anchorCorrecting = false;
      }

      if (anchorCorrecting) {
        float tBearing = calcGpsBearingDegrees(latSnap, lngSnap, virtualAnchorLat, virtualAnchorLng);
        targetHeadingDeg  = tBearing;
        if (obsState < OBS_WARN_SLOW) headingHoldActive = true;

        // Tính góc lệch hướng mũi thuyền so với hướng trạm Neo
        float hdgErr = fabsf(calcHeadingShortestError(targetHeadingDeg, hdgSnap));
        if (hdgErr > 55.0f) {
          // Mũi thuyền đang quay lệch lớn -> ga nhẹ 65 để bánh lái xoay thuyền trước, tránh lao xa điểm neo!
          cmdMotor = 65;
        } else {
          // Đã hướng về điểm Neo -> ga tỷ lệ theo khoảng cách trôi (từ 75 đến 150)
          float propThrust = 75.0f + constrain((anchorDist - dpSafeRadiusM) * 25.0f, 0.0f, 75.0f);
          cmdMotor = (int)propThrust;
        }
      } else {
        cmdMotor = 0;
        headingHoldActive = false; // Trong vùng neo an toàn: thả trôi êm dịu, không ghì servo bánh lái
      }
    }
  } else {
    anchorCorrecting = false;
  }

  // P3-3.3: Máy trạng thái Sục rửa đầu dò tự động 30s Non-blocking (hỗ trợ cả phần cứng relay lẫn quy trình chờ ổn định phần mềm)
  if (cleanState != CLEAN_IDLE) {
    unsigned long cElapsed = now - cleanStepStartMs;
    if (PIN_CLEAN_PUMP >= 0) {
      digitalWrite(PIN_CLEAN_PUMP, (cleanState == CLEAN_WASH_PUMP) ? HIGH : LOW);
    }
    if (cleanState == CLEAN_WASH_PUMP && cElapsed >= 10000UL) {
      cleanState = CLEAN_AIR_FLUSH;
      cleanStepStartMs = now;
      Serial.println("[USV-CLEAN] Buoc 2/3: Suc khi lam sach mang bam dau do (10s)...");
    } else if (cleanState == CLEAN_AIR_FLUSH && cElapsed >= 10000UL) {
      cleanState = CLEAN_SETTLE;
      cleanStepStartMs = now;
      Serial.println("[USV-CLEAN] Buoc 3/3: Cho on dinh dien cuc truoc khi doc lai (10s)...");
    } else if (cleanState == CLEAN_SETTLE && cElapsed >= 10000UL) {
      cleanState = CLEAN_IDLE;
      if (PIN_CLEAN_PUMP >= 0) digitalWrite(PIN_CLEAN_PUMP, LOW);
      triggerSirenPattern(SIREN_PAT_ACK, 0, true);
      Serial.println("[USV-CLEAN] Hoan tat chu trinh suc rua dau do 30s!");
    }
  } else {
    if (PIN_CLEAN_PUMP >= 0) digitalWrite(PIN_CLEAN_PUMP, LOW);
  }

  // P3-3.4: Máy trạng thái Bơm lấy mẫu nước tự động Non-blocking (hỗ trợ cả relay phần cứng và quy trình phần mềm)
  if (sampleState != SAMPLE_IDLE) {
    unsigned long sElapsed = now - sampleStepStartMs;
    if (PIN_SAMPLE_PUMP >= 0) {
      digitalWrite(PIN_SAMPLE_PUMP, (sampleState == SAMPLE_FLUSH_PIPE || sampleState == SAMPLE_FILL_BOTTLE) ? HIGH : LOW);
    }
    if (sampleState == SAMPLE_FLUSH_PIPE && sElapsed >= 5000UL) {
      sampleState = SAMPLE_FILL_BOTTLE;
      sampleStepStartMs = now;
      Serial.printf("[USV-SAMPLE] Buoc 2/2: Dang bom lay mau nuoc vao chai #%u tai do sau %.2fm (15s)...\n",
                    (unsigned int)sampleBottleIdx, winchDepthM);
    } else if (sampleState == SAMPLE_FILL_BOTTLE && sElapsed >= 15000UL) {
      sampleState = SAMPLE_IDLE;
      if (PIN_SAMPLE_PUMP >= 0) digitalWrite(PIN_SAMPLE_PUMP, LOW);
      triggerSirenPattern(SIREN_PAT_ACK, 0, true);
      double latSnap, lngSnap;
      float phSnap, tdsSnap, ntuSnap;
      portENTER_CRITICAL(&dataMux);
      latSnap = gpsLat; lngSnap = gpsLng;
      phSnap = valPH; tdsSnap = valTDS; ntuSnap = valNTU;
      portEXIT_CRITICAL(&dataMux);
      Serial.printf("[USV-SAMPLE] HOAN TAT LAY MAU CHAI #%u | DoSau=%.2fm | GPS=(%.5f,%.5f) | pH=%.2f TDS=%.0f NTU=%.0f\n",
                    (unsigned int)sampleBottleIdx, winchDepthM, latSnap, lngSnap, phSnap, tdsSnap, ntuSnap);
    }
  } else {
    if (PIN_SAMPLE_PUMP >= 0) digitalWrite(PIN_SAMPLE_PUMP, LOW);
  }

  // 4. Máy trạng thái Auto đo 3 tầng nước (Ưu tiên cảm biến độ sâu thật MS5837/AS5600, dự phòng thời gian bù áp)
  if (autoStage == AUTO_STAGE_OFF || autoStage == AUTO_STAGE_COMPLETED) return;

  unsigned long surfTargetMs = getVoltageCompensatedDuration(1500);
  unsigned long midTargetMs  = getVoltageCompensatedDuration(2500);
  unsigned long elapsed      = now - autoStageTick;
  bool hasRealDepth = (hasMS5837 && ms5837Tared) || hasAS5600;

  switch (autoStage) {
    case AUTO_STAGE_HOMING_START:
      if (digitalRead(PIN_CT2_TOP_HOME) == LOW || elapsed >= 4000) {
        driveWinch(WINCH_CMD_STOP);
        mudBottomLatched = false;
        winchDepthM      = 0.00f;
        autoStage        = AUTO_STAGE_MOVE_SURF;
        autoStageTick    = now;
        driveWinchVariable(WINCH_CMD_DOWN, 45);
      }
      break;

    case AUTO_STAGE_MOVE_SURF:
      if ((hasRealDepth && winchDepthM >= 0.22f) || (!hasRealDepth && elapsed + 350 >= surfTargetMs && elapsed < surfTargetMs)) {
        driveWinchVariable(WINCH_CMD_DOWN, 20);
      }
      if ((hasRealDepth && winchDepthM >= 0.30f) || elapsed >= surfTargetMs || mudBottomLatched) {
        driveWinch(WINCH_CMD_STOP);
        if (!hasRealDepth) winchDepthM = 0.30f; // Fix #C7: không ghi đè số đo thật từ MS5837/AS5600
        autoStage     = AUTO_STAGE_WAIT_SURF;
        autoStageTick = now;
      }
      break;

    case AUTO_STAGE_WAIT_SURF:
      if (elapsed >= 2500) {
        saveWaterLayerSample(layerSurface, "l1");
        Serial.printf("[USV-AUTO] Tang Mat (%.2fm): pH=%.2f, TDS=%.0f, NTU=%.0f, Temp=%.1f, DO=%.2fmg/L\n",
                      winchDepthM, layerSurface.ph, layerSurface.tds, layerSurface.ntu, layerSurface.temp, layerSurface.doMgL);
        autoStage     = AUTO_STAGE_MOVE_MID;
        autoStageTick = now;
        driveWinchVariable(WINCH_CMD_DOWN, 45);
      }
      break;

    case AUTO_STAGE_MOVE_MID:
      if ((hasRealDepth && winchDepthM >= 0.85f) || (!hasRealDepth && elapsed + 400 >= midTargetMs && elapsed < midTargetMs)) {
        driveWinchVariable(WINCH_CMD_DOWN, 20);
      }
      if ((hasRealDepth && winchDepthM >= 1.00f) || elapsed >= midTargetMs || mudBottomLatched) {
        driveWinch(WINCH_CMD_STOP);
        if (!hasRealDepth) winchDepthM = 1.00f;
        autoStage     = AUTO_STAGE_WAIT_MID;
        autoStageTick = now;
      }
      break;

    case AUTO_STAGE_WAIT_MID:
      if (elapsed >= 2500) {
        saveWaterLayerSample(layerMiddle, "l2");
        Serial.printf("[USV-AUTO] Tang Giua (%.2fm): pH=%.2f, TDS=%.0f, NTU=%.0f, Temp=%.1f, DO=%.2fmg/L\n",
                      winchDepthM, layerMiddle.ph, layerMiddle.tds, layerMiddle.ntu, layerMiddle.temp, layerMiddle.doMgL);
        if (mudBottomLatched) {
          autoStage     = AUTO_STAGE_WAIT_BOT;
          autoStageTick = now;
        } else {
          autoStage     = AUTO_STAGE_MOVE_BOT;
          autoStageTick = now;
          driveWinchVariable(WINCH_CMD_DOWN, 40);
        }
      }
      break;

    case AUTO_STAGE_MOVE_BOT:
      if ((hasRealDepth && winchDepthM >= 1.80f) || mudBottomLatched || elapsed >= 3500) {
        driveWinch(WINCH_CMD_STOP);
        if (!hasRealDepth) winchDepthM = 1.80f;
        autoStage     = AUTO_STAGE_WAIT_BOT;
        autoStageTick = now;
      }
      break;

    case AUTO_STAGE_LIFT_BOT:
      if (!isReliftingFromMud) {
        autoStage     = AUTO_STAGE_WAIT_BOT;
        autoStageTick = now;
      }
      break;

    case AUTO_STAGE_WAIT_BOT:
      if (elapsed >= 2500) {
        saveWaterLayerSample(layerBottom, "l3");
        saveWaterProfileBlobToNvs();
        Serial.printf("[USV-AUTO] Tang Day (%.2fm): pH=%.2f, TDS=%.0f, NTU=%.0f, Temp=%.1f, DO=%.2fmg/L\n",
                      winchDepthM, layerBottom.ph, layerBottom.tds, layerBottom.ntu, layerBottom.temp, layerBottom.doMgL);
        if (loraReady) {
          char prfBuf[210];
          int len = snprintf(prfBuf, sizeof(prfBuf) - 5,
                             "PRF:%.2f,%.0f,%.0f,%.1f,%.2f;%.2f,%.0f,%.0f,%.1f,%.2f;%.2f,%.0f,%.0f,%.1f,%.2f",
                             layerSurface.ph, layerSurface.tds, layerSurface.ntu, layerSurface.temp, layerSurface.doMgL,
                             layerMiddle.ph,  layerMiddle.tds,  layerMiddle.ntu,  layerMiddle.temp,  layerMiddle.doMgL,
                             layerBottom.ph,  layerBottom.tds,  layerBottom.ntu,  layerBottom.temp,  layerBottom.doMgL);
          if (len > 0) {
            if (len >= (int)sizeof(prfBuf) - 5) len = (int)sizeof(prfBuf) - 6;
            uint8_t crc = calcKeyedCRC8(prfBuf, (size_t)len);
            snprintf(prfBuf + len, 5, "*%02X", crc);
            if (!sendLoRaPacketSafe(prfBuf)) {
              copyStringSafe(pendingPrfLoRaBuf, sizeof(pendingPrfLoRaBuf), prfBuf);
              pendingPrfLoRa = true;
            } else {
              lastLoraTx = millis();
              Serial.printf("[USV-TX-PRF] %s (QUEUED_OK)\n", prfBuf);
            }
          }
        }
        portENTER_CRITICAL(&dataMux);
        pendingGsProfile = true;
        portEXIT_CRITICAL(&dataMux);
        autoStage        = AUTO_STAGE_RETURN_HOME;
        autoStageTick    = now;
        driveWinch(WINCH_CMD_HOME);
      }
      break;

    case AUTO_STAGE_RETURN_HOME: {
      unsigned long homeTimeoutMs = min((unsigned long)WINCH_MAX_RUN_TIME_MS, getVoltageCompensatedDuration(12000UL));
      if (digitalRead(PIN_CT2_TOP_HOME) == LOW) {
        driveWinch(WINCH_CMD_STOP);
        winchDepthM      = 0.00f;
        winchFaultActive = false;
        autoStage        = AUTO_STAGE_COMPLETED;
        // GIU LATCH = true: Trạm Bờ còn gửi W=3 trong 1-2 gói nữa trước khi nhận
        // được gói COMPLETED. Nếu nhả latch ngay, Auto sẽ tự khởi động lại lần nữa.
        // Latch chỉ nhả khi nhận W != 3 (lệnh DỪNG) ở applyIncomingCommand().
        autoCmdLatched   = true;
        triggerSirenPattern(SIREN_PAT_MISSION_DONE, 1200UL, true);
        Serial.println("[USV-AUTO] Hoan tat do 3 tang! Da thu long ve Home (0.00m) an toan.");
      } else if (elapsed >= homeTimeoutMs) {
        driveWinch(WINCH_CMD_STOP);
        winchFaultActive = true;
        autoStage        = AUTO_STAGE_COMPLETED;
        autoCmdLatched   = true;
        triggerSirenPattern(SIREN_PAT_LOW_BAT, 1200UL, true);
        Serial.printf("[USV-WINCH-FAULT] Timeout thu toi AUTO (%lums) khi CT2 chua cham Home (depth=%.2fm)!\n",
                      homeTimeoutMs, winchDepthM);
      }
      break;
    }

    default:
      break;
  }
}

