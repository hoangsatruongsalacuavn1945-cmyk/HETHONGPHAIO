#include "config_pins.h"

// =========================================================================
// 2. ĐỐI TƯỢNG, BỘ LỌC KALMAN 1D & BIẾN ĐA NHIỆM DUAL-CORE (FREERTOS)
// =========================================================================
OneWire oneWire(PIN_DS18B20);
DallasTemperature ds18b20(&oneWire);
Servo winchServo;
Servo rudderServo;
TinyGPSPlus gps;
Preferences nvsPrefs;

// Mutex đồng bộ dữ liệu giữa Core 0 (Sensor/Cloud) và Core 1 (RF/Control/NVS)
portMUX_TYPE dataMux  = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE sonarMux = portMUX_INITIALIZER_UNLOCKED;

// Bộ lọc Kalman 1 chiều cho 6 kênh cảm biến (thêm Khoảng cách)
Kalman1D kalmanPH(0.005f, 0.12f);
Kalman1D kalmanTDS(0.05f, 10.00f);
Kalman1D kalmanNTU(0.04f, 12.00f);
Kalman1D kalmanAmp(0.006f, 0.12f);
Kalman1D kalmanBat(0.005f, 0.08f);

// Bộ 4 Cảm biến khoảng cách Siêu âm JSN-SR04T / HC-SR04 (Trước / Trái / Phải / Phụ HC-SR04 #2) & Laser VL53L0X I2C 0x29
SonarChannel sonarCh[SONAR_COUNT] = {
  { PIN_DIST_TRIG,   PIN_DIST_ECHO,   0, 0, false, false, 0, 0, 0, 0, {0, 0, 0}, 0, 0.0f, false, Kalman1D(0.08f, 1.50f), SONAR_MIN_VALID_CM,  550.0f },
  { PIN_DIST_L_TRIG, PIN_DIST_L_ECHO, 0, 0, false, false, 0, 0, 0, 0, {0, 0, 0}, 0, 0.0f, false, Kalman1D(0.08f, 1.50f), SONAR_MIN_VALID_CM,  550.0f },
  { PIN_DIST_R_TRIG, PIN_DIST_R_ECHO, 0, 0, false, false, 0, 0, 0, 0, {0, 0, 0}, 0, 0.0f, false, Kalman1D(0.08f, 1.50f), SONAR_MIN_VALID_CM,  550.0f },
  { PIN_HCSR04_TRIG, PIN_HCSR04_ECHO, 0, 0, false, false, 0, 0, 0, 0, {0, 0, 0}, 0, 0.0f, false, Kalman1D(0.08f, 1.20f), HCSR04_MIN_VALID_CM, HCSR04_MAX_VALID_CM }
};
bool                   dht11Valid             = false;
bool                   hullCondensationWarn   = false;
bool                   hcsr04Valid            = false;
bool                   rearObstacleStopActive = false;
float                  valAirTemp             = 0.0f;
float                  valAirHum              = 0.0f;
float                  valDewPoint            = 0.0f;
float                  valHeatIndex           = 0.0f;
float                  valHcsr04Cm            = 0.0f;
float                  valSoundSpeedMs        = 348.27f;
float                  valAdsSpanMv[4]        = {0.0f, 0.0f, 0.0f, 0.0f};
bool                   hasVL53L0X        = false;
bool                   hasTFminiPlus     = false;
float                  valLidarFrontCm   = 0.0f;
float                  valSonarFrontCm   = 0.0f;
bool                   sonarFrontRawValid = false;
uint8_t                distFrontSource   = 0;
bool                   distValid         = false;
bool                   distFrontValid    = false;
bool                   distLeftValid     = false;
bool                   distRightValid    = false;
unsigned long          lastDistPingMs    = 0;
uint8_t                sonarRrIdx        = 0;
float                  valDistCm         = 0.0f;
float                  valDistFrontCm    = 0.0f;
float                  valDistLeftCm     = 0.0f;
float                  valDistRightCm    = 0.0f;
int                    obsAvoidRudderDeg = 130;
bool                   obstacleAvoidEnabled = true;
bool                   obstacleWarnActive   = false;
bool                   obstacleStopActive   = false;
ObstacleAvoidState     obsState        = OBS_CLEAR;
unsigned long          obsTimerMs      = 0;

// Mạch chuyển đổi Pin Mặt Trời (Solar Charger) & Mạch Tăng Áp (DC-DC Boost Converter)
bool                   hasInaSolar         = false;
bool                   hasInaBoost         = false;
bool                   solarChargingActive = false;
bool                   boostHealthy        = false;
bool                   solarEcoMode        = false;
float                  valSolarVolt        = 0.0f;
float                  valSolarAmp         = 0.0f;
float                  valSolarWatt        = 0.0f;
float                  valBoostVolt        = 0.0f;
float                  valBoostAmp         = 0.0f;
float                  valSignedAmp        = 0.0f;
uint8_t                forcedBatteryCells  = 3; // Mặc định 3S LiPo (0 = Tự nhận diện 1S..4S, 1..4 = khóa cứng số cell)
uint8_t                powerSystemState    = PWR_NORMAL;
float                  acsNominalZeroVolt  = 1.65f;
unsigned long          tier3RecoverHoldStartMs = 0;
unsigned long          tier3RecoveredAtMs      = 0;

// Biến ngắt công tắc hành trình (Active-LOW: COM->GND, NO->GPIO, có lọc chống dội 45ms)
volatile int  winchMode = 0; // 0: Dừng, 1: Đang hạ tời, 2: Đang thu về Home
bool          winchHomingLatched = false; // Giữ lệnh thu tời 0m bất chấp gói heartbeat CMD:0,90,0 từ GCS
volatile bool trigBottomMud = false;
volatile bool trigTopHome   = false;
volatile uint64_t lastIsrMudUs  = 0;
volatile uint64_t lastIsrHomeUs = 0;
volatile bool winchFaultActive = false;

// Biến đo lường cảm biến THỰC TẾ 100% (Tuyệt đối không khởi tạo số ảo: chưa cắm linh kiện = 0.0)
float valPH = 0.0f, valTDS = 0.0f, valNTU = 0.0f, valTemp = 0.0f, valDO = 0.0f;
float valAmp = 0.0f, valVolt3S = 0.0f, valRoll = 0.0f, valPitch = 0.0f, valHeading = 0.0f;
float rawRollUncomp = 0.0f, rawPitchUncomp = 0.0f;
float rollTareOffset = 0.0f, pitchTareOffset = 0.0f;
bool  imuBootTareDone = false;
int   imuWarmupSamples = 0;
float mpuAxG = 0.0f, mpuAyG = 0.0f, mpuAzG = 1.0f, mpuTiltDeg = 0.0f;
float gyroBiasX = 0.0f, gyroBiasY = 0.0f, gyroBiasZ = 0.0f;
float gyroBiasSumX = 0.0f, gyroBiasSumY = 0.0f, gyroBiasSumZ = 0.0f;
float imuBootRollSum = 0.0f, imuBootPitchSum = 0.0f;
bool  imuGyroCalibDone = false;
bool  autoCmdLatched   = false;
float valMpuTemp = 0.0f;    // Nhiệt độ chip MPU6050 thực tế (°C) - chưa cắm = 0.0
float valS3ChipTemp = 0.0f; // Nhiệt độ chip ESP32-S3 nội (°C) từ cảm biến on-die
float valEC      = 0.0f;    // Độ dẫn điện EC thực tế (µS/cm)
int   valWQI     = 0;       // Chỉ số chất lượng nước VN-WQI (0..100, chưa cắm = 0)
// Cảm biến độ sâu thủy tĩnh MS5837-02BA / MS5837-30BA (I2C 0x76)
bool     hasMS5837            = false;
bool     ms5837Is02BA         = false;
uint16_t ms5837_C[8]          = {0};
float    ms5837PressureMbar   = 1013.25f;
float    ms5837TempC          = 25.0f;
float    ms5837SurfaceMbar    = 1013.25f;
bool     ms5837Tared          = false;
float    ms5837DepthM         = 0.00f;
unsigned long ms5837LastReadMs= 0;
uint8_t  ms5837Step           = 0; // 0: Idle/Start D1, 1: Read D1 & Start D2, 2: Read D2 & Calc
unsigned long ms5837StepTick  = 0;
uint32_t ms5837D1             = 0;
uint32_t ms5837D2             = 0;

// Encoder từ tính AS5600 đếm vòng rulo tời (I2C 0x36)
bool     hasAS5600            = false;
uint16_t as5600LastRaw        = 0;
int32_t  as5600TotalTicks     = 0;
int8_t   as5600Sign           = 0;
float    as5600DepthM         = 0.00f;
uint8_t  vl53StopVar          = 0;

float winchDepthM = 0.00f;  // Độ sâu lồng cảm biến hiện tại (m)
unsigned long lastDepthCalcMs = 0;

double gpsLat = 0.0, gpsLng = 0.0;
bool sensorsInitialized = false;
bool ds18b20Valid       = false;
bool phValid            = false;
bool tdsValid           = false;
bool ntuValid           = false;
bool acs712Valid        = false;
bool batValid           = false;

// Chẩn đoán chi tiết từng kênh ADC (lý do lỗi thật: HỞ MẠCH / BÃO HÒA ADC / NHIỄU)
AdcDiag diagPH  = {}, diagTDS = {}, diagNTU = {}, diagACS = {}, diagBAT = {};
uint16_t adcFaultMask = 0; // Bit theo HW_OK_* : kênh đang VƯỢT DẢI ĐO ADC (>3.05V)
bool hasGPS             = false;
unsigned long lastGpsUartMs  = 0;

// Hiệu chuẩn điểm 0 cảm biến dòng ACS712, Offset pH & Hệ số chia áp Pin (33k/10k = 4.30) lưu trong NVS
float acsZeroVolt     = 1.65f;
float phCalibOffset   = 0.00f;
float phSlopeVPerUnit = 0.18f;  // H-09: Độ dốc điện cực pH vùng axit 4.01-6.86 (V/pH, mặc định 0.180V/pH)
float phSlopeAlk      = 0.18f;  // Độ dốc điện cực pH vùng kiềm 6.86-9.18 (V/pH, mặc định 0.180V/pH)
float phRefVolt7      = 2.50f;  // Điện áp chuẩn tại pH 6.86 / 7.00 (V)
float phRefNeutralVal = 6.86f;  // Giá trị dung dịch đệm trung tính đã hiệu chuẩn (6.86 hoặc 7.00)
float phRefVolt7Init  = 0.0f;   // Điện áp chuẩn pH trung tính ban đầu để phát hiện trôi điện cực (V)
float phSlopeInit     = 0.0f;   // Độ dốc ban đầu để tính % hiệu suất điện cực pH (V/pH)
float phDriftMv       = 0.0f;   // Độ trôi điện thế điểm 0 điện cực pH (mV)
bool  phDriftWarning  = false;  // Cảnh báo điện cực pH trôi > 45mV hoặc hiệu suất < 80%
float phElectrodeSlopePct = 100.0f;
float phZeroOffsetMv  = 0.0f;
float phCalMv401      = 0.0f;
float phCalMv686      = 0.0f;
float phCalMv918      = 0.0f;
float phCalTempC      = 25.0f;
bool  ph3PtCalReady   = false;
float lastRawPhVolt   = 2.50f;  // Điện áp thực tế gần nhất tại chân pH (V)
float batDividerRatio = 4.30f;  // P0-5: Tỉ số chuẩn mạch cầu phân áp 33kΩ / 10kΩ = 4.30 (hỗ trợ hiệu chuẩn VOM lưu NVS)
float tdsCalibFactor  = 1.00f;  // Hệ số hiệu chuẩn TDS (nhân vào ppm thô)
float ntuCalibOffset  = 0.00f;  // Offset hiệu chuẩn độ đục NTU
float lastRawBatPinV  = 0.00f;
bool  nvsCalibrated   = false;
uint32_t bootCount    = 0;

// S-09: Hiệu chuẩn Hard-Iron (Offset) & Soft-Iron (Scale) + Hỗ trợ Đặt Dọc/Ngang La bàn GY-271
float magOffsetX = 0.0f, magOffsetY = 0.0f, magOffsetZ = 0.0f;
float magScaleX  = 1.0f, magScaleY  = 1.0f, magScaleZ  = 1.0f;
uint8_t magMountMode       = MAG_MOUNT_VERT_Z_FWD;
float   magYawOffsetDeg    = 0.0f;
float   lastRawMagAzimDeg  = 0.0f;
bool    headingFilterInit  = false;
bool    magAutoCalibActive = false;
unsigned long magCalibEndMs = 0;
float   magCalMinX = 0.0f, magCalMaxX = 0.0f;
float   magCalMinY = 0.0f, magCalMaxY = 0.0f;
float   magCalMinZ = 0.0f, magCalMaxZ = 0.0f;
bool    magCalHasSample    = false;

// S-06 & S-07: Cấu hình chu kỳ phát LoRa & Bán kính Neo Ảo DP
unsigned long loraTxIntervalMs = LORA_DEFAULT_TX_INTERVAL_MS; // Mặc định 1000ms (500..5000ms)
float dpSafeRadiusM     = 1.5f; // Bán kính vùng chết Neo Ảo DP (m)
float dpActivateRadiusM = 2.5f; // Bán kính kích hoạt đẩy DP (m)

// Bộ lọc vị trí GPS (Median-3 + EMA alpha=0.25) & HDOP cho DP/RTH
double filtGpsLat = 0.0, filtGpsLng = 0.0;
float  gpsHdop    = 99.9f;

// Máy trạng thái Return-To-Home (RTH FSM - Mục 3.2)
RthFsmState rthState = RTH_IDLE;
unsigned long rthStartMs = 0;
unsigned long rthGpsLossStartMs = 0;

// P3-3.3 & 3.4: Máy trạng thái Sục rửa đầu dò tự động (30s) & Lấy mẫu nước tự động (20s) Non-blocking
CleanSensorState cleanState = CLEAN_IDLE;
unsigned long cleanStepStartMs = 0;

SampleWaterState sampleState = SAMPLE_IDLE;
unsigned long sampleStepStartMs = 0;
uint8_t sampleBottleIdx = 0;

// Cấu hình cảnh báo Cloud/SMS (có thể đổi qua Serial: SMS:<số điện thoại>)
char smsAlertNumber[24] = "";
unsigned long lastAlarmPushMs = 0;
uint32_t simGsFailCnt = 0;
uint32_t loraTxOkCnt  = 0;
uint32_t loraTxFailCnt = 0;
uint32_t loraHwCrcErrCnt = 0;
uint32_t loraLbtDeferCnt = 0;
uint32_t loraRecoveryCnt = 0;
bool     pendingPongReply = false;
unsigned long pendingPongId = 0;
int      pendingPongRssi = 0;
float    pendingPongSnr  = 0.0f;

// Trạng thái tự hành quay về Home GPS
bool  returnHomeActive = false;
float homeDistanceM    = 0.0f;
float gpsSpeedKmph     = 0.0f;
float gpsAltM          = 0.0f;
uint8_t gpsSats        = 0;
bool  gpsFixValid      = false;
unsigned long lastGpsFixMs = 0; // Lan cuoi co toa do GPS hop le (timeout 5s -> mat FIX that su)
uint16_t flags2        = 0;
volatile uint16_t depthSourceFlags = 0; // Core 1 ghi cờ độ sâu riêng, Core 0 gộp nguyên tử vào flags2 (Fix #C4)
unsigned long sirenOnSinceMs = 0;       // Theo dõi thời gian bật còi để tự tắt & điều khiển từ xa (Fix #C5)
unsigned long uprightRecoveryStartMs = 0;
bool co2Triggered      = false;
bool victimAlertActive = false;
uint32_t victimFoundCount = 0;
uint8_t lastVictimConfPct = 0;
double lastVictimLat = 0.0;
double lastVictimLng = 0.0;
volatile bool reqSarRescuePulse = false;

// Khởi tạo module SIM 4G (APN + NETOPEN) theo từng bước Non-blocking
uint8_t simInitStep       = 0;
unsigned long simInitTick = 0;
volatile bool simNetOpen           = false;
TaskHandle_t core0TaskHandle = nullptr;

// Cờ nhận diện từng linh kiện phần cứng thực tế 100% (Tuyệt đối không báo ảo!)
bool hasMPU6050      = false;
uint8_t mpuAddr      = MPU6050_ADDR;
int curSdaPin        = I2C_SDA_PIN;
int curSclPin        = I2C_SCL_PIN;
unsigned long lastI2cCheckTick = 0;
unsigned long lastMpuReadUs    = 0;
bool hasGY271        = false;
uint8_t gy271Addr    = 0x0D; // 0x0D (QMC5883L) hoac 0x1E (HMC5883L)
unsigned long winchInchUntilMs = 0;
bool virtualAnchorActive = false;
double virtualAnchorLat  = 0.0;
double virtualAnchorLng  = 0.0;
bool loraReady       = false;
volatile bool simModemOnline  = false;
unsigned long lastSimOkMs = 0;
volatile unsigned long last4gCloudOkMs = 0;
volatile bool is4GFallback    = false;
uint16_t hwHealthMask = 0;
unsigned long lastDiagPrintMs = 0;

// Tần số thực thi đa nhiệm trên 2 nhân CPU (Hz)
volatile uint32_t core0LoopCnt = 0;
volatile uint32_t core1LoopCnt = 0;
uint16_t core0Hz = 20;
uint16_t core1Hz = 250;
unsigned long lastHzStatMs = 0;

// Hàng đợi lệnh an toàn luồng từ Core 0 (4G/USB) chuyển sang Core 1 thực thi
QueueHandle_t core0CmdQueue        = nullptr;
volatile bool reqKalmanBatReset    = false;
volatile bool reqForceRth          = false;
volatile bool reqLeakFailsafe      = false;
volatile bool reqLoraDiagPrint     = false;
volatile bool reqSirenStop         = false;
volatile uint8_t reqSirenPat       = SIREN_PAT_OFF;
volatile unsigned long reqSirenDurMs = 0;
volatile bool reqSirenAuto         = true;
volatile bool pendingPrfLoRa       = false;
char pendingPrfLoRaBuf[220]        = "";
volatile bool reqSaveNvsUrl      = false;
volatile bool reqSaveNvsCalib    = false;
volatile bool reqSaveNvsHome     = false;
volatile bool reqSaveNvsImu      = false;
volatile bool reqEnterDeepSleep  = false;
volatile bool reqReboot          = false;
volatile bool reqFactoryReset    = false;
volatile bool reqStatusPrint     = false;
volatile bool reqWifiOtaOn       = false;
volatile bool reqWifiOtaOff      = false;
volatile bool reqSaveNvsWifi     = false;
volatile bool reqWifiInfoPrint   = false;
volatile bool reqWifiScanPrint   = false;

// Cấu hình & Trạng thái Nạp Firmware qua Wi-Fi (Web /update + ArduinoOTA :3232)
WebServer usvWebServer(80);
bool usvWebRoutesRegistered = false;
bool wifiOtaEnabledCfg      = false; // Lưu NVS ("wifi_ota"), mặc định TẮT để bảo mật & tiết kiệm pin (bật qua OTA_ON / LoRa CMD29)
bool wifiOtaActive          = false;
bool usvArduinoOtaStarted   = false;
volatile bool otaInProgress = false;
unsigned long otaStartMs    = 0;
bool usvOtaUploadAuth       = false;
bool usvOtaHeaderChecked    = false;
char usvStaSsid[48]         = DEFAULT_STA_WIFI_SSID;
char usvStaPass[48]         = DEFAULT_STA_WIFI_PASS;
char usvOtaToken[48]        = DEFAULT_GCS_ADMIN_TOKEN;

// Biến điều khiển nhận từ Trạm bờ (LoRa hoặc 4G Fallback)
int cmdMotor  = 0;      // -255..255 (Lệnh mục tiêu từ Trạm bờ)
int curMotor  = 0;      // -255..255 (Tốc độ thực tế sau Soft-Start Ramp)
int curMotorMaxAbs = 0; // max(|leftOut|, |rightOut|) cho Anti-Jam khi quay tại chỗ (pivot)
int curMotorL = 0, curMotorR = 0, targetMotorL = 0, targetMotorR = 0;
int cmdRudder = 90;     // 45..135 độ
int cmdWinch  = 0;      // 0: Dừng, 1: Hạ, 2: Thu, 3: Auto đo 3 tầng
bool wifiDirectEnabled       = true;
unsigned long lastWifiJoyMs  = 0;
IPAddress wifiDirectPeerIp(0, 0, 0, 0);
uint16_t wifiDirectPeerPort  = USV_WIFI_UDP_PORT;

// Bộ điều khiển Tự hành Giữ hướng La bàn (Autopilot PID Heading Hold) & Neo GPS
bool  headingHoldActive  = false;
float targetHeadingDeg   = 0.0f;
float pidHeadingIntegral = 0.0f;
float lastGyroYawRate    = 0.0f;
unsigned long lastPidTickMs = 0;
double homeGpsLat = 0.0, homeGpsLng = 0.0;

// Quản lý thời gian & trạng thái bảo vệ Non-blocking
unsigned long lastCmdRxTime     = 0;
unsigned long lastLoraTx        = 0;
unsigned long lastLoraHealthMs  = 0;
unsigned long lastSimTx         = 0;
unsigned long lastSimPingMs     = 0;
unsigned long lastSoftStartTick = 0;
unsigned long lastTempReqTick   = 0;
unsigned long winchStartTick    = 0;
unsigned long lowBatDangerStart = 0;
unsigned long lowBatTier2Start  = 0;
unsigned long lowBatTier3Start  = 0;
bool batTier3CutoffActive       = false;
bool batTier2RthTriggered       = false;
unsigned long brownoutCooldownUntil = 0;

// Bộ đệm tĩnh nhận UART2 (SIM A7680C) và USB Serial0 (Zero-Heap, Non-blocking 100%)
char simRxLine[160];
size_t simRxIdx = 0;
char usbRxLine[180];
size_t usbRxIdx = 0;
bool emergencyAlertSent = false;

// Cấu hình & Máy trạng thái đẩy dữ liệu Google Sheets qua SIM 4G A7680C
char googleScriptUrl[180] = DEFAULT_GOOGLE_SCRIPT_URL;
char cloudServerUrl[180]  = "";
char cloudApiKey[64]      = DEFAULT_GCS_ADMIN_TOKEN;
unsigned long usvSrvPushOkCnt   = 0;
unsigned long usvSrvPushFailCnt = 0;
int usvSrvLastHttp              = 0;
volatile bool reqSaveCloudCfg   = false;
SimGSheetsState simGsState       = SIM_GS_IDLE;
unsigned long   simGsStepTick    = 0;
volatile bool   pendingGsProfile = false;
bool            currentGsIsPrf   = false;
uint32_t        simGsSuccessCnt  = 0;
int             simLastHttpCode  = 0;
int             simLastDataLen   = 0;

// Máy trạng thái gửi SMS cảnh báo thật qua SIM 4G A7680C (Fix #C9)
SimSmsState     simSmsState      = SMS_IDLE;
unsigned long   simSmsTick       = 0;
bool            smsPending       = false;
char            smsBodyText[140] = "";
unsigned long   lastSmsAlertMs   = 0;

// Nhấc bùn đáy Non-blocking & Khóa chống đập bùn lặp lại
bool isReliftingFromMud   = false;
unsigned long reliftStart = 0;
bool mudBottomLatched     = false;

// Chống kẹt chân vịt (Anti-Jam State Machine Non-blocking)
JamState jamState          = JAM_NORMAL;
unsigned long jamTimerTick = 0;
unsigned long overAmpStart = 0;
uint8_t jamConsecutiveStrikes = 0;
unsigned long lastNormalRunTick = 0;

// Máy trạng thái Auto đo 3 tầng nước (Mặt - Giữa - Đáy)
AutoProfileStage autoStage     = AUTO_STAGE_OFF;
unsigned long    autoStageTick = 0;
WaterLayerSample layerSurface  = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};
WaterLayerSample layerMiddle   = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};
WaterLayerSample layerBottom   = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};

// Phản hồi Telemetry đồng bộ ngay sau khi nhận lệnh từ Trạm bờ
bool pendingTelemetryReply      = false;
unsigned long cmdReceivedAtTick = 0;
uint8_t systemAlertFlags        = ALERT_NONE;
uint32_t usvTxSeq               = 0;


uint8_t currentLoraTxPower = LORA_TX_POWER_DBM;
uint8_t currentLoraProfile = LORA_DEFAULT_PROFILE; // 0:TURBO SF7/500k (MĐ) | 1:SF7/250k | 2:SF8 | 3:SF9 | 4:SF10
bool magInvertDir = false;
float magSpinGyroCorr = 0.0f;
float magPrevSpinDeg = -999.0f;
CoulombCounter coulombState;
RtcaSensorGuard rtcaPH, rtcaTDS, rtcaNTU;
bool rtcaWaterAnomaly = false;
bool rawRtcaLogEnabled = false;
float lastRawPhVal = 0.0f;
float lastRawTdsVal = 0.0f;
float lastRawNtuVal = 0.0f;
float rtcaPhInst = 0.45f;
float rtcaPhCum = 1.35f;
uint8_t rtcaPhStreak = 3;
float rtcaTdsInst = 110.0f;
float rtcaTdsCum = 320.0f;
float rtcaNtuInst = 30.0f;
float rtcaNtuCum = 90.0f;
volatile uint32_t rfAuthFailCount = 0;
uint32_t rfAuthFailWindowCnt = 0;
unsigned long rfAuthFailWindowStartMs = 0;
uint8_t valQcvnGrade = QCVN_UNRANKED;
bool hasADS1115 = false;
float valAdsMv[4] = {0.0f, 0.0f, 0.0f, 0.0f};
uint8_t adsChanValidMask = 0;
bool camCutoffActive = false;
bool leakAlertActive = false;
bool obsSnapshotPending = false;
uint32_t obsSnapshotSeq = 0;
unsigned long simActivePushIntervalMs = GSHEETS_PUSH_INTERVAL_MS;
bool sirenAutoEventsEnabled = true;
WayPoint gridWaypoints[WAYPOINT_MAX_COUNT] = {{0.0, 0.0}};
uint8_t gridWpCount = 0;
uint8_t gridWpIdx = 0;
bool gridMissionActive = false;

volatile ActiveLinkTier usvActiveLinkTier = LINK_LORA_RF;
TriLinkMode usvTriLinkMode = TRILINK_AUTO;
bool sim4gTurboEnabled = true;
uint32_t usvWifiUdpRxCnt = 0;
uint32_t usvWifiUdpTxCnt = 0;
uint32_t usvHandoverCount = 0;
char usvLastHandoverReason[32] = "BOOT";
uint8_t usvI2cFoundMask = 0;
float lakeMaxSafeDepthM = 1.85f;
double shoalLat = 0.0, shoalLng = 0.0;
bool drActive = false;
double drLat = 0.0, drLng = 0.0;
unsigned long drLastStepMs = 0;
unsigned long gpsLostForDrMs = 0;
bool hasThermalCam = false;
uint8_t thermalSensorKind = 0;
float thermalMinC = 0.0f, thermalMaxC = 0.0f, thermalAvgC = 0.0f;
float thermalObjC = 0.0f, thermalAmbC = 0.0f, thermalDeltaWaterC = 0.0f;
uint8_t thermalHotspotPct = 0;
float thermalGrid8x8[64] = {0};
uint8_t usvBinaryTeleMode = 0;
bool reverseDebrisActive = false;
unsigned long reverseDebrisStartMs = 0;
unsigned long lastLoraProbeMs = 0;
bool proEcoDerateActive = false;
unsigned long lowBatProEcoStart = 0;
unsigned long lowBatProRthStart = 0;
volatile uint32_t usvWifiCloudPushCount = 0;
volatile int usvWifiCloudLastHttp = 0;
