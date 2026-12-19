#include "gcs_config.h"
#include <driver/gpio.h>
#include <esp_heap_caps.h>

extern bool isGcsLoRaTxActive();
extern bool isGcsLoraLbtDeferring();
extern bool pollGcsLoRaTxDone();
extern volatile bool gcsTftRecoveryReq;

static bool pendingTdmaReply = false;
static unsigned long tdmaReplyAtMs = 0;
static int8_t pendingDeferredLoraProfile = -1;

static void printGcsVspiBench() {
  Serial.printf("[GCS-VSPI-BENCH] page=%d tft_ms=%lu tft_max=%lu lora_poll_us=%lu rx=%lu drop=%lu\n",
                currentPage, (unsigned long)gcsTftDrawLastMs, (unsigned long)gcsTftDrawMaxMs,
                (unsigned long)gcsLoraPollMaxUs, (unsigned long)rxPacketCount, (unsigned long)gcsPktDropCount);
}

static void updateGcsLoraAdr(unsigned long now) {
  if (!gcsLoraAdrEnabled || !loraHardwareOk || gcsLoraRevertActive ||
      pendingSpecialCmd[0] != '\0' || (now - gcsAdrLastSwitchMs < 20000UL)) {
    if (!gcsLoraAdrEnabled || gcsLoraRevertActive) {
      gcsAdrWeakSinceMs = 0;
      gcsAdrStrongSinceMs = 0;
    }
    return;
  }
  if (!gcsAdrEmaInit || lastRxFromBuoy == 0) {
    gcsAdrWeakSinceMs = 0;
    gcsAdrStrongSinceMs = 0;
    return;
  }

  static const float downRssiThresh[4] = { -96.0f, -102.0f, -108.0f, -114.0f };
  static const float upRssiThresh[4]   = { -86.0f, -92.0f, -98.0f, -104.0f };

  uint8_t prof = gcsLoraProfile;
  bool needDown = (prof < 4) && ((gcsAdrRssiEma < downRssiThresh[prof]) || (gcsAdrSnrEma < -2.0f));
  if (needDown) {
    gcsAdrStrongSinceMs = 0;
    if (gcsAdrWeakSinceMs == 0) gcsAdrWeakSinceMs = now;
    if (now - gcsAdrWeakSinceMs >= 10000UL) {
      uint8_t nextProf = (uint8_t)(prof + 1);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%u,90,%d", (unsigned int)nextProf, (int)WINCH_CMD_LORA_PROFILE);
      queueSpecialCmd(c);
      pendingGcsLoraProfileSwitch = (int8_t)nextProf;
      pendingGcsLoraSwitchReqMs = now;
      gcsAdrLastSwitchMs = now;
      gcsAdrWeakSinceMs = 0;
      gcsAdrStrongSinceMs = 0;
      char tBuf[44];
      snprintf(tBuf, sizeof(tBuf), "ADR: GIAM TOC DO -> P%u", (unsigned int)nextProf);
      showGcsToast(tBuf, C_ORANGE);
      Serial.printf("[GCS-ADR] Song yeu (RSSI_EMA=%.1f SNR_EMA=%.1f) -> P%u -> P%u\n",
                    gcsAdrRssiEma, gcsAdrSnrEma, (unsigned int)prof, (unsigned int)nextProf);
    }
    return;
  }

  gcsAdrWeakSinceMs = 0;
  bool canUp = (prof > 0) && (gcsAdrRssiEma >= upRssiThresh[prof - 1]) && (gcsAdrSnrEma > 4.0f);
  if (canUp) {
    if (gcsAdrStrongSinceMs == 0) gcsAdrStrongSinceMs = now;
    if (now - gcsAdrStrongSinceMs >= 25000UL) {
      uint8_t nextProf = (uint8_t)(prof - 1);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%u,90,%d", (unsigned int)nextProf, (int)WINCH_CMD_LORA_PROFILE);
      queueSpecialCmd(c);
      pendingGcsLoraProfileSwitch = (int8_t)nextProf;
      pendingGcsLoraSwitchReqMs = now;
      gcsAdrLastSwitchMs = now;
      gcsAdrWeakSinceMs = 0;
      gcsAdrStrongSinceMs = 0;
      char tBuf[44];
      snprintf(tBuf, sizeof(tBuf), "ADR: TANG TOC DO -> P%u", (unsigned int)nextProf);
      showGcsToast(tBuf, C_GREEN);
      Serial.printf("[GCS-ADR] Song manh (RSSI_EMA=%.1f SNR_EMA=%.1f) -> P%u -> P%u\n",
                    gcsAdrRssiEma, gcsAdrSnrEma, (unsigned int)prof, (unsigned int)nextProf);
    }
  } else {
    gcsAdrStrongSinceMs = 0;
  }
}

// =========================================================================
// 9. SETUP & VÒNG LẶP CHÍNH
// =========================================================================
void setup() {
  if (!gcsSpiMutex) gcsSpiMutex = xSemaphoreCreateRecursiveMutex();
  setCpuFrequencyMhz(160); // Hạ xung từ 240->160MHz giúp giảm đáng kể nhiệt chip ESP32 Trạm Bờ (giữ nguyên APB 80MHz)
  gcsCpuMhz = getCpuFrequencyMhz();
  lastWebActivityMs = millis();
  lastStaRetryMs = millis();

  Serial.setRxBufferSize(512);
  Serial.setTxBufferSize(1024);
  Serial.begin(115200);
#if USE_GCS_LOCAL_SIM4G
  Serial2.begin(115200, SERIAL_8N1, GCS_SIM_RX2_PIN, GCS_SIM_TX2_PIN);
#endif

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  loadGcsConfig();
  if (gcsPrefs.isKey("lora_adr")) {
    gcsLoraAdrEnabled = gcsPrefs.getBool("lora_adr", false);
  } else {
    gcsPrefs.putBool("lora_adr", gcsLoraAdrEnabled);
  }
  Serial.printf("\n[GCS-BOOT] FW %s | Boot #%lu | Free heap: %u bytes | ADR:%s\n",
                FW_VERSION, (unsigned long)gcsBootCount, (unsigned int)ESP.getFreeHeap(),
                gcsLoraAdrEnabled ? "ON" : "OFF");

  pinMode(TFT_CS_PIN, OUTPUT);   digitalWrite(TFT_CS_PIN, HIGH);
  pinMode(TFT_RST, OUTPUT);      digitalWrite(TFT_RST, HIGH);
  pinMode(LORA_NSS_PIN, OUTPUT); digitalWrite(LORA_NSS_PIN, HIGH);
  pinMode(LORA_RST_PIN, OUTPUT); digitalWrite(LORA_RST_PIN, HIGH);
  gpio_set_drive_capability((gpio_num_t)2,  GPIO_DRIVE_CAP_3);
  gpio_set_drive_capability((gpio_num_t)5,  GPIO_DRIVE_CAP_3);
  gpio_set_drive_capability((gpio_num_t)18, GPIO_DRIVE_CAP_3);
  gpio_set_drive_capability((gpio_num_t)23, GPIO_DRIVE_CAP_3);

#if !GCS_COMPACT_4BTN_MODE
  pinMode(SW1_MOTOR_FWD,    INPUT_PULLUP);
  pinMode(SW2_MOTOR_REV,    INPUT_PULLUP);
  pinMode(SW3_RUDDER_LEFT,  INPUT_PULLUP);
  pinMode(SW4_RUDDER_RIGHT, INPUT_PULLUP);
  pinMode(SW5_WINCH_DOWN,   INPUT_PULLUP);
  pinMode(SW6_WINCH_HOME,   INPUT_PULLUP);
  pinMode(SW7_PAGE_AUTO,    INPUT_PULLUP);

  // Fix #L1: Kiểm tra xem GPIO 26 (SW4_RUDDER_RIGHT) có bị nối vào DIO0 của LoRa (theo sơ đồ cũ) hay kẹt LOW lúc boot không
  delay(25);
  int sw4LowCnt = 0;
  for (int i = 0; i < 10; i++) {
    if (digitalRead(SW4_RUDDER_RIGHT) == LOW) sw4LowCnt++;
    delay(3);
  }
  if (sw4LowCnt == 10) {
    sw4DisabledConflict = true;
    pinMode(SW4_RUDDER_RIGHT, INPUT); // Trả về High-Z tránh kéo dòng nếu DIO0 đang nối vào GPIO 26
    Serial.println(F("[GCS-WARN] GPIO 26 (SW4) bi keo LOW lien tuc luc boot -> Tam khoa SW4 de tranh ket lai phai / xung dot DIO0!"));
  }

  // Khóa liên động lúc boot cho SW1..SW6: nếu công tắc bị giữ LOW lúc khởi động, tạm khóa đến khi nhả HIGH
  const int swPinsBoot[6] = {SW1_MOTOR_FWD, SW2_MOTOR_REV, SW3_RUDDER_LEFT, SW4_RUDDER_RIGHT, SW5_WINCH_DOWN, SW6_WINCH_HOME};
  for (int i = 0; i < 6; i++) {
    if (i == 3 && sw4DisabledConflict) { swBootStuck[i] = true; continue; }
    if (digitalRead(swPinsBoot[i]) == LOW) {
      swBootStuck[i] = true;
      Serial.printf("[GCS-WARN] SW%d (GPIO %d) dang LOW luc boot -> Khoa lien dong cho toi khi nha!\n", i + 1, swPinsBoot[i]);
    }
  }
#else
  sw4DisabledConflict = false;
  for (int i = 0; i < 6; i++) swBootStuck[i] = false;
#endif

#if GCS_COMPACT_4BTN_MODE
  // Khởi tạo & kiểm tra an toàn 4 nút nhấn duy nhất (BTN1..BTN4 trên GPIO 32, 33, 25, 26 - Active LOW)
  for (uint8_t i = 0; i < 4; i++) {
    pinMode(GCS_FEAT_BTN_PINS[i], INPUT_PULLUP);
  }
  delay(10);
  for (uint8_t i = 0; i < 4; i++) {
    int lowCnt = 0;
    for (int s = 0; s < 10; s++) {
      if (digitalRead(GCS_FEAT_BTN_PINS[i]) == LOW) lowCnt++;
      delay(2);
    }
    if (lowCnt == 10) {
      btnBootStuck[i] = true;
      btnHwSafe[i]    = false;
      Serial.printf("[GCS-WARN] BTN%u (GPIO %d) bi keo LOW luc boot -> Cho nha HIGH de tu mo khoa!\n",
                    (unsigned int)(i + 1), GCS_FEAT_BTN_PINS[i]);
    } else {
      btnBootStuck[i] = false;
      btnHwSafe[i]    = true;
    }
  }
  Serial.printf("[GCS-BTN] BTN1(G%d):%s BTN2(G%d):%s BTN3(G%d):%s BTN4(G%d):%s\n",
                BTN1_ANCHOR_HOME,    btnHwSafe[0] ? "OK" : "KHOA",
                BTN2_RTH_HEADING,    btnHwSafe[1] ? "OK" : "KHOA",
                BTN3_AUTO_GEAR,      btnHwSafe[2] ? "OK" : "KHOA",
                BTN4_SONAR_ECO_TARE, btnHwSafe[3] ? "OK" : "KHOA");
#endif

  int strapG0  = digitalRead(0);
  int strapG2  = digitalRead(2);
  int strapG12 = digitalRead(12);
  int strapG26 = digitalRead(26);
  gcsBootStrapMask = (uint8_t)((strapG0  ? 0x01 : 0) |
                               (strapG2  ? 0x02 : 0) |
                               (strapG12 ? 0x04 : 0) |
                               (strapG26 ? 0x08 : 0));
  Serial.printf("[GCS-BOOT-STRAP] G0=%d G2=%d G12=%d G26=%d (safe boot verified)\n",
                strapG0, strapG2, strapG12, strapG26);

  pinMode(JOY1_VRY_PIN, INPUT);
  pinMode(JOY1_VRX_PIN, INPUT);
  pinMode(JOY2_VRY_PIN, INPUT);
#if JOY1_SW_PIN < 34
  pinMode(JOY1_SW_PIN,  INPUT_PULLUP);
#else
  pinMode(JOY1_SW_PIN,  INPUT);
#endif

  calibrateJoystickCenterNow();

  // Khoi tao bus VSPI dung chung 1 lan duy nhat (tranh SPI.begin trung lap), kich hoat LoRa & Wi-Fi truoc TFT de tranh sut ap RF cal lam trang man hinh
  tft.getSPIinstance().begin(18, 19, 23, -1);
  initGcsLoRa(false);
  setupWebServer();

  selectTFT();
  tft.init();
  applyIli9342StabilityPatch();
  tft.setRotation(1);
  deselectTFT();
  Serial.printf("[GCS-TFT] Resolution: %dx%d (Rotation 1)\n", tft.width(), tft.height());

  // Khởi tạo các sprite đệm bộ nhớ RAM (16-bit BGR565 cho Horizon/Depth chống lượng tử màu; 8-bit cho Canvas 216x144)
  sprHorizon.setColorDepth(16);
  sprDepth.setColorDepth(16);
  sprCanvas.setColorDepth(8);
  sprHorizonCreated = (sprHorizon.createSprite(74, 54) != nullptr);
  sprDepthCreated   = (sprDepth.createSprite(14, 54) != nullptr);
  sprCanvasCreated  = (sprCanvas.createSprite(216, 144) != nullptr);
  gcsCamRgb565      = (uint16_t*)malloc((size_t)CAM_TFT_W * (size_t)CAM_TFT_H * sizeof(uint16_t));
  if (gcsCamRgb565) memset(gcsCamRgb565, 0, (size_t)CAM_TFT_W * (size_t)CAM_TFT_H * sizeof(uint16_t));
  Serial.printf("[GCS-SPRITES] Horizon:%d Depth:%d Canvas:%d CamBuf:%d | Heap:%u\n",
                sprHorizonCreated, sprDepthCreated, sprCanvasCreated, gcsCamRgb565 ? 1 : 0,
                (unsigned int)ESP.getFreeHeap());
  drawCurrentStaticPage();

  // S-08: Khởi tạo Task Watchdog (30s) trước khi tạo task Core 0 để cả 2 nhân đều được giám sát chống treo
  esp_task_wdt_init(30, true);
  esp_task_wdt_add(NULL);
  lastWifiCheckMs = millis();
  xTaskCreatePinnedToCore(googleSheetsWifiTask, "gsWifiTask", 16384, nullptr, 1, &gsWifiTaskHandle, 0);

  lastEnergyCalcMs = millis();
  refreshScreenValues(0, 90, 0);
  esp_ota_mark_app_valid_cancel_rollback();
}

static void checkAndLogTelemetryAlerts(unsigned int alerts, uint16_t bflags, float thMaxC, float s3T) {
  static unsigned int prevAlr = 0;
  static uint16_t prevBf = 0;
  static bool prevHot = false;
  if ((alerts & ALERT_WATER_QUAL) && !(prevAlr & ALERT_WATER_QUAL)) {
    gcsPushLog("ALERT: NUOC VUOT NGUONG QCVN!");
  }
  if ((alerts & ALERT_HIGH_TILT) && !(prevAlr & ALERT_HIGH_TILT)) {
    gcsPushLog("ALERT: PHAO NGHIENG >45 DO!");
  }
  if ((alerts & ALERT_LOW_BATTERY) && !(prevAlr & ALERT_LOW_BATTERY)) {
    gcsPushLog("ALERT: PIN PHAO YEU (<3.35V/c)!");
  }
  if ((bflags & USV_BFLAG_LEAK_ALERT) && !(prevBf & USV_BFLAG_LEAK_ALERT)) {
    gcsPushLog("NGUY HIEM: RO NUOC KHOANG IP67!");
  }
  bool hotNow = ((thMaxC >= 55.0f) || (s3T >= 72.0f));
  if (hotNow && !prevHot) {
    gcsPushLog("NHIET CAO: Th:%.1fC S3:%.0fC", thMaxC, s3T);
  }
  prevAlr = alerts;
  prevBf  = bflags;
  prevHot = hotNow;
}

static bool processIncomingBinaryTelemetryV5(const UsvBinaryTelemetryV5 &binPkt, int rxRssi, float rxSnr, unsigned long now) {
  if (!verifyBinaryTelemetryV5(binPkt)) {
    crcErrorCnt++;
    gcsPushLog("RF BIN: Loi CRC/HMAC!");
    Serial.println(F("[GCS-BIN-ERR] Goi tin 86B sai CRC8 hoac HMAC-32!"));
    return false;
  }

  static uint32_t lastBinSeq = 0;
  static unsigned long lastBinRxMs = 0;
  if (lastBinSeq > 0 && binPkt.seq <= lastBinSeq && (lastBinSeq - binPkt.seq) < 50UL &&
      (now - lastBinRxMs) < 15000UL && binPkt.seq > 3UL) {
    gcsPushLog("RF BIN Replay seq=%lu!", (unsigned long)binPkt.seq);
    Serial.printf("[GCS-BIN-WARN] Tu choi goi replay seq=%lu (last=%lu)\n",
                  (unsigned long)binPkt.seq, (unsigned long)lastBinSeq);
    return false;
  }
  lastBinSeq  = binPkt.seq;
  lastBinRxMs = now;

  float tPH        = binPkt.ph_x100 / 100.0f;
  float tTDS       = (float)binPkt.tds_ppm;
  float tNTU       = binPkt.ntu_x10 / 10.0f;
  float tTemp      = binPkt.temp_x10 / 10.0f;
  float tSignedAmp = binPkt.amp_x100 / 100.0f;
  float tAmp       = fabsf(tSignedAmp);
  float tBat       = binPkt.bat_x100 / 100.0f;
  float tDO        = binPkt.do_x100 / 100.0f;
  float tRoll      = binPkt.roll_x10 / 10.0f;
  float tPitch     = binPkt.pitch_x10 / 10.0f;
  float tHeading   = binPkt.hdg_x10 / 10.0f;
  float tDepthM    = binPkt.depth_cm / 100.0f;
  float tMpuTemp   = binPkt.mpuT_x10 / 10.0f;
  float tEC        = (float)binPkt.ec_uScm;
  float tS3ChipT   = binPkt.s3ChipT_x10 / 10.0f;
  double tLat      = binPkt.lat1e5 / 100000.0;
  double tLng      = binPkt.lng1e5 / 100000.0;
  float tSpd       = binPkt.spd_x100 / 100.0f;
  float tAlt       = binPkt.alt_x10 / 10.0f;
  float tHomeD     = binPkt.homed_x10 / 10.0f;
  float tTgtHdg    = binPkt.tgtHdg_x10 / 10.0f;
  float tDistF     = (binPkt.dist_cm  == 0xFFFFU) ? -1.0f : (float)binPkt.dist_cm;
  float tDistL     = (binPkt.distL_cm == 0xFFFFU) ? -1.0f : (float)binPkt.distL_cm;
  float tDistR     = (binPkt.distR_cm == 0xFFFFU) ? -1.0f : (float)binPkt.distR_cm;
  float tSolarV    = binPkt.solv_x100 / 100.0f;
  float tBoostV    = binPkt.bstv_x100 / 100.0f;
  float tSolarW    = binPkt.solw_x10 / 10.0f;
  float tThMaxC    = binPkt.thermalMax_x10 / 10.0f;
  int   tCT1       = (binPkt.ct_bits & 0x01) ? 1 : 0;
  int   tCT2       = (binPkt.ct_bits & 0x02) ? 1 : 0;
  int   tStage     = (int)binPkt.stage;

  float bestDist = 0.0f;
  if (tDistF > 0.0f) bestDist = tDistF;
  if (tDistL > 0.0f && (bestDist == 0.0f || tDistL < bestDist)) bestDist = tDistL;
  if (tDistR > 0.0f && (bestDist == 0.0f || tDistR < bestDist)) bestDist = tDistR;

  portENTER_CRITICAL(&gcsDataMux);
  uRSSI             = rxRssi;
  uSNR              = rxSnr;
  uPH               = tPH;
  uTDS              = tTDS;
  uNTU              = tNTU;
  uTemp             = tTemp;
  uAmp              = tAmp;
  uSignedAmp        = tSignedAmp;
  uBat              = tBat;
  uDO               = tDO;
  uRoll             = tRoll;
  uPitch            = tPitch;
  uHeading          = tHeading;
  uDepthM           = tDepthM;
  uMpuTemp          = tMpuTemp;
  uEC               = tEC;
  if (tS3ChipT > 1.0f) uS3ChipTemp = tS3ChipT;
  else if (tMpuTemp > 1.0f) uS3ChipTemp = tMpuTemp;
  uLat              = tLat;
  uLng              = tLng;
  uSats             = binPkt.sats;
  uGpsSpeedKmph     = tSpd;
  uGpsAltM          = tAlt;
  uHomeDistanceM    = tHomeD;
  uFlags2           = binPkt.flags2;
  uTargetHeadingDeg = tTgtHdg;
  uDistFrontCm      = tDistF;
  uDistLeftCm       = tDistL;
  uDistRightCm      = tDistR;
  uDistCm           = bestDist;
  uSolarV           = tSolarV;
  uBoostV           = tBoostV;
  uSolarW           = tSolarW;
  uHwHealth         = binPkt.hw_mask;
  uAdcFault         = binPkt.adcFault;
  uWQI              = (int)binPkt.wqi;
  uPowerState       = (binPkt.pwrst <= 7) ? binPkt.pwrst : (uint8_t)PWR_NORMAL;
  uBatMv            = binPkt.bat_mv;
  uS3HeapKb         = binPkt.s3_heap_kb;
  uS3BoardFlags     = binPkt.s3_bflags;
  uAutoStage        = tStage;
  uAlertFlags       = binPkt.alerts;
  uS3SeqId          = binPkt.seq;
  uCT1Mud           = tCT1;
  uCT2Home          = tCT2;
  uCtBits           = binPkt.ct_bits;
  uPhSlopePct       = binPkt.phSlopePct;
  uThermalMaxC      = tThMaxC;
  uReturnHomeActive    = (uFlags2 & FLAG2_RETURN_HOME) != 0;
  uGpsFixValid         = (uFlags2 & FLAG2_GPS_FIX) != 0;
  uVirtualAnchorActive = (uFlags2 & FLAG2_VIRTUAL_ANCHOR) != 0;
  uHeadingHoldActive   = (uFlags2 & FLAG2_HEADING_HOLD) != 0;
  gcsObsAvoidRequested = (uS3BoardFlags & USV_BFLAG_OBS_AVOID) != 0;
  gcsSolarEcoRequested = (uS3BoardFlags & USV_BFLAG_SOLAR_ECO) != 0;
  if (tStage == AUTO_STAGE_WAIT_SURF) {
    gcsLayerSurf = {tPH, tTDS, tNTU, tTemp, tDO, true};
  } else if (tStage == AUTO_STAGE_WAIT_MID) {
    gcsLayerMid = {tPH, tTDS, tNTU, tTemp, tDO, true};
  } else if (tStage == AUTO_STAGE_WAIT_BOT) {
    gcsLayerBot = {tPH, tTDS, tNTU, tTemp, tDO, true};
  }
  lastRxFromBuoy = now;
  portEXIT_CRITICAL(&gcsDataMux);

  if (gcsLoraRevertActive && (long)(now - gcsLoraSwitchAtMs) >= 0) {
    gcsLoraRevertActive = false;
  }
  if (!gcsAdrEmaInit) {
    gcsAdrRssiEma = (float)rxRssi;
    gcsAdrSnrEma  = isfinite(rxSnr) ? rxSnr : 8.0f;
    gcsAdrEmaInit = true;
  } else {
    gcsAdrRssiEma = 0.25f * (float)rxRssi + 0.75f * gcsAdrRssiEma;
    if (isfinite(rxSnr)) {
      gcsAdrSnrEma = 0.25f * rxSnr + 0.75f * gcsAdrSnrEma;
    }
  }

  rxPacketCount++;
  gcsBinRxCount++;
  if (gcsActiveLinkTier != LINK_LORA_RF) {
    gcsActiveLinkTier = LINK_LORA_RF;
    gcsHandoverCount++;
    copyStringSafe(gcsLastHandoverReason, sizeof(gcsLastHandoverReason), "BIN_LORA_RX");
  }

  if (gcsLastValidSeq > 0 && binPkt.seq > gcsLastValidSeq + 1 && (binPkt.seq - gcsLastValidSeq) < 50) {
    gcsPktDropCount += (binPkt.seq - gcsLastValidSeq - 1);
  }
  gcsLastValidSeq = binPkt.seq;

  static int prevAutoStageBin = 0;
  if (tStage == AUTO_STAGE_COMPLETED) {
    autoModeRequested = false;
    if (!profilePushedForRun && (now - lastProfilePushMs >= GCS_PROFILE_PUSH_COOLDOWN_MS)) {
      profilePushedForRun = true;
      lastProfilePushMs   = now;
      triggerGoogleSheetsPush(true);
    }
  } else if (tStage == AUTO_STAGE_OFF && prevAutoStageBin > 0) {
    autoModeRequested = false;
  } else if (tStage != AUTO_STAGE_RETURN_HOME) {
    profilePushedForRun = false;
  }
  prevAutoStageBin = tStage;

  if (now - lastGsheetTriggerMs >= GSHEETS_PUSH_INTERVAL_MS) {
    lastGsheetTriggerMs = now;
    triggerGoogleSheetsPush(false);
  }

  checkAndLogTelemetryAlerts(binPkt.alerts, binPkt.s3_bflags, tThMaxC, uS3ChipTemp);

  // Emit BOTH BIN:<172-hex> and reconstructed USV:<45-fields>*<CRC8> over USB Serial
  const uint8_t* rawBytes = (const uint8_t*)&binPkt;
  char hexBuf[sizeof(UsvBinaryTelemetryV5) * 2 + 1];
  static const char HEX_LUT[] = "0123456789ABCDEF";
  for (size_t i = 0; i < sizeof(UsvBinaryTelemetryV5); i++) {
    hexBuf[i * 2]     = HEX_LUT[(rawBytes[i] >> 4) & 0x0F];
    hexBuf[i * 2 + 1] = HEX_LUT[rawBytes[i] & 0x0F];
  }
  hexBuf[sizeof(UsvBinaryTelemetryV5) * 2] = '\0';
  Serial.printf("[GCS-RAW-RX len=%d] LINK:LORA_RF RSSI:%d SNR:%.1f | BIN:%s\n",
                (int)sizeof(UsvBinaryTelemetryV5), rxRssi, rxSnr, hexBuf);

  uint16_t snapPhMv = 0, snapTdsMv = 0, snapNtuMv = 0, snapAcsMv = 0;
  portENTER_CRITICAL(&gcsDataMux);
  snapPhMv = uPhMv; snapTdsMv = uTdsMv; snapNtuMv = uNtuMv; snapAcsMv = uAcsMv;
  portEXIT_CRITICAL(&gcsDataMux);

  char usvBody[340];
  int uLen = snprintf(
    usvBody, sizeof(usvBody),
    "USV:%.2f,%.0f,%.1f,%.1f,%.2f,%.2f,%.1f,%d,%d,%.1f,%.1f,%.5f,%.5f,%d,%u,%lu,"
    "%.2f,%u,%u,%.1f,%.0f,%.2f,%u,%.1f,%u,%.2f,%.1f,%.1f,%u,%.1f,"
    "%.0f,%.2f,%.2f,%.1f,%.2f,%u,%.0f,%.0f,%u,%u,%u,%u,%u,%u,%u,%u,%.1f,%u",
    tPH, tTDS, tNTU, tTemp, tAmp, tBat, tRoll, tCT1, tCT2, tPitch, tHeading, tLat, tLng,
    tStage, (unsigned int)binPkt.alerts, (unsigned long)binPkt.seq,
    tDO, (unsigned int)binPkt.hw_mask, (unsigned int)binPkt.wqi, tMpuTemp, tEC, tDepthM,
    (unsigned int)binPkt.adcFault, tS3ChipT, (unsigned int)binPkt.sats, tSpd, tAlt, tHomeD,
    (unsigned int)binPkt.flags2, tTgtHdg,
    tDistF, tSolarV, tBoostV, tSolarW, tSignedAmp, (unsigned int)uPowerState, tDistL, tDistR,
    (unsigned int)snapPhMv, (unsigned int)snapTdsMv, (unsigned int)snapNtuMv, (unsigned int)snapAcsMv,
    (unsigned int)binPkt.bat_mv, (unsigned int)binPkt.s3_heap_kb, (unsigned int)binPkt.s3_bflags,
    (unsigned int)binPkt.phSlopePct, tThMaxC, (unsigned int)binPkt.ct_bits
  );
  if (uLen > 0 && uLen < (int)sizeof(usvBody)) {
    uint8_t uCrc = calcKeyedCRC8(usvBody, (size_t)uLen);
    Serial.printf("[GCS-RAW-RX len=%d] LINK:LORA_RF RSSI:%d SNR:%.1f | %s*%02X\n",
                  (int)sizeof(UsvBinaryTelemetryV5), rxRssi, rxSnr, usvBody, (unsigned int)uCrc);
  }
  return true;
}

static bool processIncomingBuoyPacket(char* recv, int packetSize, int rxRssi, float rxSnr, bool fromWifi, unsigned long now) {
  bool crcOk = false;
  uint8_t pktCrc = 0;
  char* starPtr = strrchr(recv, '*');
  if (starPtr != nullptr && isxdigit((unsigned char)starPtr[1]) &&
      isxdigit((unsigned char)starPtr[2]) && starPtr[3] == '\0') {
    size_t payloadLen = (size_t)(starPtr - recv);
    uint8_t calcCrc = calcKeyedCRC8(recv, payloadLen);
    pktCrc  = (uint8_t)strtoul(starPtr + 1, nullptr, 16);
    if (calcCrc != pktCrc) {
      crcErrorCnt++;
      gcsPushLog("%s CRC FAIL %02X!=%02X", fromWifi ? "WF" : "RF", calcCrc, pktCrc);
      Serial.printf("[%s-CRC-FAIL] calc:0x%02X != pkt:0x%02X\n", fromWifi ? "GCS-WIFI" : "GCS", calcCrc, pktCrc);
    } else {
      crcOk = true;
      *starPtr = '\0';
    }
  } else {
    crcErrorCnt++;
    gcsPushLog("%s CRC MISSING!", fromWifi ? "WF" : "RF");
    Serial.printf("[%s-CRC-MISSING] Goi tin thieu *CRC8 -> Loai bo!\n", fromWifi ? "GCS-WIFI" : "GCS");
  }
  if (!crcOk) return false;

  bool accepted = false;
  if (strncmp(recv, "PONG:", 5) == 0) {
    unsigned long pId = 0; int pRssi = 0; float pSnr = 0.0f;
    if (sscanf(recv + 5, "%lu,%d,%f", &pId, &pRssi, &pSnr) >= 1) {
      portENTER_CRITICAL(&gcsDataMux);
      if (!fromWifi) { uRSSI = rxRssi; uSNR = rxSnr; }
      if (lastLoraPingSentMs > 0) uLoraRttMs = now - lastLoraPingSentMs;
      lastRxFromBuoy = now;
      portEXIT_CRITICAL(&gcsDataMux);
      if (!fromWifi && gcsLoraRevertActive && (long)(now - gcsLoraSwitchAtMs) >= 0) gcsLoraRevertActive = false;
      accepted = true;
      Serial.printf("[%s-PONG] id=%lu RTT=%lu ms (USV_RSSI=%d SNR=%.1f)\n",
                    fromWifi ? "GCS-WIFI" : "GCS-LORA", pId, (unsigned long)uLoraRttMs, pRssi, isfinite(pSnr) ? pSnr : 0.0f);
    }
  } else if (strncmp(recv, "USV:", 4) == 0) {
    float tPH = 0.0f, tTDS = 0.0f, tNTU = 0.0f, tTemp = 0.0f, tAmp = 0.0f, tBat = 0.0f;
    float tRoll = 0.0f, tPitch = 0.0f, tHeading = 0.0f, tDO = 0.0f, tMpuTemp = 0.0f, tEC = 0.0f, tDepthM = 0.0f, rxS3ChipT = 0.0f;
    int tCT1Mud = 0, tCT2Home = 0, tAutoStage = 0, tWQI = 0;
    double tLat = 0.0, tLng = 0.0;
    unsigned int tAlertFlags = 0, tHwHealth = 0, tAdcFault = 0, tSats = 0, tFlags2 = 0;
    unsigned long tS3SeqId = 0;
    float tGpsSpeedKmph = 0.0f, tGpsAltM = 0.0f, tHomeDistanceM = 0.0f, tTargetHeadingDeg = 0.0f;
    float tDistCm = 0.0f, tSolarV = 0.0f, tBoostV = 0.0f, tSolarW = 0.0f, tSignedAmp = 0.0f;
    float tDistLeftCm = 0.0f, tDistRightCm = 0.0f;
    unsigned int tPowerState = 0;
    unsigned int tPhMv = 0, tTdsMv = 0, tNtuMv = 0, tAcsMv = 0, tBatMv = 0, tS3HeapKb = 0, tS3BoardFlags = 0;
    unsigned int tPhSlopePct = 100, tCtBits = 0;
    float tThermalMaxC = 0.0f;

    int parsed = sscanf(
      recv + 4,
      "%f,%f,%f,%f,%f,%f,%f,%d,%d,%f,%f,%lf,%lf,%d,%u,%lu,%f,%u,%d,%f,%f,%f,%u,%f,%u,%f,%f,%f,%u,%f,%f,%f,%f,%f,%f,%u,%f,%f,%u,%u,%u,%u,%u,%u,%u,%u,%f,%u",
      &tPH, &tTDS, &tNTU, &tTemp, &tAmp, &tBat, &tRoll, &tCT1Mud, &tCT2Home,
      &tPitch, &tHeading, &tLat, &tLng, &tAutoStage, &tAlertFlags, &tS3SeqId,
      &tDO, &tHwHealth, &tWQI, &tMpuTemp, &tEC, &tDepthM, &tAdcFault, &rxS3ChipT,
      &tSats, &tGpsSpeedKmph, &tGpsAltM, &tHomeDistanceM, &tFlags2, &tTargetHeadingDeg,
      &tDistCm, &tSolarV, &tBoostV, &tSolarW, &tSignedAmp, &tPowerState, &tDistLeftCm, &tDistRightCm,
      &tPhMv, &tTdsMv, &tNtuMv, &tAcsMv, &tBatMv, &tS3HeapKb, &tS3BoardFlags,
      &tPhSlopePct, &tThermalMaxC, &tCtBits
    );

    bool validRanges = (parsed >= 24) &&
                       isfinite(tPH) && (tPH >= 0.0f && tPH <= 14.5f) &&
                       isfinite(tTDS) && (tTDS >= 0.0f && tTDS <= 5000.0f) &&
                       isfinite(tNTU) && (tNTU >= 0.0f && tNTU <= 4000.0f) &&
                       isfinite(tTemp) && (tTemp >= -10.0f && tTemp <= 85.0f) &&
                       isfinite(tAmp) && isfinite(tBat) && (tBat >= 0.0f && tBat <= 30.0f) &&
                       isfinite(tRoll) && isfinite(tPitch) && isfinite(tHeading) &&
                       isfinite(tDO) && isfinite(tMpuTemp) && isfinite(tEC) &&
                       isfinite(tDepthM) && isfinite(rxS3ChipT) &&
                       (tWQI >= 0 && tWQI <= 100) &&
                       isfinite(tLat) && (tLat >= -90.0 && tLat <= 90.0) &&
                       isfinite(tLng) && (tLng >= -180.0 && tLng <= 180.0);

    if (validRanges) {
      float safeSpd   = (parsed >= 26 && isfinite(tGpsSpeedKmph)) ? tGpsSpeedKmph : 0.0f;
      float safeAlt   = (parsed >= 27 && isfinite(tGpsAltM)) ? tGpsAltM : 0.0f;
      float safeHomeD = (parsed >= 28 && isfinite(tHomeDistanceM)) ? tHomeDistanceM : 0.0f;
      float safeTgtH  = (parsed >= 30 && isfinite(tTargetHeadingDeg)) ? tTargetHeadingDeg : 0.0f;

      portENTER_CRITICAL(&gcsDataMux);
      if (!fromWifi) { uRSSI = rxRssi; uSNR = rxSnr; }
      uPH = tPH; uTDS = tTDS; uNTU = tNTU; uTemp = tTemp; uAmp = tAmp; uBat = tBat;
      uRoll = tRoll; uCT1Mud = tCT1Mud; uCT2Home = tCT2Home;
      uPitch = tPitch; uHeading = tHeading; uLat = tLat; uLng = tLng;
      uAutoStage = tAutoStage; uAlertFlags = tAlertFlags; uS3SeqId = tS3SeqId;
      uDO = tDO; uHwHealth = tHwHealth; uWQI = tWQI; uMpuTemp = tMpuTemp;
      uEC = tEC; uDepthM = tDepthM; uAdcFault = tAdcFault;
      uS3ChipTemp = (rxS3ChipT > 1.0f) ? rxS3ChipT : ((tMpuTemp > 1.0f) ? tMpuTemp : uS3ChipTemp);
      uSats             = (parsed >= 25) ? tSats : 0;
      uGpsSpeedKmph     = safeSpd;
      uGpsAltM          = safeAlt;
      uHomeDistanceM    = safeHomeD;
      uFlags2           = (parsed >= 29) ? tFlags2 : 0;
      uTargetHeadingDeg = safeTgtH;
      uDistFrontCm      = (parsed >= 31 && isfinite(tDistCm) && tDistCm >= 0.0f && tDistCm <= 600.0f) ? tDistCm : 0.0f;
      uDistLeftCm       = (parsed >= 37 && isfinite(tDistLeftCm) && tDistLeftCm >= 0.0f && tDistLeftCm <= 600.0f) ? tDistLeftCm : 0.0f;
      uDistRightCm      = (parsed >= 38 && isfinite(tDistRightCm) && tDistRightCm >= 0.0f && tDistRightCm <= 600.0f) ? tDistRightCm : 0.0f;
      float bestDist    = 0.0f;
      if (uDistFrontCm > 0.0f) bestDist = uDistFrontCm;
      if (uDistLeftCm  > 0.0f && (bestDist == 0.0f || uDistLeftCm  < bestDist)) bestDist = uDistLeftCm;
      if (uDistRightCm > 0.0f && (bestDist == 0.0f || uDistRightCm < bestDist)) bestDist = uDistRightCm;
      uDistCm           = bestDist;
      uSolarV           = (parsed >= 32 && isfinite(tSolarV) && tSolarV >= 0.0f && tSolarV <= 40.0f) ? tSolarV : 0.0f;
      uBoostV           = (parsed >= 33 && isfinite(tBoostV) && tBoostV >= 0.0f && tBoostV <= 40.0f) ? tBoostV : 0.0f;
      uSolarW           = (parsed >= 34 && isfinite(tSolarW) && tSolarW >= 0.0f && tSolarW <= 500.0f) ? tSolarW : 0.0f;
      uSignedAmp        = (parsed >= 35 && isfinite(tSignedAmp) && fabsf(tSignedAmp) <= 40.0f) ? tSignedAmp : 0.0f;
      uPowerState       = (parsed >= 36 && tPowerState <= 7) ? (uint8_t)tPowerState : (uint8_t)PWR_NORMAL;
      if (parsed >= 45) {
        uPhMv         = (uint16_t)min(5000U, tPhMv);
        uTdsMv        = (uint16_t)min(5000U, tTdsMv);
        uNtuMv        = (uint16_t)min(5000U, tNtuMv);
        uAcsMv        = (uint16_t)min(5000U, tAcsMv);
        uBatMv        = (uint16_t)min(5000U, tBatMv);
        uS3HeapKb     = (uint16_t)min(65535U, tS3HeapKb);
        uS3BoardFlags = (uint16_t)tS3BoardFlags;
        gcsObsAvoidRequested = (uS3BoardFlags & USV_BFLAG_OBS_AVOID) != 0;
        gcsSolarEcoRequested = (uS3BoardFlags & USV_BFLAG_SOLAR_ECO) != 0;
      }
      if (parsed >= 46) uPhSlopePct = (uint8_t)min(130U, tPhSlopePct);
      if (parsed >= 47 && isfinite(tThermalMaxC)) uThermalMaxC = tThermalMaxC;
      if (parsed >= 48) uCtBits = (uint8_t)tCtBits;
      if (parsed >= 29) {
        uReturnHomeActive    = (tFlags2 & FLAG2_RETURN_HOME) != 0;
        uGpsFixValid         = (tFlags2 & FLAG2_GPS_FIX) != 0;
        uVirtualAnchorActive = (tFlags2 & FLAG2_VIRTUAL_ANCHOR) != 0;
        uHeadingHoldActive   = (tFlags2 & FLAG2_HEADING_HOLD) != 0;
      } else {
        uReturnHomeActive    = false;
        uGpsFixValid         = (uSats >= 4) && (fabs(tLat) > 0.001 || fabs(tLng) > 0.001);
        uVirtualAnchorActive = false;
        uHeadingHoldActive   = false;
      }
      if (tAutoStage == AUTO_STAGE_WAIT_SURF) {
        gcsLayerSurf = {tPH, tTDS, tNTU, tTemp, tDO, true};
      } else if (tAutoStage == AUTO_STAGE_WAIT_MID) {
        gcsLayerMid = {tPH, tTDS, tNTU, tTemp, tDO, true};
      } else if (tAutoStage == AUTO_STAGE_WAIT_BOT) {
        gcsLayerBot = {tPH, tTDS, tNTU, tTemp, tDO, true};
      }
      lastRxFromBuoy = now;
      portEXIT_CRITICAL(&gcsDataMux);

      if (!fromWifi) {
        if (gcsLoraRevertActive && (long)(now - gcsLoraSwitchAtMs) >= 0) {
          gcsLoraRevertActive = false;
        }
        if (!gcsAdrEmaInit) {
          gcsAdrRssiEma = (float)rxRssi;
          gcsAdrSnrEma  = isfinite(rxSnr) ? rxSnr : 8.0f;
          gcsAdrEmaInit = true;
        } else {
          gcsAdrRssiEma = 0.25f * (float)rxRssi + 0.75f * gcsAdrRssiEma;
          if (isfinite(rxSnr)) {
            gcsAdrSnrEma = 0.25f * rxSnr + 0.75f * gcsAdrSnrEma;
          }
        }
      }

      rxPacketCount++;

      uint32_t newSeq = (uint32_t)tS3SeqId;
      if (gcsLastValidSeq > 0 && newSeq > gcsLastValidSeq + 1 && (newSeq - gcsLastValidSeq) < 50) {
        gcsPktDropCount += (newSeq - gcsLastValidSeq - 1);
      }
      gcsLastValidSeq = newSeq;

      static int prevAutoStageRx = 0;
      if (tAutoStage == AUTO_STAGE_COMPLETED) {
        autoModeRequested = false;
        if (!profilePushedForRun && (now - lastProfilePushMs >= GCS_PROFILE_PUSH_COOLDOWN_MS)) {
          profilePushedForRun = true;
          lastProfilePushMs   = now;
          triggerGoogleSheetsPush(true);
        }
      } else if (tAutoStage == AUTO_STAGE_OFF && prevAutoStageRx > 0) {
        autoModeRequested = false;
      } else if (tAutoStage != AUTO_STAGE_RETURN_HOME) {
        profilePushedForRun = false;
      }
      prevAutoStageRx = tAutoStage;

      if (now - lastGsheetTriggerMs >= GSHEETS_PUSH_INTERVAL_MS) {
        lastGsheetTriggerMs = now;
        triggerGoogleSheetsPush(false);
      }
      checkAndLogTelemetryAlerts(tAlertFlags, uS3BoardFlags, uThermalMaxC, uS3ChipTemp);
      accepted = true;
      if (!fromWifi || (gcsWifiRxCount % 20 == 1)) {
        char missStr[80];
        buildMissingHwString(tHwHealth, missStr, sizeof(missStr));
        Serial.printf("[%s #%lu | S3#%lu | LK:%d/%d(%s)%s] pH:%.2f TDS:%.0f NTU:%.0f Nuoc:%.1fC | Dist:%.0f/%.0f/%.0fcm Sol:%.1fW Pin:%.2fV\n",
                      fromWifi ? "GCS-WIFI-RX" : "GCS-LORA-RX",
                      (unsigned long)rxPacketCount, tS3SeqId,
                      countConnectedHwBits(tHwHealth), HW_TOTAL_COMPONENTS, missStr,
                      tAdcFault ? " VUOT_DAI_ADC!" : "",
                      tPH, tTDS, tNTU, tTemp, uDistFrontCm, uDistLeftCm, uDistRightCm, uSolarW, tBat);
      }
    }
  } else if (strncmp(recv, "ENV:", 4) == 0) {
    float eAirT = 0.0f, eAirH = 0.0f, eDewP = 0.0f, eSr04 = 0.0f, eSonarF = 0.0f, eLidar = 0.0f, eLidarHz = 0.0f;
    unsigned int eAdsMask = 0, eFlags = 0, eLidarPwm = 0;
    float eA0 = 0.0f, eA1 = 0.0f, eA2 = 0.0f, eA3 = 0.0f;
    int ne = sscanf(recv + 4, "%f,%f,%f,%f,%f,%f,%f,%u,%f,%f,%f,%f,%u,%u",
                    &eAirT, &eAirH, &eDewP, &eSr04, &eSonarF, &eLidar, &eLidarHz,
                    &eAdsMask, &eA0, &eA1, &eA2, &eA3, &eFlags, &eLidarPwm);
    if (ne >= 8 && isfinite(eAirT) && isfinite(eAirH) && isfinite(eSr04) && isfinite(eLidar)) {
      portENTER_CRITICAL(&gcsDataMux);
      uAirTemp      = constrain(eAirT, -10.0f, 70.0f);
      uAirHum       = constrain(eAirH, 0.0f, 100.0f);
      uDewPoint     = constrain(eDewP, -20.0f, 70.0f);
      uHcsr04Cm     = constrain(eSr04, 0.0f, 500.0f);
      uSonarFrontCm = constrain(eSonarF, 0.0f, 600.0f);
      uLidarCm      = constrain(eLidar, 0.0f, 1500.0f);
      uLidarHz      = constrain(eLidarHz, 0.0f, 30.0f);
      uAdsMask      = (uint8_t)(eAdsMask & 0x0FU);
      uAdsMv[0]     = max(0.0f, eA0); uAdsMv[1] = max(0.0f, eA1);
      uAdsMv[2]     = max(0.0f, eA2); uAdsMv[3] = max(0.0f, eA3);
      uEnvFlags     = (uint8_t)(eFlags & 0xFFU);
      uDhtOk        = ((uEnvFlags & ENV_FLAG_DHT_OK) != 0);
      uHcsr04Ok     = ((uEnvFlags & ENV_FLAG_HCSR04_OK) != 0);
      uHullCondWarn = ((uEnvFlags & ENV_FLAG_CONDENSATION) != 0);
      if (ne >= 14) {
        gcsLidarPwmReq = (uint8_t)constrain((int)eLidarPwm, 0, 255);
      }
      uEnvRxMs      = now;
      lastRxFromBuoy = now;
      portEXIT_CRITICAL(&gcsDataMux);
      accepted = true;
    }
  } else if (strncmp(recv, "PRF:", 4) == 0) {
    float p1 = 0, d1 = 0, n1 = 0, t1 = 0, do1 = 0;
    float p2 = 0, d2 = 0, n2 = 0, t2 = 0, do2 = 0;
    float p3 = 0, d3 = 0, n3 = 0, t3 = 0, do3 = 0;
    int n = sscanf(recv + 4, "%f,%f,%f,%f,%f;%f,%f,%f,%f,%f;%f,%f,%f,%f,%f",
                   &p1, &d1, &n1, &t1, &do1,
                   &p2, &d2, &n2, &t2, &do2,
                   &p3, &d3, &n3, &t3, &do3);
    if (n < 15) {
      n = sscanf(recv + 4, "%f,%f,%f,%f;%f,%f,%f,%f;%f,%f,%f,%f",
                 &p1, &d1, &n1, &t1, &p2, &d2, &n2, &t2, &p3, &d3, &n3, &t3);
      if (n >= 12 &&
          isfinite(p1) && isfinite(d1) && isfinite(n1) && isfinite(t1) &&
          isfinite(p2) && isfinite(d2) && isfinite(n2) && isfinite(t2) &&
          isfinite(p3) && isfinite(d3) && isfinite(n3) && isfinite(t3)) {
        do1 = estimateVirtualDO(t1, d1, p1, n1);
        do2 = estimateVirtualDO(t2, d2, p2, n2);
        do3 = estimateVirtualDO(t3, d3, p3, n3);
      }
    }
    bool prfValid = (n >= 12) &&
                    isfinite(p1) && isfinite(d1) && isfinite(n1) && isfinite(t1) && isfinite(do1) &&
                    isfinite(p2) && isfinite(d2) && isfinite(n2) && isfinite(t2) && isfinite(do2) &&
                    isfinite(p3) && isfinite(d3) && isfinite(n3) && isfinite(t3) && isfinite(do3) &&
                    (p1 >= 0.0f && p1 <= 14.5f) && (p2 >= 0.0f && p2 <= 14.5f) && (p3 >= 0.0f && p3 <= 14.5f) &&
                    (d1 >= 0.0f && d1 <= 5000.0f) && (d2 >= 0.0f && d2 <= 5000.0f) && (d3 >= 0.0f && d3 <= 5000.0f) &&
                    (n1 >= 0.0f && n1 <= 4000.0f) && (n2 >= 0.0f && n2 <= 4000.0f) && (n3 >= 0.0f && n3 <= 4000.0f) &&
                    (t1 >= -10.0f && t1 <= 85.0f) && (t2 >= -10.0f && t2 <= 85.0f) && (t3 >= -10.0f && t3 <= 85.0f) &&
                    (do1 >= 0.0f && do1 <= 25.0f) && (do2 >= 0.0f && do2 <= 25.0f) && (do3 >= 0.0f && do3 <= 25.0f);
    if (prfValid) {
      portENTER_CRITICAL(&gcsDataMux);
      if (!fromWifi) { uRSSI = rxRssi; uSNR = rxSnr; }
      gcsLayerSurf = {p1, d1, n1, t1, do1, true};
      gcsLayerMid  = {p2, d2, n2, t2, do2, true};
      gcsLayerBot  = {p3, d3, n3, t3, do3, true};
      lastRxFromBuoy = now;
      portEXIT_CRITICAL(&gcsDataMux);
      if (!fromWifi && gcsLoraRevertActive && (long)(now - gcsLoraSwitchAtMs) >= 0) {
        gcsLoraRevertActive = false;
      }
      prfPacketCount++;
      lastPrfPacketMs = now;
      accepted = true;
      if (!profilePushedForRun) {
        profilePushedForRun = true;
        lastProfilePushMs   = now;
        triggerGoogleSheetsPush(true);
      }
    }
  }

  if (accepted) {
    if (strncmp(recv, "USV:", 4) == 0 || strncmp(recv, "PRF:", 4) == 0 || strncmp(recv, "ENV:", 4) == 0) {
      static unsigned long lastRawSerialPrintMs = 0;
      if (!fromWifi || strncmp(recv, "PRF:", 4) == 0 || strncmp(recv, "ENV:", 4) == 0 || (now - lastRawSerialPrintMs >= 200UL)) {
        if (fromWifi && strncmp(recv, "USV:", 4) == 0) lastRawSerialPrintMs = now;
        Serial.printf("[GCS-RAW-RX len=%d] LINK:%s RSSI:%d SNR:%.1f | %s*%02X\n",
                      packetSize, fromWifi ? "WIFI_20HZ" : "LORA_RF",
                      rxRssi, rxSnr, recv, (unsigned int)pktCrc);
      }
    }
    if (fromWifi) {
      lastWifiRxFromBuoyMs = now;
      gcsWifiRxCount++;
      if (gcsTriLinkMode != TRILINK_LORA_ONLY && gcsActiveLinkTier != LINK_WIFI_DIRECT) {
        gcsActiveLinkTier = LINK_WIFI_DIRECT;
        gcsHandoverCount++;
        copyStringSafe(gcsLastHandoverReason, sizeof(gcsLastHandoverReason), "LORA_TO_WIFI");
        showGcsToast("LINK: WIFI DIRECT 20Hz!", C_MINT);
        gcsPushLog("LINK: -> WIFI Direct 20Hz");
        Serial.println(F("[GCS-TRILINK] HANDOVER -> WIFI_20HZ (Direct UDP active)"));
      }
    }
  }
  return accepted;
}

void pollGcsLoRaRxTick() {
  GcsSpiGuard spiLock;
  if (pollGcsLoRaTxDone()) return;
  if (pendingDeferredLoraProfile >= 0 && loraHardwareOk && gcsLoraReady) {
    uint8_t dp = (uint8_t)pendingDeferredLoraProfile;
    pendingDeferredLoraProfile = -1;
    setGcsLoraProfile(dp);
    pendingGcsLoraProfileSwitch = -1;
    if (gcsPrevLoraProfile != gcsLoraProfile) {
      gcsLoraRevertActive = true;
      gcsLoraSwitchAtMs   = millis();
    } else {
      gcsLoraRevertActive = false;
    }
  }
  if (!loraHardwareOk || !gcsLoraReady) return;
  unsigned long now = millis();
  unsigned long loraPollStartUs = micros();
  deselectTFT();
  selectLoRa();
  uint8_t irq = sx1278ReadRegGCS(0x12);
  if (irq & 0x20) {
    sx1278WriteRegGCS(0x12, 0x60);
    loraHwCrcErrCnt++;
    gcsPushLog("LoRa HW CRC ERR #%lu", (unsigned long)loraHwCrcErrCnt);
    LoRa.receive();
  } else if (irq & 0x40) {
    int packetSize = LoRa.parsePacket();
    if (packetSize > 0) {
      justReceivedLoRaFlag = true;
      pendingTdmaReply = true;
      LoraProfileDef lpRx = getLoraProfileDef(gcsLoraProfile);
      tdmaReplyAtMs    = now + ((lpRx.bwHz >= 250000UL) ? 8UL : 25UL);
      if (packetSize == (int)sizeof(UsvBinaryTelemetryV5) && LoRa.peek() == BINARY_TELE_MAGIC) {
        UsvBinaryTelemetryV5 binPkt;
        uint8_t* rawPtr = (uint8_t*)&binPkt;
        size_t bIdx = 0;
        while (LoRa.available() && bIdx < sizeof(UsvBinaryTelemetryV5)) {
          rawPtr[bIdx++] = (uint8_t)LoRa.read();
        }
        while (LoRa.available()) LoRa.read();
        int   rxRssi = LoRa.packetRssi();
        float rxSnr  = LoRa.packetSnr();
        LoRa.receive();
        if (bIdx == sizeof(UsvBinaryTelemetryV5)) {
          processIncomingBinaryTelemetryV5(binPkt, rxRssi, rxSnr, now);
        }
      } else {
        char recv[300];
        size_t idx = 0;
        while (LoRa.available() && idx < sizeof(recv) - 1) {
          recv[idx++] = (char)LoRa.read();
        }
        recv[idx] = '\0';
        while (LoRa.available()) LoRa.read();
        int   rxRssi = LoRa.packetRssi();
        float rxSnr  = LoRa.packetSnr();
        LoRa.receive();
        processIncomingBuoyPacket(recv, packetSize, rxRssi, rxSnr, false, now);
      }
    } else {
      sx1278WriteRegGCS(0x12, 0x40);
      LoRa.receive();
    }
  }
  uint32_t loraPollDurUs = (uint32_t)(micros() - loraPollStartUs);
  if (loraPollDurUs > gcsLoraPollMaxUs) gcsLoraPollMaxUs = loraPollDurUs;
}

void loop() {
  esp_task_wdt_reset();
  dnsServer.processNextRequest();
  webServer.handleClient();
  if (gcsArduinoOtaStarted) ArduinoOTA.handle();
  unsigned long now = millis();
  static unsigned long wifiPauseSinceMs = 0;
  if (gcsWifiTransitionPause) {
    if (wifiPauseSinceMs == 0) wifiPauseSinceMs = now;
    int scanRes = WiFi.scanComplete();
    if ((now - wifiPauseSinceMs >= 8000UL) || (scanRes >= 0 && (now - wifiPauseSinceMs >= 1500UL))) {
      if (scanRes >= 0) WiFi.scanDelete();
      gcsWifiTransitionPause = false;
      wifiPauseSinceMs = 0;
      Serial.println(F("[GCS-WIFI] Auto-clear gcsWifiTransitionPause (scan done / 8s timeout)"));
    }
  } else {
    wifiPauseSinceMs = 0;
  }
  if (gcsOtaInProgress) {
    if (now - gcsOtaStartMs > 120000UL) {
      Update.abort();
      gcsOtaInProgress = false;
      Serial.println(F("[GCS-OTA] Timeout 120s -> Huy OTA, phuc hoi hoat dong!"));
    }
    delay(2);
    return;
  }
#if USE_GCS_LOCAL_SIM4G
  updateGcsSim4GUploader();
#endif

  // Giám sát trạng thái kết nối Wi-Fi STA + Smart Cooling Backoff khi chạy ngoài trời
  static bool prevStaConnected = false;
  bool curStaConnected = (WiFi.status() == WL_CONNECTED);
  if (curStaConnected != prevStaConnected) {
    prevStaConnected = curStaConnected;
    if (curStaConnected) {
      gcsStaPausedForCool = false;
      staAttemptStartMs = now;
      Serial.printf("[GCS-WIFI] >>> DA KET NOI WIFI '%s' THANH CONG! IP: http://%s (Web OTA: http://%s/update | ArduinoOTA: %s:%u | 3D: http://%s/3d) <<<\n",
                    staWifiSsid, WiFi.localIP().toString().c_str(), WiFi.localIP().toString().c_str(),
                    WiFi.localIP().toString().c_str(), (unsigned int)OTA_ARDUINO_PORT, WiFi.localIP().toString().c_str());
    } else {
      staAttemptStartMs = now;
    }
  }

  // Nếu STA không tìm thấy mạng sau 10s (ngoài sông/hồ), tạm tắt STA 120s để triệt tiêu quét nền 13 kênh gây nóng chip & rớt AP
  bool webDrivingActive = (webOverrideExpireMs != 0 && (long)(now - webOverrideExpireMs) < 0 && webMotorOverride != 0);
  if (strlen(staWifiSsid) > 0 && !curStaConnected && !gcsOtaInProgress && !gcsWifiBusyWithTls) {
    if (!gcsStaPausedForCool && staAttemptStartMs == 0) staAttemptStartMs = now;
    if (!gcsStaPausedForCool && (now - staAttemptStartMs >= 10000UL)) {
      gcsWifiTransitionPause = true;
      unsigned long wStart = millis();
      while (gcsWifiBusyWithTls && (millis() - wStart < 300UL)) {
        esp_task_wdt_reset();
        delay(5);
      }
      if (!gcsWifiBusyWithTls) {
        gcsStaPausedForCool = true;
        lastStaRetryMs = now;
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false);
        WiFi.mode(WIFI_AP);
        Serial.println("[GCS-COOL] Khong thay Wi-Fi STA sau 10s -> Tam tat STA quet nen (AP-only giam nhiet 120s)");
      }
      gcsWifiTransitionPause = false;
    } else if (gcsStaPausedForCool && !webDrivingActive && (now - lastStaRetryMs >= 120000UL) && (uGcsChipTemp < 68.0f)) {
      gcsWifiTransitionPause = true;
      gcsStaPausedForCool = false;
      staAttemptStartMs = now;
      lastStaRetryMs = now;
      WiFi.mode(WIFI_AP_STA);
      WiFi.setAutoReconnect(true);
      WiFi.begin(staWifiSsid, staWifiPass);
      gcsWifiTransitionPause = false;
      Serial.println("[GCS-WIFI] Thu ket noi lai Wi-Fi STA dinh ky (120s)...");
    }
  }

  // Nếu Wi-Fi rớt mà còn dữ liệu chờ -> chuyển sang đẩy qua SIM 4G
  static unsigned long lastSimSchedMs = 0;
  if (now - lastSimSchedMs >= 1000UL) {
    lastSimSchedMs = now;
    startNextSimPushIfIdle();
  }

  // 0. Đọc cổng USB Serial từng ký tự Non-blocking 100%
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (gcsUsbIdx > 0) {
        gcsUsbBuf[gcsUsbIdx] = '\0';
        bool usbRejected = false;
        if (strncmp(gcsUsbBuf, "WIFI:", 5) == 0) {
          const char* wp = gcsUsbBuf + 5;
          const char* bar = strchr(wp, '|');
          if (bar != nullptr) {
            for (const char* q = wp; q < bar; q++) {
              unsigned char ch = (unsigned char)*q;
              if (ch < 0x20 || ch == 0x7F || ch == '|' || ch == '~' || ch == '*') { usbRejected = true; break; }
            }
            if (!usbRejected && hasInvalidRfFieldChars(bar + 1)) usbRejected = true;
          } else if (hasInvalidRfFieldChars(wp)) {
            usbRejected = true;
          }
        } else if (hasInvalidRfFieldChars(gcsUsbBuf)) {
          usbRejected = true;
        }
        if (usbRejected) {
          Serial.println(F("[GCS-USB] Tu choi lenh chua ky tu cam (|, ~, *, control)!"));
          gcsUsbIdx = 0;
          continue;
        }
        if (strncmp(gcsUsbBuf, "PAGE:", 5) == 0) {
          int nextP = constrain(atoi(gcsUsbBuf + 5), 0, TOTAL_TFT_PAGES - 1);
          portENTER_CRITICAL(&gcsDataMux);
          currentPage = nextP;
          portEXIT_CRITICAL(&gcsDataMux);
          drawCurrentStaticPage();
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "TFT_RECOVER", 11) == 0) {
          gcsTftRecoveryReq = true;
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "MENU_EXEC:", 10) == 0) {
          int mIdx = constrain(atoi(gcsUsbBuf + 10), 0, GCS_MENU_COUNT - 1);
          gcsMenuIdx = mIdx;
          executeGcsMenuItem(mIdx);
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "GEAR:", 5) == 0) {
          int nextGear = constrain(atoi(gcsUsbBuf + 5), 0, 2);
          portENTER_CRITICAL(&gcsDataMux);
          speedGear = (SpeedGearMode)nextGear;
          portEXIT_CRITICAL(&gcsDataMux);
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "CAM_FLASH:", 10) == 0) {
          int duty = constrain(atoi(gcsUsbBuf + 10), 0, 255);
          portENTER_CRITICAL(&gcsDataMux);
          gcsCamFlashOn   = (duty > 0);
          gcsCamAutoFlash = false;
          reqCamCtrlVal = duty;
          reqCamCtrlVar = 1;
          portEXIT_CRITICAL(&gcsDataMux);
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "CAM_AUTOFLASH:", 14) == 0) {
          bool en = (atoi(gcsUsbBuf + 14) != 0);
          portENTER_CRITICAL(&gcsDataMux);
          gcsCamAutoFlash = en;
          reqCamCtrlVal = en ? 1 : 0;
          reqCamCtrlVar = 2;
          portEXIT_CRITICAL(&gcsDataMux);
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "CAM_WB:", 7) == 0) {
          bool en = (atoi(gcsUsbBuf + 7) != 0);
          portENTER_CRITICAL(&gcsDataMux);
          gcsCamUnderwater = en;
          reqCamCtrlVal = en ? 1 : 0;
          reqCamCtrlVar = 3;
          portEXIT_CRITICAL(&gcsDataMux);
          lastUiTick = 0;
        } else if (strncmp(gcsUsbBuf, "BTN_LONG:", 9) == 0) {
          int b = constrain(atoi(gcsUsbBuf + 9), 1, 4);
          triggerGcsFeatureButton((uint8_t)(b - 1), true);
        } else if (strncmp(gcsUsbBuf, "BTN:", 4) == 0) {
          int b = constrain(atoi(gcsUsbBuf + 4), 1, 4);
          triggerGcsFeatureButton((uint8_t)(b - 1), false);
        } else if (strncmp(gcsUsbBuf, "CAL_JOY", 7) == 0) {
          calibrateJoystickCenterNow();
        } else if (strncmp(gcsUsbBuf, "SCAN_ADC", 8) == 0) {
          Serial.printf("[SCAN-ADC] G34=%dmV G35=%dmV G36=%dmV G39=%dmV G32=%dmV G33=%dmV G13=%d\n",
                        analogReadMilliVolts(34), analogReadMilliVolts(35),
                        analogReadMilliVolts(36), analogReadMilliVolts(39),
                        analogReadMilliVolts(32), analogReadMilliVolts(33),
                        digitalRead(13));
        } else if (strncmp(gcsUsbBuf, "CAL_BAT:", 8) == 0) {
          float v = strtof(gcsUsbBuf + 8, nullptr);
          if (isfinite(v) && v >= 3.0f && v <= 18.0f) {
            targetCalibBatVolt    = v;
            pendingCalibBatToBuoy = true;
          } else {
            Serial.println(F("[GCS-CAL] Tu choi CAL_BAT: dien ap phai nam trong 3.0..18.0V"));
          }
        } else if (strncmp(gcsUsbBuf, "STATUS", 6) == 0) {
          char ipStr[24];
          IPAddress lip = WiFi.localIP();
          snprintf(ipStr, sizeof(ipStr), "%u.%u.%u.%u", lip[0], lip[1], lip[2], lip[3]);
          int sRssi, sGsStat; float sSnr, sBat, sHomeD; unsigned long sSeq, sExpInt, sLastRx, sGsPush, sGsFail; unsigned int sSats;
          portENTER_CRITICAL(&gcsDataMux);
          sRssi = uRSSI; sSnr = uSNR; sBat = uBat; sHomeD = uHomeDistanceM; sSeq = uS3SeqId;
          sExpInt = gcsExpectedTxIntervalMs; sLastRx = lastRxFromBuoy; sSats = uSats;
          sGsStat = gsheetLastStatus; sGsPush = gsheetPushCount; sGsFail = gsheetFailCnt;
          portEXIT_CRITICAL(&gcsDataMux);
          Serial.printf("\n[GCS-STATUS] FW:%s | Boot:#%lu | Uptime:%lu s | Heap:%u B\n",
                        FW_VERSION, (unsigned long)gcsBootCount, millis() / 1000UL,
                        (unsigned int)ESP.getFreeHeap());
          Serial.printf("  LoRa:%s RSSI:%d SNR:%.1f | RX:%lu goi | TX:%lu lenh | CRC loi:%lu\n",
                        loraHardwareOk ? "OK" : "LOI", sRssi, sSnr,
                        (unsigned long)rxPacketCount, (unsigned long)txCmdCount,
                        (unsigned long)crcErrorCnt);
          Serial.printf("  WiFi STA:%s IP:%s | AP Clients:%d | Google Sheets HTTP:%d OK:%lu Loi:%lu\n",
                        (WiFi.status() == WL_CONNECTED) ? "ON" : "OFF", ipStr,
                        (int)WiFi.softAPgetStationNum(),
                        sGsStat, sGsPush, sGsFail);
          unsigned long onlineTimeoutMs = max(2800UL, sExpInt * 2UL + 800UL);
          Serial.printf("  Phao: %s | Seq:%lu | GPS:%u sat | Cach Home:%.1fm | Pin:%.2fV\n",
                        (rxPacketCount > 0 && millis() - sLastRx < onlineTimeoutMs) ? "ONLINE" : "MAT SONG",
                        sSeq, sSats, sHomeD, sBat);
          Serial.printf("  GCS Thermal: Temp:%.1fC CPU:%luMHz WiFiPwr:%udBm Sleep:%d | LoRaPwr:%udBm\n",
                        uGcsChipTemp, (unsigned long)gcsCpuMhz, (unsigned int)gcsWifiTxDbm,
                        (int)gcsModemSleepActive, (unsigned int)gcsLoraTxPwr);
        } else if (strncmp(gcsUsbBuf, "SIREN:", 6) == 0) {
          int pat = constrain(atoi(gcsUsbBuf + 6), 0, 99);
          char c[32];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", pat, (int)WINCH_CMD_SIREN_PATTERN);
          queueSpecialCmd(c);
        } else if (strncmp(gcsUsbBuf, "FIND_BUOY", 9) == 0) {
          char c[32];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", (int)SIREN_PAT_FIND_BUOY, (int)WINCH_CMD_SIREN_PATTERN);
          queueSpecialCmd(c);
        } else if (strncmp(gcsUsbBuf, "SOS", 3) == 0) {
          char c[32];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", (int)SIREN_PAT_SOS, (int)WINCH_CMD_SIREN_PATTERN);
          queueSpecialCmd(c);
        } else if (strncmp(gcsUsbBuf, "LORA_PWR:", 9) == 0) {
          int pwr = constrain(atoi(gcsUsbBuf + 9), 10, 20);
          setGcsLoraTxPower((uint8_t)pwr);
          char c[32];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", pwr, (int)WINCH_CMD_LORA_TX_PWR);
          queueSpecialCmd(c);
        } else if (strncmp(gcsUsbBuf, "LORA_PROF:", 10) == 0) {
          int prof = constrain(atoi(gcsUsbBuf + 10), 0, 4);
          char c[32];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", prof, (int)WINCH_CMD_LORA_PROFILE);
          queueSpecialCmd(c);
          pendingGcsLoraProfileSwitch = (int8_t)prof;
          pendingGcsLoraSwitchReqMs = millis();
        } else if (strncmp(gcsUsbBuf, "WP_ABORT", 8) == 0) {
          char c[32];
          snprintf(c, sizeof(c), "CMD:0,90,%d", (int)WINCH_CMD_WP_ABORT);
          queueSpecialCmd(c);
        } else if (strncmp(gcsUsbBuf, "WP_", 3) == 0) {
          char wCmd[104];
          copyStringSafe(wCmd, sizeof(wCmd), gcsUsbBuf);
          queueSpecialCmd(wCmd);
        } else if (strncmp(gcsUsbBuf, "CPU:", 4) == 0) {
          int mhz = atoi(gcsUsbBuf + 4);
          if (mhz == 80 || mhz == 160 || mhz == 240) {
            gcsCpuMhz = (uint32_t)mhz;
            gcsManualCpuOverride = (mhz != 160);
            setCpuFrequencyMhz(gcsCpuMhz);
            Serial.printf("[GCS-PWR] CPU=%luMHz Temp=%.1fC\n", (unsigned long)gcsCpuMhz, uGcsChipTemp);
          }
        } else if (strncmp(gcsUsbBuf, "WIFI_PWR:", 9) == 0) {
          applyGcsWifiTxPower((uint8_t)constrain(atoi(gcsUsbBuf + 9), 8, 19));
          Serial.printf("[GCS-PWR] WiFi TX=%udBm\n", (unsigned int)gcsWifiTxDbm);
        } else if (strncmp(gcsUsbBuf, "PUSHPRF", 7) == 0) {
          triggerGoogleSheetsPush(true);
        } else if (strncmp(gcsUsbBuf, "PUSH", 4) == 0) {
          triggerGoogleSheetsPush(false);
        } else if (strncmp(gcsUsbBuf, "SYNC_URL:", 9) == 0) {
          const char* u = gcsUsbBuf + 9;
          if (isValidGoogleScriptUrl(u)) {
            portENTER_CRITICAL(&gcsDataMux);
            copyStringSafe(gsheetScriptUrl, sizeof(gsheetScriptUrl), u);
            portEXIT_CRITICAL(&gcsDataMux);
            saveGcsConfig();
            pendingSyncUrlToBuoy = true;
            Serial.println(F("[GCS-SYNC] Cap nhat Google URL & xep hang dong bo xuong Phao."));
          } else {
            Serial.println(F("[GCS-CFG] URL khong hop le cho SYNC_URL!"));
          }
        } else if (strncmp(gcsUsbBuf, "SYNC_URL", 8) == 0) {
          pendingSyncUrlToBuoy = true;
        } else if (strncmp(gcsUsbBuf, "DC_URL:", 7) == 0) {
          const char* dc = gcsUsbBuf + 7;
          if (dc[0] == '\0' || isValidDiscordWebhookUrl(dc)) {
            portENTER_CRITICAL(&gcsDataMux);
            copyStringSafe(discordWebhookUrl, sizeof(discordWebhookUrl), dc);
            portEXIT_CRITICAL(&gcsDataMux);
            saveGcsConfig();
            Serial.printf("[GCS-SYNC] %s Discord Webhook URL trong NVS.\n",
                          dc[0] ? "Da dong bo" : "Da xoa");
          } else {
            Serial.println(F("[GCS-CFG] URL khong hop le cho DC_URL!"));
          }
        } else if (strncmp(gcsUsbBuf, "DISCORD_TEST", 12) == 0) {
          reqPushDiscordTest = true;
          Serial.println(F("[GCS-DISCORD] Nhan lenh test Webhook qua USB Serial."));
        } else if (strncmp(gcsUsbBuf, "PING", 4) == 0) {
          pingSeqCounter++;
          lastLoraPingSentMs = now;
          char pCmd[32];
          snprintf(pCmd, sizeof(pCmd), "PING:%lu", (unsigned long)pingSeqCounter);
          queueSpecialCmd(pCmd);
        } else if (strncmp(gcsUsbBuf, "LORA_DIAG", 9) == 0) {
          printGcsLoraDiagnostics();
        } else if (strncmp(gcsUsbBuf, "VSPI_BENCH", 10) == 0) {
          printGcsVspiBench();
        } else if (strncmp(gcsUsbBuf, "ADR:", 4) == 0) {
          bool en = (atoi(gcsUsbBuf + 4) != 0);
          gcsLoraAdrEnabled = en;
          gcsAdrWeakSinceMs = 0;
          gcsAdrStrongSinceMs = 0;
          if (!gcsPrefs.isKey("lora_adr") || gcsPrefs.getBool("lora_adr", false) != en) {
            gcsPrefs.putBool("lora_adr", en);
          }
          showGcsToast(en ? "LORA ADR: BAT" : "LORA ADR: TAT", en ? C_CYAN : C_ORANGE);
          Serial.printf("[GCS-ADR] LoRa ADR -> %s\n", en ? "BAT" : "TAT");
        } else if (strncmp(gcsUsbBuf, "SIM4G_TURBO:", 12) == 0) {
          gcsSim4gTurboRequested = (atoi(gcsUsbBuf + 12) != 0);
          char c[28];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", gcsSim4gTurboRequested ? 1 : 0, (int)WINCH_CMD_SIM4G_TURBO);
          queueSpecialCmd(c);
          showGcsToast(gcsSim4gTurboRequested ? "SIM 4G TURBO: BAT" : "SIM 4G TURBO: TAT", C_MINT);
        } else if (strncmp(gcsUsbBuf, "TRILINK:", 8) == 0) {
          int md = constrain(atoi(gcsUsbBuf + 8), 0, 2);
          gcsTriLinkMode = (TriLinkMode)md;
          char c[28];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", md, (int)WINCH_CMD_WIFI_LINK_MODE);
          queueSpecialCmd(c);
          showGcsToast((md == 2) ? "TRI-LINK: LORA ONLY" : "TRI-LINK: AUTO", C_AQUA);
        } else if (strncmp(gcsUsbBuf, "DEBRIS_CLEAR", 12) == 0) {
          char c[28];
          snprintf(c, sizeof(c), "CMD:0,90,%d", (int)WINCH_CMD_REVERSE_DEBRIS);
          queueSpecialCmd(c);
          showGcsToast("USB: GO RAC CHAN VIT!", C_AMBER);
          gcsPushLog("USB: Go rac chan vit (CMD40)");
          Serial.printf("[GCS-USB] Go rac chan vit (%s)\n", c);
        } else if (strncmp(gcsUsbBuf, "BIN_MODE:", 9) == 0) {
          int bm = constrain(atoi(gcsUsbBuf + 9), 0, 2);
          gcsBinTeleModeReq = (uint8_t)bm;
          char c[28];
          snprintf(c, sizeof(c), "CMD:%d,90,%d", bm, (int)WINCH_CMD_BINARY_TELE_MODE);
          queueSpecialCmd(c);
          showGcsToast((bm == 2) ? "LORA: BINARY 86B" : ((bm == 1) ? "LORA: DUAL MODE" : "LORA: CSV MODE"), C_AQUA);
          gcsPushLog("USB: LoRa bin_mode=%d", bm);
          Serial.printf("[GCS-USB] LoRa Binary Mode -> %d (%s)\n", bm, c);
        } else if (strncmp(gcsUsbBuf, "WIFI_SCAN", 9) == 0) {
          bool pausedSta = false;
          int n = scanGcsWifiSafe(pausedSta);
          Serial.printf("\n[GCS-WIFI-SCAN] Tim thay %d mang Wi-Fi 2.4GHz:\n", n);
          for (int i = 0; i < n; i++) {
            Serial.printf("  %2d) %-28s | %d dBm | Ch:%2d | %s\n",
                          i + 1, WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i),
                          (int)WiFi.channel(i), (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? "OPEN" : "SEC");
          }
          finishGcsWifiScan(pausedSta);
          Serial.println(F("---------------------------------------------\n"));
        } else if (strncmp(gcsUsbBuf, "WIFI_INFO", 9) == 0) {
          bool staOk = (WiFi.status() == WL_CONNECTED);
          Serial.println(F("\n--- THONG TIN WI-FI TRAM BO GCS ---"));
          Serial.printf("AP : '%s' | IP AP: %s\n", GCS_WIFI_SSID, WiFi.softAPIP().toString().c_str());
          Serial.printf("STA: '%s' | Trang thai: %s | IP: %s | RSSI: %d dBm\n",
                        staWifiSsid, staOk ? "OK" : "CHUA KET NOI",
                        staOk ? WiFi.localIP().toString().c_str() : "0.0.0.0",
                        staOk ? WiFi.RSSI() : 0);
          Serial.printf("Cloud: push_ok=%lu | last_http=%d\n",
                        (unsigned long)gsheetPushCount, gsheetLastStatus);
          Serial.println(F("-------------------------------------\n"));
        } else if (strncmp(gcsUsbBuf, "WIFI_SET:", 9) == 0 || strncmp(gcsUsbBuf, "WIFI_STA:", 9) == 0) {
          const char* body = gcsUsbBuf + 9;
          const char* comma = strchr(body, ',');
          if (comma != nullptr) {
            size_t sLen = (size_t)(comma - body);
            if (sLen >= sizeof(staWifiSsid)) sLen = sizeof(staWifiSsid) - 1;
            memcpy(staWifiSsid, body, sLen);
            staWifiSsid[sLen] = '\0';
            copyStringSafe(staWifiPass, sizeof(staWifiPass), comma + 1);
          } else {
            copyStringSafe(staWifiSsid, sizeof(staWifiSsid), body);
            staWifiPass[0] = '\0';
          }
          saveGcsConfig();
          gcsWifiTransitionPause = true;
          unsigned long wStart = millis();
          while (gcsWifiBusyWithTls && (millis() - wStart < 500UL)) { esp_task_wdt_reset(); delay(5); }
          WiFi.disconnect(true);
          delay(100);
          if (strlen(staWifiSsid) > 0) {
            WiFi.mode(WIFI_AP_STA);
            WiFi.setAutoReconnect(true);
            WiFi.begin(staWifiSsid, staWifiPass);
            char wCmd[120];
            snprintf(wCmd, sizeof(wCmd), "WIFI:%s|%s", staWifiSsid, staWifiPass);
            queueSpecialCmd(wCmd);
          } else {
            WiFi.mode(WIFI_AP);
          }
          gcsWifiTransitionPause = false;
          showGcsToast("WIFI STA DA LUU", C_MINT);
          gcsPushLog("USB: WiFi STA=%s", staWifiSsid);
          Serial.printf("[GCS-WIFI] Da luu STA='%s', dang ket noi & dong bo qua LoRa!\n", staWifiSsid);
        } else if (strncmp(gcsUsbBuf, "SRV_URL:", 8) == 0) {
          const char* su = gcsUsbBuf + 8;
          bool suBad = false;
          for (size_t i = 0; su[i] != '\0'; i++) {
            unsigned char ch = (unsigned char)su[i];
            if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') { suBad = true; break; }
          }
          if (!suBad && (su[0] == '\0' || strncmp(su, "http://", 7) == 0 || strncmp(su, "https://", 8) == 0)) {
            portENTER_CRITICAL(&gcsDataMux);
            copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), su);
            portEXIT_CRITICAL(&gcsDataMux);
            saveGcsConfig();
            showGcsToast("SRV URL DA LUU", C_AQUA);
            gcsPushLog("USB: SRV_URL updated");
            Serial.printf("[GCS-SRV] Da luu cloudServerUrl=%s\n", su);
          } else {
            Serial.println(F("[GCS-CFG] SRV_URL khong hop le!"));
          }
        } else if (strncmp(gcsUsbBuf, "SRV_KEY:", 8) == 0) {
          const char* sk = gcsUsbBuf + 8;
          bool skBad = false;
          for (size_t i = 0; sk[i] != '\0'; i++) {
            unsigned char ch = (unsigned char)sk[i];
            if (ch < 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') { skBad = true; break; }
          }
          if (!skBad) {
            portENTER_CRITICAL(&gcsDataMux);
            copyStringSafe(cloudApiKey, sizeof(cloudApiKey), sk);
            portEXIT_CRITICAL(&gcsDataMux);
            saveGcsConfig();
            Serial.println(F("[GCS-SRV] Da cap nhat cloudApiKey!"));
          } else {
            Serial.println(F("[GCS-CFG] SRV_KEY chua ky tu khong hop le!"));
          }
        } else if (strncmp(gcsUsbBuf, "WIFI:", 5) == 0) {
          char wCmd[104];
          snprintf(wCmd, sizeof(wCmd), "%s", gcsUsbBuf);
          queueSpecialCmd(wCmd);
        } else if (strncmp(gcsUsbBuf, "BRIDGE_AP_ON", 12) == 0) {
          gcsWifiTransitionPause = true;
          unsigned long wStart = millis();
          while (gcsWifiBusyWithTls && (millis() - wStart < 500UL)) { esp_task_wdt_reset(); delay(5); }
          WiFi.setAutoReconnect(false);
          WiFi.disconnect(false, false);
          delay(100);
          IPAddress apIP(192, 168, 4, 1), apMask(255, 255, 255, 0);
          WiFi.mode(WIFI_AP);
          WiFi.softAPConfig(apIP, apIP, apMask);
          const char* brSsid = (strlen(staWifiSsid) > 0) ? staWifiSsid : ((strlen(DEFAULT_STA_WIFI_SSID) > 0) ? DEFAULT_STA_WIFI_SSID : GCS_WIFI_SSID);
          const char* brPass = (strlen(staWifiPass) >= 8) ? staWifiPass : DEFAULT_AP_WIFI_PASS;
          WiFi.softAP(brSsid, brPass, 1);
          gcsWifiTransitionPause = false;
          Serial.printf("[GCS-BRIDGE] Da bat AP '%s' (Ch1, IP 192.168.4.1) de khoa kenh Wi-Fi Phao USV!\n", brSsid);
        } else if (strncmp(gcsUsbBuf, "BRIDGE_AP_OFF", 13) == 0) {
          gcsWifiTransitionPause = true;
          unsigned long wStart = millis();
          while (gcsWifiBusyWithTls && (millis() - wStart < 500UL)) { esp_task_wdt_reset(); delay(5); }
          IPAddress apIP(192, 168, 4, 1), apMask(255, 255, 255, 0);
          WiFi.softAPdisconnect(false);
          WiFi.mode(WIFI_AP_STA);
          WiFi.softAPConfig(apIP, apIP, apMask);
          WiFi.softAP(GCS_WIFI_SSID, apWifiPass);
          applyGcsWifiTxPower(gcsWifiTxDbm);
          dnsServer.start(53, "*", apIP);
          WiFi.setAutoReconnect(true);
          WiFi.begin(staWifiSsid, staWifiPass);
          if (MDNS.begin(GCS_MDNS_HOST)) {
            MDNS.addService("http", "tcp", 80);
            syncArduinoOtaSecurity();
          }
          gcsWifiTransitionPause = false;
          Serial.println(F("[GCS-BRIDGE] Da khoi phuc AP ChemStation-AI-GCS & STA Mang Bao Tri!"));
        } else if (strncmp(gcsUsbBuf, "CMD:", 4) == 0) {
          int cm = 0, cr = 90, cw = 0;
          bool handledEstop = false;
          if (sscanf(gcsUsbBuf + 4, "%d,%d,%d", &cm, &cr, &cw) == 3) {
            if (cw == WINCH_CMD_EMERGENCY_STOP) {
              queueEmergencyStopNow();
              gcsPushLog("USB E-STOP KHAN CAP!");
              handledEstop = true;
            } else if (cw == WINCH_CMD_AUTO_3LVL) {
              autoModeRequested = true;
              webWinchOverride  = WINCH_CMD_AUTO_3LVL;
              webOverrideExpireMs = now + 2500UL;
            } else if (cw == WINCH_CMD_HOME || cw == 11) {
              autoModeRequested = false;
              webMotorOverride  = 0;
              webRudderOverride = 90;
              webWinchOverride  = cw;
              webOverrideExpireMs = now + 2500UL;
            } else if (cw == WINCH_CMD_SIM4G_TURBO) {
              gcsSim4gTurboRequested = (cm != 0);
            } else if (cw == WINCH_CMD_WIFI_LINK_MODE) {
              gcsTriLinkMode = (TriLinkMode)constrain(cm, 0, 2);
            } else if (cw == WINCH_CMD_BINARY_TELE_MODE) {
              gcsBinTeleModeReq = (uint8_t)constrain(cm, 0, 2);
            } else if (cw == WINCH_CMD_LIDAR_PWM) {
              gcsLidarPwmReq = (uint8_t)constrain(cm, 0, 255);
            } else if (cw == 0) {
              webMotorOverride  = constrain(cm, -255, 255);
              webRudderOverride = constrain(cr, 45, 135);
              webOverrideExpireMs = now + 2500UL;
            }
          }
          if (!handledEstop) queueSpecialCmd(gcsUsbBuf);
        } else if (strncmp(gcsUsbBuf, "VICTIM:", 7) == 0) {
          char vBuf[104];
          copyStringSafe(vBuf, sizeof(vBuf), gcsUsbBuf);
          char* star = strrchr(vBuf, '*');
          if (star != nullptr) *star = '\0';
          queueSpecialCmd(vBuf);
        }
        gcsUsbIdx = 0;
      }
    } else if (gcsUsbIdx < sizeof(gcsUsbBuf) - 1) {
      gcsUsbBuf[gcsUsbIdx++] = c;
    }
  }

  // 0. Đọc cảm biến nhiệt độ chip nội ESP32 Trạm Bờ (On-die Temperature Sensor)
  float curGcsT = temperatureRead();
  if (curGcsT > -30.0f && curGcsT < 115.0f) {
    uGcsChipTemp = (uGcsChipTemp > 1.0f) ? (uGcsChipTemp * 0.92f + curGcsT * 0.08f) : curGcsT;
  }



  // 1A. Tri-Link Tier 1: Nhan goi UDP Wi-Fi Direct 20Hz tu Phao USV (do tre ~5ms)
  if (gcsUdpStarted) {
    for (int u = 0; u < 6; u++) {
      int udpLen = gcsUdp.parsePacket();
      if (udpLen <= 0) break;
      char uRecv[300];
      int nRead = gcsUdp.read(uRecv, (int)sizeof(uRecv) - 1);
      if (nRead <= 0) continue;
      uRecv[nRead] = '\0';
      buoyWifiIp = gcsUdp.remoteIP();
      uint16_t rp = gcsUdp.remotePort();
      if (rp > 0) buoyWifiPort = rp;
      processIncomingBuoyPacket(uRecv, nRead, uRSSI, uSNR, true, now);
    }
  }

  justReceivedLoRaFlag = false;
  pollGcsLoRaRxTick();
  now = millis();

  // Giam sat Tri-Link Auto-Handover: Wi-Fi mat/yeu >1.5s -> tu dong chuyen LoRa; mat LoRa >5s -> 4G LTE
  if (gcsActiveLinkTier == LINK_WIFI_DIRECT &&
      (gcsTriLinkMode == TRILINK_LORA_ONLY || ((long)(now - lastWifiRxFromBuoyMs) > (long)TRI_LINK_WIFI_TIMEOUT_MS))) {
    gcsActiveLinkTier = LINK_LORA_RF;
    gcsHandoverCount++;
    copyStringSafe(gcsLastHandoverReason, sizeof(gcsLastHandoverReason),
                   (gcsTriLinkMode == TRILINK_LORA_ONLY) ? "FORCE_LORA" : "WIFI_TO_LORA");
    showGcsToast("LINK: CHUYEN SANG LORA!", C_AMBER);
    gcsPushLog("LINK: -> LoRa (%s)", gcsLastHandoverReason);
    Serial.printf("[GCS-TRILINK] HANDOVER WIFI_20HZ -> LORA_RF (%s)\n", gcsLastHandoverReason);
  } else if (gcsActiveLinkTier == LINK_LORA_RF && rxPacketCount > 0 && ((long)(now - lastRxFromBuoy) > (long)LORA_FALLBACK_4G_MS) &&
             ((uHwHealth & HW_OK_SIM4G) != 0 || lastGsheetTriggerMs > 0)) {
    gcsActiveLinkTier = LINK_SIM4G_LTE;
    gcsHandoverCount++;
    copyStringSafe(gcsLastHandoverReason, sizeof(gcsLastHandoverReason), "LORA_TO_4G");
    gcsPushLog("LINK: -> SIM 4G Fallback");
    Serial.println(F("[GCS-TRILINK] HANDOVER LORA_RF -> SIM4G_LTE"));
  } else if (gcsActiveLinkTier == LINK_SIM4G_LTE && ((long)(now - lastRxFromBuoy) <= (long)LORA_FALLBACK_4G_MS)) {
    gcsActiveLinkTier = LINK_LORA_RF;
    gcsHandoverCount++;
    copyStringSafe(gcsLastHandoverReason, sizeof(gcsLastHandoverReason), "4G_TO_LORA");
    gcsPushLog("LINK: 4G -> LoRa RF");
  }

#if !GCS_COMPACT_4BTN_MODE
  // 2. Xử lý nút nhấn đa năng SW7 (GPIO 13, debounce >=40ms + chờ 280ms phân biệt Single/Double Click)
  static bool sw7RawPrev = false;
  static unsigned long sw7RawChangeMs = 0;
  static bool sw7StableDown = false;
  static bool sw7PendingSingleClick = false;
  bool sw7RawDown = (digitalRead(SW7_PAGE_AUTO) == LOW);
  if (sw7RawDown != sw7RawPrev) {
    sw7RawPrev = sw7RawDown;
    sw7RawChangeMs = now;
  }
  if ((now - sw7RawChangeMs >= 40UL) && (sw7RawPrev != sw7StableDown)) {
    sw7StableDown = sw7RawPrev;
    if (sw7StableDown) {
      sw7WasPressed  = true;
      sw7LongHandled = false;
      sw7PressStart  = now;
    } else if (sw7WasPressed) {
      sw7WasPressed = false;
      if (!sw7LongHandled) {
        if (sw7PendingSingleClick && (now - sw7LastRelease < 280UL)) {
          sw7PendingSingleClick = false;
          sw7LastRelease = 0;
          speedGear = (speedGear == GEAR_ECO) ? GEAR_CRUISE : ((speedGear == GEAR_CRUISE) ? GEAR_TURBO : GEAR_ECO);
          lastUiTick = 0;
          Serial.printf("[GCS-JOY] Nhan dup SW7: Doi cap toc do L298N -> %s (%d%%)\n",
                        getSpeedGearText(), (int)(getSpeedGearScale() * 100));
        } else {
          sw7PendingSingleClick = true;
          sw7LastRelease = now;
        }
      }
    }
  }
  if (sw7StableDown && sw7WasPressed && !sw7LongHandled && (now - sw7PressStart >= 1200UL)) {
    sw7LongHandled        = true;
    sw7PendingSingleClick = false;
    autoModeRequested     = !autoModeRequested;
    lastUiTick            = 0;
    Serial.printf("[GCS-JOY] Nhan giu SW7 (>1.2s): Che do Auto do 3 tang: %s\n", autoModeRequested ? "BAT" : "TAT");
  }
  if (sw7PendingSingleClick && (now - sw7LastRelease >= 280UL)) {
    sw7PendingSingleClick = false;
    portENTER_CRITICAL(&gcsDataMux);
    currentPage = (currentPage + 1) % TOTAL_TFT_PAGES;
    int nextP = currentPage;
    portEXIT_CRITICAL(&gcsDataMux);
    drawCurrentStaticPage();
    lastUiTick = 0;
    Serial.printf("[GCS-JOY] Nhan 1 lan SW7: Chuyen sang Trang %d/%d\n", nextP + 1, TOTAL_TFT_PAGES);
  }
#endif

  // Đọc nút nhấn đỉnh Joystick 1 (GPIO < 34 dùng digital INPUT_PULLUP nội; GPIO >= 34 dùng lọc Analog 50Hz)
  auto handleJoySwClick = [&]() {
    if (currentPage == 6) {
      executeGcsMenuItem(gcsMenuIdx);
      lastUiTick = 0;
    } else if (currentPage == 7) {
      bool nextFl = false;
      portENTER_CRITICAL(&gcsDataMux);
      gcsCamFlashOn   = !gcsCamFlashOn;
      nextFl          = gcsCamFlashOn;
      gcsCamAutoFlash = false;
      reqCamCtrlVal   = nextFl ? 140 : 0;
      reqCamCtrlVar   = 1;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(nextFl ? "CAM: FLASH ON" : "CAM: FLASH OFF", nextFl ? C_AMBER : C_AQUA);
      lastUiTick = 0;
    } else {
      speedGear = (speedGear == GEAR_ECO) ? GEAR_CRUISE : ((speedGear == GEAR_CRUISE) ? GEAR_TURBO : GEAR_ECO);
      char gMsg[32];
      snprintf(gMsg, sizeof(gMsg), "TOC DO: %s (%d%%)", getSpeedGearText(), (int)(getSpeedGearScale() * 100));
      showGcsToast(gMsg, C_AQUA);
      lastUiTick = 0;
      Serial.printf("[GCS-JOY] Nhan JOY_SW (GPIO%d): Doi cap toc do L298N -> %s (%d%%)\n",
                    JOY1_SW_PIN, getSpeedGearText(), (int)(getSpeedGearScale() * 100));
    }
  };
  if (joy1SwSafe) {
#if JOY1_SW_PIN < 34
    static bool joySwRawPrev = false;
    static unsigned long joySwRawChangeMs = 0;
    static bool joySwStableDown = false;
    bool jRawDown = (digitalRead(JOY1_SW_PIN) == LOW);
    if (jRawDown != joySwRawPrev) {
      joySwRawPrev = jRawDown;
      joySwRawChangeMs = now;
    }
    if ((now - joySwRawChangeMs >= 35UL) && (joySwRawPrev != joySwStableDown)) {
      joySwStableDown = joySwRawPrev;
      if (joySwStableDown && !joySwWasPressed && (now - lastJoySwMs >= 300UL)) {
        joySwWasPressed = true;
        lastJoySwMs = now;
        handleJoySwClick();
      } else if (!joySwStableDown) {
        joySwWasPressed = false;
      }
    }
#else
    static unsigned long swLowSinceMs = 0;
    static unsigned long swHighSinceMs = 0;
    static unsigned long swFloatSinceMs = 0;
    static unsigned long swWindowStartMs = 0;
    static uint8_t swToggleCntWindow = 0;
    int jSwMv = analogReadMilliVolts(JOY1_SW_PIN);
    if (jSwMv >= 450 && jSwMv <= 2350) {
      if (swFloatSinceMs == 0) swFloatSinceMs = now;
      else if (now - swFloatSinceMs >= 45UL) {
        joy1SwSafe = false;
        joySwWasPressed = false;
        Serial.printf("[GCS-JOY] GPIO%d (JOY_SW) troi ap lung chung (%dmV) -> Tu dong khoa JOY_SW!\n", JOY1_SW_PIN, jSwMv);
      }
    } else {
      swFloatSinceMs = 0;
    }
    if (jSwMv < 250) {
      swHighSinceMs = 0;
      if (swLowSinceMs == 0) swLowSinceMs = now;
      if (!joySwWasPressed && (now - swLowSinceMs >= 35UL) && (now - lastJoySwMs >= 300UL)) {
        if (now - swWindowStartMs > 2000UL) {
          swWindowStartMs = now;
          swToggleCntWindow = 0;
        }
        swToggleCntWindow++;
        if (swToggleCntWindow >= 4) {
          joy1SwSafe = false;
          joySwWasPressed = false;
          Serial.printf("[GCS-JOY] Phat hien nhieu xung 50Hz tren GPIO%d -> Tu dong khoa JOY_SW!\n", JOY1_SW_PIN);
        } else {
          joySwWasPressed = true;
          lastJoySwMs = now;
          handleJoySwClick();
        }
      }
    } else if (jSwMv >= 2000) {
      swLowSinceMs = 0;
      if (swHighSinceMs == 0) swHighSinceMs = now;
      if (joySwWasPressed && (now - swHighSinceMs >= 35UL)) {
        joySwWasPressed = false;
      }
    }
#endif
  } else {
    static unsigned long swRecoverSinceMs = 0;
#if JOY1_SW_PIN < 34
    bool jIdleHigh = (digitalRead(JOY1_SW_PIN) == HIGH);
#else
    int jRecMv = analogReadMilliVolts(JOY1_SW_PIN);
    bool jIdleHigh = (jRecMv >= 2650);
#endif
    if (jIdleHigh) {
      if (swRecoverSinceMs == 0) swRecoverSinceMs = now;
      else if (now - swRecoverSinceMs >= 1500UL) {
        joy1SwSafe       = true;
        joySwWasPressed  = false;
        swRecoverSinceMs = 0;
        Serial.printf("[GCS-JOY] GPIO%d (JOY_SW) on dinh >=1.5s -> Tu dong mo khoa!\n", JOY1_SW_PIN);
      }
    } else {
      swRecoverSinceMs = 0;
    }
  }

#if GCS_COMPACT_4BTN_MODE
  // 2b. Đọc 4 nút nhấn duy nhất (BTN1..BTN4 trên GPIO 32, 33, 25, 26 - Active LOW, debounce 35ms)
  static unsigned long btnLastEventMs[4] = {0, 0, 0, 0};
  static bool btnRawPrev[4] = {false, false, false, false};
  static unsigned long btnRawChangeMs[4] = {0, 0, 0, 0};
  static bool btnStableDown[4] = {false, false, false, false};
  for (uint8_t i = 0; i < 4; i++) {
    bool rawDown = (digitalRead(GCS_FEAT_BTN_PINS[i]) == LOW);
    if (rawDown != btnRawPrev[i]) {
      btnRawPrev[i] = rawDown;
      btnRawChangeMs[i] = now;
    }
    if (btnBootStuck[i]) {
      if (!btnRawPrev[i] && (now - btnRawChangeMs[i] >= 35UL)) {
        btnBootStuck[i]   = false;
        btnHwSafe[i]      = true;
        btnStableDown[i]  = false;
        btnWasPressed[i]  = false;
        btnLongHandled[i] = false;
        Serial.printf("[GCS-BTN] BTN%u (G%d) da nha HIGH -> Tu dong mo khoa!\n",
                      (unsigned int)(i + 1), GCS_FEAT_BTN_PINS[i]);
      }
      continue;
    }
    if (!btnHwSafe[i]) continue;
    if ((now - btnRawChangeMs[i] >= 35UL) && (btnRawPrev[i] != btnStableDown[i])) {
      btnStableDown[i] = btnRawPrev[i];
      if (btnStableDown[i]) {
        btnWasPressed[i]   = true;
        btnPressStartMs[i] = now;
        btnLongHandled[i]  = false;
        if (i == 3) {
          // BTN4 (E-STOP): kich hoat ngay tren canh NHAN (PRESS) de dung khan cap tuc thi; giu >=1s van bat/tat Ne can
          if (now - btnLastEventMs[3] >= 50UL) {
            btnLastEventMs[3] = now;
            queueEmergencyStopNow();
            Serial.printf("[GCS-BTN] BTN4 (G%d) PRESS -> E-STOP KHAN CAP TUC THI!\n", BTN4_ESTOP_OBS);
          }
        }
      } else if (btnWasPressed[i]) {
        btnWasPressed[i] = false;
        if (i != 3 && !btnLongHandled[i] && (now - btnLastEventMs[i] >= 50UL)) {
          btnLastEventMs[i] = now;
          triggerGcsFeatureButton(i, false);
        }
      }
    }
    unsigned long holdMs = (i == 0 && currentPage == 6) ? 800UL : 1000UL;
    if (btnStableDown[i] && btnWasPressed[i] && !btnLongHandled[i] && (now - btnPressStartMs[i] >= holdMs)) {
      btnLongHandled[i] = true;
      btnLastEventMs[i] = now;
      triggerGcsFeatureButton(i, true);
    }
  }
#endif

  // 3. Hợp nhất điều khiển mạch L298N: Joystick Analog (GPIO34/35) + Web Joystick 2D (và E-STOP từ BTN4)
  int motorPWM  = 0;
  int rudderAng = 90;
  int winchCmd  = WINCH_CMD_STOP;
  activeCtrlSrc = "IDLE";

  int joyM = 0, joyR = 90, joyW = WINCH_CMD_STOP;
  bool joyActive = readHardwareJoystick(joyM, joyR, joyW);
  bool joyDriveAllowed = (currentPage != 3 && currentPage != 6 && currentPage != 7);
  if (joyActive && joyDriveAllowed) {
    motorPWM      = joyM;
    rudderAng     = joyR;
    winchCmd      = joyW;
    activeCtrlSrc = "JOY";
  }

  bool hwSwitchActive = false;
#if !GCS_COMPACT_4BTN_MODE
  float gearScale = getSpeedGearScale();
  static bool swRawPrev[6] = {false, false, false, false, false, false};
  static unsigned long swRawChangeMs[6] = {0, 0, 0, 0, 0, 0};
  static bool swStableLow[6] = {false, false, false, false, false, false};
  auto readSwSafe = [&](int idx, int pin) -> bool {
    bool rawLow = (digitalRead(pin) == LOW);
    if (rawLow != swRawPrev[idx]) {
      swRawPrev[idx] = rawLow;
      swRawChangeMs[idx] = now;
    }
    if (now - swRawChangeMs[idx] >= 35UL) {
      swStableLow[idx] = swRawPrev[idx];
    }
    bool low = swStableLow[idx];
    if (swBootStuck[idx]) {
      if (!low && !(idx == 3 && sw4DisabledConflict)) swBootStuck[idx] = false;
      return false;
    }
    return low;
  };
  bool swFwd     = readSwSafe(0, SW1_MOTOR_FWD);
  bool swRev     = readSwSafe(1, SW2_MOTOR_REV);
  bool swLeft    = readSwSafe(2, SW3_RUDDER_LEFT);
  bool swRight   = (!sw4DisabledConflict && readSwSafe(3, SW4_RUDDER_RIGHT));
  bool swWinchDn = readSwSafe(4, SW5_WINCH_DOWN);
  bool swWinchHm = readSwSafe(5, SW6_WINCH_HOME);

  if (swFwd)      { motorPWM = (int)(255 * gearScale);  hwSwitchActive = true; }
  else if (swRev) { motorPWM = -(int)(230 * gearScale); hwSwitchActive = true; }

  if (swLeft)       { rudderAng = 50;  hwSwitchActive = true; }
  else if (swRight) { rudderAng = 130; hwSwitchActive = true; }

  if (swWinchDn) {
    winchCmd = WINCH_CMD_DOWN;
    autoModeRequested = false;
    hwSwitchActive = true;
  } else if (swWinchHm) {
    winchCmd = WINCH_CMD_HOME;
    autoModeRequested = false;
    hwSwitchActive = true;
  } else if (autoModeRequested) {
    winchCmd = WINCH_CMD_AUTO_3LVL;
  }
#else
  if (autoModeRequested) {
    winchCmd = WINCH_CMD_AUTO_3LVL;
  }
#endif

  if (webOverrideExpireMs != 0 && (long)(now - webOverrideExpireMs) >= 0) {
    webOverrideExpireMs = 0;
    webMotorOverride    = 0;
    webRudderOverride   = 90;
    webWinchOverride    = 0;
  }

  static int lastTrackedWebWinch = 0;
  static uint8_t webWinchRetryCnt = 0;
  if (webWinchOverride != lastTrackedWebWinch) {
    lastTrackedWebWinch = webWinchOverride;
    webWinchRetryCnt    = 0;
  }
  bool webOverrideActive = (webOverrideExpireMs != 0 && (long)(now - webOverrideExpireMs) < 0);
  bool webWinchOneShotActive = false;
  if (webOverrideActive && webWinchOverride == WINCH_CMD_EMERGENCY_STOP) {
    motorPWM              = 0;
    rudderAng             = 90;
    winchCmd              = WINCH_CMD_EMERGENCY_STOP;
    activeCtrlSrc         = "STOP";
    webWinchOneShotActive = true;
  } else if (hwSwitchActive) {
    activeCtrlSrc = "SW";
  } else if (!(joyActive && joyDriveAllowed) && webOverrideActive) {
    motorPWM      = webMotorOverride;
    rudderAng     = webRudderOverride;
    activeCtrlSrc = "WEB";
    if (webWinchOverride != 0) {
      winchCmd = webWinchOverride;
      if (webWinchOverride >= 4) webWinchOneShotActive = true;
    }
  }

  // Khóa an toàn động cơ trên Trang 4 (3D Map), Trang 7 (Menu), Trang 8 (Cam AI) & tránh surge khi chuyển trang
  if (currentPage == 3) {
    filteredMotorPWM = 0.0f;
    if (!webOverrideActive) {
      motorPWM      = 0;
      rudderAng     = 90;
      activeCtrlSrc = "3D";
    }
  } else if (currentPage == 7) {
    filteredMotorPWM = 0.0f;
    if (joy1HardwarePresent && fabsf(joyNormX) > 0.65f) {
      static unsigned long lastCamJoyRadarMs = 0;
      if (now - lastCamJoyRadarMs >= 450UL) {
        lastCamJoyRadarMs = now;
        static const uint8_t PWM_STEPS[5] = {0, 110, 180, 225, 255};
        int curIdx = 2;
        for (int s = 0; s < 5; s++) {
          if (gcsLidarPwmReq <= PWM_STEPS[s]) { curIdx = s; break; }
        }
        if (joyNormX > 0.65f && curIdx < 4) curIdx++;
        else if (joyNormX < -0.65f && curIdx > 0) curIdx--;
        if (PWM_STEPS[curIdx] != gcsLidarPwmReq) {
          gcsLidarPwmReq = PWM_STEPS[curIdx];
          char c[28];
          snprintf(c, sizeof(c), "CMD:%u,90,%d", (unsigned int)gcsLidarPwmReq, (int)WINCH_CMD_LIDAR_PWM);
          queueSpecialCmd(c);
          char rMsg[32];
          snprintf(rMsg, sizeof(rMsg), "RADA PWM: %u (%d%%)", (unsigned int)gcsLidarPwmReq, (int)((gcsLidarPwmReq * 100) / 255));
          showGcsToast(rMsg, gcsLidarPwmReq == 0 ? C_CORAL : C_AQUA);
          lastUiTick = 0;
        }
      }
    }
    if (joy1HardwarePresent && fabsf(joyNormY) > 0.65f) {
      static unsigned long lastCamJoyYMs = 0;
      if (now - lastCamJoyYMs >= 650UL) {
        lastCamJoyYMs = now;
        if (joyNormY > 0.65f) {
          bool nextUw = false;
          portENTER_CRITICAL(&gcsDataMux);
          gcsCamUnderwater = !gcsCamUnderwater;
          nextUw           = gcsCamUnderwater;
          reqCamCtrlVal    = nextUw ? 1 : 0;
          reqCamCtrlVar    = 3;
          portEXIT_CRITICAL(&gcsDataMux);
          showGcsToast(nextUw ? "CAM: CHE DO DUOI NUOC" : "CAM: CHE DO MAT NUOC",
                       nextUw ? C_AQUA : C_MINT);
        } else {
          bool nextAf = false;
          portENTER_CRITICAL(&gcsDataMux);
          gcsCamAutoFlash = !gcsCamAutoFlash;
          nextAf          = gcsCamAutoFlash;
          reqCamCtrlVal   = nextAf ? 1 : 0;
          reqCamCtrlVar   = 2;
          portEXIT_CRITICAL(&gcsDataMux);
          showGcsToast(nextAf ? "CAM: AUTO FLASH ON" : "CAM: AUTO FLASH OFF",
                       nextAf ? C_AMBER : C_SLATE);
        }
        lastUiTick = 0;
      }
    }
    if (!webOverrideActive) {
      motorPWM      = 0;
      rudderAng     = 90;
      activeCtrlSrc = "CAM";
    }
  } else if (currentPage == 6) {
    filteredMotorPWM = 0.0f;
#if !GCS_COMPACT_4BTN_MODE
    bool navUp   = (joy1HardwarePresent && joyNormY > 0.38f) || swFwd;
    bool navDown = (joy1HardwarePresent && joyNormY < -0.38f) || swRev;
#else
    bool navUp   = (joy1HardwarePresent && joyNormY > 0.38f);
    bool navDown = (joy1HardwarePresent && joyNormY < -0.38f);
#endif
    if ((navUp || navDown) && (now - lastMenuNavMs >= 220UL)) {
      lastMenuNavMs = now;
      if (navUp) gcsMenuIdx = (gcsMenuIdx + GCS_MENU_COUNT - 1) % GCS_MENU_COUNT;
      else       gcsMenuIdx = (gcsMenuIdx + 1) % GCS_MENU_COUNT;
      if (gcsMenuIdx < gcsMenuScroll) gcsMenuScroll = gcsMenuIdx;
      if (gcsMenuIdx >= gcsMenuScroll + 7) gcsMenuScroll = gcsMenuIdx - 6;
      lastUiTick = 0;
    }
#if !GCS_COMPACT_4BTN_MODE
    if (swWinchDn && (now - lastMenuExecMs >= 350UL)) {
      lastMenuExecMs = now;
      executeGcsMenuItem(gcsMenuIdx);
      lastUiTick = 0;
    }
#endif
    if (!webOverrideActive) {
      motorPWM      = 0;
      rudderAng     = 90;
      winchCmd      = autoModeRequested ? WINCH_CMD_AUTO_3LVL : WINCH_CMD_STOP;
      activeCtrlSrc = "MENU";
    }
  }

  // 4. Phát lệnh điều khiển: ưu tiên Wi-Fi Direct 20Hz khi đang ở gần, tự giữ ấm LoRa 2.5s / dùng LoRa toàn tốc khi ra xa
  bool controlChanged = (motorPWM != prevMotorPWM) ||
                        (rudderAng != prevRudderAng) ||
                        (winchCmd != prevWinchCmd);
  bool wifiPrimaryTx = (gcsActiveLinkTier == LINK_WIFI_DIRECT) && gcsUdpStarted && (buoyWifiIp != IPAddress(0, 0, 0, 0));
  auto nextGcsWireSeq = [&]() -> uint32_t {
    gcsTxSeq++;
    if (gcsTxSeq >= 0xFFFFUL) {
      gcsTxSeq = 1;
      gcsTxEpoch++;
      gcsPrefs.putUInt("tx_epoch", gcsTxEpoch);
    }
    return ((gcsTxEpoch & 0xFFFFUL) << 16) | (gcsTxSeq & 0xFFFFUL);
  };

  auto syncLocalLoraProfileIfCmd37 = [&](const char* spCmd) {
    int cmdM = 0, cmdR = 0, cmdW = 0, nParsed = 0;
    if (strncmp(spCmd, "CMD:", 4) == 0 &&
        sscanf(spCmd + 4, "%d,%d,%d%n", &cmdM, &cmdR, &cmdW, &nParsed) == 3 &&
        spCmd[4 + nParsed] == '\0' && cmdW == WINCH_CMD_LORA_PROFILE) {
      uint8_t nextProf = (uint8_t)constrain(cmdM, 0, 4);
      if (!gcsLoraRevertActive) gcsPrevLoraProfile = gcsLoraProfile;
      if (isGcsLoRaTxActive()) {
        pendingDeferredLoraProfile = (int8_t)nextProf;
      } else {
        delay(15);
        setGcsLoraProfile(nextProf);
        pendingGcsLoraProfileSwitch = -1;
        if (gcsPrevLoraProfile != gcsLoraProfile) {
          gcsLoraRevertActive = true;
          gcsLoraSwitchAtMs   = millis();
        } else {
          gcsLoraRevertActive = false;
        }
      }
    }
  };

  if (wifiPrimaryTx) {
    if (pendingSpecialCmd[0] != '\0') {
      char spCmd[104];
      copyStringSafe(spCmd, sizeof(spCmd), pendingSpecialCmd);
      char spPkt[140];
      int spLen = snprintf(spPkt, sizeof(spPkt) - 24, "%s", spCmd);
      if (spLen > 0 && spLen < (int)sizeof(spPkt) - 24 && chemSignRfPacket(spPkt, sizeof(spPkt), nextGcsWireSeq())) {
        gcsUdp.beginPacket(buoyWifiIp, buoyWifiPort);
        gcsUdp.write((const uint8_t*)spPkt, strlen(spPkt));
        if (gcsUdp.endPacket() == 1) {
          gcsWifiTxCount++;
          txCmdCount++;
          lastWifiTxToBuoyMs = now;
          lastSpecialCmdMs = now;
          syncLocalLoraProfileIfCmd37(spCmd);
          pendingSpecialCmd[0] = '\0';
          if (specialCmdHead != specialCmdTail) {
            copyStringSafe(pendingSpecialCmd, sizeof(pendingSpecialCmd), specialCmdQ[specialCmdHead]);
            specialCmdHead = (uint8_t)((specialCmdHead + 1) % SPECIAL_CMD_Q_LEN);
          }
        }
      }
    } else if (controlChanged || webWinchOneShotActive || (now - lastWifiTxToBuoyMs >= 50UL)) {
      int thrPct = (motorPWM * 100) / 255;
      int strPct = ((rudderAng - 90) * 100) / 45;
      char joyBuf[80];
      int jLen = snprintf(joyBuf, sizeof(joyBuf) - 24, "JOY:%d,%d,%d", thrPct, strPct, winchCmd);
      if (jLen > 0 && jLen < (int)sizeof(joyBuf) - 24 &&
          chemSignRfPacket(joyBuf, sizeof(joyBuf), nextGcsWireSeq())) {
        gcsUdp.beginPacket(buoyWifiIp, buoyWifiPort);
        gcsUdp.write((const uint8_t*)joyBuf, strlen(joyBuf));
        if (gcsUdp.endPacket() == 1) {
          gcsWifiTxCount++;
          txCmdCount++;
          lastWifiTxToBuoyMs = now;
          prevMotorPWM  = motorPWM;
          prevRudderAng = rudderAng;
          prevWinchCmd  = winchCmd;
          if (webWinchOneShotActive && winchCmd == webWinchOverride) {
            webWinchOverride    = 0;
            lastTrackedWebWinch = 0;
          }
        }
      }
    }
  }

  bool hasUrgentTx = !wifiPrimaryTx && (controlChanged || webWinchOneShotActive || (pendingSpecialCmd[0] != '\0') || pendingCalibBatToBuoy || pendingSyncUrlToBuoy);
  LoraProfileDef lpTx = getLoraProfileDef(gcsLoraProfile);
  unsigned long urgentGapMs    = (lpTx.bwHz >= 500000UL) ? 80UL : ((lpTx.bwHz >= 250000UL) ? 140UL : 260UL);
  unsigned long idleGapMs      = wifiPrimaryTx ? TRI_LINK_LORA_STANDBY_MS : max(360UL, gcsExpectedTxIntervalMs * 2UL);
  unsigned long specialGuardMs = (lpTx.bwHz >= 250000UL) ? 260UL : 800UL;

  static uint8_t spCmdRetryCnt = 0, cbatRetryCnt = 0, gurlRetryCnt = 0;
  if ((!wifiPrimaryTx && pendingTdmaReply && (long)(now - tdmaReplyAtMs) >= 0) ||
      (hasUrgentTx && (now - lastTxTick >= urgentGapMs)) ||
      (now - lastTxTick >= idleGapMs)) {
    if (loraHardwareOk && gcsLoraReady && !isGcsLoRaTxActive()) {
      deselectTFT();
      selectLoRa();
      if ((sx1278ReadRegGCS(0x12) & 0x40) == 0) {
        if (pendingSpecialCmd[0] != '\0') {
          char spCmd[104];
          copyStringSafe(spCmd, sizeof(spCmd), pendingSpecialCmd);
          char spPkt[140];
          int spLen = snprintf(spPkt, sizeof(spPkt) - 24, "%s", spCmd);
          bool signedOk = (spLen > 0 && spLen < (int)sizeof(spPkt) - 24 && chemSignRfPacket(spPkt, sizeof(spPkt), nextGcsWireSeq()));
          bool sentOk = signedOk && sendGcsLoRaPacketSafe(spPkt);
          if (sentOk) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            txCmdCount++;
            lastSpecialCmdMs = now;
            spCmdRetryCnt = 0;
            Serial.printf("[GCS-TX-SPECIAL] %s\n", spPkt);

            // Đồng bộ chuyển hồ sơ LoRa 2 chiều: khớp chính xác CMD:<p>,90,37 và chỉ đổi sau khi TX_DONE
            syncLocalLoraProfileIfCmd37(spCmd);

            pendingSpecialCmd[0] = '\0';
            if (specialCmdHead != specialCmdTail) {
              copyStringSafe(pendingSpecialCmd, sizeof(pendingSpecialCmd), specialCmdQ[specialCmdHead]);
              specialCmdHead = (uint8_t)((specialCmdHead + 1) % SPECIAL_CMD_Q_LEN);
            }
          } else if (!signedOk || !isGcsLoraLbtDeferring()) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            spCmdRetryCnt++;
            if (!signedOk || spCmdRetryCnt >= 3) {
              Serial.printf("[GCS-TX-SPECIAL] Huy lenh sau %u lan thu TX: %s\n", (unsigned)spCmdRetryCnt, spCmd);
              spCmdRetryCnt = 0;
              int cmdM = 0, cmdR = 0, cmdW = 0, nParsed = 0;
              if (strncmp(spCmd, "CMD:", 4) == 0 &&
                  sscanf(spCmd + 4, "%d,%d,%d%n", &cmdM, &cmdR, &cmdW, &nParsed) == 3 &&
                  spCmd[4 + nParsed] == '\0' && cmdW == WINCH_CMD_LORA_PROFILE) {
                pendingGcsLoraProfileSwitch = -1;
              }
              pendingSpecialCmd[0] = '\0';
              if (specialCmdHead != specialCmdTail) {
                copyStringSafe(pendingSpecialCmd, sizeof(pendingSpecialCmd), specialCmdQ[specialCmdHead]);
                specialCmdHead = (uint8_t)((specialCmdHead + 1) % SPECIAL_CMD_Q_LEN);
              }
            }
          }
        } else if (pendingCalibBatToBuoy) {
          char cbatPkt[64];
          int cLen = snprintf(cbatPkt, sizeof(cbatPkt) - 24, "CBAT:%.2f", targetCalibBatVolt);
          bool signedOk = (cLen > 0 && cLen < (int)sizeof(cbatPkt) - 24 && chemSignRfPacket(cbatPkt, sizeof(cbatPkt), nextGcsWireSeq()));
          bool sentOk = signedOk && sendGcsLoRaPacketSafe(cbatPkt);
          if (sentOk) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            txCmdCount++;
            pendingCalibBatToBuoy = false;
            cbatRetryCnt = 0;
          } else if (!signedOk || !isGcsLoraLbtDeferring()) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            if (!signedOk || ++cbatRetryCnt >= 3) {
              pendingCalibBatToBuoy = false;
              cbatRetryCnt = 0;
            }
          }
        } else if (pendingSyncUrlToBuoy) {
          char gsUrlTmp[180];
          portENTER_CRITICAL(&gcsDataMux);
          copyStringSafe(gsUrlTmp, sizeof(gsUrlTmp), gsheetScriptUrl);
          portEXIT_CRITICAL(&gcsDataMux);
          char gurlPkt[230];
          int gLen = snprintf(gurlPkt, sizeof(gurlPkt) - 24, "GURL:%s", gsUrlTmp);
          bool signedOk = false;
          if (gLen > 0) {
            if (gLen >= (int)sizeof(gurlPkt) - 24) gurlPkt[sizeof(gurlPkt) - 25] = '\0';
            signedOk = chemSignRfPacket(gurlPkt, sizeof(gurlPkt), nextGcsWireSeq());
          }
          bool sentOk = signedOk && sendGcsLoRaPacketSafe(gurlPkt);
          if (sentOk) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            txCmdCount++;
            pendingSyncUrlToBuoy = false;
            gurlRetryCnt = 0;
          } else if (!signedOk || !isGcsLoraLbtDeferring()) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            if (!signedOk || ++gurlRetryCnt >= 3) {
              pendingSyncUrlToBuoy = false;
              gurlRetryCnt = 0;
            }
          }
        } else if (now - lastSpecialCmdMs >= specialGuardMs) {
          char cmdPkt[72];
          int len = snprintf(cmdPkt, sizeof(cmdPkt) - 24, "CMD:%d,%d,%d", motorPWM, rudderAng, winchCmd);
          bool signedOk = (len > 0 && len < (int)sizeof(cmdPkt) - 24 &&
                           chemSignRfPacket(cmdPkt, sizeof(cmdPkt), nextGcsWireSeq()));
          bool sentOk = signedOk && sendGcsLoRaPacketSafe(cmdPkt);
          if (sentOk) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            txCmdCount++;
            prevMotorPWM  = motorPWM;
            prevRudderAng = rudderAng;
            prevWinchCmd  = winchCmd;
            if (webWinchOneShotActive && winchCmd == webWinchOverride) {
              webWinchOverride    = 0;
              lastTrackedWebWinch = 0;
              webWinchRetryCnt    = 0;
            }
          } else if (!signedOk || !isGcsLoraLbtDeferring()) {
            pendingTdmaReply = false;
            lastTxTick       = now;
            if (webWinchOneShotActive && winchCmd == webWinchOverride) {
              if (++webWinchRetryCnt >= 3) {
                webWinchOverride    = 0;
                lastTrackedWebWinch = 0;
                webWinchRetryCnt    = 0;
              }
            }
          }
        }
      }
    }
  }

  // Tự hoàn nguyên Profile LoRa sau 10 giây nếu không nhận được telemetry hợp lệ trên profile mới
  if (gcsLoraRevertActive && (now - gcsLoraSwitchAtMs >= 10000UL)) {
    uint8_t revProf = gcsPrevLoraProfile;
    gcsLoraRevertActive = false;
    setGcsLoraProfile(revProf);
    showGcsToast("LORA REVERT PROFILE", C_ORANGE);
    Serial.printf("[GCS-LORA] Khong nhan telemetry sau 10s -> Tu dong hoan nguyen Profile #%u!\n", (unsigned int)revProf);
  }

  // Tự phục hồi LoRa nếu bus VSPI chia sẻ với TFT gây treo thanh ghi SX1278 (Fix #L5)
  checkAndRecoverGcsLoRa();

  // Tự động kích hoạt Wi-Fi Modem Sleep khi 0 máy khách kết nối AP & nhàn rỗi > 12s để giảm nhiệt ESP32
  updateGcsThermalAndWifiSleep();

  // LoRa Adaptive Data Rate (ADR): tu dong dieu chinh ho so song theo RSSI/SNR EMA
  updateGcsLoraAdr(now);

  static unsigned long lastVspiBenchMs = 0;
  if (now - lastVspiBenchMs >= 15000UL) {
    lastVspiBenchMs = now;
    printGcsVspiBench();
  }

  static unsigned long lastGcsDiagMs = 0;
  if (now - lastGcsDiagMs >= 3000UL) {
    lastGcsDiagMs = now;
    const char* tierStr = getActiveLinkTierName((uint8_t)gcsActiveLinkTier);
    Serial.printf("[GCS-DIAG] page=%d gear=%d auto=%d obs=%d rth=%d anc=%d fl=%d adr=%d prof=%u bin=%d trb=%d tft_ms=%lu tft_max=%lu lora_us=%lu rx=%lu drop=%lu rec=%lu lbt=%lu heap=%lu mheap=%lu maxblk=%lu temp=%.1f tri=%u tier=%s ho=%lu caf=%d cuw=%d midx=%d lpwm=%u eco=%d lrdy=%d brx=%lu\n",
                  currentPage, (int)speedGear, autoModeRequested ? 1 : 0,
                  gcsObsAvoidRequested ? 1 : 0, uReturnHomeActive ? 1 : 0,
                  uVirtualAnchorActive ? 1 : 0, gcsCamFlashOn ? 1 : 0,
                  gcsLoraAdrEnabled ? 1 : 0, (unsigned)gcsLoraProfile, (int)gcsBinTeleModeReq,
                  gcsSim4gTurboRequested ? 1 : 0,
                  (unsigned long)gcsTftDrawLastMs, (unsigned long)gcsTftDrawMaxMs,
                  (unsigned long)gcsLoraPollMaxUs, (unsigned long)rxPacketCount,
                  (unsigned long)gcsPktDropCount, (unsigned long)loraRecoveryCnt,
                  (unsigned long)loraLbtDeferCnt, (unsigned long)ESP.getFreeHeap(),
                  (unsigned long)esp_get_minimum_free_heap_size(),
                  (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                  uGcsChipTemp, (unsigned)gcsTriLinkMode, tierStr,
                  (unsigned long)gcsHandoverCount, gcsCamAutoFlash ? 1 : 0,
                  gcsCamUnderwater ? 1 : 0, gcsMenuIdx, (unsigned)gcsLidarPwmReq,
                  gcsSolarEcoRequested ? 1 : 0, gcsLoraReady ? 1 : 0,
                  (unsigned long)gcsBinRxCount);
  }

  // 4b. Day goi CAM_AI co CRC-8 ra cong USB Serial (<= 1Hz) cho may chu Python PC khi co khung hinh moi
  {
    static unsigned long lastCamAiEmitRxMs = 0;
    static unsigned long lastCamAiEmitMs   = 0;
    bool camValidSnap = false;
    unsigned long camRxSnap = 0;
    CamTftFrameHdr camHdrSnap;
    portENTER_CRITICAL(&gcsDataMux);
    camValidSnap = gcsCamFrameValid;
    camRxSnap    = gcsCamLastRxMs;
    camHdrSnap   = gcsCamHdr;
    portEXIT_CRITICAL(&gcsDataMux);
    if (camValidSnap && camRxSnap > 0 && camRxSnap != lastCamAiEmitRxMs && (now - lastCamAiEmitMs >= 1000UL)) {
      lastCamAiEmitRxMs = camRxSnap;
      lastCamAiEmitMs   = now;
      char camLine[72];
      int nLen = snprintf(camLine, sizeof(camLine) - 6, "CAM_AI:%u,%u,%u,%u,%u,%u,%u",
                          (unsigned)camHdrSnap.aiClass, (unsigned)camHdrSnap.algaePct,
                          (unsigned)camHdrSnap.mudPct, (unsigned)camHdrSnap.oilPct,
                          (unsigned)camHdrSnap.debrisPct, (unsigned)camHdrSnap.brightPct,
                          (unsigned)camHdrSnap.flags);
      if (nLen > 0 && nLen < (int)sizeof(camLine) - 6) {
        uint8_t c8 = calcKeyedCRC8(camLine, (size_t)nLen);
        Serial.printf("%s*%02X\n", camLine, (unsigned)c8);
      }
    }
  }

  // 5. Cập nhật TFT theo ngưỡng nhiệt độ chip nội (350ms chuẩn / 600ms >=62°C / 1000ms >=70°C)
  unsigned long uiIntervalMs = (uGcsChipTemp >= 70.0f) ? 1000UL : ((uGcsChipTemp >= 62.0f) ? 600UL : 350UL);
  if (now - lastUiTick >= uiIntervalMs) {
    lastUiTick = now;
    unsigned long tftDrawStartMs = millis();
    refreshScreenValues(motorPWM, rudderAng, winchCmd);
    uint32_t tftDrawDurMs = (uint32_t)(millis() - tftDrawStartMs);
    gcsTftDrawLastMs = tftDrawDurMs;
    if (tftDrawDurMs > gcsTftDrawMaxMs) gcsTftDrawMaxMs = tftDrawDurMs;
  }

  // Giảm tải CPU / WFI idle sleep nhẹ (2ms khi Turbo LoRa & chip mát, 6ms khi tiết kiệm nhiệt)
  if (!justReceivedLoRaFlag && !pendingTdmaReply && (now - lastTxTick > 15UL)) {
    delay((gcsLoraProfile == 0 && uGcsChipTemp < 64.0f) ? 2 : 6);
  }
}
