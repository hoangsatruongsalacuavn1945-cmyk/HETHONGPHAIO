#include "config_pins.h"
#include <driver/gpio.h>

void sensorAndCloudTaskCore0(void* pvParameters) {
  (void)pvParameters;
  TickType_t lastWakeTime = xTaskGetTickCount();
  for (;;) {
    core0LoopCnt++;
    esp_task_wdt_reset();
    if (otaInProgress) {
      vTaskDelayUntil(&lastWakeTime, pdMS_TO_TICKS(50));
      continue;
    }
    updateLeakDetection();
    updateAllSensors();
    updateCoulombAndTieredPower();
    updateSim4GDualLink();
    updateSmartPowerManagement();
    recordBlackboxIfOffline(false);
    vTaskDelayUntil(&lastWakeTime, pdMS_TO_TICKS(50));
  }
}


// =========================================================================
// 10. SETUP & VÒNG LẶP THỜI GIAN THỰC CORE 1 (LORA RF, MOTOR PID & WINCH FSM)
// =========================================================================
void setup() {
  // Nhả trạng thái giữ mức từ Deep Sleep trước khi cấu hình chân công suất
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis((gpio_num_t)PIN_CO2_TRIGGER);
  gpio_hold_dis((gpio_num_t)PIN_SIREN_BUZZER);
  gpio_hold_dis((gpio_num_t)PIN_MOTOR_PWM);
  gpio_hold_dis((gpio_num_t)PIN_MOTOR_IN1);
  gpio_hold_dis((gpio_num_t)PIN_MOTOR_IN2);
#if USE_DUAL_MOTOR_L298N
  gpio_hold_dis((gpio_num_t)PIN_MOTOR_R_PWM);
  gpio_hold_dis((gpio_num_t)PIN_MOTOR_R_IN3);
  gpio_hold_dis((gpio_num_t)PIN_MOTOR_R_IN4);
#endif
  if (PIN_CLEAN_PUMP >= 0)  gpio_hold_dis((gpio_num_t)PIN_CLEAN_PUMP);
  if (PIN_SAMPLE_PUMP >= 0) gpio_hold_dis((gpio_num_t)PIN_SAMPLE_PUMP);

  // H-05: Ép tất cả chân công suất & chân strapping (GPIO 45/46/40/41/42) xuống LOW ngay lập tức tại dòng 1 của setup()
  // trước khi khởi tạo bất kỳ ngoại vi nào để chống giật cơ cấu chấp hành / kích nổ nhầm van CO2 khi cấp nguồn!
  pinMode(PIN_CO2_TRIGGER, OUTPUT);
  digitalWrite(PIN_CO2_TRIGGER, LOW);
  pinMode(PIN_SIREN_BUZZER, OUTPUT);
  digitalWrite(PIN_SIREN_BUZZER, LOW);
  pinMode(PIN_MOTOR_PWM, OUTPUT);
  digitalWrite(PIN_MOTOR_PWM, LOW);
  pinMode(PIN_MOTOR_IN1, OUTPUT);
  digitalWrite(PIN_MOTOR_IN1, LOW);
  pinMode(PIN_MOTOR_IN2, OUTPUT);
  digitalWrite(PIN_MOTOR_IN2, LOW);
#if USE_DUAL_MOTOR_L298N
  pinMode(PIN_MOTOR_R_PWM, OUTPUT);
  digitalWrite(PIN_MOTOR_R_PWM, LOW);
  pinMode(PIN_MOTOR_R_IN3, OUTPUT);
  digitalWrite(PIN_MOTOR_R_IN3, LOW);
  pinMode(PIN_MOTOR_R_IN4, OUTPUT);
  digitalWrite(PIN_MOTOR_R_IN4, LOW);
#endif

  if (PIN_CLEAN_PUMP >= 0)  { pinMode(PIN_CLEAN_PUMP, OUTPUT);  digitalWrite(PIN_CLEAN_PUMP, LOW); }
  if (PIN_SAMPLE_PUMP >= 0) { pinMode(PIN_SAMPLE_PUMP, OUTPUT); digitalWrite(PIN_SAMPLE_PUMP, LOW); }
  if (PIN_PH_PWR_EN >= 0)   { pinMode(PIN_PH_PWR_EN, OUTPUT);   digitalWrite(PIN_PH_PWR_EN, LOW); }
  if (PIN_TDS_PWR_EN >= 0)  { pinMode(PIN_TDS_PWR_EN, OUTPUT);  digitalWrite(PIN_TDS_PWR_EN, LOW); }
  if (PIN_CAM_PWR_EN >= 0)  { pinMode(PIN_CAM_PWR_EN, OUTPUT);  digitalWrite(PIN_CAM_PWR_EN, HIGH); }
  if (PIN_LEAK_SENSOR >= 0) { pinMode(PIN_LEAK_SENSOR, INPUT_PULLUP); }

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  adcAttachPin(PIN_BAT_3S);        analogSetPinAttenuation(PIN_BAT_3S, ADC_11db);
  adcAttachPin(PIN_TDS);           analogSetPinAttenuation(PIN_TDS, ADC_11db);
  adcAttachPin(PIN_TURBIDITY);     analogSetPinAttenuation(PIN_TURBIDITY, ADC_11db);
  adcAttachPin(PIN_PH);            analogSetPinAttenuation(PIN_PH, ADC_11db);
  adcAttachPin(PIN_ACS712);        analogSetPinAttenuation(PIN_ACS712, ADC_11db);

  // Khởi tạo RTC Pull-Down trên 4 chân ADC1 cảm biến nước; tắt pull-up/pull-down trên PIN_BAT_3S để tránh kéo sụt hoặc trôi áp cầu chia
  rtc_gpio_init((gpio_num_t)PIN_BAT_3S);
  rtc_gpio_pullup_dis((gpio_num_t)PIN_BAT_3S);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BAT_3S);
  const gpio_num_t adc_pins[] = {
    (gpio_num_t)PIN_TDS, (gpio_num_t)PIN_TURBIDITY,
    (gpio_num_t)PIN_PH, (gpio_num_t)PIN_ACS712
  };
  for (int i = 0; i < 4; i++) {
    rtc_gpio_init(adc_pins[i]);
    rtc_gpio_pullup_dis(adc_pins[i]);
    rtc_gpio_pulldown_en(adc_pins[i]);
  }

  nvsPrefs.begin(NVS_NAMESPACE_BUOY, false);
  esp_reset_reason_t rr = esp_reset_reason();

  if (nvsPrefs.isKey("bat_rat")) {
    float v = nvsPrefs.getFloat("bat_rat", 4.30f);
    // Mở dải chia áp lên 1.5..10.0 hỗ trợ cầu trở 47k/10k (5.70) cho sạc mặt trời 14.6V
    if (!isfinite(v) || v < 1.5f || v > 10.0f) {
      batDividerRatio = 4.30f;
      nvsPrefs.putFloat("bat_rat", batDividerRatio);
    } else {
      batDividerRatio = v;
    }
    nvsCalibrated = true;
  }
  forcedBatteryCells   = (uint8_t)constrain(nvsPrefs.getUChar("bat_cells", 3), 0, 4);
  solarEcoMode         = nvsPrefs.getBool("sol_eco", false);
  obstacleAvoidEnabled = nvsPrefs.getBool("obs_en", true);

  // Fix #P6 (Solar-Aware Early Deep Sleep Guard): Kiểm tra pin TRƯỚC khi bật Wi-Fi / Servo khi thức dậy từ Deep Sleep; phát 1 gói LoRa USV_SOS trước khi ngủ tiếp!
  if (rr == ESP_RST_DEEPSLEEP) {
    float wakeMv = readMilliVoltsFiltered(PIN_BAT_3S, 9);
    if (wakeMv >= 65.0f) {
      float wakeV = (wakeMv * 0.001f) * batDividerRatio;
      float wakeCellV = calcBatteryCellVolt(wakeV, forcedBatteryCells);
      if (wakeCellV > 0.5f && wakeCellV < BAT_CELL_SOLAR_WAKE_V) {
        Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
        Serial.setTxTimeoutMs(0);
#endif
        delay(20);
        Serial.printf("[USV-POWER] DeepSleep wake pin kiet: %.2fV (%.2fV/cell < %.2fV) -> Gui LoRa USV_SOS va ngu tiep %llus...\n",
                      wakeV, wakeCellV, BAT_CELL_SOLAR_WAKE_V, (unsigned long long)BAT_DEEP_SLEEP_SEC);
        double sLat = nvsPrefs.getDouble("home_lat_d", 0.0);
        double sLng = nvsPrefs.getDouble("home_lng_d", 0.0);
        uint32_t sosSeq = max<uint32_t>(1UL, nvsPrefs.getUInt("boot_cnt", 0) + 1UL);
        if (initLoRaRadio(false)) {
          char sosPkt[128];
          snprintf(sosPkt, sizeof(sosPkt), "USV_SOS:LOW_BAT,%.2f,%.2f,%.5f,%.5f", wakeV, wakeCellV, sLat, sLng);
          if (chemSignRfPacket(sosPkt, sizeof(sosPkt), sosSeq)) {
            LoRa.beginPacket();
            LoRa.print(sosPkt);
            LoRa.endPacket(false);
          }
          LoRa.sleep();
        }
        nvsPrefs.end();
        Serial.flush();
        delay(20);
        esp_deep_sleep(BAT_DEEP_SLEEP_SEC * 1000000ULL);
      }
    }
  }

  setBuoyRgbLed(35, 35, 35); // Trắng: Đang khởi động & Tự chẩn đoán phần cứng
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxBufferSize(2048); // Tránh rớt ký tự giữa chừng khi in các dòng chẩn đoán 5s không chặn
#endif
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);  // Không block HWCDC nếu chưa mở Serial Monitor (chạy pin độc lập)
#endif
  bootCount = nvsPrefs.getUInt("boot_cnt", 0) + 1;
  nvsPrefs.putUInt("boot_cnt", bootCount);
  const char* rrTxt = "UNKNOWN";
  switch (rr) {
    case ESP_RST_POWERON:  rrTxt = "POWERON"; break;
    case ESP_RST_EXT:      rrTxt = "EXT_PIN"; break;
    case ESP_RST_SW:       rrTxt = "SOFTWARE"; break;
    case ESP_RST_PANIC:    rrTxt = "PANIC/CRASH"; break;
    case ESP_RST_INT_WDT:  rrTxt = "INT_WDT"; break;
    case ESP_RST_TASK_WDT: rrTxt = "TASK_WDT"; break;
    case ESP_RST_WDT:      rrTxt = "WDT"; break;
    case ESP_RST_DEEPSLEEP:rrTxt = "DEEPSLEEP"; break;
    case ESP_RST_BROWNOUT: rrTxt = "BROWNOUT"; break;
    case ESP_RST_SDIO:     rrTxt = "SDIO"; break;
    default: break;
  }
  Serial.printf("\n[USV-BOOT] FW %s | Lan khoi dong #%lu | Ly do reset: %s\n",
                FW_VERSION, (unsigned long)bootCount, rrTxt);
  if (rr == ESP_RST_BROWNOUT) {
    brownoutCooldownUntil = millis() + 6000UL;
    Serial.println(F("[USV-POWER] *** CANH BAO: KHOI DONG LAI DO BROWNOUT (SAP NGUON)! Khoa dong co 6 giay on dinh... ***"));
  }

  if (nvsPrefs.isKey("gs_url")) {
    String savedUrl = nvsPrefs.getString("gs_url", DEFAULT_GOOGLE_SCRIPT_URL);
    copyStringSafe(googleScriptUrl, sizeof(googleScriptUrl), savedUrl.c_str());
  }
  if (nvsPrefs.isKey("srv_url")) {
    String savedSrvUrl = nvsPrefs.getString("srv_url", "");
    copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), savedSrvUrl.c_str());
  }
  if (nvsPrefs.isKey("srv_key")) {
    String savedSrvKey = nvsPrefs.getString("srv_key", DEFAULT_GCS_ADMIN_TOKEN);
    if (savedSrvKey.length() > 0) {
      copyStringSafe(cloudApiKey, sizeof(cloudApiKey), savedSrvKey.c_str());
    }
  }
  if (nvsPrefs.isKey("ph_ofs")) {
    float v = nvsPrefs.getFloat("ph_ofs", 0.0f);
    phCalibOffset = isfinite(v) ? constrain(v, -4.0f, 4.0f) : 0.0f;
    nvsCalibrated = true;
  }
  if (nvsPrefs.isKey("ph_v7")) {
    float v = nvsPrefs.getFloat("ph_v7", 2.50f);
    phRefVolt7 = isfinite(v) ? constrain(v, 1.0f, 3.2f) : 2.50f;
  }
  if (nvsPrefs.isKey("ph_slp")) {
    float v = nvsPrefs.getFloat("ph_slp", 0.18f);
    phSlopeVPerUnit = isfinite(v) ? constrain(v, 0.08f, 0.35f) : 0.18f;
  }
  if (nvsPrefs.isKey("ph_slp_a")) {
    float v = nvsPrefs.getFloat("ph_slp_a", 0.18f);
    phSlopeAlk = isfinite(v) ? constrain(v, 0.08f, 0.32f) : 0.18f;
  }
  if (nvsPrefs.isKey("ph_nval")) {
    float v = nvsPrefs.getFloat("ph_nval", 6.86f);
    phRefNeutralVal = (isfinite(v) && v >= 6.50f && v <= 7.20f) ? v : 6.86f;
  }
  if (nvsPrefs.isKey("ph_v7_0")) {
    float v = nvsPrefs.getFloat("ph_v7_0", 0.0f);
    phRefVolt7Init = (isfinite(v) && v >= 0.50f && v <= 3.00f) ? v : 0.0f;
  }
  if (nvsPrefs.isKey("ph_slp_0")) {
    float v = nvsPrefs.getFloat("ph_slp_0", 0.0f);
    phSlopeInit = (isfinite(v) && v >= 0.08f && v <= 0.32f) ? v : 0.0f;
  }
  if (phRefVolt7Init > 0.1f) {
    phDriftMv = fabsf(phRefVolt7 - phRefVolt7Init) * 1000.0f;
    phDriftWarning = (phDriftMv > 45.0f);
  }
  if (phSlopeInit > 0.05f) {
    float eff = (phSlopeVPerUnit / phSlopeInit) * 100.0f;
    phDriftWarning = phDriftWarning || (eff < 80.0f);
  }
  if (nvsPrefs.isKey("ph_mv401")) phCalMv401 = nvsPrefs.getFloat("ph_mv401", 0.0f);
  if (nvsPrefs.isKey("ph_mv686")) phCalMv686 = nvsPrefs.getFloat("ph_mv686", 0.0f);
  if (nvsPrefs.isKey("ph_mv918")) phCalMv918 = nvsPrefs.getFloat("ph_mv918", 0.0f);
  if (nvsPrefs.isKey("ph_cal_t")) phCalTempC = nvsPrefs.getFloat("ph_cal_t", 25.0f);
  if (phCalMv401 > 100.0f && phCalMv686 > 100.0f && phCalMv918 > 100.0f) {
    ph3PtCalReady = true;
  } else if (nvsPrefs.isKey("ph_v7") && nvsPrefs.isKey("ph_slp") && nvsPrefs.isKey("ph_slp_a")) {
    phCalMv686    = phRefVolt7 * 1000.0f;
    phCalMv401    = phCalMv686 + phSlopeVPerUnit * (phRefNeutralVal - 4.01f) * 1000.0f;
    phCalMv918    = phCalMv686 - phSlopeAlk * (9.18f - phRefNeutralVal) * 1000.0f;
    ph3PtCalReady = true;
  }
  if (nvsPrefs.isKey("mx_ofs")) {
    float ox = nvsPrefs.getFloat("mx_ofs", 0.0f);
    float oy = nvsPrefs.getFloat("my_ofs", 0.0f);
    float oz = nvsPrefs.getFloat("mz_ofs", 0.0f);
    float sx = nvsPrefs.getFloat("mx_scl", 1.0f);
    float sy = nvsPrefs.getFloat("my_scl", 1.0f);
    float sz = nvsPrefs.getFloat("mz_scl", 1.0f);
    magOffsetX = (isfinite(ox) && fabsf(ox) <= 32768.0f) ? ox : 0.0f;
    magOffsetY = (isfinite(oy) && fabsf(oy) <= 32768.0f) ? oy : 0.0f;
    magOffsetZ = (isfinite(oz) && fabsf(oz) <= 32768.0f) ? oz : 0.0f;
    magScaleX  = isfinite(sx) ? constrain(sx, 0.2f, 5.0f) : 1.0f;
    magScaleY  = isfinite(sy) ? constrain(sy, 0.2f, 5.0f) : 1.0f;
    magScaleZ  = isfinite(sz) ? constrain(sz, 0.2f, 5.0f) : 1.0f;
  }
  magMountMode    = (uint8_t)constrain(nvsPrefs.getUChar("mag_mnt", MAG_MOUNT_VERT_Z_FWD), 0, 4);
  magInvertDir    = nvsPrefs.getBool("mag_inv", false);
  {
    float myaw = nvsPrefs.getFloat("mag_yaw", 0.0f);
    magYawOffsetDeg = isfinite(myaw) ? constrain(myaw, -180.0f, 180.0f) : 0.0f;
  }
  currentLoraProfile = (uint8_t)constrain(nvsPrefs.getUChar("lora_prof2", LORA_DEFAULT_PROFILE), 0, 4);
  if (nvsPrefs.isKey("acs_z")) {
    float az = nvsPrefs.getFloat("acs_z", 1.65f);
    acsZeroVolt = isfinite(az) ? constrain(az, 1.2f, 2.2f) : 1.65f;
    acsNominalZeroVolt = acsZeroVolt;
  }
  if (nvsPrefs.isKey("tds_fac")) {
    float tf = nvsPrefs.getFloat("tds_fac", 1.00f);
    tdsCalibFactor = isfinite(tf) ? constrain(tf, 0.50f, 2.00f) : 1.00f;
    nvsCalibrated = true;
  }
  if (nvsPrefs.isKey("ntu_ofs")) {
    float nofs = nvsPrefs.getFloat("ntu_ofs", 0.00f);
    ntuCalibOffset = isfinite(nofs) ? constrain(nofs, -500.0f, 500.0f) : 0.00f;
    nvsCalibrated = true;
  }
  if (nvsPrefs.isKey("sms_num")) {
    String num = nvsPrefs.getString("sms_num", "");
    copyStringSafe(smsAlertNumber, sizeof(smsAlertNumber), num.c_str());
  }
  wifiOtaEnabledCfg = nvsPrefs.getBool("wifi_ota", false);
  wifiDirectEnabled = nvsPrefs.getBool("wifi_dir", true);
  sim4gTurboEnabled = nvsPrefs.getBool("sim4g_trb", true);
  usvTriLinkMode    = (TriLinkMode)constrain(nvsPrefs.getUChar("trilink_m", TRILINK_AUTO), 0, 2);
  if (nvsPrefs.isKey("sta_ssid")) {
    String s = nvsPrefs.getString("sta_ssid", DEFAULT_STA_WIFI_SSID);
    copyStringSafe(usvStaSsid, sizeof(usvStaSsid), s.c_str());
    if (strcmp(usvStaSsid, "Mang bao tri") == 0) {
      copyStringSafe(usvStaSsid, sizeof(usvStaSsid), DEFAULT_STA_WIFI_SSID);
      nvsPrefs.putString("sta_ssid", usvStaSsid);
    }
  }
  if (nvsPrefs.isKey("sta_pass")) {
    String p = nvsPrefs.getString("sta_pass", DEFAULT_STA_WIFI_PASS);
    copyStringSafe(usvStaPass, sizeof(usvStaPass), p.c_str());
  }
  if (nvsPrefs.isKey("ota_tok")) {
    String tk = nvsPrefs.getString("ota_tok", DEFAULT_GCS_ADMIN_TOKEN);
    copyStringSafe(usvOtaToken, sizeof(usvOtaToken), tk.c_str());
  }
  // Fix #C8: Lưu/Đọc tọa độ Home GPS bằng double 64-bit (giữ chính xác từng cm thay vì float 32-bit lệch ~1.5m)
  if (nvsPrefs.isKey("home_lat_d")) {
    double hLat = nvsPrefs.getDouble("home_lat_d", 0.0);
    double hLng = nvsPrefs.getDouble("home_lng_d", 0.0);
    if (isfinite(hLat) && isfinite(hLng) && hLat >= -90.0 && hLat <= 90.0 && hLng >= -180.0 && hLng <= 180.0) {
      homeGpsLat = hLat;
      homeGpsLng = hLng;
    }
  } else if (nvsPrefs.isKey("home_lat")) {
    double hLat = (double)nvsPrefs.getFloat("home_lat", 0.0f);
    double hLng = (double)nvsPrefs.getFloat("home_lng", 0.0f);
    if (isfinite(hLat) && isfinite(hLng) && hLat >= -90.0 && hLat <= 90.0 && hLng >= -180.0 && hLng <= 180.0) {
      homeGpsLat = hLat;
      homeGpsLng = hLng;
    }
  }
  if (nvsPrefs.isKey("r_ofs")) {
    float rOfs = nvsPrefs.getFloat("r_ofs", 0.0f);
    float pOfs = nvsPrefs.getFloat("p_ofs", 0.0f);
    if (!isfinite(rOfs) || !isfinite(pOfs) || fabsf(rOfs) > 20.0f || fabsf(pOfs) > 20.0f) {
      rollTareOffset  = 0.0f;
      pitchTareOffset = 0.0f;
      nvsPrefs.putFloat("r_ofs", 0.0f);
      nvsPrefs.putFloat("p_ofs", 0.0f);
      Serial.println(F("[USV-IMU] Phat hien offset NVS cu khong hop le/lech >20d -> Da xoa ve che do nam ngang chuan!"));
    } else {
      rollTareOffset  = rOfs;
      pitchTareOffset = pOfs;
    }
  }
  // Chỉ nạp lại 3 tầng nước nếu người dùng ĐÃ TỪNG ĐO THẬT.
  loadWaterProfileBlobFromNvs();

  pinMode(PIN_MOTOR_IN1, OUTPUT);
  pinMode(PIN_MOTOR_IN2, OUTPUT);
  ledcSetup(MOTOR_LEDC_CH, MOTOR_LEDC_FREQ, MOTOR_LEDC_RES);
  ledcAttachPin(PIN_MOTOR_PWM, MOTOR_LEDC_CH);
#if USE_DUAL_MOTOR_L298N
  pinMode(PIN_MOTOR_R_IN3, OUTPUT);
  pinMode(PIN_MOTOR_R_IN4, OUTPUT);
  ledcSetup(MOTOR_R_LEDC_CH, MOTOR_LEDC_FREQ, MOTOR_LEDC_RES);
  ledcAttachPin(PIN_MOTOR_R_PWM, MOTOR_R_LEDC_CH);
#endif
  driveMotor(0);

  // Cả 2 công tắc hành trình CT1 (38) và CT2 (39) đều dùng INPUT_PULLUP, kích hoạt mức LOW (FALLING)
  pinMode(PIN_CT1_BOTTOM, INPUT_PULLUP);
  pinMode(PIN_CT2_TOP_HOME, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_CT1_BOTTOM), isrBottomMud, FALLING);
  attachInterrupt(digitalPinToInterrupt(PIN_CT2_TOP_HOME), isrTopHome, FALLING);

  // Khởi tạo LiDAR 360° YDS2MD-3-1 trước (giải phóng U0TXD/U0RXD trên GPIO 43/44), sau đó mới gắn ngắt Siêu âm
  initYds2mdLidar();
  setYds2mdPwm(nvsPrefs.getUChar("ldr_pwm", 180));
#if (USE_DUAL_MOTOR_L298N && (USE_YDS2MD_LIDAR == 0))
  gpio_reset_pin((gpio_num_t)PIN_MOTOR_R_IN3);
  pinMode(PIN_MOTOR_R_IN3, OUTPUT);
  digitalWrite(PIN_MOTOR_R_IN3, LOW);
#endif
  initSonarEchoInterrupts();

  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  winchServo.setPeriodHertz(50);
  winchServo.attach(PIN_SERVO_WINCH, 500, 2400);
  winchServo.write(90);
#if USE_DUAL_MOTOR_L298N == 0
  rudderServo.setPeriodHertz(50);
  rudderServo.attach(PIN_SERVO_RUDDER, 500, 2400);
  rudderServo.write(90);
#endif

  ds18b20.begin();
  ds18b20.setWaitForConversion(false);
  ds18b20.requestTemperatures();
  lastTempReqTick = millis();

  pinMode(I2C_SDA_PIN, INPUT_PULLUP);
  pinMode(I2C_SCL_PIN, INPUT_PULLUP);
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
  Wire.setTimeOut(15);
  scanAndRecoverI2C(true);
  autoDetectADS1115();
  autoDetectVL53L0X();
  autoDetectPowerMonitors();
  usvI2cFoundMask = scanUsvI2cBusMask();
  initBlackboxStore();

  Serial2.begin(115200, SERIAL_8N1, SIM_RX2_PIN, SIM_TX2_PIN);
  Serial1.begin(9600, SERIAL_8N1, GPS_RX1_PIN, GPS_TX1_PIN);
  Serial2.println("AT");
  simInitStep = 0;
  simInitTick = millis();

  initLoRaRadio(false);
  printLoraDiagnostics();

  initUsvWifiCtrlMutex();
  core0CmdQueue = xQueueCreate(8, sizeof(Core0CmdItem));

  esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
  esp_task_wdt_add(NULL);

  xTaskCreatePinnedToCore(
    sensorAndCloudTaskCore0,
    "SensorCloudCore0",
    12288,
    nullptr,
    2,
    &core0TaskHandle,
    0
  );
  if (core0TaskHandle) {
    esp_task_wdt_add(core0TaskHandle);
  }

  bool batCritOnBoot = batTier3CutoffActive;
  if (!batCritOnBoot) {
    float mvBoot = readMilliVoltsFiltered(PIN_BAT_3S, 5);
    if (mvBoot >= 65.0f) {
      float vBoot = (mvBoot * 0.001f) * batDividerRatio;
      float cBoot = calcBatteryCellVolt(vBoot, forcedBatteryCells);
      if (cBoot > 0.5f && cBoot < BAT_CELL_TIER3_CUTOFF_V) {
        batCritOnBoot = true;
        batTier3CutoffActive = true;
      }
    }
  }
  if (wifiDirectEnabled && !batCritOnBoot) {
    startUsvWifiDirect();
    startUsvWifiCloudTask();
    if (wifiOtaEnabledCfg) {
      startUsvWifiOta();
    }
  } else if (wifiOtaEnabledCfg && !batCritOnBoot) {
    startUsvWifiOta();
    startUsvWifiCloudTask();
  } else {
    shutdownUsvWifiSafe();
    Serial.println(F("[USV-OTA] Wi-Fi OTA dang TAT theo cau hinh NVS (gui OTA_ON de bat)."));
  }

  lastCmdRxTime   = millis();
  lastHzStatMs    = millis();
  lastDepthCalcMs = millis();
  triggerLedFlash(0, 50, 0, 600); // Xanh Lá 600ms: Khởi động thành công!
  triggerSirenPattern(loraReady ? SIREN_PAT_ACK : SIREN_PAT_LOW_BAT, 0, true); // Bíp khởi động sẵn sàng / báo lỗi LoRa
}

void loop() {
  esp_task_wdt_reset();
  recoverSonarChannelsOnCore1();
  updateBuoyStatusLed();
  core1LoopCnt++;
  unsigned long now = millis();

  if (now - lastHzStatMs >= 1000) {
    core0Hz      = (uint16_t)core0LoopCnt;
    core1Hz      = (uint16_t)constrain(core1LoopCnt, 1UL, 9999UL);
    core0LoopCnt = 0;
    core1LoopCnt = 0;
    lastHzStatMs = now;
  }

  if (wifiOtaActive) {
    usvWebServer.handleClient();
    if (usvArduinoOtaStarted) {
      ArduinoOTA.handle();
    }
    static bool prevUsvStaConnected = false;
    bool curUsvSta = (WiFi.status() == WL_CONNECTED);
    if (curUsvSta != prevUsvStaConnected) {
      prevUsvStaConnected = curUsvSta;
      if (curUsvSta) {
        Serial.printf("[USV-OTA] >>> DA KET NOI WIFI '%s'! Web OTA: http://%s/update | ArduinoOTA: %s:%u <<<\n",
                      usvStaSsid, WiFi.localIP().toString().c_str(),
                      WiFi.localIP().toString().c_str(), (unsigned int)OTA_ARDUINO_PORT);
      }
    }
  }
  pollUsvWifiScanAsync();

  if (otaInProgress) {
    if (now - otaStartMs > 120000UL) {
      Update.abort();
      exitUsvOtaSafeMode(true);
      Serial.println(F("[USV-OTA] Timeout 120s -> Huy OTA, phuc hoi hoat dong!"));
    }
    delay(2);
    return;
  }

  // Xử lý yêu cầu lưu NVS hoặc lệnh từ Core 0 chuyển sang (100% Thread-Safe trên Core 1)
  if (reqSaveNvsUrl) {
    reqSaveNvsUrl = false;
    nvsPrefs.putString("gs_url", googleScriptUrl);
    Serial.printf("[USV-GSHEETS] Da luu Google Script URL vao NVS: %s\n", googleScriptUrl);
  }
  if (reqSaveCloudCfg) {
    reqSaveCloudCfg = false;
    char srvUrlLocal[180], srvKeyLocal[64];
    portENTER_CRITICAL(&dataMux);
    copyStringSafe(srvUrlLocal, sizeof(srvUrlLocal), cloudServerUrl);
    copyStringSafe(srvKeyLocal, sizeof(srvKeyLocal), cloudApiKey);
    portEXIT_CRITICAL(&dataMux);
    nvsPrefs.putString("srv_url", srvUrlLocal);
    nvsPrefs.putString("srv_key", srvKeyLocal);
    Serial.printf("[USV-CLOUD] Da luu Cloud Server NVS: %s\n", srvUrlLocal[0] ? srvUrlLocal : "(empty)");
  }
  if (reqSaveNvsWifi) {
    reqSaveNvsWifi = false;
    portENTER_CRITICAL(&dataMux);
    char sLocal[48], pLocal[48];
    bool enLocal = wifiOtaEnabledCfg;
    copyStringSafe(sLocal, sizeof(sLocal), usvStaSsid);
    copyStringSafe(pLocal, sizeof(pLocal), usvStaPass);
    portEXIT_CRITICAL(&dataMux);
    nvsPrefs.putBool("wifi_ota", enLocal);
    nvsPrefs.putString("sta_ssid", sLocal);
    nvsPrefs.putString("sta_pass", pLocal);
    nvsPrefs.putString("ota_tok",  usvOtaToken);
    if ((wifiOtaActive || wifiDirectEnabled) && strlen(sLocal) > 0) {
      applyUsvStaCredentialsSafe(sLocal, pLocal);
    }
  }
  if (reqWifiOtaOn) {
    reqWifiOtaOn = false;
    startUsvWifiOta();
  }
  if (reqWifiOtaOff) {
    reqWifiOtaOff = false;
    stopUsvWifiOta();
  }
  if (reqWifiInfoPrint) {
    reqWifiInfoPrint = false;
    printUsvWifiOtaInfo();
  }
  if (reqWifiScanPrint) {
    reqWifiScanPrint = false;
    printUsvWifiScan();
  }
  if (batTier3CutoffActive && wifiOtaActive && !otaInProgress) {
    Serial.println(F("[USV-OTA] Pin yeu Tier-3 -> Tu dong TAT Wi-Fi OTA de bao ve pin."));
    stopUsvWifiOta();
  }
  if (reqSaveNvsCalib) {
    reqSaveNvsCalib = false;
    float mOx, mOy, mOz, mSx, mSy, mSz;
    portENTER_CRITICAL(&dataMux);
    mOx = magOffsetX; mOy = magOffsetY; mOz = magOffsetZ;
    mSx = magScaleX;  mSy = magScaleY;  mSz = magScaleZ;
    portEXIT_CRITICAL(&dataMux);
    nvsPrefs.putFloat("ph_ofs",   phCalibOffset);
    nvsPrefs.putFloat("ph_v7",    phRefVolt7);
    nvsPrefs.putFloat("ph_slp",   phSlopeVPerUnit);
    nvsPrefs.putFloat("ph_slp_a", phSlopeAlk);
    nvsPrefs.putFloat("ph_nval",  phRefNeutralVal);
    if (phRefVolt7Init > 0.1f) nvsPrefs.putFloat("ph_v7_0", phRefVolt7Init);
    if (phSlopeInit > 0.05f)   nvsPrefs.putFloat("ph_slp_0", phSlopeInit);
    if (phCalMv401 > 100.0f)   nvsPrefs.putFloat("ph_mv401", phCalMv401);
    if (phCalMv686 > 100.0f)   nvsPrefs.putFloat("ph_mv686", phCalMv686);
    if (phCalMv918 > 100.0f)   nvsPrefs.putFloat("ph_mv918", phCalMv918);
    if (ph3PtCalReady)         nvsPrefs.putFloat("ph_cal_t", phCalTempC);
    nvsPrefs.putFloat("mx_ofs", mOx);
    nvsPrefs.putFloat("my_ofs", mOy);
    nvsPrefs.putFloat("mz_ofs", mOz);
    nvsPrefs.putFloat("mx_scl", mSx);
    nvsPrefs.putFloat("my_scl", mSy);
    nvsPrefs.putFloat("mz_scl", mSz);
    nvsPrefs.putUChar("mag_mnt", magMountMode);
    nvsPrefs.putBool("mag_inv",  magInvertDir);
    nvsPrefs.putFloat("mag_yaw", magYawOffsetDeg);
    nvsPrefs.putUChar("lora_prof2", currentLoraProfile);
    nvsPrefs.putFloat("tds_fac", tdsCalibFactor);
    nvsPrefs.putFloat("ntu_ofs", ntuCalibOffset);
    nvsPrefs.putFloat("bat_rat", batDividerRatio);
    nvsPrefs.putFloat("acs_z",   acsNominalZeroVolt);
    nvsPrefs.putUChar("bat_cells", forcedBatteryCells);
    nvsPrefs.putBool("sol_eco",  solarEcoMode);
    nvsPrefs.putBool("obs_en",   obstacleAvoidEnabled);
    nvsPrefs.putString("sms_num", smsAlertNumber);
    nvsCalibrated = true;
    Serial.printf("[USV-CAL] Da luu NVS: pH_ofs=%.3f pH_v7=%.3f pH_slp=%.4f TDS=%.3f NTU=%.1f BatRatio=%.3f\n",
                  phCalibOffset, phRefVolt7, phSlopeVPerUnit, tdsCalibFactor, ntuCalibOffset, batDividerRatio);
  }
  if (reqSaveNvsHome) {
    reqSaveNvsHome = false;
    nvsPrefs.putDouble("home_lat_d", homeGpsLat);
    nvsPrefs.putDouble("home_lng_d", homeGpsLng);
    nvsPrefs.putFloat("home_lat", (float)homeGpsLat);
    nvsPrefs.putFloat("home_lng", (float)homeGpsLng);
  }
  if (reqSaveNvsImu) {
    reqSaveNvsImu = false;
    nvsPrefs.putFloat("r_ofs", rollTareOffset);
    nvsPrefs.putFloat("p_ofs", pitchTareOffset);
  }
  if (reqStatusPrint) {
    reqStatusPrint = false;
    printStatusReport();
  }
  if (reqFactoryReset) {
    reqFactoryReset = false;
    factoryResetNvs();
  }
  if (reqReboot) {
    reqReboot = false;
    Serial.println("[USV-CFG] Yeu cau khoi dong lai tu USB Serial...");
    delay(100);
    ESP.restart();
  }
  if (reqLoraDiagPrint) {
    reqLoraDiagPrint = false;
    printLoraDiagnostics();
  }
  if (reqSirenStop) {
    reqSirenStop = false;
    stopSirenPattern();
  }
  if (reqSirenPat != SIREN_PAT_OFF) {
    portENTER_CRITICAL(&dataMux);
    uint8_t pat = reqSirenPat;
    unsigned long dur = reqSirenDurMs;
    bool isAuto = reqSirenAuto;
    reqSirenPat = SIREN_PAT_OFF;
    portEXIT_CRITICAL(&dataMux);
    triggerSirenPattern(pat, dur, isAuto);
  }
  if (reqForceRth) {
    reqForceRth = false;
    if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) {
      driveWinch(WINCH_CMD_HOME);
    }
    bool fixOk = false;
    double latSnap = 0.0, lngSnap = 0.0;
    portENTER_CRITICAL(&dataMux);
    fixOk = gpsFixValid;
    latSnap = gpsLat;
    lngSnap = gpsLng;
    portEXIT_CRITICAL(&dataMux);
    float distH = calcGpsDistanceMeters(latSnap, lngSnap, homeGpsLat, homeGpsLng);
    if (!batTier3CutoffActive && !returnHomeActive && fixOk && (homeGpsLat != 0.0 || homeGpsLng != 0.0) && distH > 4.0f) {
      batTier2RthTriggered = true;
      virtualAnchorActive  = false;
      gridMissionActive    = false;
      returnHomeActive     = true;
      headingHoldActive    = true;
      pidHeadingIntegral   = 0.0f;
      lastPidTickMs        = 0;
      cmdMotor             = RETURN_HOME_MOTOR_PWM;
      Serial.printf("[USV-POWER] SOC<%d%% -> Thu toi & kich hoat Auto Return-To-Home GPS!\n", BAT_SOC_FORCE_RTH_PCT);
    }
  }
  if (reqLeakFailsafe) {
    reqLeakFailsafe = false;
    stopAutoProfiling();
    gridMissionActive   = false;
    virtualAnchorActive = false;
    if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) driveWinch(WINCH_CMD_HOME);
    triggerSirenPattern(SIREN_PAT_LEAK_ALARM, 180000UL, false);
    bool fixOk = false;
    double latSnap = 0.0, lngSnap = 0.0, hLat = 0.0, hLng = 0.0;
    float rollSnap = 0.0f, pitchSnap = 0.0f;
    portENTER_CRITICAL(&dataMux);
    fixOk = gpsFixValid;
    latSnap = gpsLat;
    lngSnap = gpsLng;
    hLat = homeGpsLat;
    hLng = homeGpsLng;
    rollSnap = valRoll;
    pitchSnap = valPitch;
    portEXIT_CRITICAL(&dataMux);
    bool capsized = (fabsf(rollSnap) > 60.0f || fabsf(pitchSnap) > 60.0f);
    float distH = calcGpsDistanceMeters(latSnap, lngSnap, hLat, hLng);
    if (!capsized && !batTier3CutoffActive && !returnHomeActive && fixOk && (hLat != 0.0 || hLng != 0.0) && distH > 4.0f) {
      returnHomeActive   = true;
      headingHoldActive  = true;
      pidHeadingIntegral = 0.0f;
      lastPidTickMs      = 0;
      cmdMotor           = RETURN_HOME_MOTOR_PWM;
    } else if (capsized || !fixOk || (hLat == 0.0 && hLng == 0.0) || !returnHomeActive) {
      returnHomeActive  = false;
      headingHoldActive = false;
      cmdMotor          = 0;
      curMotor          = 0;
      driveMotor(0);
    }
  }
  enforceHardwareMotorSafetyGuard();
  if (core0CmdQueue != nullptr) {
    Core0CmdItem cmdItem;
    while (xQueueReceive(core0CmdQueue, &cmdItem, 0) == pdTRUE) {
      applyIncomingCommand(cmdItem.cmd, -65, 10.0f, cmdItem.isUsb ? "USB" : "4G");
    }
  }
  if (reqEnterDeepSleep) {
    reqEnterDeepSleep = false;
    float batSnap = valVolt3S;
    Serial.printf("[USV-POWER] Pin kiet (%.2fV, %.2fV/cell)! Ngat toan bo tai, luu NVS va vao Deep Sleep %llu giay...\n",
                  batSnap, calcBatteryCellVolt(batSnap, forcedBatteryCells), (unsigned long long)BAT_DEEP_SLEEP_SOLAR_SEC);
    driveMotor(0);
    driveWinch(WINCH_CMD_STOP);
    setYds2mdPwm(0);
    stopSirenPattern();
    digitalWrite(PIN_CO2_TRIGGER, LOW);
    if (PIN_CLEAN_PUMP >= 0)  digitalWrite(PIN_CLEAN_PUMP, LOW);
    if (PIN_SAMPLE_PUMP >= 0) digitalWrite(PIN_SAMPLE_PUMP, LOW);
    if (PIN_PH_PWR_EN >= 0)   digitalWrite(PIN_PH_PWR_EN, LOW);
    if (PIN_TDS_PWR_EN >= 0)  digitalWrite(PIN_TDS_PWR_EN, LOW);
    if (PIN_CAM_PWR_EN >= 0)  digitalWrite(PIN_CAM_PWR_EN, LOW);
    winchServo.detach();
#if USE_DUAL_MOTOR_L298N == 0
    rudderServo.detach();
#endif
    if (wifiOtaActive) {
      if (usvArduinoOtaStarted) {
        ArduinoOTA.end();
        usvArduinoOtaStarted = false;
      }
      usvWebServer.stop();
      MDNS.end();
      wifiOtaActive = false;
    }
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    nvsPrefs.putFloat("last_bat", batSnap);
    nvsPrefs.putDouble("home_lat_d", homeGpsLat);
    nvsPrefs.putDouble("home_lng_d", homeGpsLng);
    nvsPrefs.end();
    if (loraReady) LoRa.sleep();
    if (simModemOnline) {
      Serial2.println("AT+CPOWD=1");
      delay(100);
    }
    gpio_hold_en((gpio_num_t)PIN_CO2_TRIGGER);
    gpio_hold_en((gpio_num_t)PIN_SIREN_BUZZER);
    gpio_hold_en((gpio_num_t)PIN_MOTOR_PWM);
    gpio_hold_en((gpio_num_t)PIN_MOTOR_IN1);
    gpio_hold_en((gpio_num_t)PIN_MOTOR_IN2);
#if USE_DUAL_MOTOR_L298N
    gpio_hold_en((gpio_num_t)PIN_MOTOR_R_PWM);
    gpio_hold_en((gpio_num_t)PIN_MOTOR_R_IN3);
    gpio_hold_en((gpio_num_t)PIN_MOTOR_R_IN4);
#endif
    if (PIN_CLEAN_PUMP >= 0)  gpio_hold_en((gpio_num_t)PIN_CLEAN_PUMP);
    if (PIN_SAMPLE_PUMP >= 0) gpio_hold_en((gpio_num_t)PIN_SAMPLE_PUMP);
    gpio_deep_sleep_hold_en();
    Serial.flush();
    delay(50);
    esp_deep_sleep(BAT_DEEP_SLEEP_SOLAR_SEC * 1000000ULL);
  }

  // 1. Cập nhật máy trạng thái Tời, Đo độ sâu cáp, Công tắc hành trình & Auto đo 3 tầng
  updateWinchAndAutoProfile();

  // 2. Hoàn tất phát LoRa bất đồng bộ & nhận lệnh LoRa qua thanh ghi IRQ phần cứng
  if (loraReady) {
    pollLoRaTxDone();
    if (!isLoraTxBusy()) {
      uint8_t irq = sx1278ReadReg(0x12);
      if (irq & 0x20) {
        // Lỗi HW CRC của SX1278 -> xóa cờ và đưa về RX liên tục ngay
        sx1278WriteReg(0x12, 0x60);
        loraHwCrcErrCnt++;
        LoRa.receive();
      } else if (irq & 0x40) {
        int packetSize = LoRa.parsePacket();
        if (packetSize > 0) {
          char rxBuf[LORA_PACKET_MAX_LEN];
          size_t idx = 0;
          while (LoRa.available() && idx < sizeof(rxBuf) - 1) {
            rxBuf[idx++] = (char)LoRa.read();
          }
          rxBuf[idx] = '\0';
          int rxRssi = LoRa.packetRssi();
          float rxSnr = LoRa.packetSnr();
          while (LoRa.available()) LoRa.read();
          LoRa.receive();

          Serial.printf("[USV-RAW-RX len=%d] RSSI:%d SNR:%.1f | %s\n", packetSize, rxRssi, rxSnr, rxBuf);
          applyIncomingCommand(rxBuf, rxRssi, rxSnr, "LORA");
        } else {
          sx1278WriteReg(0x12, 0x40);
          LoRa.receive();
        }
      }
    }
  }

  // 3. Cơ chế Fail-safe mất sóng điều khiển:
  // 3A. Mất lệnh ngắn (> 2.8s): Dừng khẩn cấp động cơ tránh đâm va trôi tự do & dừng hạ tời (Không hủy Neo Ảo hay Nhiệm vụ lưới Grid hay Gỡ rác)
  now = millis();
  if (!returnHomeActive && !virtualAnchorActive && !gridMissionActive && !reverseDebrisActive && ((long)(now - lastCmdRxTime) > (long)FAILSAFE_TIMEOUT_MS)) {
    if (cmdMotor != 0 || cmdRudder != 90) {
      cmdMotor  = 0;
      curMotor  = 0;
      cmdRudder = 90;
      driveMotor(0);
#if USE_DUAL_MOTOR_L298N == 0
      rudderServo.write(90);
#endif
    }
    if (autoStage == AUTO_STAGE_OFF && winchMode == 1) {
      driveWinch(WINCH_CMD_STOP);
    }
  }

  // 3B. S-05: Mất tín hiệu kép (LoRa > FAILSAFE_RADIO_BLACKOUT_RTH_MS = 30s VÀ 4G Cloud > 30s): Tự động Return-To-Home GPS
  bool loraLost = ((long)(now - lastCmdRxTime) > (long)FAILSAFE_RADIO_BLACKOUT_RTH_MS);
  unsigned long cloudOkSnap = last4gCloudOkMs;
  bool simLost  = (!simModemOnline || !simNetOpen || cloudOkSnap == 0 || ((long)(now - cloudOkSnap) > (long)FAILSAFE_RADIO_BLACKOUT_RTH_MS));
  if (!batTier3CutoffActive && !returnHomeActive && loraLost && simLost) {
    if (gpsFixValid && (homeGpsLat != 0.0 || homeGpsLng != 0.0) && homeDistanceM > 5.0f) {
      virtualAnchorActive = false; // Mất sóng kéo dài -> hủy Neo Ảo để tự động quay về bờ
      returnHomeActive   = true;
      rthState           = RTH_ARMED;
      rthStartMs         = now;
      headingHoldActive  = true;
      pidHeadingIntegral = 0.0f;
      lastPidTickMs      = 0;
      cmdMotor           = RETURN_HOME_MOTOR_PWM;
      if (winchDepthM > 0.05f && winchMode == 0 && !isReliftingFromMud) {
        driveWinch(WINCH_CMD_HOME);
      }
      Serial.printf("[USV-FAILSAFE] Mat song LoRa & 4G > %lus! Tu dong kich hoat Return-To-Home GPS ve (%.5f, %.5f), cach %.1fm\n",
                    (unsigned long)(FAILSAFE_RADIO_BLACKOUT_RTH_MS / 1000UL), homeGpsLat, homeGpsLng, homeDistanceM);
    }
  }
  // Còi báo mất sóng LoRa kéo dài (phát 2 bíp dài mỗi 15s khi đang RTH giúp người đứng bờ nghe định vị tàu về)
  if (loraLost) {
    static unsigned long lastLostLinkSirenMs = 0;
    if (lastLostLinkSirenMs == 0 || (now - lastLostLinkSirenMs >= 15000UL)) {
      lastLostLinkSirenMs = now;
      triggerSirenPattern(SIREN_PAT_LOST_LINK, 1200UL, true);
    }
  }

  // 4. Cập nhật LiDAR 360° YDS2MD-3-1, Wi-Fi Direct UDP/HTTP, Tri-Link Auto-Handover, Failsafe Pin, Còi FSM, PID
  pollYds2mdLidar();
  updateUsvWifiDirectUdp();
  updateUsvTriLinkHandover();
  updateSirenFsm();
  updateMultiTierBatteryFailsafes();
  updateDeadReckoning();
  updateReturnHome();
  updateGridMissionNavigation();
  updateVirtualAnchorDP();
  updateObstacleAvoidance();
  updateReverseDebrisClear();
#if USE_DUAL_MOTOR_L298N
  updateAutopilotHeadingHold();
  updateSmoothDualMotor();
#else
  updateMotorSoftStart();
  updateAutopilotHeadingHold();
#endif
  updateAntiJamProtection();

  // 5. Trả lời PING đo độ trễ RTT, PRF 3 tầng hoặc gửi Telemetry 45 trường (Non-blocking TX)
  bool wifiPrimary = (usvActiveLinkTier == LINK_WIFI_DIRECT);
  if (pendingPongReply) {
    char pongBuf[64];
    int pLen = snprintf(pongBuf, sizeof(pongBuf) - 5, "PONG:%lu,%d,%.1f",
                        (unsigned long)pendingPongId, pendingPongRssi, pendingPongSnr);
    if (pLen > 0) {
      uint8_t pCrc = calcKeyedCRC8(pongBuf, (size_t)pLen);
      snprintf(pongBuf + pLen, 5, "*%02X", pCrc);
      if (wifiPrimary && sendUsvWifiUdpRaw(pongBuf)) {
        pendingPongReply = false;
      } else if (!isLoraTxBusy() && sendLoRaPacketSafe(pongBuf)) {
        pendingPongReply = false;
        Serial.printf("[USV-TX-PONG] %s\n", pongBuf);
      }
    } else {
      pendingPongReply = false;
    }
  }
  if (pendingPrfLoRa) {
    if (wifiPrimary && sendUsvWifiUdpRaw(pendingPrfLoRaBuf)) {
      pendingPrfLoRa = false;
      Serial.printf("[USV-WIFI-PRF] %s (OK)\n", pendingPrfLoRaBuf);
    } else if (!isLoraTxBusy() && sendLoRaPacketSafe(pendingPrfLoRaBuf)) {
      pendingPrfLoRa = false;
      lastLoraTx = now;
      Serial.printf("[USV-TX-PRF] %s (OK)\n", pendingPrfLoRaBuf);
    }
  }
  now = millis();
  LoraProfileDef curLp = getLoraProfileDef(currentLoraProfile);
  unsigned long replyDelayMs = (curLp.bwHz >= 250000UL) ? 10UL : 30UL;
  unsigned long minGapMs     = (curLp.bwHz >= 500000UL) ? 120UL : ((curLp.bwHz >= 250000UL) ? 240UL : 750UL);
  unsigned long effLoraGapMs = wifiPrimary ? TRI_LINK_LORA_STANDBY_MS : loraTxIntervalMs;
  if (!isLoraTxBusy() &&
      ((!wifiPrimary && pendingTelemetryReply && ((long)(now - cmdReceivedAtTick) >= (long)replyDelayMs) && ((long)(now - lastLoraTx) >= (long)minGapMs)) ||
       ((long)(now - lastLoraTx) >= (long)effLoraGapMs))) {
    pendingTelemetryReply = false;
    sendLoRaTelemetry();
  }
  sendUsvEnvFrame();

  // 6. Tự phục hồi LoRa nếu treo SPI
  checkAndRecoverLoRa();
  delay(2);
}
