#pragma once
bool isWebAuthenticated();
bool requireWebAuth();
int scanGcsWifiSafe(bool &outPausedSta);
void finishGcsWifiScan(bool pausedSta);
void setupWebServer();
void applyGcsWifiTxPower(uint8_t dbm);
void updateGcsThermalAndWifiSleep();
