# QUY TRÌNH HUẤN LUYỆN & TRIỂN KHAI AI NHẬN DIỆN NGƯỜI (SAR) TRÊN ESP32-CAM

Tài liệu hướng dẫn chi tiết **7 bước khép kín** để thu thập ảnh, huấn luyện mạng nơ-ron **TinyPersonNet-INT8**, lượng tử hóa số nguyên 8-bit, nhúng trực tiếp vào firmware `esp32cam` và hiệu chỉnh thực địa phục vụ Tìm kiếm Cứu nạn (SAR) trên mặt nước.

---

## 1. Kiến trúc AI chạy trực tiếp trên ESP32-CAM (`TinyPersonNet-INT8`)
- **Đầu vào (`24×24×3` RGB INT8):** ảnh giải mã `BGR888` từ `fmt2rgb888()` được lấy mẫu trung bình vùng (area downsample) và chuẩn hóa `q = pixel - 128` (`[-127, 127]`).
- **Mạng tích chập nhẹ Depthwise Separable (`1,210` tham số, `1,288 bytes` trọng số PROGMEM):**
  1. `Conv2d(3 → 8, k=3×3, stride=2, pad=1) + BatchNorm (fused) + ReLU` → `12×12×8`
  2. `DWConv(8, k=3×3, stride=2) + PWConv(8 → 16, 1×1) + ReLU` → `6×6×16`
  3. `DWConv(16, k=3×3, stride=2) + PWConv(16 → 24, 1×1) + ReLU` → `3×3×24`
  4. `GlobalAveragePooling(3×3 → 24)` + `Linear(24 → 2)` (`background` vs `person`) + Softmax (`0..100%`)
- **Định vị vùng người (`Class Activation Map 3×3`):** trích xuất trực tiếp hộp giới hạn `(boxX, boxY, boxW, boxH)` theo tọa độ `%` và vẽ khung cảnh báo đỏ/coral trực tiếp lên ảnh BGR565 gửi về màn hình TFT 2.0" Trạm Bờ (`8:CM`).
- **Kết hợp đa cảm biến & chống báo động giả:**
  - Nếu có cảm biến nhiệt hồng ngoại **AMG8833** trên ESP32-CAM (`31.5–42.0°C`) và điểm thị giác `>= 35%`, xác suất được cộng hưởng `+12%`.
  - Lọc trượt EMA (`alpha = 0.45`) kết hợp yêu cầu xác nhận **2 khung hình liên tiếp** vượt ngưỡng `camAiPersonThresh` (mặc định `58%`) trước khi bật cờ `CAM_AI_PERSON = 5` (`flags bit 3 = 0x08`).

---

## 2. Quy trình 7 bước Huấn luyện & Đưa AI xuống mạch thực

### Bước 1: Thu thập ảnh thực địa bằng `tools/collect_cam_dataset.py`
Kết nối máy tính vào Wi-Fi Trạm Bờ (`ChemStation-AI-GCS`) hoặc gắn ESP32-CAM qua USB / GCS:
```powershell
# Thu 150 ảnh có người / người mặc áo phao trên mặt hồ (từ ESP32-CAM 192.168.4.20)
python tools\collect_cam_dataset.py --source esp32cam --label person --count 150 --interval 0.4

# Thu 150 ảnh nền mặt nước (sóng, chói nắng, bèo/rác, phao nổi nhưng KHÔNG có người)
python tools\collect_cam_dataset.py --source esp32cam --label background --count 150 --interval 0.4

# Hoặc thu qua máy chủ GCS đang chạy / webcam thử nghiệm trong phòng:
python tools\collect_cam_dataset.py --source gcs --label person --count 100
python tools\collect_cam_dataset.py --source webcam --label background --count 100

# Kiểm tra cân bằng hai lớp person vs background:
python tools\collect_cam_dataset.py --stats
```
*Lưu ý chất lượng:* Bộ thu thập tự động loại bỏ ảnh tối (`luma < 15`) hoặc mờ nhòe (`Laplacian variance < 25`). Nên thu đa dạng góc nhìn (xa 3–15 m, ngược nắng, có sóng, mặc áo sáng/áo phao cam/áo tối) và giữ tỷ lệ `person : background` trong khoảng `1:1` đến `1:1.5`.

### Bước 2: Huấn luyện PyTorch & Lượng tử hóa INT8 (`tools/train_person_tinyml.py` hoặc `/ai_studio`)
```powershell
# Huấn luyện chính thức trên dữ liệu thực tế trong thư mục dataset/:
python tools\train_person_tinyml.py --data-dir dataset --epochs 32 --batch-size 32

# Hoặc trộn dữ liệu thật + mẫu tổng hợp SAR mặt nước (--mix-synth):
python tools\train_person_tinyml.py --data-dir dataset --mix-synth 1200 --epochs 32

# Hoặc chạy kiểm chứng chuẩn TinyPersonNet-INT8-v2 bằng 2.400 mẫu tổng hợp:
python tools\train_person_tinyml.py --bootstrap-synthetic --synth-count 2400 --epochs 35
```
Ngoài CLI, có thể mở thẳng **Web AI Training & Dataset Studio** tại `http://127.0.0.1:8080/ai_studio` (hoặc `/sar_ai`) để xem luồng ESP32-CAM với khung SAR, gán nhãn 1-chạm (`NGƯỜI` / `NỀN`) hoặc tải ảnh `.jpg` vào `dataset/`, và khởi chạy huấn luyện trực tiếp từ trình duyệt (`POST /api/ai_train`).

Quy trình bên trong script:
1. Chia dữ liệu phân tầng **70% Train / 15% Validation / 15% Test**.
2. Tạo mẫu khó sát thực tế mặt nước (phao nổi, chai nhựa, gỗ trôi, bọt sóng, mảng tảo, chói nắng, người ngập nửa thân, áo phao cam/vàng) + tăng cường ảnh mô phỏng OV2640 (blur, nén JPEG, biến thiên sáng/tương phản/màu và dịch biên `±1 px`).
3. Huấn luyện `TinyPersonNet` bằng `AdamW` + `CosineAnnealingLR`.
4. **BatchNorm Folding** (gộp `Conv2d + BatchNorm2d` thành 1 lớp `W, b` duy nhất).
5. **Post-Training Quantization (PTQ) INT8 đối xứng:** hiệu chuẩn biên độ kích hoạt từng tầng và sinh hệ số `requant`, sau đó chạy lại bộ **INT8 Reference Engine** bằng Python đúng từng phép tính số nguyên C++.
6. Tự động quét ngưỡng (`compute_threshold_analysis`) và ghi nguyên tử (`os.replace`) báo cáo + header C++.

### Bước 3: Kiểm tra báo cáo định lượng (`models/person_tinyml_report.json`)
Sau khi huấn luyện xong (mặc định bản `TinyPersonNet-INT8-v2-20261211` trên 2.400 mẫu), mở `models/person_tinyml_report.json` để kiểm chứng:
- `dataset_mode`: `"REAL_FIELD_DATASET"`, `"REAL_MIXED_SYNTH"`, hoặc `"SYNTHETIC_BOOTSTRAP"`.
- Kết quả chuẩn **TinyPersonNet-INT8-v2** kiểm định trên 360 ảnh Test: **`int8.accuracy = 0.9306`**, **`int8.f1 = 0.9311`**, **`int8.roc_auc = 0.9757`**, **`quantization_drop_pct = -0.28%`**, kích thước trọng số **`weight_bytes = 1288 B`**, và ngưỡng đề xuất **`recommended_threshold_pct = 35%`** (`PERSON_DEFAULT_THRESH_PCT`).
- Đối chiếu `threshold_sweep` (`40% / 50% / 58% / 65% / 75%`) và `confusion_matrix` 2x2 ngay trong `/ai_studio` để cân bằng Precision/Recall.

### Bước 4: Tự động xuất trọng số C++ (`src/esp32_cam/person_model_weights.h`)
Script tự ghi đè file `src/esp32_cam/person_model_weights.h` với toàn bộ mảng `int8_t` / `int32_t` đặt trong Flash `PROGMEM`, macro `PERSON_DEFAULT_THRESH_PCT`, và cặp kiểm định `person_ai_tinyml.h` chỉ tiêu tốn dưới `3 KB` RAM tĩnh.

### Bước 5: Biên dịch & Nạp lại firmware ESP32-CAM và Trạm Bờ GCS
```powershell
C:\Users\chuno\.platformio\penv\Scripts\pio.exe run -e esp32cam -e esp32dev_gcs
C:\Users\chuno\.platformio\penv\Scripts\pio.exe run -e esp32cam -t upload --upload-port COM11
```

### Bước 6: Kiểm chứng trực tiếp & Tinh chỉnh ngưỡng ngoài thực địa
- Mở `/ai_studio` trên Dashboard GCS hoặc `http://192.168.4.20/status` / `http://192.168.4.20/ai` để xem JSON chi tiết (`person_pct`, `person_detected`, `person_thresh`, `person_box`, `infer_ms`, `model_ver`).
- Tinh chỉnh độ nhạy ngay lập tức (phạm vi `30..95%`, **lưu bền vững vào NVS Flash khóa `p_thresh`** trên ESP32-CAM để không mất khi mất điện):
  - Trong giao diện Web `/ai_studio` hoặc cổng cấu hình gốc ESP32-CAM (`http://192.168.4.20/`)
  - Trực tiếp ESP32-CAM: `POST http://192.168.4.20/control?var=person_thresh&val=58`
  - Qua máy chủ GCS (`X-GCS-Token`): `POST http://127.0.0.1:8080/api/cam_control` với `{"var": "person_thresh", "val": 58}`
- Trên màn hình TFT 2.0" Trang 8 (`8:CM`) của Trạm Bờ GCS, khi phát hiện người sẽ hiện nhãn coral **`SAR: NGUOI!`**, vẽ khung ngắm quanh mục tiêu và phát thông báo 6 giây **`SAR: PHAT HIEN NGUOI!`**. Đồng thời `chemstation_auto_healer.py` kích hoạt `CAM_PERSON_SAR_ALERT` (`siren=1`).

### Bước 7: Kiểm thử hồi quy tự động
```powershell
python tests\test_all_suite.py
```
Xác nhận `test_71_esp32cam_person_tinyml_and_training_pipeline` và `test_73_full_upgrade_ai_studio_trilink_and_tinyml_v2` đều đạt `OK` trước khi mang thiết bị ra hồ vận hành thực tế.
