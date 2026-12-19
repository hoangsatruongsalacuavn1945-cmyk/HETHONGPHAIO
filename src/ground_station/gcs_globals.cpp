#include "gcs_config.h"

TFT_eSPI tft = TFT_eSPI();
portMUX_TYPE gcsDataMux = portMUX_INITIALIZER_UNLOCKED; // Đồng bộ biến Telemetry giữa Core 0 & Core 1 (Fix #C11)

// Sprites bộ nhớ RAM hỗ trợ vẽ 2 lớp siêu mượt, loại bỏ 100% nhấp nháy (Zero-Flicker TFT_eSprite)
TFT_eSprite sprHorizon = TFT_eSprite(&tft);
TFT_eSprite sprDepth   = TFT_eSprite(&tft);
TFT_eSprite sprCanvas  = TFT_eSprite(&tft); // Dùng chung cho Trang 3 (3D Bathymetry) & Trang 4 (Radar 360)
bool sprHorizonCreated = false;
bool sprDepthCreated   = false;
bool sprCanvasCreated  = false;
WebServer webServer(80);
DNSServer dnsServer;
Preferences gcsPrefs;

// Biến lưu dữ liệu nhận từ Phao ESP32-S3 (Khởi tạo = 0.0: TUYỆT ĐỐI KHÔNG BÁO ẢO!)
float uPH = 0.0f, uTDS = 0.0f, uNTU = 0.0f, uTemp = 0.0f, uDO = 0.0f;
float uAmp = 0.0f, uBat = 0.0f, uRoll = 0.0f, uPitch = 0.0f, uHeading = 0.0f;
float uMpuTemp = 0.0f, uEC = 0.0f, uDepthM = 0.00f;
int   uWQI = 0;
double uLat = 0.0, uLng = 0.0;
double homeLat = 0.0, homeLng = 0.0;
int   uCT1Mud = 0, uCT2Home = 1;
int   uAutoStage = 0;
unsigned int uAlertFlags = 0;
unsigned int uHwHealth   = 0x000; // 11-bit mask linh kiện thực tế (0 = chưa kết nối)
unsigned long uS3SeqId   = 0;
unsigned int uAdcFault   = 0x000; // Kênh ADC đã cắm nhưng VƯỢT DẢI ĐO (>3.05V, ADC kẹp trần -> số đo sai)
float uGcsChipTemp       = 0.0f;  // Nhiệt độ chip ESP32 Trạm Bờ (°C)
float uS3ChipTemp        = 0.0f;  // Nhiệt độ chip ESP32-S3 Trạm Phao (°C)

// Trường mở rộng Protocol v2 (GPS/Home/Autopilot) nhận từ Phao
unsigned int uSats      = 0;
float uGpsSpeedKmph     = 0.0f;
float uGpsAltM          = 0.0f;
float uHomeDistanceM    = 0.0f;
unsigned int uFlags2    = 0;
float uTargetHeadingDeg = 0.0f;
bool  uReturnHomeActive = false;
bool  uGpsFixValid      = false;
bool  uVirtualAnchorActive = false;
bool  uHeadingHoldActive   = false;

// Trường mở rộng Protocol v3 (Bộ 3 Sonar Trước/Trái/Phải + Solar + Boost + Trạng thái nguồn)
float   uDistCm      = 0.0f;
float   uDistFrontCm = 0.0f;
float   uDistLeftCm  = 0.0f;
float   uDistRightCm = 0.0f;
float   uSolarV      = 0.0f;
float   uBoostV      = 0.0f;
float   uSolarW      = 0.0f;
float   uSignedAmp   = 0.0f;
uint8_t uPowerState  = PWR_NORMAL;
uint8_t uBatCellsCfg = 3;

// Trường mở rộng Protocol 45 trường: Điện áp mV ADC thô trên ESP32-S3, Heap & Cờ bo mạch
uint16_t uPhMv         = 0;
uint16_t uTdsMv        = 0;
uint16_t uNtuMv        = 0;
uint16_t uAcsMv        = 0;
uint16_t uBatMv        = 0;
uint16_t uS3HeapKb     = 0;
uint16_t uS3BoardFlags = 0; // bit0:WiFiOTA, bit1:ObsAvoid, bit2:SolarEco, bits4..7:Cells, bits8..15:MotorPWM
float         uAirTemp      = 0.0f;
float         uAirHum       = 0.0f;
float         uDewPoint     = 0.0f;
float         uHcsr04Cm     = 0.0f;
float         uSonarFrontCm = 0.0f;
float         uLidarCm      = 0.0f;
float         uLidarHz      = 0.0f;
uint8_t       uAdsMask      = 0;
float         uAdsMv[4]     = {0.0f, 0.0f, 0.0f, 0.0f};
uint8_t       uEnvFlags     = 0;
bool          uDhtOk        = false;
bool          uHcsr04Ok     = false;
bool          uHullCondWarn = false;
unsigned long uEnvRxMs      = 0;
uint16_t*     gcsCamRgb565  = nullptr;
bool          gcsCamFrameValid = false;
unsigned long gcsCamLastRxMs   = 0;
CamTftFrameHdr gcsCamHdr       = {};
uint8_t       gcsLidarPwmReq   = 180;
bool          gcsCamFlashOn    = false;
bool          gcsCamAutoFlash  = true;
bool          gcsCamUnderwater = false;
volatile int  reqCamCtrlVar    = 0;
volatile int  reqCamCtrlVal    = 0;

// Quản lý 4 nút nhấn tính năng thông minh (BTN1..BTN4 trên GPIO 0, 12, 21, 22) + Toast HUD TFT
const int GCS_FEAT_BTN_PINS[4] = {
  BTN1_ANCHOR_HOME, BTN2_RTH_HEADING, BTN3_AUTO_GEAR, BTN4_SONAR_ECO_TARE
};
bool          btnHwSafe[4]           = {false, false, false, false};
bool          btnBootStuck[4]        = {false, false, false, false};
bool          btnWasPressed[4]       = {false, false, false, false};
bool          btnLongHandled[4]      = {false, false, false, false};
unsigned long btnPressStartMs[4]     = {0, 0, 0, 0};
bool          gcsObsAvoidRequested   = true;
bool          gcsSolarEcoRequested   = false;
char          gcsToastText[44]       = "";
uint16_t      gcsToastColor          = C_GREEN;
unsigned long gcsToastExpireMs       = 0;


// Chẩn đoán LoRa chuyên sâu, RTT Ping & Bảo vệ xung đột chân GPIO 26 (SW4 vs DIO0)
uint32_t      loraHwCrcErrCnt    = 0;
uint32_t      loraLbtDeferCnt    = 0;
uint32_t      loraRecoveryCnt    = 0;
unsigned long uLoraRttMs         = 0;
unsigned long lastLoraPingSentMs = 0;
unsigned long lastLoRaHealthMs   = 0;
uint32_t      pingSeqCounter     = 0;
bool          sw4DisabledConflict = false;
bool          joy1SwSafe          = false;

// Thống kê Cloud / Wi-Fi / Uptime
uint32_t gcsBootCount        = 0;
uint32_t gsheetFailCnt       = 0;
unsigned long lastGsheetPushMs = 0;
unsigned long lastGsheetAttemptMs = 0;
unsigned long lastWifiCheckMs  = 0;
unsigned long lastProfilePushMs = 0;
bool profilePushedForRun     = false;
uint32_t prfPacketCount      = 0;
unsigned long lastPrfPacketMs = 0;
char pendingSpecialCmd[104]   = "";
char specialCmdQ[SPECIAL_CMD_Q_LEN][104] = {{0}};
uint8_t specialCmdHead = 0;
uint8_t specialCmdTail = 0;
unsigned long lastSpecialCmdMs = 0; // Chặn gói CMD thường 1.2s sau lệnh đặc biệt (tránh cắt ngang lệnh nấc tời)

// Trạng thái hiển thị 1 linh kiện: OK / VUOTDAI (cắm nhưng quá áp ADC) / THIEU (chưa cắm)

// Biến tính toán Công suất thực (W) & Điện năng tiêu thụ tích lũy (Wh)
float uPowerWatt       = 0.0f;
float uPeakPowerWatt   = 0.0f;
float uEnergyWh        = 0.00f;
unsigned long lastEnergyCalcMs = 0;

// =========================================================================
// BIẾN QUẢN LÝ JOYSTICK VÔ CẤP L298N (KALMAN 1D + AUTO-SCAN CHÂN ADC1)
// =========================================================================
Kalman1D kalmanJoyY(0.04f, 0.14f);
Kalman1D kalmanJoyX(0.04f, 0.14f);
Kalman1D kalmanJoyW(0.04f, 0.14f);

int   activeJoyPinY       = JOY1_VRY_PIN;
int   activeJoyPinX       = JOY1_VRX_PIN;
bool  joy1HardwarePresent = false;
bool  joy2HardwarePresent = false;
float joyCenterVyMv       = 1650.0f;
float joyCenterVxMv       = 1650.0f;
float joyCenterVwMv       = 1650.0f;
float joyCurVyMv          = 0.0f;
float joyCurVxMv          = 0.0f;
float joyNormY            = 0.0f; // -1.0 .. +1.0 (Điều khiển tốc độ L298N)
float joyNormX            = 0.0f; // -1.0 .. +1.0 (Điều khiển góc lái)

SpeedGearMode speedGear   = GEAR_CRUISE; // Mặc định: CRUISE (82% công suất L298N)
bool headingHoldRequested = false;
const char* activeCtrlSrc = "IDLE";      // "JOY" / "WEB" / "SW" / "IDLE"

bool joySwWasPressed            = false;
unsigned long lastJoySwMs       = 0;
unsigned long lastJoyHotplugMs  = 0;

// Bộ đệm lịch sử 44 điểm để vẽ đồ thị sóng thời gian thực (Sparkline) trên Trang 2 TFT & /api/history
float  histPH[GRAPH_PTS];
float  histTemp[GRAPH_PTS];
float  histTDS[GRAPH_PTS];
float  histNTU[GRAPH_PTS];
int    histWQI[GRAPH_PTS];
float  histDepth[GRAPH_PTS];
double histLat[GRAPH_PTS];
double histLng[GRAPH_PTS];
bool   histInit         = false;
bool   graphNeedsRedraw = true;
unsigned long lastGraphPushMs = 0;

// Thông số sóng LoRa & Độ nhiễu RF
bool  loraHardwareOk = false;
int   uRSSI          = -110;
float uSNR           = 0.0f;
uint32_t crcErrorCnt = 0;
unsigned long gcsExpectedTxIntervalMs = LORA_DEFAULT_TX_INTERVAL_MS;

// Quản lý kết nối & giao diện
unsigned long lastRxFromBuoy = 0;
unsigned long lastTxTick     = 0;
unsigned long lastUiTick     = 0;
uint32_t rxPacketCount       = 0;
uint32_t txCmdCount          = 0;

// 3 Trang hiển thị trực quan trên TFT (0: Dashboard Tổng hợp, 1: Đồ thị & 3 Tầng nước, 2: Chẩn đoán 12 Linh kiện)
int currentPage = 0;
bool autoModeRequested = false;

// Điều khiển từ xa qua Web Dashboard (Virtual Joystick 2D & Manual Override)
int webMotorOverride  = 0;
int webRudderOverride = 90;
int webWinchOverride  = 0;
unsigned long webOverrideExpireMs = 0;

// Hiệu chuẩn điện áp Pin từ xa gửi xuống Phao
volatile bool pendingCalibBatToBuoy = false;
float targetCalibBatVolt            = 12.1f;

// Lưu 3 tầng nước (Mặt - Giữa - Đáy): Khởi tạo valid = false (Chưa đo thật = không báo ảo!)
WaterLayerSample gcsLayerSurf = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};
WaterLayerSample gcsLayerMid  = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};
WaterLayerSample gcsLayerBot  = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};

// =========================================================================
// BIẾN QUẢN LÝ ĐẨY DỮ LIỆU GOOGLE SHEETS (QUA SIM 4G & WIFI DUAL-MODE)
// =========================================================================
char gsheetScriptUrl[180]  = DEFAULT_GOOGLE_SCRIPT_URL;
char discordWebhookUrl[220] = DEFAULT_DISCORD_WEBHOOK_URL;
char cloudServerUrl[180]   = "";
char cloudApiKey[64]       = DEFAULT_GCS_ADMIN_TOKEN;
uint32_t srvPushOkCnt      = 0;
uint32_t srvPushFailCnt    = 0;
int srvLastHttpCode        = 0;
unsigned long lastSrvPushMs = 0;
char gcsCamUrl[128]        = "http://192.168.4.20:81/stream";
char staWifiSsid[48]       = DEFAULT_STA_WIFI_SSID;
char staWifiPass[65]       = DEFAULT_STA_WIFI_PASS;
char apWifiPass[65]        = DEFAULT_AP_WIFI_PASS;
char gcsAdminToken[48]     = DEFAULT_GCS_ADMIN_TOKEN;
unsigned long staAttemptStartMs = 0;
uint32_t gcsTxEpoch        = 1;
uint32_t gcsTxSeq          = 0;
bool swBootStuck[6]        = {false, false, false, false, false, false};
unsigned long lastWifiScanMs = 0;
String cachedWifiScanJson  = "";
bool otaUploadAuthorized   = false;
bool otaHeaderChecked      = false;
volatile bool gcsOtaInProgress = false;
unsigned long gcsOtaStartMs    = 0;
TaskHandle_t  gsWifiTaskHandle = nullptr;

volatile bool reqPushGSheetsTele    = false;
volatile bool reqPushGSheetsProfile = false;
volatile bool reqPushDiscordTest    = false;
volatile bool pendingSyncUrlToBuoy  = false;
uint32_t gsheetPushCount            = 0;
int      gsheetLastStatus           = 0;
unsigned long lastGsheetTriggerMs   = 0;

uint32_t discordPushCount           = 0;
int      discordLastStatus          = 0;
unsigned long lastDiscordPushMs     = 0;

GcsSimState   gcsSimState      = GSIM_IDLE;
int           gcsSimLastDataLen = 0;
unsigned long gcsSimTick       = 0;
unsigned long gcsSimRetryAfterMs = 0;
uint8_t       gcsSimInitStep   = 0;
unsigned long gcsSimInitTick   = 0;
bool          gcsSimNetReady   = false;
bool          gcsSimIsProfile  = false;
bool          gcsSimModemAlive = false;
char          gcsSimRxBuf[160];
size_t        gcsSimRxIdx      = 0;
char          gcsUsbBuf[180];
size_t        gcsUsbIdx        = 0;

bool sw7WasPressed  = false;
bool sw7LongHandled = false;
unsigned long sw7PressStart = 0;
unsigned long sw7LastRelease = 0;
int  sw7ClickStreak = 0;

int joyDisconnectCounter    = 0;
float filteredMotorPWM      = 0.0f;
bool joySafetyNeutralPassed = false;

int prevMotorPWM  = 0;
int prevRudderAng = 90;
int prevWinchCmd  = 0;


uint32_t gcsCpuMhz = 160;
uint8_t  gcsWifiTxDbm = 11;
uint8_t  gcsLoraTxPwr = LORA_TX_POWER_DBM;
uint8_t  gcsLoraProfile = LORA_DEFAULT_PROFILE;
uint8_t  gcsPrevLoraProfile = LORA_DEFAULT_PROFILE;
bool     gcsLoraRevertActive = false;
unsigned long gcsLoraSwitchAtMs = 0;
int8_t   pendingGcsLoraProfileSwitch = -1;
unsigned long pendingGcsLoraSwitchReqMs = 0;
unsigned long lastWebActivityMs = 0;
unsigned long lastStaRetryMs = 0;
bool     gcsModemSleepActive = false;
bool     gcsStaPausedForCool = false;
bool     gcsManualCpuOverride = false;
bool     justReceivedLoRaFlag = false;
volatile bool gcsWifiBusyWithTls = false;
volatile bool gcsWifiTransitionPause = false;
bool     gcsArduinoOtaStarted = false;
bool     gcsLoraAdrEnabled = false;
float    gcsAdrRssiEma = -75.0f;
float    gcsAdrSnrEma = 8.0f;
bool     gcsAdrEmaInit = false;
unsigned long gcsAdrWeakSinceMs = 0;
unsigned long gcsAdrStrongSinceMs = 0;
unsigned long gcsAdrLastSwitchMs = 0;
uint32_t gcsTftDrawLastMs = 0;
uint32_t gcsTftDrawMaxMs = 0;
uint32_t gcsLoraPollMaxUs = 0;
uint32_t gcsPktDropCount = 0;
uint32_t gcsLastValidSeq = 0;
uint8_t  gcsBootStrapMask = 0;
int gcsMenuIdx = 0;
int gcsMenuScroll = 0;
unsigned long lastMenuNavMs = 0;
unsigned long lastMenuExecMs = 0;
WiFiUDP gcsUdp;
bool gcsUdpStarted = false;
IPAddress buoyWifiIp(0, 0, 0, 0);
uint16_t buoyWifiPort = TRI_LINK_UDP_PORT;
unsigned long lastWifiRxFromBuoyMs = 0;
unsigned long lastWifiTxToBuoyMs = 0;
uint32_t gcsWifiRxCount = 0;
uint32_t gcsWifiTxCount = 0;
uint32_t gcsHandoverCount = 0;
ActiveLinkTier gcsActiveLinkTier = LINK_LORA_RF;
TriLinkMode gcsTriLinkMode = TRILINK_AUTO;
bool gcsSim4gTurboRequested = true;
char gcsLastHandoverReason[32] = "BOOT";
uint8_t uCtBits = 0;
uint8_t uPhSlopePct = 100;
float uThermalMaxC = 0.0f;
char gcsSysLog[4][42] = {{0}};
uint8_t gcsBinTeleModeReq = 0;
uint32_t gcsBinRxCount = 0;
bool gcsLoraReady = true;
SemaphoreHandle_t gcsSpiMutex = nullptr;
