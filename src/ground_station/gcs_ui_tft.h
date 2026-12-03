#pragma once
void drawStaticShell();
void drawStaticScreenPage0();
void drawStaticScreenPage1();
void drawStaticScreenPage2();
void drawStaticScreenPage3();
void drawStaticScreenPage4();
void drawStaticScreenPage5();
void drawStaticScreenPage6();
void drawCurrentStaticPage();
void draw3DWaterMapTFT(int mPWM = 0, int rAng = 90);
void drawRadarAutopilotTFT();
void drawMenuPageTFT();
void refreshHeaderAndFooter(int mPWM, int rAng, int wCmd);
void drawRealtimeSparklineGraph();
void refreshScreenValues(int mPWM, int rAng, int wCmd);
