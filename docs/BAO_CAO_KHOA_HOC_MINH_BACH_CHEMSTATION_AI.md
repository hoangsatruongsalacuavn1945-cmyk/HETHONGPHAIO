**BÁO CÁO KHOA HỌC KỸ THUẬT ĐỘC LẬP — MÃ TÀI LIỆU: SR-1.1 (BẢN ĐẦY ĐỦ 10 HÌNH MINH HỌA CHI TIẾT)**
NGÀY PHIÊN BẢN: 06/12/2026  |  COMMIT THAM CHIẾU: 3184a45  |  CẤU TRÚC CHUẨN IMRAD

# Thiết kế và đánh giá kỹ thuật hệ thống phao tự hành quan trắc chất lượng nước đa tầng dùng truyền thông ba tầng Wi-Fi/LoRa/4G: Báo cáo khoa học có phân cấp mức độ bằng chứng

- Nhóm tác giả: ..................................................   |   Lớp / Đơn vị: ..................................................
- Trường: ..................................................   |   Giáo viên hướng dẫn: ..................................................
- Địa bàn khảo sát bối cảnh: Huyện Trảng Bom, Tỉnh Đồng Nai   |   Lĩnh vực đối chiếu: Điện – Điện tử – Viễn thông & IoT

> **Tóm tắt (Tiếng Việt):** Bối cảnh: Hiện tượng phú dưỡng và phân tầng nhiệt tại các ao hồ nuôi trồng thủy sản ở khu vực Trảng Bom (Đồng Nai) thường gây suy kiệt oxy hòa tan (DO) ở tầng nước đáy (1–5 m), trong khi các bút đo thủ công chỉ tiếp cận tầng mặt còn các hệ thống quan trắc công nghiệp có chi phí ước tính từ hàng trăm triệu đồng trở lên. Mục tiêu: Thiết kế, chế tạo và đánh giá minh bạch hệ thống phao tự hành (USV) đa tầng kết hợp trạm điều khiển mặt đất (GCS) với giao thức truyền thông ba tầng Wi-Fi Direct / LoRa 433 MHz / SIM 4G LTE và cơ chế xác thực mật mã nhẹ. Phương pháp: Phao dùng khung Catamaran 2 ống PVC xám, giàn khung trắng đỡ tấm pin Solar và giếng thả tời chữ U, tích hợp ESP32-S3, ADC 16-bit ADS1115 (0x48), tách pha đo pH–TDS chu kỳ 1700 ms, nội suy Nernst 3 điểm, lọc Kalman–RTCA, khung nhị phân 86 byte (UsvBinaryTelemetryV5), đồng bộ bus VSPI (27/4 MHz) với 3 Sprite trên TFT ILI9342, và xác thực Keyed CRC-8 + HMAC-32. Kết quả đã kiểm chứng: Nạp firmware thành công trên 3 bo mạch vật lý (COM9, COM10, COM14); đo bench VSPI trên GCS ghi nhận tft_ms = 54 ms, tft_max = 60 ms, drop = 0 ở chu kỳ 350 ms [M1]; 67/67 kiểm thử hồi quy phần mềm đạt và 6/6 bộ phân tích synthetic đạt [M2]; phân tích Semtech cho Airtime khung 86B là 37.952 ms ở P0, giảm 61.8% so với CSV 220B = 99.392 ms [M3]. Giới hạn: Toàn bộ 6 thực nghiệm thực địa (TN1–TN6) hiện ở trạng thái chưa đo thực tế ngoài hồ [M4]; chân MOSFET tách pha mặc định đặt -1; ADS1115 đang đọc single-ended và payload RF chưa mã hóa bảo mật.

*Abstract: This scientific report presents an evidence-graded technical design and transparent evaluation of an autonomous multi-depth water-quality monitoring buoy (USV) and ground control station (GCS) utilizing a tri-link Wi-Fi UDP / LoRa 433 MHz / 4G LTE communication architecture. Designed around an affordable dual-pontoon PVC catamaran frame with an upper solar gantry and a U-shaped winch moonpool, the system integrates an ESP32-S3 buoy controller, an ESP32-CAM vision node, and an ESP32 + 2.0-inch ILI9342 TFT ground station. Key engineering mechanisms include a 4-phase 1700 ms pH–TDS time-multiplexing guard, 3-point Lagrange–Nernst pH calibration, velocity-adaptive Kalman/RTCA filtering, an 86-byte packed binary telemetry frame (UsvBinaryTelemetryV5) authenticated via Keyed CRC-8 and HMAC-32, and Core-1-isolated VSPI bus arbitration (27 MHz TFT / 4 MHz LoRa). To maintain strict scientific integrity, all claims are explicitly tagged by four evidence tiers: [M1] physical hardware bench measurements (three-board flash verification; GCS VSPI benchmark showing 54 ms draw time, 60 ms max, and 0 dropped packets over a 350 ms refresh cycle), [M2] automated software verification (67/67 unit/integration tests passing and 6 synthetic pipeline self-tests), [M3] analytical derivations (Semtech P0 Time-on-Air of 37.952 ms vs. 99.392 ms for 220 B CSV, a 61.8% airtime reduction), and [M4] pending field experiments (TN1–TN6 templates remain unpopulated). Known hardware limitations, strapping-pin boot hazards, anti-replay edge cases, and prior documentation errata are fully disclosed alongside complete reproducibility scripts.*

**Từ khóa: Phao tự hành mặt nước (USV); Quan trắc đa tầng; Cách ly vòng đất pH–TDS; Truyền thông Tri-Link; LoRa SX1278; Giao thức nhị phân 86 byte; HMAC-32; Chia sẻ bus VSPI; Minh bạch bằng chứng.  |  Keywords: Unmanned Surface Vehicle; Stratified Water Monitoring; Tri-Link Handover; LoRa Binary Telemetry; VSPI Arbitration; Evidence Grading.**


### DANH MỤC HÌNH MINH HỌA (LIST OF FIGURES)


| Số hiệu | Nội dung tóm tắt hình minh họa | Vị trí | Nguồn dữ liệu / Mức bằng chứng |
| :--- | :--- | :--- | :--- |
| Hình 1 | Sơ đồ khối kiến trúc phần cứng 3 vi điều khiển & kênh truyền thông Tri-Link | Mục 3.2 | Tổng hợp từ mã nguồn & sơ đồ mạch |
| Hình 2 | Đối chiếu thực tế: Khung Catamaran PVC, Testboard TFT–LoRa (-21 dB) & CAD 3D | Mục 3.2 | Ảnh chụp vật lý thật [M1] & mô hình 3D |
| Hình 3 | Sơ đồ phân bổ chân GPIO, bus ngoại vi & cảnh báo Strapping trên 3 vi điều khiển | Mục 3.2 | Đối chiếu trực tiếp config_pins.h & gcs_config.h |
| Hình 4 | Giản đồ xung ghép kênh cách ly pH–TDS 4 pha (1700 ms) & quản trị bus VSPI | Mục 3.3 | sensors_water.cpp & gcs_comms.cpp ([M1] 54 ms / 0 drop) |
| Hình 5 | Lưu đồ máy trạng thái Tời tìm đáy 3 tầng & Bảo vệ Pin LiPo 3S theo 4 ngưỡng cell | Mục 3.3 | winch_ctrl.cpp, failsafe_power.cpp & usv_common.h |
| Hình 6 | Bản đồ byte cấu trúc 86B (UsvBinaryTelemetryV5) & Quy trình xác thực 3 cổng HMAC-32 | Mục 3.5 | include/usv_common.h (static_assert 86B [M2]) |
| Hình 7 | Lưu đồ chuyển mạch Tri-Link & Giải tích Airtime 5 bậc ADR (P0–P4) gói 86B | Mục 3.4 | comms_lora_4g.cpp & Semtech AN1200.13 [M3] |
| Hình 8 | Ảnh chụp thực tế hệ sinh thái Web SCADA Zero-Fake-Data, Cloud 4G & CAD 3D | Mục 3.7 | Ảnh chụp trình duyệt live (public/*.html) |
| Hình 9 | Tổng hợp đánh giá định lượng: Airtime Semtech [M3], VSPI COM14 [M1] & Nernst | Mục 4.1 | Kết hợp [M1] COM14 + giải tích [M3] |
| Hình 10 | Ma trận phân cấp 4 mức bằng chứng [M1]–[M4], trạng thái H1–H4 & lộ trình nâng cấp | Mục 6 & 8 | Tổng hợp kiểm chứng [M1]–[M4] & 8 giới hạn đã biết |


## 1. ĐẶT VẤN ĐỀ


### 1.1. Bối cảnh thực tiễn và bài toán thủy văn tại địa phương

Hoạt động công nghiệp hóa, đô thị hóa và thâm canh nông – thủy sản tại các lưu vực sông, hồ chứa ở tỉnh Đồng Nai (điển hình là địa bàn huyện Trảng Bom) làm gia tăng lượng hợp chất Nitơ (N), Photpho (P) và chất hữu cơ hòa tan xả vào thủy vực. Khi quá trình phú dưỡng kích thích tảo phát triển quá mức rồi tàn rụi, vi sinh vật phân hủy xác hữu cơ tiêu thụ mạnh Oxy hòa tan (DO), đặc biệt tập trung ở tầng nước đáy có độ sâu từ 1 m đến 5 m nơi lắng đọng bùn thải và ít chịu khuấy trộn bởi gió. Hiện tượng phân tầng nhiệt vào mùa nắng nóng tiếp tục ngăn cản sự trao đổi khí giữa tầng mặt giàu oxy với tầng đáy, tạo nên các vùng thiếu khí đột ngột gây chết thủy sản hàng loạt, như đã được phản ánh qua các sự cố tại hồ Sông Mây (Báo Tuổi Trẻ, 01/05/2024), lòng hồ Trị An (Báo Lao Động, 05/2024) và các khuyến cáo kỹ thuật của Báo Nông Nghiệp Việt Nam (2024).

Song song với nuôi trồng thủy sản, nhiều nông hộ sử dụng cùng nguồn nước ao hồ cho mục đích tưới tiêu cây trồng. Bài toán sử dụng nước mang tính đối xứng ngược: nước có hàm lượng chất hữu cơ cao làm tụt oxy đáy lại giàu dinh dưỡng sinh học cho cây trồng nếu độ pH và tổng chất rắn hòa tan (TDS) nằm trong ngưỡng an toàn; ngược lại, nước nhiễm phèn (pH thấp) hoặc nhiễm mặn (TDS cao) sẽ làm cháy rễ và hư hại cây trồng. Về mặt công cụ đo đạc, khoảng trống thị trường hiện hữu nằm giữa một cực là các bút đo cầm tay thủ công (chỉ đo bề mặt, rời rạc, đòi hỏi người dân trực tiếp tiếp cận vùng nước sâu) và cực kia là các trạm phao tự động hoặc tàu khảo sát công nghiệp nhập khẩu (ước lượng tham khảo từ vài trăm triệu đến nhiều tỷ đồng, không phù hợp khả năng đầu tư của nông hộ).


### 1.2. Câu hỏi nghiên cứu (RQ1–RQ3) và Giả thuyết kỹ thuật (H1–H4)

Nghiên cứu này hướng tới trả lời ba câu hỏi kỹ thuật có thể kiểm chứng định lượng:

- RQ1 (Đo lường & Tín hiệu): Cơ chế ghép kênh phân chia thời gian 4 pha (1700 ms) kết hợp nội suy bậc hai Nernst 3 điểm và bộ lọc RTCA thích ứng vận tốc kiểm soát trôi điện thế pH–TDS và nhiễu gai động học ở mức độ nào?
- RQ2 (Viễn thông & Tài nguyên nhúng): Việc đóng gói khung nhị phân 86 byte (UsvBinaryTelemetryV5), chuyển mạch Tri-Link và trọng tài giao dịch SPI Transactions (27 MHz / 4 MHz trên Core 1) đạt thời gian chiếm sóng LoRa, tỷ lệ rớt gói trên bus VSPI chung và độ trễ chuyển mạch bao nhiêu?
- RQ3 (An toàn & Tính minh bạch): Chuỗi xác thực hai lớp Keyed CRC-8 + HMAC-SHA256-32 và bộ đệm ngoại tuyến LittleFS/SQLite xử lý tính toàn vẹn dữ liệu và các điều kiện lỗi biên như thế nào?
Từ ba câu hỏi trên, bốn giả thuyết kỹ thuật (H1–H4) được thiết lập trước khi thực hiện kiểm thử thực địa nhằm tránh thiên kiến xác nhận (confirmation bias) sau thực nghiệm:


| Mã giả thuyết | Phát biểu giả thuyết kỹ thuật cần kiểm chứng | Tiêu chí chấp nhận / bác bỏ dự kiến | Trạng thái hiện tại (tính tới 06/12/2026) |
| :--- | :--- | :--- | :--- |
| H1 | Ghép kênh thời gian 4 pha (800/150/600/150 ms) làm giảm độ trôi điện áp đo pH khi nhúng chung bể với đầu dò TDS có cấp nguồn so với đo đồng thời không tách pha. | |ΔpH| khi bật MUX 4 pha nhỏ hơn có ý nghĩa thống kê so với cấp nguồn đồng thời (TN3). | [M4] Chưa kiểm định thực địa (cần gắn MOSFET ngoài vào PIN_PH_PWR_EN / PIN_TDS_PWR_EN). |
| H2 | Đóng gói khung nhị phân cố định 86 byte (UsvBinaryTelemetryV5) cắt giảm từ 60% trở lên thời gian chiếm sóng LoRa (Airtime) tại Profile 0 (SF7 / 500 kHz) so với khung ASCII CSV ~220 byte. | Mức giảm Airtime >= 60.0% theo công thức chuẩn Semtech AN1200.13. | Được ủng hộ ở mức [M3] (37.952 ms so với 99.392 ms, giảm 61.8%) và khớp cấu trúc ở mức [M2]. |
| H3 | Cô lập truy cập bus VSPI trên Core 1 kèm khóa chọn chip CS và 3 Sprite vùng giữ tỷ lệ rớt gói LoRa trên trạm bờ GCS bằng 0 ở chu kỳ vẽ TFT 350 ms. | gcsPktDropCount == 0 và thời gian vẽ TFT không gây tràn FIFO 256B của SX1278. | Được ủng hộ sơ bộ ở mức [M1] qua 1 phiên đo trên bàn (COM14: tft_ms=54, tft_max=60, drop=0). |
| H4 | Cơ chế Tri-Link Handover chuyển từ Wi-Fi UDP sang LoRa 433 MHz trước ngưỡng ngắt an toàn động cơ FAILSAFE_TIMEOUT_MS = 2800 ms, không làm khựng tàu ngoài thực địa. | Thời gian chuyển mạch đo thực tế < 2800 ms và không kích hoạt dừng động cơ ngoài ý muốn (TN4). | Thiết kế tham số thỏa (1500 ms < 2800 ms), nhưng [M4] chưa kiểm định ngoài thực địa. |


## 2. TỔNG QUAN VÀ ĐỐI SÁNH GIẢI PHÁP

Bảng 2.1 đối sánh kiến trúc đề xuất với ba nhóm thiết bị quan trắc mặt nước phổ biến trên thị trường dựa trên tài liệu kỹ thuật công khai. Các số liệu về chi phí thương mại trong bảng là mức ước lượng tham khảo từ các khảo sát thị trường thứ cấp nhằm định vị bài toán giá thành, không phải báo giá đấu thầu đã kiểm chứng từ nhà sản xuất.


| Tiêu chí kỹ thuật | Phao quan trắc cố định (vd. NexSens CB / LG Sonic) | Tàu khảo sát công nghiệp (vd. OceanAlpha SL20) | Tàu lấy mẫu thả tầng (vd. Agistar / InterSeA USV) | Hệ thống nghiên cứu (ChemStation AI v5.0) |
| :--- | :--- | :--- | :--- | :--- |
| Phân loại & Cơ động | Neo cố định 1 tọa độ, không tự hành | USV tự hành theo lộ trình GPS lập trình sẵn | USV tự hành tới điểm lấy chai mẫu nước | USV tự hành Catamaran PVC (Manual, Hold, DP, Lawnmower, RTH) |
| Khả năng đo theo chiều sâu | Cảm biến gắn tĩnh tại một hoặc vài mốc cố định | Chủ yếu đo tầng mặt / sonar địa hình đáy | Lấy mẫu vật lý ở độ sâu đặt trước, chờ phân tích lab | Tời MG996R tự hạ 3 độ sâu (0.3/1.0/1.8 m) + CT1/CT2 [hiện chỉ tiêu DO ước lượng] |
| Kiến trúc truyền thông | LoRaWAN hoặc 4G đơn kênh theo gói thương mại | RF băng rộng chuyên dụng tầm trung/xa | Telemetry cơ bản kết hợp lưu trữ cục bộ | Tri-Link (Wi-Fi UDP 20Hz / LoRa 86B / 4G SSL) + Hộp đen LittleFS |
| Mức chi phí (ghi chú) | Ước lượng tham khảo > 100 triệu đồng | Ước lượng tham khảo vài trăm triệu – tỷ đồng | Ước lượng tham khảo > 200 triệu đồng | Nguyên mẫu linh kiện phổ thông, mã nguồn mở (chưa tính chi phí công nghiệp hóa PCB) |


## 3. VẬT LIỆU VÀ PHƯƠNG PHÁP


### 3.1. Nền tảng phần cứng thực tế và phân loại linh kiện

Nguyên mẫu vật lý được chế tạo trên khung phao đôi hai thân (Catamaran) sử dụng hai ống nhựa PVC xám bịt kín hai đầu làm phao nổi song song, liên kết qua giàn khung ống nhựa PVC/PPR trắng gồm bốn trụ đứng đỡ hai thanh xà ngang gác tấm pin mặt trời Solar PV 12–18V ở phía trên (tạo mái che nắng mưa tự nhiên cho khoang điện tử bên dưới). Mặt sàn nhựa màu trắng giữa hai phao được cắt hốc chữ U (giếng thả tời / moonpool) ở phía sau trục giữa nhằm tạo đường thả thẳng đứng cho lồng cảm biến xuống tầng đáy mà không va chạm vào hai chân vịt đẩy gắn ở đuôi hai ống phao. Hệ thống gồm ba nút vi điều khiển: ESP32-S3-WROOM-1 (N16R8) làm bộ điều khiển trung tâm trên phao, ESP32-CAM (OV2640) xử lý thị giác biên, và ESP32 DevKit V1 (WROOM-32D) ghép màn hình màu TFT 2.0" ILI9342 tại Trạm bờ (GCS).

Để bảo đảm tính minh bạch giữa phần cứng đã lắp trên bo mạch thử nghiệm với các mô-đun được firmware v5.0 hỗ trợ sẵn qua cờ biên dịch hoặc bus I2C/GPIO, Bảng 3.1 tách bạch rõ hai trạng thái [Đã lắp] và [Hỗ trợ firmware / Mở rộng].


| TT | Linh kiện / Mô-đun | Phân loại trạng thái | Thông số & Chân GPIO / Địa chỉ thật | Vai trò kỹ thuật trong hệ thống |
| :--- | :--- | :--- | :--- | :--- |
| 1 | ESP32-S3-WROOM-1 (N16R8) | [Đã lắp — Phao] | 240 MHz Dual-core LX7, 16MB Flash (PSRAM tắt) | MCU trung tâm: thu thập cảm biến, Kalman/RTCA, đóng gói 86B, Tri-Link, PID |
| 2 | ESP32 DevKit V1 + TFT 2.0" ILI9342 | [Đã lắp — Trạm bờ] | VSPI SCK=18, MISO=19, MOSI=23, CS=5, DC=2, RST=4 | Thu phát LoRa/UDP, hiển thị 8 trang HUD (320×240, 27 MHz), giao diện Web cục bộ |
| 3 | AI-Thinker ESP32-CAM (OV2640) | [Đã lắp — Thị giác] | Bus DVP 8-bit; HTTP :80 / MJPEG :81; Flash PWM=4 | Truyền video mặt nước, cấp nguồn đầu vào cho Digital CPL Shader & gửi mảnh ảnh qua LoRa |
| 4 | Cảm biến pH (PH-4502C / E-201-C) | [Đã lắp — Giỏ đo] | ADC1 GPIO 7 (hoặc ADS1115 AIN0) | Đo điện thế điện cực thủy tinh 0–14 pH, hiệu chuẩn 3 điểm Nernst |
| 5 | Cảm biến TDS 2 kim titan | [Đã lắp — Giỏ đo] | ADC1 GPIO 4 (hoặc ADS1115 AIN1) | Đo tổng chất rắn hòa tan (ppm), quy đổi EC (µS/cm) và ước lượng độ mặn |
| 6 | Cảm biến độ đục quang 940 nm | [Đã lắp — Giỏ đo] | ADC1 GPIO 5 (hoặc ADS1115 AIN2) | Đo độ đục NTU dựa trên tán xạ hồng ngoại 940 nm |
| 7 | Cảm biến nhiệt độ DS18B20 | [Đã lắp — Giỏ đo] | 1-Wire GPIO 6 (12-bit, Pull-up 4.7 kΩ) | Đo nhiệt độ nước 3 tầng, bù nhiệt cho pH/TDS và tính DO bão hòa Henry |
| 8 | Tời Servo 360° MG996R + 2× KW12-3 | [Đã lắp — Giếng U] | PWM GPIO 9; CT1 đáy=38, CT2 gốc=39 | Thả/thu lồng đo 3 tầng (0.3/1.0/1.8 m), chống lún bùn CT1 và định vị gốc CT2 |
| 9 | 2× Động cơ DC 775 + Cầu H L298N + MG90S | [Đã lắp — Động lực] | L: PWM=16, IN1=40, IN2=12; R: PWM=10, IN3=43, IN4=34 | Tạo lực đẩy vi sai hai ống phao, lái và đảo chiều gỡ rác (CMD 40) |
| 10 | ACS712 20A + 3× Buck LM2596S + Pin LiPo 3S | [Đã lắp — Nguồn] | ACS712 GPIO 8; Áp 3S GPIO 3; Pin 5200 mAh | Đo dòng tải (100 mV/A), ổn áp tách nhánh và cấp nguồn toàn phao |
| 11 | GY-271 (QMC5883L), MPU6050 & GPS NEO-6M | [Đã lắp — Cột cao] | I2C SDA=1, SCL=2 (0x0D, 0x68); UART1 G17/18 | Đo góc hướng la bàn, nghiêng Roll/Pitch và định vị GNSS cho RTH/Neo ảo |
| 12 | LoRa SX1278 Ra-02 (433 MHz) & SIM 4G A7680C | [Đã lắp — Khu RF] | S3 SPI G11/13/14/15/21; GCS NSS=15; UART2 G41/42 | Kênh RF đường dài +20 dBm và truyền thông 4G LTE SSL dự phòng |
| 13 | Solar PV 12–18V & Bộ điều khiển GCS cơ khí | [Đã lắp — Mái/Tay] | Joy G34/35/36/39; 7 SW; 4 BTN (G0/12/21/22) | Sạc bổ sung ngoài trời, che khoang mạch và điều khiển trực tiếp không cần Laptop |
| 14 | ADC 16-bit ADS1115 (0x48) & MOSFET cách ly | [Hỗ trợ FW / Mở rộng] | I2C 0x48; PIN_PH_PWR_EN=-1, PIN_TDS_PWR_EN=-1 | Số hóa chính xác vùng mV thấp; đóng cắt nguồn luân phiên khi gắn thêm MOSFET |
| 15 | Dual INA219 (0x40/0x41), Rò nước, 3× Siêu âm | [Hỗ trợ FW / Mở rộng] | I2C 0x40/0x41; TRIG=35, ECHO=36/37/47 | Đo cân bằng công suất Solar/Boost, cảnh báo thấm nước IP67 và né vật cản |
| 16 | Cảm biến nhiệt IR AMG8833 / MLX90640 & AS5600 | [Hỗ trợ FW / Mở rộng] | I2C 0x69 / 0x33; AS5600 0x36; MS5837 0x76 | Phát hiện điểm nóng thân nhiệt SAR (31.5–42 °C), đo vòng tời từ tính và áp suất sâu |


### 3.2. Kiến trúc hệ thống và phân vùng chống nhiễu vật lý

Hình 1 trình bày sơ đồ khối kết nối ba vi điều khiển cùng ba tầng truyền thông Tri-Link. Hình 2 ghi lại đối chứng giữa nguyên mẫu Catamaran ống PVC thực tế, bo mạch Trạm bờ đang thu gói ảnh ESP32-CAM qua sóng LoRa (-21 dB) và bản sao số hóa CAD 3D (public/hardware_3d.html). Trong khoang điện tử, dây tín hiệu analog từ giếng thả tời được gom vào Khu Analog Sạch Sau–Trái để tránh cảm ứng điện từ từ đường xung PWM 5 kHz của cầu H L298N (góc Sau–Phải), còn cụm cảm biến từ trường GY-271 và GPS được đưa lên đỉnh cột trụ Trước–Trái.


![Hình 1. Sơ đồ khối kiến trúc 3 vi điều khiển và các tuyến truyền thông Tri-Link.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig1_kien_truc_he_thong.png)
*Hình 1. Sơ đồ khối kiến trúc 3 vi điều khiển và các tuyến truyền thông Tri-Link.*


![Hình 2. Nguyên mẫu Catamaran PVC thực tế (A), Testboard Trạm bờ TFT–LoRa thực đo -21 dB (B) và Bản sao số 3D phân khu chống nhiễu (C).](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig_thuc_te_che_tao.png)
*Hình 2. Nguyên mẫu Catamaran PVC thực tế (A), Testboard Trạm bờ TFT–LoRa thực đo -21 dB (B) và Bản sao số 3D phân khu chống nhiễu (C).*


![Hình 3. Sơ đồ phân bổ chân GPIO, bus ngoại vi và các cảnh báo chân Strapping / Octal PSRAM trên ESP32-S3, ESP32 GCS và ESP32-CAM.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig4_so_do_pinout_va_phan_khu.png)
*Hình 3. Sơ đồ phân bổ chân GPIO, bus ngoại vi và các cảnh báo chân Strapping / Octal PSRAM trên ESP32-S3, ESP32 GCS và ESP32-CAM.*


### 3.3. Phương pháp xử lý tín hiệu thủy văn và chẩn đoán phần cứng

Chuỗi thu thập tín hiệu trong src/usv_buoy/sensors_water.cpp và include/usv_common.h vận hành theo bốn tầng thuật toán tuần tự:

- Ghép kênh thời gian 4 pha (1700 ms): Biến trạng thái muxPhase (0..3) điều phối tuần tự Pha 0 đo pH (800 ms, bỏ qua 100 ms đầu chờ ổn định) → Pha 1 nghỉ xả 150 ms → Pha 2 đo TDS (600 ms, bỏ qua 100 ms đầu) → Pha 3 nghỉ xả 150 ms (Hình 4A). Khoảng nghỉ 150 ms được chọn lớn hơn 5 lần hằng số thời gian xả RC của tụ điện lớp kép Helmholtz trên bề mặt điện cực. Khi phát hiện ADS1115 trên bus I2C (hasADS1115 == true), hàm ưu tiên gọi readAds1115MilliVolts(); ngược lại hệ thống chuyển về readAdcWithFloatingCheck() trên ADC1 nội.
- Hiệu chuẩn Nernst 3 điểm & Đánh giá lão hóa điện cực: Khi đã hiệu chuẩn 3 dung dịch chuẩn (4.01, 6.86, 9.18), hàm evalPh3PointQuadraticNernst() tính pH qua đa thức nội suy Lagrange bậc 2 bù nhiệt độ từ DS18B20 quanh hệ số Nernst lý thuyết 59.16 mV/pH ở 25 °C. Hàm diagnosePhElectrode() liên tục kiểm tra độ dốc nhánh và phát cảnh báo phDriftWarning nếu phSlopePct < 85.0% hoặc |zeroOffsetMv| > 55.0 mV. Oxy hòa tan (DO) không được đo bằng đầu dò quang học mà được ước lượng bán thực nghiệm theo phương trình hòa tan khí của Weiss (1970) dựa trên nhiệt độ, độ mặn quy đổi từ TDS và hiệu chỉnh suy hao theo độ đục NTU.
- Kiểm tra trở kháng hở mạch & Bitmask 16 linh kiện: Hàm readAdcWithFloatingCheck() mỗi 500 ms kích xung kiểm tra nội trở chân ADC nhằm phát hiện chân hở (ADC_OPEN) thay vì hiển thị giá trị trôi nổi; 16 bitmask trong HardwareHealthBits (HW_OK_DS18B20..HW_OK_CAM_AI) phản ánh tình trạng thực của từng linh kiện theo nguyên tắc Zero-Fake-Data.
- Lọc Kalman 1D + RTCA thích ứng vận tốc: Lớp RtcaSensorGuard::pushAndEvaluateAdaptive() dùng bộ lọc trung vị 5 mẫu kết hợp làm mượt EMA thay đổi hệ số theo trạng thái chuyển động: alpha = 0.22 khi phao đứng yên neo đo và alpha = 0.06 (kèm ngưỡng nhảy tức thời nới 1.25×) khi động cơ đang quay hoặc GPS có vận tốc nhằm triệt tiêu gai bọt khí.

![Hình 4. (A) Giản đồ ghép kênh thời gian 4 pha cách ly vòng đất pH–TDS (1700 ms); (B) Cơ chế trọng tài chia sẻ bus VSPI trên ESP32 GCS.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig2_mach_mux_va_vspi.png)
*Hình 4. (A) Giản đồ ghép kênh thời gian 4 pha cách ly vòng đất pH–TDS (1700 ms); (B) Cơ chế trọng tài chia sẻ bus VSPI trên ESP32 GCS.*


![Hình 5. Lưu đồ máy trạng thái Tời thông minh tìm đáy 3 tầng (winch_ctrl.cpp) và Bảo vệ pin LiPo 3S 4 ngưỡng theo từng cell (failsafe_power.cpp).](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig5_fsm_toi_va_pin_4tang.png)
*Hình 5. Lưu đồ máy trạng thái Tời thông minh tìm đáy 3 tầng (winch_ctrl.cpp) và Bảo vệ pin LiPo 3S 4 ngưỡng theo từng cell (failsafe_power.cpp).*


### 3.4. Giao thức truyền thông Tri-Link, cấu trúc 86 byte và giải tích Airtime LoRa

Hàm updateUsvTriLinkHandover() trong src/usv_buoy/comms_lora_4g.cpp chuyển đổi giữa 3 kênh dựa trên các ngưỡng thời gian và cường độ tín hiệu định nghĩa tại include/usv_common.h: (1) LINK_WIFI_DIRECT dùng UDP cổng 4210 (tần số 20 Hz) với vùng trễ Hysteresis 8 dB (vào Wi-Fi khi RSSI >= -76 dBm, đánh dấu rớt khi <= -84 dBm hoặc mất UDP quá 1500 ms); (2) LINK_LORA_RF sử dụng SX1278 tại 433 MHz (+20 dBm, PA_DAC 0x87, OCP 160 mA, bản vá Semtech Errata 2.1 thanh ghi 0x36 = 0x02 và 0x3A = 0x7F tại BW 500 kHz, LBT qua REG_MODEM_STAT 0x18) với 5 bậc ADR trong getLoraProfileDef(0..4) (Bảng 3.2 & Hình 7); (3) LINK_SIM4G_LTE / LINK_HYBRID_4G kích hoạt qua A7680C SSL/TLS khi mất LoRa quá 5000 ms hoặc bật Turbo ở Profile >= 2, còn mất toàn bộ liên lạc quá 30000 ms kích hoạt RTH về Home và lưu đệm hộp đen LittleFS.


| Profile ADR | SF | BW (kHz) | CR | Preamble | Chu kỳ phát (ms) | Timeout TX (ms) | Ghi chú thiết kế |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| Profile 0 (Mặc định) | 7 | 500 | 4/5 | 6 | 160 | 800 (chung 1850) | TURBO MAX — phản hồi gần, Errata 2.1 |
| Profile 1 | 7 | 250 | 4/5 | 8 | 320 | 950 | FAST 250k — cân bằng nhiễu đô thị |
| Profile 2 | 8 | 125 | 4/5 | 10 | 1100 | 1400 | BALANCED 125k — kích hoạt Hybrid 4G |
| Profile 3 | 9 | 125 | 4/6 | 12 | 1800 | 2200 | LONG RANGE (ngưỡng thu lý thuyết -129 dBm) |
| Profile 4 | 10 | 125 | 4/6 | 12 | 4500 | 3800 | EXTREME + LowDataRateOptimize |

Toàn bộ 45 trường dữ liệu đo kiểm và trạng thái được đóng gói vào struct UsvBinaryTelemetryV5 (#pragma pack(push, 1), static_assert(sizeof == 86)). Thời gian chiếm sóng lý thuyết (Time-on-Air) được tính chính xác theo tài liệu Semtech AN1200.13 (với H = 0 Explicit Header và CRC phần cứng bật):


$$
T_sym = 2^SF / BW   |   T_pre = (N_pre + 4.25) * T_sym   |   N_pay = 8 + max(ceil((8*PL - 4*SF + 28 + 16*CRC - 20*H) / (4*(SF - 2*DE))) * (CR_idx + 4), 0)   |   T_oa = T_pre + N_pay * T_sym
$$


![Hình 7. (A) Máy trạng thái chuyển mạch ba tầng Tri-Link Handover; (B) Giải tích Airtime 5 bậc ADR (P0–P4) theo Semtech AN1200.13 cho gói 86 byte [M3].](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig7_trilink_fsm_va_adr.png)
*Hình 7. (A) Máy trạng thái chuyển mạch ba tầng Tri-Link Handover; (B) Giải tích Airtime 5 bậc ADR (P0–P4) theo Semtech AN1200.13 cho gói 86 byte [M3].*


### 3.5. Cơ chế bảo mật gói tin và chống phát lại

Mỗi gói telemetry nhị phân 86 byte (và các gói lệnh điều khiển dạng <payload>~<seq>:<8hex>*<CRC8>) được bảo vệ qua hàm chemSignRfPacket(), chemVerifyAndStripRfPacket(), signBinaryTelemetryV5() và verifyBinaryTelemetryV5() tại include/usv_common.h (Hình 6): (1) Lớp 1 kiểm tra Keyed CRC-8 (đa thức 0x31, khởi tạo salt 0xA7) trên toàn bộ phần đầu gói (byte [0..84]) nhằm loại sớm nhiễu vô tuyến; (2) Lớp 2 tính HMAC-SHA256 (mbedtls_md_hmac) với khóa CHEM_HMAC_KEY_STR trên byte [0..80], cắt lấy 32 bit cao (big-endian) và so sánh đẳng thời gian bằng chemConstTimeEq() để chống tấn công kênh kề thời gian; (3) Lớp 3 kiểm tra bộ đếm seq tăng đơn điệu (rxSeq > *lastValidSeq, cho phép reset nếu allowIdleBootReset bật và rxSeq <= 3).


![Hình 6. Bản đồ bộ nhớ 86 byte cấu trúc UsvBinaryTelemetryV5 và chuỗi xác thực 3 cổng (Keyed CRC-8, HMAC-SHA256-32, Anti-Replay).](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig6_cau_truc_86b_va_hmac32.png)
*Hình 6. Bản đồ bộ nhớ 86 byte cấu trúc UsvBinaryTelemetryV5 và chuỗi xác thực 3 cổng (Keyed CRC-8, HMAC-SHA256-32, Anti-Replay).*


### 3.6. Điều phối bus VSPI và giao diện Trạm bờ GCS

Trạm bờ ESP32 chia sẻ các chân VSPI SCK=18, MISO=19, MOSI=23 giữa màn hình ILI9342 (27 MHz, CS=5, DC=2, RST=4, bật SUPPORT_TRANSACTIONS=1) và LoRa SX1278 (4 MHz, NSS=15, RST=16, DIO0=17) như minh họa ở Hình 4B. Toàn bộ tác vụ VSPI chạy duy nhất trên Core 1 (trong khi Core 0 xử lý Wi-Fi AP và tác vụ Web/Cloud), sử dụng hàm selectTFT() / selectLoRa() đảm bảo hai chân CS không bao giờ xuống mức LOW cùng lúc, kết hợp 3 Sprite vùng RAM (sprHorizon, sprDepth, sprCanvas) hiển thị 8 trang HUD (Page 0..7, gồm Page 8: 8:CM Live CAM AI) và bộ tự kiểm lỗi thanh ghi checkAndRecoverGcsLoRa().


### 3.7. Phần mềm trạm máy tính, Thị giác AI và Đám mây

Hệ thống phía bờ gồm (Hình 8): máy chủ Python đa luồng gcs_web_server.py (giải mã song ngữ CSV / Binary V5 qua usv_protocol.py, phát luồng Server-Sent Events /api/stream và phục vụ hơn 28 điểm cuối API), tiến trình giám sát tự phục hồi chemstation_auto_healer.py (lưu bền vững mọi telemetry và sự cố vào LocalSqliteVault, tự khởi động lại server với Circuit Breaker), cầu nối đám mây gsheets_live_bridge.py / google_sheets_script.gs, cố vấn AI ai_client.py, bộ lọc phân cực số WebGL Digital CPL Shader + FLIR Ironbow trong public/omni_vision_ai.js và 8 trang Web đóng gói chạy Offline qua Service Worker (public/sw.js, bộ nhớ đệm aqua-sentinel-v11).


![Hình 8. Ảnh chụp trực tiếp hệ sinh thái giao diện chạy thật: (A) SCADA Zero-Fake-Data; (B) Dashboard Cloud 4G LTE; (C) CAD 3D Catamaran & GCS; (D) Cận cảnh chân vịt vi sai & giếng tời chữ U.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig8_he_sinh_thai_web_3d_thuc_te.png)
*Hình 8. Ảnh chụp trực tiếp hệ sinh thái giao diện chạy thật: (A) SCADA Zero-Fake-Data; (B) Dashboard Cloud 4G LTE; (C) CAD 3D Catamaran & GCS; (D) Cận cảnh chân vịt vi sai & giếng tời chữ U.*


### 3.8. Thiết kế bộ 6 thực nghiệm định lượng (TN1–TN6)

Sáu kịch bản thực nghiệm hiện trường được thiết kế sẵn bằng bộ khung tools/khkt_validation_suite.py và 6 tệp biểu mẫu CSV trống trong docs/du_lieu_thuc_dia/ theo Bảng 3.3:


| Mã TN | Biến độc lập (Tác động) | Biến phụ thuộc (Đo đạc) | Cỡ mẫu & Thiết bị đối chứng | Chỉ số thống kê & Tiêu chuẩn đánh giá |
| :--- | :--- | :--- | :--- | :--- |
| TN1 | Độ sâu (0.3/1.0/1.8 m), dung dịch chuẩn pH 4.01/6.86/9.18 | pH, TDS, NTU, Temp, DO ước lượng, độ sâu tời | N >= 10 chu kỳ × 3 điểm nước; bút đo chuẩn & bộ test/máy DO đối chứng | Mean, Median, SD, RMSE, R² >= 0.90 (analyze_virtual_do) |
| TN2 | Vận tốc tàu & tải động cơ (đứng yên vs chạy có tải) | Độ lệch tín hiệu tức thời và cờ rtca.confirmed | Nhật ký RAW_RTCA:1 tối thiểu N >= 100 mẫu/trạng thái | Phương sai nhiễu trước/sau lọc, tỷ lệ dương tính giả (analyze_rtca_grid) |
| TN3 | Chế độ cấp nguồn cảm biến (Chỉ pH / Chung / MUX 4 pha) | Điện áp mV và độ trôi ΔpH trong nước dẫn điện | N >= 20 mẫu × 3 chế độ trong chung bể nước | Độ lệch |ΔpH| giữa 3 chế độ (analyze_ground_loop) |
| TN4 | Cự ly 25–500 m, Profile ADR 0..4, CSV vs Binary 86B | PDR%, RSSI, SNR, độ trễ RTT, thời gian Handover | Tối thiểu N >= 100 gói/mốc cự ly qua /api/diag | PER%, phân bố độ trễ chuyển mạch Tri-Link (analyze_lora_rf) |
| TN5 | Điều kiện nắng chói (glarePct > 15%), CPL Bật vs Tắt | Precision, Recall, F1, độ trễ đầu-cuối (P95 ms) | Video/khung hình mục tiêu áo phao/hình nộm ở 5–15 m | F1-score & P95 E2E latency (analyze_vision_eval) |
| TN6 | Tải động cơ (idle/cruise/stall), sạc Solar & khóa HMAC | Dòng mA, công suất W, tỷ lệ chặn gói giả/phát lại | Đo 2 kênh INA219 + ACS712; N=20 lệnh hợp lệ/20 Replay/20 giả | Autonomy hours, 100% chặn Replay/Forgery (analyze_energy_budget) |


## 4. KẾT QUẢ THEO PHÂN CẤP MỨC ĐỘ BẰNG CHỨNG

Nhằm tránh trộn lẫn giữa tính toán lý thuyết, kiểm thử phần mềm tự động và phép đo thực nghiệm ngoài thực địa, mọi kết quả trong báo cáo này được phân loại bắt buộc theo bốn cấp độ bằng chứng định nghĩa ở Bảng 4.1.


| Nhãn cấp độ | Định nghĩa nghiêm ngặt | Phạm vi giá trị khoa học |
| :--- | :--- | :--- |
| [M1] Đo phần cứng | Dữ liệu đọc trực tiếp từ vi điều khiển hoặc dụng cụ đo vật lý đang chạy firmware thật. | Phản ánh hoạt động thật trên nguyên mẫu thử nghiệm tại thời điểm/điều kiện đo. |
| [M2] Kiểm chứng phần mềm | Kết quả chạy bộ kiểm thử tự động (unit/integration test), static_assert trình biên dịch hoặc tự kiểm tra synthetic. | Xác minh tính đúng đắn logic mã nguồn và định dạng giao thức; không thay thế đo thực địa. |
| [M3] Giải tích / Lý thuyết | Giá trị suy diễn từ phương trình vật lý/toán học chuẩn (Semtech AN1200.13, xác suất mật mã) dựa trên tham số đã nạp vào mã. | Cho biết giới hạn thiết kế lý thuyết; thực tế ngoài trời chịu thêm suy hao kênh. |
| [M4] Chưa thực hiện / Chờ đo | Thí nghiệm đã thiết kế quy trình và tạo sẵn tệp CSV nhưng chưa thu thập số liệu ngoài ao/hồ. | Tuyệt đối giữ trống; không suy đoán hoặc điền số liệu thay thế. |


### 4.1. Bảng tổng hợp kết quả đã kiểm chứng ([M1], [M2], [M3]) và chưa kiểm chứng ([M4])


| Hạng mục đánh giá | Cấp độ | Kết quả ghi nhận chính xác | Nguồn / Điều kiện kiểm chứng thực tế |
| :--- | :--- | :--- | :--- |
| Biên dịch & Nạp firmware 3 bo mạch | [M1] Đo phần cứng | Nạp thành công cả 3 bo: Phao ESP32-S3 (COM9), ESP32-CAM (COM10), GCS ESP32 (COM14) | PlatformIO build & flash; xác nhận log khởi động nối tiếp trên COM10 và COM14 |
| Chiếm dụng bus VSPI & Rớt gói GCS | [M1] Đo phần cứng | gcsTftDrawLastMs = 54 ms; gcsTftDrawMaxMs = 60 ms; gcsPktDropCount = 0 (ở chu kỳ vẽ 350 ms) | Log [GCS-VSPI-BENCH] trực tiếp trên COM14 trong điều kiện thử nghiệm trên bàn |
| Thu gói ảnh ESP32-CAM qua LoRa 433 MHz | [M1] Đo phần cứng | Màn hình TFT hiển thị nhận gói LoRa ở -21 dB, tiến độ tải ảnh #56: 9/11 (81%), dòng 0.00A/0.0W | Ảnh chụp trực tiếp testboard vật lý (Hình 2B) |
| Bộ kiểm thử hồi quy phần mềm toàn hệ thống | [M2] Kiểm chứng phần mềm | 67/67 bài kiểm thử đạt (0 lỗi, 0 bỏ qua) | Chạy thực tế: python tests\test_all_suite.py |
| Ràng buộc kích thước khung nhị phân 86B | [M2] Kiểm chứng phần mềm | sizeof(UsvBinaryTelemetryV5) == 86 bytes (kiểm tra lúc biên dịch C++ và khớp struct Python BINARY_TELE_FMT) | static_assert trong include/usv_common.h và test_25 trong test_all_suite.py |
| Kiểm tra logic 6 bộ phân tích TN1–TN6 | [M2] Kiểm chứng phần mềm | ALL 6 ANALYZERS PASSED (dữ liệu tổng hợp kiểm tra code) | python tools\khkt_validation_suite.py --self-test (nhãn: NOT FIELD DATA) |
| Airtime LoRa P0 (SF7/500kHz/CR4-5/Pre=6/H=0/CRC=1) | [M3] Giải tích lý thuyết | 86B = 37.952 ms (T_sym=0.256 ms, 138 symbols); CSV 220B = 99.392 ms (378 symbols) → Giảm 61.8% | Áp dụng trực tiếp công thức Semtech AN1200.13 (không tắt CRC HW) |
| Airtime LoRa P4 (SF10/125kHz/CR4-6/Pre=12/DE=0) | [M3] Giải tích lý thuyết | 86B = 1083.392 ms (T_sym = 8.192 ms, 116 symbols) < timeout 3800 ms (và < 1850 ms) | Tính chính xác theo getLoraProfileDef(4) với CR = 6 (4/6); mức giả định CR 4/5 sẽ cho 935.936 ms |
| Tỷ lệ chiếm bus VSPI của màn hình TFT | [M3] Giải tích lý thuyết | 54 / 350 = 15.43% (đỉnh 60 / 350 = 17.14%); còn lại ~82.9–84.6% chu kỳ cho LoRa/xử lý khác | Suy từ số đo [M1] tft_ms = 54 ms, max = 60 ms trên chu kỳ uiIntervalMs = 350 ms |
| Độ an toàn brute-force chữ ký HMAC-32 | [M3] Giải tích lý thuyết | Xác suất đoán trúng ngẫu nhiên 2^-32 ≈ 2.33×10^-10; ~2.72 năm phát liên tục ở tốc độ ~25 gói/s | Chưa tính lỗi rớt gói khởi đầu hoặc khả năng lộ khóa mặc định nếu chưa đổi secret |
| 6 Thực nghiệm thực địa TN1–TN6 ngoài hồ | [M4] Chưa thực hiện | 6 tệp CSV tại docs/du_lieu_thuc_dia/ mới chỉ có 1 dòng tiêu đề (0 bản ghi đo) | Kiểm tra trực tiếp số dòng CSV ngày 06/12/2026; chờ nhóm tự đo điền vào |


![Hình 9. Tổng hợp phân tích kỹ thuật: Khung (A) là kết quả giải tích Semtech [M3]; Khung (B) kết hợp số đo bench VSPI [M1] trên COM14 với các mốc thời gian cấu hình Tri-Link; Khung (C) minh họa mô hình Nernst và sơ đồ tời 3 tầng.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig3_ket_qua_do_kiem.png)
*Hình 9. Tổng hợp phân tích kỹ thuật: Khung (A) là kết quả giải tích Semtech [M3]; Khung (B) kết hợp số đo bench VSPI [M1] trên COM14 với các mốc thời gian cấu hình Tri-Link; Khung (C) minh họa mô hình Nernst và sơ đồ tời 3 tầng.*


### 4.2. Biểu mẫu ghi nhận kết quả thực địa TN1–TN6 (Trạng thái [M4] — Giữ trống minh bạch)

Sáu bảng dưới đây (Bảng 4.3A–4.3F) khóa chặt nguyên tắc trung thực khoa học: toàn bộ ô kết quả hiện trường đều giữ nguyên thẻ [ĐIỀN SỐ LIỆU THỰC ĐO] cho tới khi nhóm hoàn thành phép đo bằng công cụ tools/khkt_validation_suite.py.


| TN1 — Độ chính xác thủy văn & DO ước lượng [M4] | Thiết bị đối chứng (y_hat) | Phao USV (y) | Sai số RMSE | R² & slope% điện cực |
| :--- | :--- | :--- | :--- | :--- |
| Tổng hợp N >= 30 mẫu (0.3 m / 1.0 m / 1.8 m) | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] |


| TN2 — Lọc RTCA thích ứng vận tốc [M4] | Độ lệch chuẩn thô (SD_raw) | SD sau Kalman+RTCA | Tỷ lệ giảm nhiễu (%) | Số báo động giả khi chạy |
| :--- | :--- | :--- | :--- | :--- |
| Đứng yên vs Chạy tải (N >= 100 mẫu/trạng thái) | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] |


| TN3 — Cách ly vòng đất pH–TDS 4 pha [M4] | pH khi chỉ bật đầu dò pH | pH khi bật chung pH+TDS | pH khi bật MUX 4 pha | Độ trôi |ΔpH| sau tách pha |
| :--- | :--- | :--- | :--- | :--- |
| N >= 20 mẫu × 3 chế độ trong chung bể nước | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] |


| TN4 — LoRa 86B & Tri-Link theo cự ly [M4] | PDR% (25/150/300/500 m) | RSSI/SNR trung bình | Độ trễ Wi-Fi→LoRa (ms) | Độ trễ LoRa→4G (ms) |
| :--- | :--- | :--- | :--- | :--- |
| N >= 100 gói/mốc cự ly ngoài không gian mở | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] |


| TN5 — Thị giác CPL Shader & Nhiệt IR [M4] | F1-score khi CPL TẮT | F1-score khi CPL BẬT | glarePct trước / sau | Độ trễ E2E P95 (ms) |
| :--- | :--- | :--- | :--- | :--- |
| Nắng phản xạ mặt nước (glarePct > 15%), 5–15 m | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] |


| TN6 — Cân bằng năng lượng & Bảo mật HMAC [M4] | Công suất TB tải/sạc (W) | Thời gian tự hành (giờ) | Gói Replay/Giả bị chặn | PWA Offline khi ngắt mạng |
| :--- | :--- | :--- | :--- | :--- |
| Đo 2 kênh INA219 + ACS712 & gửi 20×3 loại gói | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] | [ĐIỀN SỐ LIỆU THỰC ĐO] |


### 4.3. Kết luận sơ bộ đối với các giả thuyết H1–H4

Căn cứ trên các bằng chứng hiện có: Giả thuyết H2 được ủng hộ ở mức [M3] và [M2] (61.8% mức giảm Airtime cho khung 86B so với CSV 220B ở Profile 0); Giả thuyết H3 được ủng hộ sơ bộ ở mức [M1] từ một phiên đo trên bàn tại COM14 (drop = 0, tft_max = 60 ms), nhưng cần kiểm chứng thêm dưới tải nhiễu RF ngoài hồ; hai giả thuyết H1 và H4 hiện chưa đủ bằng chứng kết luận do phụ thuộc vào phép đo thực địa [M4] và việc lắp thêm MOSFET đóng cắt phần cứng.


## 5. THẢO LUẬN VÀ CÁC MỐI ĐE DỌA ĐẾN TÍNH HỢP LỆ (THREATS TO VALIDITY)


### 5.1. Diễn giải kết quả trong bối cảnh thực tế

Kết quả [M1] trên bus VSPI (chiếm dụng 15.43% chu kỳ) lý giải vì sao bộ đệm FIFO 256 byte nội tại của chip SX1278 giữ vai trò sống còn: khi chu kỳ phát P0 là 160 ms còn cửa sổ khóa bus dài nhất của TFT là 60 ms, tối đa chỉ một khung 86 byte có thể đến trong lúc màn hình đang cập nhật và được FIFO giữ lại an toàn cho tới khi Core 1 giải phóng SPI. Tuy nhiên, nếu đồng thời xảy ra hai khung phát liên tiếp hoặc xung đột đáp ứng TDMA/Ping rơi vào đúng cửa sổ 60 ms trên kênh có nhiễu, độ trễ xử lý có thể tăng thêm tối đa 60 ms.


### 5.2. Phân tích ba nhóm mối đe dọa tính hợp lệ

- Đe dọa tính hợp lệ nội tại (Internal Validity): (1) Phép đo [M1] trên COM14 được thực hiện trong môi trường phòng làm việc (khoảng cách gần, RSSI -21 dB, ít nhiễu đa đường), không đại diện cho điều kiện suy hao qua mặt nước, lùm cây hoặc nhiễu đồng kênh ngoài hồ Sông Mây/Trị An; (2) Toàn bộ kiểm thử hồi quy 67/67 [M2] sử dụng giả lập giao thức và mẫu kiểm thử tổng hợp, không chứng minh độ bền cơ khí hay độ trôi cảm biến khi ngâm nước dài ngày.
- Đe dọa tính hợp lệ đo lường (Construct Validity): (1) Chỉ số DO hiển thị trên hệ thống là giá trị ước lượng từ mô hình hóa học phụ thuộc nhiệt độ, độ mặn quy đổi và độ đục, KHÔNG phải phép đo trực tiếp nồng độ oxy hòa tan bằng cảm biến điện hóa hay quang học; khi có quá trình tiêu thụ oxy sinh học mạnh của vi sinh vật hoặc tảo nở hoa ban đêm, giá trị DO thực tế có thể thấp hơn đáng kể giá trị bão hòa ước lượng; (2) Công thức chuyển đổi EC ↔ TDS dùng hệ số cố định 0.5, vốn có thể thay đổi theo thành phần ion hòa tan thực tế từng ao hồ.
- Đe dọa tính hợp lệ ngoại tại (External Validity): Hiện toàn dự án mới xây dựng trên một nguyên mẫu vật lý duy nhất; mọi thông số lắp ráp thủ công (sai số cắt khung PVC, sức căng dây tời, độ nhạy từng cây điện cực thủy tinh) chưa được lặp lại trên nhiều bản sao độc lập để khái quát hóa thống kê cho sản xuất loạt.

## 6. GIỚI HẠN KỸ THUẬT ĐÃ BIẾT (CÔNG KHAI ĐẦY ĐỦ)

Theo tinh thần phản biện khoa học khách quan, tám giới hạn kỹ thuật hiện hữu trong mã nguồn và sơ đồ mạch hiện tại được liệt kê đầy đủ sau đây:

- 1. Chân điều khiển MOSFET tách pha mặc định vô hiệu hóa: Trong src/usv_buoy/config_pins.h, PIN_PH_PWR_EN và PIN_TDS_PWR_EN đang đặt giá trị -1. Máy trạng thái 4 pha trong sensors_water.cpp chỉ thực sự đóng ngắt nguồn vật lý khi người dùng lắp thêm MOSFET/rơ-le bán dẫn và khai báo lại GPIO tương ứng.
- 2. ADS1115 mới đọc ở chế độ đơn cực (Single-Ended): Hàm readAds1115MilliVolts() đọc từng kênh AIN0..AIN2 so với GND chung thay vì chế độ vi sai thực thụ kèm nguồn cách ly DC-DC (như B0505S); vì vậy trong môi trường nước mặn hoặc nước thải độ dẫn cực cao vẫn tồn tại nguy cơ dòng rò qua đường dây mass chung của vỏ đầu dò BNC.
- 3. Rủi ro tại các chân Strapping trong ~300 ms ROM Bootloader: Trước khi dòng lệnh đầu tiên của setup() kịp kéo mức LOW, ESP32-S3 phát chuỗi log UART trên GPIO 43 (U0TXD — nối vào PIN_MOTOR_R_IN3 của cầu H L298N), còn GPIO 45/46 là chân strapping nối điều khiển CO2/còi; trên ESP32 GCS, BTN2 nối vào chân strapping GPIO 12 (MTDI quy định điện áp Flash VDD_SDIO). Nếu không có điện trở kéo ngoài phù hợp hoặc không đốt eFuse VDD_SDIO = 3.3V, bo mạch có nguy cơ lỗi khởi động hoặc kích nhầm nhẹ lúc bật nguồn.
- 4. Lỗ hổng đồng bộ Anti-Replay khi mất 3 gói đầu sau reset: Tại include/usv_common.h (dòng 575–586), điều kiện allowIdleBootReset chỉ cho phép đặt lại bộ đếm lastValidSeq khi rxSeq <= 3. Nếu phao bị sụt áp khởi động lại ngoài hồ và 3 gói đầu tiên (seq 1, 2, 3) bị mất trên đường truyền RF, gói thứ tư (rxSeq = 4) sẽ bị Trạm bờ chặn lại cho tới khi seq vượt qua giá trị trước khi reset.
- 5. Gói tin RF chỉ xác thực toàn vẹn, chưa mã hóa bảo mật (Confidentiality): HMAC-32 bảo vệ gói tin khỏi bị sửa đổi hoặc giả mạo, nhưng toàn bộ tọa độ GPS và chỉ số đo trong khung 86 byte vẫn truyền ở dạng bản rõ (cleartext) chưa mã hóa AES.
- 6. Khóa mặc định phát triển cần bắt buộc thay khi triển khai: Hằng số dự phòng "ChemStation-2026" tồn tại cho bản build phát triển (chỉ bị chặn ở bản build chính thức bằng cờ -D CHEM_RELEASE_BUILD).
- 7. Đọc ngắt LoRa trên phao bằng hỏi vòng SPI: Cấu hình LORA_DIO0_PIN = -1 trên ESP32-S3 buộc vi điều khiển hỏi vòng thanh ghi IRQ qua SPI thay vì dùng ngắt cứng trực tiếp, làm tăng nhẹ tải giao tiếp SPI khi lưu lượng gói lớn.
- 8. Vô hiệu hóa 8 MB Octal PSRAM trên ESP32-S3 N16R8: Do các chân siêu âm GPIO 35, 36, 37 trùng với bus Octal PSRAM (được chặn an toàn bằng #error trong config_pins.h), bộ nhớ PSRAM phải tắt trong cấu hình biên dịch hiện tại.

## 7. ĐÍNH CHÍNH CÔNG KHAI SO VỚI TÀI LIỆU TRƯỚC ĐÓ

Trong quá trình rà soát độc lập toàn bộ mã nguồn và hồ sơ dự án để lập báo cáo khoa học này, tác giả công khai đính chính hai sai lệch từ các phiên bản tài liệu cũ trước ngày 06/12/2026:

- Đính chính 1 — Thời gian chiếm sóng LoRa (Airtime): Tài liệu thiết kế cũ docs/HO_SO_THIET_KE_PRO_VA_6_THUC_NGHIEM_KHKT.md từng ước tính Airtime của khung 86 byte ở Profile 0 là "< 35 ms" (dựa trên giả định tắt CRC phần cứng kết hợp Implicit Header) và ước tính gói CSV ~220 byte là "~75 ms". Khi tính chính xác lại theo công thức Semtech AN1200.13 với cấu hình mặc định thực thi trong firmware (Explicit Header H = 0 và bật CRC phần cứng), con số chính xác là 37.952 ms cho khung 86 byte và 99.392 ms cho khung CSV 220 byte (tỷ lệ cắt giảm đạt 61.8%). Toàn bộ báo cáo này sử dụng số tính lại chính xác.
- Đính chính 2 — Hình thái cơ khí khung phao: Bản nháp ban đầu từng gọi không chính xác kết cấu nổi là "Trimaran" (ba thân); kiểm tra trực tiếp nguyên mẫu vật lý và bản vẽ CAD 1:1 (public/hardware_3d.html) xác nhận nguyên mẫu thật sử dụng kết cấu hai ống phao PVC song song (Catamaran) với hốc giếng thả tời chữ U ở mặt sàn giữa.

## 8. KẾT LUẬN VÀ HƯỚNG PHÁT TRIỂN

Trên cơ sở các bằng chứng đã thu thập ở cấp độ [M1], [M2] và [M3], hệ thống ChemStation AI v5.0 đã chứng minh được tính khả thi kỹ thuật về kiến trúc phần cứng ba vi điều khiển, khả năng đóng gói truyền thông nhị phân 86 byte (giảm 61.8% Airtime về mặt giải tích), khả năng chia sẻ bus VSPI trên ESP32 GCS đạt 0 gói rơi ở phiên thử nghiệm trên bàn (54 ms/350 ms) và vượt qua 67/67 bài kiểm thử hồi quy phần mềm. Ngược lại, các hiệu năng đo lường thủy văn thực địa, hiệu quả triệt chói thực tế và độ ổn định truyền sóng đường dài ngoài mặt hồ (TN1–TN6) hiện vẫn ở mức [M4] và chưa thể kết luận cho tới khi có số liệu đo thực tế.

Để khắc phục toàn bộ các giới hạn nêu ở Mục 6 trước khi triển khai dài hạn, lộ trình kỹ thuật tiếp theo tập trung vào năm hạng mục (Hình 10): (1) Thiết kế mạch in PCB 4 lớp chuẩn hóa khoảng cách cách ly cho khối nguồn/analog; (2) Bổ sung bộ biến đổi DC-DC cách ly B0505S và cấu hình đọc vi sai thực thụ trên ADS1115 cho khối pH–TDS; (3) Đốt eFuse cố định điện áp Flash 3.3V để giải phóng an toàn chân strapping GPIO 12 trên GCS và dời chân điều khiển cầu H khỏi U0TXD; (4) Nâng bộ đếm chống phát lại Anti-Replay lên 48-bit lưu trong bộ nhớ NVS không mất khi khởi động lại kết hợp mã hóa luồng AES-CTR nếu cần ẩn tọa độ; và (5) Thực hiện đầy đủ 6 bộ đo thực địa TN1–TN6 ngoài hồ, tiến tới thử nghiệm mạng lưới đa phao LoRa Mesh.


![Hình 10. Tổng hợp phân cấp bằng chứng [M1]–[M4], trạng thái kiểm định 4 giả thuyết H1–H4 và lộ trình khắc phục các giới hạn kỹ thuật đã công khai.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig10_ma_tran_bang_chung_va_gioi_han.png)
*Hình 10. Tổng hợp phân cấp bằng chứng [M1]–[M4], trạng thái kiểm định 4 giả thuyết H1–H4 và lộ trình khắc phục các giới hạn kỹ thuật đã công khai.*


## 9. TUYÊN BỐ MINH BẠCH KHOA HỌC VÀ ĐẠO ĐỨC NGHIÊN CỨU


### 9.1. Tình trạng dữ liệu và nguyên tắc công bố

Tất cả 6 tệp CSV đo thực địa trong thư mục docs/du_lieu_thuc_dia/ tính đến ngày 06/12/2026 mới chỉ chứa 1 dòng tiêu đề (0 bản ghi đo). Không có bất kỳ số liệu thực địa nào được điền sẵn hoặc suy đoán trong báo cáo này. Bộ số liệu thực đo sau khi thu thập sẽ được xử lý trực tiếp bằng kịch bản kiểm định mã nguồn mở tools/khkt_validation_suite.py và công bố bổ sung.


### 9.2. Tuyên bố minh bạch về việc sử dụng công cụ Trí tuệ nhân tạo (AI)

Nhóm nghiên cứu công khai minh bạch: các mô hình trợ lý AI hỗ trợ lập trình đã được sử dụng trong quá trình hỗ trợ viết và rà soát mã nguồn phần mềm/firmware, kiểm tra tính toán giải tích (như công thức Semtech Airtime) và biên tập văn bản báo cáo này. Toàn bộ các kiểm chứng [M1] trên bo mạch vật lý (nạp COM9/COM10/COM14, log VSPI, lắp ráp khung Catamaran PVC) và chạy kiểm thử trực tiếp trên máy tính cục bộ do người dùng/nhóm thực hiện và đối chiếu trực tiếp với mã nguồn.

Phần kê khai chi tiết bổ sung bởi nhóm tác giả trước khi nộp: [Nhóm tự mô tả cụ thể phần việc do học sinh thực hiện và phần có hỗ trợ AI].


### 9.3. An toàn thử nghiệm và đạo đức nghiên cứu

Hệ thống sử dụng pin LiPo 3S dung lượng 5200 mAh có mật độ năng lượng cao, do đó quy trình vận hành bắt buộc trang bị cầu chì tổng 20A, giới hạn dòng kẹt 2.80A và ngưỡng cắt tải sâu 3.15 V/cell để phòng ngừa quá nhiệt/cháy pin. Khi làm việc gần ao hồ sâu, thành viên thực hiện phải mặc áo phao bảo hộ cá nhân và chỉ kiểm tra tính năng cứu nạn (SAR/ESP32-CAM) bằng hình nộm hoặc áo phao giả lập ở khu vực nước nông an toàn, tuyệt đối không thử nghiệm tình huống nguy hiểm trên người thật.


### 9.4. Xung đột lợi ích và Bảng đóng góp tác giả (theo chuẩn CRediT)

Nhóm nghiên cứu tuyên bố không có bất kỳ xung đột lợi ích tài chính hay thương mại nào với các hãng thiết bị được trích dẫn đối sánh trong Mục 2.


| Vai trò đóng góp (CRediT) | Thành viên 1 (....) | Thành viên 2 (....) | Giáo viên hướng dẫn (....) |
| :--- | :--- | :--- | :--- |
| Hình thành ý tưởng & Khảo sát địa phương (Conceptualization) | [ĐIỀN % / MÔ TẢ] | [ĐIỀN % / MÔ TẢ] | [ĐIỀN VAI TRÒ HƯỚNG DẪN] |
| Gia công khung cơ khí & Đấu nối mạch điện (Resources/HW) | [ĐIỀN % / MÔ TẢ] | [ĐIỀN % / MÔ TẢ] | [ĐIỀN VAI TRÒ HƯỚNG DẪN] |
| Phát triển phần mềm, kiểm thử & Đo thực địa (SW/Validation) | [ĐIỀN % / MÔ TẢ] | [ĐIỀN % / MÔ TẢ] | [ĐIỀN VAI TRÒ HƯỚNG DẪN] |
| Viết bản thảo, Rà soát & Biên tập (Writing & Review) | [ĐIỀN % / MÔ TẢ] | [ĐIỀN % / MÔ TẢ] | [ĐIỀN VAI TRÒ HƯỚNG DẪN] |


## 10. TÀI LIỆU THAM KHẢO

- [1] Bộ Giáo dục và Đào tạo (2026), Thông tư số 84/2026/TT-BGDĐT ban hành Quy chế cuộc thi nghiên cứu khoa học, kỹ thuật cấp quốc gia học sinh trung học cơ sở và trung học phổ thông.
- [2] Bộ Tài nguyên và Môi trường (2023), QCVN 08:2023/BTNMT — Quy chuẩn kỹ thuật quốc gia về chất lượng nước mặt.
- [3] Semtech Corporation (2013), AN1200.13: LoRa Modem Designer's Guide & SX1276/77/78/79 Datasheet (Rev. 7).
- [4] Espressif Systems (2024), ESP32-S3 Technical Reference Manual & ESP32 Series Strapping Pins Guidelines.
- [5] Texas Instruments (2018), ADS1115 Ultra-Small, Low-Power, I2C-Compatible, 860-SPS, 16-Bit ADCs & INA219 Current/Power Monitor Datasheets.
- [6] Weiss, R. F. (1970), "The solubility of nitrogen, oxygen and argon in water and seawater", Deep Sea Research and Oceanographic Abstracts, 17(4), 721–735.
- [7] Báo Tuổi Trẻ (01/05/2024), "Hàng trăm tấn cá chết trắng hồ Sông Mây, người nuôi trắng tay", Đồng Nai.
- [8] Báo Lao Động (05/2024), "Cá chết trắng lòng hồ Trị An sau các đợt mưa lớn đầu mùa".
- [9] Báo Nông Nghiệp Việt Nam (2024), "Cảnh báo nguy cơ phân tầng nhiệt và thiếu oxy đáy trong ao nuôi thủy sản mùa nắng nóng".
- [10] Hồ sơ mã nguồn và bộ kiểm định dự án ChemStation AI v5.0 (include/usv_common.h, usv_protocol.py, tools/khkt_validation_suite.py, tests/test_all_suite.py).

## PHỤ LỤC A. DANH MỤC ĐẦY ĐỦ 42 MÃ LỆNH ĐIỀU KHIỂN (WINCH_CMD 0–41)

Trích xuất nguyên văn từ enum WinchCmdCode trong tệp include/usv_common.h (dòng 142–185):


| Mã | Tên hằng số C++ | Mô tả chức năng theo mã nguồn |
| :--- | :--- | :--- |
| 0 | WINCH_CMD_STOP | Dừng tời |
| 1 | WINCH_CMD_DOWN | Hạ tời thủ công |
| 2 | WINCH_CMD_HOME | Thu tời về gốc Home (0.0m) |
| 3 | WINCH_CMD_AUTO_3LVL | Tự động đo 3 tầng nước (Mặt 0.3m - Giữa 1.0m - Đáy 1.8m) |
| 4 | WINCH_CMD_HEADING_HOLD_ON | Bật Autopilot PID khóa hướng la bàn hiện tại |
| 5 | WINCH_CMD_HEADING_HOLD_OFF | Tắt Autopilot PID giữ hướng |
| 6 | WINCH_CMD_SET_HOME_GPS | Lưu vị trí Neo gốc (Home Point GPS) |
| 7 | WINCH_CMD_WINCH_STOP_MANUAL | Dừng tời thủ công (hủy thu về Home, không dừng động cơ đẩy) |
| 8 | WINCH_CMD_EMERGENCY_STOP | Phanh điện từ L298N khẩn cấp & thu lồng về Home |
| 9 | WINCH_CMD_TARE_IMU | Cân bằng góc nghiêng 0.0° (Tare MPU6050) từ xa |
| 10 | WINCH_CMD_GOTO_HOME | Tự hành quay về điểm Neo Home GPS (Autopilot + GPS) |
| 11 | WINCH_CMD_STOP_ALL | Dừng toàn bộ: động cơ, tời, autopilot, auto 3 tầng |
| 12 | WINCH_CMD_SET_HEADING | Đặt hướng mục tiêu (trường M làm góc 0..359°) |
| 13 | WINCH_CMD_REPORT_STATUS | Yêu cầu Phao gửi ngay gói telemetry (không đổi trạng thái) |
| 14 | WINCH_CMD_INCH_DOWN | Hạ tời 10 cm (khảo sát từng tầng độ phân giải cao) |
| 15 | WINCH_CMD_INCH_UP | Thu tời 10 cm |
| 16 | WINCH_CMD_VIRTUAL_ANCHOR_ON | Bật Neo Ảo (Dynamic Positioning - Giữ vị trí GPS) |
| 17 | WINCH_CMD_VIRTUAL_ANCHOR_OFF | Tắt Neo Ảo |
| 18 | WINCH_CMD_TAKE_SAMPLE | Bơm lấy mẫu nước tự động tại tầng hiện tại (tráng ống + lấy mẫu) |
| 19 | WINCH_CMD_CLEAN_SENSOR | Sục rửa đầu dò tự động 30s không chặn (Non-blocking FSM) |
| 20 | WINCH_CMD_CALIB_PH_2PT | Hiệu chuẩn pH 2 điểm chuẩn 4.01 & 6.86/7.00 |
| 21 | WINCH_CMD_SET_DP_RADIUS | Đặt bán kính Neo Ảo DP (M = bán kính × 10, vd 20 → 2.0m) |
| 22 | WINCH_CMD_SET_TX_INTERVAL | Đặt chu kỳ phát LoRa Telemetry (M = ms, 500..5000ms) |
| 23 | WINCH_CMD_OBSTACLE_AVOID_ON | Bật né vật cản tự động bằng cảm biến khoảng cách |
| 24 | WINCH_CMD_OBSTACLE_AVOID_OFF | Tắt né vật cản tự động |
| 25 | WINCH_CMD_SIREN_OFF | Tắt còi hú khẩn cấp từ xa |
| 26 | WINCH_CMD_LORA_PING | Gửi xung Ping đo độ trễ RTT LoRa 2 chiều |
| 27 | WINCH_CMD_SET_BAT_CELLS | Khóa số cell pin (M = 0: Tự động, 1..4: 1S..4S) |
| 28 | WINCH_CMD_SET_SOLAR_ECO | Bật/Tắt chế độ tiết kiệm năng lượng Solar Eco (M=1 Bật, 0 Tắt) |
| 29 | WINCH_CMD_WIFI_OTA_ON | Bật Wi-Fi OTA trên Phao USV từ xa qua LoRa |
| 30 | WINCH_CMD_WIFI_OTA_OFF | Tắt Wi-Fi OTA trên Phao USV để tiết kiệm pin |
| 31 | WINCH_CMD_SET_MAG_MOUNT | Kiểu lắp La bàn GY-271 (M=0..4, M=10: Đảo chiều Dọc/Pins) |
| 32 | WINCH_CMD_MAG_ALIGN_NORTH | Chuẩn 0° Bắc thật theo hướng Mũi Phao hiện tại |
| 33 | WINCH_CMD_CAL_MAG_SPIN | Tự quét 360° 12s nhận diện trục qua Gyro + lưu Hard/Soft-Iron NVS |
| 34 | WINCH_CMD_SIREN_PATTERN | Phát kiểu còi (m=0..11, 98: Im lặng Stealth, 99: Tự động) |
| 35 | WINCH_CMD_LORA_TX_PWR | Điều chỉnh công suất phát LoRa PA_BOOST từ xa (m = 10..20 dBm) |
| 36 | WINCH_CMD_WP_ABORT | Hủy nhiệm vụ khảo sát lưới Lawnmower Waypoint hiện tại |
| 37 | WINCH_CMD_LORA_PROFILE | Đổi cấu hình LoRa (0:SF7/500k, 1:SF7/250k, 2:SF8/125k, 3:SF9, 4:SF10) |
| 38 | WINCH_CMD_SIM4G_TURBO | Bật/Tắt tăng tốc song song SIM 4G LTE Turbo (m=1 Bật, 0 Tắt) |
| 39 | WINCH_CMD_WIFI_LINK_MODE | Chế độ Tri-Link (0: Auto, 1: Ưu tiên Wi-Fi, 2: Chỉ LoRa/4G) |
| 40 | WINCH_CMD_REVERSE_DEBRIS | Đảo chiều chân vịt gỡ rác/rong rêu không chặn (Non-blocking FSM) |
| 41 | WINCH_CMD_BINARY_TELE_MODE | Giao thức LoRa nhị phân <90B (0: CSV, 1: Dual, 2: Binary ưu tiên) |


## PHỤ LỤC B. CẤU TRÚC KHUNG NHỊ PHÂN 86 BYTE (UsvBinaryTelemetryV5)

Cấu trúc gói đóng gói chặt (#pragma pack(push, 1)) tại include/usv_common.h (dòng 1089–1136), ánh xạ sang Python struct BINARY_TELE_FMT = "<BBIiiHHHhhHHhhHHhHhHhHHHHHHHhHHHHBBBBBBBBBhIB" trong usv_protocol.py:


| Offset | Số byte | Trường C++ (Kiểu dữ liệu) | Hệ số mã hóa & Ý nghĩa vật lý |
| :--- | :--- | :--- | :--- |
| 0..1 | 2 | magic (uint8_t), version (uint8_t) | Hằng số cố định 0xA5 (BINARY_TELE_MAGIC) và 0x05 (BINARY_TELE_VERSION) |
| 2..5 | 4 | seq (uint32_t) | Số thứ tự khung tăng đơn điệu chống phát lại (Anti-Replay) |
| 6..13 | 8 | lat1e5, lng1e5 (int32_t) | Vĩ độ và kinh độ nhân 10^5 (độ phân giải xấp xỉ 1.11 m) |
| 14..27 | 14 | ph_x100, tds_ppm, ntu_x10, temp_x10, amp_x100, bat_x100, do_x100 | 6 chỉ tiêu nước (pH×100, TDS, NTU×10, Temp×10, DO×100) + dòng/áp pin tổng |
| 28..35 | 8 | roll_x10, pitch_x10, hdg_x10, depth_cm | Tư thế góc nghiêng Roll/Pitch (°×10), hướng mũi Heading và độ sâu tời (cm) |
| 36..49 | 14 | mpuT_x10, ec_uScm, s3ChipT_x10, spd_x100, alt_x10, homed_x10, tgtHdg_x10 | Nhiệt độ IMU/Chip S3, EC (µS/cm), tốc độ GNSS, độ cao, cự ly Home, góc đích |
| 50..61 | 12 | dist_cm, distL_cm, distR_cm, solv_x100, bstv_x100, solw_x10 | Khoảng cách 3 siêu âm (cm) + điện áp Solar, Boost và công suất Solar (W×10) |
| 62..69 | 8 | hw_mask, flags2, s3_bflags, bat_mv (uint16_t) | Bitmask 16 linh kiện, cờ mở rộng, cờ bo ESP32-S3, điện áp pin thô (mV) |
| 70..78 | 9 | stage, alerts, wqi, sats, pwrst, adcFault, ct_bits, s3_heap_kb, phSlopePct | Trạng thái tời, cảnh báo, VN-WQI, số vệ tinh, bậc pin, lỗi ADC, CT1/CT2, RAM S3, %slope pH |
| 79..80 | 2 | thermalMax_x10 (int16_t) | Nhiệt độ cực đại vùng quan sát Camera nhiệt (°C×10) |
| 81..84 | 4 | hmac32 (uint32_t) | 32-bit cao của HMAC-SHA256 ký trên 81 byte [0..80] |
| 85 | 1 | crc8 (uint8_t) | Keyed CRC-8 (đa thức 0x31, salt 0xA7) tính trên 85 byte [0..84] |


## PHỤ LỤC C. HỒ SƠ TÁI LẬP VÀ KIỂM CHỨNG ĐỘC LẬP

Người phản biện hoặc nhóm nghiên cứu khác có thể kiểm chứng toàn bộ các kết quả [M1], [M2], [M3] bằng các thông tin trạng thái kho mã nguồn và câu lệnh tái lập thu thập trực tiếp vào ngày 06/12/2026 dưới đây:

- Trạng thái Git (git log --oneline -12):

```text
3184a45 feat(pro): Upgrade full ChemStation AI PRO v5.2, thermal/CPL vision, 86B RF & KHKT suite
5e32f70 feat(usv): Upgrade USV v5.0 Tri-Link, 3D cockpit, Vision AI and GCS
9bd96be chore: merge initial remote README commit into project history
c00f21c feat: upload USV ChemStation water monitoring buoy project & wiring diagram
7e44dbb Initial commit
```

- Trạng thái tệp chưa commit tại thời điểm chạy (git status --short: 6 mục):

```text
?? docs/BAO_CAO_KHKT_LINH_VUC_10_15_TRANG.docx
?? docs/BAO_CAO_KHKT_LINH_VUC_10_15_TRANG.md
?? docs/BAO_CAO_SIEU_CHI_TIET_TINH_NANG_VA_CONG_DUNG_DU_AN.docx
?? docs/BAO_CAO_SIEU_CHI_TIET_TINH_NANG_VA_CONG_DUNG_DU_AN.md
?? docs/SO_NHAT_KY_VA_KICH_BAN_DEMO_THUC_CHIEN.md
?? docs/du_lieu_thuc_dia/
```

- Lệnh biên dịch firmware cho 3 bo mạch (PlatformIO, kiểm chứng tên môi trường trong platformio.ini):

```text
pio run -e esp32-s3-devkitc-1
pio run -e esp32cam
pio run -e esp32dev_gcs
```

- Lệnh tái lập kiểm thử phần mềm [M2] và khởi tạo/phân tích dữ liệu thực địa [M4]:

```text
python tests\test_all_suite.py
python tools\khkt_validation_suite.py --self-test
python tools\khkt_validation_suite.py --generate-templates docs\du_lieu_thuc_dia
python tools\khkt_validation_suite.py --suite virtual_do --csv docs\du_lieu_thuc_dia\01_virtual_do_validation.csv
python tools\khkt_validation_suite.py --suite rtca --csv docs\du_lieu_thuc_dia\02_rtca_raw_labeled.csv
python tools\khkt_validation_suite.py --suite ground_loop --csv docs\du_lieu_thuc_dia\03_ground_loop_3modes.csv
python tools\khkt_validation_suite.py --suite lora_rf --csv docs\du_lieu_thuc_dia\04_lora_rf_distance.csv
python tools\khkt_validation_suite.py --suite vision --csv docs\du_lieu_thuc_dia\05_water_vision_eval.csv
python tools\khkt_validation_suite.py --suite energy --csv docs\du_lieu_thuc_dia\06_ina219_energy_profile.csv
```

- Danh sách tệp mã nguồn cốt lõi cấu thành hệ thống: include/usv_common.h, platformio.ini, src/usv_buoy/config_pins.h, main.cpp, sensors_water.cpp, comms_lora_4g.cpp, failsafe_power.cpp, nav_pid.cpp, winch_ctrl.cpp; src/ground_station/gcs_config.h, gcs_comms.cpp, gcs_ui_tft.cpp, gcs_web.cpp, main.cpp; src/esp32_cam/main.cpp; usv_protocol.py, gcs_web_server.py, chemstation_auto_healer.py, gsheets_live_bridge.py, google_sheets_script.gs, ai_client.py, tools/khkt_validation_suite.py, tests/test_all_suite.py; public/index.html, cockpit.html, water_map_3d.html, hardware_3d.html, map.html, diag.html, console.html, cloud_dashboard_mobile.html, omni_vision_ai.js, usv_core.js, sw.js.

## PHỤ LỤC D. CHÚ GIẢI THUẬT NGỮ KỸ THUẬT (GLOSSARY)


| Thuật ngữ / Ký hiệu | Tên đầy đủ / Giải thích kỹ thuật ngắn gọn |
| :--- | :--- |
| USV | Unmanned Surface Vehicle — Thiết bị mặt nước không người lái tự hành. |
| GCS | Ground Control Station — Trạm điều khiển và giám sát mặt đất (ESP32 + TFT + Web Server). |
| Catamaran | Kết cấu tàu/phao hai thân nổi song song nối bằng khung sàn (khung 2 ống PVC xám thực tế của dự án). |
| IMRaD | Introduction, Methods, Results, and Discussion — Chuẩn cấu trúc bài báo khoa học thực nghiệm. |
| ADR | Adaptive Data Rate — Cơ chế tự thích nghi hệ số trải phổ và băng thông LoRa (Profile 0..4). |
| LBT | Listen-Before-Talk — Nghe kiểm tra kênh rảnh trên SX1278 (REG_MODEM_STAT 0x18) trước khi phát. |
| Time-on-Air (Airtime) | Tổng thời gian một khung tin vô tuyến chiếm dụng kênh truyền từ đầu Preamble đến hết Payload. |
| HMAC-32 | Mã xác thực thông điệp dùng hàm băm có khóa HMAC-SHA256 cắt lấy 32 bit cao kiểm tra đẳng thời gian. |
| Keyed CRC-8 | Mã kiểm tra dư vòng 8-bit dùng đa thức 0x31 và khóa muối 0xA7 để lọc sớm gói nhiễu. |
| Anti-Replay | Cơ chế chống tấn công phát lại bằng cách bắt buộc số thứ tự gói tin (seq) phải tăng nghiêm ngặt. |
| VSPI | Bus giao tiếp nối tiếp tốc độ cao trên ESP32 dùng chung giữa màn hình TFT (27 MHz) và LoRa (4 MHz). |
| MUX 4 pha | Ghép kênh phân chia thời gian bật tách riêng pH và TDS kèm hai khoảng xả tụ chống vòng đất. |
| RTCA | Thuật toán phát hiện và cô lập nhiễu bất thường thích ứng theo vận tốc tàu và tải động cơ. |
| DO & Henry–Weiss | Oxy hòa tan trong nước; mô hình Weiss (1970) ước lượng nồng độ bão hòa theo nhiệt và độ mặn. |
| NTU & TDS / EC | Độ đục quang học (NTU); Tổng chất rắn hòa tan (ppm) và Độ dẫn điện (µS/cm). |
| VN-WQI / QCVN 08 | Chỉ số chất lượng nước Việt Nam (0–100) và Quy chuẩn kỹ thuật quốc gia chất lượng nước mặt. |
| Tri-Link Handover | Cơ chế tự chuyển đổi liên kết giữa Wi-Fi Direct UDP (:4210), LoRa 433 MHz và SIM 4G LTE. |
| Digital CPL Shader | Thuật toán xử lý ảnh phân cực số trên GPU WebGL để triệt ánh nắng chói trên gợn sóng. |
| DP / RTH | Dynamic Positioning (Neo ảo giữ tọa độ GPS bằng chân vịt) và Return-To-Home (Tự quay về bờ). |
| PWA / SSE | Progressive Web App chạy offline qua Service Worker và luồng đẩy dữ liệu thời gian thực Server-Sent Events. |
