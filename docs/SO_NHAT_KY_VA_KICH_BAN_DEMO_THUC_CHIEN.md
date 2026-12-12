# SỔ NHẬT KÝ NGHIÊN CỨU, QUY TRÌNH ĐO THẬT & KỊCH BẢN DEMO BÀN CHẤM THI KHKT (LĨNH VỰC 10)

Tài liệu này giúp bạn biến toàn bộ phần trình bày trước Hội đồng Giám khảo thành **bằng chứng sống 100% thực tế** — không dùng số liệu giả, không dùng chế độ mô phỏng ảo.

---

## PHẦN A. KHUNG GHI SỔ NHẬT KÝ NGHIÊN CỨU VIẾT TAY (LOGBOOK)

Theo Thông tư `84/2026/TT-BGDĐT`, mỗi thành viên phải ghi tay (hoặc dán ảnh in + ký xác nhận cùng Giáo viên hướng dẫn) lộ trình thực hiện và **những lỗi hỏng đã sửa**:

| Mốc thời gian | Hạng mục thực hiện | Sự cố / Sai số thực tế gặp phải (Rất quan trọng!) | Cách khắc phục & Minh chứng dán kèm |
| :--- | :--- | :--- | :--- |
| **01/08 – 15/08** | Khảo sát ao nuôi cá & vườn tại Trảng Bom, Đồng Nai | Bút đo cầm tay chỉ nhúng sâu ~10 cm mặt nước, không phát hiện lớp bùn/nước thiếu oxy dưới đáy > 1.5 m | Ghi tên hộ dân / địa chỉ ao khảo sát + chữ ký xác nhận; chốt thiết kế tời qua giếng chữ U |
| **20/08 – 10/09** | Gia công khung Catamaran 2 ống PVC xám & giàn khung trắng | Khi thả lồng cảm biến thử lần đầu, cáp bị gió thổi lệch va nhẹ về phía chân vịt; trọng tâm pin đặt lệch làm nghiêng mũi | Khoét hốc chữ U (giếng thả tời) ở sàn trắng giữa hai phao PVC; đưa Pin LiPo 3S về đúng trọng tâm giữa |
| **15/09 – 05/10** | Đấu nối bo mạch ESP32-S3, L298N, GY-271, pH/TDS | (1) La bàn GY-271 đặt gần dây nguồn động cơ 775 bị nhiễu hướng nhảy ±15°; (2) Nhúng pH và TDS chung xô làm số pH bị trôi | (1) Nâng GY-271 & GPS lên cột trụ Trước–Trái; (2) Viết máy trạng thái ghép kênh 4 pha 1700 ms (`sensors_water.cpp`) |
| **10/10 – 30/10** | Ghép màn hình TFT 2.0" ILI9342 chung bus VSPI với LoRa SX1278 | Màn hình vẽ nhanh 27 MHz làm treo thanh ghi thu SX1278; đèn Flash ESP32-CAM sáng tối đa gây sụt áp Brownout | Khóa bus VSPI trên Core 1 (`27 MHz / 4 MHz`), viết `checkAndRecoverGcsLoRa()` đạt `tft_ms=54 ms, drop=0`; hạ Flash PWM 180/255 |
| **01/11 – 19/11** | Kiểm thử toàn diện & bảo vệ chân khởi động | Phát hiện `U0TXD (GPIO 43)` băm xung boot vào cầu H `L298N` và nút `BTN2 (GPIO 12)` dễ kẹt | Ép kéo LOW đầu `setup()`, thêm `btnHwSafe[]` & `gcsBootStrapMask`, test đạt **67/67** bài kiểm thử tự động |
| **Từ 20/11 – nay** | Đo đạc thực địa đối chứng (`TN1`–`TN6`) tại Trảng Bom | Dán **bản in 6 tệp CSV đo thật**, độ dốc điện cực `phSlopePct` thực đo và ảnh chụp 2 khung giờ 14h00 & 05h30 | Chạy `tools/khkt_validation_suite.py` ra bảng `Mean`, `SD`, `RMSE`, $R^2$ |

---

## PHẦN B. QUY TRÌNH 90 PHÚT LẤY BỘ SỐ LIỆU THẬT 100% TỪ PHẦN CỨNG

6 tệp CSV mẫu chuẩn hóa đã được khởi tạo sẵn tại thư mục: `docs/du_lieu_thuc_dia/`.

1. **Bước 1 — Đo độ dốc điện cực pH thật (3 gói đệm pH `4.01 – 6.86 – 9.18`):**
   - Cắm phao `ESP32-S3` qua USB hoặc đọc trên trang `/diag`.
   - Rửa sạch đầu dò bằng nước cất/nước lọc tinh khiết, thấm khô nhẹ bằng giấy mềm rồi nhúng lần lượt 3 cốc đệm chuẩn.
   - Chép lại nguyên văn giá trị `phSlopePct` và `zeroOffsetMv` thực tế của cây điện cực (ví dụ `93.4%`, `+11.5 mV`) — **không làm tròn thành 100%**.

2. **Bước 2 — Lấy bằng chứng thực nghiệm vòng đất `pH–TDS` (`03_ground_loop_3modes.csv`):**
   - Nhúng cả đầu dò `pH` và đầu dò `TDS` vào chung 1 xô nước ao (hoặc nước pha phân NPK/muối loãng).
   - Bật ghi Serial `RAW_RTCA:1` ghi `N = 20` mẫu ở mỗi chế độ: (a) Chỉ bật pH; (b) Cấp nguồn cả pH và TDS cùng lúc; (c) Chạy ghép kênh 4 pha `1700 ms`.
   - Chạy lệnh phân tích thống kê thật:
     ```powershell
     python tools\khkt_validation_suite.py --suite ground_loop --csv docs\du_lieu_thuc_dia\03_ground_loop_3modes.csv
     ```

3. **Bước 3 — Lấy dữ liệu phân tầng ao nuôi thật lúc `14h00` và `05h30` (`01_virtual_do_validation.csv`):**
   - Dùng bút đo pH/TDS cầm tay + bộ test giọt oxy `DO` (hoặc máy đo đối chứng nếu mượn được từ phòng thí nghiệm trường/trạm thủy sản) đo song song với phao tại 3 tầng `0.3 m – 1.0 m – 1.8 m`.
   - Xuất file CSV trực tiếp từ Web Dashboard qua nút **Xuất CSV Phân Tầng** (`/api/export/stratified_csv`), điền cột đối chứng và chạy:
     ```powershell
     python tools\khkt_validation_suite.py --suite virtual_do --csv docs\du_lieu_thuc_dia\01_virtual_do_validation.csv
     ```

4. **Bước 4 — Thử cự ly LoRa & chuyển mạch `Tri-Link` ngoài trời (`04_lora_rf_distance.csv`):**
   - Một người đứng tại bờ cầm Trạm bờ `ESP32 + TFT` + Laptop mở trang `/diag`. Người kia mang Phao đi bộ dần ra các mốc `20 m` (Wi-Fi), `100 m`, `250 m`, `400 m` (LoRa 86B).
   - Ghi đúng chỉ số `RSSI`, `SNR`, số gói mất (`drop`), và thời điểm bộ đếm `ho_cnt` (Handover) tăng khi tự chuyển từ Wi-Fi sang LoRa. Chạy:
     ```powershell
     python tools\khkt_validation_suite.py --suite lora_rf --csv docs\du_lieu_thuc_dia\04_lora_rf_distance.csv
     ```

---

## PHẦN C. KỊCH BẢN DEMO SỐNG 3 PHÚT NGAY TẠI BÀN CHẤM THI (KHÔNG CHẠY DEMO ẢO)

Chuẩn bị tại gian trưng bày 1 **ống nhựa trong / bình trụ cao ~70 cm** đổ sẵn 2 lớp nước thật: lớp đáy lắng một ít bùn + nước trà đặc pha giấm nhẹ (`pH ~5.2`, `NTU cao`), lớp trên rót nhẹ nước máy trong (`pH ~7.1`, `NTU thấp`).

* **Phút 0:00 – 0:50 (Chứng minh Cơ khí Giếng chữ U & Cắt lớp 3 độ sâu thật):**
  * Đặt nguyên khung phao Catamaran trên giá đỡ ngay trên miệng ống nước trong (hoặc đặt bên cạnh bồn nước), mở **Trạm bờ `ESP32` màn hình `TFT 2.0"`** (không nối Internet).
  * Bấm nút kích hoạt chu trình tời: dây thả lồng cảm biến đi qua hốc chữ U, chỉ số `pH` và `NTU` nhảy biến thiên rõ rệt khi chạm lớp nước đáy đục, đến đáy kích công tắc hành trình `CT1` và **tự nhấc nhẹ `5 cm` chống lún bùn** ngay trước mắt Giám khảo.
* **Phút 0:50 – 1:45 (Chứng minh Triết lý `Zero-Fake-Data` & An toàn mạch):**
  * Mời 1 Giám khảo **tự tay rút 1 giắc cắm cảm biến pH hoặc nhiệt độ DS18B20** khỏi hộp mạch.
  * Chỉ lên màn hình TFT (Trang ma trận 16 linh kiện) và `/diag`: ô linh kiện lập tức chuyển **Đỏ (`HO MACH / CHUA CAM`)**, chứng minh thuật toán phát hiện trở kháng ADC hoạt động thật 100%, không hề gán giá trị giả.
* **Phút 1:45 – 2:30 (Chứng minh `VSPI`, `LoRa 433 MHz` & `Digital CPL` chống lóa):**
  * Ngắt kết nối Wi-Fi giữa Trạm bờ và Phao: sau ~`1.5 giây`, giao thức `Tri-Link` tự động chuyển sang sóng `LoRa 433 MHz` (hiển thị gói `86B`, `RSSI/SNR` thật trên TFT với `drop = 0`), và có thể bấm nút **Chụp LoRa** nhận ảnh từ `ESP32-CAM` qua sóng `LoRa 433 MHz`.
  * Dùng đèn Flash điện thoại rọi xiên thẳng vào khay nước trước mặt `ESP32-CAM`, bật/tắt nút **Lọc Phân Cực `CPL`** trên Web (`http://192.168.4.1`) để Giám khảo thấy trực tiếp vệt chói trắng biến mất để lộ vật thể dưới nước.
* **Phút 2:30 – 3:00 (Thẳng thắn tự đánh giá Lĩnh vực 10):**
  * Tự tin chỉ ra 2 nâng cấp phần cứng tiếp theo nếu chuyển sang PCB công nghiệp 4 lớp (gắn nguồn cách ly `B0505S` + đọc vi sai `ADS1115` cho nước mặn và đốt eFuse chân `GPIO 12`). Hội đồng đánh giá cực cao thái độ trung thực khoa học này.
