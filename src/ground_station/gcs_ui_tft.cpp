#include "gcs_config.h"

// =========================================================================
// 5. ABYSSAL NAVAL INSTRUMENT TFT UI (240x320 ZERO-FLICKER + 7 TRANG)
// =========================================================================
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
  tft.fillRoundRect(x, y, w, h, 3, C_PANEL_BG);
  tft.drawRoundRect(x, y, w, h, 3, C_BORDER_SUB);
  // Goc ky thuat L-bracket tao cam giac thiet bi hang hai
  tft.drawFastHLine(x, y, 6, accent);
  tft.drawFastVLine(x, y, 6, accent);
  tft.drawFastHLine(x + w - 6, y, 6, accent);
  tft.drawFastVLine(x + w - 1, y, 6, accent);
  tft.drawFastHLine(x, y + h - 1, 6, accent);
  tft.drawFastVLine(x, y + h - 6, 6, accent);
  tft.drawFastHLine(x + w - 6, y + h - 1, 6, accent);
  tft.drawFastVLine(x + w - 1, y + h - 6, 6, accent);
  if (title && title[0] != '\0') {
    tft.fillRect(x + 5, y + 4, 2, 6, accent);
    tft.setTextColor(titleCol, C_PANEL_BG);
    tft.drawString(title, x + 9, y + 3, 1);
  }
}

void drawStaticShell() {
  selectTFT();
  tft.fillScreen(C_ABYSS_BG);
  tft.setTextPadding(0);

  // Header nen hai tham & vach nhan (Y = 0..34)
  tft.fillRect(0, 0, 240, 34, C_HDR_BG);
  tft.drawFastHLine(0, 19, 240, C_BORDER_SUB);
  tft.drawFastHLine(0, 34, 240, C_AQUA);

  // Footer Unified Glass Cockpit (Y = 238..318, H = 80)
  drawNavalCard(3, 238, 234, 80, C_AQUA);
  tft.drawFastHLine(8, 263, 224, C_BORDER_SUB);
  tft.drawFastHLine(8, 288, 224, C_BORDER_SUB);
}

void drawStaticScreenPage0() {
  drawStaticShell();

  // Upper Deck: Chan troi & Toi / WQI / LiDAR-JSN (Y = 36..132, H = 96)
  drawNavalCard(3, 36, 115, 96, C_AQUA, "CHAN TROI & MUI", C_AQUA);
  drawNavalCard(122, 36, 115, 96, C_MINT, "TOI/WQI/LD-JSN", C_MINT);

  // Middle Water Matrix Grid: 4 O chi so nuoc (Y = 136..234, H = 98)
  drawNavalCard(3,   136, 115, 47, C_MINT,  "1. DO pH / DO", C_MINT);
  drawNavalCard(122, 136, 115, 47, C_AQUA,  "2. KHOANG TDS/EC", C_AQUA);
  drawNavalCard(3,   187, 115, 47, C_AMBER, "3. DUC NTU / RTCA", C_AMBER);
  drawNavalCard(122, 187, 115, 47, C_YELLOW,"4. NHIET NUOC/MCU", C_YELLOW);
}

void drawStaticScreenPage1() {
  drawStaticShell();

  drawNavalCard(3, 36, 234, 96, C_AQUA, "1. DO THI: pH(MINT) & NHIET(AQUA)", C_AQUA);
  drawNavalCard(3, 136, 234, 98, C_MINT, "2. HO SO 3 TANG (0.3m - 1.0m - 1.8m)", C_MINT);
  tft.setTextColor(C_AMBER, C_PANEL_BG);
  tft.drawString("TANG    pH   TDS  NTU  T   DO   | 3T", 8, 150, 1);
  tft.drawFastHLine(7, 160, 226, C_BORDER_SUB);

  graphNeedsRedraw = true;
}

void drawStaticScreenPage2() {
  drawStaticShell();

  drawNavalCard(3, 36, 234, 110, C_MINT, "1. MA TRAN 14 LINH KIEN PHAO USV", C_MINT);
  tft.drawFastVLine(120, 48, 95, C_BORDER_SUB);

  drawNavalCard(3, 150, 234, 84, C_AQUA, "2. TRI-LINK, RF/4G & SYSTEM LOG", C_AQUA);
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
  drawStaticShell();
  drawNavalCard(3, 36, 234, 198, C_AQUA, "4. 3D LONG HO, DONG CO KEP & LIDAR", C_AQUA);
}

void drawStaticScreenPage4() {
  drawStaticShell();
  drawNavalCard(3, 36, 234, 198, C_AQUA, "5. RADAR 360d: LIDAR & 3x JSN-SR04T", C_AQUA);
}

void drawStaticScreenPage5() {
  drawStaticShell();

  drawNavalCard(3, 36,  234, 48, C_AQUA,   "1. DIEN AP CHAN ADC PHAO S3 (mV)", C_AQUA);
  drawNavalCard(3, 86,  234, 48, C_AMBER,  "2. NANG LUONG PIN / INA219 / WH", C_AMBER);
  drawNavalCard(3, 136, 234, 46, C_MINT,   "3. DUAL-MCU & WIFI COCKPIT LINK", C_MINT);
  drawNavalCard(3, 184, 234, 50, C_BORDER_SUB, "4. JOYSTICK, 11 NUT & STRAP", C_SLATE);
}

void drawStaticScreenPage6() {
  drawStaticShell();
  drawNavalCard(3, 36, 234, 198, C_AQUA, "7. MENU DIEU KHIEN NHANH (20 LENH)", C_AQUA);
}

void drawCurrentStaticPage() {
  if (currentPage == 0)      drawStaticScreenPage0();
  else if (currentPage == 1) drawStaticScreenPage1();
  else if (currentPage == 2) drawStaticScreenPage2();
  else if (currentPage == 3) drawStaticScreenPage3();
  else if (currentPage == 4) drawStaticScreenPage4();
  else if (currentPage == 5) drawStaticScreenPage5();
  else                       drawStaticScreenPage6();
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

void draw3DWaterMapTFT(int mPWM, int rAng) {
  selectTFT();

  int pctL = 0, pctR = 0;
  calcDualMotorThrustPct(mPWM, rAng, pctL, pctR);

  // Dieu khien xoay 3D bang Joystick hoac tu dong xoay nhe khi ranh tay
  if (joy1HardwarePresent && (fabsf(joyNormX) > 0.12f || fabsf(joyNormY) > 0.12f)) {
    tft3dYaw   += joyNormX * 5.0f;
    tft3dPitch  = constrain(tft3dPitch - joyNormY * 4.0f, 15.0f, 75.0f);
    if (tft3dYaw >= 360.0f) tft3dYaw -= 360.0f;
    if (tft3dYaw < 0.0f)    tft3dYaw += 360.0f;
    lastJoy3dInputMs = millis();
  } else if (millis() - lastJoy3dInputMs >= 1500) {
    tft3dYaw += 1.2f;
    if (tft3dYaw >= 360.0f) tft3dYaw -= 360.0f;
  }

  if (sprCanvasCreated) {
    sprCanvas.fillSprite(C_ABYSS_BG);

    auto drawLineSpr = [&](float x1, float y1, float z1, float x2, float y2, float z2, uint16_t color) {
      Point2D p1 = project3D(x1, y1, z1, tft3dPitch, tft3dYaw, 108, 68, 1.45f, 110.0f);
      Point2D p2 = project3D(x2, y2, z2, tft3dPitch, tft3dYaw, 108, 68, 1.45f, 110.0f);
      if (p1.ok && p2.ok && p1.x >= 0 && p1.x < 216 && p1.y >= 0 && p1.y < 146 &&
          p2.x >= 0 && p2.x < 216 && p2.y >= 0 && p2.y < 146) {
        sprCanvas.drawLine(p1.x, p1.y, p2.x, p2.y, color);
      }
    };

    // 1. Luoi dia hinh long ho (Bathymetry Grid 5x5)
    const float gridSteps[5] = {-34.0f, -17.0f, 0.0f, 17.0f, 34.0f};
    auto calcBedY = [](float gx, float gz) -> float {
      return -24.0f + 7.0f * (cosf(gx * 0.045f) * cosf(gz * 0.045f));
    };
    for (int i = 0; i < 5; i++) {
      float gz = gridSteps[i];
      for (int j = 0; j < 4; j++) {
        float gx1 = gridSteps[j], gx2 = gridSteps[j + 1];
        drawLineSpr(gx1, calcBedY(gx1, gz), gz, gx2, calcBedY(gx2, gz), gz, C_BORDER_SUB);
      }
    }
    for (int j = 0; j < 5; j++) {
      float gx = gridSteps[j];
      for (int i = 0; i < 4; i++) {
        float gz1 = gridSteps[i], gz2 = gridSteps[i + 1];
        drawLineSpr(gx, calcBedY(gx, gz1), gz1, gx, calcBedY(gx, gz2), gz2, C_BORDER_SUB);
      }
    }

    // 2. Mat phang nuoc song dong + 4 moc la ban N/E/S/W
    const float waterY = 10.0f;
    drawLineSpr(-35.0f, waterY, -35.0f,  35.0f, waterY, -35.0f, C_AQUA);
    drawLineSpr( 35.0f, waterY, -35.0f,  35.0f, waterY,  35.0f, C_AQUA);
    drawLineSpr( 35.0f, waterY,  35.0f, -35.0f, waterY,  35.0f, C_AQUA);
    drawLineSpr(-35.0f, waterY,  35.0f, -35.0f, waterY, -35.0f, C_AQUA);
    auto drawCompass3D = [&](float cx3, float cz3, const char* tag, uint16_t col) {
      Point2D cp = project3D(cx3, waterY, cz3, tft3dPitch, tft3dYaw, 108, 68, 1.45f, 110.0f);
      if (cp.ok && cp.x >= 4 && cp.x < 208 && cp.y >= 4 && cp.y < 136) {
        sprCanvas.setTextColor(col, C_ABYSS_BG);
        sprCanvas.drawString(tag, cp.x - 2, cp.y - 3, 1);
      }
    };
    drawCompass3D( 0.0f,  39.0f, "N", C_CORAL);
    drawCompass3D(39.0f,   0.0f, "E", C_AQUA);
    drawCompass3D( 0.0f, -39.0f, "S", C_WHITE);
    drawCompass3D(-39.0f,  0.0f, "W", C_AQUA);
    float wave = sinf(millis() * 0.003f) * 1.2f;
    drawLineSpr(-22.0f, waterY + wave, -14.0f, 22.0f, waterY - wave, -14.0f, C_BORDER_SUB);
    drawLineSpr(-18.0f, waterY - wave,  14.0f, 18.0f, waterY + wave,  14.0f, C_BORDER_SUB);

    // 3. 3 vong tron da tang nuoc (Mat, Giua, Day)
    auto drawRingSpr = [&](float ly, bool valid, float ph, uint16_t defCol) {
      uint16_t col = valid ? ((ph >= 6.5f && ph <= 8.5f) ? C_MINT : ((ph >= 5.5f && ph <= 9.0f) ? C_AMBER : C_CORAL)) : defCol;
      const float r = 12.0f;
      for (int deg = 0; deg < 360; deg += 45) {
        float a1 = deg * 0.0174532925f, a2 = (deg + 45) * 0.0174532925f;
        drawLineSpr(r * cosf(a1), ly, r * sinf(a1), r * cosf(a2), ly, r * sinf(a2), col);
      }
    };
    drawRingSpr(waterY - 4.0f,  gcsLayerSurf.valid, gcsLayerSurf.ph, C_AQUA);
    drawRingSpr(waterY - 13.0f, gcsLayerMid.valid,  gcsLayerMid.ph,  C_MINT);
    drawRingSpr(waterY - 22.0f, gcsLayerBot.valid,  gcsLayerBot.ph,  C_AMBER);

    // 4. Thuyen Catamaran USV 3D Chan Thuc
    float cR = cosf(uRoll * 0.0174532925f),  sR = sinf(uRoll * 0.0174532925f);
    float cP = cosf(uPitch * 0.0174532925f), sP = sinf(uPitch * 0.0174532925f);
    float cH = cosf(uHeading * 0.0174532925f), sH = sinf(uHeading * 0.0174532925f);

    auto transformBoat = [&](float bx, float by, float bz, float &ox, float &oy, float &oz) {
      float x1 = bx * cR - by * sR;
      float y1 = bx * sR + by * cR;
      float y2 = y1 * cP - bz * sP;
      float z2 = y1 * sP + bz * cP;
      ox = x1 * cH - z2 * sH;
      oy = waterY + y2;
      oz = x1 * sH + z2 * cH;
    };

    auto drawBoatLineSpr = [&](float x1, float y1, float z1, float x2, float y2, float z2, uint16_t col) {
      float ox1, oy1, oz1, ox2, oy2, oz2;
      transformBoat(x1, y1, z1, ox1, oy1, oz1);
      transformBoat(x2, y2, z2, ox2, oy2, oz2);
      drawLineSpr(ox1, oy1, oz1, ox2, oy2, oz2, col);
    };

    // Phao Trai & Phai
    drawBoatLineSpr(-6.5f, 1.2f, -8.0f, -6.5f, 1.2f, 5.5f, C_AMBER);
    drawBoatLineSpr(-6.5f, 1.2f, 5.5f,  -5.0f, 1.2f, 9.5f, C_AMBER);
    drawBoatLineSpr(-5.0f, 1.2f, 9.5f,  -3.5f, 1.2f, 5.5f, C_AMBER);
    drawBoatLineSpr(-3.5f, 1.2f, 5.5f,  -3.5f, 1.2f, -8.0f, C_AMBER);
    drawBoatLineSpr(-3.5f, 1.2f, -8.0f, -6.5f, 1.2f, -8.0f, C_AMBER);

    drawBoatLineSpr(3.5f, 1.2f, -8.0f, 3.5f, 1.2f, 5.5f, C_AMBER);
    drawBoatLineSpr(3.5f, 1.2f, 5.5f,  5.0f, 1.2f, 9.5f, C_AMBER);
    drawBoatLineSpr(5.0f, 1.2f, 9.5f,  6.5f, 1.2f, 5.5f, C_AMBER);
    drawBoatLineSpr(6.5f, 1.2f, 5.5f,  6.5f, 1.2f, -8.0f, C_AMBER);
    drawBoatLineSpr(6.5f, 1.2f, -8.0f, 3.5f, 1.2f, -8.0f, C_AMBER);

    // Dual Rear Thruster L298N Pods & Glowing Wake Plumes
    auto drawThrusterWake = [&](float hx, int pct) {
      drawBoatLineSpr(hx - 0.8f, 0.4f, -8.0f, hx + 0.8f, 0.4f, -8.0f, C_WHITE);
      if (abs(pct) >= 5) {
        float pulse = 0.8f * sinf(millis() * 0.012f);
        float wakeLen = 2.5f + (abs(pct) / 100.0f) * 6.5f + pulse;
        float zEnd = (pct >= 0) ? (-8.5f - wakeLen) : (-7.5f + wakeLen);
        uint16_t wCol = (pct >= 0) ? C_MINT : C_CORAL;
        drawBoatLineSpr(hx, 0.4f, -8.5f, hx, 0.4f, zEnd, C_WHITE);
        drawBoatLineSpr(hx - 0.5f, 0.4f, -8.5f, hx - 1.1f, 0.4f, zEnd, wCol);
        drawBoatLineSpr(hx + 0.5f, 0.4f, -8.5f, hx + 1.1f, 0.4f, zEnd, wCol);
        drawBoatLineSpr(hx - 1.0f, 0.4f, -8.5f, hx - 1.8f, 0.4f, zEnd * 0.92f, C_AQUA);
        drawBoatLineSpr(hx + 1.0f, 0.4f, -8.5f, hx + 1.8f, 0.4f, zEnd * 0.92f, C_AQUA);
      }
    };
    drawThrusterWake(-5.0f, pctL);
    drawThrusterWake( 5.0f, pctR);

    // San Trung Tam & Tam Pin Solar
    drawBoatLineSpr(-3.5f, 1.6f, -3.0f, 3.5f, 1.6f, -3.0f, C_WHITE);
    drawBoatLineSpr(-3.5f, 1.6f,  3.0f, 3.5f, 1.6f,  3.0f, C_WHITE);
    drawBoatLineSpr(-2.5f, 2.0f, -2.0f, 2.5f, 2.0f,  2.0f, C_AQUA);
    drawBoatLineSpr(-2.5f, 2.0f,  2.0f, 2.5f, 2.0f, -2.0f, C_AQUA);

    // Tia quet LiDAR TFmini-Plus dang dap song o mui thuyen
    float fDist = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;
    uint16_t lCol = (fDist > 1.0f && fDist <= OBSTACLE_STOP_CM) ? C_CORAL :
                    ((fDist > 1.0f && fDist <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA);
    float scanPulse = 10.5f + ((millis() % 900UL) / 900.0f) * 5.5f;
    float halfSpread = 0.25f * scanPulse;
    drawBoatLineSpr(0.0f, 1.8f, 6.0f, -2.6f, 1.8f, 15.5f, lCol);
    drawBoatLineSpr(0.0f, 1.8f, 6.0f,  2.6f, 1.8f, 15.5f, lCol);
    drawBoatLineSpr(0.0f, 1.8f, 6.0f,  0.0f, 1.8f, 16.0f, C_WHITE);
    drawBoatLineSpr(-2.6f, 1.8f, 15.5f, 2.6f, 1.8f, 15.5f, lCol);
    drawBoatLineSpr(-halfSpread, 1.8f, scanPulse, halfSpread, 1.8f, scanPulse, C_MINT);

    // Cot anten LoRa & Den Bao Hieu
    float antBaseX, antBaseY, antBaseZ, antTopX, antTopY, antTopZ;
    transformBoat(0.0f, 1.8f, -1.0f, antBaseX, antBaseY, antBaseZ);
    transformBoat(0.0f, 6.5f, -1.0f, antTopX, antTopY, antTopZ);
    drawLineSpr(antBaseX, antBaseY, antBaseZ, antTopX, antTopY, antTopZ, C_AQUA);
    Point2D pAnt = project3D(antTopX, antTopY, antTopZ, tft3dPitch, tft3dYaw, 108, 68, 1.45f, 110.0f);
    if (pAnt.ok && pAnt.x >= 2 && pAnt.x < 214 && pAnt.y >= 2 && pAnt.y < 144) {
      sprCanvas.fillCircle(pAnt.x, pAnt.y, 2, C_MINT);
    }

    // 5. Chum song & Cap Toi Do Sau
    float probeY = waterY - constrain(uDepthM * 11.5f, 0.0f, 27.0f);
    const float coneR = 8.5f;
    float cpx1, cpz1, cpx2, cpz2, cpx3, cpz3, cpx4, cpz4, dummyY;
    transformBoat(-coneR, 0.0f, 0.0f, cpx1, dummyY, cpz1);
    transformBoat( coneR, 0.0f, 0.0f, cpx2, dummyY, cpz2);
    transformBoat(0.0f, 0.0f, -coneR, cpx3, dummyY, cpz3);
    transformBoat(0.0f, 0.0f,  coneR, cpx4, dummyY, cpz4);
    drawLineSpr(antBaseX, waterY, antBaseZ, cpx1, probeY, cpz1, C_BORDER_SUB);
    drawLineSpr(antBaseX, waterY, antBaseZ, cpx2, probeY, cpz2, C_BORDER_SUB);
    drawLineSpr(antBaseX, waterY, antBaseZ, cpx3, probeY, cpz3, C_BORDER_SUB);
    drawLineSpr(antBaseX, waterY, antBaseZ, cpx4, probeY, cpz4, C_BORDER_SUB);

    drawLineSpr(antBaseX, antBaseY, antBaseZ, antBaseX, probeY, antBaseZ, C_WHITE);
    Point2D pProbe = project3D(antBaseX, probeY, antBaseZ, tft3dPitch, tft3dYaw, 108, 68, 1.45f, 110.0f);
    if (pProbe.ok && pProbe.x >= 2 && pProbe.x < 214 && pProbe.y >= 2 && pProbe.y < 144) {
      uint16_t probeCol = (uCT1Mud == 1) ? C_CORAL : ((uCT2Home == 1) ? C_AQUA : C_MINT);
      sprCanvas.fillCircle(pProbe.x, pProbe.y, 3, probeCol);
      sprCanvas.drawCircle(pProbe.x, pProbe.y, 4, C_WHITE);
    }

    sprCanvas.pushSprite(12, 48, 0, 0, 216, 144);
  }

  // 6. HUD Telemetry Text Overlay ben duoi Sprite (Y = 196..234)
  char buf[64];
  tft.setTextPadding(220);
  tft.setTextColor(C_AQUA, C_PANEL_BG);
  snprintf(buf, sizeof(buf), "Sau:%.2fm (%s) | WQI:%d (%s)",
           uDepthM, getAutoStageShortText(uAutoStage), uWQI, getQcvn08Classification(uWQI, uPH, uTDS, uNTU, uDO));
  tft.drawString(buf, 8, 196, 1);

  tft.setTextColor(C_AMBER, C_PANEL_BG);
  float fDist = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;
  snprintf(buf, sizeof(buf), "L:%+d%% R:%+d%% | LD:%.0fcm | %s",
           pctL, pctR, fDist,
           uVirtualAnchorActive ? "NEO AO" : (uReturnHomeActive ? "VE HOME" : getCompassDir(uHeading)));
  tft.drawString(buf, 8, 209, 1);

  tft.setTextColor(C_SLATE, C_PANEL_BG);
  snprintf(buf, sizeof(buf), "Goc 3D: Yaw:%.0fd Pitch:%.0fd | Joy: Xoay", tft3dYaw, tft3dPitch);
  tft.drawString(buf, 8, 222, 1);
  tft.setTextPadding(0);
}

void drawRadarAutopilotTFT() {
  selectTFT();
  bool gpsOkTft = (uSats > 0) && (uLat != 0.0 || uLng != 0.0);
  float frontCm = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;

  if (sprCanvasCreated) {
    sprCanvas.fillSprite(C_ABYSS_BG);
    const int cx = 108, cy = 70;

    // Vong cu ly radar quang hoc + vach chia 30 do
    sprCanvas.drawCircle(cx, cy, 60, C_BORDER_SUB);
    sprCanvas.drawCircle(cx, cy, 40, C_BORDER_SUB);
    sprCanvas.drawCircle(cx, cy, 20, C_BORDER_SUB);
    sprCanvas.drawFastHLine(cx - 62, cy, 124, C_BORDER_SUB);
    sprCanvas.drawFastVLine(cx, cy - 62, 124, C_BORDER_SUB);
    for (int deg = 0; deg < 360; deg += 30) {
      float tRad = deg * 0.0174532925f;
      int rIn = (deg % 90 == 0) ? 55 : 57;
      sprCanvas.drawLine(cx + (int)(rIn * cosf(tRad)), cy + (int)(rIn * sinf(tRad)),
                         cx + (int)(60.0f * cosf(tRad)), cy + (int)(60.0f * sinf(tRad)), C_AQUA);
    }

    // Tia quet Radar 360 do co duoi phosphor mo dan 3 lop
    float sweepAng = millis() * 0.0028f;
    const float trailOffsets[3] = {0.24f, 0.16f, 0.08f};
    const uint16_t trailCols[3] = {C_BORDER_SUB, C_SEA_DEEP, C_SEL_ROW};
    for (int t = 0; t < 3; t++) {
      int tx = cx + (int)(59.0f * cosf(sweepAng - trailOffsets[t]));
      int ty = cy + (int)(59.0f * sinf(sweepAng - trailOffsets[t]));
      sprCanvas.drawLine(cx, cy, tx, ty, trailCols[t]);
    }
    int sx = cx + (int)(60.0f * cosf(sweepAng));
    int sy = cy + (int)(60.0f * sinf(sweepAng));
    sprCanvas.drawLine(cx, cy, sx, sy, C_AQUA);

    // Ve tinh GPS quanh quy dao
    if (uSats > 0) {
      int maxSat = (uSats > 8) ? 8 : (int)uSats;
      for (int s = 0; s < maxSat; s++) {
        float sAng = (s * 45.0f + 15.0f) * 0.0174532925f;
        float sDist = 32.0f + ((s % 3) * 11.0f);
        int satX = cx + (int)(sDist * cosf(sAng));
        int satY = cy + (int)(sDist * sinf(sAng));
        sprCanvas.fillCircle(satX, satY, 2, C_MINT);
      }
    }

    // 4 huong la ban
    sprCanvas.setTextColor(C_CORAL, C_ABYSS_BG);  sprCanvas.drawString("B", cx - 3, cy - 68, 1);
    sprCanvas.setTextColor(C_AQUA,  C_ABYSS_BG);  sprCanvas.drawString("D", cx + 64, cy - 3, 1);
    sprCanvas.setTextColor(C_WHITE, C_ABYSS_BG);  sprCanvas.drawString("N", cx - 3, cy + 60, 1);
    sprCanvas.setTextColor(C_AQUA,  C_ABYSS_BG);  sprCanvas.drawString("T", cx - 72, cy - 3, 1);

    // Bieu tuong phao doi Catamaran xoay theo uHeading + mui ten phuong vi
    float hRad = (uHeading - 90.0f) * 0.0174532925f;
    float cosH = cosf(hRad), sinH = sinf(hRad);
    auto rotPt = [&](float lx, float ly, int &ox, int &oy) {
      ox = cx + (int)roundf(lx * cosH - ly * sinH);
      oy = cy + (int)roundf(lx * sinH + ly * cosH);
    };
    int hp1x, hp1y, hp2x, hp2y, hp3x, hp3y, hp4x, hp4y;
    rotPt(-8.0f, -4.5f, hp1x, hp1y); rotPt( 8.0f, -4.5f, hp2x, hp2y);
    rotPt(-8.0f,  4.5f, hp3x, hp3y); rotPt( 8.0f,  4.5f, hp4x, hp4y);
    sprCanvas.drawLine(hp1x, hp1y, hp2x, hp2y, C_AMBER);
    sprCanvas.drawLine(hp3x, hp3y, hp4x, hp4y, C_AMBER);
    int br1x, br1y, br2x, br2y;
    rotPt(0.0f, -4.5f, br1x, br1y); rotPt(0.0f, 4.5f, br2x, br2y);
    sprCanvas.drawLine(br1x, br1y, br2x, br2y, C_WHITE);
    int tipX = cx + (int)(54.0f * cosH);
    int tipY = cy + (int)(54.0f * sinH);
    sprCanvas.drawLine(cx, cy, tipX, tipY, C_BORDER_SUB);
    sprCanvas.fillCircle(tipX, tipY, 2, C_AMBER);
    sprCanvas.fillCircle(cx, cy, 2, C_WHITE);

    // Tia Laser LiDAR TFmini-Plus + 3 Vong cung JSN-SR04T (Canh bao do <50cm)
    bool anyCritObs = (frontCm > 1.0f && frontCm < 50.0f) ||
                      (uDistLeftCm > 1.0f && uDistLeftCm < 50.0f) ||
                      (uDistRightCm > 1.0f && uDistRightCm < 50.0f);
    if ((uHwHealth & HW_OK_DIST) || anyCritObs) {
      if (frontCm > 1.0f && frontCm <= 400.0f) {
        float lR = constrain(frontCm * 0.15f, 10.0f, 58.0f);
        uint16_t lCol = (frontCm < 50.0f || frontCm <= OBSTACLE_STOP_CM) ? C_CORAL : ((frontCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA);
        int lx = cx + (int)(lR * cosf(hRad));
        int ly = cy + (int)(lR * sinf(hRad));
        sprCanvas.drawLine(cx, cy, lx, ly, lCol);
        sprCanvas.fillCircle(lx, ly, 3, lCol);
      }
      auto drawSonarArc = [&](float distCm, int centerDeg, int halfSweepDeg) {
        if (distCm <= 1.0f || distCm > 400.0f) return;
        float obsR = constrain(distCm * 0.15f, 10.0f, 58.0f);
        bool crit50 = (distCm < 50.0f);
        uint16_t obsCol = (crit50 || distCm <= OBSTACLE_STOP_CM) ? C_CORAL : ((distCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_MINT);
        int stepDeg = max(6, halfSweepDeg / 3);
        for (int da = -halfSweepDeg; da < halfSweepDeg; da += stepDeg) {
          int nextDa = min(halfSweepDeg, da + stepDeg);
          float a1 = (uHeading + centerDeg + da - 90.0f) * 0.0174532925f;
          float a2 = (uHeading + centerDeg + nextDa - 90.0f) * 0.0174532925f;
          sprCanvas.drawLine(cx + (int)(obsR * cosf(a1)), cy + (int)(obsR * sinf(a1)),
                             cx + (int)(obsR * cosf(a2)), cy + (int)(obsR * sinf(a2)), obsCol);
          if (crit50) {
            float obsR2 = max(8.0f, obsR - 2.0f);
            sprCanvas.drawLine(cx + (int)(obsR2 * cosf(a1)), cy + (int)(obsR2 * sinf(a1)),
                               cx + (int)(obsR2 * cosf(a2)), cy + (int)(obsR2 * sinf(a2)), C_CORAL);
          }
        }
      };
      drawSonarArc(frontCm, 0, 24);
      drawSonarArc(uDistLeftCm,  -65, 22);
      drawSonarArc(uDistRightCm,  65, 22);
    }
    if (anyCritObs) {
      sprCanvas.fillRoundRect(162, 2, 52, 12, 2, C_CORAL);
      sprCanvas.setTextColor(C_BLACK, C_CORAL);
      sprCanvas.drawString("CAN<50!", 166, 4, 1);
    }

    // Diem moc HOME & vector mui ten RTH chi huong ve Home
    if (gpsOkTft && (uHomeDistanceM > 0.5f || (homeLat != 0.0 && homeLng != 0.0))) {
      float bearing = calcGpsBearingDegrees(uLat, uLng, homeLat, homeLng);
      float bRad = (bearing - 90.0f) * 0.0174532925f;
      int bx = cx + (int)(54.0f * cosf(bRad));
      int by = cy + (int)(54.0f * sinf(bRad));
      sprCanvas.drawLine(cx, cy, bx, by, C_MINT);
      int aw1x = bx - (int)(7.0f * cosf(bRad - 0.45f));
      int aw1y = by - (int)(7.0f * sinf(bRad - 0.45f));
      int aw2x = bx - (int)(7.0f * cosf(bRad + 0.45f));
      int aw2y = by - (int)(7.0f * sinf(bRad + 0.45f));
      sprCanvas.fillTriangle(bx, by, aw1x, aw1y, aw2x, aw2y, C_MINT);
      int lblX = constrain(bx + 4, 2, 188);
      int lblY = constrain(by - 4, 12, 124);
      sprCanvas.setTextColor(C_MINT, C_ABYSS_BG);
      sprCanvas.drawString("HOME", lblX, lblY, 1);
    }

    // Hien thi cm LiDAR (LD) + JSN-SR04T Trai/Phai
    char dHud[40];
    sprCanvas.setTextColor(C_AQUA, C_ABYSS_BG);
    snprintf(dHud, sizeof(dHud), "LD:%.0fcm", frontCm);
    sprCanvas.drawString(dHud, 2, 2, 1);
    sprCanvas.setTextColor(C_AMBER, C_ABYSS_BG);
    snprintf(dHud, sizeof(dHud), "JL:%.0f", uDistLeftCm);
    sprCanvas.drawString(dHud, 2, 134, 1);
    snprintf(dHud, sizeof(dHud), "JR:%.0fcm", uDistRightCm);
    sprCanvas.drawString(dHud, 166, 134, 1);

    sprCanvas.pushSprite(12, 48, 0, 0, 216, 144);
  }

  char buf[64];
  tft.setTextPadding(220);
  tft.setTextColor(C_AQUA, C_PANEL_BG);
  if (gpsOkTft) snprintf(buf, sizeof(buf), "GPS: %.5f, %.5f (%u VT)", uLat, uLng, uSats);
  else          snprintf(buf, sizeof(buf), "GPS: CHUA FIX (0 VT)");
  tft.drawString(buf, 8, 196, 1);

  tft.setTextColor(C_AMBER, C_PANEL_BG);
  if (gpsOkTft) snprintf(buf, sizeof(buf), "Cach Home: %.1fm | Toc do: %.1f km/h", uHomeDistanceM, uGpsSpeedKmph);
  else          snprintf(buf, sizeof(buf), "Cach Home: -- | Toc do: --");
  tft.drawString(buf, 8, 209, 1);

  tft.setTextColor(C_MINT, C_PANEL_BG);
  const char* autoTxt = uReturnHomeActive ? "TU VE HOME GPS" :
                        (uVirtualAnchorActive ? "NEO AO DP GPS" :
                        ((uAlertFlags & ALERT_HEADING_HOLD) ? "GIU HUONG PID" : "DIEU KHIEN TAY"));
  if (gpsOkTft) snprintf(buf, sizeof(buf), "Che do: %s | Cao do: %.1fm", autoTxt, uGpsAltM);
  else          snprintf(buf, sizeof(buf), "Che do: %s | Cao do: --", autoTxt);
  tft.drawString(buf, 8, 222, 1);
  tft.setTextPadding(0);
}

// =========================================================================
// 5C. TRANG 7/7: MENU DIEU KHIEN NHANH TOAN BO TINH NANG (20 LENH)
// =========================================================================
void drawMenuPageTFT() {
  selectTFT();

  static const char* MENU_CATS[GCS_MENU_COUNT] = {
    "[RF]", "[RF]", "[MT]", "[NV]", "[NV]", "[NV]",
    "[NV]", "[NV]", "[NV]", "[pH]", "[pH]", "[pH]",
    "[RF]", "[PW]", "[PW]", "[!!]", "[RF]", "[RF]",
    "[MT]", "[RF]"
  };
  static const uint16_t MENU_CAT_COLS[GCS_MENU_COUNT] = {
    C_AQUA,  C_AQUA,  C_MINT,  C_AQUA,  C_AQUA,  C_AQUA,
    C_AQUA,  C_AMBER, C_AQUA,  C_MINT,  C_MINT,  C_MINT,
    C_MINT,  C_AMBER, C_AMBER, C_CORAL, C_AMBER, C_MINT,
    C_AMBER, C_AQUA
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
    "20. LoRa Binary 80B"
  };

  static const char* MENU_DESCS[GCS_MENU_COUNT] = {
    "Tu dong tang/giam SF LoRa theo RSSI",
    "Chuyen P0(SF7/500k) -> P4(SF10/125k)",
    "Doi muc ga ECO(60%)/CRUISE/TURBO",
    "Do tu dong 0.3m - 1.0m - 1.8m",
    "Thu long cam bien ve vi tri 0.0m",
    "Giu vi tri phao tai diem neo hien tai",
    "Luu toa do GPS hien tai lam Home",
    "Phao tu lai quay ve toa do Home",
    "Bat/Tat ne can LiDAR & JSN-SR04T",
    "Luu diem chuan Axit pH 4.01 vao NVS",
    "Luu diem chuan Trung tinh pH 6.86",
    "Luu diem chuan Kiem pH 9.18 (3-diem)",
    "Bat/Tat Wi-Fi 20Hz & OTA tren Phao",
    "Giam tai toi/cam de sac pin Solar",
    "Phat 3 bip + den chop dinh vi Phao",
    "Ngat dong co L298N & thu toi khan!",
    "Day du lieu song song SIM 4G 2.5s",
    "Auto Wi-Fi 20Hz <-> LoRa <-> 4G",
    "Dao chieu chan vit go rac rong reu",
    "Che do CSV / Song song / Binary 86B"
  };

  int idx = constrain(gcsMenuIdx, 0, GCS_MENU_COUNT - 1);
  if (idx < gcsMenuScroll) gcsMenuScroll = idx;
  if (idx >= gcsMenuScroll + 7) gcsMenuScroll = idx - 6;
  gcsMenuScroll = constrain(gcsMenuScroll, 0, GCS_MENU_COUNT - 7);

  bool hasExtBoard = (uS3HeapKb > 0);
  bool s3Ota = hasExtBoard && ((uS3BoardFlags & USV_BFLAG_WIFI_OTA_ON) != 0);
  bool s3Obs = hasExtBoard ? ((uS3BoardFlags & USV_BFLAG_OBS_AVOID) != 0) : gcsObsAvoidRequested;
  bool s3Eco = hasExtBoard ? ((uS3BoardFlags & USV_BFLAG_SOLAR_ECO) != 0) : gcsSolarEcoRequested;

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
      default:
        copyStringSafe(outTxt, maxLen, (gcsBinTeleModeReq == 2) ? "BIN" : ((gcsBinTeleModeReq == 1) ? "DUAL" : "CSV"));
        col = (gcsBinTeleModeReq > 0) ? C_MINT : C_AQUA;
        break;
    }
  };

  if (sprCanvasCreated) {
    sprCanvas.fillSprite(C_ABYSS_BG);
    const int visRows = 7;
    const int rowH = 20;
    for (int r = 0; r < visRows; r++) {
      int itemIdx = gcsMenuScroll + r;
      if (itemIdx >= GCS_MENU_COUNT) break;
      int ry = 3 + r * rowH;
      bool sel = (itemIdx == idx);
      if (sel) {
        sprCanvas.fillRoundRect(2, ry, 206, rowH - 2, 2, C_SEL_ROW);
        sprCanvas.drawRoundRect(2, ry, 206, rowH - 2, 2, C_AQUA);
        sprCanvas.fillRect(2, ry, 4, rowH - 2, C_AQUA);
      } else {
        sprCanvas.fillRoundRect(2, ry, 206, rowH - 2, 2, C_PANEL_BG);
      }
      uint16_t rowBg = sel ? C_SEL_ROW : C_PANEL_BG;
      sprCanvas.setTextColor(sel ? C_WHITE : MENU_CAT_COLS[itemIdx], rowBg);
      sprCanvas.drawString(MENU_CATS[itemIdx], 8, ry + 5, 1);
      sprCanvas.setTextColor(sel ? C_WHITE : C_SLATE, rowBg);
      sprCanvas.drawString(MENU_LABELS[itemIdx], 34, ry + 5, 1);

      char st[10];
      uint16_t stCol = C_AQUA;
      getStateBadge(itemIdx, st, sizeof(st), stCol);
      int pw = 34;
      int px = 171;
      sprCanvas.fillRoundRect(px, ry + 2, pw, rowH - 6, 2, sel ? C_ABYSS_BG : C_HDR_BG);
      sprCanvas.drawRoundRect(px, ry + 2, pw, rowH - 6, 2, stCol);
      sprCanvas.setTextColor(stCol, sel ? C_ABYSS_BG : C_HDR_BG);
      sprCanvas.drawString(st, px + 4, ry + 5, 1);
    }

    // Thanh cuon doc ben phai
    sprCanvas.fillRect(211, 3, 3, 138, C_PANEL_BG);
    int thumbH = max(16, (138 * visRows) / GCS_MENU_COUNT);
    int thumbY = 3 + ((138 - thumbH) * gcsMenuScroll) / max(1, GCS_MENU_COUNT - visRows);
    sprCanvas.fillRect(211, thumbY, 3, thumbH, C_AQUA);

    sprCanvas.pushSprite(12, 48, 0, 0, 216, 144);
  }

  char buf[64];
  tft.setTextPadding(220);
  tft.setTextColor(C_AQUA, C_PANEL_BG);
  snprintf(buf, sizeof(buf), "Muc %d/%d: %s", idx + 1, GCS_MENU_COUNT, MENU_DESCS[idx]);
  tft.drawString(buf, 8, 196, 1);

  tft.setTextColor(C_WHITE, C_PANEL_BG);
  tft.drawString("JOY/SW1-2:LenXuong | JSW/B3/SW5:Chay", 8, 209, 1);

  tft.setTextColor(C_AMBER, C_PANEL_BG);
  tft.drawString("[AN TOAN] Khoa ga 0% khi mo Menu", 8, 222, 1);
  tft.setTextPadding(0);
}

// =========================================================================
// 6. CAP NHAT GIAO DIEN DONG GLASS COCKPIT (ZERO FLICKER + TOAST + 7 TABS)
// =========================================================================
void refreshHeaderAndFooter(int mPWM, int rAng, int wCmd) {
  char buf[72];
  unsigned long now = millis();
  unsigned long lLastRx, lExpTxInt, lRxCnt, lSeq;
  int lRSSI;
  unsigned int lHw;
  uint16_t lHeapKb, lS3BFlags;
  float lBat, lSignedAmp, lAmp, lSolarW, lBoostV, lDepthM, lDistF, lDistL, lDistR, lHeading, lDist;
  uint8_t lBatCells;
  portENTER_CRITICAL(&gcsDataMux);
  lLastRx    = lastRxFromBuoy;
  lExpTxInt  = gcsExpectedTxIntervalMs;
  lRxCnt     = rxPacketCount;
  lSeq       = uS3SeqId;
  lRSSI      = uRSSI;
  lHw        = uHwHealth;
  lHeapKb    = uS3HeapKb;
  lS3BFlags  = uS3BoardFlags;
  lBat       = uBat;
  lBatCells  = uBatCellsCfg;
  lSignedAmp = uSignedAmp;
  lAmp       = uAmp;
  lSolarW    = uSolarW;
  lBoostV    = uBoostV;
  lDepthM    = uDepthM;
  lDist      = uDistCm;
  lDistF     = uDistFrontCm;
  lDistL     = uDistLeftCm;
  lDistR     = uDistRightCm;
  lHeading   = uHeading;
  portEXIT_CRITICAL(&gcsDataMux);

  unsigned long ageMs = now - lLastRx;
  unsigned long onlineTimeoutMs = max(2800UL, lExpTxInt * 2UL + 800UL);
  bool s3Online = (lRxCnt > 0) && (ageMs < onlineTimeoutMs);
  int okCount   = countConnectedHwBits(lHw);
  bool hasExtBoard = (lHeapKb > 0);
  float frontCm = (lDistF > 1.0f) ? lDistF : lDist;

  // 1. Header Row 1 (Y = 1..17): Link + Sequence | P+ADR Badge | RSSI | Battery
  tft.fillCircle(6, 9, 2, (!loraHardwareOk || !s3Online) ? C_CORAL : C_MINT);
  tft.setTextPadding(68);
  if (!loraHardwareOk) {
    tft.setTextColor(C_CORAL, C_HDR_BG);
    tft.drawString("RF ERR", 11, 2, 2);
  } else if (s3Online) {
    tft.setTextColor(C_MINT, C_HDR_BG);
    snprintf(buf, sizeof(buf), "USV#%lu", (unsigned long)lSeq);
    tft.drawString(buf, 11, 2, 2);
  } else {
    tft.setTextColor(C_CORAL, C_HDR_BG);
    snprintf(buf, sizeof(buf), "MAT%lus", ageMs / 1000UL);
    tft.drawString(buf, 11, 2, 2);
  }

  // Badge Tri-Link / LoRa ADR (X = 81..106)
  tft.setTextPadding(0);
  bool isWifiLink = (gcsActiveLinkTier == LINK_WIFI_DIRECT);
  bool is4gLink   = (gcsActiveLinkTier == LINK_SIM4G_LTE || gcsActiveLinkTier == LINK_HYBRID_4G);
  uint16_t adrCol = isWifiLink ? C_MINT : (is4gLink ? C_AMBER : (gcsLoraAdrEnabled ? C_AMBER : C_AQUA));
  tft.fillRoundRect(81, 3, 24, 12, 2, C_PANEL_BG);
  tft.drawRoundRect(81, 3, 24, 12, 2, adrCol);
  tft.setTextColor(adrCol, C_PANEL_BG);
  if (isWifiLink)      strcpy(buf, "WF");
  else if (is4gLink)   strcpy(buf, "4G");
  else                 snprintf(buf, sizeof(buf), "P%u%s", (unsigned int)gcsLoraProfile, gcsLoraAdrEnabled ? "A" : "");
  tft.drawString(buf, 84, 5, 1);

  // 4 Vach song LoRa + RSSI (X = 109..160)
  int barCount = (lRSSI >= -75) ? 4 : ((lRSSI >= -90) ? 3 : ((lRSSI >= -105) ? 2 : (s3Online ? 1 : 0)));
  uint16_t sigCol = (barCount >= 3) ? C_MINT : ((barCount == 2) ? C_AMBER : C_CORAL);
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
  tft.setTextPadding(30);
  tft.setTextColor(sigCol, C_HDR_BG);
  snprintf(buf, sizeof(buf), "%dd", lRSSI);
  tft.drawString(buf, 131, 5, 1);

  // Thoi pin + Solar Charging highlight + V/% (X = 165..238)
  bool okBAT = (lHw & HW_OK_BAT3S) != 0;
  bool solarCharging = (lSolarW > 1.0f);
  int batPct = okBAT ? calcBattery3SPercent(lBat, lBatCells) : 0;
  int bx = 165, by = 3, bw = 20, bh = 11;
  uint16_t caseCol = solarCharging ? C_AMBER : C_WHITE;
  tft.drawRect(bx, by, bw, bh, caseCol);
  tft.fillRect(bx + bw, by + 3, 2, 5, caseCol);
  int fillW = constrain((batPct * (bw - 4)) / 100, 0, bw - 4);
  uint16_t batCol = solarCharging ? C_AMBER : ((batPct >= 50) ? C_MINT : ((batPct >= 20) ? C_AMBER : C_CORAL));
  if (fillW > 0) tft.fillRect(bx + 2, by + 2, fillW, bh - 4, batCol);
  if (fillW < bw - 4) tft.fillRect(bx + 2 + fillW, by + 2, (bw - 4) - fillW, bh - 4, C_ABYSS_BG);
  if (solarCharging) {
    tft.drawLine(bx + 7, by + 3, bx + 11, by + 5, C_WHITE);
    tft.drawLine(bx + 11, by + 5, bx + 9, by + 8, C_WHITE);
  }

  tft.setTextPadding(36);
  tft.setTextColor(batCol, C_HDR_BG);
  snprintf(buf, sizeof(buf), "%.1fV", lBat);
  tft.drawString(buf, 190, 1, 1);
  snprintf(buf, sizeof(buf), "%d%%%s", batPct, solarCharging ? "+" : "");
  tft.drawString(buf, 190, 9, 1);

  // 2. Dai 7 Tab Trang hoac Toast Thong bao nut bam (Y = 20..33)
  static bool toastWasShown = false;
  if (gcsToastExpireMs != 0 && (long)(gcsToastExpireMs - now) > 0 && gcsToastText[0] != '\0') {
    toastWasShown = true;
    tft.fillRect(2, 20, 236, 13, gcsToastColor);
    tft.setTextPadding(230);
    tft.setTextColor(C_BLACK, gcsToastColor);
    tft.drawString(gcsToastText, 6, 22, 1);
  } else {
    gcsToastExpireMs = 0;
    if (toastWasShown) {
      toastWasShown = false;
      tft.fillRect(0, 20, 240, 14, C_HDR_BG);
    }
    static const char* TAB_LBLS[TOTAL_TFT_PAGES] = {"1:LA", "2:3T", "3:RF", "4:3D", "5:RD", "6:IO", "7:MN"};
    tft.setTextPadding(0);
    for (int p = 0; p < TOTAL_TFT_PAGES; p++) {
      int tx = 2 + p * 34;
      bool active = (p == currentPage);
      if (active) {
        tft.fillRoundRect(tx, 21, 32, 12, 2, C_AQUA);
        tft.setTextColor(C_BLACK, C_AQUA);
        tft.drawFastHLine(tx + 2, 32, 28, C_WHITE);
      } else {
        tft.fillRoundRect(tx, 21, 32, 12, 2, C_TAB_IDLE);
        tft.drawRoundRect(tx, 21, 32, 12, 2, C_BORDER_SUB);
        tft.setTextColor(C_SLATE, C_TAB_IDLE);
      }
      tft.drawString(TAB_LBLS[p], tx + 4, 23, 1);
    }
  }

  // =========================================================================
  // FOOTER GLASS COCKPIT THONG NHAT TREN CA 7 TRANG (Y = 238..318)
  // =========================================================================
  // Hang 1 (Y = 240..261): Luc day kep L298N Trai (L%) & Phai (R%) + Cap so
  int pctL = 0, pctR = 0;
  calcDualMotorThrustPct(mPWM, rAng, pctL, pctR);

  tft.setTextPadding(92);
  tft.setTextColor((pctL > 0) ? C_MINT : ((pctL < 0) ? C_CORAL : C_WHITE), C_PANEL_BG);
  snprintf(buf, sizeof(buf), "L:%+3d%% %s", pctL, getCompassDir(lHeading));
  tft.drawString(buf, 8, 242, 1);

  tft.setTextPadding(0);
  const char* midTag = (currentPage == 6) ? "MNU" :
                       ((speedGear == GEAR_ECO) ? "ECO" : ((speedGear == GEAR_CRUISE) ? "CRS" : "TRB"));
  uint16_t gearCol = (currentPage == 6) ? C_AMBER : ((speedGear == GEAR_TURBO) ? C_CORAL : C_AQUA);
  tft.fillRoundRect(103, 240, 30, 11, 2, gearCol);
  tft.setTextColor(C_BLACK, gearCol);
  tft.drawString(midTag, 109, 242, 1);

  tft.setTextPadding(92);
  tft.setTextColor((pctR > 0) ? C_MINT : ((pctR < 0) ? C_CORAL : C_WHITE), C_PANEL_BG);
  snprintf(buf, sizeof(buf), "R:%+3d%% L:%dd", pctR, rAng);
  tft.drawString(buf, 138, 242, 1);

  // Thanh LED 8-cell 2 chieu L & R (Y = 254, H = 6)
  auto drawThrustBar = [&](int bx0, int bw0, int pct) {
    (void)bw0;
    const int cellW = 10, cellGap = 1, cellsSide = 4;
    int bCx = bx0 + 45;
    int litCells = (abs(pct) + 12) / 25;
    if (abs(pct) >= 4 && litCells < 1) litCells = 1;
    litCells = constrain(litCells, 0, cellsSide);
    for (int i = 0; i < cellsSide; i++) {
      int rx = bCx + 2 + i * (cellW + cellGap);
      uint16_t rCol = (pct > 0 && i < litCells) ? C_MINT : C_LED_OFF;
      tft.fillRect(rx, 254, cellW, 6, rCol);

      int lx = bCx - 2 - (i + 1) * cellW - i * cellGap;
      uint16_t lCol = (pct < 0 && i < litCells) ? C_CORAL : C_LED_OFF;
      tft.fillRect(lx, 254, cellW, 6, lCol);
    }
    tft.drawFastVLine(bCx, 253, 8, C_WHITE);
  };
  drawThrustBar(8, 92, pctL);
  drawThrustBar(138, 92, pctR);

  // Hang 2 (Y=265): Dien ap Pin, Dong +-A, Solar W, Boost V
  tft.setTextPadding(224);
  tft.setTextColor(C_AMBER, C_PANEL_BG);
  float dispAmp = (lSignedAmp < -0.15f) ? lSignedAmp : lAmp;
  snprintf(buf, sizeof(buf), "Pin:%.1fV I:%+.1fA | Sol:%.0fW Bst:%.1f",
           lBat, dispAmp, lSolarW, lBoostV);
  tft.drawString(buf, 8, 265, 1);

  // Hang 3 (Y=277): Toi & Khoang cach LiDAR + JSN-SR04T
  tft.setTextPadding(224);
  const char* wStr = (wCmd == 1) ? "HA" : ((wCmd == 2) ? "THU" : ((wCmd == 3) ? "AUTO" : "DUNG"));
  tft.setTextColor(C_AQUA, C_PANEL_BG);
  snprintf(buf, sizeof(buf), "Toi:%.2fm(%s)|LD:%.0f L:%.0f R:%.0f",
           lDepthM, wStr, frontCm, lDistL, lDistR);
  tft.drawString(buf, 8, 277, 1);

  // Hang 4A (Y=291..302): 4 Pill trang thai (hoac thanh huong dan Menu tren Trang 7)
  if (currentPage == 6) {
    tft.setTextPadding(224);
    tft.fillRoundRect(7, 290, 226, 12, 2, C_HDR_BG);
    tft.drawRoundRect(7, 290, 226, 12, 2, C_AMBER);
    tft.setTextColor(C_AMBER, C_HDR_BG);
    tft.drawString("JOY/SW1-2:CHON | JSW/B3:CHAY | SW7:TRG", 11, 292, 1);
  } else {
    bool f1Active = uVirtualAnchorActive;
    bool f2Active = uReturnHomeActive || uHeadingHoldActive;
    bool f3Active = autoModeRequested || (uAutoStage > 0 && uAutoStage < AUTO_STAGE_COMPLETED);
    bool f4Active = hasExtBoard ? ((lS3BFlags & USV_BFLAG_OBS_AVOID) != 0) : gcsObsAvoidRequested;
    auto drawPill = [&](int px, const char* txt, bool on, uint16_t onCol) {
      if (on) {
        tft.fillRoundRect(px, 291, 54, 11, 2, onCol);
        tft.setTextColor(C_BLACK, onCol);
      } else {
        tft.fillRoundRect(px, 291, 54, 11, 2, C_TAB_IDLE);
        tft.drawRoundRect(px, 291, 54, 11, 2, C_BORDER_SUB);
        tft.setTextColor(C_SLATE, C_TAB_IDLE);
      }
      tft.drawString(txt, px + 4, 293, 1);
    };
    tft.setTextPadding(0);
    drawPill(7,   f1Active ? "F1:NEO*" : "F1:NEO ", f1Active, C_MINT);
    drawPill(63,  uReturnHomeActive ? "F2:RTH*" : (uHeadingHoldActive ? "F2:HDG*" : "F2:RTH "), f2Active, uReturnHomeActive ? C_CORAL : C_AQUA);
    drawPill(119, f3Active ? "F3:3TG*" : "F3:3TG ", f3Active, C_MINT);
    drawPill(175, f4Active ? "F4:NE* " : "F4:TAT ", f4Active, C_MINT);
  }

  // Hang 4B (Y=305): Nguon dieu khien | ADR/Profile | LK/14 | Wi-Fi
  tft.setTextPadding(224);
  bool staOk = (WiFi.status() == WL_CONNECTED);
  tft.setTextColor(joy1HardwarePresent ? C_MINT : C_AMBER, C_PANEL_BG);
  snprintf(buf, sizeof(buf), "Src:%s|P%u%s|LK:%d/14|%s",
           activeCtrlSrc, (unsigned int)gcsLoraProfile,
           gcsLoraAdrEnabled ? " ADR" : "", okCount, staOk ? "STA" : "AP");
  tft.drawString(buf, 8, 305, 1);

  tft.setTextPadding(0);
}

void drawRealtimeSparklineGraph() {
  if (!graphNeedsRedraw) return;
  graphNeedsRedraw = false;

  const int gw = 216, gh = 64;
  if (sprCanvasCreated) {
    sprCanvas.fillSprite(C_ABYSS_BG);
    sprCanvas.drawRect(0, 0, gw, gh, C_BORDER_SUB);
    for (int y = 16; y < gh; y += 16) {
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

        // To vung cham bi duoi duong pH & Nhiet do
        for (int fy = yPh1 + 2; fy < gh - 2; fy += 4) sprCanvas.drawPixel(x1, fy, C_SEL_ROW);
        for (int fy = yT1 + 3; fy < gh - 2; fy += 4)  sprCanvas.drawPixel(x1 + 1, fy, C_SKY_DEEP);

        sprCanvas.drawLine(x1, yPh1, x2, yPh2, C_MINT);
        sprCanvas.drawLine(x1, yT1, x2, yT2, C_AQUA);
      }
    }
    // Chu thich goc phai do thi
    sprCanvas.fillRect(156, 2, 5, 5, C_MINT);
    sprCanvas.setTextColor(C_MINT, C_ABYSS_BG);  sprCanvas.drawString("pH", 163, 1, 1);
    sprCanvas.fillRect(182, 2, 5, 5, C_AQUA);
    sprCanvas.setTextColor(C_AQUA, C_ABYSS_BG);  sprCanvas.drawString("T", 189, 1, 1);
    sprCanvas.pushSprite(12, 52, 0, 0, gw, gh);
  } else {
    const int gx = 10, gy = 52;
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
  selectTFT();
  char buf[64];

  bool okDS   = (uHwHealth & HW_OK_DS18B20) != 0;
  bool okPH   = (uHwHealth & HW_OK_PH)      != 0;
  bool okTDS  = (uHwHealth & HW_OK_TDS)     != 0;
  bool okNTU  = (uHwHealth & HW_OK_NTU)     != 0;
  bool okACS  = (uHwHealth & HW_OK_ACS712)  != 0;
  bool okBAT  = (uHwHealth & HW_OK_BAT3S)   != 0;
  bool okMPU  = (uHwHealth & HW_OK_MPU6050) != 0;
  bool okGY   = (uHwHealth & HW_OK_GY271)   != 0;
  bool okLORA = (uHwHealth & HW_OK_LORA)    != 0;
  bool okSIM  = (uHwHealth & HW_OK_SIM4G)   != 0;
  bool okGPS  = (uHwHealth & HW_OK_GPS)     != 0;

  float curPowerW = (okBAT && okACS) ? (uBat * uAmp) : 0.0f;
  portENTER_CRITICAL(&gcsDataMux);
  uPowerWatt = curPowerW;
  if (uPowerWatt > uPeakPowerWatt) uPeakPowerWatt = uPowerWatt;
  unsigned long now = millis();
  if (lastEnergyCalcMs > 0 && now > lastEnergyCalcMs) {
    float dtHours = (now - lastEnergyCalcMs) / 3600000.0f;
    uEnergyWh += uPowerWatt * dtHours;
  }
  lastEnergyCalcMs = now;
  portEXIT_CRITICAL(&gcsDataMux);

  if (now - lastGraphPushMs >= 600) {
    lastGraphPushMs = now;
    pushGraphSample(okPH ? uPH : 0.0f, okDS ? uTemp : 0.0f);
  }

  int doSatPct = calcDOSaturationPercent(uDO, uTemp, uTDS);

  refreshHeaderAndFooter(mPWM, rAng, wCmd);

  if (currentPage == 0) {
    // =====================================================================
    // TRANG 1/7: TACTICAL COCKPIT & ARTIFICIAL HORIZON (ZERO FLICKER)
    // =====================================================================
    if (sprHorizonCreated) {
      sprHorizon.fillSprite(C_PANEL_BG);
      const int cx = 37, cy = 27, R = 24;

      float rollRad = (-uRoll) * 0.0174532925f;
      float cosR = cosf(rollRad), sinR = sinf(rollRad);
      int pitchOff = constrain((int)(uPitch * 0.6f), -16, 16);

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

      sprHorizon.pushSprite(8, 49);
    }

    // CT1 / CT2 / QCVN(DR/TH) status pills ben phai Chan troi (X = 84..114)
    const char* qGrade = getQcvn08Classification(uWQI, uPH, uTDS, uNTU, uDO);
    uint16_t qCol = (qGrade[0] == 'A') ? C_MINT : ((qGrade[0] == 'B') ? C_AQUA : ((qGrade[0] == 'C') ? C_AMBER : C_CORAL));
    auto drawMiniStatusPill = [&](int px, int py, const char* txt, bool active, uint16_t onCol) {
      uint16_t bg = active ? onCol : C_TAB_IDLE;
      uint16_t fg = active ? C_BLACK : C_SLATE;
      tft.fillRoundRect(px, py, 30, 14, 2, bg);
      if (!active) tft.drawRoundRect(px, py, 30, 14, 2, C_BORDER_SUB);
      tft.setTextColor(fg, bg);
      tft.drawString(txt, px + 5, py + 3, 1);
    };
    tft.setTextPadding(0);
    drawMiniStatusPill(84, 50, "CT1", uCT1Mud != 0, C_CORAL);
    drawMiniStatusPill(84, 67, "CT2", uCT2Home != 0, C_MINT);
    if (uCtBits & 0x04)      drawMiniStatusPill(84, 84, "DR", true, C_AMBER);
    else if (uCtBits & 0x08) drawMiniStatusPill(84, 84, "TH", true, C_CORAL);
    else                     drawMiniStatusPill(84, 84, qGrade, true, qCol);

    tft.setTextPadding(102);
    tft.setTextColor(C_WHITE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "R:%+4.1fd  P:%+4.1fd", uRoll, uPitch);
    tft.drawString(buf, 8, 107, 1);

    tft.setTextColor(C_AMBER, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "MUI:%03.0fd (%s)", uHeading, getCompassDir(uHeading));
    tft.drawString(buf, 8, 119, 1);

    // 2. THUOC DO SAU TOI THANG DUNG TRONG SPRITE RAM
    if (sprDepthCreated) {
      sprDepth.fillSprite(C_ABYSS_BG);
      const int rw = 14, rh = 76;
      sprDepth.drawRect(0, 0, rw, rh, C_BORDER_SUB);

      sprDepth.fillRect(1, 1, rw - 2, 24, C_AQUA);
      sprDepth.fillRect(1, 25, rw - 2, 24, C_SEL_ROW);
      sprDepth.fillRect(1, 49, rw - 2, rh - 50, C_HDR_BG);

      for (int d = 0; d <= 4; d++) {
        int my = (d * (rh - 2)) / 4;
        sprDepth.drawFastHLine(rw - 4, my, 4, C_WHITE);
      }

      int probeY = constrain((int)((uDepthM / 2.0f) * (rh - 8)), 0, rh - 8);
      uint16_t probeCol = uCT1Mud ? C_CORAL : (uCT2Home ? C_AQUA : C_MINT);
      sprDepth.fillRect(1, probeY, rw - 2, 6, probeCol);
      sprDepth.drawRect(1, probeY, rw - 2, 6, C_WHITE);

      sprDepth.pushSprite(126, 49);
    }

    tft.setTextPadding(48);
    tft.setTextColor(C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "%.2fm", uDepthM);
    tft.drawString(buf, 143, 49, 2);

    tft.setTextPadding(49);
    tft.setTextColor(C_AMBER, C_PANEL_BG);
    const char* dSrc = (uFlags2 & FLAG2_DEPTH_REAL_MS5837) ? "MS5837" :
                       ((uFlags2 & FLAG2_DEPTH_REAL_ENCODER) ? "AS5600" : "Est");
    snprintf(buf, sizeof(buf), "%s|%s", getAutoStageShortText(uAutoStage), dSrc);
    tft.drawString(buf, 143, 66, 1);

    // Semicircular VN-WQI Gauge Arc (0..100, center 213,68, R=13..18)
    tft.setTextPadding(0);
    tft.fillRect(194, 49, 39, 27, C_PANEL_BG);
    int wqiClamped = constrain(uWQI, 0, 100);
    uint16_t wqiCol = (wqiClamped >= 91) ? C_MINT : ((wqiClamped >= 76) ? C_AQUA : ((wqiClamped >= 51) ? C_AMBER : C_CORAL));
    bool hasWqiData = (uWQI > 0 || okPH || okTDS);
    for (int deg = 180; deg <= 360; deg += 4) {
      float rad = deg * 0.0174532925f;
      int pctAt = ((deg - 180) * 100) / 180;
      uint16_t segCol = (hasWqiData && pctAt <= wqiClamped) ? wqiCol : C_LED_OFF;
      tft.drawLine(213 + (int)(13.0f * cosf(rad)), 68 + (int)(13.0f * sinf(rad)),
                   213 + (int)(18.0f * cosf(rad)), 68 + (int)(18.0f * sinf(rad)), segCol);
    }
    tft.setTextColor(hasWqiData ? wqiCol : C_SLATE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "%d", uWQI);
    tft.drawString(buf, (uWQI >= 100) ? 204 : ((uWQI >= 10) ? 207 : 210), 57, 1);
    tft.setTextColor(C_SLATE, C_PANEL_BG);
    tft.drawString("WQI", 205, 67, 1);

    // 32-sample Mini Sparkline (pH=Mint & TDS=Aqua trend) at (143, 77, 90, 19)
    tft.fillRect(143, 77, 90, 19, C_ABYSS_BG);
    tft.drawRect(143, 77, 90, 19, C_BORDER_SUB);
    if (histInit) {
      const int startIdx = (GRAPH_PTS >= 32) ? (GRAPH_PTS - 32) : 0;
      const int nPts = GRAPH_PTS - startIdx;
      for (int i = 0; i < nPts - 1; i++) {
        int sx1 = 145 + (i * 86) / (nPts - 1);
        int sx2 = 145 + ((i + 1) * 86) / (nPts - 1);
        int ty1 = 94 - (int)(constrain(histTDS[startIdx + i] / 800.0f, 0.0f, 1.0f) * 15.0f);
        int ty2 = 94 - (int)(constrain(histTDS[startIdx + i + 1] / 800.0f, 0.0f, 1.0f) * 15.0f);
        int py1 = 94 - (int)(constrain((histPH[startIdx + i] - 5.0f) / 4.5f, 0.0f, 1.0f) * 15.0f);
        int py2 = 94 - (int)(constrain((histPH[startIdx + i + 1] - 5.0f) / 4.5f, 0.0f, 1.0f) * 15.0f);
        tft.drawLine(sx1, ty1, sx2, ty2, C_AQUA);
        tft.drawLine(sx1, py1, sx2, py2, C_MINT);
      }
    }

    tft.setTextPadding(90);
    bool okDIST_P1 = (uHwHealth & HW_OK_DIST) != 0;
    float frontCm = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;
    if (okDIST_P1 && frontCm > 1.0f && frontCm <= OBSTACLE_STOP_CM) {
      tft.setTextColor(C_CORAL, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "CAN! %.0f/%.0f/%.0f", frontCm, uDistLeftCm, uDistRightCm);
    } else if (okDIST_P1 && frontCm > 1.0f) {
      tft.setTextColor((frontCm <= OBSTACLE_WARN_CM) ? C_AMBER : C_AQUA, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "LD:%.0f L%.0f R%.0f", frontCm, uDistLeftCm, uDistRightCm);
    } else {
      tft.setTextColor(C_AQUA, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "Sol:%.0fW Bst:%.1f", uSolarW, uBoostV);
    }
    tft.drawString(buf, 143, 98, 1);

    // 3 thanh khoang cach LiDAR/JSN (L / LD / R)
    tft.setTextPadding(0);
    auto drawProxMicroBar = [&](int bx0, int bw0, const char* lbl, float cmVal) {
      float safeCm = (cmVal > 1.0f) ? constrain(cmVal, 0.0f, 300.0f) : 300.0f;
      int fw = (int)(((300.0f - safeCm) / 300.0f) * (bw0 - 2));
      if (cmVal > 1.0f && fw < 3) fw = 3;
      uint16_t pCol = (cmVal > 1.0f && cmVal <= OBSTACLE_STOP_CM) ? C_CORAL :
                      ((cmVal > 1.0f && cmVal <= OBSTACLE_WARN_CM) ? C_AMBER : C_MINT);
      tft.setTextColor(C_SLATE, C_PANEL_BG);
      tft.drawString(lbl, bx0, 108, 1);
      tft.fillRect(bx0, 117, bw0, 6, C_LED_OFF);
      if (okDIST_P1 && cmVal > 1.0f) tft.fillRect(bx0 + 1, 118, fw, 4, pCol);
    };
    drawProxMicroBar(143, 28, "L",  uDistLeftCm);
    drawProxMicroBar(174, 30, "LD", frontCm);
    drawProxMicroBar(207, 26, "R",  uDistRightCm);

    // 4 O CHI SO NUOC (Y = 136..234) voi con tro tam giac sac net
    tft.setTextPadding(62);
    if (okPH) {
      tft.setTextColor((uPH < 6.0f || uPH > 8.5f) ? C_CORAL : C_WHITE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "%.2f", uPH);
      tft.drawString(buf, 7, 148, 4);
    } else {
      tft.setTextColor(C_CORAL, C_PANEL_BG);
      tft.drawString("CHUA CAM", 8, 153, 2);
    }
    tft.setTextPadding(44);
    tft.setTextColor(okPH ? C_AQUA : C_SLATE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "DO:%.1f", uDO);
    tft.drawString(buf, 72, 148, 1);
    tft.setTextColor(okPH ? ((uFlags2 & FLAG2_CALIBRATED) ? C_MINT : C_AMBER) : C_CORAL, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "%d%%%s", doSatPct, (uFlags2 & FLAG2_CALIBRATED) ? " 3P" : "");
    tft.drawString(buf, 72, 160, 1);

    tft.fillRect(7, 171, 106, 9, C_PANEL_BG);
    if (okPH) {
      tft.fillRect(7, 176, 30, 3, C_CORAL);
      tft.fillRect(37, 176, 42, 3, C_MINT);
      tft.fillRect(79, 176, 34, 3, C_AQUA);
      int nX = constrain(7 + (int)((uPH / 14.0f) * 104.0f), 10, 110);
      tft.fillTriangle(nX - 3, 172, nX + 3, 172, nX, 176, C_WHITE);
    } else {
      tft.fillRect(7, 176, 106, 2, C_BORDER_SUB);
    }

    // O 2: TDS & EC
    tft.setTextPadding(62);
    if (okTDS) {
      tft.setTextColor(C_WHITE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "%.0f", uTDS);
      tft.drawString(buf, 126, 148, 4);
    } else {
      tft.setTextColor(C_CORAL, C_PANEL_BG);
      tft.drawString("CHUA CAM", 127, 153, 2);
    }
    tft.setTextPadding(46);
    tft.setTextColor(okTDS ? C_SLATE : C_CORAL, C_PANEL_BG);
    tft.drawString(okTDS ? "ppm" : "THIEU", 188, 148, 1);
    tft.setTextColor(okTDS ? C_AQUA : C_CORAL, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "EC:%.0f", uEC);
    tft.drawString(buf, 188, 160, 1);

    tft.fillRect(126, 171, 106, 9, C_PANEL_BG);
    if (okTDS) {
      tft.fillRect(126, 176, 24, 3, C_AQUA);
      tft.fillRect(150, 176, 44, 3, C_MINT);
      tft.fillRect(194, 176, 24, 3, C_AMBER);
      tft.fillRect(218, 176, 14, 3, C_CORAL);
      int nX = constrain(126 + (int)((uTDS / 800.0f) * 104.0f), 129, 229);
      tft.fillTriangle(nX - 3, 172, nX + 3, 172, nX, 176, C_WHITE);
    } else {
      tft.fillRect(126, 176, 106, 2, C_BORDER_SUB);
    }

    // O 3: NTU + RTCA status
    tft.setTextPadding(62);
    if (okNTU) {
      tft.setTextColor((uNTU > 100.0f) ? C_AMBER : C_WHITE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "%.0f", uNTU);
      tft.drawString(buf, 7, 198, 4);
    } else {
      tft.setTextColor(C_CORAL, C_PANEL_BG);
      tft.drawString("CHUA CAM", 8, 203, 2);
    }
    tft.setTextPadding(44);
    bool rtcaWarn = (uAlertFlags & ALERT_WATER_QUAL) != 0;
    tft.setTextColor(rtcaWarn ? C_CORAL : (okNTU ? C_AQUA : C_CORAL), C_PANEL_BG);
    tft.drawString(rtcaWarn ? "RTCA!" : "NTU", 72, 198, 1);
    tft.setTextColor(okNTU ? ((uNTU <= 50.0f) ? C_MINT : C_AMBER) : C_CORAL, C_PANEL_BG);
    tft.drawString(okNTU ? ((uNTU <= 50.0f) ? "TRONG" : "DUC") : "THIEU", 72, 210, 1);

    tft.fillRect(7, 222, 106, 9, C_PANEL_BG);
    if (okNTU) {
      tft.fillRect(7, 227, 26, 3, C_AQUA);
      tft.fillRect(33, 227, 38, 3, C_MINT);
      tft.fillRect(71, 227, 26, 3, C_AMBER);
      tft.fillRect(97, 227, 16, 3, C_CORAL);
      int nX = constrain(7 + (int)((uNTU / 150.0f) * 104.0f), 10, 110);
      tft.fillTriangle(nX - 3, 223, nX + 3, 223, nX, 227, C_WHITE);
    } else {
      tft.fillRect(7, 227, 106, 2, C_BORDER_SUB);
    }

    // O 4: Nhiet do DS18B20
    tft.setTextPadding(62);
    if (okDS) {
      tft.setTextColor(C_WHITE, C_PANEL_BG);
      snprintf(buf, sizeof(buf), "%.1f", uTemp);
      tft.drawString(buf, 126, 198, 4);
    } else {
      tft.setTextColor(C_CORAL, C_PANEL_BG);
      tft.drawString("CHUA CAM", 127, 203, 2);
    }
    tft.setTextPadding(48);
    tft.setTextColor(okDS ? C_AMBER : C_CORAL, C_PANEL_BG);
    tft.drawString(okDS ? "oC" : "THIEU", 188, 198, 1);
    tft.setTextColor(C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "S:%.0f G:%.0f", uS3ChipTemp, uGcsChipTemp);
    tft.drawString(buf, 172, 210, 1);

    tft.fillRect(126, 222, 106, 9, C_PANEL_BG);
    if (okDS) {
      tft.fillRect(126, 227, 26, 3, C_AQUA);
      tft.fillRect(152, 227, 52, 3, C_MINT);
      tft.fillRect(204, 227, 28, 3, C_CORAL);
      int nX = constrain(126 + (int)(((uTemp - 15.0f) / 25.0f) * 104.0f), 129, 229);
      tft.fillTriangle(nX - 3, 223, nX + 3, 223, nX, 227, C_WHITE);
    } else {
      tft.fillRect(126, 227, 106, 2, C_BORDER_SUB);
    }

    tft.setTextPadding(0);
  } else if (currentPage == 1) {
    // =====================================================================
    // TRANG 2/7: DO THI THOI GIAN THUC & HO SO DO 3 TANG NUOC + PHAN TANG
    // =====================================================================
    drawRealtimeSparklineGraph();

    tft.setTextPadding(224);
    tft.setTextColor(C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "DO:%.1f EC:%.0f Sau:%.2fm WQI:%d",
             uDO, uEC, uDepthM, uWQI);
    tft.drawString(buf, 8, 118, 1);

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
        snprintf(buf, sizeof(buf), "CHUA DO %s", depTag);
      }
      tft.drawString(buf, 43, ly + 3, 1);
    };
    drawLayerCard(164, "0.3m", C_AQUA,  gcsLayerSurf);
    drawLayerCard(182, "1.0m", C_MINT,  gcsLayerMid);
    drawLayerCard(200, "1.8m", C_AMBER, gcsLayerBot);

    // Bieu do cot doc so sanh 3 tang nhiet do (AMBER) & DO (MINT) (X=192..233, Y=163..214)
    tft.setTextPadding(0);
    tft.fillRect(192, 163, 41, 51, C_ABYSS_BG);
    tft.drawRect(192, 163, 41, 51, C_BORDER_SUB);
    const WaterLayerSample* layers[3] = {&gcsLayerSurf, &gcsLayerMid, &gcsLayerBot};
    const char* lTags[3] = {"M", "G", "D"};
    for (int i = 0; i < 3; i++) {
      int gx = 195 + i * 13;
      if (layers[i]->valid) {
        int hT = constrain((int)(((layers[i]->temp - 15.0f) / 25.0f) * 36.0f), 2, 36);
        int hD = constrain((int)((layers[i]->doMgL / 12.0f) * 36.0f), 2, 36);
        tft.fillRect(gx,     202 - hT, 4, hT, C_AMBER);
        tft.fillRect(gx + 5, 202 - hD, 4, hD, C_MINT);
      } else {
        tft.fillRect(gx,     200, 4, 2, C_BORDER_SUB);
        tft.fillRect(gx + 5, 200, 4, 2, C_BORDER_SUB);
      }
      tft.setTextColor(C_SLATE, C_ABYSS_BG);
      tft.drawString(lTags[i], gx + 2, 204, 1);
    }

    // Banner canh bao di thuong phan tang nuoc (evaluateStratificationProfile)
    StratificationDiag strat = evaluateStratificationProfile(gcsLayerSurf, gcsLayerMid, gcsLayerBot);
    uint16_t stBg = C_TAB_IDLE, stFg = C_SLATE;
    if (!strat.valid) {
      snprintf(buf, sizeof(buf), "TT:%s | CHO DU 3 TANG (%s)",
               getAutoStageShortText(uAutoStage), getQcvn08Classification(uWQI, uPH, uTDS, uNTU, uDO));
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
    tft.fillRoundRect(7, 217, 226, 13, 2, stBg);
    if (!strat.valid) tft.drawRoundRect(7, 217, 226, 13, 2, C_BORDER_SUB);
    tft.setTextColor(stFg, stBg);
    tft.drawString(buf, 11, 220, 1);

    tft.setTextPadding(0);
  } else if (currentPage == 2) {
    // =====================================================================
    // TRANG 3/7: MA TRAN 14 LINH KIEN + LORA ADR + VSPI BENCH + STRAPPING
    // =====================================================================
    bool okDIST  = (uHwHealth & HW_OK_DIST)  != 0;
    bool okSOLAR = (uHwHealth & HW_OK_SOLAR) != 0;
    bool okBOOST = (uHwHealth & HW_OK_BOOST) != 0;

    auto drawHwBadge = [&](int x, int y, const char* txt, bool ok, uint16_t bitMask) {
      bool sat = (uAdcFault & bitMask) != 0;
      uint16_t dotCol = ok ? C_MINT : (sat ? C_AMBER : C_CORAL);
      tft.fillRect(x, y + 1, 5, 6, dotCol);
      tft.setTextPadding(102);
      tft.setTextColor(ok ? C_WHITE : (sat ? C_AMBER : C_SLATE), C_PANEL_BG);
      tft.drawString(txt, x + 7, y, 1);
    };

    char c1[24], c2[24];
    if (okDS) snprintf(c1, sizeof(c1), "1.DS:%.1fC", uTemp); else strcpy(c1, "1.DS:NO");
    if (okGY) snprintf(c2, sizeof(c2), "8.GY:%dd", (int)uHeading); else strcpy(c2, "8.GY:NO");
    drawHwBadge(7, 50, c1, okDS, HW_OK_DS18B20);  drawHwBadge(124, 50, c2, okGY, HW_OK_GY271);

    if (okPH) snprintf(c1, sizeof(c1), "2.pH:%.2f", uPH); else strcpy(c1, "2.pH:NO");
    snprintf(c2, sizeof(c2), "9.RF:%ddB", uRSSI);
    drawHwBadge(7, 64, c1, okPH, HW_OK_PH);       drawHwBadge(124, 64, c2, okLORA, HW_OK_LORA);

    snprintf(c1, sizeof(c1), "3.TDS:%.0f", okTDS ? uTDS : 0.0f); if (!okTDS) strcpy(c1, "3.TDS:NO");
    snprintf(c2, sizeof(c2), "10.4G:%s", okSIM ? "OK" : "OFF");
    drawHwBadge(7, 78, c1, okTDS, HW_OK_TDS);     drawHwBadge(124, 78, c2, okSIM, HW_OK_SIM4G);

    snprintf(c1, sizeof(c1), "4.NTU:%.0f", okNTU ? uNTU : 0.0f); if (!okNTU) strcpy(c1, "4.NTU:NO");
    snprintf(c2, sizeof(c2), "11.GPS:%uSV", uSats); if (!okGPS) strcpy(c2, "11.GPS:NO");
    drawHwBadge(7, 92, c1, okNTU, HW_OK_NTU);     drawHwBadge(124, 92, c2, okGPS, HW_OK_GPS);

    snprintf(c1, sizeof(c1), "5.ACS:%.2fA", okACS ? uAmp : 0.0f); if (!okACS) strcpy(c1, "5.ACS:NO");
    float frontCm = (uDistFrontCm > 1.0f) ? uDistFrontCm : uDistCm;
    snprintf(c2, sizeof(c2), "12.LD/JS:%.0f", okDIST ? frontCm : 0.0f); if (!okDIST) strcpy(c2, "12.LD/JS:NO");
    drawHwBadge(7, 106, c1, okACS, HW_OK_ACS712); drawHwBadge(124, 106, c2, okDIST, HW_OK_DIST);

    snprintf(c1, sizeof(c1), "6.Pin:%.2fV", okBAT ? uBat : 0.0f); if (!okBAT) strcpy(c1, "6.Pin:NO");
    snprintf(c2, sizeof(c2), "13.SOL:%.1fW", uSolarW);
    drawHwBadge(7, 120, c1, okBAT, HW_OK_BAT3S);  drawHwBadge(124, 120, c2, okSOLAR, HW_OK_SOLAR);

    snprintf(c1, sizeof(c1), "7.MPU:%.1fd", okMPU ? max(fabsf(uRoll), fabsf(uPitch)) : 0.0f); if (!okMPU) strcpy(c1, "7.MPU:NO");
    snprintf(c2, sizeof(c2), "14.BST:%.1fV", uBoostV);
    drawHwBadge(7, 134, c1, okMPU, HW_OK_MPU6050); drawHwBadge(124, 134, c2, okBOOST, HW_OK_BOOST);

    drawTriLinkBar(8, 161);

    // Dual Signal Bars (LoRa RSSI/SNR + Hot-Plug Badge | 4G LTE + Loss%)
    tft.setTextPadding(0);
    int rssiPct = constrain(((uRSSI + 120) * 100) / 65, 0, 100);
    uint16_t rfCol = !gcsLoraReady ? C_CORAL : ((rssiPct >= 55) ? C_MINT : ((rssiPct >= 25) ? C_AMBER : C_CORAL));
    tft.fillRect(8, 174, 34, 8, C_LED_OFF);
    tft.drawRect(8, 174, 34, 8, C_BORDER_SUB);
    int rfFill = (rssiPct * 32) / 100;
    if (gcsLoraReady && rfFill > 0) tft.fillRect(9, 175, rfFill, 6, rfCol);

    tft.setTextPadding(46);
    tft.setTextColor(rfCol, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "%dd/%.0f", uRSSI, isfinite(uSNR) ? uSNR : 0.0f);
    tft.drawString(buf, 44, 174, 1);

    tft.setTextPadding(0);
    uint16_t hpBg = gcsLoraReady ? C_MINT : C_CORAL;
    tft.fillRoundRect(91, 173, 33, 10, 2, hpBg);
    tft.setTextColor(C_BLACK, hpBg);
    tft.drawString(gcsLoraReady ? "RF:OK" : "NO-RF", 93, 174, 1);

    uint16_t lteBg = okSIM ? C_MINT : C_TAB_IDLE;
    tft.fillRoundRect(127, 173, 34, 10, 2, lteBg);
    if (!okSIM) tft.drawRoundRect(127, 173, 34, 10, 2, C_BORDER_SUB);
    tft.setTextColor(okSIM ? C_BLACK : C_SLATE, lteBg);
    tft.drawString(okSIM ? "4G:ON" : "4G:OF", 129, 174, 1);

    float pktTotal = (float)(rxPacketCount + gcsPktDropCount);
    float lossPct  = (pktTotal > 0.0f) ? (100.0f * (float)gcsPktDropCount / pktTotal) : 0.0f;
    tft.setTextPadding(68);
    tft.setTextColor((lossPct >= 5.0f) ? C_CORAL : C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "Loss:%.1f%%", lossPct);
    tft.drawString(buf, 164, 174, 1);

    LoraProfileDef lpCur = getLoraProfileDef(gcsLoraProfile);
    tft.setTextPadding(224);
    tft.setTextColor(C_WHITE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "VSPI:%lums STRAP:%02X P%u/%luk %s",
             (unsigned long)gcsTftDrawLastMs, (unsigned int)gcsBootStrapMask,
             (unsigned int)gcsLoraProfile, (unsigned long)(lpCur.bwHz / 1000UL),
             getActiveLinkTierName((uint8_t)gcsActiveLinkTier));
    tft.drawString(buf, 8, 185, 1);

    // 4-line rolling gcsSysLog Console (Y = 195..231)
    char logSnap[4][42];
    portENTER_CRITICAL(&gcsDataMux);
    memcpy(logSnap, gcsSysLog, sizeof(logSnap));
    portEXIT_CRITICAL(&gcsDataMux);

    tft.setTextPadding(0);
    tft.fillRect(7, 195, 226, 36, C_ABYSS_BG);
    tft.drawRect(7, 195, 226, 36, C_BORDER_SUB);
    for (int li = 0; li < 4; li++) {
      int ly = 197 + li * 8;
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
    tft.setTextPadding(0);
  } else if (currentPage == 3) {
    // =====================================================================
    // TRANG 4/7: BAN DO 3D LONG HO & DONG CO KEP L298N
    // =====================================================================
    draw3DWaterMapTFT(mPWM, rAng);
  } else if (currentPage == 4) {
    // =====================================================================
    // TRANG 5/7: RADAR LA BAN 360d + LIDAR & 3x JSN-SR04T
    // =====================================================================
    drawRadarAutopilotTFT();
  } else if (currentPage == 5) {
    // =====================================================================
    // TRANG 6/7: TOAN BO THONG SO BO MACH ESP32-S3 & WIFI COCKPIT
    // =====================================================================
    tft.setTextPadding(224);

    // Block 1: Dien ap ADC thuc 5 kenh S3 (Y = 49..80)
    tft.setTextColor(C_WHITE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "pH(G7):%4umV  | TDS(G4):%4umV", (unsigned)uPhMv, (unsigned)uTdsMv);
    tft.drawString(buf, 8, 49, 1);
    snprintf(buf, sizeof(buf), "NTU(G5):%4umV | ACS(G8):%4umV", (unsigned)uNtuMv, (unsigned)uAcsMv);
    tft.drawString(buf, 8, 60, 1);
    tft.setTextColor(uAdcFault ? C_CORAL : C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "Pin:%4umV pH-Slp:%u%% F:%02X", (unsigned)uBatMv, (unsigned)uPhSlopePct, uAdcFault);
    tft.drawString(buf, 8, 71, 1);

    // Block 2: He thong nang luong & PowerState + mini bars (Y = 99..130)
    static const char* PWR_TXT[8] = {"BINH_THG", "SAC_SOLAR", "SOL_DAY", "BOOST_ON", "SOL_ECO", "RTH_PIN", "CAT_T3", "NE_CAN"};
    const char* pTxt = (uPowerState < 8) ? PWR_TXT[uPowerState] : "N/A";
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
    tft.setTextColor(C_WHITE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "Pin:%.2fV SOC:%d%%(%dS) %+.1fA", uBat, bPct, cells, dAmp);
    tft.drawString(buf, 8, 99, 1);
    drawMiniGauge(182, 100, 50, bPct, (bPct >= 50) ? C_MINT : ((bPct >= 20) ? C_AMBER : C_CORAL));

    float netW = uSolarW - uPowerWatt;
    tft.setTextColor((netW >= 0.0f) ? C_MINT : C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "Tai:%.1f Sol:%.1f Net:%+.1fW", uPowerWatt, uSolarW, netW);
    tft.drawString(buf, 8, 110, 1);
    drawMiniGauge(182, 111, 50, (int)roundf((uSolarW / 20.0f) * 100.0f), C_AMBER);

    tft.setTextPadding(224);
    tft.setTextColor(C_AMBER, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "Bst:%.1fV %.1fWh | %s", uBoostV, uEnergyWh, pTxt);
    tft.drawString(buf, 8, 121, 1);

    // Block 3: Bo xu ly kep & Wi-Fi Direct / Web Cockpit + MCU Heap bar (Y = 149..179)
    bool hasExtBoard = (uS3HeapKb > 0);
    bool s3Ota = hasExtBoard && ((uS3BoardFlags & USV_BFLAG_WIFI_OTA_ON) != 0);
    bool s3Ads = hasExtBoard && ((uS3BoardFlags & USV_BFLAG_ADS1115_ACTIVE) != 0);
    bool s3Eco = hasExtBoard ? ((uS3BoardFlags & USV_BFLAG_SOLAR_ECO) != 0) : gcsSolarEcoRequested;
    uint8_t s3Pwm = (uint8_t)(uS3BoardFlags >> 8);
    tft.setTextPadding(170);
    tft.setTextColor(C_WHITE, C_PANEL_BG);
    if ((uCtBits & 0x08) || uThermalMaxC > 1.0f) {
      snprintf(buf, sizeof(buf), "S3:%.0fC Th:%.1fC %uK OTA:%s",
               uS3ChipTemp, uThermalMaxC, (unsigned)uS3HeapKb, s3Ota ? "ON" : "OF");
    } else {
      snprintf(buf, sizeof(buf), "S3:%.0fC %uK OTA:%s ADS:%s",
               uS3ChipTemp, (unsigned)uS3HeapKb, s3Ota ? "ON" : "OF", s3Ads ? "16" : "12");
    }
    tft.drawString(buf, 8, 149, 1);
    drawMiniGauge(182, 150, 50, (int)roundf((uS3HeapKb / 240.0f) * 100.0f), C_AQUA);

    bool staOk = (WiFi.status() == WL_CONNECTED);
    tft.setTextPadding(224);
    tft.setTextColor(C_MINT, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "GCS:%.0fC %luK RX:%lu TX:%lu Eco:%s S:%u",
             uGcsChipTemp, (unsigned long)(ESP.getFreeHeap() / 1024UL),
             (unsigned long)rxPacketCount, (unsigned long)txCmdCount, s3Eco ? "1" : "0", (unsigned)s3Pwm);
    tft.drawString(buf, 8, 160, 1);
    tft.setTextColor(C_AQUA, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "http://%s/cockpit",
             staOk ? WiFi.localIP().toString().c_str() : "192.168.4.1");
    tft.drawString(buf, 8, 171, 1);

    // Block 4: Joystick ADC, 11 nut bam tactile keycaps & Strap mask (Y = 197..230)
    tft.setTextColor(C_WHITE, C_PANEL_BG);
    snprintf(buf, sizeof(buf), "J1Y:%.0f X:%.0f J2:%.0f ST:0x%02X",
             readJoystickFastMv(JOY1_VRY_PIN), readJoystickFastMv(JOY1_VRX_PIN),
             readJoystickFastMv(JOY2_VRY_PIN), (unsigned int)gcsBootStrapMask);
    tft.drawString(buf, 8, 197, 1);

    tft.setTextPadding(0);
    const int swPins[7] = {SW1_MOTOR_FWD, SW2_MOTOR_REV, SW3_RUDDER_LEFT, SW4_RUDDER_RIGHT, SW5_WINCH_DOWN, SW6_WINCH_HOME, SW7_PAGE_AUTO};
    for (int i = 0; i < 7; i++) {
      int sx = 8 + i * 32;
      bool down = (i == 3 && sw4DisabledConflict) ? false : (digitalRead(swPins[i]) == LOW);
      uint16_t bg = (i == 3 && sw4DisabledConflict) ? C_CORAL : (down ? C_MINT : C_TAB_IDLE);
      uint16_t bd = (i == 3 && sw4DisabledConflict) ? C_CORAL : (down ? C_WHITE : C_BORDER_SUB);
      tft.fillRoundRect(sx, 208, 30, 11, 2, bg);
      tft.drawRoundRect(sx, 208, 30, 11, 2, bd);
      tft.setTextColor((down || (i == 3 && sw4DisabledConflict)) ? C_BLACK : C_SLATE, bg);
      char sl[8]; snprintf(sl, sizeof(sl), "SW%d", i + 1);
      tft.drawString(sl, sx + 5, 210, 1);
    }

    const int bPinsShow[4] = {BTN1_ANCHOR_HOME, BTN2_RTH_HEADING, BTN3_AUTO_GEAR, BTN4_SONAR_ECO_TARE};
    for (int i = 0; i < 4; i++) {
      int bx = 8 + i * 56;
      bool down = btnHwSafe[i] && (digitalRead(bPinsShow[i]) == LOW);
      uint16_t bg = !btnHwSafe[i] ? C_CORAL : (down ? C_MINT : C_HDR_BG);
      uint16_t bd = !btnHwSafe[i] ? C_CORAL : (down ? C_WHITE : C_AQUA);
      tft.fillRoundRect(bx, 221, 54, 11, 2, bg);
      tft.drawRoundRect(bx, 221, 54, 11, 2, bd);
      tft.setTextColor(down ? C_BLACK : (btnHwSafe[i] ? C_AQUA : C_WHITE), bg);
      char bl[12]; snprintf(bl, sizeof(bl), "B%d:G%d", i + 1, bPinsShow[i]);
      tft.drawString(bl, bx + 4, 223, 1);
    }
    tft.setTextPadding(0);
  } else {
    // =====================================================================
    // TRANG 7/7: MENU DIEU KHIEN NHANH TOAN BO TINH NANG
    // =====================================================================
    drawMenuPageTFT();
  }
}
