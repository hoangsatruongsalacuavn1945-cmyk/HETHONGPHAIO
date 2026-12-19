#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <LoRa.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <Update.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <esp_ota_ops.h>
#include "usv_common.h"

// =========================================================================
// 1. ĐỊNH NGHĨA CHÂN TRẠM BỜ ESP32 (JOYSTICK L298N + 7 SWITCH + 4 NÚT TÍNH NĂNG)
// =========================================================================
#define TFT_CS_PIN        5
#define LORA_NSS_PIN      15
#define LORA_RST_PIN      16
#define LORA_DIO0_PIN     17

// --- Chỉ dùng 1 Joystick (GPIO 34/35/39) + 4 Nút bấm an toàn (GPIO 32, 33, 25, 26) ---
#define GCS_COMPACT_4BTN_MODE 1
#define GCS_USE_JOY2_WINCH    0

// --- Kênh Joystick Analog Vô Cấp điều khiển Động cơ L298N & Bánh lái (ADC1 ESP32) ---
#define JOY1_VRY_PIN      34  // [ADC1_CH6] Trục dọc Joystick: Tiến / Lùi (Trang 7: Cuộn Menu Lên/Xuống)
#define JOY1_VRX_PIN      35  // [ADC1_CH7] Trục ngang Joystick: Rẽ Trái / Phải (45°..135°)
#define JOY2_VRY_PIN      36  // [ADC1_CH0 / VP] Tắt khi GCS_USE_JOY2_WINCH = 0
#define JOY1_SW_PIN       27  // [D27 / GPIO 27] Nút nhấn đỉnh Joystick (INPUT_PULLUP nội, cắm thẳng không cần trở 10kΩ): Đổi tốc độ / OK Menu

// --- 4 Nút Nhấn Vật Lý Duy Nhất trên Trạm Bờ (INPUT_PULLUP: Nối GPIO <-> GND, an toàn khi boot) ---
#define BTN1_PAGE_OK         32  // BTN1 (GPIO 32): Ngắn = Đổi trang (1..7) | Giữ 0.8s = OK Menu / Về Trang 1
#define BTN2_AUTO_WINCH      33  // BTN2 (GPIO 33): Ngắn = Bật/Tắt Auto 3 Tầng | Giữ 1s = Thu tời về Home ngay
#define BTN3_RTH_ANCHOR      25  // BTN3 (GPIO 25): Ngắn = Bật/Tắt Về Home RTH | Giữ 1s = Bật/Tắt Neo Ảo GPS
#define BTN4_ESTOP_OBS       26  // BTN4 (GPIO 26): Ngắn = DỪNG KHẨN E-STOP | Giữ 1s = Bật/Tắt Né vật cản

// Alias tương thích mã nội bộ cho 4 nút chuẩn mới
#define BTN1_ANCHOR_HOME     BTN1_PAGE_OK
#define BTN2_RTH_HEADING     BTN2_AUTO_WINCH
#define BTN3_AUTO_GEAR       BTN3_RTH_ANCHOR
#define BTN4_SONAR_ECO_TARE  BTN4_ESTOP_OBS

// Macro SW1..SW7 dự phòng khi tắt GCS_COMPACT_4BTN_MODE (không khởi tạo GPIO khi GCS_COMPACT_4BTN_MODE = 1)
#define SW1_MOTOR_FWD     32
#define SW2_MOTOR_REV     33
#define SW3_RUDDER_LEFT   25
#define SW4_RUDDER_RIGHT  26
#define SW5_WINCH_DOWN    27
#define SW6_WINCH_HOME    14
#define SW7_PAGE_AUTO     13

#define TOTAL_TFT_PAGES      8
#define GCS_MENU_COUNT       24

// Cổng UART2 cho SIM 4G lắp trực tiếp trên Trạm Bờ (= 0 để giải phóng GPIO 21 & 22 cho BTN3/BTN4)
#define USE_GCS_LOCAL_SIM4G  0
#define GCS_SIM_RX2_PIN      21
#define GCS_SIM_TX2_PIN      22

// Cấu hình Wi-Fi Access Point cho Web Dashboard Trạm Bờ (ChemStation AI)
#define GCS_WIFI_SSID     "ChemStation-AI-GCS"
#define GCS_WIFI_PASS     DEFAULT_AP_WIFI_PASS
#define GCS_MDNS_HOST     "chemstation"
#define GCS_WIFI_RECONNECT_MS 15000UL
#define GCS_PROFILE_PUSH_COOLDOWN_MS 30000UL

// =========================================================================
// 2. BẢNG MÀU ĐÃ BÙ ĐẢO KÊNH BGR CHO MÀN MẠCH ĐỎ 240x320 CỦA BẠN
// =========================================================================
#define C_BLACK     0x0000
#define C_WHITE     0xFFFF
#define C_GREY      0x7BEF
#define C_DARKGREY  0x39E7
#define C_NAVY_BG   0x5100  // Lên màn sẽ thành Xanh Navy đậm
#define C_CYAN      0xFFE0  // Bù BGR -> Lên màn ra đúng Xanh Cyan
#define C_YELLOW    0x07FF  // Bù BGR -> Lên màn ra đúng Vàng tươi
#define C_GREEN     0x07E0  // Xanh lá cây
#define C_RED       0x001F  // Bù BGR -> Lên màn ra đúng Đỏ tươi
#define C_ORANGE    0x053F  // Bù BGR -> Lên màn ra đúng Cam
#define C_MAGENTA   0xF81F
#define C_BLUE      0xF800  // Hồng tím

// Bảng màu Aero-Marine Pro (tự động bù BGR565 tương phản cao cho màn TFT 240x320)
#define BGR565(r, g, b) ((uint16_t)((((b) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((r) >> 3)))
#define C_ABYSS_BG   BGR565(8, 13, 22)
#define C_PANEL_BG   BGR565(18, 29, 46)
#define C_HDR_BG     BGR565(13, 21, 35)
#define C_BORDER_SUB BGR565(46, 74, 104)
#define C_AQUA       BGR565(0, 226, 255)
#define C_AMBER      BGR565(255, 190, 42)
#define C_CORAL      BGR565(255, 74, 98)
#define C_MINT       BGR565(34, 240, 154)
#define C_SLATE      BGR565(150, 176, 202)
#define C_TAB_IDLE   BGR565(24, 38, 58)
#define C_SEL_ROW    BGR565(0, 118, 148)
#define C_SKY_DEEP   BGR565(22, 68, 116)
#define C_SEA_DEEP   BGR565(8, 34, 54)
#define C_LED_OFF    BGR565(30, 46, 68)

extern TFT_eSPI tft;
extern portMUX_TYPE gcsDataMux;
extern TFT_eSprite sprHorizon;
extern TFT_eSprite sprDepth;
extern TFT_eSprite sprCanvas;
extern bool sprHorizonCreated;
extern bool sprDepthCreated;
extern bool sprCanvasCreated;
extern WebServer webServer;
extern DNSServer dnsServer;
extern Preferences gcsPrefs;
extern float uPH, uTDS, uNTU, uTemp, uDO;
extern float uAmp, uBat, uRoll, uPitch, uHeading;
extern float uMpuTemp, uEC, uDepthM;
extern int uWQI;
extern double uLat, uLng;
extern double homeLat, homeLng;
extern int uCT1Mud, uCT2Home;
extern int uAutoStage;
extern unsigned int uAlertFlags;
extern unsigned int uHwHealth;
extern unsigned long uS3SeqId;
extern unsigned int uAdcFault;
extern float uGcsChipTemp;
extern float uS3ChipTemp;
extern unsigned int uSats;
extern float uGpsSpeedKmph;
extern float uGpsAltM;
extern float uHomeDistanceM;
extern unsigned int uFlags2;
extern float uTargetHeadingDeg;
extern bool uReturnHomeActive;
extern bool uGpsFixValid;
extern bool uVirtualAnchorActive;
extern bool uHeadingHoldActive;
extern float uDistCm;
extern float uDistFrontCm;
extern float uDistLeftCm;
extern float uDistRightCm;
extern float uSolarV;
extern float uBoostV;
extern float uSolarW;
extern float uSignedAmp;
extern uint8_t uPowerState;
extern uint8_t uBatCellsCfg;
extern uint16_t uPhMv;
extern uint16_t uTdsMv;
extern uint16_t uNtuMv;
extern uint16_t uAcsMv;
extern uint16_t uBatMv;
extern uint16_t uS3HeapKb;
extern uint16_t uS3BoardFlags;
extern float uAirTemp, uAirHum, uDewPoint;
extern float uHcsr04Cm, uSonarFrontCm, uLidarCm, uLidarHz;
extern uint8_t uAdsMask, uEnvFlags;
extern float uAdsMv[4];
extern bool uDhtOk, uHcsr04Ok, uHullCondWarn;
extern unsigned long uEnvRxMs;
extern uint16_t* gcsCamRgb565;
extern bool gcsCamFrameValid;
extern unsigned long gcsCamLastRxMs;
extern CamTftFrameHdr gcsCamHdr;
extern uint8_t gcsLidarPwmReq;
extern bool gcsCamFlashOn;
extern bool gcsCamAutoFlash;
extern bool gcsCamUnderwater;
extern volatile int reqCamCtrlVar;
extern volatile int reqCamCtrlVal;
extern const int GCS_FEAT_BTN_PINS[4];
extern bool btnHwSafe[4];
extern bool btnBootStuck[4];
extern bool btnWasPressed[4];
extern bool btnLongHandled[4];
extern unsigned long btnPressStartMs[4];
extern bool gcsObsAvoidRequested;
extern bool gcsSolarEcoRequested;
extern char gcsToastText[44];
extern uint16_t gcsToastColor;
extern unsigned long gcsToastExpireMs;
extern uint32_t loraHwCrcErrCnt;
extern uint32_t loraLbtDeferCnt;
extern uint32_t loraRecoveryCnt;
extern unsigned long uLoraRttMs;
extern unsigned long lastLoraPingSentMs;
extern unsigned long lastLoRaHealthMs;
extern uint32_t pingSeqCounter;
extern bool sw4DisabledConflict;
extern bool joy1SwSafe;
extern uint32_t gcsBootCount;
extern uint32_t gsheetFailCnt;
extern unsigned long lastGsheetPushMs;
extern unsigned long lastGsheetAttemptMs;
extern unsigned long lastWifiCheckMs;
extern unsigned long lastProfilePushMs;
extern bool profilePushedForRun;
extern uint32_t prfPacketCount;
extern unsigned long lastPrfPacketMs;
extern char pendingSpecialCmd[104];
#define SPECIAL_CMD_Q_LEN 36
extern char specialCmdQ[SPECIAL_CMD_Q_LEN][104];
extern uint8_t specialCmdHead;
extern uint8_t specialCmdTail;
extern unsigned long lastSpecialCmdMs;
extern float uPowerWatt;
extern float uPeakPowerWatt;
extern float uEnergyWh;
extern unsigned long lastEnergyCalcMs;
extern Kalman1D kalmanJoyY;
extern Kalman1D kalmanJoyX;
extern Kalman1D kalmanJoyW;
extern int activeJoyPinY;
extern int activeJoyPinX;
extern bool joy1HardwarePresent;
extern bool joy2HardwarePresent;
extern float joyCenterVyMv;
extern float joyCenterVxMv;
extern float joyCenterVwMv;
extern float joyCurVyMv;
extern float joyCurVxMv;
extern float joyNormY;
extern float joyNormX;
extern SpeedGearMode speedGear;
extern bool headingHoldRequested;
extern const char* activeCtrlSrc;
extern bool joySwWasPressed;
extern unsigned long lastJoySwMs;
extern unsigned long lastJoyHotplugMs;
#define GRAPH_PTS 44
extern float histPH[GRAPH_PTS];
extern float histTemp[GRAPH_PTS];
extern float histTDS[GRAPH_PTS];
extern float histNTU[GRAPH_PTS];
extern int histWQI[GRAPH_PTS];
extern float histDepth[GRAPH_PTS];
extern double histLat[GRAPH_PTS];
extern double histLng[GRAPH_PTS];
extern bool histInit;
extern bool graphNeedsRedraw;
extern unsigned long lastGraphPushMs;
extern bool loraHardwareOk;
extern int uRSSI;
extern float uSNR;
extern uint32_t crcErrorCnt;
extern unsigned long gcsExpectedTxIntervalMs;
extern unsigned long lastRxFromBuoy;
extern unsigned long lastTxTick;
extern unsigned long lastUiTick;
extern uint32_t rxPacketCount;
extern uint32_t txCmdCount;
extern int currentPage;
extern bool autoModeRequested;
extern int webMotorOverride;
extern int webRudderOverride;
extern int webWinchOverride;
extern unsigned long webOverrideExpireMs;
extern volatile bool pendingCalibBatToBuoy;
extern float targetCalibBatVolt;
extern WaterLayerSample gcsLayerSurf;
extern WaterLayerSample gcsLayerMid;
extern WaterLayerSample gcsLayerBot;
extern char gsheetScriptUrl[180];
extern char discordWebhookUrl[220];
extern char cloudServerUrl[180];
extern char cloudApiKey[64];
extern uint32_t srvPushOkCnt;
extern uint32_t srvPushFailCnt;
extern int srvLastHttpCode;
extern unsigned long lastSrvPushMs;
extern char gcsCamUrl[128];
extern char staWifiSsid[48];
extern char staWifiPass[65];
extern char apWifiPass[65];
extern char gcsAdminToken[48];
extern unsigned long staAttemptStartMs;
extern uint32_t gcsTxEpoch;
extern uint32_t gcsTxSeq;
extern bool swBootStuck[6];
extern unsigned long lastWifiScanMs;
extern String cachedWifiScanJson;
extern bool otaUploadAuthorized;
extern bool otaHeaderChecked;
extern volatile bool gcsOtaInProgress;
extern unsigned long gcsOtaStartMs;
extern volatile bool reqPushGSheetsTele;
extern volatile bool reqPushGSheetsProfile;
extern volatile bool reqPushDiscordTest;
extern volatile bool pendingSyncUrlToBuoy;
extern uint32_t gsheetPushCount;
extern int gsheetLastStatus;
extern unsigned long lastGsheetTriggerMs;
extern uint32_t discordPushCount;
extern int discordLastStatus;
extern unsigned long lastDiscordPushMs;
enum GcsSimState : uint8_t {
  GSIM_IDLE = 0,
  GSIM_TERM_PREV,
  GSIM_INIT,
  GSIM_SSL_CFG,
  GSIM_HTTPSSL,
  GSIM_PARA_REDIR,
  GSIM_PARA_URL,
  GSIM_ACTION,
  GSIM_WAIT,
  GSIM_READ,
  GSIM_WAIT_READ,
  GSIM_TERM
};
extern GcsSimState gcsSimState;
extern int gcsSimLastDataLen;
extern unsigned long gcsSimTick;
extern unsigned long gcsSimRetryAfterMs;
extern uint8_t gcsSimInitStep;
extern unsigned long gcsSimInitTick;
extern bool gcsSimNetReady;
extern bool gcsSimIsProfile;
extern bool gcsSimModemAlive;
extern char gcsSimRxBuf[160];
extern size_t gcsSimRxIdx;
extern char gcsUsbBuf[180];
extern size_t gcsUsbIdx;
extern bool sw7WasPressed;
extern bool sw7LongHandled;
extern unsigned long sw7PressStart;
extern unsigned long sw7LastRelease;
extern int sw7ClickStreak;
extern int joyDisconnectCounter;
extern float filteredMotorPWM;
extern bool joySafetyNeutralPassed;
extern int prevMotorPWM;
extern int prevRudderAng;
extern int prevWinchCmd;

inline void showGcsToast(const char* txt, uint16_t col = C_GREEN, unsigned long durMs = 1800UL) {
  copyStringSafe(gcsToastText, sizeof(gcsToastText), txt);
  gcsToastColor    = col;
  unsigned long exp = millis() + durMs;
  gcsToastExpireMs = (exp == 0) ? 1UL : exp;
}

inline const char* hwStateTxt(bool ok, uint16_t bit) {
  if (ok) return "OK";
  if (uAdcFault & bit) return "VUOTDAI";
  return "THIEU";
}

extern uint32_t gcsCpuMhz;
extern uint8_t  gcsWifiTxDbm;
extern uint8_t  gcsLoraTxPwr;
extern uint8_t  gcsLoraProfile;
extern uint8_t  gcsPrevLoraProfile;
extern bool     gcsLoraRevertActive;
extern unsigned long gcsLoraSwitchAtMs;
extern int8_t   pendingGcsLoraProfileSwitch;
extern unsigned long pendingGcsLoraSwitchReqMs;
extern unsigned long lastWebActivityMs;
extern unsigned long lastStaRetryMs;
extern bool     gcsModemSleepActive;
extern bool     gcsStaPausedForCool;
extern bool     gcsManualCpuOverride;
extern bool     justReceivedLoRaFlag;
extern volatile bool gcsWifiBusyWithTls;
extern volatile bool gcsWifiTransitionPause;
extern TaskHandle_t  gsWifiTaskHandle;
extern bool     gcsArduinoOtaStarted;
extern bool     gcsLoraAdrEnabled;
extern float    gcsAdrRssiEma;
extern float    gcsAdrSnrEma;
extern bool     gcsAdrEmaInit;
extern unsigned long gcsAdrWeakSinceMs;
extern unsigned long gcsAdrStrongSinceMs;
extern unsigned long gcsAdrLastSwitchMs;
extern uint32_t gcsTftDrawLastMs;
extern uint32_t gcsTftDrawMaxMs;
extern uint32_t gcsLoraPollMaxUs;
extern uint32_t gcsPktDropCount;
extern uint32_t gcsLastValidSeq;
extern uint8_t  gcsBootStrapMask;
extern int gcsMenuIdx;
extern int gcsMenuScroll;
extern unsigned long lastMenuNavMs;
extern unsigned long lastMenuExecMs;
extern WiFiUDP gcsUdp;
extern bool gcsUdpStarted;
extern IPAddress buoyWifiIp;
extern uint16_t buoyWifiPort;
extern unsigned long lastWifiRxFromBuoyMs;
extern unsigned long lastWifiTxToBuoyMs;
extern uint32_t gcsWifiRxCount;
extern uint32_t gcsWifiTxCount;
extern uint32_t gcsHandoverCount;
extern ActiveLinkTier gcsActiveLinkTier;
extern TriLinkMode gcsTriLinkMode;
extern bool gcsSim4gTurboRequested;
extern char gcsLastHandoverReason[32];
extern uint8_t uCtBits;
extern uint8_t uPhSlopePct;
extern float uThermalMaxC;
extern char gcsSysLog[4][42];
extern uint8_t gcsBinTeleModeReq;
extern uint32_t gcsBinRxCount;
extern bool gcsLoraReady;
extern volatile bool gcsTftRecoveryReq;
extern SemaphoreHandle_t gcsSpiMutex;
struct GcsSpiGuard {
  bool locked = false;
  GcsSpiGuard() {
    if (gcsSpiMutex && xSemaphoreTakeRecursive(gcsSpiMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      locked = true;
    }
  }
  ~GcsSpiGuard() {
    if (locked && gcsSpiMutex) xSemaphoreGiveRecursive(gcsSpiMutex);
  }
};
void applyIli9342StabilityPatch();
void executeGcsMenuItem(int idx);
void queueEmergencyStopNow();
bool isValidDiscordWebhookUrl(const char* url);
bool hasInvalidRfFieldChars(const char* s);
void syncArduinoOtaSecurity();
#include "gcs_comms.h"
#include "gcs_ui_tft.h"
#include "gcs_web.h"
