# Giải trình Kỹ thuật & Quy trình Thực nghiệm KHKT — ChemStation AI USV v5.0

> [!IMPORTANT]
> **Tuyên bố Giới hạn Trung thực & Phạm vi Thử nghiệm (Đặt đầu báo cáo)**
> 1. **Virtual DO (DO ảo theo Định luật Henry)**: Giá trị DO hiện tại trên hệ thống (`estimate_virtual_do` trong `usv_protocol.py` và `include/usv_common.h`) được **ước tính toán học** từ nhiệt độ nước (`DS18B20`), tổng chất rắn hòa tan (`TDS` quy đổi độ mặn `ppt`), độ đục (`NTU`) và độ lệch `pH`. Mô hình này phản ánh **DO bão hòa hiệu chỉnh vật lý** chứ **không thay thế** đầu dò DO quang học/điện hóa thực tế trong môi trường có biến động sinh học mạnh (tảo nở hoa, nước thải hữu cơ COD/BOD cao, vùng thiếu khí yếm khí).
>    - **Lộ trình nâng cấp phần cứng**: Tích hợp đầu dò DO quang học (Optical DO Probe, giao tiếp UART/RS485 Modbus hoặc Analog 0–3V, chi phí tham khảo khoảng **\$30–\$50 USD**), đối chiếu bằng bộ thực nghiệm `01_virtual_do_validation.csv`.
> 2. **Phạm vi thử nghiệm hiện trường**: Toàn bộ thực nghiệm hiệu chuẩn, kiểm chứng sóng và độ bền năng lượng chỉ được phép tiến hành tại **ao, hồ, kênh mương nước tĩnh có kiểm soát an toàn** (có dây cứu hộ/xuồng hỗ trợ khi cần). Không vận hành ngoài biển khơi, cửa sông nước chảy xiết hoặc khu vực giao thông thủy.
> 3. **Phân tách dữ liệu kiểm thử và số liệu thực địa**: Chế độ `--self-test` của `tools/khkt_validation_suite.py` được gắn nhãn `[SYNTHETIC SELF-TEST — NOT FIELD DATA]`, chỉ dùng để xác minh tính đúng đắn của thuật toán thống kê trong bộ nhớ, **tuyệt đối không** dùng thay thế số liệu đo đạc thực địa.

---

## 1. Giải trình Toán học Bảo mật Gói tin RF/4G (HMAC-32 + Keyed CRC-8 + Anti-Replay)

Mọi gói tin điều khiển và đồng bộ giữa Trạm bờ (`src/ground_station/gcs_comms.cpp`) và Phao USV (`src/usv_buoy/comms_lora_4g.cpp`) sử dụng định dạng khung xác thực thống nhất trong `include/usv_common.h`:

```text
<payload>~<seq>:<8hex>*<CRC8>
```

### 1.1. Cấu trúc thuật toán (`chemSignRfPacket` & `chemVerifyAndStripRfPacket`)
1. **Lớp 1 — Keyed CRC-8 (`calcKeyedCRC8`, `LORA_SECRET_CRC_SALT = 0xA7`)**: Đa thức `0x31` khởi tạo bằng muối bí mật `0xA7`, lọc tức thời nhiễu trắng trên đường truyền vô tuyến trước khi giải mã chuỗi.
2. **Lớp 2 — HMAC-SHA256 cắt 32 bit (`chemHmac32`)**:
   - Dùng `mbedtls_md_hmac(MBEDTLS_MD_SHA256, CHEM_HMAC_KEY_STR, ...)` tính mã xác thực 256 bit trên `<payload>~<seq>`, sau đó trích 4 byte đầu (32 bit, biểu diễn 8 ký tự Hex).
   - So sánh hằng thời gian (`chemConstTimeEq`) nhằm loại bỏ rò rỉ thông tin qua sai khác thời gian thực thi (timing side-channel).
   - Khóa bí mật sản xuất nạp qua `SECRET_CHEM_HMAC_KEY` trong `include/usv_secrets.h` (bị chặn biên dịch nếu bật `CHEM_RELEASE_BUILD` mà thiếu khóa).
3. **Lớp 3 — Anti-Replay Sequence (`lastValidSeq`)**:
   - Yêu cầu `rxSeq > 0` và `rxSeq > *lastValidSeq` (đơn điệu tăng).
   - Cơ chế `allowIdleBootReset` chỉ cho phép chấp nhận `rxSeq <= 3` khi phao vừa khởi động lại ở trạng thái an toàn.
   - Mọi gói sai CRC, sai HMAC-32 hoặc bị phát lại (`rxSeq <= *lastValidSeq`) đều bị loại bỏ và tăng bộ đếm giám sát `rfAuthFailCount` để theo dõi nỗ lực nhiễu/giả mạo.

### 1.2. Chứng minh xác suất đoán trúng & giới hạn băng thông LoRa
- Không gian khóa chữ ký mỗi gói tin là $2^{32} = 4{,}294{,}967{,}296$ giá trị khả dĩ.
- Xác suất kẻ tấn công đoán đúng ngẫu nhiên chữ ký HMAC-32 cho 1 gói tin bất kỳ:
  $$P_{\text{guess}} = 2^{-32} \approx 2.328 \times 10^{-10}$$
- **Ràng buộc vật lý băng thông LoRa SX1278 (433 MHz)**:
  - Ở Profile tốc độ cao nhất (`Profile 0`: `SF7`, `BW = 500 kHz`, `CR = 4/5`, `Preamble = 6`), Time-on-Air cho một gói điều khiển ~44 ms, tốc độ truyền tối đa trên kênh vật lý chỉ đạt vài chục gói/giây (và giới hạn kích thước `LORA_PACKET_MAX_LEN = 250` bytes < 255 bytes FIFO SX1278).
  - Ngay cả khi kẻ tấn công phát bão hòa liên tục 20 gói/giây không va chạm kênh, thời gian kỳ vọng để thử $2^{31}$ giá trị (xác suất thành công 50%) là:
    $$T_{50\%} = \frac{2^{31}}{20\text{ gói/s}} \approx 1.07 \times 10^{8}\text{ giây} \approx 3.4\text{ năm}$$
  - Kết hợp với **Anti-Replay** (`rxSeq` phải khớp thứ tự tăng dần mới nhất) và bộ đếm cảnh báo `rfAuthFailCount`, tấn công phát lại bị vô hiệu hóa hoàn toàn và tấn công vét cạn qua sóng RF là bất khả thi trong thực tế vận hành.

---

## 2. Phân tích Strapping Pins & Quy trình Kiểm tra Khi Cấp Nguồn (`[GCS-BOOT-STRAP]`)

Trên dòng vi điều khiển ESP32 và ESP32-S3, một số chân GPIO được đọc trạng thái điện áp ngay tại cạnh lên của xung `EN/RESET` để quyết định chế độ nạp Bootloader, điện áp Flash nội (`VDD_SPI`), hoặc bật/tắt log ROM.

### 2.1. Bảng Strapping Pins trên hệ thống

| Thiết bị | GPIO | Chức năng trong mạch | Vai trò Strapping phần cứng | Rủi ro khi nhấn/kéo sai lúc cấp nguồn | Giải pháp phần cứng & Firmware |
| :--- | :---: | :--- | :--- | :--- | :--- |
| **GCS (ESP32)** | `GPIO 0` | `BTN1_ANCHOR_HOME` (Active-LOW) | Boot Mode (`0`: Download Mode, `1`: SPI Boot) | Nhấn giữ BTN1 khi cấp nguồn làm ESP32 treo ở chế độ chờ nạp UART | Kéo lên `10kΩ` lên `3.3V`; chỉ đọc nút sau khi hoàn tất khởi tạo |
| **GCS (ESP32)** | `GPIO 2` | `TFT_DC` (ILI9342) | Boot Mode (phải thả nổi hoặc LOW khi `GPIO 0 = 0` để vào Download) | Mạch ngoài kéo cứng HIGH khi nạp code có thể cản trở vào Flash Download | Không gắn tụ/trở kéo lên cứng quá nhỏ trên `TFT_DC` |
| **GCS (ESP32)** | `GPIO 12` | `BTN2_RTH_HEADING` (Active-LOW) | `MTDI` chọn áp Flash (`0`: 3.3V, `1`: 1.8V) | Nếu bị kéo lên `3.3V` lúc boot sẽ ép Flash chạy `1.8V` gây sập nguồn / boot loop | Nút nối xuống `GND` (không kéo lên ngoài); kiểm tra eFuse `VDD_SDIO` 3.3V |
| **GCS (ESP32)** | `GPIO 15` | `LORA_NSS_PIN` (SX1278 CS) | `MTDO` điều khiển ROM Boot Log (`0`: im lặng, `1`: xuất log) | Kéo xuống LOW liên tục làm tắt log khởi động ROM | Trở kéo lên `10kΩ` giữ CS ở mức HIGH khi chưa chọn SPI |
| **USV (ESP32-S3)** | `GPIO 45` | `PIN_CO2_TRIGGER` (mặc định) | `VDD_SPI` voltage (`0`: 3.3V, `1`: 1.8V) | Cấp mức HIGH vào chân kích khi boot gây sai áp Flash 1.8V | Có `-DUSE_SAFE_ALT_PINOUT` chuyển sang `GPIO 48`; nếu dùng 45 phải có pull-down `10kΩ` xuống `GND` |
| **USV (ESP32-S3)** | `GPIO 46` | `PIN_SIREN_BUZZER` (mặc định) | Chip Boot Mode / ROM Print | Kéo HIGH đồng thời cùng GPIO 0 LOW làm sai chế độ boot | Có `-DUSE_SAFE_ALT_PINOUT` chuyển sang `GPIO 44`; mặc định dùng transistor/MOSFET có pull-down `10kΩ` |

### 2.2. Quy trình kiểm thử `[GCS-BOOT-STRAP]` trước khi ra hiện trường
1. **Đo tĩnh (chưa cấp nguồn)**: Dùng đồng hồ vạn năng đo trở kháng giữa `GPIO 12` (GCS) và `3.3V`, đảm bảo không bị chập hoặc kéo lên cứng. Trên USV S3, kiểm tra `GPIO 45`/`GPIO 46` có trở kéo xuống `GND` (hoặc cấu hình `-DUSE_SAFE_ALT_PINOUT`).
2. **Thử nghiệm nhấn giữ khi cấp nguồn**:
   - Lần lượt giữ `BTN1 (GPIO 0)` / `BTN2 (GPIO 12)` trong 2 giây rồi nhả khi bấm `EN/RESET`, quan sát Serial Monitor `115200 baud` tìm dòng log `[GCS-BOOT-STRAP]` báo mặt nạ bit strapping pins (`gcsBootStrapMask`).
   - Xác nhận trạng thái bình thường (không nhấn nút): ESP32 vào thẳng ứng dụng trong `< 1.5s`, `gcsBootStrapMask` không báo kẹt nút khi khởi động.

---

## 3. Phân tích Bus VSPI Dùng Chung trên Trạm Bờ (`TFT 27 MHz` + `LoRa 4 MHz`)

Theo cấu hình trong `platformio.ini` (`[env:esp32dev_gcs]`) và `src/ground_station/gcs_config.h`:
- **Đường dữ liệu dùng chung (VSPI)**: `SCLK = GPIO 18`, `MOSI = GPIO 23`, `MISO = GPIO 19`.
- **Thiết bị 1 — Màn hình TFT ILI9342**: `TFT_CS = GPIO 5`, `TFT_DC = GPIO 2`, `TFT_RST = GPIO 4`, xung nhịp `SPI_FREQUENCY = 27000000` (27 MHz), bật `-DSUPPORT_TRANSACTIONS=1`.
- **Thiết bị 2 — Module LoRa SX1278**: `LORA_NSS_PIN = GPIO 15`, `LORA_RST = GPIO 16`, `LORA_DIO0 = GPIO 17`, xung nhịp `LORA_SPI_FREQ_GCS_HZ = 4000000` (4 MHz).

### 3.1. Cơ chế chống xung đột & quy tắc bất biến
- Trong `src/ground_station/gcs_comms.cpp`, hàm `selectTFT()` / `SPISettings` luôn kéo `NSS` đối nghịch lên `HIGH` trước khi chuyển giao dịch SPI và **tuyệt đối không gọi `LoRa.end()`** (vì sẽ giải phóng bộ điều khiển VSPI đang phục vụ TFT).
- Tần số 4 MHz cho SX1278 giảm thời gian chiếm bus đọc FIFO xuống ~1/4 so với 1 MHz, giảm nguy cơ trễ ngắt `DIO0` khi màn hình TFT đang cập nhật khung 27 MHz.

### 3.2. Cách đo benchmark `[GCS-VSPI-BENCH]` & chỉ số `pkt_drop`
1. Cắm Trạm bờ vào máy tính qua USB Serial (`115200 baud`), bật chế độ cập nhật TFT liên tục (trang Telemetry/Horizon) và cho Phao USV phát ở `Profile 0` (chu kỳ `160 ms`, ~6 Hz).
2. Gửi lệnh benchmark qua Serial Monitor hoặc theo dõi log định kỳ `[GCS-VSPI-BENCH]` xuất thời gian giao dịch TFT (`us`), thời gian đọc/nạp FIFO LoRa (`us`), và bộ đếm gói rớt `gcsPktDropCount` (`pkt_drop`).
3. **Tiêu chuẩn đạt**: Tổng thời gian khóa bus VSPI mỗi khung vẽ nhỏ hơn chu kỳ giữa hai gói LoRa (`< 160 ms`), và tỷ lệ `pkt_drop` do tranh chấp SPI `< 1%` ở cự ly gần (`<= 20 m`).

---

## 4. SOP Chạy Thực Nghiệm & Công cụ Phân tích `tools/khkt_validation_suite.py`

### 4.1. Khởi tạo 6 bộ mẫu CSV trống (không chứa số liệu giả)
```bash
python tools/khkt_validation_suite.py --generate-templates data/khkt_experiments
```
Kiểm tra nhanh tính toàn vẹn thuật toán (chỉ là test tổng hợp trong RAM):
```bash
python tools/khkt_validation_suite.py --self-test
```

### 4.2. Quy trình 6 thực nghiệm chuẩn KHKT

#### Thực nghiệm 01 — Kiểm chứng Virtual DO (`01_virtual_do_validation.csv`)
- **Dụng cụ**: Máy đo DO quang học chuẩn cầm tay (độ phân giải 0.01 mg/L) + Phao USV.
- **Thao tác**: Đo đối chứng tối thiểu 20 điểm qua các dải nhiệt độ (buổi sáng sớm đến trưa) và độ đục/TDS khác nhau (nước ngọt đến nước lợ nhẹ nếu thử trong bể pha chuẩn). Ghi cặp `temp_c, tds_ppm, ph, ntu, ref_do_mgl, virtual_do_mgl`.
- **Phân tích**:
  ```bash
  python tools/khkt_validation_suite.py --suite virtual_do --csv data/khkt_experiments/01_virtual_do_validation.csv
  ```
- **Chỉ số xuất**: Hệ số hồi quy OLS (`slope`, `intercept`, `r2`), `mae`, `rmse`, `bias`, `max_abs_err`, dải `temp_range` & `tds_range`.

#### Thực nghiệm 02 — Tối ưu ngưỡng kép RTCA chống bọt khí (`02_rtca_raw_labeled.csv`)
- **Dụng cụ**: Đầu dò pH/NTU nhúng nước sạch, bơm sục bọt khí ngắn (1–2 mẫu xung nhiễu -> gắn nhãn `bubble`), và pha dung dịch axit/kiềm nhẹ tạo biến động thật kéo dài (>= 5 mẫu -> gắn nhãn `anomaly`), trạng thái nền gắn nhãn `normal`.
- **Dữ liệu nguồn**: Ghi chuỗi `RAW_RTCA,` từ Serial log của Phao USV.
- **Phân tích**:
  ```bash
  python tools/khkt_validation_suite.py --suite rtca --csv data/khkt_experiments/02_rtca_raw_labeled.csv
  ```
- **Chỉ số xuất**: Bộ tham số tối ưu `(inst_delta, cum_thresh, min_streak)`, `fpr`, `fnr`, `precision`, `recall`, `f1`.

#### Thực nghiệm 03 — Khảo sát cách ly vòng đất Ground-Loop 3 chế độ (`03_ground_loop_3modes.csv`)
- **Dụng cụ**: Đầu dò pH và TDS nhúng cùng một cốc/bể dung dịch chuẩn pH 7.00.
- **Thao tác**: Ghi tối thiểu 30 mẫu/chế độ cho 3 chế độ: `tds_off` (rút/tắt kích thích TDS — làm chuẩn nền), `tds_continuous` (cấp nguồn TDS liên tục gây nhiễu dòng rò sang điện cực pH), và `tds_mux_ads1115` (luân phiên nguồn/đo qua ADS1115 `0x48` & MOSFET cách ly).
- **Phân tích**:
  ```bash
  python tools/khkt_validation_suite.py --suite ground_loop --csv data/khkt_experiments/03_ground_loop_3modes.csv --plot-dir data/khkt_plots
  ```
- **Chỉ số xuất**: `mean`, `std`, độ trôi `drift` so với `tds_off`, và tỷ lệ giảm trôi `drift_reduction_pct`.

#### Thực nghiệm 04 — Đo kiểm LoRa 5 Profile × 4 Cự ly & Chuyển mạch 4G (`04_lora_rf_distance.csv`)
- **Thao tác**: Kiểm thử trên bờ/mặt hồ ở 4 cự ly tăng dần (ví dụ `50m, 150m, 300m, 600m`) với 5 cấu hình sóng (`LORA_PROF:0..4`, có bật/tắt `adr`). Ghi `tx_count`, `rx_count`, `mean_rssi_dbm`, `mean_snr_db`, `payload_bytes`, `duration_s` và thời gian chuyển sang 4G khi tháo ăng-ten/tắt LoRa (`lora_to_4g_switch_delay_ms`, mục tiêu quanh ngưỡng `LORA_FALLBACK_4G_MS = 5000 ms`).
- **Phân tích**:
  ```bash
  python tools/khkt_validation_suite.py --suite lora_rf --csv data/khkt_experiments/04_lora_rf_distance.csv
  ```
- **Chỉ số xuất**: `mean_rssi`, `mean_snr`, `packet_loss_pct`, thông lượng hiệu dụng `effective_bps`, thống kê độ trễ chuyển mạch 4G (`mean_ms`, `p95_ms`, `max_ms`).

#### Thực nghiệm 05 — Đánh giá Vision AI mặt nước & Độ trễ End-to-End (`05_water_vision_eval.csv`)
- **Thao tác**: Phát video/khung hình thực tế từ ESP32-CAM qua `/api/cam_stream` tới `public/omni_vision_ai.js` dưới các điều kiện `clarity` (`clear`, `turbid`) và `lighting` (`day`, `glare`, `dusk`). Ghi nhãn thật `gt_person`, dự đoán `pred_person`, `conf`, `threshold_used` (ngưỡng động `calcDynamicConfidenceThreshold`), và độ trễ từ lúc khung hình tới trình duyệt (`lastFrameArrivalPerfMs`) đến khi chốt cảnh báo (`e2e_latency_ms`).
- **Phân tích**:
  ```bash
  python tools/khkt_validation_suite.py --suite vision --csv data/khkt_experiments/05_water_vision_eval.csv
  ```
- **Chỉ số xuất**: `precision`, `recall`, `f1` toàn cục, phân rã theo `clarity/lighting`, và `e2e_avg_ms`, `e2e_p95_ms`, `e2e_max_ms`.

#### Thực nghiệm 06 — Ngân sách Năng lượng INA219 & Thời lượng Tự hành (`06_ina219_energy_profile.csv`)
- **Dụng cụ**: Hai cảm biến `INA219` I2C (`0x40` Solar, `0x41` Boost/tải) kết hợp `ACS712` đo tải động cơ L298N.
- **Thao tác**: Đo riêng từng phân hệ (`esp32_s3_core`, `lora_ra02`, `sim_a7680c`, `esp32_cam`, `motor_775`, `servo_winch`) ở các trạng thái `idle`, `active`, `stall` cùng hệ số chu kỳ làm việc (`duty_cycle` trong `0..1`).
- **Phân tích** (pin chuẩn 3S2P `5200 mAh × 11.1 V = 57.72 Wh`):
  ```bash
  python tools/khkt_validation_suite.py --suite energy --csv data/khkt_experiments/06_ina219_energy_profile.csv --bat-wh 57.72 --solar-wh-day 35.0 --plot-dir data/khkt_plots
  ```
- **Chỉ số xuất**: `mean_w` / `mean_ma` từng thành phần, công suất trung bình toàn hệ `avg_system_w`, thời lượng pin thuần `autonomy_hours`, và thời lượng có hỗ trợ Solar `solar_assisted_hours` (hoặc trạng thái tự bền vững `solar_sustainable`).

---

## 5. Kiến trúc Tự phục hồi GCS & Circuit Breaker (Track 4)

- **`gcs_web_server.py`**:
  - Luồng daemon `heartbeat_writer_thread` ghi nguyên tử `data/gcs_server_heartbeat.json` mỗi `3s` (`pid`, `ts`, `uptime_s`, `threads`, `rss_mb`, `rx_seq`).
  - Endpoint `GET /api/health` trả `pid`, `uptime_s`, `threads`, `rss_mb`, `serial_rx_age_s`, `queue_len`.
  - `/api/cmd` hỗ trợ bật/tắt ADR (`adr` -> `ADR:1` / `ADR:0`) và hiệu chuẩn pH 3 điểm (`401` / `686` / `700` / `918` / `920` -> `CMD:918,90,20`).
- **`chemstation_auto_healer.py`**:
  - Kiểm tra đồng thời `/api/health`, tuổi `gcs_server_heartbeat.json` (`> 20s` khi trùng `pid` -> phát hiện deadlock), và giới hạn bộ nhớ RSS (`> 512 MB` -> phát hiện rò rỉ bộ nhớ).
  - **Circuit Breaker**: Tối đa `5` lần khởi động lại trong cửa sổ trượt `300s`; nếu vượt ngưỡng chuyển sang trạng thái `OPEN` với thời gian nghỉ hàm mũ `180s -> 360s -> 600s`, chỉ đóng lại `CLOSED` sau khi server duy trì khỏe mạnh liên tục `>= 120s`.

---

## 6. Nâng cấp `PRO_UPGRADE_SERIES ("5.2-PRO-ULTIMATE")` trên nền `5.0-SOLAR-SONAR-PRO`

- **Truyền thông & Hot-Plug RF**: Gói nhị phân **86-byte `UsvBinaryTelemetryV5`** (`< 35 ms` @ `SF7 / 500 kHz`), lệnh `CMD:40` (**Reverse Debris Clear**) và `CMD:41` (**Binary Mode**), cùng **Hot-Plug LoRa SX1278** tự thăm dò `RegVersion 0x42 == 0x12` để phục hồi nóng bus SPI.
- **Trạm Bờ & Thủy văn nâng cao**: **TFT 7-Page PRO HUD (20 commands)** kèm **4-line GCS Fault Log**; nội suy **pH 3-Point Lagrange Quadratic + Nernst** (`evalPh3PointQuadraticNernst`), lọc **Velocity-Adaptive RTCA**, **Smart Bottom-Finding (`CT1`)**, **Dead-Reckoning**, **DP PWM Burst**, và **4-Tier LiPo Protection**.
- **Camera AI, Nhiệt IR & WebGL**: **ESP32-CAM** cung cấp `/thumb` + `/thermal`, hỗ trợ tùy chọn **I2C Thermal IR** (`AMG8833 0x69` / `MLX90640 0x33`), kết hợp **WebGL Digital CPL Polarizer & Ironbow Thermal Shader**, **Polygon Lawnmower + Geofence**, **HMAC-32 + Gamepad API**.
- **Vận hành & Kiểm chứng**: **Auto-Healer v2.0 SQLite Vault** lưu vết sự cố và phục hồi dịch vụ, **28 Unit Tests** tự động, và tài liệu chi tiết tại [Hồ sơ Thiết kế PRO & 6 Thực nghiệm KHKT](./HO_SO_THIET_KE_PRO_VA_6_THUC_NGHIEM_KHKT.md).
