#include "config_pins.h"
#include "lidar_yds2md.h"
#include <WiFiUdp.h>

WiFiUDP usvUdp;
static DNSServer usvDnsServer;
static bool usvUdpStarted = false;
static bool usvWebServerStarted = false;
static bool usvDnsStarted = false;
static bool wifiDirectActive = false;
static bool usvStaJoinedGcs = false;
static volatile unsigned long lastWifiCloudServerOkMs = 0;
static unsigned long lastUdpPeerRxMs = 0;
static unsigned long lastUdpTxMs = 0;
static unsigned long usvWifiWeakSinceMs = 0;
static unsigned long usvLastGcsAutoScanMs = 0;
static uint8_t userLoraTxPower = LORA_TX_POWER_DBM;

static bool isValidCloudServerUrl(const char* u) {
  if (!u) return false;
  size_t len = strlen(u);
  if (len < 12 || len >= 180) return false;
  return (strncmp(u, "http://", 7) == 0 || strncmp(u, "https://", 8) == 0);
}

static bool buildUsvCloudIngestJson(char* outBuf, size_t maxLen);

uint8_t scanUsvI2cBusMask() {
  static const uint8_t kAddrs[8] = {0x0D, 0x10, 0x36, 0x40, 0x41, 0x48, 0x68, 0x76};
  uint8_t mask = 0;
  for (uint8_t i = 0; i < 8; i++) {
    Wire.beginTransmission(kAddrs[i]);
    if (Wire.endTransmission() == 0) {
      mask |= (uint8_t)(1U << i);
    }
  }
  return mask;
}

bool sendUsvWifiUdpRaw(const char* pkt) {
  if (!usvUdpStarted || !pkt || pkt[0] == '\0') return false;
  size_t len = strlen(pkt);
  bool sent = false;
  bool staGcsOk = (WiFi.status() == WL_CONNECTED && usvStaJoinedGcs && usvTriLinkMode != TRILINK_LORA_ONLY);
  IPAddress gwIp = WiFi.gatewayIP();
  if (staGcsOk && gwIp != IPAddress(0, 0, 0, 0)) {
    usvUdp.beginPacket(gwIp, TRI_LINK_UDP_PORT);
    usvUdp.write((const uint8_t*)pkt, len);
    if (usvUdp.endPacket() == 1) {
      usvWifiUdpTxCnt++;
      sent = true;
    }
  }
  if (lastUdpPeerRxMs != 0 && wifiDirectPeerIp != IPAddress(0, 0, 0, 0) &&
      (!staGcsOk || wifiDirectPeerIp != gwIp || wifiDirectPeerPort != TRI_LINK_UDP_PORT)) {
    usvUdp.beginPacket(wifiDirectPeerIp, wifiDirectPeerPort);
    usvUdp.write((const uint8_t*)pkt, len);
    if (usvUdp.endPacket() == 1) {
      usvWifiUdpTxCnt++;
      sent = true;
    }
  }
  return sent;
}

// =========================================================================
// 7B. DRIVER LORA SX1278 CHỐNG TREO + LBT + TỰ PHỤC HỒI (FIX #L2..#L8)
// =========================================================================
uint8_t sx1278ReadReg(uint8_t addr) {
  SPI.beginTransaction(SPISettings(LORA_SPI_FREQ_USV_HZ, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_NSS_PIN, LOW);
  delayMicroseconds(2);
  SPI.transfer(addr & 0x7F);
  uint8_t val = SPI.transfer(0x00);
  delayMicroseconds(2);
  digitalWrite(LORA_NSS_PIN, HIGH);
  SPI.endTransaction();
  return val;
}

void sx1278WriteReg(uint8_t addr, uint8_t val) {
  SPI.beginTransaction(SPISettings(LORA_SPI_FREQ_USV_HZ, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_NSS_PIN, LOW);
  delayMicroseconds(2);
  SPI.transfer(addr | 0x80);
  SPI.transfer(val);
  delayMicroseconds(2);
  digitalWrite(LORA_NSS_PIN, HIGH);
  SPI.endTransaction();
}

bool isLoraChannelBusy() {
  if (!loraReady) return false;
  // REG_MODEM_STAT (0x18): bit0=Signal detected, bit1=Signal synchronized, bit3=Header valid (tránh bit2=0x04 luôn bật ở RX Continuous)
  uint8_t st = sx1278ReadReg(0x18);
  return (st & 0x0B) != 0;
}


void applyBuoyLoraRfConfig() {
  LoraProfileDef lp = getLoraProfileDef(currentLoraProfile);
  LoRa.setGain(0);                 // Auto AGC LNA
  LoRa.setSignalBandwidth((long)lp.bwHz);
  LoRa.setSpreadingFactor(lp.sf);
  LoRa.setCodingRate4(lp.cr);
  LoRa.setSyncWord(LORA_SYNC_WORD);
  LoRa.setPreambleLength(lp.preamble);
  // Semtech SX1278 Errata 2.1: Toi uu do nhay BW 500kHz tren bang 433MHz LF, khoi phuc 0x65 khi < 500kHz
  if (lp.bwHz >= 500000UL) {
    sx1278WriteReg(0x36, 0x02);
    sx1278WriteReg(0x3A, 0x7F);
  } else {
    sx1278WriteReg(0x36, 0x03);
    sx1278WriteReg(0x3A, 0x65);
  }
  LoRa.setTxPower(currentLoraTxPower, PA_OUTPUT_PA_BOOST_PIN);
  LoRa.setOCP((currentLoraTxPower >= 18) ? 160 : 140); // Goi SAU setTxPower() de khong bi ghi de OCP=100mA!
  sx1278WriteReg(0x4D, (currentLoraTxPower >= 20) ? 0x87 : 0x84); // PA_DAC +20dBm / normal +17dBm
  uint8_t lna = sx1278ReadReg(0x0C);
  sx1278WriteReg(0x0C, (uint8_t)((lna & 0xFC) | 0x03)); // LNA Boost HF (+150% LNA current)
  uint8_t mc3 = sx1278ReadReg(0x26);
  mc3 |= 0x04; // AgcAutoOn
  if (lp.sf >= 10 && lp.bwHz <= 125000UL) mc3 |= 0x08; else mc3 &= (uint8_t)~0x08; // LowDataRateOptimize khi SF >= 10 @ 125kHz
  sx1278WriteReg(0x26, mc3);
  LoRa.enableCrc();
}

bool initLoRaRadio(bool isRecovery) {
  pinMode(LORA_NSS_PIN, OUTPUT);
  digitalWrite(LORA_NSS_PIN, HIGH);
  pinMode(LORA_RST_PIN, OUTPUT);
  digitalWrite(LORA_RST_PIN, LOW);
  delay(15);
  digitalWrite(LORA_RST_PIN, HIGH);
  delay(20);

  if (isRecovery) {
    SPI.end();
  }
  SPI.begin(LORA_SCK_PIN, LORA_MISO_PIN, LORA_MOSI_PIN, -1);
  LoRa.setSPI(SPI);
  LoRa.setSPIFrequency(LORA_SPI_FREQ_USV_HZ);
  LoRa.setPins(LORA_NSS_PIN, LORA_RST_PIN, -1); // Polling IRQ register thay vi DIO0 tranh treo ngat

  if (!LoRa.begin(LORA_FREQ_HZ)) {
    loraReady = false;
    if (isRecovery) loraRecoveryCnt++;
    Serial.println(F("[USV-LORA-ERR] Khong phat hien SX1278 (RegVersion != 0x12)!"));
    return false;
  }

  applyBuoyLoraRfConfig();
  loraTxIntervalMs = getLoraProfileDef(currentLoraProfile).txIntervalMs;
  sx1278WriteReg(0x12, 0xFF);      // Xoa sach co IRQ cu

  // Kiem tra nhanh nguon/SPI trước & sau khi bat RX Continuous (STDBY 1.6mA -> RX 12mA)
  bool stbyOk = (sx1278ReadReg(0x42) == 0x12);
  LoRa.receive();                  // Luon dua ve MODE_RX_CONTINUOUS (0x85)
  delay(5);

  int rxOk = 0;
  for (int i = 0; i < 3; i++) {
    if (sx1278ReadReg(0x42) == 0x12) rxOk++;
  }
  uint8_t rxVer = sx1278ReadReg(0x42);
  uint8_t rxOp  = sx1278ReadReg(0x01);
  if (stbyOk && (rxOk < 3 || rxVer != 0x12 || (rxOp & 0x80) == 0)) {
    loraReady = false;
    if (isRecovery) loraRecoveryCnt++;

    // Kiem tra nhanh xem chan 3.3V co bi ho mach (an nguon lau qua ESD diode SPI/RST) hay khong
    SPI.end();
    pinMode(LORA_RST_PIN, INPUT);
    pinMode(LORA_MISO_PIN, INPUT);
    pinMode(LORA_NSS_PIN, OUTPUT);
    pinMode(LORA_SCK_PIN, OUTPUT);
    pinMode(LORA_MOSI_PIN, OUTPUT);
    digitalWrite(LORA_NSS_PIN, LOW);
    digitalWrite(LORA_SCK_PIN, LOW);
    digitalWrite(LORA_MOSI_PIN, LOW);
    delay(50);
    int rstDuringLow = digitalRead(LORA_RST_PIN);
    digitalWrite(LORA_NSS_PIN, HIGH);
    pinMode(LORA_RST_PIN, OUTPUT);
    digitalWrite(LORA_RST_PIN, HIGH);
    SPI.begin(LORA_SCK_PIN, LORA_MISO_PIN, LORA_MOSI_PIN, -1);

    if (rstDuringLow == 0) {
      Serial.printf("[USV-LORA-PWR-ERR] PHAT HIEN HO MACH CHAN 3.3V (RstLow=0, Ver=0x%02X, Op=0x%02X)! SX1278 chi dang an nguon lau qua chan SPI/RST -> Kiem tra: cam dung chan 3.3V tren Ra-02 & ESP32-S3, ranh breadboard ngat giua, hoac ho moi han chan 3.3V tren de Ra-02!\n",
                    rxVer, rxOp);
    } else {
      Serial.printf("[USV-LORA-PWR-ERR] SX1278 song o STDBY (1.6mA) nhung SAP khi bat RX 12mA (Ver=0x%02X Op=0x%02X)! Kiem tra day nguon 3.3V / GND cap cho Ra-02 (hoac cap nguon Pin 12V/Buck + tu 100uF)!\n",
                    rxVer, rxOp);
    }
    return false;
  }

  loraReady = true;

  if (isRecovery) {
    loraRecoveryCnt++;
    Serial.printf("[USV-RECOVERY] Da khoi phuc LoRa SX1278 lan #%lu (SPI=%luHz, Pwr=%udBm, RX_CONTINUOUS)!\n",
                  (unsigned long)loraRecoveryCnt, (unsigned long)LORA_SPI_FREQ_USV_HZ, (unsigned int)currentLoraTxPower);
  } else {
    Serial.printf("[USV] LoRa Ra-02 (NSS=15, SCK=11, SPI=%luHz, Pwr=%udBm, OCP=%dmA) SAN SANG!\n",
                  (unsigned long)LORA_SPI_FREQ_USV_HZ, (unsigned int)currentLoraTxPower,
                  (currentLoraTxPower >= 18) ? 160 : 140);
  }
  return true;
}

enum LoraTxState : uint8_t { LORA_TX_IDLE = 0, LORA_TX_IN_FLIGHT = 1 };
static LoraTxState   loraTxState     = LORA_TX_IDLE;
static unsigned long loraTxStartMs   = 0;
static uint16_t      loraTxTimeoutMs = 800;

bool isLoraTxBusy() {
  return loraTxState == LORA_TX_IN_FLIGHT;
}

void pollLoRaTxDone() {
  if (loraTxState != LORA_TX_IN_FLIGHT) return;
  if (!loraReady) {
    loraTxState = LORA_TX_IDLE;
    return;
  }
  uint8_t irq = sx1278ReadReg(0x12);
  if (irq & 0x08) {
    sx1278WriteReg(0x12, 0x08); // Clear TX_DONE
    LoRa.receive();             // Quay lai RX_CONTINUOUS ngay lap tuc
    loraTxState   = LORA_TX_IDLE;
    loraTxOkCnt++;
    loraTxFailCnt = 0;
    lastLoraTx    = millis();
  } else if (millis() - loraTxStartMs >= loraTxTimeoutMs) {
    loraTxState = LORA_TX_IDLE;
    loraTxFailCnt++;
    LoRa.idle();
    LoRa.receive();
    lastLoraTx = millis();
    Serial.printf("[USV-LORA-WARN] TX Timeout %ums (fail=%lu)!\n",
                  (unsigned)loraTxTimeoutMs, (unsigned long)loraTxFailCnt);
  }
}

bool sendLoRaPacketSafe(const char* payload) {
  if (!loraReady || !payload || payload[0] == '\0') return false;
  if (loraTxState == LORA_TX_IN_FLIGHT) return false;

  // Khong ghi de FIFO neu dang co goi RX_DONE cho doc
  if (sx1278ReadReg(0x12) & 0x40) return false;

  // Non-blocking LBT: neu kenh dang ban thi nhuong loop thu lai sau vai ms, khong block Core 1
  if (isLoraChannelBusy()) {
    loraLbtDeferCnt++;
    return false;
  }

  if (!LoRa.beginPacket()) {
    loraTxFailCnt++;
    LoRa.receive();
    return false;
  }
  LoRa.print(payload);
  sx1278WriteReg(0x12, 0x08); // Xoa co TX_DONE truoc khi kich phat
  LoRa.endPacket(true);       // Non-blocking TX: pollLoRaTxDone() se hoan tat va quay ve RX_CONTINUOUS
  loraTxTimeoutMs = getLoraProfileDef(currentLoraProfile).txDoneTimeoutMs;
  loraTxStartMs   = millis();
  loraTxState     = LORA_TX_IN_FLIGHT;
  return true;
}

static bool sendLoRaRawBytesSafe(const uint8_t* data, size_t len) {
  if (!loraReady || !data || len == 0 || len > LORA_PACKET_MAX_LEN) return false;
  if (loraTxState == LORA_TX_IN_FLIGHT) return false;
  if (sx1278ReadReg(0x12) & 0x40) return false;
  if (isLoraChannelBusy()) {
    loraLbtDeferCnt++;
    return false;
  }
  if (!LoRa.beginPacket()) {
    loraTxFailCnt++;
    LoRa.receive();
    return false;
  }
  LoRa.write(data, len);
  sx1278WriteReg(0x12, 0x08);
  LoRa.endPacket(true);
  loraTxTimeoutMs = getLoraProfileDef(currentLoraProfile).txDoneTimeoutMs;
  loraTxStartMs   = millis();
  loraTxState     = LORA_TX_IN_FLIGHT;
  return true;
}

void printLoraDiagnostics() {
  uint8_t ver  = sx1278ReadReg(0x42);
  uint8_t op   = sx1278ReadReg(0x01);
  uint8_t sw   = sx1278ReadReg(0x39);
  uint8_t ocp  = sx1278ReadReg(0x0B);
  uint8_t pa   = sx1278ReadReg(0x09);
  uint8_t mc1  = sx1278ReadReg(0x1D);
  uint8_t mc2  = sx1278ReadReg(0x1E);
  uint8_t mc3  = sx1278ReadReg(0x26);
  uint8_t fMsb = sx1278ReadReg(0x06);
  uint8_t fMid = sx1278ReadReg(0x07);
  uint8_t fLsb = sx1278ReadReg(0x08);
  uint8_t irq  = sx1278ReadReg(0x12);
  uint8_t stat = sx1278ReadReg(0x18);
  Serial.printf("[USV-LORA-DIAG] ready=%d Ver=0x%02X(exp 0x12) Op=0x%02X Sync=0x%02X FRF=0x%02X%02X%02X OCP=0x%02X PA=0x%02X MC1=0x%02X MC2=0x%02X MC3=0x%02X IRQ=0x%02X Stat=0x%02X Pwr=%udBm | TX_OK=%lu TX_FAIL=%lu CRC_HW=%lu LBT=%lu REC=%lu\n",
                (int)loraReady, ver, op, sw, fMsb, fMid, fLsb, ocp, pa, mc1, mc2, mc3, irq, stat,
                (unsigned int)currentLoraTxPower,
                (unsigned long)loraTxOkCnt, (unsigned long)loraTxFailCnt,
                (unsigned long)loraHwCrcErrCnt, (unsigned long)loraLbtDeferCnt, (unsigned long)loraRecoveryCnt);
}

static bool isSafeAtString(const char* s) {
  if (!s) return false;
  for (size_t i = 0; s[i] != '\0'; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c == '"' || c == ';' || c == '\\') return false;
  }
  return true;
}

static bool isSafePhoneNumber(const char* s) {
  if (!s) return false;
  size_t len = strlen(s);
  if (len < 3 || len > 20) return false;
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (!((c >= '0' && c <= '9') || c == '+')) return false;
  }
  return true;
}

static void enqueueCore0Cmd(const char* cmd, bool isUsb) {
  if (!cmd || cmd[0] == '\0' || core0CmdQueue == nullptr) return;
  Core0CmdItem item;
  copyStringSafe(item.cmd, sizeof(item.cmd), cmd);
  item.isUsb = isUsb;
  xQueueSend(core0CmdQueue, &item, 0);
}

static void applyWinchMotionCmd(int winchCmd) {
  if (winchCmd == WINCH_CMD_AUTO_3LVL) {
    winchHomingLatched = false;
    if (!autoCmdLatched) {
      autoCmdLatched = true;
      startAutoProfiling();
    }
  } else if (winchCmd == WINCH_CMD_DOWN || winchCmd == WINCH_CMD_HOME) {
    autoCmdLatched = false;
    stopAutoProfiling();
    winchHomingLatched = (winchCmd == WINCH_CMD_HOME);
    if (!isReliftingFromMud) {
      driveWinch(winchCmd);
    }
  } else {
    autoCmdLatched = false;
    if (digitalRead(PIN_CT1_BOTTOM) == HIGH) {
      mudBottomLatched = false;
    }
    if (winchHomingLatched && digitalRead(PIN_CT2_TOP_HOME) == HIGH) {
      if (!isReliftingFromMud) {
        driveWinch(WINCH_CMD_HOME);
      }
    } else {
      winchHomingLatched = false;
      if (autoStage != AUTO_STAGE_OFF) {
        stopAutoProfiling();
      }
      if (!isReliftingFromMud) {
        driveWinch(WINCH_CMD_STOP);
      }
    }
  }
}

bool applyIncomingCommand(const char* rawCmd, int rssi, float snr, const char* srcTag) {
  static uint32_t lastValidLoraSeq = 0;
  static uint32_t lastValid4GSeq   = 0;
  unsigned long now = millis();
  char cmdClean[LORA_PACKET_MAX_LEN];
  copyStringSafe(cmdClean, sizeof(cmdClean), rawCmd);

  // Xác thực *CRC8 + HMAC-32 + Anti-Replay cho mọi gói từ LoRa và 4G
  bool isRfSrc = (strcmp(srcTag, "LORA") == 0 || strcmp(srcTag, "4G") == 0);
  if (isRfSrc) {
    uint32_t* seqPtr = (strcmp(srcTag, "LORA") == 0) ? &lastValidLoraSeq : &lastValid4GSeq;
    bool allowIdleBootReset = (lastCmdRxTime == 0 || (now - lastCmdRxTime) > 8000UL);
    if (!chemVerifyAndStripRfPacket(cmdClean, seqPtr, allowIdleBootReset)) {
      rfAuthFailCount++;
      if (rfAuthFailWindowStartMs == 0 || (now - rfAuthFailWindowStartMs) >= 60000UL) {
        rfAuthFailWindowStartMs = now;
        rfAuthFailWindowCnt = 1;
      } else {
        rfAuthFailWindowCnt++;
      }
      Serial.printf("[USV-SEC] RF auth fail total=%lu (60s=%lu) src=%s\n",
                    (unsigned long)rfAuthFailCount, (unsigned long)rfAuthFailWindowCnt, srcTag);
      if (rfAuthFailWindowCnt >= 5) {
        Serial.println(F("[USV-SEC-ALERT] Possible RF replay/brute-force attack detected!"));
      }
      return false;
    }
    if (strcmp(srcTag, "4G") == 0) {
      last4gCloudOkMs = now;
    }
  } else {
    char* starPtr = strrchr(cmdClean, '*');
    if (starPtr != nullptr && isxdigit((unsigned char)starPtr[1]) && isxdigit((unsigned char)starPtr[2]) && starPtr[3] == '\0') {
      size_t payloadLen = (size_t)(starPtr - cmdClean);
      uint8_t expectedCrc = calcKeyedCRC8(cmdClean, payloadLen);
      uint8_t rxCrc = (uint8_t)strtoul(starPtr + 1, nullptr, 16);
      if (expectedCrc != rxCrc) {
        Serial.printf("[USV-SEC] Tu choi goi %s sai CRC-8 (Nhan:0x%02X != Tinh:0x%02X)\n", srcTag, rxCrc, expectedCrc);
        return false;
      }
      *starPtr = '\0';
    }
    char* tildePtr = strrchr(cmdClean, '~');
    if (tildePtr != nullptr && tildePtr > cmdClean) {
      char* colonPtr = strchr(tildePtr + 1, ':');
      if (colonPtr != nullptr && colonPtr > tildePtr + 1 && strlen(colonPtr + 1) == 8) {
        bool digitsOk = true;
        for (const char* p = tildePtr + 1; p < colonPtr; p++) {
          if (!isdigit((unsigned char)*p)) { digitsOk = false; break; }
        }
        bool hexOk = true;
        for (int i = 1; i <= 8; i++) {
          if (!isxdigit((unsigned char)colonPtr[i])) { hexOk = false; break; }
        }
        if (digitsOk && hexOk) {
          uint32_t expectedMac = chemHmac32(cmdClean, (size_t)(colonPtr - cmdClean));
          char expectedHex[9], rxHex[9];
          snprintf(expectedHex, sizeof(expectedHex), "%08lX", (unsigned long)expectedMac);
          for (int i = 0; i < 8; i++) rxHex[i] = (char)toupper((unsigned char)colonPtr[1 + i]);
          rxHex[8] = '\0';
          if (!chemConstTimeEq(expectedHex, rxHex)) {
            Serial.printf("[USV-SEC] Tu choi goi %s sai HMAC-32!\n", srcTag);
            return false;
          }
          *tildePtr = '\0';
        }
      }
    }
  }

  if (strncmp(cmdClean, "PING_USV", 8) == 0) {
    lastCmdRxTime = now;
    if (strcmp(srcTag, "WIFI") == 0 && wifiDirectPeerIp != IPAddress(0, 0, 0, 0)) {
      usvUdp.beginPacket(wifiDirectPeerIp, wifiDirectPeerPort ? wifiDirectPeerPort : 4210);
      usvUdp.print("PONG");
      usvUdp.endPacket();
    }
    return true;
  }

  if (strncmp(cmdClean, "PING:", 5) == 0) {
    pendingPongId   = strtoul(cmdClean + 5, nullptr, 10);
    pendingPongRssi = rssi;
    pendingPongSnr  = snr;
    pendingPongReply = true;
    lastCmdRxTime   = now;
    Serial.printf("[USV-LORA-PING] Nhan PING id=%lu (RSSI=%d SNR=%.1f)\n", (unsigned long)pendingPongId, rssi, snr);
    return true;
  }

  if (strncmp(cmdClean, "GURL:", 5) == 0) {
    const char* newUrl = cmdClean + 5;
    if (!isSafeAtString(newUrl) || !isValidGoogleScriptUrl(newUrl)) {
      Serial.println(F("[USV-SEC] Tu choi GURL khong hop le hoac chua ky tu nguy hiem!"));
      return false;
    }
    portENTER_CRITICAL(&dataMux);
    copyStringSafe(googleScriptUrl, sizeof(googleScriptUrl), newUrl);
    reqSaveNvsUrl = true; // Fix #C12: Luu NVS o Core 1 loop
    portEXIT_CRITICAL(&dataMux);
    lastCmdRxTime = now;
    Serial.printf("[USV-GSHEETS] Da cap nhat Google Script URL moi: %s\n", googleScriptUrl);
    return true;
  }

  if (strncmp(cmdClean, "CFG:SRV=", 8) == 0) {
    const char* newUrl = cmdClean + 8;
    if (newUrl[0] != '\0' && (!isSafeAtString(newUrl) || !isValidCloudServerUrl(newUrl))) {
      Serial.println(F("[USV-SEC] Tu choi CFG:SRV khong hop le!"));
      return false;
    }
    portENTER_CRITICAL(&dataMux);
    copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), newUrl);
    reqSaveCloudCfg = true;
    portEXIT_CRITICAL(&dataMux);
    lastCmdRxTime = now;
    Serial.printf("[USV-CLOUD] Da cap nhat Cloud Server URL: %s\n", cloudServerUrl[0] ? cloudServerUrl : "(empty)");
    return true;
  }

  if (strncmp(cmdClean, "CFG:KEY=", 8) == 0) {
    const char* newKey = cmdClean + 8;
    if (newKey[0] != '\0' && !isSafeAtString(newKey)) {
      Serial.println(F("[USV-SEC] Tu choi CFG:KEY chua ky tu nguy hiem!"));
      return false;
    }
    portENTER_CRITICAL(&dataMux);
    copyStringSafe(cloudApiKey, sizeof(cloudApiKey), newKey[0] ? newKey : DEFAULT_GCS_ADMIN_TOKEN);
    reqSaveCloudCfg = true;
    portEXIT_CRITICAL(&dataMux);
    lastCmdRxTime = now;
    Serial.println(F("[USV-CLOUD] Da cap nhat Cloud API Key."));
    return true;
  }

  if (strncmp(cmdClean, "WIFI:", 5) == 0) {
    const char* payload = cmdClean + 5;
    const char* sep = strchr(payload, '|');
    char newSsid[48] = "";
    char newPass[48] = "";
    if (sep != nullptr) {
      size_t sLen = min((size_t)(sep - payload), sizeof(newSsid) - 1);
      memcpy(newSsid, payload, sLen);
      newSsid[sLen] = '\0';
      copyStringSafe(newPass, sizeof(newPass), sep + 1);
    } else {
      copyStringSafe(newSsid, sizeof(newSsid), payload);
    }
    if (strlen(newSsid) > 0) {
      portENTER_CRITICAL(&dataMux);
      copyStringSafe(usvStaSsid, sizeof(usvStaSsid), newSsid);
      copyStringSafe(usvStaPass, sizeof(usvStaPass), newPass);
      wifiOtaEnabledCfg = true;
      reqWifiOtaOn      = true;
      reqSaveNvsWifi    = true;
      portEXIT_CRITICAL(&dataMux);
      lastCmdRxTime = now;
      Serial.printf("[USV-OTA] Nhan cau hinh Wi-Fi qua LoRa: SSID='%s'\n", usvStaSsid);
    }
    return true;
  }

  if (strncmp(cmdClean, "TARE", 4) == 0) {
    tareImuAnglesNow();
    lastCmdRxTime = now;
    return true;
  }

  if (strncmp(cmdClean, "CBAT:", 5) == 0) {
    float targetBatV = strtof(cmdClean + 5, nullptr);
    if (isfinite(targetBatV) && targetBatV >= 2.0f && targetBatV <= 25.0f && lastRawBatPinV >= 0.15f) {
      float newRatio = constrain(targetBatV / lastRawBatPinV, 1.5f, 10.0f);
      portENTER_CRITICAL(&dataMux);
      batDividerRatio   = newRatio;
      valVolt3S         = targetBatV;
      reqKalmanBatReset = true; // Kalman reset được thực hiện an toàn trên Core 0
      portEXIT_CRITICAL(&dataMux);
      reqSaveNvsCalib = true; // Fix #C12
      nvsCalibrated = true;
      Serial.printf("[USV-BAT] Da hieu chuan Pin theo VOM = %.2fV (He so chia ap moi = %.4f)\n",
                    targetBatV, newRatio);
    } else {
      Serial.println("[USV-BAT] Tu choi hieu chuan: dien ap VOM ngoai dai 2..25V hoac chua doc duoc ADC Pin!");
    }
    lastCmdRxTime = now;
    return true;
  }

  if (strncmp(cmdClean, "VICTIM:", 7) == 0) {
    int conf = 85, autoDrop = 0;
    double vLat = 0.0, vLng = 0.0;
    int np = sscanf(cmdClean + 7, "%d,%lf,%lf,%d", &conf, &vLat, &vLng, &autoDrop);
    if (np >= 1) {
      conf = constrain(conf, 0, 100);
      portENTER_CRITICAL(&dataMux);
      victimAlertActive = true;
      victimFoundCount++;
      lastVictimConfPct = (uint8_t)conf;
      if (isfinite(vLat) && isfinite(vLng) && (fabs(vLat) > 0.0001 || fabs(vLng) > 0.0001)) {
        lastVictimLat = vLat;
        lastVictimLng = vLng;
      } else if (gpsFixValid) {
        lastVictimLat = gpsLat;
        lastVictimLng = gpsLng;
      }
      portEXIT_CRITICAL(&dataMux);
      triggerSirenPattern(SIREN_PAT_SOS, 90000UL, false);
      if (autoDrop != 0) {
        reqSarRescuePulse = true;
      }
      Serial.printf("[USV-SAR-VISION] Nhan dien NAN NHAN (%d%%) tai (%.6f, %.6f) -> Coi bao dong%s\n",
                    conf, lastVictimLat, lastVictimLng, autoDrop ? " + BUNG PHAO!" : "");
    }
    lastCmdRxTime = (now > 0) ? now : 1UL;
    pendingTelemetryReply = true;
    cmdReceivedAtTick = now;
    return true;
  }

  if (strncmp(cmdClean, "WP_CLEAR", 8) == 0) {
    clearGridWaypoints();
    Serial.println(F("[USV-GRID] Da xoa danh sach luoi Waypoint."));
    lastCmdRxTime = now;
    return true;
  }
  if (strncmp(cmdClean, "WP_ADD:", 7) == 0) {
    double wLat = 0.0, wLng = 0.0;
    if (sscanf(cmdClean + 7, "%lf,%lf", &wLat, &wLng) == 2 && addGridWaypoint(wLat, wLng)) {
      Serial.printf("[USV-GRID] Them diem #%u: (%.5f, %.5f)\n", (unsigned int)gridWpCount, wLat, wLng);
    }
    lastCmdRxTime = now;
    return true;
  }
  if (strncmp(cmdClean, "WP_START", 8) == 0) {
    startGridMission();
    lastCmdRxTime = now;
    return true;
  }
  if (strncmp(cmdClean, "WP_ABORT", 8) == 0) {
    abortGridMission();
    lastCmdRxTime = now;
    return true;
  }

  if (strncmp(cmdClean, "CMD:", 4) != 0) return false;

  int m = 0, r = 90, w = 0;
  if (sscanf(cmdClean + 4, "%d,%d,%d", &m, &r, &w) != 3) return false;

  triggerLedFlash(0, 45, 45, 90); // Chop Xanh Cyan bao vua nhan lenh dieu khien RX

  // Cac ma lenh "cau hinh / bao cao" KHONG duoc lam thay doi chuyen dong hien tai.
  // Chi cac lenh dieu khien that su (tien/lui, lai, toi, GOTO_HOME, STOP_ALL...) moi ap dung M/R/W.
  bool applyMotion  = true;
  bool centerRudder = false;

  // Cac ma lenh may rong duoc biet tu Tram Bo / Joystick / Web Dashboard:
  if (w == WINCH_CMD_TARE_IMU) {
    tareImuAnglesNow();
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_HEADING_HOLD_ON) {
    portENTER_CRITICAL(&dataMux);
    headingHoldActive  = true;
    targetHeadingDeg   = valHeading;
    portEXIT_CRITICAL(&dataMux);
    pidHeadingIntegral = 0.0f;
    lastPidTickMs      = 0;
    Serial.printf("[USV-AUTOPILOT] BAT Giu Huong PID tai goc %.1f do!\n", targetHeadingDeg);
    w = 0;
    applyMotion  = false;
    centerRudder = true;
  } else if (w == WINCH_CMD_HEADING_HOLD_OFF) {
    headingHoldActive  = false;
    returnHomeActive   = false;
    pidHeadingIntegral = 0.0f;
    Serial.println("[USV-AUTOPILOT] TAT Giu Huong PID.");
    w = 0;
    applyMotion  = false;
    centerRudder = true;
  } else if (w == WINCH_CMD_SET_HOME_GPS) {
    bool fixSnap = false;
    double latSnap = 0.0, lngSnap = 0.0;
    portENTER_CRITICAL(&dataMux);
    fixSnap = gpsFixValid;
    latSnap = gpsLat;
    lngSnap = gpsLng;
    if (fixSnap && (latSnap != 0.0 || lngSnap != 0.0)) {
      homeGpsLat = latSnap;
      homeGpsLng = lngSnap;
      reqSaveNvsHome = true; // Fix #C8 & #C12: luu double vao NVS tren loop
    }
    portEXIT_CRITICAL(&dataMux);
    if (fixSnap && (latSnap != 0.0 || lngSnap != 0.0)) {
      Serial.printf("[USV-GPS] Da luu diem Neo Home GPS: (%.5f, %.5f)\n", latSnap, lngSnap);
    } else {
      Serial.println("[USV-GPS] Tu choi luu Home: GPS chua co toa do hop le (khong luu 0,0)!");
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_WINCH_STOP_MANUAL) {
    winchHomingLatched = false;
    autoCmdLatched     = false;
    stopAutoProfiling();
    driveWinch(WINCH_CMD_STOP);
    Serial.println(F("[USV-WINCH] Nhan lenh dung toi thu cong (WINCH_STOP_MANUAL)."));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SET_HEADING) {
    if (m >= 0 && m <= 359) {
      headingHoldActive  = true;
      targetHeadingDeg   = (float)m;
      pidHeadingIntegral = 0.0f;
      lastPidTickMs      = 0;
      Serial.printf("[USV-AUTOPILOT] Dat huong muc tieu = %d do.\n", m);
    }
    m = 0;
    w = 0;
    applyMotion  = false;
    centerRudder = true;
  } else if (w == WINCH_CMD_GOTO_HOME) {
    if (homeGpsLat != 0.0 || homeGpsLng != 0.0) {
      stopAutoProfiling();
      returnHomeActive = true;
      headingHoldActive = true;
      pidHeadingIntegral = 0.0f;
      lastPidTickMs = 0;
      cmdMotor = RETURN_HOME_MOTOR_PWM;
      m = RETURN_HOME_MOTOR_PWM;
      Serial.printf("[USV-HOME] Bat dau tu hanh ve Home (%.5f, %.5f)...\n", homeGpsLat, homeGpsLng);
    } else {
      returnHomeActive = false;
      m = 0;
      Serial.println("[USV-HOME] Tu choi GOTO_HOME: chua luu Home GPS!");
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_STOP_ALL) {
    headingHoldActive = false;
    returnHomeActive  = false;
    virtualAnchorActive = false; // Dung ca Neo Ao, neu khong DP se tu chay lai ngay
    autoCmdLatched    = false;
    winchHomingLatched = false;
    stopAutoProfiling();
    cleanState  = CLEAN_IDLE;
    sampleState = SAMPLE_IDLE;
    if (PIN_CLEAN_PUMP >= 0)  digitalWrite(PIN_CLEAN_PUMP, LOW);
    if (PIN_SAMPLE_PUMP >= 0) digitalWrite(PIN_SAMPLE_PUMP, LOW);
    stopSirenPattern();
    abortGridMission();
    m = 0;
    r = 90;
    w = 0;
    curMotor = 0;
    cmdMotor = 0;
    driveMotor(0);
    driveWinch(WINCH_CMD_STOP);
    applyMotion = false;
    Serial.println("[USV-STOP] DA DUNG TOAN BO: dong co, toi, coi hu, bom, autopilot va auto 3 tang.");
  } else if (w == WINCH_CMD_REPORT_STATUS) {
    // Chi gui telemetry ngay, tuyet doi khong dong vao dong co/banh lai/toi.
    pendingTelemetryReply = true;
    cmdReceivedAtTick     = now;
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_EMERGENCY_STOP) {
    headingHoldActive = false;
    returnHomeActive  = false;
    virtualAnchorActive = false; // Phanh khan cap phai huy ca Neo Ao
    autoCmdLatched    = false;
    stopAutoProfiling();
    cleanState  = CLEAN_IDLE;
    sampleState = SAMPLE_IDLE;
    if (PIN_CLEAN_PUMP >= 0)  digitalWrite(PIN_CLEAN_PUMP, LOW);
    if (PIN_SAMPLE_PUMP >= 0) digitalWrite(PIN_SAMPLE_PUMP, LOW);
    m = 0;
    r = 90;
    curMotor = 0;
    cmdMotor = 0;
    driveMotor(0);
#if USE_DUAL_MOTOR_L298N == 0
    rudderServo.write(90);
#endif
    winchHomingLatched = true;
    driveWinch(WINCH_CMD_HOME); // Tang thu long cam bien ve Home an toan!
    w = 0;
    applyMotion = false;
    Serial.println("[USV-EMERG] KICH HOAT PHANH KHAN CAP & THU LONG VE HOME!");
  } else if (w == WINCH_CMD_INCH_DOWN) {
    winchHomingLatched = false;
    autoCmdLatched = false;
    stopAutoProfiling();
    if (!isReliftingFromMud && digitalRead(PIN_CT1_BOTTOM) == HIGH) {
      driveWinch(WINCH_CMD_DOWN);
      unsigned long until = now + 900UL;
      winchInchUntilMs = (until == 0) ? 1UL : until; // Ha dung 900ms (~10cm)
      Serial.println("[USV-WINCH] Ha toi tung nac 10cm...");
    }
    w = 0;
    applyMotion = false; // Lenh nac toi KHONG duoc dong vao dong co/banh lai
  } else if (w == WINCH_CMD_INCH_UP) {
    winchHomingLatched = false;
    autoCmdLatched = false;
    stopAutoProfiling();
    if (digitalRead(PIN_CT2_TOP_HOME) == HIGH) {
      driveWinch(WINCH_CMD_HOME);
      unsigned long until = now + 900UL;
      winchInchUntilMs = (until == 0) ? 1UL : until; // Thu dung 900ms (~10cm)
      Serial.println("[USV-WINCH] Thu toi tung nac 10cm...");
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_VIRTUAL_ANCHOR_ON) {
    bool fixSnap = false;
    double latSnap = 0.0, lngSnap = 0.0;
    portENTER_CRITICAL(&dataMux);
    fixSnap = gpsFixValid;
    latSnap = gpsLat;
    lngSnap = gpsLng;
    portEXIT_CRITICAL(&dataMux);
    if (fixSnap && (latSnap != 0.0 || lngSnap != 0.0)) {
      virtualAnchorLat = latSnap;
      virtualAnchorLng = lngSnap;
      virtualAnchorActive = true;
      Serial.printf("[USV-ANCHOR] KICH HOAT NEO AO tai (%.5f, %.5f)!\n", virtualAnchorLat, virtualAnchorLng);
    } else {
      Serial.println("[USV-ANCHOR] Tu choi Neo Ao: Chua co toa do GPS fix!");
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_VIRTUAL_ANCHOR_OFF) {
    virtualAnchorActive = false;
    curMotor = 0;
    cmdMotor = 0;
    driveMotor(0);   // Neo Ao truoc do co the dang day thuyen -> phai dung dong co
    headingHoldActive = false;
#if USE_DUAL_MOTOR_L298N == 0
    rudderServo.write(90);
#endif
    Serial.println("[USV-ANCHOR] TAT Che do Neo Ao & Tra lai banh lai ve 90 do.");
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_TAKE_SAMPLE) {
    sampleBottleIdx   = (uint8_t)constrain(m > 0 ? m : (sampleBottleIdx + 1), 1, 8);
    sampleState       = SAMPLE_FLUSH_PIPE;
    sampleStepStartMs = now;
    if (PIN_SAMPLE_PUMP >= 0) {
      Serial.printf("[USV-SAMPLE] Bat dau quy trinh lay mau nuoc chai #%u tai do sau %.2fm (5s trang ong + 15s bom)...\n",
                    (unsigned int)sampleBottleIdx, winchDepthM);
    } else {
      Serial.printf("[USV-SAMPLE] Bat dau quy trinh lay mau mem chai #%u tai do sau %.2fm (chua gan relay bom).\n",
                    (unsigned int)sampleBottleIdx, winchDepthM);
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_CLEAN_SENSOR) {
    cleanState       = CLEAN_WASH_PUMP;
    cleanStepStartMs = now;
    if (PIN_CLEAN_PUMP >= 0) {
      Serial.println("[USV-CLEAN] Bat dau quy trinh suc rua dau do tu dong 30s (10s rua + 10s khi + 10s on dinh)...");
    } else {
      Serial.println("[USV-CLEAN] Bat dau quy trinh suc rua mem 30s cho on dinh dien cuc (chua gan relay bom)...");
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_CALIB_PH_2PT) {
    // 3-Point Piecewise Linear pH Calibration:
    // Neutral: m in {7, 686, 700} | Acid: m in {4, 400, 401} | Alkaline: m in {9, 918, 920}
    if (!phValid || lastRawPhVolt <= 0.2f) {
      Serial.println(F("[USV-CAL] Tu choi hieu chuan pH 3 diem: cam bien pH chua san sang!"));
    } else if (m == 7 || m == 686 || m == 700) {
      float targetPh = (m == 700) ? 7.00f : 6.86f;
      phRefVolt7 = lastRawPhVolt;
      phRefNeutralVal = targetPh;
      phCalibOffset = 0.0f;
      phCalMv686 = lastRawPhVolt * 1000.0f;
      phCalTempC = ds18b20Valid ? valTemp : 25.0f;
      nvsPrefs.putFloat("ph_v7", phRefVolt7);
      nvsPrefs.putFloat("ph_nval", phRefNeutralVal);
      nvsPrefs.putFloat("ph_mv686", phCalMv686);
      nvsPrefs.putFloat("ph_cal_t", phCalTempC);
      if (phCalMv401 > 100.0f && phCalMv686 > 100.0f && phCalMv918 > 100.0f) ph3PtCalReady = true;
      if (phRefVolt7Init <= 0.1f) {
        phRefVolt7Init = phRefVolt7;
        nvsPrefs.putFloat("ph_v7_0", phRefVolt7Init);
        phDriftMv = 0.0f;
        phDriftWarning = false;
      } else {
        phDriftMv = fabsf(lastRawPhVolt - phRefVolt7Init) * 1000.0f;
        phDriftWarning = (phDriftMv > 45.0f);
        Serial.printf("[USV-PH-DRIFT] V7=%.3fV Init=%.3fV Drift=%.1fmV (%s)\n",
                      phRefVolt7, phRefVolt7Init, phDriftMv, phDriftWarning ? "WARN" : "OK");
      }
      reqSaveNvsCalib = true;
      Serial.printf("[USV-CAL] Da luu diem chuan trung tinh pH %.2f tai V=%.3fV\n", targetPh, phRefVolt7);
    } else if (m == 4 || m == 400 || m == 401) {
      float targetPh = (m == 400) ? 4.00f : 4.01f;
      float dPh = fabsf(phRefNeutralVal - targetPh);
      if (lastRawPhVolt > phRefVolt7 + 0.05f && dPh > 0.5f) {
        phSlopeVPerUnit = constrain((lastRawPhVolt - phRefVolt7) / dPh, 0.10f, 0.30f);
        phCalMv401 = lastRawPhVolt * 1000.0f;
        phCalTempC = ds18b20Valid ? valTemp : 25.0f;
        nvsPrefs.putFloat("ph_slp", phSlopeVPerUnit);
        nvsPrefs.putFloat("ph_mv401", phCalMv401);
        nvsPrefs.putFloat("ph_cal_t", phCalTempC);
        if (phCalMv401 > 100.0f && phCalMv686 > 100.0f && phCalMv918 > 100.0f) ph3PtCalReady = true;
        if (phSlopeInit <= 0.05f) {
          phSlopeInit = phSlopeVPerUnit;
          nvsPrefs.putFloat("ph_slp_0", phSlopeInit);
        } else {
          float eff = (phSlopeVPerUnit / phSlopeInit) * 100.0f;
          phDriftWarning = phDriftWarning || (eff < 80.0f);
          Serial.printf("[USV-PH-DRIFT] AcidSlope=%.4f Init=%.4f Eff=%.1f%% (%s)\n",
                        phSlopeVPerUnit, phSlopeInit, eff, (eff < 80.0f) ? "WARN" : "OK");
        }
        reqSaveNvsCalib = true;
        Serial.printf("[USV-CAL] Da hieu chuan pH axit %.2f: AcidSlope=%.4f V/pH\n", targetPh, phSlopeVPerUnit);
      } else {
        Serial.printf("[USV-CAL] Tu choi hieu chuan pH %.2f: Sai cuc tinh hoac lech ap qua nho (V=%.3fV, V7=%.3fV)!\n",
                      targetPh, lastRawPhVolt, phRefVolt7);
      }
    } else if (m == 9 || m == 918 || m == 920) {
      float targetPh = (m == 920) ? 9.20f : 9.18f;
      float dPh = fabsf(targetPh - phRefNeutralVal);
      if (phRefVolt7 > lastRawPhVolt + 0.05f && dPh > 0.5f) {
        phSlopeAlk = constrain((phRefVolt7 - lastRawPhVolt) / dPh, 0.10f, 0.30f);
        phCalMv918 = lastRawPhVolt * 1000.0f;
        phCalTempC = ds18b20Valid ? valTemp : 25.0f;
        nvsPrefs.putFloat("ph_slp_a", phSlopeAlk);
        nvsPrefs.putFloat("ph_mv918", phCalMv918);
        nvsPrefs.putFloat("ph_cal_t", phCalTempC);
        if (phCalMv401 > 100.0f && phCalMv686 > 100.0f && phCalMv918 > 100.0f) ph3PtCalReady = true;
        reqSaveNvsCalib = true;
        Serial.printf("[USV-CAL] Da hieu chuan pH kiem %.2f: AlkSlope=%.4f V/pH\n", targetPh, phSlopeAlk);
      } else {
        Serial.printf("[USV-CAL] Tu choi hieu chuan pH %.2f: Sai cuc tinh hoac lech ap qua nho (V=%.3fV, V7=%.3fV)!\n",
                      targetPh, lastRawPhVolt, phRefVolt7);
      }
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SET_DP_RADIUS) {
    // m = bán kính tính bằng dm (ví dụ 15 -> 1.5m, từ 5..100 -> 0.5m..10.0m)
    float radM = constrain((float)m * 0.1f, 0.5f, 10.0f);
    dpSafeRadiusM     = radM;
    dpActivateRadiusM = radM + 1.0f;
    Serial.printf("[USV-ANCHOR] Cap nhat ban kinh Neo Ao DP: safe=%.1fm, activate=%.1fm\n",
                  dpSafeRadiusM, dpActivateRadiusM);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SET_TX_INTERVAL) {
    loraTxIntervalMs = (unsigned long)constrain(m, 100, 5000);
    Serial.printf("[USV-LORA] Cap nhat chu ky phat Telemetry: %lu ms\n", loraTxIntervalMs);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_OBSTACLE_AVOID_ON) {
    obstacleAvoidEnabled = true;
    reqSaveNvsCalib = true;
    Serial.println(F("[USV-OBS] DA BAT che do tu dong ne vat can (Sonar/ToF)!"));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_OBSTACLE_AVOID_OFF) {
    obstacleAvoidEnabled = false;
    obsState = OBS_CLEAR;
    obstacleWarnActive = false;
    obstacleStopActive = false;
    reqSaveNvsCalib = true;
    Serial.println(F("[USV-OBS] DA TAT che do tu dong ne vat can."));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SIREN_OFF) {
    stopSirenPattern();
    Serial.println(F("[USV-SIREN] Da tat coi hu tu xa."));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SIREN_PATTERN) {
    if (m == 98) {
      sirenAutoEventsEnabled = false;
      Serial.println(F("[USV-SIREN] CHE DO IM LANG (Stealth Mode): Tat am bao su kien tu dong."));
    } else if (m == 99) {
      sirenAutoEventsEnabled = true;
      triggerSirenPattern(SIREN_PAT_ACK, 0, true);
      Serial.println(F("[USV-SIREN] DA BAT lai am bao su kien tu dong."));
    } else {
      uint8_t pat = (uint8_t)constrain(m, 0, (int)SIREN_PAT_LOST_LINK);
      triggerSirenPattern(pat, 0, false);
      Serial.printf("[USV-SIREN] Kich hoat kich ban coi #%u\n", (unsigned int)pat);
    }
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_LORA_TX_PWR) {
    userLoraTxPower = (uint8_t)constrain(m, 10, 20);
    currentLoraTxPower = userLoraTxPower;
    if (loraReady) {
      applyBuoyLoraRfConfig();
      LoRa.receive();
    }
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-LORA-PWR] Da chinh cong suat phat TX = %u dBm!\n", (unsigned int)currentLoraTxPower);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_WP_ABORT) {
    abortGridMission();
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_LORA_PROFILE) {
    currentLoraProfile = (uint8_t)constrain(m, 0, 4);
    LoraProfileDef lp = getLoraProfileDef(currentLoraProfile);
    loraTxIntervalMs = lp.txIntervalMs;
    if (loraReady) {
      applyBuoyLoraRfConfig();
      LoRa.receive();
    }
    reqSaveNvsCalib = true;
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-LORA-PROF] Profile #%u -> SF%u CR4/%u BW=%lukHz Pre%u Int=%lums\n",
                  (unsigned)currentLoraProfile, (unsigned)lp.sf, (unsigned)lp.cr,
                  (unsigned long)(lp.bwHz / 1000UL), (unsigned)lp.preamble, (unsigned long)loraTxIntervalMs);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SIM4G_TURBO) {
    sim4gTurboEnabled = (m != 0);
    nvsPrefs.putBool("sim4g_trb", sim4gTurboEnabled);
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-TRILINK] SIM 4G LTE Turbo Parallel -> %s\n", sim4gTurboEnabled ? "BAT" : "TAT");
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_WIFI_LINK_MODE) {
    usvTriLinkMode = (TriLinkMode)constrain(m, 0, 2);
    nvsPrefs.putUChar("trilink_m", (uint8_t)usvTriLinkMode);
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-TRILINK] Che do Tri-Link -> %u (%s)\n", (unsigned)usvTriLinkMode,
                  (usvTriLinkMode == TRILINK_LORA_ONLY) ? "LORA_ONLY" :
                  ((usvTriLinkMode == TRILINK_WIFI_PREF) ? "WIFI_PREF" : "AUTO"));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_LORA_PING) {
    pendingPongId    = (unsigned long)max(0, m);
    pendingPongRssi  = rssi;
    pendingPongSnr   = snr;
    pendingPongReply = true;
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SET_BAT_CELLS) {
    forcedBatteryCells = (uint8_t)constrain(m, 0, 4);
    reqSaveNvsCalib = true;
    Serial.printf("[USV-BAT] Dat che do nhan dien cell Pin: %s\n",
                  forcedBatteryCells == 0 ? "TU DONG (1S-4S)" : (String(forcedBatteryCells) + "S").c_str());
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SET_SOLAR_ECO) {
    solarEcoMode = (m != 0);
    reqSaveNvsCalib = true;
    Serial.printf("[USV-POWER] Che do tiet kiem Solar Eco: %s\n", solarEcoMode ? "BAT (Max 125 PWM)" : "TAT");
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_WIFI_OTA_ON) {
    wifiOtaEnabledCfg = true;
    reqWifiOtaOn = true;
    reqSaveNvsWifi = true;
    Serial.println(F("[USV-OTA] Nhan lenh LoRa -> BAT Wi-Fi OTA..."));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_WIFI_OTA_OFF) {
    wifiOtaEnabledCfg = false;
    reqWifiOtaOff = true;
    reqSaveNvsWifi = true;
    Serial.println(F("[USV-OTA] Nhan lenh LoRa -> TAT Wi-Fi OTA tiet kiem pin..."));
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_SET_MAG_MOUNT) {
    if (m == 10) {
      magInvertDir = !magInvertDir;
    } else if (m == 11 || m == 12) {
      magInvertDir = (m == 12);
    } else {
      magMountMode = (uint8_t)constrain(m, 0, 4);
    }
    headingFilterInit = false;
    reqSaveNvsCalib = true;
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-COMPASS] La ban GY-271 Mode=%u (%s) | Invert=%d\n",
                  (unsigned)magMountMode,
                  magMountMode == 0 ? "NAM NGANG" : "DAT DOC", (int)magInvertDir);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_MAG_ALIGN_NORTH) {
    magYawOffsetDeg = wrapAngle180(-lastRawMagAzimDeg);
    headingFilterInit = false;
    reqSaveNvsCalib = true;
    Serial.printf("[USV-COMPASS] Da chuan huong Bac 0 deg theo Mui Phao (YawOffset=%.1f deg)!\n", magYawOffsetDeg);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_CAL_MAG_SPIN) {
    startCompassSpinCalib(12000UL);
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_REVERSE_DEBRIS) {
    startReverseDebrisClear();
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_BINARY_TELE_MODE) {
    usvBinaryTeleMode = (uint8_t)constrain(m, 0, 2);
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-LORA] Che do Telemetry: %u (0=CSV, 1=Dual CSV+Binary, 2=Binary 86B)\n",
                  (unsigned int)usvBinaryTeleMode);
    w = 0;
    applyMotion = false;
  } else if (w == WINCH_CMD_LIDAR_PWM) {
    uint8_t newPwm = (uint8_t)constrain(m, 0, 255);
    setYds2mdPwm(newPwm);
    nvsPrefs.putUChar("ldr_pwm", newPwm);
    triggerSirenPattern(SIREN_PAT_ACK, 0, true);
    Serial.printf("[USV-LIDAR] Doi toc do quay Radar PWM=%u (luu NVS)!\n", (unsigned int)newPwm);
    w = 0;
    applyMotion = false;
  }

  lastCmdRxTime = now;

  int prevM = cmdMotor, prevR = cmdRudder, prevW = cmdWinch;
  bool motionChanged = false;

  if (applyMotion) {
    // Người lái chủ động bẻ lái/ga bằng tay -> hủy Neo Ảo để không bị DP giành quyền.
    if (virtualAnchorActive && (m != 0 || abs(r - 90) > 8)) {
      virtualAnchorActive = false;
      Serial.println("[USV-ANCHOR] Nhan lenh lai tay -> TU DONG TAT Neo Ao.");
    }
    // Người lái can thiệp tay -> hủy Neo Ảo, RTH, hoặc Grid; giữ Heading Hold độc lập khi chỉ đẩy ga thẳng
    if (returnHomeActive && (m != 0 || abs(r - 90) > 8)) {
      returnHomeActive  = false;
      headingHoldActive = false;
      Serial.println("[USV-OVR] Nhan lenh lai tay -> CAN THIEP KHAN CAP: Tu dong huy Return-To-Home!");
    }
    if (headingHoldActive && abs(r - 90) > 8) {
      headingHoldActive = false;
      Serial.println("[USV-OVR] Be lai tay -> Tu dong tat Giu Huong PID!");
    }
    if (gridMissionActive && (m != 0 || abs(r - 90) > 8)) {
      abortGridMission();
    }
    // Không cho gói heartbeat rỗng CMD:0,90,0 từ Trạm Bờ xóa lực đẩy của Autopilot RTH/DP/Grid hay ghi đè né vật cản
    if (obsState >= OBS_WARN_SLOW) {
      if (!returnHomeActive && !virtualAnchorActive && !gridMissionActive) {
        cmdMotor = constrain(m, -255, 255);
      }
    } else if ((returnHomeActive || virtualAnchorActive || gridMissionActive) && m == 0 && abs(r - 90) <= 8) {
      cmdRudder = 90;
    } else {
      cmdMotor  = constrain(m, -255, 255);
      cmdRudder = constrain(r, 45, 135);
      lastWifiJoyMs = 0;
    }
    cmdWinch  = constrain(w, 0, 3);
    motionChanged = (cmdMotor != prevM) || (cmdRudder != prevR) || (cmdWinch != prevW);

    if (obsState < OBS_WARN_SLOW && (!headingHoldActive || abs(cmdRudder - 90) > 8)) {
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(cmdMotor, cmdRudder);
#else
      rudderServo.write(cmdRudder);
#endif
    }

    applyWinchMotionCmd(cmdWinch);
  } else if (centerRudder) {
    if (obsState < OBS_WARN_SLOW) {
      cmdRudder = 90;
#if USE_DUAL_MOTOR_L298N
      applyDifferentialCommand(cmdMotor, cmdRudder);
#else
      rudderServo.write(90);
#endif
    }
    motionChanged = (cmdRudder != prevR);
  }

  // Chi yeu cau gui Telemetry som khi lenh thuc su thay doi (tranh bao Ping-Pong khi giu tay trang CMD:0,90,0)
  if (motionChanged || !applyMotion) {
    pendingTelemetryReply = true;
    cmdReceivedAtTick     = now;
  }
  if (applyMotion) {
    Serial.printf("[USV-RX %s] Nhan lenh CMD: M=%d, R=%d, W=%d (RSSI=%ddBm, SNR=%.1fdB)\n",
                  srcTag, cmdMotor, cmdRudder, cmdWinch, rssi, snr);
  } else {
    Serial.printf("[USV-RX %s] Nhan lenh dac biet (W=%d) - KHONG doi chuyen dong (M=%d, R=%d, W=%d)\n",
                  srcTag, w, cmdMotor, cmdRudder, cmdWinch);
  }
  return true;
}

// =========================================================================
// 8. GỬI TELEMETRY LORA (45 TRƯỜNG DỮ LIỆU KHKT + CRC-8) & 4G DUAL-LINK
// =========================================================================
static size_t buildUsvTelemetryPacket(char* txBuf, size_t bufSize, bool advanceSeq = true) {
  if (!txBuf || bufSize < 16) return 0;

  int ct1Mud  = mudBottomLatched ? 1 : 0;
  int ct2Home = (digitalRead(PIN_CT2_TOP_HOME) == LOW || winchDepthM <= 0.02f) ? 1 : 0;
  if (advanceSeq) usvTxSeq++;

  float ph, tds, ntu, temp, amp, bat, roll, pitch, hdg, doVal, mpuT, ecVal, depthM;
  float solV, bstV, solW, sAmp;
  float distF, distL, distR;
  bool dfValid, dlValid, drValid;
  uint8_t pwrSt;
  double lat, lng;
  uint8_t alerts;
  uint16_t f2;
  uint16_t hwMask;
  int wqi;
  uint8_t sats;
  float spdKmph, altM, homeDist, tgtHdg;

  portENTER_CRITICAL(&dataMux);
  ph     = valPH;
  tds    = valTDS;
  ntu    = valNTU;
  temp   = valTemp;
  amp    = valAmp;
  bat    = valVolt3S;
  roll   = valRoll;
  pitch  = valPitch;
  hdg    = valHeading;
  lat    = gpsLat;
  lng    = gpsLng;
  doVal  = valDO;
  hwMask = hwHealthMask;
  alerts = systemAlertFlags;
  f2     = flags2;
  wqi    = valWQI;
  mpuT   = valMpuTemp;
  ecVal  = valEC;
  depthM = winchDepthM;
  float s3ChipT = valS3ChipTemp;
  distF  = distFrontValid ? valDistFrontCm : 0.0f;
  distL  = distLeftValid  ? valDistLeftCm  : 0.0f;
  distR  = distRightValid ? valDistRightCm : 0.0f;
  solV   = valSolarVolt;
  bstV   = valBoostVolt;
  solW   = valSolarWatt;
  sAmp   = valSignedAmp;
  pwrSt  = powerSystemState;
  portEXIT_CRITICAL(&dataMux);

  sats     = gpsSats;
  spdKmph  = gpsSpeedKmph;
  altM     = gpsAltM;
  homeDist = homeDistanceM;
  tgtHdg   = targetHeadingDeg;

  uint16_t phMv  = diagPH.mv;
  uint16_t tdsMv = diagTDS.mv;
  uint16_t ntuMv = diagNTU.mv;
  uint16_t acsMv = diagACS.mv;
  uint16_t batMv = diagBAT.mv;
  uint16_t s3HeapKb = (uint16_t)(ESP.getFreeHeap() / 1024UL);
  uint16_t bFlags = (wifiOtaActive ? USV_BFLAG_WIFI_OTA_ON : 0U) |
                    (obstacleAvoidEnabled ? USV_BFLAG_OBS_AVOID : 0U) |
                    (solarEcoMode ? USV_BFLAG_SOLAR_ECO : 0U) |
                    (leakAlertActive ? USV_BFLAG_LEAK_ALERT : 0U) |
                    (camCutoffActive ? USV_BFLAG_CAM_CUTOFF : 0U) |
                    (gridMissionActive ? USV_BFLAG_GRID_ACTIVE : 0U) |
                    (hasBlackboxRecords() ? USV_BFLAG_BLACKBOX_PENDING : 0U) |
                    (hasADS1115 ? USV_BFLAG_ADS1115_ACTIVE : 0U) |
                    ((uint16_t)constrain(abs(curMotor), 0, 255) << 8);

  int len = snprintf(
    txBuf, bufSize - 5,
    "USV:%.2f,%.0f,%.0f,%.1f,%.2f,%.2f,%.1f,%d,%d,%.1f,%.0f,%.5f,%.5f,%d,%u,%lu,%.2f,%u,%d,%.1f,%.0f,%.2f,%u,%.1f,%u,%.2f,%.1f,%.1f,%u,%.0f,%.0f,%.1f,%.1f,%.1f,%.2f,%u,%.0f,%.0f,%u,%u,%u,%u,%u,%u,%u",
    ph, tds, ntu, temp, amp, bat, roll, ct1Mud, ct2Home,
    pitch, hdg, lat, lng, (int)autoStage,
    (unsigned int)alerts, (unsigned long)usvTxSeq,
    doVal, (unsigned int)hwMask,
    wqi, mpuT, ecVal, depthM, (unsigned int)adcFaultMask, s3ChipT,
    (unsigned int)sats, spdKmph, altM, homeDist, (unsigned int)f2, tgtHdg,
    distF, solV, bstV, solW, sAmp, (unsigned int)pwrSt, distL, distR,
    (unsigned int)phMv, (unsigned int)tdsMv, (unsigned int)ntuMv, (unsigned int)acsMv,
    (unsigned int)batMv, (unsigned int)s3HeapKb, (unsigned int)bFlags
  );
  if (len <= 0) return 0;
  if (len >= (int)bufSize - 5) len = (int)bufSize - 6;
  uint8_t crc = calcKeyedCRC8(txBuf, (size_t)len);
  snprintf(txBuf + len, 5, "*%02X", crc);
  return (size_t)(len + 3);
}

bool sendBinaryTelemetryFrame() {
  if (!loraReady) return false;
  usvTxSeq++;

  float ph, tds, ntu, temp, amp, bat, roll, pitch, hdg, doVal, mpuT, ecVal, depthM;
  float solV, bstV, solW, sAmp, s3ChipT, thermMaxC, slopePct;
  float distF, distL, distR;
  bool dfValid, dlValid, drValid;
  uint8_t pwrSt;
  double lat, lng;
  uint8_t alerts;
  uint16_t f2, hwMask;
  int wqi;

  portENTER_CRITICAL(&dataMux);
  ph        = valPH;
  tds       = valTDS;
  ntu       = valNTU;
  temp      = valTemp;
  amp       = valAmp;
  bat       = valVolt3S;
  roll      = valRoll;
  pitch     = valPitch;
  hdg       = valHeading;
  lat       = gpsLat;
  lng       = gpsLng;
  doVal     = valDO;
  hwMask    = hwHealthMask;
  alerts    = systemAlertFlags;
  f2        = flags2;
  wqi       = valWQI;
  mpuT      = valMpuTemp;
  ecVal     = valEC;
  depthM    = winchDepthM;
  s3ChipT   = valS3ChipTemp;
  dfValid   = distFrontValid;
  dlValid   = distLeftValid;
  drValid   = distRightValid;
  distF     = dfValid ? valDistFrontCm : 0.0f;
  distL     = dlValid ? valDistLeftCm  : 0.0f;
  distR     = drValid ? valDistRightCm : 0.0f;
  solV      = valSolarVolt;
  bstV      = valBoostVolt;
  solW      = valSolarWatt;
  sAmp      = valSignedAmp;
  pwrSt     = powerSystemState;
  thermMaxC = thermalMaxC;
  slopePct  = phElectrodeSlopePct;
  portEXIT_CRITICAL(&dataMux);

  uint16_t bFlags = (wifiOtaActive ? USV_BFLAG_WIFI_OTA_ON : 0U) |
                    (obstacleAvoidEnabled ? USV_BFLAG_OBS_AVOID : 0U) |
                    (solarEcoMode ? USV_BFLAG_SOLAR_ECO : 0U) |
                    (leakAlertActive ? USV_BFLAG_LEAK_ALERT : 0U) |
                    (camCutoffActive ? USV_BFLAG_CAM_CUTOFF : 0U) |
                    (gridMissionActive ? USV_BFLAG_GRID_ACTIVE : 0U) |
                    (hasBlackboxRecords() ? USV_BFLAG_BLACKBOX_PENDING : 0U) |
                    (hasADS1115 ? USV_BFLAG_ADS1115_ACTIVE : 0U) |
                    ((uint16_t)constrain(abs(curMotor), 0, 255) << 8);

  uint8_t ctBits = (mudBottomLatched ? 0x01U : 0x00U) |
                   ((digitalRead(PIN_CT2_TOP_HOME) == LOW || depthM <= 0.02f) ? 0x02U : 0x00U) |
                   (drActive ? 0x04U : 0x00U) |
                   (hasThermalCam ? 0x08U : 0x00U);

  UsvBinaryTelemetryV5 pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.seq            = usvTxSeq;
  pkt.lat1e5         = (int32_t)llround(lat * 100000.0);
  pkt.lng1e5         = (int32_t)llround(lng * 100000.0);
  pkt.ph_x100        = (uint16_t)constrain((int)lroundf(ph * 100.0f), 0, 1400);
  pkt.tds_ppm        = (uint16_t)constrain((int)lroundf(tds), 0, 65535);
  pkt.ntu_x10        = (uint16_t)constrain((int)lroundf(ntu * 10.0f), 0, 65535);
  pkt.temp_x10       = (int16_t)constrain((int)lroundf(temp * 10.0f), -400, 1200);
  pkt.amp_x100       = (int16_t)constrain((int)lroundf(((sAmp != 0.0f) ? sAmp : amp) * 100.0f), -32000, 32000);
  pkt.bat_x100       = (uint16_t)constrain((int)lroundf(bat * 100.0f), 0, 6000);
  pkt.do_x100        = (uint16_t)constrain((int)lroundf(doVal * 100.0f), 0, 3000);
  pkt.roll_x10       = (int16_t)constrain((int)lroundf(roll * 10.0f), -1800, 1800);
  pkt.pitch_x10      = (int16_t)constrain((int)lroundf(pitch * 10.0f), -1800, 1800);
  pkt.hdg_x10        = (uint16_t)constrain((int)lroundf(hdg * 10.0f), 0, 3600);
  pkt.depth_cm       = (uint16_t)constrain((int)lroundf(depthM * 100.0f), 0, 10000);
  pkt.mpuT_x10       = (int16_t)constrain((int)lroundf(mpuT * 10.0f), -400, 1200);
  pkt.ec_uScm        = (uint16_t)constrain((int)lroundf(ecVal), 0, 65535);
  pkt.s3ChipT_x10    = (int16_t)constrain((int)lroundf(s3ChipT * 10.0f), -400, 1500);
  pkt.spd_x100       = (uint16_t)constrain((int)lroundf(gpsSpeedKmph * 100.0f), 0, 65535);
  pkt.alt_x10        = (int16_t)constrain((int)lroundf(gpsAltM * 10.0f), -5000, 30000);
  pkt.homed_x10      = (uint16_t)constrain((int)lroundf(homeDistanceM * 10.0f), 0, 65535);
  pkt.tgtHdg_x10     = (uint16_t)constrain((int)lroundf(targetHeadingDeg * 10.0f), 0, 3600);
  pkt.dist_cm        = dfValid ? (uint16_t)constrain((int)lroundf(distF), 0, 65534) : 0xFFFFU;
  pkt.distL_cm       = dlValid ? (uint16_t)constrain((int)lroundf(distL), 0, 65534) : 0xFFFFU;
  pkt.distR_cm       = drValid ? (uint16_t)constrain((int)lroundf(distR), 0, 65534) : 0xFFFFU;
  pkt.solv_x100      = (uint16_t)constrain((int)lroundf(solV * 100.0f), 0, 65535);
  pkt.bstv_x100      = (uint16_t)constrain((int)lroundf(bstV * 100.0f), 0, 65535);
  pkt.solw_x10       = (int16_t)constrain((int)lroundf(solW * 10.0f), -32000, 32000);
  pkt.hw_mask        = hwMask;
  pkt.flags2         = f2;
  pkt.s3_bflags      = bFlags;
  pkt.bat_mv         = diagBAT.mv;
  pkt.stage          = (uint8_t)autoStage;
  pkt.alerts         = alerts;
  pkt.wqi            = (uint8_t)constrain(wqi, 0, 100);
  pkt.sats           = gpsSats;
  pkt.pwrst          = pwrSt;
  pkt.adcFault       = (uint8_t)(adcFaultMask & 0xFFU);
  pkt.ct_bits        = ctBits;
  pkt.s3_heap_kb     = (uint8_t)constrain((int)(ESP.getFreeHeap() / 1024UL), 0, 255);
  pkt.phSlopePct     = (uint8_t)constrain((int)lroundf(slopePct), 0, 130);
  pkt.thermalMax_x10 = (int16_t)constrain((int)lroundf(thermMaxC * 10.0f), -400, 3000);

  signBinaryTelemetryV5(pkt);
  bool txOk = sendLoRaRawBytesSafe((const uint8_t*)&pkt, sizeof(pkt));
  if (txOk) lastLoraTx = millis();
  triggerLedFlash(0, 0, 50, 70);
  Serial.printf("[USV-TX-BIN #%lu | 86B | WQI:%d | TX:%s]\n",
                (unsigned long)usvTxSeq, wqi, txOk ? "QUEUED" : "DEFER");
  return txOk;
}

void sendLoRaTelemetry() {
  if (!loraReady) return;
  if (usvBinaryTeleMode == 2) {
    sendBinaryTelemetryFrame();
    return;
  }
  if (usvBinaryTeleMode == 1) {
    static bool binInterleave = false;
    binInterleave = !binInterleave;
    if (binInterleave) {
      sendBinaryTelemetryFrame();
      return;
    }
  }
  char txBuf[LORA_PACKET_MAX_LEN];
  if (buildUsvTelemetryPacket(txBuf, sizeof(txBuf)) == 0) return;

  bool txOk = sendLoRaPacketSafe(txBuf);
  if (txOk) lastLoraTx = millis();
  triggerLedFlash(0, 0, 50, 70); // Chớp Xanh Dương báo phát gói tin LoRa TX
  Serial.printf("[USV-TX #%lu | WQI:%d | Dist:%.0f/%.0f/%.0fcm | Sol:%.1fW | TX:%s] %s\n",
                (unsigned long)usvTxSeq, valWQI,
                distFrontValid ? valDistFrontCm : 0.0f,
                distLeftValid  ? valDistLeftCm  : 0.0f,
                distRightValid ? valDistRightCm : 0.0f,
                valSolarWatt, txOk ? "QUEUED" : "DEFER", txBuf);
}

size_t buildUsvEnvPacket(char* txBuf, size_t bufSize) {
  if (!txBuf || bufSize < 96) return 0;
  float airT, airH, dewP, sr04Cm, sonarFCm, lidarCm, a0, a1, a2, a3;
  bool dOk, hOk, sOk, rStop, condW, adsOk;
  uint8_t aMask;
  portENTER_CRITICAL(&dataMux);
  dOk      = dht11Valid;
  airT     = dOk ? valAirTemp : 0.0f;
  airH     = dOk ? valAirHum : 0.0f;
  dewP     = dOk ? valDewPoint : 0.0f;
  condW    = dOk && hullCondensationWarn;
  hOk      = hcsr04Valid;
  sr04Cm   = hOk ? valHcsr04Cm : 0.0f;
  sOk      = sonarFrontRawValid;
  sonarFCm = sOk ? valSonarFrontCm : 0.0f;
  lidarCm  = valLidarFrontCm;
  rStop    = rearObstacleStopActive;
  adsOk    = hasADS1115;
  aMask    = adsChanValidMask;
  a0       = valAdsMv[0]; a1 = valAdsMv[1]; a2 = valAdsMv[2]; a3 = valAdsMv[3];
  portEXIT_CRITICAL(&dataMux);

  bool lOk = (lidarCm > 0.0f) || isYds2mdActive() || hasTFminiPlus || hasVL53L0X;
  float lHz = getYds2mdScanHz();
  uint8_t eFlags = (dOk ? ENV_FLAG_DHT_OK : 0U) |
                   (hOk ? ENV_FLAG_HCSR04_OK : 0U) |
                   (sOk ? ENV_FLAG_SONAR_F_OK : 0U) |
                   (lOk ? ENV_FLAG_LIDAR_OK : 0U) |
                   (adsOk ? ENV_FLAG_ADS1115_OK : 0U) |
                   (condW ? ENV_FLAG_CONDENSATION : 0U) |
                   (rStop ? ENV_FLAG_REAR_OBS_STOP : 0U);

  int len = snprintf(
    txBuf, bufSize - 5,
    "ENV:%.1f,%.0f,%.1f,%.1f,%.1f,%.1f,%.1f,%u,%.0f,%.0f,%.0f,%.0f,%u,%u",
    airT, airH, dewP, sr04Cm, sonarFCm, lidarCm, lHz,
    (unsigned int)aMask, a0, a1, a2, a3, (unsigned int)eFlags,
    (unsigned int)getYds2mdPwm()
  );
  if (len <= 0) return 0;
  if (len >= (int)bufSize - 5) len = (int)bufSize - 6;
  uint8_t crc = calcKeyedCRC8(txBuf, (size_t)len);
  snprintf(txBuf + len, 5, "*%02X", crc);
  return (size_t)(len + 3);
}

void sendUsvEnvFrame() {
  static unsigned long lastEnvSentMs = 0;
  unsigned long now = millis();
  if (lastEnvSentMs != 0 && (now - lastEnvSentMs < 2500UL)) return;
  char envBuf[160];
  size_t eLen = buildUsvEnvPacket(envBuf, sizeof(envBuf));
  if (eLen == 0) return;

  bool sent = false;
  if (usvActiveLinkTier == LINK_WIFI_DIRECT && sendUsvWifiUdpRaw(envBuf)) {
    sent = true;
  }
  if (loraReady && !isLoraTxBusy() && sendLoRaPacketSafe(envBuf)) {
    sent = true;
  }
  if (sent) {
    lastEnvSentMs = now;
  }
}

void checkAndRecoverLoRa() {
  if (isLoraTxBusy()) return;
  unsigned long nowMs = millis();

  // Hot-Plug LoRa: khi !loraReady, moi 8000ms kiem tra non-blocking RegVersion (0x42 == 0x12)
  if (!loraReady) {
    if (nowMs - lastLoraProbeMs >= 8000UL) {
      lastLoraProbeMs = nowMs;
      pinMode(LORA_NSS_PIN, OUTPUT);
      digitalWrite(LORA_NSS_PIN, HIGH);
      if (sx1278ReadReg(0x42) == 0x12) {
        Serial.println(F("[USV-LORA-HOTPLUG] Phat hien SX1278 (0x12) moi cam -> Tu dong khoi tao LoRa!"));
        initLoRaRadio(true);
      }
    }
    return;
  }

  if (nowMs - lastLoraHealthMs < 3000) return;
  lastLoraHealthMs = nowMs;

  uint8_t ver    = sx1278ReadReg(0x42);
  uint8_t opMode = sx1278ReadReg(0x01);
  uint8_t syncW  = sx1278ReadReg(0x39);

  // Phát hiện mất đồng bộ thanh ghi phần cứng hoặc kẹt TX (Fix #L6)
  bool regCorrupt = loraReady && ((ver != 0x12) || (syncW != LORA_SYNC_WORD) || ((opMode & 0x80) == 0));
  if (regCorrupt || (loraReady && loraTxFailCnt >= 3)) {
    Serial.printf("[USV-RECOVERY] Phat hien LoRa bat thuong (Ver=0x%02X Op=0x%02X Sync=0x%02X Fail=%lu) -> Reset cung!\n",
                  ver, opMode, syncW, (unsigned long)loraTxFailCnt);
    if (loraTxFailCnt >= 3) {
      if (currentLoraTxPower > 14) {
        currentLoraTxPower = 14;
        Serial.println(F("[USV-LORA-PWR] TX Timeout x3 (sut ap nguon 3.3V?) -> Giam cong suat phat xuong 14 dBm!"));
      } else if (currentLoraTxPower > 10) {
        currentLoraTxPower = 10;
        Serial.println(F("[USV-LORA-PWR] TX Timeout tiep -> Giam cong suat phat xuong 10 dBm!"));
      }
    }
    loraReady = false;
    loraTxFailCnt = 0;
    lastLoraProbeMs = nowMs;
  }

  if (!loraReady) {
    initLoRaRadio(true);
  } else {
    if (loraTxOkCnt >= 5 && batValid && currentLoraTxPower < userLoraTxPower) {
      currentLoraTxPower = userLoraTxPower;
      LoRa.setTxPower(currentLoraTxPower, PA_OUTPUT_PA_BOOST_PIN);
      LoRa.setOCP((currentLoraTxPower >= 18) ? 160 : 140);
      if (currentLoraTxPower >= 20) sx1278WriteReg(0x4D, 0x87);
      sx1278WriteReg(0x0C, (sx1278ReadReg(0x0C) & 0xFC) | 0x03);
      LoRa.receive();
      Serial.printf("[USV-LORA-PWR] Nguon Pin on dinh -> Nang lai cong suat phat %udBm!\n", (unsigned int)currentLoraTxPower);
    } else if ((opMode & 0x07) == 0x01) {
      // Nếu chip tự rớt về Standby thì ép quay lại RX_CONTINUOUS ngay
      LoRa.receive();
    }
  }

  static unsigned long lastAutoDiagMs = 0;
  if (((nowMs < 60000UL || !loraReady) && (nowMs - lastAutoDiagMs >= 10000UL))) {
    lastAutoDiagMs = nowMs;
    printLoraDiagnostics();
  }
}

void updateSim4GDualLink() {
  unsigned long now = millis();

  // Sao chép cấu hình & mẫu 3 tầng sang bản cục bộ để tránh race condition giữa Core 0 và Core 1
  char urlLocal[180];
  char srvUrlLocal[180];
  char srvKeyLocal[64];
  WaterLayerSample s1, s2, s3;
  float vPH, vTDS, vNTU, vTemp, vAmp, vBat, vRoll, vPitch, vHdg, vDO;
  int vWQI;
  double vLat, vLng;
  uint16_t vHwMask;
  uint8_t vAlerts, vSats;
  uint16_t vFlags2;
  float vSpd, vAlt, vHomeDist, vTgtHdg, vEC, vDepth;
  float vDistCm, vDistF, vDistL, vDistR, vSolV, vBstV, vSolW, vSAmp;
  uint8_t vPwrSt;
  portENTER_CRITICAL(&dataMux);
  copyStringSafe(urlLocal, sizeof(urlLocal), googleScriptUrl);
  copyStringSafe(srvUrlLocal, sizeof(srvUrlLocal), cloudServerUrl);
  copyStringSafe(srvKeyLocal, sizeof(srvKeyLocal), cloudApiKey);
  s1 = layerSurface; s2 = layerMiddle; s3 = layerBottom;
  vPH = valPH; vTDS = valTDS; vNTU = valNTU; vTemp = valTemp;
  vAmp = valAmp; vBat = valVolt3S; vRoll = valRoll; vPitch = valPitch;
  vHdg = valHeading; vDO = valDO; vWQI = valWQI;
  vLat = gpsLat; vLng = gpsLng; vHwMask = hwHealthMask;
  vAlerts = systemAlertFlags; vFlags2 = flags2;
  vSats = gpsSats; vSpd = gpsSpeedKmph; vAlt = gpsAltM;
  vHomeDist = homeDistanceM; vTgtHdg = targetHeadingDeg;
  vEC = valEC; vDepth = winchDepthM;
  vDistCm = distValid ? valDistCm : 0.0f;
  vDistF  = distFrontValid ? valDistFrontCm : 0.0f;
  vDistL  = distLeftValid  ? valDistLeftCm  : 0.0f;
  vDistR  = distRightValid ? valDistRightCm : 0.0f;
  vSolV = valSolarVolt; vBstV = valBoostVolt; vSolW = valSolarWatt;
  vSAmp = valSignedAmp; vPwrSt = powerSystemState;
  portEXIT_CRITICAL(&dataMux);

  struct SimUartCombo { uint32_t baud; int rxPin; int txPin; };
  static const SimUartCombo SIM_SCAN_COMBOS[] = {
    {115200, SIM_RX2_PIN, SIM_TX2_PIN},
    {9600,   SIM_RX2_PIN, SIM_TX2_PIN},
    {115200, SIM_TX2_PIN, SIM_RX2_PIN},
    {9600,   SIM_TX2_PIN, SIM_RX2_PIN},
    {57600,  SIM_RX2_PIN, SIM_TX2_PIN},
    {38400,  SIM_RX2_PIN, SIM_TX2_PIN}
  };
  static const size_t SIM_SCAN_COUNT = sizeof(SIM_SCAN_COMBOS) / sizeof(SIM_SCAN_COMBOS[0]);
  static uint8_t  simScanIdx     = 0;
  static uint32_t simActiveBaud  = 115200;
  static int      simActiveRxPin = SIM_RX2_PIN;
  static int      simActiveTxPin = SIM_TX2_PIN;

  static bool   currentGsIsBlackbox = false;
  static bool   currentGsIsCloudPost = false;
  static unsigned long lastSimCloudPostMs = 0;
  static bool   simHttpDataDownloadSeen = false;
  static char   simCloudJsonBuf[1536] = "";
  static char   bbQueryBuf[180]     = "";
  static size_t bbPendingNextOffset = 0;
  static bool   bbCommitPending     = false;
  static bool   simSmsPromptSeen    = false;

  while (Serial2.available() > 0) {
    char c = (char)Serial2.read();
    if (c == '>' && simSmsState == SMS_BODY) {
      simSmsPromptSeen = true;
    }
    if (c == '\n' || c == '\r') {
      if (simRxIdx > 0) {
        simRxLine[simRxIdx] = '\0';
        Serial.printf("[SIM4G-RX] '%s'\n", simRxLine);
        if (strstr(simRxLine, "RDY") != nullptr || strstr(simRxLine, "PB DONE") != nullptr) {
          // Modem vừa khởi động lại -> bắt buộc chạy lại chuỗi cấu hình APN/NETOPEN
          simInitStep = 0;
          simNetOpen  = false;
          simGsState  = SIM_GS_IDLE;
          simSmsState = SMS_IDLE;
          bbCommitPending = false;
          currentGsIsCloudPost = false;
          simHttpDataDownloadSeen = false;
        }
        if (simGsState == SIM_GS_HTTPDATA_BODY && strstr(simRxLine, "DOWNLOAD") != nullptr) {
          simHttpDataDownloadSeen = true;
        }
        if (strstr(simRxLine, "OK") != nullptr || strstr(simRxLine, "+CSQ:") != nullptr ||
            strstr(simRxLine, "RDY") != nullptr || strstr(simRxLine, "+CPIN") != nullptr ||
            strstr(simRxLine, "Ready") != nullptr || strstr(simRxLine, "+NETOPEN") != nullptr ||
            strstr(simRxLine, "PB DONE") != nullptr) {
          if (!simModemOnline) {
            Serial.printf("[SIM4G-UART] DONG BO THANH CONG o toc do %lu bps (GPIO RX=%d, TX=%d)! Modem da Online.\n",
                          (unsigned long)simActiveBaud, simActiveRxPin, simActiveTxPin);
          }
          simModemOnline = true;
          lastSimOkMs    = now;
        }
        // S-04: Chỉ nhận +HTTPACTION khi đang thực sự chờ; nếu HTTP 200 thì đọc body AT+HTTPREAD để xác nhận "OK_"
        if (simGsState == SIM_GS_WAIT_RESPONSE && strncmp(simRxLine, "+HTTPACTION:", 12) == 0) {
          int method = 0, status = 0, dataLen = 0;
          if (sscanf(simRxLine + 12, "%d,%d,%d", &method, &status, &dataLen) >= 2) {
            if (currentGsIsCloudPost) {
              portENTER_CRITICAL(&dataMux);
              usvSrvLastHttp = status;
              if (status >= 200 && status < 300) usvSrvPushOkCnt++;
              else usvSrvPushFailCnt++;
              portEXIT_CRITICAL(&dataMux);
              if (status >= 200 && status < 300) {
                last4gCloudOkMs = now;
                Serial.printf("[SIM4G-CLOUD] POST OK (HTTP %d, Tong: #%lu)\n",
                              status, (unsigned long)usvSrvPushOkCnt);
              } else {
                Serial.printf("[SIM4G-CLOUD] POST ERR (HTTP %d, Loi: #%lu)\n",
                              status, (unsigned long)usvSrvPushFailCnt);
              }
              simGsState    = SIM_GS_HTTPTERM;
              simGsStepTick = now;
            } else {
              simLastHttpCode = status;
              simLastDataLen  = dataLen;
              if (status == 200) {
                if (dataLen > 0) {
                  simGsState    = SIM_GS_HTTPREAD;
                  simGsStepTick = now;
                } else {
                  simGsSuccessCnt++;
                  last4gCloudOkMs = now;
                  if (bbCommitPending) {
                    commitBlackboxPop(bbPendingNextOffset);
                    bbCommitPending = false;
                  }
                  Serial.printf("[SIM4G-GSHEET] Day du lieu len Google Sheets THANH CONG (HTTP %d, Tong: #%lu)!\n",
                                status, (unsigned long)simGsSuccessCnt);
                  simGsState    = SIM_GS_HTTPTERM;
                  simGsStepTick = now;
                }
              } else {
                simGsFailCnt++;
                bbCommitPending = false;
                Serial.printf("[SIM4G-GSHEET] Day that bai (HTTP %d, Loi: #%lu). Kiem tra SSL/REDIR/APN/URL.\n",
                              status, (unsigned long)simGsFailCnt);
                simGsState    = SIM_GS_HTTPTERM;
                simGsStepTick = now;
              }
            }
          }
        } else if (simGsState == SIM_GS_WAIT_READ) {
          if (strstr(simRxLine, "OK_") != nullptr) {
            simGsSuccessCnt++;
            last4gCloudOkMs = now;
            if (bbCommitPending) {
              commitBlackboxPop(bbPendingNextOffset);
              bbCommitPending = false;
            }
            Serial.printf("[SIM4G-GSHEET] Xac nhan body '%s' THANH CONG (HTTP 200, Tong: #%lu)!\n",
                          simRxLine, (unsigned long)simGsSuccessCnt);
            simGsState    = SIM_GS_HTTPTERM;
            simGsStepTick = now;
          }
        }
        char* cmdPos = strstr(simRxLine, "CMD:");
        if (cmdPos != nullptr) {
          enqueueCore0Cmd(cmdPos, false);
        }
        simRxIdx = 0;
      }
    } else if (simRxIdx < sizeof(simRxLine) - 1) {
      simRxLine[simRxIdx++] = c;
    }
  }

  // Đọc cổng USB Serial0 từng ký tự Non-blocking 100% (Không bao giờ block luồng!)
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (usbRxIdx > 0) {
        usbRxLine[usbRxIdx] = '\0';
        if (strncmp(usbRxLine, "SET_URL:", 8) == 0) {
          const char* newUrl = usbRxLine + 8;
          if (!isSafeAtString(newUrl) || !isValidGoogleScriptUrl(newUrl)) {
            Serial.println(F("[USV-SEC] Tu choi SET_URL khong hop le hoac chua ky tu nguy hiem!"));
          } else {
            portENTER_CRITICAL(&dataMux);
            copyStringSafe(googleScriptUrl, sizeof(googleScriptUrl), newUrl);
            reqSaveNvsUrl = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.printf("[USV-CFG] Da luu Google Script URL moi: %s\n", newUrl);
          }
        } else if (strncmp(usbRxLine, "CFG:SRV=", 8) == 0) {
          const char* newUrl = usbRxLine + 8;
          if (newUrl[0] != '\0' && (!isSafeAtString(newUrl) || !isValidCloudServerUrl(newUrl))) {
            Serial.println(F("[USV-SEC] Tu choi CFG:SRV khong hop le!"));
          } else {
            portENTER_CRITICAL(&dataMux);
            copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), newUrl);
            reqSaveCloudCfg = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.printf("[USV-CLOUD] Da luu Cloud Server URL: %s\n", newUrl[0] ? newUrl : "(empty)");
          }
        } else if (strncmp(usbRxLine, "CFG:KEY=", 8) == 0) {
          const char* newKey = usbRxLine + 8;
          if (newKey[0] != '\0' && !isSafeAtString(newKey)) {
            Serial.println(F("[USV-SEC] Tu choi CFG:KEY chua ky tu nguy hiem!"));
          } else {
            portENTER_CRITICAL(&dataMux);
            copyStringSafe(cloudApiKey, sizeof(cloudApiKey), newKey[0] ? newKey : DEFAULT_GCS_ADMIN_TOKEN);
            reqSaveCloudCfg = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.println(F("[USV-CLOUD] Da luu Cloud API Key."));
          }
        } else if (strncmp(usbRxLine, "AT:", 3) == 0) {
          Serial.printf("[SIM4G-TX] Gui lenh AT: %s\n", usbRxLine + 3);
          Serial2.println(usbRxLine + 3);
        } else if (strncmp(usbRxLine, "TEST_4G", 7) == 0) {
          Serial.println("[SIM4G-TEST] Kiem tra toan bo mang 4G LTE va thong tin SIM...");
          Serial2.println("AT+COPS?");
          Serial2.println("AT+CEREG?");
          Serial2.println("AT+NETOPEN");
          Serial2.println("AT+IPADDR");
        } else if (strncmp(usbRxLine, "CALL:", 5) == 0) {
          char phone[24];
          copyStringSafe(phone, sizeof(phone), usbRxLine + 5);
          if (!isSafePhoneNumber(phone)) {
            Serial.println(F("[USV-SEC] Tu choi CALL: So dien thoai chi duoc chua [0-9,+]!"));
          } else {
            Serial.printf("[SIM4G-CALL] Dang thuc hien cuoc goi toi so: %s\n", phone);
            Serial2.printf("ATD%s;\r\n", phone);
          }
        } else if (strncmp(usbRxLine, "HANGUP", 6) == 0) {
          Serial.println("[SIM4G-CALL] Ngat cuoc goi...");
          Serial2.println("ATH");
        } else if (strncmp(usbRxLine, "CAL_PH7", 7) == 0) {
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:7,90,%d", WINCH_CMD_CALIB_PH_2PT);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_PH4", 7) == 0) {
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:4,90,%d", WINCH_CMD_CALIB_PH_2PT);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_PH918", 9) == 0) {
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:918,90,%d", WINCH_CMD_CALIB_PH_2PT);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_PH9", 7) == 0) {
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:9,90,%d", WINCH_CMD_CALIB_PH_2PT);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_PH_CHECK", 12) == 0) {
          float acidEff = (phSlopeInit > 0.05f) ? ((phSlopeVPerUnit / phSlopeInit) * 100.0f) : 100.0f;
          Serial.printf("[USV-PH-CHECK] Neutral=%.2f (V7=%.3fV Init=%.3fV) | AcidSlope=%.4f AlkSlope=%.4f | InitSlope=%.4f Eff=%.1f%% | Drift=%.1fmV | Warn=%s\n",
                        phRefNeutralVal, phRefVolt7, phRefVolt7Init,
                        phSlopeVPerUnit, phSlopeAlk, phSlopeInit, acidEff,
                        phDriftMv, phDriftWarning ? "WARN" : "OK");
        } else if (strncmp(usbRxLine, "RAW_LOG:", 8) == 0) {
          rawRtcaLogEnabled = (atoi(usbRxLine + 8) != 0);
          Serial.printf("[USV-RTCA] RAW_RTCA logging %s\n", rawRtcaLogEnabled ? "ENABLED (1000ms)" : "DISABLED");
        } else if (strncmp(usbRxLine, "RTCA_PARAM:", 11) == 0) {
          float pI = rtcaPhInst, pC = rtcaPhCum, tI = rtcaTdsInst, tC = rtcaTdsCum, nI = rtcaNtuInst, nC = rtcaNtuCum;
          int pS = (int)rtcaPhStreak;
          int parsed = sscanf(usbRxLine + 11, "%f,%f,%d,%f,%f,%f,%f", &pI, &pC, &pS, &tI, &tC, &nI, &nC);
          if (parsed >= 2 && isfinite(pI) && isfinite(pC) && pI > 0.0f && pC > 0.0f) {
            rtcaPhInst = constrain(pI, 0.05f, 5.0f);
            rtcaPhCum  = constrain(pC, 0.10f, 15.0f);
            if (parsed >= 3) rtcaPhStreak = (uint8_t)constrain(pS, 1, 20);
            if (parsed >= 5 && isfinite(tI) && isfinite(tC) && tI > 0.0f && tC > 0.0f) {
              rtcaTdsInst = constrain(tI, 5.0f, 1000.0f);
              rtcaTdsCum  = constrain(tC, 10.0f, 3000.0f);
            }
            if (parsed >= 7 && isfinite(nI) && isfinite(nC) && nI > 0.0f && nC > 0.0f) {
              rtcaNtuInst = constrain(nI, 2.0f, 500.0f);
              rtcaNtuCum  = constrain(nC, 5.0f, 1500.0f);
            }
            Serial.printf("[USV-RTCA] Params: pH(%.2f/%.2f/%u) TDS(%.1f/%.1f) NTU(%.1f/%.1f)\n",
                          rtcaPhInst, rtcaPhCum, (unsigned int)rtcaPhStreak,
                          rtcaTdsInst, rtcaTdsCum, rtcaNtuInst, rtcaNtuCum);
          } else {
            Serial.println(F("[USV-RTCA] Cu phap: RTCA_PARAM:<phInst>,<phCum>,<phStreak>[,<tdsInst>,<tdsCum>,<ntuInst>,<ntuCum>]"));
          }
        } else if (strncmp(usbRxLine, "CAL_MAG:", 8) == 0) {
          float ox = 0, oy = 0, oz = 0, sx = 1, sy = 1, sz = 1;
          if (sscanf(usbRxLine + 8, "%f,%f,%f,%f,%f,%f", &ox, &oy, &oz, &sx, &sy, &sz) >= 3 &&
              isfinite(ox) && isfinite(oy) && isfinite(oz)) {
            portENTER_CRITICAL(&dataMux);
            magOffsetX = ox; magOffsetY = oy; magOffsetZ = oz;
            if (isfinite(sx) && sx > 0.1f) magScaleX = sx;
            if (isfinite(sy) && sy > 0.1f) magScaleY = sy;
            if (isfinite(sz) && sz > 0.1f) magScaleZ = sz;
            reqSaveNvsCalib = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.printf("[USV-CAL] Hieu chuan La ban Hard/Soft-Iron: Ofs(%.1f,%.1f,%.1f) Scl(%.2f,%.2f,%.2f)\n",
                          ox, oy, oz, magScaleX, magScaleY, magScaleZ);
          }
        } else if (strncmp(usbRxLine, "MAG_MOUNT:", 10) == 0) {
          portENTER_CRITICAL(&dataMux);
          magMountMode = (uint8_t)constrain(atoi(usbRxLine + 10), 0, 4);
          headingFilterInit = false;
          reqSaveNvsCalib = true;
          portEXIT_CRITICAL(&dataMux);
          Serial.printf("[USV-COMPASS] Da dat magMountMode=%u\n", (unsigned)magMountMode);
        } else if (strncmp(usbRxLine, "MAG_INV:", 8) == 0) {
          portENTER_CRITICAL(&dataMux);
          magInvertDir = (atoi(usbRxLine + 8) != 0);
          headingFilterInit = false;
          reqSaveNvsCalib = true;
          portEXIT_CRITICAL(&dataMux);
          Serial.printf("[USV-COMPASS] Da dat magInvertDir=%d\n", (int)magInvertDir);
        } else if (strncmp(usbRxLine, "MAG_YAW:", 8) == 0) {
          float yw = strtof(usbRxLine + 8, nullptr);
          if (isfinite(yw)) {
            portENTER_CRITICAL(&dataMux);
            magYawOffsetDeg = constrain(yw, -180.0f, 180.0f);
            headingFilterInit = false;
            reqSaveNvsCalib = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.printf("[USV-COMPASS] Da dat magYawOffset=%.1f deg\n", magYawOffsetDeg);
          }
        } else if (strncmp(usbRxLine, "MAG_NORTH", 9) == 0) {
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:0,90,%d", WINCH_CMD_MAG_ALIGN_NORTH);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_MAG_SPIN", 12) == 0) {
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:0,90,%d", WINCH_CMD_CAL_MAG_SPIN);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_PH:", 7) == 0) {
          float targetPH = strtof(usbRxLine + 7, nullptr);
          portENTER_CRITICAL(&dataMux);
          bool phOk = phValid && isfinite(valPH) && valPH > 0.5f;
          float curPh = valPH;
          portEXIT_CRITICAL(&dataMux);
          if (isfinite(targetPH) && targetPH >= 4.0f && targetPH <= 10.0f && phOk) {
            portENTER_CRITICAL(&dataMux);
            phCalibOffset = constrain(phCalibOffset + (targetPH - curPh), -4.0f, 4.0f);
            reqSaveNvsCalib = true;
            portEXIT_CRITICAL(&dataMux);
            Serial.printf("[USV-CAL] Da hieu chuan pH=%.2f -> offset=%.3f\n", targetPH, phCalibOffset);
          } else {
            Serial.println(F("[USV-CAL] Tu choi CAL_PH: Cam bien pH chua san sang (valPH<=0.5) hoac ngoai dai 4..10!"));
          }
        } else if (strncmp(usbRxLine, "CAL_BAT:", 8) == 0) {
          char cmdBuf[48];
          snprintf(cmdBuf, sizeof(cmdBuf), "CBAT:%s", usbRxLine + 8);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "CAL_IMU", 7) == 0 || strncmp(usbRxLine, "TARE", 4) == 0) {
          enqueueCore0Cmd("TARE", true);
        } else if (strncmp(usbRxLine, "CAL_TDS:", 8) == 0) {
          float targetTDS = strtof(usbRxLine + 8, nullptr);
          if (isfinite(targetTDS) && targetTDS > 0.0f && valTDS > 1.0f) {
            tdsCalibFactor = constrain(tdsCalibFactor * (targetTDS / valTDS), 0.50f, 2.00f);
            reqSaveNvsCalib = true;
            Serial.printf("[USV-CAL] Hieu chuan TDS: %.0f ppm -> he so %.3f\n", targetTDS, tdsCalibFactor);
          }
        } else if (strncmp(usbRxLine, "CAL_NTU:", 8) == 0) {
          float targetNTU = strtof(usbRxLine + 8, nullptr);
          if (isfinite(targetNTU) && targetNTU >= 0.0f && valNTU > 0.0f) {
            ntuCalibOffset = constrain(ntuCalibOffset + (targetNTU - valNTU), -500.0f, 500.0f);
            reqSaveNvsCalib = true;
            Serial.printf("[USV-CAL] Hieu chuan NTU: %.0f -> offset %.1f\n", targetNTU, ntuCalibOffset);
          }
        } else if (strncmp(usbRxLine, "SMS:", 4) == 0) {
          const char* num = usbRxLine + 4;
          if (num[0] != '\0' && (!isSafeAtString(num) || !isSafePhoneNumber(num))) {
            Serial.println(F("[USV-SEC] Tu choi SMS: So dien thoai chi duoc chua [0-9,+]!"));
          } else {
            copyStringSafe(smsAlertNumber, sizeof(smsAlertNumber), num);
            reqSaveNvsCalib = true; // sms_num được lưu trong khối reqSaveNvsCalib
            Serial.printf("[USV-CFG] So dien thoai canh bao: %s\n", smsAlertNumber[0] ? smsAlertNumber : "(da xoa)");
          }
        } else if (strncmp(usbRxLine, "STATUS", 6) == 0) {
          reqStatusPrint = true;
        } else if (strncmp(usbRxLine, "REBOOT", 6) == 0) {
          reqReboot = true;
        } else if (strncmp(usbRxLine, "FACTORY_RESET", 13) == 0) {
          reqFactoryReset = true;
        } else if (strncmp(usbRxLine, "SAVE", 4) == 0) {
          reqSaveNvsCalib = true;
        } else if (strncmp(usbRxLine, "GOTO_HOME", 9) == 0) {
          enqueueCore0Cmd("CMD:0,90,10", true);
        } else if (strncmp(usbRxLine, "STOP_ALL", 8) == 0) {
          enqueueCore0Cmd("CMD:0,90,11", true);
        } else if (strncmp(usbRxLine, "SET_HOME", 8) == 0) {
          enqueueCore0Cmd("CMD:0,90,6", true);
        } else if (strncmp(usbRxLine, "REPORT", 6) == 0) {
          enqueueCore0Cmd("CMD:0,90,13", true);
        } else if (strncmp(usbRxLine, "SET_HEADING:", 12) == 0) {
          int deg = constrain(atoi(usbRxLine + 12), 0, 359);
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:%d,90,12", deg);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "LORA_DIAG", 9) == 0) {
          reqLoraDiagPrint = true;
        } else if (strncmp(usbRxLine, "CAL_ACS", 7) == 0) {
          acsNominalZeroVolt = acsZeroVolt;
          reqSaveNvsCalib = true;
          Serial.printf("[USV-ACS] Da khoa diem 0A (%.3fV) vao NVS.\n", acsZeroVolt);
        } else if (strncmp(usbRxLine, "SET_CELLS:", 10) == 0) {
          forcedBatteryCells = (uint8_t)constrain(atoi(usbRxLine + 10), 0, 4);
          reqSaveNvsCalib = true;
          Serial.printf("[USV-BAT] Cell override = %u\n", (unsigned int)forcedBatteryCells);
        } else if (strncmp(usbRxLine, "OBS_ON", 6) == 0) {
          obstacleAvoidEnabled = true; reqSaveNvsCalib = true;
          Serial.println(F("[USV-OBS] BAT ne vat can."));
        } else if (strncmp(usbRxLine, "OBS_OFF", 7) == 0) {
          obstacleAvoidEnabled = false; reqSaveNvsCalib = true;
          Serial.println(F("[USV-OBS] TAT ne vat can."));
        } else if (strncmp(usbRxLine, "SIREN_OFF", 9) == 0) {
          reqSirenStop = true;
          Serial.println(F("[USV-SIREN] Da tat coi hu."));
        } else if (strncmp(usbRxLine, "FIND_BUOY", 9) == 0) {
          portENTER_CRITICAL(&dataMux);
          reqSirenPat   = SIREN_PAT_FIND_BUOY;
          reqSirenDurMs = 120000UL;
          reqSirenAuto  = false;
          portEXIT_CRITICAL(&dataMux);
          Serial.println(F("[USV-SIREN] Bat coi Beacon Tim Phao (2 phut)."));
        } else if (strncmp(usbRxLine, "SOS", 3) == 0 && (usbRxLine[3] == '\0' || usbRxLine[3] == ' ')) {
          portENTER_CRITICAL(&dataMux);
          reqSirenPat   = SIREN_PAT_SOS;
          reqSirenDurMs = 90000UL;
          reqSirenAuto  = false;
          portEXIT_CRITICAL(&dataMux);
          Serial.println(F("[USV-SIREN] Bat coi SOS Morse (... --- ...)."));
        } else if (strncmp(usbRxLine, "SIREN:", 6) == 0) {
          uint8_t pat = (uint8_t)constrain(atoi(usbRxLine + 6), 0, (int)SIREN_PAT_LOST_LINK);
          portENTER_CRITICAL(&dataMux);
          if (pat == SIREN_PAT_OFF) reqSirenStop = true;
          else { reqSirenPat = pat; reqSirenDurMs = 0; reqSirenAuto = false; }
          portEXIT_CRITICAL(&dataMux);
        } else if (strncmp(usbRxLine, "LORA_PWR:", 9) == 0) {
          int pwr = constrain(atoi(usbRxLine + 9), 10, 20);
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:%d,90,%d", pwr, WINCH_CMD_LORA_TX_PWR);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "LORA_PROF:", 10) == 0) {
          int pr = constrain(atoi(usbRxLine + 10), 0, 4);
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:%d,90,%d", pr, WINCH_CMD_LORA_PROFILE);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "SIM4G_TURBO:", 12) == 0) {
          int en = (atoi(usbRxLine + 12) != 0) ? 1 : 0;
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:%d,90,%d", en, WINCH_CMD_SIM4G_TURBO);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "TRILINK:", 8) == 0) {
          int md = constrain(atoi(usbRxLine + 8), 0, 2);
          char cmdBuf[32];
          snprintf(cmdBuf, sizeof(cmdBuf), "CMD:%d,90,%d", md, WINCH_CMD_WIFI_LINK_MODE);
          enqueueCore0Cmd(cmdBuf, true);
        } else if (strncmp(usbRxLine, "WP_", 3) == 0) {
          enqueueCore0Cmd(usbRxLine, true);
        } else if (strncmp(usbRxLine, "LEAK_TEST", 9) == 0) {
          triggerLeakAlarm("SERIAL_TEST");
        } else if (strncmp(usbRxLine, "LEAK_CLEAR", 10) == 0) {
          leakAlertActive = false; reqSirenStop = true;
          Serial.println(F("[USV-LEAK] Da xoa canh bao ro nuoc."));
        } else if (strncmp(usbRxLine, "BBOX_STATUS", 11) == 0) {
          Serial.printf("[USV-BBOX] Pending records: %u | ADS1115: %d | QCVN: %s | Coulomb: %dmAh(%dmin) | Leak: %d\n",
                        (unsigned int)getBlackboxCount(), (int)hasADS1115,
                        getQcvn08RankCode(valQcvnGrade),
                        (int)coulombState.remainingMah, coulombState.estRemainMin, (int)leakAlertActive);
        } else if (strncmp(usbRxLine, "ECO_ON", 6) == 0) {
          solarEcoMode = true; reqSaveNvsCalib = true;
          Serial.println(F("[USV-POWER] BAT che do Solar Eco."));
        } else if (strncmp(usbRxLine, "ECO_OFF", 7) == 0) {
          solarEcoMode = false; reqSaveNvsCalib = true;
          Serial.println(F("[USV-POWER] TAT che do Solar Eco."));
        } else if (strncmp(usbRxLine, "OTA_ON", 6) == 0) {
          wifiOtaEnabledCfg = true; reqWifiOtaOn = true; reqSaveNvsWifi = true;
          Serial.println(F("[USV-OTA] Yeu cau BAT Wi-Fi OTA..."));
        } else if (strncmp(usbRxLine, "OTA_OFF", 7) == 0) {
          wifiOtaEnabledCfg = false; reqWifiOtaOff = true; reqSaveNvsWifi = true;
          Serial.println(F("[USV-OTA] Yeu cau TAT Wi-Fi OTA..."));
        } else if (strncmp(usbRxLine, "WIFI_INFO", 9) == 0) {
          reqWifiInfoPrint = true;
        } else if (strncmp(usbRxLine, "WIFI_SCAN", 9) == 0) {
          reqWifiScanPrint = true;
        } else if (strncmp(usbRxLine, "WIFI_STA:", 9) == 0 || strncmp(usbRxLine, "WIFI_SET:", 9) == 0) {
          const char* body = usbRxLine + 9;
          const char* comma = strchr(body, ',');
          portENTER_CRITICAL(&dataMux);
          if (comma != nullptr) {
            size_t sLen = (size_t)(comma - body);
            if (sLen >= sizeof(usvStaSsid)) sLen = sizeof(usvStaSsid) - 1;
            memcpy(usvStaSsid, body, sLen);
            usvStaSsid[sLen] = '\0';
            copyStringSafe(usvStaPass, sizeof(usvStaPass), comma + 1);
          } else {
            copyStringSafe(usvStaSsid, sizeof(usvStaSsid), body);
            usvStaPass[0] = '\0';
          }
          wifiOtaEnabledCfg = true;
          reqSaveNvsWifi    = true;
          reqWifiOtaOn      = true;
          portEXIT_CRITICAL(&dataMux);
          Serial.printf("[USV-WIFI] Da cap nhat Wi-Fi STA='%s' -> Se luu NVS va ket noi + day Cloud!\n", usvStaSsid);
        }
        usbRxIdx = 0;
      }
    } else if (usbRxIdx < sizeof(usbRxLine) - 1) {
      usbRxLine[usbRxIdx++] = c;
    }
  }

  // Khởi tạo module SIM 4G theo từng bước: tắt echo, kiểm tra SIM, APN, mở mạng data.
  static uint8_t simScanPassCnt = 0;
  if (!simModemOnline) {
    unsigned long scanIntMs = (simScanPassCnt < SIM_SCAN_COUNT) ? 2500UL : 15000UL;
    if (now - simInitTick >= scanIntMs) {
      simInitTick = now;
      // Tự động quét baud + hoán đổi TX/RX fallback (115200 mặc định A7680C trước); sau 1 vòng chuyển sang quét ngầm 15s
      simActiveBaud  = SIM_SCAN_COMBOS[simScanIdx].baud;
      simActiveRxPin = SIM_SCAN_COMBOS[simScanIdx].rxPin;
      simActiveTxPin = SIM_SCAN_COMBOS[simScanIdx].txPin;
      Serial2.end();
      Serial2.begin(simActiveBaud, SERIAL_8N1, simActiveRxPin, simActiveTxPin);
      if (simScanPassCnt < SIM_SCAN_COUNT) {
        Serial.printf("[SIM4G-UART] Dang quet Baud %lu bps (GPIO RX=%d, TX=%d). Gui 'AT'...\n",
                      (unsigned long)simActiveBaud, simActiveRxPin, simActiveTxPin);
        simScanPassCnt++;
        if (simScanPassCnt == SIM_SCAN_COUNT) {
          Serial.println(F("[SIM4G-UART] Chua phat hien SIM 4G -> Chuyen sang quet ngam moi 15s."));
        }
      }
      Serial2.println("AT");
      simScanIdx  = (uint8_t)((simScanIdx + 1) % SIM_SCAN_COUNT);
      simInitStep = 0;
    }
  } else {
    simScanPassCnt = 0;
    // Khi modem đã phản hồi online, chạy tuần tự các bước cấu hình mạng
    if (simInitStep < 8 && (now - simInitTick >= 1200)) {
      simInitTick = now;
      switch (simInitStep) {
        case 0: Serial2.println("ATE0"); break;
        case 1: Serial2.println("AT+CPIN?"); break;
        case 2: Serial2.println("AT+CSQ"); break;
        case 3: Serial2.println("AT+CGATT?"); break;
        case 4: Serial2.printf("AT+CGDCONT=1,\"IP\",\"%s\"\r\n", SIM_APN); break;
        case 5: Serial2.println("AT+NETOPEN"); break;
        case 6: Serial2.println("AT+HTTPINIT"); break;
        case 7:
          simNetOpen = true;
          Serial.printf("[SIM4G] Da cau hinh APN '%s' va mo data. San sang day Cloud.\n", SIM_APN);
          break;
      }
      simInitStep++;
    } else if (simGsState == SIM_GS_IDLE && simSmsState == SMS_IDLE && (now - lastSimPingMs >= 10000)) {
      lastSimPingMs = now;
      Serial2.println("AT+CSQ");
    }
  }

  bool loraLost = (now - lastCmdRxTime > LORA_FALLBACK_4G_MS);
  is4GFallback  = loraLost && simModemOnline;
  bool turboActive = sim4gTurboEnabled && simModemOnline && simNetOpen &&
                     (is4GFallback || usvActiveLinkTier != LINK_WIFI_DIRECT);
  unsigned long gsInterval = turboActive ? TRI_LINK_SIM4G_TURBO_MS :
                             (is4GFallback ? max(6000UL, simActivePushIntervalMs) : simActivePushIntervalMs);

  bool urlConfigured = isValidGoogleScriptUrl(urlLocal);
  bool cloudUrlConfigured = isValidCloudServerUrl(srvUrlLocal);
  unsigned long wifiCloudOkSnap = lastWifiCloudServerOkMs;
  bool wifiStaCloudPushing = (WiFi.status() == WL_CONNECTED) && !usvStaJoinedGcs &&
                             !otaInProgress && !batTier3CutoffActive &&
                             (wifiCloudOkSnap != 0 && (now - wifiCloudOkSnap < 10000UL));

  if (simModemOnline && simNetOpen && simSmsState == SMS_IDLE) {
  static bool bbDrainToggle = false;
  switch (simGsState) {
    case SIM_GS_IDLE: {
      bool pendPrfSnap = false;
      portENTER_CRITICAL(&dataMux);
      pendPrfSnap = pendingGsProfile;
      portEXIT_CRITICAL(&dataMux);
      unsigned long bbMinGap = turboActive ? 1800UL : 2600UL;
      bool gsBbDue = (urlConfigured && hasBlackboxRecords() && (now - lastSimTx >= bbMinGap));
      bool cloudPostDue = cloudUrlConfigured && !wifiStaCloudPushing &&
                          (lastSimCloudPostMs == 0 || (now - lastSimCloudPostMs >= 4000UL));

      if (!pendPrfSnap && !gsBbDue && cloudPostDue) {
        static char simRawJsonTmp[1280];
        bool builtOk = buildUsvCloudIngestJson(simRawJsonTmp, sizeof(simRawJsonTmp));
        if (builtOk && isFirebaseRtdbUrl(srvUrlLocal)) {
          builtOk = wrapFirebaseRtdbPayload(simRawJsonTmp, srvKeyLocal, simCloudJsonBuf, sizeof(simCloudJsonBuf));
        } else if (builtOk) {
          copyStringSafe(simCloudJsonBuf, sizeof(simCloudJsonBuf), simRawJsonTmp);
        }
        if (builtOk) {
          lastSimCloudPostMs      = now;
          currentGsIsCloudPost    = true;
          currentGsIsPrf          = false;
          currentGsIsBlackbox     = false;
          bbCommitPending         = false;
          simHttpDataDownloadSeen = false;
          simGsState              = SIM_GS_TERM_PREV;
          simGsStepTick           = now;
        }
      } else if (pendPrfSnap || (now - lastSimTx >= gsInterval) || gsBbDue) {
        unsigned long prevSimTx = lastSimTx;
        lastSimTx           = now;
        currentGsIsCloudPost = false;
        portENTER_CRITICAL(&dataMux);
        currentGsIsPrf      = pendingGsProfile;
        pendingGsProfile    = false;
        portEXIT_CRITICAL(&dataMux);
        currentGsIsBlackbox = false;
        bbCommitPending     = false;
        if (!currentGsIsPrf && urlConfigured && hasBlackboxRecords() && (now - prevSimTx < gsInterval || !is4GFallback)) {
          // Dong bo bu du lieu Hop den LittleFS (doc lap voi usvTxSeq de van xa khi mat LoRa)
          bbDrainToggle = !bbDrainToggle;
          if (bbDrainToggle && peekNextBlackboxPayload(bbQueryBuf, sizeof(bbQueryBuf), &bbPendingNextOffset)) {
            currentGsIsBlackbox = true;
            bbCommitPending     = true;
          }
        }

        if (urlConfigured) {
          simGsState    = SIM_GS_TERM_PREV;
          simGsStepTick = now;
        } else {
          bbCommitPending = false;
          Serial2.println("AT+CSQ");
        }
      }
      break;
    }

    case SIM_GS_TERM_PREV:
      if (now - simGsStepTick >= 100) {
        Serial2.println("AT+HTTPTERM");
        simGsState    = SIM_GS_HTTPINIT;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPINIT:
      if (now - simGsStepTick >= 250) {
        Serial2.println("AT+HTTPINIT");
        if (currentGsIsCloudPost && strncmp(srvUrlLocal, "https://", 8) != 0) {
          simGsState = SIM_GS_HTTPSSL;
        } else {
          simGsState = SIM_GS_SSL_CFG;
        }
        simGsStepTick = now;
      }
      break;

    case SIM_GS_SSL_CFG:
      // S-04: Cấu hình SSL/TLS 1.2 & bỏ qua xác thực CA cho SIM A7680C khi gọi HTTPS
      if (now - simGsStepTick >= 150) {
        Serial2.println("AT+CSSLCFG=\"sslversion\",0,3");
        Serial2.println("AT+CSSLCFG=\"authmode\",0,0");
        simGsState    = SIM_GS_HTTPSSL;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPSSL:
      if (now - simGsStepTick >= 150) {
        bool useSsl = !currentGsIsCloudPost || (strncmp(srvUrlLocal, "https://", 8) == 0);
        Serial2.println(useSsl ? "AT+HTTPSSL=1" : "AT+HTTPSSL=0");
        simGsState    = currentGsIsCloudPost ? SIM_GS_HTTPPARA_URL : SIM_GS_HTTPPARA_REDIR;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPPARA_REDIR:
      // S-04: Bật tự động theo dõi HTTP 302 Redirect từ script.google.com sang script.googleusercontent.com
      if (now - simGsStepTick >= 150) {
        Serial2.println("AT+HTTPPARA=\"REDIR\",1");
        simGsState    = SIM_GS_HTTPPARA_URL;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPPARA_URL:
      if (now - simGsStepTick >= 300) {
        if (currentGsIsCloudPost) {
          if (isFirebaseRtdbUrl(srvUrlLocal)) {
            char rtdbUrl[220];
            if (buildFirebaseRtdbNodeUrl(srvUrlLocal, "esp32_s3", rtdbUrl, sizeof(rtdbUrl))) {
              Serial2.printf("AT+HTTPPARA=\"URL\",\"%s\"\r\n", rtdbUrl);
            } else {
              Serial2.printf("AT+HTTPPARA=\"URL\",\"%s\"\r\n", srvUrlLocal);
            }
          } else {
            Serial2.printf("AT+HTTPPARA=\"URL\",\"%s\"\r\n", srvUrlLocal);
          }
          simGsState    = SIM_GS_HTTPPARA_POST_HDR;
          simGsStepTick = now;
          break;
        }
        char fullUrl[760];
        bool alarmNow = ((vAlerts & (ALERT_MOTOR_JAM | ALERT_HIGH_TILT | ALERT_WATER_QUAL | ALERT_LOW_BATTERY)) != 0) &&
                        (now - lastAlarmPushMs >= GSHEETS_ALARM_COOLDOWN_MS);
        if (alarmNow) lastAlarmPushMs = now;

        if (currentGsIsBlackbox && bbQueryBuf[0] != '\0') {
          snprintf(
            fullUrl, sizeof(fullUrl),
            "AT+HTTPPARA=\"URL\",\"%s?mode=tele&%s&fw=%s\"",
            urlLocal, bbQueryBuf, FW_VERSION
          );
          currentGsIsBlackbox = false;
        } else if (currentGsIsPrf) {
          snprintf(
            fullUrl, sizeof(fullUrl),
            "AT+HTTPPARA=\"URL\",\"%s?mode=profile&ph1=%.2f&tds1=%.0f&ntu1=%.0f&t1=%.1f&do1=%.2f"
            "&ph2=%.2f&tds2=%.0f&ntu2=%.0f&t2=%.1f&do2=%.2f"
            "&ph3=%.2f&tds3=%.0f&ntu3=%.0f&t3=%.1f&do3=%.2f&src=SIM4G_S3&fw=%s\"",
            urlLocal,
            s1.ph, s1.tds, s1.ntu, s1.temp, s1.doMgL,
            s2.ph, s2.tds, s2.ntu, s2.temp, s2.doMgL,
            s3.ph, s3.tds, s3.ntu, s3.temp, s3.doMgL,
            FW_VERSION
          );
        } else {
          int hwPct = 0;
          for (int i = 0; i < HW_TOTAL_COMPONENTS; i++) if (vHwMask & (1U << i)) hwPct++;
          hwPct = (hwPct * 100) / HW_TOTAL_COMPONENTS;
          snprintf(
            fullUrl, sizeof(fullUrl),
            "AT+HTTPPARA=\"URL\",\"%s?mode=tele&seq=%lu&ph=%.2f&do=%.2f&tds=%.0f&ntu=%.0f"
            "&temp=%.1f&watt=%.1f&amp=%.2f&bat=%.2f&roll=%.1f&pitch=%.1f&hdg=%.0f"
            "&lat=%.5f&lng=%.5f&hw=%d&hwm=%u&alr=%u&wqi=%d&alarm=%d&flags2=%u&fw=%s&src=%s"
            "&ec=%.0f&dep=%.2f&sats=%u&spd=%.2f&alt=%.1f&homed=%.1f&tgthdg=%.0f"
            "&dist=%.0f&distf=%.0f&distl=%.0f&distr=%.0f&solv=%.1f&bstv=%.1f&solw=%.1f&samp=%.2f&pwrst=%u"
            "&qcvn=%s&mah=%d&min=%d&leak=%d&rtca=%d\"",
            urlLocal, (unsigned long)usvTxSeq,
            vPH, vDO, vTDS, vNTU, vTemp, vBat * vAmp, vAmp, vBat,
            vRoll, vPitch, vHdg, vLat, vLng, hwPct, (unsigned int)vHwMask, (unsigned int)vAlerts, vWQI,
            alarmNow ? 1 : 0, (unsigned int)vFlags2, FW_VERSION,
            is4GFallback ? "SIM4G_FALLBACK" : "SIM4G_S3",
            vEC, vDepth, (unsigned int)vSats, vSpd, vAlt, vHomeDist, vTgtHdg,
            vDistCm, vDistF, vDistL, vDistR, vSolV, vBstV, vSolW, vSAmp, (unsigned int)vPwrSt,
            getQcvn08RankCode(valQcvnGrade), (int)coulombState.remainingMah,
            coulombState.estRemainMin, leakAlertActive ? 1 : 0, rtcaWaterAnomaly ? 1 : 0
          );
        }
        Serial2.println(fullUrl);
        simGsState    = SIM_GS_HTTPACTION;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPPARA_POST_HDR:
      if (now - simGsStepTick >= 150) {
        Serial2.println("AT+HTTPPARA=\"CONTENT\",\"application/json\"");
        if (isFirebaseRtdbUrl(srvUrlLocal)) {
          Serial2.println("AT+HTTPPARA=\"USERDATA\",\"X-HTTP-Method-Override: PUT\"");
        } else if (srvKeyLocal[0] != '\0' && isSafeAtString(srvKeyLocal)) {
          Serial2.printf("AT+HTTPPARA=\"USERDATA\",\"X-USV-Key: %s\"\r\n", srvKeyLocal);
        }
        simGsState    = SIM_GS_HTTPDATA_CMD;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPDATA_CMD:
      if (now - simGsStepTick >= 250) {
        simHttpDataDownloadSeen = false;
        Serial2.printf("AT+HTTPDATA=%u,5000\r\n", (unsigned int)strlen(simCloudJsonBuf));
        simGsState    = SIM_GS_HTTPDATA_BODY;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPDATA_BODY:
      if (simHttpDataDownloadSeen) {
        Serial2.print(simCloudJsonBuf);
        simHttpDataDownloadSeen = false;
        simGsState    = SIM_GS_HTTPACTION;
        simGsStepTick = now;
      } else if (now - simGsStepTick >= 2000) {
        portENTER_CRITICAL(&dataMux);
        usvSrvLastHttp = -2;
        usvSrvPushFailCnt++;
        portEXIT_CRITICAL(&dataMux);
        simGsState    = SIM_GS_HTTPTERM;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPACTION:
      if (now - simGsStepTick >= 350) {
        Serial2.println(currentGsIsCloudPost ? "AT+HTTPACTION=1" : "AT+HTTPACTION=0");
        simGsState    = SIM_GS_WAIT_RESPONSE;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_WAIT_RESPONSE:
      if (now - simGsStepTick >= SIM_HTTP_TIMEOUT_MS) {
        if (currentGsIsCloudPost) {
          portENTER_CRITICAL(&dataMux);
          usvSrvLastHttp = -1;
          usvSrvPushFailCnt++;
          portEXIT_CRITICAL(&dataMux);
        } else {
          simGsFailCnt++;
          bbCommitPending = false;
        }
        simGsState    = SIM_GS_HTTPTERM;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPREAD:
      if (now - simGsStepTick >= 150) {
        Serial2.printf("AT+HTTPREAD=0,%d\r\n", constrain(simLastDataLen, 1, 128));
        simGsState    = SIM_GS_WAIT_READ;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_WAIT_READ:
      if (now - simGsStepTick >= 2000) {
        // Timeout đọc body HTTPREAD -> tính lỗi, không commit Blackbox
        simGsFailCnt++;
        bbCommitPending = false;
        simGsState    = SIM_GS_HTTPTERM;
        simGsStepTick = now;
      }
      break;

    case SIM_GS_HTTPTERM:
      if (now - simGsStepTick >= 200) {
        Serial2.println("AT+HTTPTERM");
        currentGsIsCloudPost = false;
        simGsState = SIM_GS_IDLE;
      }
      break;
  }
  } else {
    currentGsIsCloudPost = false;
    simGsState = SIM_GS_IDLE;
  }

  bool criticalEvent = (vAlerts & (ALERT_MOTOR_JAM | ALERT_HIGH_TILT | ALERT_WATER_QUAL | ALERT_LOW_BATTERY)) != 0;
  if (criticalEvent && !emergencyAlertSent) {
    emergencyAlertSent = true;
    Serial.printf("[SIM4G-ALARM] Canh bao khan cap: Flags=%u pH=%.2f DO=%.2f WQI=%d Bat=%.2fV\n",
                  (unsigned int)vAlerts, vPH, vDO, vWQI, vBat);
    // Fix #C9: Xếp hàng gửi tin nhắn SMS thật qua SIM A7680C khi đã cài đặt số điện thoại
    if (simModemOnline && strlen(smsAlertNumber) >= 8 && (now - lastSmsAlertMs >= 300000UL || lastSmsAlertMs == 0)) {
      snprintf(smsBodyText, sizeof(smsBodyText),
               "USV CANH BAO! Flg=%u pH=%.2f DO=%.1f WQI=%d Pin=%.2fV GPS=%.5f,%.5f",
               (unsigned int)vAlerts, vPH, vDO, vWQI, vBat, vLat, vLng);
      smsPending = true;
      lastSmsAlertMs = now;
    }
  } else if (!criticalEvent) {
    emergencyAlertSent = false;
  }

  // Máy trạng thái gửi SMS Non-blocking (chỉ chạy khi HTTP state đang IDLE)
  if (simGsState == SIM_GS_IDLE && simModemOnline && strlen(smsAlertNumber) >= 8) {
    switch (simSmsState) {
      case SMS_IDLE:
        if (smsPending) {
          smsPending  = false;
          simSmsState = SMS_CMGF;
          simSmsTick  = now;
        }
        break;
      case SMS_CMGF:
        if (now - simSmsTick >= 100) {
          Serial2.println("AT+CMGF=1");
          simSmsState = SMS_CMGS;
          simSmsTick  = now;
        }
        break;
      case SMS_CMGS:
        if (now - simSmsTick >= 300) {
          simSmsPromptSeen = false;
          Serial2.printf("AT+CMGS=\"%s\"\r\n", smsAlertNumber);
          simSmsState = SMS_BODY;
          simSmsTick  = now;
        }
        break;
      case SMS_BODY:
        if (simSmsPromptSeen) {
          Serial2.print(smsBodyText);
          Serial2.write(0x1A); // Ctrl+Z kết thúc tin nhắn SMS
          simSmsPromptSeen = false;
          simSmsState = SMS_WAIT;
          simSmsTick  = now;
          Serial.printf("[SIM4G-SMS] Da gui tin nhan canh bao toi %s\n", smsAlertNumber);
        } else if (now - simSmsTick >= 3000) {
          Serial2.write(0x1B); // ESC hủy lệnh SMS khi quá thời gian chờ dấu nhắc '>'
          simSmsState = SMS_IDLE;
          Serial.println(F("[SIM4G-SMS-WARN] Qua thoi gian cho '>' -> Gui ESC huy SMS."));
        }
        break;
      case SMS_WAIT:
        if (now - simSmsTick >= 3000) {
          simSmsState = SMS_IDLE;
        }
        break;
    }
  }
}


// =========================================================================
// 9B. TIỆN ÍCH CHẨN ĐOÁN QUA USB SERIAL (STATUS / LORA_DIAG / FACTORY_RESET)
// =========================================================================
void printStatusReport() {
  int hwCount = 0;
  for (int i = 0; i < HW_TOTAL_COMPONENTS; i++) if (hwHealthMask & (1U << i)) hwCount++;
  Serial.println(F("\n================ CHEMSTATION AI — STATUS v5.0 ================"));
  Serial.printf("FW:%s | Protocol:%d | Boot:#%lu | Uptime:%lu s\n",
                FW_VERSION, PROTOCOL_VERSION, (unsigned long)bootCount, millis() / 1000UL);
  Serial.printf("Battery: %.2fV (%d%%) | valid:%d | cells:%d(forced:%u) | cell:%.2fV\n",
                valVolt3S, calcBattery3SPercent(valVolt3S, forcedBatteryCells), (int)batValid,
                calcBatteryCellCount(valVolt3S, forcedBatteryCells), (unsigned int)forcedBatteryCells,
                calcBatteryCellVolt(valVolt3S, forcedBatteryCells));
  Serial.printf("Solar/Boost: Solar=%.2fV %.2fA (%.1fW) chg=%d | Boost=%.2fV ok=%d | Eco=%d | PwrSt=%u\n",
                valSolarVolt, valSolarAmp, valSolarWatt, (int)solarChargingActive,
                valBoostVolt, (int)boostHealthy, (int)solarEcoMode, (unsigned int)powerSystemState);
  Serial.printf("Distance: valid=%d min=%.1fcm (F=%.1f L=%.1f R=%.1f) | VL53L0X=%d | AvoidEn=%d state=%u\n",
                (int)distValid, valDistCm, valDistFrontCm, valDistLeftCm, valDistRightCm,
                (int)hasVL53L0X, (int)obstacleAvoidEnabled, (unsigned int)obsState);
  Serial.printf("Water: pH=%.2f TDS=%.0f NTU=%.0f Temp=%.1f DO=%.2f WQI=%d\n",
                valPH, valTDS, valNTU, valTemp, valDO, valWQI);
  Serial.printf("IMU: Roll=%.1f Pitch=%.1f Heading=%.0f | MPU:%d GY271:%d\n",
                valRoll, valPitch, valHeading, (int)hasMPU6050, (int)hasGY271);
  Serial.printf("GPS: fix:%d sats:%u hdop:%.1f lat=%.5f lng=%.5f alt=%.1fm spd=%.2fkm/h\n",
                (int)gpsFixValid, (unsigned int)gpsSats, gpsHdop, gpsLat, gpsLng, gpsAltM, gpsSpeedKmph);
  Serial.printf("Home: %.5f,%.5f | dist=%.1fm | returnHome:%d (FSM:%u)\n",
                homeGpsLat, homeGpsLng, homeDistanceM, (int)returnHomeActive, (unsigned int)rthState);
  Serial.printf("Winch: mode=%d depth=%.2fm mud=%d | AutoStage:%d\n",
                winchMode, winchDepthM, (int)mudBottomLatched, (int)autoStage);
  Serial.printf("Motor: cmd=%d cur=%d (MaxSafe:%d) | Rudder:%d | HeadingHold:%d target=%.0f\n",
                cmdMotor, curMotor, MOTOR_MAX_SAFE_PWM, cmdRudder, (int)headingHoldActive, targetHeadingDeg);
  Serial.printf("HW mask: 0x%04X (%d/%d) | ADC fault: 0x%04X | Alerts: 0x%02X | Flags2: 0x%04X\n",
                (unsigned int)hwHealthMask, hwCount, HW_TOTAL_COMPONENTS,
                (unsigned int)adcFaultMask, (unsigned int)systemAlertFlags, (unsigned int)flags2);
  printLoraDiagnostics();
  Serial.printf("WiFi OTA: %s | SSID_AP:%s (192.168.5.1) | STA:%s (%s IP:%s) | http://%s.local/update :%u\n",
                wifiOtaActive ? "BAT" : "TAT", USV_OTA_WIFI_SSID,
                usvStaSsid, (WiFi.status() == WL_CONNECTED) ? "OK" : "OFF",
                WiFi.localIP().toString().c_str(), USV_OTA_MDNS_HOST, (unsigned int)OTA_ARDUINO_PORT);
  Serial.printf("SIM4G: online=%d net=%d http=%d ok=%lu fail=%lu | APN:%s\n",
                (int)simModemOnline, (int)simNetOpen, simLastHttpCode,
                (unsigned long)simGsSuccessCnt, (unsigned long)simGsFailCnt, SIM_APN);
  Serial.printf("Google URL: %s\n", googleScriptUrl);
  Serial.printf("Calib: pH_ofs=%.3f pH_n=%.2f pH_v7=%.3f pH_slp=%.4f pH_slpA=%.4f Drift=%.1fmV(%s) TDS=%.3f NTU=%.1f BatRatio=%.3f ACS_0=%.3f | MagMount=%u YawOfs=%.1f° | SMS:%s\n",
                phCalibOffset, phRefNeutralVal, phRefVolt7, phSlopeVPerUnit, phSlopeAlk,
                phDriftMv, phDriftWarning ? "WARN" : "OK",
                tdsCalibFactor, ntuCalibOffset, batDividerRatio, acsZeroVolt,
                (unsigned)magMountMode, magYawOffsetDeg,
                smsAlertNumber[0] ? smsAlertNumber : "(chua dat)");
  Serial.printf("Security: RF_auth_fail=%lu (60s=%lu) | RAW_LOG=%d | RTCA pH(%.2f/%.2f/%u) TDS(%.1f/%.1f) NTU(%.1f/%.1f)\n",
                (unsigned long)rfAuthFailCount, (unsigned long)rfAuthFailWindowCnt,
                rawRtcaLogEnabled ? 1 : 0,
                rtcaPhInst, rtcaPhCum, (unsigned int)rtcaPhStreak,
                rtcaTdsInst, rtcaTdsCum, rtcaNtuInst, rtcaNtuCum);
  Serial.println(F("==============================================================\n"));
}

void factoryResetNvs() {
  Serial.println(F("[USV-CFG] DANG XOA TOAN BO CAU HINH NVS VA KHOI DONG LAI..."));
  nvsPrefs.clear();
  nvsPrefs.end();
  delay(300);
  ESP.restart();
}


// =========================================================================
// 9C. NẠP FIRMWARE QUA WI-FI (WEB /update + ArduinoOTA :3232)
// =========================================================================
const char USV_OTA_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="vi"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ChemStation USV S3 - Tri-Link &amp; X-Ray AP</title>
<style>
:root{--bg:#040c14;--card:#091622;--bd:#184058;--aqua:#00e8c6;--mint:#2aee92;--amb:#ffb224;--cor:#ff445c;--txt:#e6f6fa;--sub:#84a2ba}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font-family:system-ui,-apple-system,sans-serif;padding:12px}
.wrap{max-width:720px;margin:0 auto}.card{background:var(--card);border:1px solid var(--bd);border-radius:10px;padding:12px;margin-bottom:10px}
.hdr{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap;margin-bottom:8px}
h1{margin:0;font-size:1.02rem;color:var(--aqua)}h2{margin:0 0 8px;font-size:0.9rem;color:var(--aqua)}
.pill{display:inline-block;padding:3px 8px;border-radius:99px;font:700 0.72rem monospace;background:#0e2232;border:1px solid var(--aqua);color:var(--aqua)}
.tabs{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px}
.tab{padding:8px 6px;border-radius:8px;border:1px solid var(--bd);background:#0c1e30;color:var(--sub);font-weight:700;font-size:0.78rem;cursor:pointer;margin:0}
.tab.act{background:var(--aqua);color:#021512;border-color:var(--aqua)}.pane{display:none}.pane.act{display:block}
.grid{display:grid;grid-template-columns:repeat(2,1fr);gap:6px;font:0.78rem monospace}
@media(min-width:540px){.grid{grid-template-columns:repeat(3,1fr)}}
.kv{background:#06101b;border:1px solid #143248;border-radius:7px;padding:7px}.k{color:var(--sub);font-size:0.68rem}.v{color:#fff;font-weight:700;margin-top:2px;word-break:break-word}
.chips{display:flex;flex-wrap:wrap;gap:5px}.chip{padding:3px 7px;border-radius:6px;font:700 0.7rem monospace;border:1px solid var(--bd);background:#071320;color:var(--sub)}
.chip.ok{border-color:var(--mint);color:var(--mint)}.chip.bad{border-color:var(--cor);color:var(--cor);opacity:.75}
label{display:block;font-size:0.78rem;color:var(--sub);margin:8px 0 4px}
input,button,select{width:100%;padding:9px;border-radius:7px;border:1px solid #285270;background:#06101b;color:#fff;font-size:0.86rem}
button{background:var(--mint);color:#031510;font-weight:800;border:none;cursor:pointer;margin-top:8px}
button:disabled{opacity:.5;cursor:not-allowed}.btn2{background:#122a40;color:#dff8ff;border:1px solid #306080}.btnw{background:var(--amb);color:#1a1000}.btnc{background:var(--cor);color:#fff}
.bgrid{display:grid;grid-template-columns:repeat(2,1fr);gap:6px}@media(min-width:520px){.bgrid{grid-template-columns:repeat(3,1fr)}}
.bar-bg{width:100%;height:12px;background:#050d16;border-radius:99px;overflow:hidden;border:1px solid var(--bd);margin-top:8px;display:none}
.bar{height:100%;width:0%;background:linear-gradient(90deg,var(--aqua),var(--mint));transition:width .15s}
#msg,#wmsg,#cmsg{margin-top:8px;font:0.8rem monospace;min-height:18px}.ok{color:var(--mint)}.err{color:var(--cor)}.warn{color:var(--amb)}
code{background:#050d16;padding:1px 4px;border-radius:4px;color:var(--aqua)}
</style></head><body><div class="wrap">
<div class="card">
  <div class="hdr"><h1>🚤 USV PHAO S3 — TRI-LINK &amp; X-RAY AP</h1><span class="pill" id="p_link">LINK: --</span></div>
  <div class="tabs">
    <button class="tab act" onclick="swTab(0,this)">1. Tri-Link &amp; Nước</button>
    <button class="tab" onclick="swTab(1,this)">2. X-Ray Phần Cứng</button>
    <button class="tab" onclick="swTab(2,this)">3. Điều Khiển &amp; OTA</button>
  </div>
  <div id="pane0" class="pane act">
    <div class="grid">
      <div class="kv"><div class="k">Tri-Link / Handover</div><div class="v" id="d_tri">-</div></div>
      <div class="kv"><div class="k">Wi-Fi UDP (RX/TX)</div><div class="v" id="d_wudp">-</div></div>
      <div class="kv"><div class="k">LoRa &amp; Auth Fail</div><div class="v" id="d_lora">-</div></div>
      <div class="kv"><div class="k">SIM 4G LTE Turbo</div><div class="v" id="d_4g">-</div></div>
      <div class="kv"><div class="k">pH / DO / WQI</div><div class="v" id="d_wat1">-</div></div>
      <div class="kv"><div class="k">TDS / NTU / Temp</div><div class="v" id="d_wat2">-</div></div>
      <div class="kv"><div class="k">L298N Kép (L / R)</div><div class="v" id="d_mot">-</div></div>
      <div class="kv"><div class="k">LiDAR / JSN / HC-SR04 #2</div><div class="v" id="d_dist">-</div></div>
      <div class="kv"><div class="k">DHT11 Không khí / Khoang</div><div class="v" id="d_dht">-</div></div>
      <div class="kv"><div class="k">Tời &amp; Công tắc CT</div><div class="v" id="d_win">-</div></div>
    </div>
  </div>
  <div id="pane1" class="pane">
    <div class="grid" style="margin-bottom:8px">
      <div class="kv"><div class="k">Pin / SOC / Còn lại</div><div class="v" id="x_bat">-</div></div>
      <div class="kv"><div class="k">Solar / Boost INA219</div><div class="v" id="x_pwr">-</div></div>
      <div class="kv"><div class="k">ADC 5 kênh (mV)</div><div class="v" id="x_adc">-</div></div>
      <div class="kv"><div class="k">pH 3-Điểm &amp; Drift</div><div class="v" id="x_phcal">-</div></div>
      <div class="kv"><div class="k">Chip S3 / Heap / Uptime</div><div class="v" id="x_sys">-</div></div>
      <div class="kv"><div class="k">Blackbox / Leak / RTCA</div><div class="v" id="x_bb">-</div></div>
    </div>
    <h2>Bus I2C (0x0D..0x76) &amp; 16 Linh Kiện</h2>
    <div class="chips" id="x_i2c"></div>
    <div class="chips" id="x_hw" style="margin-top:6px"></div>
  </div>
  <div id="pane2" class="pane">
    <label for="tok">Mã xác thực quản trị / OTA Token</label>
    <input id="tok" type="password" placeholder="Nhập Token GCS/USV">
    <h2>Điều Khiển &amp; Hiệu Chuẩn Trực Tiếp</h2>
    <div class="bgrid">
      <button class="btn2" onclick="sendCmd('trilink=0')">📶 Tri-Link AUTO</button>
      <button class="btn2" onclick="sendCmd('trilink=2')">📡 Chỉ LoRa/4G</button>
      <button class="btn2" onclick="sendCmd('sim4g_turbo=1')">⚡ 4G Turbo BẬT</button>
      <button class="btn2" onclick="sendCmd('cal_ph=401')">🧪 Chuẩn pH 4.01</button>
      <button class="btn2" onclick="sendCmd('cal_ph=686')">🧪 Chuẩn pH 6.86</button>
      <button class="btn2" onclick="sendCmd('cal_ph=918')">🧪 Chuẩn pH 9.18</button>
      <button onclick="sendCmd('auto3=1')">🌊 Auto 3 Tầng</button>
      <button class="btn2" onclick="sendCmd('save_home=1')">⚓ Lưu Home GPS</button>
      <button class="btnc" onclick="sendCmd('estop=1')">🛑 E-STOP PHANH</button>
    </div>
    <div id="cmsg"></div>
    <hr style="border:0;border-top:1px solid var(--bd);margin:12px 0">
    <h2>📦 NẠP FIRMWARE (.BIN) QUA WI-FI OTA</h2>
    <div class="grid" style="margin-bottom:6px">
      <div class="kv"><div class="k">Firmware</div><div class="v" id="s_fw">-</div></div>
      <div class="kv"><div class="k">IP STA / AP</div><div class="v" id="s_ip">-</div></div>
      <div class="kv"><div class="k">LoRa &amp; Pin</div><div class="v" id="s_bat">-</div></div>
      <div class="kv"><div class="k">Siêu âm F/L/R</div><div class="v" id="s_son">-</div></div>
    </div>
    <label for="fw">Chọn file firmware.bin</label>
    <input id="fw" type="file" accept=".bin">
    <button id="btnUp" onclick="startOta()">BẮT ĐẦU NẠP FIRMWARE</button>
    <div class="bar-bg" id="barBg"><div class="bar" id="bar"></div></div>
    <div id="msg"></div>
    <details style="margin-top:10px"><summary>⚙️ Cài đặt Wi-Fi Router STA 2.4GHz</summary>
      <button type="button" class="btn2" id="btnScan" onclick="scanWifi()">🔍 QUÉT WI-FI 2.4GHz XUNG QUANH</button>
      <select id="wlist" onchange="if(this.value)document.getElementById('ssid').value=this.value" style="display:none;margin-top:8px"></select>
      <label for="ssid">Tên Wi-Fi (SSID)</label><input id="ssid" placeholder="VD: Ten Wi-Fi">
      <label for="pass">Mật khẩu Wi-Fi</label><input id="pass" type="password">
      <button class="btn2" onclick="saveWifi()">LƯU &amp; KẾT NỐI</button><div id="wmsg"></div>
    </details>
  </div>
</div></div>
<script>
const tokEl=document.getElementById('tok');tokEl.value=sessionStorage.getItem('usv_ota_token')||'';
let uploading=false;
const I2C_N=[['0x0D GY271'],['0x10 TFmini'],['0x36 AS5600'],['0x40 INASol'],['0x41 INABst'],['0x48 ADS1115'],['0x68 MPU6050'],['0x76 MS5837']];
const HW_N=['DS18','pH','TDS','NTU','ACS','BAT','MPU','GY','LoRa','4G','GPS','Dist','Sol','Bst','DHT','LiDAR'];
function swTab(i,btn){
  document.querySelectorAll('.tab').forEach((b,idx)=>b.classList.toggle('act',idx===i));
  document.querySelectorAll('.pane').forEach((p,idx)=>p.classList.toggle('act',idx===i));
}
async function pollStatus(){
  if(uploading)return;
  try{
    const [rs,rd]=await Promise.all([fetch('/api/status'),fetch('/api/diag')]);
    if(rs.ok){
      const s=await rs.json();
      document.getElementById('s_fw').textContent=s.fw+' ('+Math.round(s.heap/1024)+'KB)';
      document.getElementById('s_ip').textContent=(s.sta_ok?(s.sta_ssid+' '+s.sta_ip+' '+s.wifi_rssi+'dBm'):'STA OFF')+' | AP:'+s.ap_ip;
      document.getElementById('s_bat').textContent=(s.lora_ok?'OK':'ERR')+' | '+s.bat.toFixed(2)+'V';
      document.getElementById('s_son').textContent='F:'+s.dist_f.toFixed(0)+' L:'+s.dist_l.toFixed(0)+' R:'+s.dist_r.toFixed(0)+'cm';
      const ss=document.getElementById('ssid');if(ss&&!ss.value&&s.sta_ssid)ss.value=s.sta_ssid;
    }
    if(rd.ok){
      const d=await rd.json();
      document.getElementById('p_link').textContent='LINK: '+d.active_link+' | HO#'+d.handover_cnt;
      document.getElementById('d_tri').textContent=d.active_link+' ('+d.last_handover+') M'+d.trilink_mode;
      document.getElementById('d_wudp').textContent=d.wifi_rx+' / '+d.wifi_tx+' ('+d.wifi_rssi+'dBm)';
      document.getElementById('d_lora').textContent='P'+d.lora_prof+' TX:'+d.lora_tx_ok+' CRC:'+d.lora_crc_err+' AuthF:'+d.rf_auth_fail;
      document.getElementById('d_4g').textContent=(d.sim4g_online?'ON':'OFF')+' Net:'+(d.sim4g_net?1:0)+' Trb:'+(d.sim4g_turbo?1:0)+' OK:'+d.sim4g_ok+'/F:'+d.sim4g_fail;
      document.getElementById('d_wat1').textContent=d.ph.toFixed(2)+' | '+d.do.toFixed(2)+'mg/L | WQI '+d.wqi;
      document.getElementById('d_wat2').textContent=d.tds.toFixed(0)+'ppm | '+d.ntu.toFixed(0)+'NTU | '+d.temp.toFixed(1)+'C';
      document.getElementById('d_mot').textContent=d.mot_l+' / '+d.mot_r+' PWM';
      document.getElementById('d_dist').textContent='LD:'+d.lidar_cm.toFixed(0)+'('+Number(d.lidar_hz||0).toFixed(1)+'Hz) F:'+d.dist_f.toFixed(0)+' SR04:'+(d.hcsr04_ok?Number(d.hcsr04_cm||0).toFixed(0)+'cm':'--');
      document.getElementById('d_dht').textContent=d.dht_ok?(Number(d.air_temp||0).toFixed(1)+'C | '+Number(d.air_hum||0).toFixed(0)+'% | DP:'+Number(d.dew_point||0).toFixed(1)+'C'+(d.hull_cond_warn?' NGUNG_TU!':'')):'CHUA CAM';
      document.getElementById('d_win').textContent=d.depth_m.toFixed(2)+'m | CT1:'+d.ct1+' CT2:'+d.ct2;
      document.getElementById('x_bat').textContent=d.bat.toFixed(2)+'V ('+d.soc_pct+'% '+d.mah_rem.toFixed(0)+'mAh ~'+d.min_rem+'m)';
      document.getElementById('x_pwr').textContent='Sol:'+d.solar_v.toFixed(1)+'V/'+d.solar_w.toFixed(1)+'W | Bst:'+d.boost_v.toFixed(1)+'V';
      document.getElementById('x_adc').textContent=d.adc_mv.join('/')+' | Flt:0x'+d.adc_fault.toString(16)+' ADS:'+d.ads1115;
      document.getElementById('x_phcal').textContent='Acid:'+d.ph_slope_acid.toFixed(3)+' Alk:'+d.ph_slope_alk.toFixed(3)+' Drift:'+d.ph_drift_mv.toFixed(1)+'mV';
      document.getElementById('x_sys').textContent=d.chip_temp.toFixed(1)+'C | '+Math.round(d.heap/1024)+'K (Min '+Math.round(d.min_heap/1024)+'K) | '+d.uptime+'s';
      document.getElementById('x_bb').textContent='BB:'+(d.bb_pending?1:0)+' | Leak:'+d.leak+' | RTCA:'+d.rtca_anom;
      document.getElementById('x_i2c').innerHTML=I2C_N.map((n,i)=>'<span class="chip '+((d.i2c_mask&(1<<i))?'ok':'bad')+'">'+n[0]+'</span>').join('');
      document.getElementById('x_hw').innerHTML=HW_N.map((n,i)=>'<span class="chip '+((d.hw_mask&(1<<i))?'ok':'bad')+'">'+n+'</span>').join('');
    }
  }catch(e){}
}
pollStatus();setInterval(pollStatus,2000);
async function sendCmd(qs){
  const tok=(tokEl.value||'').trim(),cm=document.getElementById('cmsg');
  if(!tok){cm.className='err';cm.textContent='Nhập Token trước khi gửi lệnh!';return;}
  sessionStorage.setItem('usv_ota_token',tok);
  try{
    const r=await fetch('/api/cmd?'+qs,{method:'POST',headers:{'X-GCS-Token':tok}});
    const t=await r.text();cm.className=r.ok?'ok':'err';cm.textContent=t;pollStatus();
  }catch(e){cm.className='err';cm.textContent='Lỗi kết nối AP!';}
}
function startOta(){
  const f=document.getElementById('fw').files[0];
  const tok=(tokEl.value||'').trim();
  const msg=document.getElementById('msg'),bar=document.getElementById('bar'),barBg=document.getElementById('barBg'),btn=document.getElementById('btnUp');
  if(!tok){msg.className='err';msg.textContent='Vui lòng nhập mã xác thực OTA!';return;}
  if(!f){msg.className='err';msg.textContent='Vui lòng chọn file firmware.bin!';return;}
  sessionStorage.setItem('usv_ota_token',tok);
  uploading=true;btn.disabled=true;barBg.style.display='block';bar.style.width='0%';
  msg.className='warn';msg.textContent='Đang dừng động cơ/tời và tải firmware lên Phao...';
  const fd=new FormData();fd.append('firmware',f,f.name);
  const x=new XMLHttpRequest();x.open('POST','/update',true);x.setRequestHeader('X-GCS-Token',tok);
  x.upload.onprogress=e=>{if(e.lengthComputable){const p=Math.round((e.loaded*100)/e.total);bar.style.width=p+'%';msg.textContent='Đang nạp Wi-Fi OTA: '+p+'%';}};
  x.onload=()=>{uploading=false;btn.disabled=false;if(x.status===200&&x.responseText.indexOf('OK')>=0){bar.style.width='100%';msg.className='ok';msg.textContent='✅ NẠP THÀNH CÔNG! Đang khởi động lại...';setTimeout(()=>location.reload(),7000);}else{msg.className='err';msg.textContent='❌ HTTP '+x.status+': '+x.responseText;}};
  x.onerror=()=>{uploading=false;btn.disabled=false;msg.className='err';msg.textContent='❌ Mất kết nối mạng!';};
  x.send(fd);
}
async function scanWifi(){
  const tok=(tokEl.value||'').trim(),bs=document.getElementById('btnScan'),wl=document.getElementById('wlist'),wm=document.getElementById('wmsg');
  if(!tok){wm.className='err';wm.textContent='Nhập Token trước khi quét Wi-Fi!';return;}
  bs.disabled=true;bs.textContent='⏳ Đang quét...';wm.textContent='';
  try{
    let r=await fetch('/api/wifi_scan',{headers:{'X-GCS-Token':tok}});
    for(let tries=0;r.status===202&&tries<6;tries++){await new Promise(res=>setTimeout(res,900));r=await fetch('/api/wifi_scan',{headers:{'X-GCS-Token':tok}});}
    if(r.status===401){wm.className='err';wm.textContent='Sai mã OTA Token!';bs.disabled=false;bs.textContent='🔍 QUÉT WI-FI 2.4GHz XUNG QUANH';return;}
    const d=await r.json();wl.innerHTML='<option value="">-- Chọn mạng Wi-Fi --</option>';
    (d.nets||[]).forEach(n=>{const o=document.createElement('option');o.value=n.ssid;o.textContent=n.ssid+' ('+n.rssi+'dBm,Ch'+n.ch+')';wl.appendChild(o);});
    wl.style.display='block';wm.className='ok';wm.textContent='Tìm thấy '+(d.nets?d.nets.length:0)+' mạng.';
  }catch(e){wm.className='err';wm.textContent='Lỗi quét Wi-Fi!';}
  bs.disabled=false;bs.textContent='🔍 QUÉT WI-FI 2.4GHz XUNG QUANH';
}
async function saveWifi(){
  const tok=(tokEl.value||'').trim(),ssid=document.getElementById('ssid').value.trim(),pass=document.getElementById('pass').value,wm=document.getElementById('wmsg');
  if(!tok||!ssid){wm.className='err';wm.textContent='Nhập Token và Tên Wi-Fi!';return;}
  sessionStorage.setItem('usv_ota_token',tok);
  try{const body=new URLSearchParams({ssid:ssid,pass:pass});const r=await fetch('/api/wifi',{method:'POST',headers:{'X-GCS-Token':tok,'Content-Type':'application/x-www-form-urlencoded'},body:body.toString()});wm.className=r.ok?'ok':'err';wm.textContent=await r.text();}catch(e){wm.className='err';wm.textContent='Lỗi kết nối!';}
}
</script></body></html>
)rawliteral";

void enterUsvOtaSafeMode() {
  otaInProgress = true;
  otaStartMs    = millis();
  cmdMotor      = 0;
  curMotor      = 0;
  cmdWinch      = 0;
  driveMotor(0);
  driveWinch(WINCH_CMD_STOP);
  ledcWrite(LIDAR_LEDC_CH, 0);
#if USE_DUAL_MOTOR_L298N == 0
  rudderServo.write(90);
#endif
  stopSirenPattern();
  setBuoyRgbLed(0, 30, 50); // Xanh dương/Cyan: Đang nạp Wi-Fi OTA
  esp_task_wdt_reset();
}

void exitUsvOtaSafeMode(bool errorFlash) {
  otaInProgress = false;
  if (errorFlash) {
    triggerLedFlash(50, 0, 0, 800);
  }
}

bool isUsvOtaAuthenticated() {
  if (strlen(usvOtaToken) == 0) return false;
  if (usvWebServer.hasHeader("X-GCS-Token")) {
    String h = usvWebServer.header("X-GCS-Token");
    h.trim();
    if (chemConstTimeEq(h.c_str(), usvOtaToken)) return true;
  }
  if (usvWebServer.authenticate("admin", usvOtaToken)) return true;
  return false;
}

static SemaphoreHandle_t usvWifiCtrlMutex = nullptr;
static volatile bool usvWifiTransitionPaused = false;
static volatile unsigned long usvWifiPausedAtMs = 0;
static volatile bool usvWifiCloudBusy = false;

void initUsvWifiCtrlMutex() {
  if (!usvWifiCtrlMutex) {
    usvWifiCtrlMutex = xSemaphoreCreateMutex();
  }
}

static void ensureUsvWifiCtrlMutex() {
  initUsvWifiCtrlMutex();
}

static bool lockUsvWifiCtrl(bool pauseCloud, TickType_t waitTicks = pdMS_TO_TICKS(150)) {
  if (pauseCloud) {
    usvWifiTransitionPaused = true;
    usvWifiPausedAtMs = millis();
  }
  ensureUsvWifiCtrlMutex();
  if (!usvWifiCtrlMutex) return true;
  return xSemaphoreTake(usvWifiCtrlMutex, waitTicks) == pdTRUE;
}

static void unlockUsvWifiCtrl(bool took, bool resumeCloud) {
  if (took && usvWifiCtrlMutex) xSemaphoreGive(usvWifiCtrlMutex);
  if (resumeCloud) usvWifiTransitionPaused = false;
}

void applyUsvStaCredentialsSafe(const char* ssid, const char* pass) {
  if (!ssid || ssid[0] == '\0') return;
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (took) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.begin(ssid, pass ? pass : "");
    WiFi.setTxPower(WIFI_POWER_15dBm);
  }
  unlockUsvWifiCtrl(took, true);
}

void shutdownUsvWifiSafe() {
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (took && !usvWifiCloudBusy) {
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
  }
  unlockUsvWifiCtrl(took, true);
}

int scanUsvWifiSafe(bool &outPausedSta) {
  curMotor = 0;
  cmdMotor = 0;
  driveMotor(0);
  driveWinch(WINCH_CMD_STOP);
  ledcWrite(LIDAR_LEDC_CH, 0);
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (!took || usvWifiCloudBusy) {
    unlockUsvWifiCtrl(took, true);
    outPausedSta = false;
    return WIFI_SCAN_FAILED;
  }
  outPausedSta = (WiFi.status() != WL_CONNECTED && strlen(usvStaSsid) > 0);
  if (outPausedSta) {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
  }
  esp_task_wdt_reset();
  WiFi.scanNetworks(true, false); // Non-blocking async scan
  unlockUsvWifiCtrl(took, false);
  return WIFI_SCAN_RUNNING;
}

void finishUsvWifiScan(bool pausedSta) {
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (took) {
    WiFi.scanDelete();
    if (pausedSta && strlen(usvStaSsid) > 0) {
      WiFi.setAutoReconnect(true);
      WiFi.begin(usvStaSsid, usvStaPass);
      WiFi.setTxPower(WIFI_POWER_15dBm);
    }
  }
  unlockUsvWifiCtrl(took, true);
}

static bool extractJsonField(const String& body, const char* key, String& outVal) {
  String pat = String("\"") + key + "\"";
  int k = body.indexOf(pat);
  if (k < 0) return false;
  int c = body.indexOf(':', k + pat.length());
  if (c < 0) return false;
  int q1 = body.indexOf('"', c + 1);
  if (q1 < 0) return false;
  int q2 = body.indexOf('"', q1 + 1);
  if (q2 < 0) return false;
  outVal = body.substring(q1 + 1, q2);
  return true;
}

static bool extractJsonIntField(const String& body, const char* key, int& outVal) {
  String pat = String("\"") + key + "\"";
  int k = body.indexOf(pat);
  if (k < 0) return false;
  int c = body.indexOf(':', k + pat.length());
  if (c < 0) return false;
  int i = c + 1;
  while (i < (int)body.length() && (body[i] == ' ' || body[i] == '\t' || body[i] == '"')) i++;
  if (i >= (int)body.length()) return false;
  char* endPtr = nullptr;
  long v = strtol(body.c_str() + i, &endPtr, 10);
  if (endPtr == body.c_str() + i) return false;
  outVal = (int)v;
  return true;
}

static void applyWifiJoyCommand(int thrPct, int strPct, int winchCmd) {
  unsigned long now = millis();
  thrPct = constrain(thrPct, -100, 100);
  strPct = constrain(strPct, -100, 100);
  int m = (thrPct * 255) / 100;
  int r = 90 + (strPct * 45) / 100;

  if (thrPct != 0 || strPct != 0) {
    virtualAnchorActive = false;
    returnHomeActive    = false;
    if (gridMissionActive) abortGridMission();
  }
  if (abs(r - 90) > 8) {
    headingHoldActive = false;
  }

  cmdMotor  = constrain(m, -255, 255);
  cmdRudder = constrain(r, 45, 135);
#if USE_DUAL_MOTOR_L298N
  if (obsState < OBS_WARN_SLOW && (!headingHoldActive || abs(cmdRudder - 90) > 8)) {
    applyDifferentialCommand(cmdMotor, cmdRudder);
  }
#else
  if (obsState < OBS_WARN_SLOW && (!headingHoldActive || abs(cmdRudder - 90) > 8)) {
    rudderServo.write(cmdRudder);
  }
#endif
  lastWifiJoyMs = (now > 0) ? now : 1UL;
  lastCmdRxTime = now;

  if (winchCmd >= 0 && winchCmd <= 3) {
    cmdWinch = winchCmd;
    applyWinchMotionCmd(cmdWinch);
  }
}

void setupUsvWebRoutes() {
  if (usvWebRoutesRegistered) return;
  usvWebRoutesRegistered = true;

  const char* headerKeys[] = {"X-GCS-Token"};
  usvWebServer.collectHeaders(headerKeys, 1);

  usvWebServer.on("/", HTTP_GET, []() {
    usvWebServer.send_P(200, "text/html", USV_OTA_HTML);
  });
  usvWebServer.on("/update", HTTP_GET, []() {
    usvWebServer.send_P(200, "text/html", USV_OTA_HTML);
  });
  usvWebServer.on("/api/status", HTTP_GET, []() {
    float batSnap, dF, dL, dR;
    portENTER_CRITICAL(&dataMux);
    batSnap = valVolt3S;
    dF = distFrontValid ? valDistFrontCm : 0.0f;
    dL = distLeftValid  ? valDistLeftCm  : 0.0f;
    dR = distRightValid ? valDistRightCm : 0.0f;
    portEXIT_CRITICAL(&dataMux);

    bool staOk = (WiFi.status() == WL_CONNECTED);
    char ssidEsc[110];
    chemJsonEscapeInto(ssidEsc, sizeof(ssidEsc), usvStaSsid);
    char json[420];
    snprintf(
      json, sizeof(json),
      "{\"fw\":\"%s\",\"board\":\"ESP32-S3 USV Buoy\",\"uptime\":%lu,\"heap\":%u,"
      "\"ap_ip\":\"%s\",\"sta_ip\":\"%s\",\"sta_ok\":%s,\"sta_ssid\":\"%s\",\"wifi_rssi\":%d,"
      "\"lora_ok\":%s,\"bat\":%.2f,\"dist_f\":%.1f,\"dist_l\":%.1f,\"dist_r\":%.1f,\"ota_port\":%u}",
      FW_VERSION, (unsigned long)(millis() / 1000UL), (unsigned int)ESP.getFreeHeap(),
      WiFi.softAPIP().toString().c_str(),
      staOk ? WiFi.localIP().toString().c_str() : "0.0.0.0",
      staOk ? "true" : "false", ssidEsc, staOk ? WiFi.RSSI() : 0,
      loraReady ? "true" : "false", batSnap, dF, dL, dR, (unsigned int)OTA_ARDUINO_PORT
    );
    usvWebServer.send(200, "application/json", json);
  });

  usvWebServer.on("/api/live", HTTP_GET, []() {
    float ph, tds, ntu, temp, amp, bat, roll, pitch, hdg, doVal, ecVal, depthM;
    float dF, dL, dR, lidarCm;
    double lat, lng;
    int wqi;
    uint8_t alerts;
    uint16_t f2;

    portENTER_CRITICAL(&dataMux);
    ph      = valPH;
    tds     = valTDS;
    ntu     = valNTU;
    temp    = valTemp;
    amp     = valAmp;
    bat     = valVolt3S;
    roll    = valRoll;
    pitch   = valPitch;
    hdg     = valHeading;
    doVal   = valDO;
    ecVal   = valEC;
    wqi     = valWQI;
    depthM  = winchDepthM;
    lat     = gpsLat;
    lng     = gpsLng;
    alerts  = systemAlertFlags;
    f2      = flags2;
    dF      = distFrontValid ? valDistFrontCm : 0.0f;
    dL      = distLeftValid  ? valDistLeftCm  : 0.0f;
    dR      = distRightValid ? valDistRightCm : 0.0f;
    lidarCm = hasTFminiPlus ? valLidarFrontCm : ((hasVL53L0X && distFrontValid) ? valDistFrontCm : 0.0f);
    portEXIT_CRITICAL(&dataMux);

    bool staOk  = (WiFi.status() == WL_CONNECTED);
    int rssi    = staOk ? WiFi.RSSI() : 0;
    bool udpOn  = (lastUdpPeerRxMs != 0 && (millis() - lastUdpPeerRxMs <= 8000UL));
    const char* linkStr = udpOn ? "WIFI_UDP" : (staOk ? "WIFI_STA" : "WIFI_AP");

    char json[768];
    snprintf(
      json, sizeof(json),
      "{\"ok\":true,\"seq\":%lu,\"uptime\":%lu,\"link\":\"%s\",\"wifi_rssi\":%d,"
      "\"mot_l\":%d,\"mot_r\":%d,\"tgt_l\":%d,\"tgt_r\":%d,\"cmd_m\":%d,\"cmd_r\":%d,"
      "\"winch\":%d,\"depth_m\":%.2f,\"bat\":%.2f,\"amp\":%.2f,"
      "\"ph\":%.2f,\"tds\":%.0f,\"ntu\":%.0f,\"temp\":%.1f,\"do\":%.2f,\"ec\":%.0f,\"wqi\":%d,"
      "\"roll\":%.1f,\"pitch\":%.1f,\"hdg\":%.0f,\"lat\":%.5f,\"lng\":%.5f,\"gps_fix\":%s,\"sats\":%u,\"spd\":%.1f,"
      "\"dist_f\":%.1f,\"dist_l\":%.1f,\"dist_r\":%.1f,\"lidar_cm\":%.1f,"
      "\"alerts\":%u,\"flags2\":%u}",
      (unsigned long)usvTxSeq, (unsigned long)(millis() / 1000UL), linkStr, rssi,
      curMotorL, curMotorR, targetMotorL, targetMotorR, cmdMotor, cmdRudder,
      (int)winchMode, depthM, bat, amp,
      ph, tds, ntu, temp, doVal, ecVal, wqi,
      roll, pitch, hdg, lat, lng, gpsFixValid ? "true" : "false", (unsigned int)gpsSats, gpsSpeedKmph,
      dF, dL, dR, lidarCm,
      (unsigned int)alerts, (unsigned int)f2
    );
    usvWebServer.send(200, "application/json", json);
  });

  usvWebServer.on("/api/diag", HTTP_GET, []() {
    float ph, tds, ntu, temp, doVal, bat, solV, solW, bstV, depthM;
    float dF, dL, dR, lidarCm, sonarFCm, slpAcid, slpAlk, driftMv, chipT;
    float ads0, ads1, ads2, ads3, adsS0, adsS1, adsS2, adsS3;
    float airT, airH, dewP, heatI, sr04Cm, sndSpd;
    int wqi, ct1, ct2;
    uint16_t hwM, adfM;
    bool sonarOk = false, dhtOk = false, condWarn = false, sr04Ok = false, rearStop = false;
    uint8_t dSrc = 0, adsMaskSnap = 0;
    portENTER_CRITICAL(&dataMux);
    ph = valPH; tds = valTDS; ntu = valNTU; temp = valTemp; doVal = valDO; wqi = valWQI;
    bat = valVolt3S; solV = valSolarVolt; solW = valSolarWatt; bstV = valBoostVolt;
    depthM = winchDepthM; ct1 = (trigBottomMud || mudBottomLatched) ? 1 : 0; ct2 = trigTopHome ? 1 : 0;
    dF = distFrontValid ? valDistFrontCm : 0.0f;
    dL = distLeftValid ? valDistLeftCm : 0.0f;
    dR = distRightValid ? valDistRightCm : 0.0f;
    sonarOk = sonarFrontRawValid;
    sonarFCm = sonarOk ? valSonarFrontCm : 0.0f;
    sr04Ok = hcsr04Valid;
    sr04Cm = sr04Ok ? valHcsr04Cm : 0.0f;
    rearStop = rearObstacleStopActive;
    sndSpd = valSoundSpeedMs;
    dhtOk = dht11Valid;
    airT = dhtOk ? valAirTemp : 0.0f;
    airH = dhtOk ? valAirHum : 0.0f;
    dewP = dhtOk ? valDewPoint : 0.0f;
    heatI = dhtOk ? valHeatIndex : 0.0f;
    condWarn = dhtOk && hullCondensationWarn;
    lidarCm = valLidarFrontCm;
    dSrc = distFrontSource;
    ads0 = valAdsMv[0]; ads1 = valAdsMv[1]; ads2 = valAdsMv[2]; ads3 = valAdsMv[3];
    adsS0 = valAdsSpanMv[0]; adsS1 = valAdsSpanMv[1]; adsS2 = valAdsSpanMv[2]; adsS3 = valAdsSpanMv[3];
    adsMaskSnap = adsChanValidMask;
    slpAcid = phSlopeVPerUnit; slpAlk = phSlopeAlk; driftMv = phDriftMv;
    hwM = hwHealthMask; adfM = adcFaultMask;
    chipT = (valS3ChipTemp > 1.0f) ? valS3ChipTemp : temperatureRead();
    portEXIT_CRITICAL(&dataMux);

    bool lidarOk = (lidarCm > 0.0f) || isYds2mdActive() || hasTFminiPlus || hasVL53L0X;
    float lidarHz = getYds2mdScanHz();
    uint16_t lidarRpm = 0; uint32_t lidarPktsOk = 0, lidarPktsBad = 0;
    getYds2mdStats(lidarRpm, lidarPktsOk, lidarPktsBad);
    const char *srcStr = (dSrc == 3) ? "FUSED" : ((dSrc == 2) ? "LIDAR" : ((dSrc == 1) ? "SONAR" : "NONE"));

    bool staOk = (WiFi.status() == WL_CONNECTED);
    char ssidEsc[80], reasonEsc[48];
    chemJsonEscapeInto(ssidEsc, sizeof(ssidEsc), usvStaSsid);
    chemJsonEscapeInto(reasonEsc, sizeof(reasonEsc), usvLastHandoverReason);
    float slopePctSnap = phElectrodeSlopePct;
    float thermMaxSnap = thermalMaxC;
    bool srvUrlSetSnap = false;
    unsigned long srvOkSnap = 0, srvFailSnap = 0;
    int srvHttpSnap = 0;
    portENTER_CRITICAL(&dataMux);
    srvUrlSetSnap = isValidCloudServerUrl(cloudServerUrl);
    srvOkSnap     = usvSrvPushOkCnt;
    srvFailSnap   = usvSrvPushFailCnt;
    srvHttpSnap   = usvSrvLastHttp;
    portEXIT_CRITICAL(&dataMux);
    char json[2816];
    snprintf(
      json, sizeof(json),
      "{\"ok\":true,\"active_link\":\"%s\",\"trilink_mode\":%u,\"handover_cnt\":%lu,\"last_handover\":\"%s\","
      "\"wifi_rx\":%lu,\"wifi_tx\":%lu,\"wifi_rssi\":%d,\"sta_ssid\":\"%s\",\"sta_ip\":\"%s\",\"ap_ip\":\"%s\","
      "\"lora_prof\":%u,\"lora_tx_ok\":%lu,\"lora_crc_err\":%lu,\"rf_auth_fail\":%lu,"
      "\"sim4g_online\":%s,\"sim4g_net\":%s,\"sim4g_turbo\":%s,\"sim4g_ok\":%lu,\"sim4g_fail\":%lu,\"sim4g_http\":%d,"
      "\"srv_url_set\":%s,\"srv_ok\":%lu,\"srv_fail\":%lu,\"srv_http\":%d,"
      "\"hw_mask\":%u,\"i2c_mask\":%u,\"adc_mv\":[%u,%u,%u,%u,%u],\"adc_fault\":%u,\"ads1115\":%d,"
      "\"ads_mv\":[%.1f,%.1f,%.1f,%.1f],\"ads_span_mv\":[%.1f,%.1f,%.1f,%.1f],\"ads_mask\":%u,"
      "\"ph_slope_acid\":%.4f,\"ph_slope_alk\":%.4f,\"ph_drift_mv\":%.1f,\"ph_drift_warn\":%s,\"rtca_anom\":%d,"
      "\"phSlopePct\":%.1f,\"lakeMaxSafeDepthM\":%.2f,\"drActive\":%s,\"thermalMaxC\":%.1f,\"loraReady\":%s,\"binMode\":%u,"
      "\"ph\":%.2f,\"tds\":%.0f,\"ntu\":%.0f,\"temp\":%.1f,\"do\":%.2f,\"wqi\":%d,"
      "\"bat\":%.2f,\"soc_pct\":%d,\"mah_rem\":%.1f,\"min_rem\":%d,\"solar_v\":%.1f,\"solar_w\":%.1f,\"boost_v\":%.1f,\"power_state\":%u,"
      "\"leak\":%d,\"mot_l\":%d,\"mot_r\":%d,\"lidar_cm\":%.1f,\"lidar_ok\":%s,\"lidar_hz\":%.1f,\"lidar_rpm\":%u,\"lidar_pwm\":%u,\"lidar_pkts_ok\":%lu,\"lidar_pkts_bad\":%lu,"
      "\"sonar_f_cm\":%.1f,\"sonar_ok\":%s,\"hcsr04_ok\":%s,\"hcsr04_cm\":%.1f,\"rear_obs_stop\":%s,\"sound_spd_ms\":%.2f,"
      "\"dht_ok\":%s,\"air_temp\":%.1f,\"air_hum\":%.1f,\"dew_point\":%.1f,\"heat_idx\":%.1f,\"hull_cond_warn\":%s,"
      "\"dist_src\":\"%s\",\"dist_f\":%.1f,\"dist_l\":%.1f,\"dist_r\":%.1f,"
      "\"depth_m\":%.2f,\"ct1\":%d,\"ct2\":%d,\"heap\":%u,\"min_heap\":%u,\"chip_temp\":%.1f,\"cpu_mhz\":%lu,\"uptime\":%lu,\"bb_pending\":%s}",
      getActiveLinkTierName((uint8_t)usvActiveLinkTier), (unsigned int)usvTriLinkMode,
      (unsigned long)usvHandoverCount, reasonEsc,
      (unsigned long)usvWifiUdpRxCnt, (unsigned long)usvWifiUdpTxCnt, staOk ? WiFi.RSSI() : 0,
      ssidEsc, staOk ? WiFi.localIP().toString().c_str() : "0.0.0.0", WiFi.softAPIP().toString().c_str(),
      (unsigned int)currentLoraProfile, (unsigned long)loraTxOkCnt, (unsigned long)loraHwCrcErrCnt, (unsigned long)rfAuthFailCount,
      simModemOnline ? "true" : "false", simNetOpen ? "true" : "false", sim4gTurboEnabled ? "true" : "false",
      (unsigned long)simGsSuccessCnt, (unsigned long)simGsFailCnt, simLastHttpCode,
      srvUrlSetSnap ? "true" : "false", srvOkSnap, srvFailSnap, srvHttpSnap,
      (unsigned int)hwM, (unsigned int)usvI2cFoundMask,
      (unsigned int)diagPH.mv, (unsigned int)diagTDS.mv, (unsigned int)diagNTU.mv, (unsigned int)diagACS.mv, (unsigned int)diagBAT.mv,
      (unsigned int)adfM, hasADS1115 ? 1 : 0,
      ads0, ads1, ads2, ads3, adsS0, adsS1, adsS2, adsS3, (unsigned int)adsMaskSnap,
      slpAcid, slpAlk, driftMv, phDriftWarning ? "true" : "false", rtcaWaterAnomaly ? 1 : 0,
      slopePctSnap, lakeMaxSafeDepthM, drActive ? "true" : "false", thermMaxSnap, loraReady ? "true" : "false", (unsigned int)usvBinaryTeleMode,
      ph, tds, ntu, temp, doVal, wqi,
      bat, coulombState.socPct, coulombState.remainingMah, coulombState.estRemainMin, solV, solW, bstV, (unsigned int)powerSystemState,
      leakAlertActive ? 1 : 0, curMotorL, curMotorR, lidarCm, lidarOk ? "true" : "false", lidarHz, (unsigned int)lidarRpm, (unsigned int)getYds2mdPwm(), (unsigned long)lidarPktsOk, (unsigned long)lidarPktsBad,
      sonarFCm, sonarOk ? "true" : "false", sr04Ok ? "true" : "false", sr04Cm, rearStop ? "true" : "false", sndSpd,
      dhtOk ? "true" : "false", airT, airH, dewP, heatI, condWarn ? "true" : "false",
      srcStr, dF, dL, dR,
      depthM, ct1, ct2, (unsigned int)ESP.getFreeHeap(), (unsigned int)esp_get_minimum_free_heap_size(),
      chipT, (unsigned long)getCpuFrequencyMhz(), (unsigned long)(millis() / 1000UL),
      hasBlackboxRecords() ? "true" : "false"
    );
    usvWebServer.send(200, "application/json", json);
  });

  usvWebServer.on("/api/thermal", HTTP_GET, []() {
    float tMin = 0.0f, tMax = 0.0f, tAvg = 0.0f, tObj = 0.0f, tAmb = 0.0f, tDt = 0.0f;
    uint8_t hpPct = 0, kind = 0;
    bool hasT = false;
    float gridSnap[64] = {0};
    portENTER_CRITICAL(&dataMux);
    hasT  = hasThermalCam;
    kind  = thermalSensorKind;
    tMin  = thermalMinC;
    tMax  = thermalMaxC;
    tAvg  = thermalAvgC;
    tObj  = thermalObjC;
    tAmb  = thermalAmbC;
    tDt   = thermalDeltaWaterC;
    hpPct = thermalHotspotPct;
    memcpy(gridSnap, thermalGrid8x8, sizeof(gridSnap));
    portEXIT_CRITICAL(&dataMux);

    const char* sName = (kind == 1) ? "AMG8833" : ((kind == 2) ? "MLX90640" : ((kind == 3) ? "MLX90614" : "NONE"));
    int fovDeg = (kind == 3) ? 35 : ((kind == 1) ? 60 : ((kind == 2) ? 55 : 0));
    char json[1024];
    int pos = snprintf(
      json, sizeof(json),
      "{\"ok\":true,\"has_thermal\":%s,\"sensor\":\"%s\",\"rows\":8,\"cols\":8,"
      "\"min_c\":%.2f,\"max_c\":%.2f,\"avg_c\":%.2f,\"obj_c\":%.2f,\"amb_c\":%.2f,\"delta_water_c\":%.2f,\"fov_deg\":%d,\"hotspot_pct\":%u,\"grid\":[",
      hasT ? "true" : "false", sName, tMin, tMax, tAvg, tObj, tAmb, tDt, fovDeg, (unsigned int)hpPct
    );
    if (pos < 0) pos = 0;
    else if ((size_t)pos >= sizeof(json)) pos = (int)sizeof(json) - 1;
    for (int i = 0; i < 64 && pos + 16 < (int)sizeof(json); i++) {
      int w = snprintf(json + pos, sizeof(json) - (size_t)pos, "%s%.2f", (i > 0) ? "," : "", gridSnap[i]);
      if (w < 0) break;
      if ((size_t)pos + (size_t)w >= sizeof(json)) {
        pos = (int)sizeof(json) - 1;
        break;
      }
      pos += w;
    }
    if (pos > 0 && pos + 3 < (int)sizeof(json)) {
      snprintf(json + pos, sizeof(json) - (size_t)pos, "]}");
    }
    usvWebServer.send(200, "application/json", json);
  });

  usvWebServer.on("/api/lidar", HTTP_GET, []() {
    static char lidarJson[3840];
    formatYds2mdJson(lidarJson, sizeof(lidarJson));
    usvWebServer.sendHeader("Access-Control-Allow-Origin", "*");
    usvWebServer.send(200, "application/json", lidarJson);
  });

  auto handleLidarPwm = []() {
    int val = (int)getYds2mdPwm();
    bool hasVal = usvWebServer.hasArg("val");
    int parsedVal = val;
    if (hasVal) {
      parsedVal = usvWebServer.arg("val").toInt();
    } else if (usvWebServer.hasArg("plain")) {
      hasVal = extractJsonIntField(usvWebServer.arg("plain"), "val", parsedVal);
    }
    if (hasVal) {
      if (!isUsvOtaAuthenticated()) {
        usvWebServer.sendHeader("Access-Control-Allow-Origin", "*");
        usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized\"}");
        return;
      }
      val = constrain(parsedVal, 0, 255);
      setYds2mdPwm((uint8_t)val);
      nvsPrefs.putUChar("ldr_pwm", (uint8_t)val);
    }
    char resp[64];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"pwm\":%d}", val);
    usvWebServer.sendHeader("Access-Control-Allow-Origin", "*");
    usvWebServer.send(200, "application/json", resp);
  };
  usvWebServer.on("/api/lidar_pwm", HTTP_GET, handleLidarPwm);
  usvWebServer.on("/api/lidar_pwm", HTTP_POST, handleLidarPwm);

  usvWebServer.on("/api/cmd", HTTP_POST, []() {
    if (!isUsvOtaAuthenticated()) {
      usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized\"}");
      return;
    }
    char cBuf[48] = "";
    if (usvWebServer.hasArg("sim4g_turbo")) {
      int v = (usvWebServer.arg("sim4g_turbo").toInt() != 0) ? 1 : 0;
      snprintf(cBuf, sizeof(cBuf), "CMD:%d,90,%d", v, (int)WINCH_CMD_SIM4G_TURBO);
    } else if (usvWebServer.hasArg("trilink")) {
      int v = constrain(usvWebServer.arg("trilink").toInt(), 0, 2);
      snprintf(cBuf, sizeof(cBuf), "CMD:%d,90,%d", v, (int)WINCH_CMD_WIFI_LINK_MODE);
    } else if (usvWebServer.hasArg("cal_ph")) {
      int v = usvWebServer.arg("cal_ph").toInt();
      snprintf(cBuf, sizeof(cBuf), "CMD:%d,90,%d", v, (int)WINCH_CMD_CALIB_PH_2PT);
    } else if (usvWebServer.hasArg("auto3")) {
      snprintf(cBuf, sizeof(cBuf), "CMD:0,90,%d", (int)WINCH_CMD_AUTO_3LVL);
    } else if (usvWebServer.hasArg("home")) {
      snprintf(cBuf, sizeof(cBuf), "CMD:0,90,%d", (int)WINCH_CMD_HOME);
    } else if (usvWebServer.hasArg("save_home")) {
      snprintf(cBuf, sizeof(cBuf), "CMD:0,90,%d", (int)WINCH_CMD_SET_HOME_GPS);
    } else if (usvWebServer.hasArg("rth")) {
      int v = (usvWebServer.arg("rth").toInt() != 0) ? (int)WINCH_CMD_GOTO_HOME : (int)WINCH_CMD_STOP_ALL;
      snprintf(cBuf, sizeof(cBuf), "CMD:0,90,%d", v);
    } else if (usvWebServer.hasArg("estop")) {
      snprintf(cBuf, sizeof(cBuf), "CMD:0,90,%d", (int)WINCH_CMD_EMERGENCY_STOP);
    } else if (usvWebServer.hasArg("siren")) {
      int v = (usvWebServer.arg("siren").toInt() != 0);
      if (v) snprintf(cBuf, sizeof(cBuf), "CMD:%d,90,%d", (int)SIREN_PAT_FIND_BUOY, (int)WINCH_CMD_SIREN_PATTERN);
      else   snprintf(cBuf, sizeof(cBuf), "CMD:0,90,%d", (int)WINCH_CMD_SIREN_OFF);
    } else if (usvWebServer.hasArg("cmd")) {
      copyStringSafe(cBuf, sizeof(cBuf), usvWebServer.arg("cmd").c_str());
    }
    if (cBuf[0] != '\0') {
      int rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -40;
      bool ok = applyIncomingCommand(cBuf, rssi, 12.0f, "WIFI_WEB");
      char escCmd[72], okResp[112];
      chemJsonEscapeInto(escCmd, sizeof(escCmd), cBuf);
      snprintf(okResp, sizeof(okResp), "{\"ok\":%s,\"cmd\":\"%s\"}", ok ? "true" : "false", escCmd);
      usvWebServer.send(ok ? 200 : 400, "application/json", okResp);
    } else {
      usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Missing cmd\"}");
    }
  });

  usvWebServer.onNotFound([]() {
    if (usvWebServer.uri().startsWith("/api/")) {
      usvWebServer.send(404, "application/json", "{\"ok\":false,\"err\":\"Not found\"}");
      return;
    }
    usvWebServer.send_P(200, "text/html", USV_OTA_HTML);
  });

  usvWebServer.on("/api/joy", HTTP_POST, []() {
    if (!isUsvOtaAuthenticated()) {
      usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized\"}");
      return;
    }
    int thr = 0, str = 0, w = -1;
    bool gotThr = false, gotStr = false, gotWinch = false;
    if (usvWebServer.hasArg("thr"))   { thr = usvWebServer.arg("thr").toInt(); gotThr = true; }
    if (usvWebServer.hasArg("str"))   { str = usvWebServer.arg("str").toInt(); gotStr = true; }
    if (usvWebServer.hasArg("winch")) { w   = usvWebServer.arg("winch").toInt(); gotWinch = true; }
    if (usvWebServer.hasArg("plain")) {
      const String& body = usvWebServer.arg("plain");
      if (!gotThr)   gotThr   = extractJsonIntField(body, "thr", thr);
      if (!gotStr)   gotStr   = extractJsonIntField(body, "str", str);
      if (!gotWinch) gotWinch = extractJsonIntField(body, "winch", w);
    }
    applyWifiJoyCommand(thr, str, gotWinch ? w : -1);
    char resp[128];
    snprintf(resp, sizeof(resp),
             "{\"ok\":true,\"mot_l\":%d,\"mot_r\":%d,\"tgt_l\":%d,\"tgt_r\":%d}",
             curMotorL, curMotorR, targetMotorL, targetMotorR);
    usvWebServer.send(200, "application/json", resp);
  });

  usvWebServer.on("/api/wifi_scan", HTTP_GET, []() {
    if (!isUsvOtaAuthenticated()) {
      usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized\"}");
      return;
    }
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) {
      usvWebServer.send(202, "application/json", "{\"scanning\":true,\"nets\":[]}");
      return;
    }
    if (n == WIFI_SCAN_FAILED) {
      curMotor = 0;
      cmdMotor = 0;
      driveMotor(0);
      driveWinch(WINCH_CMD_STOP);
      bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
      if (took && !usvWifiCloudBusy) {
        if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);
        WiFi.scanNetworks(true, false); // Async scan, non-blocking!
      }
      unlockUsvWifiCtrl(took, false);
      usvWebServer.send(202, "application/json", "{\"scanning\":true,\"nets\":[]}");
      return;
    }
    static char scanJson[2048];
    size_t pos = 0;
    int w0 = snprintf(scanJson, sizeof(scanJson), "{\"nets\":[");
    if (w0 > 0) pos = min((size_t)w0, sizeof(scanJson) - 1);
    bool first = true;
    for (int i = 0; i < n && pos + 140 < sizeof(scanJson); i++) {
      String rawSsid = WiFi.SSID(i);
      if (rawSsid.length() == 0) continue;
      char safeSsid[96];
      chemJsonEscapeInto(safeSsid, sizeof(safeSsid), rawSsid.c_str());
      int w = snprintf(scanJson + pos, sizeof(scanJson) - pos,
                       "%s{\"ssid\":\"%s\",\"rssi\":%d,\"ch\":%d}",
                       first ? "" : ",", safeSsid, (int)WiFi.RSSI(i), (int)WiFi.channel(i));
      if (w > 0 && pos + (size_t)w < sizeof(scanJson)) {
        pos += (size_t)w;
        first = false;
      } else {
        break;
      }
    }
    bool tookDel = lockUsvWifiCtrl(false, pdMS_TO_TICKS(100));
    if (tookDel) WiFi.scanDelete();
    unlockUsvWifiCtrl(tookDel, true);
    if (pos + 3 <= sizeof(scanJson)) {
      snprintf(scanJson + pos, sizeof(scanJson) - pos, "]}");
    }
    usvWebServer.send(200, "application/json", scanJson);
  });

  usvWebServer.on("/api/wifi", HTTP_POST, []() {
    if (!isUsvOtaAuthenticated()) {
      usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized: Sai ma token OTA\"}");
      return;
    }
    String newSsid = usvWebServer.arg("ssid");
    String newPass = usvWebServer.arg("pass");
    String srvUrlStr = usvWebServer.arg("srv_url");
    String srvKeyStr = usvWebServer.arg("srv_key");
    bool hasSrvUrl = usvWebServer.hasArg("srv_url");
    bool hasSrvKey = usvWebServer.hasArg("srv_key");
    if (usvWebServer.hasArg("plain")) {
      String rawBody = usvWebServer.arg("plain");
      if (newSsid.length() == 0) {
        extractJsonField(rawBody, "ssid", newSsid);
        extractJsonField(rawBody, "pass", newPass);
      }
      if (!hasSrvUrl) hasSrvUrl = extractJsonField(rawBody, "srv_url", srvUrlStr);
      if (!hasSrvKey) hasSrvKey = extractJsonField(rawBody, "srv_key", srvKeyStr);
    }
    newSsid.trim();
    if (newSsid.length() == 0) {
      usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Thieu ten Wi-Fi (ssid)\"}");
      return;
    }
    if (hasSrvUrl) {
      srvUrlStr.trim();
      if (srvUrlStr.length() > 0 && (!isSafeAtString(srvUrlStr.c_str()) || !isValidCloudServerUrl(srvUrlStr.c_str()))) {
        usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Invalid srv_url\"}");
        return;
      }
    }
    if (hasSrvKey) {
      srvKeyStr.trim();
      if (srvKeyStr.length() > 0 && !isSafeAtString(srvKeyStr.c_str())) {
        usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Invalid srv_key\"}");
        return;
      }
    }
    copyStringSafe(usvStaSsid, sizeof(usvStaSsid), newSsid.c_str());
    copyStringSafe(usvStaPass, sizeof(usvStaPass), newPass.c_str());
    nvsPrefs.putString("sta_ssid", usvStaSsid);
    nvsPrefs.putString("sta_pass", usvStaPass);
    if (hasSrvUrl || hasSrvKey) {
      portENTER_CRITICAL(&dataMux);
      if (hasSrvUrl) copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), srvUrlStr.c_str());
      if (hasSrvKey) copyStringSafe(cloudApiKey, sizeof(cloudApiKey),
                                    srvKeyStr.length() > 0 ? srvKeyStr.c_str() : DEFAULT_GCS_ADMIN_TOKEN);
      reqSaveCloudCfg = true;
      portEXIT_CRITICAL(&dataMux);
    }
    applyUsvStaCredentialsSafe(usvStaSsid, usvStaPass);
    Serial.printf("[USV-OTA] Da luu NVS Wi-Fi STA='%s' va ket noi lai!\n", usvStaSsid);
    usvWebServer.send(200, "application/json", "{\"ok\":true,\"msg\":\"Da luu Wi-Fi va dang ket noi lai...\"}");
  });

  usvWebServer.on("/api/cloud_config", HTTP_POST, []() {
    if (!isUsvOtaAuthenticated()) {
      usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized: Sai ma token OTA\"}");
      return;
    }
    String srvUrlStr = usvWebServer.arg("srv_url");
    String srvKeyStr = usvWebServer.arg("srv_key");
    String gsUrlStr  = usvWebServer.arg("gs_url");
    bool hasSrvUrl = usvWebServer.hasArg("srv_url");
    bool hasSrvKey = usvWebServer.hasArg("srv_key");
    bool hasGsUrl  = usvWebServer.hasArg("gs_url");
    if (usvWebServer.hasArg("plain")) {
      const String& rawBody = usvWebServer.arg("plain");
      if (!hasSrvUrl) hasSrvUrl = extractJsonField(rawBody, "srv_url", srvUrlStr);
      if (!hasSrvKey) hasSrvKey = extractJsonField(rawBody, "srv_key", srvKeyStr);
      if (!hasGsUrl)  hasGsUrl  = extractJsonField(rawBody, "gs_url",  gsUrlStr);
    }
    if (!hasSrvUrl && !hasSrvKey && !hasGsUrl) {
      usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Missing srv_url, srv_key, or gs_url\"}");
      return;
    }
    if (hasSrvUrl) {
      srvUrlStr.trim();
      if (srvUrlStr.length() > 0 && (!isSafeAtString(srvUrlStr.c_str()) || !isValidCloudServerUrl(srvUrlStr.c_str()))) {
        usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Invalid srv_url\"}");
        return;
      }
    }
    if (hasSrvKey) {
      srvKeyStr.trim();
      if (srvKeyStr.length() > 0 && !isSafeAtString(srvKeyStr.c_str())) {
        usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Invalid srv_key\"}");
        return;
      }
    }
    if (hasGsUrl) {
      gsUrlStr.trim();
      if (gsUrlStr.length() > 0 && (!isSafeAtString(gsUrlStr.c_str()) || !isValidGoogleScriptUrl(gsUrlStr.c_str()))) {
        usvWebServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Invalid gs_url\"}");
        return;
      }
    }
    bool srvSetSnap = false, gsSetSnap = false;
    portENTER_CRITICAL(&dataMux);
    if (hasSrvUrl) copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), srvUrlStr.c_str());
    if (hasSrvKey) copyStringSafe(cloudApiKey, sizeof(cloudApiKey),
                                  srvKeyStr.length() > 0 ? srvKeyStr.c_str() : DEFAULT_GCS_ADMIN_TOKEN);
    if (hasSrvUrl || hasSrvKey) reqSaveCloudCfg = true;
    if (hasGsUrl) {
      copyStringSafe(googleScriptUrl, sizeof(googleScriptUrl), gsUrlStr.c_str());
      reqSaveNvsUrl = true;
    }
    srvSetSnap = isValidCloudServerUrl(cloudServerUrl);
    gsSetSnap  = isValidGoogleScriptUrl(googleScriptUrl);
    portEXIT_CRITICAL(&dataMux);
    char resp[128];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"srv_url_set\":%s,\"gs_url_set\":%s}",
             srvSetSnap ? "true" : "false", gsSetSnap ? "true" : "false");
    usvWebServer.send(200, "application/json", resp);
  });

  usvWebServer.on("/update", HTTP_POST,
    []() {
      if (!usvOtaUploadAuth) {
        usvWebServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized: Sai ma token OTA\"}");
        return;
      }
      bool ok = !Update.hasError() && usvOtaHeaderChecked;
      usvOtaUploadAuth    = false;
      usvOtaHeaderChecked = false;
      usvWebServer.sendHeader("Connection", "close");
      usvWebServer.send(ok ? 200 : 400, "text/plain", ok ? "OK_REBOOTING" : "FAIL_INVALID_IMAGE");
      if (ok) {
        delay(400);
        ESP.restart();
      } else {
        exitUsvOtaSafeMode(true);
      }
    },
    []() {
      HTTPUpload& upload = usvWebServer.upload();
      if (upload.status == UPLOAD_FILE_START) {
        esp_task_wdt_reset();
        usvOtaUploadAuth    = isUsvOtaAuthenticated();
        usvOtaHeaderChecked = false;
        if (!usvOtaUploadAuth) {
          Serial.println(F("[USV-OTA] Tu choi OTA Web: Sai ma token xac thuc!"));
          return;
        }
        enterUsvOtaSafeMode();
        Serial.printf("[USV-OTA] Bat dau nap Web OTA: %s (%u bytes)\n", upload.filename.c_str(), upload.totalSize);
        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
          Update.printError(Serial);
          exitUsvOtaSafeMode(true);
        } else if (usvWebServer.hasArg("md5") && usvWebServer.arg("md5").length() == 32) {
          Update.setMD5(usvWebServer.arg("md5").c_str());
        }
      } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (!usvOtaUploadAuth) return;
        esp_task_wdt_reset();
        if (!usvOtaHeaderChecked && upload.currentSize > 0) {
          if (upload.buf[0] != 0xE9) {
            Serial.printf("[USV-OTA] File khong hop le (magic=0x%02X != 0xE9) -> Huy OTA!\n", upload.buf[0]);
            usvOtaUploadAuth = false;
            Update.abort();
            exitUsvOtaSafeMode(true);
            return;
          }
          usvOtaHeaderChecked = true;
        }
        if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
          Update.printError(Serial);
        }
      } else if (upload.status == UPLOAD_FILE_END) {
        if (!usvOtaUploadAuth) return;
        esp_task_wdt_reset();
        if (usvOtaHeaderChecked && Update.end(true)) {
          Serial.printf("[USV-OTA] WEB OTA THANH CONG (%u bytes). Khoi dong lai...\n", upload.totalSize);
        } else {
          Update.printError(Serial);
          Update.abort();
          exitUsvOtaSafeMode(true);
        }
      } else if (upload.status == UPLOAD_FILE_ABORTED) {
        usvOtaUploadAuth    = false;
        usvOtaHeaderChecked = false;
        Update.abort();
        exitUsvOtaSafeMode(true);
        Serial.println(F("[USV-OTA] Upload Web bi ngat giua chung -> Da huy an toan."));
      }
    }
  );
}

static bool wifiOtaStaScanPending = false;
static bool wifiScanPrintPending  = false;
static bool wifiScanPrintRestoreOff = false;

void startUsvWifiDirect() {
  IPAddress apIP(192, 168, 5, 1);
  IPAddress apMask(255, 255, 255, 0);
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (took) {
    if (!wifiDirectActive && !wifiOtaActive) {
      WiFi.mode(WIFI_AP_STA);
      WiFi.softAPConfig(apIP, apIP, apMask);
      WiFi.softAP(USV_OTA_WIFI_SSID, DEFAULT_AP_WIFI_PASS);
      WiFi.setAutoReconnect(false);
      if (usvTriLinkMode != TRILINK_LORA_ONLY || strlen(usvStaSsid) > 0) {
        WiFi.scanNetworks(true, false);
        wifiOtaStaScanPending = true;
        usvLastGcsAutoScanMs = millis();
      } else {
        wifiOtaStaScanPending = false;
      }
    } else if (WiFi.getMode() == WIFI_AP) {
      WiFi.mode(WIFI_AP_STA);
    }
    WiFi.setTxPower(WIFI_POWER_15dBm);
    WiFi.setSleep(false);
  }
  unlockUsvWifiCtrl(took, !wifiOtaStaScanPending);

  if (!usvDnsStarted) {
    usvDnsServer.start(53, "*", apIP);
    usvDnsStarted = true;
  }
  setupUsvWebRoutes();
  if (!usvWebServerStarted) {
    usvWebServer.begin();
    usvWebServerStarted = true;
  }
  if (!usvUdpStarted) {
    if (usvUdp.begin(USV_WIFI_UDP_PORT)) {
      usvUdpStarted = true;
    }
  }
  wifiDirectActive = true;
  Serial.printf("[USV-WIFI-DIRECT] San sang AP+STA (%s @ 192.168.5.1 Captive) | HTTP :80 (/api/diag, /api/live, /api/joy) | UDP :%u\n",
                USV_OTA_WIFI_SSID, (unsigned int)USV_WIFI_UDP_PORT);
}

void updateUsvTriLinkHandover() {
  unsigned long now = millis();
  bool staOk = (WiFi.status() == WL_CONNECTED);
  int wifiRssi = staOk ? WiFi.RSSI() : -127;

  if (staOk && wifiRssi <= TRI_LINK_WIFI_RSSI_DROP) {
    if (usvWifiWeakSinceMs == 0) usvWifiWeakSinceMs = now;
  } else {
    usvWifiWeakSinceMs = 0;
  }
  bool wifiWeakTimedOut = (usvWifiWeakSinceMs != 0 && (now - usvWifiWeakSinceMs >= TRI_LINK_WIFI_TIMEOUT_MS));
  bool udpFresh = (lastUdpPeerRxMs != 0 && (now - lastUdpPeerRxMs <= TRI_LINK_WIFI_TIMEOUT_MS));
  bool gcsStaHealthy = (staOk && usvStaJoinedGcs && !wifiWeakTimedOut);
  bool wifiHealthy = (usvTriLinkMode != TRILINK_LORA_ONLY) && (gcsStaHealthy || (udpFresh && (!staOk || !wifiWeakTimedOut)));

  ActiveLinkTier nextTier = LINK_LORA_RF;
  if (wifiHealthy) {
    nextTier = LINK_WIFI_DIRECT;
  } else if (simModemOnline && simNetOpen && (is4GFallback || (sim4gTurboEnabled && currentLoraProfile >= 2))) {
    nextTier = is4GFallback ? LINK_SIM4G_LTE : LINK_HYBRID_4G;
  } else {
    nextTier = LINK_LORA_RF;
  }

  if (nextTier != usvActiveLinkTier) {
    const char* rsn = (nextTier == LINK_WIFI_DIRECT) ? "WIFI_JOIN" :
                      ((usvTriLinkMode == TRILINK_LORA_ONLY) ? "FORCE_LORA" :
                      (wifiWeakTimedOut ? "WIFI_WEAK" :
                      ((nextTier == LINK_SIM4G_LTE) ? "4G_FALLBACK" :
                      ((nextTier == LINK_HYBRID_4G) ? "HYBRID_4G" : "UDP_TIMEOUT"))));
    copyStringSafe(usvLastHandoverReason, sizeof(usvLastHandoverReason), rsn);
    usvHandoverCount++;
    Serial.printf("[USV-TRILINK] HANDOVER %s -> %s (%s) | WiFi=%ddBm SIM4G=%d\n",
                  getActiveLinkTierName((uint8_t)usvActiveLinkTier),
                  getActiveLinkTierName((uint8_t)nextTier),
                  usvLastHandoverReason, wifiRssi, simModemOnline ? 1 : 0);
    usvActiveLinkTier = nextTier;
  }
}

void updateUsvWifiDirectUdp() {
  if (!wifiDirectEnabled || !wifiDirectActive || otaInProgress) return;
  if (batTier3CutoffActive) {
    stopUsvWifiOta();
    return;
  }

  if (usvDnsStarted) {
    usvDnsServer.processNextRequest();
  }
  if (!wifiOtaActive && usvWebServerStarted) {
    usvWebServer.handleClient();
  }

  unsigned long now = millis();
  if (usvTriLinkMode != TRILINK_LORA_ONLY && WiFi.status() != WL_CONNECTED &&
      !wifiOtaStaScanPending && !wifiScanPrintPending && !usvWifiCloudBusy &&
      (now - usvLastGcsAutoScanMs >= 12000UL)) {
    usvLastGcsAutoScanMs = now;
    bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(100));
    if (took && !usvWifiCloudBusy) {
      if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);
      WiFi.scanNetworks(true, false);
      wifiOtaStaScanPending = true;
    }
    unlockUsvWifiCtrl(took, !wifiOtaStaScanPending);
  }

  if (!usvUdpStarted) return;

  for (int i = 0; i < 8; i++) {
    int pktLen = usvUdp.parsePacket();
    if (pktLen <= 0) break;

    char pkt[180];
    int nRead = usvUdp.read(pkt, (int)sizeof(pkt) - 1);
    if (nRead <= 0) continue;
    pkt[nRead] = '\0';

    while (nRead > 0 && (pkt[nRead - 1] == '\r' || pkt[nRead - 1] == '\n' || pkt[nRead - 1] == ' ' || pkt[nRead - 1] == '\t')) {
      pkt[--nRead] = '\0';
    }
    char* p = pkt;
    while (*p == ' ' || *p == '\t') p++;

    static uint32_t lastValidWifiUdpSeq = 0;
    bool allowIdleWifiReset = (lastUdpPeerRxMs == 0 || (now - lastUdpPeerRxMs) > 8000UL);
    if (!chemVerifyAndStripRfPacket(p, &lastValidWifiUdpSeq, allowIdleWifiReset)) {
      rfAuthFailCount++;
      Serial.println(F("[USV-SEC] Tu choi goi UDP Wi-Fi sai CRC8/HMAC/Replay!"));
      continue;
    }

    wifiDirectPeerIp = usvUdp.remoteIP();
    uint16_t rPort = usvUdp.remotePort();
    if (rPort > 0) wifiDirectPeerPort = rPort;
    lastUdpPeerRxMs = (now > 0) ? now : 1UL;
    usvWifiUdpRxCnt++;

    if (strncmp(p, "JOY:", 4) == 0) {
      int thr = 0, str = 0, w = 0;
      int np = sscanf(p + 4, "%d,%d,%d", &thr, &str, &w);
      if (np >= 2) {
        applyWifiJoyCommand(thr, str, (np >= 3) ? w : -1);
      }
    } else if (*p != '\0') {
      int rssi = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -40;
      applyIncomingCommand(p, rssi, 12.0f, "WIFI");
    }
  }

  bool staGcsOk = (WiFi.status() == WL_CONNECTED && usvStaJoinedGcs && usvTriLinkMode != TRILINK_LORA_ONLY);
  bool peerActive = (lastUdpPeerRxMs != 0 && (now - lastUdpPeerRxMs <= 8000UL) && wifiDirectPeerIp != IPAddress(0, 0, 0, 0));
  unsigned long txPeriodMs = (usvActiveLinkTier == LINK_WIFI_DIRECT) ? 50UL : 100UL;
  if ((staGcsOk || peerActive) && (now - lastUdpTxMs >= txPeriodMs)) {
    lastUdpTxMs = now;
    char udpBuf[LORA_PACKET_MAX_LEN];
    size_t uLen = buildUsvTelemetryPacket(udpBuf, sizeof(udpBuf), false);
    if (uLen > 0) {
      IPAddress gwIp = WiFi.gatewayIP();
      if (staGcsOk && gwIp != IPAddress(0, 0, 0, 0)) {
        usvUdp.beginPacket(gwIp, TRI_LINK_UDP_PORT);
        usvUdp.write((const uint8_t*)udpBuf, uLen);
        usvUdp.endPacket();
        usvWifiUdpTxCnt++;
      }
      if (peerActive && (!staGcsOk || wifiDirectPeerIp != gwIp || wifiDirectPeerPort != TRI_LINK_UDP_PORT)) {
        usvUdp.beginPacket(wifiDirectPeerIp, wifiDirectPeerPort);
        usvUdp.write((const uint8_t*)udpBuf, uLen);
        usvUdp.endPacket();
        usvWifiUdpTxCnt++;
      }
    }
  }
}

void startUsvWifiOta() {
  if (wifiOtaActive) return;

  IPAddress apIP(192, 168, 5, 1);
  IPAddress apMask(255, 255, 255, 0);
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (took) {
    if (!wifiDirectActive) {
      if (strlen(usvStaSsid) > 0) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAPConfig(apIP, apIP, apMask);
        WiFi.softAP(USV_OTA_WIFI_SSID, DEFAULT_AP_WIFI_PASS);
        WiFi.setAutoReconnect(false);
        WiFi.scanNetworks(true, false); // Non-blocking async scan on Core 1
        wifiOtaStaScanPending = true;
      } else {
        WiFi.setAutoReconnect(false);
        WiFi.mode(WIFI_AP);
        WiFi.softAPConfig(apIP, apIP, apMask);
        WiFi.softAP(USV_OTA_WIFI_SSID, DEFAULT_AP_WIFI_PASS);
        wifiOtaStaScanPending = false;
      }
    }
    // Tang cong suat Wi-Fi OTA len 15dBm de tam ket noi xa & on dinh hon
    WiFi.setTxPower(WIFI_POWER_15dBm);
    WiFi.setSleep(false);
  }
  unlockUsvWifiCtrl(took, !wifiOtaStaScanPending);

  if (MDNS.begin(USV_OTA_MDNS_HOST)) {
    MDNS.addService("http", "tcp", 80);
    if (strlen(usvOtaToken) > 0) {
      MDNS.enableArduino(OTA_ARDUINO_PORT, true);
    }
  }

  setupUsvWebRoutes();
  if (!usvWebServerStarted) {
    usvWebServer.begin();
    usvWebServerStarted = true;
  }
  if (wifiDirectEnabled && !usvUdpStarted) {
    if (usvUdp.begin(USV_WIFI_UDP_PORT)) {
      usvUdpStarted = true;
    }
  }

  if (strlen(usvOtaToken) > 0) {
    ArduinoOTA.setPort(OTA_ARDUINO_PORT);
    ArduinoOTA.setHostname(USV_OTA_MDNS_HOST);
    ArduinoOTA.setMdnsEnabled(false); // Da goi MDNS.begin() + MDNS.enableArduino() o tren
    ArduinoOTA.setPassword(usvOtaToken);
    ArduinoOTA.setRebootOnSuccess(true);

    ArduinoOTA.onStart([]() {
      enterUsvOtaSafeMode();
      Serial.printf("[USV-OTA] Bat dau nap qua ArduinoOTA (%s)...\n",
                    (ArduinoOTA.getCommand() == U_FLASH) ? "Firmware" : "Filesystem");
    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
      esp_task_wdt_reset();
      static uint8_t lastPct = 255;
      if (total > 0) {
        uint8_t pct = (uint8_t)((progress * 100UL) / total);
        if (lastPct == 255 || pct >= lastPct + 10 || pct == 100) {
          lastPct = pct;
          Serial.printf("[USV-OTA] Tien do ArduinoOTA: %u%% (%u/%u B)\n", pct, progress, total);
        }
        if (pct >= 100) lastPct = 255;
      }
    });
    ArduinoOTA.onEnd([]() {
      esp_task_wdt_reset();
      Serial.println(F("[USV-OTA] ArduinoOTA THANH CONG! Dang khoi dong lai..."));
    });
    ArduinoOTA.onError([](ota_error_t error) {
      Serial.printf("[USV-OTA] Loi ArduinoOTA [%u]: ", (unsigned int)error);
      if (error == OTA_AUTH_ERROR) Serial.println(F("Sai mat khau OTA"));
      else if (error == OTA_BEGIN_ERROR) Serial.println(F("Begin failed"));
      else if (error == OTA_CONNECT_ERROR) Serial.println(F("Connect failed"));
      else if (error == OTA_RECEIVE_ERROR) Serial.println(F("Receive failed"));
      else if (error == OTA_END_ERROR) Serial.println(F("End failed"));
      else Serial.println(F("Unknown"));
      exitUsvOtaSafeMode(true);
    });
    ArduinoOTA.begin();
    usvArduinoOtaStarted = true;
  } else {
    usvArduinoOtaStarted = false;
    Serial.println(F("[USV-OTA-WARN] Chua cau hinh OTA Token -> KHONG bat ArduinoOTA de tranh RCE khong xac thuc!"));
  }

  wifiOtaActive = true;
  Serial.printf("[USV-OTA] SAN SANG! AP '%s' (pass ****) -> http://192.168.5.1/update\n",
                USV_OTA_WIFI_SSID);
  Serial.printf("[USV-OTA] mDNS Web OTA: http://%s.local/update | ArduinoOTA: %s.local:%u | TX=15dBm\n",
                USV_OTA_MDNS_HOST, USV_OTA_MDNS_HOST, (unsigned int)OTA_ARDUINO_PORT);
  if (strlen(usvStaSsid) > 0) {
    Serial.printf("[USV-OTA] Dang quet khong dong bo Wi-Fi STA '%s'...\n", usvStaSsid);
  }
}

void stopUsvWifiOta() {
  if (otaInProgress) return;
  if (!wifiOtaActive && !(wifiDirectActive && batTier3CutoffActive)) return;

  if (usvArduinoOtaStarted) {
    ArduinoOTA.end();
    usvArduinoOtaStarted = false;
  }
  MDNS.end();
  wifiOtaActive = false;

  if (!wifiDirectActive || batTier3CutoffActive) {
    if (usvWifiCloudBusy && !batTier3CutoffActive) {
      usvWifiTransitionPaused = true;
      usvWifiPausedAtMs = millis();
      reqWifiOtaOff = true;
      return;
    }
    bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
    wifiOtaStaScanPending = false;
    if (took) {
      WiFi.scanDelete();
      if (usvDnsStarted) {
        usvDnsServer.stop();
        usvDnsStarted = false;
      }
      if (usvUdpStarted) {
        usvUdp.stop();
        usvUdpStarted = false;
      }
      if (usvWebServerStarted) {
        usvWebServer.stop();
        usvWebServerStarted = false;
      }
      wifiDirectActive = false;
      usvStaJoinedGcs = false;
      WiFi.softAPdisconnect(true);
      WiFi.disconnect(true, true);
      WiFi.mode(WIFI_OFF);
    } else {
      reqWifiOtaOff = true;
    }
    unlockUsvWifiCtrl(took, true);
    Serial.println(F("[USV-OTA] Da TAT Wi-Fi OTA."));
  } else {
    Serial.println(F("[USV-OTA] Da TAT ArduinoOTA (giu Wi-Fi Direct UDP/HTTP)."));
  }
}

void printUsvWifiOtaInfo() {
  bool staOk = (WiFi.status() == WL_CONNECTED);
  Serial.println(F("\n--- THONG TIN WI-FI OTA PHAO USV ---"));
  Serial.printf("Trang thai: %s (NVS cfg=%d) | TX Cap: 15dBm | otaInProgress=%d\n",
                wifiOtaActive ? "DANG BAT" : "DANG TAT", (int)wifiOtaEnabledCfg, (int)otaInProgress);
  Serial.printf("AP: '%s' | IP AP: %s -> http://%s/update\n",
                USV_OTA_WIFI_SSID, WiFi.softAPIP().toString().c_str(), WiFi.softAPIP().toString().c_str());
  Serial.printf("STA: '%s' | Ket noi: %s | IP STA: %s | RSSI: %d dBm\n",
                usvStaSsid, staOk ? "OK" : "CHUA KET NOI",
                staOk ? WiFi.localIP().toString().c_str() : "0.0.0.0",
                staOk ? WiFi.RSSI() : 0);
  Serial.printf("mDNS: http://%s.local/update | ArduinoOTA: %s.local:%u (Auth=%s)\n",
                USV_OTA_MDNS_HOST, USV_OTA_MDNS_HOST, (unsigned int)OTA_ARDUINO_PORT,
                (strlen(usvOtaToken) > 0) ? "BAT (***)" : "CHUA DAT");
  Serial.printf("WiFi-Cloud: push_ok=%lu | last_http=%d | GCS_AP=%s\n",
                (unsigned long)usvWifiCloudPushCount, usvWifiCloudLastHttp,
                usvStaJoinedGcs ? "YES" : "NO");
  Serial.println(F("-------------------------------------\n"));
}

void printUsvWifiScan() {
  if (wifiScanPrintPending) return;
  if (usvWifiCloudBusy) {
    usvWifiTransitionPaused = true;
    usvWifiPausedAtMs = millis();
    reqWifiScanPrint = true;
    return;
  }
  bool took = lockUsvWifiCtrl(true, pdMS_TO_TICKS(150));
  if (!took || usvWifiCloudBusy) {
    unlockUsvWifiCtrl(took, true);
    reqWifiScanPrint = true;
    return;
  }
  wifiScanPrintRestoreOff = false;
  if (!wifiOtaActive && !wifiDirectActive) {
    WiFi.mode(WIFI_STA);
    WiFi.setTxPower(WIFI_POWER_15dBm);
    wifiScanPrintRestoreOff = true;
  } else if (WiFi.getMode() == WIFI_AP) {
    WiFi.mode(WIFI_AP_STA);
  }
  curMotor = 0;
  cmdMotor = 0;
  driveMotor(0);
  driveWinch(WINCH_CMD_STOP);
  ledcWrite(LIDAR_LEDC_CH, 0);
  WiFi.scanNetworks(true, false); // Non-blocking async scan
  wifiScanPrintPending = true;
  unlockUsvWifiCtrl(took, false);
  Serial.println(F("[USV-WIFI-SCAN] Dang quet Wi-Fi 2.4GHz khong dong bo..."));
}

void pollUsvWifiScanAsync() {
  if (usvWifiTransitionPaused && !wifiOtaStaScanPending && !wifiScanPrintPending &&
      (millis() - usvWifiPausedAtMs >= 12000UL)) {
    usvWifiTransitionPaused = false;
  }
  if (!wifiOtaStaScanPending && !wifiScanPrintPending) return;
  bool took = lockUsvWifiCtrl(false, pdMS_TO_TICKS(50));
  if (!took) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    unlockUsvWifiCtrl(took, false);
    return;
  }

  if (wifiScanPrintPending) {
    wifiScanPrintPending = false;
    int cnt = (n > 0) ? n : 0;
    Serial.printf("\n[USV-WIFI-SCAN] Tim thay %d mang Wi-Fi 2.4GHz:\n", cnt);
    for (int i = 0; i < cnt; i++) {
      Serial.printf("  %2d) %-28s | %d dBm | Ch:%2d | %s\n",
                    i + 1, WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i),
                    (int)WiFi.channel(i), (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? "OPEN" : "SEC");
    }
    WiFi.scanDelete();
    Serial.println(F("-------------------------------------\n"));
    if (wifiScanPrintRestoreOff && !wifiOtaActive) {
      WiFi.disconnect(true, true);
      WiFi.mode(WIFI_OFF);
    }
    wifiScanPrintRestoreOff = false;
    unlockUsvWifiCtrl(took, !wifiOtaStaScanPending);
    return;
  }

  if (wifiOtaStaScanPending) {
    wifiOtaStaScanPending = false;
    bool gcsFound = false;
    bool staFound = false;
    for (int i = 0; i < n; i++) {
      String foundSsid = WiFi.SSID(i);
      if (usvTriLinkMode != TRILINK_LORA_ONLY &&
          foundSsid == GCS_AP_DEFAULT_SSID &&
          WiFi.RSSI(i) >= TRI_LINK_WIFI_RSSI_JOIN) {
        gcsFound = true;
      }
      if (strlen(usvStaSsid) > 0 && strcasecmp(foundSsid.c_str(), usvStaSsid) == 0) {
        copyStringSafe(usvStaSsid, sizeof(usvStaSsid), foundSsid.c_str());
        staFound = true;
      }
    }
    WiFi.scanDelete();
    if (wifiOtaActive || wifiDirectActive) {
      if (gcsFound) {
        usvStaJoinedGcs = true;
        WiFi.setAutoReconnect(true);
        WiFi.begin(GCS_AP_DEFAULT_SSID, DEFAULT_AP_WIFI_PASS);
        WiFi.setTxPower(WIFI_POWER_15dBm);
        Serial.println(F("[USV-TRILINK] Phat hien Tram Bo AP -> Dang ket noi Wi-Fi Direct 20Hz..."));
      } else if (staFound) {
        usvStaJoinedGcs = false;
        WiFi.setAutoReconnect(true);
        WiFi.begin(usvStaSsid, usvStaPass);
        WiFi.setTxPower(WIFI_POWER_15dBm);
      } else if (!wifiDirectActive) {
        usvStaJoinedGcs = false;
        IPAddress apIP(192, 168, 5, 1);
        IPAddress apMask(255, 255, 255, 0);
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false, false);
        WiFi.mode(WIFI_AP);
        WiFi.softAPConfig(apIP, apIP, apMask);
        WiFi.softAP(USV_OTA_WIFI_SSID, DEFAULT_AP_WIFI_PASS);
        WiFi.setTxPower(WIFI_POWER_15dBm);
        Serial.printf("[USV-OTA] Khong thay Wi-Fi '%s' -> Khoa kenh AP don de phat OTA on dinh.\n", usvStaSsid);
      } else {
        usvStaJoinedGcs = false;
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false, false);
      }
    }
  }
  unlockUsvWifiCtrl(took, true);
}

// =========================================================================
// 9D. DONG BO CLOUD GOOGLE SHEETS / WEB TRUC TIEP QUA WI-FI STA (TLS ROOT CA)
// =========================================================================
static const char USV_ROOT_CA_PEM[] PROGMEM =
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

static TaskHandle_t usvWifiCloudTaskHandle = nullptr;
static bool buildUsvCloudIngestJson(char* outBuf, size_t maxLen) {
  if (!outBuf || maxLen < 64) return false;
  auto sf = [](float v) -> float { return isfinite(v) ? v : 0.0f; };
  auto sd = [](double v) -> double { return isfinite(v) ? v : 0.0; };

  float vPH, vDO, vTDS, vNTU, vTemp, vAmp, vBat, vRoll, vPitch, vHdg;
  float vSolV, vSolW, vBstV, vSpd, vDep, vDistF, vDistL, vDistR;
  float vSonarF, vLidarCm, vHcsr04, vAirT, vAirH;
  float vThermObj, vThermAmb, vThermMax, vThermDelta, vS3Temp, vSnr;
  double vLat, vLng;
  int vWQI, vRssi;
  uint8_t vSats, vAlerts, vLinkTier, vThermKind, vForcedCells;
  uint16_t vHw, vBFlags;
  bool vDhtOk, vAdsOk, vBatValid;
  uint32_t seqSnap;

  portENTER_CRITICAL(&dataMux);
  vLinkTier    = (uint8_t)usvActiveLinkTier;
  seqSnap      = usvTxSeq;
  vPH          = valPH;
  vDO          = valDO;
  vTDS         = valTDS;
  vNTU         = valNTU;
  vTemp        = valTemp;
  vWQI         = valWQI;
  vBat         = valVolt3S;
  vBatValid    = batValid;
  vForcedCells = forcedBatteryCells;
  vAmp         = (valSignedAmp != 0.0f) ? valSignedAmp : valAmp;
  vSolV        = valSolarVolt;
  vSolW        = valSolarWatt;
  vBstV        = valBoostVolt;
  vLat         = gpsLat;
  vLng         = gpsLng;
  vHdg         = valHeading;
  vRoll        = valRoll;
  vPitch       = valPitch;
  vSats        = gpsSats;
  vSpd         = gpsSpeedKmph;
  vDep         = winchDepthM;
  vDistF       = distFrontValid ? valDistFrontCm : (distValid ? valDistCm : 0.0f);
  vDistL       = distLeftValid  ? valDistLeftCm  : 0.0f;
  vDistR       = distRightValid ? valDistRightCm : 0.0f;
  vSonarF      = sonarFrontRawValid ? valSonarFrontCm : 0.0f;
  vLidarCm     = valLidarFrontCm;
  vHcsr04      = hcsr04Valid ? valHcsr04Cm : 0.0f;
  vDhtOk       = dht11Valid;
  vAirT        = vDhtOk ? valAirTemp : 0.0f;
  vAirH        = vDhtOk ? valAirHum  : 0.0f;
  vThermObj    = thermalObjC;
  vThermAmb    = thermalAmbC;
  vThermMax    = thermalMaxC;
  vThermDelta  = thermalDeltaWaterC;
  vThermKind   = thermalSensorKind;
  vAdsOk       = hasADS1115;
  vHw          = hwHealthMask;
  vAlerts      = systemAlertFlags;
  vS3Temp      = valS3ChipTemp;
  vRssi        = pendingPongRssi;
  vSnr         = pendingPongSnr;
  vBFlags      = (wifiOtaActive ? USV_BFLAG_WIFI_OTA_ON : 0U) |
                 (obstacleAvoidEnabled ? USV_BFLAG_OBS_AVOID : 0U) |
                 (solarEcoMode ? USV_BFLAG_SOLAR_ECO : 0U) |
                 (leakAlertActive ? USV_BFLAG_LEAK_ALERT : 0U) |
                 (camCutoffActive ? USV_BFLAG_CAM_CUTOFF : 0U) |
                 (gridMissionActive ? USV_BFLAG_GRID_ACTIVE : 0U) |
                 (hasBlackboxRecords() ? USV_BFLAG_BLACKBOX_PENDING : 0U) |
                 (hasADS1115 ? USV_BFLAG_ADS1115_ACTIVE : 0U) |
                 ((uint16_t)constrain(abs(curMotor), 0, 255) << 8);
  portEXIT_CRITICAL(&dataMux);

  float lidarHz = sf(getYds2mdScanHz());
  float chipT   = sf((isfinite(vS3Temp) && vS3Temp > 1.0f) ? vS3Temp : temperatureRead());
  int batPct    = (vBatValid && isfinite(vBat) && vBat > 1.0f)
                    ? calcBattery3SPercent(vBat, vForcedCells)
                    : 0;
  int rssiOut   = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : (vRssi != 0 ? vRssi : -100);
  const char* thermName = (vThermKind == 1) ? "AMG8833"
                        : ((vThermKind == 2) ? "MLX90640"
                        : ((vThermKind == 3) ? "MLX90614" : "NONE"));

  int n = snprintf(
    outBuf, maxLen,
    "{\"device_id\":\"USV-S3-01\",\"node_role\":\"buoy_s3\",\"link_tier\":\"%s\",\"seq\":%lu,"
    "\"ph\":%.2f,\"do\":%.2f,\"tds\":%.0f,\"ntu\":%.1f,\"temp\":%.2f,\"wqi\":%d,"
    "\"bat\":%.2f,\"batpct\":%d,\"amp\":%.2f,\"solv\":%.2f,\"solw\":%.1f,\"bstv\":%.2f,"
    "\"lat\":%.6f,\"lng\":%.6f,\"hdg\":%.1f,\"roll\":%.1f,\"pitch\":%.1f,\"sats\":%u,\"spd\":%.2f,\"dep\":%.2f,"
    "\"dist_f\":%.1f,\"dist_l\":%.1f,\"dist_r\":%.1f,\"sonar_f_cm\":%.1f,\"lidar_cm\":%.1f,\"lidar_hz\":%.1f,\"hcsr04_cm\":%.1f,"
    "\"air_temp\":%.1f,\"air_hum\":%.1f,\"dht_ok\":%s,"
    "\"has_thermal\":%s,\"thermal_obj_c\":%.2f,\"thermal_amb_c\":%.2f,\"thermal_max_c\":%.2f,\"thermal_delta_water_c\":%.2f,\"thermal_sensor\":\"%s\","
    "\"ads1115\":%d,\"hwm\":%u,\"alr\":%u,\"s3_bflags\":%u,\"s3_temp\":%.1f,\"s3_heap\":%lu,\"rssi\":%d,\"snr\":%.1f,\"fw\":\"%s\"}",
    getActiveLinkTierName(vLinkTier), (unsigned long)seqSnap,
    sf(vPH), sf(vDO), sf(vTDS), sf(vNTU), sf(vTemp), vWQI,
    sf(vBat), batPct, sf(vAmp), sf(vSolV), sf(vSolW), sf(vBstV),
    sd(vLat), sd(vLng), sf(vHdg), sf(vRoll), sf(vPitch), (unsigned int)vSats, sf(vSpd), sf(vDep),
    sf(vDistF), sf(vDistL), sf(vDistR), sf(vSonarF), sf(vLidarCm), lidarHz, sf(vHcsr04),
    sf(vAirT), sf(vAirH), vDhtOk ? "true" : "false",
    (vThermKind > 0) ? "true" : "false", sf(vThermObj), sf(vThermAmb), sf(vThermMax), sf(vThermDelta), thermName,
    vAdsOk ? 1 : 0, (unsigned int)vHw, (unsigned int)vAlerts, (unsigned int)vBFlags,
    chipT, (unsigned long)ESP.getFreeHeap(), rssiOut, sf(vSnr), FW_VERSION
  );
  return (n > 0 && (size_t)n < maxLen);
}

static bool buildUsvWifiCloudUrl(char* outBuf, size_t maxLen) {
  char baseUrl[180];
  float vPH, vDO, vTDS, vNTU, vTemp, vAmp, vBat, vRoll, vPitch, vHdg;
  double vLat, vLng;
  uint16_t vHw, vFlags2;
  uint8_t vAlerts, vSats, vPwrSt;
  int vWQI;
  float vEC, vDep, vSpd, vAlt, vHomeD, vTgtHdg, vDist, vSolV, vBstV, vSolW, vSAmp;
  uint32_t seqSnap;

  portENTER_CRITICAL(&dataMux);
  copyStringSafe(baseUrl, sizeof(baseUrl), googleScriptUrl);
  vPH = valPH; vDO = valDO; vTDS = valTDS; vNTU = valNTU; vTemp = valTemp;
  vAmp = valAmp; vBat = valVolt3S; vRoll = valRoll; vPitch = valPitch; vHdg = valHeading;
  vLat = gpsLat; vLng = gpsLng; vHw = hwHealthMask; vAlerts = systemAlertFlags;
  vFlags2 = flags2; vWQI = valWQI; vEC = valEC; vDep = winchDepthM;
  vSats = gpsSats; vSpd = gpsSpeedKmph; vAlt = gpsAltM; vHomeD = homeDistanceM;
  vTgtHdg = targetHeadingDeg;
  vDist = distFrontValid ? valDistFrontCm : (distValid ? valDistCm : 0.0f);
  vSolV = valSolarVolt; vBstV = valBoostVolt; vSolW = valSolarWatt; vSAmp = valSignedAmp;
  vPwrSt = powerSystemState;
  seqSnap = usvTxSeq;
  portEXIT_CRITICAL(&dataMux);

  if (!isValidGoogleScriptUrl(baseUrl)) return false;

  int hwPct = 0;
  for (int i = 0; i < HW_TOTAL_COMPONENTS; i++) if (vHw & (1U << i)) hwPct++;
  hwPct = (hwPct * 100) / HW_TOTAL_COMPONENTS;
  float vWatt = vBat * vAmp;
  bool alarmNow = (vAlerts & (ALERT_MOTOR_JAM | ALERT_HIGH_TILT | ALERT_WATER_QUAL | ALERT_LOW_BATTERY)) != 0;
  int rssiSnap = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -100;

  snprintf(
    outBuf, maxLen,
    "%s?mode=tele&seq=%lu&ph=%.2f&do=%.2f&tds=%.0f&ntu=%.0f"
    "&temp=%.1f&watt=%.1f&amp=%.2f&bat=%.2f&roll=%.1f&pitch=%.1f&hdg=%.0f"
    "&lat=%.5f&lng=%.5f&rssi=%d&snr=0.0&hw=%d&hwm=%u&alr=%u&wqi=%d&dep=%.2f&ec=%.0f"
    "&sats=%u&spd=%.2f&alt=%.1f&homed=%.1f&flags2=%u&tgthdg=%.0f"
    "&dist=%.0f&solv=%.1f&bstv=%.1f&solw=%.1f&samp=%.2f&pwrst=%u"
    "&airt=%.1f&airh=%.0f&sr04=%.0f&ads=%d&alarm=%d&src=USV_S3_WIFI&fw=%s",
    baseUrl, (unsigned long)seqSnap,
    vPH, vDO, vTDS, vNTU, vTemp, vWatt, vAmp, vBat,
    vRoll, vPitch, vHdg, vLat, vLng, rssiSnap,
    hwPct, (unsigned int)vHw, (unsigned int)vAlerts, vWQI, vDep, vEC,
    (unsigned int)vSats, vSpd, vAlt, vHomeD, (unsigned int)vFlags2, vTgtHdg,
    vDist, vSolV, vBstV, vSolW, vSAmp, (unsigned int)vPwrSt,
    dht11Valid ? valAirTemp : 0.0f, dht11Valid ? valAirHum : 0.0f,
    hcsr04Valid ? valHcsr04Cm : 0.0f, hasADS1115 ? 1 : 0,
    alarmNow ? 1 : 0, FW_VERSION
  );
  return true;
}

static void taskUsvWifiCloud(void* pvParam) {
  (void)pvParam;
  unsigned long lastPushMs = 0;
  unsigned long lastCloudPostMs = 0;
  unsigned long cloudRetryMs = 3000UL;
  unsigned long gsheetRetryMs = 10000UL;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    if (otaInProgress || batTier3CutoffActive || usvWifiTransitionPaused) continue;
    unsigned long now = millis();

    char srvUrlLocal[180], srvKeyLocal[64];
    portENTER_CRITICAL(&dataMux);
    copyStringSafe(srvUrlLocal, sizeof(srvUrlLocal), cloudServerUrl);
    copyStringSafe(srvKeyLocal, sizeof(srvKeyLocal), cloudApiKey);
    portEXIT_CRITICAL(&dataMux);

    bool srvValid = isValidCloudServerUrl(srvUrlLocal);
    bool srvIsHttps = srvValid && (strncmp(srvUrlLocal, "https://", 8) == 0);
    bool dueCloudPost = srvValid &&
                        (lastCloudPostMs == 0 || (now - lastCloudPostMs >= cloudRetryMs)) &&
                        (ESP.getMaxAllocHeap() >= (srvIsHttps ? 40000U : 20000U));
    bool dueGsheet = !dueCloudPost &&
                     (lastPushMs == 0 || (now - lastPushMs >= gsheetRetryMs)) &&
                     (ESP.getMaxAllocHeap() >= 40000U);
    if (!dueCloudPost && !dueGsheet) continue;

    bool took = lockUsvWifiCtrl(false, pdMS_TO_TICKS(150));
    if (!took) continue;
    bool canPush = !otaInProgress && !batTier3CutoffActive && !usvWifiTransitionPaused &&
                   (WiFi.status() == WL_CONNECTED) && !usvStaJoinedGcs;
    if (canPush) {
      usvWifiCloudBusy = true;
    }
    unlockUsvWifiCtrl(took, false);
    if (!canPush) continue;

    if (dueCloudPost) {
      static char jsonBuf[1280];
      static char rtdbBuf[1536];
      static char targetUrl[220];
      bool srvIsRtdb = isFirebaseRtdbUrl(srvUrlLocal);
      if (!buildUsvCloudIngestJson(jsonBuf, sizeof(jsonBuf))) {
        bool tookClr = lockUsvWifiCtrl(false, pdMS_TO_TICKS(100));
        usvWifiCloudBusy = false;
        unlockUsvWifiCtrl(tookClr, false);
        continue;
      }
      const char* sendBody = jsonBuf;
      const char* sendUrl  = srvUrlLocal;
      if (srvIsRtdb) {
        if (!buildFirebaseRtdbNodeUrl(srvUrlLocal, "esp32_s3", targetUrl, sizeof(targetUrl)) ||
            !wrapFirebaseRtdbPayload(jsonBuf, srvKeyLocal, rtdbBuf, sizeof(rtdbBuf))) {
          bool tookClr = lockUsvWifiCtrl(false, pdMS_TO_TICKS(100));
          usvWifiCloudBusy = false;
          unlockUsvWifiCtrl(tookClr, false);
          continue;
        }
        sendBody = rtdbBuf;
        sendUrl  = targetUrl;
      }
      lastCloudPostMs = now;

      HTTPClient http;
      http.setReuse(false);
      http.setTimeout(3500);
      http.setConnectTimeout(2500);
      int httpCode = -1;
      bool ok = false;
      if (!usvWifiTransitionPaused) {
        if (srvIsHttps) {
          WiFiClientSecure secClient;
          secClient.setCACert(USV_ROOT_CA_PEM);
          secClient.setHandshakeTimeout(5);
          secClient.setTimeout(4000);
          if (http.begin(secClient, sendUrl)) {
            http.addHeader("Content-Type", "application/json");
            if (!srvIsRtdb && srvKeyLocal[0] != '\0') http.addHeader("X-USV-Key", srvKeyLocal);
            httpCode = srvIsRtdb ? http.PUT((uint8_t*)sendBody, strlen(sendBody)) : http.POST((uint8_t*)sendBody, strlen(sendBody));
            ok = (httpCode >= 200 && httpCode < 300);
            http.end();
          }
          secClient.stop();
        } else {
          WiFiClient plainClient;
          plainClient.setTimeout(4000);
          if (http.begin(plainClient, sendUrl)) {
            http.addHeader("Content-Type", "application/json");
            if (!srvIsRtdb && srvKeyLocal[0] != '\0') http.addHeader("X-USV-Key", srvKeyLocal);
            httpCode = srvIsRtdb ? http.PUT((uint8_t*)sendBody, strlen(sendBody)) : http.POST((uint8_t*)sendBody, strlen(sendBody));
            ok = (httpCode >= 200 && httpCode < 300);
            http.end();
          }
          plainClient.stop();
        }
      }

      portENTER_CRITICAL(&dataMux);
      usvSrvLastHttp = httpCode;
      if (ok) {
        usvSrvPushOkCnt++;
        lastWifiCloudServerOkMs = millis();
      } else {
        usvSrvPushFailCnt++;
      }
      portEXIT_CRITICAL(&dataMux);

      bool tookEnd = lockUsvWifiCtrl(false, pdMS_TO_TICKS(150));
      usvWifiCloudBusy = false;
      int rssiNow = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -100;
      unlockUsvWifiCtrl(tookEnd, false);

      cloudRetryMs = ok ? 3000UL : min(30000UL, cloudRetryMs * 2UL);
      if (ok) {
        Serial.printf("[USV-WIFI-SRV] POST OK (HTTP %d, Tong=%lu, RSSI=%d)\n",
                      httpCode, (unsigned long)usvSrvPushOkCnt, rssiNow);
      } else {
        Serial.printf("[USV-WIFI-SRV] POST ERR (HTTP %d, backoff=%lums)\n", httpCode, cloudRetryMs);
      }
      continue;
    }

    static char url[960];
    if (!buildUsvWifiCloudUrl(url, sizeof(url))) {
      bool tookClr = lockUsvWifiCtrl(false, pdMS_TO_TICKS(100));
      usvWifiCloudBusy = false;
      unlockUsvWifiCtrl(tookClr, false);
      continue;
    }
    lastPushMs = now;

    WiFiClientSecure client;
    client.setCACert(USV_ROOT_CA_PEM);
    client.setHandshakeTimeout(5);
    client.setTimeout(5000);
    HTTPClient https;
    https.setReuse(false);
    https.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    https.setTimeout(6000);
    https.setConnectTimeout(4000);

    int httpCode = -1;
    bool gsBodyBusy = false;
    bool ok = false;
    if (!usvWifiTransitionPaused && https.begin(client, url)) {
      httpCode = https.GET();
      if (httpCode == 200) {
        String body = https.getString();
        const char* p = body.c_str();
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (strncmp(p, "BUSY", 4) == 0) {
          gsBodyBusy = true;
          ok = false;
        } else {
          ok = true;
        }
      } else if (httpCode == 302) {
        ok = true;
      }
      https.end();
    }
    client.stop();
    usvWifiCloudLastHttp = ok ? httpCode : (gsBodyBusy ? -6 : httpCode);

    bool tookEnd = lockUsvWifiCtrl(false, pdMS_TO_TICKS(150));
    usvWifiCloudBusy = false;
    int rssiNow = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : -100;
    unlockUsvWifiCtrl(tookEnd, false);

    if (ok) {
      gsheetRetryMs = 10000UL;
      usvWifiCloudPushCount++;
      Serial.printf("[USV-WIFI-CLOUD] Push OK (HTTP %d, Tong=%lu, RSSI=%d)\n",
                    httpCode, (unsigned long)usvWifiCloudPushCount, rssiNow);
    } else if (gsBodyBusy) {
      gsheetRetryMs = min(60000UL, gsheetRetryMs * 2UL);
      Serial.printf("[USV-WIFI-CLOUD] Sheets BUSY -> backoff %lums\n", gsheetRetryMs);
    } else {
      gsheetRetryMs = min(120000UL, gsheetRetryMs * 2UL);
      Serial.printf("[USV-WIFI-CLOUD] Push ERR (HTTP %d, backoff %lums)\n", httpCode, gsheetRetryMs);
    }
  }
}

void startUsvWifiCloudTask() {
  ensureUsvWifiCtrlMutex();
  if (usvWifiCloudTaskHandle == nullptr) {
    xTaskCreatePinnedToCore(taskUsvWifiCloud, "usvWifiCloud", 10240, nullptr, 1, &usvWifiCloudTaskHandle, 0);
    Serial.println(F("[USV-WIFI-CLOUD] Da khoi chay tac vu dong bo Cloud qua Wi-Fi STA (Core 0)."));
  }
}

