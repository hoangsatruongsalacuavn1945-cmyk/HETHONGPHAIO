#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <esp_camera.h>
#include <img_converters.h>
#include <esp_http_server.h>
#include <esp_timer.h>
#include <esp_task_wdt.h>
#include <lwip/sockets.h>
#include <soc/soc.h>
#include <soc/rtc_cntl_reg.h>
#include "usv_common.h"
#include "person_ai_tinyml.h"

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
#define CAM_FLASH_MAX_DUTY    155   // Giới hạn ~60% tránh sụt áp 5V gây Brownout Reset
#define CAM_HTTP_STACK_BYTES  8192
#define CAM_WDT_SEC           15

// Cấu hình lưu NVS linh hoạt (Wi-Fi STA, Server Push /api/cam_upload) + SoftAP dự phòng 192.168.6.1
static const char* CAM_DEFAULT_STA_SSID = "ChemStation-AI-GCS";
static const char* CAM_AP_SSID          = "ChemStation-CAM-AI";
static const char* CAM_AP_PASS          = DEFAULT_AP_WIFI_PASS;
static const char* CAM_MDNS_HOST        = "usv-cam";

static Preferences       camPrefs;
static char              camStaSsid[40]    = "ChemStation-AI-GCS";
static char              camStaPass[64]    = DEFAULT_AP_WIFI_PASS;
static char              camSrvUrl[180]    = "";
static char              camApiKey[64]     = DEFAULT_GCS_ADMIN_TOKEN;
static uint32_t          camUploadOkCnt    = 0;
static uint32_t          camUploadFailCnt  = 0;
static int               camUploadLastHttp = 0;
static int               camActiveXclkMhz  = 16;
static framesize_t       camAllocMaxFs     = FRAMESIZE_CIF;

static SemaphoreHandle_t camFbMutex = nullptr;
static httpd_handle_t    camMainHttpd   = nullptr;
static httpd_handle_t    camStreamHttpd = nullptr;

static bool              camReady          = false;
static bool              underwaterPreset  = false;
static uint8_t           flashDuty         = 0;
static volatile uint32_t camFrameCounter   = 0;
static volatile uint32_t camFailStreak     = 0;
static volatile uint32_t streamGen         = 0;
static volatile int      activeMjpegClients = 0;
static float             camLastFps        = 0.0f;
static uint32_t          lastFpsTickMs     = 0;
static uint32_t          lastFpsFrameSnap  = 0;
static unsigned long     lastWifiCheckMs   = 0;
static unsigned long     lastLedBlinkMs    = 0;
static bool              statusLedState    = false;

static TwoWire           thermalWire       = TwoWire(1);
static bool              thermalWireInit   = false;
static bool              hasCamAmg8833     = false;
static uint8_t           camAmgAddr        = 0;
static unsigned long     lastAmgProbeMs    = 0;

// ---- Edge Vision AI & Live BGR565 TFT State ----
static portMUX_TYPE      camAiMux          = portMUX_INITIALIZER_UNLOCKED;
static uint8_t           camAiAlgaePct     = 0;
static uint8_t           camAiMudPct       = 0;
static uint8_t           camAiOilPct       = 0;
static uint8_t           camAiDebrisPct    = 0;
static uint8_t           camAiBrightPct    = 0;
static uint8_t           camAiClass        = CAM_AI_CLEAR;
static bool              camAiAnomaly      = false;
static uint8_t           camAiPersonPct    = 0;
static bool              camAiPersonDet    = false;
#ifdef PERSON_DEFAULT_THRESH_PCT
static uint8_t           camAiPersonThresh = PERSON_DEFAULT_THRESH_PCT;
#else
static uint8_t           camAiPersonThresh = 58;
#endif
static uint8_t           camAiPersonStreak = 0;
static uint8_t           camAiPersonBox[4] = {0, 0, 0, 0};
static uint16_t          camAiInferMs      = 0;
static bool              autoFlashEnabled  = true;
static unsigned long     lastCamAiMs       = 0;
static unsigned long     lastAutoFlashMs   = 0;
static volatile bool     reqAiImmediateUp  = false;
static volatile bool     reqWifiReconnect  = false;
static volatile bool     reqSaveCamCfg     = false;
static SemaphoreHandle_t camAiBufMutex     = nullptr;
static SemaphoreHandle_t camThermalMutex   = nullptr;
static SemaphoreHandle_t camCfgMutex       = nullptr;
static uint8_t*          s_camRgbBuf       = nullptr;
static size_t            s_camRgbCap       = 0;
static uint8_t*          s_camTftPkt       = nullptr;
static size_t            s_camTftPktCap    = 0;

static uint8_t* acquireCamRgbBuf(size_t needBytes) {
  if (needBytes == 0) return nullptr;
  if (s_camRgbBuf && s_camRgbCap >= needBytes) return s_camRgbBuf;
  uint8_t* nb = (uint8_t*)(psramFound() ? ps_malloc(needBytes) : malloc(needBytes));
  if (!nb) return nullptr;
  if (s_camRgbBuf) free(s_camRgbBuf);
  s_camRgbBuf = nb;
  s_camRgbCap = needBytes;
  return s_camRgbBuf;
}

static uint8_t* acquireCamTftPktBuf(size_t needBytes) {
  if (needBytes == 0) return nullptr;
  if (s_camTftPkt && s_camTftPktCap >= needBytes) return s_camTftPkt;
  uint8_t* nb = (uint8_t*)(psramFound() ? ps_malloc(needBytes) : malloc(needBytes));
  if (!nb) return nullptr;
  if (s_camTftPkt) free(s_camTftPkt);
  s_camTftPkt    = nb;
  s_camTftPktCap = needBytes;
  return s_camTftPkt;
}

static bool probeCamAmg8833Locked() {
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

static bool probeCamAmg8833() {
  bool locked = (camThermalMutex != nullptr && xSemaphoreTake(camThermalMutex, pdMS_TO_TICKS(100)) == pdTRUE);
  if (camThermalMutex != nullptr && !locked) return false;
  bool ok = probeCamAmg8833Locked();
  if (locked) xSemaphoreGive(camThermalMutex);
  return ok;
}

static bool readCamAmg8833GridLocked(float grid[64], float &outMin, float &outMax, uint8_t &outHotPct) {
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

static bool readCamAmg8833Grid(float grid[64], float &outMin, float &outMax, uint8_t &outHotPct) {
  bool locked = (camThermalMutex != nullptr && xSemaphoreTake(camThermalMutex, pdMS_TO_TICKS(100)) == pdTRUE);
  if (camThermalMutex != nullptr && !locked) return false;
  bool ok = readCamAmg8833GridLocked(grid, outMin, outMax, outHotPct);
  if (locked) xSemaphoreGive(camThermalMutex);
  return ok;
}

static void loadCamConfig() {
  camPrefs.begin("usv_cam", false);
  String s = camPrefs.getString("sta_ssid", CAM_DEFAULT_STA_SSID);
  String p = camPrefs.getString("sta_pass", DEFAULT_AP_WIFI_PASS);
  String u = camPrefs.getString("srv_url", "");
  String k = camPrefs.getString("api_key", DEFAULT_GCS_ADMIN_TOKEN);
#ifdef PERSON_DEFAULT_THRESH_PCT
  uint8_t defTh = (uint8_t)PERSON_DEFAULT_THRESH_PCT;
#else
  uint8_t defTh = 58;
#endif
  uint8_t pTh = camPrefs.getUChar("p_thresh", defTh);
  copyStringSafe(camStaSsid, sizeof(camStaSsid), s.c_str());
  copyStringSafe(camStaPass, sizeof(camStaPass), p.c_str());
  copyStringSafe(camSrvUrl,  sizeof(camSrvUrl),  u.c_str());
  copyStringSafe(camApiKey,  sizeof(camApiKey),  k.c_str());
  portENTER_CRITICAL(&camAiMux);
  camAiPersonThresh = (uint8_t)constrain((int)pTh, 30, 95);
  portEXIT_CRITICAL(&camAiMux);
}

static void saveCamConfig() {
  char sLocal[40], pLocal[64], uLocal[180], kLocal[64];
  bool locked = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) == pdTRUE);
  if (!locked) return;
  copyStringSafe(sLocal, sizeof(sLocal), camStaSsid);
  copyStringSafe(pLocal, sizeof(pLocal), camStaPass);
  copyStringSafe(uLocal, sizeof(uLocal), camSrvUrl);
  copyStringSafe(kLocal, sizeof(kLocal), camApiKey);
  xSemaphoreGive(camCfgMutex);
  portENTER_CRITICAL(&camAiMux);
  uint8_t thLocal = camAiPersonThresh;
  portEXIT_CRITICAL(&camAiMux);
  camPrefs.putString("sta_ssid", sLocal);
  camPrefs.putString("sta_pass", pLocal);
  camPrefs.putString("srv_url",  uLocal);
  camPrefs.putString("api_key",  kLocal);
  camPrefs.putUChar("p_thresh",  thLocal);
}

static void setFlashLedDuty(uint8_t duty) {
  uint8_t target = min<uint8_t>(duty, CAM_FLASH_MAX_DUTY);
  portENTER_CRITICAL(&camAiMux);
  uint8_t cur = flashDuty;
  portEXIT_CRITICAL(&camAiMux);
  while (cur != target) {
    if (cur < target) {
      cur = (uint8_t)min<int>((int)target, (int)cur + 15);
    } else {
      cur = (uint8_t)max<int>((int)target, (int)cur - 15);
    }
    portENTER_CRITICAL(&camAiMux);
    flashDuty = cur;
    portEXIT_CRITICAL(&camAiMux);
    ledcWrite(CAM_FLASH_LEDC_CH, cur);
    delay(2);
  }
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
  config.xclk_freq_hz = 16000000; // 16MHz ổn định chống FB-OVF & giảm nhiệt ngoài trời
  config.pixel_format = PIXFORMAT_JPEG;
  camActiveXclkMhz    = 16;

  bool hasPsram = psramFound();
  if (hasPsram) {
    config.frame_size   = FRAMESIZE_VGA;
    config.jpeg_quality = 16;
    config.fb_count     = 2;              // Dual buffer ổn định DMA, tránh tràn SRAM/PSRAM
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;
  } else {
    config.frame_size   = FRAMESIZE_CIF;
    config.jpeg_quality = 18;
    config.fb_count     = 1;
    config.fb_location  = CAMERA_FB_IN_DRAM;
    config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[ESP32-CAM] esp_camera_init(16MHz) failed 0x%x -> Thu lai 12MHz/10MHz...\n", (unsigned)err);
    esp_camera_deinit();
    powerCycleCameraSensor();
    config.xclk_freq_hz = 12000000;
    camActiveXclkMhz    = 12;
    config.frame_size   = hasPsram ? FRAMESIZE_HVGA : FRAMESIZE_QVGA;
    config.jpeg_quality = 18;
    config.fb_count     = 1;
    config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
    err = esp_camera_init(&config);
    if (err != ESP_OK) {
      esp_camera_deinit();
      powerCycleCameraSensor();
      config.xclk_freq_hz = 10000000;
      camActiveXclkMhz    = 10;
      err = esp_camera_init(&config);
    }
  }
  camAllocMaxFs = config.frame_size;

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

static void setFlashLedDuty(uint8_t duty);

// Edge Vision AI don luong tren anh BGR888 (fmt2rgb888) + chuyen doi BGR565 (108x72) cho man hinh TFT
static void runEdgeVisionAiOnRgb888(const uint8_t* rgb, uint16_t srcW, uint16_t srcH,
                                    uint16_t* outBgr565, uint16_t dstW, uint16_t dstH) {
  if (!rgb || srcW < 8 || srcH < 8) return;

  uint32_t totalSamples = 0;
  uint32_t algaeCnt = 0, mudCnt = 0, oilCnt = 0, debrisCnt = 0;
  uint64_t lumaSum = 0;

  // Bo qua 20% hang tren cung (vung bau troi/chan troi) khi khong o che do duoi nuoc
  uint16_t yStart = underwaterPreset ? 0 : (uint16_t)((srcH / 5U) & ~1U);

  // Quet anh buoc 2px de tinh dac trung quang hoc mat nuoc (< 2ms tren ESP32 240MHz)
  // Luu y: fmt2rgb888() cua esp32-camera xuat thu tu kenh BGR888 (idx+0=B, idx+1=G, idx+2=R)
  for (uint16_t y = yStart; y < srcH; y += 2) {
    uint16_t yPrev = (y >= yStart + 2U) ? (y - 2U) : y;
    for (uint16_t x = 0; x < srcW; x += 2) {
      size_t idx = ((size_t)y * srcW + x) * 3U;
      uint8_t b = rgb[idx];
      uint8_t g = rgb[idx + 1];
      uint8_t r = rgb[idx + 2];
      uint16_t luma = (uint16_t)((r * 30U + g * 59U + b * 11U) / 100U);
      lumaSum += luma;
      totalSamples++;

      // Sac do bat bien do sang (illumination-invariant chromaticity)
      int g_ex = 2 * (int)g - (int)r - (int)b;
      int rb   = (int)r - (int)b;
      if (g_ex > 24 && (int)g > (int)r + 10 && (int)g > (int)b + 10 && g > 50U) {
        algaeCnt++;
      } else if (rb > 28 && (int)r > (int)g && (int)g > (int)b + 12 && r > 75U && g > 50U && g_ex <= 24) {
        mudCnt++;
      }
      uint8_t maxC = max(r, max(g, b));
      uint8_t minC = min(r, min(g, b));
      uint8_t sat  = maxC - minC;
      bool iridescent = (sat > 55U && ((r > 130 && b > 120 && g < r) || (g > 135 && b > 135 && r < 110)));
      if (iridescent || (luma > 228U && sat < 28U)) {
        oilCnt++;
      }
      if (x >= 2 && y >= yStart + 2U) {
        size_t idxLeft = ((size_t)y * srcW + (x - 2)) * 3U;
        size_t idxUp   = ((size_t)yPrev * srcW + x) * 3U;
        uint16_t lL = (uint16_t)((rgb[idxLeft + 2] * 30U + rgb[idxLeft + 1] * 59U + rgb[idxLeft] * 11U) / 100U);
        uint16_t lU = (uint16_t)((rgb[idxUp + 2] * 30U + rgb[idxUp + 1] * 59U + rgb[idxUp] * 11U) / 100U);
        if (abs((int)luma - (int)lL) > 48 || abs((int)luma - (int)lU) > 48) {
          debrisCnt++;
        }
      }
    }
  }

  if (totalSamples > 0) {
    float rawAlgae  = (float)((algaeCnt  * 100UL) / totalSamples);
    float rawMud    = (float)((mudCnt    * 100UL) / totalSamples);
    float rawOil    = (float)((oilCnt    * 100UL) / totalSamples);
    float rawDebris = (float)((debrisCnt * 100UL) / totalSamples);
    float rawBright = (float)((lumaSum * 100ULL) / (totalSamples * 255ULL));

    // Bo loc EMA (alpha = 0.35) giam nhay nhot chi so AI giua cac khung hinh
    static bool  aiEmaInit = false;
    static float emaAlgae  = 0.0f;
    static float emaMud    = 0.0f;
    static float emaOil    = 0.0f;
    static float emaDebris = 0.0f;
    static float emaBright = 0.0f;
    const float alpha = 0.35f;
    if (!aiEmaInit) {
      emaAlgae  = rawAlgae;
      emaMud    = rawMud;
      emaOil    = rawOil;
      emaDebris = rawDebris;
      emaBright = rawBright;
      aiEmaInit = true;
    } else {
      emaAlgae  = alpha * rawAlgae  + (1.0f - alpha) * emaAlgae;
      emaMud    = alpha * rawMud    + (1.0f - alpha) * emaMud;
      emaOil    = alpha * rawOil    + (1.0f - alpha) * emaOil;
      emaDebris = alpha * rawDebris + (1.0f - alpha) * emaDebris;
      emaBright = alpha * rawBright + (1.0f - alpha) * emaBright;
    }

    uint8_t newAlgae  = (uint8_t)constrain((int)lroundf(emaAlgae),  0, 100);
    uint8_t newMud    = (uint8_t)constrain((int)lroundf(emaMud),    0, 100);
    uint8_t newOil    = (uint8_t)constrain((int)lroundf(emaOil),    0, 100);
    uint8_t newDebris = (uint8_t)constrain((int)lroundf(emaDebris), 0, 100);
    uint8_t newBright = (uint8_t)constrain((int)lroundf(emaBright), 0, 100);

    // Chay suy luan TinyPersonNet-INT8 nhan dien nguoi / nan nhan tren mat nuoc (<20ms)
    TinyPersonResult tinyRes = {};
    uint8_t curThresh = 58;
    portENTER_CRITICAL(&camAiMux);
    curThresh = camAiPersonThresh;
    portEXIT_CRITICAL(&camAiMux);
    tinymlInferPersonFromBgr888(rgb, srcW, srcH, tinyRes, curThresh);
    int fusedPerson = (int)tinyRes.probPct;
    if (hasCamAmg8833 && fusedPerson >= 35) {
      float thGrid[64];
      float thMin = 0.0f, thMax = 0.0f;
      uint8_t thHot = 0;
      if (readCamAmg8833Grid(thGrid, thMin, thMax, thHot) && thMax >= 31.5f && thMax <= 42.0f) {
        fusedPerson = min(100, fusedPerson + 12);
      }
    }
    static bool  personEmaInit = false;
    static float emaPerson     = 0.0f;
    if (!personEmaInit) {
      emaPerson     = (float)fusedPerson;
      personEmaInit = true;
    } else {
      emaPerson = 0.45f * (float)fusedPerson + 0.55f * emaPerson;
    }
    uint8_t newPersonPct = (uint8_t)constrain((int)lroundf(emaPerson), 0, 100);
    if (newPersonPct >= curThresh) {
      if (camAiPersonStreak < 250U) camAiPersonStreak++;
    } else {
      camAiPersonStreak = 0;
    }
    bool newPersonDet = (camAiPersonStreak >= 2U);
    tinyRes.detected  = newPersonDet;

    uint8_t newClass;
    if (newPersonDet) {
      newClass = CAM_AI_PERSON;
    } else if (newBright < 18U) {
      newClass = CAM_AI_LOW_LIGHT;
    } else if (newOil >= 22U || newDebris >= 30U) {
      newClass = CAM_AI_OIL_DEBRIS;
    } else if (newAlgae >= 20U) {
      newClass = CAM_AI_ALGAE;
    } else if (newMud >= 25U) {
      newClass = CAM_AI_MUD;
    } else {
      newClass = CAM_AI_CLEAR;
    }
    bool newAnomaly = newPersonDet || (newAlgae >= 35U || newOil >= 25U || newDebris >= 35U || newMud >= 40U);
    unsigned long nowMs = millis();

    uint8_t curFlashSnap = 0;
    portENTER_CRITICAL(&camAiMux);
    camAiAlgaePct     = newAlgae;
    camAiMudPct       = newMud;
    camAiOilPct       = newOil;
    camAiDebrisPct    = newDebris;
    camAiBrightPct    = newBright;
    camAiClass        = newClass;
    camAiAnomaly      = newAnomaly;
    camAiPersonPct    = newPersonPct;
    camAiPersonDet    = newPersonDet;
    camAiPersonBox[0] = tinyRes.boxX;
    camAiPersonBox[1] = tinyRes.boxY;
    camAiPersonBox[2] = tinyRes.boxW;
    camAiPersonBox[3] = tinyRes.boxH;
    camAiInferMs      = tinyRes.inferMs;
    lastCamAiMs       = nowMs;
    curFlashSnap      = flashDuty;
    portEXIT_CRITICAL(&camAiMux);

    // Auto-Flash chieu sang thong minh khi troi toi/duoi nuoc sau (<20% -> mo Flash, >60% -> tat)
    if (autoFlashEnabled && (nowMs - lastAutoFlashMs >= 1800UL)) {
      lastAutoFlashMs = nowMs;
      if (newBright < 20U && curFlashSnap < 110U) {
        setFlashLedDuty(125);
      } else if (newBright > 60U && curFlashSnap > 0U) {
        setFlashLedDuty(0);
      }
    }
  }

  if (outBgr565 && dstW > 0 && dstH > 0) {
    for (uint16_t dy = 0; dy < dstH; dy++) {
      uint16_t sy = (uint16_t)(((uint32_t)dy * srcH) / dstH);
      for (uint16_t dx = 0; dx < dstW; dx++) {
        uint16_t sx = (uint16_t)(((uint32_t)dx * srcW) / dstW);
        size_t sIdx = ((size_t)sy * srcW + sx) * 3U;
        uint8_t b = rgb[sIdx];
        uint8_t g = rgb[sIdx + 1];
        uint8_t r = rgb[sIdx + 2];
        // Pre-packed BGR565 khop truc tiep TFT ILI9342 (BGR=1) tren Tram Bo GCS!
        outBgr565[(size_t)dy * dstW + dx] = (uint16_t)(((b & 0xF8U) << 8) | ((g & 0xFCU) << 3) | (r >> 3));
      }
    }
    bool drawPerson = false;
    uint8_t bX = 0, bY = 0, bW = 0, bH = 0, pPct = 0;
    portENTER_CRITICAL(&camAiMux);
    drawPerson = camAiPersonDet;
    bX = camAiPersonBox[0];
    bY = camAiPersonBox[1];
    bW = camAiPersonBox[2];
    bH = camAiPersonBox[3];
    pPct = camAiPersonPct;
    portEXIT_CRITICAL(&camAiMux);
    if (drawPerson) {
      TinyPersonResult boxRes = {pPct, true, bX, bY, bW, bH, 0};
      tinymlDrawPersonBoxBgr565(outBgr565, dstW, dstH, boxRes);
    }
  }
}

static bool parseJpegSofDimensions(const uint8_t* jpg, size_t len, uint16_t &outW, uint16_t &outH) {
  if (!jpg || len < 12 || jpg[0] != 0xFF || jpg[1] != 0xD8) return false;
  size_t pos = 2;
  while (pos + 4 < len) {
    if (jpg[pos] != 0xFF) { pos++; continue; }
    while (pos < len && jpg[pos] == 0xFF) pos++;
    if (pos >= len) break;
    uint8_t marker = jpg[pos++];
    if (marker == 0xD8 || marker == 0xD9 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
    if (pos + 2 > len) break;
    uint16_t segLen = (uint16_t)((jpg[pos] << 8) | jpg[pos + 1]);
    if (segLen < 2 || pos + segLen > len) break;
    if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2 || marker == 0xC3) {
      if (segLen >= 7) {
        outH = (uint16_t)((jpg[pos + 3] << 8) | jpg[pos + 4]);
        outW = (uint16_t)((jpg[pos + 5] << 8) | jpg[pos + 6]);
        return (outW >= 8 && outH >= 8);
      }
      return false;
    }
    pos += segLen;
  }
  return false;
}

static bool refreshAiFromJpegBuf(const uint8_t* jpgBuf, size_t jpgLen, uint16_t imgW, uint16_t imgH) {
  uint16_t sofW = 0, sofH = 0;
  if (!jpgBuf || jpgLen < 128 || !parseJpegSofDimensions(jpgBuf, jpgLen, sofW, sofH)) return false;
  if (sofW > 320 || sofH > 240 || ((uint32_t)sofW * (uint32_t)sofH > 320UL * 240UL)) return false;
  imgW = sofW;
  imgH = sofH;
  if (!camAiBufMutex || xSemaphoreTake(camAiBufMutex, pdMS_TO_TICKS(120)) != pdTRUE) {
    return false;
  }
  size_t rgbBytes = (size_t)imgW * (size_t)imgH * 3U;
  uint8_t* rgbBuf = acquireCamRgbBuf(rgbBytes);
  bool ok = (rgbBuf != nullptr) && fmt2rgb888(jpgBuf, jpgLen, PIXFORMAT_JPEG, rgbBuf);
  if (ok) {
    runEdgeVisionAiOnRgb888(rgbBuf, imgW, imgH, nullptr, 0, 0);
  }
  xSemaphoreGive(camAiBufMutex);
  return ok;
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
<button class="alt" onclick="ctrl('auto_flash',1)">Auto Flash AI</button>
<button class="alt" onclick="ctrl('underwater',1)">Che Do Duoi Nuoc ON</button>
<button class="alt" onclick="ctrl('underwater',0)">Mat Nuoc / Tren Bo</button>
<button onclick="ctrl('ai_snap',1)">AI Chup &amp; Day Cloud</button>
<button onclick="loadSnap()">Chup /capture</button>
<button onclick="promptTok()">Token</button>
</div>
<div class="row" style="align-items:center">
<span style="font-size:12px;color:#fbbf24;font-weight:700">Nguong SAR Nguoi:</span>
<button class="alt" onclick="ctrl('person_thresh',45)">45%</button>
<button class="alt" onclick="ctrl('person_thresh',58)">58%</button>
<button class="alt" onclick="ctrl('person_thresh',70)">70%</button>
<button class="alt" onclick="ctrl('person_thresh',80)">80%</button>
</div>
<img id="v" src="/capture" alt="ESP32-CAM Preview">
<p id="st" style="font-size:12px;color:#94a3b8">Endpoint Stream: :81/stream | TFT: /tft565 | Edge AI: /ai</p>
<p id="aiSt" style="font-size:12px;color:#38bdf8;font-weight:700">Edge AI: Dang phan tich...</p>
<div style="margin-top:12px;padding-top:10px;border-top:1px solid #1e3a5f">
<div style="font-size:12px;font-weight:700;color:#38bdf8;margin-bottom:6px">Cau hinh Wi-Fi &amp; May chu tu day anh (/api/cam_upload)</div>
<div class="row">
<input id="wSsid" placeholder="Ten Wi-Fi STA" style="flex:1;min-width:130px;padding:7px;border-radius:6px;border:1px solid #334155;background:#020617;color:#fff">
<input id="wPass" type="password" placeholder="Mat khau Wi-Fi" style="flex:1;min-width:130px;padding:7px;border-radius:6px;border:1px solid #334155;background:#020617;color:#fff">
<input id="wSrv" placeholder="http://IP_MAY_CHU:8080/api/cam_upload" style="flex:2;min-width:220px;padding:7px;border-radius:6px;border:1px solid #334155;background:#020617;color:#fff">
<button onclick="saveWifiSrv()">Luu &amp; Ket Noi</button>
</div></div>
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
async function saveWifiSrv(){
  let tok=getTok();if(!tok)tok=promptTok();if(!tok)return;
  const body=new URLSearchParams({
    ssid:document.getElementById('wSsid').value.trim(),
    pass:document.getElementById('wPass').value,
    srv_url:document.getElementById('wSrv').value.trim(),
    api_key:tok
  }).toString();
  const r=await fetch('/wifi',{method:'POST',headers:{'X-GCS-Token':tok,'Content-Type':'application/x-www-form-urlencoded'},body});
  const j=await r.json().catch(()=>({}));
  alert(r.ok?'Da luu NVS! Camera dang ket noi lai Wi-Fi & Server.':'Loi: '+(j.err||r.status));
}
function loadSnap(){document.getElementById('v').src='/capture?_t='+Date.now();}
setInterval(()=>{fetch('/status').then(r=>r.json()).then(j=>{
  document.getElementById('st').innerText='IP:'+j.ip+' | STA:'+j.sta_ssid+' ('+j.rssi+'dBm) | FPS:'+j.fps.toFixed(1)+' | Up:'+j.upload_ok+'/'+j.upload_fail+' | Heap:'+Math.round(j.heap_free/1024)+'KB | '+j.model_ver;
  const sar=j.person_detected?' | [SAR: NGUOI! '+j.person_pct+'%]':' | Nguoi:'+j.person_pct+'% (N='+j.person_thresh+'%)';
  const aiEl=document.getElementById('aiSt');
  aiEl.innerText='Edge AI: '+(j.ai_label||'--')+sar+' ('+j.infer_ms+'ms) | Tao:'+j.algae_pct+'% | Bun:'+j.mud_pct+'% | Dau:'+j.oil_pct+'% | Rac:'+j.debris_pct+'%'+(j.ai_anomaly?' [CANH BAO!]':'');
  aiEl.style.color=j.person_detected?'#fb7185':(j.ai_anomaly?'#fbbf24':'#38bdf8');
  if(!document.activeElement||document.activeElement.tagName!=='INPUT'){
    if(!document.getElementById('wSsid').value)document.getElementById('wSsid').value=j.sta_ssid||'';
    if(!document.getElementById('wSrv').value)document.getElementById('wSrv').value=j.srv_url||'';
  }
}).catch(()=>{});},2500);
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
  if (s && activeMjpegClients <= 0) {
    prevFs   = (framesize_t)s->status.framesize;
    prevQual = (int)s->status.quality;
    if (prevFs != targetFs || prevQual < targetQual) {
      s->set_framesize(s, targetFs);
      s->set_quality(s, targetQual);
      switched = true;
      int discardCnt = psramFound() ? 2 : 1;
      for (int i = 0; i < discardCnt; i++) {
        camera_fb_t* stale = esp_camera_fb_get();
        if (stale) esp_camera_fb_return(stale);
      }
    }
  }

  camera_fb_t* fb = esp_camera_fb_get();
  if (switched && s) {
    s->set_framesize(s, prevFs);
    s->set_quality(s, prevQual);
  }
  if (!fb) {
    if (switched && s) {
      camera_fb_t* restoreFlush = esp_camera_fb_get();
      if (restoreFlush) esp_camera_fb_return(restoreFlush);
    }
    xSemaphoreGive(camFbMutex);
    camFailStreak++;
    return false;
  }

  size_t maxCompactPx = (activeMjpegClients > 0) ? (480UL * 320UL) : (320UL * 240UL);
  bool oversizeFrame = ((uint32_t)fb->width * (uint32_t)fb->height > maxCompactPx);
  if (outW) *outW = (uint16_t)fb->width;
  if (outH) *outH = (uint16_t)fb->height;

  uint8_t* copyBuf = nullptr;
  size_t   copyLen = 0;
  bool     ok      = false;
  if (!oversizeFrame) {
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
  }

  esp_camera_fb_return(fb);
  if (switched && s) {
    camera_fb_t* restoreFlush = esp_camera_fb_get();
    if (restoreFlush) esp_camera_fb_return(restoreFlush);
  }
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

  float grid[64] = {0};
  float tMin = 0.0f, tMax = 0.0f;
  uint8_t hotPct = 0;
  const char* sensorLabel = "OV2640_RADIOMETRIC";
  bool gotAmg = false;
  if (camThermalMutex == nullptr || xSemaphoreTake(camThermalMutex, pdMS_TO_TICKS(150)) == pdTRUE) {
    if (!hasCamAmg8833 && (millis() - lastAmgProbeMs >= 10000UL)) {
      probeCamAmg8833Locked();
    }
    if (hasCamAmg8833 && readCamAmg8833GridLocked(grid, tMin, tMax, hotPct)) {
      gotAmg = true;
    }
    if (camThermalMutex != nullptr) xSemaphoreGive(camThermalMutex);
  }

  if (gotAmg) {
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
    if (!captureCompactJpegCopy(FRAMESIZE_96X96, 22, &jpgBuf, &jpgLen, &imgW, &imgH) ||
        imgW < 8 || imgH < 8 || ((uint32_t)imgW * (uint32_t)imgH > 320UL * 240UL)) {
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

  char ssidEsc[64] = "", srvEsc[200] = "";
  bool cfgLocked = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(100)) == pdTRUE);
  if (cfgLocked) {
    snprintf(ssidEsc, sizeof(ssidEsc), "%s", camStaSsid);
    snprintf(srvEsc, sizeof(srvEsc), "%s", camSrvUrl);
    xSemaphoreGive(camCfgMutex);
  }
  for (char* p = ssidEsc; *p; p++) if (*p == '"' || *p == '\\') *p = '_';
  for (char* p = srvEsc;  *p; p++) if (*p == '"' || *p == '\\') *p = '_';

  uint8_t aiCls, aiAlg, aiMud, aiOil, aiDeb, aiBri, flDuty, pPct, pThresh;
  bool aiAnom, pDet;
  uint16_t infMs;
  portENTER_CRITICAL(&camAiMux);
  aiCls  = camAiClass;
  aiAlg  = camAiAlgaePct;
  aiMud  = camAiMudPct;
  aiOil  = camAiOilPct;
  aiDeb  = camAiDebrisPct;
  aiBri  = camAiBrightPct;
  aiAnom = camAiAnomaly;
  pPct   = camAiPersonPct;
  pDet   = camAiPersonDet;
  pThresh = camAiPersonThresh;
  infMs  = camAiInferMs;
  flDuty = flashDuty;
  portEXIT_CRITICAL(&camAiMux);

  char json[1280];
  snprintf(
    json, sizeof(json),
    "{\"ok\":%s,\"fw\":\"%s\",\"ip\":\"%s\",\"ap_ip\":\"%s\",\"sta_ssid\":\"%s\",\"rssi\":%d,\"wifi_rssi\":%d,"
    "\"psram\":%s,\"cam_ok\":%s,\"xclk_mhz\":%d,\"thermal_sensor\":\"%s\",\"framesize\":%d,\"quality\":%d,\"led\":%u,"
    "\"underwater_wb\":%s,\"auto_flash\":%s,\"ai_class\":%u,\"ai_label\":\"%s\","
    "\"algae_pct\":%u,\"mud_pct\":%u,\"oil_pct\":%u,\"debris_pct\":%u,\"bright_pct\":%u,\"ai_anomaly\":%s,"
    "\"person_pct\":%u,\"person_detected\":%s,\"person_thresh\":%u,\"infer_ms\":%u,\"model_ver\":\"%s\","
    "\"fps\":%.2f,\"upload_ok\":%lu,\"upload_fail\":%lu,\"upload_http\":%d,\"srv_url\":\"%s\","
    "\"heap_free\":%lu,\"uptime_s\":%lu,\"stream_url\":\"http://%s:81/stream\",\"capture_url\":\"http://%s/capture\"}",
    camReady ? "true" : "false",
    FW_VERSION,
    ipStr.c_str(),
    WiFi.softAPIP().toString().c_str(),
    ssidEsc,
    rssiVal, rssiVal,
    psramFound() ? "true" : "false",
    camReady ? "true" : "false",
    camActiveXclkMhz,
    thermalStr,
    fs, qual, (unsigned)flDuty,
    underwaterPreset ? "true" : "false",
    autoFlashEnabled ? "true" : "false",
    (unsigned)aiCls, getCamAiClassLabel(aiCls),
    (unsigned)aiAlg, (unsigned)aiMud, (unsigned)aiOil,
    (unsigned)aiDeb, (unsigned)aiBri,
    aiAnom ? "true" : "false",
    (unsigned)pPct, pDet ? "true" : "false", (unsigned)pThresh, (unsigned)infMs, PERSON_MODEL_VERSION,
    camLastFps,
    (unsigned long)camUploadOkCnt,
    (unsigned long)camUploadFailCnt,
    camUploadLastHttp,
    srvEsc,
    (unsigned long)ESP.getFreeHeap(),
    (unsigned long)(millis() / 1000UL),
    ipStr.c_str(), ipStr.c_str()
  );
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t tft565Handler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  configureSocketTimeouts(req, 3);
  if (!camReady) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camera not ready");
    return ESP_FAIL;
  }

  uint8_t* jpgBuf = nullptr;
  size_t jpgLen = 0;
  uint16_t imgW = 0, imgH = 0;
  if (!captureCompactJpegCopy(FRAMESIZE_QQVGA, 20, &jpgBuf, &jpgLen, &imgW, &imgH) ||
      !jpgBuf || !parseJpegSofDimensions(jpgBuf, jpgLen, imgW, imgH) ||
      imgW < 16 || imgH < 16 || ((uint32_t)imgW * (uint32_t)imgH > 320UL * 240UL)) {
    if (jpgBuf) free(jpgBuf);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Capture QQVGA failed");
    return ESP_FAIL;
  }

  size_t rgbBytes = (size_t)imgW * (size_t)imgH * 3U;
  size_t framePixels = (size_t)CAM_TFT_W * (size_t)CAM_TFT_H;
  size_t pktSize = sizeof(CamTftFrameHdr) + framePixels * sizeof(uint16_t);
  bool locked = (camAiBufMutex && xSemaphoreTake(camAiBufMutex, pdMS_TO_TICKS(250)) == pdTRUE);
  if (camAiBufMutex && !locked) {
    free(jpgBuf);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "AI buffer busy");
    return ESP_FAIL;
  }

  uint8_t* rgbBuf = acquireCamRgbBuf(rgbBytes);
  if (!rgbBuf) {
    if (locked) xSemaphoreGive(camAiBufMutex);
    free(jpgBuf);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "RGB alloc failed");
    return ESP_FAIL;
  }
  bool decoded = fmt2rgb888(jpgBuf, jpgLen, PIXFORMAT_JPEG, rgbBuf);
  free(jpgBuf);
  if (!decoded) {
    if (locked) xSemaphoreGive(camAiBufMutex);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JPEG decode failed");
    return ESP_FAIL;
  }

  uint8_t* pkt = acquireCamTftPktBuf(pktSize);
  if (!pkt) {
    if (locked) xSemaphoreGive(camAiBufMutex);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "TFT pkt alloc failed");
    return ESP_FAIL;
  }

  uint16_t* pixOut = (uint16_t*)(pkt + sizeof(CamTftFrameHdr));
  runEdgeVisionAiOnRgb888(rgbBuf, imgW, imgH, pixOut, CAM_TFT_W, CAM_TFT_H);

  uint8_t aiCls, aiAlg, aiMud, aiOil, aiDeb, aiBri, flDuty;
  bool aiAnom, aiPerson;
  portENTER_CRITICAL(&camAiMux);
  aiCls    = camAiClass;
  aiAlg    = camAiAlgaePct;
  aiMud    = camAiMudPct;
  aiOil    = camAiOilPct;
  aiDeb    = camAiDebrisPct;
  aiBri    = camAiBrightPct;
  aiAnom   = camAiAnomaly;
  aiPerson = camAiPersonDet;
  flDuty   = flashDuty;
  portEXIT_CRITICAL(&camAiMux);

  CamTftFrameHdr* hdr = (CamTftFrameHdr*)pkt;
  hdr->magic[0] = 'C'; hdr->magic[1] = 'A'; hdr->magic[2] = 'M'; hdr->magic[3] = '5';
  hdr->w          = CAM_TFT_W;
  hdr->h          = CAM_TFT_H;
  hdr->algaePct   = aiAlg;
  hdr->mudPct     = aiMud;
  hdr->oilPct     = aiOil;
  hdr->debrisPct  = aiDeb;
  hdr->brightPct  = aiBri;
  hdr->aiClass    = aiCls;
  hdr->flashDuty  = flDuty;
  hdr->fpsX10     = (uint8_t)constrain((int)lroundf(camLastFps * 10.0f), 0, 255);
  hdr->flags      = (underwaterPreset ? 0x01U : 0x00U) |
                    (autoFlashEnabled ? 0x02U : 0x00U) |
                    (aiAnom           ? 0x04U : 0x00U) |
                    (aiPerson         ? 0x08U : 0x00U);
  hdr->crc8       = calcKeyedCRC8((const char*)pkt, sizeof(CamTftFrameHdr) - 1);

  httpd_resp_set_type(req, "application/octet-stream");
  esp_err_t res = httpd_resp_send(req, (const char*)pkt, (ssize_t)pktSize);
  if (locked) xSemaphoreGive(camAiBufMutex);
  return res;
}

static esp_err_t aiHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  configureSocketTimeouts(req, 3);
  unsigned long lastAiSnap = 0;
  portENTER_CRITICAL(&camAiMux);
  lastAiSnap = lastCamAiMs;
  portEXIT_CRITICAL(&camAiMux);
  if (camReady && (lastAiSnap == 0 || (millis() - lastAiSnap >= 1500UL))) {
    uint8_t* jpgBuf = nullptr;
    size_t jpgLen = 0;
    uint16_t imgW = 0, imgH = 0;
    if (captureCompactJpegCopy(FRAMESIZE_QQVGA, 22, &jpgBuf, &jpgLen, &imgW, &imgH) && jpgBuf) {
      refreshAiFromJpegBuf(jpgBuf, jpgLen, imgW, imgH);
      free(jpgBuf);
    }
  }
  uint8_t aiCls, aiAlg, aiMud, aiOil, aiDeb, aiBri, flDuty, aiPers, aiThresh;
  uint8_t bX, bY, bW, bH;
  uint16_t infMs;
  bool aiAnom, aiPersDet;
  portENTER_CRITICAL(&camAiMux);
  aiCls     = camAiClass;
  aiAlg     = camAiAlgaePct;
  aiMud     = camAiMudPct;
  aiOil     = camAiOilPct;
  aiDeb     = camAiDebrisPct;
  aiBri     = camAiBrightPct;
  aiAnom    = camAiAnomaly;
  aiPers    = camAiPersonPct;
  aiPersDet = camAiPersonDet;
  aiThresh  = camAiPersonThresh;
  bX        = camAiPersonBox[0];
  bY        = camAiPersonBox[1];
  bW        = camAiPersonBox[2];
  bH        = camAiPersonBox[3];
  infMs     = camAiInferMs;
  flDuty    = flashDuty;
  portEXIT_CRITICAL(&camAiMux);
  char json[680];
  snprintf(
    json, sizeof(json),
    "{\"ok\":true,\"cam_ready\":%s,\"ai_class\":%u,\"ai_label\":\"%s\","
    "\"algae_pct\":%u,\"mud_pct\":%u,\"oil_pct\":%u,\"debris_pct\":%u,"
    "\"bright_pct\":%u,\"anomaly\":%s,\"person_pct\":%u,\"person_detected\":%s,"
    "\"person_thresh\":%u,\"person_box\":[%u,%u,%u,%u],\"infer_ms\":%u,"
    "\"model_ver\":\"%s\",\"dataset_mode\":\"%s\","
    "\"auto_flash\":%s,\"flash_duty\":%u,"
    "\"underwater\":%s,\"fps\":%.2f}",
    camReady ? "true" : "false",
    (unsigned)aiCls, getCamAiClassLabel(aiCls),
    (unsigned)aiAlg, (unsigned)aiMud, (unsigned)aiOil,
    (unsigned)aiDeb, (unsigned)aiBri,
    aiAnom ? "true" : "false",
    (unsigned)aiPers, aiPersDet ? "true" : "false",
    (unsigned)aiThresh, (unsigned)bX, (unsigned)bY, (unsigned)bW, (unsigned)bH,
    (unsigned)infMs, PERSON_MODEL_VERSION, PERSON_MODEL_DATASET_MODE,
    autoFlashEnabled ? "true" : "false",
    (unsigned)flDuty,
    underwaterPreset ? "true" : "false",
    camLastFps
  );
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static void urlDecodeInPlace(char* dst, const char* src, size_t maxLen) {
  size_t di = 0;
  for (size_t si = 0; src[si] != '\0' && di + 1 < maxLen; si++) {
    char ch = src[si];
    if (ch == '+') {
      ch = ' ';
    } else if (ch == '%' && isxdigit((unsigned char)src[si + 1]) && isxdigit((unsigned char)src[si + 2])) {
      char hx[3] = { src[si + 1], src[si + 2], '\0' };
      ch = (char)strtol(hx, nullptr, 16);
      si += 2;
    }
    if (ch == '\r' || ch == '\n') continue;
    dst[di++] = ch;
  }
  dst[di] = '\0';
}

static bool isCamHttpAuthorized(httpd_req_t* req) {
  char tokBuf[65] = "";
  char keySnap[64] = "";
  if (camCfgMutex != nullptr) {
    if (xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) != pdTRUE) {
      return false;
    }
    copyStringSafe(keySnap, sizeof(keySnap), camApiKey);
    xSemaphoreGive(camCfgMutex);
  } else {
    copyStringSafe(keySnap, sizeof(keySnap), camApiKey);
  }
  const char* expected = (strlen(keySnap) > 0) ? keySnap : DEFAULT_GCS_ADMIN_TOKEN;
  size_t tokLen = httpd_req_get_hdr_value_len(req, "X-GCS-Token");
  if (strlen(expected) > 0 && tokLen > 0 && tokLen < sizeof(tokBuf)) {
    if (httpd_req_get_hdr_value_str(req, "X-GCS-Token", tokBuf, sizeof(tokBuf)) == ESP_OK) {
      if (chemConstTimeEq(tokBuf, expected)) return true;
    }
  }
  return false;
}

static void setupWifiDualMode();

static esp_err_t wifiConfigHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  if (!isCamHttpAuthorized(req)) {
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Unauthorized\"}");
  }
  if (req->content_len >= 384) {
    httpd_resp_set_status(req, "413 Payload Too Large");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Payload too large\"}");
  }

  char qBuf[384] = "";
  char rawVal[200] = "";
  char decVal[200] = "";
  bool reconnectWifi = false;
  bool hasParams = false;
  if (req->content_len > 0) {
    int totalRead = 0;
    while (totalRead < req->content_len) {
      int rLen = httpd_req_recv(req, qBuf + totalRead, req->content_len - totalRead);
      if (rLen <= 0) {
        if (rLen == HTTPD_SOCK_ERR_TIMEOUT) continue;
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body read error");
        return ESP_FAIL;
      }
      totalRead += rLen;
    }
    qBuf[totalRead] = '\0';
    hasParams = (totalRead > 0);
  }
  if (!hasParams && httpd_req_get_url_query_str(req, qBuf, sizeof(qBuf)) == ESP_OK) {
    hasParams = true;
  }
  if (hasParams) {
    bool cfgLocked = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) == pdTRUE);
    if (camCfgMutex != nullptr && !cfgLocked) {
      httpd_resp_set_status(req, "503 Service Unavailable");
      httpd_resp_set_type(req, "application/json");
      return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Config busy\"}");
    }
    auto hasCtlChars = [](const char* s, bool disallowQuotesSpaces) -> bool {
      for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < 0x20 || ch >= 0x7F) return true;
        if (disallowQuotesSpaces && (ch == 0x20 || ch == '"' || ch == '\'')) return true;
      }
      return false;
    };
    if (httpd_query_key_value(qBuf, "ssid", rawVal, sizeof(rawVal)) == ESP_OK) {
      urlDecodeInPlace(decVal, rawVal, sizeof(camStaSsid));
      if (hasCtlChars(decVal, false) || strlen(decVal) > 32) {
        if (cfgLocked) xSemaphoreGive(camCfgMutex);
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Invalid SSID\"}");
      }
      if (strlen(decVal) > 0) {
        copyStringSafe(camStaSsid, sizeof(camStaSsid), decVal);
        reconnectWifi = true;
      }
    }
    if (httpd_query_key_value(qBuf, "pass", rawVal, sizeof(rawVal)) == ESP_OK) {
      urlDecodeInPlace(decVal, rawVal, sizeof(camStaPass));
      if (hasCtlChars(decVal, false)) {
        if (cfgLocked) xSemaphoreGive(camCfgMutex);
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Invalid password\"}");
      }
      copyStringSafe(camStaPass, sizeof(camStaPass), decVal);
      reconnectWifi = true;
    }
    if (httpd_query_key_value(qBuf, "srv_url", rawVal, sizeof(rawVal)) == ESP_OK) {
      urlDecodeInPlace(decVal, rawVal, sizeof(camSrvUrl));
      if (hasCtlChars(decVal, true) ||
          (strlen(decVal) > 0 && strncmp(decVal, "http://", 7) != 0 && strncmp(decVal, "https://", 8) != 0)) {
        if (cfgLocked) xSemaphoreGive(camCfgMutex);
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Invalid srv_url\"}");
      }
      copyStringSafe(camSrvUrl, sizeof(camSrvUrl), decVal);
    }
    if (httpd_query_key_value(qBuf, "api_key", rawVal, sizeof(rawVal)) == ESP_OK) {
      urlDecodeInPlace(decVal, rawVal, sizeof(camApiKey));
      if (strlen(decVal) > 0) {
        if (strlen(decVal) < 4 || hasCtlChars(decVal, true)) {
          if (cfgLocked) xSemaphoreGive(camCfgMutex);
          httpd_resp_set_status(req, "400 Bad Request");
          httpd_resp_set_type(req, "application/json");
          return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"Invalid api_key\"}");
        }
        copyStringSafe(camApiKey, sizeof(camApiKey), decVal);
      }
    }
    if (cfgLocked) xSemaphoreGive(camCfgMutex);
  }
  reqSaveCamCfg = true;
  if (reconnectWifi) {
    reqWifiReconnect = true;
  }
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t controlHandler(httpd_req_t* req) {
  char corsOrig[96] = "";
  addCorsHeaders(req, corsOrig, sizeof(corsOrig));
  if (!isCamHttpAuthorized(req)) {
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
    autoFlashEnabled = false; // Nguoi dung tat/bat thu cong thi tam tat Auto-Flash
    int duty = (val == 1) ? 140 : constrain(val, 0, CAM_FLASH_MAX_DUTY);
    setFlashLedDuty((uint8_t)duty);
  } else if (strcmp(varName, "auto_flash") == 0) {
    autoFlashEnabled = (val != 0);
  } else if (strcmp(varName, "ai_snap") == 0) {
    if (val != 0) reqAiImmediateUp = true;
  } else if (strcmp(varName, "underwater") == 0) {
    applyUnderwaterSensorPreset(val != 0);
  } else if (strcmp(varName, "person_thresh") == 0) {
    portENTER_CRITICAL(&camAiMux);
    camAiPersonThresh = (uint8_t)constrain(val, 30, 95);
    portEXIT_CRITICAL(&camAiMux);
    reqSaveCamCfg = true;
  } else if (!s) {
    res = -1;
  } else if (strcmp(varName, "speed_preset") == 0) {
    if (val == 0) { // 30 FPS Sieu nhanh (QVGA)
      framesize_t fastFs = (framesize_t)min<int>((int)FRAMESIZE_QVGA, (int)camAllocMaxFs);
      res = s->set_framesize(s, fastFs) | s->set_quality(s, 18);
    } else if (val == 2) { // HD net (VGA co PSRAM, CIF neu khong PSRAM)
      framesize_t hiFs = (framesize_t)min<int>(psramFound() ? (int)FRAMESIZE_VGA : (int)FRAMESIZE_CIF, (int)camAllocMaxFs);
      res = s->set_framesize(s, hiFs) | s->set_quality(s, 13);
    } else { // Mac dinh 25 FPS Muot (HVGA co PSRAM, QVGA neu khong PSRAM)
      framesize_t midFs = (framesize_t)min<int>(psramFound() ? (int)FRAMESIZE_HVGA : (int)FRAMESIZE_QVGA, (int)camAllocMaxFs);
      res = s->set_framesize(s, midFs) | s->set_quality(s, 16);
    }
  } else if (strcmp(varName, "framesize") == 0) {
    res = s->set_framesize(s, (framesize_t)constrain(val, 0, (int)camAllocMaxFs));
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
  activeMjpegClients++;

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
    vTaskDelay(pdMS_TO_TICKS(30)); // Gioi han ~25-30 FPS, nhuong mutex & CPU chong doi kenh TCP/chup anh
  }

  if (txBuf) {
    free(txBuf);
    txBuf = nullptr;
  }
  if (activeMjpegClients > 0) activeMjpegClients--;
  return res;
}

static void startCameraHttpServers() {
  httpd_config_t mainCfg = HTTPD_DEFAULT_CONFIG();
  mainCfg.server_port      = 80;
  mainCfg.ctrl_port        = 32768;
  mainCfg.stack_size       = CAM_HTTP_STACK_BYTES;
  mainCfg.max_uri_handlers = 18;
  mainCfg.lru_purge_enable = true;

  httpd_uri_t uIndex      = { "/",        HTTP_GET,     indexHandler,       nullptr };
  httpd_uri_t uCap        = { "/capture", HTTP_GET,     captureHandler,     nullptr };
  httpd_uri_t uThumb      = { "/thumb",   HTTP_GET,     thumbHandler,       nullptr };
  httpd_uri_t uThermal    = { "/thermal", HTTP_GET,     thermalHandler,     nullptr };
  httpd_uri_t uTft565     = { "/tft565",  HTTP_GET,     tft565Handler,      nullptr };
  httpd_uri_t uAi         = { "/ai",      HTTP_GET,     aiHandler,          nullptr };
  httpd_uri_t uStatus     = { "/status",  HTTP_GET,     statusHandler,      nullptr };
  httpd_uri_t uControl    = { "/control", HTTP_POST,    controlHandler,     nullptr };
  httpd_uri_t uWifiCfg    = { "/wifi",    HTTP_POST,    wifiConfigHandler,  nullptr };
  httpd_uri_t uOptCap     = { "/capture", HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptThumb   = { "/thumb",   HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptThermal = { "/thermal", HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptTft565  = { "/tft565",  HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptAi      = { "/ai",      HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptCtrl    = { "/control", HTTP_OPTIONS, corsOptionsHandler, nullptr };
  httpd_uri_t uOptWifi    = { "/wifi",    HTTP_OPTIONS, corsOptionsHandler, nullptr };

  if (httpd_start(&camMainHttpd, &mainCfg) == ESP_OK) {
    httpd_register_uri_handler(camMainHttpd, &uIndex);
    httpd_register_uri_handler(camMainHttpd, &uCap);
    httpd_register_uri_handler(camMainHttpd, &uThumb);
    httpd_register_uri_handler(camMainHttpd, &uThermal);
    httpd_register_uri_handler(camMainHttpd, &uTft565);
    httpd_register_uri_handler(camMainHttpd, &uAi);
    httpd_register_uri_handler(camMainHttpd, &uStatus);
    httpd_register_uri_handler(camMainHttpd, &uControl);
    httpd_register_uri_handler(camMainHttpd, &uWifiCfg);
    httpd_register_uri_handler(camMainHttpd, &uOptCap);
    httpd_register_uri_handler(camMainHttpd, &uOptThumb);
    httpd_register_uri_handler(camMainHttpd, &uOptThermal);
    httpd_register_uri_handler(camMainHttpd, &uOptTft565);
    httpd_register_uri_handler(camMainHttpd, &uOptAi);
    httpd_register_uri_handler(camMainHttpd, &uOptCtrl);
    httpd_register_uri_handler(camMainHttpd, &uOptWifi);
    Serial.println(F("[ESP32-CAM] HTTP Port 80 OK (/capture, /thumb, /thermal, /tft565, /ai, /status, /control, /wifi)"));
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
  char ssidLocal[40], passLocal[64];
  copyStringSafe(ssidLocal, sizeof(ssidLocal), CAM_DEFAULT_STA_SSID);
  copyStringSafe(passLocal, sizeof(passLocal), DEFAULT_AP_WIFI_PASS);
  bool cfgLocked = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) == pdTRUE);
  if (cfgLocked) {
    copyStringSafe(ssidLocal, sizeof(ssidLocal), camStaSsid);
    copyStringSafe(passLocal, sizeof(passLocal), camStaPass);
    xSemaphoreGive(camCfgMutex);
  }

  WiFi.mode(WIFI_AP_STA);
  WiFi.setTxPower(WIFI_POWER_15dBm); // Giam dong dinh TX Wi-Fi chong brownout ma van du tam
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);     // Tat Power-Save triet tieu giat tre khung Wi-Fi!

  // SoftAP dự phòng đặt subnet riêng 192.168.6.1 để không xung đột route với GCS AP 192.168.4.x
  WiFi.softAPConfig(IPAddress(192, 168, 6, 1), IPAddress(192, 168, 6, 1), IPAddress(255, 255, 255, 0));
  WiFi.softAP(CAM_AP_SSID, CAM_AP_PASS);

  if (strcmp(ssidLocal, CAM_DEFAULT_STA_SSID) == 0) {
    WiFi.config(IPAddress(192, 168, 4, 20), IPAddress(192, 168, 4, 1),
                IPAddress(255, 255, 255, 0), IPAddress(8, 8, 8, 8));
  } else {
    WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE); // DHCP cho Wi-Fi Router / Hotspot ngoai thuc te
  }
  if (strlen(ssidLocal) > 0) {
    WiFi.begin(ssidLocal, passLocal);
  }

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
                ssidLocal,
                WiFi.isConnected() ? WiFi.localIP().toString().c_str() : "connecting...",
                CAM_AP_SSID, WiFi.softAPIP().toString().c_str());
}

static void uploadSnapshotToServer() {
  char srvUrlLocal[180] = "", apiKeyLocal[64] = "";
  bool cfgLocked = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(100)) == pdTRUE);
  if (!cfgLocked) return;
  copyStringSafe(srvUrlLocal, sizeof(srvUrlLocal), camSrvUrl);
  copyStringSafe(apiKeyLocal, sizeof(apiKeyLocal), camApiKey);
  xSemaphoreGive(camCfgMutex);

  if (!camReady || WiFi.status() != WL_CONNECTED || strlen(srvUrlLocal) < 12) return;
  uint8_t* jpgBuf = nullptr;
  size_t jpgLen = 0;
  uint16_t imgW = 0, imgH = 0;
  if (!captureCompactJpegCopy(FRAMESIZE_QVGA, 20, &jpgBuf, &jpgLen, &imgW, &imgH) || !jpgBuf || jpgLen == 0) {
    if (jpgBuf) free(jpgBuf);
    return;
  }
  refreshAiFromJpegBuf(jpgBuf, jpgLen, imgW, imgH);

  uint8_t aiCls, aiAlg, aiMud, aiOil, aiDeb, aiBri, aiPers, aiThresh;
  uint8_t aiBox[4];
  uint16_t aiInfMs;
  bool aiAnom, aiPersDet;
  portENTER_CRITICAL(&camAiMux);
  aiCls     = camAiClass;
  aiAlg     = camAiAlgaePct;
  aiMud     = camAiMudPct;
  aiOil     = camAiOilPct;
  aiDeb     = camAiDebrisPct;
  aiBri     = camAiBrightPct;
  aiAnom    = camAiAnomaly;
  aiPers    = camAiPersonPct;
  aiPersDet = camAiPersonDet;
  aiThresh  = camAiPersonThresh;
  aiBox[0]  = camAiPersonBox[0];
  aiBox[1]  = camAiPersonBox[1];
  aiBox[2]  = camAiPersonBox[2];
  aiBox[3]  = camAiPersonBox[3];
  aiInfMs   = camAiInferMs;
  portEXIT_CRITICAL(&camAiMux);

  auto addAiHeaders = [&](HTTPClient& h) {
    char numBuf[32];
    h.addHeader("Content-Type", "image/jpeg");
    if (strlen(apiKeyLocal) > 0) h.addHeader("X-USV-Key", apiKeyLocal);
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiCls); h.addHeader("X-AI-Class", numBuf);
    h.addHeader("X-AI-Label", getCamAiClassLabel(aiCls));
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiAlg); h.addHeader("X-AI-Algae", numBuf);
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiMud); h.addHeader("X-AI-Mud", numBuf);
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiOil); h.addHeader("X-AI-Oil", numBuf);
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiDeb); h.addHeader("X-AI-Debris", numBuf);
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiBri); h.addHeader("X-AI-Bright", numBuf);
    h.addHeader("X-AI-Anomaly", aiAnom ? "1" : "0");
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiPers); h.addHeader("X-AI-Person", numBuf);
    h.addHeader("X-AI-Person-Detected", aiPersDet ? "1" : "0");
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiThresh); h.addHeader("X-AI-Person-Thresh", numBuf);
    snprintf(numBuf, sizeof(numBuf), "%u,%u,%u,%u",
             (unsigned)aiBox[0], (unsigned)aiBox[1], (unsigned)aiBox[2], (unsigned)aiBox[3]);
    h.addHeader("X-AI-Person-Box", numBuf);
    snprintf(numBuf, sizeof(numBuf), "%u", (unsigned)aiInfMs); h.addHeader("X-AI-Infer-Ms", numBuf);
    h.addHeader("X-AI-Model-Ver", PERSON_MODEL_VERSION);
  };

  esp_task_wdt_reset();
  HTTPClient http;
  http.setTimeout(1500);
  http.setConnectTimeout(1200);
  bool began = false;
  if (strncmp(srvUrlLocal, "https://", 8) == 0) {
    WiFiClientSecure secureClient;
    secureClient.setInsecure();
    secureClient.setHandshakeTimeout(4);
    secureClient.setTimeout(3);
    began = http.begin(secureClient, srvUrlLocal);
    if (began) {
      addAiHeaders(http);
      int code = http.POST(jpgBuf, jpgLen);
      camUploadLastHttp = code;
      if (code >= 200 && code < 300) camUploadOkCnt++;
      else camUploadFailCnt++;
      http.end();
    }
    esp_task_wdt_reset();
  } else {
    WiFiClient plainClient;
    began = http.begin(plainClient, srvUrlLocal);
    if (began) {
      addAiHeaders(http);
      int code = http.POST(jpgBuf, jpgLen);
      camUploadLastHttp = code;
      if (code >= 200 && code < 300) camUploadOkCnt++;
      else camUploadFailCnt++;
      http.end();
    }
  }
  if (!began) {
    camUploadFailCnt++;
  }
  free(jpgBuf);
}

static void pollCamSerialCommands() {
  static char cmdBuf[220];
  static size_t cmdIdx = 0;
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      cmdBuf[cmdIdx] = '\0';
      if (strncmp(cmdBuf, "WIFI_SET:", 9) == 0) {
        const char* body = cmdBuf + 9;
        const char* comma = strchr(body, ',');
        if (camCfgMutex == nullptr || xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) == pdTRUE) {
          if (comma) {
            size_t sLen = min<size_t>((size_t)(comma - body), sizeof(camStaSsid) - 1);
            memcpy(camStaSsid, body, sLen);
            camStaSsid[sLen] = '\0';
            copyStringSafe(camStaPass, sizeof(camStaPass), comma + 1);
          } else {
            copyStringSafe(camStaSsid, sizeof(camStaSsid), body);
          }
          if (camCfgMutex != nullptr) xSemaphoreGive(camCfgMutex);
          reqSaveCamCfg    = true;
          reqWifiReconnect = true;
        }
      } else if (strncmp(cmdBuf, "SRV_URL:", 8) == 0) {
        const char* su = cmdBuf + 8;
        bool suBad = false;
        for (size_t i = 0; su[i] != '\0'; i++) {
          unsigned char ch = (unsigned char)su[i];
          if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') { suBad = true; break; }
        }
        if (!suBad && (su[0] == '\0' || strncmp(su, "http://", 7) == 0 || strncmp(su, "https://", 8) == 0)) {
          if (camCfgMutex == nullptr || xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) == pdTRUE) {
            copyStringSafe(camSrvUrl, sizeof(camSrvUrl), su);
            if (camCfgMutex != nullptr) xSemaphoreGive(camCfgMutex);
            reqSaveCamCfg = true;
            Serial.printf("[ESP32-CAM] Da luu SRV_URL=%s\n", su);
          }
        } else {
          Serial.println(F("[ESP32-CAM] SRV_URL khong hop le!"));
        }
      } else if (strncmp(cmdBuf, "SRV_KEY:", 8) == 0) {
        const char* sk = cmdBuf + 8;
        bool skBad = (strlen(sk) < 4);
        for (size_t i = 0; sk[i] != '\0'; i++) {
          unsigned char ch = (unsigned char)sk[i];
          if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') { skBad = true; break; }
        }
        if (!skBad) {
          if (camCfgMutex == nullptr || xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(150)) == pdTRUE) {
            copyStringSafe(camApiKey, sizeof(camApiKey), sk);
            if (camCfgMutex != nullptr) xSemaphoreGive(camCfgMutex);
            reqSaveCamCfg = true;
          }
        } else {
          Serial.println(F("[ESP32-CAM] SRV_KEY khong hop le!"));
        }
      } else if (strcmp(cmdBuf, "STATUS") == 0) {
        char sSnap[40], uSnap[180];
        bool cfgLocked = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(100)) == pdTRUE);
        copyStringSafe(sSnap, sizeof(sSnap), camStaSsid);
        copyStringSafe(uSnap, sizeof(uSnap), camSrvUrl);
        if (cfgLocked) xSemaphoreGive(camCfgMutex);
        Serial.printf("[ESP32-CAM] camReady=%d xclk=%dMHz STA=%s(%s) SRV=%s up=%lu/%lu\n",
                      (int)camReady, camActiveXclkMhz, sSnap,
                      WiFi.isConnected() ? WiFi.localIP().toString().c_str() : "OFFLINE",
                      uSnap, (unsigned long)camUploadOkCnt, (unsigned long)camUploadFailCnt);
      }
      cmdIdx = 0;
    } else if (cmdIdx + 1 < sizeof(cmdBuf)) {
      cmdBuf[cmdIdx++] = c;
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(CAM_STATUS_LED_PIN, OUTPUT);
  digitalWrite(CAM_STATUS_LED_PIN, HIGH); // Active-LOW off
  ledcSetup(CAM_FLASH_LEDC_CH, 5000, 8);
  ledcAttachPin(CAM_FLASH_LED_PIN, CAM_FLASH_LEDC_CH);
  setFlashLedDuty(0);

  esp_task_wdt_init(CAM_WDT_SEC, true);
  esp_task_wdt_add(nullptr);

  camFbMutex      = xSemaphoreCreateMutex();
  camAiBufMutex   = xSemaphoreCreateMutex();
  camThermalMutex = xSemaphoreCreateMutex();
  camCfgMutex     = xSemaphoreCreateMutex();
  loadCamConfig(); // Doc/ghi NVS truoc khi tam ha brownout khi khoi dong CAM & Wi-Fi

  uint32_t savedBrownout = READ_PERI_REG(RTC_CNTL_BROWN_OUT_REG);
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); // Tam tat brownout chi trong luc khoi dong Wi-Fi/cam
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

  pollCamSerialCommands();

  if (reqSaveCamCfg) {
    reqSaveCamCfg = false;
    saveCamConfig();
  }

  if (reqWifiReconnect) {
    reqWifiReconnect = false;
    WiFi.disconnect(false, false);
    setupWifiDualMode();
  }

  static unsigned long lastSrvPushMs = 0;
  static unsigned long srvBackoffMs  = 5000UL;
  if (reqAiImmediateUp || (now - lastSrvPushMs >= srvBackoffMs)) {
    reqAiImmediateUp = false;
    lastSrvPushMs = now;
    bool hasSrvUrl = false;
    bool cfgLocked1 = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(50)) == pdTRUE);
    if (cfgLocked1) {
      hasSrvUrl = (strlen(camSrvUrl) > 12);
      xSemaphoreGive(camCfgMutex);
    }
    if (WiFi.status() == WL_CONNECTED && hasSrvUrl) {
      uint32_t prevOk = camUploadOkCnt;
      uploadSnapshotToServer();
      srvBackoffMs = (camUploadOkCnt > prevOk) ? 5000UL : min(30000UL, srvBackoffMs * 2UL);
    } else {
      srvBackoffMs = 5000UL;
    }
  }

  // Tự kết nối lại AP Trạm Bờ GCS hoặc Wi-Fi STA đã lưu theo giãn cách tăng dần
  static unsigned long wifiRetryMs = 20000UL;
  if (now - lastWifiCheckMs >= wifiRetryMs) {
    lastWifiCheckMs = now;
    char sLocal[40] = "", pLocal[64] = "";
    bool cfgLocked2 = (camCfgMutex != nullptr && xSemaphoreTake(camCfgMutex, pdMS_TO_TICKS(50)) == pdTRUE);
    if (cfgLocked2) {
      copyStringSafe(sLocal, sizeof(sLocal), camStaSsid);
      copyStringSafe(pLocal, sizeof(pLocal), camStaPass);
      xSemaphoreGive(camCfgMutex);
    }
    if (WiFi.status() != WL_CONNECTED && strlen(sLocal) > 0) {
      if (WiFi.softAPgetStationNum() == 0) {
        WiFi.begin(sLocal, pLocal);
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
