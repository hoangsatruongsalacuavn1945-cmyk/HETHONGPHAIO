# Sơ Đồ Nối Dây Chi Tiết — ChemStation AI (USV Buoy & Trạm Bờ GCS)

Tài liệu được tổng hợp và đối chiếu trực tiếp từ mã nguồn firmware thực tế:
- Phao USV (ESP32-S3 mô-đun hóa): `src/usv_buoy/` (`config_pins.h`, `sensors_water.*`, `winch_ctrl.*`, `nav_pid.*`, `comms_lora_4g.*`, `failsafe_power.*`, `main.cpp`)
- Trạm bờ GCS (ESP32 mô-đun hóa): `src/ground_station/` (`gcs_config.h`, `gcs_comms.*`, `gcs_ui_tft.*`, `gcs_web.*`, `main.cpp`)
- Camera AI Vision (AI-Thinker OV2640): [`src/esp32_cam/main.cpp`](../src/esp32_cam/main.cpp)
- Cấu hình phân vùng & build: [`platformio.ini`](../platformio.ini)

> **Lưu ý phần cứng:** Toàn bộ bảng chân dưới đây khớp 100% với `config_pins.h`, `gcs_config.h` và file BOM chuẩn [`Danh_Sach_Linh_Kien_USV_Chemstations.xlsx`](./Danh_Sach_Linh_Kien_USV_Chemstations.xlsx). Luôn rút giắc pin LiPo 3S và ngắt cầu chì chính trước khi đo thông mạch hoặc hàn lại đầu dò.

---

## PHẦN 1: PHAO QUAN TRẮC TỰ HÀNH (USV BUOY — ESP32-S3-WROOM-1)

### 1.1 Sơ đồ khối tổng thể & phân phối nguồn

```mermaid
flowchart LR
    BAT["Pin LiPo 3S (11.1V-12.6V)"] --> FUSE["Cau chi 20A + E-Stop"]
    FUSE -->|"12V Truc tiep"| ACS["ACS712 20A (IP+ -> IP-)"]
    ACS -->|"12V Tai dong co"| L298["Cau H L298N / BTS7960"]
    L298 -->|"OUT1 / OUT2"| MOT["Motor day 12V 775/550"]

    FUSE -->|"P+ qua cau tro 33k / 10k"| S3_BAT["ESP32-S3 GPIO 3 (ADC1)"]

    FUSE --> B1["Buck #1: 5V / 2A (Logic)"]
    FUSE --> B2["Buck #2: 5V-6V / 5A (Servo)"]
    FUSE --> B3["Buck #3: 4.2V-5V / 3A (SIM 4G)"]

    B1 -->|"5V VIN"| S3["ESP32-S3-WROOM-1"]
    B1 -->|"5V"| SENS5V["Cam bien 5V (pH, NTU, ACS712)"]
    S3 -->|"3.3V"| SENS3V["Module 3.3V (LoRa, I2C, DS18B20, TDS, GPS)"]

    B2 -->|"5V-6V"| SERVOS["Servo Toi MG996R + Lai MG90S"]
    B3 -->|"4.2V-5V"| SIM["Module SIM 4G A7680C"]

    GND["GND CHUNG (Star Ground)"] --- BAT
    GND --- L298
    GND --- B1
    GND --- B2
    GND --- B3
    GND --- S3
```

### 1.2 Bảng nối dây chi tiết ESP32-S3-WROOM-1

#### A. Nhóm Cảm biến Nước, Dòng điện & Đo Pin (ADC1 & 1-Wire)

| Linh kiện | Chân trên Module | Chân ESP32-S3 | Nguồn cấp | Ghi chú kỹ thuật quan trọng |
|---|---|---|---|---|
| **Mạch đo áp Pin 3S** | Điểm giữa cầu trở | `GPIO 3` | Từ `P+` Pin 3S | Đấu `P+` → trở **33kΩ** → `GPIO 3` → trở **10kΩ** → `GND` (tỉ số `4.30:1`, áp max ~2.93V) |
| **Cảm biến TDS** | `A` (Analog Out) | `GPIO 4` | `3.3V` (hoặc `5V`) | Ngõ ra `0–2.3V`, an toàn trực tiếp cho ADC1 |
| **Cảm biến Độ đục NTU** | `AO` (Analog Out) | `GPIO 5` | `5V` | Gạt công tắc sang chữ **A**. **Bắt buộc chia áp về ≤ 3.0V** (nếu >3.05V code báo `VUOTDAI`) |
| **Nhiệt độ nước DS18B20** | `DATA` (Dây vàng) | `GPIO 6` | `3.3V` | **Bắt buộc mắc điện trở kéo lên `4.7kΩ`** từ `GPIO 6` lên `3.3V` |
| **Cảm biến pH PH-4502C** | `Po` (Analog Out) | `GPIO 7` | `5V` | Đầu dò E-201-C cắm giắc BNC; dây `G` nối `GND` chung. **Khuyến nghị cầu phân áp hoặc kẹp bảo vệ ≤ 3.3V** cho ngõ `Po` (vì module cấp `5V` có thể đưa áp vượt 3.3V khi lệch/nhiễu) |
| **Cảm biến dòng ACS712 20A** | `OUT` | `GPIO 8` | `5V` | Mắc nối tiếp cực `+12V` cấp cho L298N qua 2 cọc domino `IP+` → `IP-`. **Bắt buộc qua cầu phân áp `10kΩ / 20kΩ`** (`OUT` → `10kΩ` → `GPIO 8` → `20kΩ` → `GND`, hạ `5V` xuống tối đa ~`3.33V`) để bảo vệ ADC1 ESP32-S3 |

#### B. Nhóm Bus I2C chung (`100kHz`, nguồn `3.3V`)

Tất cả các module I2C đấu **song song** vào 2 chân `SDA` và `SCL`:

| Linh kiện | Địa chỉ I2C | `SDA` | `SCL` | `VCC` | `GND` | Ghi chú |
|---|---|---|---|---|---|---|
| **IMU 6 trục MPU6050** | `0x68` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Chân `AD0` để trống hoặc nối `GND` |
| **La bàn số GY-271** (QMC5883L / HMC5883L) | `0x0D` / `0x1E` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Đặt cách xa động cơ 775 & dây nguồn 12V tối thiểu 10–15cm |
| *(Tùy chọn)* **Áp suất nước MS5837** | `0x76` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Đo độ sâu thủy tĩnh thật (code tự nhận diện) |
| *(Tùy chọn)* **Encoder từ AS5600** | `0x36` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Đếm vòng rulo tời (code tự nhận diện) |
| *(Tùy chọn)* **Laser ToF VL53L0X** | `0x29` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Cảm biến khoảng cách vật cản phụ trợ I2C |
| *(Tùy chọn)* **INA219 Solar** | `0x40` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Đo áp/dòng/công suất Pin Mặt Trời |
| *(Tùy chọn)* **INA219 Boost** | `0x41` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Đo áp/dòng đầu ra mạch Tăng Áp DC-DC |
| *(Tùy chọn PRO)* **Camera Nhiệt IR AMG8833 / MLX90640** | `0x69` (`0x68` alt) / `0x33` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | Grid-EYE 8×8 (`AMG8833` `0x69`) hoặc `MLX90640` 32×24 (`0x33`) dùng cho `/api/thermal` & Ironbow Shader (tránh `0x68` nếu dùng MPU6050) |
| *(Khuyến nghị chống vòng đất)* **ADC 16-bit ADS1115** | `0x48` | `GPIO 1` | `GPIO 2` | `3.3V` | `GND` | A0=`pH`, A1=`TDS`, A2=`NTU`, A3=`ACS712` (code tự nhận diện, triệt tiêu phi tuyến ADC nội ESP32-S3) |

> **Chống nhiễu vòng đất (Ground Loop) giữa pH & TDS:** Khi dùng ADS1115 hoặc đóng cắt nguồn luân phiên bằng 2 MOSFET `PIN_PH_PWR_EN` / `PIN_TDS_PWR_EN`, hai đầu dò pH và TDS không bao giờ kích dòng đồng thời trong cùng khối nước, triệt tiêu sai lệch ±1..3 pH.
>
> **Cảm biến rò nước khoang IP67 & Ngắt nguồn CAM:** Có thể khai báo `-D PIN_LEAK_SENSOR=<GPIO>` (2 điện cực đáy khoang nối GND, Active-LOW) để bật còi khẩn cấp `LEAK_ALARM` và ngắt nguồn phụ trợ; khai báo `-D PIN_CAM_PWR_EN=<GPIO>` để tự ngắt nguồn ESP32-CAM qua MOSFET/Relay khi Pin < 30% SOC hoặc phát hiện rò nước.

> **Lắp đặt La bàn GY-271 DỌC & Xa Nhiễu Động Cơ:** Firmware mặc định hỗ trợ gắn GY-271 dựng **DỌC** (`MAG_MOUNT_VERT_Z_FWD`, mặt IC hướng mũi phao, chân cắm hướng xuống hoặc lên tùy hiệu chỉnh `mag_mount=0..4` và tự đảo ngược cực `mag_mount=10` hoặc tự động phát hiện chiều CW/CCW thông qua đối soát `MPU6050 gyroYawRate` khi chạy **QUÉT 360°**), đặt cách motor đẩy >= 12 cm. Sau khi lắp cơ khí xong, bấm **BẮC 0°** (`CMD:0,90,32`) hoặc **QUÉT 360°** (`CMD:0,90,33`) để tự xác định trục thẳng đứng và lưu hiệu chuẩn Hard/Soft-Iron + cực đảo `mag_inv` vào NVS.

> **Lưu ý ADC Solar/Boost:** Mặc định mạch Solar & Boost dùng `INA219` (`0x40`/`0x41`) qua I2C (`GPIO 1/2`). Nếu dùng cờ `-D ENABLE_SOLAR_BOOST_ADC`, bắt buộc khai báo `PIN_SOLAR_ADC` và `PIN_BOOST_ADC` sang chân ADC trống khác `GPIO 1/2` (firmware có kiểm tra `#error` chống trùng chân I2C).

#### C. Nhóm Viễn thông & Định vị (LoRa SPI, SIM 4G UART2, GPS UART1)

| Linh kiện | Chân trên Module | Chân ESP32-S3 | Nguồn cấp | Ghi chú kỹ thuật |
|---|---|---|---|---|
| **LoRa Ra-02 (SX1278 433MHz)** | `NSS` (CS) | `GPIO 15` | **`3.3V` (Cấm 5V!)** | **Bắt buộc gắn ăng-ten 433MHz trước khi cấp nguồn** |
| | `SCK` | `GPIO 11` | | Bus SPI riêng (`4 MHz`), tránh chân PSRAM N16R8 |
| | `MISO` | `GPIO 13` | | |
| | `MOSI` | `GPIO 14` | | |
| | `RST` | `GPIO 21` | | |
| | `DIO0` | *(Không nối / `-1`)* | | Đọc cờ IRQ qua SPI để nhường `GPIO 47` cho Sonar Phải |
| **3× Siêu âm HC-SR04 / JSN-SR04T** | `TRIG` (Trước/Trái/Phải) | `GPIO 35` | `5V` | Dùng chung chân phát xung `TRIG = GPIO 35` *(Lưu ý: nếu dùng bản `ESP32-S3-N16R8` bật Octal PSRAM `BOARD_HAS_PSRAM`/`CONFIG_SPIRAM_MODE_OCT`, GPIO 35–37 trùng bus Octal PSRAM nên bắt buộc phải đổi chân Sonar sang GPIO trống khác)* |
| *(Tránh vật cản Sonar)* | `ECHO #1` (Trước / Front) | `GPIO 36` | | **Bắt buộc chia áp `10kΩ / 20kΩ` (5V → 3.3V)** bảo vệ GPIO *(Tránh GPIO 35–37 nếu bật Octal PSRAM N16R8)* |
| | `ECHO #2` (Trái / Left) | `GPIO 37` | | **Bắt buộc chia áp `10kΩ / 20kΩ` (5V → 3.3V)** *(Tránh GPIO 35–37 nếu bật Octal PSRAM N16R8)* |
| | `ECHO #3` (Phải / Right) | `GPIO 47` | | **Bắt buộc chia áp `10kΩ / 20kΩ` (5V → 3.3V)** |
| **SIM 4G LTE A7680C** | `RXD` | `GPIO 41` (`TX2`) | **Buck #3 riêng (`4.2V–5V / 3A`)** | **Đấu chéo TX ↔ RX**, nối chung `GND` với ESP32-S3 |
| | `TXD` | `GPIO 42` (`RX2`) | | Không lấy nguồn từ chân 5V của ESP32 |
| **GPS NEO-6M** | `RX` | `GPIO 17` (`TX1`) | `3.3V` / `5V` | **Đấu chéo TX ↔ RX**, đặt ăng-ten gốm hướng lên trời |
| | `TX` | `GPIO 18` (`RX1`) | | |

#### D. Nhóm Động lực, Servo, Công tắc hành trình & Cứu hộ

| Linh kiện | Chân trên Module | Chân ESP32-S3 | Nguồn cấp | Ghi chú kỹ thuật |
|---|---|---|---|---|
| **Cầu H L298N** *(hoặc Motor Shield)* | `ENA` (`PWMA`) | `GPIO 16` | `12V` (qua ACS712) | Rút jumper trên `ENA` trước khi cắm dây PWM; LEDC ch 4 (5kHz) |
| | `IN1` (`DIRA`) | `GPIO 40` | | `OUT1` & `OUT2` nối 2 dây Motor 12V; gắn tụ `100nF` + diode TVS chống xung ngược |
| | `IN2` (`BRAKEA`) | `GPIO 12` | | Bắt buộc nối chung `GND` của L298N với `GND` ESP32-S3 |
| **Servo Tời MG996R 360°** | `SIG` (Cam/Vàng) | `GPIO 9` | **Buck #2 (`5V–6V / 5A`)** | Dây Đỏ → `+5V/6V Buck #2`, Dây Nâu → `GND` chung |
| **Servo Bánh lái MG90S** | `SIG` (Cam/Vàng) | `GPIO 10` | **Buck #2 (`5V`)** | Giới hạn góc lái 45°–135° trong firmware |
| **CT1 Hành trình Đáy bùn** | `NO` / `COM` | `GPIO 38` / `GND` | Nội (`INPUT_PULLUP`) | Kích hoạt mức LOW khi chạm đáy bùn |
| **CT2 Hành trình Home** | `NO` / `COM` | `GPIO 39` / `GND` | Nội (`INPUT_PULLUP`) | Kích hoạt mức LOW khi thu lồng về sát gầm (0.00m) |
| **Relay Solenoid Phao CO2** | `IN` (Active-HIGH) | `GPIO 45` *(Alt: `48`)* | `5V` / `12V` | Strapping `VDD_SPI` (dùng `-D USE_SAFE_ALT_PINOUT` để dời sang `GPIO 48`, sẽ nhường LED RGB onboard trên GPIO 48); kích xung `600ms` rồi tự nhả |
| **Còi hú cứu hộ** | `IN` (Active-HIGH) | `GPIO 46` *(Alt: `44`)* | `5V` | Strapping Boot (dùng `-D USE_SAFE_ALT_PINOUT` để dời sang `GPIO 44`, tránh Native USB `19/20` & Sonar `35/36`) |
| **LED RGB WS2812** | Onboard | `GPIO 48` | Tích hợp trên bo | Báo trạng thái hệ thống bằng 6 màu |

---

## PHẦN 2: TRẠM QUAN SÁT BỜ (GCS — ESP32 DEVKIT + TFT 240×320)

### 2.1 Sơ đồ khối kết nối Trạm bờ

```mermaid
flowchart LR
    PWR["Pin 2S 18650 -> Buck 5V / USB 5V"] --> ESP["ESP32 DevKit (30/38 pin)"]

    subgraph VSPI["Bus VSPI chung (SCK=18, MOSI=23, MISO=19)"]
        TFT["Man hinh TFT 240x320 ILI9342\nCS=5, DC=2, RST=4"]
        LORA["LoRa Ra-02 433MHz (3.3V, SPI 4MHz)\nNSS=15, RST=16, DIO0=SPI-polled"]
    end

    ESP --- VSPI
    ESP --- JOY["Joystick 1 & 2 (3.3V!)\nVRy=34, VRx=35, SW=39, JOY2_VRy=36"]
    ESP --- SWS["7 Cong tac SW1..SW7 (GND)\n32, 33, 25, 26, 27, 14, 13"]
    ESP --- BTNS["4 Nut thong minh (USE_GCS_LOCAL_SIM4G=0)\nBTN1=0, BTN2=12, BTN3=21, BTN4=22"]
    ESP --- SIMGCS["SIM 4G GCS (Khi USE_GCS_LOCAL_SIM4G=1)\nRX2=21, TX2=22 (Khong dung BTN3/4)"]
```

### 2.2 Bảng nối dây chi tiết ESP32 DevKit (Trạm bờ GCS)

#### A. Bus VSPI dùng chung (Màn hình TFT & LoRa Ra-02)

| Chân trên TFT (ILI9342) | Chân trên LoRa Ra-02 | Chân ESP32 DevKit | Ghi chú kỹ thuật |
|---|---|---|---|
| `SCK` (CLK) | `SCK` | `GPIO 18` | **Nối chung 2 module** (xung nhịp SPI 27MHz) |
| `SDI (MOSI)` | `MOSI` | `GPIO 23` | **Nối chung 2 module** |
| `SDO (MISO)` *(nếu dùng)* | `MISO` | `GPIO 19` | Bắt buộc nối cho LoRa Ra-02 |
| `CS` | — | `GPIO 5` | Chọn chip màn hình TFT |
| `DC` (`A0`/`RS`) | — | `GPIO 2` | Strapping pin — không kéo lên HIGH khi nạp code |
| `RESET` | — | `GPIO 4` | Reset cứng màn hình TFT |
| `LED` (Backlight) | — | `3.3V` | Hoặc qua trở `100Ω` lên `3.3V` |
| `VCC` / `GND` | — | `5V` *(hoặc `3.3V`)* / `GND` | Tùy board TFT có IC ổn áp 3.3V hay không |
| — | `NSS` (CS) | `GPIO 15` | Chọn chip LoRa (Bus VSPI `4 MHz`) |
| — | `RST` | `GPIO 16` | Reset phần cứng LoRa |
| — | `DIO0` | *(SPI-polled / Tùy chọn `GPIO 17`)* | Firmware Trạm bờ cấu hình `LoRa.setPins(15, 16, -1)` để đọc cờ IRQ trực tiếp qua SPI (không dùng ngắt phần cứng `DIO0` trên `GPIO 17`) |
| — | `VCC` / `GND` | **`3.3V` (Cấm 5V!)** / `GND` | Lắp ăng-ten 433MHz trước khi cấp nguồn |

#### B. Joystick Analog, 7 Công tắc & 4 Nút nhấn thông minh mở rộng

> **Quan trọng:** Nguồn cho Joystick bắt buộc dùng **`3.3V`** (KHÔNG dùng `5V`).

| Linh kiện / Chức năng | Chân trên Module | Chân ESP32 DevKit | Cách đấu dây & Chức năng |
|---|---|---|---|
| **Joystick 1 — Ga Tiến/Lùi** | `VRy` | `GPIO 34` | Analog ADC1 (Đẩy Tiến / Kéo Lùi L298N) |
| **Joystick 1 — Bánh lái** | `VRx` | `GPIO 35` | Analog ADC1 (Bẻ lái 45°–135°) |
| **Joystick 1 — Nút nhấn cấp số** | `SW` | `GPIO 39` (`VN`) | Nút nhấn đỉnh (`ADC1_CH3`): đổi cấp số `ECO / CRUISE / TURBO` (cần điện trở kéo lên ngoài `10kΩ` lên `3.3V` vì GPIO 39 chỉ có input, không có pull-up nội) |
| **Joystick 2 — Điều khiển Tời** | `VRy` | `GPIO 36` (`VP`) | Analog ADC1 điều khiển Hạ / Thu tời |
| **SW1 — Tiến L298N** | 1 chân `SW` | `GPIO 32` | Chân còn lại nối `GND` (`INPUT_PULLUP`) |
| **SW2 — Lùi L298N** | 1 chân `SW` | `GPIO 33` | Chân còn lại nối `GND` (`INPUT_PULLUP`) |
| **SW3 — Rẽ Trái** | 1 chân `SW` | `GPIO 25` | Chân còn lại nối `GND` (`INPUT_PULLUP`) |
| **SW4 — Rẽ Phải** | 1 chân `SW` | `GPIO 26` | Chân còn lại nối `GND` (`INPUT_PULLUP`) |
| **SW5 — Hạ Tời** | 1 chân `SW` | `GPIO 27` | Chân còn lại nối `GND` (`INPUT_PULLUP`) |
| **SW6 — Thu Tời về Home** | 1 chân `SW` | `GPIO 14` | Chân còn lại nối `GND` (`INPUT_PULLUP`) |
| **SW7 — Nút đa năng** | 1 chân `SW` | `GPIO 13` | Chân còn lại nối `GND`: 1 click đổi 6 trang TFT \| đúp đổi tốc độ \| giữ >1.2s Auto 3 tầng |
| **BTN1 — Neo Ảo / Lưu Home** | 1 chân `BTN` | `GPIO 0` *(BOOT)* | Nhấn = Bật/Tắt Neo Ảo (`16/17`) \| Giữ 1s = Lưu Home GPS (`6`) |
| **BTN2 — RTH / Giữ hướng** | 1 chân `BTN` | `GPIO 12` | Nhấn = Bật/Tắt RTH (`10/11`) \| Giữ 1s = Giữ hướng PID (`4/5`) — **Lưu ý Strapping `MTDI`/`VDD_SDIO`**: không gắn điện trở kéo lên ngoài `3.3V` vào `GPIO 12` (sẽ ép flash `1.8V` gây boot fail trừ khi đã burn eFuse `VDD_SDIO = 3.3V`); chỉ nối nút Active-LOW xuống `GND` dùng pull-up nội |
| **BTN3 — Auto 3 tầng / Gear+Push** | 1 chân `BTN` | `GPIO 21` | Chỉ dùng khi `USE_GCS_LOCAL_SIM4G == 0`; Nhấn = Auto 3 tầng \| Giữ 1s = Đổi Gear + Push + Ping |
| **BTN4 — Sonar / Tare+Eco+Còi** | 1 chân `BTN` | `GPIO 22` | Chỉ dùng khi `USE_GCS_LOCAL_SIM4G == 0`; Nhấn = Bật/Tắt né vật cản Sonar \| Giữ 1s = Tare IMU + Solar Eco + Tắt Còi |

#### C. SIM 4G dự phòng trên Trạm bờ (Tùy chọn `USE_GCS_LOCAL_SIM4G == 1`)

> Khi bật `USE_GCS_LOCAL_SIM4G == 1`, firmware tự động tắt `BTN3`/`BTN4` để nhường `GPIO 21`/`GPIO 22` cho UART2 SIM 4G.

| Linh kiện | Chân trên Module | Chân ESP32 DevKit | Ghi chú |
|---|---|---|---|
| **SIM 4G (A7680C / SIM7600)** | `TXD` | `GPIO 21` (`RX2`) | UART2 `115200 baud`, đấu chéo TX ↔ RX |
| | `RXD` | `GPIO 22` (`TX2`) | Cấp nguồn Buck `4.2V–5V / 3A` riêng + nối chung `GND` |

---

## PHẦN 3: MODULE CAMERA AI-THINKER ESP32-CAM (OV2640) & NGUỒN PHỤ

- Firmware chuyên biệt: [`src/esp32_cam/main.cpp`](../src/esp32_cam/main.cpp) (`pio run -e esp32cam`).
- Cấp nguồn **5.00V / >= 2A** qua nhánh Buck riêng + tụ lọc `470µF–1000µF` sát chân `5V/GND` tránh sụt áp Brownout; giới hạn đèn Flash LED (`GPIO 4`) tối đa `180/255` PWM.
- Mặc định kết nối STA vào Wi-Fi Trạm bờ `ChemStation-AI-GCS` với IP tĩnh `192.168.4.20` (`http://192.168.4.20:81/stream`, mDNS `http://usv-cam.local`), hỗ trợ `/capture`, `/thumb`, `/thermal` (tùy chọn `AMG8833` I2C trên `SDA=GPIO 14, SCL=GPIO 15` tại `0x69`/`0x68` hoặc fallback `OV2640_RADIOMETRIC`), và mở SoftAP dự phòng ở subnet `192.168.6.1` (tránh trùng subnet `192.168.4.1` của GCS).
- Chân giao tiếp nạp code UART0: `U0T` / `U0R` + nối `GPIO 0` xuống `GND` khi nhấn Reset để nạp qua mạch **USB-TTL** (bảng phân vùng `huge_app.csv` chỉ có 1 slot app nên **không hỗ trợ Wi-Fi OTA**, mọi cập nhật firmware thực hiện qua USB-TTL); sau khi nạp xong tháo dây `GPIO 0` rồi nhấn Reset để chạy. Điều khiển đèn/preset qua `POST /control` kèm header `X-GCS-Token`.

---

## PHẦN 4: TỐI ƯU SÓNG LORA 433MHz & GIẢM NHIỆT ESP32 TRẠM BỜ

1. **LoRa Ra-02 SX1278 Tốc Độ Tối Đa & Tầm Xa 5 Cấp:** Mặc định đồng bộ ở cả Phao và Trạm Bờ theo hồ sơ **TURBO MAX (`lora_prof=0`)**: `SF7`, `BW 500 kHz` (~21.9 kbps, ~44ms Time-on-Air, ~6 Hz), `CR 4/5`, `Preamble 6`, SPI `4 MHz`, công suất `20 dBm PA_BOOST` (`PA_DAC 0x87`, `OCP 160mA`, `LNA Boost HF 0x03`, `RegModemConfig3 0x26 AgcAutoOn`, bù Errata 2.1 reg `0x36=0x02`/`0x3A=0x7F` tại `500 kHz`), `LBT 180ms`, `TX_DONE 1850ms`. Chuyển nóng 5 cấp (`0=SF7/500kHz`, `1=SF7/250kHz`, `2=SF8/125kHz`, `3=SF9/125kHz`, `4=SF10/125kHz`) qua `WINCH_CMD_LORA_PROFILE=37`. Luôn vặn ăng-ten 433 MHz vuông góc mặt nước, tránh đặt gần vỏ kim loại/Pin.
2. **ESP32-CAM Live Video 25–30 FPS & Giảm Nhiệt GCS:** ESP32-CAM truyền MJPEG `:81/stream` Zero-Copy trực tiếp từ Triple-Buffer PSRAM (`FRAMESIZE_HVGA`, `20 MHz XCLK`, `TCP_NODELAY`, Wi-Fi `WIFI_PS_NONE`), Python GCS cung cấp `/api/cam_stream` độ trễ thấp và `omni_vision_ai.js` tách canvas AI đè trên luồng video gốc. Trạm Bờ tự hạ xung CPU `160 MHz` (`80 MHz` khi `>= 64°C`), Wi-Fi `11 dBm`, tự ngắt STA scan 13 kênh ngoài trời (`120s`), Wi-Fi Modem Sleep động, và giãn nhịp TFT (`350/600/1000ms`).

---

## PHẦN 5: CHECKLIST KIỂM TRA TRƯỚC KHI CẤP NGUỒN

1. Thử nghiệm ngâm vỏ IP67 không tải (chỉ đóng gioăng cao su và giấy thấm khô) trước khi lắp pin LiPo 3S và bo mạch.
2. Đo thông mạch kiểm tra không chạm chập giữa `12V–GND`, `5V–GND`, `3.3V–GND`.
3. Chỉnh điện áp các mạch Buck (`5.0V`, `5.0–6.0V`, `4.2–5.0V`) trước khi hàn vào tải.
4. Gắn đủ ăng-ten LoRa 433MHz & ăng-ten 4G trước khi bật nguồn.
5. Kiểm tra áp trên các chân ADC1 (`GPIO 3, 4, 5, 7, 8`) luôn ≤ `3.1V`.
6. Nối chung `GND` theo kiểu sao (Star Ground), tách riêng dây nguồn motor đẩy (L298N/BTS7960) khỏi dây I2C & cảm biến nước.

---

## PHẦN 6: TÍNH NĂNG `PRO_UPGRADE_SERIES ("5.2-PRO-ULTIMATE")` (TRÊN NỀN `5.0-SOLAR-SONAR-PRO`)

- **Trạm Bờ GCS & Truyền thông RF**: **TFT 7-Page PRO HUD (20 commands)** + **4-line GCS Fault Log**; **Hot-Plug LoRa SX1278** tự thăm dò `RegVersion 0x42 == 0x12` phục hồi bus SPI; gói nhị phân **86-byte `UsvBinaryTelemetryV5`** (`< 35 ms` @ `SF7 / 500 kHz`) kèm `CMD:40` (Reverse Debris Clear) và `CMD:41` (Binary Mode).
- **Thủy văn, Dẫn đường & Năng lượng**: **pH 3-Point Lagrange Quadratic + Nernst** (`evalPh3PointQuadraticNernst`), **Velocity-Adaptive RTCA**, **Smart Bottom-Finding (`CT1`)**, **Dead-Reckoning**, **DP PWM Burst**, **4-Tier LiPo Protection**.
- **Thị giác, Điều hành & Tự phục hồi**: **ESP32-CAM `/thumb` + `/thermal`** & tùy chọn **I2C Thermal IR (`AMG8833 0x69` / `MLX90640 0x33`)**, **WebGL Digital CPL Polarizer & Ironbow Thermal Shader**, **Polygon Lawnmower + Geofence**, **HMAC-32 + Gamepad API**, **Auto-Healer v2.0 SQLite Vault**, **28 Unit Tests**.
- **Tài liệu thiết kế đầy đủ**: [Hồ sơ Thiết kế PRO & 6 Thực nghiệm KHKT](./HO_SO_THIET_KE_PRO_VA_6_THUC_NGHIEM_KHKT.md).
