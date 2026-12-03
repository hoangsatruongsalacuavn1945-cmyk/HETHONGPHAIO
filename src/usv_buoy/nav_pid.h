#pragma once
void writeMotorPWM(int pwmVal);
void driveMotor(int speedPWM);
void updateMotorSoftStart();
void tareImuAnglesNow();
void updateObstacleAvoidance();
void updateAutopilotHeadingHold();
void updateDeadReckoning();
void updateReturnHome();
void updateVirtualAnchorDP();
void startReverseDebrisClear();
void updateReverseDebrisClear();

void clearGridWaypoints();
bool addGridWaypoint(double lat, double lng);
bool startGridMission();
void abortGridMission();
void updateGridMissionNavigation();
