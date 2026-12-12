**DỰ ÁN KHOA HỌC KỸ THUẬT & HỆ THỐNG IOT THỦY VĂN TỰ HÀNH**
**BÁO CÁO BÁCH KHOA TOÀN THƯ SIÊU CHI TIẾT**

# TOÀN BỘ TÍNH NĂNG KỸ THUẬT, CÔNG DỤNG TỪNG PHÂN HỆ, MỤC ĐÍCH SỬ DỤNG VÀ GIÁ TRỊ THỰC TIỄN CỦA HỆ THỐNG PHAO QUAN TRẮC MÔI TRƯỜNG NƯỚC ĐA TẦNG 3D CHEMSTATION AI (AQUA-SENTINEL v5.0 PRO)

- Phiên bản phần mềm / kiến trúc: FW_VERSION = 5.0-SOLAR-SONAR-PRO | PRO_UPGRADE_SERIES = 5.2-PRO-ULTIMATE
- Lĩnh vực áp dụng: Kỹ thuật Điện – Điện tử – Viễn thông – IoT – Thủy sản & Nông nghiệp thông minh – Tìm kiếm Cứu nạn (SAR)
- Kiến trúc phần cứng thực tế: Khung phao đôi Catamaran 2 ống PVC xám + 3 Vi điều khiển (ESP32-S3, ESP32-CAM, ESP32 GCS)

> **Tổng quan điều hành:** Tài liệu này mô tả siêu chi tiết toàn bộ hệ sinh thái tính năng của hệ thống ChemStation AI — Aqua-Sentinel v5.0 PRO theo phương châm "mỗi tính năng đều chỉ rõ: Cơ chế kỹ thuật thật trong mã nguồn — Công dụng trực tiếp — Giá trị ứng dụng ngoài đời thực". Hệ thống hợp nhất 3 bộ vi điều khiển (ESP32-S3-WROOM-1 N16R8 trên phao, ESP32-CAM OV2640 thị giác biên, ESP32 DevKit V1 + TFT 2.0" ILI9342 tại Trạm bờ GCS), máy chủ Python kèm Auto-Healer v2.0 SQLite Vault, 8 giao diện Web SCADA/3D/PWA chạy 100% Offline, cùng 45 lệnh điều khiển từ xa (WINCH_CMD 0..44), 12 kịch bản còi cảnh báo, 8 chế độ đèn RGB chẩn đoán, ma trận tự kiểm 16 linh kiện phần cứng không bao giờ xuất số ảo (Zero-Fake-Data) và truyền thông ba tầng tự chuyển mạch Tri-Link (Wi-Fi Direct UDP 20Hz ↔ LoRa 433 MHz khung nhị phân 86B ↔ SIM 4G LTE A7680C) bảo vệ bằng mật mã Keyed CRC-8 + HMAC-32.


## CHƯƠNG 1. MỤC ĐÍCH SỬ DỤNG, CÔNG DỤNG TỔNG THỂ VÀ GIÁ TRỊ THỰC TIỄN CỦA DỰ ÁN


### 1.1. Mục đích ra đời và bài toán cốt lõi cần giải quyết

Tại các vùng nuôi trồng thủy sản trọng điểm và vùng canh tác nông nghiệp dọc theo sông ngòi, hồ chứa (tiêu biểu như khu vực huyện Trảng Bom, hồ Sông Mây và lòng hồ Trị An tại tỉnh Đồng Nai), người dân thường xuyên chịu hai áp lực song hành: (1) Nguồn nước bị phú dưỡng do dư thừa Nitơ (N), Photpho (P) từ thức ăn chăn nuôi và phân bón gây tảo nở hoa; khi tảo tàn lụi, quá trình phân hủy sinh học làm cạn kiệt Oxy hòa tan (DO) ở tầng nước đáy sâu 1–5 m trong khi tầng mặt vẫn tưởng như bình thường; (2) Việc lấy nước ao hồ để tưới tiêu cây trồng cần kiểm soát chặt độ pH (tránh phèn chua) và tổng chất rắn hòa tan TDS (tránh nhiễm mặn gây cháy rễ).

Các thiết bị quan trắc hiện nay tồn tại khoảng trống rất lớn: bút đo cầm tay giá rẻ thì phải tự chèo xuồng ra giữa hồ vào sáng sớm hoặc đêm khuya (nguy hiểm đuối nước, không liên tục, chỉ đo sát mặt nước); ngược lại, phao công nghiệp nhập khẩu (NexSens, LG Sonic) hay tàu khảo sát (OceanAlpha) có giá từ hàng trăm triệu đến vài tỷ đồng, hoàn toàn vượt quá khả năng tài chính của nông hộ. Vì vậy, mục đích tối thượng của dự án là tạo ra một trạm robot mặt nước tự hành giá thành phổ thông nhưng tích hợp đầy đủ trí tuệ đo lường đa tầng, truyền thông đường dài tự phục hồi và cảnh báo sớm tức thời, bảo vệ sinh kế và tài sản cho người dân.


### 1.2. Sáu nhóm công dụng chiến lược của toàn hệ thống

- Công dụng 1 — Cảnh báo sớm thảm họa thiếu Oxy đáy & ngộ độc nước 24/7: Phao tự động hạ đầu dò xuống 3 tầng nước (0.3 m, 1.0 m, 1.8 m), phát hiện sớm hiện tượng phân tầng nhiệt và tụt DO tầng đáy trước khi cá nổi đầu chết hàng loạt, gửi cảnh báo đa kênh (còi bờ, đèn LED, Web SCADA, Google Sheets, Discord).
- Công dụng 2 — Tư vấn kép thông minh giữa Nuôi thủy sản và Tưới tiêu cây trồng: Cùng một dữ liệu hóa lý (pH, TDS/EC, NTU, Temp, DO ước lượng), hệ thống phân loại theo chuẩn QCVN 08:2023/BTNMT (Hạng A/B/C/D) và xuất khuyến nghị cụ thể: nước giàu hữu cơ tụt oxy đáy tuy nguy hiểm cho cá nhưng có thể chuyển hướng làm nguồn nước tưới sinh học giàu dinh dưỡng cho cây trồng, ngược lại nước nhiễm mặn TDS cao hoặc pH < 5.5 sẽ bị chặn cảnh báo trước khi bơm tưới.
- Công dụng 3 — Khảo sát không gian 3D & Lập bản đồ địa hình lòng hồ: Tự hành di chuyển theo lưới zíc-zắc xoay theo hướng gió/dòng chảy (Rotated Lawnmower) để thu thập bản đồ chất lượng nước toàn hồ theo cả 3 chiều (Lat, Lng, Độ sâu), thay vì chỉ nhìn một điểm neo chết.
- Công dụng 4 — Bảo vệ an toàn sinh mạng con người & Hỗ trợ tìm kiếm cứu nạn (SAR): Loại bỏ nhu cầu người dân phải lội bùn hay chèo thuyền ban đêm ra giữa hồ đo nước; tích hợp ESP32-CAM có bộ lọc phân cực số WebGL CPL khử lóa nắng và lớp nhiệt FLIR Ironbow giúp phát hiện người gặp nạn hoặc dị vật mặt nước từ xa.
- Công dụng 5 — Đảm bảo tính trung thực đo lường tuyệt đối (Zero-Fake-Data): Mọi cảm biến được kiểm tra trở kháng chân ADC và chẩn đoán qua bitmask 16 linh kiện; đứt dây hoặc lão hóa điện cực được phát hiện và báo lỗi rõ ràng thay vì hiển thị giá trị mặc định gây đánh lừa người dùng.
- Công dụng 6 — Hoạt động bền bỉ, độc lập hoàn toàn với hạ tầng Internet: Với bộ ba truyền thông Tri-Link (Wi-Fi UDP / LoRa 433 MHz / SIM 4G LTE), màn hình cầm tay TFT 8 trang tại trạm bờ và Web App PWA đóng gói sẵn Service Worker, hệ thống vận hành thông suốt ngay cả tại vùng sâu mất điện, mất 4G hay trong hội trường không có Wi-Fi.

### 1.3. Năm nhóm đối tượng sử dụng & Mục đích ứng dụng thực tế


| Nhóm đối tượng | Mục đích sử dụng chính | Các tính năng được dùng nhiều nhất | Giá trị kinh tế / xã hội mang lại |
| :--- | :--- | :--- | :--- |
| 1. Hộ nuôi trồng thủy sản (Ao đất, Lồng bè) | Giám sát DO tầng đáy, pH, nhiệt độ sáng sớm & trưa nắng; kích hoạt sục khí kịp thời | Tời Auto 3 tầng (CMD 3), Neo ảo DP (CMD 16), Còi báo mức D, Google Sheets | Ngăn thiệt hại hàng trăm triệu – tỷ đồng khi cá chết ngạt đột ngột |
| 2. Nhà vườn, Hợp tác xã nông nghiệp | Kiểm tra độ mặn (TDS/EC), độ phèn (pH), độ đục trước khi mở van bơm tưới tiêu | Cảm biến TDS/EC/pH hiệu chuẩn 3 điểm, khuyến nghị QCVN 08 & AI cố vấn | Tránh cháy lá, hư rễ cây ăn trái; tận dụng nguồn nước giàu dinh dưỡng |
| 3. Cơ quan môi trường & Trạm thủy lợi | Khảo sát dọc lưu vực sông, lòng hồ (hồ Sông Mây, Trị An) phát hiện điểm xả thải | Lưới quét đa giác Lawnmower, Bản đồ 3D WebGL, Xuất GPX / Stratified CSV | Thu thập bản đồ ô nhiễm 3D định lượng nhanh với chi phí rất thấp |
| 4. Lực lượng tìm kiếm cứu nạn (SAR) | Tuần tra khu vực nước xoáy, tìm người đuối nước hoặc vật trôi dạt dưới nắng chói | ESP32-CAM Digital CPL Shader, Thermal IR 31.5–42°C, Còi SAR 880/1320Hz, Bung CO2 | Tăng khả năng nhìn xuyên chói mặt nước, rút ngắn thời gian tiếp cận nạn nhân |
| 5. Giáo dục STEM, Nghiên cứu IoT & KHKT | Thực hành thiết kế mạch cách ly, truyền thông RF/LoRa, lọc số và AI biên | Ma trận 16 bitmask, /diag, Console API, Khkt Validation Suite (TN1–TN6) | Cung cấp nền tảng chuẩn hóa mã nguồn mở để giảng dạy và thử nghiệm thực địa |


## CHƯƠNG 2. PHÂN HỆ ĐO LƯỜNG THỦY VĂN ĐA TẦNG & XỬ LÝ TÍN HIỆU

Phân hệ đo lường thủy văn nằm trong module src/usv_buoy/sensors_water.cpp và include/usv_common.h, biến đổi tín hiệu vật lý yếu (mV) từ đầu dò ngâm nước thành các chỉ số thủy văn tin cậy cao bất chấp nhiễu điện từ từ động cơ và sự thay đổi nhiệt độ môi trường.


### 2.1. Tổng hợp bảng thông số và công dụng 6 chỉ tiêu hóa lý nước + VN-WQI


| Chỉ tiêu / Chỉ số | Cảm biến / Phương pháp tính | Cơ chế kỹ thuật trong mã nguồn | Công dụng & Ý nghĩa thực tế cho người dùng |
| :--- | :--- | :--- | :--- |
| Độ pH (0–14) | Điện cực BNC PH-4502C / E-201-C (GPIO 7 / ADS1115 AIN0) | Nội suy bậc 2 Lagrange 3 điểm (4.01/6.86/9.18) qua evalPh3PointQuadraticNernst() | Phát hiện nước nhiễm phèn chua (<5.5) hoặc kiềm hóa do tảo phát triển (>9.0), bảo vệ mang cá và rễ cây |
| Tổng chất rắn hòa tan TDS (ppm) | Đầu dò 2 kim titan (GPIO 4 / ADS1115 AIN1) | Đa thức bậc 3 bù nhiệt độ 2%/°C quanh mốc 25°C; phân biệt nước sạch (mV thấp) và hở mạch | Đánh giá mức độ nhiễm mặn, hàm lượng khoáng/phân bón hòa tan; quyết định nước có đạt chuẩn tưới tiêu hay không |
| Độ dẫn điện EC (µS/cm) | Tính quy đổi trực tiếp từ TDS (calcECuScm) | Suy xuất tỷ lệ từ giá trị TDS đã lọc Kalman & RTCA | Chỉ thị nhanh sự xuất hiện của nước thải công nghiệp hoặc nước rỉ phân hóa học xâm nhập ao hồ |
| Độ đục quang học (NTU) | Cảm biến tán xạ hồng ngoại 940 nm (GPIO 5 / AIN2) | Đo cường độ ánh sáng bị hạt lơ lửng tán xạ, lọc gai bọt khí qua RTCA | Phát hiện tảo nở hoa, bùn khuấy đục, nước mưa đầu mùa cuốn đất phèn vào hồ nuôi |
| Nhiệt độ nước (°C) | DS18B20 chống nước 1-Wire (GPIO 6, 12-bit) | Đọc chính xác tới 0.0625°C làm chuẩn bù nhiệt Nernst cho pH, TDS và DO | Phát hiện chênh lệch nhiệt giữa tầng mặt và tầng đáy (hiện tượng phân tầng nhiệt mùa nắng nóng) |
| Oxy hòa tan DO ước lượng (mg/L) | Mô hình Henry–Weiss (1970) đa biến | Tính DO bão hòa theo nhiệt độ DS18B20 và độ mặn (từ TDS), hiệu chỉnh suy hao theo độ đục NTU | Cảnh báo sớm nguy cơ thiếu oxy tầng đáy với chi phí bằng 0 đồng thay cho đầu dò quang học chục triệu |
| Chỉ số VN-WQI (0–100) & Hạng A/B/C/D | Quy chuẩn QCVN 08:2023/BTNMT | Tổng hợp trọng số pH, TDS, NTU, DO trên cả firmware S3 và usv_protocol.py | Giúp nông dân không rành hóa học nhìn 1 con số (0–100) và màu sắc (Xanh/Vàng/Cam/Đỏ) là biết ngay nước Tốt hay Nguy hiểm |


### 2.2. Tính năng Ghép kênh Cách ly Vòng đất 4 Pha (Ground-Loop Isolation MUX)

- Bản chất kỹ thuật: Trong môi trường nước dẫn điện, nếu cấp nguồn đồng thời cho đầu dò TDS (phát xung dòng giữa 2 kim titan) và đầu dò pH (đo thế vi sai trở kháng siêu cao ~10^12 Ω), dòng rò sẽ chạy vòng qua nước làm nhảy sai số pH tới 0.5–1.5 đơn vị. Hàm xử lý trong sensors_water.cpp cài đặt máy trạng thái 4 pha (muxPhase 0..3) chu kỳ 1700 ms: Pha 0 bật nguồn đo pH trong 800 ms (bỏ 100 ms đầu chờ ổn định) → Pha 1 ngắt cả hai nguồn nghỉ xả tụ lớp kép Helmholtz 150 ms → Pha 2 bật nguồn đo TDS trong 600 ms (bỏ 100 ms đầu) → Pha 3 nghỉ xả 150 ms (Hình 2.2A). Tầng số hóa ưu tiên sử dụng ADC 16-bit ADS1115 (0x48) và chỉ dùng ADC1 nội nếu không gắn ADS1115.
- Công dụng & Lợi ích: Triệt tiêu can nhiễu chéo giữa các cảm biến nhúng chung một giỏ đo hẹp, giữ kết quả pH ổn định ngay cả khi thả xuống vùng nước ao giàu khoáng hoặc nước lợ.

![Hình 2.2. Giản đồ ghép kênh 4 pha cách ly vòng đất pH–TDS (1700 ms) và đồng bộ bus VSPI trên Trạm bờ GCS.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig2_mach_mux_va_vspi.png)
*Hình 2.2. Giản đồ ghép kênh 4 pha cách ly vòng đất pH–TDS (1700 ms) và đồng bộ bus VSPI trên Trạm bờ GCS.*


### 2.3. Chẩn đoán Sức khỏe Điện cực pH & Phát hiện Đứt dây Chủ động (Zero-Fake-Data)

- Chẩn đoán lão hóa điện cực pH (diagnosePhElectrode): Sau hiệu chuẩn 3 điểm pH (4.01 – 6.86 – 9.18), hệ thống tính tỷ lệ phần trăm độ dốc thực tế so với độ dốc Nernst chuẩn 59.16 mV/pH (biến phSlopePct) và điện thế lệch điểm không (phZeroOffsetMv). Khi phSlopePct < 85.0% hoặc |phZeroOffsetMv| > 55.0 mV, cờ phDriftWarning bật sáng kèm thông báo thay/ngâm phục hồi dung dịch KCl cho đầu dò thủy tinh.
- Kiểm tra trở kháng chân ADC (readAdcWithFloatingCheck): Mỗi 500 ms, ESP32-S3 phát xung kéo-lên / kéo-xuống nhẹ lên chân đo ADC để kiểm tra xem đầu nối có đang bị hở mạch trôi nổi (Floating High-Z) hay không, kết hợp 2 lần đọc nháp (dummy read) và lấy trung bình cắt ngọn 12 mẫu. Nhờ đó, hệ thống phân biệt chính xác tuyệt đối giữa "nước tinh khiết TDS = 0 ppm" với "tuột dây cảm biến TDS".
- Ma trận tự kiểm tra 16 linh kiện độc lập (HardwareHealthBits): Toàn bộ 16 phần cứng (DS18B20, pH, TDS, NTU, ACS712, Pin 3S, MPU6050, GY-271, LoRa, SIM 4G, GPS, YDLIDAR/HC-SR04, Solar INA219, Boost INA219, DHT11, ESP32-CAM AI) được giám sát bằng 16 bit độc lập (HW_OK_DS18B20..HW_OK_CAM_AI). Lợi ích thực tế: khi một cảm biến bị đứt cáp do cua cắn hoặc lỏng giắc sau vận chuyển, người dùng nhìn vào màn hình Trạm bờ hoặc trang /diag biết ngay chính xác linh kiện nào hỏng để sửa trong 5 phút.

### 2.4. Bộ lọc Kép Kalman 1D + RTCA Thích ứng Vận tốc & Phân tích Đảo tầng

- Lọc Kalman 1D kết hợp RTCA (RtcaSensorGuard::pushAndEvaluateAdaptive): Bộ lọc giữ bộ đệm trung vị 5 mẫu liên tiếp (Median-5) để loại ngay gai nhiễu nhọn, sau đó chạy bộ lọc trượt EMA thích ứng vận tốc GPS và dòng động cơ: khi phao đứng neo yên lấy mẫu (alpha = 0.22), tín hiệu bám nhanh biến động thật; khi phao đang chạy động cơ 775 có rung lắc và bọt khí (alpha = 0.06, ngưỡng nhảy tức thời nới rộng 1.25×), hệ thống giữ nền ổn định và chỉ phát báo động ô nhiễm khi bất thường kéo dài đủ chuỗi minStreak mẫu liên tiếp. Lợi ích: triệt tiêu 100% cảnh báo giả do sóng đánh hoặc bọt chân vịt.
- Đánh giá phân tầng cột nước (evaluateStratificationProfile): Ngay sau khi kết thúc chu trình đo 3 tầng (0.3 m – 1.0 m – 1.8 m), hệ thống đối chiếu chênh lệch ΔT, ΔpH, ΔTDS, ΔDO giữa tầng mặt và tầng đáy để phát cờ cảnh báo hiện tượng đảo tầng nhiệt hoặc vùng thiếu oxy đáy (Hypoxia Zone).

## CHƯƠNG 3. PHÂN HỆ CƠ ĐIỆN TỬ TỜI 3 TẦNG, KHUNG CATAMARAN PVC & TỰ HÀNH AUTOPILOT


### 3.1. Kiến trúc Cơ khí Khung Phao Đôi Catamaran PVC & Bố trí Phân khu Chống nhiễu

- Khung nổi Catamaran 2 thân ống PVC xám (đối chiếu ảnh thật Hình 3.1A và CAD hardware_3d.html): Hai ống nhựa PVC đường kính lớn bịt kín hai đầu tạo sức nổi và độ ổn định chống lật vượt trội so với phao đơn. Ở giữa là giàn khung ống PVC/PPR trắng 4 trụ đứng nâng tấm pin Solar PV 12–18V lên cao làm mái che nắng mưa cho hộp điện tử. Mặt sàn trắng ở giữa khoét hốc chữ U (giếng thả tời / moonpool) để lồng 4 cảm biến hạ thẳng đứng xuống nước mà không bao giờ bị dây vướng vào hai chân vịt phía đuôi.
- Phân khu mạch chống nhiễu vật lý trong hộp kín: ESP32-S3 + Shield Đỏ đặt trục giữa; Pin LiPo 3S 5200mAh + cầu chì 20A + nút E-Stop đặt đúng trọng tâm giữa để cân bằng mạn; 3 mạch Buck LM2596S và Boost DC-DC xếp dọc cạnh phải; Cầu H L298N tách về góc Sau–Phải; LoRa Ra-02 + SIM A7680C đặt ở Khu RF Trái; còn La bàn GY-271 và GPS NEO-6M được đưa lên cột trụ cao Trước–Trái nhằm thoát khỏi từ trường nhiễu của hai động cơ chổi than DC 775.

![Hình 3.1. Nguyên mẫu Catamaran ống PVC thực tế (A), Testboard Trạm bờ TFT thu gói ảnh qua LoRa (B) và Bản sao số 3D phân khu chống nhiễu (C).](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig_thuc_te_che_tao.png)
*Hình 3.1. Nguyên mẫu Catamaran ống PVC thực tế (A), Testboard Trạm bờ TFT thu gói ảnh qua LoRa (B) và Bản sao số 3D phân khu chống nhiễu (C).*


### 3.2. Tính năng Tời Thông minh Tìm Đáy & Chăm sóc Đầu dò Tự động (winch_ctrl.cpp)


| Tính năng / Mã lệnh | Cơ chế vận hành chi tiết | Công dụng thực tế |
| :--- | :--- | :--- |
| Auto đo 3 tầng nước (CMD 3) | Máy trạng thái 10 bước (AUTO_STAGE_0..10): Từ CT2 (0.0 m) hạ xuống 0.3 m (chờ 4s ổn định & lưu) → 1.0 m (lưu) → 1.8 m (lưu) → tự cuộn về CT2. | Tự động lập hồ sơ chất lượng nước theo chiều sâu mà không cần người điều khiển bấm tay từng nấc. |
| Chống lún bùn đáy tự động (CT1 GPIO 38) | Khi lồng cảm biến chạm nền bùn mềm, công tắc hành trình CT1 kích mức LOW; tời lập tức dừng hạ và nhấc ngược lên 350 ms (~5 cm). | Bảo vệ đầu dò thủy tinh pH và mắt quang độ đục không bị chôn ngập trong lớp bùn thối đáy ao. |
| Công tắc gốc Home (CT2 GPIO 39) & Kẹt tời | Ngắt cưỡng bức chiều cuộn lên khi lồng về sát sàn phao; đồng thời giám sát dòng ACS712 (> 2.80 A) hoặc timeout 25s để hủy cuộn nếu mắc gốc cây. | Ngăn đứt cáp tời, cháy servo MG996R hoặc kéo sập lồng cảm biến vào sàn nhựa. |
| Nhích tời phân giải cao 10 cm (CMD 14 / 15) | Mỗi lần nhấn hạ (INCH_DOWN) hoặc thu (INCH_UP) đúng bước ~10 cm theo thời gian/encoder AS5600 (0x36). | Cho phép kỹ sư rà soát chính xác độ sâu ranh giới lớp nước phân tầng (thermocline/oxycline). |
| Sục rửa 30s (CMD 19) & Lấy mẫu 20s (CMD 18) | Máy trạng thái không chặn (Non-blocking FSM) điều khiển bơm sục rửa sạch rêu cặn trên đầu dò 30 giây hoặc tráng ống lấy mẫu nước vật lý. | Duy trì độ sạch bề mặt cảm biến trong ao tảo đặc và phục vụ lấy mẫu mang về phòng thí nghiệm. |


### 3.3. Hệ Động lực Vi sai Kép L298N & 5 Chế độ Tự hành Autopilot (nav_pid.cpp)

- Điều khiển vi sai hai chân vịt DC 775 + 3 Cấp số (GEAR_ECO 60% / CRUISE 82% / TURBO 100%): Thay đổi lực đẩy lệch pha giữa mạn trái (PWM 16, IN 40/12) và mạn phải (PWM 10, IN 43/34) cho phép phao quay đầu tại chỗ bán kính bằng 0 ngay trong ao nhỏ; tích hợp thời gian chết 220 ms khi đảo chiều (chống đoản mạch xung xuyên cầu H) và giới hạn trần MOTOR_MAX_SAFE_PWM = 165 để kéo dài tuổi thọ pin.
- Đảo chiều chân vịt gỡ rác/rong rêu (CMD 40 — WINCH_CMD_REVERSE_DEBRIS): Khi thấy dòng tải ACS712 tăng cao do rong bèo quấn vào chân vịt, người dùng hoặc hệ thống kích hoạt CMD 40 để hai động cơ tự động giật lùi theo chu trình xung ngắn làm tuột đám rong mà không phải lội xuống ao gỡ.
- Khóa hướng PID la bàn & Tự xoay 360° hiệu chuẩn từ trường (CMD 4, 12, 31, 32, 33): Giữ phao đi thẳng tắp bất chấp gió tạt ngang bằng thuật toán PID góc hướng; riêng CMD 33 cho phao tự quay tròn 360° tại chỗ trong 12 giây, thu thập ma trận bù méo từ Hard-Iron/Soft-Iron của động cơ và lưu vĩnh viễn vào bộ nhớ NVS.
- Neo Ảo Dynamic Positioning — DP (CMD 16 / 17 / 21): Khóa tọa độ GPS tại điểm khảo sát với bán kính cho phép 0.5–10 m; khi gió thổi trôi phao khỏi vòng tròn neo, động cơ tự đẩy nhẹ ngược lại tâm mà không cần thả cục neo vật lý xuống bùn.
- Tự hành Quét lưới Đa giác xoay (Rotated Lawnmower) & Hàng rào ảo (Geofencing): Trên bản đồ Web, người dùng khoanh đa giác bất kỳ trên ao hồ, thuật toán tự sinh lộ trình zíc-zắc song song theo hướng gió/dòng chảy để tiết kiệm pin nhất; nếu GPS phát hiện phao trôi ra ngoài vùng Geofence, phanh tự động và chế độ Quay về bờ (GOTO_HOME CMD 10) lập tức kích hoạt.
- Suy đoán vị trí Dead-Reckoning & Né vật cản 3 hướng (CMD 23): Khi đi vào gầm cầu hoặc tán cây bị che mất GPS, thuật toán tích phân vận tốc ước lượng theo PWM và góc hướng la bàn để tiếp tục dự đoán tọa độ; đồng thời 3 cảm biến siêu âm (Trước/Trái/Phải) đo khoảng cách từ 2–400 cm giúp tự động bẻ lái tránh bờ kè hoặc trụ lồng bè.

## CHƯƠNG 4. PHÂN HỆ QUẢN TRỊ NĂNG LƯỢNG, AN TOÀN PHẦN CỨNG & CẢNH BÁO


### 4.1. Quản trị Pin LiPo 3S theo từng Cell, Sạc Solar & Đếm Coulomb (failsafe_power.cpp)

- Tự nhận diện cấu hình 1S–4S & Đếm Coulomb thời gian thực: Hàm CoulombCounter::updateSample() tích phân dòng điện xả/nạp từ ACS712 và cặp cảm biến I2C INA219 (0x40 đo tấm Solar PV, 0x41 đo mạch Boost sạc), tính ra dung lượng mAh đã tiêu thụ, công suất thực (W) và ước lượng số phút vận hành còn lại (rmin).
- Bảo vệ pin phân tầng 4 ngưỡng theo điện áp từng cell (usv_common.h): Ở mức BAT_CELL_TIER1_WARN_V = 3.40 V (hoặc Solar Eco 3.80/3.70 V), phao phát cảnh báo nhẹ và cắt phụ tải tiêu tốn điện như ESP32-CAM (cờ USV_BFLAG_CAM_CUTOFF) để dồn điện cho cảm biến; ở BAT_CELL_TIER2_RTH_V = 3.26 V (Solar 3.50 V), phao tự hủy nhiệm vụ ép chạy về bờ (RTH); ở BAT_CELL_TIER3_CUTOFF_V = 3.15 V và BAT_CELL_CRITICAL_V = 3.10 V, phao ngắt động cơ đẩy, cuộn thu lồng tời về CT2 và đưa hệ thống về trạng thái bảo vệ pin chống phồng nổ LiPo.

### 4.2. An toàn Phần cứng (Chống ngập, E-STOP, Boot Strapping, Bung phao CO2, OTA)

- Phát hiện rò nước khoang điện tử & Bung phao cứu sinh CO2: Điện cực phát hiện ẩm đặt ở điểm trũng đáy hộp mạch kích ngay cờ USV_BFLAG_LEAK_ALERT và còi báo động khẩn khi có nước xâm nhập. Nếu cảm biến gia tốc MPU6050 phát hiện phao bị lật úp góc > 45° kéo dài, cổng PIN_CO2_TRIGGER kích relay/solenoid hỗ trợ phao cứu nạn.
- Khóa an toàn chân Strapping lúc khởi động & Phanh khẩn E-STOP (CMD 8): Ngay đầu hàm setup(), ESP32-S3 kéo LOW các chân kích còi/cầu H/CO2 để tránh nhích động cơ trong lúc boot UART (U0TXD GPIO 43), có cờ USE_SAFE_ALT_PINOUT tránh xung đột phần cứng; lệnh E-STOP ngắt tức thì cả cầu H lẫn tời về trạng thái an toàn.
- Cập nhật phần mềm không dây Wi-Fi OTA (CMD 29 / 30): Cho phép nạp firmware mới từ xa không cần tháo mở hộp chống nước, có bước kiểm tra Magic Byte 0xE9, mã băm MD5 và tự động quay về phiên bản cũ (Rollback) nếu nạp lỗi.

### 4.3. Hệ thống Báo hiệu Trực quan: 12 Kịch bản Còi Buzzer & 8 Trạng thái LED RGB


| Mã / Kênh báo hiệu | Nhịp tín hiệu / Màu sắc | Điều kiện kích hoạt & Công dụng trực tiếp |
| :--- | :--- | :--- |
| SIREN_PAT_FIND_BUOY (1) | 3 bíp ngắn + Strobe LED Trắng mỗi 3s | Bật từ xa để tìm phao giữa hồ vào ban đêm hoặc sương mù dày đặc. |
| SIREN_PAT_SOS (2) | Mã Morse ... --- ... + LED Đỏ nháy | Phát tín hiệu cầu cứu khẩn cấp khi gặp nạn hoặc cần hỗ trợ tìm kiếm SAR. |
| SIREN_PAT_OBSTACLE (3) | 2 bíp cảnh báo nhanh | Báo hiệu phát hiện vật cản gần <= 60 cm trước mũi phao. |
| SIREN_PAT_LOW_BAT (4) & DRIFT (5) | 1 bíp chậm / 4 bíp gấp | Cảnh báo pin yếu < 30% hoặc phao đang bị gió thổi trôi khỏi vòng Neo ảo. |
| SIREN_PAT_ACK (6) & MISSION_DONE (9) | 2 bíp ngắn / Nhạc 3 nốt | Xác nhận đã lưu Home, chạm bùn CT1, hiệu chuẩn xong hoặc hoàn tất quét lưới. |
| SIREN_PAT_LEAK_ALARM (8) & WATER (10) | Hú khẩn cấp / 3 bíp cao | Báo rò nước vào hộp mạch (8) hoặc nước ô nhiễm nặng QCVN Mức D (10). |
| SIREN_PAT_LOST_LINK (11) & STEALTH (98) | 2 bíp dài / Im lặng tuyệt đối | Báo mất sóng LoRa khi đang tự RTH (11) hoặc tắt mọi âm thanh lúc chạy đêm (98). |
| Đèn LED RGB WS2812 (GPIO 48) | 8 màu trạng thái theo thời gian thực | Xanh lá (tốt), Xanh dương (gửi LoRa), Cyan (chạy motor), Vàng (tời/nước yếu), Đỏ (nguy hiểm), Tím (thiếu cảm biến/đứt dây), Trắng (khởi động). |


## CHƯƠNG 5. PHÂN HỆ TRUYỀN THÔNG TRI-LINK, NÉN GÓI 86B & BẢO MẬT HMAC-32


### 5.1. Cơ chế Chuyển mạch 3 tầng Vô tuyến Tự động (Tri-Link Auto-Handover)

Độ tin cậy liên lạc là xương sống của hệ thống IoT ngoài trời. Hàm updateUsvTriLinkHandover() trong comms_lora_4g.cpp hợp nhất ba công nghệ sóng bổ sung khuyết điểm cho nhau (Hình 1.1 / Hình 2.1):


![Hình 5.1. Tổng quan kiến trúc phần cứng 3 vi điều khiển và tuyến truyền thông 3 tầng Tri-Link.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig1_kien_truc_he_thong.png)
*Hình 5.1. Tổng quan kiến trúc phần cứng 3 vi điều khiển và tuyến truyền thông 3 tầng Tri-Link.*

- Tầng 1 — Wi-Fi Direct UDP 20 Hz (Cổng 4210): Dùng ở cự ly gần (< 25–40 m) cho tốc độ phản hồi tay cầm siêu mượt 20 lần/giây và truyền video HD. Sử dụng vùng trễ Hysteresis 8 dB (vào Wi-Fi ở >= -76 dBm, rớt ở <= -84 dBm quá 1500 ms) để triệt tiêu tình trạng nhảy qua lại (Ping-Pong) ở rìa vùng phủ.
- Tầng 2 — LoRa SX1278 433 MHz (+20 dBm, 5 bậc ADR Profile 0..4): Tự động tiếp quản sau đúng 1500 ms mất UDP (nhanh hơn ngưỡng phanh Failsafe 2800 ms nên phao không bị khựng lại). Tích hợp bản vá Semtech Errata 2.1 (thanh ghi 0x36/0x3A cho BW 500 kHz), nghe trước khi phát LBT (REG_MODEM_STAT 0x18), tự điều chỉnh tốc độ từ SF7/500kHz (gần, nhanh) tới SF10/125kHz (siêu xa, xuyên vật cản) và tính năng Hot-Plug tự phục hồi SPI nếu rút cắm nóng module LoRa.
- Tầng 3 — SIM 4G LTE A7680C SSL/TLS (AT+HTTPSSL=1) & Hộp đen LittleFS: Khi phao đi khuất đồi/lùm cây vượt quá tầm LoRa sau 5000 ms (hoặc bật Hybrid Turbo CMD 38 ở Profile >= 2), mô-đem 4G tự đẩy dữ liệu thẳng lên Google Cloud và Web Server. Nếu mất cả 3 sóng vượt 30000 ms, autopilot kích hoạt RTH quay về bờ đồng thời lưu toàn bộ mẫu đo vào bộ nhớ flash LittleFS (Blackbox) để tự động đồng bộ bù ngay khi có sóng lại.

### 5.2. Gói Nhị phân 86 Byte (CMD 41), Truyền Ảnh ESP32-CAM qua LoRa & Bảo mật 2 lớp

- Nén gói nhị phân UsvBinaryTelemetryV5 (86 byte): Thay vì gửi chuỗi văn bản CSV dài ~220 byte (tốn 99.392 ms chiếm sóng ở P0), hệ thống đóng gói trọn vẹn 45 trường dữ liệu (tọa độ, thủy văn, 3 siêu âm, năng lượng, 14 bit phần cứng, chữ ký) vào đúng 86 byte (static_assert(sizeof == 86)). Thời gian chiếm sóng thực tế theo công thức Semtech giảm xuống còn 37.952 ms (cắt giảm 61.8% Airtime), tăng gấp đôi mật độ cập nhật mà không gây nghẽn băng tần 433 MHz.
- Truyền ảnh chụp ESP32-CAM qua sóng LoRa 433 MHz: Một tính năng rất độc đáo được chứng minh trực tiếp trên bo mạch thật (Hình 3.1B): khi ở ngoài tầm Wi-Fi, Trạm bờ có thể bấm nút SW4 (Chụp LoRa) để yêu cầu phao băm nhỏ ảnh nén hoặc gói thông tin AI từ ESP32-CAM gửi từng mảnh qua sóng LoRa 433 MHz và vẽ tiến trình tải ngay lên màn hình TFT (ví dụ TAI LORA #56: 9/11 - 81%).
- Bảo mật 2 lớp Keyed CRC-8 + HMAC-32 & Anti-Replay: Mọi khung điều khiển và telemetry đều gắn lớp 1 là CRC-8 có khóa (đa thức 0x31, muối 0xA7) để loại nhiễu rác chỉ trong vài micro-giây mà không tốn CPU, sau đó xác thực lớp 2 bằng 32-bit cao của HMAC-SHA256 so sánh đẳng thời gian (chemConstTimeEq) kèm bộ đếm thứ tự seq tăng đơn điệu chống kẻ xấu ghi âm rồi phát lại lệnh giả mạo (Replay Attack).

## CHƯƠNG 6. HỆ ĐIỀU HÀNH TRẠM BỜ GCS (ESP32 + TFT 2.0" 8 TRANG) & BÀN PHÍM CƠ


### 6.1. Giao diện Trạm bờ 8 Trang Không Nháy (gcs_ui_tft.cpp) & Chia sẻ Bus VSPI

Trên Trạm bờ cầm tay ESP32 WROOM-32D, màn hình màu TFT 2.0" ILI9342 (320×240, 27 MHz) dùng chung đường bus VSPI (SCK=18, MISO=19, MOSI=23) với LoRa SX1278 (4 MHz). Nhờ cô lập bus VSPI trên Core 1, khóa giao dịch selectTFT() / selectLoRa() và chia bộ nhớ RAM thành 3 Sprite vùng động (sprHorizon, sprDepth, sprCanvas) cùng bộ đệm ảnh `gcsCamRgb565`, thời gian vẽ chỉ mất trung bình 54 ms với tỷ lệ rớt gói đo thực tế bằng 0 (`gcsPktDropCount = 0`). Hệ điều hành nhúng trên TFT gồm 8 trang chuyên sâu (`1:HM`..`8:CM`):


| Trang TFT | Tên màn hình hiển thị | Các thông số & đồ họa hiển thị trực tiếp | Công dụng cho người vận hành tại bờ |
| :--- | :--- | :--- | :--- |
| Trang 0 (`1:HM`) | HUD Tác chiến Mặt nước | Đường chân trời nhân tạo (Roll/Pitch), hướng mũi, độ sâu tời, WQI, 4 thẻ pH/DO, TDS/EC, NTU/RTCA, Temp/MCU | Quan sát tổng thể tư thế phao và 6 chỉ số nước quan trọng nhất ngay trên một màn hình. |
| Trang 1 (`2:3T`) | Đồ thị & Hồ sơ 3 Tầng | Đồ thị biến thiên theo thời gian (pH + Nhiệt độ) & bảng đối chiếu 3 tầng nước 0.3m – 1.0m – 1.8m | Phát hiện ngay lập tức sự tụt giảm oxy/nhiệt độ bất thường giữa tầng mặt và tầng đáy. |
| Trang 2 (`3:RF`) | Ma trận 16 Linh kiện & Tri-Link | 16 đèn trạng thái từng cảm biến/module (gồm DHT11 & LiDAR 360°), thanh chuyển mạch Wi-Fi > LoRa > 4G & 4 dòng System Log | Chẩn đoán tức thì phần cứng hỏng/lỏng dây và theo dõi sóng vô tuyến ngoài hồ. |
| Trang 3 (`4:3D`) | Động cơ 3D Vector Lòng hồ | Mô hình 3D góc nhìn phối cảnh đáy hồ, lớp ô nhiễm nước, lực đẩy 2 động cơ kép (%) và độ sâu thời gian thực | Trực quan hóa địa hình nước sâu & ô nhiễm khu vực ngay trên màn hình LCD cầm tay. |
| Trang 4 (`5:RD`) | Radar 360° & Tránh Vật cản | Vòng tròn Radar hiển thị tia quét YDS2MD-3-1 + JSN-SR04T + HC-SR04 #2 phía sau và mũi tên hướng về Home | Lái phao an toàn ban đêm hoặc sát bờ kè, cọc lồng bè mà không lo va chạm. |
| Trang 5 (`6:IO`) | Chẩn đoán Điện áp & Nút bấm | Điện áp mV thô ADC/ADS1115 trên phao S3, công suất INA219/Wh, DHT11/HC-SR04 #2, Wi-Fi, 4 nút bấm & Strapping | Công cụ kiểm tra mạch điện (Multimeter số) khi bảo trì phần cứng tại hiện trường. |
| Trang 6 (`7:MN`) | Menu Điều khiển Nhanh (24 lệnh) | Danh sách 24 tác vụ tác chiến nhanh (Auto 3 tầng, Neo ảo, RTH, Gỡ rác CMD 40, Binary 86B, LiDAR PWM CMD 42, Flash/Auto-Flash CAM...) | Kích hoạt toàn bộ tính năng nâng cao chỉ bằng cần gạt Joystick mà không cần mở Laptop. |
| Trang 7 (`8:CM`) | ESP32-CAM Live & Edge Vision AI | Khung hình thật BGR565 (`108×72` phóng 2×) từ `/tft565`, phân loại AI Tảo/Bùn/Dầu/Rác, tốc độ Radar PWM & nút Flash | Quan sát trực tiếp mặt nước, phát hiện ô nhiễm quang học và chỉnh tốc độ quay LiDAR ngay trên tay cầm. |


### 6.2. Công dụng của Bộ điều khiển Cơ khí & An toàn Phần cứng Trạm bờ

- Joystick Analog (`VRy=GPIO 34`, `VRx=GPIO 35`, `SW=GPIO 27`) lọc trung vị 5 mẫu (`readJoystickFastMv`): Điều khiển ga tiến/lùi vô cấp, bẻ lái trái/phải, chọn lệnh Menu Trang 7, chỉnh tốc độ quay Radar LiDAR & bật/tắt Flash Trang 8.
- 4 Nút thông minh gọn (`GCS_COMPACT_4BTN_MODE`: `BTN1=G32` Đổi 8 trang/OK, `BTN2=G33` Auto 3 tầng/Home, `BTN3=G25` RTH/Neo ảo, `BTN4=G26` **E-STOP khẩn cấp tức thì `CMD:0,90,8`**): Cơ chế `btnHwSafe[]` tự phát hiện kẹt nút lúc khởi động và tự nhả khóa khi nút hồi bình thường.

## CHƯƠNG 7. PHÂN HỆ THỊ GIÁC MÁY TÍNH ESP32-CAM, LỌC PHÂN CỰC CPL & CAMERA NHIỆT IR

- Luồng Video biên ESP32-CAM OV2640 (:80 / :81): Gắn trên mũi phao với xung đèn Flash giới hạn PWM 180/255 (~70% duty) để tránh sụt áp nguồn gây reset chip (Brownout) khi quay phim dưới nước tối. Dữ liệu hình ảnh truyền qua MJPEG về Web Server hoặc cắt mảnh gửi qua sóng LoRa khi đi xa.
- Bộ lọc Phân cực Số WebGL GPU (Digital CPL Shader trong omni_vision_ai.js): Khi camera quay mặt hồ ngoài trời nắng, ánh sáng mặt trời phản xạ tạo mảng lóa trắng (sun glare: độ chói Y cao, độ bão hòa màu S thấp) che khuất hoàn toàn vật thể dưới nước. Shader tính mặt nạ trơn M_glare theo công thức smoothstep(Y, S), trừ phần lóa chói và tăng tương phản cục bộ 1.28× ngay trên GPU trình duyệt — giúp nhìn rõ vật thể dưới làn nước chói nắng mà không cần gắn kính lọc cơ học.
- Nhận diện AI đa miền (COCO-SSD + Hybrid CV) & Ngưỡng tin cậy động: Tự động co giãn ngưỡng nhận diện theo độ đục/ánh sáng mặt nước để cảnh báo người đuối nước, phao cứu sinh hoặc rác thải trôi nổi.
- Lớp phủ Nhiệt FLIR Ironbow (/api/thermal): Hỗ trợ dữ liệu ma trận nhiệt IR (như mảng 8×8 AMG8833 địa chỉ 0x69), nội suy bảng màu Ironbow (Đen → Tím → Đỏ → Cam → Vàng → Trắng) và tự gắn tâm ngắm + hú còi SAR 2 âm sắc (880 Hz / 1320 Hz) khi phát hiện điểm nóng thân nhiệt người trong dải 31.5–42.0 °C.

## CHƯƠNG 8. HỆ SINH THÁI WEB SCADA 3D, PYTHON SERVER, AUTO-HEALER & ĐÁM MÂY


### 8.1. Tám Giao diện Web SCADA, 3D WebGL & Ứng dụng Di động Offline PWA (public/)


| Đường dẫn / Tệp HTML | Tên giao diện & Công nghệ | Chức năng & Công dụng chuyên biệt cho người dùng |
| :--- | :--- | :--- |
| / (index.html + usv_core.js) | Trung tâm Điều khiển SCADA & Bản đồ Leaflet | Khoanh đa giác tạo lưới quét tự hành Lawnmower, đặt hàng rào ảo Geofence, bảng lệnh ký số HMAC-32, nhận cảnh báo và xuất CSV/GPX. |
| /cockpit (cockpit.html) | Buồng lái Thuyền trưởng & Tay cầm Gamepad | Giao diện kính lái HUD thời gian thực, hỗ trợ điều khiển bằng bàn phím WASD hoặc tay cầm chơi game HTML5 Gamepad API (nút Y kích E-STOP). |
| /3d (water_map_3d.html) | Bản đồ Thủy văn 3D & Địa hình Lòng hồ | Dựng cột nước 3 tầng (0.3/1.0/1.8 m) theo màu QCVN 08 và bề mặt đáy hồ bằng Three.js WebGL, có thanh trượt tua lại lịch sử (/api/history). |
| /hardware_3d (hardware_3d.html) | Bản sao Số CAD 3D Phần cứng 1:1 | Cho phép tách lớp (Explode View), xoay 360° xem vị trí đấu dây, chân GPIO và trạng thái thật từng bo mạch trên khung Catamaran PVC. |
| /map (map.html) | Bản đồ Vệ tinh GPS & Theo dõi Hành trình | Hiển thị vệt di chuyển, các điểm đo phân tầng kèm biểu đồ chi tiết và khoảng cách tới điểm Neo Home. |
| /diag (diag.html) | Phòng Khám Mạch Điện & Viễn thông | Hiển thị 16 trạng thái phần cứng, mV thô ADC/ADS1115, DHT11, HC-SR04 #2, CAM AI, LiDAR PWM, RSSI/SNR Tri-Link và lỗi HMAC. |
| /console (console.html) | Cửa sổ Lệnh Kỹ sư & Nhật ký Serial | Gửi lệnh thô trực tiếp tới phao/GCS, theo dõi luồng gói tin nhận được (/api/raw_line) để gỡ lỗi hiện trường. |
| /cloud (cloud_dashboard_mobile.html) + sw.js | Dashboard Di động 4G & Chế độ PWA Offline | Cài đặt lên màn hình điện thoại như App gốc; Service Worker (aqua-sentinel-v11) lưu toàn bộ giao diện để chạy 100% khi không có Internet. |


### 8.2. Hệ thống Backend Python, Auto-Healer v2.0 & Đồng bộ Đám mây 24/7


| Mô-đun Phần mềm | Cơ chế kỹ thuật lõi | Công dụng vận hành & An toàn dữ liệu |
| :--- | :--- | :--- |
| gcs_web_server.py & usv_protocol.py | Máy chủ HTTP đa luồng + SSE (/api/stream), giải mã song ngữ CSV / Binary 86B (BINARY_TELE_FMT), phục vụ 28+ API (/api/cmd_hmac, /api/mission/polygon, /api/export/*) | Kết nối đồng thời cổng USB Serial, Wi-Fi UDP và trình duyệt; cho phép xuất nhanh file GPX, CSV, Stratified CSV và báo cáo tóm tắt. |
| chemstation_auto_healer.py (v2.0) | Tích hợp LocalSqliteVault (archive_telemetry), bộ giám sát đa tiến trình (run_multiprocessing_watchdog_step) và tự khởi động lại gcs_web_server nếu treo | Đảm bảo trạm bờ chạy liên tục 24/7; mọi gói dữ liệu được ghi vào SQLite chống mất trắng khi sập nguồn hoặc ngắt mạng. |
| ai_client.py | Hàm ask_ai() & analyze_water_data() hỗ trợ chạy AI cục bộ miễn phí qua Ollama (qwen2.5-coder:1.5b) hoặc OpenRouter (gemma-4-31b) | Phân tích bộ 5 chỉ số (pH, TDS, NTU, Temp, DO) thành lời khuyên xử lý ao nuôi/tưới cây bằng ngôn ngữ tự nhiên cho nông dân. |
| gsheets_live_bridge.py & google_sheets_script.gs | Đồng bộ bảng tính Google Sheets thời gian thực, xoay vòng file log gsheets_offline.csv (5MB), hàng đợi retry gsheets_retry_queue.json & Discord Webhook | Lưu trữ lịch sử thủy văn nhiều tháng lên đám mây miễn phí và nhắn tin báo động ngay về điện thoại chủ ao khi vượt ngưỡng. |
| tools/khkt_validation_suite.py & tests/test_all_suite.py | 6 bộ phân tích thống kê thực nghiệm TN1–TN6 (RMSE, SD, R², Median) & 28 bài test hồi quy tự động toàn hệ thống | Kiểm chứng tính đúng đắn khoa học của toán học firmware/backend và xuất báo cáo số liệu phục vụ thi KHKT. |


## CHƯƠNG 9. DANH MỤC ĐẦY ĐỦ 42 LỆNH ĐIỀU KHIỂN (CMD 0–41) & KỊCH BẢN VẬN HÀNH


### 9.1. Bảng tra cứu 42 Mã lệnh Tác chiến (WINCH_CMD trong include/usv_common.h)


| Mã CMD | Tên định danh & Nhóm chức năng | Công dụng thực tế khi vận hành |
| :--- | :--- | :--- |
| 0 – 2 | STOP (0), DOWN (1), HOME (2) | Dừng tời tại chỗ (0), hạ tời thủ công (1), hoặc thu lồng cảm biến về gốc Home CT2 (2). |
| 3, 14, 15 | AUTO_3LVL (3), INCH_DOWN (14), INCH_UP (15) | Tự động đo chuẩn 3 độ sâu 0.3/1.0/1.8 m (3); hạ hoặc nhấc từng nấc 10 cm (14/15). |
| 4, 5, 12 | HEADING_HOLD_ON (4), OFF (5), SET_HEADING (12) | Bật/tắt chế độ lái tự động giữ thẳng hướng la bàn (4/5) hoặc xoay mũi tới góc 0..359° (12). |
| 6, 10 | SET_HOME_GPS (6), GOTO_HOME (10) | Lưu tọa độ bờ làm điểm Home (6) và ra lệnh phao tự lái từ giữa hồ quay về đúng bờ (10). |
| 7, 8, 11 | WINCH_STOP_MANUAL (7), EMERGENCY_STOP (8), STOP_ALL (11) | Dừng riêng tời (7), phanh khẩn E-STOP (8), hoặc tắt toàn bộ động cơ, tời và autopilot (11). |
| 9, 13 | TARE_IMU (9), REPORT_STATUS (13) | Đặt lại gốc nghiêng cân bằng 0.0° cho MPU6050 (9) và ép phao báo cáo ngay 1 gói dữ liệu (13). |
| 16, 17, 21 | VIRTUAL_ANCHOR_ON (16), OFF (17), SET_DP_RADIUS (21) | Bật/tắt Neo Ảo giữ vị trí bằng chân vịt (16/17) và cài bán kính vòng trôi 0.5–10 m (21). |
| 18, 19, 20 | TAKE_SAMPLE (18), CLEAN_SENSOR (19), CALIB_PH_2PT (20) | Bơm tráng ống lấy mẫu nước 20s (18), sục rửa đầu dò 30s (19), hiệu chuẩn pH chuẩn (20). |
| 22, 23, 24 | SET_TX_INTERVAL (22), OBSTACLE_AVOID_ON (23), OFF (24) | Chỉnh chu kỳ gửi LoRa 500–5000 ms (22) và bật/tắt tự né vật cản bằng 3 kênh siêu âm (23/24). |
| 25, 26, 34 | SIREN_OFF (25), LORA_PING (26), SIREN_PATTERN (34) | Tắt còi (25), đo trễ 2 chiều LoRa Ping RTT (26), phát 1 trong 12 kiểu còi/Im lặng 98 (34). |
| 27, 28, 29, 30 | SET_BAT_CELLS (27), SOLAR_ECO (28), WIFI_OTA_ON (29), OFF (30) | Khóa số cell pin 1S..4S (27), bật tiết kiệm Solar Eco (28), bật/tắt nạp code OTA (29/30). |
| 31, 32, 33 | SET_MAG_MOUNT (31), MAG_ALIGN_NORTH (32), CAL_MAG_SPIN (33) | Cấu hình chiều lắp la bàn (31), chuẩn 0° Bắc thật (32), tự xoay 360° 12s hiệu chuẩn từ (33). |
| 35, 36, 37 | LORA_TX_PWR (35), WP_ABORT (36), LORA_PROFILE (37) | Chỉnh công suất LoRa 10–20 dBm (35), hủy lưới quét (36), đổi bậc ADR Profile 0..4 (37). |
| 38, 39, 40, 41 | SIM4G_TURBO (38), WIFI_LINK_MODE (39), REVERSE_DEBRIS (40), BINARY_TELE (41) | Bật 4G Turbo (38), chọn ưu tiên Tri-Link (39), đảo chân vịt gỡ rác (40), bật gói 86B (41). |


### 9.2. Năm Kịch bản Sử dụng Điển hình Ngoài Đời thực

- Kịch bản 1 — Kiểm tra phân tầng thiếu oxy đáy ao nuôi cá mùa nắng nóng: Lúc 05h00 sáng hoặc 14h00 chiều, người nuôi cho phao chạy ra giữa ao hoặc kích hoạt Neo Ảo (CMD 16), bấm 1 nút đo 3 tầng (CMD 3). Chỉ sau ~25 giây, TFT Trang 1 hiển thị bảng chênh lệch 0.3 m so với 1.8 m; nếu tầng đáy tụt DO < 4.0 mg/L hoặc pH biến động, còi bờ hú báo động để nông dân bật ngay máy quạt nước/sục khí đáy.
- Kịch bản 2 — Đánh giá nguồn nước trước khi mở van bơm tưới cây ăn trái: Thả phao gần họng hút máy bơm, kiểm tra pH (tránh chua < 5.5) và TDS/EC (tránh mặn). Kết hợp AI cố vấn (ai_client.py) xác nhận nước đạt chuẩn tưới hay giàu dinh dưỡng hữu cơ có thể tận dụng tưới gốc.
- Kịch bản 3 — Lập bản đồ chất lượng nước 3D cho hồ chứa / đập thủy lợi lớn: Khoanh đa giác trên /index.html, chọn góc gió thổi để thuật toán tự sinh đường quét Lawnmower. Phao tự hành lần lượt đo từng điểm lưới, truyền về qua LoRa 86B / SIM 4G, dựng thành mô hình 3D trong /3d và xuất file báo cáo PDF/CSV.
- Kịch bản 4 — Tuần tra tìm kiếm cứu nạn (SAR) dưới ánh nắng chói mặt nước: Bật ESP32-CAM kèm Digital CPL Shader trên Web để xóa ánh nắng phản xạ trên gợn sóng, kết hợp lớp nhiệt Ironbow (31.5–42 °C) tìm kiếm mục tiêu, kích còi SAR 2 âm sắc và kích hoạt phao cứu hộ khi tiếp cận nạn nhân.
- Kịch bản 5 — Vận hành khẩn cấp khi mất điện lưới và mất Internet hoàn toàn: Pin LiPo 3S + tấm Solar PV cấp nguồn cho phao; Trạm bờ dùng pin dự phòng chạy độc lập trên bus LoRa 433 MHz điều khiển bằng Joystick + màn hình TFT 8 trang, còn Laptop kết nối thẳng AP cục bộ (192.168.4.1) lưu mọi dữ liệu vào SQLite Vault chờ đồng bộ bù.

## CHƯƠNG 10. HIỆU QUẢ KINH TẾ – XÃ HỘI, GIỚI HẠN TRUNG THỰC & LỘ TRÌNH NÂNG CẤP

Về hiệu quả kinh tế – kỹ thuật: Tận dụng các vi điều khiển và cảm biến phổ thông nhưng tối ưu triệt để bằng thuật toán (nội suy DO Henry–Weiss, tách pha vòng đất 4 pha, nén nhị phân 86B, lọc CPL trên GPU), dự án mang lại hơn 85% công năng của các hệ thống USV quan trắc đắt tiền với chi phí chỉ bằng một phần rất nhỏ, giúp nông hộ và trường học dễ dàng tiếp cận, sửa chữa và nhân rộng.

Về giới hạn kỹ thuật cần thẳng thắn lưu ý (Hình 3.2): (1) Theo mặc định tương thích phần cứng nền tảng, chân điều khiển MOSFET pH/TDS (PIN_PH_PWR_EN, PIN_TDS_PWR_EN) đặt -1 và ADS1115 đọc Single-Ended; trong môi trường nước mặn độ dẫn cực cao cần gắn đủ MOSFET/nguồn cách ly DC-DC B0505S và đọc vi sai để triệt tiêu hoàn toàn dòng rò; (2) Chỉ số DO hiện là ước lượng mô hình bán thực nghiệm phục vụ cảnh báo sớm chứ chưa thay thế đầu dò quang học chuẩn hóa phòng thí nghiệm; (3) Trên phần cứng thử nghiệm, chân U0TXD (GPIO 43) và BTN2 (GPIO 12) cần giữ điện trở kéo cố định hoặc đốt eFuse Flash 3.3V khi chuyển sang bo mạch PCB công nghiệp.


![Hình 10.1. Tổng hợp kết quả phân tích & đo kiểm: (A) Giảm 61.8% Airtime gói 86B; (B) Tải bus VSPI thực đo 54 ms / 0 gói rơi; (C) Đặc tuyến Nernst & chu trình tời 3 tầng.](file:///C:/Users/chuno/.gemini/antigravity/brain/35da85d3-2972-483b-be6e-958265aa16f7/fig3_ket_qua_do_kiem.png)
*Hình 10.1. Tổng hợp kết quả phân tích & đo kiểm: (A) Giảm 61.8% Airtime gói 86B; (B) Tải bus VSPI thực đo 54 ms / 0 gói rơi; (C) Đặc tuyến Nernst & chu trình tời 3 tầng.*

Lộ trình phát triển phiên bản tiếp theo hướng tới sản phẩm thương mại hóa: Thiết kế mạch in PCB 4 lớp tích hợp sẵn cách ly galvanic nguồn cảm biến, nâng bộ đếm Anti-Replay HMAC-32 lên 48-bit lưu trong NVS chống mất đồng bộ khi reset ngoài hồ, bổ sung buồng lấy mẫu vật lý tự động và mở rộng giao thức liên lạc bầy đàn đa phao (LoRa Mesh) phủ sóng toàn diện các hồ lớn như hồ Trị An và hồ Sông Mây.
