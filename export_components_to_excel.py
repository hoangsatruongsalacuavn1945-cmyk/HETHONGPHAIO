import os
import tempfile
import openpyxl
from openpyxl.styles import Font, PatternFill, Alignment, Border, Side
from openpyxl.utils import get_column_letter
from PIL import Image, ImageDraw, ImageFont

BASE_DIR = os.path.dirname(os.path.abspath(__file__))

def get_system_font(size=14, bold=False):
    """Nạp font hệ thống hỗ trợ tiếng Việt có dấu cho Pillow trên mọi HĐH"""
    candidates = [
        "C:/Windows/Fonts/segoeuib.ttf" if bold else "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf" if bold else "/System/Library/Fonts/Supplemental/Arial.ttf",
        "segoeuib.ttf" if bold else "segoeui.ttf",
        "arial.ttf"
    ]
    for p in candidates:
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, size)
            except Exception:
                pass
    return ImageFont.load_default()

def smart_truncate(text, max_chars=38):
    """Cắt chuỗi theo từ nguyên vẹn, tuyệt đối không cắt cụt giữa chừng một từ tiếng Việt"""
    if len(text) <= max_chars:
        return text
    words = text.split(" ")
    out = ""
    for w in words:
        if len(out) + len(w) + 1 <= max_chars - 1:
            out = f"{out} {w}".strip()
        else:
            break
    return out + "…"

# Danh sách 30 linh kiện Phao USV
USV_COMPONENTS = [
    {
        "stt": 1,
        "name": "ESP32-S3-WROOM-1 DevKitC-1",
        "category": "Vi Điều Khiển Trung Tâm",
        "specs": "Dual-Core 240MHz Xtensa LX7, 512KB SRAM, 8MB Flash, Wi-Fi 2.4GHz + BLE 5.0",
        "pinout": "ADC1 (GPIO 3,4,5,7,8), I2C (GPIO 1,2), SPI (GPIO 11,13,14,15,21,47), Sonar (GPIO 35,36; tránh USB 19/20), UART1/2, PWM (GPIO 9,10,16,40,12)",
        "function": "Bộ não trung tâm của phao: Chạy FreeRTOS 2 nhân xử lý song song, lọc Kalman 1D cho 5 kênh cảm biến + Sonar tránh vật cản, giám sát Solar/Boost INA219, thuật toán Autopilot PID giữ hướng la bàn, quay về Home GPS, đo sâu 3 tầng và Hardware Watchdog 8s.",
        "badge_color": "#1E3A8A",
        "tag": "MCU 240MHz"
    },
    {
        "stt": 2,
        "name": "Module LoRa Ra-02 (SX1278 433MHz)",
        "category": "Viễn Thông Vô Tuyến Cự Ly Xa",
        "specs": "433MHz, BW 500kHz, SF7, CR4/5, +20dBm PA_BOOST, Hot-Plug SX1278 (RegVersion 0x42==0x12), Binary 86B UsvBinaryTelemetryV5 (<35ms)",
        "pinout": "SPI: NSS=GPIO 15, SCK=GPIO 11, MISO=GPIO 13, MOSI=GPIO 14, RST=GPIO 21 (DIO0=-1 polling IRQ qua SPI)",
        "function": "Đường truyền chính 1-3km (PRO 5.2-PRO-ULTIMATE): Hỗ trợ Hot-Plug LoRa tự phục hồi SPI qua RegVersion 0x42, truyền gói nhị phân 86B UsvBinaryTelemetryV5 (<35ms @ SF7/500kHz, CMD:41) hoặc 45 trường CSV, kiểm HMAC-32 + *CRC-8.",
        "badge_color": "#0284C7",
        "tag": "LORA 433 HOT-PLUG"
    },
    {
        "stt": 3,
        "name": "Module SIM 4G LTE A7680C",
        "category": "Viễn Thông Di Động & Cloud",
        "specs": "LTE Cat-1 đa băng tần, UART 115200 baud, hỗ trợ HTTP/HTTPS/TCP/IP, gửi nhận tin nhắn SMS",
        "pinout": "UART2: RX=GPIO 42, TX=GPIO 41 (Nguồn xung 5V/3A độc lập)",
        "function": "Kênh truyền thông dự phòng kép (Dual-Link Fallback): Tự động kích hoạt khi mất sóng LoRa > 5s để đẩy trực tiếp dữ liệu quan trắc lên Google Sheets Cloud và gửi tin nhắn SMS cảnh báo khẩn cấp tới điện thoại khi gặp sự cố lật phao/pin kiệt.",
        "badge_color": "#6366F1",
        "tag": "4G LTE CAT-1"
    },
    {
        "stt": 4,
        "name": "Module Định Vị Vệ Tinh GPS NEO-6M",
        "category": "Định Vị Toàn Cầu & Dẫn Đường",
        "specs": "50 kênh vệ tinh GPS L1 C/A, độ chính xác < 2.5m CEP, tần số cập nhật 1Hz - 5Hz, ăng-ten gốm tích hợp",
        "pinout": "UART1: RX=GPIO 18, TX=GPIO 17 (Nguồn 3.3V/5V)",
        "function": "Cung cấp tọa độ địa lý thực tế (Kinh độ, Vĩ độ), độ cao và tốc độ di chuyển: Phục vụ lưu điểm mốc gốc Home GPS, tính toán khoảng cách và góc phương vị (bearing) cho bộ điều khiển tự hành quay về trạm (Return-To-Home) và giữ vị trí Neo Ảo (Virtual Anchor).",
        "badge_color": "#059669",
        "tag": "GPS NEO-6M"
    },
    {
        "stt": 5,
        "name": "Cảm Biến Đo pH PH-4502C + Điện Cực E-201-C",
        "category": "Cảm Biến Chất Lượng Nước",
        "specs": "Dải đo 0.00 - 14.00 pH, độ phân giải 0.01 pH, điện áp ngõ ra analog 0.0V - 3.0V, thời gian đáp ứng < 1 phút",
        "pinout": "ADC1: GPIO 7 (chân Po, đọc qua analogReadMilliVolts)",
        "function": "Đo độ chua/kiềm của nguồn nước trong hồ/sông: Phát hiện sự cố nước thải công nghiệp hoặc hiện tượng phú dưỡng, tích hợp thuật toán phát hiện hở mạch/bão hòa áp trần (>3050mV) chống báo giả, lọc nhiễu Kalman 1D và lưu điểm chuẩn vào NVS.",
        "badge_color": "#D97706",
        "tag": "pH 0-14"
    },
    {
        "stt": 6,
        "name": "Cảm Biến Tổng Khoáng Hòa Tan TDS",
        "category": "Cảm Biến Chất Lượng Nước",
        "specs": "Dải đo 0 - 1000 ppm (mg/L), độ chính xác ±10% F.S, điện cực chống nước 2 kim titan, ngõ ra analog 0 - 2.3V",
        "pinout": "ADC1: GPIO 4",
        "function": "Đo tổng hàm lượng chất rắn và ion khoáng hòa tan trong nước: Đánh giá độ sạch của nguồn nước, quy đổi độ dẫn điện EC thực tế (µS/cm) và kết hợp nhiệt độ DS18B20 để ước lượng mức bão hòa Oxy hòa tan lý thuyết (DO_sat).",
        "badge_color": "#0D9488",
        "tag": "TDS 0-1000ppm"
    },
    {
        "stt": 7,
        "name": "Cảm Biến Độ Đục Nước Turbidity Sensor",
        "category": "Cảm Biến Chất Lượng Nước",
        "specs": "Dải đo 0 - 3000 NTU, bước sóng quang hồng ngoại 940nm, ngõ ra analog AO 0 - 4.5V",
        "pinout": "ADC1: GPIO 5 (kèm mạch chia áp bảo vệ 3.3V)",
        "function": "Đo độ trong/đục và nồng độ phù sa, bùn đất lơ lửng trong hồ: Phát hiện nguồn nước bị khuấy đục do sạt lở hoặc dòng chảy ngầm, tự động hiệu chuẩn điểm nước trong tuyệt đối trong bộ nhớ NVS.",
        "badge_color": "#EA580C",
        "tag": "NTU 0-3000"
    },
    {
        "stt": 8,
        "name": "Cảm Biến Nhiệt Độ Nước Chống Nước DS18B20 + Module Adapter Cầu Đấu Xanh",
        "category": "Cảm Biến Chất Lượng Nước",
        "specs": "Dải đo -55°C đến +125°C, độ chính xác ±0.5°C (-10°C đến +85°C), đầu dò inox phi 6mm kèm board adapter cầu đấu xanh (tích hợp sẵn trở pull-up 4.7kΩ & LED báo nguồn)",
        "pinout": "1-Wire: DAT=GPIO 6, VCC=3.3V/5V, GND=GND (tích hợp sẵn điện trở kéo 4.7kΩ trên board adapter xanh)",
        "function": "Đo nhiệt độ từng tầng nước chính xác cao với cơ chế đọc bất đồng bộ phi chặn (Non-blocking 750ms): Dùng để tự động bù nhiệt cho phép đo pH/TDS, bù tốc độ âm Sonar, tính DO bão hòa và chỉ số VN-WQI.",
        "badge_color": "#4F46E5",
        "tag": "DS18B20 1-WIRE"
    },
    {
        "stt": 9,
        "name": "Cảm Biến Góc Nghiêng & Gia Tốc 6 Trục MPU6050 (Lắp Nằm Ngang Chuẩn)",
        "category": "Cảm Biến Quán Tính & Cân Bằng Tàu",
        "specs": "Gyroscope ±250°/s + Accelerometer ±2g (±16384 LSB/g), giao tiếp I2C 100kHz, hiệu chuẩn bù trôi Gyro 25 mẫu lúc boot, bảo vệ NVS ±20°",
        "pinout": "I2C chung: SDA=GPIO 1, SCL=GPIO 2 (Địa chỉ 0x68) | GẮN NẰM NGANG PHẲNG: Mặt linh kiện hướng LÊN (az ≈ +1.0g), trục X hướng mũi phao, trục Y hướng mạn trái",
        "function": "Giám sát góc nghiêng Roll/Pitch và góc nghiêng tổng 3D chuẩn xác theo phương nằm ngang (Z có dấu, không mất dấu như absZ): Tự động loại bỏ NVS offset sai >20°, chỉ cho phép Tare khi đặt ngang và kích phao CO2 chống lật khi nghiêng >60° >3s.",
        "badge_color": "#9333EA",
        "tag": "IMU MPU6050"
    },
    {
        "stt": 10,
        "name": "Cảm Biến La Bàn Số 3 Trục GY-271 (QMC5883L / HMC5883L)",
        "category": "Cảm Biến Định Hướng Không Gian",
        "specs": "Dải ±8 Gauss 16-bit, tự nhận diện 0x0D/0x1E, hỗ trợ gắn DỌC/NGANG 5 chế độ (CompassMountMode 0..4, mặc định 1=Đặt Dọc Mũi)",
        "pinout": "I2C chung: SDA=GPIO 1, SCL=GPIO 2 (Đặt cách motor đẩy >=12cm, dựng dọc theo mũi phao)",
        "function": "Xác định góc phương vị 0-360° bất kể lắp dọc hay ngang: Tích hợp hiệu chuẩn Bắc 0° (MAG_ALIGN_NORTH) & Quét xoay 360° tự nhận diện trục thẳng đứng + Hard/Soft-Iron NVS cho PID & Neo Ảo.",
        "badge_color": "#0284C7",
        "tag": "COMPASS GY271 VERT"
    },
    {
        "stt": 11,
        "name": "Cảm Biến Đo Dòng Điện Hall ACS712 20A",
        "category": "Cảm Biến Bảo Vệ Dòng & An Toàn",
        "specs": "Dải đo dòng DC -20A đến +20A, độ nhạy 100mV/A, cách ly quang điện 2.1kVRMS, điện áp điểm 0 VCC/2 (1.65V)",
        "pinout": "ADC1: GPIO 8",
        "function": "Đo dòng tải tiêu thụ tức thời của động cơ đẩy L298N: Phát hiện kẹt chân vịt (Jamming > 2.8A) để kích hoạt chu trình tự động đảo chiều gỡ rác và khóa bảo vệ cấp 3 chống cháy cuộn dây motor và nổ mạch cầu H.",
        "badge_color": "#DC2626",
        "tag": "ACS712 20A"
    },
    {
        "stt": 12,
        "name": "Mạch Phân Áp Đo Pin 3S LiPo (Cầu Trở 33kΩ / 10kΩ)",
        "category": "Cảm Biến Giám Sát Nguồn Pin 3S",
        "specs": "Tỉ số chia áp 4.30:1, điện áp đo 0.0V - 12.60V (hiệu chuẩn eFuse Vref qua analogReadMilliVolts)",
        "pinout": "ADC1: GPIO 3 (P+ Pin nối qua trở 33kΩ xuống GPIO 3, trở 10kΩ xuống GND)",
        "function": "Giám sát điện áp nguồn pin LiPo 3S chính xác cao: Thuật toán nhận diện số cell (1S/2S/3S), tính toán % dung lượng thực tế theo đường cong điện hóa và điều phối bảo vệ 4 tầng (Tier 1: Giảm ga, Tier 2: Tự hành về Home, Tier 3: Ngắt tải động lực, Tier 4: Deep Sleep).",
        "badge_color": "#16A34A",
        "tag": "BAT 3S 12.6V"
    },
    {
        "stt": 13,
        "name": "Công Tắc Hành Trình Đáy Bùn CT1 (KW12-3)",
        "category": "Cảm Biến Giới Hạn Hành Trình",
        "specs": "Tiếp điểm cơ học chịu tải 5A 250VAC, kích hoạt mức LOW (Falling Interrupt), có lọc dội tín hiệu 45ms",
        "pinout": "GPIO 38 (Active-LOW: COM nối GND, NO nối GPIO 38)",
        "function": "Phát hiện lồng cảm biến chạm đáy hồ bùn trong chế độ thả tời tự động: Lập tức ngắt tời hạ và kích hoạt tời nhấc nhẹ lồng lên 5cm để tránh cắm ngập vào lớp bùn đặc gây nghẹt và vỡ điện cực thủy tinh pH.",
        "badge_color": "#B45309",
        "tag": "CT1 BOTTOM"
    },
    {
        "stt": 14,
        "name": "Công Tắc Hành Trình Điểm Gốc Home CT2 (KW12-3)",
        "category": "Cảm Biến Giới Hạn Hành Trình",
        "specs": "Tiếp điểm cơ học chịu tải 5A 250VAC, kích hoạt mức LOW (Falling Interrupt), có lọc dội tín hiệu 45ms",
        "pinout": "GPIO 39 (Active-LOW: COM nối GND, NO nối GPIO 39)",
        "function": "Xác nhận điểm gốc mốc 0.00m khi thu lồng cảm biến về sát gầm sàn phao: Ngắt tời thu ngay tức thì, đồng thời reset bộ đếm độ sâu về 0.00m để bảo vệ cáp không bị kéo căng quá mức làm đứt dây hoặc gãy giá treo.",
        "badge_color": "#047857",
        "tag": "CT2 TOP HOME"
    },
    {
        "stt": 15,
        "name": "Mạch Cầu H L298N (Khóa An Toàn 65% PWM) / Khuyến Nghị BTS7960 43A",
        "category": "Cơ Cấu Chấp Hành & Động Lực",
        "specs": "L298N: Dòng liên tục 2A (Giới hạn phần mềm 65% PWM = 165/255) | Khuyến nghị nâng cấp BTS7960 43A (R_DS(on) 16mΩ) cho động cơ 775",
        "pinout": "ENA=GPIO 16 (Xung LEDC PWM 5kHz 8-bit), IN1=GPIO 40, IN2=GPIO 12",
        "function": "Điều khiển tốc độ vô cấp và chiều quay động cơ đẩy chính: Khóa trần PWM 65% (165/255) khi dùng L298N, giữ dừng 800ms bắt buộc trước khi đảo chiều (triệt tiêu dòng khởi động ngược 2x I_stall), kết hợp Soft-start ramp 200ms và TVS SMBJ15A + tụ 100nF/470µF chống Back-EMF.",
        "badge_color": "#991B1B",
        "tag": "L298N DUAL H-BRIDGE"
    },
    {
        "stt": 16,
        "name": "Động Cơ Đẩy DC 12V 775/550 + Chân Vịt 3 Cánh Chống Rác",
        "category": "Cơ Cấu Động Lực Thủy Khí",
        "specs": "Điện áp danh định 12V DC, tốc độ không tải 8000 RPM, trục thép chống nước, chân vịt 3 cánh đường kính 36mm",
        "pinout": "Nối vào 2 cọc công suất OUT1 & OUT2 của mạch L298N",
        "function": "Cung cấp lực đẩy phản lực đưa phao USV di chuyển tuần tra trên hồ, thực hiện nhiệm vụ bơi tự hành theo hải trình định vị GPS, tự bơi về bờ khi mất sóng và giữ vị trí Neo Ảo (Dynamic Positioning).",
        "badge_color": "#1E293B",
        "tag": "DC 12V MOTOR"
    },
    {
        "stt": 17,
        "name": "Servo Tời Quay Vô Cấp 360° MG996R",
        "category": "Cơ Cấu Tời Khảo Sát Độ Sâu",
        "specs": "Góc quay 360° liên tục vô cấp, mô-men xoắn 11kg.cm (ở 6V), toàn bộ bánh răng kim loại chịu lực cao, xung PWM 50Hz",
        "pinout": "GPIO 9 (Xung PWM điều khiển 500µs - 2400µs), nguồn 5V riêng từ mạch Buck",
        "function": "Kéo thả tang cuộn cáp nâng/hạ lồng đo 4 cảm biến nước: Phục vụ chế độ tự động khảo sát phân tầng chất lượng nước theo chiều sâu (Mặt 0.3m, Giữa 1.0m, Đáy 1.8m) và hạ/thu từng nấc độ phân giải cao 10cm.",
        "badge_color": "#334155",
        "tag": "WINCH SERVO 360"
    },
    {
        "stt": 18,
        "name": "Servo Bẻ Lái Bánh Lái MG90S",
        "category": "Cơ Cấu Chấp Hành & Dẫn Hướng",
        "specs": "Góc quay 0° - 180° (giới hạn an toàn 45° - 135°), mô-men xoắn 2.2kg.cm, bánh răng kim loại chống mòn, xung PWM 50Hz",
        "pinout": "GPIO 10 (Xung PWM điều khiển), nguồn 5V",
        "function": "Điều khiển góc bẻ bánh lái thủy lực phía sau đuôi phao (45°: Rẽ trái hết lái, 90°: Đi thẳng, 135°: Rẽ phải hết lái): Đáp ứng lệnh lái tức thì từ Joystick trạm bờ và vòng lặp bẻ lái tự động của bộ PID Heading Hold.",
        "badge_color": "#475569",
        "tag": "RUDDER SERVO 90S"
    },
    {
        "stt": 19,
        "name": "Bộ Nguồn Pin LiPo 3S 11.1V - 12.6V (3000mAh - 5200mAh 30C)",
        "category": "Nguồn Cung Cấp Năng Lượng",
        "specs": "Điện áp danh định 11.1V (sạc đầy 12.6V), dòng xả liên tục 30C - 50C, giắc cắm chuẩn XT60, có mạch bảo vệ BMS",
        "pinout": "Cực Dương P+ cấp vào mạch L298N, mạch phân áp GPIO 3 và đầu vào mạch Buck 5V; Cực Âm P- nối GND chung",
        "function": "Trái tim năng lượng của toàn bộ hệ thống phao: Cấp dòng xả tức thời lớn cho động cơ đẩy và mạch servo tời, duy trì hoạt động quan trắc bền bỉ từ 4 đến 8 giờ liên tục ngoài hiện trường khắc nghiệt.",
        "badge_color": "#15803D",
        "tag": "LIPO 3S 12.6V"
    },
    {
        "stt": 20,
        "name": "Hệ Thống Nguồn Phân Tầng 3 Nhánh Buck DC-DC 5V Độc Lập + E-Stop",
        "category": "Nguồn Cung Cấp Năng Lượng",
        "specs": "Cầu chì chính 20A + Công tắc E-Stop nấm đỏ cơ khí + 3 nhánh Buck: Buck #1 (5V/2A Logic), Buck #2 (6V/5A Servo), Buck #3 (4.2V/3A SIM 4G)",
        "pinout": "IN+ nối Pin 3S, IN- nối GND; OUT+ cấp vào chân 5V ESP32-S3 và mạch servo/cảm biến, OUT- nối GND",
        "function": "Hạ áp ổn định từ nguồn pin 12V xuống nguồn 5.0V sạch, chống nhiễu gợn sóng cho vi điều khiển ESP32-S3, mạch SIM 4G và các cảm biến đo lường nhạy cảm.",
        "badge_color": "#047857",
        "tag": "BUCK 5V 3A"
    },
    {
        "stt": 21,
        "name": "Đèn LED RGB WS2812 Thông Minh (Onboard GPIO 48)",
        "category": "Chỉ Báo Trạng Thái Thị Giác",
        "specs": "LED kỹ thuật số WS2812B địa chỉ hóa 1 chân dữ liệu, hiển thị 16 triệu màu, tích hợp sẵn trên ESP32-S3",
        "pinout": "GPIO 48",
        "function": "Hiển thị trạng thái hoạt động thực tế bằng mắt thường từ xa: Xanh lá (Bình thường), Xanh dương (Phát LoRa), Cyan (Chạy motor/nhận lệnh), Vàng (Tời đang hoạt động), Đỏ (Báo động nguy hiểm/kẹt chân vịt/pin yếu), Tím (Thiếu linh kiện).",
        "badge_color": "#EC4899",
        "tag": "RGB WS2812"
    },
    {
        "stt": 22,
        "name": "Bộ 3 Cảm Biến Siêu Âm HC-SR04 (Trước / Trái / Phải) / JSN-SR04T / VL53L0X",
        "category": "Cảm Biến An Toàn & Tự Hành Radar 3 Hướng",
        "specs": "3x HC-SR04 (2-400cm, nguồn bắt buộc 5V) hoặc JSN-SR04T / Laser VL53L0X (0x29), tự phục hồi ECHO kẹt HIGH >120ms, lọc Kalman 1D + Median-3 từng kênh",
        "pinout": "TRIG chung=GPIO 35; ECHO Trước=GPIO 36, ECHO Trái=GPIO 37, ECHO Phải=GPIO 47 (tận dụng chân DIO0 không dùng; BẮT BUỘC phân áp 10kΩ/20kΩ hạ 5V->3.3V cho cả 3 ECHO; VCC=5V)",
        "function": "Giám sát vật cản 3 hướng Trước/Trái/Phải phi chặn bằng ngắt ISR: cảnh báo <=150cm, tự chọn hướng trái/phải thoáng hơn để né khi <=60cm và vẽ 3 cung Radar trên Trạm Bờ.",
        "badge_color": "#0EA5E9",
        "tag": "3x HC-SR04 RADAR"
    },
    {
        "stt": 23,
        "name": "Mạch Chuyển Đổi & Sạc Pin Mặt Trời Solar MPPT/PWM + INA219 (0x40)",
        "category": "Hệ Thống Năng Lượng Tái Tạo Solar",
        "specs": "Tấm pin PV 12V-18V, mạch sạc Solar kèm diode chống ngược dòng & đo dòng áp I2C INA219 (0x40) + tương thích đo dòng nạp âm qua ACS712",
        "pinout": "I2C 0x40 (SDA=GPIO 1, SCL=GPIO 2) + ACS712 GPIO 8 (tự phát hiện dòng nạp dương Solar); hoặc tùy chọn ADC qua ENABLE_SOLAR_BOOST_ADC",
        "function": "Tự động sạc bổ sung cho khối Pin LiPo khi có nắng, tính công suất PV (W), kích hoạt Hysteresis (giữ +0.25V/cell trong 6s) mở khóa Tier-3 an toàn và chống đóng giả pin cạn ở ngưỡng 1S/2S/3S/4S.",
        "badge_color": "#F59E0B",
        "tag": "SOLAR + INA219"
    },
    {
        "stt": 24,
        "name": "Mạch Tăng Áp DC-DC Boost Converter + Lọc LC + INA219 (0x41)",
        "category": "Ổn Áp & Chống Sụt Nguồn Tải Lớn",
        "specs": "Mạch tăng áp DC-DC hiệu suất cao (>90%), tụ lọc đầu ra 1000µF + 100nF giảm gợn sóng, giám sát áp/dòng ngõ ra I2C INA219 (0x41)",
        "pinout": "I2C 0x41 (SDA=GPIO 1, SCL=GPIO 2); ngõ ra Boost cấp ổn định cho tải động cơ/servo/SIM 4G hoặc cầu chia áp kiểm tra",
        "function": "Nâng và giữ ổn định điện áp khi pin suy giảm hoặc động cơ 775/tời kéo dòng đỉnh; tích hợp thuật toán giới hạn xung khởi động mềm 15s đầu (<=125 PWM) và chống nhiễu gợn sóng ADC Boost.",
        "badge_color": "#7C3AED",
        "tag": "BOOST + INA219"
    },
    {
        "stt": 25,
        "name": "Board Mở Rộng Chân ESP32-S3 IO Expansion Shield (Đỏ)",
        "category": "Phân Phối Tín Hiệu & Nguồn Bo Mạch",
        "specs": "Đế cắm mở rộng đầy đủ 44 chân ESP32-S3 DevKitC-1 thành từng cụm 3 chân G-V-S (GND-VCC-Signal) mạ vàng, cầu nhảy chọn áp VCC và Domino cấp nguồn ngoài",
        "pinout": "Cắm trực tiếp ESP32-S3-DevKitC-1 lên 2 hàng header; trích xuất cụm 3 chân G-V-S cho pH (G7), TDS (G4), NTU (G5), DS18B20 (G6), Sonar (G35/36), Servo (G9/10), I2C & UART",
        "function": "Phân phối nguồn 5V/3.3V và mass GND chung chắc chắn tới toàn bộ cảm biến & cơ cấu chấp hành trên phao USV, giảm dây nối lơ lửng và loại bỏ nhiễu/tiếp xúc lỏng.",
        "badge_color": "#DC2626",
        "tag": "S3 SHIELD"
    },
    {
        "stt": 26,
        "name": "Mạch Hạ Áp / Tăng Áp DC-DC Có Màn Hình LED Voltmeter 3 Số (LM2596S / XL6009)",
        "category": "Nguồn Cung Cấp Năng Lượng",
        "specs": "Dải áp đầu vào 4.0V-35V DC, đầu ra điều chỉnh biến trở đa vòng (chỉnh chuẩn 5.00V), dòng tải 2A-3A, màn hình LED 7 thanh 3 số hiển thị điện áp IN/OUT thời gian thực kèm 2 nút nhấn",
        "pinout": "IN+/IN- nối từ Pin LiPo 3S (11.1-12.6V) hoặc Solar; OUT+/OUT- chỉnh đúng 5.00V cấp nguồn mạnh cho SIM 4G A7680C (2A), HC-SR04 (5V), Servo & Shield Đỏ (nối chung GND ESP32-S3)",
        "function": "Cung cấp nguồn xung dòng lớn độc lập, ổn định tuyệt đối 5.00V cho module SIM 4G A7680C phát sóng LTE (tránh sụt áp khi chỉ có LED đỏ), cảm biến siêu âm HC-SR04 và các cảm biến nước 5V.",
        "badge_color": "#2563EB",
        "tag": "DC-DC VOLT"
    },
    {
        "stt": 27,
        "name": "Module Breadboard Mini & Bộ Ăng-ten RF Chuyên Dụng (SMA 433MHz + 4G LTE + GPS Gốm)",
        "category": "Viễn Thông Vô Tuyến & Kết Nối",
        "specs": "Breadboard 400 lỗ đấu chung bus I2C/SPI/UART + Ăng-ten roi SMA 433MHz cho Ra-02 + Ăng-ten dán 4G LTE (IPEX) cho A7680C + Ăng-ten gốm vuông cho GPS NEO-6M",
        "pinout": "Cắm nối bus I2C (G1/G2), nguồn trung chuyển ESP32-S3/Ra-02/SIM A7680C/GPS; ăng-ten 433MHz gắn đầu SMA Ra-02; ăng-ten 4G dán gắn IPEX A7680C; ăng-ten GPS hướng mặt gốm lên trời",
        "function": "Tối ưu cự ly truyền dẫn vô tuyến LoRa 433MHz, tăng cường độ bắt sóng di động LTE 4G (A7680C) và thu tín hiệu vệ tinh GPS NEO-6M nhanh & ổn định ngoài hiện trường.",
        "badge_color": "#0F766E",
        "tag": "RF ANTENNA"
    },
    {
        "stt": 28,
        "name": "Module Camera AI-Thinker ESP32-CAM (OV2640 2MP + OmniVision AI)",
        "category": "Thị Giác Máy Tính & Cứu Hộ SAR",
        "specs": "OV2640 UXGA/VGA JPEG, Port 80 (/capture, /thumb, /thermal, /control) & Port 81 (/stream), OV2640 Radiometric CPL Shader + Ironbow LUT",
        "pinout": "XCLK=G0, SIOD=G26, SIOC=G27, Y2..Y9=(5,18,19,21,36,39,34,35), Flash=G4 | Tùy chọn AMG8833 I2C (SDA=14, SCL=15, 0x69) | Nguồn Buck 5V/2A",
        "function": "Nhận diện đa miền COCO-SSD + WebGL Digital CPL Polarizer triệt lóa mặt nước & Ironbow Thermal Shader (/thumb + /thermal), fallback OV2640_RADIOMETRIC khi chưa gắn AMG8833.",
        "badge_color": "#0EA5E9",
        "tag": "ESP32-CAM CPL+IR"
    },
    {
        "stt": 29,
        "name": "Module ADC 16-bit I2C ADS1115 (0x48) & MOSFET Cách Ly Vòng Đất pH/TDS",
        "category": "Chống Nhiễu Vòng Đất & Độ Chính Xác Cao",
        "specs": "ADC 16-bit vi sai 4 kênh I2C 0x48 (PGA ±4.096V) + 2x MOSFET N/P-Channel đóng cắt cấp nguồn luân phiên cho đầu dò pH-4502C & TDS",
        "pinout": "ADS1115: SDA=GPIO 1, SCL=GPIO 2 (0x48), A0=pH, A1=TDS, A2=NTU, A3=ACS712 | Tùy chọn PIN_PH_PWR_EN & PIN_TDS_PWR_EN (-D)",
        "function": "Loại bỏ hoàn toàn sai lệch ±1..3 pH do vòng đất kích thích giữa pH và TDS khi nhúng chung khoang nước và khắc phục phi tuyến ở hai đầu dải ADC nội ESP32-S3.",
        "badge_color": "#10B981",
        "tag": "ADS1115 + MUX"
    },
    {
        "stt": 30,
        "name": "Còi Báo Động Chiến Thuật Đa Chức Năng (FSM) & Điện Cực Chống Rò Nước IP67",
        "category": "An Toàn Hàng Hải & Phản Hồi Âm Thanh",
        "specs": "Còi 120dB Active-HIGH phi chặn 8 kịch bản (Tìm Phao, Morse SOS, Vật cản, Pin yếu, Trôi neo, Bíp OK, Rò nước, Im lặng Stealth) + Cảm biến rò ẩm đáy vỏ IP67",
        "pinout": "Còi: GPIO 46 (Alt: 44); Rò nước IP67: -D PIN_LEAK_SENSOR (Active LOW nối GND đáy khoang pin/mạch)",
        "function": "Tìm kiếm phao ban đêm/sương mù bằng âm thanh beacon, phát Morse SOS khi gặp nạn nhân/lật phao, báo động tức thời khi rò nước khoang điện tử & tự cắt tải phụ.",
        "badge_color": "#EF4444",
        "tag": "SIREN FSM + LEAK"
    },
    {
        "stt": 31,
        "name": "(Tùy Chọn PRO) Camera Nhiệt IR Array AMG8833 (8x8) / MLX90640 (32x24)",
        "category": "Mở Rộng Nhiệt Hồng Ngoại & Cứu Hộ SAR",
        "specs": "AMG8833 Grid-EYE 8x8 (I2C 0x69, alt 0x68, 10FPS) hoặc MLX90640 32x24 (I2C 0x33); fallback phần mềm OV2640 Radiometric CPL Shader",
        "pinout": "Phao S3 I2C chung: SDA=GPIO 1, SCL=GPIO 2 (0x69/0x33) | Hoặc ESP32-CAM: SDA=GPIO 14, SCL=GPIO 15 (VCC 3.3V)",
        "function": "Đo bản đồ nhiệt thân nhiệt SAR (31.5–42.0°C) xuất qua /api/thermal & /thermal lên WebGL Ironbow Thermal Shader; không cắm phần cứng tự động chạy mô phỏng radiometric từ OV2640 + Digital CPL.",
        "badge_color": "#F97316",
        "tag": "IR AMG8833/MLX90640"
    }
]

# Danh sách 7 linh kiện Trạm bờ GCS
GCS_COMPONENTS = [
    {
        "stt": 1,
        "name": "ESP32 Dev Module (ESP32-WROOM-32D / D0WD-V3)",
        "category": "Vi Điều Khiển Trung Tâm Trạm Bờ",
        "specs": "Dual-Core 160MHz Thermal Guard (giữ APB 80MHz), Wi-Fi 13 dBm + Modem Sleep động, Flash Gzip PROGMEM, min_spiffs Dual-OTA",
        "pinout": "USB Serial (115200 baud), VSPI chung (5,15,16,17,18,19,23), ADC1 (34,35,36,39), 7 SW (13,14,25,26,27,32,33), SIM UART2 (21,22)",
        "function": "Bộ não trung tâm Trạm bờ: Thu/phát LoRa 45 trường, giảm nhiệt chip bằng hạ xung 160MHz + giảm Wi-Fi TX + Modem Sleep + giãn nhịp TFT 300-450ms + WFI, chạy Web Dashboard & bản đồ 3D gzip.",
        "badge_color": "#1E3A8A",
        "tag": "GCS 160MHz COOL"
    },
    {
        "stt": 2,
        "name": "Màn Hình Màu IPS TFT 2.0 inch ST7789 (240x320)",
        "category": "Giao Diện Hiển Thị Hiện Trường",
        "specs": "Tấm nền IPS góc nhìn rộng 178°, độ phân giải 240x320 Pixel, SPI 27MHz, TFT 7-Page PRO HUD (20 lệnh nhanh) + 4-line GCS Fault Log",
        "pinout": "VSPI chung: CS=GPIO 5, DC=GPIO 2, RST=GPIO 4, MOSI=GPIO 23, SCK=GPIO 18",
        "function": "Màn hình tác chiến cầm tay 7 trang PRO HUD (20 lệnh điều khiển nhanh, đồ thị 120 điểm, cột nước 3 tầng, ma trận 14 linh kiện, Radar 360°, trang chẩn đoán Board & nhật ký lỗi 4-line GCS Fault Log).",
        "badge_color": "#0284C7",
        "tag": "TFT 7-PAGE PRO"
    },
    {
        "stt": 3,
        "name": "Module LoRa Ra-02 (SX1278 433MHz - Trạm Bờ)",
        "category": "Viễn Thông Vô Tuyến Trạm Bờ",
        "specs": "433MHz, Shared VSPI 4MHz, SF7/500kHz, +20dBm PA_BOOST, Hot-Plug SX1278 (RegVersion 0x42==0x12), hỗ trợ 86B UsvBinaryTelemetryV5 (<35ms)",
        "pinout": "VSPI chung: NSS=GPIO 15, RST=GPIO 16, DIO0=GPIO 17, SCK=GPIO 18, MISO=GPIO 19, MOSI=GPIO 23",
        "function": "Thu nhận gói 86B UsvBinaryTelemetryV5 (CMD:41) & 45 trường CSV, phát lệnh HMAC-32 (gồm CMD:40 Reverse Debris Clear) và tự phục hồi Hot-Plug LoRa qua RegVersion 0x42 không xung đột TFT.",
        "badge_color": "#0D9488",
        "tag": "GCS LORA HOT-PLUG"
    },
    {
        "stt": 4,
        "name": "Cần Điều Khiển Joystick 2 Trục Analog + Nút Bấm SW",
        "category": "Giao Diện Lái Thủ Công Vô Cấp",
        "specs": "Biến trở góc 10kΩ độc lập (trục X/Y Joystick 1 + tùy chọn Joystick 2 điều khiển tời), ngõ ra 0.0V - 3.3V, nút nhấn SW đổi cấp tốc độ",
        "pinout": "ADC1: JOY1_VRY=GPIO 34 (Ga tiến/lùi), JOY1_VRX=GPIO 35 (Lái trái/phải), JOY2_VRY=GPIO 36 (VP - Tời), JOY1_SW=GPIO 39 (VN - Cấp số)",
        "function": "Cho phép phi công lái thuyền USV & nâng/hạ tời vô cấp siêu mượt: Hỗ trợ 3 cấp tốc độ (ECO 60%, CRUISE 82%, TURBO 100%) qua JOY1_SW, tự cân bằng điểm 0 và ngắt ga an toàn khi đứt dây.",
        "badge_color": "#D97706",
        "tag": "JOYSTICK 2-AXIS"
    },
    {
        "stt": 5,
        "name": "Dàn Công Tắc Lái & 4 Nút Tính Năng (SW1 - SW7 & BTN1 - BTN4)",
        "category": "Phím Bấm Điều Khiển & Tự Động Hóa Hiện Trường",
        "specs": "11 nút bấm/công tắc cơ học (7 lái/tời SW1-SW7 + 4 nút tính năng thông minh BTN1-BTN4) chống dội 50ms, nhấn giữ >=1s, Active LOW (INPUT_PULLUP), tự khóa chân kẹt LOW lúc boot",
        "pinout": "SW1(32), SW2(33), SW3(25), SW4(26), SW5(27), SW6(14), SW7(13) | BTN1_ANCHOR(0), BTN2_RTH(12), BTN3_AUTO3T(21), BTN4_NE_ECO(22)",
        "function": "SW1-SW7 lái thủ công & chuyển 6 trang TFT/Auto 3 tầng. BTN1 (G0): Neo ảo / Giữ 1s Lưu Home; BTN2 (G12): RTH Về Home / Giữ 1s Giữ hướng PID; BTN3 (G21): Auto Đo 3 Tầng / Giữ 1s Đổi cấp tốc độ + Push Cloud & Ping LoRa; BTN4 (G22): Né cản Sonar / Giữ 1s Tare IMU + Solar Eco + Tắt còi.",
        "badge_color": "#6366F1",
        "tag": "11 SWITCHES"
    },
    {
        "stt": 6,
        "name": "Bộ Nguồn Pin Sạc Li-ion 18650 2S (7.4V - 8.4V)",
        "category": "Nguồn Cung Cấp Năng Lượng Trạm Bờ",
        "specs": "2 cell pin Li-ion 18650 mắc nối tiếp dung lượng 2600mAh - 3400mAh, tích hợp mạch sạc cân bằng Type-C BMS",
        "pinout": "Cực Dương nối qua công tắc nguồn vào chân VIN bo ESP32; Cực Âm nối GND chung",
        "function": "Cung cấp nguồn điện di động cho toàn bộ Trạm bờ cầm tay hoạt động độc lập ngoài bờ hồ/sông từ 6 đến 12 giờ liên tục mà không cần nguồn điện lưới 220V.",
        "badge_color": "#16A34A",
        "tag": "BAT 18650 2S"
    },
    {
        "stt": 7,
        "name": "Cổng Giao Tiếp USB-to-UART CP2102 / CH340",
        "category": "Giao Tiếp Máy Tính & Nạp Firmware",
        "specs": "Chuẩn USB 2.0 Full-Speed, tốc độ truyền baud 115200 bps, tự động Reset & nạp code qua chân DTR/RTS",
        "pinout": "Cổng Micro-USB / Type-C nối trực tiếp vào máy tính điều hành",
        "function": "Cầu nối dữ liệu trực tiếp với phần mềm máy tính (Live Bridge Daemon): Đẩy dữ liệu quan trắc thời gian thực lên Google Sheets qua HTTP POST JSON, phát bản tin Discord Webhook và xuất file log dữ liệu CSV offline song song.",
        "badge_color": "#475569",
        "tag": "USB CH340/CP2102"
    }
]

# Danh mục Ma Trận Chân Cắm GPIO & Tự Động Chẩn Đoán (Sheet 3 - 60 Chân)
GPIO_MATRIX = [
    # Phao USV (ESP32-S3)
    (1, "Phao USV (ESP32-S3)", "GPIO 1", "I2C SDA (MPU6050 + GY-271 + VL53L0X + INA219)", "I2C (100kHz, 3.3V)", "Tự động phát 9 xung clock cứu bus treo, Scan đa thiết bị 0x68/0x0D/0x1E/0x29/0x40/0x41", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (2, "Phao USV (ESP32-S3)", "GPIO 2", "I2C SCL (Chung Bus I2C Phao)", "I2C (100kHz, 3.3V)", "Kiểm tra mức HIGH trở kéo pull-up, timeout 15ms chống deadlock bus I2C", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (3, "Phao USV (ESP32-S3)", "GPIO 3", "PIN_BAT_3S (Cố định đo áp Pin 1S-4S LiPo, Fix #C1)", "ADC1 Ch2 (0-3.14V)", "Đọc analogReadMilliVolts(3) eFuse (12 mẫu lọc khi Boost chạy), hỗ trợ Solar Hysteresis & Boost Inrush", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (4, "Phao USV (ESP32-S3)", "GPIO 4", "PIN_TDS (Cảm biến tổng khoáng hòa tan)", "ADC1 Ch3 (0-2.3V)", "Phát hiện hở mạch, span >=85 chống nhiễu Boost, tự bù nhiệt DS18B20 -> EC (µS/cm)", "HOẠT ĐỘNG TỐT"),
    (5, "Phao USV (ESP32-S3)", "GPIO 5", "PIN_TURBIDITY (Cảm biến độ đục NTU)", "ADC1 Ch4 (0-3.3V)", "Cầu phân áp an toàn 3.3V, lưu mốc hiệu chuẩn nước cất 0 NTU trong bộ nhớ NVS", "HOẠT ĐỘNG TỐT"),
    (6, "Phao USV (ESP32-S3)", "GPIO 6", "PIN_DS18B20 (Cảm biến nhiệt độ nước)", "1-Wire (Pull-up 4.7kΩ)", "Đọc bất đồng bộ Non-blocking 750ms, kiểm tra mã CRC ROM chống nhiễu & bù tốc độ âm Sonar", "HOẠT ĐỘNG TỐT"),
    (7, "Phao USV (ESP32-S3)", "GPIO 7", "PIN_PH (Cảm biến pH PH-4502C)", "ADC1 Ch6 (0-3.0V)", "Chống bão hòa áp trần >3050mV, khóa cảnh báo giả khi đầu dò hở mạch (kẹt 3.76)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (8, "Phao USV (ESP32-S3)", "GPIO 8", "PIN_ACS712 (Cảm biến dòng có dấu Xả + / Nạp Solar -)", "ADC1 Ch7 (1.65V ref)", "Giữ nguyên dấu âm phát hiện dòng nạp Solar ngược về Pin, khóa ngắt 3-strikes khi xả >2.8A", "HOẠT ĐỘNG TỐT"),
    (9, "Phao USV (ESP32-S3)", "GPIO 9", "PIN_SERVO_WINCH (Servo tời 360° MG996R)", "LEDC PWM (50Hz)", "Xung 500-2400µs, tự ngắt an toàn sau 25s chống kẹt cơ khí gây cháy cuộn dây", "HOẠT ĐỘNG TỐT"),
    (10, "Phao USV (ESP32-S3)", "GPIO 10", "PIN_SERVO_RUDDER (Servo lái MG90S)", "LEDC PWM (50Hz)", "Giới hạn góc bẻ lái an toàn 45°-135°, điều khiển bởi PID Heading Hold & Né vật cản 3x Sonar", "HOẠT ĐỘNG TỐT"),
    (11, "Phao USV (ESP32-S3)", "GPIO 11", "LORA_SCK_PIN (LoRa Ra-02 SX1278)", "SPI Bus (3.3V)", "Xung nhịp SPI phần cứng, kiểm tra định kỳ RegVersion==0x12, RegSyncWord & RegOpMode", "HOẠT ĐỘNG TỐT"),
    (12, "Phao USV (ESP32-S3)", "GPIO 12", "PIN_MOTOR_IN2 (Cầu H L298N IN2)", "GPIO Out (3.3V)", "Thời gian chết Dead-time 50µs chống ngắn mạch dẫn thông khi đảo chiều & phanh lùi tránh vật cản", "HOẠT ĐỘNG TỐT"),
    (13, "Phao USV (ESP32-S3)", "GPIO 13", "LORA_MISO_PIN (LoRa Ra-02 SX1278)", "SPI Bus (3.3V)", "Đường dữ liệu vào Master In Slave Out thu lệnh/PING/CBAT từ GCS", "HOẠT ĐỘNG TỐT"),
    (14, "Phao USV (ESP32-S3)", "GPIO 14", "LORA_MOSI_PIN (LoRa Ra-02 SX1278)", "SPI Bus (3.3V)", "Đường dữ liệu ra Master Out Slave In phát 45 trường Telemetry (gồm ADC mV, Heap, BoardFlags) & PONG", "HOẠT ĐỘNG TỐT"),
    (15, "Phao USV (ESP32-S3)", "GPIO 15", "LORA_NSS_PIN (LoRa Ra-02 CS/NSS)", "GPIO Out (3.3V)", "Chân chọn chip độc quyền, khóa Listen-Before-Talk & tự phục hồi thanh ghi khi treo RF", "HOẠT ĐỘNG TỐT"),
    (16, "Phao USV (ESP32-S3)", "GPIO 16", "PIN_MOTOR_PWM (Cầu H L298N ENA)", "LEDC PWM (5kHz)", "Điều áp 8-bit, Soft-start 200ms, giảm tốc <=15s khi Boost khởi động (<=125 PWM) & chống va chạm", "HOẠT ĐỘNG TỐT"),
    (17, "Phao USV (ESP32-S3)", "GPIO 17", "GPS_TX1_PIN (Nối chân RXD GPS NEO-6M)", "UART1 TX (9600 baud)", "Truyền lệnh cấu hình tần số cập nhật bản tin NMEA", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (18, "Phao USV (ESP32-S3)", "GPIO 18", "GPS_RX1_PIN (Nối chân TXD GPS NEO-6M)", "UART1 RX (9600 baud)", "Tách biệt trạng thái UART OK và trạng thái chờ GPS Fix, lưu tọa độ Home double vào NVS", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (19, "Phao USV (ESP32-S3)", "GPIO 35", "PIN_DIST_TRIG (TRIG chung 3x HC-SR04 Trước/Trái/Phải)", "GPIO Out (3.3V)", "Phát xung kích 12µs chu kỳ 90ms đồng thời tới 3 HC-SR04 (tránh GPIO 19/20 Native USB)", "HOẠT ĐỘNG TỐT"),
    (20, "Phao USV (ESP32-S3)", "GPIO 36", "PIN_DIST_ECHO (ECHO #1 Trước - Phân áp 10kΩ/20kΩ)", "GPIO In Interrupt (3.3V)", "Bắt buộc qua phân áp 10k/20k (5V->3.3V); ISR + Median-3 + Kalman 1D + chống kẹt HIGH", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (21, "Phao USV (ESP32-S3)", "GPIO 37", "PIN_DIST_L_ECHO (ECHO #2 Trái - Phân áp 10kΩ/20kΩ)", "GPIO In Interrupt (3.3V)", "Bắt buộc qua phân áp 10k/20k (5V->3.3V); đo vật cản mạn Trái để chọn hướng né & vẽ Radar", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (22, "Phao USV (ESP32-S3)", "GPIO 47", "PIN_DIST_R_ECHO (ECHO #3 Phải - Phân áp 10kΩ/20kΩ)", "GPIO In Interrupt (3.3V)", "Tận dụng chân DIO0 rảnh (LoRa đọc IRQ qua SPI); bắt buộc phân áp 10k/20k & rút dây DIO0 cũ", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (23, "Phao USV (ESP32-S3)", "GPIO 21", "LORA_RST_PIN (LoRa Ra-02 Reset)", "GPIO Out (3.3V)", "Kích mức LOW 10ms khôi phục phần cứng LoRa khi mất kết nối hoặc sai RegVersion", "HOẠT ĐỘNG TỐT"),
    (24, "Phao USV (ESP32-S3)", "GPIO 38", "PIN_CT1_BOTTOM (Công tắc chạm đáy bùn)", "GPIO In (Pull-up 3.3V)", "Ngắt ngoài FALLING, chống dội 45ms, tự động nhấc lồng cảm biến lên 5cm", "HOẠT ĐỘNG TỐT"),
    (25, "Phao USV (ESP32-S3)", "GPIO 39", "PIN_CT2_TOP_HOME (Công tắc điểm gốc Home)", "GPIO In (Pull-up 3.3V)", "Ngắt ngoài FALLING, dừng kéo căng cáp và reset độ sâu tời về 0.00m", "HOẠT ĐỘNG TỐT"),
    (26, "Phao USV (ESP32-S3)", "GPIO 40", "PIN_MOTOR_IN1 (Cầu H L298N IN1)", "GPIO Out (3.3V)", "Phối hợp đảo chiều động cơ đẩy tự động gỡ rác (chặn đếm âm #C2) & lùi tránh vật cản", "HOẠT ĐỘNG TỐT"),
    (27, "Phao USV (ESP32-S3)", "GPIO 41", "SIM_TX2_PIN (Nối chân RXD SIM A7680C)", "UART2 TX (115200)", "Máy trạng thái AT+HTTP & SMS khẩn phi chặn (#C8), hỗ trợ tự hoán đổi TX/RX", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (28, "Phao USV (ESP32-S3)", "GPIO 42", "SIM_RX2_PIN (Nối chân TXD SIM A7680C)", "UART2 RX (115200)", "Thu phản hồi bất đồng bộ, tự động quét 115200/9600 & Re-sync khi sụt áp 4G", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (29, "Phao USV (ESP32-S3)", "GPIO 48", "WS2812_PIN (Đèn LED RGB thông minh)", "Kỹ thuật số 1 dây", "Hiển thị trực quan trạng thái: Vận hành, Sạc Solar, Né vật cản, Báo động, Thiếu linh kiện", "HOẠT ĐỘNG TỐT"),
    (30, "Phao USV (ESP32-S3)", "GPIO 45 (Alt: GPIO 43)", "PIN_CO2_TRIGGER (Phao cứu sinh CO2 - Strapping)", "GPIO Out (Active-HIGH)", "Ép OUTPUT LOW ngay dòng 1 setup(); USE_SAFE_ALT_PINOUT dời sang GPIO 43", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (31, "Phao USV (ESP32-S3)", "GPIO 46 (Alt: GPIO 44)", "PIN_SIREN_BUZZER (Còi báo động 120dB - Tự tắt 60s)", "GPIO Out (Active-HIGH)", "Ép OUTPUT LOW ngay dòng 1 setup(), tự tắt sau 60s + hỗ trợ SIREN_OFF; USE_SAFE_ALT_PINOUT dùng GPIO 44", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    # Trạm bờ GCS (ESP32 Dev Module)
    (32, "Trạm Bờ GCS (ESP32)", "GPIO 2", "TFT_DC_PIN (Màn hình IPS ST7789)", "GPIO Out (3.3V)", "Phân biệt byte Lệnh (Command) và Dữ liệu (Data) vẽ đồ họa màn hình", "HOẠT ĐỘNG TỐT"),
    (33, "Trạm Bờ GCS (ESP32)", "GPIO 4", "TFT_RST_PIN (Màn hình IPS ST7789)", "GPIO Out (3.3V)", "Khởi động cứng lại màn hình TFT khi có xung đột nhiễu SPI", "HOẠT ĐỘNG TỐT"),
    (34, "Trạm Bờ GCS (ESP32)", "GPIO 5", "TFT_CS_PIN (Màn hình IPS ST7789 CS)", "VSPI CS (3.3V)", "Chọn chip màn hình TFT độc quyền trên bus VSPI (kèm kiểm soát chia sẻ VSPI với LoRa)", "HOẠT ĐỘNG TỐT"),
    (35, "Trạm Bờ GCS (ESP32)", "GPIO 13", "SW7_PAGE_AUTO (Đổi trang TFT / Giữ 1.2s Auto 3 tầng)", "GPIO In (Pull-up 3.3V)", "Nhấn nhả chuyển vòng 6 trang màn hình TFT (gồm Trang 6 [6:BRD]); nhấn giữ >=1.2s bật/tắt Auto 3 tầng", "HOẠT ĐỘNG TỐT"),
    (36, "Trạm Bờ GCS (ESP32)", "GPIO 14", "SW6_WINCH_HOME (Nút thu tời về Home)", "GPIO In (Pull-up 3.3V)", "Kéo lồng cảm biến thu sát về gầm sàn phao an toàn", "HOẠT ĐỘNG TỐT"),
    (37, "Trạm Bờ GCS (ESP32)", "GPIO 15", "LORA_NSS_PIN (LoRa Ra-02 NSS GCS)", "VSPI NSS (3.3V)", "Chọn chip LoRa trạm bờ, không bao giờ gọi LoRa.end(), dùng SPI 2MHz an toàn", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (38, "Trạm Bờ GCS (ESP32)", "GPIO 16", "LORA_RST_PIN (LoRa Ra-02 RST GCS)", "GPIO Out (3.3V)", "Reset phần cứng module LoRa trạm bờ khi mất kết nối hoặc RegVersion != 0x12", "HOẠT ĐỘNG TỐT"),
    (39, "Trạm Bờ GCS (ESP32)", "GPIO 17", "LORA_DIO0_PIN (LoRa Ra-02 DIO0 GCS)", "GPIO In (IRQ Polling)", "Đọc cờ thanh ghi RX_DONE/TX_DONE qua SPI an toàn (không ISR để tránh xung đột TFT)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (40, "Trạm Bờ GCS (ESP32)", "GPIO 18", "VSPI_SCK_PIN (Chung: TFT 27MHz + LoRa 2MHz)", "VSPI SCK (3.3V)", "Xung nhịp bus chia sẻ an toàn (hạ 2MHz riêng cho LoRa qua setSPIFrequency)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (41, "Trạm Bờ GCS (ESP32)", "GPIO 19", "VSPI_MISO_PIN (LoRa Ra-02 MISO)", "VSPI MISO (3.3V)", "Thu gói Telemetry 45 trường + kiểm định *CRC-8 mọi gói TX/RX từ phao USV", "HOẠT ĐỘNG TỐT"),
    (42, "Trạm Bờ GCS (ESP32)", "GPIO 21", "GCS_SIM_RX2_PIN (Tắt mặc định: USE_GCS_LOCAL_SIM4G=0)", "Nhường cho BTN3", "Tắt UART2 mặc định để nhường GPIO 21 cho nút nhấn BTN3_AUTO_GEAR (bật lại qua USE_GCS_LOCAL_SIM4G=1)", "HOẠT ĐỘNG TỐT"),
    (43, "Trạm Bờ GCS (ESP32)", "GPIO 22", "GCS_SIM_TX2_PIN (Tắt mặc định: USE_GCS_LOCAL_SIM4G=0)", "Nhường cho BTN4", "Tắt UART2 mặc định để nhường GPIO 22 cho nút nhấn BTN4_SONAR_ECO_TARE (bật lại qua USE_GCS_LOCAL_SIM4G=1)", "HOẠT ĐỘNG TỐT"),
    (44, "Trạm Bờ GCS (ESP32)", "GPIO 23", "VSPI_MOSI_PIN (Chung: TFT + LoRa)", "VSPI MOSI (3.3V)", "Phát gói lệnh Joystick/Auto/Solar và đẩy pixel đồ họa ra màn hình TFT", "HOẠT ĐỘNG TỐT"),
    (45, "Trạm Bờ GCS (ESP32)", "GPIO 25", "SW3_RUDDER_LEFT (Nút bẻ lái trái)", "GPIO In (Pull-up 3.3V)", "Tiếp điểm chống dội 50ms, bẻ bánh lái sang trái thủ công", "HOẠT ĐỘNG TỐT"),
    (46, "Trạm Bờ GCS (ESP32)", "GPIO 26", "SW4_RUDDER_RIGHT (Nút bẻ lái phải - Chống kẹt boot)", "GPIO In (Pull-up 3.3V)", "Tự vô hiệu hóa SW4 nếu phát hiện kẹt mức LOW lúc khởi động (Fix #L7)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (47, "Trạm Bờ GCS (ESP32)", "GPIO 27", "SW5_WINCH_DOWN (Nút hạ tời thủ công)", "GPIO In (Pull-up 3.3V)", "Hạ lồng cảm biến từng nấc 10cm theo ý muốn người vận hành", "HOẠT ĐỘNG TỐT"),
    (48, "Trạm Bờ GCS (ESP32)", "GPIO 32", "SW1_MOTOR_FWD (Nút tiến L298N)", "GPIO In (Pull-up 3.3V)", "Chống dội 50ms, phát lệnh đẩy thuyền tiến về phía trước", "HOẠT ĐỘNG TỐT"),
    (49, "Trạm Bờ GCS (ESP32)", "GPIO 33", "SW2_MOTOR_REV (Nút lùi L298N)", "GPIO In (Pull-up 3.3V)", "Chống dội 50ms, phát lệnh lùi động cơ L298N an toàn", "HOẠT ĐỘNG TỐT"),
    (50, "Trạm Bờ GCS (ESP32)", "GPIO 34", "JOY1_VRY_PIN (Joystick 1 trục Y - Ga tiến/lùi)", "ADC1 Ch6 (0-3.3V)", "Tự động lấy điểm 0 trung tính, ngắt ga an toàn khi phát hiện tuột dây", "HOẠT ĐỘNG TỐT"),
    (51, "Trạm Bờ GCS (ESP32)", "GPIO 35", "JOY1_VRX_PIN (Joystick 1 trục X - Lái trái/phải)", "ADC1 Ch7 (0-3.3V)", "Điều khiển góc bẻ bánh lái vô cấp siêu mượt (45°-135°)", "HOẠT ĐỘNG TỐT"),
    (52, "Trạm Bờ GCS (ESP32)", "GPIO 36 (VP)", "JOY2_VRY_PIN (Joystick 2 trục Y - Điều khiển Tời)", "ADC1 Ch0 (0-3.3V)", "Kích hoạt điều khiển nâng/hạ tời vô cấp nếu lắp Joystick 2 (Fix #C10)", "HOẠT ĐỘNG TỐT"),
    (53, "Trạm Bờ GCS (ESP32)", "GPIO 39 (VN)", "JOY1_SW_PIN (Nút nhấn Joystick - Đổi cấp tốc độ)", "GPIO In (External Pullup)", "Chuyển đổi 3 cấp tốc độ ECO (60%) -> CRUISE (82%) -> TURBO (100%)", "HOẠT ĐỘNG TỐT"),
    (54, "Trạm Bờ GCS (ESP32)", "GPIO 0", "BTN1_ANCHOR_HOME (Nút 1: Neo ảo / Lưu Home)", "GPIO In (Pull-up 3.3V)", "Active LOW GND, chống dội 50ms: Ngắn = Bật/Tắt Neo ảo (CMD16/17) | Giữ 1s = Lưu Home GPS (CMD6)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (55, "Trạm Bờ GCS (ESP32)", "GPIO 12", "BTN2_RTH_HEADING (Nút 2: Về Home / Giữ hướng PID)", "GPIO In (Pull-up 3.3V)", "Active LOW GND, chống dội 50ms: Ngắn = RTH Về Home (CMD10/11) | Giữ 1s = Giữ hướng PID (CMD4/5)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (56, "Trạm Bờ GCS (ESP32)", "GPIO 21", "BTN3_AUTO_GEAR (Nút 3: Auto 3 Tầng / Tốc độ+Push+Ping)", "GPIO In (Pull-up 3.3V)", "Active LOW GND, chống dội 50ms: Ngắn = Auto 3 Tầng / Thu tời 0m (CMD3/CMD2) | Giữ 1s = Đổi cấp tốc độ + Push Cloud + Ping", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (57, "Trạm Bờ GCS (ESP32)", "GPIO 22", "BTN4_SONAR_ECO_TARE (Nút 4: Né cản / Tare+Eco+Còi)", "GPIO In (Pull-up 3.3V)", "Active LOW GND: Ngắn = Bật/Tắt Né cản Sonar (CMD23/24) | Giữ 1s = Tare IMU (CMD9) + Solar Eco (CMD28) + Im còi (CMD25)", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    # Module Camera AI-Thinker ESP32-CAM & Cảm biến mở rộng (Tùy chọn)
    (58, "ESP32-CAM (OV2640 AI)", "GPIO 0,26,27,4,33", "Bus Camera SCCB + XCLK + Flash/Status LED", "OV2640 + LEDC PWM", "Port 80 (/capture, /thumb, /thermal) & 81 /stream; OV2640 Radiometric CPL Shader + tùy chọn AMG8833 SDA=14/SCL=15", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (59, "Phao USV (I2C 0x48)", "GPIO 1 / GPIO 2", "ADS1115 16-bit ADC (Tùy chọn nâng cấp ADC)", "I2C (100kHz, 3.3V)", "Tự động nhận diện địa chỉ 0x48: đọc pH(A0), TDS(A1), NTU(A2), ACS712(A3) triệt tiêu phi tuyến", "HOẠT ĐỘNG TỐT (Có Bảo Vệ)"),
    (60, "Phao USV (Tùy chọn -D)", "-D PIN_PH/TDS_PWR_EN, PIN_LEAK_SENSOR, PIN_CAM_PWR_EN", "Cách ly vòng đất MOSFET, Rò nước IP67 & Ngắt CAM", "GPIO Digital Out/In", "Đóng cắt luân phiên pH/TDS chống vòng đất; phát còi LEAK_ALARM & ngắt CAM khi rò nước hoặc Pin <30%", "SẴN SÀNG KÍCH HOẠT"),
    (61, "Phao USV / CAM (Tùy chọn PRO)", "GPIO 1 / GPIO 2 (hoặc CAM 14/15)", "Camera Nhiệt IR AMG8833 (0x69) / MLX90640 (0x33)", "I2C (100kHz, 3.3V)", "Tự động probe I2C 0x69/0x33 phục vụ /api/thermal & Ironbow LUT; không cắm tự dùng OV2640 Radiometric CPL Shader", "SẴN SÀNG MỞ RỘNG")
]

def hex_to_rgb(hex_str):
    hex_str = hex_str.lstrip('#')
    return tuple(int(hex_str[i:i+2], 16) for i in (0, 2, 4))

def create_component_card(comp, filename):
    """Tạo ảnh minh họa linh kiện chuyên nghiệp bằng Pillow, không bao giờ cắt cụt từ tiếng Việt"""
    width, height = 260, 180
    im = Image.new("RGB", (width, height), color=(15, 23, 42))
    draw = ImageDraw.Draw(im)

    font_title = get_system_font(13, bold=True)
    font_body = get_system_font(10, bold=False)
    font_body_bold = get_system_font(12, bold=True)
    font_small = get_system_font(10, bold=False)

    main_color = hex_to_rgb(comp["badge_color"])
    draw.rectangle([0, 0, width-1, height-1], outline=main_color, width=3)
    draw.rectangle([3, 3, width-4, 38], fill=main_color)
    draw.text((12, 10), comp["tag"], fill=(255, 255, 255), font=font_title)
    draw.rectangle([20, 50, width-20, 130], outline=(51, 65, 85), fill=(30, 41, 59), width=2)

    tag = comp["tag"]
    if "MCU" in tag:
        draw.rectangle([80, 65, 180, 115], fill=(15, 23, 42), outline=main_color, width=2)
        draw.text((95, 80), "ESP32", fill=(0, 245, 212), font=font_body_bold)
        for x in range(85, 180, 15):
            draw.line([x, 58, x, 65], fill=(148, 163, 184), width=2)
            draw.line([x, 115, x, 122], fill=(148, 163, 184), width=2)
    elif "LORA" in tag or "4G" in tag or "GPS" in tag:
        draw.line([130, 120, 130, 75], fill=(0, 245, 212), width=3)
        draw.ellipse([125, 70, 135, 80], fill=(245, 158, 11))
        draw.arc([115, 60, 145, 90], start=200, end=340, fill=main_color, width=2)
        draw.arc([105, 50, 155, 100], start=200, end=340, fill=main_color, width=2)
        draw.text((70, 105), tag.split()[0], fill=(255, 255, 255), font=font_small)
    elif "BAT" in tag or "LIPO" in tag:
        draw.rectangle([70, 75, 175, 110], fill=(22, 163, 74), outline=(255, 255, 255), width=2)
        draw.rectangle([175, 85, 185, 100], fill=(255, 255, 255))
        bat_txt = "2S 8.4V" if ("2S" in tag or "18650" in comp["name"]) else "3S 12.6V"
        draw.text((85, 82), bat_txt, fill=(255, 255, 255), font=font_body_bold)
    elif "pH" in tag or "TDS" in tag or "NTU" in tag or "1-WIRE" in tag:
        draw.rectangle([115, 60, 145, 105], fill=(59, 130, 246), outline=(255, 255, 255), width=2)
        draw.polygon([(115, 105), (145, 105), (130, 125)], fill=(234, 88, 12))
        draw.text((55, 80), tag.split()[0], fill=(0, 245, 212), font=font_body_bold)
    elif "MOTOR" in tag or "SERVO" in tag or "WINCH" in tag:
        draw.ellipse([100, 65, 160, 125], fill=(71, 85, 105), outline=main_color, width=3)
        draw.ellipse([120, 85, 140, 105], fill=(245, 158, 11))
        draw.text((65, 70), "M", fill=(255, 255, 255), font=font_body_bold)
    else:
        draw.rectangle([70, 65, 190, 120], fill=(30, 41, 59), outline=main_color, width=2)
        draw.text((80, 82), tag[:12], fill=(0, 245, 212), font=font_body_bold)

    cat_short = smart_truncate(comp["category"], max_chars=38)
    draw.text((10, 138), cat_short, fill=(203, 213, 225), font=font_body)
    draw.text((10, 156), f"ID: #{comp['stt']} • Real HW Verified", fill=(100, 116, 139), font=font_small)

    im.save(filename, "PNG")
    return filename

def generate_excel():
    with tempfile.TemporaryDirectory() as img_dir:
        _generate_excel_in_dir(img_dir)


def _generate_excel_in_dir(img_dir: str):
    wb = openpyxl.Workbook()
    wb.remove(wb.active)

    font_title = Font(name="Segoe UI", size=15, bold=True, color="FFFFFF")
    font_subtitle = Font(name="Segoe UI", size=10, italic=True, color="CBD5E1")
    font_header = Font(name="Segoe UI", size=11, bold=True, color="FFFFFF")
    font_data = Font(name="Segoe UI", size=10, color="0F172A")
    font_bold = Font(name="Segoe UI", size=10, bold=True, color="0F172A")
    font_code = Font(name="Consolas", size=9.5, bold=True, color="1E3A8A")
    font_pass = Font(name="Segoe UI", size=9.5, bold=True, color="047857")
    font_guard = Font(name="Segoe UI", size=9.5, bold=True, color="0369A1")

    fill_title_usv = PatternFill(start_color="0F172A", end_color="0F172A", fill_type="solid")
    fill_header_usv = PatternFill(start_color="1E3A8A", end_color="1E3A8A", fill_type="solid")
    fill_header_gcs = PatternFill(start_color="065F46", end_color="065F46", fill_type="solid")
    fill_header_gpio = PatternFill(start_color="334155", end_color="334155", fill_type="solid")

    fill_row_even = PatternFill(start_color="F8FAFC", end_color="F8FAFC", fill_type="solid")
    fill_row_odd = PatternFill(start_color="FFFFFF", end_color="FFFFFF", fill_type="solid")
    fill_pass = PatternFill(start_color="DCFCE7", end_color="DCFCE7", fill_type="solid")
    fill_guard = PatternFill(start_color="E0F2FE", end_color="E0F2FE", fill_type="solid")

    thin_border = Border(
        left=Side(style='thin', color='CBD5E1'),
        right=Side(style='thin', color='CBD5E1'),
        top=Side(style='thin', color='CBD5E1'),
        bottom=Side(style='thin', color='CBD5E1')
    )

    align_center = Alignment(horizontal="center", vertical="center", wrap_text=True)
    align_left = Alignment(horizontal="left", vertical="center", wrap_text=True)
    align_top_left = Alignment(horizontal="left", vertical="top", wrap_text=True)

    headers = [
        "STT", "HÌNH ẢNH MINH HỌA", "TÊN LINH KIỆN / THIẾT BỊ",
        "PHÂN LOẠI HỆ THỐNG", "THÔNG SỐ KỸ THUẬT CHI TIẾT",
        "CHÂN KẾT NỐI PHẦN CỨNG (PINOUT)", "CÔNG DỤNG & NHIỆM VỤ TRONG VẬN HÀNH THỰC TẾ"
    ]

    # SHEET 1: PHAO USV
    ws1 = wb.create_sheet(title="Phao_USV_Quan_Trac")
    ws1.views.sheetView[0].showGridLines = True
    ws1.freeze_panes = "A4"

    ws1.merge_cells("A1:G1")
    ws1["A1"] = "HỆ THỐNG PHAO QUAN TRẮC NƯỚC TỰ HÀNH CHEMSTATION AI (USV BUOY)"
    ws1["A1"].font = font_title
    ws1["A1"].fill = fill_title_usv
    ws1["A1"].alignment = align_center

    ws1.merge_cells("A2:G2")
    ws1["A2"] = "BẢNG DANH MỤC LINH KIỆN, SƠ ĐỒ KẾT NỐI CHÂN & CÔNG DỤNG CHI TIẾT 100% PHẦN CỨNG THỰC TẾ"
    ws1["A2"].font = font_subtitle
    ws1["A2"].fill = fill_title_usv
    ws1["A2"].alignment = align_center

    ws1.row_dimensions[1].height = 35
    ws1.row_dimensions[2].height = 22
    ws1.row_dimensions[3].height = 30

    for col_idx, h in enumerate(headers, 1):
        cell = ws1.cell(row=3, column=col_idx, value=h)
        cell.font = font_header
        cell.fill = fill_header_usv
        cell.alignment = align_center
        cell.border = thin_border

    current_row = 4
    for item in USV_COMPONENTS:
        ws1.row_dimensions[current_row].height = 110
        img_path = os.path.join(img_dir, f"usv_{item['stt']}.png")
        create_component_card(item, img_path)

        img = openpyxl.drawing.image.Image(img_path)
        img.width = 145
        img.height = 100
        ws1.add_image(img, f"B{current_row}")

        ws1.cell(row=current_row, column=1, value=item["stt"]).alignment = align_center
        ws1.cell(row=current_row, column=2, value="").alignment = align_center
        ws1.cell(row=current_row, column=3, value=item["name"]).alignment = align_left
        ws1.cell(row=current_row, column=4, value=item["category"]).alignment = align_left
        ws1.cell(row=current_row, column=5, value=item["specs"]).alignment = align_top_left
        ws1.cell(row=current_row, column=6, value=item["pinout"]).alignment = align_top_left
        ws1.cell(row=current_row, column=7, value=item["function"]).alignment = align_top_left

        fill_color = fill_row_even if current_row % 2 == 0 else fill_row_odd
        for c in range(1, 8):
            cell = ws1.cell(row=current_row, column=c)
            cell.border = thin_border
            cell.fill = fill_color
            if c in (1, 3):
                cell.font = font_bold
            elif c == 6:
                cell.font = font_code
            else:
                cell.font = font_data
        current_row += 1

    ws1.auto_filter.ref = f"A3:G{current_row - 1}"
    for i, w in enumerate([8, 22, 28, 25, 38, 35, 55], 1):
        ws1.column_dimensions[get_column_letter(i)].width = w

    # SHEET 2: TRẠM BỜ GCS
    ws2 = wb.create_sheet(title="Tram_Bo_GCS")
    ws2.views.sheetView[0].showGridLines = True
    ws2.freeze_panes = "A4"

    ws2.merge_cells("A1:G1")
    ws2["A1"] = "HỆ THỐNG TRẠM BỜ ĐIỀU KHIỂN & GIÁM SÁT MẶT ĐẤT (GCS GROUND STATION)"
    ws2["A1"].font = font_title
    ws2["A1"].fill = PatternFill(start_color="064E3B", end_color="064E3B", fill_type="solid")
    ws2["A1"].alignment = align_center

    ws2.merge_cells("A2:G2")
    ws2["A2"] = "DANH MỤC THIẾT BỊ ĐIỀU HÀNH, MÀN HÌNH IPS TFT 2.0 INCH, JOYSTICK & DÀN CÔNG TẮC TÁC CHIẾN"
    ws2["A2"].font = font_subtitle
    ws2["A2"].fill = PatternFill(start_color="064E3B", end_color="064E3B", fill_type="solid")
    ws2["A2"].alignment = align_center

    ws2.row_dimensions[1].height = 35
    ws2.row_dimensions[2].height = 22
    ws2.row_dimensions[3].height = 30

    for col_idx, h in enumerate(headers, 1):
        cell = ws2.cell(row=3, column=col_idx, value=h)
        cell.font = font_header
        cell.fill = fill_header_gcs
        cell.alignment = align_center
        cell.border = thin_border

    current_row = 4
    for item in GCS_COMPONENTS:
        ws2.row_dimensions[current_row].height = 110
        img_path = os.path.join(img_dir, f"gcs_{item['stt']}.png")
        create_component_card(item, img_path)

        img = openpyxl.drawing.image.Image(img_path)
        img.width = 145
        img.height = 100
        ws2.add_image(img, f"B{current_row}")

        ws2.cell(row=current_row, column=1, value=item["stt"]).alignment = align_center
        ws2.cell(row=current_row, column=2, value="").alignment = align_center
        ws2.cell(row=current_row, column=3, value=item["name"]).alignment = align_left
        ws2.cell(row=current_row, column=4, value=item["category"]).alignment = align_left
        ws2.cell(row=current_row, column=5, value=item["specs"]).alignment = align_top_left
        ws2.cell(row=current_row, column=6, value=item["pinout"]).alignment = align_top_left
        ws2.cell(row=current_row, column=7, value=item["function"]).alignment = align_top_left

        fill_color = fill_row_even if current_row % 2 == 0 else fill_row_odd
        for c in range(1, 8):
            cell = ws2.cell(row=current_row, column=c)
            cell.border = thin_border
            cell.fill = fill_color
            if c in (1, 3):
                cell.font = font_bold
            elif c == 6:
                cell.font = font_code
            else:
                cell.font = font_data
        current_row += 1

    ws2.auto_filter.ref = f"A3:G{current_row - 1}"
    for i, w in enumerate([8, 22, 28, 25, 38, 35, 55], 1):
        ws2.column_dimensions[get_column_letter(i)].width = w

    # SHEET 3: MA TRẬN CHÂN CẮM GPIO & CHẨN ĐOÁN PHẦN CỨNG (60 CHÂN)
    ws3 = wb.create_sheet(title="So_Do_Dau_Noi_GPIO")
    ws3.views.sheetView[0].showGridLines = True
    ws3.freeze_panes = "A4"

    ws3.merge_cells("A1:G1")
    ws3["A1"] = "MA TRẬN ĐẤU NỐI CHÂN GPIO & CƠ CHẾ TỰ ĐỘNG CHẨN ĐOÁN PHẦN CỨNG"
    ws3["A1"].font = font_title
    ws3["A1"].fill = PatternFill(start_color="1E293B", end_color="1E293B", fill_type="solid")
    ws3["A1"].alignment = align_center

    ws3.merge_cells("A2:G2")
    ws3["A2"] = f"TỔNG HỢP {len(GPIO_MATRIX)} ĐƯỜNG TÍN HIỆU ESP32-S3 (PHAO) & ESP32 DEVKIT (TRẠM BỜ GCS)"
    ws3["A2"].font = font_subtitle
    ws3["A2"].fill = PatternFill(start_color="1E293B", end_color="1E293B", fill_type="solid")
    ws3["A2"].alignment = align_center

    ws3.row_dimensions[1].height = 35
    ws3.row_dimensions[2].height = 22
    ws3.row_dimensions[3].height = 30

    gpio_headers = [
        "STT", "PHÂN HỆ HỆ THỐNG", "SỐ HIỆU CHÂN GPIO",
        "MODULE / TÍN HIỆU KẾT NỐI", "CHUẨN GIAO TIẾP & ĐIỆN ÁP",
        "CƠ CHẾ BẢO VỆ & TỰ ĐỘNG CHẨN ĐOÁN (HEALTH DIAGNOSTICS)",
        "TRẠNG THÁI CẤU HÌNH"
    ]
    for col_idx, h in enumerate(gpio_headers, 1):
        cell = ws3.cell(row=3, column=col_idx, value=h)
        cell.font = font_header
        cell.fill = fill_header_gpio
        cell.alignment = align_center
        cell.border = thin_border

    current_row = 4
    for item in GPIO_MATRIX:
        ws3.row_dimensions[current_row].height = 36
        for c_idx in range(1, 8):
            ws3.cell(row=current_row, column=c_idx, value=item[c_idx - 1])

        ws3.cell(row=current_row, column=1).alignment = align_center
        ws3.cell(row=current_row, column=2).alignment = align_left
        ws3.cell(row=current_row, column=3).alignment = align_center
        ws3.cell(row=current_row, column=4).alignment = align_left
        ws3.cell(row=current_row, column=5).alignment = align_left
        ws3.cell(row=current_row, column=6).alignment = align_left
        ws3.cell(row=current_row, column=7).alignment = align_center

        fill_color = fill_row_even if current_row % 2 == 0 else fill_row_odd
        is_guard = "BẢO VỆ" in item[6]
        for c in range(1, 8):
            cell = ws3.cell(row=current_row, column=c)
            cell.border = thin_border
            cell.fill = fill_color
            if c == 1:
                cell.font = font_bold
            elif c == 3:
                cell.font = font_code
            elif c == 7:
                cell.font = font_guard if is_guard else font_pass
                cell.fill = fill_guard if is_guard else fill_pass
            else:
                cell.font = font_data
        current_row += 1

    ws3.auto_filter.ref = f"A3:G{current_row - 1}"
    for i, w in enumerate([8, 24, 18, 36, 26, 56, 24], 1):
        ws3.column_dimensions[get_column_letter(i)].width = w

    docs_dir = os.path.join(BASE_DIR, "docs")
    os.makedirs(docs_dir, exist_ok=True)
    docs_output = os.path.join(docs_dir, "Danh_Sach_Linh_Kien_USV_Chemstations.xlsx")
    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(dir=docs_dir, prefix=".tmp_", suffix=".xlsx", delete=False) as tf:
            tmp_path = tf.name
        wb.save(tmp_path)
        os.replace(tmp_path, docs_output)
        print(f"Xuat file Excel nguon chuan thanh cong: {docs_output}")
    finally:
        if tmp_path and os.path.exists(tmp_path):
            try:
                os.remove(tmp_path)
            except OSError:
                pass

if __name__ == "__main__":
    generate_excel()
