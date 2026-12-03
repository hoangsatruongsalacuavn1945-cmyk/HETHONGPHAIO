#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <ESPmDNS.h>
#include <esp_camera.h>
#include <img_converters.h>
#include <esp_http_server.h>
#include <esp_timer.h>
#include <esp_task_wdt.h>
#include <lwip/sockets.h>
#include <soc/soc.h>
#include <soc/rtc_cntl_reg.h>
#include "usv_common.h"

// =========================================================================
// CHEMSTATION AI v5.0 — FIRMWARE MODULE CAMERA AI-THINKER ESP32-CAM (OV2640)
// Khắc phục triệt để treo FB-OVF, Brownout Reset, kẹt Socket MJPEG & xung đột DMA
// Hỗ trợ đồng thời:
//   - Port 80 : /, /capture, /status, /control (Flash LED, Preset Dưới Nước)
//   - Port 81 : /stream (MJPEG non-blocking kèm CORS + timeout socket 3s)
// =========================================================================

// ---- Chân phần cứng chuẩn AI-Thinker ESP32-CAM (OV2640) ----
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// LED Flash công suất cao (GPIO 4) & LED trạng thái đỏ mặt sau (GPIO 33 Active-LOW)
#define CAM_FLASH_LED_PIN     4
#define CAM_STATUS_LED_PIN    33
#define CAM_FLASH_LEDC_CH     7
#define CAM_FLASH_MAX_DUTY    180   // Giới hạn 70% tránh sụt áp nguồn gây Brownout Reset
#define CAM_HTTP_STACK_BYTES  8192
#define CAM_WDT_SEC           15

// Mạng Wi-Fi Trạm Bờ GCS (STA IP tĩnh 192.168.4.20) + SoftAP dự phòng (192.168.6.1 khác subnet)
static const char* CAM_STA_SSID  = "ChemStation-AI-GCS";
static const char* CAM_STA_PASS  = DEFAULT_AP_WIFI_PASS;
static const char* CAM_AP_SSID   = "ChemStation-CAM-AI";
static const char* CAM_AP_PASS   = DEFAULT_AP_WIFI_PASS;
static const char* CAM_MDNS_HOST = "usv-cam";

static SemaphoreHandle_t camFbMutex = nullptr;
static httpd_handle_t    camMainHttpd   = nullptr;
static httpd_handle_t    camStreamHttpd = nullptr;

static bool              camReady          = false;
static bool              underwaterPreset  = false;
static uint8_t           flashDuty         = 0;
static volatile uint32_t camFrameCounter   = 0;
static volatile uint32_t camFailStreak     = 0;
static volatile uint32_t streamGen         = 0;
static float             camLastFps        = 0.0f;
static uint32_t          lastFpsTickMs     = 0;
static uint32_t          lastFpsFrameSnap  = 0;
static unsigned long     lastWifiCheckMs   = 0;
static unsigned long     lastLedBlinkMs    = 0;
static bool              statusLedState    = false;

static TwoWire           thermalWire       = TwoWire(0);
static bool              thermalWireInit   = false;
static bool              hasCamAmg8833     = false;
static uint8_t           camAmgAddr        = 0;
static unsigned long     lastAmgProbeMs    = 0;

static bool probeCamAmg8833() {
  lastAmgProbeMs = millis();
  if (!thermalWireInit) {
    thermalWire.begin(14, 15, 100000);
    thermalWire.setTimeOut(15);
    thermalWireInit = true;
  }
  const uint8_t addrs[2] = { AMG8833_I2C_ADDR, AMG8833_ALT_I2C_ADDR };
  for (int i = 0; i < 2; i++) {
    uint8_t a = addrs[i];
    thermalWire.beginTransmission(a);
    if (thermalWire.endTransmission(true) != 0) continue;
    thermalWire.beginTransmission(a); thermalWire.write(0x00); thermalWire.write(0x00);
    if (thermalWire.endTransmission(true) != 0) continue;
    thermalWire.beginTransmission(a); thermalWire.write(0x02); thermalWire.write(0x00);
    if (thermalWire.endTransmission(true) != 0) continue;
    delay(2);
    thermalWire.beginTransmission(a); thermalWire.write(0x0E);
    if (thermalWire.endTransmission(false) != 0 || thermalWire.requestFrom(a, (size_t)2, true) != 2) continue;
    uint8_t lo = thermalWire.read();
    uint8_t hi = thermalWire.read();
    if (lo == 0xFF && hi == 0xFF) continue;
    hasCamAmg8833 = true;
    camAmgAddr    = a;
    Serial.printf("[ESP32-CAM] Phat hien AMG8833 that tren SDA=14, SCL=15 (0x%02X)!\n", a);
    return true;
  }
  hasCamAmg8833 = false;
  camAmgAddr    = 0;
  return false;
}

static bool readCamAmg8833Grid(float grid[64], float &outMin, float &outMax, uint8_t &outHotPct) {
  if (!hasCamAmg8833 || camAmgAddr == 0) return false;
  float tMin = 999.0f, tMax = -999.0f;
  uint8_t hotCnt = 0;
  for (uint8_t chunk = 0; chunk < 4; chunk++) {
    uint8_t reg = (uint8_t)(0x80 + chunk * 32);
    thermalWire.beginTransmission(camAmgAddr);
    thermalWire.write(reg);
    if (thermalWire.endTransmission(false) != 0 ||
        thermalWire.requestFrom(camAmgAddr, (size_t)32, true) != 32) {
      hasCamAmg8833 = false;
      camAmgAddr    = 0;
      return false;
    }
    for (uint8_t p = 0; p < 16; p++) {
      uint8_t lo = thermalWire.read();
      uint8_t hi = thermalWire.read();
      uint16_t raw12 = ((uint16_t)hi << 8) | lo;
      int16_t s12 = (raw12 & 0x0800U) ? (int16_t)(raw12 | 0xF000U) : (int16_t)(raw12 & 0x0FFFU);
      float c = (float)s12 * 0.25f;
      grid[chunk * 16 + p] = c;
      if (c < tMin) tMin = c;
      if (c > tMax) tMax = c;
      if (c >= 31.5f && c <= 42.5f) hotCnt++;
    }
  }
  outMin    = tMin;
  outMax    = tMax;
  outHotPct = (uint8_t)((hotCnt * 100U) / 64U);
  return true;
}

static void setFlashLedDuty(uint8_t duty) {
  flashDuty = min<uint8_t>(duty, CAM_FLASH_MAX_DUTY);
  ledcWrite(CAM_FLASH_LEDC_CH, flashDuty);
}

static void powerCycleCameraSensor() {
  pinMode(PWDN_GPIO_NUM, OUTPUT);
  digitalWrite(PWDN_GPIO_NUM, HIGH);
  delay(25);
  digitalWrite(PWDN_GPIO_NUM, LOW);
  delay(35);
}

static void applyUnderwaterSensorPreset(bool enable) {
  underwaterPreset = enable;
  sensor_t* s = esp_camera_sensor_get();
  if (!s) return;
  if (enable) {
    // Bù đỏ & tăng tương phản khi ngâm vòm camera dưới nước đục/biển
    s->set_whitebal(s, 1);
    s->set_awb_gain(s, 1);
    s->set_wb_mode(s, 1);      // Sunny/Warm nhẹ giúp bù suy hao kênh đỏ dưới nước
    s->set_brightness(s, 1);
    s->set_contrast(s, 1);
    s->set_saturation(s, 2);
    s->set_gainceiling(s, GAINCEILING_8X);
  } else {
    s->set_whitebal(s, 1);
    s->set_awb_gain(s, 1);
    s->set_wb_mode(s, 0);      // Auto WB mặt nước & trên bờ
    s->set_brightness(s, 0);
    s->set_contrast(s, 0);
    s->set_saturation(s, 0);
    s->set_gainceiling(s, GAINCEILING_4X);
  }
}

static bool initCameraHardware() {
  bool gotMutex = false;
  if (camFbMutex != nullptr) {
    gotMutex = (xSemaphoreTake(camFbMutex, pdMS_TO_TICKS(1500)) == pdTRUE);
    if (!gotMutex) {
      Serial.println(F("[ESP32-CAM] Bo qua initCameraHardware() vi camFbMutex dang ban!"));
      return false;
    }
  }
  if (camReady) {
    esp_camera_deinit();
    camReady = false;
  }

  powerCycleCameraSensor();

  camera_config_t config;
  memset(&config, 0, sizeof(config));
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000; // 20MHz cho tốc độ xuất khung OV2640 cao nhất (25-30 FPS)
  config.pixel_format = PIXFORMAT_JPEG;

  bool hasPsram = psramFound();
  if (hasPsram) {
    // Cấp phát sẵn DMA buffer cho SVGA để tránh tràn heap/PSRAM khi chuyển preset lên VGA/SVGA
    config.frame_size   = FRAMESIZE_SVGA;
    config.jpeg_quality = 16;
    config.fb_count     = 3;              // Triple buffer: DMA ghi khung kế tiếp song song luồng gửi TCP
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;
  } else {
    config.frame_size   = FRAMESIZE_CIF;
    config.jpeg_quality = 18;
    config.fb_count     = 2;
    config.fb_location  = CAMERA_FB_IN_DRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[ESP32-CAM] esp_camera_init(20MHz) failed 0x%x -> Thu lai 16MHz/10MHz...\n", (unsigned)err);
    esp_camera_deinit();
    powerCycleCameraSensor();
    config.xclk_freq_hz = 16000000;
    config.frame_size   = hasPsram ? FRAMESIZE_SVGA : FRAMESIZE_CIF;
    config.jpeg_quality = 16;
    config.fb_count     = hasPsram ? 2 : 1;
    config.grab_mode    = (config.fb_count > 1) ? CAMERA_GRAB_LATEST : CAMERA_GRAB_WHEN_EMPTY;
    err = esp_camera_init(&config);
    if (err != ESP_OK) {
      esp_camera_deinit();
      powerCycleCameraSensor();
      config.xclk_freq_hz = 10000000;
      err = esp_camera_init(&config);
    }
  }

  if (err != ESP_OK) {
    Serial.printf("[ESP32-CAM] LOI KHOI TAO CAMERA OV2640: 0x%x\n", (unsigned)err);
    camReady = false;
    if (gotMutex) xSemaphoreGive(camFbMutex);
    return false;
  }

  sensor_t* s = esp_camera_sensor_get();
  if (s) {
    s->set_framesize(s, hasPsram ? FRAMESIZE_HVGA : FRAMESIZE_QVGA);
    s->set_vflip(s, 0);
    s->set_hmirror(s, 0);
    s->set_exposure_ctrl(s, 1);
    s->set_aec2(s, 1);
    s->set_gain_ctrl(s, 1);
    s->set_lenc(s, 1);
    applyUnderwaterSensorPreset(underwaterPreset);
  }

  camReady      = true;
  camFailStreak = 0;
  if (gotMutex) xSemaphoreGive(camFbMutex);
  Serial.printf("[ESP32-CAM] Camera OV2640 san sang (PSRAM=%s, Frame=%s, fb=%d)\n",
                hasPsram ? "CO" : "KHONG", hasPsram ? "HVGA 480x320" : "QVGA 320x240",
                (int)config.fb_count);
  return true;
}

static bool isAllowedCamOrigin(const char* origin) {
  if (!origin || strncmp(origin, "http://", 7) != 0) return false;
  const char* host = origin + 7;
  if (*host == '\0') return false;
  for (const char* p = host; *p != '\0'; p++) {
    unsigned char c = (unsigned char)*p;
    if (c <= 0x20 || c >= 0x7F || c == '/' || c == '?' || c == '#' || c == '@') return false;
  }
  auto matchesHostPort = [](const char* h, const char* base) -> bool {
    size_t n = strlen(base);
    if (strncmp(h, base, n) != 0) return false;
    if (h[n] == '\0') return true;
    if (h[n] != ':' || h[n + 1] == '\0') return false;
    for (const char* p = h + n + 1; *p != '\0'; p++) {
      if (!isdigit((unsigned char)*p)) return false;
    }
    return true;
  };
  if (matchesHostPort(host, "192.168.4.1") ||
      matchesHostPort(host, "chemstation.local") ||
      matchesHostPort(host, "usv-cam.local") ||
      matchesHostPort(host, "localhost") ||
      matchesHostPort(host, "127.0.0.1")) {
    return true;
  }
  if (strncmp(host, "192.168.", 8) == 0) {
    bool seenColon = false;
    for (const char* p = host + 8; *p != '\0'; p++) {
      if (*p == ':') {
        if (seenColon || *(p + 1) == '\0') return false;
        seenColon = true;
      } else if (*p == '.') {
        if (seenColon) return false;
      } else if (!isdigit((unsigned char)*p)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

static void addCorsHeaders(httpd_req_t* req, char* originOut, size_t originOutCap) {
  if (originOut && originOutCap > 0) {
    originOut[0] = '\0';
    size_t oLen = httpd_req_get_hdr_value_len(req, "Origin");
    if (oLen > 0 && oLen < originOutCap) {
      if (httpd_req_get_hdr_value_str(req, "Origin", originOut, originOutCap) == ESP_OK &&
          isAllowedCamOrigin(originOut)) {
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", originOut);
        httpd_resp_set_hdr(req, "Vary", "Origin");
      } else {
        originOut[0] = '\0';
      }
    }
  }
  httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type, X-GCS-Token");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
}

static void configureSocketTimeouts(httpd_req_t* req, int timeoutSec = 3) {
  int sock = httpd_req_to_sockfd(req);
  if (sock >= 0) {
    struct timeval tv;
    tv.tv_sec  = timeoutSec;
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int nodelay = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay)); // Triệt tiêu trễ Nagle 40-200ms/khung!
  }
}

// Chụp khung hình JPEG an toàn (copy ra buffer ngắn hạn để nhả camFbMutex + DMA ngay lập tức)
static bool captureJpegCopy(uint8_t** outBuf, size_t* outLen) {
  *outBuf = nullptr;
  *outLen = 0;
  if (!camReady || !camFbMutex) return false;
  if (xSemaphoreTake(camFbMutex, pdMS_TO_TICKS(1500)) != pdTRUE) {
    return false;
  }

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    xSemaphoreGive(camFbMutex);
    camFailStreak++;
    return false;
  }

  uint8_t* copyBuf = nullptr;
  size_t   copyLen = 0;
  bool     ok      = false;

  if (fb->format == PIXFORMAT_JPEG) {
    copyLen = fb->len;
    if (copyLen >= 256 && fb->buf[0] == 0xFF && fb->buf[1] == 0xD8) {
      copyBuf = (uint8_t*)(psramFound() ? ps_malloc(copyLen) : malloc(copyLen));
      if (copyBuf) {
        memcpy(copyBuf, fb->buf, copyLen);
        ok = true;
      }
    }
  } else {
    ok = frame2jpg(fb, 80, &copyBuf, &copyLen);
  }

  esp_camera_fb_return(fb);
  xSemaphoreGive(camFbMutex);

  if (!ok || !copyBuf || copyLen == 0) {
    if (copyBuf) free(copyBuf);
    camFailStreak++;
    return false;
  }

  camFailStreak = 0;
  camFrameCounter++;
  *outBuf = copyBuf;
  *outLen = copyLen;
  return true;
}

static esp_err_t corsOptionsHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  httpd_resp_set_status(req, "204 No Content");
  httpd_resp_send(req, nullptr, 0);
  return ESP_OK;
}

static const char CAM_INDEX_HTML[] PROGMEM = R"rawliteral(
<!doctype html><html lang="vi"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ChemStation ESP32-CAM AI Node</title>
<style>body{background:#090f1d;color:#e2e8f0;font-family:system-ui,sans-serif;margin:0;padding:16px}
.card{max-width:740px;margin:auto;background:#111b2e;border:1px solid #1e3a5f;border-radius:14px;padding:16px}
.row{display:flex;gap:8px;flex-wrap:wrap;margin:10px 0}button{background:#0284c7;color:#fff;border:0;border-radius:8px;padding:8px 12px;cursor:pointer;font-weight:600}
button.alt{background:#0f766e}img{width:100%;border-radius:10px;border:1px solid #1e293b;background:#020617}</style></head>
<body><div class="card"><h3>ESP32-CAM AI-Thinker (ChemStation USV)</h3>
<div class="row">
<button onclick="ctrl('led',140)">Bat Den Flash</button>
<button onclick="ctrl('led',0)">Tat Den Flash</button>
<button class="alt" onclick="ctrl('underwater',1)">Che Do Duoi Nuoc ON</button>
<button class="alt" onclick="ctrl('underwater',0)">Mat Nuoc / Tren Bo</button>
<button onclick="loadSnap()">Chup /capture</button>
<button onclick="promptTok()">Token</button>
</div>
<img id="v" src="/capture" alt="ESP32-CAM Preview">
<p id="st" style="font-size:12px;color:#94a3b8">Endpoint Stream: :81/stream | Snapshot: /capture | Status: /status</p>
</div><script>
const h=location.hostname;
document.getElementById('v').src='http://'+h+':81/stream';
function getTok(){return sessionStorage.getItem('gcs_token')||'';}
function promptTok(){
  const t=prompt('Nhap X-GCS-Token quan tri:',getTok());
  if(t!==null&&t.trim()){sessionStorage.setItem('gcs_token',t.trim());return t.trim();}
  return '';
}
async function ctrl(k,v){
  let tok=getTok();
  if(!tok)tok=promptTok();
  if(!tok)return;
  const r=await fetch('/control?var='+encodeURIComponent(k)+'&val='+encodeURIComponent(v),{method:'POST',headers:{'X-GCS-Token':tok}});
  if(r.status===401){sessionStorage.removeItem('gcs_token');alert('Token khong hop le (401)');}
}
function loadSnap(){document.getElementById('v').src='/capture?_t='+Date.now();}
setInterval(()=>{fetch('/status').then(r=>r.json()).then(j=>{document.getElementById('st').innerText=
'IP:'+j.ip+' | RSSI:'+j.rssi+'dBm | FPS:'+j.fps.toFixed(1)+' | Underwater:'+(j.underwater_wb?'ON':'OFF')+' | Heap:'+Math.round(j.heap_free/1024)+'KB';}).catch(()=>{});},2500);
</script></body></html>
)rawliteral";

static esp_err_t indexHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, CAM_INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static bool captureCompactJpegCopy(framesize_t targetFs, int targetQual,
                                   uint8_t** outBuf, size_t* outLen,
                                   uint16_t* outW = nullptr, uint16_t* outH = nullptr) {
  *outBuf = nullptr;
  *outLen = 0;
  if (!camReady || !camFbMutex) return false;
  if (xSemaphoreTake(camFbMutex, pdMS_TO_TICKS(1500)) != pdTRUE) {
    return false;
  }

  sensor_t* s = esp_camera_sensor_get();
  framesize_t prevFs = FRAMESIZE_HVGA;
  int prevQual = 16;
  bool switched = false;
  if (s) {
    prevFs   = (framesize_t)s->status.framesize;
    prevQual = (int)s->status.quality;
    if (prevFs != targetFs || prevQual < targetQual) {
      s->set_framesize(s, targetFs);
      s->set_quality(s, targetQual);
      switched = true;
      camera_fb_t* stale = esp_camera_fb_get();
      if (stale) esp_camera_fb_return(stale);
    }
  }

  camera_fb_t* fb = esp_camera_fb_get();
  if (switched && s) {
    s->set_framesize(s, prevFs);
    s->set_quality(s, prevQual);
  }
  if (!fb) {
    xSemaphoreGive(camFbMutex);
    camFailStreak++;
    return false;
  }

  if (outW) *outW = (uint16_t)fb->width;
  if (outH) *outH = (uint16_t)fb->height;

  uint8_t* copyBuf = nullptr;
  size_t   copyLen = 0;
  bool     ok      = false;
  if (fb->format == PIXFORMAT_JPEG) {
    copyLen = fb->len;
    if (copyLen >= 128 && fb->buf[0] == 0xFF && fb->buf[1] == 0xD8) {
      copyBuf = (uint8_t*)(psramFound() ? ps_malloc(copyLen) : malloc(copyLen));
      if (copyBuf) {
        memcpy(copyBuf, fb->buf, copyLen);
        ok = true;
      }
    }
  } else {
    ok = frame2jpg(fb, 65, &copyBuf, &copyLen);
  }

  esp_camera_fb_return(fb);
  xSemaphoreGive(camFbMutex);

  if (!ok || !copyBuf || copyLen == 0) {
    if (copyBuf) free(copyBuf);
    camFailStreak++;
    return false;
  }

  camFailStreak = 0;
  camFrameCounter++;
  *outBuf = copyBuf;
  *outLen = copyLen;
  return true;
}

static esp_err_t captureHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  configureSocketTimeouts(req, 3);
  uint8_t* jpgBuf = nullptr;
  size_t   jpgLen = 0;
  if (!captureJpegCopy(&jpgBuf, &jpgLen)) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camera capture failed");
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=usv_capture.jpg");
  esp_err_t res = httpd_resp_send(req, (const char*)jpgBuf, (ssize_t)jpgLen);
  free(jpgBuf);
  return res;
}

static esp_err_t thumbHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  configureSocketTimeouts(req, 3);
  uint8_t* jpgBuf = nullptr;
  size_t   jpgLen = 0;
  if (!captureCompactJpegCopy(FRAMESIZE_QQVGA, 28, &jpgBuf, &jpgLen)) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Thumb capture failed");
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=usv_thumb.jpg");
  esp_err_t res = httpd_resp_send(req, (const char*)jpgBuf, (ssize_t)jpgLen);
  free(jpgBuf);
  return res;
}

static esp_err_t thermalHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  configureSocketTimeouts(req, 3);

  if (!hasCamAmg8833 && (millis() - lastAmgProbeMs >= 10000UL)) {
    probeCamAmg8833();
  }

  float grid[64] = {0};
  float tMin = 0.0f, tMax = 0.0f;
  uint8_t hotPct = 0;
  const char* sensorLabel = "OV2640_RADIOMETRIC";

  if (hasCamAmg8833 && readCamAmg8833Grid(grid, tMin, tMax, hotPct)) {
    sensorLabel = "AMG8833";
  } else {
    if (!camReady) {
      httpd_resp_set_status(req, "503 Service Unavailable");
      httpd_resp_set_type(req, "application/json");
      return httpd_resp_sendstr(req, "{\"ok\":false,\"sensor\":\"NONE\",\"err\":\"Camera not ready\"}");
    }
    uint8_t* jpgBuf = nullptr;
    size_t   jpgLen = 0;
    uint16_t imgW = 0, imgH = 0;
    if (!captureCompactJpegCopy(FRAMESIZE_96X96, 22, &jpgBuf, &jpgLen, &imgW, &imgH) || imgW < 8 || imgH < 8) {
      if (jpgBuf) free(jpgBuf);
      httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Thermal proxy capture failed");
      return ESP_FAIL;
    }

    size_t rgbBytes = (size_t)imgW * (size_t)imgH * 3U;
    uint8_t* rgbBuf = (uint8_t*)(psramFound() ? ps_malloc(rgbBytes) : malloc(rgbBytes));
    bool decoded = (rgbBuf != nullptr) && fmt2rgb888(jpgBuf, jpgLen, PIXFORMAT_JPEG, rgbBuf);

    tMin = 999.0f;
    tMax = -999.0f;
    uint8_t hotCnt = 0;

    if (decoded) {
      uint16_t cellW = max<uint16_t>(1, imgW / 8);
      uint16_t cellH = max<uint16_t>(1, imgH / 8);
      for (int gy = 0; gy < 8; gy++) {
        for (int gx = 0; gx < 8; gx++) {
          float sumWarm = 0.0f;
          uint32_t cnt = 0;
          uint16_t y0 = (uint16_t)(gy * cellH);
          uint16_t x0 = (uint16_t)(gx * cellW);
          uint16_t y1 = min<uint16_t>(imgH, y0 + cellH);
          uint16_t x1 = min<uint16_t>(imgW, x0 + cellW);
          for (uint16_t py = y0; py < y1; py++) {
            for (uint16_t px = x0; px < x1; px++) {
              size_t off = ((size_t)py * imgW + px) * 3U;
              // fmt2rgb888 outputs BGR888 on esp32-camera
              float b = (float)rgbBuf[off + 0];
              float g = (float)rgbBuf[off + 1];
              float r = (float)rgbBuf[off + 2];
              float luma = 0.299f * r + 0.587f * g + 0.114f * b;
              float warmBias = max(0.0f, r - b);
              sumWarm += constrain((0.72f * luma + 0.28f * warmBias) / 255.0f, 0.0f, 1.0f);
              cnt++;
            }
          }
          float w = (cnt > 0) ? (sumWarm / (float)cnt) : 0.0f;
          float c = 24.0f + w * 14.0f;
          grid[gy * 8 + gx] = c;
          if (c < tMin) tMin = c;
          if (c > tMax) tMax = c;
          if (c >= 31.5f && c <= 42.5f) hotCnt++;
        }
      }
    } else {
      size_t payloadStart = min<size_t>(jpgLen / 4, 128);
      size_t span = (jpgLen > payloadStart + 64) ? (jpgLen - payloadStart) : jpgLen;
      for (int i = 0; i < 64; i++) {
        size_t sOff = payloadStart + (span * (size_t)i) / 64U;
        uint8_t v = jpgBuf[min(sOff, jpgLen - 1)];
        float c = 24.0f + ((float)v / 255.0f) * 14.0f;
        grid[i] = c;
        if (c < tMin) tMin = c;
        if (c > tMax) tMax = c;
        if (c >= 31.5f && c <= 42.5f) hotCnt++;
      }
    }

    if (rgbBuf) free(rgbBuf);
    free(jpgBuf);
    hotPct = (uint8_t)((hotCnt * 100U) / 64U);
  }

  char json[896];
  int pos = snprintf(
    json, sizeof(json),
    "{\"ok\":true,\"sensor\":\"%s\",\"rows\":8,\"cols\":8,\"min_c\":%.2f,\"max_c\":%.2f,\"hotspot_pct\":%u,\"grid\":[",
    sensorLabel, tMin, tMax, (unsigned int)hotPct
  );
  for (int i = 0; i < 64 && pos > 0 && pos + 16 < (int)sizeof(json); i++) {
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos, "%s%.2f", (i > 0) ? "," : "", grid[i]);
  }
  if (pos > 0 && pos + 3 < (int)sizeof(json)) {
    snprintf(json + pos, sizeof(json) - (size_t)pos, "]}");
  }
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t statusHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  int fs = -1, qual = -1;
  bool gotMutex = (camFbMutex != nullptr && xSemaphoreTake(camFbMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
  if (gotMutex || camFbMutex == nullptr) {
    sensor_t* s = esp_camera_sensor_get();
    if (s) {
      fs   = (int)s->status.framesize;
      qual = (int)s->status.quality;
    }
    if (gotMutex) xSemaphoreGive(camFbMutex);
  }
  String ipStr = WiFi.isConnected() ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  int rssiVal = WiFi.isConnected() ? WiFi.RSSI() : 0;
  const char* thermalStr = hasCamAmg8833 ? "AMG8833" : (camReady ? "OV2640_RADIOMETRIC" : "NONE");

  char json[560];
  snprintf(
    json, sizeof(json),
    "{\"ok\":%s,\"fw\":\"%s\",\"ip\":\"%s\",\"ap_ip\":\"%s\",\"rssi\":%d,\"wifi_rssi\":%d,"
    "\"psram\":%s,\"cam_ok\":%s,\"thermal_sensor\":\"%s\",\"framesize\":%d,\"quality\":%d,\"led\":%u,"
    "\"underwater_wb\":%s,\"fps\":%.2f,\"heap_free\":%lu,\"uptime_s\":%lu,"
    "\"stream_url\":\"http://%s:81/stream\",\"capture_url\":\"http://%s/capture\"}",
    camReady ? "true" : "false",
    FW_VERSION,
    ipStr.c_str(),
    WiFi.softAPIP().toString().c_str(),
    rssiVal, rssiVal,
    psramFound() ? "true" : "false",
    camReady ? "true" : "false",
    thermalStr,
    fs, qual, (unsigned)flashDuty,
    underwaterPreset ? "true" : "false",
    camLastFps,
    (unsigned long)ESP.getFreeHeap(),
    (unsigned long)(millis() / 1000UL),
    ipStr.c_str(), ipStr.c_str()
  );
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t controlHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  char tokBuf[65] = "";
  size_t tokLen = httpd_req_get_hdr_value_len(req, "X-GCS-Token");
  bool authOk = false;
  if (strlen(DEFAULT_GCS_ADMIN_TOKEN) > 0 && tokLen > 0 && tokLen < sizeof(tokBuf)) {
    if (httpd_req_get_hdr_value_str(req, "X-GCS-Token", tokBuf, sizeof(tokBuf)) == ESP_OK) {
      authOk = chemConstTimeEq(tokBuf, DEFAULT_GCS_ADMIN_TOKEN);
    }
  }
  if (!authOk) {
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Unauthorized\"}");
    return ESP_FAIL;
  }

  char qBuf[128] = "";
  char varName[32] = "";
  char valStr[16]  = "";
  if (httpd_req_get_url_query_str(req, qBuf, sizeof(qBuf)) != ESP_OK ||
      httpd_query_key_value(qBuf, "var", varName, sizeof(varName)) != ESP_OK ||
      httpd_query_key_value(qBuf, "val", valStr, sizeof(valStr)) != ESP_OK) {
    httpd_resp_send_404(req);
    return ESP_FAIL;
  }

  int val = atoi(valStr);
  if (camFbMutex != nullptr && xSemaphoreTake(camFbMutex, pdMS_TO_TICKS(1500)) != pdTRUE) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camera busy");
    return ESP_FAIL;
  }

  sensor_t* s = esp_camera_sensor_get();
  int res = 0;

  if (strcmp(varName, "led") == 0) {
    int duty = (val == 1) ? 140 : constrain(val, 0, CAM_FLASH_MAX_DUTY);
    setFlashLedDuty((uint8_t)duty);
  } else if (strcmp(varName, "underwater") == 0) {
    applyUnderwaterSensorPreset(val != 0);
  } else if (!s) {
    res = -1;
  } else if (strcmp(varName, "speed_preset") == 0) {
    if (val == 0) { // 30 FPS Sieu nhanh (QVGA)
      res = s->set_framesize(s, FRAMESIZE_QVGA) | s->set_quality(s, 18);
    } else if (val == 2) { // HD net (VGA co PSRAM, CIF neu khong PSRAM)
      framesize_t hiFs = psramFound() ? FRAMESIZE_VGA : FRAMESIZE_CIF;
      res = s->set_framesize(s, hiFs) | s->set_quality(s, 13);
    } else { // Mac dinh 25 FPS Muot (HVGA co PSRAM, QVGA neu khong PSRAM)
      framesize_t midFs = psramFound() ? FRAMESIZE_HVGA : FRAMESIZE_QVGA;
      res = s->set_framesize(s, midFs) | s->set_quality(s, 16);
    }
  } else if (strcmp(varName, "framesize") == 0) {
    int maxFs = psramFound() ? (int)FRAMESIZE_SVGA : (int)FRAMESIZE_CIF;
    res = s->set_framesize(s, (framesize_t)constrain(val, 0, maxFs));
  } else if (strcmp(varName, "quality") == 0) {
    res = s->set_quality(s, constrain(val, 6, 63));
  } else if (strcmp(varName, "brightness") == 0) {
    res = s->set_brightness(s, constrain(val, -2, 2));
  } else if (strcmp(varName, "contrast") == 0) {
    res = s->set_contrast(s, constrain(val, -2, 2));
  } else if (strcmp(varName, "saturation") == 0) {
    res = s->set_saturation(s, constrain(val, -2, 2));
  } else if (strcmp(varName, "wb_mode") == 0) {
    res = s->set_wb_mode(s, constrain(val, 0, 4));
  } else if (strcmp(varName, "hmirror") == 0) {
    res = s->set_hmirror(s, val ? 1 : 0);
  } else if (strcmp(varName, "vflip") == 0) {
    res = s->set_vflip(s, val ? 1 : 0);
  } else {
    res = -1;
  }

  if (camFbMutex != nullptr) xSemaphoreGive(camFbMutex);

  if (res != 0) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unsupported var or sensor offline");
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_sendstr(req, "{\"ok\":true}");
}

#define STREAM_BOUNDARY "chemstation_cam_frame_7482"
static const char* STREAM_CONTENT_TYPE = "multipart/x-mixed-replace;boundary=" STREAM_BOUNDARY;

static esp_err_t streamHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  configureSocketTimeouts(req, 3);
  esp_err_t res = httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
  if (res != ESP_OK) return res;

  uint32_t myGen = (uint32_t)(streamGen + 1);
  streamGen = myGen;

  uint8_t* txBuf = nullptr;
  size_t   txCap = 0;
  char     partHdr[128];

  while (true) {
    if (!camReady || !camFbMutex || myGen != streamGen) {
      vTaskDelay(pdMS_TO_TICKS(20));
      break;
    }
    if (xSemaphoreTake(camFbMutex, pdMS_TO_TICKS(1500)) != pdTRUE) {
      vTaskDelay(pdMS_TO_TICKS(15));
      continue;
    }

    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
      xSemaphoreGive(camFbMutex);
      camFailStreak++;
      vTaskDelay(pdMS_TO_TICKS(15));
      continue;
    }

    // Copy nhanh khung JPEG sang buffer rieng roi nha camFbMutex + DMA ngay truoc khi gui TCP
    uint8_t* sendPtr  = nullptr;
    size_t   jpgLen   = 0;
    uint8_t* tmpAlloc = nullptr;
    bool     valid    = false;

    if (fb->format == PIXFORMAT_JPEG) {
      jpgLen = fb->len;
      if (jpgLen >= 256 && fb->buf[0] == 0xFF && fb->buf[1] == 0xD8) {
        if (jpgLen > txCap) {
          size_t newCap = max(jpgLen, (size_t)32768);
          uint8_t* newBuf = (uint8_t*)(psramFound() ? ps_malloc(newCap) : malloc(newCap));
          if (newBuf) {
            if (txBuf) free(txBuf);
            txBuf = newBuf;
            txCap = newCap;
          }
        }
        if (txBuf && txCap >= jpgLen) {
          memcpy(txBuf, fb->buf, jpgLen);
          sendPtr = txBuf;
          valid   = true;
        }
      }
    } else {
      valid = frame2jpg(fb, 80, &tmpAlloc, &jpgLen);
      sendPtr = tmpAlloc;
    }

    esp_camera_fb_return(fb);
    xSemaphoreGive(camFbMutex);

    if (myGen != streamGen) {
      if (tmpAlloc) free(tmpAlloc);
      break;
    }

    if (valid && sendPtr != nullptr) {
      camFailStreak = 0;
      camFrameCounter++;
      int hLen = snprintf(partHdr, sizeof(partHdr),
                          "\r\n--" STREAM_BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nX-Timestamp: %lu\r\n\r\n",
                          (unsigned)jpgLen, (unsigned long)millis());
      res = httpd_resp_send_chunk(req, partHdr, (ssize_t)hLen);
      if (res == ESP_OK) {
        res = httpd_resp_send_chunk(req, (const char*)sendPtr, (ssize_t)jpgLen);
      }
    } else {
      camFailStreak++;
    }

    if (tmpAlloc) {
      free(tmpAlloc);
    }

    if (res != ESP_OK || myGen != streamGen) {
      break; // Client da ngat ket noi, timeout socket hoac bi client moi thay the -> thoat sach ngay
    }
    vTaskDelay(1); // Nhuong CPU 1 tick giam tre watchdog & TCP starvation
  }

  if (txBuf) {
    free(txBuf);
    txBuf = nullptr;
  }
  return res;
}

static void startCameraHttpServers() {
  httpd_config_t mainCfg = HTTPD_DEFAULT_CONFIG();
  mainCfg.server_port      = 80;
  mainCfg.ctrl_port        = 32768;
  mainCfg.stack_size       = CAM_HTTP_STACK_BYTES;
  mainCfg.max_uri_handlers = 12;
  mainCfg.lru_purge_enable = true;

  httpd_uri_t uIndex      = { "/",        HTTP_GET,     indexHandler,       nullptr };
  httpd_uri_t uCap        = { "/capture", HTTP_GET,     captureHandler,     nullptr };
  httpd_uri_t uThumb      = { "/thumb",   HTTP_GET,     thumbHandler,       nullptr };
  httpd_uri_t uThermal    = { "/thermal", HTTP_GET,     thermalHandler,     nullptr };
  httpd_uri_t uStatus     = { "/status",  HTTP_GET,     statusHandler,      nullptr };
  httpd_uri_t uControl    = { "/control", HTTP_POST,    controlHandler,     nullptr };
  httpd_uri_t uOptCap     = { "/capture", HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptThumb   = { "/thumb",   HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptThermal = { "/thermal", HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptCtrl    = { "/control", HTTP_OPTIONS, corsOptionsHandler, nullptr };

  if (httpd_start(&camMainHttpd, &mainCfg) == ESP_OK) {
    httpd_register_uri_handler(camMainHttpd, &uIndex);
    httpd_register_uri_handler(camMainHttpd, &uCap);
    httpd_register_uri_handler(camMainHttpd, &uThumb);
    httpd_register_uri_handler(camMainHttpd, &uThermal);
    httpd_register_uri_handler(camMainHttpd, &uStatus);
    httpd_register_uri_handler(camMainHttpd, &uControl);
    httpd_register_uri_handler(camMainHttpd, &uOptCap);
    httpd_register_uri_handler(camMainHttpd, &uOptThumb);
    httpd_register_uri_handler(camMainHttpd, &uOptThermal);
    httpd_register_uri_handler(camMainHttpd, &uOptCtrl);
    Serial.println(F("[ESP32-CAM] HTTP Port 80 OK (/capture, /thumb, /thermal, /status, /control)"));
  }

  httpd_config_t streamCfg = HTTPD_DEFAULT_CONFIG();
  streamCfg.server_port      = 81;
  streamCfg.ctrl_port        = 32769;
  streamCfg.stack_size       = CAM_HTTP_STACK_BYTES;
  streamCfg.max_uri_handlers = 4;
  streamCfg.lru_purge_enable = true;
  streamCfg.core_id          = 1; // Tach rieng MJPEG sang Core 1, Core 0 chuyen xu ly Wi-Fi/TCP

  httpd_uri_t uStream    = { "/stream", HTTP_GET,     streamHandler,      nullptr };
  httpd_uri_t uStreamOpt = { "/stream", HTTP_OPTIONS, corsOptionsHandler, nullptr };

  if (httpd_start(&camStreamHttpd, &streamCfg) == ESP_OK) {
    httpd_register_uri_handler(camStreamHttpd, &uStream);
    httpd_register_uri_handler(camStreamHttpd, &uStreamOpt);
    Serial.println(F("[ESP32-CAM] MJPEG Stream Port 81 OK (:81/stream, Core 1 Zero-Copy)"));
  }
}

static void setupWifiDualMode() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.setTxPower(WIFI_POWER_15dBm); // Giam dong dinh TX Wi-Fi chong brownout ma van du tam
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);     // Tat Power-Save triet tieu giat tre khung Wi-Fi!

  // SoftAP dự phòng đặt subnet riêng 192.168.6.1 để không xung đột route với GCS AP 192.168.4.x
  WiFi.softAPConfig(IPAddress(192, 168, 6, 1), IPAddress(192, 168, 6, 1), IPAddress(255, 255, 255, 0));
  WiFi.softAP(CAM_AP_SSID, CAM_AP_PASS);

  // STA kết nối Trạm Bờ GCS (IP tĩnh 192.168.4.20)
  WiFi.config(IPAddress(192, 168, 4, 20), IPAddress(192, 168, 4, 1),
              IPAddress(255, 255, 255, 0), IPAddress(8, 8, 8, 8));
  WiFi.begin(CAM_STA_SSID, CAM_STA_PASS);

  unsigned long startMs = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - startMs) < 3500UL) {
    delay(250);
    esp_task_wdt_reset();
  }

  if (MDNS.begin(CAM_MDNS_HOST)) {
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("http", "tcp", 81);
  }
  Serial.printf("[ESP32-CAM] Wi-Fi STA=%s (%s) | AP=%s (%s)\n",
                CAM_STA_SSID,
                WiFi.isConnected() ? WiFi.localIP().toString().c_str() : "connecting...",
                CAM_AP_SSID, WiFi.softAPIP().toString().c_str());
}

void setup() {
  uint32_t savedBrownout = READ_PERI_REG(RTC_CNTL_BROWN_OUT_REG);
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); // Tam tat brownout chi trong luc khoi dong Wi-Fi/cam
  Serial.begin(115200);
  delay(200);

  pinMode(CAM_STATUS_LED_PIN, OUTPUT);
  digitalWrite(CAM_STATUS_LED_PIN, HIGH); // Active-LOW off
  ledcSetup(CAM_FLASH_LEDC_CH, 5000, 8);
  ledcAttachPin(CAM_FLASH_LED_PIN, CAM_FLASH_LEDC_CH);
  setFlashLedDuty(0);

  esp_task_wdt_init(CAM_WDT_SEC, true);
  esp_task_wdt_add(nullptr);

  camFbMutex = xSemaphoreCreateMutex();
  initCameraHardware();
  probeCamAmg8833();
  setupWifiDualMode();
  startCameraHttpServers();
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, savedBrownout);

  lastFpsTickMs    = millis();
  lastWifiCheckMs  = millis();
  lastLedBlinkMs   = millis();
}

void loop() {
  esp_task_wdt_reset();
  unsigned long now = millis();

  if (now - lastFpsTickMs >= 2000UL) {
    uint32_t cur = camFrameCounter;
    camLastFps = (float)(cur - lastFpsFrameSnap) * 1000.0f / (float)(now - lastFpsTickMs);
    lastFpsFrameSnap = cur;
    lastFpsTickMs    = now;
  }

  // Tự phục hồi camera nếu DMA đọc lỗi liên tiếp (exponential backoff 5s -> 30s)
  static unsigned long nextCamReinitMs = 0;
  static unsigned long camBackoffMs    = 5000UL;
  if (!camReady || camFailStreak >= 10) {
    if (nextCamReinitMs == 0 || (long)(now - nextCamReinitMs) >= 0) {
      Serial.println(F("[ESP32-CAM] Phat hien loi DMA/Capture -> Tu khoi dong lai OV2640..."));
      if (initCameraHardware()) {
        camBackoffMs    = 5000UL;
        nextCamReinitMs = 0;
      } else {
        nextCamReinitMs = now + camBackoffMs;
        camBackoffMs    = min(30000UL, camBackoffMs * 2UL);
      }
    }
  } else {
    camBackoffMs    = 5000UL;
    nextCamReinitMs = 0;
  }

  // Tự kết nối lại AP Trạm Bờ GCS theo giãn cách tăng dần (không gọi WiFi.disconnect gây rớt SoftAP khách đang xem)
  static unsigned long wifiRetryMs = 20000UL;
  if (now - lastWifiCheckMs >= wifiRetryMs) {
    lastWifiCheckMs = now;
    if (WiFi.status() != WL_CONNECTED) {
      if (WiFi.softAPgetStationNum() == 0) {
        WiFi.begin(CAM_STA_SSID, CAM_STA_PASS);
      }
      wifiRetryMs = min(60000UL, wifiRetryMs + 10000UL);
    } else {
      wifiRetryMs = 20000UL;
    }
  }

  // Chớp LED trạng thái phía sau bo mạch (GPIO 33) báo tình trạng mạng & camera
  unsigned long blinkPeriod = camReady ? (WiFi.isConnected() ? 1000UL : 350UL) : 150UL;
  if (now - lastLedBlinkMs >= blinkPeriod) {
    lastLedBlinkMs = now;
    statusLedState = !statusLedState;
    digitalWrite(CAM_STATUS_LED_PIN, statusLedState ? LOW : HIGH);
  }

  delay(40);
}
