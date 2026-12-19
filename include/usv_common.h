#pragma once
#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "mbedtls/md.h"

#if __has_include("usv_secrets.h")
  #include "usv_secrets.h"
#endif

// =========================================================================
// CHEMSTATION AI v4.2-REAL — HỆ THỐNG PHAO QUAN TRẮC NƯỚC TỰ HÀNH (KHKT)
// Đo Pin Chính Xác + L298N Joystick Vô Cấp + Chẩn Đoán Linh Kiện Thực 100% (Không Báo Ảo)
// =========================================================================
#define FW_VERSION                "5.0-SOLAR-SONAR-PRO"
#define PRO_UPGRADE_SERIES        "5.2-PRO-ULTIMATE"
#define PROTOCOL_VERSION          3

// Số trường telemetry LoRa (USV:...) — dùng chung cho Phao, Trạm bờ và Python bridge (38 cơ bản + 7 chẩn đoán bo mạch = 45)
#define TELEMETRY_FIELD_COUNT     45
#define LORA_PACKET_MAX_LEN       250  // S-01: < 255 byte FIFO phần cứng SX1278 (chống tràn bộ đệm & lỗi CRC)
#define LORA_CMD_MAX_LEN          64
#define LORA_DEFAULT_TX_INTERVAL_MS 160UL // Chu kỳ phát Turbo SF7/BW500 (~6 Hz live telemetry & điều khiển tức thì)
#define NVS_NAMESPACE_BUOY        "chemstation"
#define NVS_NAMESPACE_GCS         "chem_gcs"

// Ngưỡng bảo vệ pin đa tầng theo từng cell (tự nhận diện 1S/2S/3S/4S) — chống chai/cháy nổ/sập nguồn LiPo
#define BAT_CELL_LOW_V            3.35f
#define BAT_CELL_TIER1_WARN_V     3.40f   // Tier 1: Cảnh báo & giới hạn công suất động cơ (3S ~ 10.20V)
#define BAT_CELL_TIER2_RTH_V      3.26f   // Tier 2: Tự hành quay về Home GPS trước khi cạn pin (3S ~ 9.78V)
#define BAT_CELL_TIER3_CUTOFF_V   3.15f   // Tier 3: Cắt khẩn cấp động cơ & tời, giữ nguồn 3.3V cho LoRa/GPS (3S ~ 9.45V)
#define BAT_CELL_CRITICAL_V       3.10f   // Tier 4: Ngưỡng Deep Sleep tự ngắt toàn bộ mạch (3S ~ 9.30V)
#define BAT_PRO_T1_FULL_CELL_V    3.80f   // PRO Tier 1 (11.4V 3S): 100% công suất định mức
#define BAT_PRO_T2_ECO_CELL_V     3.70f   // PRO Tier 2 (11.1V 3S): Giảm 30% công suất đẩy & tắt bớt LED
#define BAT_PRO_T3_RTH_CELL_V     3.50f   // PRO Tier 3 (10.5V 3S): Hủy nhiệm vụ lưới & thu tời CT2 quay về RTH
#define BAT_CELL_SOLAR_WAKE_V     3.35f   // Ngưỡng cell tối thiểu mới cho phép thức dậy sau Deep Sleep khi sạc Solar
#define BAT_TIER2_RTH_HOLD_MS     4000UL  // Duy trì điện áp thấp 4s mới kích hoạt RTH (tránh sụt áp tức thời do đề pa)
#define BAT_TIER3_CUTOFF_HOLD_MS  2000UL  // Duy trì 2s để cắt toàn bộ tải động lực
#define BAT_TIER3_RECOVER_HOLD_MS 6000UL  // Chờ ổn định 6s mới mở lại động cơ (Solar Hysteresis chống sập nguồn lặp)
#define BAT_DEEP_SLEEP_HOLD_MS    20000UL
#define BAT_DEEP_SLEEP_SEC        60ULL
#define BAT_DEEP_SLEEP_SOLAR_SEC  300ULL  // Ngủ sâu 5 phút nếu pin vẫn chưa được Solar sạc hồi

// Phân tầng tiết kiệm điện thông minh theo SOC % (Coulomb + Áp Cell)
#define BAT_SOC_CAM_CUTOFF_PCT    30     // Dưới 30%: Ngắt nguồn ESP32-CAM, giới hạn ga 60% PWM, giãn chu kỳ 4G
#define BAT_SOC_FORCE_RTH_PCT     20     // Dưới 20%: Tự động thu tời lên đỉnh & kích hoạt Return-to-Home (RTH)
#define BAT_NOMINAL_CAPACITY_MAH  5200.0f // Dung lượng chuẩn pack pin 3S 2P 18650 (mAh)

// ---- Cấu hình Cảm biến khoảng cách & Tránh vật cản ----
#define OBSTACLE_WARN_CM          150.0f  // Cảnh báo & giảm tốc khi gặp vật cản <= 1.5m
#define OBSTACLE_STOP_CM          60.0f   // Phanh/Né vật cản tự động khi <= 0.6m

// ---- Cấu hình Sóng LoRa Ra-02 (SX1278 433MHz Tốc Độ Siêu Cao + Tầm Xa 5 Cấp) ----
#define LORA_FREQ_HZ              433E6
#define LORA_SYNC_WORD            0x12    // Chuẩn Semtech Private LoRa (tránh mất đồng bộ giải điều chế của SX1278)
#define LORA_TX_POWER_DBM         20      // 20 dBm (+100mW PA_BOOST + PA_DAC 0x87 + OCP 160mA) tối đa công suất phát
#define LORA_SF                   7       // SF7 Turbo mặc định (~44ms Time-on-Air @ BW500kHz, phản hồi ~6Hz!)
#define LORA_CR                   5       // Coding Rate 4/5 tốc độ cao nhất
#define LORA_PREAMBLE_LEN         6       // Preamble 6 ký tự (giảm overhead khóa khung nhanh tối đa)
#define LORA_BW_HZ                500E3   // BW 500kHz (~21.9 kbps): tốc độ tối đa SX1278 + bù Errata 2.1 (reg 0x36/0x3A)
#define LORA_LBT_TIMEOUT_MS       180UL   // Chờ Listen-Before-Talk tối đa 180ms cho luồng Turbo
#define LORA_TX_DONE_TIMEOUT_MS   1850UL  // Timeout TX_DONE 1850ms an toàn ngay cả khi chuyển sang SF9/SF10
#define LORA_SPI_FREQ_USV_HZ      4000000UL // 4MHz SPI ESP32-S3 -> nạp/đọc FIFO SX1278 nhanh gấp 4 lần
#define LORA_SPI_FREQ_GCS_HZ      4000000UL // 4MHz VSPI Trạm bờ dùng chung bus ổn định với TFT ST7789/ILI9342
#define LORA_DEFAULT_PROFILE      0       // 0 = TURBO MAX (SF7 / 500kHz / 160ms)

struct LoraProfileDef {
  uint8_t  sf;
  uint8_t  cr;
  uint8_t  preamble;
  uint32_t bwHz;
  uint16_t txIntervalMs;
  uint16_t txDoneTimeoutMs;
};

inline LoraProfileDef getLoraProfileDef(uint8_t profileIdx) {
  switch (profileIdx) {
    case 1:  return {7,  5, 8,  250000UL, 320,  950};  // FAST 250k (~10.9 kbps, ToA ~88ms, ~3 Hz)
    case 2:  return {8,  5, 10, 125000UL, 1100, 1400}; // BALANCED 125k (tầm xa cân bằng)
    case 3:  return {9,  6, 12, 125000UL, 1800, 2200}; // LONG RANGE (-129 dBm)
    case 4:  return {10, 6, 12, 125000UL, 4500, 3800}; // EXTREME (-132 dBm + LowDataRateOptimize)
    case 0:
    default: return {LORA_SF, LORA_CR, LORA_PREAMBLE_LEN, (uint32_t)LORA_BW_HZ, (uint16_t)LORA_DEFAULT_TX_INTERVAL_MS, 800}; // TURBO MAX SF7/BW500
  }
}

// ---- Thời gian Fail-safe & Chuyển mạch 4G (Dual-Link Fallback) ----
#define FAILSAFE_TIMEOUT_MS              2800UL  // Quá 2.8s mất lệnh điều khiển -> Phao tự dừng động cơ tránh va chạm
#define FAILSAFE_RADIO_BLACKOUT_RTH_MS   30000UL // Quá 30s mất sóng LoRa kéo dài -> Thu tời & tự động Return-To-Home GPS
#define LORA_FALLBACK_4G_MS              5000UL  // Quá 5.0s mất sóng LoRa -> Tự động bật 4G Fallback

// ---- Cấu hình Tri-Link Auto-Handover (Wi-Fi 20Hz <-> LoRa ADR <-> SIM 4G LTE Turbo) ----
#define TRI_LINK_UDP_PORT                4210
#define TRI_LINK_WIFI_TIMEOUT_MS         1500UL  // Qua 1.5s mat UDP Wi-Fi -> chuyen ngay sang LoRa RF
#define TRI_LINK_WIFI_RSSI_DROP          (-84)   // Nguong ha cap Wi-Fi -> LoRa (tre 1.5s chong nhap nhom)
#define TRI_LINK_WIFI_RSSI_JOIN          (-76)   // Nguong hoi phuc Wi-Fi Direct 20Hz (hysteresis 8dB)
#define TRI_LINK_LORA_STANDBY_MS         2500UL  // Chu ky giu nhip am ap LoRa khi dang chay Wi-Fi 20Hz
#define TRI_LINK_SIM4G_TURBO_MS          2500UL  // Chu ky day song song SIM 4G LTE Turbo
#define GCS_AP_DEFAULT_SSID              "ChemStation-AI-GCS"
#define GCS_AP_GATEWAY_IP_STR            "192.168.4.1"

// ---- Cấu hình mặc định Google Sheets Web App & Wi-Fi (nạp từ usv_secrets.h nếu có) ----
#ifdef SECRET_GOOGLE_SCRIPT_URL
  #define DEFAULT_GOOGLE_SCRIPT_URL SECRET_GOOGLE_SCRIPT_URL
#else
  #define DEFAULT_GOOGLE_SCRIPT_URL ""
#endif
// B-03: Không lưu cứng Discord Webhook token thật trong mã nguồn (nạp qua NVS hoặc biến môi trường)
#define DEFAULT_DISCORD_WEBHOOK_URL ""
#ifdef SECRET_STA_WIFI_SSID
  #define DEFAULT_STA_WIFI_SSID     SECRET_STA_WIFI_SSID
#else
  #define DEFAULT_STA_WIFI_SSID     ""
#endif
#ifdef SECRET_STA_WIFI_PASS
  #define DEFAULT_STA_WIFI_PASS     SECRET_STA_WIFI_PASS
#else
  #define DEFAULT_STA_WIFI_PASS     ""
#endif
#ifdef SECRET_AP_WIFI_PASS
  #define DEFAULT_AP_WIFI_PASS      SECRET_AP_WIFI_PASS
#else
  #define DEFAULT_AP_WIFI_PASS      "ChemStation2026"
#endif
#ifdef SECRET_GCS_ADMIN_TOKEN
  #define DEFAULT_GCS_ADMIN_TOKEN   SECRET_GCS_ADMIN_TOKEN
#else
  #define DEFAULT_GCS_ADMIN_TOKEN   ""
#endif
#define USV_OTA_WIFI_SSID         "ChemStation-USV-OTA"
#define USV_OTA_MDNS_HOST         "usv-buoy"
#define OTA_ARDUINO_PORT          3232
#define GSHEETS_PUSH_INTERVAL_MS  5000UL  // Chu kỳ tự động đẩy dữ liệu liên tục lên Cloud/Web (5 giây)
#define SIM_APN                   "v-internet"

// ---- Khoá bí mật xác thực gói tin chống nhiễu & chống giả mạo ----
#define LORA_SECRET_CRC_SALT      0xA7

// =========================================================================
// 1. MÃ ĐIỀU KHIỂN, CỜ CẢNH BÁO & BITMASK 11 LINH KIỆN PHẦN CỨNG THỰC TẾ
// =========================================================================
enum WinchCmdCode : int {
  WINCH_CMD_STOP             = 0, // Dừng tời
  WINCH_CMD_DOWN             = 1, // Hạ tời thủ công
  WINCH_CMD_HOME             = 2, // Thu tời về gốc Home (0.0m)
  WINCH_CMD_AUTO_3LVL        = 3, // Tự động đo 3 tầng nước (Mặt 0.3m - Giữa 1.0m - Đáy 1.8m)
  WINCH_CMD_HEADING_HOLD_ON  = 4, // Bật Autopilot PID khóa hướng la bàn hiện tại
  WINCH_CMD_HEADING_HOLD_OFF = 5, // Tắt Autopilot PID giữ hướng
  WINCH_CMD_SET_HOME_GPS     = 6, // Lưu vị trí Neo gốc (Home Point GPS)
  WINCH_CMD_WINCH_STOP_MANUAL= 7, // Dừng tời thủ công (hủy giữ thu tời về Home mà không dừng động cơ đẩy)
  WINCH_CMD_EMERGENCY_STOP   = 8, // Phanh điện từ L298N khẩn cấp & thu lồng về Home
  WINCH_CMD_TARE_IMU         = 9, // Cân bằng góc nghiêng 0.0° (Tare MPU6050) từ xa
  WINCH_CMD_GOTO_HOME        = 10, // Tự hành quay về điểm Neo Home GPS (Autopilot + GPS)
  WINCH_CMD_STOP_ALL         = 11, // Dừng toàn bộ: động cơ, tời, autopilot, auto 3 tầng
  WINCH_CMD_SET_HEADING      = 12, // Đặt hướng mục tiêu (dùng trường M của CMD làm góc 0..359)
  WINCH_CMD_REPORT_STATUS    = 13, // Yêu cầu Phao gửi ngay gói telemetry (không đổi trạng thái)
  WINCH_CMD_INCH_DOWN        = 14, // Hạ tời 10cm (khảo sát từng tầng độ phân giải cao)
  WINCH_CMD_INCH_UP          = 15, // Thu tời 10cm
  WINCH_CMD_VIRTUAL_ANCHOR_ON= 16, // Bật Neo Ảo (Dynamic Positioning - Giữ vị trí GPS)
  WINCH_CMD_VIRTUAL_ANCHOR_OFF=17, // Tắt Neo Ảo
  WINCH_CMD_TAKE_SAMPLE      = 18, // P3-3.4: Bơm lấy mẫu nước tự động tại tầng hiện tại (tráng ống + lấy mẫu)
  WINCH_CMD_CLEAN_SENSOR     = 19, // P3-3.3: Sục rửa đầu dò tự động 30s không chặn (Non-blocking FSM)
  WINCH_CMD_CALIB_PH_2PT     = 20, // H-09: Hiệu chuẩn pH 2 điểm chuẩn 4.01 & 6.86/7.00
  WINCH_CMD_SET_DP_RADIUS    = 21, // S-07: Đặt bán kính Neo Ảo DP (trường M = bán kính * 10, vd 20 -> 2.0m)
  WINCH_CMD_SET_TX_INTERVAL  = 22, // S-06: Đặt chu kỳ phát LoRa Telemetry (trường M = ms, 500..5000ms)
  WINCH_CMD_OBSTACLE_AVOID_ON  = 23, // Bật né vật cản tự động bằng cảm biến khoảng cách
  WINCH_CMD_OBSTACLE_AVOID_OFF = 24, // Tắt né vật cản tự động
  WINCH_CMD_SIREN_OFF          = 25, // Tắt còi hú khẩn cấp từ xa
  WINCH_CMD_LORA_PING          = 26, // Gửi xung Ping đo độ trễ RTT LoRa 2 chiều
  WINCH_CMD_SET_BAT_CELLS      = 27, // Khóa số cell pin (M = 0: Tự động, 1..4: 1S..4S)
  WINCH_CMD_SET_SOLAR_ECO      = 28, // Bật/Tắt chế độ tiết kiệm năng lượng Solar Eco (M = 1: Bật, 0: Tắt)
  WINCH_CMD_WIFI_OTA_ON        = 29, // Bật Wi-Fi OTA trên Phao USV từ xa qua LoRa
  WINCH_CMD_WIFI_OTA_OFF       = 30, // Tắt Wi-Fi OTA trên Phao USV để tiết kiệm pin
  WINCH_CMD_SET_MAG_MOUNT      = 31, // Kiểu lắp La bàn GY-271 (M=0..4, M=10: Đảo chiều xoay Dọc/Pins Up-Down)
  WINCH_CMD_MAG_ALIGN_NORTH    = 32, // Chuẩn 0° Bắc thật theo hướng Mũi Phao hiện tại (khớp góc lắp dọc/xoay)
  WINCH_CMD_CAL_MAG_SPIN       = 33, // Tự quét 360° 12s: nhận diện trục dọc + chiều xoay qua Gyro + Hard/Soft-Iron NVS
  WINCH_CMD_SIREN_PATTERN      = 34, // Phát kiểu còi (m=0..11, 98:Im lặng Stealth, 99:Bật âm tự động)
  WINCH_CMD_LORA_TX_PWR        = 35, // Điều chỉnh công suất phát LoRa PA_BOOST từ xa (m = 10..20 dBm)
  WINCH_CMD_WP_ABORT           = 36, // Hủy nhiệm vụ khảo sát lưới Lawnmower Waypoint hiện tại
  WINCH_CMD_LORA_PROFILE       = 37, // Đổi cấu hình sóng LoRa (m=0:SF7/500kHz Turbo, 1:SF7/250kHz, 2:SF8/125kHz, 3:SF9, 4:SF10)
  WINCH_CMD_SIM4G_TURBO        = 38, // Bật/Tắt tăng tốc song song SIM 4G LTE Turbo (m=1: Bật, 0: Tắt)
  WINCH_CMD_WIFI_LINK_MODE     = 39, // Chế độ Tri-Link (m=0: Auto Wi-Fi/LoRa/4G, 1: Ưu tiên Wi-Fi, 2: Chỉ LoRa/4G)
  WINCH_CMD_REVERSE_DEBRIS     = 40, // Đảo chiều chân vịt gỡ rác/rong rêu không chặn (Non-blocking FSM)
  WINCH_CMD_BINARY_TELE_MODE   = 41, // Giao thức LoRa nhị phân <90B (m=0: CSV, 1: Song song Dual, 2: Binary ưu tiên)
  WINCH_CMD_LIDAR_PWM          = 42  // Chỉnh tốc độ quay Radar LiDAR YDS2MD-3-1 (m = 0..255 PWM)
};

enum ActiveLinkTier : uint8_t {
  LINK_NONE        = 0,
  LINK_WIFI_DIRECT = 1,
  LINK_LORA_RF     = 2,
  LINK_SIM4G_LTE   = 3,
  LINK_HYBRID_4G   = 4
};

enum TriLinkMode : uint8_t {
  TRILINK_AUTO      = 0,
  TRILINK_WIFI_PREF = 1,
  TRILINK_LORA_ONLY = 2
};

inline const char* getActiveLinkTierName(uint8_t tier) {
  switch (tier) {
    case LINK_WIFI_DIRECT: return "WIFI_20HZ";
    case LINK_LORA_RF:     return "LORA_RF";
    case LINK_SIM4G_LTE:   return "SIM4G_LTE";
    case LINK_HYBRID_4G:   return "HYBRID_4G";
    default:               return "NONE";
  }
}

// Kịch bản Còi Buzzer / Loa Phóng Thanh Non-blocking
enum SirenPattern : uint8_t {
  SIREN_PAT_OFF          = 0,
  SIREN_PAT_FIND_BUOY    = 1, // 3 bíp ngắn + chớp LED Trắng định vị ban đêm/sương mù (lặp mỗi 3s)
  SIREN_PAT_SOS          = 2, // Tín hiệu Morse chuẩn ... --- ... + chớp LED cứu nạn
  SIREN_PAT_OBSTACLE     = 3, // 2 bíp cảnh báo vật cản gần (<= 60 cm)
  SIREN_PAT_LOW_BAT      = 4, // 1 bíp chậm cảnh báo pin yếu (< 30%)
  SIREN_PAT_ANCHOR_DRIFT = 5, // 4 bíp gấp cảnh báo trôi Neo Ảo
  SIREN_PAT_ACK          = 6, // 2 bíp xác nhận lưu Home / Chạm đáy / Thu tời / Hiệu chuẩn
  SIREN_PAT_CONTINUOUS   = 7, // Hú liên tục tối đa 60s
  SIREN_PAT_LEAK_ALARM   = 8, // Báo động rò rỉ nước vào khoang IP67 khẩn cấp
  SIREN_PAT_MISSION_DONE = 9, // Nhạc 3 nốt báo hoàn thành Auto 3 tầng / Lưới Grid / Về Home
  SIREN_PAT_WATER_ALARM  = 10,// 3 bíp cao báo ô nhiễm nước QCVN Mức D / Bất thường RTCA
  SIREN_PAT_LOST_LINK    = 11 // 2 bíp dài định kỳ báo mất sóng LoRa khi đang tự quay về bờ
};

// Cấp tốc độ điều khiển Joystick (Speed Gear Mode) cho mạch động cơ L298N
enum SpeedGearMode : uint8_t {
  GEAR_ECO    = 0, // 60% công suất L298N (Chạy êm khi lấy mẫu quan trắc)
  GEAR_CRUISE = 1, // 82% công suất L298N (Tuần tra tiêu chuẩn)
  GEAR_TURBO  = 2  // 100% công suất L298N (255 PWM - Vượt dòng chảy mạnh)
};

enum AutoProfileStage : int {
  AUTO_STAGE_OFF          = 0,
  AUTO_STAGE_HOMING_START = 1,
  AUTO_STAGE_MOVE_SURF    = 2,
  AUTO_STAGE_WAIT_SURF    = 3,
  AUTO_STAGE_MOVE_MID     = 4,
  AUTO_STAGE_WAIT_MID     = 5,
  AUTO_STAGE_MOVE_BOT     = 6,
  AUTO_STAGE_LIFT_BOT     = 7,
  AUTO_STAGE_WAIT_BOT     = 8,
  AUTO_STAGE_RETURN_HOME  = 9,
  AUTO_STAGE_COMPLETED    = 10
};

enum SystemAlertFlags : uint8_t {
  ALERT_NONE         = 0x00,
  ALERT_MOTOR_JAM    = 0x01, // Kẹt chân vịt L298N (Quá dòng > 2.8A trên ACS712 thật)
  ALERT_LOW_BATTERY  = 0x02, // Pin yếu thực tế (theo từng cell < 3.35V, tự nhận diện 1S/2S/3S)
  ALERT_HIGH_TILT    = 0x04, // Phao nghiêng lớn (> 45 độ trên MPU6050 thật)
  ALERT_WATER_QUAL   = 0x08, // Nước vượt ngưỡng cảnh báo QCVN (trên cảm biến thật)
  ALERT_WINCH_LIMIT  = 0x10, // Đã chạm đáy bùn CT1
  ALERT_SENSOR_FAULT = 0x20, // Có linh kiện cảm biến chưa cắm hoặc mất kết nối
  ALERT_4G_FALLBACK  = 0x40, // Đang hoạt động ở chế độ 4G Fallback
  ALERT_HEADING_HOLD = 0x80  // Đang bật chế độ Autopilot PID Giữ Hướng La Bàn
};

// Cờ mở rộng (gửi kèm telemetry trường flags2) — hỗ trợ 16 bit
enum SystemFlags2 : uint16_t {
  FLAG2_NONE          = 0x0000,
  FLAG2_RETURN_HOME   = 0x0001, // Autopilot đang tự hành quay về Home GPS
  FLAG2_GPS_FIX       = 0x0002, // GPS có tọa độ hợp lệ
  FLAG2_HOME_SAVED    = 0x0004, // Đã lưu Home GPS hợp lệ
  FLAG2_SIM_ONLINE    = 0x0008, // Module 4G đang phản hồi AT
  FLAG2_AUTO_RUNNING  = 0x0010, // Auto đo 3 tầng đang chạy
  FLAG2_MUD_LATCHED   = 0x0020, // Đã chạm đáy bùn CT1
  FLAG2_LOW_BAT_CRIT  = 0x0040, // Pin mức kiệt (ngưỡng Deep Sleep)
  FLAG2_CALIBRATED    = 0x0080, // Đã có hiệu chuẩn pH/Pin trong NVS
  FLAG2_VIRTUAL_ANCHOR= 0x0100, // Đang kích hoạt Neo Ảo (Dynamic Positioning - Giữ vị trí GPS)
  FLAG2_HEADING_HOLD  = 0x0200, // Đang kích hoạt Autopilot PID khóa hướng la bàn
  FLAG2_DEPTH_REAL_MS5837 = 0x0400, // Độ sâu đo bằng cảm biến thủy tĩnh MS5837 thật (I2C 0x76)
  FLAG2_DEPTH_REAL_ENCODER= 0x0800, // Độ sâu đo bằng encoder từ tính AS5600 đếm vòng thật (I2C 0x36)
  FLAG2_DEPTH_ESTIMATED   = 0x1000, // Độ sâu ước tính qua thời gian chạy tời & CT1/CT2
  FLAG2_OBSTACLE_ALERT    = 0x2000, // Phát hiện vật cản phía trước qua cảm biến khoảng cách
  FLAG2_SOLAR_CHARGING    = 0x4000, // Mạch pin mặt trời đang nạp năng lượng vào hệ thống
  FLAG2_BOOST_OK          = 0x8000  // Mạch tăng áp (Boost Converter) hoạt động ổn định
};

#define MS5837_I2C_ADDR       0x76 // Cảm biến áp suất nước MS5837
#define AS5600_I2C_ADDR       0x36 // Encoder góc từ tính AS5600
#define VL53L0X_I2C_ADDR      0x29 // Cảm biến khoảng cách Laser ToF VL53L0X
#define INA219_SOLAR_I2C_ADDR 0x40 // Cảm biến áp/dòng/công suất Pin Mặt Trời INA219
#define INA219_BOOST_I2C_ADDR 0x41 // Cảm biến áp/dòng đầu ra Mạch Tăng Áp INA219
#define ADS1115_I2C_ADDR      0x48 // Bộ chuyển đổi ADC 16-bit I2C ADS1115 (chống phi tuyến & cách ly vòng đất)
#define AMG8833_I2C_ADDR      0x69 // Camera nhiệt IR Array 8x8 Grid-EYE AMG8833 (mặc định)
#define AMG8833_ALT_I2C_ADDR  0x68 // Camera nhiệt AMG8833 địa chỉ phụ (nếu AD0=GND & không trùng MPU6050)
#define MLX90640_I2C_ADDR     0x33 // Camera nhiệt IR Array 32x24 MLX90640 (tùy chọn I2C)
#define MLX90614_I2C_ADDR     0x5A // Cảm biến nhiệt hồng ngoại 1 điểm MLX90614ESF-BCC (FOV 35°, 3.3V)
#define MLX90614_REG_TA       0x06 // Thanh ghi nhiệt độ môi trường TA
#define MLX90614_REG_TOBJ1    0x07 // Thanh ghi nhiệt độ bề mặt vật thể TOBJ1


// Bitmask 16 linh kiện phần cứng độc lập trên Phao ESP32-S3 (Tuyệt đối không gộp ảo!)
enum HardwareHealthBits : uint16_t {
  HW_OK_DS18B20 = (1U << 0),  // 0x0001: Cảm biến nhiệt độ nước DS18B20 (GPIO 6)
  HW_OK_PH      = (1U << 1),  // 0x0002: Cảm biến độ pH (GPIO 7 / ADS1115 AIN0)
  HW_OK_TDS     = (1U << 2),  // 0x0004: Cảm biến tổng khoáng TDS (GPIO 4 / ADS1115 AIN1)
  HW_OK_NTU     = (1U << 3),  // 0x0008: Cảm biến độ đục NTU (GPIO 5 / ADS1115 AIN2)
  HW_OK_ACS712  = (1U << 4),  // 0x0010: Cảm biến dòng điện ACS712 20A (GPIO 8 / ADS1115 AIN3)
  HW_OK_BAT3S   = (1U << 5),  // 0x0020: Mạch đo áp Pin 3S (GPIO 3)
  HW_OK_MPU6050 = (1U << 6),  // 0x0040: Cảm biến góc nghiêng 6 trục MPU6050 (I2C 0x68)
  HW_OK_GY271   = (1U << 7),  // 0x0080: La bàn số GY-271 / QMC5883L (I2C 0x0D)
  HW_OK_LORA    = (1U << 8),  // 0x0100: Module thu phát LoRa Ra-02 433MHz (SPI NSS=15)
  HW_OK_SIM4G   = (1U << 9),  // 0x0200: Module 4G LTE SIM A7680C (UART2 GPIO 41/42)
  HW_OK_GPS     = (1U << 10), // 0x0400: Module định vị vệ tinh GPS NEO-6M (UART1 GPIO 17/18)
  HW_OK_DIST    = (1U << 11), // 0x0800: Cảm biến siêu âm chống nước JSN-SR04T & HC-SR04 #2
  HW_OK_SOLAR   = (1U << 12), // 0x1000: Mạch chuyển đổi Pin Mặt Trời (INA219 0x40 / Dòng nạp)
  HW_OK_BOOST   = (1U << 13), // 0x2000: Mạch Tăng Áp DC-DC (INA219 0x41 / ADC)
  HW_OK_DHT11   = (1U << 14), // 0x4000: Cảm biến nhiệt/ẩm không khí & khoang IP67 DHT11 (GPIO 48)
  HW_OK_LIDAR   = (1U << 15)  // 0x8000: Radar LiDAR 360° YDS2MD-3-1 / TFmini-Plus / VL53L0X
};
#define HW_TOTAL_COMPONENTS 16

enum EnvDiagFlags : uint8_t {
  ENV_FLAG_DHT_OK        = 0x01,
  ENV_FLAG_HCSR04_OK     = 0x02,
  ENV_FLAG_SONAR_F_OK    = 0x04,
  ENV_FLAG_LIDAR_OK      = 0x08,
  ENV_FLAG_ADS1115_OK    = 0x10,
  ENV_FLAG_CONDENSATION  = 0x20,
  ENV_FLAG_REAR_OBS_STOP = 0x40
};

// Cờ chẩn đoán trạng thái bo mạch ESP32-S3 truyền trong trường #45
enum UsvBoardDiagFlags : uint8_t {
  USV_BFLAG_WIFI_OTA_ON      = 0x01,
  USV_BFLAG_OBS_AVOID        = 0x02,
  USV_BFLAG_SOLAR_ECO        = 0x04,
  USV_BFLAG_LEAK_ALERT       = 0x08, // Rò nước vào khoang điện tử IP67
  USV_BFLAG_CAM_CUTOFF       = 0x10, // Đã ngắt nguồn ESP32-CAM tiết kiệm điện (<30% SOC / Rò nước)
  USV_BFLAG_GRID_ACTIVE      = 0x20, // Đang tự hành khảo sát lưới Lawnmower Grid
  USV_BFLAG_BLACKBOX_PENDING = 0x40, // Có dữ liệu hộp đen LittleFS chờ đồng bộ bù
  USV_BFLAG_ADS1115_ACTIVE   = 0x80  // Đang đọc cảm biến nước qua ADC 16-bit ADS1115 (I2C 0x48)
};

enum PowerSystemState : uint8_t {
  PWR_NORMAL         = 0,
  PWR_SOLAR_CHARGING = 1,
  PWR_SOLAR_FLOAT    = 2,
  PWR_BOOST_ACTIVE   = 3,
  PWR_SOLAR_ECO      = 4,
  PWR_TIER2_RTH      = 5,
  PWR_TIER3_CUTOFF   = 6,
  PWR_OBSTACLE_AVOID = 7
};

// Cấu trúc lưu mẫu đo từng tầng nước (Mặt 0.3m - Giữa 1.0m - Đáy 1.8m)
struct WaterLayerSample {
  float ph;
  float tds;
  float ntu;
  float temp;
  float doMgL;
  bool  valid;
};

// =========================================================================
// 2. BỘ LỌC KALMAN 1 CHIỀU (1D KALMAN FILTER)
// =========================================================================
struct Kalman1D {
  float x;
  float p;
  float q;
  float r;
  bool  init;

  Kalman1D(float processNoise = 0.015f, float measureNoise = 0.12f)
    : x(0.0f), p(1.0f), q(processNoise), r(measureNoise), init(false) {}

  float update(float measurement) {
    if (isnan(measurement) || isinf(measurement)) return x;
    if (!init) {
      x    = measurement;
      p    = 1.0f;
      init = true;
      return x;
    }
    p = p + q;
    float k = p / (p + r);
    x = x + k * (measurement - x);
    p = (1.0f - k) * p;
    return x;
  }

  void reset(float val) {
    x    = val;
    p    = 1.0f;
    init = true;
  }
};

// =========================================================================
// 3. THUẬT TOÁN XỬ LÝ JOYSTICK VÔ CẤP CHO L298N (DEADZONE + EXPO)
// =========================================================================
inline float mapJoystickAxisExpo(float currentMv, float centerMv, float minMv, float maxMv,
                                 float deadzoneMv = 155.0f, float expoFactor = 0.28f) {
  float delta = currentMv - centerMv;
  if (fabsf(delta) <= deadzoneMv) return 0.0f;

  float norm = 0.0f;
  if (delta > 0.0f) {
    float span = max(250.0f, (maxMv - centerMv) - deadzoneMv);
    norm = constrain((delta - deadzoneMv) / span, 0.0f, 1.0f);
  } else {
    float span = max(250.0f, (centerMv - minMv) - deadzoneMv);
    norm = -constrain(((-delta) - deadzoneMv) / span, 0.0f, 1.0f);
  }
  return (1.0f - expoFactor) * norm + expoFactor * (norm * norm * norm);
}

inline float wrapAngle180(float deg) {
  if (!isfinite(deg)) return 0.0f;
  float a = fmodf(deg, 360.0f);
  if (a > 180.0f)  a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

inline float wrapAngle360(float deg) {
  if (!isfinite(deg)) return 0.0f;
  float a = fmodf(deg, 360.0f);
  if (a < 0.0f) a += 360.0f;
  return a;
}

inline float calcHeadingShortestError(float targetDeg, float currentDeg) {
  if (!isfinite(targetDeg) || !isfinite(currentDeg)) return 0.0f;
  return wrapAngle180(targetDeg - currentDeg);
}

inline float calcGpsDistanceMeters(double lat1, double lon1, double lat2, double lon2) {
  if (!isfinite(lat1) || !isfinite(lon1) || !isfinite(lat2) || !isfinite(lon2)) return 0.0f;
  if ((lat1 == 0.0 && lon1 == 0.0) || (lat2 == 0.0 && lon2 == 0.0)) return 0.0f;
  const double R = 6371000.0;
  double dLat = (lat2 - lat1) * 0.017453292519943295;
  double dLon = (lon2 - lon1) * 0.017453292519943295;
  double a = sin(dLat * 0.5) * sin(dLat * 0.5) +
             cos(lat1 * 0.017453292519943295) * cos(lat2 * 0.017453292519943295) *
             sin(dLon * 0.5) * sin(dLon * 0.5);
  a = constrain(a, 0.0, 1.0);
  double c = 2.0 * atan2(sqrt(a), sqrt(1.0 - a));
  return isfinite(c) ? (float)(R * c) : 0.0f;
}

// Góc phương vị (0..360°) từ điểm 1 -> điểm 2, dùng cho Autopilot quay về Home GPS
inline float calcGpsBearingDegrees(double lat1, double lon1, double lat2, double lon2) {
  if (!isfinite(lat1) || !isfinite(lon1) || !isfinite(lat2) || !isfinite(lon2)) return 0.0f;
  if ((lat1 == 0.0 && lon1 == 0.0) || (lat2 == 0.0 && lon2 == 0.0)) return 0.0f;
  double dLon = (lon2 - lon1) * 0.017453292519943295;
  double y = sin(dLon) * cos(lat2 * 0.017453292519943295);
  double x = cos(lat1 * 0.017453292519943295) * sin(lat2 * 0.017453292519943295) -
             sin(lat1 * 0.017453292519943295) * cos(lat2 * 0.017453292519943295) * cos(dLon);
  float bearing = (float)(atan2(y, x) * 57.29577951308232);
  return wrapAngle360(bearing);
}

// Sao chép chuỗi an toàn, luôn đảm bảo kết thúc bằng '\0'
inline void copyStringSafe(char* dst, size_t dstSize, const char* src) {
  if (!dst || dstSize == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  strncpy(dst, src, dstSize - 1);
  dst[dstSize - 1] = '\0';
}

// Kiểm tra URL Google Apps Script đã được cấu hình thật hay vẫn là placeholder
inline bool isValidGoogleScriptUrl(const char* url) {
  if (!url || url[0] == '\0') return false;
  if (strncmp(url, "https://script.google.com", 25) != 0) return false;
  if (strstr(url, "YOUR_SCRIPT_ID") != nullptr) return false;
  return true;
}


// =========================================================================
// 4. BẢO MẬT GÓI TIN: KEYED CRC-8 (*XX) & HMAC-SHA256
// =========================================================================
inline void chemJsonEscapeInto(char* out, size_t outLen, const char* in) {
  if (!out || outLen == 0) return;
  size_t o = 0;
  for (size_t i = 0; in && in[i] != '\0' && (o + 3) < outLen; i++) {
    unsigned char c = (unsigned char)in[i];
    if (c == '"' || c == '\\') {
      out[o++] = '\\';
      out[o++] = (char)c;
    } else if (c == '\n') {
      out[o++] = '\\'; out[o++] = 'n';
    } else if (c == '\r') {
      out[o++] = '\\'; out[o++] = 'r';
    } else if (c == '\t') {
      out[o++] = '\\'; out[o++] = 't';
    } else if (c >= 0x20) {
      out[o++] = (char)c;
    }
  }
  out[o] = '\0';
}

inline bool chemConstTimeEq(const char* a, const char* b) {
  if (!a || !b) return false;
  size_t la = strlen(a);
  size_t lb = strlen(b);
  size_t maxLen = (la > lb) ? la : lb;
  uint8_t diff = (uint8_t)(la ^ lb);
  for (size_t i = 0; i < maxLen; i++) {
    uint8_t ca = (i < la) ? (uint8_t)a[i] : 0;
    uint8_t cb = (i < lb) ? (uint8_t)b[i] : 0;
    diff |= (uint8_t)(ca ^ cb);
  }
  return diff == 0;
}

inline uint8_t calcKeyedCRC8(const char* data, size_t len) {
  uint8_t crc = LORA_SECRET_CRC_SALT;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint8_t)data[i];
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 0x80) crc = (uint8_t)((crc << 1) ^ 0x31);
      else            crc = (uint8_t)(crc << 1);
    }
  }
  return crc;
}

#ifdef SECRET_CHEM_HMAC_KEY
  static const char* const CHEM_HMAC_KEY_STR = SECRET_CHEM_HMAC_KEY;
#else
  #ifdef CHEM_RELEASE_BUILD
    #error "CHEM_RELEASE_BUILD requires SECRET_CHEM_HMAC_KEY in usv_secrets.h!"
  #endif
  static const char* const CHEM_HMAC_KEY_STR = "ChemStation-2026";
#endif

inline uint32_t chemHmac32(const char* data, size_t len) {
  uint8_t out[32];
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  mbedtls_md_hmac(info, (const unsigned char*)CHEM_HMAC_KEY_STR, strlen(CHEM_HMAC_KEY_STR),
                  (const unsigned char*)data, len, out);
  return ((uint32_t)out[0] << 24) | ((uint32_t)out[1] << 16) |
         ((uint32_t)out[2] << 8)  |  (uint32_t)out[3];
}

// Ký gói RF/4G: <payload> -> <payload>~<seq>:<8hex>*<CRC8>
inline bool chemSignRfPacket(char* pkt, size_t cap, uint32_t seq) {
  if (!pkt || cap < 24) return false;
  size_t baseLen = strlen(pkt);
  if (baseLen == 0) return false;
  int n1 = snprintf(pkt + baseLen, cap - baseLen, "~%lu", (unsigned long)seq);
  if (n1 <= 0 || baseLen + (size_t)n1 >= cap) return false;
  size_t msgLen = baseLen + (size_t)n1;
  uint32_t mac = chemHmac32(pkt, msgLen);
  int n2 = snprintf(pkt + msgLen, cap - msgLen, ":%08lX", (unsigned long)mac);
  if (n2 <= 0 || msgLen + (size_t)n2 >= cap) return false;
  size_t signedLen = msgLen + (size_t)n2;
  uint8_t crc = calcKeyedCRC8(pkt, signedLen);
  int n3 = snprintf(pkt + signedLen, cap - signedLen, "*%02X", crc);
  if (n3 <= 0 || signedLen + (size_t)n3 >= cap) return false;
  return true;
}

// Xác thực *CRC8, HMAC-32 và chống phát lại (anti-replay) theo thứ tự ~<seq>:<8hex>*<CRC8>, sau đó cắt hậu tố
inline bool chemVerifyAndStripRfPacket(char* pkt, uint32_t* lastValidSeq, bool allowIdleBootReset = false) {
  if (!pkt || pkt[0] == '\0') return false;
  char* starPtr = strrchr(pkt, '*');
  if (!starPtr || !isxdigit((unsigned char)starPtr[1]) || !isxdigit((unsigned char)starPtr[2]) || starPtr[3] != '\0') {
    return false;
  }
  size_t crcPayloadLen = (size_t)(starPtr - pkt);
  uint8_t expectedCrc = calcKeyedCRC8(pkt, crcPayloadLen);
  uint8_t rxCrc = (uint8_t)strtoul(starPtr + 1, nullptr, 16);
  if (expectedCrc != rxCrc) return false;
  *starPtr = '\0';

  char* tildePtr = strrchr(pkt, '~');
  if (!tildePtr || tildePtr == pkt) return false;
  char* colonPtr = strchr(tildePtr + 1, ':');
  if (!colonPtr || colonPtr == tildePtr + 1) return false;

  // Kiểm tra seq chỉ gồm chữ số thập phân
  for (const char* p = tildePtr + 1; p < colonPtr; p++) {
    if (!isdigit((unsigned char)*p)) return false;
  }
  // Kiểm tra đúng 8 ký tự hex HMAC
  if (strlen(colonPtr + 1) != 8) return false;
  for (int i = 1; i <= 8; i++) {
    if (!isxdigit((unsigned char)colonPtr[i])) return false;
  }

  uint32_t rxSeq = (uint32_t)strtoul(tildePtr + 1, nullptr, 10);
  if (rxSeq == 0) return false;

  uint32_t expectedMac = chemHmac32(pkt, (size_t)(colonPtr - pkt));
  char expectedHex[9], rxHex[9];
  snprintf(expectedHex, sizeof(expectedHex), "%08lX", (unsigned long)expectedMac);
  for (int i = 0; i < 8; i++) rxHex[i] = (char)toupper((unsigned char)colonPtr[1 + i]);
  rxHex[8] = '\0';
  if (!chemConstTimeEq(expectedHex, rxHex)) return false;

  if (lastValidSeq != nullptr) {
    bool bootResetOk = allowIdleBootReset && (rxSeq <= 3) && (*lastValidSeq > 0UL);
    if (rxSeq <= *lastValidSeq && !bootResetOk) return false;
    *lastValidSeq = rxSeq;
  }

  *tildePtr = '\0'; // Strip ~seq:hmac leaving clean payload
  return true;
}

// =========================================================================
// 5. ĐO PIN CHÍNH XÁC (1S / 2S / 3S AUTO-CELL) & TÍNH CHỈ SỐ NƯỚC THỰC TẾ
// =========================================================================
// Tự động nhận diện số cell (1S: <=4.55V | 2S: <=8.65V | 3S: <=12.95V | 4S: >12.95V)
// Hỗ trợ ngưỡng sạc Solar Float và ép số cell thủ công (forcedCells = 1..4)
inline int calcBatteryCellCount(float volt, uint8_t forcedCells = 0) {
  if (!isfinite(volt) || volt <= 0.0f) return 0;
  if (forcedCells >= 1 && forcedCells <= 4) return (int)forcedCells;
  if (volt <= 4.55f)  return 1;
  if (volt <= 8.65f)  return 2;
  if (volt <= 12.95f) return 3;
  return 4;
}

inline float calcBatteryCellVolt(float volt, uint8_t forcedCells = 0) {
  int cells = calcBatteryCellCount(volt, forcedCells);
  return (cells > 0) ? (volt / (float)cells) : 0.0f;
}

// Pin yếu thực sự (đã cắm pin và điện áp mỗi cell dưới ngưỡng)
inline bool isBatteryLow(float volt, uint8_t forcedCells = 0) {
  if (volt < 1.0f) return false;
  return calcBatteryCellVolt(volt, forcedCells) < BAT_CELL_LOW_V;
}

// Pin kiệt nguy cấp -> chỉ khi đó mới cho phép Deep Sleep
inline bool isBatteryCritical(float volt, uint8_t forcedCells = 0) {
  if (volt < 1.0f) return false;
  return calcBatteryCellVolt(volt, forcedCells) < BAT_CELL_CRITICAL_V;
}

// Kiểm tra điện áp đầu ra Mạch Tăng Áp Boost Converter có khỏe mạnh không
inline bool isBoostVoltageHealthy(float boostV, float batV) {
  if (boostV < 4.5f || boostV > 28.0f) return false;
  if (batV >= 1.0f && boostV < batV * 0.90f) return false;
  return true;
}

// Tính % Pin Li-ion chuẩn xác theo đường cong điện hóa thực tế (Hỗ trợ 1S, 2S, 3S, 4S)
// Nếu chưa cắm Pin (volt < 1.0V) -> Trả về 0% (Tuyệt đối không báo ảo!)
inline int calcBattery3SPercent(float volt, uint8_t forcedCells = 0) {
  if (volt < 1.0f) return 0;

  int cells = calcBatteryCellCount(volt, forcedCells);
  if (cells <= 0) return 0;

  float v = volt / (float)cells;
  if (v <= 3.20f) return 0;
  if (v >= 4.18f) return 100;

  static const float cellV[] = {3.20f, 3.45f, 3.60f, 3.70f, 3.78f, 3.88f, 3.98f, 4.08f, 4.18f};
  static const float pct[]   = {0,     10,    22,    38,    52,    67,    80,    91,    100};
  for (int i = 1; i < 9; i++) {
    if (v <= cellV[i]) {
      float k = (v - cellV[i - 1]) / (cellV[i] - cellV[i - 1]);
      return constrain((int)(pct[i - 1] + k * (pct[i] - pct[i - 1]) + 0.5f), 0, 100);
    }
  }
  return 100;
}

inline float doSaturationMgL(float tempC, float tdsPpm) {
  float t = constrain(tempC, 5.0f, 45.0f);
  float doSat = 14.652f - 0.41022f * t + 0.007991f * t * t - 0.000077774f * t * t * t;
  float sPpt  = constrain(tdsPpm * 0.001f, 0.0f, 40.0f);
  doSat -= sPpt * (0.0841f - 0.00256f * t + 0.0000374f * t * t);
  return constrain(doSat, 2.0f, 14.8f);
}

inline float estimateVirtualDO(float tempC, float tdsPpm, float ph, float ntu) {
  if (tempC <= 0.1f && ph <= 0.1f && tdsPpm <= 0.1f && ntu <= 0.1f) return 0.0f;
  float t = (tempC > 1.0f) ? tempC : 28.0f;
  float p = (ph > 0.5f)    ? ph    : 7.0f;
  float doSat = doSaturationMgL(t, tdsPpm);
  float turbPenalty = constrain(ntu * 0.0022f, 0.0f, 2.8f);
  float phDev       = abs(p - 7.35f);
  float phPenalty   = (phDev > 0.6f) ? ((phDev - 0.6f) * 0.42f) : 0.0f;
  float estDO       = doSat * 0.96f - turbPenalty - phPenalty;
  return constrain(estDO, 1.50f, 14.00f);
}

inline int calcDOSaturationPercent(float doMgL, float tempC, float tdsPpm) {
  if (doMgL <= 0.05f) return 0;
  float t = (tempC > 1.0f) ? tempC : 28.0f;
  float sat = doSaturationMgL(t, tdsPpm);
  if (sat <= 0.1f) return 0;
  return constrain((int)((doMgL / sat) * 100.0f + 0.5f), 0, 150);
}

inline float calcECuScm(float tdsPpm) {
  return max(0.0f, tdsPpm * 2.0f);
}

inline float calcSalinityPpt(float tdsPpm) {
  return max(0.0f, tdsPpm * 0.001f);
}

// =========================================================================
// 3B. VẬT LÝ MÔI TRƯỜNG KHÔNG KHÍ (DHT11): ĐIỂM SƯƠNG, CHỈ SỐ NÓNG & TỐC ĐỘ ÂM
// =========================================================================
inline float calcDewPointC(float tempC, float rhPct) {
  if (!isfinite(tempC) || !isfinite(rhPct) || rhPct < 5.0f || rhPct > 100.0f || tempC < -20.0f || tempC > 70.0f) {
    return 0.0f;
  }
  const float a = 17.625f;
  const float b = 243.04f;
  float alpha = logf(rhPct / 100.0f) + (a * tempC) / (b + tempC);
  float denom = a - alpha;
  if (fabsf(denom) < 1e-4f) return tempC;
  return (b * alpha) / denom;
}

inline float calcHeatIndexC(float tempC, float rhPct) {
  if (!isfinite(tempC) || !isfinite(rhPct) || rhPct <= 0.0f) return 0.0f;
  if (tempC < 27.0f || rhPct < 40.0f) return tempC;
  float hi = -8.78469475556f
             + 1.61139411f * tempC
             + 2.33854883889f * rhPct
             - 0.14611605f * tempC * rhPct
             - 0.012308094f * tempC * tempC
             - 0.0164248277778f * rhPct * rhPct
             + 0.002211732f * tempC * tempC * rhPct
             + 0.00072546f * tempC * rhPct * rhPct
             - 0.000003582f * tempC * tempC * rhPct * rhPct;
  return isfinite(hi) ? hi : tempC;
}

inline float calcAirSoundSpeedCmPerUs(float airTempC, float airHumPct) {
  float t  = (isfinite(airTempC) && airTempC >= -10.0f && airTempC <= 60.0f) ? airTempC : 28.0f;
  float rh = (isfinite(airHumPct) && airHumPct >= 0.0f && airHumPct <= 100.0f) ? airHumPct : 60.0f;
  return (331.3f + 0.606f * t + 0.0124f * rh) * 0.0001f;
}

inline bool isHullCondensationRisk(float airTempC, float airHumPct, float dewPointC) {
  if (!isfinite(airTempC) || !isfinite(airHumPct) || airHumPct <= 0.0f) return false;
  return (airHumPct >= 82.0f) || ((airTempC - dewPointC) <= 2.5f);
}

// Chỉ đánh giá vượt ngưỡng trên các cảm biến ĐÃ CẮM (Giá trị > 0)
inline int evaluateWaterQuality(float ph, float tds, float ntu, float temp) {
  if ((ph > 0.1f && (ph < 5.5f || ph > 9.0f)) ||
      (tds > 1500.0f) ||
      (ntu > 300.0f)  ||
      (temp > 42.0f)) {
    return 2;
  }
  if ((ph > 0.1f && (ph < 6.0f || ph > 8.5f)) ||
      (tds > 1000.0f) ||
      (ntu > 120.0f)  ||
      (temp > 39.5f)) {
    return 1;
  }
  return 0;
}

// Tính VN-WQI dựa trên các cảm biến thực tế đang kết nối (Nếu chưa cắm cảm biến nước nào -> WQI = 0)
inline int calcWaterQualityIndex(float ph, float doMgL, float tds, float ntu, float temp) {
  if (ph <= 0.1f && tds <= 0.1f && ntu <= 0.1f && temp <= 0.1f) {
    return 0; // Chưa cắm cảm biến nước -> Không báo WQI ảo!
  }

  float wqiPH = 100.0f;
  if (ph > 0.1f) {
    if (ph < 5.5f || ph > 9.0f)      wqiPH = 10.0f;
    else if (ph < 6.5f)              wqiPH = 50.0f + ((ph - 5.5f) / 1.0f) * 50.0f;
    else if (ph > 8.5f)              wqiPH = 50.0f + ((9.0f - ph) / 0.5f) * 50.0f;
  }

  int doPct = calcDOSaturationPercent(doMgL, temp, tds);
  float wqiDO = 100.0f;
  if (doMgL > 0.1f) {
    if (doPct < 20)       wqiDO = 10.0f;
    else if (doPct < 50)  wqiDO = 25.0f + (doPct - 20) * (25.0f / 30.0f);
    else if (doPct < 75)  wqiDO = 50.0f + (doPct - 50) * (25.0f / 25.0f);
    else if (doPct < 88)  wqiDO = 75.0f + (doPct - 75) * (25.0f / 13.0f);
    else if (doPct <= 112) wqiDO = 100.0f;
    else if (doPct <= 125) wqiDO = 100.0f - (doPct - 112) * (25.0f / 13.0f);
    else if (doPct <= 150) wqiDO = 75.0f - (doPct - 125);
    else if (doPct <= 175) wqiDO = 50.0f - (doPct - 150);
    else                   wqiDO = 10.0f;
  }

  float wqiNTU = 100.0f;
  if (ntu > 0.1f) {
    if (ntu <= 5.0f)        wqiNTU = 100.0f;
    else if (ntu <= 25.0f)  wqiNTU = 100.0f - (ntu - 5.0f) * 1.0f;
    else if (ntu <= 75.0f)  wqiNTU = 80.0f  - (ntu - 25.0f) * 0.6f;
    else if (ntu <= 200.0f) wqiNTU = 50.0f  - (ntu - 75.0f) * 0.2f;
    else                    wqiNTU = 15.0f;
  }

  float wqiTDS = 100.0f;
  if (tds > 0.1f) {
    if (tds <= 300.0f)       wqiTDS = 100.0f;
    else if (tds <= 600.0f)  wqiTDS = 100.0f - (tds - 300.0f) * (20.0f / 300.0f);
    else if (tds <= 1200.0f) wqiTDS = 80.0f  - (tds - 600.0f) * (35.0f / 600.0f);
    else                     wqiTDS = 30.0f;
  }

  float total = 0.0f;
  float weightSum = 0.0f;
  if (ph > 0.1f)   { total += wqiPH  * 0.25f; weightSum += 0.25f; }
  if (doMgL > 0.1f){ total += wqiDO  * 0.30f; weightSum += 0.30f; }
  if (ntu > 0.1f)  { total += wqiNTU * 0.25f; weightSum += 0.25f; }
  if (tds > 0.1f)  { total += wqiTDS * 0.20f; weightSum += 0.20f; }

  // Chuan hoa lai trong so theo dung cac cam bien thuc te dang co.
  // Neu khong chuan hoa, cam bien chua cam (mac dinh 100 diem) se keo WQI len sai.
  if (weightSum <= 0.0f) return 0;
  int score = (int)((total / weightSum) + 0.5f);
  if (ph > 0.1f && (ph < 5.5f || ph > 9.0f)) {
    score = min(score, 25);
  }
  return constrain(score, 10, 100);
}

inline const char* getWqiRankText(int wqi) {
  if (wqi <= 0)  return "CHUA CAM CB!";
  if (wqi >= 91) return "RAT TOT (SH)";
  if (wqi >= 76) return "TOT (AN TOAN)";
  if (wqi >= 51) return "TRUNG BINH";
  if (wqi >= 26) return "KEM (CANH BAO)";
  return "O NHIEM NANG!";
}

// Mức phân hạng chất lượng nước theo QCVN 08:2023/BTNMT
enum Qcvn08Grade : uint8_t {
  QCVN_UNRANKED = 0,
  QCVN_GRADE_A  = 1, // Nước chất lượng tốt — Mục đích sinh hoạt
  QCVN_GRADE_B  = 2, // Nước chất lượng trung bình — Thủy sản & nông nghiệp
  QCVN_GRADE_C  = 3, // Nước chất lượng xấu — Sản xuất công nghiệp sau xử lý phù hợp
  QCVN_GRADE_D  = 4  // Nước ô nhiễm nặng — Cần xử lý khẩn
};

// Tính mức phân hạng tệ nhất (Worst-Parameter) chuẩn QCVN 08:2023/BTNMT (pH & DO)
// pH Mức A: 6.5-8.5; B-C: 6.0-8.5; D: <6.0 hoặc >8.5
// DO Mức A: >=6.0; B: >=5.0; C: >=4.0; D: <4.0 (<2.0 ô nhiễm rất nặng) mg/L
inline uint8_t calcQcvn08Grade(float ph, float doMgL, float ntu, float tds) {
  (void)ntu;
  (void)tds;
  if (ph <= 0.1f && doMgL <= 0.1f) return QCVN_UNRANKED;
  uint8_t worst = QCVN_GRADE_A;
  if (ph > 0.1f) {
    if (ph < 6.0f || ph > 8.5f)        worst = max<uint8_t>(worst, QCVN_GRADE_D);
    else if (ph < 6.5f)                worst = max<uint8_t>(worst, QCVN_GRADE_B);
  }
  if (doMgL > 0.1f) {
    if (doMgL < 4.0f)                  worst = max<uint8_t>(worst, QCVN_GRADE_D);
    else if (doMgL < 5.0f)             worst = max<uint8_t>(worst, QCVN_GRADE_C);
    else if (doMgL < 6.0f)             worst = max<uint8_t>(worst, QCVN_GRADE_B);
  }
  return worst;
}

inline const char* getQcvn08RankCode(uint8_t grade) {
  switch (grade) {
    case QCVN_GRADE_A: return "A";
    case QCVN_GRADE_B: return "B";
    case QCVN_GRADE_C: return "C";
    case QCVN_GRADE_D: return "D";
    default:           return "--";
  }
}

// Phân loại chất lượng nước theo Quy chuẩn Kỹ thuật Quốc gia QCVN 08:2023/BTNMT
inline const char* getQcvn08Classification(int wqi, float ph, float tds, float ntu, float doMgL = -1.0f) {
  (void)wqi;
  uint8_t grade = calcQcvn08Grade(ph, doMgL, ntu, tds);
  if (grade == QCVN_UNRANKED) return "CHUA CAM CAM BIEN";
  if (grade == QCVN_GRADE_D) {
    if (doMgL > 0.1f && doMgL < 2.0f) return "MUC D (<2.0): O NHIEM RAT NANG!";
    return "MUC D: O NHIEM NANG (CAN XL)";
  }
  if (grade == QCVN_GRADE_C) return "MUC C: CN SAU XU LY PHU HOP";
  if (grade == QCVN_GRADE_B) return "MUC B: THUY SAN & NONG NGHIEP";
  return "MUC A: CAP NUOC SINH HOAT";
}

// =========================================================================
// 4. BỘ PHÁT HIỆN BẤT THƯỜNG NGƯỠNG KÉP RTCA CHỐNG BỌT KHÍ (DUAL-THRESHOLD)
// =========================================================================
struct RtcaSensorGuard {
  float   ring[5]      = {0};
  uint8_t count        = 0;
  uint8_t writeIdx     = 0;
  float   baselineEma  = 0.0f;
  bool    baseInit     = false;
  float   cumScore     = 0.0f;
  uint8_t streak       = 0;
  bool    confirmed    = false;

  float pushAndEvaluate(float rawVal, float instDeltaThresh, float cumThresh, uint8_t minStreak = 3) {
    if (isnan(rawVal) || isinf(rawVal)) return baselineEma;
    ring[writeIdx] = rawVal;
    writeIdx = (uint8_t)((writeIdx + 1) % 5);
    if (count < 5) count++;

    // Lọc trung vị (Median-5) triệt tiêu xung bọt khí tức thời trên đầu dò pH/NTU/Sonar
    float sorted[5];
    for (uint8_t i = 0; i < count; i++) sorted[i] = ring[i];
    for (uint8_t i = 1; i < count; i++) {
      float k = sorted[i];
      int j = (int)i - 1;
      while (j >= 0 && sorted[j] > k) {
        sorted[j + 1] = sorted[j];
        j--;
      }
      sorted[j + 1] = k;
    }
    float median = sorted[count / 2];

    if (!baseInit) {
      baselineEma = median;
      baseInit = true;
      cumScore = 0.0f;
      streak = 0;
      confirmed = false;
      return median;
    }

    float diff = fabsf(median - baselineEma);
    if (diff >= instDeltaThresh) {
      streak = (uint8_t)min<int>(255, (int)streak + 1);
      cumScore += diff;
      if (streak >= minStreak && cumScore >= cumThresh) {
        confirmed = true;
      }
    } else {
      baselineEma = baselineEma * 0.90f + median * 0.10f;
      cumScore = max(0.0f, cumScore * 0.45f - 0.1f);
      if (streak > 0) streak--;
      if (streak == 0 && cumScore < (cumThresh * 0.3f)) {
        confirmed = false;
      }
    }
    return median;
  }

  // Lọc RTCA thích nghi theo vận tốc thực tế: khi phao đứng yên giảm alpha để cân chỉnh kỹ hơn; khi đang chạy tăng ngưỡng chống sóng
  float pushAndEvaluateAdaptive(float rawVal, float instDeltaThresh, float cumThresh,
                                  float speedKmh, int absMotorPwm, uint8_t minStreak = 3) {
    if (isnan(rawVal) || isinf(rawVal)) return baselineEma;
    ring[writeIdx] = rawVal;
    writeIdx = (uint8_t)((writeIdx + 1) % 5);
    if (count < 5) count++;

    float sorted[5];
    for (uint8_t i = 0; i < count; i++) sorted[i] = ring[i];
    for (uint8_t i = 1; i < count; i++) {
      float k = sorted[i];
      int j = (int)i - 1;
      while (j >= 0 && sorted[j] > k) {
        sorted[j + 1] = sorted[j];
        j--;
      }
      sorted[j + 1] = k;
    }
    float median = sorted[count / 2];

    if (!baseInit) {
      baselineEma = median;
      baseInit = true;
      cumScore = 0.0f;
      streak = 0;
      confirmed = false;
      return median;
    }

    bool stationary = (speedKmh < 0.35f && absMotorPwm < 20);
    float alpha = stationary ? 0.22f : 0.06f;
    float effDelta = stationary ? instDeltaThresh : (instDeltaThresh * 1.25f);
    float diff = fabsf(median - baselineEma);
    if (diff >= effDelta) {
      streak = (uint8_t)min<int>(255, (int)streak + 1);
      cumScore += diff;
      if (streak >= minStreak && cumScore >= cumThresh) {
        confirmed = true;
      }
    } else {
      baselineEma = baselineEma * (1.0f - alpha) + median * alpha;
      cumScore = max(0.0f, cumScore * 0.45f - 0.1f);
      if (streak > 0) streak--;
      if (streak == 0 && cumScore < (cumThresh * 0.3f)) {
        confirmed = false;
      }
    }
    return median;
  }

  void reset() {
    count = 0;
    writeIdx = 0;
    baseInit = false;
    cumScore = 0.0f;
    streak = 0;
    confirmed = false;
  }
};

// =========================================================================
// 5. ĐẾM COULOMB ƯỚC LƯỢNG DUNG LƯỢNG PIN & THỜI GIAN HOẠT ĐỘNG CÒN LẠI
// =========================================================================
struct CoulombCounter {
  float capacityMah  = BAT_NOMINAL_CAPACITY_MAH;
  float remainingMah = BAT_NOMINAL_CAPACITY_MAH;
  float consumedMah  = 0.0f;
  float chargedMah   = 0.0f;
  float consumedWh   = 0.0f;
  float avgLoadAmp   = 0.85f;
  int   socPct       = 100;
  int   estRemainMin = 240;
  bool  initialized  = false;

  void initFromVoltage(float batVolt, uint8_t forcedCells = 0) {
    int pct = (batVolt > 2.5f) ? calcBattery3SPercent(batVolt, forcedCells) : 100;
    remainingMah = capacityMah * ((float)pct / 100.0f);
    socPct = pct;
    initialized = true;
  }

  void updateSample(float batVolt, float loadAmp, float solarChargeAmp, unsigned long dtMs, uint8_t forcedCells = 0) {
    if (!initialized && batVolt > 2.5f) {
      initFromVoltage(batVolt, forcedCells);
    }
    if (dtMs == 0 || dtMs > 10000UL || batVolt < 2.5f) return;

    float dtHours = (float)dtMs / 3600000.0f;
    float dLoadMah = max(0.0f, loadAmp) * 1000.0f * dtHours;
    float dSolMah  = max(0.0f, solarChargeAmp) * 1000.0f * dtHours;
    consumedMah += dLoadMah;
    chargedMah  += dSolMah;
    consumedWh  += max(0.0f, batVolt * max(0.0f, loadAmp)) * dtHours;

    remainingMah = constrain(remainingMah - dLoadMah + dSolMah, 0.0f, capacityMah);

    // Đồng bộ nhẹ theo đường cong OCV khi tải rất nhỏ (< 0.35A) để triệt sai số trôi
    int ocvPct = calcBattery3SPercent(batVolt, forcedCells);
    if (loadAmp < 0.35f) {
      float ocvMah = capacityMah * ((float)ocvPct / 100.0f);
      remainingMah = remainingMah * 0.96f + ocvMah * 0.04f;
    }

    int cPct = constrain((int)((remainingMah / capacityMah) * 100.0f + 0.5f), 0, 100);
    // Dùng min giữa Coulomb và OCV nếu sụt áp nặng giúp bảo vệ an toàn cao nhất
    socPct = (ocvPct < 25) ? min(cPct, ocvPct) : cPct;

    float effLoadA = max(0.18f, loadAmp - solarChargeAmp * 0.85f);
    avgLoadAmp = avgLoadAmp * 0.92f + effLoadA * 0.08f;
    estRemainMin = constrain((int)(((remainingMah / 1000.0f) / max(0.15f, avgLoadAmp)) * 60.0f + 0.5f), 0, 1440);
  }
};

// =========================================================================
// 6. HIỆU CHUẨN PH ĐA ĐIỂM BẬC HAI + BÙ NERNST + CHẨN ĐOÁN LÃO HÓA ĐIỆN CỰC
// =========================================================================
inline float calcNernstSlopeMvPerPh(float tempC) {
  float t = isfinite(tempC) ? constrain(tempC, 0.0f, 60.0f) : 25.0f;
  return 59.16f * ((t + 273.15f) / 298.15f);
}

inline float evalPh3PointQuadraticNernst(float mv, float v401, float v686, float v918,
                                         float tempC, float calTempC = 25.0f) {
  if (!isfinite(mv)) return 7.0f;
  // Bù nhiệt độ theo phương trình Nernst quanh điểm đẳng thế v686 (~pH 6.86)
  float tNow = (isfinite(tempC) && tempC > 0.1f && tempC < 60.0f) ? tempC : calTempC;
  float nernstRatio = calcNernstSlopeMvPerPh(calTempC) / max(40.0f, calcNernstSlopeMvPerPh(tNow));
  float mvComp = v686 + (mv - v686) * nernstRatio;

  bool monotonicDec = (v401 > v686 + 25.0f) && (v686 > v918 + 25.0f);
  bool monotonicInc = (v401 + 25.0f < v686) && (v686 + 25.0f < v918);
  if (!monotonicDec && !monotonicInc) {
    float slope = -59.16f;
    return constrain(6.86f + (mvComp - v686) / slope, 0.0f, 14.0f);
  }

  // Nội suy Lagrange bậc 2 qua 3 điểm (v401, 4.01), (v686, 6.86), (v918, 9.18)
  float d01 = (v401 - v686) * (v401 - v918);
  float d12 = (v686 - v401) * (v686 - v918);
  float d20 = (v918 - v401) * (v918 - v686);
  if (fabsf(d01) < 1e-3f || fabsf(d12) < 1e-3f || fabsf(d20) < 1e-3f) {
    return 6.86f;
  }
  float l0 = ((mvComp - v686) * (mvComp - v918)) / d01;
  float l1 = ((mvComp - v401) * (mvComp - v918)) / d12;
  float l2 = ((mvComp - v401) * (mvComp - v686)) / d20;
  float phVal = 4.01f * l0 + 6.86f * l1 + 9.18f * l2;
  return constrain(phVal, 0.0f, 14.0f);
}

struct PhElectrodeHealth {
  float slopePct;
  float zeroOffsetMv;
  bool  agingWarn;
};

inline PhElectrodeHealth diagnosePhElectrode(float v401, float v686, float v918, float tempC = 25.0f) {
  float spanMv = fabsf(v401 - v918);
  float obsSlope = spanMv / 5.17f; // 9.18 - 4.01 = 5.17 pH units
  float gainScale = (obsSlope > 90.0f) ? 3.0426f : 1.0f; // PH-4502C op-amp ~3.0426x (~180 mV/pH) vs raw 59.16 mV/pH
  float ideal = calcNernstSlopeMvPerPh(tempC) * gainScale;
  float slopePct = constrain((obsSlope / max(40.0f, ideal)) * 100.0f, 0.0f, 130.0f);
  float offsetMv = v686 - 2500.0f; // Điểm trung tính chuẩn ~2500mV trên module PH-4502C
  bool warn = (slopePct < 85.0f || fabsf(offsetMv) > 55.0f);
  return { slopePct, offsetMv, warn };
}

// =========================================================================
// 7. PHÁT HIỆN ĐẢO TẦNG NHIỆT & THIẾU OXY ĐÁY (STRATIFICATION ANOMALY)
// =========================================================================
struct StratificationDiag {
  bool  valid;
  bool  thermalInversion;
  bool  benthicHypoxia;
  float deltaTempBotSurf;
  float deltaPhBotSurf;
};

inline StratificationDiag evaluateStratificationProfile(const WaterLayerSample &surf,
                                                        const WaterLayerSample &mid,
                                                        const WaterLayerSample &bot) {
  (void)mid;
  StratificationDiag out = {false, false, false, 0.0f, 0.0f};
  if (!surf.valid || !bot.valid) return out;
  out.valid = true;
  out.deltaTempBotSurf = bot.temp - surf.temp;
  out.deltaPhBotSurf   = bot.ph - surf.ph;
  // Đảo tầng nhiệt (đáy ấm hơn mặt >1.5°C) hoặc chênh nhiệt độ tầng cực đoan (>4.5°C)
  out.thermalInversion = (out.deltaTempBotSurf > 1.5f) || (fabsf(out.deltaTempBotSurf) > 4.5f);
  out.benthicHypoxia   = (bot.doMgL > 0.1f && bot.doMgL < 4.0f);
  return out;
}

// =========================================================================
// 8. GÓI TIN NHỊ PHÂN LORA SIÊU TINH GỌN < 90 BYTE (BINARY TELEMETRY V5 - 86B)
// =========================================================================
#define BINARY_TELE_MAGIC   0xA5
#define BINARY_TELE_VERSION 0x05

#pragma pack(push, 1)
struct UsvBinaryTelemetryV5 {
  uint8_t  magic;         // 0xA5
  uint8_t  version;       // 0x05
  uint32_t seq;
  int32_t  lat1e5;        // lat * 100000
  int32_t  lng1e5;        // lng * 100000
  uint16_t ph_x100;
  uint16_t tds_ppm;
  uint16_t ntu_x10;
  int16_t  temp_x10;
  int16_t  amp_x100;
  uint16_t bat_x100;
  uint16_t do_x100;
  int16_t  roll_x10;
  int16_t  pitch_x10;
  uint16_t hdg_x10;
  uint16_t depth_cm;
  int16_t  mpuT_x10;
  uint16_t ec_uScm;
  int16_t  s3ChipT_x10;
  uint16_t spd_x100;
  int16_t  alt_x10;
  uint16_t homed_x10;
  uint16_t tgtHdg_x10;
  uint16_t dist_cm;
  uint16_t distL_cm;
  uint16_t distR_cm;
  uint16_t solv_x100;
  uint16_t bstv_x100;
  int16_t  solw_x10;
  uint16_t hw_mask;
  uint16_t flags2;
  uint16_t s3_bflags;
  uint16_t bat_mv;
  uint8_t  stage;
  uint8_t  alerts;
  uint8_t  wqi;
  uint8_t  sats;
  uint8_t  pwrst;
  uint8_t  adcFault;
  uint8_t  ct_bits;       // bit0=ct1, bit1=ct2, bit2=drActive, bit3=hasThermal
  uint8_t  s3_heap_kb;
  uint8_t  phSlopePct;    // 0..130% sức khỏe điện cực pH
  int16_t  thermalMax_x10;// Nhiệt độ đỉnh từ Camera nhiệt AMG8833/OV2640 (°C * 10)
  uint32_t hmac32;        // HMAC-32 trên các byte [0..offsetof(hmac32)-1]
  uint8_t  crc8;          // Keyed CRC-8 trên [0..sizeof-2]
};
#pragma pack(pop)

static_assert(sizeof(UsvBinaryTelemetryV5) == 86, "UsvBinaryTelemetryV5 must be exact 86 bytes (< 90B)");

inline void signBinaryTelemetryV5(UsvBinaryTelemetryV5 &pkt) {
  pkt.magic   = BINARY_TELE_MAGIC;
  pkt.version = BINARY_TELE_VERSION;
  const uint8_t* raw = (const uint8_t*)&pkt;
  pkt.hmac32 = chemHmac32((const char*)raw, offsetof(UsvBinaryTelemetryV5, hmac32));
  pkt.crc8   = calcKeyedCRC8((const char*)raw, sizeof(UsvBinaryTelemetryV5) - 1);
}

inline bool verifyBinaryTelemetryV5(const UsvBinaryTelemetryV5 &pkt) {
  if (pkt.magic != BINARY_TELE_MAGIC || pkt.version != BINARY_TELE_VERSION) return false;
  const uint8_t* raw = (const uint8_t*)&pkt;
  uint8_t expCrc = calcKeyedCRC8((const char*)raw, sizeof(UsvBinaryTelemetryV5) - 1);
  if (expCrc != pkt.crc8) return false;
  uint32_t expMac = chemHmac32((const char*)raw, offsetof(UsvBinaryTelemetryV5, hmac32));
  return expMac == pkt.hmac32;
}

// =========================================================================
// 9. KHUNG HÌNH ESP32-CAM LIVE BGR565 + EDGE VISION AI CHO MÀN HÌNH TFT
// =========================================================================
#define CAM_TFT_W 108
#define CAM_TFT_H 72

enum CamAiClass : uint8_t {
  CAM_AI_CLEAR      = 0,
  CAM_AI_ALGAE      = 1,
  CAM_AI_MUD        = 2,
  CAM_AI_OIL_DEBRIS = 3,
  CAM_AI_LOW_LIGHT  = 4,
  CAM_AI_PERSON     = 5
};

inline const char* getCamAiClassLabel(uint8_t cls) {
  switch (cls) {
    case CAM_AI_ALGAE:      return "TAO NO HOA";
    case CAM_AI_MUD:        return "DUC BUN";
    case CAM_AI_OIL_DEBRIS: return "VANG DAU/RAC";
    case CAM_AI_LOW_LIGHT:  return "THIEU SANG";
    case CAM_AI_PERSON:     return "NGUOI (SAR)";
    case CAM_AI_CLEAR:
    default:                return "NUOC SACH";
  }
}

#pragma pack(push, 1)
struct CamTftFrameHdr {
  uint8_t magic[4]; // 'C','A','M','5'
  uint8_t w;
  uint8_t h;
  uint8_t algaePct;
  uint8_t mudPct;
  uint8_t oilPct;
  uint8_t debrisPct;
  uint8_t brightPct;
  uint8_t aiClass;
  uint8_t flashDuty;
  uint8_t fpsX10;
  uint8_t flags;    // bit0=underwater, bit1=autoFlash, bit2=anomaly, bit3=personDetected
  uint8_t crc8;     // calcKeyedCRC8 tren 15 byte dau
};
#pragma pack(pop)

static_assert(sizeof(CamTftFrameHdr) == 16, "CamTftFrameHdr must be exact 16 bytes");

inline bool isFirebaseRtdbUrl(const char* u) {
  if (!u) return false;
  return (strncmp(u, "https://", 8) == 0) &&
         (strstr(u, ".firebasedatabase.app") != nullptr || strstr(u, ".firebaseio.com") != nullptr);
}

inline bool buildFirebaseRtdbNodeUrl(const char* baseUrl, const char* nodeName, char* outBuf, size_t maxLen) {
  if (!baseUrl || !nodeName || !outBuf || maxLen < 32) return false;
  char base[180];
  size_t i = 0;
  for (; i + 1 < sizeof(base) && baseUrl[i] != '\0'; i++) {
    base[i] = baseUrl[i];
  }
  base[i] = '\0';
  char* livePos = strstr(base, "/live/");
  if (livePos) *livePos = '\0';
  size_t len = strlen(base);
  while (len > 0 && base[len - 1] == '/') base[--len] = '\0';
  int n = snprintf(outBuf, maxLen, "%s/live/%s.json", base, nodeName);
  return (n > 0 && (size_t)n < maxLen);
}

inline bool wrapFirebaseRtdbPayload(const char* rawJson, const char* key, char* outBuf, size_t maxLen) {
  if (!rawJson || !outBuf || maxLen < 64) return false;
  size_t rawLen = strlen(rawJson);
  while (rawLen > 0 && (rawJson[rawLen - 1] == ' ' || rawJson[rawLen - 1] == '\r' || rawJson[rawLen - 1] == '\n')) {
    rawLen--;
  }
  if (rawLen < 2 || rawJson[0] != '{' || rawJson[rawLen - 1] != '}') return false;
  size_t innerLen = rawLen - 1;
  const char* safeKey = (key && key[0] != '\0') ? key : "";
  int n = snprintf(
    outBuf, maxLen,
    "{\"_k\":\"%s\",\"data\":%.*s,\"server_ts\":{\".sv\":\"timestamp\"}}}",
    safeKey, (int)innerLen, rawJson
  );
  return (n > 0 && (size_t)n < maxLen);
}

#ifdef __cplusplus
  #include "usv_advanced_hal.h"
#endif
