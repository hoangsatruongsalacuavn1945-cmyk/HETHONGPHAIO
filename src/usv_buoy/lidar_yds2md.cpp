#include "config_pins.h"
#include "lidar_yds2md.h"
#include <driver/gpio.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(USE_YDS2MD_LIDAR) && USE_YDS2MD_LIDAR

// Sử dụng UART0 (Serial0) vì USB CDC dùng Serial; GPIO Matrix định tuyến RX vào PIN_LIDAR_RX (37)
static HardwareSerial &lidarUart = Serial0;

static const uint8_t YDS_MAX_LSN = 80;
static const uint16_t YDS_BINS = 180; // Độ phân giải 2 độ/slot (0..358°)
static const unsigned long YDS_FRESH_TTL_MS = 1000UL;

struct YdsBinSlot {
  uint16_t distMm;
  uint8_t  intensity;
  uint32_t tsMs;
};

enum YdsParseState : uint8_t {
  YST_WAIT_AA = 0,
  YST_WAIT_55,
  YST_HDR,
  YST_PAYLOAD
};

static portMUX_TYPE lidarMux = portMUX_INITIALIZER_UNLOCKED;
static YdsBinSlot lidarBins[YDS_BINS];

static YdsParseState yState = YST_WAIT_AA;
static uint8_t yHdr[8];
static uint8_t yHdrIdx = 0;
static uint8_t yPay[YDS_MAX_LSN * 3];
static uint16_t yPayIdx = 0;
static uint16_t yPayNeed = 0;

static uint8_t  yMotorPwm = 180;
static bool     yInited = false;
static uint32_t yLastValidMs = 0;
static float    yPrevStartDeg = -1.0f;
static bool     ySawStartBit  = false;

// Bộ đếm cửa sổ 1 giây
static uint32_t yWinStartMs = 0;
static uint32_t yWinPktsOk = 0;
static uint32_t yWinPktsBad = 0;
static uint32_t yWinRevs = 0;

static float    yStatHz = 0.0f;
static uint16_t yStatRpm = 0;
static uint32_t yStatPktsOk = 0;
static uint32_t yStatPktsBad = 0;

static void rollYdsWindow(uint32_t nowMs) {
  if (nowMs - yWinStartMs < 1000UL) return;
  float dt = (float)(nowMs - yWinStartMs) / 1000.0f;
  float hz = (dt > 0.05f) ? ((float)yWinRevs / dt) : 0.0f;
  uint16_t rpm = (uint16_t)lroundf(hz * 60.0f);
  portENTER_CRITICAL(&lidarMux);
  yStatHz      = hz;
  yStatRpm     = rpm;
  yStatPktsOk  = yWinPktsOk;
  yStatPktsBad = yWinPktsBad;
  portEXIT_CRITICAL(&lidarMux);
  yWinStartMs = nowMs;
  yWinPktsOk  = 0;
  yWinPktsBad = 0;
  yWinRevs    = 0;
}

static void decodeYdsPacket(uint32_t nowMs) {
  uint8_t  ct  = yHdr[0];
  uint8_t  lsn = yHdr[1];
  uint16_t fsa = (uint16_t)yHdr[2] | ((uint16_t)yHdr[3] << 8);
  uint16_t lsa = (uint16_t)yHdr[4] | ((uint16_t)yHdr[5] << 8);
  uint16_t cs  = (uint16_t)yHdr[6] | ((uint16_t)yHdr[7] << 8);

  uint16_t calc = 0x55AAU ^ ((uint16_t)ct | ((uint16_t)lsn << 8)) ^ fsa ^ lsa;
  for (uint8_t i = 0; i < lsn; i++) {
    uint8_t  b0 = yPay[3 * i];
    uint16_t w  = (uint16_t)yPay[3 * i + 1] | ((uint16_t)yPay[3 * i + 2] << 8);
    calc ^= (uint16_t)b0;
    calc ^= w;
  }

  if (calc != cs) {
    yWinPktsBad++;
    return;
  }

  yWinPktsOk++;

  float aStart = (float)(fsa >> 1) / 64.0f;
  float aEnd   = (float)(lsa >> 1) / 64.0f;
  bool isStartPkt = (ct & 0x01U) != 0;
  if (isStartPkt) {
    yWinRevs++;
    ySawStartBit = true;
  } else if (!ySawStartBit && yPrevStartDeg >= 0.0f && aStart < yPrevStartDeg - 180.0f) {
    yWinRevs++;
  }
  yPrevStartDeg = aStart;

  float diff = aEnd - aStart;
  if (diff < 0.0f) diff += 360.0f;

  struct DecodedPt {
    uint16_t bin;
    uint16_t distMm;
    uint8_t  intensity;
  };
  DecodedPt pts[YDS_MAX_LSN];
  uint8_t ptCnt = 0;
  for (uint8_t i = 0; i < lsn; i++) {
    uint8_t  inten = yPay[3 * i];
    uint16_t rawD  = (uint16_t)yPay[3 * i + 1] | ((uint16_t)yPay[3 * i + 2] << 8);
    uint16_t mm    = rawD >> 2;
    if (mm < 80 || mm > 12000) continue;

    float ang = aStart;
    if (lsn > 1) {
      ang += (diff * (float)i) / (float)(lsn - 1);
    }
    while (ang < 0.0f) ang += 360.0f;
    while (ang >= 360.0f) ang -= 360.0f;

    pts[ptCnt].bin       = (uint16_t)(lroundf(ang * 0.5f)) % YDS_BINS;
    pts[ptCnt].distMm    = mm;
    pts[ptCnt].intensity = inten;
    ptCnt++;
  }

  portENTER_CRITICAL(&lidarMux);
  yLastValidMs = nowMs;
  for (uint8_t i = 0; i < ptCnt; i++) {
    uint16_t bin = pts[i].bin;
    lidarBins[bin].distMm    = pts[i].distMm;
    lidarBins[bin].intensity = pts[i].intensity;
    lidarBins[bin].tsMs      = nowMs;
  }
  portEXIT_CRITICAL(&lidarMux);
}

void initYds2mdLidar() {
  memset((void *)lidarBins, 0, sizeof(lidarBins));
  ledcSetup(LIDAR_LEDC_CH, LIDAR_LEDC_FREQ, LIDAR_LEDC_RES);
  ledcAttachPin(PIN_LIDAR_PWM, LIDAR_LEDC_CH);
  ledcWrite(LIDAR_LEDC_CH, (batTier3CutoffActive || otaInProgress) ? 0 : yMotorPwm);

  lidarUart.setRxBufferSize(1024);
  lidarUart.begin(115200, SERIAL_8N1, PIN_LIDAR_RX, -1);
  // Detach UART0 U0TXD from GPIO 43 (PIN_MOTOR_R_IN3) so L298N Channel B IN3 stays pure GPIO
  gpio_reset_pin((gpio_num_t)PIN_MOTOR_R_IN3);
  pinMode(PIN_MOTOR_R_IN3, OUTPUT);
  digitalWrite(PIN_MOTOR_R_IN3, LOW);
  yWinStartMs = millis();
  yInited = true;
  Serial.printf("[USV-LIDAR] YDS2MD-3-1 san sang: RX=GPIO%d (UART0 115200), PWM=GPIO%d (LEDC Ch%d 20kHz, duty=%u)\n",
                PIN_LIDAR_RX, PIN_LIDAR_PWM, LIDAR_LEDC_CH, (unsigned int)yMotorPwm);
}

void setYds2mdPwm(uint8_t pwmVal) {
  yMotorPwm = pwmVal;
  if (yInited) {
    ledcWrite(LIDAR_LEDC_CH, (batTier3CutoffActive || otaInProgress) ? 0 : yMotorPwm);
  }
}

uint8_t getYds2mdPwm() {
  return yMotorPwm;
}

bool isYds2mdActive() {
  if (!yInited) return false;
  uint32_t lastMs = 0;
  portENTER_CRITICAL(&lidarMux);
  lastMs = yLastValidMs;
  portEXIT_CRITICAL(&lidarMux);
  return (lastMs > 0) && ((millis() - lastMs) <= YDS_FRESH_TTL_MS);
}

float getYds2mdScanHz() {
  if (!isYds2mdActive()) return 0.0f;
  float hz = 0.0f;
  portENTER_CRITICAL(&lidarMux);
  hz = yStatHz;
  portEXIT_CRITICAL(&lidarMux);
  return hz;
}

void getYds2mdStats(uint16_t &outRpm, uint32_t &outOk, uint32_t &outBad) {
  bool active = isYds2mdActive();
  portENTER_CRITICAL(&lidarMux);
  outRpm = active ? yStatRpm : 0;
  outOk  = yStatPktsOk;
  outBad = yStatPktsBad;
  portEXIT_CRITICAL(&lidarMux);
}

void pollYds2mdLidar() {
  if (!yInited) return;
  uint32_t nowMs = millis();

  // Tự kích xung mô-tơ LiDAR ngoài trời nếu bị kẹt/cứng dây curoa (PWM 225 trong 400ms mỗi 15s khi mất luồng >= 8s)
  // Cắt PWM về 0 và cấm kích xung khi pin kiệt Tier 3 hoặc đang nạp OTA
  static uint32_t kickLastTryMs   = 0;
  static uint32_t kickEndMs       = 0;
  static bool     kickingMotor    = false;
  static bool     motorSuppressed = false;
  if (batTier3CutoffActive || otaInProgress) {
    if (!motorSuppressed || kickingMotor) {
      kickingMotor    = false;
      motorSuppressed = true;
      ledcWrite(LIDAR_LEDC_CH, 0);
    }
  } else {
    if (motorSuppressed) {
      motorSuppressed = false;
      ledcWrite(LIDAR_LEDC_CH, yMotorPwm);
    }
    if (kickingMotor) {
      if ((int32_t)(nowMs - kickEndMs) >= 0) {
        kickingMotor = false;
        ledcWrite(LIDAR_LEDC_CH, yMotorPwm);
      }
    } else if (yMotorPwm > 0 && !isYds2mdActive()) {
      uint32_t lastValidSnap = 0;
      portENTER_CRITICAL(&lidarMux);
      lastValidSnap = yLastValidMs;
      portEXIT_CRITICAL(&lidarMux);
      uint32_t idleMs = (lastValidSnap > 0) ? (nowMs - lastValidSnap) : nowMs;
      if (idleMs >= 8000UL && (kickLastTryMs == 0 || (nowMs - kickLastTryMs >= 15000UL))) {
        kickLastTryMs = nowMs;
        kickEndMs     = nowMs + 400UL;
        kickingMotor  = true;
        ledcWrite(LIDAR_LEDC_CH, 225);
      }
    }
  }
  int guard = 0;
  while (lidarUart.available() > 0 && guard++ < 512) {
    uint8_t b = (uint8_t)lidarUart.read();
    switch (yState) {
      case YST_WAIT_AA:
        if (b == 0xAA) yState = YST_WAIT_55;
        break;
      case YST_WAIT_55:
        if (b == 0x55) {
          yHdrIdx = 0;
          yState = YST_HDR;
        } else if (b != 0xAA) {
          yState = YST_WAIT_AA;
        }
        break;
      case YST_HDR:
        yHdr[yHdrIdx++] = b;
        if (yHdrIdx >= 8) {
          uint8_t lsn = yHdr[1];
          if (lsn == 0 || lsn > YDS_MAX_LSN) {
            yState = YST_WAIT_AA;
          } else {
            yPayNeed = (uint16_t)lsn * 3U;
            yPayIdx = 0;
            yState = YST_PAYLOAD;
          }
        }
        break;
      case YST_PAYLOAD:
        yPay[yPayIdx++] = b;
        if (yPayIdx >= yPayNeed) {
          decodeYdsPacket(nowMs);
          yState = YST_WAIT_AA;
        }
        break;
    }
  }
  rollYdsWindow(nowMs);
}

void getYds2mdSectorCm(bool &hasFront, float &frontCm,
                       bool &hasLeft,  float &leftCm,
                       bool &hasRight, float &rightCm) {
  hasFront = false; frontCm = 0.0f;
  hasLeft  = false; leftCm  = 0.0f;
  hasRight = false; rightCm = 0.0f;
  if (!yInited) return;

  uint32_t nowMs = millis();
  const uint16_t stopMm = (uint16_t)(OBSTACLE_STOP_CM * 10.0f);
  uint16_t minCloseF = 0xFFFF, minFarF = 0xFFFF, closeCntF = 0;
  uint16_t minCloseL = 0xFFFF, minFarL = 0xFFFF, closeCntL = 0;
  uint16_t minCloseR = 0xFFFF, minFarR = 0xFFFF, closeCntR = 0;

  portENTER_CRITICAL(&lidarMux);
  for (uint16_t i = 0; i < YDS_BINS; i++) {
    YdsBinSlot s = lidarBins[i];
    if (s.distMm == 0 || (nowMs - s.tsMs) > YDS_FRESH_TTL_MS) continue;
    uint16_t deg = i * 2U;
    if (deg <= 30U || deg >= 330U) {
      if (s.distMm < stopMm) {
        closeCntF++;
        if (s.distMm < minCloseF) minCloseF = s.distMm;
      } else if (s.distMm < minFarF) {
        minFarF = s.distMm;
      }
    } else if (deg >= 60U && deg <= 120U) {
      if (s.distMm < stopMm) {
        closeCntR++;
        if (s.distMm < minCloseR) minCloseR = s.distMm;
      } else if (s.distMm < minFarR) {
        minFarR = s.distMm;
      }
    } else if (deg >= 240U && deg <= 300U) {
      if (s.distMm < stopMm) {
        closeCntL++;
        if (s.distMm < minCloseL) minCloseL = s.distMm;
      } else if (s.distMm < minFarL) {
        minFarL = s.distMm;
      }
    }
  }
  portEXIT_CRITICAL(&lidarMux);

  // Yêu cầu >= 2 bin hợp lệ trong vùng trước khi báo vật cản gần (< OBSTACLE_STOP_CM) để lọc nhiễu tia nước/mưa
  uint16_t minF = (closeCntF >= 2U) ? minCloseF : minFarF;
  uint16_t minR = (closeCntR >= 2U) ? minCloseR : minFarR;
  uint16_t minL = (closeCntL >= 2U) ? minCloseL : minFarL;

  if (minF != 0xFFFF) { hasFront = true; frontCm = minF * 0.1f; }
  if (minR != 0xFFFF) { hasRight = true; rightCm = minR * 0.1f; }
  if (minL != 0xFFFF) { hasLeft  = true; leftCm  = minL * 0.1f; }
}

int formatYds2mdJson(char *outBuf, size_t outSize) {
  if (!outBuf || outSize < 256) return 0;

  YdsBinSlot snap[YDS_BINS];
  float hz = 0.0f;
  uint16_t rpm = 0;
  uint32_t okP = 0, badP = 0, lastMs = 0;
  uint8_t pwm = yMotorPwm;

  portENTER_CRITICAL(&lidarMux);
  memcpy(snap, (const void *)lidarBins, sizeof(snap));
  hz     = yStatHz;
  rpm    = yStatRpm;
  okP    = yStatPktsOk;
  badP   = yStatPktsBad;
  lastMs = yLastValidMs;
  portEXIT_CRITICAL(&lidarMux);

  uint32_t nowMs = millis();
  bool active = yInited && (lastMs > 0) && ((nowMs - lastMs) <= YDS_FRESH_TTL_MS);

  uint16_t minMm = 0xFFFF;
  uint16_t minDeg = 0;
  for (uint16_t i = 0; i < YDS_BINS; i++) {
    if (snap[i].distMm > 0 && (nowMs - snap[i].tsMs) <= YDS_FRESH_TTL_MS) {
      if (snap[i].distMm < minMm) {
        minMm = snap[i].distMm;
        minDeg = i * 2U;
      }
    }
  }

  int pos = snprintf(
      outBuf, outSize,
      "{\"ok\":true,\"has_lidar\":%s,\"hz\":%.1f,\"rpm\":%u,"
      "\"pkts_ok\":%lu,\"pkts_bad\":%lu,\"pwm\":%u,"
      "\"min_mm\":%u,\"min_deg\":%u,\"pts\":[",
      active ? "true" : "false", hz, (unsigned int)rpm,
      (unsigned long)okP, (unsigned long)badP, (unsigned int)pwm,
      (minMm == 0xFFFF) ? 0U : (unsigned int)minMm, (unsigned int)minDeg);
  if (pos < 0) return 0;
  if ((size_t)pos >= outSize) pos = (int)outSize - 1;

  bool first = true;
  for (uint16_t i = 0; i < YDS_BINS && (size_t)pos + 24 < outSize; i++) {
    if (snap[i].distMm == 0 || (nowMs - snap[i].tsMs) > YDS_FRESH_TTL_MS) continue;
    int w = snprintf(outBuf + pos, outSize - (size_t)pos,
                     "%s[%u,%u,%u]",
                     first ? "" : ",",
                     (unsigned int)(i * 2U),
                     (unsigned int)snap[i].distMm,
                     (unsigned int)snap[i].intensity);
    if (w < 0) break;
    if ((size_t)pos + (size_t)w >= outSize) {
      pos = (int)outSize - 1;
      break;
    }
    pos += w;
    first = false;
  }

  if ((size_t)pos + 3 < outSize) {
    int w = snprintf(outBuf + pos, outSize - (size_t)pos, "]}");
    if (w > 0) {
      pos = ((size_t)pos + (size_t)w < outSize) ? (pos + w) : ((int)outSize - 1);
    }
  }
  return pos;
}

#else

void initYds2mdLidar() {}
void pollYds2mdLidar() {}
void setYds2mdPwm(uint8_t pwmVal) { (void)pwmVal; }
uint8_t getYds2mdPwm() { return 0; }
bool isYds2mdActive() { return false; }
float getYds2mdScanHz() { return 0.0f; }
void getYds2mdStats(uint16_t &outRpm, uint32_t &outOk, uint32_t &outBad) {
  outRpm = 0; outOk = 0; outBad = 0;
}
void getYds2mdSectorCm(bool &hasFront, float &frontCm,
                       bool &hasLeft,  float &leftCm,
                       bool &hasRight, float &rightCm) {
  hasFront = false; frontCm = 0.0f;
  hasLeft  = false; leftCm  = 0.0f;
  hasRight = false; rightCm = 0.0f;
}
int formatYds2mdJson(char *outBuf, size_t outSize) {
  if (!outBuf || outSize < 64) return 0;
  return snprintf(outBuf, outSize,
                  "{\"ok\":true,\"has_lidar\":false,\"hz\":0,\"rpm\":0,\"pkts_ok\":0,\"pkts_bad\":0,\"pwm\":0,\"min_mm\":0,\"min_deg\":0,\"pts\":[]}");
}

#endif
