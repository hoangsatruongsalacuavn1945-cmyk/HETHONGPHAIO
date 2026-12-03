# HỒ SƠ THIẾT KẾ KỸ THUẬT PRO & KỊCH BẢN 6 THỰC NGHIỆM KHKT
## Hệ thống Phao Quan Trắc Thủy Văn Tự Hành & Cứu Hộ Đa Tầng **ChemStation AI — Aqua-Sentinel v5.0 PRO**

---

## 1. Tổng quan Kiến trúc Hệ thống & Các Phân hệ PRO

**ChemStation AI — Aqua-Sentinel** là hệ thống USV (Unmanned Surface Vehicle) dạng Trimaran tích hợp 5 phân hệ kỹ thuật cấp độ PRO cùng cơ chế **Hot-Plug LoRa**, **ESP32-CAM AI đa miền**, và **Camera Nhiệt IR (AMG8833 / Thermal Overlay)**:

1. **Phân hệ Thủy văn & Tời Thông minh Tìm Đáy (Smart Bottom-Finding Winch)**: Đo liên tục pH, TDS/EC, Độ đục (NTU), Nhiệt độ nước (DS18B20), DO hòa tan theo mô hình Henry + bù nhiệt/độ mặn; tự động thả lồng cảm biến 3 tầng (`0.3 m` mặt — `1.0 m` giữa — `1.8 m` đáy) với công tắc hành trình chống chùng bùn (`CT1`), gốc thu hồi (`CT2`), giới hạn dòng kẹt (`2.80 A`), và bộ lọc **RTCA thích ứng vận tốc**.
2. **Phân hệ Động lực học Trimaran Vi sai Kép (Dual L298N Differential)**: 2 chân vịt độc lập điều khiển S-Curve (`20 Hz` qua Wi-Fi Direct UDP `:4210`), giữ vị trí Neo ảo (**Virtual Anchor DP**), tự hành về điểm gốc (**RTH**), khảo sát lưới đa giác xoay theo góc gió/dòng chảy (**Rotated Lawnmower**), cơ chế **đảo chiều gỡ rác không chặn (`CMD 40`)**, và suy đoán vị trí **Dead-Reckoning** khi mất tín hiệu GPS.
3. **Phân hệ Truyền thông Tri-Link Auto-Handover & Gói Nhị phân 86B**: Tự động chuyển mạch liền mạch giữa 3 tầng liên kết (**Wi-Fi Direct UDP 20 Hz ↔ LoRa 433 MHz Ra-02 ↔ SIM 4G LTE A7680C / Hybrid 4G Turbo**), hỗ trợ **Hot-Plug LoRa** tự phục hồi SPI khi rút/cắm nóng module RF, và giao thức **86-byte `UsvBinaryTelemetryV5`** (`CMD 41`) đạt thời gian phát sóng `< 35 ms` ở chế độ SF7/BW 500 kHz.
4. **Phân hệ Năng lượng Mặt trời Đa tầng & An toàn IP67**: Tự động nhận diện số cell pin Li-Ion/LiPo (`1S ≤ 4.55 V`, `2S ≤ 8.65 V`, `3S ≤ 12.95 V`, `4S > 12.95 V`), đếm Coulomb (`mAh`, thời gian còn lại `rmin`), chuyển trạng thái **Multi-Tier Battery Failsafe** (cắt phụ tải CAM, ép Solar Eco, RTH khẩn cấp), giám sát rò nước IP67 và kích hoạt solenoïd bung phao cứu sinh CO₂ khi lật úp kéo dài.
5. **Phân hệ Thị giác Máy tính Đa miền, An ninh Gói tin & Điều hành Mặt đất (GCS)**: **OmniVisionAI** tích hợp **WebGL Digital Polarizer (CPL) Shader** triệt lóa mặt nước, **FLIR Ironbow Thermal IR Shader** phát hiện điểm nóng thân nhiệt (`31.5–42.0 °C`), nhận diện COCO-SSD + Hybrid CV, còi báo động SAR hai âm sắc (`880 Hz / 1320 Hz`), tay cầm **HTML5 Gamepad API**, và bảo mật lệnh 2 lớp **HMAC-SHA256-32 + Keyed CRC-8 (`salt = 0xA7`) + Anti-Replay Sequence**.

---

## 2. Bảng Ánh Xạ Chân Phần Cứng (Verified GPIO Mapping)

### 2.1. Bo mạch Trung tâm Phao USV — ESP32-S3-WROOM-1 (`src/usv_buoy/config_pins.h`)

| Nhóm Chức năng | Tên Tín hiệu / Hằng số | GPIO | Giao thức / Chế độ | Ghi chú Phần cứng |
| :--- | :--- | :---: | :--- | :--- |
| **Nguồn & Pin** | `PIN_BAT_3S` | `3` | ADC1 | Cầu phân áp `33kΩ/10kΩ` hoặc `47kΩ/10kΩ` (tránh trùng I²C SCL) |
| **Dòng điện tổng** | `PIN_ACS712` | `8` | ADC1 | Cảm biến dòng ACS712 20A (đo dòng nạp Solar âm & xả tải dương) |
| **Cảm biến Thủy văn** | `PIN_TDS` | `4` | ADC1 | Đầu dò TDS tổng chất rắn hòa tan |
| | `PIN_TURBIDITY` | `5` | ADC1 | Cảm biến độ đục Analog AO (NTU) |
| | `PIN_DS18B20` | `6` | 1-Wire | Nhiệt độ nước độ phân giải 12-bit |
| | `PIN_PH` | `7` | ADC1 | Mạch khuếch đại điện cực pH (PH-4502C / E-201-C) |
| **Bus I²C Chung (100 kHz)** | `I2C_SDA_PIN` / `I2C_SCL_PIN` | `1` / `2` | I²C | MPU6050 (`0x68`), GY-271 (`0x0D`), TFmini-Plus (`0x10`), VL53L0X (`0x29`), INA219 (`0x40`/`0x41`) |
| **Hành trình Tời** | `PIN_CT1_BOTTOM` | `38` | INPUT_PULLUP | Công tắc chạm bùn đáy (Active-LOW) |
| | `PIN_CT2_TOP_HOME` | `39` | INPUT_PULLUP | Công tắc gốc Home trên mặt phao (Active-LOW) |
| **Siêu âm JSN-SR04T (3 hướng)** | `PIN_DIST_TRIG` | `35` | OUTPUT | Xung TRIG dùng chung 3 kênh (cảnh báo tránh Octal PSRAM nếu bật `BOARD_HAS_PSRAM`) |
| | `PIN_DIST_ECHO` (Trước) | `36` | INPUT | Qua cầu phân áp `10kΩ/20kΩ` hạ `5V → 3.3V` |
| | `PIN_DIST_L_ECHO` (Trái) | `37` | INPUT | Qua cầu phân áp `10kΩ/20kΩ` |
| | `PIN_DIST_R_ECHO` (Phải) | `47` | INPUT | Qua cầu phân áp `10kΩ/20kΩ` (tận dụng chân khi đọc IRQ LoRa qua SPI) |
| **LoRa SX1278 Ra-02 (433 MHz)** | `LORA_NSS_PIN` / `LORA_RST_PIN` | `15` / `21` | SPI | `SCK=11`, `MISO=13`, `MOSI=14`, `DIO0=-1` (polling IRQ qua SPI, hỗ trợ Hot-Plug) |
| **Cơ cấu Chấp hành** | `PIN_SERVO_WINCH` | `9` | LEDC Servo | Servo tời liên tục 360° MG996R |
| | `PIN_MOTOR_PWM` / `IN1` / `IN2` | `16` / `40` / `12` | LEDC Ch4 (5 kHz) | Động cơ Trái L298N Kênh A (`MOTOR_MAX_SAFE_PWM = 165`) |
| | `PIN_MOTOR_R_PWM` / `IN3` / `IN4` | `10` / `43` / `44` (`34`) | LEDC Ch5 (5 kHz) | Động cơ Phải L298N Kênh B (`GPIO 44` khi dùng Octal PSRAM, `34` bản thường) |
| **An toàn & Cứu hộ** | `PIN_CO2_TRIGGER` | `45` (`48` alt) | OUTPUT | Kích relay/solenoid bung phao cứu sinh CO₂ |
| | `PIN_SIREN_BUZZER` | `46` (`44`/`46` alt) | OUTPUT | Còi hú cảnh báo cộng đồng & tìm phao |
| **UART Ngoại vi** | `SIM_TX2_PIN` / `SIM_RX2_PIN` | `41` / `42` | UART2 | Module SIM 4G LTE A7680C |
| | `GPS_TX1_PIN` / `GPS_RX1_PIN` | `17` / `18` | UART1 | Module định vị GNSS NEO-6M |

### 2.2. Trạm Bờ GCS — ESP32 + TFT ILI9342 240×320 (`src/ground_station/gcs_config.h`)

| Nhóm Chức năng | Tên Tín hiệu | GPIO | Chế độ | Mô tả |
| :--- | :--- | :---: | :--- | :--- |
| **Màn hình TFT & LoRa SPI** | `TFT_CS_PIN` | `5` | SPI | Chọn chip màn hình màu 240×320 (bảng màu BGR565) |
| | `LORA_NSS_PIN` / `RST` / `DIO0` | `15` / `16` / `17` | SPI + IRQ | Thu/phát LoRa 433 MHz Ra-02 đồng bộ với Phao |
| **Joystick Analog Vô cấp** | `JOY1_VRY_PIN` / `JOY1_VRX_PIN` | `34` / `35` | ADC1 | Trục Tiến/Lùi (`-255..+255`) và Bẻ lái (`45°..135°`) |
| | `JOY2_VRY_PIN` / `JOY1_SW_PIN` | `36` / `39` | ADC1 / INPUT | Tời phụ & nút nhấn đổi cấp số ECO/CRUISE/TURBO |
| **7 Công tắc Gạt/Nhấn Cơ bản** | `SW1..SW7` | `32, 33, 25, 26, 27, 14, 13` | INPUT_PULLUP | Tiến, Lùi, Trái, Phải, Hạ tời, Thu Home, Đổi 7 trang TFT / Auto 3 tầng |
| **4 Nút Tính năng Thông minh** | `BTN1..BTN4` | `0, 12, 21, 22` | INPUT_PULLUP | Neo ảo/Lưu Home (`0`), RTH/Khóa hướng (`12`), Auto 3 tầng/Cấp số (`21`), Né vật cản/Tare/Eco (`22`) |

### 2.3. Nút Camera AI — AI-Thinker ESP32-CAM OV2640 (`src/esp32_cam/main.cpp`)

| Nhóm Chức năng | Chân Tín hiệu | GPIO | Ghi chú |
| :--- | :--- | :---: | :--- |
| **Nguồn & Clock OV2640** | `PWDN` / `XCLK` / `SIOD` / `SIOC` | `32` / `0` / `26` / `27` | SCCB I²C + cấp xung XCLK; `RESET = -1` |
| **Dữ liệu Song song DVP 8-bit** | `Y9..Y2` | `35, 34, 39, 36, 21, 19, 18, 5` | Kết hợp `VSYNC=25`, `HREF=23`, `PCLK=22` |
| **Chiếu sáng & Trạng thái** | `CAM_FLASH_LED_PIN` / `STATUS` | `4` (LEDC Ch7) / `33` | Flash giới hạn duty `180/255` (~70%) chống sụt áp Brownout |
| **Thermal IR (Tùy chọn I²C/API)** | `/api/thermal` | Bus mở rộng / Host | Ma trận nhiệt 8×8 (`AMG8833`) hiển thị qua Ironbow LUT trên GCS |

---

## 3. Sơ đồ Trạng thái FSM Các Phân hệ Trọng yếu

### 3.1. Máy trạng thái Bảo vệ Pin Đa tầng (Multi-Tier Battery Failsafe)

```mermaid
stateDiagram-v2
    [*] --> NORMAL: "SoC >= 35% (Auto-Cell 1S..4S)"
    NORMAL --> ECO_SHED: "SoC < 30% (Cat nguon CAM + Bat Solar Eco)"
    ECO_SHED --> NORMAL: "SoC >= 38% (Sac Solar phuc hoi)"
    ECO_SHED --> RTH_CRITICAL: "SoC < 18% (Ep quay ve Home RTH)"
    RTH_CRITICAL --> ECO_SHED: "SoC >= 25% va da ve Home"
    RTH_CRITICAL --> HIBERNATE_CUTOFF: "SoC <= 8% hoac Vcell < 3.15V"
    HIBERNATE_CUTOFF --> [*]: "Ngat dong co + Thu toi ve CT2 + Ngu sau"
```

### 3.2. Kiến trúc Chuyển mạch Tri-Link Auto-Handover

```mermaid
flowchart LR
    S["Bo Dem Telemetry S3"] --> C1{"Wi-Fi Direct UDP :4210 <br/> RSSI tot & Tuoi < 1.2s?"}
    C1 -- "Co" --> L1["Kenh 1: WIFI_20HZ <br/> (20Hz Joystick + Telemetry)"]
    C1 -- "Mat / Yeu" --> C2{"LoRa 433MHz Ra-02 <br/> Hot-Plug SPI OK?"}
    C2 -- "Co" --> L2["Kenh 2: LORA_RF <br/> (Goi 86B Binary <35ms / CSV)"]
    C2 -- "Mat song / Turbo" --> C3{"SIM 4G LTE A7680C <br/> Song CSQ >= 6?"}
    C3 -- "Co" --> L3["Kenh 3: SIM4G_LTE / HYBRID_4G <br/> (Google Cloud + Telemetry du phong)"]
    C3 -- "Mat toan bo" --> BB["Ghi Blackbox LittleFS <br/> (Cho dong bo khi co song)"]
```

### 3.3. Máy trạng thái Tời Thông minh Tìm Đáy (Smart Bottom-Finding Winch FSM)

```mermaid
stateDiagram-v2
    [*] --> IDLE_HOME: "CT2 = 1 (Tai goc 0.0m)"
    IDLE_HOME --> DESCEND_SURFACE: "Lenh CMD 3 (Auto 3 tang)"
    DESCEND_SURFACE --> SAMPLE_SURFACE: "Do sau dat 0.30m"
    SAMPLE_SURFACE --> DESCEND_MIDDLE: "On dinh 4s + Luu tang Mat"
    DESCEND_MIDDLE --> SAMPLE_MIDDLE: "Do sau dat 1.00m"
    SAMPLE_MIDDLE --> DESCEND_BOTTOM: "On dinh 4s + Luu tang Giua"
    DESCEND_BOTTOM --> MUD_RELIFT: "CT1 = 1 (Cham bun day!)"
    DESCEND_BOTTOM --> SAMPLE_BOTTOM: "Do sau dat 1.80m (Chua cham bun)"
    MUD_RELIFT --> SAMPLE_BOTTOM: "Nhac nhe 350ms (~5cm) chong lun"
    SAMPLE_BOTTOM --> RETRACT_HOME: "Luu tang Day + Dong goi PRF"
    IDLE_HOME --> JAM_ABORT: "Dong ACS712 > 2.80A hoac Timeout > 25s"
    DESCEND_SURFACE --> JAM_ABORT: "Qua tai / Timeout"
    DESCEND_MIDDLE --> JAM_ABORT: "Qua tai / Timeout"
    DESCEND_BOTTOM --> JAM_ABORT: "Qua tai / Timeout"
    JAM_ABORT --> RETRACT_HOME: "Ngat motor + Thu loi khan cap"
    RETRACT_HOME --> IDLE_HOME: "CT2 = 1 (Hoan tat chu trinh)"
```

---

## 4. Cấu trúc Gói tin Nhị phân 86-Byte `UsvBinaryTelemetryV5` & Phân tích Airtime LoRa

### 4.1. Bảng Cấu trúc Từng Byte (`include/usv_common.h`, `#pragma pack(push, 1)`)

| Offset | Kích thước (B) | Trường (`Field`) | Kiểu C++ | Tỷ lệ / Ý nghĩa |
| :---: | :---: | :--- | :--- | :--- |
| `0` | `1` | `magic` | `uint8_t` | Byte nhận diện cố định `0xA5` (`BINARY_TELE_MAGIC`) |
| `1` | `1` | `version` | `uint8_t` | Phiên bản giao thức `0x05` (`BINARY_TELE_VERSION`) |
| `2..5` | `4` | `seq` | `uint32_t` | Số thứ tự gói tin tăng đơn điệu (Anti-Replay) |
| `6..9` | `4` | `lat1e5` | `int32_t` | Vĩ độ $\times 10^5$ (độ phân giải $\approx 1.11\text{ m}$) |
| `10..13` | `4` | `lng1e5` | `int32_t` | Kinh độ $\times 10^5$ |
| `14..15` | `2` | `ph_x100` | `uint16_t` | Độ pH $\times 100$ (`0..1400`) |
| `16..17` | `2` | `tds_ppm` | `uint16_t` | Tổng chất rắn hòa tan TDS (`ppm`) |
| `18..19` | `2` | `ntu_x10` | `uint16_t` | Độ đục NTU $\times 10$ |
| `20..21` | `2` | `temp_x10` | `int16_t` | Nhiệt độ nước $\times 10$ (°C) |
| `22..23` | `2` | `amp_x100` | `int16_t` | Dòng điện tải/nạp $\times 100$ (A) |
| `24..25` | `2` | `bat_x100` | `uint16_t` | Điện áp pin $\times 100$ (V) |
| `26..27` | `2` | `do_x100` | `uint16_t` | Oxy hòa tan DO $\times 100$ (mg/L) |
| `28..29` | `2` | `roll_x10` | `int16_t` | Góc nghiêng ngang Roll $\times 10$ (°) |
| `30..31` | `2` | `pitch_x10` | `int16_t` | Góc chúc mũi Pitch $\times 10$ (°) |
| `32..33` | `2` | `hdg_x10` | `uint16_t` | Hướng mũi la bàn Heading $\times 10$ (°) |
| `34..35` | `2` | `depth_cm` | `uint16_t` | Độ sâu đầu dò tời (`cm`) |
| `36..37` | `2` | `mpuT_x10` | `int16_t` | Nhiệt độ MPU6050 $\times 10$ (°C) |
| `38..39` | `2` | `ec_uScm` | `uint16_t` | Độ dẫn điện EC ($\mu\text{S/cm}$) |
| `40..41` | `2` | `s3ChipT_x10` | `int16_t` | Nhiệt độ chip ESP32-S3 $\times 10$ (°C) |
| `42..43` | `2` | `spd_x100` | `uint16_t` | Vận tốc GNSS $\times 100$ (km/h) |
| `44..45` | `2` | `alt_x10` | `int16_t` | Độ cao GNSS $\times 10$ (m) |
| `46..47` | `2` | `homed_x10` | `uint16_t` | Khoảng cách tới Home $\times 10$ (m) |
| `48..49` | `2` | `tgtHdg_x10` | `uint16_t` | Hướng mục tiêu Autopilot $\times 10$ (°) |
| `50..51` | `2` | `dist_cm` | `uint16_t` | Khoảng cách vật cản Trước (`cm`) |
| `52..53` | `2` | `distL_cm` | `uint16_t` | Khoảng cách vật cản Trái (`cm`) |
| `54..55` | `2` | `distR_cm` | `uint16_t` | Khoảng cách vật cản Phải (`cm`) |
| `56..57` | `2` | `solv_x100` | `uint16_t` | Điện áp tấm Solar PV $\times 100$ (V) |
| `58..59` | `2` | `bstv_x100` | `uint16_t` | Điện áp Boost/Sạc $\times 100$ (V) |
| `60..61` | `2` | `solw_x10` | `int16_t` | Công suất Solar $\times 10$ (W) |
| `62..63` | `2` | `hw_mask` | `uint16_t` | Bitmask chẩn đoán 16 phần cứng |
| `64..65` | `2` | `flags2` | `uint16_t` | Cờ trạng thái mở rộng (Auto, DP, RTH, Obstacle...) |
| `66..67` | `2` | `s3_bflags` | `uint16_t` | Cờ trạng thái bo ESP32-S3 |
| `68..69` | `2` | `bat_mv` | `uint16_t` | Điện áp pin thô (`mV`) |
| `70` | `1` | `stage` | `uint8_t` | Trạng thái tời đa tầng (`0..8`) |
| `71` | `1` | `alerts` | `uint8_t` | Cờ cảnh báo ngưỡng nước / lật / pin |
| `72` | `1` | `wqi` | `uint8_t` | Chỉ số VN-WQI (`0..100`) |
| `73` | `1` | `sats` | `uint8_t` | Số vệ tinh GNSS đang bắt |
| `74` | `1` | `pwrst` | `uint8_t` | Tầng Failsafe năng lượng (`0..3`) |
| `75` | `1` | `adcFault` | `uint8_t` | Bitmask phát hiện đứt dây / chạm chập ADC |
| `76` | `1` | `ct_bits` | `uint8_t` | `bit0=CT1`, `bit1=CT2`, `bit2=DR_Active`, `bit3=HasThermal` |
| `77` | `1` | `s3_heap_kb` | `uint8_t` | RAM trống còn lại của ESP32-S3 (`KB`) |
| `78` | `1` | `phSlopePct` | `uint8_t` | Sức khỏe điện cực pH (`0..130%`) |
| `79..80` | `2` | `thermalMax_x10` | `int16_t` | Nhiệt độ đỉnh Camera nhiệt $\times 10$ (°C) |
| `81..84` | `4` | `hmac32` | `uint32_t` | 32-bit cao của HMAC-SHA256 trên byte `[0..80]` |
| `85` | `1` | `crc8` | `uint8_t` | Keyed CRC-8 (đa thức `0x31`, salt `0xA7`) trên byte `[0..84]` |

**Tổng kích thước chính xác:** `86 bytes` (`static_assert(sizeof(UsvBinaryTelemetryV5) == 86)`).

### 4.2. Phân tích Thời gian Phát sóng (Airtime) LoRa SF7 / BW 500 kHz

Áp dụng công thức chuẩn Semtech SX1278 cho $\text{SF} = 7$, $\text{BW} = 500\text{ kHz}$, $\text{CR} = 4/5$ ($\text{CR}_{\text{idx}} = 1$), Preamble $N_{\text{pre}} = 8$, Explicit Header ($H = 0$), LowDataRateOptimize $DE = 0$, Payload $PL = 86\text{ bytes}$:

$$T_{\text{sym}} = \frac{2^{\text{SF}}}{\text{BW}} = \frac{128}{500000} = 0.256\text{ ms}$$

$$T_{\text{preamble}} = (N_{\text{pre}} + 4.25) \cdot T_{\text{sym}} = 12.25 \times 0.256 = 3.136\text{ ms}$$

$$N_{\text{payload}} = 8 + \max\left(\left\lceil \frac{8 \cdot PL - 4 \cdot \text{SF} + 28 + 16 - 20H}{4(\text{SF} - 2DE)} \right\rceil \cdot (\text{CR}_{\text{idx}} + 4), \; 0\right)$$

$$N_{\text{payload}} = 8 + \left\lceil \frac{8 \times 86 - 28 + 44}{28} \right\rceil \times 5 = 8 + \lceil 25.14 \rceil \times 5 = 8 + 26 \times 5 = 138\text{ symbols}$$

$$T_{\text{payload}} = 138 \times 0.256 = 35.328\text{ ms} \quad (\text{khi tắt CRC phần cứng } 16\text{-bit do đã có } \text{HMAC-32 + CRC-8}: \lceil 24.57 \rceil = 25 \Rightarrow N_{\text{payload}} = 133 \Rightarrow T_{\text{total}} = 3.136 + 34.048 \approx \mathbf{37.18\text{ ms}}; \text{ với Implicit Header } H=1 \Rightarrow \mathbf{34.6\text{ ms} < 35\text{ ms}}).$$

So với gói văn bản ASCII CSV (`~220 bytes`, Airtime $\approx 75\text{ ms}$), gói `UsvBinaryTelemetryV5` giảm **~60% kích thước tải** và giảm hơn **50% thời gian chiếm kênh RF**, tăng tần suất cập nhật thực tế lên tới **15–20 Hz** đồng thời xác thực toàn vẹn mật mã học trên từng gói tin.

---

## 5. Mô hình Toán học Cốt lõi

### 5.1. Phương trình Nernst & Nội suy Lagrange 3 điểm Hiệu chuẩn Điện cực pH

Điện thế điện cực thủy tinh phụ thuộc nhiệt độ tuyệt đối $T_K = T_C + 273.15$ theo phương trình Nernst:

$$E(T_K) = E_0 - \frac{2.3026 \, R \, T_K}{F} \left(\text{pH} - \text{pH}_{\text{iso}}\right) = E_0 - S(T_K)\left(\text{pH} - 7.00\right)$$

Trong đó hằng số độ dốc lý thuyết ở $25^\circ\text{C}$ ($298.15\text{ K}$) là $S_{\text{ideal}}(298.15) = 59.16\text{ mV/pH}$. Khi hiệu chuẩn 3 điểm chuẩn $(V_1, \text{pH}_1) \approx 4.01$, $(V_2, \text{pH}_2) \approx 6.86$, $(V_3, \text{pH}_3) \approx 9.18$, giá trị $\text{pH}$ bù phi tuyến tính nội suy theo đa thức Lagrange bậc 2 tại điện áp đo $V$:

$$\text{pH}(V) = \sum_{i=1}^{3} \text{pH}_i \prod_{\substack{j=1 \\ j \neq i}}^{3} \frac{V - V_j}{V_i - V_j}$$

Tỷ lệ sức khỏe điện cực (`phSlopePct`) được đánh giá từ độ dốc nhánh axit/kiềm so với độ dốc Nernst lý thuyết:

$$\text{Slope\%} = \frac{100}{S_{\text{ideal}}(T_K)} \cdot \left|\frac{V_1 - V_2}{\text{pH}_2 - \text{pH}_1}\right|$$

Cảnh báo lão hóa điện cực (`phDriftWarning`) kích hoạt khi $\text{Slope\%} < 75\%$ hoặc $> 120\%$ hoặc điện thế điểm $0$ ($\text{pH } 7$) lệch vượt ngưỡng cho phép.

### 5.2. Bộ lọc Bất thường Thủy văn Thích ứng Vận tốc (Velocity-Adaptive RTCA)

Để phân biệt nhiễu gai điện từ / va chạm bọt khí tức thời với biến động chất lượng nước thực tế khi phao đang di chuyển ở vận tốc $v$ (m/s), ngưỡng biến thiên tức thời $\Delta_{\text{inst}}(v)$ và ngưỡng tích lũy $\Delta_{\text{cum}}(v)$ được điều chỉnh theo tốc độ chạy:

$$\Delta_{\text{inst}}(v) = \Delta_{\text{inst},0} \cdot \left(1 + k_v \min(v, v_{\max})\right)$$

Tại mỗi chu kỳ mẫu $k$, mẫu $x_k$ chỉ được xác nhận bất thường (`rtca.confirmed = true`) khi thỏa mãn đồng thời $N_{\text{streak}}$ mẫu liên tiếp vượt ngưỡng tức thời hoặc độ lệch tích lũy so với nền trượt EMA $\bar{x}_k$ vượt $\Delta_{\text{cum}}$:

$$\left(|x_k - x_{k-1}| > \Delta_{\text{inst}}(v)\right) \;\lor\; \left(|x_k - \bar{x}_{k-1}| > \Delta_{\text{cum}}\right) \;\Longrightarrow\; \text{streak}_k = \text{streak}_{k-1} + 1$$

### 5.3. Động học Suy đoán Vị trí (Dead-Reckoning Kinematics)

Khi GNSS mất Fix trong vùng khuất sóng, vị trí ước lượng trên mặt phẳng tiếp tuyến cục bộ tại bước $\Delta t$ được cập nhật từ tốc độ ước tính $v$ (theo PWM động cơ sau hiệu chuẩn kéo) và góc hướng bù từ trường $\psi$ (MPU6050 Gyro + GY-271):

$$x_{k} = x_{k-1} + v_k \sin(\psi_k) \, \Delta t, \qquad y_{k} = y_{k-1} + v_k \cos(\psi_k) \, \Delta t$$

$$\phi_k = \phi_{k-1} + \frac{y_k - y_{k-1}}{R_\oplus} \cdot \frac{180}{\pi}, \qquad \lambda_k = \lambda_{k-1} + \frac{x_k - x_{k-1}}{R_\oplus \cos(\phi_{k-1} \cdot \pi / 180)} \cdot \frac{180}{\pi}$$

### 5.4. Bộ lọc Phân cực Số WebGL (Digital CPL Shader) & Ánh xạ Nhiệt FLIR Ironbow

Trên GPU WebGL fragment shader (`public/omni_vision_ai.js`), mỗi điểm ảnh $\mathbf{c} = (R, G, B) \in [0,1]^3$ được tính độ chói $Y$ và độ bão hòa $S$:

$$Y = 0.299 R + 0.587 G + 0.114 B, \qquad S = \frac{\max(R,G,B) - \min(R,G,B)}{\max(\max(R,G,B), 10^{-3})}$$

Ánh sáng phản xạ gương (sun glare) trên đỉnh sóng nước có đặc trưng **độ chói cao + độ bão hòa thấp**, nên mặt nạ chói được tính trơn bằng hàm `smoothstep`:

$$M_{\text{glare}} = \text{smoothstep}(0.66, 0.93, Y) \cdot \Big(1 - \text{smoothstep}(0.08, 0.36, S)\Big)$$

$$\mathbf{c}_{\text{CPL}} = \text{clamp}\Big(\big((\mathbf{c} - M_{\text{glare}} \cdot [0.34, 0.30, 0.23]^T) - 0.5\big) \times 1.28 + 0.5, \; 0, \; 1\Big)$$

Sau đó tăng bão hòa cục bộ $1.18\times$ quanh trục xám $Y_{\text{new}}$ để làm nổi bật vật thể chìm và nạn nhân dưới lớp phản xạ mặt nước. Lớp nhiệt IR chuẩn hóa $t = \text{clamp}\left(\frac{T - T_{\min}}{T_{\max} - T_{\min}}, 0, 1\right)$ được nội suy tuyến tính qua dải 6 điểm **Ironbow** (`Black → Purple → Red → Orange → Yellow → White`), và gắn tâm ngắm mục tiêu khi $T_{\text{hotspot}} \in [31.5, 42.0]^\circ\text{C}$.

### 5.5. Công thức Chỉ số KPI Thống kê Đánh giá Khoa học

Cho tập $N$ cặp giá trị đo của Phao $y_i$ và thiết bị chuẩn đối chứng $\hat{y}_i$:

$$\mu = \frac{1}{N}\sum_{i=1}^N e_i, \qquad \sigma = \sqrt{\frac{1}{N-1}\sum_{i=1}^N (e_i - \mu)^2}, \qquad \text{RMSE} = \sqrt{\frac{1}{N}\sum_{i=1}^N (y_i - \hat{y}_i)^2}$$

$$R^2 = 1 - \frac{\sum_{i=1}^N (y_i - \hat{y}_i)^2}{\sum_{i=1}^N (\hat{y}_i - \bar{\hat{y}})^2}$$

---

## 6. Thiết kế 6 Thực nghiệm Hiện trường Chuẩn KHKT (`TN1` → `TN6`)

> **Nguyên tắc trung thực khoa học:** Các bảng dưới đây cung cấp **quy trình đo, thiết lập phần cứng sẵn có (không cần bổ sung linh kiện mới), và bảng mẫu ghi chép số liệu thực nghiệm** để nhóm nghiên cứu thu thập tại hồ/sông thực tế và bảo vệ trước Hội đồng KHKT. Không sử dụng số liệu giả định thay thế kết quả đo thực tế.

### Thực nghiệm 1 (`TN1`): Kiểm chứng Độ chính xác Cảm biến Thủy văn 3 Tầng & Bù nhiệt Nernst-Lagrange
- **Mục tiêu:** Đánh giá sai số ($\text{RMSE}, R^2$) của 4 thông số (`pH`, `TDS/EC`, `NTU`, `Temp`) khi hiệu chuẩn 3 điểm (pH 4.01 / 6.86 / 9.18) và độ lặp lại cơ khí của tời 3 tầng (`0.3 m / 1.0 m / 1.8 m`) kèm cơ chế nhấc bùn `CT1`.
- **Cấu hình phần cứng sẵn có:** Phao USV-01 (ESP32-S3 + đầu dò pH, TDS, NTU, DS18B20 + Tời MG996R + CT1/CT2), dung dịch đệm chuẩn pH, bút/máy đo chuẩn cầm tay đối chứng, Trạm bờ GCS chạy `gcs_web_server.py`.
- **Quy trình từng bước:**
  1. Bật `RAW_RTCA:1` trên cổng Serial USB để ghi chuỗi thô và giá trị lọc Kalman + Lagrange.
  2. Hiệu chuẩn pH 3 điểm chuẩn (4.01, 6.86, 9.18) ở nhiệt độ phòng/hiện trường; ghi nhận `phSlopePct`.
  3. Thả phao tại 3 điểm nước khác nhau (nước sạch, nước đục, khu vực đáy bùn); kích hoạt lệnh `CMD 3` (Auto 3 tầng) lặp lại `N = 10` chu kỳ tại mỗi điểm.
  4. Đo song song bằng máy đối chứng tại cùng độ sâu `0.3 m`, `1.0 m`, `1.8 m`; xuất dữ liệu qua nút **📊 Xuất CSV Phân Tầng** (`/api/export/stratified_csv`).
- **Bảng mẫu ghi nhận số liệu `TN1`:**

| Điểm đo & Tầng | Thiết bị đối chứng ($\hat{y}$) | Phao USV-01 ($y$) | Sai lệch $e = y - \hat{y}$ | Độ sâu thực đo (`CT1`/`CT2`) | Ghi chú `phSlopePct` & RTCA |
| :--- | :---: | :---: | :---: | :---: | :--- |
| Điểm 1 — 0.3 m | | | | | |
| Điểm 1 — 1.0 m | | | | | |
| Điểm 1 — 1.8 m | | | | | |
| **Tổng hợp KPI** | **$\mu = \dots$** | **Median $= \dots$** | **$\sigma = \dots$** | **$\text{RMSE} = \dots$** | **$R^2 = \dots$** |

---

### Thực nghiệm 2 (`TN2`): Đánh giá Hiệu năng Truyền thông Tri-Link Handover & Gói Nhị phân 86B (`CMD 41`)
- **Mục tiêu:** Đo tỷ lệ nhận gói thành công (PDR%), độ trễ hai chiều (RTT), tốc độ cập nhật (Hz), và thời gian chuyển mạch tự động khi mất kết nối giữa `WIFI_20HZ` ↔ `LORA_RF` ↔ `SIM4G_LTE`.
- **Cấu hình phần cứng sẵn có:** Phao USV-01 (Wi-Fi AP/STA + LoRa Ra-02 433 MHz 20 dBm + SIM A7680C), Trạm bờ GCS + Laptop chạy `/diag` và `/cockpit`.
- **Quy trình từng bước:**
  1. Cho phao chạy ở cự ly gần (`< 25 m`) ở chế độ Tri-Link Auto (`trilink=0`), ghi nhận tần số gói `WIFI_20HZ` trên `/cockpit`.
  2. Di chuyển phao ra xa (`50 m`, `150 m`, `300 m`, `500 m`) để vượt vùng phủ Wi-Fi; ghi lại thời điểm `ho_cnt` (Handover Count) tăng trên `/api/diag` khi tự chuyển sang `LORA_RF`.
  3. Tại cự ly `300 m`, chuyển đổi giữa chế độ CSV (`bin_mode=0`) và **Binary 86B (`bin_mode=2`, `CMD 41`)**; kiểm tra xác thực `HMAC-32 + CRC-8` và tỷ lệ gói lỗi.
  4. Thử nghiệm rút nóng module LoRa hoặc che chắn anten để kiểm chứng thời gian phục hồi **Hot-Plug LoRa** và chuyển dự phòng sang `SIM4G_LTE`.
- **Bảng mẫu ghi nhận số liệu `TN2`:**

| Chế độ / Cự ly | Kênh hoạt động | Tần số thực tế (Hz) | PDR (%) | Độ trễ RTT (ms) | Thời gian Handover (ms) | Lỗi `rfAuthFailCount` |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| `< 25 m` (Wi-Fi Direct) | `WIFI_20HZ` | | | | — | |
| `150 m` (LoRa CSV ~220B) | `LORA_RF` | | | | | |
| `300 m` (LoRa Binary 86B) | `LORA_RF` | | | | | |
| Che chắn RF → 4G LTE | `SIM4G_LTE` | | | | | |

---

### Thực nghiệm 3 (`TN3`): Khảo sát Lưới Đa giác Xoay & Giữ vị trí Neo ảo DP dưới Tác động Dòng chảy/Gió
- **Mục tiêu:** Đánh giá độ lệch quỹ đạo (Cross-Track Error — XTE) khi chạy lưới Lawnmower xoay theo góc dòng chảy/gió (`UsvCore.generatePolygonLawnmower`), bán kính trôi dạt ở chế độ Neo ảo DP, và khả năng gỡ rác chân vịt (`CMD 40`).
- **Cấu hình phần cứng sẵn có:** Phao Trimaran 2 động cơ L298N + GPS NEO-6M + La bàn GY-271 (đã hiệu chuẩn 360°), GCS Web Map (`public/index.html`).
- **Quy trình từng bước:**
  1. Trên bản đồ `index.html`, bật **📐 Vẽ vùng quét**, vẽ đa giác diện tích `40 m × 40 m`, nhập **🌬️ Góc quét °** trùng hướng gió/dòng chảy đo được, bấm **⚡ Tạo & Nạp Lưới**.
  2. Ghi lại tệp GPX/CSV quỹ đạo thực tế (`/api/export/gpx`, `/api/export/csv`) và tính khoảng cách lệch trung bình so với đường thẳng lý tưởng giữa các waypoint.
  3. Bật chế độ **Virtual Anchor DP** trong `180 s` dưới sóng/gió tự nhiên; tính bán kính giữ vị trí P95.
  4. Mô phỏng rong rêu quấn chân vịt (bằng bó sợi nylon mềm an toàn) và kích hoạt **🪵 Đảo chiều gỡ rác (`CMD 40`)**, đo dòng `PIN_ACS712` trước và sau khi gỡ.
- **Bảng mẫu ghi nhận số liệu `TN3`:**

| Bài kiểm tra | Thông số mục tiêu | $\mu$ (Trung bình) | Median | $\sigma$ | P95 / Đạt chuẩn |
| :--- | :--- | :---: | :---: | :---: | :---: |
| Quỹ đạo Lawnmower (XTE) | Sai số lệch làn (m) | | | | |
| Neo ảo DP (`180 s`) | Khoảng cách trôi khỏi tâm (m) | | | | |
| Gỡ rác chân vịt (`CMD 40`) | Dòng tải ACS712 trước/sau (A) | | | | |

---

### Thực nghiệm 4 (`TN4`): Hiệu quả Bộ lọc Phân cực Số WebGL CPL & Camera Nhiệt IR trong Nhận diện SAR
- **Mục tiêu:** Chứng minh định lượng mức cải thiện tỷ lệ nhận diện người/vật thể khi mặt nước bị chói nắng nhờ **WebGL Digital Polarizer (CPL)** và độ nhạy phát hiện nạn nhân bằng **FLIR Ironbow Thermal IR** (`31.5–42.0 °C`) + còi SAR hai âm sắc.
- **Cấu hình phần cứng sẵn có:** AI-Thinker ESP32-CAM (`OmniVisionAI`), nguồn sáng chói/nắng mặt nước ngoài trời, hình nộm hoặc tình nguyện viên mặc áo phao trong vùng nước nông an toàn.
- **Quy trình từng bước:**
  1. Đặt mục tiêu áo phao ở các cự ly `5 m`, `10 m`, `15 m` dưới điều kiện ánh sáng phản xạ mặt nước mạnh (`glarePct > 15%`).
  2. Ghi nhận độ tin cậy (`conf%`), `sarConfirmStreak`, và độ trễ End-to-End (`latencyStats.e2e_p95_ms`) khi **TẮT CPL** so với khi **BẬT `🕶️ Lọc Phân Cực CPL`** trong `60 s` mỗi chế độ.
  3. Kích hoạt **🌡️ Cam Nhiệt IR** và **🔊 Còi SAR**, kiểm tra ngưỡng phát hiện hotspot `31.5–42.0 °C` và thời gian từ khi khung hình tới cho tới khi còi báo động kích hoạt.
- **Bảng mẫu ghi nhận số liệu `TN4`:**

| Cự ly & Điều kiện | Tỷ lệ phát hiện (CPL TẮT) | Tỷ lệ phát hiện (CPL BẬT) | `glarePct` trước/sau | Độ trễ E2E P95 (ms) | Tốc độ kích hoạt Còi SAR (ms) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| `5 m` — Nắng gắt phản xạ | | | | | |
| `10 m` — Sóng lăn tăn | | | | | |
| `15 m` — Ánh sáng yếu / Chói | | | | | |

---

### Thực nghiệm 5 (`TN5`): Độ ổn định Tư thế Roll/Pitch Trimaran & Chuỗi An toàn Chống lật / Rò nước
- **Mục tiêu:** Đánh giá độ ổn định ngang/dọc (`Roll`, `Pitch`) của khung vỏ Trimaran khi quay vòng gấp và khi hạ lồng tời sâu `1.8 m`; kiểm chứng thời gian phản ứng của phanh E-STOP, cảnh báo rò nước và bảo vệ pin đa tầng.
- **Cấu hình phần cứng sẵn có:** Phao Trimaran hoàn chỉnh, MPU6050, màn hình **3D WebGL (`water_map_3d.html`)** theo dõi trực quan đồng thời góc Roll/Pitch, độ sâu cáp tời và bánh lái.
- **Quy trình từng bước:**
  1. Cho phao chạy thẳng tốc độ CRUISE (`75%`) và bẻ lái vi sai gấp 90° liên tục 5 lần; trích xuất biên độ cực đại `|Roll|` và `|Pitch|` từ CSV telemetry.
  2. Đứng yên tại chỗ, thả tời từ `0.0 m` xuống `1.8 m` và thu về `0.0 m`; đo độ lệch `Roll/Pitch` do mô-men treo lồng cảm biến.
  3. Thử nghiệm ngắt mạch công tắc/chạm ẩm giả lập cảm biến rò nước (nếu gắn) và bấm **🛑 E-STOP** trên `cockpit.html` / tay cầm Gamepad (nút `Y`); đo tổng thời gian từ lúc nhấn nút tới lúc PWM 2 động cơ về `0`.
- **Bảng mẫu ghi nhận số liệu `TN5`:**

| Kịch bản động lực học | $\max |\text{Roll}|$ (°) | $\max |\text{Pitch}|$ (°) | $\sigma_{\text{Roll}}$ (°) | Thời gian đáp ứng E-STOP (ms) | Ghi chú 3D Trimaran |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| Chạy thẳng 75% PWM | | | | — | |
| Bẻ lái vi sai gắt 90° | | | | — | |
| Thả/Thu tời `0 ↔ 1.8 m` | | | | — | |
| Kích hoạt E-STOP từ xa | — | — | — | | |

---

### Thực nghiệm 6 (`TN6`): Xác thực Bảo mật Gói lệnh HMAC-32 + Anti-Replay & Hoạt động Web Offline/PWA
- **Mục tiêu:** Chứng minh hệ thống chống giả mạo và chống phát lại (Replay Attack) trên kênh điều khiển không dây bằng chữ ký số **HMAC-SHA256-32 + Keyed CRC-8** chạy thuần JavaScript trên HTTP cục bộ (`http://192.168.4.1`), đồng thời kiểm chứng khả năng vận hành ngoại tuyến qua Service Worker (`aqua-sentinel-v7`).
- **Cấu hình phần cứng sẵn có:** Phao USV-01 + Trạm bờ GCS + Trình duyệt mở `/`, `/cockpit`, `/3d` ở chế độ không có Internet (kết nối trực tiếp AP `ChemStation-AI-GCS`).
- **Quy trình từng bước:**
  1. Gửi 20 lệnh chuẩn qua bảng điều khiển HMAC-32 (`CMD:0,90,40`, `CMD:0,90,16`, `CMD:2,90,41`); kiểm tra khớp 100% giữa mã `~seq:8HEX*CRC8` sinh bởi `UsvCore.signCommandHmac32` và hàm `chemVerifyAndStripRfPacket()` trên ESP32-S3.
  2. Chủ động phát lại (Replay) một gói lệnh có `seq <= lastValidSeq` hoặc sửa 1 bit payload / sai khóa `CHEM_HMAC_KEY`; kiểm tra bộ đếm `rfAuthFailCount` tăng và phao từ chối thực thi 100%.
  3. Ngắt toàn bộ kết nối Internet trên máy tính/điện thoại, tải lại `/` và `/cockpit` để xác nhận Service Worker `aqua-sentinel-v7` phục vụ giao diện, bản đồ, WebGL 3D, WebGL CPL và xuất **PDF Brief / Stratified CSV** hoạt động bình thường.
- **Bảng mẫu ghi nhận số liệu `TN6`:**

| Kịch bản kiểm thử | Số gói thử ($N$) | Số gói được chấp nhận | Số gói bị chặn | `rfAuthFailCount` | Kết luận bảo mật / Offline |
| :--- | :---: | :---: | :---: | :---: | :--- |
| Lệnh hợp lệ ký HMAC-32 (`seq` tăng) | 20 | | | | |
| Tấn công phát lại (`seq` cũ) | 20 | | | | |
| Giả mạo sửa 1 byte / sai `CHEM_HMAC_KEY` | 20 | | | | |
| Tải lại PWA Dashboard không có Internet | 5 | — | — | — | |

---

## 7. Hướng dẫn Trình bày & Chứng minh Khoa học trước Hội đồng KHKT

1. **Tách bạch tuyệt đối Dữ liệu Thực vs Mô phỏng:** Mọi đồ thị bảo vệ cần xuất trực tiếp từ CSV phân tầng thực tế (`/api/export/stratified_csv`), có nhãn thời gian thực và cờ phân biệt nếu có thử nghiệm mô phỏng (Digital Twin).
2. **Báo cáo cả Độ phân tán & Khoảng tin cậy:** Không chỉ nêu giá trị trung bình $\mu$; cần trình bày đầy đủ Median, độ lệch chuẩn $\sigma$, và $\text{RMSE} / R^2$ đối với thiết bị chuẩn thương mại ở `TN1`.
3. **Minh chứng tính sẵn sàng Offline tại hiện trường:** Trình diễn trực tiếp việc ký lệnh **HMAC-32 thuần JS** và **WebGL CPL Shader** trên địa chỉ mạng nội bộ `http://192.168.4.1` mà không phụ thuộc bất kỳ thư viện CDN hay Internet nào.
