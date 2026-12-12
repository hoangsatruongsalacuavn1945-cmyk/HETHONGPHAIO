#include "config_pins.h"

// =========================================================================
// 4. HÀM ĐIỀU KHIỂN ĐỘNG CƠ & TỜI (CÓ BÙ ÁP, ĐO ĐỘ SÂU & P-CONTROL)
// =========================================================================
void writeMotorPWM(int pwmVal) {
  ledcWrite(MOTOR_LEDC_CH, constrain(pwmVal, 0, 255));
}

#if USE_DUAL_MOTOR_L298N
struct DualMotorChGuard {
  int lastDir;
  unsigned long zeroSinceMs;
  unsigned long reversalHoldUntilMs;
};
static DualMotorChGuard dualChGuard[2] = {{0, 0, 0}, {0, 0, 0}};

static int driveDualChannelHw(uint8_t idx, int rawPwm, int capPwm, int inA, int inB, uint8_t ledcCh, unsigned long nowMs) {
  DualMotorChGuard &g = dualChGuard[idx];
  int newDir = (rawPwm >= 8) ? 1 : ((rawPwm <= -8) ? -1 : 0);

  if (newDir == 0) {
    if (g.zeroSinceMs == 0) g.zeroSinceMs = nowMs;
  } else {
    if (g.lastDir != 0 && g.lastDir != newDir) {
      ledcWrite(ledcCh, 0);
      digitalWrite(inA, LOW);
      digitalWrite(inB, LOW);
      delayMicroseconds(50);
      unsigned long zeroElapsed = (g.zeroSinceMs > 0) ? (nowMs - g.zeroSinceMs) : 0UL;
      if (jamState == JAM_NORMAL && zeroElapsed < 220UL) {
        g.reversalHoldUntilMs = nowMs + (220UL - zeroElapsed);
      }
    }
    g.zeroSinceMs = 0;
    g.lastDir = newDir;
  }

  if (jamState == JAM_NORMAL && g.reversalHoldUntilMs != 0 && (long)(nowMs - g.reversalHoldUntilMs) < 0) {
    ledcWrite(ledcCh, 0);
    digitalWrite(inA, LOW);
    digitalWrite(inB, LOW);
    return 0;
  }
  if (g.reversalHoldUntilMs != 0 && (long)(nowMs - g.reversalHoldUntilMs) >= 0) {
    g.reversalHoldUntilMs = 0;
  }

  int absOut = 0;
  if (abs(rawPwm) >= 8) {
    if (jamState == JAM_NORMAL) {
      absOut = map(abs(rawPwm), 8, 255, 58, MOTOR_MAX_SAFE_PWM);
    } else {
      absOut = constrain(abs(rawPwm), 58, MOTOR_MAX_SAFE_PWM);
    }
    absOut = constrain(absOut, 0, capPwm);
  }

  if (rawPwm >= 8 && absOut > 0) {
    digitalWrite(inA, HIGH);
    digitalWrite(inB, LOW);
    ledcWrite(ledcCh, absOut);
    return absOut;
  } else if (rawPwm <= -8 && absOut > 0) {
    digitalWrite(inA, LOW);
    digitalWrite(inB, HIGH);
    ledcWrite(ledcCh, absOut);
    return -absOut;
  } else {
    digitalWrite(inA, LOW);
    digitalWrite(inB, LOW);
    ledcWrite(ledcCh, 0);
    return 0;
  }
}
#endif

void driveDualMotorRaw(int leftPwm, int rightPwm) {
#if USE_DUAL_MOTOR_L298N
  leftPwm  = constrain(leftPwm,  -255, 255);
  rightPwm = constrain(rightPwm, -255, 255);

  unsigned long nowMs = millis();

  // Khóa động cơ 6 giây sau Brownout Reset để ổn định nguồn LiPo & tụ lọc
  if (brownoutCooldownUntil != 0 && (long)(nowMs - brownoutCooldownUntil) < 0) {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    ledcWrite(MOTOR_LEDC_CH, 0);
    digitalWrite(PIN_MOTOR_R_IN3, LOW);
    digitalWrite(PIN_MOTOR_R_IN4, LOW);
    ledcWrite(MOTOR_R_LEDC_CH, 0);
    curMotor = 0;
    curMotorMaxAbs = 0;
    return;
  }

  // Tier 3: Cắt nguồn động cơ khẩn cấp (< 3.15V/cell)
  if (batTier3CutoffActive || (batValid && valVolt3S > 1.0f && calcBatteryCellVolt(valVolt3S, forcedBatteryCells) < BAT_CELL_TIER3_CUTOFF_V)) {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    ledcWrite(MOTOR_LEDC_CH, 0);
    digitalWrite(PIN_MOTOR_R_IN3, LOW);
    digitalWrite(PIN_MOTOR_R_IN4, LOW);
    ledcWrite(MOTOR_R_LEDC_CH, 0);
    curMotor = 0;
    curMotorMaxAbs = 0;
    return;
  }

  int capPwm = MOTOR_MAX_SAFE_PWM;
  // Tier 1: Cảnh báo & giới hạn công suất (< 3.40V/cell)
  if (batValid && valVolt3S > 1.0f && calcBatteryCellVolt(valVolt3S, forcedBatteryCells) < BAT_CELL_TIER1_WARN_V) {
    capPwm = min(capPwm, 140);
  }
  // Solar Eco / Thermal Eco / Post-Tier3 Recovery Boost Inrush Derating
  if (solarEcoMode || thermalEcoActive || (tier3RecoveredAtMs > 0 && (nowMs - tier3RecoveredAtMs < 15000UL))) {
    capPwm = min(capPwm, 125);
  }
  // PRO Tier 2 ECO (< 3.70V/cell sustained > 5s): -30% propulsion PWM cap
  if (proEcoDerateActive) {
    const int cap70 = (MOTOR_MAX_SAFE_PWM * 70) / 100;
    capPwm = min(capPwm, cap70);
  }
  // Tầng tiết kiệm điện SOC < 30%: giới hạn tốc độ xuống tối đa 60%
  if (camCutoffActive) {
    const int cap60 = (MOTOR_MAX_SAFE_PWM * 60) / 100;
    capPwm = min(capPwm, cap60);
  }
  // Khóa liên động an toàn cơ khí khi hạ tời
  if (winchDepthM > 0.45f || winchMode != 0) {
    capPwm = min(capPwm, 160);
  }

  int leftOut  = driveDualChannelHw(0, leftPwm,  capPwm, PIN_MOTOR_IN1,   PIN_MOTOR_IN2,   MOTOR_LEDC_CH,   nowMs);
  int rightOut = driveDualChannelHw(1, rightPwm, capPwm, PIN_MOTOR_R_IN3, PIN_MOTOR_R_IN4, MOTOR_R_LEDC_CH, nowMs);
  curMotor       = (leftOut + rightOut) / 2;
  curMotorMaxAbs = max(abs(leftOut), abs(rightOut));
#else
  (void)rightPwm;
  driveMotor(leftPwm);
#endif
}

void applyDifferentialCommand(int motorCmd, int rudderDeg) {
  motorCmd  = constrain(motorCmd, -255, 255);
  rudderDeg = constrain(rudderDeg, 45, 135);

  float tNorm = constrain((float)motorCmd / 255.0f, -1.0f, 1.0f);
  float tExpo = 0.65f * tNorm + 0.35f * tNorm * tNorm * tNorm;
  float thr   = tExpo * 255.0f;

  float rNorm = constrain(((float)rudderDeg - 90.0f) / 45.0f, -1.0f, 1.0f);
  if (fabsf(rNorm) < 0.04f) rNorm = 0.0f;
  float turn  = 0.65f * rNorm + 0.35f * rNorm * rNorm * rNorm;
  const float turnGain = 175.0f;

  float left  = thr + turn * turnGain;
  float right = thr - turn * turnGain;
  float maxMag = max(fabsf(left), fabsf(right));
  if (maxMag > 255.0f) {
    float scale = 255.0f / maxMag;
    left  *= scale;
    right *= scale;
  }
  targetMotorL = constrain((int)lroundf(left),  -255, 255);
  targetMotorR = constrain((int)lroundf(right), -255, 255);
}

void updateSmoothDualMotor() {
#if USE_DUAL_MOTOR_L298N
  if (jamState != JAM_NORMAL || reverseDebrisActive) return;

  if (fabsf(valRoll) > 60.0f || fabsf(valPitch) > 60.0f) {
    targetMotorL = 0;
    targetMotorR = 0;
    curMotorL    = 0;
    curMotorR    = 0;
    driveDualMotorRaw(0, 0);
    return;
  }

  static unsigned long lastDualSmoothMs = 0;
  unsigned long now = millis();
  if (now - lastDualSmoothMs < 20UL) return;
  lastDualSmoothMs = now;

  if (lastWifiJoyMs != 0 && (now - lastWifiJoyMs > WIFI_JOY_DEADMAN_MS)) {
    targetMotorL  = 0;
    targetMotorR  = 0;
    cmdMotor      = 0;
    cmdRudder     = 90;
    lastWifiJoyMs = 0;
  }

  if (lastWifiJoyMs == 0 && !headingHoldActive && obsState == OBS_CLEAR) {
    applyDifferentialCommand(cmdMotor, cmdRudder);
  }
  if (obstacleStopActive && !rearObstacleStopActive && (targetMotorL + targetMotorR) > 0) {
    targetMotorL = 0;
    targetMotorR = 0;
  }
  if (rearObstacleStopActive) {
    targetMotorL = max(0, targetMotorL);
    targetMotorR = max(0, targetMotorR);
  }

  static unsigned long highCurrentStartMs = 0;
  int tgtL = targetMotorL;
  int tgtR = targetMotorR;
  if (acs712Valid && valAmp > (CURRENT_JAM_LIMIT_A * 0.75f)) {
    if (highCurrentStartMs == 0) highCurrentStartMs = now;
    else if (now - highCurrentStartMs >= 1500UL) {
      tgtL = (int)(tgtL * 0.80f);
      tgtR = (int)(tgtR * 0.80f);
    }
  } else {
    highCurrentStartMs = 0;
  }

  auto stepSCurve = [](int cur, int tgt) -> int {
    int diff = tgt - cur;
    if (diff == 0) return cur;
    int absDiff = abs(diff);
    int step = 14;
    if (absDiff <= 14) {
      step = absDiff;
    } else if (absDiff < 28) {
      step = max(6, absDiff / 2);
    } else if (abs(cur) < 16 && tgt != 0) {
      step = 8;
    }
    return (diff > 0) ? min(tgt, cur + step) : max(tgt, cur - step);
  };

  curMotorL = stepSCurve(curMotorL, tgtL);
  curMotorR = stepSCurve(curMotorR, tgtR);
  driveDualMotorRaw(curMotorL, curMotorR);
#endif
}

void driveMotor(int speedPWM) {
#if USE_DUAL_MOTOR_L298N
  if (speedPWM == 0) {
    targetMotorL = 0;
    targetMotorR = 0;
    curMotorL    = 0;
    curMotorR    = 0;
  }
  driveDualMotorRaw(speedPWM, speedPWM);
  return;
#else
  speedPWM = constrain(speedPWM, -255, 255);

  // Khóa động cơ 6 giây sau Brownout Reset để điện áp nguồn LiPo & tụ lọc ổn định hoàn toàn
  if (brownoutCooldownUntil != 0 && (long)(millis() - brownoutCooldownUntil) < 0) {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    writeMotorPWM(0);
    curMotorMaxAbs = 0;
    return;
  }

  // BẢO VỆ ĐA TẦNG NGUỒN PIN LIPO:
  // Tier 3: Cắt nguồn động cơ khẩn cấp (< 3.15V/cell) -> Giữ điện áp cho 3.3V bus, LoRa & GPS SOS!
  if (batTier3CutoffActive || (batValid && valVolt3S > 1.0f && calcBatteryCellVolt(valVolt3S, forcedBatteryCells) < BAT_CELL_TIER3_CUTOFF_V)) {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    writeMotorPWM(0);
    curMotorMaxAbs = 0;
    return;
  }

  // Tier 1: Cảnh báo & giới hạn công suất (< 3.40V/cell)
  if (batValid && valVolt3S > 1.0f && calcBatteryCellVolt(valVolt3S, forcedBatteryCells) < BAT_CELL_TIER1_WARN_V) {
    speedPWM = constrain(speedPWM, -140, 140);
  }
  // Solar Eco / Thermal Eco / Post-Tier3 Recovery Boost Inrush Derating (#P4): giảm dòng hút đỉnh bảo vệ mạch Tăng Áp
  if (solarEcoMode || thermalEcoActive || (tier3RecoveredAtMs > 0 && (millis() - tier3RecoveredAtMs < 15000UL))) {
    speedPWM = constrain(speedPWM, -125, 125);
  }
  // PRO Tier 2 ECO (< 3.70V/cell sustained > 5s): -30% propulsion PWM cap
  if (proEcoDerateActive) {
    const int cap70 = (MOTOR_MAX_SAFE_PWM * 70) / 100;
    speedPWM = constrain(speedPWM, -cap70, cap70);
  }
  // Tầng tiết kiệm điện SOC < 30%: giới hạn tốc độ động cơ đẩy xuống tối đa 60%
  if (camCutoffActive) {
    const int cap60 = (MOTOR_MAX_SAFE_PWM * 60) / 100;
    speedPWM = constrain(speedPWM, -cap60, cap60);
  }
  // Khoá liên động an toàn cơ khí (Mechanical Safety Interlock):
  if (winchDepthM > 0.45f || winchMode != 0) {
    speedPWM = constrain(speedPWM, -160, 160);
  }

  // H-01: Giới hạn PWM an toàn theo loại mạch cầu H (L298N = 165 PWM ~ 65% duty để chống cháy; BTS7960 = 255 PWM)
  if (jamState == JAM_NORMAL) {
    speedPWM = constrain(speedPWM, -MOTOR_MAX_SAFE_PWM, MOTOR_MAX_SAFE_PWM);
  }

  // Chống chập cầu H L298N (Shoot-Through Protection & 800ms Direction-Reversal Guard):
  // Khi đảo chiều trực tiếp (Tiến <-> Lùi), tính thời gian đã phanh ở 0 PWM để đảm bảo tổng thời gian nghỉ >= 800ms
  static int lastMotorDir = 0; // 1: Tiến, -1: Lùi, 0: Dừng
  static unsigned long zeroSinceMs = 0;
  static unsigned long reversalHoldUntilMs = 0;
  unsigned long nowMs = millis();
  int newMotorDir = (speedPWM >= 8) ? 1 : ((speedPWM <= -8) ? -1 : 0);
  if (newMotorDir == 0) {
    if (zeroSinceMs == 0) zeroSinceMs = nowMs;
  } else {
    if (lastMotorDir != 0 && lastMotorDir != newMotorDir) {
      writeMotorPWM(0);
      digitalWrite(PIN_MOTOR_IN1, LOW);
      digitalWrite(PIN_MOTOR_IN2, LOW);
      delayMicroseconds(50);
      unsigned long zeroElapsed = (zeroSinceMs > 0) ? (nowMs - zeroSinceMs) : 0UL;
      if (jamState == JAM_NORMAL && zeroElapsed < 800UL) {
        reversalHoldUntilMs = nowMs + (800UL - zeroElapsed);
      }
    }
    zeroSinceMs = 0;
    lastMotorDir = newMotorDir;
  }
  if (jamState == JAM_NORMAL && reversalHoldUntilMs != 0 && (long)(nowMs - reversalHoldUntilMs) < 0) {
    writeMotorPWM(0);
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    curMotorMaxAbs = 0;
    return;
  }
  if (reversalHoldUntilMs != 0 && (long)(nowMs - reversalHoldUntilMs) >= 0) {
    reversalHoldUntilMs = 0;
  }

  // Bù vùng chết áp rơi trên Transistor cầu H L298N (~1.6V -> PWM tối thiểu 62 để động cơ bắt đầu quay mượt từ khi nhích Joystick)
  int absOut = 0;
  if (abs(speedPWM) >= 8) {
    absOut = map(abs(speedPWM), 8, 255, 62, 255);
    absOut = constrain(absOut, 0, MOTOR_MAX_SAFE_PWM);
  }

#if USE_ARDUINO_MOTOR_SHIELD == 0
  // ĐIỀU KHIỂN MẠCH CẦU H L298N (ENA = GPIO 16, IN1 = GPIO 40, IN2 = GPIO 12)
  if (speedPWM >= 8) {
    digitalWrite(PIN_MOTOR_IN1, HIGH);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    writeMotorPWM(absOut);
  } else if (speedPWM <= -8) {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, HIGH);
    writeMotorPWM(absOut);
  } else {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    writeMotorPWM(0);
  }
#else
  if (speedPWM >= 8) {
    digitalWrite(PIN_MOTOR_IN2, LOW);
    digitalWrite(PIN_MOTOR_IN1, HIGH);
    writeMotorPWM(absOut);
  } else if (speedPWM <= -8) {
    digitalWrite(PIN_MOTOR_IN2, LOW);
    digitalWrite(PIN_MOTOR_IN1, LOW);
    writeMotorPWM(absOut);
  } else {
    digitalWrite(PIN_MOTOR_IN2, HIGH);
    writeMotorPWM(0);
  }
#endif
  curMotorMaxAbs = absOut;
#endif // !USE_DUAL_MOTOR_L298N
}

void updateMotorSoftStart() {
  if (jamState != JAM_NORMAL || reverseDebrisActive) return;

  // Ngắt động cơ an toàn nếu phao lật (> 60 độ sau khi đã trừ góc Tare)
  if (abs(valRoll) > 60.0f || abs(valPitch) > 60.0f) {
    curMotor = 0;
    driveMotor(0);
    return;
  }

  if (millis() - lastSoftStartTick >= 20) {
    lastSoftStartTick = millis();
    // BẢO VỆ CHỐNG QUÁ NHIỆT CẦU H L298N (Dynamic Current Derating):
    // Nếu dòng điện duy trì > 2.1A (75% ngưỡng kẹt) liên tục quá 1.5s, tự động giảm 20% PWM để giải nhiệt
    static unsigned long highCurrentStartMs = 0;
    int targetMotor = cmdMotor;
    if (acs712Valid && valAmp > (CURRENT_JAM_LIMIT_A * 0.75f)) {
      if (highCurrentStartMs == 0) highCurrentStartMs = millis();
      else if (millis() - highCurrentStartMs >= 1500UL) {
        targetMotor = (int)(cmdMotor * 0.80f);
      }
    } else {
      highCurrentStartMs = 0;
    }

    int rampStep = (solarEcoMode || thermalEcoActive || (tier3RecoveredAtMs > 0 && (millis() - tier3RecoveredAtMs < 15000UL))) ? 10 : 15;
    if (targetMotor == 0) {
      // Giảm tốc mượt mà về 0 (200ms) để triệt tiêu dòng phản kháng (Back-EMF) từ cuộn cảm động cơ
      if (curMotor > 0) curMotor = max(0, curMotor - 25);
      else if (curMotor < 0) curMotor = min(0, curMotor + 25);
    } else if (curMotor < targetMotor) {
      curMotor = min(targetMotor, curMotor + rampStep);
    } else if (curMotor > targetMotor) {
      curMotor = max(targetMotor, curMotor - rampStep);
    }
    driveMotor(curMotor);
  }
}


// =========================================================================
// 7. XỬ LÝ LỆNH ĐIỀU KHIỂN TRÊN CORE 1 (AN TOÀN ĐA NHIỆM TUYỆT ĐỐI)
// =========================================================================
void tareImuAnglesNow() {
  if (fabsf(rawRollUncomp) > 25.0f || fabsf(rawPitchUncomp) > 25.0f || mpuAzG < 0.80f) {
    Serial.printf("[USV-IMU-WARN] MPU6050 khong nam ngang (Raw R=%.1f, P=%.1f, az=%.2fg) -> Dat phang nam ngang truoc khi Tare!\n",
                  rawRollUncomp, rawPitchUncomp, mpuAzG);
    return;
  }
  portENTER_CRITICAL(&dataMux);
  rollTareOffset  = rawRollUncomp;
  pitchTareOffset = rawPitchUncomp;
  valRoll         = 0.0f;
  valPitch        = 0.0f;
  reqSaveNvsImu   = true; // Fix #C12: ghi NVS an toàn trên Core 1
  portEXIT_CRITICAL(&dataMux);
  Serial.printf("[USV-IMU] Da Tare can bang goc MPU6050 ve (0.0, 0.0)! Offset=(%.2f, %.2f)\n",
                rollTareOffset, pitchTareOffset);
}

static bool obsSideAvoidActive = false;

// Né vật cản thông minh 3 hướng (Trước + Trái + Phải bằng 3x HC-SR04 / VL53L0X)
void updateObstacleAvoidance() {
  bool dValidSnap, dfValidSnap, dlValidSnap, drValidSnap, dhValidSnap;
  float dMinSnap, dFSnap, dLSnap, dRSnap, dHSnap;
  portENTER_CRITICAL(&dataMux);
  dValidSnap  = distValid;
  dfValidSnap = distFrontValid;
  dlValidSnap = distLeftValid;
  drValidSnap = distRightValid;
  dhValidSnap = hcsr04Valid;
  dMinSnap    = valDistCm;
  dFSnap      = valDistFrontCm;
  dLSnap      = valDistLeftCm;
  dRSnap      = valDistRightCm;
  dHSnap      = valHcsr04Cm;
  portEXIT_CRITICAL(&dataMux);

  // Bảo vệ lùi / cự ly siêu gần bằng HC-SR04 #2 (<= 30 cm)
  bool rearStopNow = (obstacleAvoidEnabled && dhValidSnap && dHSnap > 1.0f && dHSnap <= 30.0f &&
                      (obsState == OBS_AVOID_BACK_TURN || cmdMotor < -15));
  rearObstacleStopActive = rearStopNow;
  if (rearStopNow) {
    obstacleWarnActive = true;
    obstacleStopActive = true;
    cmdMotor = 0;
#if USE_DUAL_MOTOR_L298N
    applyDifferentialCommand(0, 90);
#endif
    if (obsState == OBS_AVOID_BACK_TURN) {
      obsState = OBS_CLEAR;
    }
    static unsigned long lastRearChirpMs = 0;
    unsigned long tNow = millis();
    if (lastRearChirpMs == 0 || (tNow - lastRearChirpMs >= 3000UL)) {
      lastRearChirpMs = tNow;
      triggerSirenPattern(SIREN_PAT_OBSTACLE, 600UL, true);
      Serial.printf("[USV-OBS-REAR] HC-SR04 #2 phat hien vat can %.1fcm -> Dung lui khan cap!\n", dHSnap);
    }
    return;
  }

  if (!obstacleAvoidEnabled || !dValidSnap || dMinSnap <= 1.0f) {
    obstacleWarnActive = false;
    obstacleStopActive = false;
    obsSideAvoidActive = false;
    obsState = OBS_CLEAR;
    return;
  }

  unsigned long now = millis();
  float dF   = (dfValidSnap && dFSnap > 1.0f) ? dFSnap : 999.0f;
  float dL   = (dlValidSnap && dLSnap > 1.0f) ? dLSnap : 999.0f;
  float dR   = (drValidSnap && dRSnap > 1.0f) ? dRSnap : 999.0f;
  float dMin = min(dF, min(dL, dR));

  if (obsState == OBS_AVOID_BRAKE) {
    obsSideAvoidActive = false;
    cmdMotor = 0;
#if USE_DUAL_MOTOR_L298N
    applyDifferentialCommand(0, 90);
#endif
    if (now - obsTimerMs >= 400UL) {
      obsState = OBS_AVOID_BACK_TURN;
      obsTimerMs = now;
      Serial.printf("[USV-OBS] Dang lui & be lai %dd tranh vat can (F=%.0f L=%.0f R=%.0f)!\n",
                    obsAvoidRudderDeg, dF, dL, dR);
    }
    return;
  }

  if (obsState == OBS_AVOID_BACK_TURN) {
    obsSideAvoidActive = false;
    cmdMotor  = -95;
    cmdRudder = obsAvoidRudderDeg;
#if USE_DUAL_MOTOR_L298N
    applyDifferentialCommand(cmdMotor, cmdRudder);
#else
    rudderServo.write(obsAvoidRudderDeg);
#endif
    if ((now - obsTimerMs >= 900UL) && (dF > OBSTACLE_STOP_CM + 20.0f)) {
      obsState = OBS_CLEAR;
      cmdMotor = 0;
      cmdRudder = 90;
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(0, 90);
#else
      rudderServo.write(90);
#endif
      obstacleStopActive = false;
      Serial.println(F("[USV-OBS] Da thoat khoi vat can -> Tra quyen dieu huong."));
    } else if (now - obsTimerMs >= 1600UL) {
      obsState = OBS_CLEAR;
      cmdMotor = 0;
      cmdRudder = 90;
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(0, 90);
#else
      rudderServo.write(90);
#endif
    }
    return;
  }

  // 1. Vật cản sát mũi Phía Trước (<= OBSTACLE_STOP_CM = 60cm): chọn bên Trái/Phải thoáng hơn để né
  if (dF <= OBSTACLE_STOP_CM) {
    static unsigned long lastObsAlertMs = 0;
    obstacleWarnActive = true;
    obstacleStopActive = true;
    obsSideAvoidActive = false;
    if (lastObsAlertMs == 0 || (now - lastObsAlertMs >= 3500UL)) {
      lastObsAlertMs = now;
      obsSnapshotPending = true;
      obsSnapshotSeq++;
      triggerSirenPattern(SIREN_PAT_OBSTACLE, 800UL, true);
    }
    obsAvoidRudderDeg = (dL > dR + 15.0f) ? 50 : 130;
    if (returnHomeActive || virtualAnchorActive || headingHoldActive || gridMissionActive) {
      obsState = OBS_AVOID_BRAKE;
      obsTimerMs = now;
      cmdMotor = 0;
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(0, 90);
#endif
      Serial.printf("[USV-OBS] VAT CAN TRUOC %.0fcm -> Phanh & re %s (L=%.0f R=%.0f)!\n",
                    dF, (obsAvoidRudderDeg < 90) ? "TRAI(50d)" : "PHAI(130d)", dL, dR);
    } else if (cmdMotor > 0) {
      // Lái tay: chặn tiến về phía vật cản, vẫn cho phép người lái kéo cần Lùi (< 0)
      cmdMotor = 0;
      obsState = OBS_WARN_SLOW;
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(0, cmdRudder);
#endif
    }
  } else if (dL <= OBSTACLE_STOP_CM || dR <= OBSTACLE_STOP_CM) {
    // 2. Phía trước thoáng nhưng bị ép sát mạn Trái hoặc Phải (<= 60cm)
    obstacleWarnActive = true;
    obstacleStopActive = (dL < 30.0f && dR < 30.0f);
    if (dL <= OBSTACLE_STOP_CM && dR > 80.0f) {
      obsState = OBS_WARN_SLOW;
      if (cmdMotor > 85) cmdMotor = 85;
      obsSideAvoidActive = (cmdMotor > 0);
      if (cmdMotor > 0) {
        cmdRudder = 120;
#if USE_DUAL_MOTOR_L298N
        applyDifferentialCommand(cmdMotor, cmdRudder);
#else
        rudderServo.write(120);
#endif
      }
    } else if (dR <= OBSTACLE_STOP_CM && dL > 80.0f) {
      obsState = OBS_WARN_SLOW;
      if (cmdMotor > 85) cmdMotor = 85;
      obsSideAvoidActive = (cmdMotor > 0);
      if (cmdMotor > 0) {
        cmdRudder = 60;
#if USE_DUAL_MOTOR_L298N
        applyDifferentialCommand(cmdMotor, cmdRudder);
#else
        rudderServo.write(60);
#endif
      }
    } else {
      obsState = OBS_WARN_SLOW;
      obsSideAvoidActive = false;
      if (dL < 30.0f || dR < 30.0f) {
        if (cmdMotor > 0) cmdMotor = 0;
      } else if (cmdMotor > 65) {
        cmdMotor = 65;
      }
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(cmdMotor, cmdRudder);
#endif
    }
  } else if (dMin <= OBSTACLE_WARN_CM) {
    // 3. Vùng cảnh báo sớm <= 150cm ở bất kỳ hướng nào -> Giảm tốc an toàn
    obstacleWarnActive = true;
    obstacleStopActive = false;
    obsSideAvoidActive = false;
    obsState = OBS_WARN_SLOW;
    if (cmdMotor > 90) cmdMotor = 90;
#if USE_DUAL_MOTOR_L298N
    if (!headingHoldActive) applyDifferentialCommand(cmdMotor, cmdRudder);
#endif
    static unsigned long lastWarnChirpMs = 0;
    if (dMin <= 115.0f && (lastWarnChirpMs == 0 || (now - lastWarnChirpMs >= 8000UL))) {
      lastWarnChirpMs = now;
      triggerSirenPattern(SIREN_PAT_OBSTACLE, 500UL, true);
    }
  } else {
    obstacleWarnActive = false;
    obstacleStopActive = false;
    obsSideAvoidActive = false;
    obsState = OBS_CLEAR;
  }
}

// Bộ điều khiển PID Giữ hướng tự động (Autopilot Compass Heading Hold) trên Core 1
void updateAutopilotHeadingHold() {
  if (!headingHoldActive || obsState >= OBS_AVOID_BRAKE || obsSideAvoidActive) return;
  unsigned long now = millis();
  if (now - lastPidTickMs < 40) return; // Chu kỳ PID 25Hz (40ms)
  float dt = (lastPidTickMs > 0) ? ((now - lastPidTickMs) * 0.001f) : 0.04f;
  lastPidTickMs = now;
  if (dt <= 0.0f || dt > 0.5f) dt = 0.04f;

  // Nếu người lái chủ động bẻ bánh lái qua Joystick/Switch (> 8 độ khỏi vị trí 90°), ưu tiên tay lái người dùng
  if (abs(cmdRudder - 90) > 8) {
#if USE_DUAL_MOTOR_L298N
    applyDifferentialCommand(cmdMotor, cmdRudder);
#else
    rudderServo.write(cmdRudder);
#endif
    return;
  }

  float curHdg, yawRate;
  portENTER_CRITICAL(&dataMux);
  curHdg  = valHeading;
  yawRate = lastGyroYawRate;
  portEXIT_CRITICAL(&dataMux);

  float err = calcHeadingShortestError(targetHeadingDeg, curHdg);
  if (fabsf(err) < 1.2f) err = 0.0f; // Vùng chết nhỏ chống rung Servo

  pidHeadingIntegral = constrain(pidHeadingIntegral + err * dt, -25.0f, 25.0f);
  const float kp = 1.15f;
  const float ki = 0.12f;
  const float kd = 0.28f;
  float corr = kp * err + ki * pidHeadingIntegral - kd * yawRate;
  int autoRudder = constrain((int)(90.0f + corr + 0.5f), 45, 135);
#if USE_DUAL_MOTOR_L298N
  applyDifferentialCommand(cmdMotor, autoRudder);
#else
  rudderServo.write(autoRudder);
#endif
}


// Dead Reckoning (DR) du phong khi mat GPS ngan han (<= 45s)
void updateDeadReckoning() {
  static bool hadValidFix = false;
  double latSnap = 0.0, lngSnap = 0.0;
  bool fixSnap = false;
  float hdgSnap = 0.0f;
  portENTER_CRITICAL(&dataMux);
  latSnap = gpsLat;
  lngSnap = gpsLng;
  fixSnap = gpsFixValid;
  hdgSnap = valHeading;
  portEXIT_CRITICAL(&dataMux);

  unsigned long now = millis();
  if (fixSnap && (latSnap != 0.0 || lngSnap != 0.0)) {
    hadValidFix    = true;
    drLat          = latSnap;
    drLng          = lngSnap;
    drActive       = false;
    gpsLostForDrMs = 0;
    drLastStepMs   = now;
    return;
  }

  if (hadValidFix && (drLat != 0.0 || drLng != 0.0)) {
    if (gpsLostForDrMs == 0) {
      gpsLostForDrMs = now;
      drLastStepMs   = now;
    }
    unsigned long lostDur = now - gpsLostForDrMs;
    if (lostDur <= 45000UL) {
      drActive = true;
      unsigned long dtMs = now - drLastStepMs;
      if (dtMs >= 100UL) {
        drLastStepMs = now;
        float dtSec = min(1.0f, (float)dtMs * 0.001f);
        float v = ((float)abs(curMotor) / 255.0f) * 1.15f * cosf(((float)cmdRudder - 90.0f) * 0.0174533f);
        float dir = (curMotor >= 0) ? 1.0f : -1.0f;
        float dMeters = dir * v * dtSec;
        float hdgRad = hdgSnap * 0.0174533f;
        drLat += (double)(dMeters * cosf(hdgRad)) / 111111.0;
        double cosLat = max(0.1, cos(drLat * 0.0174532925));
        drLng += (double)(dMeters * sinf(hdgRad)) / (111111.0 * cosLat);
      }
    } else {
      drActive = false;
    }
  } else {
    drActive = false;
  }
}

// Máy trạng thái Tự hành quay về Home GPS (RTH FSM - Mục 3.2: IDLE -> ARMED -> TURN_HOME -> CRUISE -> APPROACH -> ARRIVED | ABORT)
void updateReturnHome() {
  if (!returnHomeActive) {
    rthState = RTH_IDLE;
    return;
  }

  unsigned long now = millis();
  if (rthState == RTH_IDLE) {
    rthState          = RTH_ARMED;
    rthStartMs        = now;
    rthGpsLossStartMs = 0;
  }

  // Timeout hành trình RTH tối đa 180 giây -> ABORT an toàn
  if (now - rthStartMs > 180000UL) {
    rthState          = RTH_ABORT;
    returnHomeActive  = false;
    headingHoldActive = false;
    cmdMotor          = 0;
    driveMotor(0);
    triggerSirenPattern(SIREN_PAT_SOS, 30000UL, false);
    Serial.println("[USV-HOME] ABORT RTH: Qua thoi gian hanh trinh 180s! Ngat dong co & phat SOS.");
    return;
  }

  // Kiểm tra Home hợp lệ & xử lý mất GPS tạm thời (giữ 5s trước khi ABORT, hoặc nối cầu Dead Reckoning <= 25s)
  if (homeGpsLat == 0.0 && homeGpsLng == 0.0) {
    rthState          = RTH_ABORT;
    returnHomeActive  = false;
    headingHoldActive = false;
    cmdMotor          = 0;
    driveMotor(0);
    Serial.println("[USV-HOME] ABORT RTH: Chua luu toa do Home GPS hop le!");
    return;
  }

  double latSnap, lngSnap;
  bool fixSnap;
  float hdgSnap;
  portENTER_CRITICAL(&dataMux);
  latSnap = gpsLat;
  lngSnap = gpsLng;
  fixSnap = gpsFixValid;
  hdgSnap = valHeading;
  portEXIT_CRITICAL(&dataMux);

  bool usingDrBridge = false;
  if (!fixSnap) {
    if (rthGpsLossStartMs == 0) rthGpsLossStartMs = now;
    unsigned long lostMs = now - rthGpsLossStartMs;
    if (drActive && lostMs <= 25000UL && (drLat != 0.0 || drLng != 0.0)) {
      latSnap = drLat;
      lngSnap = drLng;
      usingDrBridge = true;
    } else {
      cmdMotor = 0;
      driveMotor(0);
      if ((!drActive && lostMs >= 5000UL) || (lostMs > 25000UL)) {
        rthState          = RTH_ABORT;
        returnHomeActive  = false;
        headingHoldActive = false;
        Serial.println("[USV-HOME] ABORT RTH: Mat GPS FIX & qua han Dead Reckoning! Ngat dong co an toan.");
      }
      return;
    }
  } else {
    rthGpsLossStartMs = 0;
  }

  homeDistanceM = calcGpsDistanceMeters(latSnap, lngSnap, homeGpsLat, homeGpsLng);

  if (homeDistanceM <= RETURN_HOME_RADIUS_M) {
    rthState          = RTH_ARRIVED;
    returnHomeActive  = false;
    headingHoldActive = false;
    cmdMotor          = 0;
    driveMotor(0);
#if USE_DUAL_MOTOR_L298N == 0
    rudderServo.write(90);
#endif
    triggerSirenPattern(SIREN_PAT_MISSION_DONE, 1500UL, true);
    Serial.printf("[USV-HOME] RTH_ARRIVED: DA VE TOI HOME (con %.2fm). Tu dong dung dong co.\n", homeDistanceM);
    return;
  }

  if (obsState >= OBS_AVOID_BRAKE) return;

  targetHeadingDeg  = calcGpsBearingDegrees(latSnap, lngSnap, homeGpsLat, homeGpsLng);
  headingHoldActive = true;
  float hdgErr = fabsf(calcHeadingShortestError(targetHeadingDeg, hdgSnap));

  if (usingDrBridge) {
    rthState = (hdgErr > 35.0f) ? RTH_TURN_HOME : RTH_CRUISE;
    cmdMotor = 85;
  } else if (hdgErr > 35.0f) {
    rthState = RTH_TURN_HOME;
    cmdMotor = 75; // Xoay mũi về hướng Home trước khi tăng ga hành trình
  } else if (homeDistanceM < 10.0f) {
    rthState = RTH_APPROACH;
    cmdMotor = 90; // Giảm ga khi còn < 10m để tránh lao qua điểm Neo
  } else {
    rthState = RTH_CRUISE;
    cmdMotor = RETURN_HOME_MOTOR_PWM;
  }

  // An toàn: vừa chạy về vừa thu lồng cảm biến về Home (tránh kéo lê dây tời).
  if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) {
    driveWinch(WINCH_CMD_HOME);
  }
}


// =========================================================================
// 7C. TỰ HÀNH LẬP LƯỚI KHẢO SÁT TỰ ĐỘNG (LAWNMOWER ZIG-ZAG GRID SURVEY)
// =========================================================================
static unsigned long wpDwellStartMs = 0;
static bool wpDwelling = false;
static unsigned long gridGpsLossStartMs = 0;

void clearGridWaypoints() {
  gridWpCount = 0;
  gridWpIdx = 0;
  gridMissionActive = false;
  wpDwelling = false;
  gridGpsLossStartMs = 0;
}

bool addGridWaypoint(double lat, double lng) {
  if (gridWpCount >= WAYPOINT_MAX_COUNT) return false;
  if (!isfinite(lat) || !isfinite(lng)) return false;
  if (lat < -90.0 || lat > 90.0 || lng < -180.0 || lng > 180.0) return false;
  if (fabs(lat) < 0.0001 && fabs(lng) < 0.0001) return false;
  double hLat = 0.0, hLng = 0.0;
  portENTER_CRITICAL(&dataMux);
  hLat = homeGpsLat;
  hLng = homeGpsLng;
  portEXIT_CRITICAL(&dataMux);
  if ((hLat != 0.0 || hLng != 0.0) && calcGpsDistanceMeters(lat, lng, hLat, hLng) > 1000.0f) {
    Serial.println(F("[USV-GRID] Tu choi diem Waypoint: Vuot qua hang rao dia ly 1000m tu Home!"));
    return false;
  }
  gridWaypoints[gridWpCount].lat = lat;
  gridWaypoints[gridWpCount].lng = lng;
  gridWpCount++;
  return true;
}

bool startGridMission() {
  bool fixSnap = false;
  portENTER_CRITICAL(&dataMux);
  fixSnap = gpsFixValid;
  portEXIT_CRITICAL(&dataMux);
  bool gpsQualityOk = fixSnap && (gpsSats >= 5) && (gpsHdop <= 3.0f);
  if (gridWpCount == 0 || !gpsQualityOk || batTier3CutoffActive || leakAlertActive) {
    Serial.println(F("[USV-GRID] Tu choi chay luoi: Chua co diem Waypoint hoac GPS yeu (sats<5/HDOP>3)/Pin yeu!"));
    return false;
  }
  if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) {
    driveWinch(WINCH_CMD_HOME);
  }
  virtualAnchorActive = false;
  returnHomeActive    = false;
  gridWpIdx           = 0;
  gridMissionActive   = true;
  wpDwelling          = false;
  gridGpsLossStartMs  = 0;
  triggerSirenPattern(SIREN_PAT_ACK, 0, true);
  Serial.printf("[USV-GRID] BAT DAU KHAO SAT LUOI LAWNMOWER (%u diem Waypoint)!\n", (unsigned int)gridWpCount);
  return true;
}

void abortGridMission() {
  if (gridMissionActive) {
    gridMissionActive  = false;
    headingHoldActive  = false;
    wpDwelling         = false;
    gridGpsLossStartMs = 0;
    cmdMotor           = 0;
    driveMotor(0);
    Serial.println(F("[USV-GRID] Da dung nhiem vu khao sat luoi Waypoint."));
  }
}

void updateGridMissionNavigation() {
  if (!gridMissionActive) return;
  if (returnHomeActive || batTier3CutoffActive || leakAlertActive || gridWpIdx >= gridWpCount) {
    gridMissionActive = false;
    return;
  }
  double latSnap, lngSnap;
  bool fixSnap;
  float hdgSnap;
  portENTER_CRITICAL(&dataMux);
  latSnap = gpsLat;
  lngSnap = gpsLng;
  fixSnap = gpsFixValid;
  hdgSnap = valHeading;
  portEXIT_CRITICAL(&dataMux);

  unsigned long now = millis();
  bool gpsQualityOk = fixSnap && (gpsSats >= 5) && (gpsHdop <= 3.0f);
  bool usingDrBridge = false;
  if (!gpsQualityOk) {
    if (gridGpsLossStartMs == 0) gridGpsLossStartMs = now;
    unsigned long lostMs = now - gridGpsLossStartMs;
    if (drActive && lostMs <= 25000UL && (drLat != 0.0 || drLng != 0.0)) {
      latSnap = drLat;
      lngSnap = drLng;
      usingDrBridge = true;
    } else {
      cmdMotor = 0;
      driveMotor(0);
      if ((!drActive && lostMs > 8000UL) || (lostMs > 25000UL)) {
        Serial.println(F("[USV-GRID] ABORT: Mat GPS FIX hoac chat luong kem!"));
        abortGridMission();
      }
      return;
    }
  } else {
    gridGpsLossStartMs = 0;
  }
  if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) {
    driveWinch(WINCH_CMD_HOME);
  }
  if (obsState >= OBS_AVOID_BRAKE) return;

  double tLat = gridWaypoints[gridWpIdx].lat;
  double tLng = gridWaypoints[gridWpIdx].lng;
  float distM = calcGpsDistanceMeters(latSnap, lngSnap, tLat, tLng);

  if (distM <= 2.5f) {
    cmdMotor = 0;
    headingHoldActive = false;
    if (!wpDwelling) {
      wpDwelling = true;
      wpDwellStartMs = now;
      Serial.printf("[USV-GRID] Da den diem %u/%u (%.5f, %.5f) -> Cho on dinh 1.5s...\n",
                    (unsigned int)(gridWpIdx + 1), (unsigned int)gridWpCount, tLat, tLng);
    } else if (now - wpDwellStartMs >= 1500UL) {
      wpDwelling = false;
      gridWpIdx++;
      if (gridWpIdx >= gridWpCount) {
        gridMissionActive = false;
        triggerSirenPattern(SIREN_PAT_MISSION_DONE, 1500UL, true);
        Serial.println(F("[USV-GRID] HOAN TAT TOAN BO LUOI KHAO SAT ZIC-ZAC!"));
        if (homeGpsLat != 0.0 || homeGpsLng != 0.0) {
          returnHomeActive = true;
        }
      }
    }
    return;
  }

  targetHeadingDeg  = calcGpsBearingDegrees(latSnap, lngSnap, tLat, tLng);
  headingHoldActive = true;
  float hdgErr = fabsf(calcHeadingShortestError(targetHeadingDeg, hdgSnap));
  if (usingDrBridge) {
    cmdMotor = 85;
  } else {
    cmdMotor = (hdgErr > 45.0f) ? 75 : ((distM < 8.0f) ? 85 : 105);
  }
}

// =========================================================================
// 7D. NEO ẢO THÔNG MINH DYNAMIC POSITIONING (PWM BURST TIẾT KIỆM ~70% PIN)
// =========================================================================
void updateVirtualAnchorDP() {
  static unsigned long dpPulseEpochMs = 0;
  static unsigned long lastAnchorSirenMs = 0;
  if (!virtualAnchorActive || returnHomeActive || gridMissionActive) {
    dpPulseEpochMs = 0;
    return;
  }
  if (batTier3CutoffActive || leakAlertActive || reverseDebrisActive || obsState >= OBS_AVOID_BRAKE) {
    dpPulseEpochMs = 0;
    return;
  }
  if (autoStage != AUTO_STAGE_OFF && autoStage != AUTO_STAGE_COMPLETED) {
    cmdMotor = 0;
    headingHoldActive = false;
    dpPulseEpochMs = 0;
    return;
  }

  double latSnap = 0.0, lngSnap = 0.0;
  bool fixSnap = false;
  portENTER_CRITICAL(&dataMux);
  latSnap = gpsLat;
  lngSnap = gpsLng;
  fixSnap = gpsFixValid;
  portEXIT_CRITICAL(&dataMux);

  bool gpsQualityOk = fixSnap && (gpsSats >= 6) && (gpsHdop <= 2.5f);
  if (!gpsQualityOk) {
    cmdMotor = 0;
    headingHoldActive = false;
    dpPulseEpochMs = 0;
    targetMotorL = 0; targetMotorR = 0; curMotorL = 0; curMotorR = 0;
    driveDualMotorRaw(0, 0);
    return;
  }

  unsigned long now = millis();
  float dist = calcGpsDistanceMeters(latSnap, lngSnap, virtualAnchorLat, virtualAnchorLng);
  float deadbandM = max(0.5f, dpSafeRadiusM);

  if (dist > max(dpActivateRadiusM, 3.5f) * 1.4f && (lastAnchorSirenMs == 0 || (now - lastAnchorSirenMs >= 25000UL))) {
    lastAnchorSirenMs = now;
    triggerSirenPattern(SIREN_PAT_ANCHOR_DRIFT, 1000UL, true);
  }

  if (dist <= deadbandM) {
    dpPulseEpochMs = 0;
    cmdMotor = 0;
    headingHoldActive = false;
    targetMotorL = 0; targetMotorR = 0; curMotorL = 0; curMotorR = 0;
    driveDualMotorRaw(0, 0);
  } else if (dist <= 3.5f) {
    if (dpPulseEpochMs == 0) dpPulseEpochMs = now;
    targetHeadingDeg = calcGpsBearingDegrees(latSnap, lngSnap, virtualAnchorLat, virtualAnchorLng);
    unsigned long phaseMs = (now - dpPulseEpochMs) % 1000UL;
    if (phaseMs < 380UL) {
      if (obsState < OBS_WARN_SLOW) headingHoldActive = true;
      cmdMotor = 95;
    } else {
      headingHoldActive = false;
      cmdMotor = 0;
      targetMotorL = 0; targetMotorR = 0; curMotorL = 0; curMotorR = 0;
      driveDualMotorRaw(0, 0);
    }
  } else {
    dpPulseEpochMs = 0;
    targetHeadingDeg = calcGpsBearingDegrees(latSnap, lngSnap, virtualAnchorLat, virtualAnchorLng);
    if (obsState < OBS_WARN_SLOW) headingHoldActive = true;
    int propPwm = (int)(105.0f + constrain((dist - 3.5f) * 5.0f, 0.0f, 35.0f));
    cmdMotor = constrain(propPwm, 105, 140);
  }
}

// =========================================================================
// 7E. ĐẢO CHIỀU CHÂN VỊT GỠ RÁC / RONG RÊU KHÔNG CHẶN (3 CHU KỲ -150 PWM)
// =========================================================================
void startReverseDebrisClear() {
  if (batTier3CutoffActive || leakAlertActive || jamState != JAM_NORMAL) return;
  returnHomeActive    = false;
  virtualAnchorActive = false;
  gridMissionActive   = false;
  headingHoldActive   = false;
  reverseDebrisActive = true;
  reverseDebrisStartMs = millis();
  triggerSirenPattern(SIREN_PAT_ACK, 0, true);
  Serial.println(F("[USV-DEBRIS] Kich hoat 3 chu ky dao chieu -150 PWM (650ms/350ms) go rac!"));
}

void updateReverseDebrisClear() {
  if (!reverseDebrisActive) return;
  if (batTier3CutoffActive || jamState != JAM_NORMAL ||
      leakAlertActive || fabsf(valRoll) > 60.0f || fabsf(valPitch) > 60.0f ||
      rearObstacleStopActive) {
    reverseDebrisActive = false;
    cmdMotor  = 0;
    cmdRudder = 90;
    driveMotor(0);
    return;
  }
  unsigned long elapsed = millis() - reverseDebrisStartMs;
  if (elapsed >= 3000UL) {
    reverseDebrisActive = false;
    cmdMotor  = 0;
    cmdRudder = 90;
    driveMotor(0);
    Serial.println(F("[USV-DEBRIS] Hoan tat 3 chu ky dao chieu go rac chan vit."));
    return;
  }
  unsigned long inCycle = elapsed % 1000UL;
  if (inCycle < 650UL) {
    cmdMotor  = -150;
    cmdRudder = 90;
#if USE_DUAL_MOTOR_L298N
    targetMotorL = -150;
    targetMotorR = -150;
    curMotorL    = -150;
    curMotorR    = -150;
    driveDualMotorRaw(-150, -150);
#else
    curMotor = -150;
    driveMotor(-150);
#endif
  } else {
    cmdMotor  = 0;
    cmdRudder = 90;
    driveMotor(0);
  }
}
