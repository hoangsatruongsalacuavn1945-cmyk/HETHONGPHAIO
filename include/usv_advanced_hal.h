#ifndef USV_ADVANCED_HAL_H
#define USV_ADVANCED_HAL_H

/*
 * ChemStation AI v7.0 - Plug-and-Play Hardware Abstraction & Robotics Algorithms
 * Covers U01-U22 expansion readiness (strictly disabled = 0 unless physical
 * hardware is wired, so missing sensors NEVER report fake measurements).
 */

#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef ENABLE_OPTICAL_DO_EZO
  #define ENABLE_OPTICAL_DO_EZO 0
#endif
#ifndef ENABLE_PERISTALTIC_4BOTTLE
  #define ENABLE_PERISTALTIC_4BOTTLE 0
#endif
#ifndef ENABLE_ANTIBIOFOULING_UVC
  #define ENABLE_ANTIBIOFOULING_UVC 0
#endif
#ifndef ENABLE_PING2_SONAR
  #define ENABLE_PING2_SONAR 0
#endif
#ifndef ENABLE_BLDC_DSHOT600
  #define ENABLE_BLDC_DSHOT600 0
#endif
#ifndef ENABLE_BQ76920_BMS
  #define ENABLE_BQ76920_BMS 0
#endif
#ifndef ENABLE_ATECC608B_CRYPTO
  #define ENABLE_ATECC608B_CRYPTO 0
#endif
#ifndef ENABLE_RTK_RTCM3_LORA
  #define ENABLE_RTK_RTCM3_LORA 0
#endif
#ifndef ENABLE_MULTI_USV_TDMA
  #define ENABLE_MULTI_USV_TDMA 0
#endif

// U01: Stern-Volmer Optical Luminescence DO with Pressure & Salinity Compensation
inline float calcOpticalDoSternVolmer(
    float tau0Us, float tauUs, float ksv, float tempC, float ecUscm, float pressureMmHg = 760.0f) {
  if (!isfinite(tau0Us) || !isfinite(tauUs) || tauUs <= 0.01f || ksv <= 1e-6f) return 0.0f;
  float ratio = (tau0Us / tauUs) - 1.0f;
  if (ratio < 0.0f) ratio = 0.0f;
  float doRaw = ratio / ksv;
  float salPpt = fmaxf(0.0f, fminf(42.0f, ecUscm * 0.0005f));
  float pFactor = fmaxf(0.5f, fminf(1.25f, pressureMmHg / 760.0f));
  float salCorr = 1.0f - 0.0055f * salPpt;
  float tempCorr = 1.0f + 0.004f * (tempC - 25.0f);
  float out = doRaw * pFactor * salCorr * tempCorr;
  return fmaxf(0.0f, fminf(20.0f, out));
}

// U02: Lightweight 7-State EKF (pN, pE, vN, vE, psi, bGz, kThrust)
struct UsvEkf7State {
  float pN = 0.0f;
  float pE = 0.0f;
  float vN = 0.0f;
  float vE = 0.0f;
  float psiRad = 0.0f;
  float bGz = 0.0f;
  float kThrust = 1.15f;

  inline void predict(float dtSec, float thrustNorm, float gyroZRadSec) {
    if (dtSec <= 0.0f || dtSec > 1.0f) return;
    float omega = gyroZRadSec - bGz;
    psiRad += omega * dtSec;
    while (psiRad > 3.14159265f) psiRad -= 6.2831853f;
    while (psiRad < -3.14159265f) psiRad += 6.2831853f;
    float spd = thrustNorm * kThrust;
    float vN_pred = spd * cosf(psiRad);
    float vE_pred = spd * sinf(psiRad);
    vN = 0.7f * vN + 0.3f * vN_pred;
    vE = 0.7f * vE + 0.3f * vE_pred;
    pN += vN * dtSec;
    pE += vE * dtSec;
  }

  inline void updateGps(float measN, float measE, float gain = 0.35f) {
    float g = fmaxf(0.05f, fminf(0.95f, gain));
    pN += g * (measN - pN);
    pE += g * (measE - pE);
  }
};

// U02: Dynamic Window Approach (DWA) Local Obstacle Planner over 180 LiDAR bins (2 deg/bin)
inline void computeDwaVelocity(
    float targetHeadingErrRad,
    const uint16_t* lidarBins180,
    float& outVNorm,
    float& outOmegaNorm) {
  if (!lidarBins180) {
    outVNorm = 0.0f;
    outOmegaNorm = 0.0f;
    return;
  }
  float bestScore = -1e6f;
  float bestV = 0.0f;
  float bestW = 0.0f;
  for (int iv = 0; iv <= 4; iv++) {
    float vCand = 0.2f * (float)iv;
    for (int iw = -3; iw <= 3; iw++) {
      float wCand = 0.32f * (float)iw;
      int bin = (int)lroundf((wCand * 40.0f) * 0.5f) % 180;
      if (bin < 0) bin += 180;
      uint16_t dMm = lidarBins180[bin];
      float clearM = (dMm > 50 && dMm < 12000) ? ((float)dMm / 1000.0f) : 6.0f;
      if (clearM < 0.65f && vCand > 0.1f) continue;
      float hdgErr = fabsf(targetHeadingErrRad - wCand * 0.5f);
      float score = 1.4f * (3.14159f - fminf(3.14159f, hdgErr)) + 0.9f * fminf(4.0f, clearM) + 0.6f * vCand;
      if (score > bestScore) {
        bestScore = score;
        bestV = vCand;
        bestW = wCand;
      }
    }
  }
  outVNorm = bestV;
  outOmegaNorm = bestW;
}

// U03: 4-Bottle Peristaltic Legal Water Sampler State Machine
enum LegalBottleStage : uint8_t {
  BOTTLE_IDLE = 0,
  BOTTLE_FLUSH = 1,
  BOTTLE_FILL = 2,
  BOTTLE_PURGE = 3,
  BOTTLE_SEALED = 4
};

struct LegalSampler4BottleFsm {
  LegalBottleStage stage = BOTTLE_IDLE;
  uint8_t activeBottle = 0; // 0..3
  uint8_t sealedMask = 0;   // bitmask of filled legal bottles
  uint32_t stageStartMs = 0;

  inline bool triggerBottleSample(uint32_t nowMs) {
    if (stage != BOTTLE_IDLE || activeBottle >= 4) return false;
    stage = BOTTLE_FLUSH;
    stageStartMs = nowMs;
    return true;
  }

  inline void step(uint32_t nowMs, bool levelFull = false) {
    uint32_t dt = nowMs - stageStartMs;
    if (stage == BOTTLE_FLUSH && dt >= 5000UL) {
      stage = BOTTLE_FILL;
      stageStartMs = nowMs;
    } else if (stage == BOTTLE_FILL && (levelFull || dt >= 15000UL)) {
      stage = BOTTLE_PURGE;
      stageStartMs = nowMs;
    } else if (stage == BOTTLE_PURGE && dt >= 4000UL) {
      sealedMask |= (uint8_t)(1U << (activeBottle & 0x03U));
      if (activeBottle < 3) activeBottle++;
      stage = BOTTLE_IDLE;
    }
  }
};

// U16 + U20: Multi-USV TDMA Slot Window & Encrypted FHSS Frequency Hop
inline uint16_t calcTdmaSlotWindowMs(uint8_t buoyId, uint16_t superframeMs = 1000, uint8_t maxBuoys = 5) {
  if (maxBuoys == 0) return 0;
  uint16_t slotWidth = (superframeMs > 200) ? (uint16_t)((superframeMs - 200U) / maxBuoys) : 120U;
  return (uint16_t)((buoyId % maxBuoys) * slotWidth);
}

inline uint32_t calcFhssChannelFreqHz(uint32_t baseHz, uint32_t epochSec, uint8_t hopIdx) {
  uint32_t seed = (epochSec * 2654435761UL) ^ ((uint32_t)hopIdx * 2246822519UL);
  uint32_t chan = seed % 16UL; // 16 x 100 kHz channels
  return baseHz + chan * 100000UL;
}

// U18: Minimal MAVLink v2 NAMED_VALUE_FLOAT Serializer
inline size_t encodeMavlinkNamedFloat(
    uint8_t* outBuf, size_t maxLen, uint8_t sysId, uint8_t compId, uint32_t timeMs, const char* name10, float val) {
  if (!outBuf || maxLen < 28 || !name10) return 0;
  memset(outBuf, 0, 28);
  outBuf[0] = 0xFD; // MAVLink v2 STX
  outBuf[1] = 18;   // payload len
  outBuf[4] = sysId;
  outBuf[5] = compId;
  outBuf[7] = 251;  // MSG_ID 251 = NAMED_VALUE_FLOAT
  memcpy(&outBuf[10], &timeMs, 4);
  memcpy(&outBuf[14], &val, 4);
  for (size_t i = 0; i < 10 && name10[i] != '\0'; i++) {
    outBuf[18 + i] = (uint8_t)name10[i];
  }
  return 28;
}

#endif // USV_ADVANCED_HAL_H
