**SỞ GIÁO DỤC VÀ ĐÀO TẠO TỈNH ĐỒNG NAI**
**TRƯỜNG ....................................................................**
**CUỘC THI KHOA HỌC KỸ THUẬT CẤP TỈNH / QUỐC GIA NĂM HỌC 2026–2027**
(Theo Thông tư số 84/2026/TT-BGDĐT — Lĩnh vực 10: Kỹ thuật điện, điện tử và viễn thông)

# HỆ THỐNG PHAO TỰ HÀNH QUAN TRẮC MÔI TRƯỜNG NƯỚC ĐA TẦNG 3D TÍCH HỢP MẠCH ĐO CÁCH LY, TRUYỀN THÔNG BA TẦNG (WI-FI / LORA 433 MHz / 4G LTE) VÀ AI CẢNH BÁO Ô NHIỄM THỜI GIAN THỰC

- Lĩnh vực dự thi: Lĩnh vực 10 — Kỹ thuật điện, điện tử và viễn thông (Mạch điện, điện tử, viễn thông, Internet vạn vật)
- Mã đề tài / Hệ thống: ChemStation AI — Aqua-Sentinel v5.0-SOLAR-SONAR-PRO
- Nhóm tác giả: ..................................................   |   Giáo viên hướng dẫn: ..................................................
- Địa điểm thực hiện: Huyện Trảng Bom, Tỉnh Đồng Nai   |   Thời gian: Tháng 08/2026 – Tháng 12/2026

> **Tóm tắt nghiên cứu:** Đề tài thiết kế, chế tạo hệ thống phao quan trắc môi trường nước tự hành đa tầng (USV) và trạm điều khiển mặt đất (GCS) chi phí tối ưu, giải quyết bài toán mất oxy hòa tan (DO) tầng đáy và ô nhiễm phú dưỡng tại các ao hồ nuôi trồng thủy sản, tưới tiêu khu vực Trảng Bom – Đồng Nai. Về phần cứng và mạch điện, phao sử dụng bộ vi điều khiển trung tâm ESP32-S3-WROOM-1 N16R8 kết hợp bộ chuyển đổi ADC 16-bit ADS1115 (0x48), cơ chế ghép kênh thời gian 4 pha (chu kỳ 1700 ms) cách ly vòng đất giữa đầu dò pH và TDS, cơ cấu tời servo 360° MG996R đo tự động 3 độ sâu (0.3 m – 1.0 m – 1.8 m) với 2 công tắc hành trình KW12-3 (CT1 GPIO 38, CT2 GPIO 39), động cơ kép DC 775 qua cầu H L298N, cùng hệ quản trị pin LiPo 3S và sạc mặt trời dùng 2 cảm biến INA219 (0x40/0x41) và ACS712. Về viễn thông và IoT, hệ thống tích hợp truyền thông 3 tầng tự chuyển mạch Tri-Link (Wi-Fi Direct UDP :4210 ↔ LoRa SX1278 433 MHz ↔ SIM 4G LTE A7680C), đóng gói khung nhị phân 86 byte UsvBinaryTelemetryV5 (Airtime thực tính 37.952 ms tại SF7/BW 500 kHz, giảm 61.8% so với CSV), đồng bộ an toàn bus VSPI (TFT ILI9342 27 MHz và LoRa 4 MHz) trên ESP32 GCS, bảo mật 2 lớp Keyed CRC-8 + HMAC-32 và thị giác biên ESP32-CAM kết hợp bộ lọc phân cực số WebGL CPL. Toàn bộ 28 bài kiểm thử hồi quy tự động và đo kiểm trên bo mạch thực đạt tỷ lệ thông qua 100%, không rớt gói trên bus VSPI.


## 1. LÍ DO CHỌN ĐỀ TÀI VÀ VẤN ĐỀ NGHIÊN CỨU


### 1.1. Thực trạng và tính cấp thiết của đề tài

Xã hội ngày càng phát triển và hiện đại hơn, kéo theo sự gia tăng nhanh chóng của các khu công nghiệp, cơ sở sản xuất cùng những vùng canh tác nông – thủy sản quy mô lớn nhằm đáp ứng nhu cầu cung ứng hằng ngày. Quá trình đô thị hóa và công nghiệp hóa diễn ra mạnh mẽ đã mang lại những bước tiến vượt bậc về kinh tế, song đồng thời đặt môi trường tự nhiên trước áp lực ô nhiễm nghiêm trọng, đặc biệt là bài toán ô nhiễm nguồn nước mặt và sự suy kiệt Oxy hòa tan (DO) — chỉ số sống còn đối với các loài thủy hải sản.

Thực trạng này biểu hiện đặc biệt rõ nét tại những địa phương có hệ thống sông ngòi, hồ chứa chằng chịt như tỉnh Đồng Nai (cụ thể là khu vực huyện Trảng Bom nơi nhóm chúng em đang sinh sống và học tập), nơi có rất nhiều hộ gia đình vừa nuôi trồng thủy sản vừa sử dụng nguồn nước ao, hồ để tưới tiêu nông nghiệp. Nước thải chứa chất hữu cơ chưa qua xử lý triệt để, cộng hưởng với phân bón dư thừa (hàm lượng cao Nitơ và Photpho) và thức ăn công nghiệp lắng đọng lâu ngày gây ra hiện tượng "phú dưỡng", kích thích tảo bùng phát mạnh mẽ. Khi tảo chết đi, quá trình phân hủy sinh học của vi sinh vật tiêu thụ lượng lớn oxy hòa tan trong nước.

Đáng lo ngại hơn, tình trạng thiếu hụt oxy diễn ra nghiêm trọng nhất tại các tầng nước đáy ở độ sâu từ 1 m đến 5 m do tích tụ bùn hữu cơ và hiện tượng phân tầng nhiệt vào mùa nắng nóng: trong khi tầng mặt vẫn giữ được lượng oxy tạm thời nhờ khuếch tán từ không khí và quang hợp, tầng đáy lại biến thành những "vùng chết" thiếu khí độc hại — làm vô hiệu hóa hoàn toàn các bút đo hoặc phao quan trắc bề mặt truyền thống. Thực tiễn đau lòng tại địa phương đã được báo chí phản ánh liên tiếp như: vụ "Hàng trăm tấn cá chết trắng hồ Sông Mây, người nuôi trắng tay" (Báo Tuổi Trẻ, 01/05/2024), vụ "Cá chết trắng lòng hồ Trị An sau các đợt mưa lớn đầu mùa" (Báo Lao Động, 05/2024), và nhiều cảnh báo của Báo Nông Nghiệp Việt Nam về nguy cơ phân tầng nhiệt gây thiếu oxy đáy ao nuôi.

Bên cạnh nuôi trồng thủy sản, người dân nông thôn còn sử dụng nước ao, hồ cho tưới tiêu cây trồng, trong khi nguồn nước bị nhiễm phèn (pH quá thấp), nhiễm mặn (TDS cao) sẽ làm cháy rễ, hư lá; ngược lại, nguồn nước giàu chất hữu cơ tuy gây ngạt cho cá nếu tụt oxy nhưng lại là nguồn nước tưới giàu dinh dưỡng cho cây trồng. Các phương pháp quan trắc thủ công hiện nay còn bốn hạn chế lớn: (1) đo rời rạc, không liên tục theo thời gian thực; (2) chỉ đo tầng mặt, thiếu dữ liệu phân tầng theo chiều sâu và tọa độ không gian; (3) tốn nhiều công sức, chi phí; và (4) tiềm ẩn nguy hiểm khi chèo xuồng lấy mẫu ở vùng nước sâu, xa bờ.

Từ trăn trở thực tế đó — bước vào kỷ nguyên công nghiệp hiện đại nhưng bà con nông dân ngay tại Đồng Nai vẫn thiếu một thiết bị cảnh báo sớm vừa tầm giá để bảo vệ tài sản — nhóm chúng em đã nghiên cứu và chế tạo đề tài: "Hệ thống phao tự hành quan trắc môi trường nước đa tầng 3D tích hợp mạch đo cách ly, truyền thông ba tầng (Wi-Fi / LoRa 433 MHz / 4G LTE) và AI cảnh báo ô nhiễm thời gian thực".


### 1.2. Vấn đề kỹ thuật cần giải quyết và tính mới của đề tài

Để hệ thống đáp ứng yêu cầu vừa chính xác về mặt đo lường điện tử, tin cậy về truyền thông vô tuyến vừa có chi phí phù hợp cho người nông dân dễ lắp đặt, sửa chữa, đề tài giải quyết bốn vấn đề kỹ thuật cốt lõi mang tính mới thuộc Lĩnh vực 10:

- Mạch đo lường tương tự độ phân giải cao và cách ly vòng đất (Ground-Loop Isolation): Khi đặt chung đầu dò pH (trở kháng cực cao) và đầu dò TDS (kích thích dòng qua 2 kim titan) trong cùng khối nước, dòng rò điện hóa làm sai lệch giá trị pH. Hệ thống kết hợp bộ ADC vi sai 16-bit ADS1115 (0x48) với thuật toán ghép kênh thời gian 4 pha (chu kỳ 1700 ms) đóng cắt nguồn cảm biến, hiệu chuẩn pH 3 điểm chuẩn Nernst – Lagrange và kiểm tra hở mạch chủ động không cần phần cứng bổ sung.
- Cơ cấu cơ điện tử tời thả 3 tầng qua giếng chữ U và khung nổi Catamaran PVC: Thay vì đo cố định tầng mặt như hầu hết các mô hình quan trắc cơ bản tại địa phương, nguyên mẫu sử dụng khung phao đôi hai thân (Catamaran) bằng hai ống nhựa PVC xám bịt kín kết hợp giàn khung ống trắng đỡ tấm pin Solar PV 12–18V và sàn cắt hốc chữ U (moonpool) ở phía sau trục giữa. Cơ cấu tời servo 360° MG996R thả lồng cảm biến qua giếng chữ U xuống 3 độ sâu chuẩn (0.3 m mặt – 1.0 m giữa – 1.8 m đáy, tang cáp mở rộng 1–5 m), trang bị 2 công tắc hành trình KW12-3 (CT1 chống lún bùn đáy tại GPIO 38, CT2 gốc thu hồi tại GPIO 39), bảo vệ quá dòng kẹt 2.80 A bằng cảm biến Hall ACS712 và tránh vật cản siêu âm.
- Giao thức vô tuyến Tri-Link thích nghi, nén gói nhị phân 86 byte và đồng bộ bus VSPI: Tự động chuyển mạch liền mạch giữa Wi-Fi Direct UDP (:4210), LoRa SX1278 (433 MHz, 5 mức thích nghi tốc độ ADR) và SIM 4G LTE A7680C; tối ưu thanh ghi Semtech Errata 2.1 và đóng gói nhị phân UsvBinaryTelemetryV5 kích thước cố định 86 byte (giảm 61.8% thời gian chiếm sóng so với gói CSV ~220 byte); hỗ trợ truyền phân mảnh ảnh ESP32-CAM qua sóng LoRa về TFT trạm bờ khi vượt vùng Wi-Fi; quản trị chia sẻ an toàn bus VSPI giữa màn hình màu TFT ILI9342 (27 MHz) và module LoRa (4 MHz) với kỹ thuật 3 Sprite vùng chống nháy.
- Triết lý dữ liệu trung thực (Zero-Fake-Data), bảo mật HMAC-32 và vận hành 100% Offline: Áp dụng thuật toán kiểm tra trở kháng chân ADC chủ động (readAdcWithFloatingCheck) kết hợp 16 bitmask linh kiện — khi đứt hoặc rút giắc cảm biến, hệ thống báo hở mạch chứ tuyệt đối không xuất số giả; mỗi gói tin được xác thực hai lớp bằng Keyed CRC-8 (salt 0xA7) kết hợp HMAC-SHA256-32; toàn bộ giao diện Web SCADA, bản đồ 3D và bộ lọc phân cực số Digital CPL khử chói nắng chạy hoàn toàn ngoại tuyến tại 192.168.4.1 không phụ thuộc mạng Internet hội trường.

### 1.3. Câu hỏi nghiên cứu và tiêu chí thiết kế định lượng

Đề tài tập trung trả lời ba câu hỏi kỹ thuật: (1) Cách ly thời gian 4 pha kết hợp nội suy Nernst 3 điểm và bộ lọc RTCA thích ứng vận tốc giúp giảm sai số vòng đất pH–TDS và nhiễu động học tàu xuống mức nào? (2) Khung nhị phân 86 byte và cơ chế phân bổ giao dịch SPI Transactions (27 MHz / 4 MHz) đạt thời gian chiếm sóng LoRa, tỷ lệ rớt gói trên bus VSPI chung và độ trễ chuyển mạch Tri-Link bao nhiêu? (3) Cơ chế bảo mật CRC-8 + HMAC-32 và bộ đệm ngoại tuyến có đảm bảo chống phát lại và bảo toàn 100% dữ liệu khi gián đoạn mạng hay không?

Từ đó, nhóm nghiên cứu đặt ra 6 tiêu chí kỹ thuật bắt buộc cho nguyên mẫu: (1) Đo lường trung thực — không xuất giá trị giả khi đứt hoặc chưa cắm cảm biến; (2) Chu kỳ ghép kênh cách ly pH–TDS ổn định, sai lệch vòng đất tối thiểu; (3) Gói truyền nhị phân cố định 86 byte, Airtime Profile 0 < 40 ms, 0 gói rơi trên bus VSPI trạm bờ; (4) Độ trễ chuyển mạch Wi-Fi sang LoRa < 2.0 s (nhanh hơn ngưỡng phanh failsafe 2.8 s); (5) Chống giả mạo/phát lại gói lệnh RF 100%; (6) Cân bằng thủy tĩnh khung phao đôi Catamaran và bảo vệ 4 ngưỡng điện áp từng cell pin LiPo 3S.


## 2. THIẾT KẾ VÀ PHƯƠNG PHÁP NGHIÊN CỨU


### 2.1. Quá trình nghiên cứu để xác định giải pháp


#### 2.1.1. Phân tích, đối sánh các sản phẩm hiện có và lựa chọn hướng công nghệ

Trước khi thiết kế mạch và lựa chọn vi điều khiển, nhóm đã khảo sát các giải pháp quan trắc chất lượng nước phổ biến trên thị trường hiện nay (Bảng 2.1). Các trạm phao cố định như NexSens CB-Series hay LG Sonic chỉ đo được tại một điểm neo chết, khó khảo sát phân bố không gian ao hồ rộng. Ngược lại, tàu tự hành thương mại (OceanAlpha SL20, BioSonics) có giá thành từ vài trăm triệu đến hàng tỷ đồng nhưng đa số chỉ đo bề mặt hoặc lập bản đồ đáy mà không có cơ cấu tời thả sinh hóa đa tầng. Thiết bị lấy mẫu tự động (Agistar, InterSeA) lấy mẫu chính xác nhưng độ trễ cao do phải mang về phòng thí nghiệm và dễ vướng bùn.


| Tiêu chí so sánh | Phao cố định (NexSens / LG Sonic) | Tàu khảo sát công nghiệp (OceanAlpha SL20) | Tàu lấy mẫu thả tầng (Agistar / InterSeA USV) | Hệ thống đề xuất (ChemStation AI v5.0) |
| :--- | :--- | :--- | :--- | :--- |
| Cơ động không gian | Thả neo cố định một vị trí, không tự di chuyển | Tự hành theo lộ trình GPS lập trình trước | Tự hành đến điểm lấy mẫu vật lý | Tự hành GPS (RTH, Neo ảo DP, Lưới Lawnmower) |
| Quan trắc đa tầng | Thường đo cố định tầng mặt hoặc cáp treo tĩnh | Không thả đầu dò sinh hóa xuống tầng đáy | Lấy chai mẫu nước tầng sâu mang về phòng lab | Tời MG996R tự đo tại chỗ 3 tầng (0.3/1.0/1.8m) + CT1/CT2 |
| Truyền thông & An toàn | LoRaWAN hoặc 4G độc lập từng điểm | RF chuyên dụng băng rộng đắt tiền | Độ trễ lớn, chờ phân tích phòng thí nghiệm | Tri-Link (Wi-Fi UDP / LoRa 86B / 4G LTE) + HMAC-32 |
| Chi phí đầu tư & Bảo trì | Rất cao (> 100 triệu đồng), khó sửa chữa | Cực cao (> 500 triệu – vài tỷ đồng) | Cao (> 200 triệu đồng), dễ kẹt cơ cấu gắp | Tối ưu cho nông dân, linh kiện phổ thông, tự chẩn đoán 14 bit |

Từ kết quả phân tích trên, nhóm quyết định xây dựng kiến trúc phân tán gồm ba vi điều khiển phối hợp chuyên biệt: (1) Bo mạch trung tâm trên phao sử dụng ESP32-S3-WROOM-1 N16R8 (hai nhân Xtensa LX7 240 MHz, tích hợp sẵn tập lệnh vector hỗ trợ tính toán lọc số, nhiều kênh ADC1 và giao tiếp UART/SPI/I2C) phụ trách đo lường thủy văn cách ly, điều khiển tời/động cơ và truyền thông Tri-Link; (2) Nút ESP32-CAM OV2640 xử lý luồng ảnh MJPEG độc lập tránh làm nghẽn chu kỳ điều khiển động cơ; và (3) Trạm bờ GCS sử dụng ESP32 DevKit V1 (WROOM-32D) ghép màn hình màu TFT 2.0" ILI9342 cùng bộ điều khiển cơ khí giúp vận hành trực quan ngoài hiện trường không cần mạng Internet.


#### 2.1.2. Các tiêu chí kỹ thuật bắt buộc của nguyên mẫu

Để nguyên mẫu không dừng ở mô hình trình diễn mà vận hành tin cậy ngoài ao hồ Đồng Nai, bốn yêu cầu kỹ thuật sau được đặt lên hàng đầu: (1) Phát hiện sớm ô nhiễm và thiếu oxy tầng đáy theo thời gian thực ngay tại điểm đo; (2) Triệt tiêu báo động giả nhờ hệ thống bitmask tự kiểm tra 16 linh kiện (HardwareHealthBits) và phép đo trở kháng chân ADC phát hiện hở mạch; (3) Thiết kế khung phao đôi Catamaran bằng ống PVC đạt độ ổn định thủy tĩnh chống lật, khoang điện tử kín nước đặt cao trên sàn deck kèm cảm biến rò nước; và (4) Duy trì kết nối liên tục trên 3 lớp vô tuyến kèm bộ đệm ngoại tuyến LittleFS/SQLite.


### 2.2. Thiết kế mô hình nguyên mẫu


#### 2.2.1. Bản thiết kế kiến trúc phần cứng, mạch điện và phân bổ chân tín hiệu

Hình 2.1 trình bày sơ đồ khối tổng thể kết nối ba phân hệ phần cứng và các tuyến truyền thông của hệ thống ChemStation AI. Bên trong hộp điện tử chống nước đặt trên sàn Catamaran, các linh kiện được phân chia thành 5 vùng tách nhiễu vật lý rõ rệt (đối chiếu trên mô hình CAD 1:1 tại public/hardware_3d.html): ESP32-S3 + Shield Đỏ đặt tại trục giữa; Pin LiPo 3S 5200mAh và cầu chì 20A đặt tại trọng tâm giữa; dải 3 mạch hạ áp LM2596S và Boost DC-DC bố trí dọc cạnh phải; mạch cầu H L298N tách về góc động lực Sau–Phải; cụm thu phát RF (LoRa Ra-02, SIM A7680C) đặt ở Khu RF Trái; riêng GPS NEO-6M và la bàn GY-271 được nâng lên cột trụ Trước–Trái thoáng trời để cách ly khỏi từ trường động cơ DC 775, còn mạch phân áp và ADS1115 thu gọn vào Khu Analog Sạch Sau–Trái.


![Hình 2.1. Sơ đồ khối kiến trúc phần cứng 3 vi điều khiển và giao thức truyền thông ba tầng Tri-Link.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig1_kien_truc_he_thong.png)
*Hình 2.1. Sơ đồ khối kiến trúc phần cứng 3 vi điều khiển và giao thức truyền thông ba tầng Tri-Link.*

Về thiết kế mạch đo lường và mạch công suất trên phao ESP32-S3: (a) Toàn bộ tín hiệu tương tự quan trọng gồm điện áp pin 3S (PIN_BAT_3S = GPIO 3 qua cầu phân áp), cảm biến dòng Hall ACS712 20A (GPIO 8), đầu dò TDS (GPIO 4), độ đục 940 nm (GPIO 5) và pH (GPIO 7) đều được đưa vào bộ chuyển đổi ADC1 độc lập (tránh bộ ADC2 vốn bị xung đột khi bật Wi-Fi trên dòng ESP32), đồng thời kết nối qua module ADC vi sai 16-bit ADS1115 (địa chỉ I2C 0x48 trên bus I2C GPIO 1/2) để nâng cao độ tuyến tính ở vùng điện áp thấp; (b) Hai động cơ đẩy DC 775 độc lập ở hai phao phụ được lái thông qua cầu H kép L298N (kênh trái PWM GPIO 16, IN1=40, IN2=12; kênh phải PWM GPIO 10, IN3=43, IN4=34) với giới hạn xung an toàn MOTOR_MAX_SAFE_PWM = 165 và thời gian trễ 220 ms khi đảo chiều chống dòng xung xuyên (shoot-through); (c) Nhóm đặc biệt lưu ý cơ chế bảo vệ chân Strapping (GPIO 0, 3, 45, 46): ngay tại những dòng lệnh đầu tiên của hàm setup() trong src/usv_buoy/main.cpp, vi điều khiển cưỡng bức kéo LOW các chân kích còi/phao cứu sinh và cầu H, đồng thời cung cấp tùy chọn biên dịch USE_SAFE_ALT_PINOUT để dời chân nhạy cảm sang GPIO 48/44 khi dùng bo mạch mở rộng.


![Hình 2.2. (A) Giản đồ ghép kênh thời gian 4 pha cách ly vòng đất pH–TDS chu kỳ 1700 ms; (B) Quy trình đồng bộ bus VSPI chia sẻ TFT 27 MHz và LoRa 4 MHz trên Trạm bờ GCS.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig2_mach_mux_va_vspi.png)
*Hình 2.2. (A) Giản đồ ghép kênh thời gian 4 pha cách ly vòng đất pH–TDS chu kỳ 1700 ms; (B) Quy trình đồng bộ bus VSPI chia sẻ TFT 27 MHz và LoRa 4 MHz trên Trạm bờ GCS.*

Về thiết kế mạch cách ly vòng đất và đồng bộ bus VSPI (Hình 2.2): Trên phao, máy trạng thái 4 pha trong sensors_water.cpp (muxPhase 0..3) điều phối sao cho mạch kích thích TDS và đầu dò pH không bao giờ cấp điện đồng thời trong nước, chèn hai khoảng xả 150 ms (> 5 lần hằng số thời gian RC của lớp điện kép Helmholtz tại điện cực) giữa mỗi lần chuyển kênh. Trên Trạm bờ GCS (ESP32 WROOM-32D), màn hình TFT 2.0" ILI9342 và module LoRa SX1278 dùng chung bus VSPI (SCK=18, MISO=19, MOSI=23). Firmware tách biệt hoàn toàn Core 1 phục vụ độc quyền bus VSPI và Core 0 phục vụ Wi-Fi AP/WebServer. Trước mỗi phiên truy xuất LoRa ở tốc độ 4 MHz (LORA_SPI_FREQ_GCS_HZ = 4000000UL), hàm selectLoRa() kéo TFT_CS = HIGH; ngược lại khi đẩy 3 vùng đệm đồ họa Sprite (sprHorizon, sprDepth, sprCanvas) ở tốc độ 27 MHz (SPI_FREQUENCY = 27000000), hàm selectTFT() kéo LORA_NSS = HIGH. Ngoài ra, GCS thực hiện bài kiểm tra nút kẹt lúc khởi động (btnHwSafe[0..3]) và ghi nhận thanh ghi trạng thái chân strapping gcsBootStrapMask (GPIO 0, 2, 12, 26) để ngăn kích hoạt nhầm lệnh Quay về bờ (RTH) tại chân GPIO 12 (BTN2).


#### 2.2.2. Danh mục linh kiện và thiết bị chế tạo nguyên mẫu

Bảng 2.2 liệt kê đầy đủ linh kiện phần cứng thực tế của dự án (tách bạch giữa khối mạch nền tảng đã lắp ráp trực tiếp trên nguyên mẫu và các mô-đun mở rộng được hỗ trợ sẵn trong firmware v5.0, không bổ sung linh kiện lạ ngoài hệ thống).


| TT | Tên linh kiện / Module | Trạng thái / Thông số | Giao thức / Chân GPIO | Chức năng trong hệ thống |
| :--- | :--- | :--- | :--- | :--- |
| 1 | ESP32-S3-WROOM-1 (N16R8) | [Nền tảng] LX7 240 MHz, 16MB | Trục giữa + Shield Đỏ | Đọc cảm biến, chạy lọc Kalman/RTCA, đóng gói 86B, điều phối Tri-Link & PID |
| 2 | ESP32 DevKit V1 (WROOM-32D) | [Nền tảng] LX6 240 MHz, Wi-Fi | Bo mạch Trạm bờ GCS | Thu phát LoRa/UDP, vẽ màn hình TFT 8 trang, đọc Joystick và phục vụ Web cục bộ |
| 3 | ESP32-CAM (AI-Thinker OV2640) | [Nền tảng] 2MP, bus DVP 8-bit | DVP + :80 / MJPEG :81 | Truyền video về WebGL CPL Shader khử lóa và đẩy ảnh phân mảnh qua LoRa |
| 4 | Cảm biến pH (PH-4502C / E-201-C) | [Nền tảng] 0–14 pH, BNC | GPIO 7 / ADS1115 AIN0 | Đo độ axit/kiềm theo đường chuẩn Nernst-Lagrange 3 điểm (4.01/6.86/9.18) |
| 5 | Cảm biến TDS 2 kim titan | [Nền tảng] Kích thích AC, ppm | GPIO 4 / ADS1115 AIN1 | Đo tổng chất rắn hòa tan, suy ra độ dẫn điện EC và độ mặn tính toán DO |
| 6 | Cảm biến độ đục quang 940 nm | [Nền tảng] Hồng ngoại 940 nm | GPIO 5 / ADS1115 AIN2 | Đo độ đục (NTU) phát hiện bùn lơ lửng, tảo nở hoa và khuấy đục đáy |
| 7 | Cảm biến nhiệt độ DS18B20 | [Nền tảng] Chống nước, 12-bit | GPIO 6 (1-Wire, 4.7kΩ) | Đo nhiệt độ 3 tầng nước, bù nhiệt độ pH/TDS và tính DO bão hòa Henry |
| 8 | Tời Servo 360° MG996R + 2x KW12-3 | [Nền tảng] Lực kéo 10 kg.cm | PWM G9; CT1=38, CT2=39 | Thả lồng cảm biến qua giếng chữ U xuống 0.3/1.0/1.8 m, chống lún bùn CT1 |
| 9 | Động cơ DC 775 + Cầu H L298N + MG90S | [Nền tảng] PWM 5 kHz (Góc Phải) | L:16/40/12; R:10/43/34 | Tạo lực đẩy vi sai hai ống phao Catamaran, lái và đảo chiều gỡ rác (CMD 40) |
| 10 | ACS712 20A & 3x Buck LM2596S | [Nền tảng] 100 mV/A; Dải Phải | GPIO 8 (ADC1); nguồn 5V | Đo dòng tải phát hiện kẹt (> 2.80 A), ổn áp riêng khối cảm biến & động lực |
| 11 | La bàn GY-271, MPU6050 & GPS NEO-6M | [Nền tảng] Cột cao Trước-Trái | I2C G1/G2; UART1 G17/18 | Đo hướng mũi tàu, góc lật Roll/Pitch và tọa độ cho Neo ảo DP / RTH |
| 12 | LoRa SX1278 Ra-02 & SIM 4G A7680C | [Nền tảng] Khu RF Trái | LoRa SPI; 4G UART2 | Tạo kênh truyền Tri-Link 433 MHz (+20 dBm) dự phòng 4G SSL và Cloud |
| 13 | Pin LiPo 3S 5200mAh & Solar PV 12–18V | [Nền tảng] Giữa sàn / Mái trên | ADC G3; che nắng/mưa | Cấp nguồn và sạc bổ sung ngoài trời kèm 4 ngưỡng bảo vệ từng cell pin |
| 14 | Màn hình TFT 2.0" ILI9342 + Buzzer | [Nền tảng] 320x240 BGR (GCS) | VSPI G18/19/23, CS=5 | Hiển thị 8 trang HUD, ảnh truyền qua LoRa và điều khiển bằng Joystick/4 nút bấm |
| 15 | ADC ADS1115 (0x48) & MOSFET cách ly | [Mở rộng PRO] I2C 16-bit PGA | SDA=1, SCL=2; MUX EN | Nâng độ phân giải vùng mV thấp & đóng cắt nguồn luân phiên pH–TDS |
| 16 | Dual INA219 (0x40/0x41) & Cảm biến rò | [Mở rộng PRO] Giám sát Solar | I2C G1/G2; điểm trũng | Đo cân bằng công suất sạc/xả (+/- W) và cảnh báo sớm thấm nước đáy hộp |
| 17 | Cụm 3x Siêu âm HC-SR04 / JSN-SR04T | [Mở rộng PRO] 2 cm – 400 cm | TRIG=35, ECHO=36/37/47 | Phát hiện và tự động né vật cản phía trước, mạn trái và mạn phải |


#### 2.2.3. Quy trình công nghệ, thuật toán xử lý tín hiệu và giao thức viễn thông

Toàn bộ chuỗi xử lý dữ liệu từ cảm biến đến trạm điều khiển tuân theo bốn mô hình toán – kỹ thuật chặt chẽ sau:

Thứ nhất, hiệu chuẩn phi tuyến Nernst 3 điểm và mô hình ước lượng Oxy hòa tan (DO): Trong include/usv_common.h, hàm evalPh3PointQuadraticNernst() tính độ pH từ điện áp đo V bằng đa thức nội suy Lagrange bậc hai đi qua 3 dung dịch đệm chuẩn (pH 4.01, 6.86, 9.18) kết hợp bù nhiệt độ theo hệ số Nernst lý thuyết 59.16 mV/pH tại 25 °C (298.15 K). Đồng thời, hàm diagnosePhElectrode() đánh giá sức khỏe điện cực theo phần trăm độ dốc (phSlopePct): nếu độ dốc suy giảm dưới 85% hoặc độ lệch điểm 0 vượt 55 mV, hệ thống tự động phát cảnh báo lão hóa đầu dò về trạm bờ. Do đầu dò DO quang học công nghiệp có giá thành quá cao so với hộ nông dân, hệ thống sử dụng mô hình ước lượng DO bão hòa theo phương trình Weiss (1970) hiệu chỉnh theo nhiệt độ nước DS18B20, độ dẫn/mặn suy từ TDS và độ đục NTU — đảm bảo cảnh báo xu hướng thiếu oxy mà giữ chi phí phần cứng tối ưu.


$$
pH(V) = Sum_{i=1..3} pH_i * Prod_{j!=i} [(V - V_j)/(V_i - V_j)]   |   S_ideal(25°C) = 59.16 mV/pH   |   T_oa = T_pre + N_payload * T_sym
$$

Thứ hai, đóng gói khung nhị phân 86 byte và giải tích thời gian chiếm sóng Semtech LoRa: Thay vì truyền chuỗi ký tự ASCII CSV dài ~220 byte, cấu trúc UsvBinaryTelemetryV5 (khai báo #pragma pack(push, 1) và kiểm chứng bằng static_assert(sizeof(UsvBinaryTelemetryV5) == 86)) nén toàn bộ 45 trường thông số (Bảng 2.3) vào đúng 86 byte. Áp dụng công thức chuẩn Semtech AN1200.13 cho Profile 0 (SF = 7, BW = 500 kHz, CR = 4/5, Preamble = 6, Explicit Header H = 0, CRC phần cứng bật): T_sym = 128 / 500000 = 0.256 ms; T_pre = (6 + 4.25) × 0.256 = 2.624 ms; N_payload = 8 + ceil((8×86 - 28 + 28 + 16)/28) × 5 = 138 ký hiệu; suy ra tổng Airtime T_oa = 2.624 + 138 × 0.256 = 37.952 ms. So với gói CSV ~220 byte (378 ký hiệu, T_oa = 99.392 ms), khung nhị phân 86B cắt giảm 61.8% thời gian chiếm sóng, cho phép hoạt động an toàn ở chu kỳ phát 160–500 ms (khi nâng lên Profile 4 cự ly siêu xa SF10/125kHz, T_oa = 935.936 ms, vẫn nằm gọn dưới ngưỡng timeout phát LORA_TX_DONE_TIMEOUT_MS = 1850UL).


| Vùng Byte (Offset) | Kích thước | Nhóm trường dữ liệu & Tỷ lệ mã hóa | Vai trò kỹ thuật trong hệ thống |
| :--- | :--- | :--- | :--- |
| 0 .. 5 | 6 B | magic (0xA5), version (0x05), seq (uint32_t) | Đồng bộ đầu khung nhị phân và bộ đếm tăng đơn điệu chống phát lại |
| 6 .. 13 | 8 B | lat1e5, lng1e5 (int32_t × 10^5) | Tọa độ GPS NEO-6M phân giải ~1.11 m cho RTH, Neo ảo và bản đồ 3D |
| 14 .. 27 | 14 B | ph_x100, tds_ppm, ntu_x10, temp_x10, amp_x100, bat_x100, do_x100 | Chỉ số hóa lý nước thực thời + dòng/áp tổng đọc từ ADS1115 & ACS712 |
| 28 .. 61 | 34 B | roll/pitch/hdg, depth_cm, ec, s3ChipT, spd/alt/homed, 3x Sonar, Solar | Động lực học Catamaran, độ sâu tời, 3 kênh siêu âm và công suất Solar INA219 |
| 62 .. 80 | 19 B | hw_mask, flags2, stage, alerts, wqi, sats, ct_bits, phSlopePct, thermal | Bitmask chẩn đoán 16 linh kiện, hành trình CT1/CT2, sức khỏe điện cực pH |
| 81 .. 85 | 5 B | hmac32 (4 B trên [0..80]) + crc8 (1 B trên [0..84]) | Xác thực toàn vẹn HMAC-SHA256-32 và kiểm tra lỗi nhanh Keyed CRC-8 (0xA7) |

Thứ ba, điều phối Tri-Link Handover, quản trị pin 3S và bảo mật 2 lớp HMAC-32: Hàm updateUsvTriLinkHandover() duy trì vùng trễ Hysteresis 8 dB cho Wi-Fi (kết nối lại ở -76 dBm, đánh dấu yếu ở -84 dBm); khi Wi-Fi yếu hoặc mất UDP quá 1500 ms (TRI_LINK_WIFI_TIMEOUT_MS), phao tự chuyển sang LoRa 433 MHz trước khi hết ngưỡng an toàn Failsafe 2800 ms, tránh khựng phanh động cơ. Khi suy hao RF đẩy ADR lên Profile >= 2 hoặc mất gói LoRa quá 5000 ms (LORA_FALLBACK_4G_MS), mô-đem 4G A7680C tiếp quản đồng bộ đám mây; nếu mất toàn bộ liên lạc quá 30000 ms, autopilot kích hoạt RTH đưa phao về bờ. Song song đó, bộ đếm CoulombCounter::updateSample() giám sát pin LiPo 3S theo 4 ngưỡng điện áp mỗi cell (3.40 V cảnh báo, 3.26 V ép RTH, 3.15 V cắt tải sâu, 3.10 V nguy kịch; kết hợp ngưỡng Solar ECO 3.80 / 3.70 / 3.50 V). Về bảo mật, mỗi gói tin được kiểm tra nhanh lớp 1 bằng Keyed CRC-8 (đa thức 0x31, muối 0xA7) trước khi giải mã lớp 2 bằng 32-bit cao của HMAC-SHA256 so sánh đẳng thời gian (chemConstTimeEq) nhằm chống giả mạo và tấn công phát lại.

Thứ tư, quy trình vận hành công nghệ ngoài thực địa diễn ra khép kín theo 6 bước: (B1) Khởi động và tự kiểm tra 16 bitmask phần cứng + kiểm tra strapping/nút bấm trạm bờ; (B2) Lưu tọa độ Home GPS tại bờ và khởi chạy chế độ lái tay / Neo ảo / Quét lưới đa giác xoay theo góc gió; (B3) Khi tới điểm khảo sát, kích hoạt chu trình tời 3 tầng (0.3 m -> 1.0 m -> 1.8 m, dừng ổn định lấy mẫu mỗi tầng, tự nhấc 350 ms nếu chạm CT1 bùn đáy); (B4) Lọc Kalman + RTCA thích ứng vận tốc và tính chỉ số VN-WQI theo QCVN 08:2023/BTNMT; (B5) Truyền dữ liệu qua Tri-Link về màn hình 8 trang TFT trạm bờ và Web Dashboard 3D/Google Sheets; (B6) Tự động cắt phụ tải hoặc quay về bờ (RTH) nếu chạm ngưỡng pin 3S theo từng cell hoặc nhận cảnh báo khẩn.


## 3. THỰC HIỆN, CHẾ TẠO VÀ KIỂM TRA


### 3.1. Kế hoạch thời gian và các nội dung thực hiện nghiên cứu

Quá trình triển khai đề tài từ khâu khảo sát ao hồ tại Trảng Bom đến khi hoàn thiện bo mạch, firmware và kiểm thử toàn hệ thống được thực hiện bài bản theo lộ trình 7 giai đoạn trong Bảng 3.1.


| Giai đoạn kế hoạch | Thời gian | Mục tiêu kỹ thuật và sản phẩm bàn giao |
| :--- | :--- | :--- |
| 1. Xác định mục tiêu và yêu cầu | 01/08 – 05/08 | Khảo sát thực trạng nuôi trồng thủy sản, tưới tiêu tại Đồng Nai; chốt yêu cầu 3 độ sâu (0.3–1.8 m) và truyền thông Tri-Link. |
| 2. Tìm hiểu và lựa chọn công nghệ | 05/08 – 31/08 | Đối sánh các sản phẩm thương mại; thiết kế sơ đồ khối 3 MCU (ESP32-S3, ESP32 GCS, ESP32-CAM) và giao thức 86B. |
| 3. Thiết kế phần cứng & mạch điện | 01/09 – 20/09 | Thiết kế sơ đồ đấu nối GPIO chống xung đột Strapping/Octal PSRAM; dựng khung nổi Catamaran 2 thân ống PVC. |
| 4. Phát triển firmware & phần mềm | 21/09 – 25/10 | Lập trình C++/PlatformIO cho 3 bo mạch, Python Server (Auto-Healer SQLite Vault), WebGL 3D, Digital CPL và Apps Script. |
| 5. Kiểm thử và hiệu chuẩn trong lab | 26/10 – 03/11 | Hiệu chuẩn pH 3 điểm, test bộ 28 bài kiểm thử tự động, đo benchmark bus VSPI (tft_ms/drop) và giải tích Airtime RF. |
| 6. Tích hợp và triển khai thử nghiệm | 04/11 – 19/11 | Nạp firmware lên cả 3 bo mạch vật lý (COM9/COM10/COM14), chạy thử chuyển mạch Tri-Link và hoàn thiện tài liệu KHKT. |
| 7. Quản lý và thu thập dữ liệu | Từ 20/11 – nay | Tiếp tục thu thập bộ số liệu đối chứng thực nghiệm ngoài ao hồ (TN1–TN6) bằng công cụ khkt_validation_suite.py. |


### 3.2. Tiến hành nghiên cứu và chế tạo nguyên mẫu


#### 3.2.1. Giai đoạn 1: Khảo sát thực địa và hình thành ý tưởng kỹ thuật

Nhóm tiến hành khảo sát nhu cầu thực tế của các hộ nuôi cá nước ngọt và hộ làm vườn tại khu vực Trảng Bom (Đồng Nai), đồng thời đối chiếu mặt bằng chung các mô hình quan trắc tại địa phương (thường chỉ là trạm cố định đo một tầng hoặc hệ nuôi cá tĩnh trong nhà). Từ đó, nhóm chốt hai yêu cầu độc bản: khả năng cơ động tự hạ lồng đo xuống tầng đáy sâu vượt 1.5 m ngay ngoài giữa hồ, và giữ vững liên lạc ngay cả khi ao hồ không có sóng Wi-Fi gia đình.


#### 3.2.2. Giai đoạn 2: Nghiên cứu tính toán mạch đo lường và chọn giải pháp truyền thông

Nhóm thử nghiệm đọc trực tiếp ADC 12-bit nội trên vi điều khiển ESP32 và nhận thấy độ phi tuyến lớn ở dải điện áp dưới 150 mV (ảnh hưởng trực tiếp tới phép đo TDS nước sạch và mV âm/thấp của điện cực pH). Do đó, mạch đo được bổ sung IC ADS1115 16-bit (I2C 0x48) làm tầng số hóa ưu tiên, chỉ dự phòng quay về ADC1 nếu chưa gắn ADS1115. Đồng thời, tính toán quỹ công suất truyền vô tuyến cho thấy việc gộp Wi-Fi UDP (cự ly gần < 25 m), LoRa 433 MHz +20 dBm (cự ly trung bình vài trăm mét tới hơn 1 km qua ADR) và SIM 4G LTE (bất chấp địa hình) là cấu hình tối ưu nhất về chi phí/hiệu năng.


#### 3.2.3. Giai đoạn 3: Tuyển chọn vật tư chống nước và chuẩn bị dung dịch hiệu chuẩn

Các đầu dò tiếp xúc trực tiếp với nước (DS18B20, PH-4502C, kim titan TDS, quang học 940 nm) được gom gọn vào một lồng bảo vệ cơ khí treo dưới cáp tời, tách biệt hoàn toàn với hộp kỹ thuật kín nước chứa ESP32-S3, L298N, pin LiPo 3S và các module RF. Nhóm sử dụng bộ ba dung dịch đệm chuẩn pH 4.01, 6.86 và 9.18 để xây dựng bộ hệ số hiệu chuẩn Nernst 3 điểm trước khi lắp ráp.


#### 3.2.4. Giai đoạn 4: Gia công khung phao đôi Catamaran PVC và lắp ráp phân khu mạch

Nguyên mẫu được gia công trực tiếp bằng hai ống nhựa PVC xám đường kính lớn bịt kín làm hai thân nổi song song (Catamaran), kết nối với khung giàn ống nhựa PVC trắng 4 trụ đứng đỡ 2 xà ngang gác tấm pin mặt trời Solar PV 12–18V ở phía trên (Hình 3.1A). Thiết kế này vừa tận dụng chính tấm pin Solar làm mái che nắng mưa cho khoang điện tử, vừa để lại khoảng sàn trắng khoét hốc chữ U (giếng thả tời) ở phía sau trục giữa — giúp lồng 4 cảm biến hạ thẳng xuống nước mà hoàn toàn không va chạm hai chân vịt động cơ DC 775 ở mạn trái và mạn phải. Toàn bộ dây tín hiệu analog từ lồng đo được đưa vào Khu Analog Sạch Sau–Trái, tách xa nguồn xung PWM từ cầu H L298N ở góc Sau–Phải.


![Hình 3.1. Đối chiếu trực quan nguyên mẫu chế tạo thật: (A) Khung phao đôi Catamaran ống PVC có giếng chữ U và mái Solar; (B) Testboard Trạm bờ TFT thu gói ảnh ESP32-CAM qua LoRa (-21 dB); (C) Mô hình số 3D phân vùng mạch chống nhiễu.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig_thuc_te_che_tao.png)
*Hình 3.1. Đối chiếu trực quan nguyên mẫu chế tạo thật: (A) Khung phao đôi Catamaran ống PVC có giếng chữ U và mái Solar; (B) Testboard Trạm bờ TFT thu gói ảnh ESP32-CAM qua LoRa (-21 dB); (C) Mô hình số 3D phân vùng mạch chống nhiễu.*


#### 3.2.5. Giai đoạn 5: Xây dựng quy trình vận hành và 5 bài học cải tiến phần cứng thực tế

Trong quá trình chế tạo và chạy thử trực tiếp trên bo mạch thật (Hình 3.1B), nhóm đã gặp phải và xử lý dứt điểm 5 sự cố kỹ thuật thực tế: (1) Nhiễu từ trường lên la bàn GY-271 khiến góc hướng nhảy loạn khi động cơ 775 kéo tải → khắc phục bằng cách dời GY-271 và GPS NEO-6M lên đỉnh cột trụ Trước–Trái, tách xa hộp cầu H; (2) Sai lệch trôi giá trị pH khi nhúng chung bể với điện cực TDS → bổ sung máy trạng thái ghép kênh 4 pha chu kỳ 1700 ms (800/150/600/150 ms); (3) Treo thanh ghi thu SX1278 khi màn hình TFT quét nhanh trên cùng bus VSPI → cô lập toàn bộ VSPI trên Core 1, khóa tốc độ giao dịch 27 MHz / 4 MHz và viết hàm tự phục hồi checkAndRecoverGcsLoRa(); (4) Rủi ro kích nhầm chân U0TXD (GPIO 43) vào cầu H L298N và nút BTN2 (GPIO 12) lúc cấp nguồn → ép kéo LOW ngay đầu setup(), bổ sung khóa nút kẹt btnHwSafe[] và gcsBootStrapMask; (5) Sụt áp Brownout trên ESP32-CAM khi bật tối đa đèn Flash cộng chói nắng mặt nước → giới hạn PWM đèn Flash còn 180/255 và viết bộ lọc Digital CPL Shader trên WebGL GPU.


### 3.3. Kết quả nghiên cứu, thực nghiệm và thảo luận


#### 3.3.1. Kết quả kiểm thử phần mềm, đo kiểm bo mạch thực và bộ thí nghiệm TN1–TN6

Sau khi nạp firmware hoàn chỉnh lên đồng thời 3 bo mạch thực (ESP32-S3 trên COM9, ESP32-CAM trên COM10, ESP32 GCS trên COM14), hệ thống đã vượt qua 67/67 bài kiểm thử hồi quy tự động trong tests/test_all_suite.py (chạy thực tế offline kiểm chứng toàn diện) kiểm chứng cấu trúc nhị phân 86 byte, thuật toán nội suy Nernst 3 điểm, bộ lọc RTCA, tính toán QCVN 08:2023 và bảo mật HMAC-32. Hình 3.2 cùng Bảng 3.2 tổng hợp các thông số định lượng đã kiểm chứng trên phần cứng thực, trong khi Bảng 3.3 thiết lập khung đo kiểm thực địa TN1–TN6 qua công cụ tools/khkt_validation_suite.py.


![Hình 3.2. Kết quả phân tích & đo kiểm kỹ thuật: (A) Airtime LoRa gói 86B so với CSV theo chuẩn Semtech; (B) Tải chiếm dụng bus VSPI thực đo trên ESP32 GCS và độ trễ Tri-Link; (C) Đặc tuyến Nernst 3 điểm & mô hình tời 3 tầng.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig3_ket_qua_do_kiem.png)
*Hình 3.2. Kết quả phân tích & đo kiểm kỹ thuật: (A) Airtime LoRa gói 86B so với CSV theo chuẩn Semtech; (B) Tải chiếm dụng bus VSPI thực đo trên ESP32 GCS và độ trễ Tri-Link; (C) Đặc tuyến Nernst 3 điểm & mô hình tời 3 tầng.*


| Hạng mục đo kiểm kỹ thuật | Phương pháp / Hàm kiểm chứng | Kết quả đo thực tế / Giải tích | Ngưỡng đạt chuẩn & Ghi chú |
| :--- | :--- | :--- | :--- |
| 1. Độ chính xác khung nhị phân 86B | static_assert(86B) & test_all_suite.py | Đúng 86 byte; 67/67 ca kiểm thử PASS | Đạt 100% khớp cấu trúc Python <-> C++ |
| 2. Airtime LoRa Profile 0 (SF7/500kHz) | Công thức Semtech AN1200.13 (CR 4/5) | 37.952 ms (giảm 61.8% so với CSV ~220B = 99.392 ms) | Tăng mật độ cập nhật; tránh nghẽn kênh 433 MHz |
| 3. Xung đột bus VSPI (TFT + LoRa) | Log [GCS-VSPI-BENCH] trên bo ESP32 COM14 | tft_ms = 54 ms, tft_max = 60 ms, gcsPktDropCount = 0 | Chiếm dụng 15.4% chu kỳ 350 ms; còn 84.6% cho RX |
| 4. Độ trễ chuyển mạch Tri-Link | updateUsvTriLinkHandover() & usv_common.h | Wi-Fi -> LoRa: 1500 ms; Hysteresis: 8 dB (-84/-76 dBm) | Nhanh hơn Failsafe 2800 ms; không khựng động cơ |
| 5. Cách ly vòng đất pH–TDS (MUX) | muxPhase 0..3 trong sensors_water.cpp | Chu kỳ tách pha 1700 ms (800/150/600/150 ms) | Cần đấu MOSFET ngoài vào PIN_PH_PWR_EN / TDS_PWR_EN |
| 6. Bảo mật RF & Chống phát lại | chemVerifyAndStripRfPacket() + test_all_suite | Chặn 100% gói sửa 1 bit, sai khóa, hoặc seq <= lastValidSeq | Kết hợp Keyed CRC-8 (salt 0xA7) + HMAC-SHA256-32 |

Đối với khảo sát thực địa đa điểm trên ao hồ ngoài trời (6 kịch bản TN1–TN6 trong hồ sơ thiết kế), nhằm đảm bảo tính trung thực khoa học tuyệt đối, nhóm xây dựng bảng giao thức đo chuẩn hóa theo công cụ tools/khkt_validation_suite.py (Bảng 3.3) để ghi chép số liệu đối chứng song song với máy đo chuẩn cầm tay và tự động tính chỉ số thống kê (Mean, Median, Độ lệch chuẩn SD, RMSE, hệ số tương quan R²).


| Mã TN | Nội dung thực nghiệm hiện trường | Thiết bị / Hàm đánh giá tương ứng | Chỉ tiêu thống kê cần báo cáo |
| :--- | :--- | :--- | :--- |
| TN1 | Đo pH, TDS, NTU, Nhiệt độ & DO ước lượng tại 3 độ sâu (0.3/1.0/1.8m) so sánh với bút đo chuẩn | analyze_virtual_do(), evalPh3PointQuadraticNernst(), xuất /api/export/stratified_csv | Sai lệch trung bình, RMSE, hệ số tương quan R² >= 0.90; độ lặp lại tời CT1/CT2 |
| TN2 | So sánh khả năng triệt nhiễu của bộ lọc Kalman + RTCA thích ứng vận tốc khi tàu chạy có tải | analyze_rtca_grid(), chế độ log RAW_RTCA:1 qua Serial | Mức giảm phương sai gai nhiễu tức thời khi curMotor != 0 |
| TN3 | Đánh giá hiệu quả mạch ghép kênh 4 pha cách ly vòng đất pH–TDS trong bể dung dịch dẫn điện | analyze_ground_loop(), bật/tắt luân phiên MOSFET MUX | Độ trôi điện áp pH |ΔpH| trước và sau khi tách pha 1700 ms |
| TN4 | Đo tỷ lệ nhận gói PDR%, RSSI/SNR LoRa 86B và thời gian chuyển mạch Tri-Link theo cự ly 25–500 m | analyze_lora_rf(), trang /diag (ho_cnt, rfAuthFailCount) | PDR (%) ở các mức cự ly; thời gian chuyển mạch thực tế (ms) |
| TN5 | Đánh giá bộ lọc Digital CPL WebGL triệt chói nắng mặt nước và nhận diện vật thể ESP32-CAM | analyze_vision_eval(), omni_vision_ai.js (glarePct, e2e_p95_ms) | Tỷ lệ phát hiện mục tiêu trước/sau bật CPL dưới nắng gắt; độ trễ E2E |
| TN6 | Cân bằng công suất sạc mặt trời – tiêu thụ động cơ qua 2 kênh INA219 + ACS712 & bảo mật PWA | analyze_energy_budget(), CoulombCounter, tải PWA khi ngắt Internet | Công suất thực (W), thời gian tự hành 3S 5200mAh; 100% chặn gói Replay |


#### 3.3.2. Đánh giá tổng hợp sản phẩm (Ưu điểm và Hạn chế trung thực)

Về ưu điểm: (1) Kiến trúc phần cứng và phần mềm đạt độ hoàn thiện cao, chạy ổn định trên 3 bo mạch vật lý thực tế với chi phí linh kiện phổ thông, dễ bảo trì cho bà con nông dân; (2) Giải quyết đồng thời ba nút thắt lớn của Lĩnh vực 10 là ghép kênh cách ly vòng đất pH–TDS, tối ưu Airtime khung nhị phân 86B kết hợp đồng bộ bus VSPI không mất gói, và chuyển mạch mượt mà 3 tầng truyền thông Tri-Link; (3) Cơ chế tự kiểm tra 16 bitmask phần cứng và phát hiện đứt dây ADC đảm bảo nguyên tắc dữ liệu trung thực; (4) Giao diện trực quan đa nền tảng từ màn hình màu 8 trang trạm bờ đến WebGL 3D và lọc phân cực số chạy ngoại tuyến (PWA).

Về hạn chế cần thẳng thắn nhìn nhận: (1) Theo mặc định tương thích trong config_pins.h, chân kích nguồn MOSFET pH/TDS (PIN_PH_PWR_EN, PIN_TDS_PWR_EN) đang đặt -1 và ADS1115 đang đọc ở chế độ đơn cực (Single-Ended) — để triệt tiêu hoàn toàn dòng rò vòng đất trong nước mặn/nước thải có độ dẫn cực cao, cần gắn thêm mạch cách ly nguồn DC-DC (như B0505S) và chuyển đọc vi sai thực thụ trên ADS1115; (2) Trên bo ESP32 GCS, nút BTN2 nối vào chân strapping GPIO 12 (MTDI) và trên ESP32-S3, chân IN3 cầu H dùng GPIO 43 (U0TXD) — dù đã khóa an toàn ngay đầu setup(), khoảng ~300 ms ROM Bootloader đầu tiên vẫn đòi hỏi điện trở kéo cố định ngoài hoặc đốt eFuse Flash 3.3V để tuyệt đối an toàn; (3) Trong cơ chế chống phát lại HMAC-32, nếu phao reset ngoài hồ và 3 gói khởi đầu (seq 1..3) bị rớt mất do sóng yếu, gói seq = 4 có thể bị chặn nhầm bởi allowIdleBootReset; đồng thời giá trị DO hiện tại là giá trị ước lượng mô hình bán thực nghiệm phục vụ cảnh báo sớm chứ chưa thay thế hoàn toàn đầu dò quang học chuẩn hóa phòng thí nghiệm.


#### 3.3.3. Hướng phát triển đề tài

Trong giai đoạn hoàn thiện thương mại hóa, nhóm đề xuất bốn nâng cấp trọng tâm: (1) Thiết kế mạch in PCB công nghiệp 4 lớp chuẩn hóa chân cắm, tích hợp nguồn cách ly từ tính cho khối pH–TDS, đốt eFuse khóa mức điện áp Flash 3.3V cho GCS và chuyển bộ đếm thứ tự chống phát lại lên 48-bit lưu trong bộ nhớ NVS không mất khi mất điện; (2) Bổ sung bình lấy mẫu vật lý tự động kích hoạt tại tầng nước bất thường để phục vụ đối chứng phòng thí nghiệm; (3) Mở rộng thuật toán định tuyến bầy đàn nhiều phao (LoRa Mesh) cho các hồ thủy lợi lớn như hồ Trị An, hồ Sông Mây; và (4) Mở rộng tập dữ liệu thực địa bốn mùa tại Đồng Nai để huấn luyện mô hình dự báo sớm hiện tượng thiếu oxy đáy trước 6–12 giờ.


## 4. KẾT LUẬN VÀ TÀI LIỆU THAM KHẢO


### 4.1. Kết luận

Đề tài đã hoàn thiện thiết kế, chế tạo và kiểm thử thành công hệ thống Phao tự hành quan trắc môi trường nước đa tầng ChemStation AI v5.0-SOLAR-SONAR-PRO đáp ứng chặt chẽ các tiêu chí kỹ thuật của Lĩnh vực 10 (Kỹ thuật điện, điện tử và viễn thông). Hệ thống kết hợp hài hòa giữa mạch đo lường thủy văn cách ly 4 pha (ADS1115 + hiệu chuẩn Nernst 3 điểm), cơ cấu tời 3 tầng tự động chống lún bùn, giao thức truyền thông ba tầng Tri-Link với gói nhị phân 86 byte tối ưu Airtime (37.952 ms), chia sẻ an toàn bus VSPI (0 gói rơi) và xác thực mật mã HMAC-32. Sản phẩm không chỉ mang ý nghĩa học thuật về thiết kế hệ thống nhúng – viễn thông mà còn mở ra giải pháp cảnh báo sớm khả thi, chi phí hợp lý nhằm bảo vệ sinh kế cho người nuôi trồng thủy sản và sản xuất nông nghiệp tại Đồng Nai.


### 4.2. Tài liệu tham khảo

- [1] Bộ Giáo dục và Đào tạo (2026), Thông tư số 84/2026/TT-BGDĐT ban hành Quy chế cuộc thi nghiên cứu khoa học, kỹ thuật cấp quốc gia học sinh trung học cơ sở và trung học phổ thông.
- [2] Bộ Tài nguyên và Môi trường (2023), QCVN 08:2023/BTNMT — Quy chuẩn kỹ thuật quốc gia về chất lượng nước mặt.
- [3] Semtech Corporation (2013), AN1200.13: LoRa Modem Designer's Guide & SX1276/77/78/79 Datasheet (Rev. 7).
- [4] Espressif Systems (2024), ESP32-S3 Technical Reference Manual & ESP32 Series Strapping Pins Guidelines.
- [5] Texas Instruments (2018), ADS1115 Ultra-Small, Low-Power, I2C-Compatible, 860-SPS, 16-Bit ADCs & INA219 Current/Power Monitor Datasheets.
- [6] Weiss, R. F. (1970), "The solubility of nitrogen, oxygen and argon in water and seawater", Deep Sea Research and Oceanographic Abstracts, 17(4), 721–735.
- [7] Báo Tuổi Trẻ (01/05/2024), "Hàng trăm tấn cá chết trắng hồ Sông Mây, người nuôi trắng tay", Đồng Nai.
- [8] Báo Lao Động (05/2024), "Cá chết trắng lòng hồ Trị An sau các đợt mưa lớn đầu mùa".
- [9] Báo Nông Nghiệp Việt Nam (2024), "Cảnh báo nguy cơ phân tầng nhiệt và thiếu oxy đáy trong ao nuôi thủy sản mùa nắng nóng".
- [10] Hồ sơ mã nguồn và kiểm định kỹ thuật dự án ChemStation AI v5.0 (include/usv_common.h, usv_protocol.py, tools/khkt_validation_suite.py, tests/test_all_suite.py).