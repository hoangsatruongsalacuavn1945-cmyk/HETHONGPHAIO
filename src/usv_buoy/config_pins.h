#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <LoRa.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <ESP32Servo.h>
#include <TinyGPSPlus.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <driver/adc.h>
#include <esp32-hal-rgb-led.h>
#include "usv_common.h"

// =========================================================================
// CHỌN LOẠI MẠCH ĐỘNG CƠ (Mặc định dùng L298N = 0, nếu dùng Motor Shield = 1)
// =========================================================================
#define USE_ARDUINO_MOTOR_SHIELD  0
#define USE_BTS7960_DRIVER        0
#ifndef USE_DUAL_MOTOR_L298N
#define USE_DUAL_MOTOR_L298N      1
#endif
// H-01: Giới hạn PWM an toàn cho L298N (165/255 ~ 65% duty) chống quá nhiệt khi kéo motor 775;
// Khi nâng cấp lên BTS7960 (USE_BTS7960_DRIVER == 1), cho phép mở 100% công suất (255 PWM).
#if USE_BTS7960_DRIVER
  #define MOTOR_MAX_SAFE_PWM      255
#else
  #define MOTOR_MAX_SAFE_PWM      165
#endif

// =========================================================================
// 1. ĐỊNH NGHĨA CHÂN ESP32-S3-WROOM-1 (GIỮ NGUYÊN 100% THEO SƠ ĐỒ PHẦN CỨNG)
// =========================================================================
// --- Trái: 5 Kênh ADC1 + Nhiệt độ DS18B20 + I2C + 2 Công tắc hành trình ---
// Fix #C1: Luôn giữ PIN_BAT_3S ở GPIO 3 (không dùng GPIO 2 để tránh trùng I2C_SCL_PIN = 2)
#define PIN_BAT_3S        3   // [ADC1] Cầu trở 33k/10k (hoặc 47k/10k cho Solar) đo áp Pin từ B+
#define PIN_TDS           4   // [ADC1] Cảm biến TDS
#define PIN_TURBIDITY     5   // [ADC1] Cảm biến Độ đục (Chế độ Analog AO)
#define PIN_DS18B20       6   // [1-Wire] Cảm biến nhiệt độ nước DS18B20
#define PIN_PH            7   // [ADC1] Cảm biến đo pH (PH-4502C / E-201-C chân Po)
#define PIN_ACS712        8   // [ADC1] Cảm biến dòng ACS712 20A (Đo cả dòng nạp Solar âm & dòng xả tải dương)

#define I2C_SDA_PIN       1   // [I2C SDA Chung] MPU6050 (0x68) + GY-271 (0x0D) + LiDAR TFmini-Plus (0x10) + VL53L0X (0x29) + INA219 (0x40/0x41)
#define I2C_SCL_PIN       2   // [I2C SCL Chung] Bus I2C 100kHz dùng chung tất cả thiết bị I2C
#define MPU6050_ADDR      0x68
#define GY271_ADDR        0x0D
#define TFMINI_I2C_ADDR   0x10

#define PIN_CT1_BOTTOM    38  // [CT Hành trình 1] Chống chùng bùn (COM->GND, NO->38)
#define PIN_CT2_TOP_HOME  39  // [CT Hành trình 2] Điểm gốc Home (COM->GND, NO->39)

// --- Bộ cảm biến khoảng cách: Siêu âm chống nước mũi phao (GPIO 35/36) + LiDAR 360° YDS2MD-3-1 (GPIO 37/47) ---
// LƯU Ý: KHÔNG dùng GPIO 19/20 vì trên ESP32-S3 đó là cặp Native USB D-/D+!
// Chân ECHO của Siêu âm bắt buộc qua cầu phân áp 10kΩ/20kΩ hạ 5V -> 3.3V để bảo vệ GPIO ESP32-S3!
#if !defined(BOARD_HAS_PSRAM) && !defined(CONFIG_SPIRAM_MODE_OCT)
  #ifndef USE_YDS2MD_LIDAR
  #define USE_YDS2MD_LIDAR 1
  #endif
#else
  #define USE_YDS2MD_LIDAR 0
#endif

#ifndef PIN_DIST_TRIG
#define PIN_DIST_TRIG     35  // TRIG #1 Trước (Front - Siêu âm chống nước mũi phao)
#endif
#ifndef PIN_DIST_ECHO
#define PIN_DIST_ECHO     36  // ECHO #1 Trước (Front -> GPIO 36, phân áp 10k/20k)
#endif

// ---- Cảm biến Siêu âm #2 HC-SR04 (Đo gần 2.5–400cm / Lấp vùng mù <20cm & Bảo vệ Đuôi Phao) ----
#ifndef PIN_HCSR04_TRIG
#define PIN_HCSR04_TRIG   PIN_DIST_TRIG // Dùng chung xung TRIG GPIO 35 (hoặc gán GPIO riêng nếu tách)
#endif
#ifndef PIN_HCSR04_ECHO
  #if !defined(BOARD_HAS_PSRAM) && !defined(CONFIG_SPIRAM_MODE_OCT) && !defined(USE_SAFE_ALT_PINOUT)
    #define PIN_HCSR04_ECHO 44  // Chân RX/GPIO44 (qua cầu phân áp 10k/20k 5V->3.3V)
  #else
    #define PIN_HCSR04_ECHO -1
  #endif
#endif
#define HCSR04_MIN_VALID_CM 2.5f
#define HCSR04_MAX_VALID_CM 400.0f

// ---- Cảm biến Nhiệt độ & Độ ẩm Không khí / Khoang IP67 DHT11 ----
#ifndef PIN_DHT11
  #ifdef USE_SAFE_ALT_PINOUT
    #define PIN_DHT11     -1  // Nhường GPIO 48 cho PIN_CO2_TRIGGER khi bật USE_SAFE_ALT_PINOUT
  #else
    #define PIN_DHT11     48  // Chân non-strapping an toàn (DATA -> GPIO48, 3.3V, GND)
  #endif
#endif

#if USE_YDS2MD_LIDAR
  #define PIN_DIST_L_TRIG -1  // Nhường GPIO 37 cho UART0 RX của LiDAR 360° YDS2MD-3-1
  #define PIN_DIST_L_ECHO -1
  #define PIN_DIST_R_TRIG -1  // Nhường GPIO 47 cho PWM điều tốc motor (M-C) của LiDAR 360°
  #define PIN_DIST_R_ECHO -1
  #define PIN_LIDAR_RX    37  // Nối thẳng YDS2MD TX (3.3V TTL) -> GPIO 37
  #define PIN_LIDAR_PWM   47  // Nối YDS2MD M-C -> GPIO 47 (LEDC 20 kHz)
  #define LIDAR_LEDC_CH   6   // Kênh LEDC riêng (Motor L=4, R=5; Servo=0..3)
  #define LIDAR_LEDC_FREQ 20000
  #define LIDAR_LEDC_RES  8
#else
  #ifndef PIN_DIST_L_TRIG
  #define PIN_DIST_L_TRIG 35
  #endif
  #ifndef PIN_DIST_L_ECHO
  #define PIN_DIST_L_ECHO 37
  #endif
  #ifndef PIN_DIST_R_TRIG
  #define PIN_DIST_R_TRIG 35
  #endif
  #ifndef PIN_DIST_R_ECHO
  #define PIN_DIST_R_ECHO 47
  #endif
#endif
#ifndef SONAR_MIN_VALID_CM
#define SONAR_MIN_VALID_CM 20.0f // Vùng mù tối thiểu của cảm biến siêu âm chống nước JSN-SR04T (20 cm)
#endif

#if defined(BOARD_HAS_PSRAM) || defined(CONFIG_SPIRAM_MODE_OCT)
  #if (PIN_DIST_TRIG == 35 || PIN_DIST_TRIG == 36 || PIN_DIST_TRIG == 37 || \
       PIN_DIST_ECHO == 35 || PIN_DIST_ECHO == 36 || PIN_DIST_ECHO == 37 || \
       PIN_DIST_L_ECHO == 35 || PIN_DIST_L_ECHO == 36 || PIN_DIST_L_ECHO == 37)
    #error "GPIO 35/36/37 conflict with Octal PSRAM on ESP32-S3-N16R8! Remap sonar pins when BOARD_HAS_PSRAM or CONFIG_SPIRAM_MODE_OCT is enabled."
  #endif
#endif

// --- Tùy chọn đo Solar/Boost qua ADC (chỉ bật nếu không dùng INA219 I2C 0x40/0x41 và mạch không xung đột GPIO) ---
#ifdef ENABLE_SOLAR_BOOST_ADC
  #ifndef PIN_SOLAR_ADC
    #error "ENABLE_SOLAR_BOOST_ADC requires defining PIN_SOLAR_ADC to a free non-I2C ADC pin!"
  #endif
  #ifndef PIN_BOOST_ADC
    #error "ENABLE_SOLAR_BOOST_ADC requires defining PIN_BOOST_ADC to a free non-I2C ADC pin!"
  #endif
  #if (PIN_SOLAR_ADC == I2C_SDA_PIN) || (PIN_SOLAR_ADC == I2C_SCL_PIN) || (PIN_BOOST_ADC == I2C_SDA_PIN) || (PIN_BOOST_ADC == I2C_SCL_PIN)
    #error "PIN_SOLAR_ADC / PIN_BOOST_ADC conflicts with I2C_SDA_PIN/I2C_SCL_PIN (GPIO 1/2)!"
  #endif
#endif

// --- Chân bơm sục rửa & lấy mẫu nước tùy chọn (-1 = chưa gắn relay bơm) ---
#define PIN_CLEAN_PUMP    -1
#define PIN_SAMPLE_PUMP   -1

// --- Phải: LoRa Ra-02 (NSS=15) + 2 Servo + L298N/Shield + SIM A7680C + GPS ---
#define LORA_NSS_PIN      15  // Cố định theo yêu cầu
#define LORA_SCK_PIN      11  // An toàn tuyệt đối cho cả bản N16R8
#define LORA_MISO_PIN     13
#define LORA_MOSI_PIN     14
#define LORA_RST_PIN      21
#define LORA_DIO0_PIN     -1  // Không dùng DIO0 (đọc IRQ trực tiếp qua SPI; nhường GPIO 47 cho HC-SR04 Phải)

#define PIN_SERVO_WINCH   9   // Servo 1: Tời MG996R 360°
#if USE_DUAL_MOTOR_L298N == 0
#define PIN_SERVO_RUDDER  10  // Servo 2: Bánh lái MG90S
#endif
#ifdef USE_SAFE_ALT_PINOUT
  #ifndef PIN_CO2_TRIGGER
  #define PIN_CO2_TRIGGER   48  // [Alt Safe Pinout] Safe non-strapping GPIO (off GPIO 43 U0TXD; disables RGB LED on GPIO 48)
  #endif
  #ifndef PIN_SIREN_BUZZER
    #if USE_DUAL_MOTOR_L298N && (defined(BOARD_HAS_PSRAM) || defined(CONFIG_SPIRAM_MODE_OCT))
    #define PIN_SIREN_BUZZER  46  // [Alt Safe Pinout] Avoid GPIO 44 (PIN_MOTOR_R_IN4 in Dual L298N Octal-PSRAM mode)
    #else
    #define PIN_SIREN_BUZZER  44  // [Alt Safe Pinout] Dời khỏi Strapping GPIO 46 & tránh USB 19/20, Sonar 35/36
    #endif
  #endif
#else
  #ifndef PIN_CO2_TRIGGER
  #define PIN_CO2_TRIGGER   45  // Kích Rơ-le Solenoid bung Phao Cứu Sinh CO2 khi lật úp (>60° >3s)
  #endif
  #ifndef PIN_SIREN_BUZZER
  #define PIN_SIREN_BUZZER  46  // Còi hú cứu hộ khẩn cấp & cảnh báo cộng đồng
  #endif
#endif
#if (PIN_DHT11 >= 0) && (PIN_DHT11 == PIN_CO2_TRIGGER)
  #error "PIN_DHT11 conflicts with PIN_CO2_TRIGGER (GPIO 48)! Remap PIN_DHT11 or disable it (-1)."
#endif

#define PIN_MOTOR_PWM     16  // L298N: ENA  | Motor Shield: PWMA (D3)
#define PIN_MOTOR_IN1     40  // L298N: IN1  | Motor Shield: DIRA (D12)
#define PIN_MOTOR_IN2     12  // L298N: IN2  | Motor Shield: BRAKEA (D9)

#define PIN_MOTOR_R_PWM   10  // L298N Channel B: ENB (yielded from PIN_SERVO_RUDDER when USE_DUAL_MOTOR_L298N == 1)
#define PIN_MOTOR_R_IN3   43  // L298N Channel B: IN3
#if defined(BOARD_HAS_PSRAM) || defined(CONFIG_SPIRAM_MODE_OCT)
  #define PIN_MOTOR_R_IN4 44  // L298N Channel B: IN4 (avoid Octal PSRAM GPIO 33-37)
#else
  #define PIN_MOTOR_R_IN4 34  // L298N Channel B: IN4
#endif

#define SIM_TX2_PIN       41  // Nối vào chân RXD của SIM A7680C
#define SIM_RX2_PIN       42  // Nối vào chân TXD của SIM A7680C

#define GPS_TX1_PIN       17  // [Chờ lắp sau] Nối vào chân RX của GPS NEO-6M
#define GPS_RX1_PIN       18  // [Chờ lắp sau] Nối vào chân TX của GPS NEO-6M

// Kênh PWM LEDC riêng cho Motor (Tránh xung đột Timer 0,1 của thư viện ESP32Servo)
#define MOTOR_LEDC_CH     4
#define MOTOR_R_LEDC_CH   5
#define MOTOR_LEDC_FREQ   5000
#define MOTOR_LEDC_RES    8

#define USV_WIFI_UDP_PORT    4210
#define WIFI_JOY_DEADMAN_MS  650UL

// Ngưỡng bảo vệ an toàn & Watchdog
#define CURRENT_JAM_LIMIT_A     2.80f   // Dòng kẹt chân vịt (A)
#define WINCH_MAX_RUN_TIME_MS   25000UL // Thời gian chạy tời tối đa chống đứt cáp (25s)
#define MUD_RELIFT_TIME_MS      350UL   // Thời gian nhấc nhẹ khỏi bùn đáy (350ms ~ 5cm)
#define WDT_TIMEOUT_SEC         8       // Hardware Task Watchdog 8 giây

// Tự hành quay về Home GPS & cảnh báo Cloud
#define RETURN_HOME_RADIUS_M    2.5f    // Bán kính coi như đã về tới Home (m)
#define RETURN_HOME_MOTOR_PWM   150     // Công suất động cơ khi tự hành về Home
#define GSHEETS_ALARM_COOLDOWN_MS 60000UL // Giới hạn tần suất đẩy cảnh báo khẩn lên Cloud
#define SIM_HTTP_TIMEOUT_MS     12000UL // Chờ tối đa phản hồi HTTP của SIM


// ---- Chân tùy chọn: Cách ly vòng đất MOSFET, Rò nước IP67 & Cắt nguồn CAM ----
#ifndef PIN_PH_PWR_EN
#define PIN_PH_PWR_EN   -1  // Đặt GPIO (nếu lắp MOSFET đóng cắt nguồn đầu dò pH luân phiên)
#endif
#ifndef PIN_TDS_PWR_EN
#define PIN_TDS_PWR_EN  -1  // Đặt GPIO (nếu lắp MOSFET đóng cắt nguồn đầu dò TDS luân phiên)
#endif
#ifndef PIN_LEAK_SENSOR
#define PIN_LEAK_SENSOR -1  // Đặt GPIO (điện cực rò ẩm đáy khoang IP67 nối GND, Active LOW)
#endif
#ifndef PIN_CAM_PWR_EN
#define PIN_CAM_PWR_EN  -1  // Đặt GPIO (MOSFET/Relay cắt nguồn ESP32-CAM khi Pin < 30%)
#endif
#ifndef WAYPOINT_MAX_COUNT
#define WAYPOINT_MAX_COUNT 32
#endif
extern OneWire oneWire;
extern DallasTemperature ds18b20;
extern Servo winchServo;
extern Servo rudderServo;
extern TinyGPSPlus gps;
extern Preferences nvsPrefs;
extern portMUX_TYPE dataMux;
extern portMUX_TYPE sonarMux;
extern Kalman1D kalmanPH;
extern Kalman1D kalmanTDS;
extern Kalman1D kalmanNTU;
extern Kalman1D kalmanAmp;
extern Kalman1D kalmanBat;
enum SonarDir : uint8_t { SONAR_FRONT = 0, SONAR_LEFT = 1, SONAR_RIGHT = 2, SONAR_HCSR04 = 3, SONAR_COUNT = 4 };
struct SonarChannel {
  int8_t                 trigPin;
  int8_t                 echoPin;
  volatile unsigned long echoStartUs;
  volatile unsigned long echoWidthUs;
  volatile bool          echoReady;
  volatile bool          echoHigh;
  volatile uint32_t      isrEdgeCnt;
  volatile unsigned long lastRawUs;
  unsigned long          echoHighSinceMs;
  unsigned long          lastValidMs;
  float                  hist[3];
  uint8_t                histCnt;
  float                  distCm;
  bool                   valid;
  Kalman1D               kalman;
  float                  minCm;
  float                  maxCm;
};
extern SonarChannel sonarCh[SONAR_COUNT];
extern bool hasVL53L0X;
extern bool hasTFminiPlus;
extern float valLidarFrontCm;
extern float valSonarFrontCm;
extern bool  sonarFrontRawValid;
extern uint8_t distFrontSource; // 0=NONE, 1=SONAR, 2=LIDAR, 3=FUSED
extern bool distValid;
extern bool distFrontValid;
extern bool distLeftValid;
extern bool distRightValid;
extern unsigned long lastDistPingMs;
extern uint8_t sonarRrIdx;
extern float valDistCm;
extern float valDistFrontCm;
extern float valDistLeftCm;
extern float valDistRightCm;
extern int obsAvoidRudderDeg;
extern bool obstacleAvoidEnabled;
extern bool obstacleWarnActive;
extern bool obstacleStopActive;
enum ObstacleAvoidState : uint8_t {
  OBS_CLEAR = 0,
  OBS_WARN_SLOW,
  OBS_AVOID_BRAKE,
  OBS_AVOID_BACK_TURN
};
extern ObstacleAvoidState obsState;
extern unsigned long obsTimerMs;
extern bool hasInaSolar;
extern bool hasInaBoost;
extern bool solarChargingActive;
extern bool boostHealthy;
extern bool solarEcoMode;
extern bool thermalEcoActive;
extern float valSolarVolt;
extern float valSolarAmp;
extern float valSolarWatt;
extern float valBoostVolt;
extern float valBoostAmp;
extern float valSignedAmp;
extern uint8_t forcedBatteryCells;
extern uint8_t powerSystemState;
extern float acsNominalZeroVolt;
extern unsigned long tier3RecoverHoldStartMs;
extern unsigned long tier3RecoveredAtMs;
extern volatile int winchMode;
extern bool winchHomingLatched;
extern volatile bool trigBottomMud;
extern volatile bool trigTopHome;
extern volatile uint64_t lastIsrMudUs;
extern volatile uint64_t lastIsrHomeUs;
extern volatile bool winchFaultActive;
extern float valPH, valTDS, valNTU, valTemp, valDO;
extern float valAmp, valVolt3S, valRoll, valPitch, valHeading;
extern float rawRollUncomp, rawPitchUncomp;
extern float rollTareOffset, pitchTareOffset;
extern bool imuBootTareDone;
extern int imuWarmupSamples;
extern float mpuAxG, mpuAyG, mpuAzG, mpuTiltDeg;
extern float gyroBiasX, gyroBiasY, gyroBiasZ;
extern float gyroBiasSumX, gyroBiasSumY, gyroBiasSumZ;
extern float imuBootRollSum, imuBootPitchSum;
extern bool imuGyroCalibDone;
extern bool autoCmdLatched;
extern float valMpuTemp;
extern float valS3ChipTemp;
extern float valEC;
extern int valWQI;
extern bool hasMS5837;
extern bool ms5837Is02BA;
extern uint16_t ms5837_C[8];
extern float ms5837PressureMbar;
extern float ms5837TempC;
extern float ms5837SurfaceMbar;
extern bool ms5837Tared;
extern float ms5837DepthM;
extern unsigned long ms5837LastReadMs;
extern uint8_t ms5837Step;
extern unsigned long ms5837StepTick;
extern uint32_t ms5837D1;
extern uint32_t ms5837D2;
extern bool hasAS5600;
extern uint16_t as5600LastRaw;
extern int32_t as5600TotalTicks;
extern int8_t as5600Sign;
extern float as5600DepthM;
extern uint8_t vl53StopVar;
#define  WINCH_SPOOL_CIRCUM_M 0.125f // D = 40mm -> Chu vi ~ 0.125m/vòng
extern float winchDepthM;
extern unsigned long lastDepthCalcMs;
extern double gpsLat, gpsLng;
extern bool sensorsInitialized;
extern bool ds18b20Valid;
extern bool phValid;
extern bool tdsValid;
extern bool ntuValid;
extern bool acs712Valid;
extern bool batValid;
enum AdcFault : uint8_t { ADC_OK = 0, ADC_OPEN = 1, ADC_SATURATED = 2, ADC_NOISY = 3 };
struct AdcDiag {
  uint16_t mv;       // Điện áp trung vị (mV)
  uint16_t swing;    // Độ lệch thử kéo Pull-Up/Pull-Down (mV)
  uint16_t span;     // Độ tản mạn trung vị (mV)
  uint16_t raw;      // Giá trị ADC thô 12-bit
  uint8_t  fault;    // Lý do lỗi mẫu gần nhất
  uint16_t hist;     // Cửa sổ trượt 10 mẫu OK
  uint16_t satHist;  // Cửa sổ trượt 10 mẫu BÃO HÒA
  bool     valid;    // Trạng thái ĐÃ CẮM (có trễ chống nhấp nháy)
  bool     saturated;// Trạng thái VƯỢT DẢI ĐO (có trễ)
  unsigned long lastImpedanceTestMs; // Mốc thời gian đo xung trở kháng 500ms/lần (tránh xả tụ lọc do Boost ripple)
  bool     lastImpedanceOk;          // Kết quả đo trở kháng gần nhất
};
extern AdcDiag diagPH, diagTDS, diagNTU, diagACS, diagBAT;
extern uint16_t adcFaultMask;
extern bool hasGPS;
extern unsigned long lastGpsUartMs;
extern float acsZeroVolt;
extern float phCalibOffset;
extern float phSlopeVPerUnit;
extern float phSlopeAlk;
extern float phRefVolt7;
extern float phRefNeutralVal;
extern float phRefVolt7Init;
extern float phSlopeInit;
extern float phDriftMv;
extern bool  phDriftWarning;
extern float phElectrodeSlopePct;
extern float phZeroOffsetMv;
extern float phCalMv401;
extern float phCalMv686;
extern float phCalMv918;
extern float phCalTempC;
extern bool  ph3PtCalReady;
extern float lastRawPhVolt;
extern float batDividerRatio;
extern float tdsCalibFactor;
extern float ntuCalibOffset;
extern float lastRawBatPinV;
extern bool nvsCalibrated;
extern uint32_t bootCount;
enum CompassMountMode : uint8_t {
  MAG_MOUNT_FLAT           = 0, // Nằm ngang chuẩn
  MAG_MOUNT_VERT_Z_FWD     = 1, // Đặt dọc: chân cắm xuống/lên, mặt chip quay Mũi/Đuôi (Mặc định)
  MAG_MOUNT_VERT_Z_RIGHT   = 2, // Đặt dọc: chân cắm xuống/lên, mặt chip quay Mạn Phải/Trái
  MAG_MOUNT_VERT_EDGE_FWD  = 3, // Đặt dọc xoay cạnh 90°: mặt chip quay Mũi/Đuôi
  MAG_MOUNT_VERT_EDGE_SIDE = 4  // Đặt dọc xoay cạnh 90°: mặt chip quay Mạn
};
extern float magOffsetX, magOffsetY, magOffsetZ;
extern float magScaleX, magScaleY, magScaleZ;
extern uint8_t magMountMode;
extern bool magInvertDir;
extern float magSpinGyroCorr;
extern float magPrevSpinDeg;
extern float magYawOffsetDeg;
extern float lastRawMagAzimDeg;
extern bool headingFilterInit;
extern bool magAutoCalibActive;
extern unsigned long magCalibEndMs;
extern float magCalMinX, magCalMaxX;
extern float magCalMinY, magCalMaxY;
extern float magCalMinZ, magCalMaxZ;
extern bool magCalHasSample;
inline void mapCompassSensorToBody(float sx, float sy, float sz, uint8_t mode,
                                   float& bx, float& by, float& bz, bool invertDir = false) {
  switch (mode) {
    case MAG_MOUNT_VERT_Z_FWD:     bx = sz;  by = sx;  bz = sy;  break;
    case MAG_MOUNT_VERT_Z_RIGHT:   bx = sx;  by = sz;  bz = -sy; break;
    case MAG_MOUNT_VERT_EDGE_FWD:  bx = sz;  by = sy;  bz = -sx; break;
    case MAG_MOUNT_VERT_EDGE_SIDE: bx = sy;  by = sz;  bz = sx;  break;
    case MAG_MOUNT_FLAT:
    default:                       bx = sx;  by = sy;  bz = sz;  break;
  }
  // Khi đặt dọc ngược chân cắm (Pins UP thay vì Pins DOWN), xoay 180° quanh trục mũi X:
  // giữ hệ trục thuận tay phải (bx, -by, -bz) để cả hướng xoay CW/CCW lẫn bù nghiêng 3D đều chuẩn.
  if (invertDir) {
    by = -by;
    bz = -bz;
  }
}

inline void startCompassSpinCalib(unsigned long durationMs = 12000UL) {
  magAutoCalibActive = true;
  magCalHasSample    = false;
  magSpinGyroCorr    = 0.0f;
  magPrevSpinDeg     = -999.0f;
  magCalibEndMs      = millis() + durationMs;
  Serial.println(F("[USV-COMPASS] BAT DAU QUAY 360 DO TRONG 12 GIAY (tu do truc doc + chieu xoay Gyro + Hard/Soft-Iron)..."));
}

extern unsigned long loraTxIntervalMs;
extern float dpSafeRadiusM;
extern float dpActivateRadiusM;
extern double filtGpsLat, filtGpsLng;
extern float gpsHdop;
enum RthFsmState : uint8_t {
  RTH_IDLE = 0,
  RTH_ARMED,
  RTH_TURN_HOME,
  RTH_CRUISE,
  RTH_APPROACH,
  RTH_ARRIVED,
  RTH_ABORT
};
extern RthFsmState rthState;
extern unsigned long rthStartMs;
extern unsigned long rthGpsLossStartMs;
enum CleanSensorState : uint8_t {
  CLEAN_IDLE = 0,
  CLEAN_WASH_PUMP,  // 10s bơm tia nước sạch
  CLEAN_AIR_FLUSH,  // 10s sục khí
  CLEAN_SETTLE      // 10s chờ ổn định điện cực trước khi đọc lại
};
extern CleanSensorState cleanState;
extern unsigned long cleanStepStartMs;
enum SampleWaterState : uint8_t {
  SAMPLE_IDLE = 0,
  SAMPLE_FLUSH_PIPE,  // 5s tráng đường ống
  SAMPLE_FILL_BOTTLE, // 15s bơm đầy chai mẫu
  SAMPLE_DONE
};
extern SampleWaterState sampleState;
extern unsigned long sampleStepStartMs;
extern uint8_t sampleBottleIdx;
extern char smsAlertNumber[24];
extern unsigned long lastAlarmPushMs;
extern uint32_t simGsFailCnt;
extern uint32_t loraTxOkCnt;
extern uint32_t loraTxFailCnt;
extern uint32_t loraHwCrcErrCnt;
extern uint32_t loraLbtDeferCnt;
extern uint32_t loraRecoveryCnt;
extern bool pendingPongReply;
extern unsigned long pendingPongId;
extern int pendingPongRssi;
extern float pendingPongSnr;
extern bool returnHomeActive;
extern float homeDistanceM;
extern float gpsSpeedKmph;
extern float gpsAltM;
extern uint8_t gpsSats;
extern bool gpsFixValid;
extern unsigned long lastGpsFixMs;
extern uint16_t flags2;
extern volatile uint16_t depthSourceFlags;
extern unsigned long sirenOnSinceMs;
extern unsigned long uprightRecoveryStartMs;
extern bool co2Triggered;
extern bool victimAlertActive;
extern uint32_t victimFoundCount;
extern uint8_t lastVictimConfPct;
extern double lastVictimLat;
extern double lastVictimLng;
extern volatile bool reqSarRescuePulse;
extern uint8_t simInitStep;
extern unsigned long simInitTick;
extern volatile bool simNetOpen;
extern TaskHandle_t core0TaskHandle;
extern bool hasMPU6050;
extern uint8_t mpuAddr;
extern int curSdaPin;
extern int curSclPin;
extern unsigned long lastI2cCheckTick;
extern unsigned long lastMpuReadUs;
extern bool hasGY271;
extern uint8_t gy271Addr;
extern unsigned long winchInchUntilMs;
extern bool virtualAnchorActive;
extern double virtualAnchorLat;
extern double virtualAnchorLng;
extern bool loraReady;
extern volatile bool simModemOnline;
extern unsigned long lastSimOkMs;
extern volatile unsigned long last4gCloudOkMs;
extern volatile bool is4GFallback;
extern uint16_t hwHealthMask;
extern unsigned long lastDiagPrintMs;
extern volatile uint32_t core0LoopCnt;
extern volatile uint32_t core1LoopCnt;
extern uint16_t core0Hz;
extern uint16_t core1Hz;
extern unsigned long lastHzStatMs;
struct Core0CmdItem {
  char cmd[180];
  bool isUsb;
};
extern QueueHandle_t core0CmdQueue;
extern volatile bool reqKalmanBatReset;
extern volatile bool reqForceRth;
extern volatile bool reqLeakFailsafe;
extern volatile bool reqLoraDiagPrint;
extern volatile bool reqSirenStop;
extern volatile uint8_t reqSirenPat;
extern volatile unsigned long reqSirenDurMs;
extern volatile bool reqSirenAuto;
extern volatile bool pendingPrfLoRa;
extern char pendingPrfLoRaBuf[220];
extern volatile bool reqSaveNvsUrl;
extern volatile bool reqSaveNvsCalib;
extern volatile bool reqSaveNvsHome;
extern volatile bool reqSaveNvsImu;
extern volatile bool reqEnterDeepSleep;
extern volatile bool reqReboot;
extern volatile bool reqFactoryReset;
extern volatile bool reqStatusPrint;
extern volatile bool reqWifiOtaOn;
extern volatile bool reqWifiOtaOff;
extern volatile bool reqSaveNvsWifi;
extern volatile bool reqWifiInfoPrint;
extern volatile bool reqWifiScanPrint;
extern WebServer usvWebServer;
extern bool usvWebRoutesRegistered;
extern bool wifiOtaEnabledCfg;
extern bool wifiOtaActive;
extern bool usvArduinoOtaStarted;
extern volatile bool otaInProgress;
extern unsigned long otaStartMs;
extern bool usvOtaUploadAuth;
extern bool usvOtaHeaderChecked;
extern char usvStaSsid[48];
extern char usvStaPass[48];
extern char usvOtaToken[48];
extern int cmdMotor;
extern int curMotor;
extern int curMotorMaxAbs;
extern int curMotorL, curMotorR, targetMotorL, targetMotorR;
extern int cmdRudder;
extern int cmdWinch;
extern bool wifiDirectEnabled;
extern unsigned long lastWifiJoyMs;
extern IPAddress wifiDirectPeerIp;
extern uint16_t wifiDirectPeerPort;
extern bool headingHoldActive;
extern float targetHeadingDeg;
extern float pidHeadingIntegral;
extern float lastGyroYawRate;
extern unsigned long lastPidTickMs;
extern double homeGpsLat, homeGpsLng;
extern unsigned long lastCmdRxTime;
extern unsigned long lastLoraTx;
extern unsigned long lastLoraHealthMs;
extern unsigned long lastSimTx;
extern unsigned long lastSimPingMs;
extern unsigned long lastSoftStartTick;
extern unsigned long lastTempReqTick;
extern unsigned long winchStartTick;
extern unsigned long lowBatDangerStart;
extern unsigned long lowBatTier2Start;
extern unsigned long lowBatTier3Start;
extern bool batTier3CutoffActive;
extern bool batTier2RthTriggered;
extern unsigned long brownoutCooldownUntil;
extern char simRxLine[160];
extern size_t simRxIdx;
extern char usbRxLine[180];
extern size_t usbRxIdx;
extern bool emergencyAlertSent;
extern char googleScriptUrl[180];
extern char cloudServerUrl[180];
extern char cloudApiKey[64];
extern unsigned long usvSrvPushOkCnt;
extern unsigned long usvSrvPushFailCnt;
extern int usvSrvLastHttp;
extern volatile bool reqSaveCloudCfg;
enum SimGSheetsState : uint8_t {
  SIM_GS_IDLE = 0,
  SIM_GS_TERM_PREV,
  SIM_GS_HTTPINIT,
  SIM_GS_SSL_CFG,
  SIM_GS_HTTPSSL,
  SIM_GS_HTTPPARA_REDIR,
  SIM_GS_HTTPPARA_URL,
  SIM_GS_HTTPPARA_POST_HDR,
  SIM_GS_HTTPDATA_CMD,
  SIM_GS_HTTPDATA_BODY,
  SIM_GS_HTTPACTION,
  SIM_GS_WAIT_RESPONSE,
  SIM_GS_HTTPREAD,
  SIM_GS_WAIT_READ,
  SIM_GS_HTTPTERM
};
extern SimGSheetsState simGsState;
extern unsigned long simGsStepTick;
extern volatile bool pendingGsProfile;
extern bool currentGsIsPrf;
extern uint32_t simGsSuccessCnt;
extern int simLastHttpCode;
extern int simLastDataLen;
enum SimSmsState : uint8_t {
  SMS_IDLE = 0,
  SMS_CMGF,
  SMS_CMGS,
  SMS_BODY,
  SMS_WAIT
};
extern SimSmsState simSmsState;
extern unsigned long simSmsTick;
extern bool smsPending;
extern char smsBodyText[140];
extern unsigned long lastSmsAlertMs;
extern bool isReliftingFromMud;
extern unsigned long reliftStart;
extern bool mudBottomLatched;
enum JamState : uint8_t {
  JAM_NORMAL = 0,
  JAM_STOP_WAIT,
  JAM_REVERSE_CLEARING,
  JAM_LOCKED_WAIT_RELEASE
};
extern JamState jamState;
extern unsigned long jamTimerTick;
extern unsigned long overAmpStart;
extern uint8_t jamConsecutiveStrikes;
extern unsigned long lastNormalRunTick;
extern AutoProfileStage autoStage;
extern unsigned long autoStageTick;
extern WaterLayerSample layerSurface;
extern WaterLayerSample layerMiddle;
extern WaterLayerSample layerBottom;
extern bool pendingTelemetryReply;
extern unsigned long cmdReceivedAtTick;
extern uint8_t systemAlertFlags;
extern uint32_t usvTxSeq;

struct WayPoint {
  double lat;
  double lng;
};

extern uint8_t currentLoraTxPower;
extern uint8_t currentLoraProfile;
extern CoulombCounter coulombState;
extern RtcaSensorGuard rtcaPH, rtcaTDS, rtcaNTU;
extern bool rtcaWaterAnomaly;
extern bool rawRtcaLogEnabled;
extern float lastRawPhVal, lastRawTdsVal, lastRawNtuVal;
extern float rtcaPhInst, rtcaPhCum;
extern uint8_t rtcaPhStreak;
extern float rtcaTdsInst, rtcaTdsCum;
extern float rtcaNtuInst, rtcaNtuCum;
extern volatile uint32_t rfAuthFailCount;
extern uint32_t rfAuthFailWindowCnt;
extern unsigned long rfAuthFailWindowStartMs;
extern uint8_t valQcvnGrade;
extern bool hasADS1115;
extern float valAdsMv[4];
extern uint8_t adsChanValidMask;
extern bool camCutoffActive;
extern bool leakAlertActive;
extern bool obsSnapshotPending;
extern uint32_t obsSnapshotSeq;
extern unsigned long simActivePushIntervalMs;
extern bool sirenAutoEventsEnabled;
extern WayPoint gridWaypoints[WAYPOINT_MAX_COUNT];
extern uint8_t gridWpCount;
extern uint8_t gridWpIdx;
extern bool gridMissionActive;

// P0-4: Khóa cắt phần cứng trực tiếp chân cầu H trên Core 1 (chống xung đột LEDC/GPIO giữa 2 nhân & tránh deadlock Leak-RTH)
inline void enforceHardwareMotorSafetyGuard() {
  bool leakMustStop = leakAlertActive &&
                      (!returnHomeActive || fabsf(valRoll) > 60.0f || fabsf(valPitch) > 60.0f ||
                       !gpsFixValid || (homeGpsLat == 0.0 && homeGpsLng == 0.0));
  if (jamState == JAM_LOCKED_WAIT_RELEASE || batTier3CutoffActive || leakMustStop) {
    ledcWrite(MOTOR_LEDC_CH, 0);
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
#if USE_DUAL_MOTOR_L298N
    ledcWrite(MOTOR_R_LEDC_CH, 0);
    digitalWrite(PIN_MOTOR_R_IN3, LOW);
    digitalWrite(PIN_MOTOR_R_IN4, LOW);
    curMotorL = 0;
    curMotorR = 0;
    targetMotorL = 0;
    targetMotorR = 0;
#endif
    curMotor = 0;
    curMotorMaxAbs = 0;
    cmdMotor = 0;
  }
}
void driveDualMotorRaw(int leftPwm, int rightPwm);
void applyDifferentialCommand(int motorCmd, int rudderDeg);
void updateSmoothDualMotor();
void startUsvWifiDirect();
void updateUsvWifiDirectUdp();
void updateUsvTriLinkHandover();
void startUsvWifiCloudTask();
extern volatile uint32_t usvWifiCloudPushCount;
extern volatile int usvWifiCloudLastHttp;
bool sendUsvWifiUdpRaw(const char* pkt);
uint8_t scanUsvI2cBusMask();
extern volatile ActiveLinkTier usvActiveLinkTier;
extern TriLinkMode usvTriLinkMode;
extern bool sim4gTurboEnabled;
extern uint32_t usvWifiUdpRxCnt;
extern uint32_t usvWifiUdpTxCnt;
extern uint32_t usvHandoverCount;
extern char usvLastHandoverReason[32];
extern uint8_t usvI2cFoundMask;
extern float lakeMaxSafeDepthM;
extern double shoalLat, shoalLng;
extern bool drActive;
extern double drLat, drLng;
extern unsigned long drLastStepMs;
extern unsigned long gpsLostForDrMs;
extern bool hasThermalCam;
extern uint8_t thermalSensorKind;
extern float thermalMinC, thermalMaxC, thermalAvgC;
extern float thermalObjC, thermalAmbC, thermalDeltaWaterC;
extern uint8_t thermalHotspotPct;
extern float thermalGrid8x8[64];
extern uint8_t usvBinaryTeleMode;
extern bool reverseDebrisActive;
extern unsigned long reverseDebrisStartMs;
extern unsigned long lastLoraProbeMs;
extern bool proEcoDerateActive;
extern unsigned long lowBatProEcoStart;
extern unsigned long lowBatProRthStart;
extern bool dht11Valid, hullCondensationWarn, hcsr04Valid, rearObstacleStopActive;
extern float valAirTemp, valAirHum, valDewPoint, valHeatIndex, valHcsr04Cm, valSoundSpeedMs;
extern float valAdsSpanMv[4];
void updateDht11Sensor();
size_t buildUsvEnvPacket(char* txBuf, size_t bufSize);
void sendUsvEnvFrame();
#include "failsafe_power.h"
#include "sensors_water.h"
#include "winch_ctrl.h"
#include "nav_pid.h"
#include "comms_lora_4g.h"
#include "lidar_yds2md.h"
void pollUsvWifiScanAsync();
