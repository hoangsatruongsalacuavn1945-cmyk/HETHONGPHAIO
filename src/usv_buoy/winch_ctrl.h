#pragma once
void IRAM_ATTR isrBottomMud();
void IRAM_ATTR isrTopHome();
void driveWinchVariable(int action, int speedDelta = 45);
void driveWinch(int action);
void startAutoProfiling();
void stopAutoProfiling();
void updateWinchAndAutoProfile();
