# ChemStation AI v5.0-SOLAR-SONAR-PRO — Hệ thống Phao quan trắc nước tự hành (USV) & Trạm bờ (GCS)

Firmware ESP32-S3 (phao) + ESP32 (trạm bờ) cho đề tài KHKT: đo pH / TDS / EC / NTU / DO / nhiệt độ,
điều khiển L298N/BTS7960 bằng joystick, tự đo 3 tầng nước, tránh vật cản 3× Sonar/ToF, giám sát Solar/Boost INA219, tự hành về Home GPS, và đẩy dữ liệu lên
Google Sheets qua Wi-Fi hoặc SIM 4G.

> **Nguyên tắc dữ liệu:** Không bao giờ báo giá trị ảo. Linh kiện chưa cắm → hiển thị
> `CHUA CAM` / `THIEU` / `0`, không dùng giá trị mặc định giả (7.0 pH, 28 °C, 10.9574°…).

---

## 1. Tính năng chính

| Nhóm | Tính năng |
|---|---|
| Đo nước | pH (PH-4502C), TDS, EC, độ đục NTU, DO ước lượng, nhiệt độ DS18B20, chỉ số VN-WQI |
| Điện | Đo pin chính xác theo từng cell (tự nhận diện 1S/2S/3S), dòng ACS712, công suất W, điện năng Wh |
| Cơ khí | L298N + joystick vô cấp, 7 công tắc, servo bánh lái, servo tời MG996R, chống kẹt chân vịt, chống đứt cáp |
| Tự động | Auto đo 3 tầng (0.3 m – 1.0 m – 1.8 m), nhích tời `INCH_DOWN`/`INCH_UP` 10 cm, sục rửa đầu dò 30 s (`CLEAN_SENSOR`), bơm lấy mẫu 20 s (`TAKE_SAMPLE`), tránh vật cản 3× HC-SR04/VL53L0X |
| Autopilot | PID giữ hướng la bàn, Neo Ảo `VIRTUAL_ANCHOR` (Dynamic Positioning 0.5–10 m), `GOTO_HOME` FSM 6 bước theo GPS (Median-3 + EMA + HDOP), `STOP_ALL`, `SET_HEADING` |
| GPS & IMU | NEO-6M (vệ tinh, tốc độ, độ cao, HDOP, khoảng cách Home) + MPU6050 & La bàn GY-271 (Hiệu chuẩn Hard-Iron/Soft-Iron 3D) |
| Liên lạc | LoRa Ra-02 433 MHz (CRC-8 có khóa, RSSI & SNR, gói 45 trường < 250 B, chu kỳ cấu hình 500–5000 ms), dự phòng 4G SSL/TLS (`AT+HTTPSSL=1`), RTH sau 25 s mất sóng |
| Bản đồ 3D | Không gian 3D WebGL (`/3d`) hiển thị trực tiếp cột nước 3 tầng, địa hình lòng hồ, thanh trượt lịch sử (`Time Slider /api/history`), bản đồ vệ tinh (`/map`), bản đồ 3D LiDAR SLAM & Ô nhiễm (`/lidar3d`), tách biệt hoàn toàn chế độ Demo |
| Bảo mật & Cloud | Xác thực Quản trị (`X-GCS-Token` / `/api/login`), OTA kiểm tra Magic Byte `0xE9` + MD5 + Rollback, xoay vòng tự động `gsheets_offline.csv` (5 MB) & `gsheets_bridge.log` (2 MB), hàng đợi Retry bền vững `gsheets_retry_queue.json`, AI cố vấn thủy văn |
| Chẩn đoán & AI | Bitmask **16 linh kiện** (`HW_TOTAL_COMPONENTS = 16`, gồm DHT11 & LiDAR 360°), ADS1115 16-bit (`0x48`), phát hiện ADC vượt dải & mV thô 5 kênh, nhiệt độ chip S3/GCS, Free Heap S3, Edge Vision AI (`/ai`, `/tft565`) |

---

## 2. Cấu trúc thư mục

```
.
├─ include/usv_common.h            # Giao thức 45 trường, LoRa SF7/500kHz Turbo mặc định (5 cấp 500kHz–SF10), QCVN 08:2023, RTCA, CRC-8
├─ src/usv_buoy/                   # Firmware Phao ESP32-S3 (mô-đun hóa: config_pins, sensors_water, winch_ctrl, nav_pid, comms_lora_4g, failsafe_power, usv_globals, main)
├─ src/ground_station/             # Firmware Trạm bờ ESP32 + TFT (gcs_config, gcs_globals, gcs_comms, gcs_ui_tft, gcs_web, web_3d_map.h, web_vision_js.h, main)
├─ src/esp32_cam/main.cpp          # Firmware Camera AI-Thinker OV2640 (anti-FB-OVF, anti-brownout, /stream :81)
├─ public/                         # Nguồn chuẩn duy nhất (Single Source of Truth) cho Web Dashboard, Map 3D WebGL & OmniVision AI
├─ tests/test_all_suite.py         # Bộ kiểm thử tự động unittest (CRC-8, USV/PRF, QCVN A/B/C/D, Coulomb, RTCA, Lawnmower Grid, Public SSOT)
├─ docs/                           # Sơ đồ nối dây (SO_DO_DAY.md) & BOM chuẩn (Danh_Sach_Linh_Kien_USV_Chemstations.xlsx)
├─ archive/robot_orc/              # Lưu trữ tách biệt mã nguồn dự án Robot ORC
├─ data/ & logs/                   # CSV offline & log xoay vòng (không đóng gói vào Git)
├─ platformio.ini                  # 3 môi trường build: esp32-s3-devkitc-1, esp32dev_gcs, esp32cam
├─ google_sheets_script.gs         # Google Apps Script (Web App + Discord Webhook + cảnh báo QCVN)
├─ gcs_web_server.py               # Máy chủ & cầu nối PC Serial -> Web Dashboard (public/) -> Google Sheets
└─ README.md
```

---

## 3. Sơ đồ chân

### 3.1 Phao — ESP32-S3-WROOM-1

| Chức năng | GPIO | Ghi chú |
|---|---|---|
| Pin 3S (cầu 33k/10k) | 3 | ADC1 |
| TDS | 4 | ADC1 |
| Độ đục NTU | 5 | ADC1 (AO) |
| DS18B20 | 6 | 1-Wire, trở 4.7k lên 3.3 V |
| pH | 7 | ADC1 (Po) |
| ACS712 | 8 | ADC1 |
| I2C SDA / SCL | 1 / 2 | MPU6050 `0x68`, GY-271 `0x0D`, **ADS1115 16-bit `0x48`**, VL53L0X `0x29`, INA219 Solar/Boost `0x40`/`0x41`, *(tùy chọn MS5837 `0x76`, AS5600 `0x36`)* |
| Siêu âm JSN / HC-SR04 #2 | 35 / 36, 44 | Dùng chung `TRIG=35`; JSN-SR04T Trước `ECHO=36`, **HC-SR04 #2 Sau `ECHO=44`** qua cầu phân áp 10k/20k |
| Radar LiDAR 360° YDS2MD-3-1 | 37 / 47 | **UART0 RX=37** (115200/230400 baud), **PWM Motor=47** (`CMD:*,90,42` & `POST /api/lidar_pwm`) |
| DHT11 Không khí / Khoang | 48 | Cảm biến nhiệt ẩm không khí & cảnh báo ngưng tụ khoang (`GPIO 48`) |
| CT1 chống chùng bùn | 38 | NO → GND |
| CT2 Home | 39 | NO → GND |
| LoRa NSS / SCK / MISO / MOSI | 15 / 11 / 13 / 14 | Ra-02 433 MHz |
| LoRa RST / DIO0 | 21 / -1 | Đọc IRQ qua SPI, nhường GPIO 47 cho LiDAR PWM |
| Servo tời | 9 | MG996R 360° |
| Servo bánh lái | 10 | MG90S |
| CO2 Solenoid / Còi cứu hộ | 45 / 46 | Có thể dời sang 43 / 44 với `-D USE_SAFE_ALT_PINOUT` (tránh USB 19/20) |
| L298N ENA / IN1 / IN2 | 16 / 40 / 12 | PWM LEDC ch 4 |
| SIM4G TX2 / RX2 | 41 / 42 | Chéo TX↔RX với module |
| GPS TX1 / RX1 | 17 / 18 | Chéo với NEO-6M |

> **Ghi chú Solar/Boost ADC:** Nếu bật `-D ENABLE_SOLAR_BOOST_ADC`, bắt buộc khai báo `PIN_SOLAR_ADC` và `PIN_BOOST_ADC` sang chân ADC trống khác `GPIO 1/2` (firmware có `#error` bảo vệ bus I2C).

### 3.2 Trạm bờ — ESP32 DevKit + TFT 240×320 (ILI9342)

| Chức năng | GPIO | Ghi chú |
|---|---|---|
| TFT CS / DC / RST | 5 / 2 / 4 | |
| TFT MOSI / MISO / SCLK | 23 / 19 / 18 | VSPI chung |
| LoRa NSS / RST / DIO0 | 15 / 16 / 17 | |
| Joystick 1 VRY / VRX / SW | 34 / 35 / **27** (hoặc 39) | Chế độ mặc định `GCS_COMPACT_4BTN_MODE`: **JOY1_SW = GPIO 27** (nhấn nút Joystick); bản cũ dùng `GPIO 39` (cần trở kéo ngoài 10kΩ) |
| Joystick 2 VRY (tời) | 36 | `VP` |
| 4 Nút cứng (`GCS_COMPACT_4BTN_MODE`) | **32, 33, 25, 26** | `BTN1..4` = GPIO `32, 33, 25, 26` (`INPUT_PULLUP`) điều hướng **8 trang TFT & 24 mục Menu**; bản đầy đủ dùng SW1..SW7 `32, 33, 25, 26, 27, 14, 13` |
| BTN1 / BTN2 / BTN3 / BTN4 (Legacy) | 0 / 12 / 21 / 22 | `BTN3/BTN4` chỉ hoạt động khi `USE_GCS_LOCAL_SIM4G == 0` |
| SIM4G RX2 / TX2 *(Tùy chọn)* | 21 / 22 | Chỉ dùng khi đặt `USE_GCS_LOCAL_SIM4G == 1` |

---

## 4. Build & nạp firmware

Yêu cầu: [PlatformIO](https://platformio.org/) (VS Code extension hoặc CLI).

```bash
# Phao ESP32-S3
pio run -e esp32-s3-devkitc-1
pio run -e esp32-s3-devkitc-1 -t upload

# Trạm bờ ESP32
pio run -e esp32dev_gcs
pio run -e esp32dev_gcs -t upload

# Camera AI-Thinker ESP32-CAM (OV2640)
pio run -e esp32cam
pio run -e esp32cam -t upload
```

> **Quan trọng (trạm bờ):** `platformio.ini` dùng `board_build.partitions = min_spiffs.csv`
> để có 2 slot OTA (1.875 MB/slot). Lần đầu sau khi đổi bảng phân vùng phải nạp qua USB;
> các lần sau có thể nạp OTA tại `http://192.168.4.1/update`.

Cổng nạp mặc định: phao `COM13`, trạm bờ `COM11` — sửa `upload_port` trong `platformio.ini`
hoặc dùng `pio run -e ... -t upload --upload-port COMx`.

---

## 5. Trạm bờ: Wi-Fi, Web Dashboard, OTA

Sau khi khởi động, trạm bờ phát Access Point:

- SSID: `ChemStation-AI-GCS`
- Mật khẩu: `12345678`
- Địa chỉ: `http://192.168.4.1` hoặc `http://chemstation.local` (mDNS)

### 5.1 Cấu hình

Vào mục **Đồng Bộ Google Sheets & Cấu Hình Trạm Bờ** trên dashboard:

- **Google Apps Script URL**: dán URL `/exec` sau khi deploy (mục 6).
- **Wi-Fi STA**: SSID/mật khẩu Wi-Fi nhà hoặc hotspot điện thoại. Trạm bờ chạy
  AP+STA song song; mất STA sẽ tự kết nối lại mỗi 15 s.
- Cấu hình được lưu vào NVS (`chem_gcs`), giữ nguyên sau khi reboot.
- Nút **SYNC URL XUỐNG PHAO** gửi URL mới xuống phao qua LoRa (`GURL:`), phao lưu NVS.

### 5.2 Nút điều khiển từ xa

| Nút | Lệnh LoRa | Chức năng |
|---|---|---|
| LƯU HOME GPS | `CMD:0,90,6` | Lưu vị trí neo hiện tại (chỉ khi GPS fix) |
| TỰ VỀ HOME | `CMD:0,90,10` | Autopilot GPS quay về Home |
| DỪNG TẤT CẢ | `CMD:0,90,11` | Dừng động cơ, tời, autopilot, auto 3 tầng |
| GIỮ HƯỚNG BẬT/TẮT | `4` / `5` | PID khóa hướng la bàn |
| ĐẶT HƯỚNG | `CMD:<0..359>,90,12` | Đặt hướng mục tiêu |
| BÁO CÁO NGAY | `CMD:0,90,13` | Phao gửi telemetry ngay |
| PUSH TELE / PUSH 3 TẦNG | HTTP | Đẩy thủ công lên Google Sheets |

### 5.3 OTA

Mở `http://192.168.4.1/update`, chọn `firmware.bin` (trong `.pio/build/esp32dev_gcs/`),
bấm **BẮT ĐẦU NẠP**. Không tắt nguồn trong lúc nạp.

### 5.4 Web API

| Endpoint | Method | Mô tả |
|---|---|---|
| `/api/telemetry` | GET | JSON đầy đủ (telemetry + GPS + cloud + system) |
| `/api/cmd?m=&r=&w=` | GET | Điều khiển L298N (m: -255..255, r: 45..135, w: 0..36) |
| `/api/cmd?siren=<0..99>` / `find_buoy=1` | GET | Kích hoạt còi FSM (`1`=Tìm phao, `2`=SOS, `6`=Bíp OK, `7`=Hú 60s, `8`=Đèn/còi đêm, `9`=Hoàn tất NV, `10`=Ô nhiễm QCVN D, `11`=Mất sóng, `98`=Im Auto, `99`=Bật âm) |
| `/api/cmd?lora_pwr=<10..20>` / `lora_prof=<0..4>` | GET | Chỉnh công suất LoRa PA_BOOST (`10..20 dBm`) & hồ sơ tốc độ (`0`=SF7/500kHz Turbo mặc định, `1`=SF7/250kHz, `2`=SF8/125kHz, `3`=SF9, `4`=SF10) |
| `/api/cmd?mag_mount=<0..12>` / `mag_north=1` / `mag_spin=1` | GET | Chọn góc đặt la bàn dọc/ngang (`10`=đảo cực ±180°), chuẩn Bắc 0° & quét xoay 360° |
| `/api/survey_grid` | POST | Nạp danh sách tọa độ lưới Lawnmower (`WP_CLEAR`, `WP_ADD`, `WP_START`) |
| `/api/cmd?wp_abort=1` | GET | Hủy nhiệm vụ khảo sát lưới Lawnmower Grid hiện tại |
| `/api/vision_report` & `/api/sar_victim` | GET/POST | Báo cáo vật thể AI 4 miền & phát tín hiệu cứu hộ nạn nhân SAR |
| `/api/cam_upload` & `/api/cam/latest.jpg` | POST/GET | ESP32-CAM đẩy khung hình JPEG + Edge Vision AI (`/ai`, `/tft565`) lên GCS & trả khung hình mới nhất |
| `/api/cam_control` | POST | Proxy điều khiển ESP32-CAM (`led`, `auto_flash`, `underwater`, `speed_preset`, `ai_snap`) có xác thực `X-GCS-Token` |
| `/api/lidar_pwm` | POST/GET | Điều chỉnh tốc độ quay động cơ Radar LiDAR 360° (`0..255`, mặc định `180`, gửi `CMD:*,90,42`, yêu cầu `X-GCS-Token` cho `POST`) |
| `/api/cmd?page=0..7` | GET | Đổi trang TFT (8 trang HUD) |
| `/api/cmd?gear=0..2` | GET | ECO / CRUISE / TURBO |
| `/api/cmd?caljoy=1` | GET | Hiệu chuẩn tâm joystick |
| `/api/cmd?cbat=<V>` | GET | Hiệu chuẩn pin từ xa |
| `/api/cmd?tare=1` | GET | Tare góc MPU6050 |
| `/api/cmd?home=1` | GET | Lưu Home GPS |
| `/api/cmd?goto=1` | GET | Tự về Home |
| `/api/cmd?stopall=1` | GET | Dừng tất cả |
| `/api/cmd?hdg_on=1` / `hdg_off=1` | GET | Bật/tắt giữ hướng |
| `/api/cmd?hdg=<0..359>` | GET | Đặt hướng mục tiêu |
| `/api/cmd?report=1` | GET | Yêu cầu phao báo trạng thái |
| `/api/cmd?clean=1` / `sample=1` | GET | Sục rửa đầu dò 30 s / bơm lấy mẫu 20 s |
| `/api/cmd?winch_down=1` / `winch_stop=1` / `winch_home=1` | GET | Hạ tời / dừng tời (không ngắt động cơ đẩy) / thu tời |
| `/api/cmd?cal_ph=<400\|700\|...>` | GET | Hiệu chuẩn pH 2 điểm |
| `/api/cmd?tx_int=<500..5000>` | GET | Đặt chu kỳ phát LoRa & timeout Trạm bờ |
| `/api/cmd?push=tele` / `push=profile` | GET | Đẩy Google Sheets |
| `/api/cmd?sync=1` | GET | Đồng bộ URL xuống phao |
| `/api/history` | GET | Mảng lịch sử đầy đủ (`labels`, `ph`, `do`, `tds`, `ntu`, `temp`, `wqi`, `depth`, `lat`, `lng`) |
| `/api/config` | GET/POST | Đọc/lưu URL + Wi-Fi STA (form-urlencoded) |
| `/api/reboot` | GET | Khởi động lại |
| `/api/factory_reset` | GET | Xóa NVS cấu hình trạm bờ |
| `/update` | GET/POST | Trang và endpoint OTA |

Ví dụ:

```bash
curl "http://192.168.4.1/api/cmd?m=200&r=60&w=0"
curl -X POST "http://192.168.4.1/api/config" \
     -d "url=https://script.google.com/macros/s/XXXX/exec&ssid=Nha&pass=12345678"
```

---

## 6. Google Sheets (Apps Script)

1. Tạo Google Sheets mới → **Tiện ích mở rộng → Apps Script**.
2. Dán toàn bộ `google_sheets_script.gs` → **Lưu**.
3. **Triển khai → Tạo mục triển khai mới → Ứng dụng web**:
   - Execute as: **Me**
   - Who has access: **Anyone**
4. Copy URL `/exec`, dán vào dashboard trạm bờ (hoặc `--url` của bridge).
5. (Tùy chọn) **Project Settings → Script properties**:
   - `ALARM_EMAIL` — email nhận cảnh báo.
   - `SPREADSHEET_ID` — chỉ cần khi script không gắn trực tiếp vào Sheet.
   - `ALARM_COOLDOWN_SEC` (mặc định 900), `DEDUPE_WINDOW_SEC` (mặc định 5).

Script tự tạo 2 sheet:

- `Telemetry_Realtime` — 30 cột: thời gian, seq, pH, DO, TDS, EC, NTU, nhiệt độ, độ sâu,
  công suất, dòng, áp pin, roll, pitch, heading, lat, lng, vệ tinh, tốc độ, độ cao,
  cách Home, hướng mục tiêu, flags2, RSSI, %HW, WQI, cảnh báo, QCVN, nguồn, FW.
- `Profile_3Tang` — 3 tầng × (pH, TDS, NTU, nhiệt, DO) + nguồn + FW.

Kiểm tra nhanh cấu hình: mở `<URL>/exec?mode=status` → JSON thống kê số dòng,
email cảnh báo đã cấu hình hay chưa.

> **Bảo mật:** URL `/exec` là “mật khẩu”. Ai có URL đều ghi được dữ liệu.
> Không chia sẻ công khai; có thể thu hồi bằng cách tạo deployment mới.

---

## 7. Cầu nối Python (Serial → Google Sheets)

Dùng khi trạm bờ cắm USB vào PC và muốn đẩy dữ liệu trực tiếp (không cần Wi-Fi/4G trên thiết bị).

```bash
pip install pyserial

python gsheets_live_bridge.py --list-ports
python gsheets_live_bridge.py --url "https://script.google.com/macros/s/XXXX/exec"
python gsheets_live_bridge.py --port COM11 --url "..." --interval 5 --verbose
python gsheets_live_bridge.py --url "..." --once
python gsheets_live_bridge.py --url "..." --print-only
```

Đặc điểm:

- Tự dò cổng ESP32 (CP210x / CH340 / CH9102 / USB-Serial), không hard-code COM.
- Không dùng `shell=True`; upload bằng HTTPS GET tới Apps Script.
- Kiểm tra CRC-8 có khóa (`*XX`) trước khi gửi.
- Tự mở lại cổng khi mất kết nối (backoff 1→30 s).
- Upload lỗi → ghi `gsheets_offline.csv` để không mất dữ liệu.
- Gói `PRF:` được đẩy vào sheet `Profile_3Tang`.
- Log ra màn hình + `gsheets_bridge.log`.

---

## 8. Giao thức LoRa

### 8.1 Telemetry `USV:` — 45 trường, phân cách dấu phẩy

```
USV:ph,tds,ntu,temp,amp,bat,roll,ct1,ct2,pitch,hdg,lat,lng,stage,alerts,seq,do,hw,wqi,mpuT,ec,depth,adcFault,s3ChipT,sats,gpsSpeed,gpsAlt,homeDist,flags2,targetHeading,distF,solV,bstV,solW,solAmp,pwrState,distL,distR,phMv,tdsMv,ntuMv,acsMv,batMv,s3HeapKb,boardFlags*XX
```

| # | Trường | Ý nghĩa |
|---|---|---|
| 1–6 | ph, tds, ntu, temp, amp, bat | Giá trị đo thực (0 nếu chưa cắm) |
| 7–10 | roll, ct1, ct2, pitch | IMU + công tắc hành trình |
| 11–13 | hdg, lat, lng | La bàn + GPS |
| 14–16 | stage, alerts, seq | Trạng thái auto, cờ cảnh báo, số gói |
| 17–19 | do, hw, wqi | DO ước lượng, bitmask **16 linh kiện**, VN-WQI |
| 20–23 | mpuT, ec, depth, adcFault | Nhiệt MPU, EC, độ sâu tời, ADC vượt dải |
| 24 | s3ChipT | Nhiệt chip ESP32-S3 |
| 25–28 | sats, gpsSpeed, gpsAlt, homeDist | GPS mở rộng |
| 29–30 | flags2, targetHeading | Cờ trạng thái 16-bit + hướng mục tiêu |
| 31–38 | distF, solV, bstV, solW, solAmp, pwrState, distL, distR | 3× Sonar/ToF (cm) & năng lượng Solar/Boost (INA219) |
| 39–45 | phMv, tdsMv, ntuMv, acsMv, batMv, s3HeapKb, boardFlags | Chẩn đoán điện áp mV thô 5 kênh, RAM ESP32-S3, cờ bo mạch (`OTA/ObsAvoid/SolarEco`) |

Trạm bờ vẫn đọc tương thích ngược được gói 24 / 30 / 38 trường của firmware cũ.

### 8.2 Bảng 3 tầng `PRF:` (15 trường kèm DO từng tầng)

```
PRF:ph1,tds1,ntu1,t1,do1;ph2,tds2,ntu2,t2,do2;ph3,tds3,ntu3,t3,do3*XX
```
*(Tương thích ngược cả gói 12 trường cũ không có `do1..do3` — Trạm bờ/Cloud tự ước lượng DO theo Henry).*

### 8.3 Lệnh điều khiển `CMD:m,r,w`

`m` = PWM động cơ (-255…255), `r` = góc bánh lái (45…135), `w` = mã lệnh `WinchCmdCode` (`0..30`):

| w | Lệnh |
|---|---|
| 0 | Dừng tời (`WINCH_CMD_STOP`) |
| 1 | Hạ tời (`WINCH_CMD_DOWN`) |
| 2 | Thu tời về Home (`WINCH_CMD_HOME`) |
| 3 | Auto đo 3 tầng (`WINCH_CMD_AUTO_3LVL`) |
| 4 / 5 | Bật / tắt giữ hướng PID (`HEADING_HOLD_ON/OFF`) |
| 6 | Lưu Home GPS (`SET_HOME_GPS`) |
| 7 | Dừng tời thủ công — không ngắt động cơ đẩy (`WINCH_STOP_MANUAL`) |
| 8 | Dừng khẩn cấp + thu lồng (`EMERGENCY_STOP`) |
| 9 | Tare MPU6050 (`TARE_IMU`) |
| 10 | Tự hành về Home GPS (`GOTO_HOME`) |
| 11 | Dừng toàn bộ (`STOP_ALL`) |
| 12 | Đặt hướng mục tiêu (`m` = 0…359) |
| 13 | Gửi báo cáo telemetry ngay (`REPORT_STATUS`) |
| 14 / 15 | Nhích tời xuống / lên 10 cm (`INCH_DOWN / INCH_UP`) |
| 16 / 17 | Bật / tắt Neo Ảo DP (`VIRTUAL_ANCHOR_ON/OFF`) |
| 18 / 19 | Bơm lấy mẫu 20 s (`TAKE_SAMPLE`) / sục rửa 30 s (`CLEAN_SENSOR`) |
| 20 | Hiệu chuẩn pH 2 điểm (`m` = pH × 100) |
| 21 / 22 | Đặt bán kính DP (`m` = dm, 5..100) / chu kỳ TX (`m` = 500..5000 ms) |
| 23 / 24 | Bật / tắt né vật cản Sonar (`OBSTACLE_AVOID_ON/OFF`) |
| 25 / 26 | Tắt còi hú khẩn cấp (`SIREN_OFF`) / Ping LoRa RTT (`LORA_PING`) |
| 27 / 28 | Khóa số cell Pin (`0..4`) / Solar Eco (`0/1`) |
| 29 / 30 | Bật / tắt Wi-Fi OTA từ xa (`WIFI_OTA_ON/OFF`) |
| 31 / 32 / 33 | Chọn góc đặt la bàn dọc (`0..4`, `10`=đảo cực) / Chuẩn Bắc 0° / Quét 360° tự bù sắt cứng & chiều CW/CCW |
| 34 / 35 / 36 | Phát còi kịch bản (`0..11`, `98/99`=Stealth) / Chỉnh công suất LoRa (`10..20 dBm`) / Hủy lưới (`WP_ABORT`) |
| 37 | Đổi hồ sơ LoRa 2 chiều (`0`=SF7/500kHz Turbo mặc định, `1`=SF7/250kHz, `2`=SF8/125kHz, `3`=SF9, `4`=SF10) |
| 40 / 41 | Đảo chiều chân vịt gỡ rác (`CMD:0,90,40`) / Bật-tắt Binary Mode 86B (`CMD:*,90,41`) |
| 42 | Chỉnh tốc độ motor Radar LiDAR 360° PWM `0..255` (`CMD:<pwm>,90,42`) |

Lệnh khác: `GURL:<url>` (đồng bộ URL), `CBAT:<volt>` (hiệu chuẩn pin).

### 8.4 CRC-8 có khóa

```c
uint8_t crc = 0xA7;
for each byte b: crc ^= b; 8 lần: crc = (crc & 0x80) ? (crc<<1)^0x31 : crc<<1;
```

Gói có dạng `<payload>*XX` (XX = hex). Sai CRC → bỏ gói, tăng `crcErrorCnt`.

### 8.5 Bitmask phần cứng (16 bit)

| Bit | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Linh kiện | DS18B20 | pH | TDS | NTU | ACS712 | Pin | MPU6050 | GY271 | LoRa | SIM4G | GPS | Sonar/ToF | Solar | Boost | DHT11 | LiDAR 360° |

### 8.6 `flags2` (16-bit)

`0x0001` RETURN_HOME · `0x0002` GPS_FIX · `0x0004` HOME_SAVED · `0x0008` SIM_ONLINE ·
`0x0010` AUTO_RUNNING · `0x0020` MUD_LATCHED · `0x0040` LOW_BAT_CRIT · `0x0080` CALIBRATED ·
`0x0100` VIRTUAL_ANCHOR · `0x0200` HEADING_HOLD · `0x0400` DEPTH_REAL_MS5837 · `0x0800` DEPTH_REAL_ENCODER ·
`0x1000` DEPTH_ESTIMATED · `0x2000` OBSTACLE_ALERT · `0x4000` SOLAR_CHARGING · `0x8000` BOOST_OK

---

## 9. Lệnh Serial chẩn đoán

### 9.1 Phao (115200 baud, USB CDC)

| Lệnh | Chức năng |
|---|---|
| `STATUS` | In báo cáo đầy đủ (pin, nước, IMU, GPS, Home, LoRa, 4G, NVS) |
| `REBOOT` | Khởi động lại |
| `FACTORY_RESET` | Xóa toàn bộ NVS rồi khởi động lại |
| `SAVE` | Lưu hiệu chuẩn hiện tại |
| `SET_URL:<url>` | Đổi Google Script URL |
| `CAL_PH:<pH>` | Hiệu chuẩn pH (4.0…10.0) |
| `CAL_TDS:<ppm>` | Hiệu chuẩn TDS |
| `CAL_NTU:<NTU>` | Hiệu chuẩn độ đục |
| `CAL_BAT:<V>` | Hiệu chuẩn áp pin (đo bằng VOM) |
| `CAL_IMU` / `TARE` | Tare góc nghiêng |
| `SMS:<số>` | Số điện thoại cảnh báo |
| `GOTO_HOME` / `STOP_ALL` / `SET_HOME` / `REPORT` | Lệnh autopilot |
| `SET_HEADING:<0..359>` | Đặt hướng mục tiêu |

### 9.2 Trạm bờ

| Lệnh | Chức năng |
|---|---|
| `STATUS` | In trạng thái LoRa, Wi-Fi, Google Sheets, phao |
| `PAGE:0..2` | Đổi trang TFT |
| `CAL_JOY` | Hiệu chuẩn tâm joystick |
| `SCAN_ADC` | Đọc nhanh các kênh ADC |
| `CAL_BAT:<V>` | Gửi hiệu chuẩn pin xuống phao |
| `CMD:<m>,<r>,<w>` | Gửi lệnh đặc biệt xuống phao |
| `PUSH` / `PUSHPRF` | Đẩy telemetry / profile lên Sheets |
| `SYNC_URL` | Đồng bộ URL xuống phao |

---

## 10. Xử lý sự cố

| Hiện tượng | Kiểm tra |
|---|---|
| Web không mở | Đã nối Wi-Fi `ChemStation-AI-GCS` chưa? Thử `http://192.168.4.1` |
| `CHUA CAM` ở mọi cảm biến | Kiểm tra nguồn 3.3 V, mass chung, dây ADC; chạy `SCAN_ADC` |
| ADC báo `VUOT DAI` | Điện áp vào GPIO > 3.05 V → thêm cầu chia áp |
| Không thấy phao | Kiểm tra LoRa NSS/SCK/MISO/MOSI, anten, `RSSI` trong log |
| Google Sheets không ghi | Mở `<URL>/exec?mode=ping` phải trả `PONG`; kiểm tra quyền “Anyone” |
| OTA báo lỗi | Đã nạp USB với `min_spiffs.csv` lần đầu chưa? File phải là `firmware.bin` |
| Pin báo % sai | Dùng `CAL_BAT:<V>` với số đo VOM; kiểm tra cầu 33k/10k |
| Tời chạy mãi | Kiểm tra CT1/CT2 (NO→GND), thời gian tối đa 25 s |

---

## 11. Thay đổi chính v5.0-SOLAR-SONAR-PRO

- Giao thức telemetry mở rộng lên **45 trường (`TELEMETRY_FIELD_COUNT = 45`)**, bitmask **14 linh kiện (`0x3FFF`)**, `flags2` **16-bit**, và `PRF:` **15 trường** kèm `do1..do3` từng tầng (vẫn tương thích ngược 12/24/30/38 trường).
- Bổ sung hệ thống **3× Siêu âm HC-SR04** (`TRIG=35`, `ECHO=36/37/47`), Laser ToF `VL53L0X (0x29)`, cảm biến năng lượng **Solar/Boost `INA219 (0x40/0x41)`**, guard chống trùng chân ADC Solar/Boost với bus I2C, và tùy chọn `-D USE_SAFE_ALT_PINOUT` (GPIO 43/44).
- Hoàn thiện trọn vẹn lệnh `WinchCmdCode 0..30` trên cả Phao, Trạm bờ, Web UI, và Python bridge (`WINCH_STOP_MANUAL=7`, `CLEAN_SENSOR=19`, `TAKE_SAMPLE=18`, `CALIB_PH_2PT=20`, DP radius `0.5..10m`, `SET_TX_INTERVAL`).
- Khắc phục xung đột nút `BTN3/BTN4` (GPIO 21/22) với `USE_GCS_LOCAL_SIM4G`, sửa khóa homing tời/giữ động cơ khi heartbeat nhàn rỗi, sửa xung nhả van CO2 độc lập 600 ms, đồng bộ `/api/history` & 3D map WebGL (`web_3d_map.h`), và kiểm tra toàn bộ syntax/build tự động.

---

## 12. Nâng cấp `PRO_UPGRADE_SERIES ("5.2-PRO-ULTIMATE")` trên nền `5.0-SOLAR-SONAR-PRO`

Bản nâng cấp **`5.2-PRO-ULTIMATE`** bổ sung chuỗi tối ưu tác chiến thực địa, truyền thông tốc độ cao và AI thị giác trên nền tảng `5.0-SOLAR-SONAR-PRO`:

- **Trạm Bờ GCS & Giao diện TFT**: **TFT 8-Page PRO HUD** (`0..7`, gồm trang **P8 Cam AI / `8:CM`**) & **24 mục Menu** hỗ trợ chế độ 4 nút gọn `GCS_COMPACT_4BTN_MODE` (`BTN1..4 = 32,33,25,26`, `JOY1_SW = 27`), **Hot-Plug LoRa SX1278** tự phục hồi SPI khi rút/cắm nóng qua kiểm tra `RegVersion 0x42 == 0x12`, và nhật ký lỗi tức thời **4-line GCS Fault Log**.
- **Giao thức Nhị phân & Lệnh mới**: Gói **86-byte `UsvBinaryTelemetryV5`** (`magic=0xA5, version=0x05`, `< 35 ms` airtime @ `SF7 / 500 kHz`), bổ sung `CMD:40` (**Reverse Debris Clear** — đảo chiều chân vịt gỡ rác không chặn), `CMD:41` (**Binary Mode** bật/tắt luồng 86B), và `CMD:42` (**LiDAR PWM** `0..255` qua `POST /api/lidar_pwm`).
- **Cảm biến & Radar mở rộng**: Phao S3 tích hợp **DHT11** (`GPIO 48`, cảnh báo điểm sương & ngưng tụ khoang), **HC-SR04 #2** (`TRIG 35 / ECHO 44`, chặn lùi an toàn), **ADS1115 16-bit (`0x48`)**, và **Radar LiDAR 360° YDS2MD-3-1** (`UART0 RX=37`, `PWM=47`).
- **Thủy văn, Tự hành & Bảo vệ Năng lượng**: Hiệu chuẩn **pH 3 điểm Lagrange bậc 2 + bù nhiệt Nernst** (`evalPh3PointQuadraticNernst`), **Velocity-Adaptive RTCA**, **Smart Bottom-Finding (`CT1`)** tự nhấc lồng chống lún bùn, **Dead-Reckoning** khi mất GPS, **DP PWM Burst** neo ảo chống trôi, và **4-Tier LiPo Protection** (`1S..4S`).
- **Camera AI, Nhiệt IR & TinyML Studio (`/ai_studio`)**: **ESP32-CAM** tích hợp mô hình **`TinyPersonNet-INT8-v2`** (`24x24x3`, **93.06% INT8 Accuracy**, **93.11% F1**, **1,288 B PROGMEM**), lưu ngưỡng `p_thresh` bền vững qua NVS, xuất `/ai`, `/status`, `/tft565`, `/thumb`, `/thermal`; cổng Web **AI SAR Studio (`/ai_studio` / `/sar_ai`)** cho phép gán nhãn 1-chạm từ luồng Camera, tải ảnh `.jpg` và huấn luyện + lượng tử hóa INT8 trực tiếp từ trình duyệt.
- **Ổn định Tri-Link, LoRa TDMA & Anti-Floating ADS1115**: Sửa triệt để lỗi tràn số không dấu (`unsigned long` underflow) trong bộ chuyển mạch `LORA_RF ↔ SIM4G_LTE` của Trạm Bờ GCS và bộ lập lịch phát `lastLoraTx` của Phao S3 (giảm suy hao gói LoRa), mở rộng `Serial.setTxBufferSize(1024)` loại bỏ nghẽn 53 ms trên GCS, siết ngưỡng nhiễu 50 Hz hở chân `ADS_FLOAT_SPAN_MAX_MV = 40 mV` cho 4 kênh ADS1115 + ACS712 chống số đo pH/NTU/Solar ảo, và bổ sung chỉ số **PDR% / `rf_health`** vào `/api/diag`.
- **Web Dashboard, Cảnh báo Giọng nói SAR, Self-Healing & Kiểm thử**: Bộ lọc **WebGL Digital CPL Polarizer & Ironbow Thermal Shader** (`public/omni_vision_ai.js`), cảnh báo giọng nói tiếng Việt (`speechSynthesis`) khi phát hiện người SAR hoặc QCVN mức D, bản đồ **3D LiDAR SLAM & Ô nhiễm** (`/lidar3d`), **Polygon Lawnmower + Geofence**, xác thực **HMAC-32** + điều khiển **Gamepad API**, **Auto-Healer v2.0 SQLite Vault** (`chemstation_auto_healer.py`), tối ưu **SPI TFT 10 MHz / ILI9342 Recovery (`TFT_RECOVER`)**, liên khóa an toàn tời-động cơ, nạp đa bo tự động (`python nap_code.py --all`), và bộ **75 Unit Tests** (`tests/test_all_suite.py`).
- **Hồ sơ kỹ thuật đầy đủ**: Xem [Hồ sơ Thiết kế PRO & 6 Thực nghiệm KHKT](docs/HO_SO_THIET_KE_PRO_VA_6_THUC_NGHIEM_KHKT.md).


---

## 13. Bản nâng cấp v7.1 — Đồng bộ đa kênh, Vận hành 24/7 & Kiểm thử mở rộng

Bản **v7.1** tập trung vào độ tin cậy vận hành thực địa (không thay đổi giao thức LoRa 86-byte):

- **Google Sheets không còn báo lỗi giả**: Trạm bờ GCS phân biệt rõ `OK` / `BUSY` / lỗi HTTP, tự động **backoff 5s → 10s → 20s → 40s → 60s** khi Sheet đang ghi (trước đây retry mỗi 5s gây tốn heap TLS), reset về 5s ngay khi ghi thành công.
- **Telemetry đồng bộ đa kênh**: `gcs_diag` bổ sung `dc_set/dc_cnt/dc_http` (Discord) và `gs_ok/gs_http/gs_cnt` (Google Sheets), giúp Web hiển thị trạng thái từng kênh mà không cần mở Serial.
- **Web hiển thị trạng thái kênh**: Mobile có thêm chip `📊 Sheets OK (n)` cạnh chip `🔔 Discord OK (n)`; Desktop gộp cả hai vào huy hiệu trung tâm.
- **Cảnh báo mất kết nối thật**: Mobile hiện thanh `⚠ MẤT KẾT NỐI – DỮ LIỆU CUỐI LÚC hh:mm:ss (cách đây X phút)` thay vì chỉ "chờ tín hiệu", luôn trung thực và không bịa số liệu.
- **Backend 24/7 bền bỉ**: `/api/health` trả thêm trạng thái 3 nút, `discord_configured`, dung lượng SQLite, chính sách lưu trữ; thêm luồng **DB retention** (`GCS_DB_RETENTION_DAYS`, mặc định 30 ngày) và **watchdog offline** gửi Discord đúng 1 lần khi nút mất kết nối quá `GCS_OFFLINE_ALERT_MIN` phút (mặc định 15) + thông báo khi phục hồi.
- **Kiểm thử**: bộ test tăng từ 89 lên **92** bài, khóa hồi quy cho backoff Sheets, retention SQLite, watchdog và các chip đồng bộ trên Web.

## 14. Bản nâng cấp v7.2 — Ops Center: Kiểm toán, Sao lưu/Phục hồi & Prometheus

### 14.1 Nhật ký kiểm toán (append-only)
- Tệp `logs/audit.jsonl`, mỗi dòng một JSON, tự xoay vòng 4 MB và giữ 3 tệp (`audit.jsonl.1`, `.2`).
- Ghi lại mọi thao tác thay đổi trạng thái: `/api/cmd`, `/api/cmd_hmac`, `/api/config`, `/api/geofence`,
  `/api/cam_config`, `/api/cam_control`, `/api/field_notes`, `/api/cloud_cmds`, `/api/sar_victim`,
  `/api/sync_modules`, `/api/wifi_buoy_config`, `/api/lidar_pwm`, `/api/ai_train`, `/api/discord_test`, `/api/joy`.
- Actor luôn được che dạng `token:KH****26` hoặc `session`; **không bao giờ** ghi token thật vào tệp.
- Đọc bằng `GET /api/ops/audit?limit=100` (cần `X-GCS-Token` hoặc cookie phiên).

### 14.2 Sao lưu & phục hồi
- `BackupManager` dùng **SQLite backup API** nên bản sao lưu nhất quán ngay cả khi server đang ghi.
- Tệp zip gồm `manifest.json`, `db/usv_cloud_telemetry.db` và các JSON cấu hình (`configs/`, `data/`).
- **Loại bỏ bí mật khỏi zip**: khóa chứa `token|pass|secret|key|webhook` và khóa `discord` bị thay bằng chuỗi rỗng;
  giá trị dạng URL webhook Discord/Slack cũng bị loại. Khi phục hồi, giá trị bí mật **đang sống được giữ nguyên**.
- Tự động mỗi `GCS_BACKUP_INTERVAL_H` giờ (mặc định 12), giữ `GCS_BACKUP_KEEP` bản (mặc định 7) trong `backups/`.
- API: `POST /api/ops/backup`, `GET /api/ops/backups`, `GET /api/ops/backup_file?name=<ten>.zip`,
  `POST /api/ops/restore` (body là zip thô, tối đa 16 MB).
- Phục hồi luôn tạo trước một bản `prerestore`, chặn path traversal (`..`, đường dẫn tuyệt đối), chỉ nhận `*.json`.

### 14.3 Prometheus & báo cáo ngày
- `GET /metrics` xuất định dạng Prometheus `text/plain; version=0.0.4` (không cần token, không chứa bí mật):
  `gcs_uptime_seconds`, `gcs_db_rows`, `gcs_db_size_kb`, `gcs_audit_entries`, `gcs_backups_count`,
  `gcs_node_online{node=...}`, `gcs_node_data_age_seconds{node=...}`, `gcs_water_ph`, `gcs_water_do_mg_l`,
  `gcs_water_tds_ppm`, `gcs_water_ntu`, `gcs_water_temp_c`, `gcs_battery_volts`, `gcs_battery_percent`,
  `gcs_cmd_queue_len`, `gcs_http_responses_total{code=...}`.
- `POST /api/ops/digest` trả báo cáo Markdown; thêm `?send=1` để gửi lên Discord.
- Tự gửi mỗi ngày sau `GCS_DIGEST_HOUR` (mặc định 07:00); trạng thái lưu ở `data/ops_digest_state.json`
  nên không gửi lặp, và sẽ gửi bù nếu server bật muộn trong ngày.

### 14.4 Trang vận hành `/ops`
- Nhập `X-GCS-Token` một lần (chỉ lưu trong `sessionStorage`, không lên URL).
- Thẻ trạng thái: uptime, CSDL, nhật ký, bản sao lưu; bảng node ONLINE/OFFLINE kèm tuổi dữ liệu cuối.
- Tạo/tải/phục hồi bản sao lưu, xem nhật ký kiểm toán (tự làm mới 10 giây), xem `/metrics`, xem và gửi báo cáo ngày.
- Đã thêm `/ops` vào danh sách cache của Service Worker (`aqua-sentinel-v16`).

### 14.5 Biến môi trường mới
| Biến | Mặc định | Ý nghĩa |
|---|---|---|
| `GCS_BACKUP_INTERVAL_H` | `12` | Chu kỳ sao lưu tự động (giờ), tối thiểu 1 |
| `GCS_BACKUP_KEEP` | `7` | Số bản sao lưu giữ lại (1..60) |
| `GCS_DIGEST_HOUR` | `7` | Giờ gửi báo cáo ngày (0..23, giờ máy chủ) |
| `GCS_DB_RETENTION_DAYS` | `30` | Số ngày giữ telemetry trong SQLite (≤0 tắt) |
| `GCS_OFFLINE_ALERT_MIN` | `15` | Ngưỡng cảnh báo node mất kết nối (phút) |

### 14.6 Kiểm thử
- Bộ kiểm thử hiện có **96 test**: `test_93` audit/xoay vòng, `test_94` metrics + giới hạn series,
  `test_95` sao lưu/phục hồi + loại bỏ bí mật + chặn path traversal, `test_96` hợp đồng API/trang/PWA.

## 15. Bản nâng cấp v7.3 — Đồng bộ Phao BUSY Backoff, /api/diag Parity & Ops Firebase Read-Only

- **Phao USV ESP32-S3 (`src/usv_buoy/comms_lora_4g.cpp`)**: bổ sung exponential backoff `cloudRetryMs` (3s→30s) cho Cloud Server ingest và `gsheetRetryMs` (10s→60s khi Google Apps Script trả `BUSY`, tới 120s khi lỗi HTTP khác), đồng bộ mã trạng thái `-6` cho `BUSY`.
- **Trạm bờ GCS (`src/ground_station/gcs_web.cpp`)**: `/api/diag` mở rộng buffer `diagJsonBuf[2816]` và xuất đủ 6 trường đa kênh `dc_set`, `dc_cnt`, `dc_http`, `gs_ok`, `gs_http`, `gs_cnt` đồng nhất với `gcs_diag` trên Firebase RTDB.
- **Python Backend (`gcs_web_server.py`)**: `/api/ops/status` bổ sung trạng thái `healer` (từ `auto_healer_status.json`) và `channels` (`discord`/`sheets`); `/metrics` thêm gauge `gcs_healer_restarts_total`.
- **Web & Ops (`public/ops.html`, `public/index.html`, `public/cloud_dashboard_mobile.html`, `public/console.html`, `public/diag.html`)**:
  - `/ops` tự đọc Firebase RTDB `/live/{esp32_s3,esp32_gcs,esp32_cam}/data.json` ở chế độ chỉ đọc khi chưa nhập `X-GCS-Token`, hiển thị trung thực `ONLINE`/`OFFLINE` + thời gian trễ thực tế của 3 node và bộ đếm Discord/Sheets (không thay dữ liệu thật bằng số giả).
  - Bổ sung liên kết `/ops` từ trang chủ, mobile, console và diag.
  - Chip Discord & Sheets trên mobile/desktop gắn nhãn `(cũ)` và đổi màu hổ phách khi phần cứng đang offline để không gây hiểu nhầm.
- **Kiểm thử**: bổ sung `test_97`..`test_99` (tổng 99 test).
