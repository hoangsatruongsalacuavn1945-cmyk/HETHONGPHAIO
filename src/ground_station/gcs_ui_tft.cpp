#include "gcs_config.h"

extern void pollGcsLoRaRxTick();
volatile bool gcsTftRecoveryReq = false;

// =========================================================================
// 5. ABYSSAL NAVAL INSTRUMENT TFT UI (240x320 ZERO-FLICKER + 8 TRANG)
// =========================================================================
static int      sPrevTabPage      = -1;
static uint32_t sPrevPillHash     = 0xFFFFFFFFUL;
static uint32_t sPrevHdrLinkKey   = 0xFFFFFFFFUL;
static uint32_t sPrevHdrTierKey   = 0xFFFFFFFFUL;
static uint32_t sPrevRssiBarKey   = 0xFFFFFFFFUL;
static uint32_t sPrevSrvDotCol    = 0xFFFFFFFFUL;
static uint32_t sPrevBatKey       = 0xFFFFFFFFUL;
static uint32_t sPrevFootMotorKey = 0xFFFFFFFFUL;
static int32_t  sPrevThrustL      = 0x7FFFFFFF;
static int32_t  sPrevThrustR      = 0x7FFFFFFF;
static uint32_t sPrevFootSrcHash  = 0xFFFFFFFFUL;

static uint32_t sPrevP0HorizKey   = 0xFFFFFFFFUL;
static uint32_t sPrevP0PillHash   = 0xFFFFFFFFUL;
static uint32_t sPrevP0DepthKey   = 0xFFFFFFFFUL;
static uint32_t sPrevP0WqiKey     = 0xFFFFFFFFUL;
static uint32_t sPrevP0MetaHash   = 0xFFFFFFFFUL;
static uint32_t sPrevP0PhKey      = 0xFFFFFFFFUL;
static uint32_t sPrevP0TdsKey     = 0xFFFFFFFFUL;
static uint32_t sPrevP0NtuKey     = 0xFFFFFFFFUL;
static uint32_t sPrevP0TempKey    = 0xFFFFFFFFUL;

static uint32_t sPrevP1TopHash    = 0xFFFFFFFFUL;
static uint32_t sPrevP1RowsHash   = 0xFFFFFFFFUL;
static uint32_t sPrevP1ChartHash  = 0xFFFFFFFFUL;
static uint32_t sPrevP1BannerHash = 0xFFFFFFFFUL;

static uint32_t sPrevP2HwHash     = 0xFFFFFFFFUL;
static uint32_t sPrevP2TriHash    = 0xFFFFFFFFUL;
static uint32_t sPrevP2RfHash     = 0xFFFFFFFFUL;
static uint32_t sPrevP2InfoHash   = 0xFFFFFFFFUL;
static uint32_t sPrevP2LogHash    = 0xFFFFFFFFUL;

static uint32_t sPrevP3HudHash    = 0xFFFFFFFFUL;
static uint32_t sPrevP4Hash       = 0xFFFFFFFFUL;
static uint32_t sPrevP5AdcHash    = 0xFFFFFFFFUL;
static uint32_t sPrevP5PwrHash    = 0xFFFFFFFFUL;
static uint32_t sPrevP5LinkHash   = 0xFFFFFFFFUL;
static uint32_t sPrevP5RxHash     = 0xFFFFFFFFUL;
static uint32_t sPrevP5CtrlHash   = 0xFFFFFFFFUL;
static uint32_t sPrevMenuHash     = 0xFFFFFFFFUL;

static unsigned long sPrevCamRxMs = 0;
static bool     sPrevCamLive      = false;
static bool     sPrevCamWaitDrawn = false;
static uint32_t sPrevCamBadgeHash = 0xFFFFFFFFUL;
static uint32_t sPrevCamTextHash  = 0xFFFFFFFFUL;
static uint8_t  sPrevCritMask     = 0;
static bool     sToastWasShown    = false;
static uint32_t sPrevToastHash    = 0xFFFFFFFFUL;

static void resetTftDirtyCaches() {
  sToastWasShown    = false;
  sPrevToastHash    = 0xFFFFFFFFUL;
  sPrevTabPage      = -1;
  sPrevPillHash     = 0xFFFFFFFFUL;
  sPrevHdrLinkKey   = 0xFFFFFFFFUL;
  sPrevHdrTierKey   = 0xFFFFFFFFUL;
  sPrevRssiBarKey   = 0xFFFFFFFFUL;
  sPrevSrvDotCol    = 0xFFFFFFFFUL;
  sPrevBatKey       = 0xFFFFFFFFUL;
  sPrevFootMotorKey = 0xFFFFFFFFUL;
  sPrevThrustL      = 0x7FFFFFFF;
  sPrevThrustR      = 0x7FFFFFFF;
  sPrevFootSrcHash  = 0xFFFFFFFFUL;

  sPrevP0HorizKey   = 0xFFFFFFFFUL;
  sPrevP0PillHash   = 0xFFFFFFFFUL;
  sPrevP0DepthKey   = 0xFFFFFFFFUL;
  sPrevP0WqiKey     = 0xFFFFFFFFUL;
  sPrevP0MetaHash   = 0xFFFFFFFFUL;
  sPrevP0PhKey      = 0xFFFFFFFFUL;
  sPrevP0TdsKey     = 0xFFFFFFFFUL;
  sPrevP0NtuKey     = 0xFFFFFFFFUL;
  sPrevP0TempKey    = 0xFFFFFFFFUL;

  sPrevP1TopHash    = 0xFFFFFFFFUL;
  sPrevP1RowsHash   = 0xFFFFFFFFUL;
  sPrevP1ChartHash  = 0xFFFFFFFFUL;
  sPrevP1BannerHash = 0xFFFFFFFFUL;

  sPrevP2HwHash     = 0xFFFFFFFFUL;
  sPrevP2TriHash    = 0xFFFFFFFFUL;
  sPrevP2RfHash     = 0xFFFFFFFFUL;
  sPrevP2InfoHash   = 0xFFFFFFFFUL;
  sPrevP2LogHash    = 0xFFFFFFFFUL;

  sPrevP3HudHash    = 0xFFFFFFFFUL;
  sPrevP4Hash       = 0xFFFFFFFFUL;
  sPrevP5AdcHash    = 0xFFFFFFFFUL;
  sPrevP5PwrHash    = 0xFFFFFFFFUL;
  sPrevP5LinkHash   = 0xFFFFFFFFUL;
  sPrevP5RxHash     = 0xFFFFFFFFUL;
  sPrevP5CtrlHash   = 0xFFFFFFFFUL;
  sPrevMenuHash     = 0xFFFFFFFFUL;

  sPrevCamRxMs      = 0;
  sPrevCamLive      = false;
  sPrevCamWaitDrawn = false;
  sPrevCamBadgeHash = 0xFFFFFFFFUL;
  sPrevCamTextHash  = 0xFFFFFFFFUL;
}

static uint32_t fnv1aBytes(const void* data, size_t len, uint32_t h = 2166136261UL) {
  const uint8_t* p = (const uint8_t*)data;
  for (size_t i = 0; i < len; i++) {
    h ^= p[i];
    h *= 16777619UL;
  }
  return h;
}

void applyIli9342StabilityPatch() {
  GcsSpiGuard spiLock;
  selectTFT();
  tft.startWrite();
  tft.writecommand(0xB1); // Normal Mode Frame Rate (~70Hz stable, reduces flicker)
  tft.writedata(0x00);
  tft.writedata(0x1B);
  tft.writecommand(0xB4); // 2-dot Display Inversion Control
  tft.writedata(0x02);
  tft.writecommand(0x13); // Normal Display Mode ON
  tft.writecommand(0x29); // Display ON
  tft.endWrite();
  deselectTFT();
}

static bool isS3OnlineUi(unsigned long nowMs, unsigned long lastRxMs, unsigned long expTxIntMs, unsigned long rxCnt) {
  unsigned long onlineTimeoutMs = max(2800UL, expTxIntMs * 2UL + 800UL);
  return (rxCnt > 0) && ((nowMs - lastRxMs) < onlineTimeoutMs);
}

static void calcDualMotorThrustPct(int mPWM, int rAng, int &outPctL, int &outPctR) {
  float thr = constrain(mPWM / 255.0f, -1.0f, 1.0f);
  float str = constrain((rAng - 90.0f) / 45.0f, -1.0f, 1.0f);
  float rawL = thr + str;
  float rawR = thr - str;
  float norm = max(1.0f, max(fabsf(rawL), fabsf(rawR)));
  outPctL = (int)roundf((rawL / norm) * 100.0f);
  outPctR = (int)roundf((rawR / norm) * 100.0f);
}

static void drawNavalCard(int x, int y, int w, int h, uint16_t accent,
                          const char* title = nullptr, uint16_t titleCol = C_AQUA) {
  tft.fillRoundRect(x, y, w, h, 4, C_PANEL_BG);
  tft.drawRoundRect(x, y, w, h, 4, C_BORDER_SUB);
  tft.drawFastHLine(x + 6, y, w - 12, accent);
  if (title && title[0] != '\0') {
    tft.fillRect(x + 5, y + 4, 3, 7, accent);
    tft.setTextColor(titleCol, C_PANEL_BG);
    tft.drawString(title, x + 11, y + 4, 1);
  }
}

static void drawStaticShellCore() {
  resetTftDirtyCaches();
  tft.fillScreen(C_ABYSS_BG);
  tft.setTextPadding(0);

  // Header Aero-Marine 2 tang gon (Y = 0..38)
  tft.fillRect(0, 0, 240, 38, C_HDR_BG);
  tft.drawFastHLine(0, 19, 240, C_BORDER_SUB);
  tft.drawFastHLine(0, 38, 240, C_AQUA);

  // Footer Unified Control Bar sieu gon (Y = 264..318, H = 54px)
  drawNavalCard(3, 264, 234, 54, C_AQUA);
  tft.drawFastHLine(8, 286, 224, C_BORDER_SUB);
}

void drawStaticShell() {
  GcsSpiGuard spiLock;
  selectTFT();
  tft.startWrite();
  drawStaticShellCore();
  tft.endWrite();
  deselectTFT();
}

void drawStaticScreenPage0() {
  drawStaticShellCore();

  // Hang tren (Y = 40..124, H = 84px): Chan troi & WQI/Toi
  drawNavalCard(3,   40, 115, 84, C_AQUA, "CHAN TROI & MUI", C_AQUA);
  drawNavalCard(122, 40, 115, 84, C_MINT, "WQI & TOI", C_MINT);

  // Luoi 2x2 Chi so nuoc so lon (Y = 128..260, moi o 115x64px)
  drawNavalCard(3,   128, 115, 64, C_MINT,   "pH / DO",     C_MINT);
  drawNavalCard(122, 128, 115, 64, C_AQUA,   "TDS / EC",    C_AQUA);
  drawNavalCard(3,   196, 115, 64, C_AMBER,  "DO DUC NTU",  C_AMBER);
  drawNavalCard(122, 196, 115, 64, C_YELLOW, "NHIET DO",    C_YELLOW);
}

void drawStaticScreenPage1() {
  drawStaticShellCore();

  drawNavalCard(3, 40, 234, 102, C_AQUA, "1. DO THI pH(MINT) & NHIET(AQUA)", C_AQUA);
  drawNavalCard(3, 146, 234, 114, C_MINT, "2. HO SO 3 TANG (0.3 / 1.0 / 1.8m)", C_MINT);
  tft.setTextColor(C_AMBER, C_PANEL_BG);
  tft.drawString("TANG    pH   TDS  NTU  T   DO   | 3T", 8, 160, 1);
  tft.drawFastHLine(7, 170, 226, C_BORDER_SUB);

  graphNeedsRedraw = true;
}

void drawStaticScreenPage2() {
  drawStaticShellCore();

  drawNavalCard(3, 40, 234, 118, C_MINT, "1. MA TRAN 16 LINH KIEN PHAO USV", C_MINT);
  tft.drawFastVLine(120, 52, 102, C_BORDER_SUB);

  drawNavalCard(3, 162, 234, 98, C_AQUA, "2. TRI-LINK, RF/4G & SYSTEM LOG", C_AQUA);
}

static void drawTriLinkBar(int x, int y) {
  bool isWifi = (gcsActiveLinkTier == LINK_WIFI_DIRECT);
  bool is4g   = (gcsActiveLinkTier == LINK_SIM4G_LTE || gcsActiveLinkTier == LINK_HYBRID_4G);
  bool isLora = (!isWifi && !is4g);

  auto drawNode = [&](int nx, int nw, const char* lbl, bool active, uint16_t col) {
    uint16_t bg = active ? col : C_TAB_IDLE;
    uint16_t fg = active ? C_BLACK : C_SLATE;
    tft.fillRoundRect(nx, y, nw, 12, 2, bg);
    if (!active) tft.drawRoundRect(nx, y, nw, 12, 2, C_BORDER_SUB);
    tft.setTextColor(fg, bg);
    tft.drawString(lbl, nx + 5, y + 2, 1);
  };

  drawNode(x,       68, "WIFI 20Hz", isWifi, C_MINT);
  tft.setTextColor(C_SLATE, C_PANEL_BG);
  tft.drawString(">", x + 71, y + 2, 1);

  char loraLbl[12];
  snprintf(loraLbl, sizeof(loraLbl), "LORA P%u", (unsigned int)gcsLoraProfile);
  drawNode(x + 80,  58, loraLbl,     isLora, C_AQUA);
  tft.setTextColor(C_SLATE, C_PANEL_BG);
  tft.drawString(">", x + 141, y + 2, 1);

  drawNode(x + 150, 72, gcsSim4gTurboRequested ? "4G TURBO" : "4G LTE", is4g, C_AMBER);
}

void drawStaticScreenPage3() {
  drawStaticShellCore();
  drawNavalCard(3, 40, 234, 220, C_AQUA, "4. 3D LIDAR & O NHIEM NUOC", C_AQUA);
}

void drawStaticScreenPage4() {
  drawStaticShellCore();
  drawNavalCard(3, 40, 234, 220, C_AQUA, "5. RADAR 360d: YDS2MD & JSN", C_AQUA);
}

void drawStaticScreenPage5() {
  drawStaticShellCore();

  drawNavalCard(3, 40,  234, 50, C_AQUA,   "1. DIEN AP CHAN ADC PHAO S3 (mV)", C_AQUA);
  drawNavalCard(3, 93,  234, 50, C_AMBER,  "2. NANG LUONG PIN / SOLAR / WH", C_AMBER);
  drawNavalCard(3, 146, 234, 48, C_MINT,   "3. DUAL-MCU & WIFI COCKPIT LINK", C_MINT);
  drawNavalCard(3, 197, 234, 63, C_AQUA,   "4. JOYSTICK & 4 NUT BAM GCS", C_AQUA);
}

void drawStaticScreenPage6() {
  drawStaticShellCore();
  drawNavalCard(3, 40, 234, 220, C_AQUA, "7. MENU DIEU KHIEN NHANH (24 LENH)", C_AQUA);
}

void drawStaticScreenPage7() {
  drawStaticShellCore();
  drawNavalCard(3, 40, 234, 220, C_MINT, "8. ESP32-CAM LIVE & EDGE AI", C_MINT);
  tft.fillRect(12, 55, 216, 144, C_ABYSS_BG);
  tft.drawRect(11, 54, 218, 146, C_BORDER_SUB);
}

void drawCurrentStaticPage() {
  GcsSpiGuard spiLock;
  int pg = 0;
  portENTER_CRITICAL(&gcsDataMux);
  pg = currentPage;
  portEXIT_CRITICAL(&gcsDataMux);
  selectTFT();
  tft.startWrite();
  if (pg == 0)      drawStaticScreenPage0();
  else if (pg == 1) drawStaticScreenPage1();
  else if (pg == 2) drawStaticScreenPage2();
  else if (pg == 3) drawStaticScreenPage3();
  else if (pg == 4) drawStaticScreenPage4();
  else if (pg == 5) drawStaticScreenPage5();
  else if (pg == 6) drawStaticScreenPage6();
  else              drawStaticScreenPage7();
  tft.endWrite();
  deselectTFT();
}

// =========================================================================
// 5B. DONG CO DO HOA 3D VECTOR CHO MAN HINH TFT (PERSPECTIVE 3D ENGINE)
// =========================================================================
static float tft3dYaw   = 36.0f;
static float tft3dPitch = 32.0f;
static unsigned long lastJoy3dInputMs = 0;

struct Point3D { float x, y, z; };
struct Point2D { int x, y; bool ok; };

inline Point2D project3D(float x, float y, float z, float pitchDeg, float yawDeg,
                         int cx = 108, int cy = 70, float scale = 1.45f, float camDist = 110.0f) {
  float ry = yawDeg * 0.0174532925f;
  float cyaw = cosf(ry), syaw = sinf(ry);
  float x1 = x * cyaw - z * syaw;
  float z1 = x * syaw + z * cyaw;

  float rp = pitchDeg * 0.0174532925f;
  float cpitch = cosf(rp), spitch = sinf(rp);
  float y2 = y * cpitch - z1 * spitch;
  float z2 = y * spitch + z1 * cpitch;

  float dist = z2 + camDist;
  if (dist < 15.0f) return {cx, cy, false};

  float factor = (camDist * scale) / dist;
  int sx = (int)(cx + x1 * factor);
  int sy = (int)(cy - y2 * factor);

  return {sx, sy, true};
}

static bool clipLineRect(int &x0, int &y0, int &x1, int &y1, int xmin, int ymin, int xmax, int ymax) {
  auto outCode = [&](int x, int y) -> uint8_t {
    uint8_t c = 0;
    if (x < xmin) c |= 1; else if (x > xmax) c |= 2;
    if (y < ymin) c |= 4; else if (y > ymax) c |= 8;
    return c;
  };
  uint8_t c0 = outCode(x0, y0), c1 = outCode(x1, y1);
  while (true) {
    if (!(c0 | c1)) return true;
    if (c0 & c1) return false;
    uint8_t out = c0 ? c0 : c1;
    int x = 0, y = 0;
    if (out & 8) {
      x = (y1 != y0) ? x0 + (int)(((long)(x1 - x0) * (ymax - y0)) / (y1 - y0)) : x0;
      y = ymax;
    } else if (out & 4) {
      x = (y1 != y0) ? x0 + (int)(((long)(x1 - x0) * (ymin - y0)) / (y1 - y0)) : x0;
      y = ymin;
    } else if (out & 2) {
      y = (x1 != x0) ? y0 + (int)(((long)(y1 - y0) * (xmax - x0)) / (x1 - x0)) : y0;
      x = xmax;
    } else {
      y = (x1 != x0) ? y0 + (int)(((long)(y1 - y0) * (xmin - x0)) / (x1 - x0)) : y0;
      x = xmin;
    }
    if (out == c0) { x0 = x; y0 = y; c0 = outCode(x0, y0); }
    else           { x1 = x; y1 = y; c1 = outCode(x1, y1); }
  }
}

void draw3DWaterMapTFT(int mPWM, int rAng) {
  bool s3Online = isS3OnlineUi(millis(), lastRxFromBuoy, gcsExpectedTxIntervalMs, rxPacketCount);
  int pctL = 0, pctR = 0;
  calcDualMotorThrustPct(mPWM, rAng, pctL, pctR);

  // Dieu khien xoay 3D bang Joystick hoac tu dong xoay nhe khi ranh tay
  if (joy1HardwarePresent && (fabsf(joyNormX) > 0.12f || fabsf(joyNormY) > 0.12f)) {
    tft3dYaw   += joyNormX * 5.0f;
    tft3dPitch  = constrain(tft3dPitch - joyNormY * 4.0f, 15.0f, 75.0f);
    if (tft3dYaw >= 360.0f) tft3dYaw -= 360.0f;
    if (tft3dYaw < 0.0f)    tft3dYaw += 360.0f;
    lastJoy3dInputMs = millis();
  } else if (sprCanvasCreated && (millis() - lastJoy3dInputMs >= 1500)) {
    tft3dYaw += 1.2f;
    if (tft3dYaw >= 360.0f) tft3dYaw -= 360.0f;
  }

  int pollPct = 0;
  uint16_t pollCol = C_BORDER_SUB;
  if (s3Online && uWQI > 0) {
    pollPct = constrain(100 - uWQI, 0, 100);
    pollCol = (pollPct < 20) ? C_MINT : ((pollPct < 35) ? C_AQUA : ((pollPct < 60) ? C_AMBER : C_CORAL));
  } else if (s3Online && (uNTU > 0.5f || uPH > 0.5f)) {
    int ntuS = (int)constrain(uNTU, 0.0f, 100.0f);
    int phS  = (uPH > 0.5f) ? (int)constrain(fabsf(uPH - 7.0f) * 40.0f, 0.0f, 100.0f) : 0;
    pollPct  = max(ntuS, phS);
    pollCol  = (pollPct < 20) ? C_MINT : ((pollPct < 35) ? C_AQUA : ((pollPct < 60) ? C_AMBER : C_CORAL));
  }

  const bool useSpr = sprCanvasCreated;
  const int ox = useSpr ? 0 : 12;
  const int oy = useSpr ? 0 : 55;
  const int minX = ox, maxX = ox + 215, minY = oy, maxY = oy + 143;

  if (useSpr) sprCanvas.fillSprite(C_ABYSS_BG);
  else        tft.fillRect(12, 55, 216, 144, C_ABYSS_BG);

  auto drawLine3D = [&](float x1, float y1, float z1, float x2, float y2, float z2, uint16_t color) {
    Point2D p1 = project3D(x1, y1, z1, tft3dPitch, tft3dYaw, ox + 108, oy + 68, 1.45f, 110.0f);
    Point2D p2 = project3D(x2, y2, z2, tft3dPitch, tft3dYaw, ox + 108, oy + 68, 1.45f, 110.0f);
    if (!p1.ok || !p2.ok) return;
    int lx0 = p1.x, ly0 = p1.y, lx1 = p2.x, ly1 = p2.y;
    if (clipLineRect(lx0, ly0, lx1, ly1, minX, minY, maxX, maxY)) {
      if (useSpr) sprCanvas.drawLine(lx0, ly0, lx1, ly1, color);
      else        tft.drawLine(lx0, ly0, lx1, ly1, color);
    }
  };

  // 1. Luoi dia hinh long ho + Vung mau o nhiem nuoc khu vuc (Bathymetry + Pollution Plume 5x5)
  const float gridSteps[5] = {-34.0f, -17.0f, 0.0f, 17.0f, 34.0f};
  auto calcBedY = [](float gx, float gz) -> float {
    return -24.0f + 7.0f * (cosf(gx * 0.045f) * cosf(gz * 0.045f));
  };
  for (int i = 0; i < 5; i++) {
    float gz = gridSteps[i];
    for (int j = 0; j < 4; j++) {
      float gx1 = gridSteps[j], gx2 = gridSteps[j + 1];
      bool inZone = (fabsf(gz) <= 17.5f) && (fabsf(gx1) <= 17.5f || fabsf(gx2) <= 17.5f);
      drawLine3D(gx1, calcBedY(gx1, gz), gz, gx2, calcBedY(gx2, gz), gz, inZone ? pollCol : C_BORDER_SUB);
    }
  }
  for (int j = 0; j < 5; j++) {
    float gx = gridSteps[j];
    for (int i = 0; i < 4; i++) {
      float gz1 = gridSteps[i], gz2 = gridSteps[i + 1];
      bool inZone = (fabsf(gx) <= 17.5f) && (fabsf(gz1) <= 17.5f || fabsf(gz2) <= 17.5f);
      drawLine3D(gx, calcBedY(gx, gz1), gz1, gx, calcBedY(gx, gz2), gz2, inZone ? pollCol : C_BORDER_SUB);
    }
  }

  // 2. Mat phang nuoc song dong + 4 moc la ban N/E/S/W
  const float waterY = 10.0f;
  drawLine3D(-35.0f, waterY, -35.0f,  35.0f, waterY, -35.0f, C_AQUA);
  drawLine3D( 35.0f, waterY, -35.0f,  35.0f, waterY,  35.0f, C_AQUA);
  drawLine3D( 35.0f, waterY,  35.0f, -35.0f, waterY,  35.0f, C_AQUA);
  drawLine3D(-35.0f, waterY,  35.0f, -35.0f, waterY, -35.0f, C_AQUA);
  auto drawCompass3D = [&](float cx3, float cz3, const char* tag, uint16_t col) {
    Point2D cp = project3D(cx3, waterY, cz3, tft3dPitch, tft3dYaw, ox + 108, oy + 68, 1.45f, 110.0f);
    if (cp.ok && cp.x >= ox + 4 && cp.x < ox + 208 && cp.y >= oy + 4 && cp.y < oy + 136) {
      if (useSpr) { sprCanvas.setTextColor(col, C_ABYSS_BG); sprCanvas.drawString(tag, cp.x - 2, cp.y - 3, 1); }
      else        { tft.setTextColor(col, C_ABYSS_BG);       tft.drawString(tag, cp.x - 2, cp.y - 3, 1); }
    }
  };
  drawCompass3D( 0.0f,  39.0f, "N", C_CORAL);
  drawCompass3D(39.0f,   0.0f, "E", C_AQUA);
  drawCompass3D( 0.0f, -39.0f, "S", C_WHITE);
  drawCompass3D(-39.0f,  0.0f, "W", C_AQUA);
  float wave = sinf(millis() * 0.003f) * 1.2f;
  drawLine3D(-22.0f, waterY + wave, -14.0f, 22.0f, waterY - wave, -14.0f, C_BORDER_SUB);
  drawLine3D(-18.0f, waterY - wave,  14.0f, 18.0f, waterY + wave,  14.0f, C_BORDER_SUB);

  // 3. 3 vong tron da tang nuoc (Mat, Giua, Day)
  auto drawRing3D = [&](float ly, bool valid, float ph, uint16_t defCol) {
    uint16_t col = valid ? ((ph >= 6.5f && ph <= 8.5f) ? C_MINT : ((ph >= 5.5f && ph <= 9.0f) ? C_AMBER : C_CORAL)) : defCol;
    const float r = 12.0f;
    for (int deg = 0; deg < 360; deg += 45) {
      float a1 = deg * 0.0174532925f, a2 = (deg + 45) * 0.0174532925f;
      drawLine3D(r * cosf(a1), ly, r * sinf(a1), r * cosf(a2), ly, r * sinf(a2), col);
    }
  };
  drawRing3D(waterY - 4.0f,  gcsLayerSurf.valid, gcsLayerSurf.ph, C_AQUA);
  drawRing3D(waterY - 13.0f, gcsLayerMid.valid,  gcsLayerMid.ph,  C_MINT);
  drawRing3D(waterY - 22.0f, gcsLayerBot.valid,  gcsLayerBot.ph,  C_AMBER);

  // 4. Thuyen Catamaran USV 3D Chan Thuc
  float rollV  = s3Online ? uRoll : 0.0f;
  float pitchV = s3Online ? uPitch : 0.0f;
  float hdgV   = s3Online ? uHeading : 0.0f;
  float cR = cosf(rollV * 0.0174532925f),  sR = sinf(rollV * 0.0174532925f);
  float cP = cosf(pitchV * 0.0174532925f), sP = sinf(pitchV * 0.0174532925f);
  float cH = cosf(hdgV * 0.0174532925f),   sH = sinf(hdgV * 0.0174532925f);

  auto transformBoat = [&](float bx, float by, float bz, float &oxB, float &oyB, float &ozB) {
    float x1 = bx * cR - by * sR;
    float y1 = bx * sR + by * cR;
    float y2 = y1 * cP - bz * sP;
    float z2 = y1 * sP + bz * cP;
    oxB = x1 * cH - z2 * sH;
    oyB = waterY + y2;
    ozB = x1 * sH + z2 * cH;
  };

  auto drawBoatLine3D = [&](float x1, float y1, float z1, float x2, float y2, float z2, uint16_t col) {
    float ox1, oy1, oz1, ox2, oy2, oz2;
    transformBoat(x1, y1, z1, ox1, oy1, oz1);
    transformBoat(x2, y2, z2, ox2, oy2, oz2);
    drawLine3D(ox1, oy1, oz1, ox2, oy2, oz2, col);
  };

  // Phao Trai & Phai
  drawBoatLine3D(-6.5f, 1.2f, -8.0f, -6.5f, 1.2f, 5.5f, C_AMBER);
  drawBoatLine3D(-6.5f, 1.2f, 5.5f,  -5.0f, 1.2f, 9.5f, C_AMBER);
  drawBoatLine3D(-5.0f, 1.2f, 9.5f,  -3.5f, 1.2f, 5.5f, C_AMBER);
  drawBoatLine3D(-3.5f, 1.2f, 5.5f,  -3.5f, 1.2f, -8.0f, C_AMBER);
  drawBoatLine3D(-3.5f, 1.2f, -8.0f, -6.5f, 1.2f, -8.0f, C_AMBER);

  drawBoatLine3D(3.5f, 1.2f, -8.0f, 3.5f, 1.2f, 5.5f, C_AMBER);
  drawBoatLine3D(3.5f, 1.2f, 5.5f,  5.0f, 1.2f, 9.5f, C_AMBER);
  drawBoatLine3D(5.0f, 1.2f, 9.5f,  6.5f, 1.2f, 5.5f, C_AMBER);
  drawBoatLine3D(6.5f, 1.2f, 5.5f,  6.5f, 1.2f, -8.0f, C_AMBER);
  drawBoatLine3D(6.5f, 1.2f, -8.0f, 3.5f, 1.2f, -8.0f, C_AMBER);

  // Dual Rear Thruster L298N Pods & Glowing Wake Plumes
  auto drawThrusterWake = [&](float hx, int pct) {
    drawBoatLine3D(hx - 0.8f, 0.4f, -8.0f, hx + 0.8f, 0.4f, -8.0f, C_WHITE);
    if (abs(pct) >= 5) {
      float pulse = 0.8f * sinf(millis() * 0.012f);
      float wakeLen = 2.5f + (abs(pct) / 100.0f) * 6.5f + pulse;
      float zEnd = (pct >= 0) ? (-8.5f - wakeLen) : (-7.5f + wakeLen);
      uint16_t wCol = (pct >= 0) ? C_MINT : C_CORAL;
      drawBoatLine3D(hx, 0.4f, -8.5f, hx, 0.4f, zEnd, C_WHITE);
      drawBoatLine3D(hx - 0.5f, 0.4f, -8.5f, hx - 1.1f, 0.4f, zEnd, wCol);
      drawBoatLine3D(hx + 0.5f, 0.4f, -8.5f, hx + 1.1f, 0.4f, zEnd, wCol);
      drawBoatLine3D(hx - 1.0f, 0.4f, -8.5f, hx - 1.8f, 0.4f, zEnd * 0.92f, C_AQUA);
      drawBoatLine3D(hx + 1.0f, 0.4f, -8.5f, hx + 1.8f, 0.4f, zEnd * 0.92f, C_AQUA);
    }
  };
  drawThrusterWake(-5.0f, pctL);
  drawThrusterWake( 5.0f, pctR);

  // San Trung Tam & Tam Pin Solar
  drawBoatLine3D(-3.5f, 1.6f, -3.0f, 3.5f, 1.6f, -3.0f, C_WHITE);
  drawBoatLine3D(-3.5f, 1.6f,  3.0f, 3.5f, 1.6f,  3.0f, C_WHITE);
  drawBoatLine3D(-2.5f, 2.0f, -2.0f, 2.5f, 2.0f,  2.0f, C_AQUA);
  drawBoatLine3D(-2.5f, 2.0f,  2.0f, 2.5f, 2.0f, -2.0f, C_AQUA);

  // Tia quet LiDAR TFmini-Plus dang dap song o mui thuyen
  float fDist = s3Online ? ((uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm) : -1.0f;
  uint16_t lCol = (fDist > 1.0f && fDist <= OBSTACLE_STOP_CM) ? C_CORAL :
                  ((fDist > 1.0f && fDist <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA);
  float scanPulse = 10.5f + ((millis() % 900UL) / 900.0f) * 5.5f;
  float halfSpread = 0.25f * scanPulse;
  drawBoatLine3D(0.0f, 1.8f, 6.0f, -2.6f, 1.8f, 15.5f, lCol);
  drawBoatLine3D(0.0f, 1.8f, 6.0f,  2.6f, 1.8f, 15.5f, lCol);
  drawBoatLine3D(0.0f, 1.8f, 6.0f,  0.0f, 1.8f, 16.0f, C_WHITE);
  drawBoatLine3D(-2.6f, 1.8f, 15.5f, 2.6f, 1.8f, 15.5f, lCol);
  drawBoatLine3D(-halfSpread, 1.8f, scanPulse, halfSpread, 1.8f, scanPulse, C_MINT);

  // Cot anten LoRa & Den Bao Hieu
  float antBaseX, antBaseY, antBaseZ, antTopX, antTopY, antTopZ;
  transformBoat(0.0f, 1.8f, -1.0f, antBaseX, antBaseY, antBaseZ);
  transformBoat(0.0f, 6.5f, -1.0f, antTopX, antTopY, antTopZ);
  drawLine3D(antBaseX, antBaseY, antBaseZ, antTopX, antTopY, antTopZ, C_AQUA);
  Point2D pAnt = project3D(antTopX, antTopY, antTopZ, tft3dPitch, tft3dYaw, ox + 108, oy + 68, 1.45f, 110.0f);
  if (pAnt.ok && pAnt.x >= ox + 2 && pAnt.x < ox + 214 && pAnt.y >= oy + 2 && pAnt.y < oy + 142) {
    if (useSpr) sprCanvas.fillCircle(pAnt.x, pAnt.y, 2, C_MINT);
    else        tft.fillCircle(pAnt.x, pAnt.y, 2, C_MINT);
  }

  // 5. Chum song & Cap Toi Do Sau
  float depthVal = s3Online ? uDepthM : 0.0f;
  float probeY = waterY - constrain(depthVal * 11.5f, 0.0f, 27.0f);
  const float coneR = 8.5f;
  float cpx1, cpz1, cpx2, cpz2, cpx3, cpz3, cpx4, cpz4, dummyY;
  transformBoat(-coneR, 0.0f, 0.0f, cpx1, dummyY, cpz1);
  transformBoat( coneR, 0.0f, 0.0f, cpx2, dummyY, cpz2);
  transformBoat(0.0f, 0.0f, -coneR, cpx3, dummyY, cpz3);
  transformBoat(0.0f, 0.0f,  coneR, cpx4, dummyY, cpz4);
  drawLine3D(antBaseX, waterY, antBaseZ, cpx1, probeY, cpz1, C_BORDER_SUB);
  drawLine3D(antBaseX, waterY, antBaseZ, cpx2, probeY, cpz2, C_BORDER_SUB);
  drawLine3D(antBaseX, waterY, antBaseZ, cpx3, probeY, cpz3, C_BORDER_SUB);
  drawLine3D(antBaseX, waterY, antBaseZ, cpx4, probeY, cpz4, C_BORDER_SUB);

  drawLine3D(antBaseX, antBaseY, antBaseZ, antBaseX, probeY, antBaseZ, C_WHITE);
  Point2D pProbe = project3D(antBaseX, probeY, antBaseZ, tft3dPitch, tft3dYaw, ox + 108, oy + 68, 1.45f, 110.0f);
  if (pProbe.ok && pProbe.x >= ox + 4 && pProbe.x < ox + 212 && pProbe.y >= oy + 4 && pProbe.y < oy + 140) {
    uint16_t probeCol = (s3Online && uCT1Mud == 1) ? C_CORAL : ((s3Online && uCT2Home == 1) ? C_AQUA : C_MINT);
    if (useSpr) { sprCanvas.fillCircle(pProbe.x, pProbe.y, 3, probeCol); sprCanvas.drawCircle(pProbe.x, pProbe.y, 4, C_WHITE); }
    else        { tft.fillCircle(pProbe.x, pProbe.y, 3, probeCol);       tft.drawCircle(pProbe.x, pProbe.y, 4, C_WHITE); }
  }

  // 6. Tuong 3D vat can tu song LiDAR YDS2MD / JSN-SR04T quanh phao
  auto drawObsWall3D = [&](float distCm, float angDeg) {
    if (!s3Online || distCm <= 1.0f || distCm > 400.0f) return;
    float r3 = constrain(12.0f + distCm * 0.055f, 12.0f, 33.0f);
    float a1 = (angDeg - 18.0f) * 0.0174532925f;
    float a2 = (angDeg + 18.0f) * 0.0174532925f;
    uint16_t wCol = (distCm <= OBSTACLE_STOP_CM) ? C_CORAL : ((distCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA);
    float wx1 = 0, wy1 = 0, wz1 = 0, wx2 = 0, wy2 = 0, wz2 = 0;
    transformBoat(r3 * sinf(a1), 0.0f, r3 * cosf(a1), wx1, wy1, wz1);
    transformBoat(r3 * sinf(a2), 0.0f, r3 * cosf(a2), wx2, wy2, wz2);
    drawLine3D(wx1, waterY, wz1, wx1, waterY + 9.0f, wz1, wCol);
    drawLine3D(wx2, waterY, wz2, wx2, waterY + 9.0f, wz2, wCol);
    drawLine3D(wx1, waterY + 9.0f, wz1, wx2, waterY + 9.0f, wz2, wCol);
    drawLine3D(wx1, waterY, wz1, wx2, waterY, wz2, wCol);
  };
  drawObsWall3D(fDist, 0.0f);
  drawObsWall3D(uDistLeftCm, -75.0f);
  drawObsWall3D(uDistRightCm, 75.0f);

  // Huy hieu muc o nhiem & ADS16 ngay goc Sprite 3D
  char bTop[24];
  uint16_t bTopCol = C_SLATE;
  if (s3Online && (uWQI > 0 || uNTU > 0.5f)) {
    snprintf(bTop, sizeof(bTop), "ON:%d%%", pollPct);
    bTopCol = pollCol;
  } else {
    snprintf(bTop, sizeof(bTop), s3Online ? "CHO DU LIEU" : "MAT KET NOI");
  }
  if (useSpr) {
    sprCanvas.setTextColor(bTopCol, C_ABYSS_BG);
    sprCanvas.drawString(bTop, 2, 2, 1);
    if (s3Online && (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE)) {
      sprCanvas.setTextColor(C_MINT, C_ABYSS_BG);
      sprCanvas.drawString("ADS16", 182, 2, 1);
    }
    for (int sy = 0; sy < 144; sy += 36) {
      int sh = (144 - sy < 36) ? (144 - sy) : 36;
      sprCanvas.pushSprite(12, 55 + sy, 0, sy, 216, sh);
      if (sy + 36 < 144) {
        deselectTFT();
        pollGcsLoRaRxTick();
        selectTFT();
      }
    }
  } else {
    tft.setTextColor(bTopCol, C_ABYSS_BG);
    tft.drawString(bTop, ox + 2, oy + 2, 1);
    if (s3Online && (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE)) {
      tft.setTextColor(C_MINT, C_ABYSS_BG);
      tft.drawString("ADS16", ox + 182, oy + 2, 1);
    }
  }

  // 7. HUD Telemetry Text Overlay ben duoi Sprite (Y = 206..254, dirty-checked via sPrevP3HudHash)
  uint8_t qCode3d = s3Online ? calcQcvn08Grade(uPH, uDO, uNTU, uTDS) : QCVN_UNRANKED;
  uint32_t hud3dTuple[9] = {
    (uint32_t)s3Online, (uint32_t)qCode3d, (uint32_t)uWQI, (uint32_t)pollPct,
    (uint32_t)lroundf(uDepthM * 100.0f), (uint32_t)((pctL << 16) | (pctR & 0xFFFF)),
    (uint32_t)lroundf(fDist), (uint32_t)lroundf(uHeading) | ((uint32_t)uVirtualAnchorActive << 16) | ((uint32_t)uReturnHomeActive << 17),
    (uint32_t)((lroundf(tft3dYaw) << 16) | (lroundf(tft3dPitch) & 0xFFFF))
  };
  uint32_t hud3dHash = fnv1aBytes(hud3dTuple, sizeof(hud3dTuple));
  if (hud3dHash != sPrevP3HudHash) {
    sPrevP3HudHash = hud3dHash;
    char buf[64];
    tft.setTextPadding(220);
    tft.setTextColor((s3Online && uWQI > 0) ? pollCol : C_AQUA, C_PANEL_BG);
    const char* qRank3d = getQcvn08RankCode(qCode3d);
    const char* pollLvlTxt = (!s3Online || uWQI <= 0) ? "--" : ((pollPct < 20) ? "SACH" : ((pollPct < 55) ? "C.BAO" : "ONHIEM"));
    if (s3Online) snprintf(buf, sizeof(buf), "Sau:%.2fm | WQI:%d(%s) %s", uDepthM, uWQI, qRank3d, pollLvlTxt);
    else          snprintf(buf, sizeof(buf), "Sau:-- | WQI:--(--) MAT SONG");
    tft.drawString(buf, 8, 207, 1);

    tft.setTextColor(C_AMBER, C_PANEL_BG);
    if (s3Online && fDist > 0.5f) {
      snprintf(buf, sizeof(buf), "L:%+d%% R:%+d%% | LD:%.0fcm | %s",
               pctL, pctR, fDist,
               uVirtualAnchorActive ? "NEO AO" : (uReturnHomeActive ? "VE HOME" : getCompassDir(uHeading)));
    } else {
      snprintf(buf, sizeof(buf), "L:%+d%% R:%+d%% | LD:-- | %s",
               pctL, pctR,
               s3Online ? (uVirtualAnchorActive ? "NEO AO" : (uReturnHomeActive ? "VE HOME" : getCompassDir(uHeading))) : "--");
    }
    tft.drawString(buf, 8, 223, 1);

    tft.setTextColor(C_SLATE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "3D Y:%.0fd P:%.0fd | Joy:Xoay", tft3dYaw, tft3dPitch);
    tft.drawString(buf, 8, 239, 1);
    tft.setTextPadding(0);
  }
}

void drawRadarAutopilotTFT() {
  bool s3Online = isS3OnlineUi(millis(), lastRxFromBuoy, gcsExpectedTxIntervalMs, rxPacketCount);
  bool gpsOkTft = s3Online && (uSats > 0) && (uLat != 0.0 || uLng != 0.0);
  float frontCm = s3Online ? ((uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm) : -1.0f;

  const bool useSpr = sprCanvasCreated;
  uint32_t sweepStep = (uint32_t)(millis() / (useSpr ? 85UL : 350UL));
  uint32_t p4Tuple[14] = {
    (uint32_t)s3Online, (uint32_t)gpsOkTft, (uint32_t)uSats, (uint32_t)uHwHealth,
    (uint32_t)lroundf(uHeading), (uint32_t)lroundf(frontCm),
    (uint32_t)lroundf(uDistLeftCm), (uint32_t)lroundf(uDistRightCm),
    (uint32_t)(uHcsr04Ok ? lroundf(uHcsr04Cm) : -1L), (uint32_t)lroundf(uLidarCm),
    (uint32_t)lroundf(uLidarHz * 10.0f), (uint32_t)uWQI,
    (uint32_t)((uReturnHomeActive ? 1U : 0U) | ((uint32_t)uVirtualAnchorActive << 1) | ((uAlertFlags & ALERT_HEADING_HOLD) ? 4U : 0U)),
    sweepStep
  };
  uint32_t p4Hash = fnv1aBytes(p4Tuple, sizeof(p4Tuple));
  if (p4Hash == sPrevP4Hash) return;
  sPrevP4Hash = p4Hash;

  const int ox = useSpr ? 0 : 12;
  const int oy = useSpr ? 0 : 55;
  const int cx = ox + 108, cy = oy + 70;

  if (useSpr) sprCanvas.fillSprite(C_ABYSS_BG);
  else        tft.fillRect(12, 55, 216, 144, C_ABYSS_BG);

  auto drawLineR = [&](int x0, int y0, int x1, int y1, uint16_t col) {
    if (useSpr) sprCanvas.drawLine(x0, y0, x1, y1, col);
    else {
      int lx0 = x0, ly0 = y0, lx1 = x1, ly1 = y1;
      if (clipLineRect(lx0, ly0, lx1, ly1, 12, 55, 227, 198)) tft.drawLine(lx0, ly0, lx1, ly1, col);
    }
  };
  auto drawCircleR = [&](int x, int y, int r, uint16_t col) {
    if (useSpr) sprCanvas.drawCircle(x, y, r, col); else tft.drawCircle(x, y, r, col);
  };
  auto fillCircleR = [&](int x, int y, int r, uint16_t col) {
    if (useSpr) sprCanvas.fillCircle(x, y, r, col); else tft.fillCircle(x, y, r, col);
  };
  auto drawStrR = [&](const char* s, int x, int y, uint16_t fg, uint16_t bg) {
    if (useSpr) { sprCanvas.setTextColor(fg, bg); sprCanvas.drawString(s, x, y, 1); }
    else        { tft.setTextColor(fg, bg);       tft.drawString(s, x, y, 1); }
  };

  // Vong cu ly radar quang hoc + vach chia 30 do
  drawCircleR(cx, cy, 60, C_BORDER_SUB);
  drawCircleR(cx, cy, 40, C_BORDER_SUB);
  drawCircleR(cx, cy, 20, C_BORDER_SUB);
  drawLineR(cx - 62, cy, cx + 62, cy, C_BORDER_SUB);
  drawLineR(cx, cy - 62, cx, cy + 62, C_BORDER_SUB);
  for (int deg = 0; deg < 360; deg += 30) {
    float tRad = deg * 0.0174532925f;
    int rIn = (deg % 90 == 0) ? 55 : 57;
    drawLineR(cx + (int)(rIn * cosf(tRad)), cy + (int)(rIn * sinf(tRad)),
              cx + (int)(60.0f * cosf(tRad)), cy + (int)(60.0f * sinf(tRad)), C_AQUA);
  }

  // Tia quet Radar 360 do co duoi phosphor mo dan 3 lop
  float sweepAng = millis() * 0.0028f;
  const float trailOffsets[3] = {0.24f, 0.16f, 0.08f};
  const uint16_t trailCols[3] = {C_BORDER_SUB, C_SEA_DEEP, C_SEL_ROW};
  for (int t = 0; t < 3; t++) {
    int tx = cx + (int)(59.0f * cosf(sweepAng - trailOffsets[t]));
    int ty = cy + (int)(59.0f * sinf(sweepAng - trailOffsets[t]));
    drawLineR(cx, cy, tx, ty, trailCols[t]);
  }
  drawLineR(cx, cy, cx + (int)(60.0f * cosf(sweepAng)), cy + (int)(60.0f * sinf(sweepAng)), C_AQUA);

  // Ve tinh GPS quanh quy dao
  if (s3Online && uSats > 0) {
    int maxSat = (uSats > 8) ? 8 : (int)uSats;
    for (int s = 0; s < maxSat; s++) {
      float sAng = (s * 45.0f + 15.0f) * 0.0174532925f;
      float sDist = 32.0f + ((s % 3) * 11.0f);
      fillCircleR(cx + (int)(sDist * cosf(sAng)), cy + (int)(sDist * sinf(sAng)), 2, C_MINT);
    }
  }

  // 4 huong la ban ("N" tai cx-3, cy+62; "S4" dat o x=50, y=134 de khong de nhau)
  drawStrR("B", cx - 3, cy - 68, C_CORAL, C_ABYSS_BG);
  drawStrR("D", cx + 64, cy - 3, C_AQUA,  C_ABYSS_BG);
  drawStrR("N", cx - 3, cy + 62, C_WHITE, C_ABYSS_BG);
  drawStrR("T", cx - 72, cy - 3, C_AQUA,  C_ABYSS_BG);

  // Bieu tuong phao doi Catamaran xoay theo uHeading + mui ten phuong vi
  float hdgEff = s3Online ? uHeading : 0.0f;
  float hRad = (hdgEff - 90.0f) * 0.0174532925f;
  float cosH = cosf(hRad), sinH = sinf(hRad);
  auto rotPt = [&](float lx, float ly, int &pxOut, int &pyOut) {
    pxOut = cx + (int)roundf(lx * cosH - ly * sinH);
    pyOut = cy + (int)roundf(lx * sinH + ly * cosH);
  };
  int hp1x, hp1y, hp2x, hp2y, hp3x, hp3y, hp4x, hp4y;
  rotPt(-8.0f, -4.5f, hp1x, hp1y); rotPt( 8.0f, -4.5f, hp2x, hp2y);
  rotPt(-8.0f,  4.5f, hp3x, hp3y); rotPt( 8.0f,  4.5f, hp4x, hp4y);
  drawLineR(hp1x, hp1y, hp2x, hp2y, C_AMBER);
  drawLineR(hp3x, hp3y, hp4x, hp4y, C_AMBER);
  int br1x, br1y, br2x, br2y;
  rotPt(0.0f, -4.5f, br1x, br1y); rotPt(0.0f, 4.5f, br2x, br2y);
  drawLineR(br1x, br1y, br2x, br2y, C_WHITE);
  int tipX = cx + (int)(54.0f * cosH);
  int tipY = cy + (int)(54.0f * sinH);
  drawLineR(cx, cy, tipX, tipY, C_BORDER_SUB);
  fillCircleR(tipX, tipY, 2, C_AMBER);
  fillCircleR(cx, cy, 2, C_WHITE);

  // Tia Laser LiDAR TFmini-Plus + 3 Vong cung JSN-SR04T (Canh bao do <50cm)
  bool anyCritObs = s3Online && ((frontCm > 1.0f && frontCm < 50.0f) ||
                                 (uDistLeftCm > 1.0f && uDistLeftCm < 50.0f) ||
                                 (uDistRightCm > 1.0f && uDistRightCm < 50.0f));
  if (s3Online && ((uHwHealth & HW_OK_DIST) || anyCritObs)) {
    if (frontCm > 1.0f && frontCm <= 400.0f) {
      float lR = constrain(frontCm * 0.15f, 10.0f, 58.0f);
      uint16_t lCol = (frontCm < 50.0f || frontCm <= OBSTACLE_STOP_CM) ? C_CORAL : ((frontCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA);
      int lx = cx + (int)(lR * cosf(hRad));
      int ly = cy + (int)(lR * sinf(hRad));
      drawLineR(cx, cy, lx, ly, lCol);
      fillCircleR(lx, ly, 3, lCol);
    }
    auto drawSonarArc = [&](float distCm, int centerDeg, int halfSweepDeg) {
      if (distCm <= 1.0f || distCm > 400.0f) return;
      float obsR = constrain(distCm * 0.15f, 10.0f, 58.0f);
      bool crit50 = (distCm < 50.0f);
      uint16_t obsCol = (crit50 || distCm <= OBSTACLE_STOP_CM) ? C_CORAL : ((distCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_MINT);
      int stepDeg = max(6, halfSweepDeg / 3);
      for (int da = -halfSweepDeg; da < halfSweepDeg; da += stepDeg) {
        int nextDa = min(halfSweepDeg, da + stepDeg);
        float a1 = (hdgEff + centerDeg + da - 90.0f) * 0.0174532925f;
        float a2 = (hdgEff + centerDeg + nextDa - 90.0f) * 0.0174532925f;
        drawLineR(cx + (int)(obsR * cosf(a1)), cy + (int)(obsR * sinf(a1)),
                  cx + (int)(obsR * cosf(a2)), cy + (int)(obsR * sinf(a2)), obsCol);
        if (crit50) {
          float obsR2 = max(8.0f, obsR - 2.0f);
          drawLineR(cx + (int)(obsR2 * cosf(a1)), cy + (int)(obsR2 * sinf(a1)),
                    cx + (int)(obsR2 * cosf(a2)), cy + (int)(obsR2 * sinf(a2)), C_CORAL);
        }
      }
    };
    drawSonarArc(frontCm, 0, 24);
    drawSonarArc(uDistLeftCm,  -65, 22);
    drawSonarArc(uDistRightCm,  65, 22);
    if (uHcsr04Ok && uHcsr04Cm > 1.0f) {
      drawSonarArc(uHcsr04Cm, 180, 24);
    }
  }
  if (anyCritObs) {
    if (useSpr) sprCanvas.fillRoundRect(162, 2, 52, 12, 2, C_CORAL);
    else        tft.fillRoundRect(ox + 162, oy + 2, 52, 12, 2, C_CORAL);
    drawStrR("CAN<50!", ox + 166, oy + 4, C_BLACK, C_CORAL);
  } else if (s3Online && uWQI > 0) {
    char wTag[14];
    uint16_t wCol = (uWQI >= 75) ? C_MINT : ((uWQI >= 50) ? C_AMBER : C_CORAL);
    snprintf(wTag, sizeof(wTag), "WQI:%d", uWQI);
    drawStrR(wTag, ox + 174, oy + 2, wCol, C_ABYSS_BG);
  }

  // Diem moc HOME & vector mui ten RTH chi huong ve Home
  if (gpsOkTft && (homeLat != 0.0 || homeLng != 0.0)) {
    float bearing = calcGpsBearingDegrees(uLat, uLng, homeLat, homeLng);
    float bRad = (bearing - 90.0f) * 0.0174532925f;
    int bx = cx + (int)(54.0f * cosf(bRad));
    int by = cy + (int)(54.0f * sinf(bRad));
    drawLineR(cx, cy, bx, by, C_MINT);
    int aw1x = bx - (int)(7.0f * cosf(bRad - 0.45f));
    int aw1y = by - (int)(7.0f * sinf(bRad - 0.45f));
    int aw2x = bx - (int)(7.0f * cosf(bRad + 0.45f));
    int aw2y = by - (int)(7.0f * sinf(bRad + 0.45f));
    if (useSpr) sprCanvas.fillTriangle(bx, by, aw1x, aw1y, aw2x, aw2y, C_MINT);
    else        tft.fillTriangle(bx, by, aw1x, aw1y, aw2x, aw2y, C_MINT);
    int lblX = constrain(bx + 4, ox + 2, ox + 188);
    int lblY = constrain(by - 4, oy + 12, oy + 124);
    drawStrR("HOME", lblX, lblY, C_MINT, C_ABYSS_BG);
  }

  // Hien thi cm LiDAR (LD) + JSN-SR04T Trai/Phai + HC-SR04 #2
  char dHud[40];
  float ldVal = (uLidarCm > 1.0f) ? uLidarCm : frontCm;
  if (s3Online && ldVal > 0.5f) snprintf(dHud, sizeof(dHud), "LD:%.0fcm %.1fHz", ldVal, uLidarHz);
  else                          snprintf(dHud, sizeof(dHud), s3Online ? "LD:--" : "LD:-- (OFF)");
  drawStrR(dHud, ox + 2, oy + 2, C_AQUA, C_ABYSS_BG);

  if (s3Online && uDistLeftCm > 0.5f) snprintf(dHud, sizeof(dHud), "JL:%.0f", uDistLeftCm);
  else                                strcpy(dHud, "JL:--");
  drawStrR(dHud, ox + 2, oy + 134, C_AMBER, C_ABYSS_BG);

  if (s3Online && uHcsr04Ok && uHcsr04Cm > 0.5f) {
    snprintf(dHud, sizeof(dHud), "S4:%.0f", uHcsr04Cm);
    drawStrR(dHud, ox + 50, oy + 134, (uHcsr04Cm <= 30.0f) ? C_CORAL : C_MINT, C_ABYSS_BG);
  }

  if (s3Online && uDistRightCm > 0.5f) snprintf(dHud, sizeof(dHud), "JR:%.0fcm", uDistRightCm);
  else                                 strcpy(dHud, "JR:--");
  drawStrR(dHud, ox + 166, oy + 134, C_AMBER, C_ABYSS_BG);

  if (useSpr) {
    for (int sy = 0; sy < 144; sy += 36) {
      int sh = (144 - sy < 36) ? (144 - sy) : 36;
      sprCanvas.pushSprite(12, 55 + sy, 0, sy, 216, sh);
      if (sy + 36 < 144) {
        deselectTFT();
        pollGcsLoRaRxTick();
        selectTFT();
      }
    }
  }

  char buf[64];
  tft.setTextPadding(220);
  tft.setTextColor(C_AQUA, C_PANEL_BG);
  if (gpsOkTft) snprintf(buf, sizeof(buf), "GPS: %.5f, %.5f (%u VT)", uLat, uLng, uSats);
  else          snprintf(buf, sizeof(buf), s3Online ? "GPS: CHUA FIX (0 VT)" : "GPS: MAT KET NOI PHAO");
  tft.drawString(buf, 8, 207, 1);

  tft.setTextColor(C_AMBER, C_PANEL_BG);
  if (gpsOkTft) snprintf(buf, sizeof(buf), "Home:%.1fm | Spd:%.1fkm/h", uHomeDistanceM, uGpsSpeedKmph);
  else          snprintf(buf, sizeof(buf), "Home:-- | Spd:--");
  tft.drawString(buf, 8, 223, 1);

  tft.setTextColor(C_MINT, C_PANEL_BG);
  const char* autoTxt = !s3Online ? "CHO KET NOI" :
                        (uReturnHomeActive ? "TU VE HOME GPS" :
                        (uVirtualAnchorActive ? "NEO AO DP GPS" :
                        ((uAlertFlags & ALERT_HEADING_HOLD) ? "GIU HUONG PID" : "DIEU KHIEN TAY")));
  if (gpsOkTft) snprintf(buf, sizeof(buf), "Mode:%s | Alt:%.1fm", autoTxt, uGpsAltM);
  else          snprintf(buf, sizeof(buf), "Mode:%s | Alt:--", autoTxt);
  tft.drawString(buf, 8, 239, 1);
  tft.setTextPadding(0);
}

// =========================================================================
// 5C. TRANG 7/7: MENU DIEU KHIEN NHANH TOAN BO TINH NANG (20 LENH)
// =========================================================================
void drawMenuPageTFT() {
  bool s3Online = isS3OnlineUi(millis(), lastRxFromBuoy, gcsExpectedTxIntervalMs, rxPacketCount);

  static const char* MENU_CATS[GCS_MENU_COUNT] = {
    "[RF]", "[RF]", "[MT]", "[NV]", "[NV]", "[NV]",
    "[NV]", "[NV]", "[NV]", "[pH]", "[pH]", "[pH]",
    "[RF]", "[PW]", "[PW]", "[!!]", "[RF]", "[RF]",
    "[MT]", "[RF]", "[LD]", "[CM]", "[CM]", "[CM]"
  };
  static const uint16_t MENU_CAT_COLS[GCS_MENU_COUNT] = {
    C_AQUA,  C_AQUA,  C_MINT,  C_AQUA,  C_AQUA,  C_AQUA,
    C_AQUA,  C_AMBER, C_AQUA,  C_MINT,  C_MINT,  C_MINT,
    C_MINT,  C_AMBER, C_AMBER, C_CORAL, C_AMBER, C_MINT,
    C_AMBER, C_AQUA,  C_AQUA,  C_AMBER, C_MINT,  C_AQUA
  };
  static const char* MENU_LABELS[GCS_MENU_COUNT] = {
    "01. LoRa ADR Tu dong",
    "02. Ho so LoRa P0-P4",
    "03. Cap so L298N",
    "04. Auto do 3 tang",
    "05. Thu toi 0.0m",
    "06. Neo ao GPS (DP)",
    "07. Luu Home GPS",
    "08. Quay ve Home RTH",
    "09. Ne can LD/JSN",
    "10. Chuan pH 4.01",
    "11. Chuan pH 6.86",
    "12. Chuan pH 9.18",
    "13. Wi-Fi Direct Phao",
    "14. Solar Eco Mode",
    "15. Coi dinh vi",
    "16. DUNG KHAN E-STOP",
    "17. SIM 4G Turbo",
    "18. Tri-Link Auto",
    "19. Go Rac Chan Vit",
    "20. LoRa Binary 86B",
    "21. Toc do Radar PWM",
    "22. Den Flash ESP-CAM",
    "23. Auto Flash AI CAM",
    "24. CAM Duoi Nuoc WB"
  };

  static const char* MENU_DESCS[GCS_MENU_COUNT] = {
    "Tu dong doi SF theo RSSI",
    "Chuyen P0(500k)->P4(SF10)",
    "Ga ECO(60%)/CRUISE/TURBO",
    "Do tu dong 0.3/1.0/1.8m",
    "Thu long cam bien ve 0.0m",
    "Giu vi tri phao tai cho",
    "Luu toa do GPS lam Home",
    "Tu lai quay ve toa do Home",
    "Ne can LiDAR & JSN-SR04T",
    "Chuan Axit pH 4.01 (NVS)",
    "Chuan Trung tinh pH 6.86",
    "Chuan Kiem pH 9.18 (3-pt)",
    "Wi-Fi 20Hz & OTA tren Phao",
    "Giam tai de sac pin Solar",
    "3 bip + den chop tim Phao",
    "Ngat L298N & thu toi khan",
    "Day SIM 4G song song 2.5s",
    "Auto Wi-Fi <-> LoRa <-> 4G",
    "Dao chieu chan vit go rac",
    "Che do CSV / DUAL / BIN86",
    "Quay LiDAR 0/110/180/255",
    "Bat/Tat Flash tren ESP-CAM",
    "Auto-Flash khi thieu sang",
    "WB Mat nuoc <-> Duoi nuoc"
  };

  int idx = constrain(gcsMenuIdx, 0, GCS_MENU_COUNT - 1);
  if (idx < gcsMenuScroll) gcsMenuScroll = idx;
  if (idx >= gcsMenuScroll + 7) gcsMenuScroll = idx - 6;
  gcsMenuScroll = constrain(gcsMenuScroll, 0, GCS_MENU_COUNT - 7);

  bool hasExtBoard = s3Online && (uS3HeapKb > 0);
  bool s3Ota = hasExtBoard && ((uS3BoardFlags & USV_BFLAG_WIFI_OTA_ON) != 0);
  bool s3Obs = hasExtBoard ? ((uS3BoardFlags & USV_BFLAG_OBS_AVOID) != 0) : gcsObsAvoidRequested;
  bool s3Eco = hasExtBoard ? ((uS3BoardFlags & USV_BFLAG_SOLAR_ECO) != 0) : gcsSolarEcoRequested;

  bool lCamFlash, lCamAutoFlash, lCamUw;
  portENTER_CRITICAL(&gcsDataMux);
  lCamFlash     = gcsCamFlashOn;
  lCamAutoFlash = gcsCamAutoFlash;
  lCamUw        = gcsCamUnderwater;
  portEXIT_CRITICAL(&gcsDataMux);

  uint32_t mTuple[10] = {
    (uint32_t)idx, (uint32_t)gcsMenuScroll, (uint32_t)gcsLoraAdrEnabled, (uint32_t)gcsLoraProfile,
    (uint32_t)speedGear, (uint32_t)autoModeRequested,
    (uint32_t)((uVirtualAnchorActive ? 1 : 0) | ((uFlags2 & FLAG2_HOME_SAVED) ? 2 : 0) |
               (uReturnHomeActive ? 4 : 0) | (s3Obs ? 8 : 0) | (s3Ota ? 16 : 0) | (s3Eco ? 32 : 0)),
    (uint32_t)gcsSim4gTurboRequested,
    (uint32_t)(((uint32_t)gcsTriLinkMode << 16) | ((uint32_t)gcsBinTeleModeReq << 8) | gcsLidarPwmReq),
    (uint32_t)((lCamFlash ? 1 : 0) | (lCamAutoFlash ? 2 : 0) | (lCamUw ? 4 : 0))
  };
  uint32_t menuHash = fnv1aBytes(mTuple, sizeof(mTuple));
  if (menuHash == sPrevMenuHash) return;
  sPrevMenuHash = menuHash;

  auto getStateBadge = [&](int rowIdx, char* outTxt, size_t maxLen, uint16_t &col) {
    col = C_AQUA;
    switch (rowIdx) {
      case 0:
        copyStringSafe(outTxt, maxLen, gcsLoraAdrEnabled ? "BAT" : "TAT");
        col = gcsLoraAdrEnabled ? C_MINT : C_SLATE;
        break;
      case 1:
        snprintf(outTxt, maxLen, "P%u", (unsigned int)gcsLoraProfile);
        col = C_AMBER;
        break;
      case 2:
        snprintf(outTxt, maxLen, "%s", (speedGear == GEAR_ECO) ? "ECO" : ((speedGear == GEAR_CRUISE) ? "CRS" : "TRB"));
        col = C_AQUA;
        break;
      case 3:
        copyStringSafe(outTxt, maxLen, autoModeRequested ? "BAT" : "TAT");
        col = autoModeRequested ? C_MINT : C_SLATE;
        break;
      case 4:
        copyStringSafe(outTxt, maxLen, "0.0m");
        col = C_AQUA;
        break;
      case 5:
        copyStringSafe(outTxt, maxLen, uVirtualAnchorActive ? "BAT" : "TAT");
        col = uVirtualAnchorActive ? C_MINT : C_SLATE;
        break;
      case 6:
        copyStringSafe(outTxt, maxLen, (uFlags2 & FLAG2_HOME_SAVED) ? "CO" : "LUU");
        col = (uFlags2 & FLAG2_HOME_SAVED) ? C_MINT : C_AMBER;
        break;
      case 7:
        copyStringSafe(outTxt, maxLen, uReturnHomeActive ? "BAT" : "TAT");
        col = uReturnHomeActive ? C_CORAL : C_SLATE;
        break;
      case 8:
        copyStringSafe(outTxt, maxLen, s3Obs ? "BAT" : "TAT");
        col = s3Obs ? C_MINT : C_SLATE;
        break;
      case 9:
      case 10:
      case 11:
        copyStringSafe(outTxt, maxLen, "CAL");
        col = C_AQUA;
        break;
      case 12:
        copyStringSafe(outTxt, maxLen, s3Ota ? "ON" : "OFF");
        col = s3Ota ? C_MINT : C_SLATE;
        break;
      case 13:
        copyStringSafe(outTxt, maxLen, s3Eco ? "BAT" : "TAT");
        col = s3Eco ? C_MINT : C_SLATE;
        break;
      case 14:
        copyStringSafe(outTxt, maxLen, "BIP");
        col = C_AMBER;
        break;
      case 15:
        copyStringSafe(outTxt, maxLen, "STOP");
        col = C_CORAL;
        break;
      case 16:
        copyStringSafe(outTxt, maxLen, gcsSim4gTurboRequested ? "BAT" : "TAT");
        col = gcsSim4gTurboRequested ? C_MINT : C_SLATE;
        break;
      case 17:
        copyStringSafe(outTxt, maxLen, (gcsTriLinkMode == TRILINK_LORA_ONLY) ? "LORA" : "AUTO");
        col = (gcsTriLinkMode == TRILINK_LORA_ONLY) ? C_AMBER : C_MINT;
        break;
      case 18:
        copyStringSafe(outTxt, maxLen, "REV");
        col = C_AMBER;
        break;
      case 19:
        copyStringSafe(outTxt, maxLen, (gcsBinTeleModeReq == 2) ? "BIN" : ((gcsBinTeleModeReq == 1) ? "DUAL" : "CSV"));
        col = (gcsBinTeleModeReq > 0) ? C_MINT : C_AQUA;
        break;
      case 20:
        snprintf(outTxt, maxLen, "%u", (unsigned int)gcsLidarPwmReq);
        col = (gcsLidarPwmReq == 0) ? C_CORAL : C_AQUA;
        break;
      case 21:
        copyStringSafe(outTxt, maxLen, lCamFlash ? "BAT" : "TAT");
        col = lCamFlash ? C_AMBER : C_SLATE;
        break;
      case 22:
        copyStringSafe(outTxt, maxLen, lCamAutoFlash ? "AUTO" : "TAT");
        col = lCamAutoFlash ? C_MINT : C_SLATE;
        break;
      case 23:
      default:
        copyStringSafe(outTxt, maxLen, lCamUw ? "NUOC" : "TREN");
        col = lCamUw ? C_AQUA : C_SLATE;
        break;
    }
  };

  const bool useSpr = sprCanvasCreated;
  const int ox = useSpr ? 0 : 12;
  const int oy = useSpr ? 0 : 55;
  if (useSpr) sprCanvas.fillSprite(C_ABYSS_BG);
  else        tft.fillRect(12, 55, 216, 144, C_ABYSS_BG);

  const int visRows = 7;
  const int rowH = 20;
  for (int r = 0; r < visRows; r++) {
    int itemIdx = gcsMenuScroll + r;
    if (itemIdx >= GCS_MENU_COUNT) break;
    int ry = oy + 3 + r * rowH;
    bool sel = (itemIdx == idx);
    if (sel) {
      if (useSpr) {
        sprCanvas.fillRoundRect(2, ry, 206, rowH - 2, 2, C_SEL_ROW);
        sprCanvas.drawRoundRect(2, ry, 206, rowH - 2, 2, C_AQUA);
        sprCanvas.fillRect(2, ry, 4, rowH - 2, C_AQUA);
      } else {
        tft.fillRoundRect(ox + 2, ry, 206, rowH - 2, 2, C_SEL_ROW);
        tft.drawRoundRect(ox + 2, ry, 206, rowH - 2, 2, C_AQUA);
        tft.fillRect(ox + 2, ry, 4, rowH - 2, C_AQUA);
      }
    } else {
      if (useSpr) sprCanvas.fillRoundRect(2, ry, 206, rowH - 2, 2, C_PANEL_BG);
      else        tft.fillRoundRect(ox + 2, ry, 206, rowH - 2, 2, C_PANEL_BG);
    }
    uint16_t rowBg = sel ? C_SEL_ROW : C_PANEL_BG;
    if (useSpr) {
      sprCanvas.setTextColor(sel ? C_WHITE : MENU_CAT_COLS[itemIdx], rowBg);
      sprCanvas.drawString(MENU_CATS[itemIdx], 8, ry + 5, 1);
      sprCanvas.setTextColor(sel ? C_WHITE : C_SLATE, rowBg);
      sprCanvas.drawString(MENU_LABELS[itemIdx], 34, ry + 5, 1);
    } else {
      tft.setTextColor(sel ? C_WHITE : MENU_CAT_COLS[itemIdx], rowBg);
      tft.drawString(MENU_CATS[itemIdx], ox + 8, ry + 5, 1);
      tft.setTextColor(sel ? C_WHITE : C_SLATE, rowBg);
      tft.drawString(MENU_LABELS[itemIdx], ox + 34, ry + 5, 1);
    }

    char st[10];
    uint16_t stCol = C_AQUA;
    getStateBadge(itemIdx, st, sizeof(st), stCol);
    int pw = 34;
    int px = ox + 171;
    if (useSpr) {
      sprCanvas.fillRoundRect(px, ry + 2, pw, rowH - 6, 2, sel ? C_ABYSS_BG : C_HDR_BG);
      sprCanvas.drawRoundRect(px, ry + 2, pw, rowH - 6, 2, stCol);
      sprCanvas.setTextColor(stCol, sel ? C_ABYSS_BG : C_HDR_BG);
      sprCanvas.drawString(st, px + 4, ry + 5, 1);
    } else {
      tft.fillRoundRect(px, ry + 2, pw, rowH - 6, 2, sel ? C_ABYSS_BG : C_HDR_BG);
      tft.drawRoundRect(px, ry + 2, pw, rowH - 6, 2, stCol);
      tft.setTextColor(stCol, sel ? C_ABYSS_BG : C_HDR_BG);
      tft.drawString(st, px + 4, ry + 5, 1);
    }
  }

  // Thanh cuon doc ben phai
  int thumbH = max(16, (138 * visRows) / GCS_MENU_COUNT);
  int thumbY = oy + 3 + ((138 - thumbH) * gcsMenuScroll) / max(1, GCS_MENU_COUNT - visRows);
  if (useSpr) {
    sprCanvas.fillRect(211, 3, 3, 138, C_PANEL_BG);
    sprCanvas.fillRect(211, thumbY, 3, thumbH, C_AQUA);
    sprCanvas.pushSprite(12, 55, 0, 0, 216, 144);
  } else {
    tft.fillRect(ox + 211, oy + 3, 3, 138, C_PANEL_BG);
    tft.fillRect(ox + 211, thumbY, 3, thumbH, C_AQUA);
  }

  char buf[64];
  tft.setTextPadding(220);
  tft.setTextColor(C_AQUA, C_PANEL_BG);
  snprintf(buf, sizeof(buf), "Muc %d/%d: %s", idx + 1, GCS_MENU_COUNT, MENU_DESCS[idx]);
  tft.drawString(buf, 8, 207, 1);

  tft.setTextColor(C_WHITE, C_PANEL_BG);
  tft.drawString("JOY:Len/Xuong | JSW hoac Giu B1:Chay", 8, 223, 1);

  tft.setTextColor(C_AMBER, C_PANEL_BG);
  tft.drawString("[AN TOAN] Khoa ga 0% khi mo Menu", 8, 239, 1);
  tft.setTextPadding(0);
}

void drawCamAiPageTFT() {
  unsigned long nowMs = 0;
  unsigned long lLastRxCopy = 0;
  unsigned long lExpIntCopy = 0;
  unsigned long lRxCntCopy  = 0;
  CamTftFrameHdr hdrSnap;
  bool frameOk = false;
  unsigned long rxSnapMs = 0;
  unsigned long ageMs = 0;

  portENTER_CRITICAL(&gcsDataMux);
  nowMs        = millis();
  lLastRxCopy  = lastRxFromBuoy;
  lExpIntCopy  = gcsExpectedTxIntervalMs;
  lRxCntCopy   = rxPacketCount;
  hdrSnap      = gcsCamHdr;
  rxSnapMs     = gcsCamLastRxMs;
  frameOk      = gcsCamFrameValid && (gcsCamRgb565 != nullptr) && (rxSnapMs > 0);
  if (frameOk) ageMs = (nowMs >= rxSnapMs) ? (nowMs - rxSnapMs) : 0UL;
  portEXIT_CRITICAL(&gcsDataMux);
  bool s3Online = isS3OnlineUi(nowMs, lLastRxCopy, lExpIntCopy, lRxCntCopy);
  bool camLive = frameOk && (ageMs < 6000UL);

  if (camLive) {
    bool anom = (hdrSnap.flags & 0x04U) != 0;
    bool personDet = ((hdrSnap.flags & 0x08U) != 0) || (hdrSnap.aiClass == CAM_AI_PERSON);
    uint16_t badgeBg = (personDet || anom) ? C_CORAL : ((hdrSnap.aiClass == CAM_AI_CLEAR) ? C_MINT : C_AMBER);
    uint16_t retPx = (uint16_t)((badgeBg << 8) | (badgeBg >> 8));

    uint32_t badgeTuple[5] = {
      (uint32_t)personDet, (uint32_t)anom, (uint32_t)hdrSnap.aiClass,
      (uint32_t)hdrSnap.fpsX10, (uint32_t)((hdrSnap.flashDuty > 0 ? 2 : 0) | ((hdrSnap.flags & 0x02U) ? 1 : 0))
    };
    uint32_t badgeHash = fnv1aBytes(badgeTuple, sizeof(badgeTuple));
    bool needBadgeDraw = (!sPrevCamLive) || (badgeHash != sPrevCamBadgeHash);
    bool needFramePush = (!sPrevCamLive) || (rxSnapMs != sPrevCamRxMs);

    if (needBadgeDraw) {
      sPrevCamBadgeHash = badgeHash;
      tft.fillRoundRect(15, 58, 90, 13, 2, badgeBg);
      tft.setTextColor(C_BLACK, badgeBg);
      tft.drawString(personDet ? "SAR: NGUOI!" : getCamAiClassLabel(hdrSnap.aiClass), 18, 60, 1);

      char fpsTag[20];
      float fpsDisp = (hdrSnap.fpsX10 >= 995) ? 99.9f : (hdrSnap.fpsX10 / 10.0f);
      snprintf(fpsTag, sizeof(fpsTag), "%.1fFPS %s", fpsDisp,
               (hdrSnap.flashDuty > 0) ? "FL+" : ((hdrSnap.flags & 0x02U) ? "AF" : "OF"));
      tft.fillRoundRect(152, 58, 72, 13, 2, C_HDR_BG);
      tft.drawRoundRect(152, 58, 72, 13, 2, C_AQUA);
      tft.setTextColor(C_AQUA, C_HDR_BG);
      tft.drawString(fpsTag, 155, 60, 1);
    }

    if (needFramePush) {
      uint16_t rawRow[216];
      uint16_t outRow[216];
      auto overlayReticle = [&](int dy, uint16_t* dstBuf) {
        if (dy == 114 || dy == 139) {
          for (int k = 86; k <= 129; k++) dstBuf[k] = retPx;
        } else if (dy > 114 && dy < 139) {
          dstBuf[86] = retPx;
          dstBuf[129] = retPx;
          if (dy == 127) {
            for (int k = 104; k <= 111; k++) dstBuf[k] = retPx;
          } else if (dy >= 123 && dy <= 130) {
            dstBuf[108] = retPx;
          }
        }
      };
      auto pushDisplayRow = [&](int dy, const uint16_t* pxRow) {
        if (dy >= 58 && dy <= 70) {
          // Clip around left badge [15..104] & right badge [152..223] so badges never flash
          tft.pushImage(12,  dy, 3,  1, pxRow);
          tft.pushImage(105, dy, 47, 1, pxRow + (105 - 12));
          tft.pushImage(224, dy, 4,  1, pxRow + (224 - 12));
        } else {
          tft.pushImage(12, dy, 216, 1, pxRow);
        }
      };

      // Day truc tiep khung hinh BGR565 108x72 phong 2x -> 216x144 (yield LoRa RX moi 16 hang)
      bool frameComplete = true;
      for (int sy = 0; sy < CAM_TFT_H; sy++) {
        bool rowOk = false;
        portENTER_CRITICAL(&gcsDataMux);
        if (gcsCamFrameValid && gcsCamRgb565 != nullptr) {
          const uint16_t* srcRow = gcsCamRgb565 + (size_t)sy * CAM_TFT_W;
          for (int sx = 0; sx < CAM_TFT_W; sx++) {
            uint16_t px = (uint16_t)((srcRow[sx] << 8) | (srcRow[sx] >> 8));
            rawRow[sx * 2]     = px;
            rawRow[sx * 2 + 1] = px;
          }
          rowOk = true;
        }
        portEXIT_CRITICAL(&gcsDataMux);
        if (!rowOk) { frameComplete = false; break; }

        int dy0 = 55 + sy * 2;
        if (dy0 >= 113 && dy0 <= 140) {
          memcpy(outRow, rawRow, sizeof(rawRow));
          overlayReticle(dy0, outRow);
          pushDisplayRow(dy0, outRow);
          memcpy(outRow, rawRow, sizeof(rawRow));
          overlayReticle(dy0 + 1, outRow);
          pushDisplayRow(dy0 + 1, outRow);
        } else {
          pushDisplayRow(dy0, rawRow);
          pushDisplayRow(dy0 + 1, rawRow);
        }

        if ((sy & 15) == 15) {
          deselectTFT();
          pollGcsLoRaRxTick();
          selectTFT();
        }
      }
      if (frameComplete) sPrevCamRxMs = rxSnapMs;
    }
    sPrevCamLive = true;
    sPrevCamWaitDrawn = false;
  } else {
    char camUrlSnap[128];
    portENTER_CRITICAL(&gcsDataMux);
    copyStringSafe(camUrlSnap, sizeof(camUrlSnap), gcsCamUrl);
    portEXIT_CRITICAL(&gcsDataMux);
    uint32_t waitUrlHash = fnv1aBytes(camUrlSnap, strlen(camUrlSnap));
    static uint32_t sPrevCamWaitUrlHash = 0xFFFFFFFFUL;
    if (sPrevCamLive || !sPrevCamWaitDrawn || waitUrlHash != sPrevCamWaitUrlHash) {
      sPrevCamLive = false;
      sPrevCamWaitDrawn = true;
      sPrevCamWaitUrlHash = waitUrlHash;
      sPrevCamBadgeHash = 0xFFFFFFFFUL;
      const char* hostPtr = camUrlSnap;
      if (strncmp(hostPtr, "http://", 7) == 0) hostPtr += 7;
      else if (strncmp(hostPtr, "https://", 8) == 0) hostPtr += 8;
      char camHost[36] = "192.168.4.20";
      if (hostPtr[0] != '\0') {
        copyStringSafe(camHost, sizeof(camHost), hostPtr);
        char* pSlash = strchr(camHost, '/');
        if (pSlash) *pSlash = '\0';
        char* pPort = strchr(camHost, ':');
        if (pPort && atoi(pPort + 1) == 81) *pPort = '\0';
      }
      char camIpLine[44];
      snprintf(camIpLine, sizeof(camIpLine), "IP: %.20s/tft565", camHost);

      if (sprCanvasCreated) {
        sprCanvas.fillSprite(C_ABYSS_BG);
        sprCanvas.drawRect(0, 0, 216, 144, C_BORDER_SUB);
        sprCanvas.drawCircle(108, 72, 42, C_BORDER_SUB);
        sprCanvas.drawCircle(108, 72, 22, C_AQUA);
        sprCanvas.drawFastHLine(52, 72, 112, C_BORDER_SUB);
        sprCanvas.drawFastVLine(108, 18, 108, C_BORDER_SUB);
        sprCanvas.setTextColor(C_AQUA, C_ABYSS_BG);
        sprCanvas.drawString("CHO ESP32-CAM LIVE", 48, 30, 1);
        sprCanvas.setTextColor(C_SLATE, C_ABYSS_BG);
        sprCanvas.drawString(camIpLine, 26, 98, 1);
        sprCanvas.drawString("EDGE AI: TAO/BUN/DAU/RAC", 34, 112, 1);
        sprCanvas.pushSprite(12, 55, 0, 0, 216, 144);
      } else {
        tft.fillRect(12, 55, 216, 144, C_ABYSS_BG);
        tft.drawRect(12, 55, 216, 144, C_BORDER_SUB);
        tft.drawCircle(120, 127, 42, C_BORDER_SUB);
        tft.drawCircle(120, 127, 22, C_AQUA);
        tft.drawFastHLine(64, 127, 112, C_BORDER_SUB);
        tft.drawFastVLine(120, 73, 108, C_BORDER_SUB);
        tft.setTextColor(C_AQUA, C_ABYSS_BG);
        tft.drawString("CHO ESP32-CAM LIVE", 60, 85, 1);
        tft.setTextColor(C_SLATE, C_ABYSS_BG);
        tft.drawString(camIpLine, 38, 153, 1);
        tft.drawString("EDGE AI: TAO/BUN/DAU/RAC", 46, 167, 1);
      }
    }
  }

  uint32_t camTxtTuple[8] = {
    (uint32_t)camLive, (uint32_t)s3Online,
    camLive ? (uint32_t)hdrSnap.aiClass : 0U,
    camLive ? (uint32_t)((hdrSnap.algaePct << 24) | (hdrSnap.mudPct << 16) | (hdrSnap.oilPct << 8) | hdrSnap.debrisPct) : 0U,
    camLive ? (uint32_t)((hdrSnap.brightPct << 8) | hdrSnap.flags) : 0U,
    (uint32_t)gcsLidarPwmReq,
    s3Online ? (uint32_t)lroundf(uLidarHz * 10.0f) : 0xFFFFFFFFUL,
    (uint32_t)gcsCamFlashOn
  };
  uint32_t camTextHash = fnv1aBytes(camTxtTuple, sizeof(camTxtTuple));
  if (camTextHash != sPrevCamTextHash) {
    sPrevCamTextHash = camTextHash;
    char buf[64];
    tft.setTextPadding(220);
    if (camLive) {
      bool anom = (hdrSnap.flags & 0x04U) != 0;
      bool personDet = ((hdrSnap.flags & 0x08U) != 0) || (hdrSnap.aiClass == CAM_AI_PERSON);
      tft.setTextColor(personDet ? C_CORAL : (anom ? C_AMBER : C_MINT), C_PANEL_BG);
      if (personDet) {
        snprintf(buf, sizeof(buf), "SAR: NGUOI! | TAO:%u%% BUN:%u%%",
                 (unsigned)hdrSnap.algaePct, (unsigned)hdrSnap.mudPct);
      } else {
        snprintf(buf, sizeof(buf), "AI:%s | TAO:%u%% BUN:%u%%",
                 getCamAiClassLabel(hdrSnap.aiClass),
                 (unsigned)hdrSnap.algaePct, (unsigned)hdrSnap.mudPct);
      }
      tft.drawString(buf, 8, 206, 1);

      tft.setTextColor(C_AQUA, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "DAU:%u%% RAC:%u%% SANG:%u%% | LD:%u",
               (unsigned)hdrSnap.oilPct, (unsigned)hdrSnap.debrisPct,
               (unsigned)hdrSnap.brightPct, (unsigned)gcsLidarPwmReq);
      tft.drawString(buf, 8, 220, 1);
    } else {
      tft.setTextColor(C_SLATE, C_PANEL_BG);
      tft.drawString("AI:-- | CHO KET NOI ESP32-CAM", 8, 206, 1);
      tft.setTextColor(C_AQUA, C_PANEL_BG);
      if (s3Online) {
        snprintf(buf, sizeof(buf), "RADA PWM:%u (%.1fHz) | FLASH:%s",
                 (unsigned)gcsLidarPwmReq, uLidarHz, gcsCamFlashOn ? "BAT" : "TAT");
      } else {
        snprintf(buf, sizeof(buf), "RADA PWM:%u (--Hz) | FLASH:%s",
                 (unsigned)gcsLidarPwmReq, gcsCamFlashOn ? "BAT" : "TAT");
      }
      tft.drawString(buf, 8, 220, 1);
    }
    tft.setTextColor(C_AMBER, C_PANEL_BG);
    tft.drawString("L/R:Rada|U/D:Nuoc/AF|JSW:Flash", 8, 236, 1);
    tft.setTextPadding(0);
  }
}

// =========================================================================
// 6. CAP NHAT GIAO DIEN DONG GLASS COCKPIT (ZERO FLICKER + TOAST + 7 TABS)
// =========================================================================
void refreshHeaderAndFooter(int mPWM, int rAng, int wCmd) {
  char buf[72];
  unsigned long now = 0;
  unsigned long lLastRx, lExpTxInt, lRxCnt, lSeq, lSrvOkCnt, lLastSrvMs, lCamLastRxMs;
  int lRSSI;
  unsigned int lHw, lAlerts;
  uint16_t lHeapKb, lS3BFlags;
  float lBat, lSignedAmp, lAmp, lSolarW, lBoostV, lDepthM, lDistF, lDistL, lDistR, lHeading, lDist;
  uint8_t lBatCells;
  bool lHullCond, lCamOk, lCamAnom, lHasCloudUrl, lCamFlashOn;
  portENTER_CRITICAL(&gcsDataMux);
  now          = millis();
  lLastRx      = lastRxFromBuoy;
  lExpTxInt    = gcsExpectedTxIntervalMs;
  lRxCnt       = rxPacketCount;
  lSeq         = uS3SeqId;
  lRSSI        = uRSSI;
  lHw          = uHwHealth;
  lAlerts      = uAlertFlags;
  lHeapKb      = uS3HeapKb;
  lS3BFlags    = uS3BoardFlags;
  lBat         = uBat;
  lBatCells    = uBatCellsCfg;
  lSignedAmp   = uSignedAmp;
  lAmp         = uAmp;
  lSolarW      = uSolarW;
  lBoostV      = uBoostV;
  lDepthM      = uDepthM;
  lDist        = uDistCm;
  lDistF       = uDistFrontCm;
  lDistL       = uDistLeftCm;
  lDistR       = uDistRightCm;
  lHeading     = uHeading;
  lHullCond    = uHullCondWarn;
  lCamOk       = gcsCamFrameValid;
  lCamAnom     = gcsCamFrameValid && ((gcsCamHdr.flags & 0x04U) != 0);
  bool lCamPerson = gcsCamFrameValid && (((gcsCamHdr.flags & 0x08U) != 0) || (gcsCamHdr.aiClass == CAM_AI_PERSON));
  lSrvOkCnt    = srvPushOkCnt;
  lLastSrvMs   = lastSrvPushMs;
  lHasCloudUrl = (strlen(cloudServerUrl) > 10);
  lCamLastRxMs = gcsCamLastRxMs;
  lCamFlashOn  = gcsCamFlashOn;
  portEXIT_CRITICAL(&gcsDataMux);

  bool s3Online = isS3OnlineUi(now, lLastRx, lExpTxInt, lRxCnt);
  unsigned long ageMs = (lLastRx > 0 && now >= lLastRx) ? (now - lLastRx) : 0UL;
  int okCount   = s3Online ? countConnectedHwBits(lHw) : 0;
  bool hasExtBoard = s3Online && (lHeapKb > 0);
  float frontCm = s3Online ? ((lDistF > 1.0f) ? lDistF : lDist) : -1.0f;

  // 1. Header Row 1 (Y = 2..18): Link + Seq | Link Badge | RSSI | SRV | Battery (dirty-checked)
  uint32_t ageSec = s3Online ? 0UL : (uint32_t)(ageMs / 1000UL);
  uint32_t hdrLinkTuple[5] = {
    (uint32_t)loraHardwareOk, (uint32_t)s3Online, (uint32_t)(lRxCnt > 0),
    s3Online ? (uint32_t)lSeq : ageSec, 0x11U
  };
  uint32_t hdrLinkKey = fnv1aBytes(hdrLinkTuple, sizeof(hdrLinkTuple));
  if (hdrLinkKey != sPrevHdrLinkKey) {
    sPrevHdrLinkKey = hdrLinkKey;
    tft.fillCircle(7, 10, 3, (!loraHardwareOk || !s3Online) ? C_CORAL : C_MINT);
    tft.setTextPadding(64);
    if (!loraHardwareOk) {
      tft.setTextColor(C_CORAL, C_HDR_BG);
      tft.drawString("RF ERR", 14, 2, 2);
    } else if (s3Online) {
      tft.setTextColor(C_MINT, C_HDR_BG);
      if (lSeq < 10000UL) snprintf(buf, sizeof(buf), "USV#%lu", (unsigned long)lSeq);
      else                snprintf(buf, sizeof(buf), "U#%lu", (unsigned long)(lSeq % 100000UL));
      tft.drawString(buf, 14, 2, 2);
    } else {
      tft.setTextColor(C_AMBER, C_HDR_BG);
      if (lRxCnt == 0) strcpy(buf, "CHO PHAO");
      else             snprintf(buf, sizeof(buf), "MAT %lus", (unsigned long)min<uint32_t>(ageSec, 999UL));
      tft.drawString(buf, 14, 2, 2);
    }
  }

  // Badge Tri-Link / LoRa ADR (X = 82..106)
  bool isWifiLink = (gcsActiveLinkTier == LINK_WIFI_DIRECT);
  bool is4gLink   = (gcsActiveLinkTier == LINK_SIM4G_LTE || gcsActiveLinkTier == LINK_HYBRID_4G);
  uint16_t adrCol = isWifiLink ? C_MINT : (is4gLink ? C_AMBER : (gcsLoraAdrEnabled ? C_AMBER : C_AQUA));
  uint32_t hdrTierKey = ((uint32_t)isWifiLink << 0) | ((uint32_t)is4gLink << 1)
                      | (((uint32_t)gcsLoraProfile & 0x07UL) << 2)
                      | ((uint32_t)gcsLoraAdrEnabled << 5) | ((uint32_t)adrCol << 8);
  if (hdrTierKey != sPrevHdrTierKey) {
    sPrevHdrTierKey = hdrTierKey;
    tft.setTextPadding(0);
    tft.fillRoundRect(82, 3, 24, 13, 2, C_PANEL_BG);
    tft.drawRoundRect(82, 3, 24, 13, 2, adrCol);
    tft.setTextColor(adrCol, C_PANEL_BG);
    if (isWifiLink)      strcpy(buf, "WF");
    else if (is4gLink)   strcpy(buf, "4G");
    else                 snprintf(buf, sizeof(buf), "P%u%s", (unsigned int)gcsLoraProfile, gcsLoraAdrEnabled ? "A" : "");
    tft.drawString(buf, 85, 6, 1);
  }

  // 4 Vach song LoRa + RSSI (X = 109..155) — Gate barCount on s3Online & lRxCnt > 0
  bool hasRfStats = s3Online || (lRxCnt > 0 && isWifiLink);
  int barCount = !hasRfStats ? 0 : ((lRSSI >= -75) ? 4 : ((lRSSI >= -90) ? 3 : ((lRSSI >= -105) ? 2 : 1)));
  uint16_t sigCol = !hasRfStats ? C_SLATE : ((barCount >= 3) ? C_MINT : ((barCount == 2) ? C_AMBER : C_CORAL));
  uint32_t rssiTuple[3] = {
    (uint32_t)barCount, (uint32_t)sigCol,
    hasRfStats ? (uint32_t)(lRSSI + 1000) : 0xFFFFFFFFUL
  };
  uint32_t rssiBarKey = fnv1aBytes(rssiTuple, sizeof(rssiTuple));
  if (rssiBarKey != sPrevRssiBarKey) {
    sPrevRssiBarKey = rssiBarKey;
    for (int b = 0; b < 4; b++) {
      int bx = 109 + b * 5;
      int bh = 3 + b * 3;
      if (b < barCount) {
        tft.fillRect(bx, 15 - bh, 3, bh, sigCol);
      } else {
        tft.fillRect(bx, 15 - bh, 3, bh, C_ABYSS_BG);
        tft.drawPixel(bx + 1, 14, C_BORDER_SUB);
      }
    }
    tft.setTextPadding(24);
    tft.setTextColor(sigCol, C_HDR_BG);
    if (hasRfStats) snprintf(buf, sizeof(buf), "%d", lRSSI);
    else            strcpy(buf, "--");
    tft.drawString(buf, 131, 6, 1);
  }

  // Den trang thai tu day May chu Wi-Fi (SRV)
  bool srvLiveOk = (lSrvOkCnt > 0 && lLastSrvMs > 0 && now >= lLastSrvMs && (now - lLastSrvMs) < 10000UL);
  bool srvStaUp  = (WiFi.status() == WL_CONNECTED && lHasCloudUrl);
  uint16_t srvDotCol = srvLiveOk ? C_MINT : (srvStaUp ? C_AMBER : C_LED_OFF);
  uint32_t srvKey = ((uint32_t)srvDotCol << 1) | (uint32_t)srvLiveOk;
  if (srvKey != sPrevSrvDotCol) {
    sPrevSrvDotCol = srvKey;
    tft.fillCircle(161, 9, 3, srvDotCol);
    tft.drawCircle(161, 9, 3, srvLiveOk ? C_WHITE : C_BORDER_SUB);
  }

  // Thoi pin + Solar Charging + V/% (X = 169..238) — Gate on s3Online & okBAT
  bool okBAT = s3Online && ((lHw & HW_OK_BAT3S) != 0);
  bool solarCharging = s3Online && (lSolarW > 1.0f);
  int batPct = okBAT ? calcBattery3SPercent(lBat, lBatCells) : 0;
  int batMv10 = okBAT ? (int)lroundf(lBat * 10.0f) : -1;
  uint32_t batTuple[4] = {(uint32_t)okBAT, (uint32_t)solarCharging, (uint32_t)batPct, (uint32_t)(batMv10 + 100)};
  uint32_t batKey = fnv1aBytes(batTuple, sizeof(batTuple));
  if (batKey != sPrevBatKey) {
    sPrevBatKey = batKey;
    int bx = 169, by = 4, bw = 20, bh = 11;
    uint16_t caseCol = !okBAT ? C_BORDER_SUB : (solarCharging ? C_AMBER : C_WHITE);
    tft.drawRect(bx, by, bw, bh, caseCol);
    tft.fillRect(bx + bw, by + 3, 2, 5, caseCol);
    int fillW = constrain((batPct * (bw - 4)) / 100, 0, bw - 4);
    uint16_t batCol = !okBAT ? C_SLATE : (solarCharging ? C_AMBER : ((batPct >= 50) ? C_MINT : ((batPct >= 20) ? C_AMBER : C_CORAL)));
    if (fillW > 0) tft.fillRect(bx + 2, by + 2, fillW, bh - 4, batCol);
    if (fillW < bw - 4) tft.fillRect(bx + 2 + fillW, by + 2, (bw - 4) - fillW, bh - 4, C_ABYSS_BG);
    if (solarCharging) {
      tft.drawLine(bx + 7, by + 3, bx + 11, by + 5, C_WHITE);
      tft.drawLine(bx + 11, by + 5, bx + 9, by + 8, C_WHITE);
    }

    tft.setTextPadding(42);
    tft.setTextColor(batCol, C_HDR_BG);
    if (okBAT) {
      snprintf(buf, sizeof(buf), "%.1fV", lBat);
      tft.drawString(buf, 193, 2, 1);
      snprintf(buf, sizeof(buf), "%d%%%s", batPct, solarCharging ? "+" : "");
      tft.drawString(buf, 193, 10, 1);
    } else {
      tft.drawString("--.-V", 193, 2, 1);
      tft.drawString(s3Online ? "THIEU" : "---", 193, 10, 1);
    }
  }

  // 2. Dai 8 Tab Trang hoac Toast Thong bao ngan (2.0s chi bat khi co co canh bao MOI, khong lap che Tab khi bam BTN1)
  uint8_t critMask = 0;
  if (s3Online && (lAlerts & ALERT_HIGH_TILT))         critMask |= 0x01;
  if (s3Online && (lAlerts & ALERT_LOW_BATTERY))       critMask |= 0x02;
  if (s3Online && (lS3BFlags & USV_BFLAG_LEAK_ALERT))  critMask |= 0x04;
  if (s3Online && lHullCond)                           critMask |= 0x08;
  if (lCamOk && lCamAnom)                              critMask |= 0x10;
  if (lCamOk && lCamPerson)                            critMask |= 0x20;
  bool toastBusy = (gcsToastExpireMs != 0 && (long)(gcsToastExpireMs - now) > 0 && gcsToastText[0] != '\0');
  if (critMask != 0 && !toastBusy && ((critMask & ~sPrevCritMask) != 0)) {
    const char* critMsg = (critMask & 0x20) ? "SAR: PHAT HIEN NGUOI!" :
                          (critMask & 0x04) ? "NGUY HIEM: RO NUOC KHOANG!" :
                          (critMask & 0x01) ? "CANH BAO: PHAO NGHIENG >45!" :
                          (critMask & 0x02) ? "CANH BAO: PIN PHAO THAP!" :
                          (critMask & 0x08) ? "CANH BAO: DONG SUONG KHOANG!" :
                                              "CAM AI: PHAT HIEN DAU/RAC!";
    showGcsToast(critMsg, C_CORAL, 2000UL);
  }
  sPrevCritMask = critMask;

  if (gcsToastExpireMs != 0 && (long)(gcsToastExpireMs - now) > 0 && gcsToastText[0] != '\0') {
    sToastWasShown = true;
    sPrevTabPage  = -1;
    uint32_t toastHash = fnv1aBytes(&gcsToastColor, sizeof(gcsToastColor));
    toastHash = fnv1aBytes(gcsToastText, strlen(gcsToastText), toastHash);
    if (toastHash != sPrevToastHash) {
      sPrevToastHash = toastHash;
      tft.fillRoundRect(2, 21, 236, 15, 2, gcsToastColor);
      tft.setTextPadding(230);
      tft.setTextColor(C_BLACK, gcsToastColor);
      tft.drawString(gcsToastText, 7, 24, 1);
    }
  } else {
    gcsToastExpireMs = 0;
    sPrevToastHash   = 0xFFFFFFFFUL;
    if (sToastWasShown) {
      sToastWasShown = false;
      sPrevTabPage  = -1;
      tft.fillRect(0, 20, 240, 18, C_HDR_BG);
    }
    if (sPrevTabPage != currentPage) {
      sPrevTabPage = currentPage;
      static const char* TAB_LBLS[TOTAL_TFT_PAGES] = {"1:HM", "2:3T", "3:RF", "4:3D", "5:RD", "6:IO", "7:MN", "8:CM"};
      tft.setTextPadding(0);
      for (int p = 0; p < TOTAL_TFT_PAGES; p++) {
        int tx = 4 + p * 29;
        bool active = (p == currentPage);
        if (active) {
          tft.fillRoundRect(tx, 22, 28, 13, 2, C_AQUA);
          tft.setTextColor(C_BLACK, C_AQUA);
          tft.drawFastHLine(tx + 2, 34, 24, C_WHITE);
        } else {
          tft.fillRoundRect(tx, 22, 28, 13, 2, C_TAB_IDLE);
          tft.drawRoundRect(tx, 22, 28, 13, 2, C_BORDER_SUB);
          tft.setTextColor(C_SLATE, C_TAB_IDLE);
        }
        tft.drawString(TAB_LBLS[p], tx + 2, 25, 1);
      }
    }
  }

  // =========================================================================
  // FOOTER AERO-MARINE SIEU GON TREN CA 8 TRANG (Y = 264..318, H = 54px)
  // =========================================================================
  // Hang 1 (Y = 266..284): Luc day kep L298N Trai (L%) & Phai (R%) + Cap so (dirty-checked)
  int pctL = 0, pctR = 0;
  calcDualMotorThrustPct(mPWM, rAng, pctL, pctR);
  const char* compDir = s3Online ? getCompassDir(lHeading) : "--";
  uint32_t footMotorTuple[6] = {
    (uint32_t)(pctL + 200), (uint32_t)(pctR + 200), (uint32_t)rAng,
    (uint32_t)(currentPage == 6), (uint32_t)speedGear,
    fnv1aBytes(compDir, strlen(compDir))
  };
  uint32_t footMotorKey = fnv1aBytes(footMotorTuple, sizeof(footMotorTuple));
  if (footMotorKey != sPrevFootMotorKey) {
    sPrevFootMotorKey = footMotorKey;
    tft.setTextPadding(92);
    tft.setTextColor((pctL > 0) ? C_MINT : ((pctL < 0) ? C_CORAL : C_WHITE), C_PANEL_BG);
    snprintf(buf, sizeof(buf), "L:%+3d%% %s", pctL, compDir);
    tft.drawString(buf, 8, 268, 1);

    tft.setTextPadding(0);
    const char* midTag = (currentPage == 6) ? "MNU" :
                         ((speedGear == GEAR_ECO) ? "ECO" : ((speedGear == GEAR_CRUISE) ? "CRS" : "TRB"));
    uint16_t gearCol = (currentPage == 6) ? C_AMBER : ((speedGear == GEAR_TURBO) ? C_CORAL : C_AQUA);
    tft.fillRoundRect(103, 267, 30, 10, 2, gearCol);
    tft.setTextColor(C_BLACK, gearCol);
    tft.drawString(midTag, 109, 268, 1);

    tft.setTextPadding(92);
    tft.setTextColor((pctR > 0) ? C_MINT : ((pctR < 0) ? C_CORAL : C_WHITE), C_PANEL_BG);
    snprintf(buf, sizeof(buf), "R:%+3d%% %dd", pctR, rAng);
    tft.drawString(buf, 138, 268, 1);
  }

  // Thanh LED 8-cell 2 chieu L & R (Y = 279, H = 5) — chi ve lai khi % doi
  auto drawThrustBar = [&](int bx0, int pct) {
    const int cellW = 10, cellGap = 1, cellsSide = 4;
    int bCx = bx0 + 45;
    int litCells = (abs(pct) + 12) / 25;
    if (abs(pct) >= 4 && litCells < 1) litCells = 1;
    litCells = constrain(litCells, 0, cellsSide);
    for (int i = 0; i < cellsSide; i++) {
      int rx = bCx + 2 + i * (cellW + cellGap);
      uint16_t rCol = (pct > 0 && i < litCells) ? C_MINT : C_LED_OFF;
      tft.fillRect(rx, 279, cellW, 5, rCol);

      int lx = bCx - 2 - (i + 1) * cellW - i * cellGap;
      uint16_t lCol = (pct < 0 && i < litCells) ? C_CORAL : C_LED_OFF;
      tft.fillRect(lx, 279, cellW, 5, lCol);
    }
    tft.drawFastVLine(bCx, 278, 7, C_WHITE);
  };
  if (pctL != sPrevThrustL) {
    sPrevThrustL = pctL;
    drawThrustBar(8, pctL);
  }
  if (pctR != sPrevThrustR) {
    sPrevThrustR = pctR;
    drawThrustBar(138, pctR);
  }

  // Hang 2 (Y=289..300): 4 Pill trang thai (khop 4 nut B2/B3/B4 + JSW) hoac Huong dan Menu (dirty-check)
  bool b2Active    = autoModeRequested || (s3Online && uAutoStage > 0 && uAutoStage < AUTO_STAGE_COMPLETED);
  bool b3Rth       = uReturnHomeActive;
  bool b3Neo       = uVirtualAnchorActive;
  bool b4Active    = hasExtBoard ? ((lS3BFlags & USV_BFLAG_OBS_AVOID) != 0) : gcsObsAvoidRequested;
  bool camLiveFoot = lCamOk && (lCamLastRxMs > 0) && (now >= lCamLastRxMs) && ((now - lCamLastRxMs) < 6000UL);
  uint32_t pillHash = ((uint32_t)(currentPage == 6) << 0)
                    | ((uint32_t)(currentPage == 7) << 1)
                    | ((uint32_t)b2Active << 2)
                    | ((uint32_t)b3Rth << 3)
                    | ((uint32_t)b3Neo << 4)
                    | ((uint32_t)b4Active << 5)
                    | ((uint32_t)camLiveFoot << 6)
                    | ((uint32_t)lCamFlashOn << 7)
                    | (((uint32_t)speedGear & 0x03UL) << 8);
  if (pillHash != sPrevPillHash) {
    sPrevPillHash = pillHash;
    if (currentPage == 6) {
      tft.fillRoundRect(7, 289, 226, 11, 2, C_HDR_BG);
      tft.drawRoundRect(7, 289, 226, 11, 2, C_AMBER);
      tft.setTextPadding(218);
      tft.setTextColor(C_AMBER, C_HDR_BG);
      tft.drawString("JOY:CHON | JSW/B1g:OK | B1:DOI TRG", 11, 291, 1);
      tft.setTextPadding(0);
    } else {
      auto drawPill = [&](int px, const char* txt, bool on, uint16_t onCol) {
        if (on) {
          tft.fillRoundRect(px, 289, 54, 11, 2, onCol);
          tft.setTextColor(C_BLACK, onCol);
        } else {
          tft.fillRoundRect(px, 289, 54, 11, 2, C_TAB_IDLE);
          tft.drawRoundRect(px, 289, 54, 11, 2, C_BORDER_SUB);
          tft.setTextColor(C_SLATE, C_TAB_IDLE);
        }
        tft.drawString(txt, px + 4, 291, 1);
      };
      tft.setTextPadding(0);
      drawPill(7,   b2Active ? "B2:3TG*" : "B2:3TG ", b2Active, C_MINT);
      drawPill(63,  b3Rth ? "B3:RTH*" : (b3Neo ? "B3:NEO*" : "B3:RTH "), (b3Rth || b3Neo), b3Rth ? C_CORAL : C_MINT);
      if (currentPage == 7) {
        drawPill(119, camLiveFoot ? "CAM:AI*" : "CAM:-- ", camLiveFoot, C_AQUA);
        drawPill(175, "JSW:FLS", gcsCamFlashOn, C_AMBER);
      } else {
        drawPill(119, b4Active ? "B4:OBS*" : "B4:OBS ", b4Active, C_MINT);
        const char* gShort = (speedGear == GEAR_ECO) ? "JSW:ECO" : ((speedGear == GEAR_TURBO) ? "JSW:TRB" : "JSW:CRU");
        drawPill(175, gShort, speedGear == GEAR_TURBO, C_AMBER);
      }
    }
  }

  // Hang 3 (Y=304): Nguon dieu khien | Profile/ADR | LK/16 | Wi-Fi IP/AP
  bool staOk = (WiFi.status() == WL_CONNECTED);
  IPAddress lip = WiFi.localIP();
  uint32_t srcTuple[6] = {
    fnv1aBytes(activeCtrlSrc, strlen(activeCtrlSrc)),
    (uint32_t)gcsLoraProfile, (uint32_t)gcsLoraAdrEnabled,
    (uint32_t)okCount, (uint32_t)joy1HardwarePresent,
    staOk ? (((uint32_t)lip[2] << 8) | lip[3]) : 0xFFFFFFFFUL
  };
  uint32_t footSrcHash = fnv1aBytes(srcTuple, sizeof(srcTuple));
  if (footSrcHash != sPrevFootSrcHash) {
    sPrevFootSrcHash = footSrcHash;
    tft.setTextPadding(224);
    tft.setTextColor(joy1HardwarePresent ? C_MINT : C_AMBER, C_PANEL_BG);
    if (staOk) {
      snprintf(buf, sizeof(buf), "Src:%s|P%u%s|LK:%d/%d|%u.%u",
               activeCtrlSrc, (unsigned int)gcsLoraProfile,
               gcsLoraAdrEnabled ? "A" : "", okCount, HW_TOTAL_COMPONENTS, (unsigned)lip[2], (unsigned)lip[3]);
    } else {
      snprintf(buf, sizeof(buf), "Src:%s|P%u%s|LK:%d/%d|AP",
               activeCtrlSrc, (unsigned int)gcsLoraProfile,
               gcsLoraAdrEnabled ? "A" : "", okCount, HW_TOTAL_COMPONENTS);
    }
    tft.drawString(buf, 8, 304, 1);
  }

  tft.setTextPadding(0);
}

void drawRealtimeSparklineGraph() {
  if (!graphNeedsRedraw) return;
  graphNeedsRedraw = false;

  const int gw = 216, gh = 68;
  if (sprCanvasCreated) {
    sprCanvas.fillSprite(C_ABYSS_BG);
    sprCanvas.drawRect(0, 0, gw, gh, C_BORDER_SUB);
    for (int y = 17; y < gh; y += 17) {
      for (int x = 4; x < gw - 2; x += 8) {
        sprCanvas.drawPixel(x, y, C_BORDER_SUB);
      }
    }
    if (histInit) {
      for (int i = 0; i < GRAPH_PTS - 1; i++) {
        int x1 = 2 + (i * (gw - 4)) / (GRAPH_PTS - 1);
        int x2 = 2 + ((i + 1) * (gw - 4)) / (GRAPH_PTS - 1);

        int yPh1 = gh - 3 - (int)(constrain((histPH[i] - 5.0f) / 4.5f, 0.0f, 1.0f) * (gh - 6));
        int yPh2 = gh - 3 - (int)(constrain((histPH[i + 1] - 5.0f) / 4.5f, 0.0f, 1.0f) * (gh - 6));
        int yT1  = gh - 3 - (int)(constrain((histTemp[i] - 15.0f) / 25.0f, 0.0f, 1.0f) * (gh - 6));
        int yT2  = gh - 3 - (int)(constrain((histTemp[i + 1] - 15.0f) / 25.0f, 0.0f, 1.0f) * (gh - 6));

        for (int fy = yPh1 + 2; fy < gh - 2; fy += 4) sprCanvas.drawPixel(x1, fy, C_SEL_ROW);
        for (int fy = yT1 + 3; fy < gh - 2; fy += 4)  sprCanvas.drawPixel(x1 + 1, fy, C_SKY_DEEP);

        sprCanvas.drawLine(x1, yPh1, x2, yPh2, C_MINT);
        sprCanvas.drawLine(x1, yT1, x2, yT2, C_AQUA);
      }
    }
    sprCanvas.fillRect(156, 2, 5, 5, C_MINT);
    sprCanvas.setTextColor(C_MINT, C_ABYSS_BG);  sprCanvas.drawString("pH", 163, 1, 1);
    sprCanvas.fillRect(182, 2, 5, 5, C_AQUA);
    sprCanvas.setTextColor(C_AQUA, C_ABYSS_BG);  sprCanvas.drawString("T", 189, 1, 1);
    sprCanvas.pushSprite(12, 55, 0, 0, gw, gh);
  } else {
    const int gx = 12, gy = 55;
    tft.fillRect(gx, gy, gw, gh, C_ABYSS_BG);
    tft.drawRect(gx, gy, gw, gh, C_BORDER_SUB);
    if (!histInit) return;
    for (int i = 0; i < GRAPH_PTS - 1; i++) {
      int x1 = gx + 2 + (i * (gw - 4)) / (GRAPH_PTS - 1);
      int x2 = gx + 2 + ((i + 1) * (gw - 4)) / (GRAPH_PTS - 1);

      int yPh1 = gy + gh - 3 - (int)(constrain((histPH[i] - 5.0f) / 4.5f, 0.0f, 1.0f) * (gh - 6));
      int yPh2 = gy + gh - 3 - (int)(constrain((histPH[i + 1] - 5.0f) / 4.5f, 0.0f, 1.0f) * (gh - 6));
      tft.drawLine(x1, yPh1, x2, yPh2, C_MINT);

      int yT1 = gy + gh - 3 - (int)(constrain((histTemp[i] - 15.0f) / 25.0f, 0.0f, 1.0f) * (gh - 6));
      int yT2 = gy + gh - 3 - (int)(constrain((histTemp[i + 1] - 15.0f) / 25.0f, 0.0f, 1.0f) * (gh - 6));
      tft.drawLine(x1, yT1, x2, yT2, C_AQUA);
    }
  }
}

void refreshScreenValues(int mPWM, int rAng, int wCmd) {
  GcsSpiGuard spiLock;
  unsigned long now = millis();
  if (gcsTftRecoveryReq) {
    gcsTftRecoveryReq = false;
    selectTFT();
    tft.init();
    applyIli9342StabilityPatch();
    tft.setRotation(1);
    deselectTFT();
    drawCurrentStaticPage();
  }

  unsigned long tDrawStartMs = millis();
  selectTFT();

  char buf[64];
  bool s3Online = isS3OnlineUi(now, lastRxFromBuoy, gcsExpectedTxIntervalMs, rxPacketCount);

  bool okDS   = s3Online && ((uHwHealth & HW_OK_DS18B20) != 0);
  bool okPH   = s3Online && ((uHwHealth & HW_OK_PH)      != 0);
  bool okTDS  = s3Online && ((uHwHealth & HW_OK_TDS)     != 0);
  bool okNTU  = s3Online && ((uHwHealth & HW_OK_NTU)     != 0);
  bool okACS  = s3Online && ((uHwHealth & HW_OK_ACS712)  != 0);
  bool okBAT  = s3Online && ((uHwHealth & HW_OK_BAT3S)   != 0);
  bool okMPU  = s3Online && ((uHwHealth & HW_OK_MPU6050) != 0);
  bool okGY   = s3Online && ((uHwHealth & HW_OK_GY271)   != 0);
  bool okLORA = s3Online && ((uHwHealth & HW_OK_LORA)    != 0);
  bool okSIM  = s3Online && ((uHwHealth & HW_OK_SIM4G)   != 0);
  bool okGPS  = s3Online && ((uHwHealth & HW_OK_GPS)     != 0);

  float curPowerW = (s3Online && okBAT && okACS) ? (uBat * uAmp) : 0.0f;
  portENTER_CRITICAL(&gcsDataMux);
  uPowerWatt = curPowerW;
  if (uPowerWatt > uPeakPowerWatt) uPeakPowerWatt = uPowerWatt;
  if (s3Online && lastEnergyCalcMs > 0 && now > lastEnergyCalcMs) {
    float dtHours = (now - lastEnergyCalcMs) / 3600000.0f;
    uEnergyWh += uPowerWatt * dtHours;
  }
  lastEnergyCalcMs = now;
  portEXIT_CRITICAL(&gcsDataMux);

  if (s3Online && (okPH || okDS) && (now - lastGraphPushMs >= 600)) {
    lastGraphPushMs = now;
    pushGraphSample(okPH ? uPH : 0.0f, okDS ? uTemp : 0.0f);
  }

  int doSatPct = s3Online ? calcDOSaturationPercent(uDO, uTemp, uTDS) : 0;

  refreshHeaderAndFooter(mPWM, rAng, wCmd);

  if (currentPage == 0) {
    // =====================================================================
    // TRANG 1/8: TACTICAL COCKPIT & ARTIFICIAL HORIZON (ZERO FLICKER)
    // =====================================================================
    float rollUi  = okMPU ? uRoll : 0.0f;
    float pitchUi = okMPU ? uPitch : 0.0f;
    uint32_t horizTuple[3] = {
      (uint32_t)(lroundf(rollUi * 10.0f) + 2000L),
      (uint32_t)(lroundf(pitchUi * 10.0f) + 2000L),
      (uint32_t)okMPU
    };
    uint32_t horizKey = fnv1aBytes(horizTuple, sizeof(horizTuple));
    if (horizKey != sPrevP0HorizKey) {
      sPrevP0HorizKey = horizKey;
      if (sprHorizonCreated) {
        sprHorizon.fillSprite(C_PANEL_BG);
        const int cx = 37, cy = 27, R = 24;

        float rollRad = (-rollUi) * 0.0174532925f;
        float cosR = cosf(rollRad), sinR = sinf(rollRad);
        int pitchOff = constrain((int)(pitchUi * 0.6f), -16, 16);

        // To bau troi (C_SKY_DEEP) & mat bien (C_SEA_DEEP) theo goc nghieng Roll/Pitch
        for (int py = cy - R; py <= cy + R; py++) {
          int dy = py - cy;
          int dxMax = (int)sqrtf((float)(R * R - dy * dy));
          if (dxMax <= 0) continue;
          int xStart = cx - dxMax, xEnd = cx + dxMax;
          float num = dy * cosR + (float)pitchOff;
          if (fabsf(sinR) < 0.002f) {
            uint16_t rowCol = (num < 0.0f) ? C_SKY_DEEP : C_SEA_DEEP;
            sprHorizon.drawFastHLine(xStart, py, xEnd - xStart + 1, rowCol);
          } else {
            float splitF = (float)cx + (num / sinR);
            int xSplit = (int)roundf(splitF);
            bool leftIsSky = (((xStart - cx) * (-sinR) + num) < 0.0f);
            uint16_t colL = leftIsSky ? C_SKY_DEEP : C_SEA_DEEP;
            uint16_t colR = leftIsSky ? C_SEA_DEEP : C_SKY_DEEP;
            if (xSplit <= xStart) {
              sprHorizon.drawFastHLine(xStart, py, xEnd - xStart + 1, colR);
            } else if (xSplit >= xEnd) {
              sprHorizon.drawFastHLine(xStart, py, xEnd - xStart + 1, colL);
            } else {
              sprHorizon.drawFastHLine(xStart, py, xSplit - xStart + 1, colL);
              sprHorizon.drawFastHLine(xSplit + 1, py, xEnd - xSplit, colR);
            }
          }
        }

        // Vach goc nghieng bank angle tren cung tron
        const int bankDegs[5] = {-30, -15, 0, 15, 30};
        for (int i = 0; i < 5; i++) {
          float bRad = (bankDegs[i] - 90.0f) * 0.0174532925f;
          int r0 = (bankDegs[i] == 0) ? 20 : 22;
          sprHorizon.drawLine(cx + (int)(r0 * cosf(bRad)), cy + (int)(r0 * sinf(bRad)),
                              cx + (int)(25 * cosf(bRad)), cy + (int)(25 * sinf(bRad)), C_AMBER);
        }

        // Duong chan troi & thang cao do pitch xoay theo horizon
        int x1 = cx - (int)(23 * cosR) + (int)(pitchOff * sinR);
        int y1 = cy - (int)(23 * sinR) - (int)(pitchOff * cosR);
        int x2 = cx + (int)(23 * cosR) + (int)(pitchOff * sinR);
        int y2 = cy + (int)(23 * sinR) - (int)(pitchOff * cosR);
        sprHorizon.drawLine(x1, y1, x2, y2, C_WHITE);

        for (int p = -10; p <= 10; p += 20) {
          float pOff = pitchOff + p * 0.6f;
          int px1 = cx - (int)(7 * cosR) + (int)(pOff * sinR);
          int py1 = cy - (int)(7 * sinR) - (int)(pOff * cosR);
          int px2 = cx + (int)(7 * cosR) + (int)(pOff * sinR);
          int py2 = cy + (int)(7 * sinR) - (int)(pOff * cosR);
          sprHorizon.drawLine(px1, py1, px2, py2, C_SLATE);
        }

        sprHorizon.drawCircle(cx, cy, 25, C_AQUA);
        // Tam ngam phao doi Catamaran o tam kinh
        sprHorizon.fillRect(cx - 15, cy - 2, 5, 3, C_AMBER);
        sprHorizon.fillRect(cx + 10, cy - 2, 5, 3, C_AMBER);
        sprHorizon.drawFastHLine(cx - 10, cy - 1, 20, C_WHITE);
        sprHorizon.fillCircle(cx, cy, 2, C_CORAL);

        sprHorizon.pushSprite(7, 54);
      } else {
        // Direct-to-TFT fallback when sprHorizonCreated == false
        const int fx = 7, fy = 54, cx = fx + 37, cy = fy + 27, R = 24;
        float rollRad = (-rollUi) * 0.0174532925f;
        float cosR = cosf(rollRad), sinR = sinf(rollRad);
        int pitchOff = constrain((int)(pitchUi * 0.6f), -16, 16);
        tft.fillRect(fx, fy, 74, 54, C_PANEL_BG);
        tft.fillCircle(cx, cy, R, C_SEA_DEEP);
        for (int dy = -R; dy < 0; dy++) {
          int dxMax = (int)sqrtf((float)(R * R - dy * dy));
          if (dxMax > 0) tft.drawFastHLine(cx - dxMax, cy + dy, dxMax * 2 + 1, C_SKY_DEEP);
        }
        int x1 = cx - (int)(22 * cosR) + (int)(pitchOff * sinR);
        int y1 = cy - (int)(22 * sinR) - (int)(pitchOff * cosR);
        int x2 = cx + (int)(22 * cosR) + (int)(pitchOff * sinR);
        int y2 = cy + (int)(22 * sinR) - (int)(pitchOff * cosR);
        if (clipLineRect(x1, y1, x2, y2, fx + 4, fy + 2, fx + 70, fy + 51)) {
          tft.drawLine(x1, y1, x2, y2, C_WHITE);
        }
        tft.drawCircle(cx, cy, 25, C_AQUA);
        tft.drawFastHLine(cx - 10, cy - 1, 20, C_WHITE);
        tft.fillCircle(cx, cy, 2, C_CORAL);
      }

      tft.setTextPadding(102);
      tft.setTextColor(okMPU ? C_WHITE : C_SLATE, C_PANEL_BG);
      if (okMPU) snprintf(buf, sizeof(buf), "R:%+4.1f P:%+4.1f", uRoll, uPitch);
      else       strcpy(buf, "R: --  P: --");
      tft.drawString(buf, 8, 111, 1);
    }

    // CT1 / CT2 / QCVN(DR/TH) status pills ben phai Chan troi (X = 84..114, dirty-checked)
    uint8_t qCodeNum = s3Online ? calcQcvn08Grade(uPH, uDO, uNTU, uTDS) : QCVN_UNRANKED;
    const char* qGrade = getQcvn08RankCode(qCodeNum);
    uint16_t qCol = (qCodeNum == QCVN_GRADE_A) ? C_MINT :
                    ((qCodeNum == QCVN_GRADE_B) ? C_AQUA :
                    ((qCodeNum == QCVN_GRADE_C) ? C_AMBER :
                    ((qCodeNum == QCVN_GRADE_D) ? C_CORAL : C_SLATE)));
    bool ct1On = s3Online && (uCT1Mud != 0);
    bool ct2On = s3Online && (uCT2Home != 0);
    uint8_t ctBitsUi = s3Online ? uCtBits : 0;
    uint32_t p0PillHash = ((uint32_t)ct1On << 0) | ((uint32_t)ct2On << 1)
                        | ((uint32_t)(ctBitsUi & 0x0CU) << 2)
                        | ((uint32_t)qCodeNum << 6) | ((uint32_t)s3Online << 10);
    if (p0PillHash != sPrevP0PillHash) {
      sPrevP0PillHash = p0PillHash;
      auto drawMiniStatusPill = [&](int px, int py, const char* txt, bool active, uint16_t onCol) {
        uint16_t bg = active ? onCol : C_TAB_IDLE;
        uint16_t fg = active ? C_BLACK : C_SLATE;
        tft.fillRoundRect(px, py, 30, 14, 2, bg);
        if (!active) tft.drawRoundRect(px, py, 30, 14, 2, C_BORDER_SUB);
        tft.setTextColor(fg, bg);
        int txOff = (strlen(txt) <= 1) ? 12 : ((strlen(txt) == 2) ? 9 : 6);
        tft.drawString(txt, px + txOff, py + 3, 1);
      };
      tft.setTextPadding(0);
      drawMiniStatusPill(84, 55, "CT1", ct1On, C_CORAL);
      drawMiniStatusPill(84, 72, "CT2", ct2On, C_MINT);
      if (ctBitsUi & 0x04)      drawMiniStatusPill(84, 89, "DR", true, C_AMBER);
      else if (ctBitsUi & 0x08) drawMiniStatusPill(84, 89, "TH", true, C_CORAL);
      else                      drawMiniStatusPill(84, 89, qGrade, qCodeNum != QCVN_UNRANKED, qCol);
    }

    // 2. THUOC DO SAU TOI THANG DUNG TRONG SPRITE RAM (14x54)
    const int rw = 14, rh = 54;
    float depUi = s3Online ? uDepthM : 0.0f;
    int probeY = constrain((int)lroundf((depUi / 2.0f) * (rh - 8)), 1, rh - 8);
    uint16_t probeCol = !s3Online ? C_SLATE : (uCT1Mud ? C_CORAL : (uCT2Home ? C_AQUA : C_MINT));
    uint32_t depthKey = ((uint32_t)probeY << 16) | ((uint32_t)probeCol << 1) | (uint32_t)s3Online;
    if (depthKey != sPrevP0DepthKey) {
      sPrevP0DepthKey = depthKey;
      if (sprDepthCreated) {
        sprDepth.fillSprite(C_ABYSS_BG);
        sprDepth.drawRect(0, 0, rw, rh, C_BORDER_SUB);
        sprDepth.fillRect(1, 1, rw - 2, 17, C_AQUA);
        sprDepth.fillRect(1, 18, rw - 2, 17, C_SEL_ROW);
        sprDepth.fillRect(1, 35, rw - 2, rh - 36, C_HDR_BG);
        for (int d = 0; d <= 4; d++) {
          int my = (d * (rh - 2)) / 4;
          sprDepth.drawFastHLine(rw - 4, my, 4, C_WHITE);
        }
        sprDepth.fillRect(1, probeY, rw - 2, 6, probeCol);
        sprDepth.drawRect(1, probeY, rw - 2, 6, C_WHITE);
        sprDepth.pushSprite(126, 54);
      } else {
        const int dx = 126, dy = 54;
        tft.drawRect(dx, dy, rw, rh, C_BORDER_SUB);
        tft.fillRect(dx + 1, dy + 1, rw - 2, 17, C_AQUA);
        tft.fillRect(dx + 1, dy + 18, rw - 2, 17, C_SEL_ROW);
        tft.fillRect(dx + 1, dy + 35, rw - 2, rh - 36, C_HDR_BG);
        for (int d = 0; d <= 4; d++) {
          int my = dy + (d * (rh - 2)) / 4;
          tft.drawFastHLine(dx + rw - 4, my, 4, C_WHITE);
        }
        tft.fillRect(dx + 1, dy + probeY, rw - 2, 6, probeCol);
        tft.drawRect(dx + 1, dy + probeY, rw - 2, 6, C_WHITE);
      }
    }

    bool okDIST_P1 = s3Online && ((uHwHealth & HW_OK_DIST) != 0);
    float frontCm = s3Online ? ((uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm) : -1.0f;
    bool dhtOkUi = s3Online && uDhtOk;
    uint32_t metaTuple[8] = {
      (uint32_t)s3Online,
      s3Online ? (uint32_t)lroundf(uDepthM * 100.0f) : 0xFFFFFFFFUL,
      (uint32_t)uAutoStage,
      (uint32_t)(uFlags2 & (FLAG2_DEPTH_REAL_MS5837 | FLAG2_DEPTH_REAL_ENCODER)),
      s3Online ? (uint32_t)lroundf(uHeading) : 0xFFFFFFFFUL,
      dhtOkUi ? (((uint32_t)(uHullCondWarn ? 1 : 0) << 16) | ((uint32_t)lroundf(uAirTemp) << 8) | (uint32_t)lroundf(uAirHum)) : 0xFFFFFFFFUL,
      (uint32_t)((okDIST_P1 && frontCm > 0.5f) ? lroundf(frontCm) : -1),
      (uint32_t)((s3Online ? (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE) : 0U) ^ ((uint32_t)lroundf(uSolarW) << 8))
    };
    uint32_t metaHash = fnv1aBytes(metaTuple, sizeof(metaTuple));
    if (metaHash != sPrevP0MetaHash) {
      sPrevP0MetaHash = metaHash;
      tft.setTextPadding(46);
      tft.setTextColor(s3Online ? C_AQUA : C_SLATE, C_PANEL_BG);
      if (s3Online) snprintf(buf, sizeof(buf), "%.2fm", uDepthM);
      else          strcpy(buf, "-.--m");
      tft.drawString(buf, 143, 54, 2);

      tft.setTextPadding(44);
      tft.setTextColor(s3Online ? C_AMBER : C_SLATE, C_PANEL_BG);
      const char* dSrc = (uFlags2 & FLAG2_DEPTH_REAL_MS5837) ? "MS" :
                         ((uFlags2 & FLAG2_DEPTH_REAL_ENCODER) ? "AS" : "Es");
      if (s3Online) snprintf(buf, sizeof(buf), "%.4s|%s", getAutoStageShortText(uAutoStage), dSrc);
      else          strcpy(buf, "OFF|--");
      tft.drawString(buf, 143, 73, 1);

      tft.setTextColor(C_SLATE, C_PANEL_BG);
      if (s3Online) snprintf(buf, sizeof(buf), "M:%03.0fd", uHeading);
      else          strcpy(buf, "M:---");
      tft.drawString(buf, 143, 85, 1);

      if (dhtOkUi) {
        tft.setTextColor(uHullCondWarn ? C_CORAL : C_MINT, C_PANEL_BG);
        if (uHullCondWarn) snprintf(buf, sizeof(buf), "NG.TU!");
        else               snprintf(buf, sizeof(buf), "%.0fC/%.0f%%", uAirTemp, uAirHum);
      } else {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "--C/--%%");
      }
      tft.drawString(buf, 143, 97, 1);

      tft.setTextPadding(105);
      const char* adcBadge = (s3Online && (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE)) ? "A16" : "S3";
      if (okDIST_P1 && frontCm > 1.0f && frontCm <= OBSTACLE_STOP_CM) {
        tft.setTextColor(C_CORAL, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "CAN! LD:%.0f %s", frontCm, adcBadge);
      } else if (okDIST_P1 && frontCm > 1.0f) {
        tft.setTextColor((frontCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "LD:%.0fcm %s", frontCm, adcBadge);
      } else if (s3Online) {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "LD:--  Sol:%.0fW", uSolarW);
      } else {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        strcpy(buf, "LD:--  MAT SONG");
      }
      tft.drawString(buf, 126, 111, 1);
    }

    // Vong cung VN-WQI lon sach se (center 210, 82, R=14..20, dirty-checked)
    int wqiClamped = constrain(uWQI, 0, 100);
    uint16_t wqiCol = (wqiClamped >= 91) ? C_MINT : ((wqiClamped >= 76) ? C_AQUA : ((wqiClamped >= 51) ? C_AMBER : C_CORAL));
    bool hasWqiData = s3Online && (uWQI > 0 || okPH || okTDS);
    uint32_t wqiKey = ((uint32_t)hasWqiData << 24) | ((uint32_t)wqiClamped << 16) | (uint32_t)wqiCol;
    if (wqiKey != sPrevP0WqiKey) {
      sPrevP0WqiKey = wqiKey;
      tft.setTextPadding(0);
      tft.fillRect(189, 54, 44, 44, C_PANEL_BG);
      for (int deg = 180; deg <= 360; deg += 4) {
        float rad = deg * 0.0174532925f;
        int pctAt = ((deg - 180) * 100) / 180;
        uint16_t segCol = (hasWqiData && pctAt <= wqiClamped) ? wqiCol : C_LED_OFF;
        tft.drawLine(210 + (int)(14.0f * cosf(rad)), 81 + (int)(14.0f * sinf(rad)),
                     210 + (int)(20.0f * cosf(rad)), 81 + (int)(20.0f * sinf(rad)), segCol);
      }
      tft.setTextColor(hasWqiData ? wqiCol : C_SLATE, C_PANEL_BG);
      if (hasWqiData) snprintf(buf, sizeof(buf), "%d", uWQI);
      else            strcpy(buf, "--");
      tft.drawString(buf, (!hasWqiData) ? 204 : ((uWQI >= 100) ? 201 : ((uWQI >= 10) ? 204 : 208)), 70, 1);
      tft.setTextColor(C_SLATE, C_PANEL_BG);
      tft.drawString("WQI", 202, 85, 1);
    }

    // 4 O CHI SO NUOC SO LON (Y = 128..260, moi o cao 64px, dirty-checked)
    uint32_t phTuple[4] = {
      (uint32_t)okPH, (uint32_t)s3Online,
      okPH ? (uint32_t)lroundf(uPH * 100.0f) : 0xFFFFFFFFUL,
      okPH ? (((uint32_t)lroundf(uDO * 10.0f) << 16) | ((uint32_t)doSatPct << 1) | ((uFlags2 & FLAG2_CALIBRATED) ? 1U : 0U)) : 0U
    };
    uint32_t phKey = fnv1aBytes(phTuple, sizeof(phTuple));
    if (phKey != sPrevP0PhKey) {
      sPrevP0PhKey = phKey;
      tft.setTextPadding(60);
      if (okPH) {
        tft.setTextColor((uPH < 6.0f || uPH > 8.5f) ? C_CORAL : C_WHITE, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "%.2f", uPH);
        tft.drawString(buf, 7, 145, 4);
      } else {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        tft.drawString("--.-", 7, 145, 4);
      }
      tft.setTextPadding(44);
      tft.setTextColor(okPH ? C_AQUA : C_SLATE, C_PANEL_BG);
      if (okPH) snprintf(buf, sizeof(buf), "DO:%.1f", uDO);
      else      strcpy(buf, "DO:--");
      tft.drawString(buf, 70, 146, 1);
      tft.setTextColor(okPH ? ((uFlags2 & FLAG2_CALIBRATED) ? C_MINT : C_AMBER) : C_SLATE, C_PANEL_BG);
      if (okPH) snprintf(buf, sizeof(buf), "%d%%%s", doSatPct, (uFlags2 & FLAG2_CALIBRATED) ? " 3P" : "");
      else      strcpy(buf, s3Online ? "THIEU" : "CHO");
      tft.drawString(buf, 70, 159, 1);

      tft.fillRect(7, 175, 108, 9, C_PANEL_BG);
      if (okPH) {
        tft.fillRect(7, 180, 30, 3, C_CORAL);
        tft.fillRect(37, 180, 42, 3, C_MINT);
        tft.fillRect(79, 180, 34, 3, C_AQUA);
        int nX = constrain(7 + (int)((uPH / 14.0f) * 104.0f), 10, 110);
        tft.fillTriangle(nX - 3, 176, nX + 3, 176, nX, 180, C_WHITE);
      } else {
        tft.fillRect(7, 180, 108, 2, C_BORDER_SUB);
      }
    }

    // O 2: TDS & EC
    uint32_t tdsTuple[3] = {
      (uint32_t)okTDS, (uint32_t)s3Online,
      okTDS ? (((uint32_t)lroundf(uTDS) << 16) | (uint32_t)lroundf(uEC)) : 0xFFFFFFFFUL
    };
    uint32_t tdsKey = fnv1aBytes(tdsTuple, sizeof(tdsTuple));
    if (tdsKey != sPrevP0TdsKey) {
      sPrevP0TdsKey = tdsKey;
      tft.setTextPadding(58);
      if (okTDS) {
        tft.setTextColor(C_WHITE, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "%.0f", uTDS);
        tft.drawString(buf, 126, 145, 4);
      } else {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        tft.drawString("---", 126, 145, 4);
      }
      tft.setTextPadding(44);
      tft.setTextColor(C_SLATE, C_PANEL_BG);
      tft.drawString(okTDS ? "ppm" : (s3Online ? "THIEU" : "CHO"), 188, 146, 1);
      tft.setTextColor(okTDS ? C_AQUA : C_SLATE, C_PANEL_BG);
      if (okTDS) snprintf(buf, sizeof(buf), "EC:%.0f", uEC);
      else       strcpy(buf, "EC:--");
      tft.drawString(buf, 188, 159, 1);

      tft.fillRect(126, 175, 108, 9, C_PANEL_BG);
      if (okTDS) {
        tft.fillRect(126, 180, 24, 3, C_AQUA);
        tft.fillRect(150, 180, 44, 3, C_MINT);
        tft.fillRect(194, 180, 24, 3, C_AMBER);
        tft.fillRect(218, 180, 14, 3, C_CORAL);
        int nX = constrain(126 + (int)((uTDS / 800.0f) * 104.0f), 129, 229);
        tft.fillTriangle(nX - 3, 176, nX + 3, 176, nX, 180, C_WHITE);
      } else {
        tft.fillRect(126, 180, 108, 2, C_BORDER_SUB);
      }
    }

    // O 3: NTU + RTCA status
    bool rtcaWarn = s3Online && ((uAlertFlags & ALERT_WATER_QUAL) != 0);
    uint32_t ntuTuple[4] = {
      (uint32_t)okNTU, (uint32_t)s3Online, (uint32_t)rtcaWarn,
      okNTU ? (uint32_t)lroundf(uNTU) : 0xFFFFFFFFUL
    };
    uint32_t ntuKey = fnv1aBytes(ntuTuple, sizeof(ntuTuple));
    if (ntuKey != sPrevP0NtuKey) {
      sPrevP0NtuKey = ntuKey;
      tft.setTextPadding(60);
      if (okNTU) {
        tft.setTextColor((uNTU > 100.0f) ? C_AMBER : C_WHITE, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "%.0f", uNTU);
        tft.drawString(buf, 7, 213, 4);
      } else {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        tft.drawString("---", 7, 213, 4);
      }
      tft.setTextPadding(44);
      tft.setTextColor(rtcaWarn ? C_CORAL : (okNTU ? C_AQUA : C_SLATE), C_PANEL_BG);
      tft.drawString(rtcaWarn ? "RTCA!" : (okNTU ? "NTU" : (s3Online ? "THIEU" : "CHO")), 70, 214, 1);
      tft.setTextColor(okNTU ? ((uNTU <= 50.0f) ? C_MINT : C_AMBER) : C_SLATE, C_PANEL_BG);
      tft.drawString(okNTU ? ((uNTU <= 50.0f) ? "TRONG" : "DUC") : "--", 70, 227, 1);

      tft.fillRect(7, 243, 108, 9, C_PANEL_BG);
      if (okNTU) {
        tft.fillRect(7, 248, 26, 3, C_AQUA);
        tft.fillRect(33, 248, 38, 3, C_MINT);
        tft.fillRect(71, 248, 26, 3, C_AMBER);
        tft.fillRect(97, 248, 16, 3, C_CORAL);
        int nX = constrain(7 + (int)((uNTU / 150.0f) * 104.0f), 10, 110);
        tft.fillTriangle(nX - 3, 244, nX + 3, 244, nX, 248, C_WHITE);
      } else {
        tft.fillRect(7, 248, 108, 2, C_BORDER_SUB);
      }
    }

    // O 4: Nhiet do DS18B20
    uint32_t tempTuple[4] = {
      (uint32_t)okDS, (uint32_t)s3Online,
      okDS ? (uint32_t)lroundf(uTemp * 10.0f) : 0xFFFFFFFFUL,
      ((uint32_t)(s3Online ? lroundf(uS3ChipTemp) : -1) << 16) |
      ((uint32_t)lroundf(uGcsChipTemp) << 8) |
      ((s3Online && (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE)) ? 1U : 0U)
    };
    uint32_t tempKey = fnv1aBytes(tempTuple, sizeof(tempTuple));
    if (tempKey != sPrevP0TempKey) {
      sPrevP0TempKey = tempKey;
      tft.setTextPadding(58);
      if (okDS) {
        tft.setTextColor(C_WHITE, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "%.1f", uTemp);
        tft.drawString(buf, 126, 213, 4);
      } else {
        tft.setTextColor(C_SLATE, C_PANEL_BG);
        tft.drawString("--.-", 126, 213, 4);
      }
      tft.setTextPadding(44);
      tft.setTextColor(okDS ? C_AMBER : C_SLATE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "%s %s", okDS ? "oC" : (s3Online ? "THU" : "CHO"),
               (s3Online && (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE)) ? "A16" : "S3");
      tft.drawString(buf, 188, 214, 1);
      tft.setTextColor((s3Online && (uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE)) ? C_MINT : C_AQUA, C_PANEL_BG);
      if (s3Online) snprintf(buf, sizeof(buf), "%.0f/%.0fC", uS3ChipTemp, uGcsChipTemp);
      else          snprintf(buf, sizeof(buf), "--/%.0fC", uGcsChipTemp);
      tft.drawString(buf, 188, 227, 1);

      tft.fillRect(126, 243, 108, 9, C_PANEL_BG);
      if (okDS) {
        tft.fillRect(126, 248, 26, 3, C_AQUA);
        tft.fillRect(152, 248, 52, 3, C_MINT);
        tft.fillRect(204, 248, 28, 3, C_CORAL);
        int nX = constrain(126 + (int)(((uTemp - 15.0f) / 25.0f) * 104.0f), 129, 229);
        tft.fillTriangle(nX - 3, 244, nX + 3, 244, nX, 248, C_WHITE);
      } else {
        tft.fillRect(126, 248, 108, 2, C_BORDER_SUB);
      }
    }

    tft.setTextPadding(0);
  } else if (currentPage == 1) {
    // =====================================================================
    // TRANG 2/8: DO THI THOI GIAN THUC & HO SO DO 3 TANG NUOC + PHAN TANG
    // =====================================================================
    drawRealtimeSparklineGraph();

    uint32_t p1TopTuple[5] = {
      (uint32_t)s3Online,
      s3Online ? (uint32_t)lroundf(uDO * 10.0f) : 0xFFFFFFFFUL,
      s3Online ? (uint32_t)lroundf(uEC) : 0xFFFFFFFFUL,
      s3Online ? (uint32_t)lroundf(uDepthM * 100.0f) : 0xFFFFFFFFUL,
      s3Online ? (uint32_t)uWQI : 0xFFFFFFFFUL
    };
    uint32_t p1TopHash = fnv1aBytes(p1TopTuple, sizeof(p1TopTuple));
    if (p1TopHash != sPrevP1TopHash) {
      sPrevP1TopHash = p1TopHash;
      tft.setTextPadding(224);
      tft.setTextColor(s3Online ? C_AQUA : C_SLATE, C_PANEL_BG);
      if (s3Online) snprintf(buf, sizeof(buf), "DO:%.1f EC:%.0f Sau:%.2fm WQI:%d", uDO, uEC, uDepthM, uWQI);
      else          strcpy(buf, "DO:-- EC:-- Sau:-- WQI:--");
      tft.drawString(buf, 8, 129, 1);
    }

    uint32_t rowsHash = fnv1aBytes(&gcsLayerSurf, sizeof(gcsLayerSurf));
    rowsHash = fnv1aBytes(&gcsLayerMid, sizeof(gcsLayerMid), rowsHash);
    rowsHash = fnv1aBytes(&gcsLayerBot, sizeof(gcsLayerBot), rowsHash);
    if (rowsHash != sPrevP1RowsHash) {
      sPrevP1RowsHash = rowsHash;
      auto drawLayerCard = [&](int ly, const char* depTag, uint16_t pillCol, const WaterLayerSample& lr) {
        tft.setTextPadding(0);
        tft.fillRoundRect(7, ly, 32, 14, 2, pillCol);
        tft.setTextColor(C_BLACK, pillCol);
        tft.drawString(depTag, 10, ly + 3, 1);

        tft.setTextPadding(144);
        if (lr.valid) {
          tft.setTextColor(pillCol, C_PANEL_BG);
          snprintf(buf, sizeof(buf), "%.2f %3.0f %3.0f %.0fC %.1f",
                   lr.ph, lr.tds, lr.ntu, lr.temp, lr.doMgL);
        } else {
          tft.setTextColor(C_SLATE, C_PANEL_BG);
          snprintf(buf, sizeof(buf), "CHO DO TANG %s", depTag);
        }
        tft.drawString(buf, 43, ly + 3, 1);
      };
      drawLayerCard(175, "0.3m", C_AQUA,  gcsLayerSurf);
      drawLayerCard(195, "1.0m", C_MINT,  gcsLayerMid);
      drawLayerCard(215, "1.8m", C_AMBER, gcsLayerBot);
    }

    // Bieu do cot doc so sanh 3 tang nhiet do (AMBER) & DO (MINT) (dirty-checked)
    if (rowsHash != sPrevP1ChartHash) {
      sPrevP1ChartHash = rowsHash;
      tft.setTextPadding(0);
      tft.fillRect(192, 174, 41, 55, C_ABYSS_BG);
      tft.drawRect(192, 174, 41, 55, C_BORDER_SUB);
      const WaterLayerSample* layers[3] = {&gcsLayerSurf, &gcsLayerMid, &gcsLayerBot};
      const char* lTags[3] = {"M", "G", "D"};
      for (int i = 0; i < 3; i++) {
        int gx = 195 + i * 13;
        if (layers[i]->valid) {
          int hT = constrain((int)(((layers[i]->temp - 15.0f) / 25.0f) * 38.0f), 2, 38);
          int hD = constrain((int)((layers[i]->doMgL / 12.0f) * 38.0f), 2, 38);
          tft.fillRect(gx,     215 - hT, 4, hT, C_AMBER);
          tft.fillRect(gx + 5, 215 - hD, 4, hD, C_MINT);
        } else {
          tft.fillRect(gx,     213, 4, 2, C_BORDER_SUB);
          tft.fillRect(gx + 5, 213, 4, 2, C_BORDER_SUB);
        }
        tft.setTextColor(C_SLATE, C_ABYSS_BG);
        tft.drawString(lTags[i], gx + 2, 218, 1);
      }
    }

    // Banner canh bao di thuong phan tang nuoc (dirty-checked + compact rank code fitting 216px)
    StratificationDiag strat = evaluateStratificationProfile(gcsLayerSurf, gcsLayerMid, gcsLayerBot);
    uint8_t qCodeP1 = s3Online ? calcQcvn08Grade(uPH, uDO, uNTU, uTDS) : QCVN_UNRANKED;
    uint32_t bnrTuple[6] = {
      rowsHash, (uint32_t)s3Online, (uint32_t)uAutoStage, (uint32_t)qCodeP1,
      (uint32_t)strat.valid,
      (uint32_t)((strat.thermalInversion ? 1 : 0) | (strat.benthicHypoxia ? 2 : 0))
    };
    uint32_t bannerHash = fnv1aBytes(bnrTuple, sizeof(bnrTuple));
    if (bannerHash != sPrevP1BannerHash) {
      sPrevP1BannerHash = bannerHash;
      uint16_t stBg = C_TAB_IDLE, stFg = C_SLATE;
      if (!strat.valid) {
        snprintf(buf, sizeof(buf), "TT:%s | CHO 3T (%s)",
                 s3Online ? getAutoStageShortText(uAutoStage) : "OFF", getQcvn08RankCode(qCodeP1));
      } else if (strat.thermalInversion && strat.benthicHypoxia) {
        stBg = C_CORAL; stFg = C_BLACK;
        snprintf(buf, sizeof(buf), "DAO TANG NHIET! DAY THIEU OXY!");
      } else if (strat.thermalInversion) {
        stBg = C_CORAL; stFg = C_BLACK;
        snprintf(buf, sizeof(buf), "DAO TANG NHIET! dT=%+.1fC", strat.deltaTempBotSurf);
      } else if (strat.benthicHypoxia) {
        stBg = C_AMBER; stFg = C_BLACK;
        snprintf(buf, sizeof(buf), "DAY THIEU OXY! DO:%.1fmg/L", gcsLayerBot.doMgL);
      } else {
        stBg = C_MINT; stFg = C_BLACK;
        snprintf(buf, sizeof(buf), "PHAN TANG ON DINH dT:%+.1fC", strat.deltaTempBotSurf);
      }
      tft.fillRoundRect(7, 238, 226, 15, 2, stBg);
      if (!strat.valid) tft.drawRoundRect(7, 238, 226, 15, 2, C_BORDER_SUB);
      tft.setTextPadding(216);
      tft.setTextColor(stFg, stBg);
      tft.drawString(buf, 11, 241, 1);
    }

    tft.setTextPadding(0);
  } else if (currentPage == 2) {
    // =====================================================================
    // TRANG 3/8: MA TRAN 16 LINH KIEN + LORA ADR + VSPI BENCH + STRAPPING
    // =====================================================================
    bool okDIST  = s3Online && ((uHwHealth & HW_OK_DIST)  != 0);
    bool okSOLAR = s3Online && ((uHwHealth & HW_OK_SOLAR) != 0);
    bool okBOOST = s3Online && ((uHwHealth & HW_OK_BOOST) != 0);
    bool okDHT   = s3Online && (((uHwHealth & HW_OK_DHT11) != 0) || uDhtOk);
    bool okLIDAR = s3Online && (((uHwHealth & HW_OK_LIDAR) != 0) || (uLidarHz > 0.2f));
    bool okSR04  = s3Online && uHcsr04Ok;
    uint16_t adfUi = s3Online ? (uint16_t)uAdcFault : 0U;

    uint32_t hwTuple[16] = {
      (uint32_t)s3Online, s3Online ? (uint32_t)uHwHealth : 0U, (uint32_t)adfUi,
      (uint32_t)(okDS ? lroundf(uTemp * 10.0f) : -1),
      (uint32_t)(okPH ? lroundf(uPH * 100.0f) : -1),
      (uint32_t)(okTDS ? lroundf(uTDS) : -1),
      (uint32_t)(okNTU ? lroundf(uNTU) : -1),
      (uint32_t)(okACS ? lroundf(uAmp * 100.0f) : -1),
      (uint32_t)(okBAT ? lroundf(uBat * 100.0f) : -1),
      (uint32_t)(okGY ? lroundf(uHeading) : -1) | ((uint32_t)(okGPS ? uSats : 0) << 16),
      (uint32_t)(okSOLAR ? lroundf(uSolarW * 10.0f) : -1) ^ ((uint32_t)(okBOOST ? lroundf(uBoostV * 10.0f) : -1) << 16),
      (uint32_t)(okLIDAR ? lroundf(uLidarHz * 10.0f) : -1) ^ ((uint32_t)(okDIST ? lroundf(uDistFrontCm > 1.0f ? uDistFrontCm : uDistCm) : -1) << 16),
      (uint32_t)(okDHT ? (lroundf(uAirTemp) + lroundf(uAirHum) * 100) : -1),
      (uint32_t)(okSR04 ? lroundf(uHcsr04Cm) : -1),
      (uint32_t)(((s3Online || rxPacketCount > 0) ? (uRSSI + 500) : 0) | ((uint32_t)(rxPacketCount > 0) << 15)),
      (uint32_t)((okLORA ? 1U : 0U) | ((uint32_t)okMPU << 1) | ((uint32_t)okDHT << 2) | ((uint32_t)okLIDAR << 3) | ((uint32_t)okSR04 << 4))
    };
    uint32_t hwHash = fnv1aBytes(hwTuple, sizeof(hwTuple));
    if (hwHash != sPrevP2HwHash) {
      sPrevP2HwHash = hwHash;
      auto drawHwBadge = [&](int x, int y, const char* txt, bool ok, uint16_t bitMask) {
        bool sat = (adfUi & bitMask) != 0;
        uint16_t dotCol = ok ? C_MINT : (sat ? C_AMBER : C_CORAL);
        tft.fillCircle(x + 3, y + 3, 3, dotCol);
        tft.setTextPadding(99);
        tft.setTextColor(ok ? C_WHITE : (sat ? C_AMBER : C_SLATE), C_PANEL_BG);
        tft.drawString(txt, x + 9, y, 1);
      };

      char c1[24], c2[24];
      if (okDS) snprintf(c1, sizeof(c1), "1.DS:%.1fC", uTemp); else strcpy(c1, "1.DS:--");
      if (okGY) snprintf(c2, sizeof(c2), "8.GY:%dd", (int)uHeading); else strcpy(c2, "8.GY:--");
      drawHwBadge(7, 54, c1, okDS, HW_OK_DS18B20);   drawHwBadge(124, 54, c2, okGY, HW_OK_GY271);

      if (okPH) snprintf(c1, sizeof(c1), "2.pH:%.2f", uPH); else strcpy(c1, "2.pH:--");
      if (s3Online || rxPacketCount > 0) snprintf(c2, sizeof(c2), "9.RF:%ddB", uRSSI);
      else                               strcpy(c2, "9.RF:--");
      drawHwBadge(7, 66, c1, okPH, HW_OK_PH);        drawHwBadge(124, 66, c2, okLORA, HW_OK_LORA);

      if (okTDS) snprintf(c1, sizeof(c1), "3.TDS:%.0f", uTDS); else strcpy(c1, "3.TDS:--");
      snprintf(c2, sizeof(c2), "10.4G:%s", okSIM ? "OK" : "OFF");
      drawHwBadge(7, 78, c1, okTDS, HW_OK_TDS);      drawHwBadge(124, 78, c2, okSIM, HW_OK_SIM4G);

      if (okNTU) snprintf(c1, sizeof(c1), "4.NTU:%.0f", uNTU); else strcpy(c1, "4.NTU:--");
      if (okGPS) snprintf(c2, sizeof(c2), "11.GPS:%uSV", uSats); else strcpy(c2, "11.GPS:--");
      drawHwBadge(7, 90, c1, okNTU, HW_OK_NTU);      drawHwBadge(124, 90, c2, okGPS, HW_OK_GPS);

      if (okACS) snprintf(c1, sizeof(c1), "5.ACS:%.2fA", uAmp); else strcpy(c1, "5.ACS:--");
      float frontCm = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;
      if (okDIST && frontCm > 0.5f) {
        if (okSR04 && uHcsr04Cm > 0.5f) snprintf(c2, sizeof(c2), "12.SN:%.0f/%.0f", frontCm, uHcsr04Cm);
        else                            snprintf(c2, sizeof(c2), "12.SN:%.0f/--", frontCm);
      } else if (okSR04 && uHcsr04Cm > 0.5f) {
        snprintf(c2, sizeof(c2), "12.SN:--/%.0f", uHcsr04Cm);
      } else {
        strcpy(c2, "12.SN:--");
      }
      drawHwBadge(7, 102, c1, okACS, HW_OK_ACS712);  drawHwBadge(124, 102, c2, okDIST || okSR04, HW_OK_DIST);

      if (okBAT) snprintf(c1, sizeof(c1), "6.Pin:%.2fV", uBat); else strcpy(c1, "6.Pin:--");
      if (okSOLAR) snprintf(c2, sizeof(c2), "13.SOL:%.1fW", uSolarW); else strcpy(c2, "13.SOL:--");
      drawHwBadge(7, 114, c1, okBAT, HW_OK_BAT3S);   drawHwBadge(124, 114, c2, okSOLAR, HW_OK_SOLAR);

      if (okMPU) snprintf(c1, sizeof(c1), "7.MPU:%.1fd", max(fabsf(uRoll), fabsf(uPitch))); else strcpy(c1, "7.MPU:--");
      if (okBOOST) snprintf(c2, sizeof(c2), "14.BST:%.1fV", uBoostV); else strcpy(c2, "14.BST:--");
      drawHwBadge(7, 126, c1, okMPU, HW_OK_MPU6050); drawHwBadge(124, 126, c2, okBOOST, HW_OK_BOOST);

      if (okDHT) snprintf(c1, sizeof(c1), "15.DHT:%.0fC%.0f%%", uAirTemp, uAirHum); else strcpy(c1, "15.DHT:--");
      if (okLIDAR) snprintf(c2, sizeof(c2), "16.LDR:%.1fHz", uLidarHz); else strcpy(c2, "16.LDR:--");
      drawHwBadge(7, 138, c1, okDHT, HW_OK_DHT11);   drawHwBadge(124, 138, c2, okLIDAR, HW_OK_LIDAR);
    }

    uint32_t triHash = ((uint32_t)gcsActiveLinkTier) | ((uint32_t)gcsLoraProfile << 4) | ((uint32_t)gcsSim4gTurboRequested << 8);
    if (triHash != sPrevP2TriHash) {
      sPrevP2TriHash = triHash;
      tft.setTextPadding(0);
      drawTriLinkBar(8, 176);
    }

    bool hasRfData = (rxPacketCount > 0) && s3Online;
    int rssiPct = hasRfData ? constrain(((uRSSI + 120) * 100) / 65, 0, 100) : 0;
    float pktTotal = (float)(rxPacketCount + gcsPktDropCount);
    float lossPct  = (pktTotal > 0.0f) ? (100.0f * (float)gcsPktDropCount / pktTotal) : 0.0f;
    uint32_t rfTuple[5] = {
      (uint32_t)gcsLoraReady, (uint32_t)hasRfData, (uint32_t)okSIM,
      hasRfData ? (uint32_t)((uRSSI + 200) * 100 + (int)lroundf(isfinite(uSNR) ? uSNR : 0.0f)) : 0xFFFFFFFFUL,
      (uint32_t)lroundf(lossPct * 10.0f)
    };
    uint32_t rfHash = fnv1aBytes(rfTuple, sizeof(rfTuple));
    if (rfHash != sPrevP2RfHash) {
      sPrevP2RfHash = rfHash;
      tft.setTextPadding(0);
      uint16_t rfCol = !gcsLoraReady ? C_CORAL : (!hasRfData ? C_SLATE : ((rssiPct >= 55) ? C_MINT : ((rssiPct >= 25) ? C_AMBER : C_CORAL)));
      tft.fillRect(8, 191, 34, 8, C_LED_OFF);
      tft.drawRect(8, 191, 34, 8, C_BORDER_SUB);
      int rfFill = (rssiPct * 32) / 100;
      if (gcsLoraReady && hasRfData && rfFill > 0) tft.fillRect(9, 192, rfFill, 6, rfCol);

      tft.setTextPadding(46);
      tft.setTextColor(rfCol, C_PANEL_BG);
      if (hasRfData) snprintf(buf, sizeof(buf), "%d/%.0f", uRSSI, isfinite(uSNR) ? uSNR : 0.0f);
      else           strcpy(buf, "--/--");
      tft.drawString(buf, 44, 191, 1);

      tft.setTextPadding(0);
      uint16_t hpBg = gcsLoraReady ? C_MINT : C_CORAL;
      tft.fillRoundRect(93, 190, 33, 10, 2, hpBg);
      tft.setTextColor(C_BLACK, hpBg);
      tft.drawString(gcsLoraReady ? "RF:OK" : "NO-RF", 95, 191, 1);

      uint16_t lteBg = okSIM ? C_MINT : C_TAB_IDLE;
      tft.fillRoundRect(129, 190, 34, 10, 2, lteBg);
      if (!okSIM) tft.drawRoundRect(129, 190, 34, 10, 2, C_BORDER_SUB);
      tft.setTextColor(okSIM ? C_BLACK : C_SLATE, lteBg);
      tft.drawString(okSIM ? "4G:ON" : "4G:OF", 131, 191, 1);

      tft.setTextPadding(64);
      tft.setTextColor((lossPct >= 5.0f) ? C_CORAL : C_AQUA, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "Loss:%.1f%%", lossPct);
      tft.drawString(buf, 166, 191, 1);
    }

    uint32_t lSrvOkCnt;
    portENTER_CRITICAL(&gcsDataMux);
    lSrvOkCnt = srvPushOkCnt;
    portEXIT_CRITICAL(&gcsDataMux);

    uint32_t infoTuple[4] = {
      (uint32_t)gcsTftDrawLastMs, (uint32_t)gcsBootStrapMask,
      (uint32_t)gcsLoraProfile, lSrvOkCnt
    };
    uint32_t infoHash = fnv1aBytes(infoTuple, sizeof(infoTuple));
    if (infoHash != sPrevP2InfoHash) {
      sPrevP2InfoHash = infoHash;
      LoraProfileDef lpCur = getLoraProfileDef(gcsLoraProfile);
      tft.setTextPadding(224);
      tft.setTextColor(C_WHITE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "VSPI:%lums STRAP:%02X P%u/%luk SRV:%lu",
               (unsigned long)gcsTftDrawLastMs, (unsigned int)gcsBootStrapMask,
               (unsigned int)gcsLoraProfile, (unsigned long)(lpCur.bwHz / 1000UL),
               (unsigned long)lSrvOkCnt);
      tft.drawString(buf, 8, 203, 1);
    }

    // 4-line rolling gcsSysLog Console (Y = 214..254, dirty-checked via logHash)
    char logSnap[4][42];
    portENTER_CRITICAL(&gcsDataMux);
    memcpy(logSnap, gcsSysLog, sizeof(logSnap));
    portEXIT_CRITICAL(&gcsDataMux);
    uint32_t logHash = fnv1aBytes(logSnap, sizeof(logSnap));
    if (logHash != sPrevP2LogHash) {
      sPrevP2LogHash = logHash;
      tft.setTextPadding(0);
      tft.fillRect(7, 214, 226, 40, C_ABYSS_BG);
      tft.drawRect(7, 214, 226, 40, C_BORDER_SUB);
      for (int li = 0; li < 4; li++) {
        int ly = 217 + li * 9;
        if (logSnap[li][0] == '\0') {
          tft.setTextColor(C_BORDER_SUB, C_ABYSS_BG);
          tft.drawString((li == 0) ? "[LOG] San sang giam sat he thong" : "-", 10, ly, 1);
        } else {
          bool isErr = (strstr(logSnap[li], "ERR") != nullptr || strstr(logSnap[li], "FAIL") != nullptr ||
                        strstr(logSnap[li], "E-STOP") != nullptr || strstr(logSnap[li], "NGUY") != nullptr ||
                        strstr(logSnap[li], "ALERT") != nullptr);
          bool isOk  = (strstr(logSnap[li], "HotPlug") != nullptr || strstr(logSnap[li], "WIFI") != nullptr);
          tft.setTextColor(isErr ? C_CORAL : (isOk ? C_MINT : C_SLATE), C_ABYSS_BG);
          char lineClip[38];
          copyStringSafe(lineClip, sizeof(lineClip), logSnap[li]);
          tft.drawString(lineClip, 10, ly, 1);
        }
      }
    }
    tft.setTextPadding(0);
  } else if (currentPage == 3) {
    // =====================================================================
    // TRANG 4/8: BAN DO 3D LONG HO & DONG CO KEP L298N
    // =====================================================================
    draw3DWaterMapTFT(mPWM, rAng);
  } else if (currentPage == 4) {
    // =====================================================================
    // TRANG 5/8: RADAR LA BAN 360d + LIDAR & 3x JSN-SR04T
    // =====================================================================
    drawRadarAutopilotTFT();
  } else if (currentPage == 5) {
    // =====================================================================
    // TRANG 6/8: TOAN BO THONG SO BO MACH ESP32-S3 & WIFI COCKPIT
    // =====================================================================
    bool hasExtBoard = s3Online && (uS3HeapKb > 0);
    bool s3Ota = hasExtBoard && ((uS3BoardFlags & USV_BFLAG_WIFI_OTA_ON) != 0);
    bool s3Ads = hasExtBoard && ((uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE) != 0);
    bool s3Eco = hasExtBoard ? ((uS3BoardFlags & USV_BFLAG_SOLAR_ECO) != 0) : gcsSolarEcoRequested;
    bool staOk = (WiFi.status() == WL_CONNECTED);
    const int bPinsShow[4] = {BTN1_PAGE_OK, BTN2_AUTO_WINCH, BTN3_RTH_ANCHOR, BTN4_ESTOP_OBS};
    uint8_t btnDownMask = 0;
    for (int i = 0; i < 4; i++) {
      if (btnHwSafe[i] && (digitalRead(bPinsShow[i]) == LOW)) btnDownMask |= (1U << i);
    }

    // Block 1 (ADC): Y = 54..85
    uint32_t p5AdcTuple[9] = {
      (uint32_t)s3Online, (uint32_t)uPhMv, (uint32_t)uTdsMv, (uint32_t)uNtuMv, (uint32_t)uAcsMv,
      (uint32_t)uBatMv, (uint32_t)uAdcFault, (uint32_t)s3Ads, (uint32_t)uPhSlopePct
    };
    uint32_t p5AdcHash = fnv1aBytes(p5AdcTuple, sizeof(p5AdcTuple));
    if (p5AdcHash != sPrevP5AdcHash) {
      sPrevP5AdcHash = p5AdcHash;
      tft.setTextPadding(224);
      tft.setTextColor(s3Online ? C_WHITE : C_SLATE, C_PANEL_BG);
      if (s3Online) {
        snprintf(buf, sizeof(buf), "pH(G7):%4umV  | TDS(G4):%4umV", (unsigned)uPhMv, (unsigned)uTdsMv);
        tft.drawString(buf, 8, 54, 1);
        snprintf(buf, sizeof(buf), "NTU(G5):%4umV | ACS(G8):%4umV", (unsigned)uNtuMv, (unsigned)uAcsMv);
        tft.drawString(buf, 8, 65, 1);
        tft.setTextColor(uAdcFault ? C_CORAL : C_AQUA, C_PANEL_BG);
        snprintf(buf, sizeof(buf), "Pin:%4umV %s Slp:%u%% F:%02X",
                 (unsigned)uBatMv, (s3Ads ? "ADS16" : "ADC12"),
                 (unsigned)uPhSlopePct, uAdcFault);
        tft.drawString(buf, 8, 76, 1);
      } else {
        tft.drawString("pH(G7):  --mV | TDS(G4):  --mV", 8, 54, 1);
        tft.drawString("NTU(G5): --mV | ACS(G8):  --mV", 8, 65, 1);
        tft.drawString("Pin:  --mV | MAT KET NOI PHAO S3", 8, 76, 1);
      }
    }

    // Block 2: He thong nang luong & PowerState + mini bars (Y = 107..138)
    uint32_t p5PwrTuple[9] = {
      (uint32_t)s3Online, (uint32_t)okBAT, (uint32_t)uPowerState,
      (uint32_t)(s3Online ? lroundf(uBat * 100.0f) : -1),
      (uint32_t)uBatCellsCfg,
      (uint32_t)(s3Online ? lroundf(uSignedAmp * 10.0f) : -1),
      (uint32_t)(s3Online ? lroundf(uSolarW * 10.0f) : -1),
      (uint32_t)(s3Online ? lroundf(uPowerWatt * 10.0f) : -1),
      (uint32_t)(lroundf(uEnergyWh * 10.0f) ^ ((s3Online ? lroundf(uBoostV * 10.0f) : -1) << 16))
    };
    uint32_t p5PwrHash = fnv1aBytes(p5PwrTuple, sizeof(p5PwrTuple));
    if (p5PwrHash != sPrevP5PwrHash) {
      sPrevP5PwrHash = p5PwrHash;
      static const char* PWR_TXT[8] = {"BINH_THG", "SAC_SOLAR", "SOL_DAY", "BOOST_ON", "SOL_ECO", "RTH_PIN", "CAT_T3", "NE_CAN"};
      const char* pTxt = !s3Online ? "OFFLINE" : ((uPowerState < 8) ? PWR_TXT[uPowerState] : "N/A");
      int cells = calcBatteryCellCount(uBat, uBatCellsCfg);
      int bPct  = okBAT ? calcBattery3SPercent(uBat, uBatCellsCfg) : 0;
      float dAmp = (uSignedAmp < -0.15f) ? uSignedAmp : uAmp;
      auto drawMiniGauge = [&](int gx, int gy, int gw, int pctFill, uint16_t fillCol) {
        int clamped = constrain(pctFill, 0, 100);
        int fw = (clamped * (gw - 2)) / 100;
        tft.fillRect(gx, gy, gw, 6, C_LED_OFF);
        tft.drawRect(gx, gy, gw, 6, C_BORDER_SUB);
        if (fw > 0) tft.fillRect(gx + 1, gy + 1, fw, 4, fillCol);
      };
      tft.setTextPadding(170);
      tft.setTextColor(s3Online ? C_WHITE : C_SLATE, C_PANEL_BG);
      if (okBAT) snprintf(buf, sizeof(buf), "Pin:%.2fV %d%%(%dS) %+.1fA", uBat, bPct, cells, dAmp);
      else       strcpy(buf, s3Online ? "Pin:--.-V THIEU" : "Pin:--.-V --%");
      tft.drawString(buf, 8, 107, 1);
      drawMiniGauge(182, 108, 50, bPct, okBAT ? ((bPct >= 50) ? C_MINT : ((bPct >= 20) ? C_AMBER : C_CORAL)) : C_SLATE);

      float netW = s3Online ? (uSolarW - uPowerWatt) : 0.0f;
      tft.setTextColor(s3Online ? ((netW >= 0.0f) ? C_MINT : C_AQUA) : C_SLATE, C_PANEL_BG);
      if (s3Online) snprintf(buf, sizeof(buf), "Tai:%.1f Sol:%.1f %+.1fW", uPowerWatt, uSolarW, netW);
      else          strcpy(buf, "Tai:-- Sol:-- Net:--");
      tft.drawString(buf, 8, 118, 1);
      drawMiniGauge(182, 119, 50, s3Online ? (int)roundf((uSolarW / 20.0f) * 100.0f) : 0, C_AMBER);

      tft.setTextPadding(224);
      tft.setTextColor(s3Online ? C_AMBER : C_SLATE, C_PANEL_BG);
      if (s3Online) snprintf(buf, sizeof(buf), "Bst:%.1fV %.1fWh | %s", uBoostV, uEnergyWh, pTxt);
      else          snprintf(buf, sizeof(buf), "Bst:--V %.1fWh | %s", uEnergyWh, pTxt);
      tft.drawString(buf, 8, 129, 1);
    }

    // Block 3: Bo xu ly kep & HW (Y = 160..179)
    uint32_t p5LinkTuple[8] = {
      (uint32_t)s3Online, (uint32_t)uS3HeapKb,
      (uint32_t)(((uint32_t)uCtBits << 16) | ((uint32_t)s3Ota << 8) | (uint32_t)s3Ads),
      (uint32_t)lroundf(uS3ChipTemp * 10.0f), (uint32_t)lroundf(uThermalMaxC * 10.0f),
      (uint32_t)uHwHealth, (uint32_t)((uHullCondWarn ? 1U : 0U) | ((uint32_t)uDhtOk << 1) | ((uint32_t)uHcsr04Ok << 2)),
      (uint32_t)(uHcsr04Ok ? lroundf(uHcsr04Cm) : 0)
    };
    uint32_t p5LinkHash = fnv1aBytes(p5LinkTuple, sizeof(p5LinkTuple));
    if (p5LinkHash != sPrevP5LinkHash) {
      sPrevP5LinkHash = p5LinkHash;
      auto drawMiniGauge2 = [&](int gx, int gy, int gw, int pctFill, uint16_t fillCol) {
        int clamped = constrain(pctFill, 0, 100);
        int fw = (clamped * (gw - 2)) / 100;
        tft.fillRect(gx, gy, gw, 6, C_LED_OFF);
        tft.drawRect(gx, gy, gw, 6, C_BORDER_SUB);
        if (fw > 0) tft.fillRect(gx + 1, gy + 1, fw, 4, fillCol);
      };
      tft.setTextPadding(170);
      tft.setTextColor(s3Online ? C_WHITE : C_SLATE, C_PANEL_BG);
      if (!s3Online) {
        strcpy(buf, "S3:--C --K OTA:-- ADS:--");
      } else if ((uCtBits & 0x08) || uThermalMaxC > 1.0f) {
        snprintf(buf, sizeof(buf), "S3:%.0fC Th:%.1fC %uK OTA:%s",
                 uS3ChipTemp, uThermalMaxC, (unsigned)uS3HeapKb, s3Ota ? "ON" : "OF");
      } else {
        snprintf(buf, sizeof(buf), "S3:%.0fC %uK OTA:%s ADS:%s",
                 uS3ChipTemp, (unsigned)uS3HeapKb, s3Ota ? "ON" : "OF", s3Ads ? "16" : "12");
      }
      tft.drawString(buf, 8, 160, 1);
      drawMiniGauge2(182, 161, 50, s3Online ? (int)roundf((uS3HeapKb / 240.0f) * 100.0f) : 0, C_AQUA);

      tft.setTextPadding(224);
      tft.setTextColor((s3Online && uHullCondWarn) ? C_CORAL : (s3Online ? C_MINT : C_SLATE), C_PANEL_BG);
      if (s3Online) {
        snprintf(buf, sizeof(buf), "HW:%d/%d %s DHT:%s SR04:%.0f",
                 countConnectedHwBits(uHwHealth), HW_TOTAL_COMPONENTS,
                 uHullCondWarn ? "NGUNG_TU!" : "KHOANG:KHO",
                 uDhtOk ? "OK" : "--", uHcsr04Ok ? uHcsr04Cm : 0.0f);
      } else {
        snprintf(buf, sizeof(buf), "HW:0/%d CHO KET NOI PHAO", HW_TOTAL_COMPONENTS);
      }
      tft.drawString(buf, 8, 171, 1);
    }

    // Block 3c (RX line): Y = 182
    uint32_t p5RxTuple[4] = {(uint32_t)staOk, (uint32_t)WiFi.localIP(), (uint32_t)rxPacketCount, (uint32_t)s3Eco};
    uint32_t p5RxHash = fnv1aBytes(p5RxTuple, sizeof(p5RxTuple));
    if (p5RxHash != sPrevP5RxHash) {
      sPrevP5RxHash = p5RxHash;
      tft.setTextPadding(224);
      tft.setTextColor(C_AQUA, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "%s/cockpit RX:%lu E:%s",
               staOk ? WiFi.localIP().toString().c_str() : "192.168.4.1",
               (unsigned long)rxPacketCount, s3Eco ? "1" : "0");
      tft.drawString(buf, 8, 182, 1);
    }

    // Block 4: 1 Joystick (G34/35/27) & 4 Nut bam duy nhat (G32/33/25/26) (Y = 211..254)
    uint8_t hwSafeMask = 0;
    for (int i = 0; i < 4; i++) {
      if (btnHwSafe[i]) hwSafeMask |= (1U << i);
    }
    uint32_t p5CtrlTuple[4] = {
      (uint32_t)(lroundf(joyCurVyMv / 20.0f) * 1000L + lroundf(joyCurVxMv / 20.0f)),
      (uint32_t)btnDownMask | ((uint32_t)joy1SwSafe << 8) | ((uint32_t)hwSafeMask << 16),
      (uint32_t)gcsBootStrapMask, 0x5A5AUL
    };
    uint32_t p5CtrlHash = fnv1aBytes(p5CtrlTuple, sizeof(p5CtrlTuple));
    if (p5CtrlHash != sPrevP5CtrlHash) {
      sPrevP5CtrlHash = p5CtrlHash;
      tft.setTextPadding(224);
      tft.setTextColor(C_WHITE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "J1Y:%.0f X:%.0f JSW:%s ST:0x%02X",
               joyCurVyMv, joyCurVxMv,
               joy1SwSafe ? "OK" : "OFF", (unsigned int)gcsBootStrapMask);
      tft.drawString(buf, 8, 211, 1);

      tft.setTextPadding(0);
      const char* bShortDesc[4] = {"TRG/OK", "3T/HM", "RTH/NE", "ESTOP"};
      for (int i = 0; i < 4; i++) {
        int col = i % 2;
        int row = i / 2;
        int bx = 8 + col * 114;
        int by = 223 + row * 15;
        bool down = (btnDownMask & (1U << i)) != 0;
        uint16_t bg = !btnHwSafe[i] ? C_CORAL : (down ? C_MINT : C_HDR_BG);
        uint16_t bd = !btnHwSafe[i] ? C_CORAL : (down ? C_WHITE : C_AQUA);
        tft.fillRoundRect(bx, by, 110, 12, 2, bg);
        tft.drawRoundRect(bx, by, 110, 12, 2, bd);
        tft.setTextColor(down ? C_BLACK : (btnHwSafe[i] ? C_AQUA : C_WHITE), bg);
        char bl[20];
        snprintf(bl, sizeof(bl), "B%d:G%d %s", i + 1, bPinsShow[i], bShortDesc[i]);
        tft.drawString(bl, bx + 5, by + 2, 1);
      }
    }
    tft.setTextPadding(0);
  } else if (currentPage == 6) {
    // =====================================================================
    // TRANG 7/8: MENU DIEU KHIEN NHANH TOAN BO TINH NANG
    // =====================================================================
    drawMenuPageTFT();
  } else {
    // =====================================================================
    // TRANG 8/8: ESP32-CAM LIVE BGR565 + EDGE VISION AI + TOC DO RADA
    // =====================================================================
    drawCamAiPageTFT();
  }
  unsigned long drawMs = millis() - tDrawStartMs;
  gcsTftDrawLastMs = drawMs;
  if (drawMs > gcsTftDrawMaxMs) gcsTftDrawMaxMs = drawMs;
  deselectTFT();
}
