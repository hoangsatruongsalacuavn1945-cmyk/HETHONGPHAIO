#include "gcs_config.h"

// =========================================================================
// 3. HÀM KIỂM TRA & ĐỌC JOYSTICK PHẦN CỨNG (LỌC TRUNG VỊ 5 MẪU + CHỐNG MẤT KẾT NỐI ẢO)
// =========================================================================
float readJoystickFastMv(int pin) {
  // Lọc trung vị 5 mẫu siêu tốc (loại bỏ 100% gai điện áp ADC ESP32 và nhiễu tiếp xúc)
  uint32_t buf[5];
  for (int i = 0; i < 5; i++) {
    buf[i] = analogReadMilliVolts(pin);
    delayMicroseconds(60);
  }
  for (int i = 0; i < 4; i++) {
    for (int j = i + 1; j < 5; j++) {
      if (buf[i] > buf[j]) {
        uint32_t temp = buf[i];
        buf[i] = buf[j];
        buf[j] = temp;
      }
    }
  }
  return (float)buf[2];
}

void calibrateJoystickCenterNow() {
  // Chỉ quét cặp chân chuyên dụng của Joystick 1 (GPIO 34 & 35), tránh chiếm dụng JOY2_VRY (GPIO 36) và JOY1_SW (GPIO 39)
  const int joyPairs[1][2] = {
    {JOY1_VRY_PIN, JOY1_VRX_PIN}
  };

  joy1HardwarePresent = false;
  for (int p = 0; p < 1; p++) {
    int py = joyPairs[p][0];
    int px = joyPairs[p][1];

    float sumY = 0, sumX = 0;
    for (int k = 0; k < 8; k++) {
      sumY += readJoystickFastMv(py);
      sumX += readJoystickFastMv(px);
      delayMicroseconds(300);
    }
    float vy = sumY / 8.0f;
    float vx = sumX / 8.0f;

    // Chân không cắm (hở mạch) trên ESP32 ADC1 có áp rò đặc trưng 105..195mV
    // Chân cắm biến trở (3.3V hoặc 5V) có điện áp từ 350mV đến 3150mV
    bool isFloatingY = (vy >= 95.0f && vy <= 205.0f);
    bool isFloatingX = (vx >= 95.0f && vx <= 205.0f);
    bool validRangeY = (vy >= 350.0f && vy <= 3150.0f);
    bool validRangeX = (vx >= 350.0f && vx <= 3150.0f);

    if (!isFloatingY && !isFloatingX && validRangeY && validRangeX) {
      joy1HardwarePresent     = true;
      activeJoyPinY           = py;
      activeJoyPinX           = px;
      joyCenterVyMv           = vy;
      joyCenterVxMv           = vx;
      kalmanJoyY.reset(vy);
      kalmanJoyX.reset(vx);
      joyDisconnectCounter    = 0;
      joySafetyNeutralPassed  = false; // Yêu cầu trả cần về tâm trước khi tăng ga
      Serial.printf("[GCS-JOY] DA KET NOI Joystick L298N tren GPIO%d(VRy=%.0fmV) & GPIO%d(VRx=%.0fmV)!\n",
                    activeJoyPinY, joyCenterVyMv, activeJoyPinX, joyCenterVxMv);
      break;
    }
  }

  if (!joy1HardwarePresent) {
    Serial.println("[GCS-JOY] CHUA CAM Joystick tren GPIO34/35 -> Su dung Web Joystick / 4 Nut.");
  }

  joy2HardwarePresent = false;
#if GCS_USE_JOY2_WINCH
  if (activeJoyPinY != JOY2_VRY_PIN && activeJoyPinX != JOY2_VRY_PIN) {
    float sumW = 0.0f;
    for (int k = 0; k < 8; k++) {
      sumW += readJoystickFastMv(JOY2_VRY_PIN);
      delayMicroseconds(300);
    }
    float vw = sumW / 8.0f;
    bool isFloatingW = (vw >= 95.0f && vw <= 205.0f);
    if (!isFloatingW && vw >= 350.0f && vw <= 3150.0f) {
      joy2HardwarePresent = true;
      joyCenterVwMv = vw;
      kalmanJoyW.reset(vw);
      Serial.printf("[GCS-JOY2] Phat hien Joystick Toi tren GPIO%d (center=%.0fmV)!\n", JOY2_VRY_PIN, vw);
    }
  }
#endif

#if JOY1_SW_PIN < 34
  // Chân GPIO < 34 (VD: D27): Dùng INPUT_PULLUP nội, chỉ khóa nếu bị kéo LOW liên tục lúc boot
  pinMode(JOY1_SW_PIN, INPUT_PULLUP);
  delay(2);
  int swBootLowCnt = 0;
  for (int k = 0; k < 10; k++) {
    if (digitalRead(JOY1_SW_PIN) == LOW) swBootLowCnt++;
    delay(2);
  }
  joy1SwSafe = (swBootLowCnt < 10);
  if (joy1SwSafe) {
    Serial.printf("[GCS-JOY] JOY_SW tren GPIO%d (INPUT_PULLUP noi) SAN SANG!\n", JOY1_SW_PIN);
  } else {
    pinMode(JOY1_SW_PIN, INPUT);
    Serial.printf("[GCS-JOY] GPIO%d (JOY_SW) bi keo LOW lien tuc luc boot -> Tam khoa!\n", JOY1_SW_PIN);
  }
#else
  // Kiểm tra nút nhấn đỉnh Joystick GPIO >= 34 (Input-Only không có pull-up nội):
  // Quét 16 mẫu trong 20ms (trọn 1 chu kỳ điện lưới 50Hz) để phát hiện chân thả nổi bị nhiễu 50Hz!
  int swMinMv = 9999, swMaxMv = 0;
  for (int k = 0; k < 16; k++) {
    int mv = analogReadMilliVolts(JOY1_SW_PIN);
    if (mv < swMinMv) swMinMv = mv;
    if (mv > swMaxMv) swMaxMv = mv;
    delayMicroseconds(1250);
  }
  joy1SwSafe = (swMinMv >= 2650 && (swMaxMv - swMinMv) <= 180);
  if (!joy1SwSafe) {
    Serial.printf("[GCS-JOY] GPIO%d (JOY_SW) tha noi hoac nhieu 50Hz (min=%dmV max=%dmV) -> Khoa JOY_SW tranh tu nhay cap so!\n",
                  JOY1_SW_PIN, swMinMv, swMaxMv);
  }
#endif
}

float getSpeedGearScale() {
  if (speedGear == GEAR_ECO)   return 0.60f;
  if (speedGear == GEAR_TURBO) return 1.00f;
  return 0.82f; // GEAR_CRUISE
}

const char* getSpeedGearText() {
  if (speedGear == GEAR_ECO)   return "ECO";
  if (speedGear == GEAR_TURBO) return "TURBO";
  return "CRUISE";
}

static void probeJoystickHotplugFast() {
  uint32_t y1 = analogReadMilliVolts(JOY1_VRY_PIN);
  uint32_t x1 = analogReadMilliVolts(JOY1_VRX_PIN);
  delayMicroseconds(80);
  uint32_t y2 = analogReadMilliVolts(JOY1_VRY_PIN);
  uint32_t x2 = analogReadMilliVolts(JOY1_VRX_PIN);
  float vy = (y1 + y2) * 0.5f;
  float vx = (x1 + x2) * 0.5f;
  joyCurVyMv = vy;
  joyCurVxMv = vx;
  bool floatY = (vy >= 95.0f && vy <= 205.0f);
  bool floatX = (vx >= 95.0f && vx <= 205.0f);
  if (!floatY && !floatX && vy >= 350.0f && vy <= 3150.0f && vx >= 350.0f && vx <= 3150.0f) {
    calibrateJoystickCenterNow();
  }
}

bool readHardwareJoystick(int &outMotorPWM, int &outRudderAng, int &outWinchCmd) {
  unsigned long now = millis();
  outWinchCmd = WINCH_CMD_STOP;
  if (!joy1HardwarePresent) {
    if (now - lastJoyHotplugMs >= 1500) {
      lastJoyHotplugMs = now;
      probeJoystickHotplugFast();
    }
    joyNormY = 0.0f;
    joyNormX = 0.0f;
    filteredMotorPWM = 0.0f;
    return false;
  }

  bool anyActive = false;

  if (joy1HardwarePresent) {
    float rawVy = readJoystickFastMv(activeJoyPinY);
    float rawVx = readJoystickFastMv(activeJoyPinX);

    // Phát hiện rút dây: Chỉ ngắt kết nối nếu CẢ 2 TRỤC đồng thời rớt vào vùng hở mạch liên tục > 25 lần (~500ms)
    bool isFloatingBoth = (rawVy >= 95.0f && rawVy <= 205.0f) && (rawVx >= 95.0f && rawVx <= 205.0f);
    bool isZeroBoth     = (rawVy < 30.0f && rawVx < 30.0f);

    if (isFloatingBoth || isZeroBoth) {
      joyDisconnectCounter++;
      if (joyDisconnectCounter >= 25) {
        joy1HardwarePresent     = false;
        joyNormY                = 0.0f;
        joyNormX                = 0.0f;
        filteredMotorPWM        = 0.0f;
        joySafetyNeutralPassed  = false;
        Serial.printf("[GCS-JOY] CANH BAO: Da rut day Joystick (Y=%.0fmV X=%.0fmV float=%d zero=%d) -> Dung an toan!\n",
                      rawVy, rawVx, (int)isFloatingBoth, (int)isZeroBoth);
        return false;
      }
    } else {
      joyDisconnectCounter = 0;
    }

    joyCurVyMv = kalmanJoyY.update(rawVy);
    joyCurVxMv = kalmanJoyX.update(rawVx);

    // Deadzone trung tâm 120mV chống rung trôi cần, expoFactor 0.28 lái êm ở dải đầu
    joyNormY = mapJoystickAxisExpo(joyCurVyMv, joyCenterVyMv, 80.0f, 3200.0f, 120.0f, 0.28f);
    joyNormX = mapJoystickAxisExpo(joyCurVxMv, joyCenterVxMv, 80.0f, 3200.0f, 120.0f, 0.28f);

    // Khóa an toàn khởi động (Neutral Safety): Bắt buộc nhả cần về tâm trước khi cho chạy
    if (!joySafetyNeutralPassed) {
      if (fabsf(joyNormY) < 0.06f && fabsf(joyNormX) < 0.06f) {
        joySafetyNeutralPassed = true;
      } else {
        outMotorPWM  = 0;
        outRudderAng = 90;
        return false;
      }
    }

    float scale = getSpeedGearScale();
    int targetMotorPWM = 0;
    int targetRudderAng = 90;

    if (fabsf(joyNormY) > 0.03f || fabsf(joyNormX) > 0.03f) {
      anyActive = true;
      targetMotorPWM  = constrain((int)(joyNormY * 255.0f * scale), -255, 255);
      targetRudderAng = constrain((int)(90.0f + joyNormX * 45.0f), 45, 135);
    }

    // Chế độ Smooth Throttle: Tăng/giảm tốc mượt mà chống sốc dòng L298N và chống sụt áp
    filteredMotorPWM += 0.35f * ((float)targetMotorPWM - filteredMotorPWM);
    if (fabsf(filteredMotorPWM) < 4.0f && targetMotorPWM == 0) filteredMotorPWM = 0.0f;

    outMotorPWM  = (int)filteredMotorPWM;
    outRudderAng = targetRudderAng;
  }

#if GCS_USE_JOY2_WINCH
  if (joy2HardwarePresent) {
    float rawVw = readJoystickFastMv(JOY2_VRY_PIN);
    if (!(rawVw >= 95.0f && rawVw <= 205.0f) && rawVw > 30.0f) {
      float curVw = kalmanJoyW.update(rawVw);
      float wNorm = mapJoystickAxisExpo(curVw, joyCenterVwMv, 80.0f, 3200.0f, 150.0f, 0.25f);
      if (wNorm > 0.35f) {
        outWinchCmd = WINCH_CMD_HOME;
        anyActive   = true;
      } else if (wNorm < -0.35f) {
        outWinchCmd = WINCH_CMD_DOWN;
        anyActive   = true;
      }
    }
  }
#endif

  return anyActive;
}

// =========================================================================
// 4. HÀM BỔ TRỢ QUẢN LÝ SPI, DRIVER LORA CHỐNG XUNG ĐỘT & TÍNH % LINH KIỆN
// =========================================================================
void selectTFT() {
  digitalWrite(LORA_NSS_PIN, HIGH);
}

void deselectTFT() {
  digitalWrite(TFT_CS_PIN, HIGH);
}

void selectLoRa() {
  deselectTFT();
}

void gcsPushLog(const char* fmt, ...) {
  if (!fmt) return;
  char line[42];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  line[sizeof(line) - 1] = '\0';
  portENTER_CRITICAL(&gcsDataMux);
  for (int i = 0; i < 3; i++) {
    memcpy(gcsSysLog[i], gcsSysLog[i + 1], sizeof(gcsSysLog[0]));
  }
  copyStringSafe(gcsSysLog[3], sizeof(gcsSysLog[3]), line);
  portEXIT_CRITICAL(&gcsDataMux);
}

uint8_t sx1278ReadRegGCS(uint8_t addr) {
  selectLoRa();
  SPIClass &spi = tft.getSPIinstance();
  spi.beginTransaction(SPISettings(LORA_SPI_FREQ_GCS_HZ, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_NSS_PIN, LOW);
  spi.transfer(addr & 0x7F);
  uint8_t val = spi.transfer(0x00);
  digitalWrite(LORA_NSS_PIN, HIGH);
  spi.endTransaction();
  return val;
}

void sx1278WriteRegGCS(uint8_t addr, uint8_t val) {
  selectLoRa();
  SPIClass &spi = tft.getSPIinstance();
  spi.beginTransaction(SPISettings(LORA_SPI_FREQ_GCS_HZ, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_NSS_PIN, LOW);
  spi.transfer(addr | 0x80);
  spi.transfer(val);
  digitalWrite(LORA_NSS_PIN, HIGH);
  spi.endTransaction();
}

bool isGcsLoraChannelBusy() {
  if (!loraHardwareOk) return false;
  // REG_MODEM_STAT (0x18): bit0=Signal detected, bit1=Signal sync, bit3=Header valid (bỏ qua bit2 vì luôn=0x04 khi rảnh)
  uint8_t st = sx1278ReadRegGCS(0x18);
  return (st & 0x0B) != 0;
}

static void configureGcsLoraRfParams() {
  LoraProfileDef lp = getLoraProfileDef(gcsLoraProfile);
  LoRa.setGain(0);                 // Tự động LNA AGC trước khi cài đặt băng thông/SF
  LoRa.setSignalBandwidth((long)lp.bwHz);
  LoRa.setSpreadingFactor(lp.sf);
  LoRa.setCodingRate4(lp.cr);
  LoRa.setSyncWord(LORA_SYNC_WORD);
  LoRa.setPreambleLength(lp.preamble);
  // Semtech SX1278 Errata 2.1: Toi uu do nhay BW 500kHz tren bang 433MHz LF
  if (lp.bwHz >= 500000UL) {
    sx1278WriteRegGCS(0x36, 0x02);
    sx1278WriteRegGCS(0x3A, 0x7F);
  } else {
    sx1278WriteRegGCS(0x36, 0x03);
    sx1278WriteRegGCS(0x3A, 0x65);
  }
  // RegModemConfig3 (0x26): bit2=AgcAutoOn (0x04), bit3=LowDataRateOptimize (0x08 khi SF >= 10 @ 125kHz)
  uint8_t mc3 = 0x04 | ((lp.sf >= 10 && lp.bwHz <= 125000UL) ? 0x08 : 0x00);
  sx1278WriteRegGCS(0x26, mc3);
  LoRa.setTxPower(gcsLoraTxPwr, PA_OUTPUT_PA_BOOST_PIN);
  LoRa.setOCP((gcsLoraTxPwr >= 18) ? 160 : 140); // Bắt buộc gọi SAU setTxPower vì setTxPower ghi đè OCP
  sx1278WriteRegGCS(0x4D, (gcsLoraTxPwr >= 20) ? 0x87 : 0x84); // PA_DAC +20dBm high power / +17dBm normal
  uint8_t lna = sx1278ReadRegGCS(0x0C);
  sx1278WriteRegGCS(0x0C, (uint8_t)((lna & 0xFC) | 0x03)); // LNA Boost HF (+150% dòng LNA tăng độ nhạy RX)
  LoRa.enableCrc();
}

enum GcsLoraTxState : uint8_t {
  LORA_TX_IDLE = 0,
  LORA_TX_INFLIGHT = 1
};
static GcsLoraTxState gcsLoraTxState = LORA_TX_IDLE;
static unsigned long gcsLoraTxStartMs = 0;
static unsigned long gcsLoraTxTimeoutMs = 800UL;
static unsigned long gcsLoraLbtWaitStartMs = 0;

bool isGcsLoRaTxActive() {
  return (gcsLoraTxState == LORA_TX_INFLIGHT);
}

bool isGcsLoraLbtDeferring() {
  return (gcsLoraLbtWaitStartMs != 0);
}

bool pollGcsLoRaTxDone() {
  if (gcsLoraTxState != LORA_TX_INFLIGHT) return false;
  if (!loraHardwareOk) {
    gcsLoraTxState = LORA_TX_IDLE;
    gcsLoraLbtWaitStartMs = 0;
    return false;
  }
  selectLoRa();
  uint8_t irq = sx1278ReadRegGCS(0x12);
  if (irq & 0x08) {
    sx1278WriteRegGCS(0x12, 0x08);
    LoRa.receive();
    gcsLoraTxState = LORA_TX_IDLE;
    gcsLoraLbtWaitStartMs = 0;
    return false;
  }
  if ((millis() - gcsLoraTxStartMs) >= gcsLoraTxTimeoutMs) {
    LoRa.idle();
    sx1278WriteRegGCS(0x12, 0x08);
    LoRa.receive();
    gcsLoraTxState = LORA_TX_IDLE;
    gcsLoraLbtWaitStartMs = 0;
    Serial.printf("[GCS-LORA-WARN] TX Timeout %lums!\n", gcsLoraTxTimeoutMs);
    return false;
  }
  return true;
}

bool initGcsLoRa(bool isRecovery) {
  gcsLoraTxState = LORA_TX_IDLE;
  gcsLoraLbtWaitStartMs = 0;
  selectLoRa();
  pinMode(LORA_NSS_PIN, OUTPUT);
  digitalWrite(LORA_NSS_PIN, HIGH);
  pinMode(LORA_RST_PIN, OUTPUT);
  digitalWrite(LORA_RST_PIN, LOW);
  delay(15);
  digitalWrite(LORA_RST_PIN, HIGH);
  delay(20);

  // TUYỆT ĐỐI không gọi LoRa.end() vì chia sẻ VSPI với màn hình TFT!
  LoRa.setSPI(tft.getSPIinstance());
  LoRa.setSPIFrequency(LORA_SPI_FREQ_GCS_HZ); // 4MHz VSPI dùng chung bus ổn định với TFT
  LoRa.setPins(LORA_NSS_PIN, LORA_RST_PIN, -1); // Polling IRQ tránh xung đột DIO0

  if (LoRa.begin(LORA_FREQ_HZ)) {
    configureGcsLoraRfParams();
    sx1278WriteRegGCS(0x12, 0xFF); // Xóa sạch cờ IRQ cũ
    LoRa.receive();                // Đưa thẳng vào chế độ thu liên tục MODE_RX_CONTINUOUS
    loraHardwareOk = true;
    gcsLoraReady   = true;
    LoraProfileDef lpCur = getLoraProfileDef(gcsLoraProfile);
    if (isRecovery) {
      loraRecoveryCnt++;
      Serial.printf("[GCS-RECOVERY] Khoi phuc LoRa SX1278 thanh cong (lan #%lu, SF%u CR4/%u %udBm, SPI=4MHz)!\n",
                    (unsigned long)loraRecoveryCnt, (unsigned int)lpCur.sf, (unsigned int)lpCur.cr, (unsigned int)gcsLoraTxPwr);
    } else {
      Serial.printf("[GCS] LoRa 433MHz (Shared VSPI 4MHz, SF%u CR4/%u Pre%u, %udBm PA_BOOST+LNA) San Sang!\n",
                    (unsigned int)lpCur.sf, (unsigned int)lpCur.cr, (unsigned int)lpCur.preamble, (unsigned int)gcsLoraTxPwr);
    }
    return true;
  }

  loraHardwareOk = false;
  gcsLoraReady   = false;
  if (isRecovery) loraRecoveryCnt++;
  else gcsPushLog("LoRa: CHO CAM MODULE (433MHz)");
  Serial.println(F("[GCS-ERR] Khong tim thay module LoRa tren Tram Bo (RegVersion != 0x12)!"));
  return false;
}

bool sendGcsLoRaPacketSafe(const char* pkt) {
  GcsSpiGuard spiLock;
  if (pollGcsLoRaTxDone()) return false;
  if (!loraHardwareOk || !pkt || pkt[0] == '\0') return false;
  selectLoRa();

  // Tránh ghi đè FIFO nếu đã có gói RX_DONE nằm sẵn trong bộ đệm nhận
  if (sx1278ReadRegGCS(0x12) & 0x40) return false;

  // Bounded Non-Blocking Listen-Before-Talk (Fix #L3)
  unsigned long nowMs = millis();
  if (isGcsLoraChannelBusy()) {
    if (gcsLoraLbtWaitStartMs == 0) {
      gcsLoraLbtWaitStartMs = nowMs;
      loraLbtDeferCnt++;
    }
    if ((nowMs - gcsLoraLbtWaitStartMs) < LORA_LBT_TIMEOUT_MS) {
      return false;
    }
  }
  gcsLoraLbtWaitStartMs = 0;
  if (sx1278ReadRegGCS(0x12) & 0x40) return false; // Có gói RX vừa đáp xong -> nhường loop đọc FIFO trước

  if (!LoRa.beginPacket()) {
    LoRa.receive();
    return false;
  }
  LoRa.print(pkt);
  sx1278WriteRegGCS(0x12, 0x08); // Clear TX_DONE flag
  LoRa.endPacket(true);          // Async TX, polled via pollGcsLoRaTxDone()

  LoraProfileDef lpTx = getLoraProfileDef(gcsLoraProfile);
  gcsLoraTxTimeoutMs = max<unsigned long>(300UL, (unsigned long)lpTx.txDoneTimeoutMs);
  gcsLoraTxStartMs   = millis();
  gcsLoraTxState     = LORA_TX_INFLIGHT;
  return true;
}

void checkAndRecoverGcsLoRa() {
  GcsSpiGuard spiLock;
  static unsigned long recoverBackoffMs = 3000UL;
  static unsigned long nextRecoverMs    = 0;
  static unsigned long lastHotplugProbeMs = 0;
  if (pollGcsLoRaTxDone()) return;
  unsigned long now = millis();

  if (!gcsLoraReady) {
    if (now - lastHotplugProbeMs < 8000UL) return;
    lastHotplugProbeMs = now;
    deselectTFT(); // Giu TFT CS=5 HIGH truoc khi tham do SX1278 tren VSPI
    uint8_t ver = sx1278ReadRegGCS(0x42);
    if (ver == 0x12) {
      if (initGcsLoRa(true)) {
        gcsLoraReady = true;
        recoverBackoffMs = 3000UL;
        nextRecoverMs    = 0;
        gcsPushLog("LoRa HotPlug: DA NHAN SX1278!");
        showGcsToast("LORA HOTPLUG: DA NHAN SX1278!", C_MINT, 2500);
      }
    }
    return;
  }

  if (now - lastLoRaHealthMs < 3000UL) return;
  lastLoRaHealthMs = now;

  deselectTFT();
  uint8_t ver    = sx1278ReadRegGCS(0x42);
  uint8_t opMode = sx1278ReadRegGCS(0x01);
  uint8_t syncW  = sx1278ReadRegGCS(0x39);

  if (!loraHardwareOk || ver != 0x12 || syncW != LORA_SYNC_WORD || (opMode & 0x80) == 0) {
    if (nextRecoverMs != 0 && (long)(now - nextRecoverMs) < 0) return;
    Serial.printf("[GCS-RECOVERY] LoRa mat dong bo (ok=%d Ver=0x%02X Op=0x%02X Sync=0x%02X) -> Reset!\n",
                  (int)loraHardwareOk, ver, opMode, syncW);
    if (initGcsLoRa(true)) {
      recoverBackoffMs = 3000UL;
      nextRecoverMs    = 0;
    } else {
      gcsLoraReady = false;
      lastHotplugProbeMs = now;
      gcsPushLog("LoRa: MAT MODULE (CHO CAM)");
      nextRecoverMs    = now + recoverBackoffMs;
      recoverBackoffMs = min(30000UL, recoverBackoffMs * 2UL);
    }
  } else {
    recoverBackoffMs = 3000UL;
    nextRecoverMs    = 0;
    if ((opMode & 0x07) == 0x01) {
      LoRa.receive();
    }
  }
}

void printGcsLoraDiagnostics() {
  uint8_t ver  = sx1278ReadRegGCS(0x42);
  uint8_t op   = sx1278ReadRegGCS(0x01);
  uint8_t sw   = sx1278ReadRegGCS(0x39);
  uint8_t ocp  = sx1278ReadRegGCS(0x0B);
  uint8_t pa   = sx1278ReadRegGCS(0x09);
  uint8_t mc1  = sx1278ReadRegGCS(0x1D);
  uint8_t mc2  = sx1278ReadRegGCS(0x1E);
  uint8_t mc3  = sx1278ReadRegGCS(0x26);
  uint8_t irq  = sx1278ReadRegGCS(0x12);
  uint8_t stat = sx1278ReadRegGCS(0x18);
  Serial.printf("[GCS-LORA-DIAG] ok=%d Ver=0x%02X(exp 0x12) Op=0x%02X Sync=0x%02X OCP=0x%02X PA=0x%02X MC1=0x%02X MC2=0x%02X MC3=0x%02X IRQ=0x%02X Stat=0x%02X | RX=%lu TX=%lu CRC_SW=%lu CRC_HW=%lu LBT=%lu REC=%lu RTT=%lums SW4_Conf=%d\n",
                (int)loraHardwareOk, ver, op, sw, ocp, pa, mc1, mc2, mc3, irq, stat,
                (unsigned long)rxPacketCount, (unsigned long)txCmdCount,
                (unsigned long)crcErrorCnt, (unsigned long)loraHwCrcErrCnt,
                (unsigned long)loraLbtDeferCnt, (unsigned long)loraRecoveryCnt,
                (unsigned long)uLoraRttMs, (int)sw4DisabledConflict);
}

void pushGraphSample(float phVal, float tempVal) {
  if (!histInit) {
    for (int i = 0; i < GRAPH_PTS; i++) {
      histPH[i]    = phVal;
      histTemp[i]  = tempVal;
      histTDS[i]   = uTDS;
      histNTU[i]   = uNTU;
      histWQI[i]   = uWQI;
      histDepth[i] = uDepthM;
      histLat[i]   = uLat;
      histLng[i]   = uLng;
    }
    histInit         = true;
    graphNeedsRedraw = true;
    return;
  }
  for (int i = 0; i < GRAPH_PTS - 1; i++) {
    histPH[i]    = histPH[i + 1];
    histTemp[i]  = histTemp[i + 1];
    histTDS[i]   = histTDS[i + 1];
    histNTU[i]   = histNTU[i + 1];
    histWQI[i]   = histWQI[i + 1];
    histDepth[i] = histDepth[i + 1];
    histLat[i]   = histLat[i + 1];
    histLng[i]   = histLng[i + 1];
  }
  histPH[GRAPH_PTS - 1]    = phVal;
  histTemp[GRAPH_PTS - 1]  = tempVal;
  histTDS[GRAPH_PTS - 1]   = uTDS;
  histNTU[GRAPH_PTS - 1]   = uNTU;
  histWQI[GRAPH_PTS - 1]   = uWQI;
  histDepth[GRAPH_PTS - 1] = uDepthM;
  histLat[GRAPH_PTS - 1]   = uLat;
  histLng[GRAPH_PTS - 1]   = uLng;
  graphNeedsRedraw         = true;
}

int countConnectedHwBits(unsigned int mask) {
  int bits = 0;
  for (int i = 0; i < HW_TOTAL_COMPONENTS; i++) {
    if (mask & (1U << i)) bits++;
  }
  return bits;
}

int calcHwHealthPercent(unsigned int mask) {
  return (countConnectedHwBits(mask) * 100) / HW_TOTAL_COMPONENTS;
}

// Tạo chuỗi liệt kê các linh kiện đang CHƯA CẮM / MẤT KẾT NỐI (14 thành phần)
void buildMissingHwString(unsigned int mask, char* outBuf, size_t maxLen) {
  outBuf[0] = '\0';
  struct Item { uint16_t bit; const char* name; };
  static const Item items[] = {
    {HW_OK_DS18B20, "DS18B20"},
    {HW_OK_PH,      "pH"},
    {HW_OK_TDS,     "TDS"},
    {HW_OK_NTU,     "NTU"},
    {HW_OK_ACS712,  "ACS712"},
    {HW_OK_BAT3S,   "Pin3S"},
    {HW_OK_MPU6050, "MPU6050"},
    {HW_OK_GY271,   "GY271"},
    {HW_OK_LORA,    "LoRa"},
    {HW_OK_SIM4G,   "SIM4G"},
    {HW_OK_GPS,     "GPS"},
    {HW_OK_DIST,    "Sonar"},
    {HW_OK_SOLAR,   "Solar"},
    {HW_OK_BOOST,   "Boost"},
    {HW_OK_DHT11,   "DHT11"},
    {HW_OK_LIDAR,   "LiDAR"}
  };
  size_t len = 0;
  int missingCnt = 0;
  for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
    if ((mask & items[i].bit) == 0) {
      int n = snprintf(outBuf + len, maxLen - len, "%s%s", (missingCnt > 0) ? "," : "", items[i].name);
      if (n > 0 && len + (size_t)n < maxLen) len += (size_t)n;
      missingCnt++;
    }
  }
  if (missingCnt == 0) {
    snprintf(outBuf, maxLen, "DU 16/16 LINH KIEN OK!");
  }
}

bool isValidCamStreamUrl(const char* url) {
  if (!url) return false;
  if (url[0] == '\0') return true;
  if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) return false;
  for (size_t i = 0; url[i] != '\0'; i++) {
    unsigned char ch = (unsigned char)url[i];
    if (ch < 0x20 || ch == '"' || ch == '\'' || ch == ' ') return false;
  }
  return true;
}

bool isValidDiscordWebhookUrl(const char* url) {
  if (!url || url[0] == '\0') return false;
  bool okPrefix = (strncmp(url, "https://discord.com/api/webhooks/", 33) == 0) ||
                  (strncmp(url, "https://discordapp.com/api/webhooks/", 36) == 0);
  if (!okPrefix) return false;
  for (size_t i = 0; url[i] != '\0'; i++) {
    unsigned char ch = (unsigned char)url[i];
    if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') return false;
  }
  return true;
}

bool hasInvalidRfFieldChars(const char* s) {
  if (!s) return false;
  for (size_t i = 0; s[i] != '\0'; i++) {
    unsigned char ch = (unsigned char)s[i];
    if (ch < 0x20 || ch == 0x7F || ch == '|' || ch == '~' || ch == '*') return true;
  }
  return false;
}

bool extractJsonStrField(const char* json, const char* key, char* out, size_t outMax) {
  if (!json || !key || !out || outMax == 0) return false;
  out[0] = '\0';
  char needle[48];
  snprintf(needle, sizeof(needle), "\"%s\"", key);
  const char* kPos = strstr(json, needle);
  if (!kPos) return false;
  const char* colon = strchr(kPos + strlen(needle), ':');
  if (!colon) return false;
  const char* q1 = strchr(colon + 1, '"');
  if (!q1) return false;
  q1++;
  size_t idx = 0;
  while (q1[idx] != '\0' && q1[idx] != '"' && idx + 1 < outMax) {
    if (q1[idx] == '\\' && q1[idx + 1] != '\0') { q1++; }
    out[idx] = q1[idx];
    idx++;
  }
  if (q1[idx] != '"') {
    out[0] = '\0';
    return false;
  }
  out[idx] = '\0';
  return true;
}

double extractJsonNumField(const char* json, const char* key, double fallbackVal) {
  if (!json || !key) return fallbackVal;
  char needle[48];
  snprintf(needle, sizeof(needle), "\"%s\"", key);
  const char* kPos = strstr(json, needle);
  if (!kPos) return fallbackVal;
  const char* colon = strchr(kPos + strlen(needle), ':');
  if (!colon) return fallbackVal;
  colon++;
  while (*colon == ' ' || *colon == '\t') colon++;
  if (*colon == '\0') return fallbackVal;
  char* endPtr = nullptr;
  double v = strtod(colon, &endPtr);
  return (endPtr != colon) ? v : fallbackVal;
}

bool isGoogleUrlConfigured() {
  char gsUrlTmp[180];
  portENTER_CRITICAL(&gcsDataMux);
  copyStringSafe(gsUrlTmp, sizeof(gsUrlTmp), gsheetScriptUrl);
  portEXIT_CRITICAL(&gcsDataMux);
  return isValidGoogleScriptUrl(gsUrlTmp);
}

// Thoát ký tự đặc biệt để chuỗi luôn hợp lệ khi nhúng vào JSON.
// SSID/Wi-Fi hoặc URL có dấu " hoặc \ sẽ làm hỏng toàn bộ JSON nếu không thoát.
void jsonEscapeInto(char* out, size_t outLen, const char* in) {
  chemJsonEscapeInto(out, outLen, in);
}

void buildGoogleSheetsFullUrl(char* outBuf, size_t maxLen, bool isProfile, const char* srcName) {
  char baseUrl[180];
  portENTER_CRITICAL(&gcsDataMux);
  copyStringSafe(baseUrl, sizeof(baseUrl), gsheetScriptUrl);
  portEXIT_CRITICAL(&gcsDataMux);
  if (isProfile) {
    WaterLayerSample s1, s2, s3;
    portENTER_CRITICAL(&gcsDataMux);
    s1 = gcsLayerSurf; s2 = gcsLayerMid; s3 = gcsLayerBot;
    portEXIT_CRITICAL(&gcsDataMux);
    snprintf(
      outBuf, maxLen,
      "%s?mode=profile&ph1=%.2f&tds1=%.0f&ntu1=%.0f&t1=%.1f&do1=%.2f"
      "&ph2=%.2f&tds2=%.0f&ntu2=%.0f&t2=%.1f&do2=%.2f"
      "&ph3=%.2f&tds3=%.0f&ntu3=%.0f&t3=%.1f&do3=%.2f&src=%s&fw=%s",
      baseUrl,
      s1.ph, s1.tds, s1.ntu, s1.temp, s1.doMgL,
      s2.ph, s2.tds, s2.ntu, s2.temp, s2.doMgL,
      s3.ph, s3.tds, s3.ntu, s3.temp, s3.doMgL,
      srcName, FW_VERSION
    );
  } else {
    unsigned long lSeq; float lPH, lDO, lTDS, lNTU, lTemp, lWatt, lAmp, lBat, lRoll, lPitch, lHdg;
    double lLat, lLng; int lRSSI, lWQI; float lSNR, lDep, lEC, lSpd, lAlt, lHomeD, lTgtHdg;
    unsigned int lHw, lAlr, lSats, lFlags2;
    float lDist, lSolV, lBstV, lSolW, lSAmp; uint8_t lPwrSt;

    portENTER_CRITICAL(&gcsDataMux);
    lSeq = uS3SeqId; lPH = uPH; lDO = uDO; lTDS = uTDS; lNTU = uNTU; lTemp = uTemp;
    lWatt = uPowerWatt; lAmp = uAmp; lBat = uBat; lRoll = uRoll; lPitch = uPitch; lHdg = uHeading;
    lLat = uLat; lLng = uLng; lRSSI = uRSSI; lSNR = uSNR; lHw = uHwHealth; lAlr = uAlertFlags;
    lWQI = uWQI; lDep = uDepthM; lEC = uEC; lSats = uSats; lSpd = uGpsSpeedKmph;
    lAlt = uGpsAltM; lHomeD = uHomeDistanceM; lFlags2 = uFlags2; lTgtHdg = uTargetHeadingDeg;
    lDist = uDistCm; lSolV = uSolarV; lBstV = uBoostV; lSolW = uSolarW; lSAmp = uSignedAmp; lPwrSt = uPowerState;
    portEXIT_CRITICAL(&gcsDataMux);

    bool alarmNow = (lAlr & (ALERT_MOTOR_JAM | ALERT_HIGH_TILT | ALERT_WATER_QUAL | ALERT_LOW_BATTERY)) != 0;
    snprintf(
      outBuf, maxLen,
      "%s?mode=tele&seq=%lu&ph=%.2f&do=%.2f&tds=%.0f&ntu=%.0f"
      "&temp=%.1f&watt=%.1f&amp=%.2f&bat=%.2f&roll=%.1f&pitch=%.1f&hdg=%.0f"
      "&lat=%.5f&lng=%.5f&rssi=%d&snr=%.1f&hw=%d&hwm=%u&alr=%u&wqi=%d&dep=%.2f&ec=%.0f"
      "&sats=%u&spd=%.2f&alt=%.1f&homed=%.1f&flags2=%u&tgthdg=%.0f"
      "&dist=%.0f&solv=%.1f&bstv=%.1f&solw=%.1f&samp=%.2f&pwrst=%u&alarm=%d&src=%s&fw=%s",
      baseUrl, (unsigned long)lSeq,
      lPH, lDO, lTDS, lNTU, lTemp, lWatt, lAmp, lBat,
      lRoll, lPitch, lHdg, lLat, lLng, lRSSI, lSNR,
      calcHwHealthPercent(lHw), lHw, lAlr, lWQI, lDep, lEC,
      lSats, lSpd, lAlt, lHomeD, lFlags2, lTgtHdg,
      lDist, lSolV, lBstV, lSolW, lSAmp, (unsigned int)lPwrSt,
      alarmNow ? 1 : 0, srcName, FW_VERSION
    );
  }
}

const char* getCompassDir(float heading) {
  if (heading >= 337.5f || heading < 22.5f)  return "B";
  if (heading < 67.5f)                       return "DB";
  if (heading < 112.5f)                      return "D";
  if (heading < 157.5f)                      return "DN";
  if (heading < 202.5f)                      return "N";
  if (heading < 247.5f)                      return "TN";
  if (heading < 292.5f)                      return "T";
  return "TB";
}

const char* getNoiseLevelText(float snr, int rssi, uint16_t &outColor) {
  if (snr >= 5.0f && rssi >= -90) {
    outColor = C_GREEN;
    return "SACH";
  } else if (snr >= -2.0f && rssi >= -102) {
    outColor = C_YELLOW;
    return "NHIEU NHE";
  } else {
    outColor = C_RED;
    return "NHIEU CAO";
  }
}

const char* getAutoStageShortText(int stage) {
  switch (stage) {
    case AUTO_STAGE_HOMING_START: return "VE HOME 0m";
    case AUTO_STAGE_MOVE_SURF:    return "HA MAT 0.3m";
    case AUTO_STAGE_WAIT_SURF:    return "DO MAT 0.3m";
    case AUTO_STAGE_MOVE_MID:     return "HA GIUA 1m";
    case AUTO_STAGE_WAIT_MID:     return "DO GIUA 1m";
    case AUTO_STAGE_MOVE_BOT:     return "HA DAY 1.8m";
    case AUTO_STAGE_LIFT_BOT:     return "NHAC BUN 5cm";
    case AUTO_STAGE_WAIT_BOT:     return "DO DAY 1.8m";
    case AUTO_STAGE_RETURN_HOME:  return "THU VE HOME";
    case AUTO_STAGE_COMPLETED:    return "HOAN TAT 3T";
    default:                      return "L298N + JOY";
  }
}

void drawProgressBar(int x, int y, int w, int h, int percent, uint16_t fillCol) {
  percent = constrain(percent, 0, 100);
  int fillW = ((w - 2) * percent) / 100;
  selectTFT();
  tft.startWrite();
  tft.drawRect(x, y, w, h, C_DARKGREY);
  if (fillW > 0) {
    tft.fillRect(x + 1, y + 1, fillW, h - 2, fillCol);
  }
  if (fillW < w - 2) {
    tft.fillRect(x + 1 + fillW, y + 1, (w - 2) - fillW, h - 2, C_BLACK);
  }
  tft.endWrite();
  deselectTFT();
}


// Lightweight Single Root CA (GTS Root R4 ECC — ~566 B PEM, for Discord WE1 & Google Script ECDSA)
static const char GCS_CA_GTS_R4_PEM[] PROGMEM =
"-----BEGIN CERTIFICATE-----\n"
"MIICCTCCAY6gAwIBAgINAgPlwGjvYxqccpBQUjAKBggqhkjOPQQDAzBHMQswCQYD\n"
"VQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEUMBIG\n"
"A1UEAxMLR1RTIFJvb3QgUjQwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAwMDAw\n"
"WjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2Vz\n"
"IExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjQwdjAQBgcqhkjOPQIBBgUrgQQAIgNi\n"
"AATzdHOnaItgrkO4NcWBMHtLSZ37wWHO5t5GvWvVYRg1rkDdc/eJkTBa6zzuhXyi\n"
"QHY7qca4R9gq55KRanPpsXI5nymfopjTX15YhmUPoYRlBtHci8nHc8iMai/lxKvR\n"
"HYqjQjBAMA4GA1UdDwEB/wQEAwIBhjAPBgNVHRMBAf8EBTADAQH/MB0GA1UdDgQW\n"
"BBSATNbrdP9JNqPV2Py1PsVq8JQdjDAKBggqhkjOPQQDAwNpADBmAjEA6ED/g94D\n"
"9J+uHXqnLrmvT/aDHQ4thQEd0dlq7A/Cr8deVl5c1RxYIigL9zC2L7F8AjEA8GE8\n"
"p/SgguMh1YQdc4acLa/KNJvxn7kjNuK8YAOdgLOaVsjh4rsUecrNIdSUtUlD\n"
"-----END CERTIFICATE-----\n";

// Google Root CAs (GTS Root R1 + GTS Root R4 — for Firebase RTDB & Google Apps Script)
static const char GCS_CA_GOOGLE_PEM[] PROGMEM =
"-----BEGIN CERTIFICATE-----\n"
"MIIFVzCCAz+gAwIBAgINAgPlk28xsBNJiGuiFzANBgkqhkiG9w0BAQwFADBHMQsw\n"
"CQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEU\n"
"MBIGA1UEAxMLR1RTIFJvb3QgUjEwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAw\n"
"MDAwWjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZp\n"
"Y2VzIExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjEwggIiMA0GCSqGSIb3DQEBAQUA\n"
"A4ICDwAwggIKAoICAQC2EQKLHuOhd5s73L+UPreVp0A8of2C+X0yBoJx9vaMf/vo\n"
"27xqLpeXo4xL+Sv2sfnOhB2x+cWX3u+58qPpvBKJXqeqUqv4IyfLpLGcY9vXmX7w\n"
"Cl7raKb0xlpHDU0QM+NOsROjyBhsS+z8CZDfnWQpJSMHobTSPS5g4M/SCYe7zUjw\n"
"TcLCeoiKu7rPWRnWr4+wB7CeMfGCwcDfLqZtbBkOtdh+JhpFAz2weaSUKK0Pfybl\n"
"qAj+lug8aJRT7oM6iCsVlgmy4HqMLnXWnOunVmSPlk9orj2XwoSPwLxAwAtcvfaH\n"
"szVsrBhQf4TgTM2S0yDpM7xSma8ytSmzJSq0SPly4cpk9+aCEI3oncKKiPo4Zor8\n"
"Y/kB+Xj9e1x3+naH+uzfsQ55lVe0vSbv1gHR6xYKu44LtcXFilWr06zqkUspzBmk\n"
"MiVOKvFlRNACzqrOSbTqn3yDsEB750Orp2yjj32JgfpMpf/VjsPOS+C12LOORc92\n"
"wO1AK/1TD7Cn1TsNsYqiA94xrcx36m97PtbfkSIS5r762DL8EGMUUXLeXdYWk70p\n"
"aDPvOmbsB4om3xPXV2V4J95eSRQAogB/mqghtqmxlbCluQ0WEdrHbEg8QOB+DVrN\n"
"VjzRlwW5y0vtOUucxD/SVRNuJLDWcfr0wbrM7Rv1/oFB2ACYPTrIrnqYNxgFlQID\n"
"AQABo0IwQDAOBgNVHQ8BAf8EBAMCAYYwDwYDVR0TAQH/BAUwAwEB/zAdBgNVHQ4E\n"
"FgQU5K8rJnEaK0gnhS9SZizv8IkTcT4wDQYJKoZIhvcNAQEMBQADggIBAJ+qQibb\n"
"C5u+/x6Wki4+omVKapi6Ist9wTrYggoGxval3sBOh2Z5ofmmWJyq+bXmYOfg6LEe\n"
"QkEzCzc9zolwFcq1JKjPa7XSQCGYzyI0zzvFIoTgxQ6KfF2I5DUkzps+GlQebtuy\n"
"h6f88/qBVRRiClmpIgUxPoLW7ttXNLwzldMXG+gnoot7TiYaelpkttGsN/H9oPM4\n"
"7HLwEXWdyzRSjeZ2axfG34arJ45JK3VmgRAhpuo+9K4l/3wV3s6MJT/KYnAK9y8J\n"
"ZgfIPxz88NtFMN9iiMG1D53Dn0reWVlHxYciNuaCp+0KueIHoI17eko8cdLiA6Ef\n"
"MgfdG+RCzgwARWGAtQsgWSl4vflVy2PFPEz0tv/bal8xa5meLMFrUKTX5hgUvYU/\n"
"Z6tGn6D/Qqc6f1zLXbBwHSs09dR2CQzreExZBfMzQsNhFRAbd03OIozUhfJFfbdT\n"
"6u9AWpQKXCBfTkBdYiJ23//OYb2MI3jSNwLgjt7RETeJ9r/tSQdirpLsQBqvFAnZ\n"
"0E6yove+7u7Y/9waLd64NnHi/Hm3lCXRSHNboTXns5lndcEZOitHTtNCjv0xyBZm\n"
"2tIMPNuzjsmhDYAPexZ3FL//2wmUspO8IFgV6dtxQ/PeEMMA3KgqlbbC1j+Qa3bb\n"
"bP6MvPJwNQzcmRk13NfIRmPVNnGuV/u3gm3c\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIICCTCCAY6gAwIBAgINAgPlwGjvYxqccpBQUjAKBggqhkjOPQQDAzBHMQswCQYD\n"
"VQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEUMBIG\n"
"A1UEAxMLR1RTIFJvb3QgUjQwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAwMDAw\n"
"WjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2Vz\n"
"IExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjQwdjAQBgcqhkjOPQIBBgUrgQQAIgNi\n"
"AATzdHOnaItgrkO4NcWBMHtLSZ37wWHO5t5GvWvVYRg1rkDdc/eJkTBa6zzuhXyi\n"
"QHY7qca4R9gq55KRanPpsXI5nymfopjTX15YhmUPoYRlBtHci8nHc8iMai/lxKvR\n"
"HYqjQjBAMA4GA1UdDwEB/wQEAwIBhjAPBgNVHRMBAf8EBTADAQH/MB0GA1UdDgQW\n"
"BBSATNbrdP9JNqPV2Py1PsVq8JQdjDAKBggqhkjOPQQDAwNpADBmAjEA6ED/g94D\n"
"9J+uHXqnLrmvT/aDHQ4thQEd0dlq7A/Cr8deVl5c1RxYIigL9zC2L7F8AjEA8GE8\n"
"p/SgguMh1YQdc4acLa/KNJvxn7kjNuK8YAOdgLOaVsjh4rsUecrNIdSUtUlD\n"
"-----END CERTIFICATE-----\n";

// Pinned Root CA bundle (GTS Root R1 + GTS Root R4 + DigiCert Global Root G2 + ISRG Root X1)
static const char GCS_ROOT_CA_PEM[] PROGMEM =
"-----BEGIN CERTIFICATE-----\n"
"MIIFVzCCAz+gAwIBAgINAgPlk28xsBNJiGuiFzANBgkqhkiG9w0BAQwFADBHMQsw\n"
"CQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEU\n"
"MBIGA1UEAxMLR1RTIFJvb3QgUjEwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAw\n"
"MDAwWjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZp\n"
"Y2VzIExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjEwggIiMA0GCSqGSIb3DQEBAQUA\n"
"A4ICDwAwggIKAoICAQC2EQKLHuOhd5s73L+UPreVp0A8of2C+X0yBoJx9vaMf/vo\n"
"27xqLpeXo4xL+Sv2sfnOhB2x+cWX3u+58qPpvBKJXqeqUqv4IyfLpLGcY9vXmX7w\n"
"Cl7raKb0xlpHDU0QM+NOsROjyBhsS+z8CZDfnWQpJSMHobTSPS5g4M/SCYe7zUjw\n"
"TcLCeoiKu7rPWRnWr4+wB7CeMfGCwcDfLqZtbBkOtdh+JhpFAz2weaSUKK0Pfybl\n"
"qAj+lug8aJRT7oM6iCsVlgmy4HqMLnXWnOunVmSPlk9orj2XwoSPwLxAwAtcvfaH\n"
"szVsrBhQf4TgTM2S0yDpM7xSma8ytSmzJSq0SPly4cpk9+aCEI3oncKKiPo4Zor8\n"
"Y/kB+Xj9e1x3+naH+uzfsQ55lVe0vSbv1gHR6xYKu44LtcXFilWr06zqkUspzBmk\n"
"MiVOKvFlRNACzqrOSbTqn3yDsEB750Orp2yjj32JgfpMpf/VjsPOS+C12LOORc92\n"
"wO1AK/1TD7Cn1TsNsYqiA94xrcx36m97PtbfkSIS5r762DL8EGMUUXLeXdYWk70p\n"
"aDPvOmbsB4om3xPXV2V4J95eSRQAogB/mqghtqmxlbCluQ0WEdrHbEg8QOB+DVrN\n"
"VjzRlwW5y0vtOUucxD/SVRNuJLDWcfr0wbrM7Rv1/oFB2ACYPTrIrnqYNxgFlQID\n"
"AQABo0IwQDAOBgNVHQ8BAf8EBAMCAYYwDwYDVR0TAQH/BAUwAwEB/zAdBgNVHQ4E\n"
"FgQU5K8rJnEaK0gnhS9SZizv8IkTcT4wDQYJKoZIhvcNAQEMBQADggIBAJ+qQibb\n"
"C5u+/x6Wki4+omVKapi6Ist9wTrYggoGxval3sBOh2Z5ofmmWJyq+bXmYOfg6LEe\n"
"QkEzCzc9zolwFcq1JKjPa7XSQCGYzyI0zzvFIoTgxQ6KfF2I5DUkzps+GlQebtuy\n"
"h6f88/qBVRRiClmpIgUxPoLW7ttXNLwzldMXG+gnoot7TiYaelpkttGsN/H9oPM4\n"
"7HLwEXWdyzRSjeZ2axfG34arJ45JK3VmgRAhpuo+9K4l/3wV3s6MJT/KYnAK9y8J\n"
"ZgfIPxz88NtFMN9iiMG1D53Dn0reWVlHxYciNuaCp+0KueIHoI17eko8cdLiA6Ef\n"
"MgfdG+RCzgwARWGAtQsgWSl4vflVy2PFPEz0tv/bal8xa5meLMFrUKTX5hgUvYU/\n"
"Z6tGn6D/Qqc6f1zLXbBwHSs09dR2CQzreExZBfMzQsNhFRAbd03OIozUhfJFfbdT\n"
"6u9AWpQKXCBfTkBdYiJ23//OYb2MI3jSNwLgjt7RETeJ9r/tSQdirpLsQBqvFAnZ\n"
"0E6yove+7u7Y/9waLd64NnHi/Hm3lCXRSHNboTXns5lndcEZOitHTtNCjv0xyBZm\n"
"2tIMPNuzjsmhDYAPexZ3FL//2wmUspO8IFgV6dtxQ/PeEMMA3KgqlbbC1j+Qa3bb\n"
"bP6MvPJwNQzcmRk13NfIRmPVNnGuV/u3gm3c\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIICCTCCAY6gAwIBAgINAgPlwGjvYxqccpBQUjAKBggqhkjOPQQDAzBHMQswCQYD\n"
"VQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEUMBIG\n"
"A1UEAxMLR1RTIFJvb3QgUjQwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAwMDAw\n"
"WjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2Vz\n"
"IExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjQwdjAQBgcqhkjOPQIBBgUrgQQAIgNi\n"
"AATzdHOnaItgrkO4NcWBMHtLSZ37wWHO5t5GvWvVYRg1rkDdc/eJkTBa6zzuhXyi\n"
"QHY7qca4R9gq55KRanPpsXI5nymfopjTX15YhmUPoYRlBtHci8nHc8iMai/lxKvR\n"
"HYqjQjBAMA4GA1UdDwEB/wQEAwIBhjAPBgNVHRMBAf8EBTADAQH/MB0GA1UdDgQW\n"
"BBSATNbrdP9JNqPV2Py1PsVq8JQdjDAKBggqhkjOPQQDAwNpADBmAjEA6ED/g94D\n"
"9J+uHXqnLrmvT/aDHQ4thQEd0dlq7A/Cr8deVl5c1RxYIigL9zC2L7F8AjEA8GE8\n"
"p/SgguMh1YQdc4acLa/KNJvxn7kjNuK8YAOdgLOaVsjh4rsUecrNIdSUtUlD\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh\n"
"MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3\n"
"d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH\n"
"MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT\n"
"MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j\n"
"b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG\n"
"9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI\n"
"2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx\n"
"1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ\n"
"q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz\n"
"tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ\n"
"vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP\n"
"BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQUTiJUIBiV\n"
"5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY\n"
"1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4\n"
"NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG\n"
"Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91\n"
"8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe\n"
"pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl\n"
"MrY=\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw\n"
"TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh\n"
"cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4\n"
"WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu\n"
"ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY\n"
"MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc\n"
"h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+\n"
"0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U\n"
"A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW\n"
"T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH\n"
"B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC\n"
"B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv\n"
"KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn\n"
"OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn\n"
"jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw\n"
"qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI\n"
"rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV\n"
"HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq\n"
"hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL\n"
"ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ\n"
"3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK\n"
"NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5\n"
"ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur\n"
"TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC\n"
"jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc\n"
"oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq\n"
"4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA\n"
"mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d\n"
"emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=\n"
"-----END CERTIFICATE-----\n";

bool sendDiscordWebhookFromGCS(bool isProfile, bool isAlert, const char* customMsg) {
  if (WiFi.status() != WL_CONNECTED) {
    portENTER_CRITICAL(&gcsDataMux);
    discordLastStatus = -2; // Mat ket noi WiFi STA
    portEXIT_CRITICAL(&gcsDataMux);
    return false;
  }
  char dcUrlLocal[220];
  portENTER_CRITICAL(&gcsDataMux);
  copyStringSafe(dcUrlLocal, sizeof(dcUrlLocal), discordWebhookUrl);
  portEXIT_CRITICAL(&gcsDataMux);

  if (!isValidDiscordWebhookUrl(dcUrlLocal)) {
    portENTER_CRITICAL(&gcsDataMux);
    discordLastStatus = -3; // Chua cau hinh hoac sai dinh dang Discord Webhook URL
    portEXIT_CRITICAL(&gcsDataMux);
    return false;
  }
  if (ESP.getMaxAllocHeap() < 36000) {
    portENTER_CRITICAL(&gcsDataMux);
    discordLastStatus = -5; // Heap phan manh -> Bo qua TLS tranh OOM
    portEXIT_CRITICAL(&gcsDataMux);
    return false;
  }

  char* jsonBuf = (char*)malloc(2900);
  if (!jsonBuf) {
    portENTER_CRITICAL(&gcsDataMux);
    discordLastStatus = -4;
    portEXIT_CRITICAL(&gcsDataMux);
    return false;
  }

  // Scope toàn bộ buffer định dạng tạm trong block riêng để giải phóng stack trước khi bắt tay TLS
  {
    const char* title = customMsg ? customMsg : (
      isAlert ? "🚨 [CẢNH BÁO KHẨN CẤP] USV PHÁT HIỆN SỰ CỐ TẠI HIỆN TRƯỜNG!" :
      (isProfile ? "🔬 [HỒ SƠ ĐO SÂU 3 TẦNG] KẾT QUẢ QUAN TRẮC ĐỘ SÂU (MẶT - GIỮA - ĐÁY)" :
                   "🌊 [USV AQUA-MONITOR] BÁO CÁO GIÁM SÁT MÔI TRƯỜNG NƯỚC & THIẾT BỊ")
    );
    char titleEsc[240];
    jsonEscapeInto(titleEsc, sizeof(titleEsc), title);

    // Fix #C11: Đọc bản sao nguyên tử các biến Telemetry dưới khóa gcsDataMux trước khi tạo JSON
    unsigned long lLastRx, lSeq, lExpTxInt, lRttMs;
    unsigned int lHw, lAlr, lSats;
    uint8_t lBatCells;
    float lPH, lTDS, lNTU, lTemp, lDO, lEC, lBat, lAmp, lWatt, lDep;
    float lRoll, lPitch, lHdg, lTgtHdg, lSpd, lHomeD, lSNR, lDist, lSolV, lBstV, lSolW;
    double lLat, lLng;
    int lWQI, lRSSI;
    WaterLayerSample lSurf, lMid, lBot;
    portENTER_CRITICAL(&gcsDataMux);
    lLastRx = lastRxFromBuoy; lSeq = uS3SeqId; lHw = uHwHealth; lAlr = uAlertFlags; lSats = uSats;
    lExpTxInt = gcsExpectedTxIntervalMs; lRttMs = uLoraRttMs; lBatCells = uBatCellsCfg;
    lPH = uPH; lTDS = uTDS; lNTU = uNTU; lTemp = uTemp; lDO = uDO; lEC = uEC;
    lBat = uBat; lAmp = uAmp; lWatt = uPowerWatt; lDep = uDepthM;
    lRoll = uRoll; lPitch = uPitch; lHdg = uHeading; lTgtHdg = uTargetHeadingDeg;
    lSpd = uGpsSpeedKmph; lHomeD = uHomeDistanceM; lSNR = uSNR;
    lDist = uDistCm; lSolV = uSolarV; lBstV = uBoostV; lSolW = uSolarW;
    lLat = uLat; lLng = uLng; lWQI = uWQI; lRSSI = uRSSI;
    lSurf = gcsLayerSurf; lMid = gcsLayerMid; lBot = gcsLayerBot;
    portEXIT_CRITICAL(&gcsDataMux);

    int color = (isAlert || (lAlr != 0)) ? 15158332 : (isProfile ? 3447003 : 3066993);

    // Chỉ báo số liệu khi Phao đang online và cảm biến tương ứng ĐÃ CẮM.
    bool hasTele = (lLastRx > 0) && ((millis() - lLastRx) < max(10000UL, lExpTxInt * 3UL));
    bool okPH    = hasTele && (lHw & HW_OK_PH)      && lPH   > 0.0f;
    bool okTDS   = hasTele && (lHw & HW_OK_TDS)     && lTDS  > 0.0f;
    bool okNTU   = hasTele && (lHw & HW_OK_NTU)     && lNTU  > 0.0f;
    bool okTemp  = hasTele && (lHw & HW_OK_DS18B20) && lTemp > 0.0f;
    bool okDO    = hasTele && lDO > 0.0f;
    bool okEC    = hasTele && lEC > 0.0f;
    bool okWQI   = hasTele && lWQI > 0;
    bool okBat   = hasTele && (lHw & HW_OK_BAT3S)   && lBat > 0.0f;
    bool okAmp   = hasTele && (lHw & HW_OK_ACS712)  != 0;
    bool okImu   = hasTele && (lHw & HW_OK_MPU6050) != 0;
    bool okMag   = hasTele && (lHw & HW_OK_GY271)   != 0;
    bool okDist  = hasTele && (lHw & HW_OK_DIST)    != 0;
    bool okSol   = hasTele && (lHw & HW_OK_SOLAR)   != 0;
    bool okBst   = hasTele && (lHw & HW_OK_BOOST)   != 0;
    bool gpsOk   = hasTele && (lHw & HW_OK_GPS) && lSats > 0 && (lLat != 0.0 || lLng != 0.0);

    char sPH[24], sDO[28], sTDS[24], sEC[28], sNTU[24], sTemp[24], sWQI[16];
    if (okPH)   snprintf(sPH,   sizeof(sPH),   "%.2f", lPH);        else copyStringSafe(sPH,   sizeof(sPH),   "--");
    if (okDO)   snprintf(sDO,   sizeof(sDO),   "%.2f mg/L", lDO);   else copyStringSafe(sDO,   sizeof(sDO),   "--");
    if (okTDS)  snprintf(sTDS,  sizeof(sTDS),  "%.0f ppm", lTDS);   else copyStringSafe(sTDS,  sizeof(sTDS),  "--");
    if (okEC)   snprintf(sEC,   sizeof(sEC),   "%.0f µS/cm", lEC);  else copyStringSafe(sEC,   sizeof(sEC),   "--");
    if (okNTU)  snprintf(sNTU,  sizeof(sNTU),  "%.0f NTU", lNTU);   else copyStringSafe(sNTU,  sizeof(sNTU),  "--");
    if (okTemp) snprintf(sTemp, sizeof(sTemp), "%.1f °C", lTemp);   else copyStringSafe(sTemp, sizeof(sTemp), "--");
    if (okWQI)  snprintf(sWQI,  sizeof(sWQI),  "%d/100", lWQI);     else copyStringSafe(sWQI,  sizeof(sWQI),  "--");

    char waterField[560];
    if (isProfile && (lSurf.valid || lMid.valid || lBot.valid)) {
      snprintf(waterField, sizeof(waterField),
        "• **Mặt (0.3m)**: pH `%.2f` | TDS `%.0f` | NTU `%.0f` | `%.1f°C` | DO `%.2f`\\n"
        "• **Giữa (1.0m)**: pH `%.2f` | TDS `%.0f` | NTU `%.0f` | `%.1f°C` | DO `%.2f`\\n"
        "• **Đáy (1.8m)**: pH `%.2f` | TDS `%.0f` | NTU `%.0f` | `%.1f°C` | DO `%.2f`",
        lSurf.ph, lSurf.tds, lSurf.ntu, lSurf.temp, lSurf.doMgL,
        lMid.ph,  lMid.tds,  lMid.ntu,  lMid.temp,  lMid.doMgL,
        lBot.ph,  lBot.tds,  lBot.ntu,  lBot.temp,  lBot.doMgL
      );
    } else {
      snprintf(waterField, sizeof(waterField),
        "• **pH**: `%s` | **DO**: `%s`\\n"
        "• **TDS**: `%s` | **EC**: `%s`\\n"
        "• **Độ đục**: `%s` | **Nhiệt độ**: `%s`\\n"
        "• **Chỉ số VN-WQI**: **%s**",
        sPH, sDO, sTDS, sEC, sNTU, sTemp, sWQI
      );
    }

    char sBat[32], sAmp[24], sWatt[24], sDepth[24], sSol[36], sBst[24];
    if (okBat) snprintf(sBat, sizeof(sBat), "%.2f V (%d%%)", lBat, calcBattery3SPercent(lBat, lBatCells));
    else       copyStringSafe(sBat, sizeof(sBat), "--");
    if (okAmp) snprintf(sAmp, sizeof(sAmp), "%.2f A", lAmp);
    else       copyStringSafe(sAmp, sizeof(sAmp), "--");
    if (okBat && okAmp) snprintf(sWatt, sizeof(sWatt), "%.2f W", lWatt);
    else                copyStringSafe(sWatt, sizeof(sWatt), "--");
    if (hasTele) snprintf(sDepth, sizeof(sDepth), "%.2f m", lDep);
    else         copyStringSafe(sDepth, sizeof(sDepth), "--");
    if (okSol) snprintf(sSol, sizeof(sSol), "%.1fV / %.1fW", lSolV, lSolW);
    else       copyStringSafe(sSol, sizeof(sSol), "--");
    if (okBst) snprintf(sBst, sizeof(sBst), "%.1f V", lBstV);
    else       copyStringSafe(sBst, sizeof(sBst), "--");

    char pwrField[420];
    snprintf(pwrField, sizeof(pwrField),
      "• **Pin**: `%s` | **Dòng**: `%s`\\n"
      "• **Công suất**: `%s` | **Solar**: `%s`\\n"
      "• **Tăng áp Boost**: `%s` | **Tời**: `%s`",
      sBat, sAmp, sWatt, sSol, sBst, sDepth
    );

    char sGps[64], sSats[80], sHome[24], sHdg[48], sDist[28];
    if (gpsOk) snprintf(sGps,  sizeof(sGps),  "%.5f, %.5f", lLat, lLng);
    else       copyStringSafe(sGps, sizeof(sGps), "Chưa có GPS FIX");
    if (gpsOk) snprintf(sSats, sizeof(sSats), "%u SV | %.1f km/h", (unsigned)lSats, lSpd);
    else       copyStringSafe(sSats, sizeof(sSats), "--");
    if (gpsOk) snprintf(sHome, sizeof(sHome), "%.1f m", lHomeD);
    else       copyStringSafe(sHome, sizeof(sHome), "--");
    if (okMag) snprintf(sHdg,  sizeof(sHdg),  "%.0f° (Đích: %.0f°)", lHdg, lTgtHdg);
    else       copyStringSafe(sHdg, sizeof(sHdg), "--");
    if (okDist && lDist > 1.0f) snprintf(sDist, sizeof(sDist), "%.0f cm", lDist);
    else                        copyStringSafe(sDist, sizeof(sDist), "--");

    char gpsField[440];
    snprintf(gpsField, sizeof(gpsField),
      "• **Tọa độ**: `%s`\\n"
      "• **Vệ tinh**: `%s` | **Cách Home**: `%s`\\n"
      "• **La bàn**: `%s` | **LiDAR/JSN**: `%s`",
      sGps, sSats, sHome, sHdg, sDist
    );

    char sRf[64], sImu[48];
    if (hasTele) snprintf(sRf, sizeof(sRf), "%d dBm | SNR: %.1f dB | RTT:%lums", lRSSI, lSNR, lRttMs);
    else         copyStringSafe(sRf, sizeof(sRf), "--");
    if (okImu) snprintf(sImu, sizeof(sImu), "%.1f° / %.1f°", lRoll, lPitch);
    else       copyStringSafe(sImu, sizeof(sImu), "--");

    char rfField[360];
    snprintf(rfField, sizeof(rfField),
      "• **Tri-Link**: `%s` (**HO#%lu**, `P%u`)\\n"
      "• **LoRa RF**: `%s`\\n"
      "• **Gói tin #Seq**: `#%lu` | **Roll/Pitch**: `%s`",
      getActiveLinkTierName((uint8_t)gcsActiveLinkTier),
      (unsigned long)gcsHandoverCount, (unsigned int)gcsLoraProfile,
      sRf, (unsigned long)lSeq, sImu
    );

    char hwField[520];
    snprintf(hwField, sizeof(hwField),
      "%s GPS • %s Compass • %s IMU • %s LoRa\\n"
      "%s pH • %s TDS • %s Nhiệt độ • %s Độ đục\\n"
      "%s ACS712 • %s Pin • %s 4G SIM • %s Sonar • %s Solar • %s Boost",
      (lHw & HW_OK_GPS)     ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_GY271)   ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_MPU6050) ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_LORA)    ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_PH)      ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_TDS)     ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_DS18B20) ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_NTU)     ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_ACS712)  ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_BAT3S)   ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_SIM4G)   ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_DIST)    ? "`[OK]`" : "`[LỖI]`",
      (lHw & HW_OK_SOLAR)   ? "`[OK]`" : "`[OFF]`",
      (lHw & HW_OK_BOOST)   ? "`[OK]`" : "`[LỖI]`"
    );

    // Tuyệt đối không tạo link Google Maps khi chưa có GPS FIX (tránh link toạ độ 0,0 giả).
    char linksField[460];
    if (gpsOk) {
      snprintf(linksField, sizeof(linksField),
        "🌐 [**Xem Bản Đồ 3D WebGL Hồ Nước Trực Quan**](http://192.168.4.1/3d)\\n"
        "📍 [**Xem Vị Trí Vệ Tinh Google Maps**](https://www.google.com/maps?q=%.5f,%.5f)\\n"
        "🕹️ [**Trạm Điều Khiển GCS Web Dashboard**](http://192.168.4.1)",
        lLat, lLng
      );
    } else {
      snprintf(linksField, sizeof(linksField), "%s",
        "🌐 [**Xem Bản Đồ 3D WebGL Hồ Nước Trực Quan**](http://192.168.4.1/3d)\\n"
        "📍 **Vị trí**: Chưa có GPS FIX (không tạo liên kết bản đồ giả)\\n"
        "🕹️ [**Trạm Điều Khiển GCS Web Dashboard**](http://192.168.4.1)"
      );
    }

    snprintf(jsonBuf, 2900,
      "{\"username\":\"ChemStation AI - USV Buoy Monitor\","
      "\"avatar_url\":\"https://img.icons8.com/fluency/96/boat.png\","
      "\"embeds\":[{\"title\":\"%s\",\"color\":%d,"
      "\"fields\":["
      "{\"name\":\"🧪 CHỈ SỐ NƯỚC & CHẤT LƯỢNG\",\"value\":\"%s\",\"inline\":false},"
      "{\"name\":\"🔋 NĂNG LƯỢNG, SOLAR & TĂNG ÁP\",\"value\":\"%s\",\"inline\":true},"
      "{\"name\":\"🧭 GPS, LA BÀN & SONAR\",\"value\":\"%s\",\"inline\":true},"
      "{\"name\":\"📡 VIỄN THÔNG LORA & TRẠM BỜ\",\"value\":\"%s\",\"inline\":false},"
      "{\"name\":\"🛠️ SỨC KHỎE 14 LINH KIỆN PHẦN CỨNG\",\"value\":\"%s\",\"inline\":false},"
      "{\"name\":\"🗺️ BẢN ĐỒ 3D TRỰC QUAN & LIÊN KẾT ĐIỀU HÀNH\",\"value\":\"%s\",\"inline\":false}"
      "],"
      "\"footer\":{\"text\":\"ChemStation AI USV v%s • GCS WiFi Direct\",\"icon_url\":\"https://img.icons8.com/fluency/48/water.png\"}}]}",
      titleEsc, color, waterField, pwrField, gpsField, rfField, hwField, linksField, FW_VERSION
    );
  }

  int httpCode = -1;
  int tlsCode = 0;
  char tlsErr[96] = {0};
  {
    esp_task_wdt_reset();
    WiFiClientSecure client;
    client.setCACert(GCS_CA_GTS_R4_PEM);
    client.setHandshakeTimeout(8);

    HTTPClient https;
    https.setReuse(false);
    https.setTimeout(8000);
    https.setConnectTimeout(5000);

    if (https.begin(client, dcUrlLocal)) {
      https.addHeader("Content-Type", "application/json");
      httpCode = https.POST((uint8_t*)jsonBuf, strlen(jsonBuf));
      https.end();
    }
    if (httpCode < 0) {
      tlsCode = client.lastError(tlsErr, sizeof(tlsErr));
    }
    client.stop();
    esp_task_wdt_reset();
  }
  free(jsonBuf);
  bool ok = (httpCode >= 200 && httpCode < 300);
  portENTER_CRITICAL(&gcsDataMux);
  discordLastStatus = httpCode;
  if (ok) {
    discordPushCount++;
    lastDiscordPushMs = millis();
  }
  portEXIT_CRITICAL(&gcsDataMux);

  if (ok) {
    Serial.printf("[GCS-DISCORD] Webhook POST OK (HTTP %d, Tong: %lu)\n", httpCode, (unsigned long)discordPushCount);
  } else {
    Serial.printf("[GCS-DISCORD] Webhook POST FAIL (HTTP %d, TLS(%d): %s | heap=%u maxblk=%u)\n",
                  httpCode, tlsCode, tlsErr[0] ? tlsErr : "none",
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  }
  return ok;
}

// =========================================================================
// 7. ĐẨY DỮ LIỆU LÊN GOOGLE SHEETS QUA CẢ WIFI (CORE 0 TASK) & MẠCH SIM 4G
// =========================================================================
static inline float gcsSafeF(float v) { return isfinite(v) ? v : 0.0f; }
static inline double gcsSafeD(double v) { return isfinite(v) ? v : 0.0; }

static void pushTelemetryToCloudServer(bool s3OnlineNow, unsigned long s3AgeMs) {
  char srvUrlLocal[180];
  char srvKeyLocal[64];
  float ph, tds, ntu, temp, doV, bat, amp, solv, solw, bstv, hdg, roll, pitch, dep, dF, dL, dR, snr;
  float sonarF, lidarCm, lidarHz, hcsr04Cm, airT, airH, dewP, thermMax;
  double lat, lng;
  int wqi, rssi;
  unsigned int hwm, alr;
  uint16_t bflags;
  unsigned long seq, lastWifiRxMsSnap;
  bool dhtOk, hullCond, camOk, camFlashSnap, dcSetSnap, gsOkSnap;
  uint8_t lidarPwm;
  CamTftFrameHdr camHdr;
  unsigned long dcCntSnap, gsCntSnap;
  int dcHttpSnap, gsHttpSnap;

  portENTER_CRITICAL(&gcsDataMux);
  copyStringSafe(srvUrlLocal, sizeof(srvUrlLocal), cloudServerUrl);
  copyStringSafe(srvKeyLocal, sizeof(srvKeyLocal), cloudApiKey);
  ph = uPH; tds = uTDS; ntu = uNTU; temp = uTemp; doV = uDO; wqi = uWQI;
  bat = uBat; amp = uAmp; solv = uSolarV; solw = uSolarW; bstv = uBoostV;
  lat = uLat; lng = uLng; hdg = uHeading; roll = uRoll; pitch = uPitch; dep = uDepthM;
  dF = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;
  dL = uDistLeftCm; dR = uDistRightCm;
  sonarF = uSonarFrontCm; lidarCm = uLidarCm; lidarHz = uLidarHz; hcsr04Cm = uHcsr04Cm;
  airT = uAirTemp; airH = uAirHum; dewP = uDewPoint; thermMax = uThermalMaxC;
  dhtOk = uDhtOk; hullCond = uHullCondWarn;
  lidarPwm = gcsLidarPwmReq;
  camOk = gcsCamFrameValid; camHdr = gcsCamHdr; camFlashSnap = gcsCamFlashOn;
  seq = uS3SeqId; hwm = uHwHealth; alr = uAlertFlags; bflags = uS3BoardFlags;
  rssi = uRSSI; snr = uSNR;
  lastWifiRxMsSnap = lastWifiRxFromBuoyMs;
  dcSetSnap = isValidDiscordWebhookUrl(discordWebhookUrl);
  dcCntSnap = discordPushCount;
  dcHttpSnap = discordLastStatus;
  gsHttpSnap = gsheetLastStatus;
  gsOkSnap = (gsHttpSnap >= 200 && gsHttpSnap < 300);
  gsCntSnap = gsheetPushCount;
  portEXIT_CRITICAL(&gcsDataMux);

  if (WiFi.status() != WL_CONNECTED || strlen(srvUrlLocal) < 12) return;
  bool isHttps = (strncmp(srvUrlLocal, "https://", 8) == 0);
  if (ESP.getMaxAllocHeap() < (isHttps ? 42000 : 24000)) return;

  unsigned long nowMs = millis();
  bool dWifiBuoyOnline = s3OnlineNow && (lastWifiRxMsSnap > 0) && (nowMs >= lastWifiRxMsSnap) && ((nowMs - lastWifiRxMsSnap) < 3500UL);
  int gcsRssi = WiFi.RSSI();

  static char payload[1792];
  if (s3OnlineNow) {
    snprintf(
      payload, sizeof(payload),
      "{\"device_id\":\"USV-GCS-01\",\"node_role\":\"gcs_esp32\",\"gcs_online\":true,\"s3_online\":true,\"s3_age_ms\":%lu,\"wifi_buoy_online\":%s,\"gcs_rssi\":%d,"
      "\"link_tier\":\"%s\",\"seq\":%lu,\"rssi\":%d,\"snr\":%.1f,"
      "\"ph\":%.2f,\"tds\":%.0f,\"ntu\":%.1f,\"temp\":%.2f,\"do\":%.2f,\"wqi\":%d,"
      "\"bat\":%.2f,\"amp\":%.2f,\"solv\":%.2f,\"solw\":%.1f,\"bstv\":%.2f,"
      "\"lat\":%.6f,\"lng\":%.6f,\"hdg\":%.1f,\"roll\":%.1f,\"pitch\":%.1f,\"dep\":%.2f,"
      "\"dist_f\":%.1f,\"dist_l\":%.1f,\"dist_r\":%.1f,\"sonar_f_cm\":%.1f,\"lidar_cm\":%.1f,"
      "\"lidar_hz\":%.1f,\"lidar_rpm\":%d,\"lidar_pwm\":%u,\"hcsr04_cm\":%.1f,"
      "\"air_temp\":%.1f,\"air_hum\":%.1f,\"dew_point\":%.1f,\"dht_ok\":%s,\"hull_cond_warn\":%s,\"thermal_max_c\":%.1f,"
      "\"cam_ai\":{\"ok\":%s,\"class_id\":%u,\"label\":\"%s\",\"algae_pct\":%u,\"mud_pct\":%u,\"oil_pct\":%u,\"debris_pct\":%u,\"bright_pct\":%u,\"fps_x10\":%u,\"flash_duty\":%u,\"flags\":%u,\"anomaly\":%s,\"person_detected\":%s},"
      "\"gcs_diag\":{\"tft_page\":%d,\"gear\":%d,\"auto\":%s,\"obs_avoid\":%s,\"rth\":%s,\"anchor\":%s,\"cam_flash\":%s,\"adr\":%s,\"lora_prof\":%u,\"bin_mode\":%d,\"sim4g_trb\":%s,\"tft_ms\":%lu,\"tft_max_ms\":%lu,\"lora_poll_us\":%lu,\"gcs_heap\":%lu,\"gcs_min_heap\":%lu,\"max_alloc_heap\":%lu,\"gcs_temp\":%.1f,\"pkt_drop\":%lu,\"lora_rec\":%lu,\"lora_lbt\":%lu,\"dc_set\":%s,\"dc_cnt\":%lu,\"dc_http\":%d,\"gs_ok\":%s,\"gs_http\":%d,\"gs_cnt\":%lu},"
      "\"ads1115\":%d,\"hwm\":%u,\"alr\":%u,\"s3_bflags\":%u}",
      s3AgeMs, dWifiBuoyOnline ? "true" : "false", gcsRssi,
      getActiveLinkTierName((uint8_t)gcsActiveLinkTier), seq, rssi, gcsSafeF(snr),
      gcsSafeF(ph), gcsSafeF(tds), gcsSafeF(ntu), gcsSafeF(temp), gcsSafeF(doV), wqi,
      gcsSafeF(bat), gcsSafeF(amp), gcsSafeF(solv), gcsSafeF(solw), gcsSafeF(bstv),
      gcsSafeD(lat), gcsSafeD(lng), gcsSafeF(hdg), gcsSafeF(roll), gcsSafeF(pitch), gcsSafeF(dep),
      gcsSafeF(dF), gcsSafeF(dL), gcsSafeF(dR), gcsSafeF(sonarF), gcsSafeF(lidarCm),
      gcsSafeF(lidarHz), (isfinite(lidarHz) && lidarHz > 0.2f) ? (int)lroundf(lidarHz * 60.0f) : 0, (unsigned)lidarPwm, gcsSafeF(hcsr04Cm),
      gcsSafeF(airT), gcsSafeF(airH), gcsSafeF(dewP), dhtOk ? "true" : "false", hullCond ? "true" : "false", gcsSafeF(thermMax),
      camOk ? "true" : "false", (unsigned)camHdr.aiClass, getCamAiClassLabel(camHdr.aiClass),
      (unsigned)camHdr.algaePct, (unsigned)camHdr.mudPct, (unsigned)camHdr.oilPct, (unsigned)camHdr.debrisPct,
      (unsigned)camHdr.brightPct, (unsigned)camHdr.fpsX10, (unsigned)camHdr.flashDuty, (unsigned)camHdr.flags,
      (camHdr.flags & 0x04U) ? "true" : "false",
      (((camHdr.flags & 0x08U) != 0) || (camHdr.aiClass == CAM_AI_PERSON)) ? "true" : "false",
      currentPage, (int)speedGear, autoModeRequested ? "true" : "false", gcsObsAvoidRequested ? "true" : "false",
      uReturnHomeActive ? "true" : "false", uVirtualAnchorActive ? "true" : "false", camFlashSnap ? "true" : "false",
      gcsLoraAdrEnabled ? "true" : "false", (unsigned)gcsLoraProfile, (int)gcsBinTeleModeReq, gcsSim4gTurboRequested ? "true" : "false",
      (unsigned long)gcsTftDrawLastMs, (unsigned long)gcsTftDrawMaxMs, (unsigned long)gcsLoraPollMaxUs,
      (unsigned long)ESP.getFreeHeap(), (unsigned long)esp_get_minimum_free_heap_size(),
      (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), gcsSafeF(uGcsChipTemp),
      (unsigned long)gcsPktDropCount, (unsigned long)loraRecoveryCnt, (unsigned long)loraLbtDeferCnt,
      dcSetSnap ? "true" : "false", dcCntSnap, dcHttpSnap,
      gsOkSnap ? "true" : "false", gsHttpSnap, gsCntSnap,
      (bflags & USV_BFLAG_ADS1115_ACTIVE) ? 1 : 0, hwm, alr, (unsigned)bflags
    );
  } else {
    snprintf(
      payload, sizeof(payload),
      "{\"device_id\":\"USV-GCS-01\",\"node_role\":\"gcs_esp32\",\"heartbeat_only\":true,"
      "\"gcs_online\":true,\"s3_online\":false,\"s3_age_ms\":%lu,\"wifi_buoy_online\":false,\"gcs_rssi\":%d,"
      "\"gcs_diag\":{\"tft_page\":%d,\"gear\":%d,\"auto\":%s,\"obs_avoid\":%s,\"rth\":%s,\"anchor\":%s,\"cam_flash\":%s,\"adr\":%s,\"lora_prof\":%u,\"bin_mode\":%d,\"sim4g_trb\":%s,\"tft_ms\":%lu,\"tft_max_ms\":%lu,\"lora_poll_us\":%lu,\"gcs_heap\":%lu,\"gcs_min_heap\":%lu,\"max_alloc_heap\":%lu,\"gcs_temp\":%.1f,\"pkt_drop\":%lu,\"lora_rec\":%lu,\"lora_lbt\":%lu,\"dc_set\":%s,\"dc_cnt\":%lu,\"dc_http\":%d,\"gs_ok\":%s,\"gs_http\":%d,\"gs_cnt\":%lu}}",
      s3AgeMs, gcsRssi,
      currentPage, (int)speedGear, autoModeRequested ? "true" : "false", gcsObsAvoidRequested ? "true" : "false",
      uReturnHomeActive ? "true" : "false", uVirtualAnchorActive ? "true" : "false", camFlashSnap ? "true" : "false",
      gcsLoraAdrEnabled ? "true" : "false", (unsigned)gcsLoraProfile, (int)gcsBinTeleModeReq, gcsSim4gTurboRequested ? "true" : "false",
      (unsigned long)gcsTftDrawLastMs, (unsigned long)gcsTftDrawMaxMs, (unsigned long)gcsLoraPollMaxUs,
      (unsigned long)ESP.getFreeHeap(), (unsigned long)esp_get_minimum_free_heap_size(),
      (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), gcsSafeF(uGcsChipTemp),
      (unsigned long)gcsPktDropCount, (unsigned long)loraRecoveryCnt, (unsigned long)loraLbtDeferCnt,
      dcSetSnap ? "true" : "false", dcCntSnap, dcHttpSnap,
      gsOkSnap ? "true" : "false", gsHttpSnap, gsCntSnap
    );
  }

  bool ok = false;
  int code = -1;
  bool srvIsRtdb = isFirebaseRtdbUrl(srvUrlLocal);
  if (srvIsRtdb) {
    static char rtdbPayload[2048];
    static char gcsNodeUrl[220];
    static char s3NodeUrl[220];
    if (buildFirebaseRtdbNodeUrl(srvUrlLocal, "esp32_gcs", gcsNodeUrl, sizeof(gcsNodeUrl)) &&
        wrapFirebaseRtdbPayload(payload, srvKeyLocal, rtdbPayload, sizeof(rtdbPayload))) {
      if (ESP.getMaxAllocHeap() >= 36000) {
        WiFiClientSecure secClient;
        secClient.setCACert(GCS_CA_GOOGLE_PEM);
        secClient.setHandshakeTimeout(6);
        HTTPClient http;
        http.setReuse(false);
        http.setTimeout(3500);
        http.setConnectTimeout(2500);
        if (http.begin(secClient, gcsNodeUrl)) {
          http.addHeader("Content-Type", "application/json");
          code = http.PUT((uint8_t*)rtdbPayload, strlen(rtdbPayload));
          ok = (code >= 200 && code < 300);
          http.end();
        }
        secClient.stop();
      }
      if (s3OnlineNow && ESP.getMaxAllocHeap() >= 36000 &&
          buildFirebaseRtdbNodeUrl(srvUrlLocal, "esp32_s3", s3NodeUrl, sizeof(s3NodeUrl))) {
        esp_task_wdt_reset();
        WiFiClientSecure s3Sec;
        s3Sec.setCACert(GCS_CA_GOOGLE_PEM);
        s3Sec.setHandshakeTimeout(6);
        HTTPClient httpS3;
        httpS3.setReuse(false);
        httpS3.setTimeout(3500);
        httpS3.setConnectTimeout(2500);
        if (httpS3.begin(s3Sec, s3NodeUrl)) {
          httpS3.addHeader("Content-Type", "application/json");
          int s3Code = httpS3.PUT((uint8_t*)rtdbPayload, strlen(rtdbPayload));
          ok = ok && (s3Code >= 200 && s3Code < 300);
          httpS3.end();
        }
        s3Sec.stop();
      }
    }
  } else if (isHttps) {
    WiFiClientSecure secClient;
    secClient.setCACert(GCS_ROOT_CA_PEM);
    secClient.setHandshakeTimeout(6);
    HTTPClient http;
    http.setReuse(false);
    http.setTimeout(3500);
    http.setConnectTimeout(2500);
    if (http.begin(secClient, srvUrlLocal)) {
      http.addHeader("Content-Type", "application/json");
      if (strlen(srvKeyLocal) > 0) http.addHeader("X-USV-Key", srvKeyLocal);
      code = http.POST((uint8_t*)payload, strlen(payload));
      ok = (code >= 200 && code < 300);
      http.end();
    }
    secClient.stop();
  } else {
    WiFiClient plainClient;
    HTTPClient http;
    http.setReuse(false);
    http.setTimeout(3500);
    http.setConnectTimeout(2500);
    if (http.begin(plainClient, srvUrlLocal)) {
      http.addHeader("Content-Type", "application/json");
      if (strlen(srvKeyLocal) > 0) http.addHeader("X-USV-Key", srvKeyLocal);
      code = http.POST((uint8_t*)payload, strlen(payload));
      ok = (code >= 200 && code < 300);
      http.end();
    }
    plainClient.stop();
  }
  portENTER_CRITICAL(&gcsDataMux);
  srvLastHttpCode = code;
  lastSrvPushMs = millis();
  if (ok) srvPushOkCnt++;
  else srvPushFailCnt++;
  portEXIT_CRITICAL(&gcsDataMux);
}

void googleSheetsWifiTask(void* pvParameters) {
  (void)pvParameters;
  esp_task_wdt_add(NULL); // S-08: Đăng ký task Core 0 vào Task Watchdog
  unsigned long lastAutoDiscordMs = 0;
  unsigned int lastAlertMask = 0;
  bool pendingDiscordProfile = false;
  unsigned long gsheetRetryMs = 5000UL;
  for (;;) {
    esp_task_wdt_reset();
    if (gcsOtaInProgress || gcsWifiTransitionPause) {
      vTaskDelay(pdMS_TO_TICKS(80));
      continue;
    }

    unsigned int snapAlerts = 0;
    unsigned long snapLastRx = 0;
    bool doDcTest = false, doGsTele = false, doGsPrf = false;
    char gsUrlLocal[180];
    char dcUrlLocal[220];
    portENTER_CRITICAL(&gcsDataMux);
    snapAlerts = uAlertFlags;
    snapLastRx = lastRxFromBuoy;
    doDcTest   = reqPushDiscordTest;
    doGsTele   = reqPushGSheetsTele;
    doGsPrf    = reqPushGSheetsProfile;
    copyStringSafe(gsUrlLocal, sizeof(gsUrlLocal), gsheetScriptUrl);
    copyStringSafe(dcUrlLocal, sizeof(dcUrlLocal), discordWebhookUrl);
    portEXIT_CRITICAL(&gcsDataMux);

    bool wifiUp = (WiFi.status() == WL_CONNECTED);
    bool hasDcUrl = isValidDiscordWebhookUrl(dcUrlLocal);
    bool hasGsUrl = isValidGoogleScriptUrl(gsUrlLocal);
    unsigned long nowMs = millis();

    auto beginTls = [&]() -> bool {
      gcsWifiBusyWithTls = true;
      if (gcsWifiTransitionPause || gcsOtaInProgress) {
        gcsWifiBusyWithTls = false;
        return false;
      }
      return true;
    };
    auto endTls = [&]() {
      gcsWifiBusyWithTls = false;
    };

    // Tối đa 1 yêu cầu HTTPS/TLS mỗi vòng lặp để bảo vệ RAM Heap và WDT
    if (wifiUp && doDcTest) {
      if (beginTls()) {
        portENTER_CRITICAL(&gcsDataMux);
        reqPushDiscordTest = false;
        portEXIT_CRITICAL(&gcsDataMux);
        sendDiscordWebhookFromGCS(false, false, "THỬ NGHIỆM KẾT NỐI DISCORD TỪ TRẠM BỜ GCS THÀNH CÔNG!");
        endTls();
      }
    } else if (wifiUp && hasDcUrl && pendingDiscordProfile) {
      if (beginTls()) {
        pendingDiscordProfile = false;
        sendDiscordWebhookFromGCS(true, false, nullptr);
        endTls();
      }
    } else if (wifiUp && hasDcUrl && snapAlerts != 0 && snapAlerts != lastAlertMask) {
      if (beginTls()) {
        lastAlertMask = snapAlerts;
        sendDiscordWebhookFromGCS(false, true, nullptr);
        endTls();
      }
    } else if (wifiUp && (doGsTele || doGsPrf) && hasGsUrl &&
               (nowMs - lastGsheetAttemptMs >= gsheetRetryMs)) {
      lastGsheetAttemptMs = nowMs;

      bool isPrf = doGsPrf && !doGsTele;
      portENTER_CRITICAL(&gcsDataMux);
      if (isPrf) reqPushGSheetsProfile = false;
      else       reqPushGSheetsTele    = false;
      portEXIT_CRITICAL(&gcsDataMux);

      if (ESP.getMaxAllocHeap() < 42000) {
        gsheetRetryMs = max(gsheetRetryMs, 15000UL);
        portENTER_CRITICAL(&gcsDataMux);
        gsheetLastStatus = -5;
        gsheetFailCnt++;
        if (isPrf) reqPushGSheetsProfile = true;
        else       reqPushGSheetsTele    = true;
        portEXIT_CRITICAL(&gcsDataMux);
      } else if (beginTls()) {
        char url[850];
        buildGoogleSheetsFullUrl(url, sizeof(url), isPrf, "ESP32_WIFI");

        bool ok = false;
        int httpCode = -1;
        bool gsBodyBusy = false;
        {
          esp_task_wdt_reset();
          String curUrl = url;
          for (int hop = 0; hop < 2; hop++) {
            esp_task_wdt_reset();
            WiFiClientSecure client;
            client.setCACert(GCS_CA_GOOGLE_PEM);
            client.setHandshakeTimeout(5);
            HTTPClient https;
            https.setReuse(false);
            https.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
            https.setTimeout(5000);
            https.setConnectTimeout(3500);
            const char* hdrKeys[] = {"Location"};
            https.collectHeaders(hdrKeys, 1);

            if (!https.begin(client, curUrl)) {
              client.stop();
              httpCode = -1;
              break;
            }
            httpCode = https.GET();
            esp_task_wdt_reset();
            if (httpCode == 301 || httpCode == 302 || httpCode == 303 || httpCode == 307 || httpCode == 308) {
              String loc = https.header("Location");
              https.end();
              client.stop();
              if (loc.length() > 8 && hop == 0) {
                curUrl = loc;
                continue;
              }
              ok = (httpCode == 302);
              break;
            }
            if (httpCode == 200) {
              char bodyBuf[129];
              size_t bLen = 0;
              WiFiClient* stream = https.getStreamPtr();
              unsigned long rStart = millis();
              while (stream && (millis() - rStart < 1500UL) && bLen < sizeof(bodyBuf) - 1) {
                esp_task_wdt_reset();
                while (stream->available() > 0 && bLen < sizeof(bodyBuf) - 1) {
                  bodyBuf[bLen++] = (char)stream->read();
                }
                if (!stream->connected() && !stream->available()) break;
                vTaskDelay(pdMS_TO_TICKS(5));
              }
              bodyBuf[bLen] = '\0';
              const char* p = bodyBuf;
              while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
              gsBodyBusy = (strncmp(p, "BUSY", 4) == 0);
              ok = (p[0] == 'O' && p[1] == 'K');
              if (!ok && !gsBodyBusy) {
                Serial.printf("[GCS-GSHEET] Body la: %.48s\n", p[0] ? p : "(rong)");
              }
            }
            https.end();
            client.stop();
            break;
          }
          esp_task_wdt_reset();
        }
        endTls();

        portENTER_CRITICAL(&gcsDataMux);
        gsheetLastStatus = ok ? httpCode : (gsBodyBusy ? -6 : httpCode);
        if (ok) {
          gsheetPushCount++;
          lastGsheetPushMs = millis();
        } else {
          gsheetFailCnt++;
          if (isPrf) reqPushGSheetsProfile = true;
          else       reqPushGSheetsTele    = true;
        }
        portEXIT_CRITICAL(&gcsDataMux);

        if (ok) {
          Serial.printf("[GCS-GSHEET] WiFi push OK (HTTP %d, %s, Tong: %lu)\n",
                        httpCode, isPrf ? "PROFILE" : "TELE",
                        (unsigned long)gsheetPushCount);
          gsheetRetryMs = 5000UL;
          if (isPrf && hasDcUrl) {
            pendingDiscordProfile = true;
          }
        } else if (gsBodyBusy) {
          gsheetRetryMs = min(60000UL, gsheetRetryMs * 2UL);
          Serial.printf("[GCS-GSHEET] Sheet dang BUSY (HTTP %d, %s) -> thu lai sau %lu ms\n",
                        httpCode, isPrf ? "PROFILE" : "TELE", gsheetRetryMs);
        } else {
          gsheetRetryMs = min(120000UL, gsheetRetryMs * 2UL);
          Serial.printf("[GCS-GSHEET] WiFi push FAIL (HTTP %d, %s, Loi: %lu) -> backoff %lu ms\n",
                        httpCode, isPrf ? "PROFILE" : "TELE",
                        (unsigned long)gsheetFailCnt, gsheetRetryMs);
        }
      } else {
        portENTER_CRITICAL(&gcsDataMux);
        if (isPrf) reqPushGSheetsProfile = true;
        else       reqPushGSheetsTele    = true;
        portEXIT_CRITICAL(&gcsDataMux);
      }
    } else if (wifiUp && hasDcUrl && (nowMs - lastAutoDiscordMs >= 60000UL) &&
               snapLastRx > 0 && (nowMs - snapLastRx) < 10000UL) {
      if (beginTls()) {
        lastAutoDiscordMs = nowMs;
        sendDiscordWebhookFromGCS(false, false, nullptr);
        endTls();
      }
    }

    // Chức năng tự đẩy dữ liệu & Radar qua Wi-Fi STA lên Máy chủ /api/ingest mỗi 2.5s
    char srvUrlSnap[180];
    char camUrlSnap[128];
    char admTokSnap[48];
    unsigned long snapLastSrvMs = 0;
    uint16_t snapS3BFlags = 0;
    int snapPage = 0;
    portENTER_CRITICAL(&gcsDataMux);
    copyStringSafe(srvUrlSnap, sizeof(srvUrlSnap), cloudServerUrl);
    copyStringSafe(camUrlSnap, sizeof(camUrlSnap), gcsCamUrl);
    copyStringSafe(admTokSnap, sizeof(admTokSnap), gcsAdminToken);
    snapLastSrvMs = lastSrvPushMs;
    snapS3BFlags  = uS3BoardFlags;
    snapPage      = currentPage;
    portEXIT_CRITICAL(&gcsDataMux);

    bool s3OnlineNow = (snapLastRx > 0) && (nowMs >= snapLastRx) && ((nowMs - snapLastRx) < 15000UL);
    unsigned long s3AgeMs = (snapLastRx > 0 && nowMs >= snapLastRx) ? (nowMs - snapLastRx) : 0UL;
    unsigned long pushIntervalMs = s3OnlineNow ? 3500UL : 5000UL;
    if (wifiUp && strlen(srvUrlSnap) >= 12 &&
        (snapLastSrvMs == 0 || (nowMs - snapLastSrvMs >= pushIntervalMs))) {
      esp_task_wdt_reset();
      if (beginTls()) {
        pushTelemetryToCloudServer(s3OnlineNow, s3AgeMs);
        endTls();
      }
      esp_task_wdt_reset();
    }

    // Kéo khung hình BGR565 + Edge AI từ ESP32-CAM (/tft565) và đẩy lệnh Flash / Auto-Flash / Underwater
    static unsigned long lastCamFetchMs = 0;
    static unsigned long camBackoffMs   = 0;
    static int prevCamPage              = -1;
    if (snapPage == 7 && prevCamPage != 7) {
      camBackoffMs   = 0;
      lastCamFetchMs = 0;
    }
    prevCamPage = snapPage;

    bool canReachCam = (WiFi.softAPgetStationNum() > 0) || wifiUp;
    if (canReachCam && !gcsWifiTransitionPause) {
      char camBase[128] = "http://192.168.4.20";
      if (strncmp(camUrlSnap, "http://", 7) == 0) {
        copyStringSafe(camBase, sizeof(camBase), camUrlSnap);
        char* pSlash = strchr(camBase + 7, '/');
        if (pSlash) *pSlash = '\0';
        char* pPort = strchr(camBase + 7, ':');
        if (pPort && atoi(pPort + 1) == 81) *pPort = '\0';
      }

      int cVar = 0, cVal = 0;
      portENTER_CRITICAL(&gcsDataMux);
      if (reqCamCtrlVar != 0) {
        cVar = reqCamCtrlVar;
        cVal = reqCamCtrlVal;
        reqCamCtrlVar = 0;
      }
      portEXIT_CRITICAL(&gcsDataMux);
      if (cVar != 0) {
        const char* varName = (cVar == 1) ? "led" : ((cVar == 2) ? "auto_flash" : "underwater");
        char ctrlUrl[192];
        snprintf(ctrlUrl, sizeof(ctrlUrl), "%s/control?var=%s&val=%d", camBase, varName, cVal);
        WiFiClient cClient;
        HTTPClient cHttp;
        cHttp.setTimeout(900);
        cHttp.setConnectTimeout(600);
        if (cHttp.begin(cClient, ctrlUrl)) {
          if (admTokSnap[0] != '\0') cHttp.addHeader("X-GCS-Token", admTokSnap);
          cHttp.POST((uint8_t*)nullptr, 0);
          cHttp.end();
        }
      }

      bool camCutoff = ((snapS3BFlags & USV_BFLAG_CAM_CUTOFF) != 0);
      unsigned long basePeriodMs = (snapPage == 7) ? 450UL : 5000UL;
      unsigned long camPeriodMs  = (camBackoffMs > 0) ? max(basePeriodMs, camBackoffMs) : basePeriodMs;
      if (snapPage == 7 && !camCutoff && gcsCamRgb565 == nullptr && ESP.getMaxAllocHeap() >= 48000) {
        gcsCamRgb565 = (uint16_t*)malloc((size_t)CAM_TFT_W * (size_t)CAM_TFT_H * sizeof(uint16_t));
        if (gcsCamRgb565) memset(gcsCamRgb565, 0, (size_t)CAM_TFT_W * (size_t)CAM_TFT_H * sizeof(uint16_t));
      }
      if (!camCutoff && gcsCamRgb565 != nullptr && ESP.getMaxAllocHeap() >= 24576 && (nowMs - lastCamFetchMs >= camPeriodMs)) {
        lastCamFetchMs = nowMs;
        char tftUrl[160];
        snprintf(tftUrl, sizeof(tftUrl), "%s/tft565", camBase);
        WiFiClient fClient;
        HTTPClient fHttp;
        fHttp.setTimeout(900);
        fHttp.setConnectTimeout(550);
        bool fetchOk = false;
        if (fHttp.begin(fClient, tftUrl)) {
          int hCode = fHttp.GET();
          if (hCode == 200) {
            WiFiClient* st = fHttp.getStreamPtr();
            CamTftFrameHdr hdrTmp;
            uint8_t* hPtr = (uint8_t*)&hdrTmp;
            size_t got = 0;
            unsigned long t0 = millis();
            while (st && got < sizeof(CamTftFrameHdr) && (millis() - t0 < 800UL)) {
              esp_task_wdt_reset();
              int av = st->available();
              if (av > 0) {
                int r = st->readBytes((char*)(hPtr + got), min<size_t>((size_t)av, sizeof(CamTftFrameHdr) - got));
                if (r > 0) got += (size_t)r;
              } else {
                vTaskDelay(pdMS_TO_TICKS(2));
              }
            }
            bool hdrOk = (got == sizeof(CamTftFrameHdr)) &&
                         hdrTmp.magic[0] == 'C' && hdrTmp.magic[1] == 'A' &&
                         hdrTmp.magic[2] == 'M' && hdrTmp.magic[3] == '5' &&
                         hdrTmp.w == CAM_TFT_W && hdrTmp.h == CAM_TFT_H &&
                         calcKeyedCRC8((const char*)&hdrTmp, sizeof(CamTftFrameHdr) - 1) == hdrTmp.crc8;
            if (hdrOk) {
              const size_t pixBytes = (size_t)CAM_TFT_W * (size_t)CAM_TFT_H * sizeof(uint16_t);
              static uint8_t* camStageBuf = nullptr;
              if (!camStageBuf) camStageBuf = (uint8_t*)malloc(pixBytes);
              uint8_t* dst = camStageBuf ? camStageBuf : (uint8_t*)gcsCamRgb565;
              size_t pGot = 0;
              if (!camStageBuf) {
                portENTER_CRITICAL(&gcsDataMux);
                gcsCamFrameValid = false;
                portEXIT_CRITICAL(&gcsDataMux);
              }
              while (st && pGot < pixBytes && (millis() - t0 < 1200UL)) {
                esp_task_wdt_reset();
                int av = st->available();
                if (av > 0) {
                  int r = st->readBytes((char*)(dst + pGot), min<size_t>((size_t)av, pixBytes - pGot));
                  if (r > 0) pGot += (size_t)r;
                } else {
                  if (!st->connected()) break;
                  vTaskDelay(pdMS_TO_TICKS(2));
                }
              }
              if (pGot == pixBytes) {
                portENTER_CRITICAL(&gcsDataMux);
                if (camStageBuf && gcsCamRgb565) {
                  uint16_t* oldFront = gcsCamRgb565;
                  gcsCamRgb565 = (uint16_t*)camStageBuf;
                  camStageBuf  = (uint8_t*)oldFront;
                }
                gcsCamHdr        = hdrTmp;
                gcsCamFrameValid = true;
                gcsCamLastRxMs   = millis();
                gcsCamFlashOn    = (hdrTmp.flashDuty > 0);
                gcsCamAutoFlash  = ((hdrTmp.flags & 0x02U) != 0);
                gcsCamUnderwater = ((hdrTmp.flags & 0x01U) != 0);
                portEXIT_CRITICAL(&gcsDataMux);
                fetchOk = true;
              }
            }
          }
          fHttp.end();
        }
        if (fetchOk) {
          camBackoffMs = 0;
        } else {
          if (camBackoffMs == 0) camBackoffMs = 1000UL;
          else if (camBackoffMs < 15000UL) camBackoffMs = min(15000UL, camBackoffMs * 2UL);
        }
      }
    }

    if (snapAlerts == 0) lastAlertMask = 0;
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

// Khởi động lượt đẩy kế tiếp qua SIM 4G nếu đang rảnh và Wi-Fi không khả dụng
void startNextSimPushIfIdle() {
#if !USE_GCS_LOCAL_SIM4G
  return;
#else
  if (gcsSimState != GSIM_IDLE) return;
  if (!gcsSimModemAlive || !gcsSimNetReady) return; // Chỉ đẩy 4G khi phát hiện có module SIM thật & mở data
  if (gcsSimRetryAfterMs != 0) {
    if ((long)(millis() - gcsSimRetryAfterMs) < 0) return; // Backoff sau lần thất bại
    gcsSimRetryAfterMs = 0;
  }
  if (WiFi.status() == WL_CONNECTED) return; // Ưu tiên Wi-Fi (task Core 0 xử lý)
  bool doTele = false, doPrf = false;
  portENTER_CRITICAL(&gcsDataMux);
  doTele = reqPushGSheetsTele;
  doPrf  = reqPushGSheetsProfile;
  if (doTele || doPrf) {
    gcsSimIsProfile = doPrf && !doTele;
    if (gcsSimIsProfile) reqPushGSheetsProfile = false;
    else                 reqPushGSheetsTele    = false;
  }
  portEXIT_CRITICAL(&gcsDataMux);
  if (!doTele && !doPrf) return;
  if (!isGoogleUrlConfigured()) return;

  gcsSimState = GSIM_TERM_PREV;
  gcsSimTick  = millis();
  Serial.printf("[GCS-SIM] Bat dau day %s qua 4G...\n",
                gcsSimIsProfile ? "PROFILE 3 TANG" : "TELEMETRY");
#endif
}

void updateGcsSim4GUploader() {
#if !USE_GCS_LOCAL_SIM4G
  return;
#else
  unsigned long now = millis();

  // Thăm dò module SIM 4G trước khi chạy chuỗi AT+CGDCONT / AT+NETOPEN (tránh báo ảo khi không gắn SIM 4G trên GCS)
  if (!gcsSimModemAlive) {
    static uint8_t gcsSimProbeCnt = 0;
    if (gcsSimProbeCnt < 3 && (now - gcsSimInitTick >= 1500UL)) {
      gcsSimInitTick = now;
      gcsSimProbeCnt++;
      Serial2.println("AT");
    }
  } else if (!gcsSimNetReady && gcsSimInitStep < 8) {
    if (now - gcsSimInitTick >= 400UL) {
      gcsSimInitTick = now;
      switch (gcsSimInitStep) {
        case 0: Serial2.println("ATE0"); break;
        case 1: Serial2.println("AT+CPIN?"); break;
        case 2: Serial2.println("AT+CSQ"); break;
        case 3: Serial2.println("AT+CGATT?"); break;
        case 4: Serial2.printf("AT+CGDCONT=1,\"IP\",\"%s\"\r\n", SIM_APN); break;
        case 5: Serial2.println("AT+NETOPEN"); break;
        case 6: Serial2.println("AT+HTTPINIT"); break;
        case 7:
          gcsSimNetReady = true;
          Serial.printf("[GCS-SIM] Da cau hinh APN '%s' va mo data 4G.\n", SIM_APN);
          break;
      }
      gcsSimInitStep++;
    }
  }

  while (Serial2.available() > 0) {
    char c = (char)Serial2.read();
    if (c == '\n' || c == '\r') {
      if (gcsSimRxIdx > 0) {
        gcsSimRxBuf[gcsSimRxIdx] = '\0';
        if (strstr(gcsSimRxBuf, "OK") != nullptr) gcsSimModemAlive = true;
        // S-04: Chi chap nhan +HTTPACTION khi dang thuc su cho phan hoi, va doc body AT+HTTPREAD xac nhan "OK_"
        if (gcsSimState == GSIM_WAIT && strncmp(gcsSimRxBuf, "+HTTPACTION:", 12) == 0) {
          int m = 0, st = 0, dlen = 0;
          if (sscanf(gcsSimRxBuf + 12, "%d,%d,%d", &m, &st, &dlen) >= 2) {
            gsheetLastStatus = st;
            gcsSimLastDataLen = dlen;
            if (st == 200) {
              if (dlen > 0) {
                gcsSimState = GSIM_READ;
                gcsSimTick  = now;
              } else {
                gsheetPushCount++;
                lastGsheetPushMs   = now;
                gcsSimRetryAfterMs = 0;
                gcsSimState = GSIM_TERM;
                gcsSimTick  = now;
              }
            } else {
              gsheetFailCnt++;
              // Khong mat goi: dua yeu cau tro lai hang doi va backoff 10s
              if (gcsSimIsProfile) reqPushGSheetsProfile = true;
              else                 reqPushGSheetsTele    = true;
              gcsSimRetryAfterMs = now + 10000UL;
              Serial.printf("[GCS-SIM] HTTP %d -> se thu lai sau 10s.\n", st);
              gcsSimState = GSIM_TERM;
              gcsSimTick  = now;
            }
          }
        } else if (gcsSimState == GSIM_WAIT_READ) {
          if (strstr(gcsSimRxBuf, "OK_") != nullptr) {
            gsheetPushCount++;
            lastGsheetPushMs   = now;
            gcsSimRetryAfterMs = 0;
            gcsSimState = GSIM_TERM;
            gcsSimTick  = now;
          }
        }
        gcsSimRxIdx = 0;
      }
    } else if (gcsSimRxIdx < sizeof(gcsSimRxBuf) - 1) {
      gcsSimRxBuf[gcsSimRxIdx++] = c;
    }
  }

  switch (gcsSimState) {
    case GSIM_IDLE:
      break;
    case GSIM_TERM_PREV:
      if (now - gcsSimTick >= 100) {
        Serial2.println("AT+HTTPTERM");
        gcsSimState = GSIM_INIT;
        gcsSimTick  = now;
      }
      break;
    case GSIM_INIT:
      if (now - gcsSimTick >= 250) {
        Serial2.println("AT+HTTPINIT");
        gcsSimState = GSIM_SSL_CFG;
        gcsSimTick  = now;
      }
      break;
    case GSIM_SSL_CFG:
      // S-04: Cau hinh TLS 1.2 & bo qua CA cho SIM A7680C
      if (now - gcsSimTick >= 150) {
        Serial2.println("AT+CSSLCFG=\"sslversion\",0,3");
        Serial2.println("AT+CSSLCFG=\"authmode\",0,0");
        gcsSimState = GSIM_HTTPSSL;
        gcsSimTick  = now;
      }
      break;
    case GSIM_HTTPSSL:
      if (now - gcsSimTick >= 150) {
        Serial2.println("AT+HTTPSSL=1");
        gcsSimState = GSIM_PARA_REDIR;
        gcsSimTick  = now;
      }
      break;
    case GSIM_PARA_REDIR:
      if (now - gcsSimTick >= 150) {
        Serial2.println("AT+HTTPPARA=\"REDIR\",1");
        gcsSimState = GSIM_PARA_URL;
        gcsSimTick  = now;
      }
      break;
    case GSIM_PARA_URL:
      if (now - gcsSimTick >= 300) {
        char url[700];
        buildGoogleSheetsFullUrl(url, sizeof(url), gcsSimIsProfile, "ESP32_SIM4G");
        Serial2.printf("AT+HTTPPARA=\"URL\",\"%s\"\r\n", url);
        gcsSimState = GSIM_ACTION;
        gcsSimTick  = now;
      }
      break;
    case GSIM_ACTION:
      if (now - gcsSimTick >= 350) {
        Serial2.println("AT+HTTPACTION=0");
        gcsSimState = GSIM_WAIT;
        gcsSimTick  = now;
      }
      break;
    case GSIM_WAIT:
      if (now - gcsSimTick >= 9000) {
        // Het thoi gian cho phan hoi HTTPACTION -> coi nhu that bai
        gcsSimState      = GSIM_TERM;
        gcsSimTick       = now;
        gsheetFailCnt++;
        gsheetLastStatus = -2;
        if (gcsSimIsProfile) reqPushGSheetsProfile = true;
        else                 reqPushGSheetsTele    = true;
        gcsSimRetryAfterMs = now + 10000UL;
        Serial.println("[GCS-SIM] Timeout cho +HTTPACTION -> that bai, se thu lai sau 10s.");
      }
      break;
    case GSIM_READ:
      if (now - gcsSimTick >= 150) {
        Serial2.printf("AT+HTTPREAD=0,%d\r\n", constrain(gcsSimLastDataLen, 1, 128));
        gcsSimState = GSIM_WAIT_READ;
        gcsSimTick  = now;
      }
      break;
    case GSIM_WAIT_READ:
      if (now - gcsSimTick >= 2000) {
        gsheetPushCount++;
        lastGsheetPushMs   = now;
        gcsSimRetryAfterMs = 0;
        gcsSimState = GSIM_TERM;
        gcsSimTick  = now;
      }
      break;
    case GSIM_TERM:
      if (now - gcsSimTick >= 200) {
        Serial2.println("AT+HTTPTERM");
        gcsSimState = GSIM_IDLE;
        gcsSimTick  = now;
        startNextSimPushIfIdle();
      }
      break;
  }
#endif
}

void triggerGoogleSheetsPush(bool isProfile) {
  if (!isGoogleUrlConfigured()) return;
  // Không đẩy bảng 3 tầng khi chưa có mẫu đo thật (tránh ghi toàn số 0)
  bool hasLayer = false;
  portENTER_CRITICAL(&gcsDataMux);
  hasLayer = gcsLayerSurf.valid || gcsLayerMid.valid || gcsLayerBot.valid;
  portEXIT_CRITICAL(&gcsDataMux);
  if (isProfile && !hasLayer) {
    Serial.println("[GCS-GSHEET] Chua co du lieu 3 tang that -> khong day PROFILE.");
    return;
  }
  portENTER_CRITICAL(&gcsDataMux);
  if (isProfile) reqPushGSheetsProfile = true;
  else           reqPushGSheetsTele    = true;
  portEXIT_CRITICAL(&gcsDataMux);
  startNextSimPushIfIdle();
}

// =========================================================================
// 8B. LƯU / NẠP CẤU HÌNH TRẠM BỜ (Google URL + Wi-Fi STA) VÀO NVS
// =========================================================================
static void nvsPutStrIfChanged(const char* key, const char* val) {
  if (!key || !val) return;
  if (!gcsPrefs.isKey(key) || gcsPrefs.getString(key, "") != val) {
    gcsPrefs.putString(key, val);
  }
}

static void nvsPutUCharIfChanged(const char* key, uint8_t val) {
  if (!key) return;
  if (!gcsPrefs.isKey(key) || gcsPrefs.getUChar(key, 255) != val) {
    gcsPrefs.putUChar(key, val);
  }
}

void loadGcsConfig() {
  gcsPrefs.begin(NVS_NAMESPACE_GCS, false);
  gcsBootCount = gcsPrefs.getUInt("boot_cnt", 0) + 1;
  gcsPrefs.putUInt("boot_cnt", gcsBootCount);
  gcsTxEpoch = gcsPrefs.getUInt("tx_epoch", 0) + 1;
  gcsPrefs.putUInt("tx_epoch", gcsTxEpoch);
  gcsTxSeq = 0;

  if (gcsPrefs.isKey("gs_url")) {
    String u = gcsPrefs.getString("gs_url", DEFAULT_GOOGLE_SCRIPT_URL);
    copyStringSafe(gsheetScriptUrl, sizeof(gsheetScriptUrl), u.c_str());
  }
  if (gcsPrefs.isKey("dc_url")) {
    String d = gcsPrefs.getString("dc_url", DEFAULT_DISCORD_WEBHOOK_URL);
    if (isValidDiscordWebhookUrl(d.c_str())) {
      copyStringSafe(discordWebhookUrl, sizeof(discordWebhookUrl), d.c_str());
    } else {
      discordWebhookUrl[0] = '\0';
    }
  }
  if (gcsPrefs.isKey("srv_url")) {
    String su = gcsPrefs.getString("srv_url", "");
    copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), su.c_str());
  }
  if (gcsPrefs.isKey("srv_key")) {
    String sk = gcsPrefs.getString("srv_key", DEFAULT_GCS_ADMIN_TOKEN);
    if (sk.length() > 0) copyStringSafe(cloudApiKey, sizeof(cloudApiKey), sk.c_str());
  }
  if (gcsPrefs.isKey("cam_url")) {
    String cu = gcsPrefs.getString("cam_url", "");
    if (cu.length() > 0 && isValidCamStreamUrl(cu.c_str())) {
      copyStringSafe(gcsCamUrl, sizeof(gcsCamUrl), cu.c_str());
    }
  }
  if (gcsPrefs.isKey("sta_ssid")) {
    String s = gcsPrefs.getString("sta_ssid", DEFAULT_STA_WIFI_SSID);
    copyStringSafe(staWifiSsid, sizeof(staWifiSsid), s.c_str());
    if (strcmp(staWifiSsid, "Mang bao tri") == 0) {
      copyStringSafe(staWifiSsid, sizeof(staWifiSsid), DEFAULT_STA_WIFI_SSID);
      gcsPrefs.putString("sta_ssid", staWifiSsid);
    }
  }
  if (gcsPrefs.isKey("sta_pass")) {
    String p = gcsPrefs.getString("sta_pass", DEFAULT_STA_WIFI_PASS);
    copyStringSafe(staWifiPass, sizeof(staWifiPass), p.c_str());
  }
  if (gcsPrefs.isKey("ap_pass")) {
    String ap = gcsPrefs.getString("ap_pass", DEFAULT_AP_WIFI_PASS);
    if (ap.length() >= 8) copyStringSafe(apWifiPass, sizeof(apWifiPass), ap.c_str());
  }
  if (gcsPrefs.isKey("adm_tok")) {
    String tk = gcsPrefs.getString("adm_tok", DEFAULT_GCS_ADMIN_TOKEN);
    if (tk.length() >= 4) copyStringSafe(gcsAdminToken, sizeof(gcsAdminToken), tk.c_str());
  }
  if (gcsPrefs.isKey("lora_prof2")) {
    gcsLoraProfile = (uint8_t)constrain((int)gcsPrefs.getUChar("lora_prof2", LORA_DEFAULT_PROFILE), 0, 4);
  }
  gcsExpectedTxIntervalMs = getLoraProfileDef(gcsLoraProfile).txIntervalMs;
  if (gcsPrefs.isKey("lora_pwr")) {
    gcsLoraTxPwr = (uint8_t)constrain((int)gcsPrefs.getUChar("lora_pwr", LORA_TX_POWER_DBM), 10, 20);
  }
  if (gcsPrefs.isKey("wifi_pwr")) {
    gcsWifiTxDbm = (uint8_t)constrain((int)gcsPrefs.getUChar("wifi_pwr", 11), 8, 19);
  }
  // Chỉ nạp mặc định lần đầu tiên nếu người dùng chưa từng cấu hình sta_ssid trong NVS
  if (!gcsPrefs.isKey("sta_ssid")) {
    copyStringSafe(staWifiSsid, sizeof(staWifiSsid), DEFAULT_STA_WIFI_SSID);
    copyStringSafe(staWifiPass, sizeof(staWifiPass), DEFAULT_STA_WIFI_PASS);
    gcsPrefs.putString("sta_ssid", staWifiSsid);
    gcsPrefs.putString("sta_pass", staWifiPass);
    gcsPrefs.putString("ap_pass", apWifiPass);
    gcsPrefs.putString("adm_tok", gcsAdminToken);
  }
  LoraProfileDef lpBoot = getLoraProfileDef(gcsLoraProfile);
  Serial.printf("[GCS-CFG] Boot #%lu | LoRa: SF%u/%lukHz %udBm | Google URL: %s | Discord: %s | STA Wi-Fi: %s\n",
                (unsigned long)gcsBootCount,
                (unsigned int)lpBoot.sf, (unsigned long)(lpBoot.bwHz / 1000UL),
                (unsigned int)gcsLoraTxPwr,
                isGoogleUrlConfigured() ? "DA CAU HINH" : "CHUA CAU HINH",
                (strlen(discordWebhookUrl) > 30) ? "DA CAU HINH" : "CHUA CAU HINH",
                strlen(staWifiSsid) ? staWifiSsid : "(chi phat AP)");
}

void saveGcsConfig() {
  char gsTmp[180], dcTmp[220];
  portENTER_CRITICAL(&gcsDataMux);
  copyStringSafe(gsTmp, sizeof(gsTmp), gsheetScriptUrl);
  copyStringSafe(dcTmp, sizeof(dcTmp), discordWebhookUrl);
  portEXIT_CRITICAL(&gcsDataMux);
  nvsPutStrIfChanged("gs_url", gsTmp);
  nvsPutStrIfChanged("dc_url", dcTmp);
  nvsPutStrIfChanged("srv_url", cloudServerUrl);
  nvsPutStrIfChanged("srv_key", cloudApiKey);
  nvsPutStrIfChanged("cam_url", gcsCamUrl);
  nvsPutStrIfChanged("sta_ssid", staWifiSsid);
  nvsPutStrIfChanged("sta_pass", staWifiPass);
  nvsPutStrIfChanged("ap_pass", apWifiPass);
  nvsPutStrIfChanged("adm_tok", gcsAdminToken);
  nvsPutUCharIfChanged("lora_prof2", gcsLoraProfile);
  nvsPutUCharIfChanged("lora_pwr", gcsLoraTxPwr);
  nvsPutUCharIfChanged("wifi_pwr", gcsWifiTxDbm);
  nvsPutUCharIfChanged("lora_adr", gcsLoraAdrEnabled ? 1 : 0);
  Serial.println("[GCS-CFG] Da luu cau hinh vao NVS.");
}

void queueSpecialCmd(const char* cmd) {
  if (!cmd || cmd[0] == '\0') return;
  if (pendingSpecialCmd[0] == '\0') {
    copyStringSafe(pendingSpecialCmd, sizeof(pendingSpecialCmd), cmd);
    Serial.printf("[GCS-CMD] Xep hang lenh dac biet: %s\n", pendingSpecialCmd);
    return;
  }
  uint8_t nextTail = (uint8_t)((specialCmdTail + 1) % SPECIAL_CMD_Q_LEN);
  if (nextTail == specialCmdHead) {
    // Hàng đợi đầy: ghi đè phần tử đầu cũ nhất để ưu tiên lệnh thao tác mới của người lái
    specialCmdHead = (uint8_t)((specialCmdHead + 1) % SPECIAL_CMD_Q_LEN);
  }
  copyStringSafe(specialCmdQ[specialCmdTail], sizeof(specialCmdQ[specialCmdTail]), cmd);
  specialCmdTail = nextTail;
  Serial.printf("[GCS-CMD] Xep hang noi tiep (%u): %s\n",
                (unsigned int)((specialCmdTail + SPECIAL_CMD_Q_LEN - specialCmdHead) % SPECIAL_CMD_Q_LEN),
                cmd);
}

void queueEmergencyStopNow() {
  specialCmdHead = 0;
  specialCmdTail = 0;
  copyStringSafe(pendingSpecialCmd, sizeof(pendingSpecialCmd), "CMD:0,90,8");
  autoModeRequested    = false;
  uReturnHomeActive    = false;
  uVirtualAnchorActive = false;
  webMotorOverride     = 0;
  webRudderOverride    = 90;
  webWinchOverride     = WINCH_CMD_EMERGENCY_STOP;
  unsigned long exp    = millis() + 1500UL;
  webOverrideExpireMs  = (exp == 0) ? 1UL : exp;
  filteredMotorPWM     = 0.0f;
  lastTxTick           = 0;
  showGcsToast("E-STOP KHAN CAP!", C_CORAL, 2500);
  lastUiTick = 0;
  gcsPushLog("E-STOP KHAN CAP!");
  Serial.println(F("[GCS-ESTOP] E-STOP KHAN CAP -> CMD:0,90,8 (FLUSH QUEUE)"));
}

void triggerGcsFeatureButton(uint8_t btnIdx, bool isLongPress) {
  if (btnIdx > 3) return;
  unsigned long now = millis();
  switch (btnIdx) {
    case 0: // BTN1 (GPIO 32): Ngan = Doi Trang (1..7) | Giu = OK Menu (Trang 7) hoac Ve Trang 1
      if (!isLongPress) {
        portENTER_CRITICAL(&gcsDataMux);
        currentPage = (currentPage + 1) % TOTAL_TFT_PAGES;
        int newPage = currentPage;
        portEXIT_CRITICAL(&gcsDataMux);
        if (gcsToastColor == C_CORAL) gcsToastExpireMs = 0;
        drawCurrentStaticPage();
        lastUiTick = 0;
        Serial.printf("[GCS-BTN] BTN1 (G%d) Ngan -> Chuyen Trang %d/%d\n",
                      BTN1_PAGE_OK, newPage + 1, TOTAL_TFT_PAGES);
      } else if (currentPage == 6) {
        executeGcsMenuItem(gcsMenuIdx);
        lastUiTick = 0;
        Serial.printf("[GCS-BTN] BTN1 (G%d) Giu -> Chay Menu muc %d/%d\n",
                      BTN1_PAGE_OK, gcsMenuIdx + 1, GCS_MENU_COUNT);
      } else {
        portENTER_CRITICAL(&gcsDataMux);
        currentPage = 0;
        portEXIT_CRITICAL(&gcsDataMux);
        drawCurrentStaticPage();
        lastUiTick = 0;
        showGcsToast("B1: VE TRANG 1", C_AQUA);
        Serial.printf("[GCS-BTN] BTN1 (G%d) Giu -> Ve Trang 1/%d\n",
                      BTN1_PAGE_OK, TOTAL_TFT_PAGES);
      }
      break;

    case 1: // BTN2 (GPIO 33): Ngan = Bat/Tat Auto 3 Tang | Giu 1s = Thu Toi Ve Home ngay
      if (!isLongPress) {
        bool nextAuto = !autoModeRequested;
        autoModeRequested = nextAuto;
        if (nextAuto) {
          queueSpecialCmd("CMD:0,90,3");
          showGcsToast("B2: BAT AUTO 3 TANG", C_GREEN);
          Serial.printf("[GCS-BTN] BTN2 (G%d) Ngan -> BAT AUTO 3 TANG (CMD3)\n", BTN2_AUTO_WINCH);
        } else {
          queueSpecialCmd("CMD:0,90,2");
          showGcsToast("B2: THU TOI HOME", C_ORANGE);
          Serial.printf("[GCS-BTN] BTN2 (G%d) Ngan -> TAT AUTO + THU TOI HOME (CMD2)\n", BTN2_AUTO_WINCH);
        }
      } else {
        autoModeRequested = false;
        queueSpecialCmd("CMD:0,90,2");
        showGcsToast("B2: THU TOI VE HOME", C_ORANGE);
        Serial.printf("[GCS-BTN] BTN2 (G%d) Giu 1s -> THU TOI VE HOME (CMD2)\n", BTN2_AUTO_WINCH);
      }
      lastUiTick = 0;
      break;

    case 2: // BTN3 (GPIO 25): Ngan = Bat/Tat RTH Ve Home | Giu 1s = Bat/Tat Neo Ao GPS
      if (!isLongPress) {
        bool nextRth = !uReturnHomeActive;
        uReturnHomeActive = nextRth;
        queueSpecialCmd(nextRth ? "CMD:0,90,10" : "CMD:0,90,11");
        showGcsToast(nextRth ? "B3: RTH VE HOME -> BAT" : "B3: RTH VE HOME -> TAT", nextRth ? C_CYAN : C_ORANGE);
        Serial.printf("[GCS-BTN] BTN3 (G%d) Ngan -> %s\n",
                      BTN3_RTH_ANCHOR, nextRth ? "BAT RTH VE HOME (CMD10)" : "TAT RTH VE HOME (CMD11)");
      } else {
        bool nextAnchor = !uVirtualAnchorActive;
        uVirtualAnchorActive = nextAnchor;
        queueSpecialCmd(nextAnchor ? "CMD:0,90,16" : "CMD:0,90,17");
        showGcsToast(nextAnchor ? "B3: NEO AO GPS -> BAT" : "B3: NEO AO GPS -> TAT", nextAnchor ? C_CYAN : C_ORANGE);
        Serial.printf("[GCS-BTN] BTN3 (G%d) Giu 1s -> %s\n",
                      BTN3_RTH_ANCHOR, nextAnchor ? "BAT NEO AO (CMD16)" : "TAT NEO AO (CMD17)");
      }
      lastUiTick = 0;
      break;

    case 3: // BTN4 (GPIO 26): Ngan = E-STOP KHAN CAP | Giu 1s = Bat/Tat Ne Vat Can Sonar/LiDAR
      if (!isLongPress) {
        queueEmergencyStopNow();
        Serial.printf("[GCS-BTN] BTN4 (G%d) -> E-STOP KHAN CAP (CMD:0,90,8)!\n", BTN4_ESTOP_OBS);
      } else {
        gcsObsAvoidRequested = !gcsObsAvoidRequested;
        queueSpecialCmd(gcsObsAvoidRequested ? "CMD:0,90,23" : "CMD:0,90,24");
        showGcsToast(gcsObsAvoidRequested ? "B4: NE VAT CAN -> BAT" : "B4: NE VAT CAN -> TAT",
                     gcsObsAvoidRequested ? C_GREEN : C_ORANGE);
        Serial.printf("[GCS-BTN] BTN4 (G%d) Giu 1s -> %s\n",
                      BTN4_ESTOP_OBS, gcsObsAvoidRequested ? "BAT NE CAN (CMD23)" : "TAT NE CAN (CMD24)");
      }
      lastUiTick = 0;
      break;
  }
}

void setGcsLoraTxPower(uint8_t dbm) {
  gcsLoraTxPwr = constrain(dbm, 10, 20);
  nvsPutUCharIfChanged("lora_pwr", gcsLoraTxPwr);
  if (loraHardwareOk) {
    gcsLoraTxState = LORA_TX_IDLE;
    selectLoRa();
    configureGcsLoraRfParams();
    LoRa.receive();
  }
}

void setGcsLoraProfile(uint8_t prof) {
  gcsLoraProfile = (uint8_t)constrain((int)prof, 0, 4);
  nvsPutUCharIfChanged("lora_prof2", gcsLoraProfile);
  LoraProfileDef lp = getLoraProfileDef(gcsLoraProfile);
  portENTER_CRITICAL(&gcsDataMux);
  gcsExpectedTxIntervalMs = lp.txIntervalMs;
  portEXIT_CRITICAL(&gcsDataMux);
  if (loraHardwareOk) {
    gcsLoraTxState = LORA_TX_IDLE;
    selectLoRa();
    configureGcsLoraRfParams();
    LoRa.receive();
  }
  Serial.printf("[GCS-LORA] Chuyen Profile #%u (SF%u CR4/%u BW=%lukHz Pre=%u Int=%lums)\n",
                (unsigned int)gcsLoraProfile, (unsigned int)lp.sf, (unsigned int)lp.cr,
                (unsigned long)(lp.bwHz / 1000UL), (unsigned int)lp.preamble, (unsigned long)lp.txIntervalMs);
}

void executeGcsMenuItem(int idx) {
  int item = constrain(idx, 0, GCS_MENU_COUNT - 1);
  char msg[44];
  switch (item) {
    case 0: { // Toggle LoRa ADR
      gcsLoraAdrEnabled = !gcsLoraAdrEnabled;
      gcsPrefs.putBool("lora_adr", gcsLoraAdrEnabled);
      snprintf(msg, sizeof(msg), "MENU: LORA ADR -> %s", gcsLoraAdrEnabled ? "BAT" : "TAT");
      showGcsToast(msg, gcsLoraAdrEnabled ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] %s\n", msg);
      break;
    }
    case 1: { // Cycle LoRa Profile 0..4
      uint8_t nextProf = (uint8_t)((gcsLoraProfile + 1) % 5);
      char c[28];
      snprintf(c, sizeof(c), "CMD:%u,90,37", (unsigned int)nextProf);
      queueSpecialCmd(c);
      pendingGcsLoraProfileSwitch = (int8_t)nextProf;
      pendingGcsLoraSwitchReqMs   = millis();
      snprintf(msg, sizeof(msg), "MENU: LORA PROFILE -> P%u", (unsigned int)nextProf);
      showGcsToast(msg, C_AQUA);
      Serial.printf("[GCS-MENU] %s (%s)\n", msg, c);
      break;
    }
    case 2: { // Cycle L298N Speed Gear
      speedGear = (speedGear == GEAR_ECO) ? GEAR_CRUISE : ((speedGear == GEAR_CRUISE) ? GEAR_TURBO : GEAR_ECO);
      snprintf(msg, sizeof(msg), "MENU: CAP SO -> %s", getSpeedGearText());
      showGcsToast(msg, C_AQUA);
      Serial.printf("[GCS-MENU] %s\n", msg);
      break;
    }
    case 3: { // Toggle Auto 3-Layer
      autoModeRequested = !autoModeRequested;
      queueSpecialCmd(autoModeRequested ? "CMD:0,90,3" : "CMD:0,90,2");
      showGcsToast(autoModeRequested ? "MENU: AUTO 3 TANG -> BAT" : "MENU: THU TOI HOME (0m)",
                   autoModeRequested ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] Auto 3 tang -> %s\n", autoModeRequested ? "BAT" : "TAT");
      break;
    }
    case 4: { // Winch Home 0.0m
      autoModeRequested = false;
      queueSpecialCmd("CMD:0,90,2");
      showGcsToast("MENU: THU TOI VE 0.0m", C_AMBER);
      Serial.println(F("[GCS-MENU] Thu toi ve Home 0.0m (CMD2)"));
      break;
    }
    case 5: { // Toggle Virtual Anchor DP
      bool nextAnchor = !uVirtualAnchorActive;
      uVirtualAnchorActive = nextAnchor;
      queueSpecialCmd(nextAnchor ? "CMD:0,90,16" : "CMD:0,90,17");
      showGcsToast(nextAnchor ? "MENU: NEO AO GPS -> BAT" : "MENU: NEO AO GPS -> TAT",
                   nextAnchor ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] Neo ao DP -> %s\n", nextAnchor ? "BAT" : "TAT");
      break;
    }
    case 6: { // Save GPS Home
      if (uGpsFixValid && (uLat != 0.0 || uLng != 0.0)) {
        portENTER_CRITICAL(&gcsDataMux);
        homeLat = uLat;
        homeLng = uLng;
        portEXIT_CRITICAL(&gcsDataMux);
      }
      queueSpecialCmd("CMD:0,90,6");
      showGcsToast("MENU: LUU HOME GPS (CMD6)", C_MINT);
      Serial.println(F("[GCS-MENU] Luu toa do Home GPS (CMD6)"));
      break;
    }
    case 7: { // Toggle Return-To-Home RTH
      bool nextRth = !uReturnHomeActive;
      uReturnHomeActive = nextRth;
      queueSpecialCmd(nextRth ? "CMD:0,90,10" : "CMD:0,90,11");
      showGcsToast(nextRth ? "MENU: RTH VE HOME -> BAT" : "MENU: RTH VE HOME -> TAT",
                   nextRth ? C_CORAL : C_AMBER);
      Serial.printf("[GCS-MENU] RTH Ve Home -> %s\n", nextRth ? "BAT" : "TAT");
      break;
    }
    case 8: { // Toggle LiDAR/JSN Obstacle Avoid
      gcsObsAvoidRequested = !gcsObsAvoidRequested;
      queueSpecialCmd(gcsObsAvoidRequested ? "CMD:0,90,23" : "CMD:0,90,24");
      showGcsToast(gcsObsAvoidRequested ? "MENU: NE LIDAR/JSN -> BAT" : "MENU: NE LIDAR/JSN -> TAT",
                   gcsObsAvoidRequested ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] Ne vat can LiDAR/JSN -> %s\n", gcsObsAvoidRequested ? "BAT" : "TAT");
      break;
    }
    case 9: { // 3-Point pH Calibration Acid 4.01
      queueSpecialCmd("CMD:401,90,20");
      showGcsToast("MENU: HIEU CHUAN pH 4.01", C_AQUA);
      Serial.println(F("[GCS-MENU] Hieu chuan pH 4.01 (CMD:401,90,20)"));
      break;
    }
    case 10: { // 3-Point pH Calibration Neutral 6.86
      queueSpecialCmd("CMD:686,90,20");
      showGcsToast("MENU: HIEU CHUAN pH 6.86", C_AQUA);
      Serial.println(F("[GCS-MENU] Hieu chuan pH 6.86 (CMD:686,90,20)"));
      break;
    }
    case 11: { // 3-Point pH Calibration Alkaline 9.18
      queueSpecialCmd("CMD:918,90,20");
      showGcsToast("MENU: HIEU CHUAN pH 9.18", C_AQUA);
      Serial.println(F("[GCS-MENU] Hieu chuan pH 9.18 (CMD:918,90,20)"));
      break;
    }
    case 12: { // Toggle Buoy Wi-Fi Direct / OTA
      bool curOta = (uS3BoardFlags & USV_BFLAG_WIFI_OTA_ON) != 0;
      queueSpecialCmd(curOta ? "CMD:0,90,30" : "CMD:0,90,29");
      showGcsToast(curOta ? "MENU: TAT WIFI/OTA PHAO" : "MENU: BAT WIFI/OTA PHAO",
                   curOta ? C_AMBER : C_AQUA);
      Serial.printf("[GCS-MENU] Wi-Fi Direct/OTA Phao -> %s\n", curOta ? "TAT" : "BAT");
      break;
    }
    case 13: { // Toggle Solar Eco Mode
      gcsSolarEcoRequested = !gcsSolarEcoRequested;
      queueSpecialCmd(gcsSolarEcoRequested ? "CMD:1,90,28" : "CMD:0,90,28");
      showGcsToast(gcsSolarEcoRequested ? "MENU: SOLAR ECO -> BAT" : "MENU: SOLAR ECO -> TAT",
                   gcsSolarEcoRequested ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] Solar Eco -> %s\n", gcsSolarEcoRequested ? "BAT" : "TAT");
      break;
    }
    case 14: { // Siren Find-Buoy Beep
      queueSpecialCmd("CMD:1,90,34");
      showGcsToast("MENU: COI TIM PHAO (BIP)", C_AMBER);
      Serial.println(F("[GCS-MENU] Phat coi tim phao (CMD:1,90,34)"));
      break;
    }
    case 15: { // Emergency Stop E-STOP
      queueEmergencyStopNow();
      Serial.println(F("[GCS-MENU] E-STOP PHANH KHAN CAP (CMD:0,90,8)"));
      break;
    }
    case 16: { // Toggle SIM 4G LTE Turbo Parallel Boost
      gcsSim4gTurboRequested = !gcsSim4gTurboRequested;
      char c[28];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", gcsSim4gTurboRequested ? 1 : 0, (int)WINCH_CMD_SIM4G_TURBO);
      queueSpecialCmd(c);
      showGcsToast(gcsSim4gTurboRequested ? "MENU: 4G TURBO -> BAT" : "MENU: 4G TURBO -> TAT",
                   gcsSim4gTurboRequested ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] SIM 4G Turbo -> %s (%s)\n", gcsSim4gTurboRequested ? "BAT" : "TAT", c);
      break;
    }
    case 17: { // Toggle Tri-Link Auto vs LoRa Only
      gcsTriLinkMode = (gcsTriLinkMode == TRILINK_LORA_ONLY) ? TRILINK_AUTO : TRILINK_LORA_ONLY;
      char c[28];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", (int)gcsTriLinkMode, (int)WINCH_CMD_WIFI_LINK_MODE);
      queueSpecialCmd(c);
      showGcsToast((gcsTriLinkMode == TRILINK_AUTO) ? "TRI-LINK: AUTO WIFI/RF/4G" : "TRI-LINK: CHI LORA/4G",
                   (gcsTriLinkMode == TRILINK_AUTO) ? C_MINT : C_AMBER);
      Serial.printf("[GCS-MENU] Tri-Link Mode -> %d (%s)\n", (int)gcsTriLinkMode, c);
      break;
    }
    case 18: { // 19. Go Rac Chan Vit (WINCH_CMD_REVERSE_DEBRIS = 40)
      char c[28];
      snprintf(c, sizeof(c), "CMD:0,90,%d", (int)WINCH_CMD_REVERSE_DEBRIS);
      queueSpecialCmd(c);
      showGcsToast("MENU: GO RAC CHAN VIT!", C_AMBER);
      gcsPushLog("MENU: Go rac chan vit (CMD40)");
      Serial.printf("[GCS-MENU] Go rac chan vit (%s)\n", c);
      break;
    }
    case 19: { // 20. LoRa Binary 80B (WINCH_CMD_BINARY_TELE_MODE = 41)
      gcsBinTeleModeReq = (uint8_t)((gcsBinTeleModeReq + 1) % 3);
      char c[28];
      snprintf(c, sizeof(c), "CMD:%u,90,%d", (unsigned int)gcsBinTeleModeReq, (int)WINCH_CMD_BINARY_TELE_MODE);
      queueSpecialCmd(c);
      static const char* BIN_NAMES[3] = {"CSV", "DUAL", "BIN86"};
      snprintf(msg, sizeof(msg), "MENU: LORA %s (M%u)", BIN_NAMES[gcsBinTeleModeReq], (unsigned int)gcsBinTeleModeReq);
      showGcsToast(msg, C_AQUA);
      gcsPushLog("MENU: LoRa mode -> %s", BIN_NAMES[gcsBinTeleModeReq]);
      Serial.printf("[GCS-MENU] %s (%s)\n", msg, c);
      break;
    }
    case 20: { // 21. Toc do quay Radar LiDAR PWM (WINCH_CMD_LIDAR_PWM = 42)
      static const uint8_t PWM_STEPS[5] = {0, 110, 180, 225, 255};
      int nextIdx = 2;
      for (int s = 0; s < 5; s++) {
        if (gcsLidarPwmReq <= PWM_STEPS[s]) { nextIdx = (s + 1) % 5; break; }
      }
      gcsLidarPwmReq = PWM_STEPS[nextIdx];
      char c[28];
      snprintf(c, sizeof(c), "CMD:%u,90,%d", (unsigned int)gcsLidarPwmReq, (int)WINCH_CMD_LIDAR_PWM);
      queueSpecialCmd(c);
      snprintf(msg, sizeof(msg), "MENU: RADA PWM=%u", (unsigned int)gcsLidarPwmReq);
      showGcsToast(msg, gcsLidarPwmReq == 0 ? C_CORAL : C_AQUA);
      gcsPushLog("MENU: Rada PWM -> %u", (unsigned int)gcsLidarPwmReq);
      Serial.printf("[GCS-MENU] %s (%s)\n", msg, c);
      break;
    }
    case 21: { // 22. Bat/Tat Den Flash ESP32-CAM
      bool nextFl = false;
      portENTER_CRITICAL(&gcsDataMux);
      gcsCamFlashOn   = !gcsCamFlashOn;
      nextFl          = gcsCamFlashOn;
      gcsCamAutoFlash = false;
      reqCamCtrlVal   = nextFl ? 140 : 0;
      reqCamCtrlVar   = 1;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(nextFl ? "CAM: BAT DEN FLASH" : "CAM: TAT DEN FLASH",
                   nextFl ? C_AMBER : C_AQUA);
      break;
    }
    case 22: { // 23. Bat/Tat Auto-Flash Edge AI
      bool nextAf = false;
      portENTER_CRITICAL(&gcsDataMux);
      gcsCamAutoFlash = !gcsCamAutoFlash;
      nextAf          = gcsCamAutoFlash;
      reqCamCtrlVal   = nextAf ? 1 : 0;
      reqCamCtrlVar   = 2;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(nextAf ? "CAM: AUTO FLASH ON" : "CAM: AUTO FLASH OFF", C_MINT);
      break;
    }
    case 23:
    default: { // 24. Che do Camera Duoi Nuoc / Mat Nuoc
      bool nextUw = false;
      portENTER_CRITICAL(&gcsDataMux);
      gcsCamUnderwater = !gcsCamUnderwater;
      nextUw           = gcsCamUnderwater;
      reqCamCtrlVal    = nextUw ? 1 : 0;
      reqCamCtrlVar    = 3;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(nextUw ? "CAM: CHE DO DUOI NUOC" : "CAM: MAT NUOC / TREN BO", C_AQUA);
      break;
    }
  }
}
