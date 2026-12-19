#pragma once
#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "person_model_weights.h"

struct TinyPersonResult {
  uint8_t probPct;       // Xac suat nguoi (0..100%)
  bool    detected;      // probPct >= threshold
  uint8_t boxX;          // Khung CAM (%) 0..100
  uint8_t boxY;          // Khung CAM (%) 0..100
  uint8_t boxW;          // Chieu rong CAM (%)
  uint8_t boxH;          // Chieu cao CAM (%)
  uint16_t inferMs;      // Thoi gian suy luan thuc te (ms)
};

namespace tinyml_person_internal {

inline int8_t rdI8(const int8_t* p, size_t idx) {
  return (int8_t)pgm_read_byte((const void*)(p + idx));
}

inline int32_t rdI32(const int32_t* p, size_t idx) {
  uint32_t raw = pgm_read_dword((const void*)(p + idx));
  int32_t val = 0;
  memcpy(&val, &raw, sizeof(val));
  return val;
}

inline int8_t clampQ(int32_t v) {
  if (v < 0) return 0;
  if (v > 127) return 127;
  return (int8_t)v;
}

template<int C_IN, int H_IN, int W_IN, int C_OUT, int H_OUT, int W_OUT, int STRIDE>
inline void conv3x3Pad1Relu(const int8_t* x, const int8_t* w, const int32_t* b, float requant, int8_t* out) {
  for (int oc = 0; oc < C_OUT; oc++) {
    int32_t bias = rdI32(b, (size_t)oc);
    size_t wOcBase = (size_t)oc * (size_t)C_IN * 9U;
    int oOcBase = oc * H_OUT * W_OUT;
    for (int oy = 0; oy < H_OUT; oy++) {
      int iy0 = oy * STRIDE - 1;
      for (int ox = 0; ox < W_OUT; ox++) {
        int ix0 = ox * STRIDE - 1;
        int32_t acc = bias;
        for (int ic = 0; ic < C_IN; ic++) {
          size_t wIcBase = wOcBase + (size_t)ic * 9U;
          int xIcBase = ic * H_IN * W_IN;
          for (int ky = 0; ky < 3; ky++) {
            int iy = iy0 + ky;
            if (iy < 0 || iy >= H_IN) continue;
            int rowBase = xIcBase + iy * W_IN;
            size_t wkRow = wIcBase + (size_t)ky * 3U;
            for (int kx = 0; kx < 3; kx++) {
              int ix = ix0 + kx;
              if (ix < 0 || ix >= W_IN) continue;
              acc += (int32_t)x[rowBase + ix] * (int32_t)rdI8(w, wkRow + (size_t)kx);
            }
          }
        }
        out[oOcBase + oy * W_OUT + ox] = (acc <= 0) ? 0 : clampQ((int32_t)lroundf((float)acc * requant));
      }
    }
  }
}

template<int CH, int H_IN, int W_IN, int H_OUT, int W_OUT, int STRIDE>
inline void dwConv3x3Pad1Relu(const int8_t* x, const int8_t* w, const int32_t* b, float requant, int8_t* out) {
  for (int ch = 0; ch < CH; ch++) {
    int32_t bias = rdI32(b, (size_t)ch);
    size_t wBase = (size_t)ch * 9U;
    int xBase = ch * H_IN * W_IN;
    int oBase = ch * H_OUT * W_OUT;
    for (int oy = 0; oy < H_OUT; oy++) {
      int iy0 = oy * STRIDE - 1;
      for (int ox = 0; ox < W_OUT; ox++) {
        int ix0 = ox * STRIDE - 1;
        int32_t acc = bias;
        for (int ky = 0; ky < 3; ky++) {
          int iy = iy0 + ky;
          if (iy < 0 || iy >= H_IN) continue;
          int rowBase = xBase + iy * W_IN;
          size_t wkRow = wBase + (size_t)ky * 3U;
          for (int kx = 0; kx < 3; kx++) {
            int ix = ix0 + kx;
            if (ix < 0 || ix >= W_IN) continue;
            acc += (int32_t)x[rowBase + ix] * (int32_t)rdI8(w, wkRow + (size_t)kx);
          }
        }
        out[oBase + oy * W_OUT + ox] = (acc <= 0) ? 0 : clampQ((int32_t)lroundf((float)acc * requant));
      }
    }
  }
}

template<int C_IN, int C_OUT, int H, int W>
inline void pwConv1x1Relu(const int8_t* x, const int8_t* w, const int32_t* b, float requant, int8_t* out) {
  const int spatial = H * W;
  for (int oc = 0; oc < C_OUT; oc++) {
    int32_t bias = rdI32(b, (size_t)oc);
    size_t wBase = (size_t)oc * (size_t)C_IN;
    int oBase = oc * spatial;
    for (int s = 0; s < spatial; s++) {
      int32_t acc = bias;
      for (int ic = 0; ic < C_IN; ic++) {
        acc += (int32_t)x[ic * spatial + s] * (int32_t)rdI8(w, wBase + (size_t)ic);
      }
      out[oBase + s] = (acc <= 0) ? 0 : clampQ((int32_t)lroundf((float)acc * requant));
    }
  }
}

} // namespace tinyml_person_internal

// Run INT8 TinyPersonNet on fmt2rgb888() BGR888 frame buffer (< 3 KB static scratch)
inline bool tinymlInferPersonFromBgr888(const uint8_t* bgr, uint16_t srcW, uint16_t srcH,
                                         TinyPersonResult& out, uint8_t thresholdPct = 58) {
  memset(&out, 0, sizeof(out));
  if (!bgr || srcW < PERSON_INPUT_W || srcH < PERSON_INPUT_H) return false;
  uint32_t t0 = millis();

  // Static scratch buffers (reused on Core 1 / locked caller) -> zero heap malloc!
  static int8_t bufIn[3 * 24 * 24];   // 1,728 B
  static int8_t bufA[8 * 12 * 12];    // 1,152 B
  static int8_t bufB[16 * 6 * 6];     //   576 B (shared DW/PW scratch)
  static int8_t bufC[24 * 3 * 3];     //   216 B

  // True box-average resize BGR888 -> RGB888 24x24 INT8 (matching cv2.INTER_AREA without stride aliasing)
  for (uint16_t ty = 0; ty < PERSON_INPUT_H; ty++) {
    uint16_t yStart = (uint16_t)(((uint32_t)ty * srcH) / PERSON_INPUT_H);
    uint16_t yEnd   = max<uint16_t>(yStart + 1, (uint16_t)(((uint32_t)(ty + 1U) * srcH) / PERSON_INPUT_H));
    uint16_t binH   = (uint16_t)(yEnd - yStart);
    uint16_t stepY  = (binH > 8U) ? (uint16_t)(binH / 4U) : 1U;
    for (uint16_t tx = 0; tx < PERSON_INPUT_W; tx++) {
      uint16_t xStart = (uint16_t)(((uint32_t)tx * srcW) / PERSON_INPUT_W);
      uint16_t xEnd   = max<uint16_t>(xStart + 1, (uint16_t)(((uint32_t)(tx + 1U) * srcW) / PERSON_INPUT_W));
      uint16_t binW   = (uint16_t)(xEnd - xStart);
      uint16_t stepX  = (binW > 8U) ? (uint16_t)(binW / 4U) : 1U;
      uint32_t sR = 0, sG = 0, sB = 0, cnt = 0;
      for (uint16_t sy = yStart; sy < yEnd; sy += stepY) {
        for (uint16_t sx = xStart; sx < xEnd; sx += stepX) {
          size_t idx = ((size_t)sy * srcW + sx) * 3U;
          sB += bgr[idx];
          sG += bgr[idx + 1];
          sR += bgr[idx + 2];
          cnt++;
        }
      }
      if (cnt == 0) cnt = 1;
      int rQ = constrain((int)(sR / cnt) - 128, -127, 127);
      int gQ = constrain((int)(sG / cnt) - 128, -127, 127);
      int bQ = constrain((int)(sB / cnt) - 128, -127, 127);
      int dstIdx = (int)ty * PERSON_INPUT_W + (int)tx;
      bufIn[0 * 576 + dstIdx] = (int8_t)rQ;
      bufIn[1 * 576 + dstIdx] = (int8_t)gQ;
      bufIn[2 * 576 + dstIdx] = (int8_t)bQ;
    }
  }

  using namespace tinyml_person_internal;
  conv3x3Pad1Relu<3, 24, 24, 8, 12, 12, 2>(bufIn, TINY_C1_W, TINY_C1_B, TINY_C1_REQUANT, bufA);
  dwConv3x3Pad1Relu<8, 12, 12, 6, 6, 2>(bufA, TINY_DW2_W, TINY_DW2_B, TINY_DW2_REQUANT, bufB);
  pwConv1x1Relu<8, 16, 6, 6>(bufB, TINY_PW2_W, TINY_PW2_B, TINY_PW2_REQUANT, bufA);
  dwConv3x3Pad1Relu<16, 6, 6, 3, 3, 2>(bufA, TINY_DW3_W, TINY_DW3_B, TINY_DW3_REQUANT, bufB);
  pwConv1x1Relu<16, 24, 3, 3>(bufB, TINY_PW3_W, TINY_PW3_B, TINY_PW3_REQUANT, bufC);

  int32_t gap[24];
  for (int ch = 0; ch < 24; ch++) {
    int32_t s = 0;
    int base = ch * 9;
    for (int i = 0; i < 9; i++) s += (int32_t)bufC[base + i];
    gap[ch] = (int32_t)lroundf((float)s / 9.0f);
  }

  float logits[2];
  for (int cls = 0; cls < 2; cls++) {
    int32_t acc = rdI32(TINY_HEAD_B, (size_t)cls);
    size_t wBase = (size_t)cls * 24U;
    for (int ch = 0; ch < 24; ch++) {
      acc += gap[ch] * (int32_t)rdI8(TINY_HEAD_W, wBase + (size_t)ch);
    }
    logits[cls] = (float)acc * TINY_HEAD_SCALE;
  }

  float maxLogit = max(logits[0], logits[1]);
  float e0 = expf(logits[0] - maxLogit);
  float e1 = expf(logits[1] - maxLogit);
  float probPerson = e1 / (e0 + e1 + 1e-7f);
  out.probPct  = (uint8_t)constrain((int)lroundf(probPerson * 100.0f), 0, 100);
  out.detected = (out.probPct >= thresholdPct);

  // 3x3 Class Activation Map (CAM) for person class localization in 0..100% coords
  float cam[9];
  float camMax = -1e9f;
  int bestCell = 4;
  for (int cell = 0; cell < 9; cell++) {
    float diffAcc = 0.0f;
    for (int ch = 0; ch < 24; ch++) {
      int32_t wDiff = (int32_t)rdI8(TINY_HEAD_W, 24U + (size_t)ch) - (int32_t)rdI8(TINY_HEAD_W, (size_t)ch);
      diffAcc += (float)bufC[ch * 9 + cell] * (float)wDiff;
    }
    cam[cell] = diffAcc;
    if (diffAcc > camMax) {
      camMax = diffAcc;
      bestCell = cell;
    }
  }
  int minGx = 2, maxGx = 0, minGy = 2, maxGy = 0;
  float camGate = (camMax > 0.0f) ? (camMax * 0.55f) : camMax;
  for (int gy = 0; gy < 3; gy++) {
    for (int gx = 0; gx < 3; gx++) {
      if (cam[gy * 3 + gx] >= camGate || (gy * 3 + gx) == bestCell) {
        if (gx < minGx) minGx = gx;
        if (gx > maxGx) maxGx = gx;
        if (gy < minGy) minGy = gy;
        if (gy > maxGy) maxGy = gy;
      }
    }
  }
  out.boxX = (uint8_t)constrain((minGx * 33) + 2, 0, 90);
  out.boxY = (uint8_t)constrain((minGy * 33) + 2, 0, 90);
  out.boxW = (uint8_t)constrain(((maxGx - minGx + 1) * 33) - 4, 18, 96);
  out.boxH = (uint8_t)constrain(((maxGy - minGy + 1) * 33) - 4, 18, 96);
  out.inferMs = (uint16_t)min<uint32_t>(65535UL, millis() - t0);
  return true;
}

inline void tinymlDrawPersonBoxBgr565(uint16_t* fb, uint16_t w, uint16_t h, const TinyPersonResult& res) {
  if (!fb || !res.detected || w < 16 || h < 16) return;
  int x0 = constrain((int)res.boxX * (int)w / 100, 1, (int)w - 8);
  int y0 = constrain((int)res.boxY * (int)h / 100, 1, (int)h - 8);
  int maxW = max(1, (int)w - x0 - 1);
  int maxH = max(1, (int)h - y0 - 1);
  int bw = constrain((int)res.boxW * (int)w / 100, min(10, maxW), maxW);
  int bh = constrain((int)res.boxH * (int)h / 100, min(10, maxH), maxH);
  int x1 = x0 + bw;
  int y1 = y0 + bh;
  // BGR565 coral/red alert box (B=0x07, G=0x15, R=0x1F => (0x07<<11)|(0x15<<5)|0x1F = 0x3ABF)
  const uint16_t boxCol = 0x3ABFU;
  for (int x = x0; x <= x1; x++) {
    fb[(size_t)y0 * w + x] = boxCol;
    fb[(size_t)y1 * w + x] = boxCol;
    if (y0 + 1 < h) fb[(size_t)(y0 + 1) * w + x] = boxCol;
    if (y1 - 1 >= 0) fb[(size_t)(y1 - 1) * w + x] = boxCol;
  }
  for (int y = y0; y <= y1; y++) {
    fb[(size_t)y * w + x0] = boxCol;
    fb[(size_t)y * w + x1] = boxCol;
    if (x0 + 1 < w) fb[(size_t)y * w + (x0 + 1)] = boxCol;
    if (x1 - 1 >= 0) fb[(size_t)y * w + (x1 - 1)] = boxCol;
  }
}
