#pragma once
void setBuoyRgbLed(uint8_t r, uint8_t g, uint8_t b);
void triggerLedFlash(uint8_t r, uint8_t g, uint8_t b, uint16_t durationMs);
void updateBuoyStatusLed();

void triggerSirenPattern(uint8_t pattern, unsigned long maxDurMs = 0, bool isAutoEvent = false);
void stopSirenPattern();
void updateSirenFsm();
uint8_t getActiveSirenPattern();

bool ina219ReadReg16(uint8_t addr, uint8_t reg, uint16_t &outVal);
bool ina219WriteReg16(uint8_t addr, uint8_t reg, uint16_t val);
void autoDetectPowerMonitors();
void updateSolarAndBoostPower();
void updateAntiJamProtection();
void updateMultiTierBatteryFailsafes();
void updateSmartPowerManagement();
void updateCoulombAndTieredPower();
void updateLeakDetection();
void triggerLeakAlarm(const char* reason);
