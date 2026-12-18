#include <WiFi.h>
#include <WebServer.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include <ThreeWire.h>
#include <RtcDS1302.h>
#include <time.h>
#include <LittleFS.h>
#include <esp_timer.h>
#include <math.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <esp_heap_caps.h>

// =========================================================
// MemoryMate BOX CONTROLLER - ESP32-S3-N16R8
// (MANUAL RTC + RSSI DISTANCE + FIRST-CONNECT GUARD + KIRAN SYNC)
// =========================================================

// Wi-Fi Access Point Credentials
const char* AP_SSID = "MemoryMate-S3";
const char* AP_PASS = "12345678";

// MemoryBand Discovery & Connection Tracking
uint8_t bandMacAddress[6] = {0};
bool bandPeerReady = false;
volatile bool bandPeerPending = false;
uint8_t pendingBandMac[6] = {0};
const uint8_t ESPNOW_BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
unsigned long lastDiscoveryBroadcastMs = 0;
const unsigned long DISCOVERY_INTERVAL_MS = 2000;

// First-Connection Guard & Disconnect Notification Config
bool bandEverConnectedThisBoot = false;   // False until first connection after boot
bool bandDisconnectAlertActive = false;   // True only after first connection is later lost
unsigned long firstBandConnectedAtMs = 0;
const unsigned long POST_CONNECT_GRACE_MS = 5000UL;       // Grace window after first connect
const unsigned long BAND_DISCONNECT_TIMEOUT_MS = 15000UL; // 15s without ping -> lost

// RSSI & Distance Estimation (2.4 GHz Log-Distance Path Loss)
volatile int latestBandRssi = 0;
volatile float latestBandDistanceM = -1.0f;
const int RSSI_AT_1M = -52;      // Calibrated RSSI at 1 meter (dBm)
const float PATH_LOSS_N = 2.4f;  // Indoor path-loss exponent (2.0-3.0)

float estimateDistanceMeters(int rssi) {
  if (rssi >= 0 || rssi < -110) return -1.0f;
  float ratio = (float)(RSSI_AT_1M - rssi) / (10.0f * PATH_LOSS_N);
  float dist = powf(10.0f, ratio);
  if (dist < 0.1f) dist = 0.1f;
  if (dist > 50.0f) dist = 50.0f;
  return dist;
}

// Hardware Pin Definitions
const int SERVO_PINS[4] = {15, 16, 18, 17}; // Drawers 1-4
const int VOICE_AUDIO_PIN = 4;           // PWM audio output
const int VOICE_PWM_FREQ = 62500;        // High-frequency PWM carrier
const int VOICE_PWM_RESOLUTION = 8;      // 8-bit audio duty cycle
const int PIR_PIN       = 47;           // Motion detection sensor (HC-SR501)
const int BUZZER_PIN    = 1;           // Buzzer while waiting for PIR / disconnect alert
const int RTC_RST_PIN   = 8;            // DS1302 CE / RST
const int RTC_DAT_PIN   = 9;            // DS1302 IO / DAT
const int RTC_CLK_PIN   = 10;            // DS1302 SCLK / CLK

// Default & Per-Drawer Fine-Tuned Servo Angles (Stored in Flash)
const int DEFAULT_SERVO_CLOSED_ANGLE = 140;
const int DEFAULT_SERVO_OPEN_ANGLE   = 70;
int servoClosedAngles[4] = {140, 140, 140, 140};
int servoOpenAngles[4]   = {70,  70,  70,  70};

// Slow Step Parameters & Direct 50 Hz LEDC PWM Control
const int SERVO_STEP_DEG     = 4;
const unsigned long SERVO_STEP_PAUSE_MS = 35;
const uint32_t SERVO_MIN_PULSE_US = 500;
const uint32_t SERVO_MAX_PULSE_US = 2500;
const int SERVO_PWM_FREQ = 50;
const int SERVO_PWM_RES_BITS = 14;
bool servoReady[4] = {false, false, false, false};
int currentServoAngle[4] = {140, 140, 140, 140};

// Hardware Objects
WebServer server(80);
Preferences prefs;
ThreeWire myWire(RTC_DAT_PIN, RTC_CLK_PIN, RTC_RST_PIN);
RtcDS1302<ThreeWire> Rtc(myWire);

// ST7735 1.8-inch TFT — confirmed wiring
const int TFT_SCLK_PIN = 21;
const int TFT_MOSI_PIN = 41;
const int TFT_DC_PIN   = 38;
const int TFT_RST_PIN  = 39;
const int TFT_CS_PIN   = 40;
const uint16_t MM_NAVY = 0x000F;
const uint16_t MM_LIGHTGREY = 0xC618;
const uint16_t MM_ORANGE = 0xFD20;
const uint16_t MM_DARKGREY = 0x7BEF;

Adafruit_ST7735 statusTft(&SPI, TFT_CS_PIN, TFT_DC_PIN, TFT_RST_PIN);
bool statusTftReady = false;
unsigned long lastTftRefreshMs = 0;
uint8_t statusPage = 0;
unsigned long lastStatusPageChangeMs = 0;

// LittleFS is mounted once during boot and remains mounted.
bool filesystemReady = false;

// Voice reminder files (16 kHz, mono, PCM16 WAV)
File voiceUploadFile;
bool voiceUploadOk = false;
String voiceUploadError = "";
size_t voiceUploadBytes = 0;
const size_t MAX_VOICE_FILE_BYTES = 1500000;
uint8_t voiceUploadHeader[44] = {0};
size_t voiceUploadHeaderBytes = 0;
bool voiceUploadHeaderValidated = false;
int voiceUploadDrawer = 0;
String voiceUploadTempPath = "";
String voiceUploadFinalPath = "";

TaskHandle_t voicePlaybackTaskHandle = nullptr;
volatile int requestedVoiceDrawer = -1;
volatile bool stopVoicePlayback = false;


// These state variables are defined later in the firmware.
// Forward declarations let the TFT dashboard read them safely here.
extern unsigned long lastWatchSeen;
extern bool pirReady;
extern bool alarmActive;
extern int activeAlarmDrawer;

// =========================================================
// TFT STATUS DASHBOARD
// =========================================================

void initStatusDisplay() {
  SPI.begin(TFT_SCLK_PIN, -1, TFT_MOSI_PIN, TFT_CS_PIN);
  statusTft.initR(INITR_BLACKTAB); // Common 128x160 ST7735 red-board profile
  statusTft.setRotation(0);
  statusTft.setTextWrap(false);
  statusTft.fillScreen(ST77XX_BLACK);
  statusTft.setTextSize(1);
  statusTft.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
  statusTft.setCursor(12, 12);
  statusTft.print("MEMORYMATE");
  statusTft.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
  statusTft.setCursor(12, 30);
  statusTft.print("Starting system...");
  statusTft.drawRect(8, 52, 112, 8, ST77XX_BLUE);
  statusTft.fillRect(10, 54, 20, 4, ST77XX_CYAN);
  statusTftReady = true;
}

void drawDashboardHeader(const char* pageName) {
  statusTft.fillScreen(ST77XX_BLACK);
  statusTft.fillRect(0, 0, 128, 17, MM_NAVY);
  statusTft.setTextSize(1);
  statusTft.setTextColor(ST77XX_CYAN, MM_NAVY);
  statusTft.setCursor(3, 5);
  statusTft.print("MEMORYMATE");
  statusTft.setTextColor(ST77XX_YELLOW, MM_NAVY);
  statusTft.setCursor(91, 5);
  statusTft.print(pageName);
  statusTft.drawFastHLine(0, 18, 128, ST77XX_BLUE);
}

void drawStatusLine(int y, const char* label, const String& value,
                    uint16_t valueColor = ST77XX_WHITE) {
  statusTft.setTextColor(MM_LIGHTGREY, ST77XX_BLACK);
  statusTft.setCursor(3, y);
  statusTft.print(label);
  statusTft.setTextColor(valueColor, ST77XX_BLACK);
  statusTft.setCursor(67, y);
  statusTft.print(value);
}

void updateStatusDisplay() {
  if (!statusTftReady || millis() - lastTftRefreshMs < 1000) return;
  lastTftRefreshMs = millis();

  // Rotate between live status and memory/system statistics every 5 seconds.
  if (millis() - lastStatusPageChangeMs >= 5000) {
    lastStatusPageChangeMs = millis();
    statusPage = (statusPage + 1) % 2;
  }

  if (statusPage == 0) {
    drawDashboardHeader("STATUS");

    RtcDateTime now = Rtc.GetDateTime();
    char timeText[16] = "--:--:--";
    char dateText[20] = "Clock unavailable";
    if (now.IsValid()) {
      snprintf(timeText, sizeof(timeText), "%02u:%02u:%02u",
               now.Hour(), now.Minute(), now.Second());
      snprintf(dateText, sizeof(dateText), "%02u/%02u/%04u",
               now.Day(), now.Month(), now.Year());
    }

    statusTft.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    statusTft.setTextSize(2);
    statusTft.setCursor(5, 25);
    statusTft.print(timeText);
    statusTft.setTextSize(1);
    statusTft.setTextColor(MM_LIGHTGREY, ST77XX_BLACK);
    statusTft.setCursor(5, 48);
    statusTft.print(dateText);

    bool bandConnected = bandPeerReady && lastWatchSeen > 0 &&
                         (millis() - lastWatchSeen < BAND_DISCONNECT_TIMEOUT_MS);
    drawStatusLine(67, "WiFi AP", "MemoryMate-S3", ST77XX_GREEN);
    drawStatusLine(81, "MemoryBand", bandConnected ? "CONNECTED" : "SEARCHING",
                   bandConnected ? ST77XX_GREEN : ST77XX_YELLOW);
    drawStatusLine(95, "PIR sensor", pirReady ? "READY" : "WARMING UP",
                   pirReady ? ST77XX_GREEN : ST77XX_YELLOW);

    String doseState = alarmActive
      ? ("DRAWER " + String(activeAlarmDrawer + 1))
      : "IDLE";
    drawStatusLine(109, "Dose cycle", doseState,
                   alarmActive ? MM_ORANGE : ST77XX_GREEN);

    drawStatusLine(123, "Voice files", filesystemReady ? "FILESYSTEM OK" : "FS ERROR",
                   filesystemReady ? ST77XX_GREEN : ST77XX_RED);
    statusTft.drawFastHLine(3, 140, 122, MM_DARKGREY);
    statusTft.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
    statusTft.setCursor(3, 148);
    statusTft.print("Live device monitor");
  } else {
    drawDashboardHeader("SYSTEM");

    size_t heapFree = ESP.getFreeHeap();
    size_t heapMin = ESP.getMinFreeHeap();
    size_t psramFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t psramTotal = ESP.getPsramSize();
    size_t fsUsed = filesystemReady ? LittleFS.usedBytes() : 0;
    size_t fsTotal = filesystemReady ? LittleFS.totalBytes() : 0;

    drawStatusLine(27, "RAM free", String(heapFree / 1024) + " KB",
                   heapFree > 40000 ? ST77XX_GREEN : MM_ORANGE);
    drawStatusLine(41, "RAM minimum", String(heapMin / 1024) + " KB");
    drawStatusLine(55, "PSRAM free", String(psramFree / 1024) + " KB",
                   psramFree > 256000 ? ST77XX_GREEN : MM_ORANGE);
    drawStatusLine(69, "PSRAM total", String(psramTotal / 1024) + " KB");

    String fsText = filesystemReady
      ? (String(fsUsed / 1024) + "/" + String(fsTotal / 1024) + " KB")
      : "NOT MOUNTED";
    drawStatusLine(83, "LittleFS", fsText,
                   filesystemReady ? ST77XX_GREEN : ST77XX_RED);

    drawStatusLine(97, "CPU", String(ESP.getCpuFreqMHz()) + " MHz");
    drawStatusLine(111, "Uptime", String(millis() / 60000UL) + " min");
    drawStatusLine(125, "WiFi clients", String(WiFi.softAPgetStationNum()));

    statusTft.drawFastHLine(3, 140, 122, MM_DARKGREY);
    statusTft.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
    statusTft.setCursor(3, 148);
    statusTft.print("Stats refresh every 1s");
  }
}

void playVoiceFileTask(void* parameter) {
  const uint32_t sampleRate = 16000;
  const uint32_t samplePeriodUs = 1000000UL / sampleRate;
  uint8_t audioBuffer[512];

  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int drawer = requestedVoiceDrawer;
    if (drawer < 0 || drawer > 3) continue;

    String path = "/voice" + String(drawer + 1) + ".wav";
    if (!filesystemReady || !LittleFS.exists(path)) {
      Serial.printf("No voice reminder saved for Drawer %d\n", drawer + 1);
      continue;
    }

    File audioFile = LittleFS.open(path, "r");
    if (!audioFile || audioFile.size() <= 44 || !audioFile.seek(44)) {
      Serial.printf("Could not read voice reminder for Drawer %d\n", drawer + 1);
      if (audioFile) audioFile.close();
      continue;
    }

    Serial.printf("Playing voice reminder for Drawer %d\n", drawer + 1);
    stopVoicePlayback = false;
    int64_t nextSampleUs = esp_timer_get_time();

    while (audioFile.available() >= 2 && !stopVoicePlayback) {
      size_t bytesRead = audioFile.read(audioBuffer, sizeof(audioBuffer));
      if (bytesRead < 2) break;

      for (size_t i = 0; i + 1 < bytesRead; i += 2) {
        if (stopVoicePlayback) break;

        int16_t pcmSample = (int16_t)((uint16_t)audioBuffer[i] |
                                     ((uint16_t)audioBuffer[i + 1] << 8));
        uint8_t pwmSample = (uint8_t)(((int32_t)pcmSample + 32768) >> 8);
        ledcWrite(VOICE_AUDIO_PIN, pwmSample);

        nextSampleUs += samplePeriodUs;
        while (esp_timer_get_time() < nextSampleUs) {
          taskYIELD();
        }
      }
    }

    ledcWrite(VOICE_AUDIO_PIN, 128);
    audioFile.close();
    Serial.printf("Voice reminder finished for Drawer %d\n", drawer + 1);
  }
}

void startVoicePlayback(int drawerIndex) {
  if (drawerIndex < 0 || drawerIndex > 3) return;
  requestedVoiceDrawer = drawerIndex;
  stopVoicePlayback = true;
  if (voicePlaybackTaskHandle != nullptr) {
    xTaskNotifyGive(voicePlaybackTaskHandle);
  }
}

// =========================================================
// ESP-NOW PACKET STRUCTURE (MATCHES MemoryBand)
// =========================================================
typedef struct struct_message {
  char command[32];
  uint32_t alarmId;
  int16_t rssi;
  float estDistanceM;
} struct_message;

struct_message outgoingData;
esp_now_peer_info_t peerInfo;

// Regimen Data Structure for Each Drawer (1-4)
struct DrawerSlot {
  bool active;
  String medName;
  int pillsPerDose;
  String dayPattern;     // "daily", "alternate", "weekly", "custom_days"
  int dayInterval;       // Every N days
  String dailyMode;      // "fixed_times" or "hourly_interval"
  int dosesPerDay;       // 1-4
  String times[4];       // "HH:MM"
  String firstDoseTime;  // "HH:MM"
  int hourInterval;      // Every X hours
  int initialPillsPutIn; // Pills loaded when schedule was saved
  int pillsLoaded;       // Current remaining pills
  int courseDays;        // Total duration in days
  uint32_t startEpochDay;// Day index when saved
  String lastDispensedHM;// "HH:MM" last triggered
};

DrawerSlot slots[4];

// Explicit prototypes after DrawerSlot definition so Arduino IDE does not reorder them early
bool isTimeMatch(const DrawerSlot& s, int curH, int curM, const String& curHM);
float computeSlotDailyDosage(const DrawerSlot& s);

float computeSlotDailyDosage(const DrawerSlot& s) {
  if (!s.active) return 0.0f;
  int dosesOnActiveDay = 1;
  if (s.dailyMode == "fixed_times") {
    dosesOnActiveDay = max(1, s.dosesPerDay);
  } else {
    int hrs = max(1, s.hourInterval);
    dosesOnActiveDay = max(1, 24 / hrs);
  }
  float pillsOnActiveDay = (float)(dosesOnActiveDay * max(1, s.pillsPerDose));
  int intervalDays = max(1, s.dayInterval);
  return pillsOnActiveDay / (float)intervalDays;
}

// Disconnect Event Ring Buffer (Synced to thekiran.in by browser)
struct BandEvent {
  uint32_t seq;
  String eventType;     // "BAND_CONNECTED" or "BAND_DISCONNECTED"
  String rtcTimestamp;
  int lastRssi;
  float lastDistanceM;
};

const int MAX_BAND_EVENTS = 12;
BandEvent bandEvents[MAX_BAND_EVENTS];
int bandEventCount = 0;
uint32_t nextEventSeq = 1;

// System State
unsigned long lastWatchSeen = 0;
bool alarmActive = false;
int activeAlarmDrawer = -1;
bool motionDetectedForAlarm = false;
bool drawerOpenedForAlarm = false;
unsigned long firstMotionDetectedMs = 0;
unsigned long drawerClosedAtMs = 0;
const unsigned long DRAWER_CLOSE_DELAY_MS = 10000UL;
const unsigned long STOP_ACK_GRACE_MS     = 2500UL;
uint32_t lastCheckedMinuteKey = UINT32_MAX;

// PIR Test State
bool testWaitingForPir = false;
int testTargetDrawer = -1;
bool testDrawerOpened = false;
unsigned long testOpenedAtMs = 0;
const unsigned long TEST_DRAWER_OPEN_MS = 1500UL;

// Buzzer State
bool buzzerState = false;
unsigned long lastBuzzerToggleMs = 0;
const unsigned long BUZZER_ON_MS  = 250UL;
const unsigned long BUZZER_OFF_MS = 750UL;

// Active Dose Cycle State
bool pendingDose[4] = {false, false, false, false};
uint32_t nextAlarmId = 1;
uint32_t activeAlarmId = 0;
volatile bool ringAckReceived = false;
volatile bool stopAckReceived = false;
volatile uint32_t ringAckAlarmId = 0;
volatile uint32_t stopAckAlarmId = 0;
bool ringAckedForActiveAlarm = false;
bool stopAckedForActiveAlarm = false;
bool drawerClosedForActiveAlarm = false;
unsigned long lastRingSendMs = 0;
unsigned long lastStopSendMs = 0;
const unsigned long RING_RETRY_INTERVAL_MS = 1000UL;
const unsigned long STOP_RETRY_INTERVAL_MS = 500UL;

// HC-SR501 Warm-up & Debounce
const unsigned long PIR_WARMUP_MS = 60000UL;
const unsigned long PIR_ARM_LOW_MS = 2000UL;
const unsigned long PIR_STABLE_HIGH_MS = 150UL;
unsigned long pirWarmupStartedMs = 0;
unsigned long pirLowSinceMs = 0;
bool pirReady = false;
unsigned long pirHighSinceMs = 0;

// =========================================================
// RTC & EVENT LOGGING HELPERS
// =========================================================

String getRtcFormattedString() {
  RtcDateTime now = Rtc.GetDateTime();
  if (!now.IsValid()) {
    return "RTC Invalid";
  }
  char buf[24];
  snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u",
           now.Year(), now.Month(), now.Day(),
           now.Hour(), now.Minute(), now.Second());
  return String(buf);
}

void recordBandEvent(const String& type) {
  if (bandEventCount >= MAX_BAND_EVENTS) {
    for (int i = 1; i < MAX_BAND_EVENTS; i++) {
      bandEvents[i - 1] = bandEvents[i];
    }
    bandEventCount = MAX_BAND_EVENTS - 1;
  }
  BandEvent& ev = bandEvents[bandEventCount++];
  ev.seq = nextEventSeq++;
  ev.eventType = type;
  ev.rtcTimestamp = getRtcFormattedString();
  ev.lastRssi = latestBandRssi;
  ev.lastDistanceM = latestBandDistanceM;

  Serial.printf("[BAND EVENT #%lu] %s at %s | RSSI: %d dBm | Est Dist: %.2f m\n",
                (unsigned long)ev.seq, ev.eventType.c_str(), ev.rtcTimestamp.c_str(),
                ev.lastRssi, ev.lastDistanceM);
}

// =========================================================
// HARDWARE & ESP-NOW HELPERS
// =========================================================

void setBuzzerOutput(bool on) {
  buzzerState = on;
  digitalWrite(BUZZER_PIN, on ? HIGH : LOW);
}

void beepBox(int count, int durationMs) {
  bool prevState = buzzerState;
  for (int i = 0; i < count; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(durationMs);
    digitalWrite(BUZZER_PIN, LOW);
    if (i + 1 < count) {
      delay(durationMs);
    }
  }
  digitalWrite(BUZZER_PIN, prevState ? HIGH : LOW);
}

void serviceWaitingMotionBuzzer(unsigned long nowMs) {
  bool shouldSound = (alarmActive && !motionDetectedForAlarm) ||
                     (testWaitingForPir && !testDrawerOpened);
  if (!shouldSound) {
    if (buzzerState) {
      setBuzzerOutput(false);
    }
    return;
  }

  unsigned long elapsed = nowMs - lastBuzzerToggleMs;
  if (buzzerState) {
    if (elapsed >= BUZZER_ON_MS) {
      setBuzzerOutput(false);
      lastBuzzerToggleMs = nowMs;
    }
  } else {
    if (lastBuzzerToggleMs == 0 || elapsed >= BUZZER_OFF_MS) {
      setBuzzerOutput(true);
      lastBuzzerToggleMs = nowMs;
    }
  }
}

bool isStablePirMotionDetected(unsigned long nowMs) {
  if (!pirReady) {
    pirHighSinceMs = 0;
    return false;
  }
  if (digitalRead(PIR_PIN) == HIGH) {
    if (pirHighSinceMs == 0) pirHighSinceMs = nowMs;
    if (nowMs - pirHighSinceMs >= PIR_STABLE_HIGH_MS) {
      return true;
    }
  } else {
    pirHighSinceMs = 0;
  }
  return false;
}

uint32_t angleToPulseUs(int angle) {
  int clamped = constrain(angle, 0, 180);
  return SERVO_MIN_PULSE_US +
         ((uint32_t)clamped * (SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US)) / 180UL;
}

void writeDrawerAngleImmediate(int index, int angle) {
  if (index < 0 || index > 3 || !servoReady[index]) return;
  int clamped = constrain(angle, 0, 180);
  uint32_t pulseUs = angleToPulseUs(clamped);
  const uint32_t periodUs = 1000000UL / SERVO_PWM_FREQ;
  const uint32_t maxDuty = (1UL << SERVO_PWM_RES_BITS) - 1;
  uint32_t duty = (pulseUs * maxDuty) / periodUs;
  ledcWrite(SERVO_PINS[index], duty);
  currentServoAngle[index] = clamped;
}

void moveDrawerGradually(int index, int targetAngle, int stepDeg = SERVO_STEP_DEG, unsigned long stepPauseMs = SERVO_STEP_PAUSE_MS) {
  if (index < 0 || index > 3 || !servoReady[index]) return;
  int target = constrain(targetAngle, 0, 180);
  int step = max(1, stepDeg);
  int pos = currentServoAngle[index];

  while (pos != target) {
    server.handleClient();
    if (pos < target) {
      pos += step;
      if (pos > target) pos = target;
    } else {
      pos -= step;
      if (pos < target) pos = target;
    }
    writeDrawerAngleImmediate(index, pos);
    delay(stepPauseMs);
  }
}

void sendEspNowPacket(const uint8_t* destination, const char* cmd, uint32_t alarmId = 0) {
  memset(&outgoingData, 0, sizeof(outgoingData));
  strncpy(outgoingData.command, cmd, sizeof(outgoingData.command) - 1);
  outgoingData.alarmId = alarmId;
  outgoingData.rssi = (int16_t)latestBandRssi;
  outgoingData.estDistanceM = latestBandDistanceM;
  esp_now_send(destination, (const uint8_t*)&outgoingData, sizeof(outgoingData));
}

void sendToBand(const char* cmd) {
  if (!bandPeerReady) {
    Serial.println("MemoryBand not paired yet; command will retry after discovery.");
    return;
  }
  sendEspNowPacket(bandMacAddress, cmd);
}

void sendDoseCommand(const char* cmd, uint32_t alarmId) {
  if (!bandPeerReady) {
    Serial.println("MemoryBand not paired; dose command will retry after discovery.");
    return;
  }
  sendEspNowPacket(bandMacAddress, cmd, alarmId);
}

bool addBandPeer(const uint8_t* mac) {
  if (esp_now_is_peer_exist(mac)) return true;
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = 1;
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  esp_err_t result = esp_now_add_peer(&peer);
  return result == ESP_OK || result == ESP_ERR_ESPNOW_EXIST;
}

void onBandConnected(const uint8_t* mac) {
  bool wasDisconnected = bandDisconnectAlertActive;
  bool firstTime = !bandEverConnectedThisBoot;

  bandPeerReady = true;
  bandEverConnectedThisBoot = true;
  bandDisconnectAlertActive = false;
  lastWatchSeen = millis();
  if (firstTime) {
    firstBandConnectedAtMs = lastWatchSeen;
  }

  Serial.printf("MemoryBand paired: %02X:%02X:%02X:%02X:%02X:%02X (firstBootConnect=%s)\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                firstTime ? "YES" : "NO");

  if (wasDisconnected || firstTime) {
    recordBandEvent("BAND_CONNECTED");
  }

  sendToBand("BOX_HELLO");
  if (alarmActive) {
    if (motionDetectedForAlarm) {
      stopAckedForActiveAlarm = false;
      lastStopSendMs = 0;
    } else {
      ringAckedForActiveAlarm = false;
      lastRingSendMs = 0;
    }
  }
}

void processPendingBandPeer() {
  if (!bandPeerPending) return;
  uint8_t mac[6];
  noInterrupts();
  memcpy(mac, pendingBandMac, 6);
  bandPeerPending = false;
  interrupts();
  if (addBandPeer(mac)) {
    memcpy(bandMacAddress, mac, 6);
    onBandConnected(mac);
  }
}

void openDrawer(int index, bool slow = true) {
  if (index < 0 || index > 3) return;
  int targetAngle = servoOpenAngles[index];
  Serial.printf("Opening Drawer %d on GPIO %d -> %d deg (%s)\n",
                index + 1, SERVO_PINS[index], targetAngle, slow ? "slow" : "immediate");
  if (slow) moveDrawerGradually(index, targetAngle);
  else writeDrawerAngleImmediate(index, targetAngle);
}

void closeDrawer(int index, bool slow = true) {
  if (index < 0 || index > 3) return;
  int targetAngle = servoClosedAngles[index];
  Serial.printf("Closing Drawer %d on GPIO %d -> %d deg (%s)\n",
                index + 1, SERVO_PINS[index], targetAngle, slow ? "slow" : "immediate");
  if (slow) moveDrawerGradually(index, targetAngle);
  else writeDrawerAngleImmediate(index, targetAngle);
}

// ESP-NOW Receive Callback (ESP32 Arduino Core v3.x)
void OnDataRecv(const esp_now_recv_info_t* recv_info, const uint8_t* dataBytes, int len) {
  if (recv_info == nullptr || dataBytes == nullptr || len != (int)sizeof(struct_message)) return;
  struct_message packet = {};
  memcpy(&packet, dataBytes, sizeof(packet));
  packet.command[sizeof(packet.command) - 1] = '\0';

  int rxRssi = 0;
  if (recv_info->rx_ctrl != nullptr && recv_info->rx_ctrl->rssi < 0) {
    rxRssi = recv_info->rx_ctrl->rssi;
  } else if (packet.rssi < 0) {
    rxRssi = packet.rssi;
  }
  if (rxRssi < 0) {
    latestBandRssi = rxRssi;
    latestBandDistanceM = estimateDistanceMeters(rxRssi);
  }

  if (strcmp(packet.command, "WATCH_HELLO") == 0) {
    memcpy((void*)pendingBandMac, recv_info->src_addr, 6);
    bandPeerPending = true;
  } else if (strcmp(packet.command, "WATCH_PING") == 0) {
    lastWatchSeen = millis();
    if (!bandPeerReady) {
      memcpy((void*)pendingBandMac, recv_info->src_addr, 6);
      bandPeerPending = true;
    }
  } else if (strcmp(packet.command, "RING_ACK") == 0) {
    lastWatchSeen = millis();
    ringAckAlarmId = packet.alarmId;
    ringAckReceived = true;
  } else if (strcmp(packet.command, "STOP_ACK") == 0) {
    lastWatchSeen = millis();
    stopAckAlarmId = packet.alarmId;
    stopAckReceived = true;
  }
}

void OnDataSent(const wifi_tx_info_t* tx_info, esp_now_send_status_t status) {
  (void)tx_info;
  (void)status;
}

// =========================================================
// MANUAL RTC TIME & FLASH STORAGE (PREFERENCES)
// =========================================================

bool setManualRtcDateTime(int year, int month, int day, int hour, int minute, int second) {
  if (year < 2020 || year > 2099 ||
      month < 1 || month > 12 ||
      day < 1 || day > 31 ||
      hour < 0 || hour > 23 ||
      minute < 0 || minute > 59 ||
      second < 0 || second > 59) {
    Serial.printf("Manual RTC rejected: out-of-range %04d-%02d-%02d %02d:%02d:%02d\n",
                  year, month, day, hour, minute, second);
    return false;
  }

  if (Rtc.GetIsWriteProtected()) Rtc.SetIsWriteProtected(false);
  if (!Rtc.GetIsRunning()) Rtc.SetIsRunning(true);

  RtcDateTime dt((uint16_t)year, (uint8_t)month, (uint8_t)day,
                 (uint8_t)hour, (uint8_t)minute, (uint8_t)second);
  if (!dt.IsValid()) {
    Serial.println("Manual RTC failed: invalid calendar date/time.");
    return false;
  }

  Rtc.SetDateTime(dt);
  lastCheckedMinuteKey = UINT32_MAX;
  for (int i = 0; i < 4; i++) {
    slots[i].lastDispensedHM = "";
  }
  Serial.printf("Manual RTC set -> %s (Valid: %s)\n",
                getRtcFormattedString().c_str(),
                Rtc.GetDateTime().IsValid() ? "YES" : "NO");
  return Rtc.GetDateTime().IsValid();
}

String jsonEscape(const String& s) {
  String out = "";
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s.charAt(i);
    if (c == '\\') out += "\\\\";
    else if (c == '\"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else out += c;
  }
  return out;
}

uint32_t getCurrentEpochDay() {
  RtcDateTime now = Rtc.GetDateTime();
  if (!now.IsValid()) return millis() / 86400000UL;
  return now.TotalSeconds() / 86400UL;
}

void saveServoAnglesToFlash() {
  prefs.begin("servoAngles", false);
  for (int i = 0; i < 4; i++) {
    prefs.putInt(("c" + String(i)).c_str(), servoClosedAngles[i]);
    prefs.putInt(("o" + String(i)).c_str(), servoOpenAngles[i]);
  }
  prefs.end();
}

void loadServoAnglesFromFlash() {
  prefs.begin("servoAngles", true);
  for (int i = 0; i < 4; i++) {
    servoClosedAngles[i] = constrain(prefs.getInt(("c" + String(i)).c_str(), DEFAULT_SERVO_CLOSED_ANGLE), 0, 180);
    servoOpenAngles[i]   = constrain(prefs.getInt(("o" + String(i)).c_str(), DEFAULT_SERVO_OPEN_ANGLE), 0, 180);
    currentServoAngle[i] = servoClosedAngles[i];
  }
  prefs.end();
}

void saveSlotToFlash(int idx) {
  String ns = "slot" + String(idx);
  prefs.begin(ns.c_str(), false);
  prefs.putBool("active", slots[idx].active);
  prefs.putString("medName", slots[idx].medName);
  prefs.putInt("ppDose", slots[idx].pillsPerDose);
  prefs.putString("dPat", slots[idx].dayPattern);
  prefs.putInt("dInt", slots[idx].dayInterval);
  prefs.putString("dMode", slots[idx].dailyMode);
  prefs.putInt("dpDay", slots[idx].dosesPerDay);
  for (int t = 0; t < 4; t++) {
    prefs.putString(("t" + String(t)).c_str(), slots[idx].times[t]);
  }
  prefs.putString("fTime", slots[idx].firstDoseTime);
  prefs.putInt("hInt", slots[idx].hourInterval);
  prefs.putInt("initLoad", slots[idx].initialPillsPutIn);
  prefs.putInt("loaded", slots[idx].pillsLoaded);
  prefs.putInt("cDays", slots[idx].courseDays);
  prefs.putUInt("sDay", slots[idx].startEpochDay);
  prefs.end();
}

void loadAllSlotsFromFlash() {
  for (int idx = 0; idx < 4; idx++) {
    String ns = "slot" + String(idx);
    prefs.begin(ns.c_str(), true);
    slots[idx].active            = prefs.getBool("active", false);
    slots[idx].medName           = prefs.getString("medName", "");
    slots[idx].pillsPerDose      = prefs.getInt("ppDose", 1);
    slots[idx].dayPattern        = prefs.getString("dPat", "daily");
    slots[idx].dayInterval       = prefs.getInt("dInt", 1);
    slots[idx].dailyMode         = prefs.getString("dMode", "fixed_times");
    slots[idx].dosesPerDay       = prefs.getInt("dpDay", 1);
    for (int t = 0; t < 4; t++) {
      slots[idx].times[t]        = prefs.getString(("t" + String(t)).c_str(), "08:00");
    }
    slots[idx].firstDoseTime     = prefs.getString("fTime", "08:00");
    slots[idx].hourInterval      = prefs.getInt("hInt", 6);
    slots[idx].pillsLoaded       = prefs.getInt("loaded", 0);
    slots[idx].initialPillsPutIn = prefs.getInt("initLoad", slots[idx].pillsLoaded);
    slots[idx].courseDays        = prefs.getInt("cDays", 7);
    slots[idx].startEpochDay     = prefs.getUInt("sDay", 0);
    slots[idx].lastDispensedHM   = "";
    prefs.end();
  }
}

// =========================================================
// WEB DASHBOARD HTML
// =========================================================

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>MemoryMate + MemoryBand Control Panel</title>
  <style>
    * { box-sizing: border-box; font-family: system-ui, -apple-system, sans-serif; }
    body { margin: 0; padding: 18px; background: #120822; color: #ffffff; }
    .container { max-width: 560px; margin: 0 auto; }
    .header {
      background: linear-gradient(135deg, #4c1d95, #2e1065);
      border: 2px solid #facc15;
      border-radius: 16px;
      padding: 18px 20px;
      margin-bottom: 14px;
      display: flex;
      justify-content: space-between;
      align-items: center;
      flex-wrap: wrap;
      gap: 10px;
    }
    .header h1 { margin: 0; font-size: 22px; color: #facc15; }
    .subtitle { font-size: 12px; color: #e9d5ff; display: block; margin-top: 2px; }
    .rtc-box {
      text-align: right;
      background: #1e1035;
      border: 1px solid #a855f7;
      border-radius: 10px;
      padding: 8px 12px;
    }
    .rtc-label { font-size: 10px; text-transform: uppercase; letter-spacing: 0.6px; color: #d8b4fe; display: block; }
    .rtc-value { font-size: 13px; font-weight: 800; color: #fde047; font-variant-numeric: tabular-nums; }
    .badge {
      background: #facc15;
      color: #1e1035;
      font-weight: 800;
      font-size: 12px;
      padding: 6px 12px;
      border-radius: 999px;
    }
    .alarm-banner {
      background: #3b0764;
      border: 2px solid #facc15;
      border-radius: 14px;
      padding: 14px 16px;
      margin-bottom: 12px;
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 12px;
      box-shadow: 0 0 20px rgba(250, 204, 21, 0.25);
    }
    .alarm-banner.ringing {
      background: #450a0a;
      border-color: #f87171;
      animation: pulseAlarm 1s infinite;
    }
    @keyframes pulseAlarm {
      0%, 100% { box-shadow: 0 0 12px rgba(248, 113, 113, 0.35); }
      50% { box-shadow: 0 0 24px rgba(250, 204, 21, 0.65); }
    }
    .alarm-title { font-size: 14px; font-weight: 800; color: #fde047; margin-bottom: 3px; }
    .alarm-detail { font-size: 12px; color: #f3e8ff; line-height: 1.4; }
    .alarm-pill {
      background: #facc15;
      color: #1e1035;
      font-size: 11px;
      font-weight: 800;
      padding: 5px 10px;
      border-radius: 999px;
      white-space: nowrap;
    }
    .card {
      background: #1e1035;
      border: 1px solid #6b21a8;
      border-radius: 16px;
      padding: 20px;
      margin-bottom: 16px;
      box-shadow: 0 8px 24px rgba(0, 0, 0, 0.35);
    }
    .section-title {
      margin: 18px 0 12px;
      padding-bottom: 6px;
      border-bottom: 1px solid #581c87;
      color: #fde047;
      font-size: 14px;
      font-weight: 700;
      text-transform: uppercase;
      letter-spacing: 0.5px;
    }
    .section-title:first-child { margin-top: 0; }
    label { display: block; font-size: 13px; font-weight: 600; color: #e9d5ff; margin-bottom: 6px; }
    input, select {
      width: 100%;
      padding: 10px 12px;
      margin-bottom: 14px;
      border-radius: 8px;
      border: 1px solid #7e22ce;
      background: #2e1065;
      color: #ffffff;
      font-size: 14px;
      outline: none;
    }
    input:focus, select:focus { border-color: #facc15; }
    .row { display: flex; gap: 12px; }
    .col { flex: 1; }
    .sub-box {
      background: #280e54;
      border: 1px dashed #9333ea;
      border-radius: 10px;
      padding: 12px;
      margin-bottom: 14px;
    }
    .angle-grid {
      display: grid;
      grid-template-columns: 1.2fr 1fr 1fr auto;
      gap: 8px;
      align-items: center;
      margin-bottom: 8px;
    }
    .angle-grid input { margin-bottom: 0; padding: 8px; }
    .angle-label { font-size: 12px; font-weight: 700; color: #f3e8ff; }
    .btn-mini {
      padding: 8px 10px;
      border: 1px solid #facc15;
      border-radius: 8px;
      background: #4c1d95;
      color: #fde047;
      font-weight: 700;
      font-size: 12px;
      cursor: pointer;
    }
    .summary-banner {
      background: #2e1065;
      border-left: 4px solid #facc15;
      padding: 12px 14px;
      border-radius: 8px;
      margin: 14px 0 18px;
      font-size: 13px;
      color: #f3e8ff;
      line-height: 1.5;
    }
    .summary-banner strong { color: #facc15; }
    .btn-yellow {
      width: 100%;
      padding: 14px;
      border: none;
      border-radius: 10px;
      background: #facc15;
      color: #1e1035;
      font-weight: 800;
      font-size: 15px;
      cursor: pointer;
      box-shadow: 0 4px 14px rgba(250, 204, 21, 0.35);
    }
    .btn-purple {
      width: 100%;
      padding: 12px;
      margin-top: 10px;
      border: 1px solid #c084fc;
      border-radius: 10px;
      background: #581c87;
      color: #ffffff;
      font-weight: 700;
      font-size: 14px;
      cursor: pointer;
    }
    .hidden { display: none; }
  </style>
</head>
<body>
  <div class="container">
    <div class="header">
      <div>
        <h1>MemoryMate Controller</h1>
        <span class="subtitle">Manual RTC + RSSI Distance + Alarm</span>
      </div>
      <div class="rtc-box">
        <span class="rtc-label">RTC Clock</span>
        <span class="rtc-value" id="rtcTime">Syncing...</span>
      </div>
      <span class="badge" id="watchStatus">MemoryBand: Waiting First Link</span>
    </div>

    <div class="alarm-banner" id="alarmBanner">
      <div>
        <div class="alarm-title" id="alarmTitle">Alarm Status: Idle</div>
        <div class="alarm-detail" id="alarmDetail">Set Date & Time first, then send your alarm time to ESP32.</div>
      </div>
      <span class="alarm-pill" id="alarmPill">STANDBY</span>
    </div>

    <div class="alarm-banner hidden" id="disconnectBanner">
      <div>
        <div class="alarm-title" id="disconnectTitle">ALERT: MemoryBand Connection Lost!</div>
        <div class="alarm-detail" id="disconnectDetail">Band went out of range or disconnected after initial link.</div>
      </div>
      <span class="alarm-pill" style="background:#f87171;color:#fff;">DISCONNECTED</span>
    </div>

    <div class="card">
      <div class="section-title">Step 1: Set Date & Time Manually</div>
      <div class="sub-box">
        <div class="row">
          <div class="col">
            <label for="manualDate">Date</label>
            <input type="date" id="manualDate" value="2026-11-20">
          </div>
          <div class="col">
            <label for="manualTime">Time (24h)</label>
            <input type="time" id="manualTime" step="1" value="18:50:00">
          </div>
        </div>
        <button type="button" class="btn-purple" style="margin-top:0" onclick="sendManualDateTimeToEsp()">
          Set Date & Time on ESP32
        </button>
      </div>

      <form id="medForm">
        <div class="section-title">Step 2: Select Box & Medicine Details</div>
        <div class="row">
          <div class="col">
            <label for="drawer">Box / Drawer</label>
            <select id="drawer" name="drawer">
              <option value="1">Box / Drawer 1 (GPIO 21)</option>
              <option value="2">Box / Drawer 2 (GPIO 16)</option>
              <option value="3">Box / Drawer 3 (GPIO 18)</option>
              <option value="4">Box / Drawer 4 (GPIO 17)</option>
            </select>
          </div>
          <div class="col">
            <label for="pillsPerDose">Pills per Dose</label>
            <input type="number" id="pillsPerDose" name="pillsPerDose" min="1" max="10" value="1" oninput="updateSummary()">
          </div>
        </div>

        <label for="medName">Medicine / Label Name</label>
        <input type="text" id="medName" name="medName" placeholder="e.g., Metformin" required>

        <div class="section-title">Step 3: Set Alarm Time & Frequency</div>
        <label for="dayPattern">Day Pattern</label>
        <select id="dayPattern" name="dayPattern" onchange="toggleDayOptions(); updateSummary();">
          <option value="daily">Every Day (Interval: 1 day)</option>
          <option value="alternate">Alternate Days (Every 2 days)</option>
          <option value="weekly">Weekly (Every 7 days)</option>
          <option value="custom_days">Custom Day Interval (Every N days)</option>
        </select>

        <div id="customDayBox" class="sub-box hidden">
          <label for="dayInterval">Repeat after how many days?</label>
          <input type="number" id="dayInterval" name="dayInterval" min="1" max="60" value="3" oninput="updateSummary()">
        </div>

        <label for="dailyMode">Daily Alarm Mode</label>
        <select id="dailyMode" name="dailyMode" onchange="toggleDailyMode(); updateSummary();">
          <option value="fixed_times">Specific Alarm Times per Day (1x to 4x)</option>
          <option value="hourly_interval">Every X Hours (Fixed Interval)</option>
        </select>

        <div id="fixedTimesBox" class="sub-box">
          <label for="dosesPerDay">Number of Alarms per Day</label>
          <select id="dosesPerDay" name="dosesPerDay" onchange="renderTimeSlots(); updateSummary();">
            <option value="1">1 Alarm per Day</option>
            <option value="2">2 Alarms per Day</option>
            <option value="3">3 Alarms per Day</option>
            <option value="4">4 Alarms per Day</option>
          </select>

          <div class="row">
            <div class="col" id="slot1">
              <label for="time1">Alarm 1 Time</label>
              <input type="time" id="time1" name="time1" value="18:52">
            </div>
            <div class="col hidden" id="slot2">
              <label for="time2">Alarm 2 Time</label>
              <input type="time" id="time2" name="time2" value="14:00">
            </div>
          </div>
          <div class="row">
            <div class="col hidden" id="slot3">
              <label for="time3">Alarm 3 Time</label>
              <input type="time" id="time3" name="time3" value="20:00">
            </div>
            <div class="col hidden" id="slot4">
              <label for="time4">Alarm 4 Time</label>
              <input type="time" id="time4" name="time4" value="23:00">
            </div>
          </div>
        </div>

        <div id="intervalBox" class="sub-box hidden">
          <div class="row">
            <div class="col">
              <label for="firstDoseTime">First Alarm Time</label>
              <input type="time" id="firstDoseTime" name="firstDoseTime" value="18:52">
            </div>
            <div class="col">
              <label for="hourInterval">Repeat Every (Hours)</label>
              <input type="number" id="hourInterval" name="hourInterval" min="1" max="24" value="6" oninput="updateSummary()">
            </div>
          </div>
        </div>

        <div class="section-title">Step 4: Stock & Course Duration</div>
        <div class="row">
          <div class="col">
            <label for="pillsLoaded">Total Pills Put In Drawer</label>
            <input type="number" id="pillsLoaded" name="pillsLoaded" min="1" max="200" value="14" oninput="updateSummary()">
          </div>
          <div class="col">
            <label for="courseDays">Course Duration (Days)</label>
            <input type="number" id="courseDays" name="courseDays" min="1" max="365" value="7" oninput="updateSummary()">
          </div>
        </div>

        <div class="summary-banner" id="summaryBox">Calculating...</div>

        <button type="button" class="btn-yellow" onclick="sendAlarmToEsp()">
          Set Alarm & Send to ESP32
        </button>
      </form>

      <button type="button" class="btn-purple" onclick="syncReportToTheKiran()">
        Send Dosage, Stock & Band Logs to thekiran.in &rarr;
      </button>
      <p id="kiranSyncStatus" style="font-size:12px;color:#d8b4fe;margin:8px 0 0;">
        Queues dosage/drawer counts & band disconnect logs locally; sends to thekiran.in without altering the RTC clock.
      </p>

      <button type="button" class="btn-purple" onclick="fetch('/ring')">
        Test MemoryBand Beepers
      </button>
      <button type="button" class="btn-purple" onclick="testSelectedDrawer()">
        Arm PIR & Test Selected Box Servo
      </button>

      <div class="section-title">5. Fine-Tune Servo Open & Closed Angles (0&deg;&ndash;180&deg;)</div>
      <div class="sub-box">
        <div class="angle-grid" style="margin-bottom:6px;font-size:11px;color:#d8b4fe;font-weight:700;">
          <span>Box / Pin</span>
          <span>Closed &deg;</span>
          <span>Open &deg;</span>
          <span>Preview</span>
        </div>
        <div class="angle-grid">
          <span class="angle-label">Box 1 (GPIO 21)</span>
          <input type="number" id="c1" min="0" max="180" value="140">
          <input type="number" id="o1" min="0" max="180" value="70">
          <button type="button" class="btn-mini" onclick="previewServoAngle(1)">Test</button>
        </div>
        <div class="angle-grid">
          <span class="angle-label">Box 2 (GPIO 16)</span>
          <input type="number" id="c2" min="0" max="180" value="140">
          <input type="number" id="o2" min="0" max="180" value="70">
          <button type="button" class="btn-mini" onclick="previewServoAngle(2)">Test</button>
        </div>
        <div class="angle-grid">
          <span class="angle-label">Box 3 (GPIO 18)</span>
          <input type="number" id="c3" min="0" max="180" value="140">
          <input type="number" id="o3" min="0" max="180" value="70">
          <button type="button" class="btn-mini" onclick="previewServoAngle(3)">Test</button>
        </div>
        <div class="angle-grid">
          <span class="angle-label">Box 4 (GPIO 17)</span>
          <input type="number" id="c4" min="0" max="180" value="140">
          <input type="number" id="o4" min="0" max="180" value="70">
          <button type="button" class="btn-mini" onclick="previewServoAngle(4)">Test</button>
        </div>
        <button type="button" class="btn-purple" onclick="saveFineTunedAngles()">
          Save Servo Angles to ESP32
        </button>
      </div>

      <div class="section-title">6. Voice Reminder Audio</div>
      <div class="sub-box">
        <label for="voiceDrawer">Save recording to box</label>
        <select id="voiceDrawer">
          <option value="1">Box / Drawer 1</option><option value="2">Box / Drawer 2</option>
          <option value="3">Box / Drawer 3</option><option value="4">Box / Drawer 4</option>
        </select>
        <label for="voiceFile">Select a WAV recording (16 kHz, mono, PCM 16-bit)</label>
        <input id="voiceFile" type="file" accept=".wav,audio/wav">
        <button type="button" class="btn-yellow" onclick="uploadVoiceReminder()">Upload voice reminder to this box</button>
        <p id="voiceUploadStatus" style="font-size:12px;color:#e9d5ff;line-height:1.5">Audio is converted automatically to 16 kHz mono PCM WAV and stored for offline use. Converted file limit: 1.5 MB (about 46 seconds).</p>
      </div>
    </div>
  </div>

  <script>
    let anglesLoadedOnce = false;
    let lastAlertedEventSeq = 0;

    function toggleDayOptions() {
      const pattern = document.getElementById('dayPattern').value;
      const customBox = document.getElementById('customDayBox');
      const dayIntervalInput = document.getElementById('dayInterval');
      if (pattern === 'custom_days') {
        customBox.classList.remove('hidden');
      } else {
        customBox.classList.add('hidden');
        if (pattern === 'daily') dayIntervalInput.value = 1;
        if (pattern === 'alternate') dayIntervalInput.value = 2;
        if (pattern === 'weekly') dayIntervalInput.value = 7;
      }
    }

    function toggleDailyMode() {
      const mode = document.getElementById('dailyMode').value;
      document.getElementById('fixedTimesBox').classList.toggle('hidden', mode !== 'fixed_times');
      document.getElementById('intervalBox').classList.toggle('hidden', mode !== 'hourly_interval');
    }

    function renderTimeSlots() {
      const count = parseInt(document.getElementById('dosesPerDay').value);
      for (let i = 1; i <= 4; i++) {
        document.getElementById('slot' + i).classList.toggle('hidden', i > count);
      }
    }

    function getMetrics() {
      const drawer = document.getElementById('drawer').value;
      const medName = document.getElementById('medName').value.trim() || ("Box " + drawer + " Alarm");
      const pillsPerDose = parseInt(document.getElementById('pillsPerDose').value) || 1;
      const dayInterval = parseInt(document.getElementById('dayInterval').value) || 1;
      const dailyMode = document.getElementById('dailyMode').value;
      const pillsLoaded = parseInt(document.getElementById('pillsLoaded').value) || 0;
      const courseDays = parseInt(document.getElementById('courseDays').value) || 1;

      let dosesOnActiveDay = 1;
      if (dailyMode === 'fixed_times') {
        dosesOnActiveDay = parseInt(document.getElementById('dosesPerDay').value) || 1;
      } else {
        const hrs = parseInt(document.getElementById('hourInterval').value) || 6;
        dosesOnActiveDay = Math.max(1, Math.floor(24 / hrs));
      }

      const pillsOnActiveDay = dosesOnActiveDay * pillsPerDose;
      const pillsTakenEveryday = Number((pillsOnActiveDay / dayInterval).toFixed(2));
      const activeDaysInCourse = Math.ceil(courseDays / dayInterval);
      const totalPillsNeeded = activeDaysInCourse * pillsOnActiveDay;

      return { drawer, medName, pillsLoaded, pillsOnActiveDay, pillsTakenEveryday, dayInterval, courseDays, totalPillsNeeded };
    }

    function updateSummary() {
      const m = getMetrics();
      const stockNote = m.pillsLoaded >= m.totalPillsNeeded
        ? "<span style='color:#4ade80;'>Enough stock for full " + m.courseDays + "-day course.</span>"
        : "<span style='color:#facc15;'>Refill needed mid-course (" + m.pillsLoaded + " put in vs " + m.totalPillsNeeded + " needed).</span>";

      document.getElementById('summaryBox').innerHTML =
        "<strong>Daily Average:</strong> " + m.pillsTakenEveryday + " pills/day (every " + m.dayInterval + " day(s))<br>" +
        "<strong>Course Total:</strong> " + m.totalPillsNeeded + " pills over " + m.courseDays + " days &mdash; " + stockNote;
    }

    async function sendManualDateTimeToEsp() {
      const dateStr = document.getElementById('manualDate').value;
      const timeStr = document.getElementById('manualTime').value;
      if (!dateStr || !timeStr) {
        alert('Please select both Date and Time first.');
        return;
      }
      const [y, m, d] = dateStr.split('-').map(Number);
      const tParts = timeStr.split(':').map(Number);
      const hr = tParts[0] || 0;
      const mn = tParts[1] || 0;
      const sc = tParts[2] || 0;

      const qs = new URLSearchParams({
        year: String(y),
        month: String(m),
        day: String(d),
        hour: String(hr),
        minute: String(mn),
        second: String(sc)
      });

      try {
        const response = await fetch('/set-time?' + qs.toString(), { cache: 'no-store' });
        const msg = await response.text();
        if (!response.ok) throw new Error(msg);
        alert(msg);
        pollSystemStatus();
      } catch (err) {
        alert('Could not set Date & Time on ESP32: ' + err.message);
      }
    }

    async function sendAlarmToEsp() {
      const form = document.getElementById('medForm');
      if (!form.reportValidity()) return;

      const formData = new URLSearchParams(new FormData(form));
      const drawerNum = document.getElementById('drawer').value;
      const dailyMode = document.getElementById('dailyMode').value;
      const dosesPerDay = parseInt(document.getElementById('dosesPerDay').value, 10) || 1;
      const alarmTimes = [];

      if (dailyMode === 'fixed_times') {
        for (let i = 1; i <= dosesPerDay; i++) {
          const val = document.getElementById('time' + i).value;
          if (val) alarmTimes.push(val);
        }
      } else {
        const firstT = document.getElementById('firstDoseTime').value;
        const hrs = parseInt(document.getElementById('hourInterval').value, 10) || 6;
        if (firstT) {
          const [sh, sm] = firstT.split(':').map(Number);
          for (let el = 0; el < 24; el += hrs) {
            const h = (sh + el) % 24;
            alarmTimes.push(String(h).padStart(2, '0') + ':' + String(sm).padStart(2, '0'));
          }
        }
      }

      try {
        const response = await fetch('/save', {
          method: 'POST',
          headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
          body: formData.toString()
        });

        const message = await response.text();
        if (!response.ok) {
          throw new Error(message || ('HTTP ' + response.status));
        }

        await cacheReportLocally();
        const timeListStr = alarmTimes.length ? alarmTimes.join(', ') : 'scheduled time';
        alert('Alarm saved to ESP32 for Box / Drawer ' + drawerNum + ' at ' + timeListStr + '.');
        pollSystemStatus();
      } catch (error) {
        alert('Could not send alarm to ESP32: ' + error.message);
        console.error('Send alarm failed:', error);
      }
    }

    async function cacheReportLocally() {
      const res = await fetch('/sync-payload', { cache: 'no-store' });
      const payload = await res.json();
      localStorage.setItem('MemoryMate_kiran_report', JSON.stringify(payload));
      return payload;
    }

    async function syncReportToTheKiran() {
      const statusEl = document.getElementById('kiranSyncStatus');
      try {
        const payload = await cacheReportLocally();
        const params = new URLSearchParams({
          MemoryMate_sync: '1',
          rtc_time: payload.rtcTime,
          drawers: JSON.stringify(payload.drawers),
          band_events: JSON.stringify(payload.bandEvents)
        });
        statusEl.textContent = 'Opening thekiran.in with dosage, drawer pill counts, and band disconnect logs...';
        window.open('https://thekiran.in/dashboard/?' + params.toString(), '_blank');
      } catch (err) {
        statusEl.textContent = 'Could not read sync payload from MemoryMate: ' + err.message;
      }
    }

    async function saveFineTunedAngles() {
      const qs = new URLSearchParams({
        c1: document.getElementById('c1').value,
        o1: document.getElementById('o1').value,
        c2: document.getElementById('c2').value,
        o2: document.getElementById('o2').value,
        c3: document.getElementById('c3').value,
        o3: document.getElementById('o3').value,
        c4: document.getElementById('c4').value,
        o4: document.getElementById('o4').value
      });
      try {
        const response = await fetch('/save-angles?' + qs.toString(), { cache: 'no-store' });
        const msg = await response.text();
        if (!response.ok) throw new Error(msg);
        alert(msg);
      } catch (err) {
        alert('Failed to save servo angles: ' + err.message);
      }
    }

    async function previewServoAngle(boxNum) {
      const cVal = document.getElementById('c' + boxNum).value;
      const oVal = document.getElementById('o' + boxNum).value;
      const qs = new URLSearchParams({
        id: String(boxNum),
        closed: String(cVal),
        open: String(oVal)
      });
      try {
        const response = await fetch('/preview-angle?' + qs.toString(), { cache: 'no-store' });
        const msg = await response.text();
        if (!response.ok) throw new Error(msg);
      } catch (err) {
        alert('Angle preview failed: ' + err.message);
      }
    }

    async function testSelectedDrawer() {
      const drawerId = document.getElementById('drawer').value;
      try {
        const response = await fetch('/test-drawer?id=' + encodeURIComponent(drawerId), { cache: 'no-store' });
        const message = await response.text();
        alert(message);
      } catch (error) {
        alert('Could not reach MemoryMate. Check that you are connected to the MemoryMate-S3 Wi-Fi network.');
        console.error(error);
      }
    }

    // Convert browser-supported audio formats into the ESP32's required WAV format:
    // PCM signed 16-bit, mono, 16 kHz. This happens locally in the browser.
    async function convertAudioToEspWav(file) {
      const AudioContextClass = window.AudioContext || window.webkitAudioContext;
      if (!AudioContextClass) {
        throw new Error('This browser does not support audio conversion. Try a recent Chrome or Edge browser.');
      }

      const audioContext = new AudioContextClass();
      try {
        const encodedAudio = await file.arrayBuffer();
        const decoded = await audioContext.decodeAudioData(encodedAudio.slice(0));
        const targetRate = 16000;
        const outputLength = Math.max(1, Math.floor(decoded.duration * targetRate));

        // Downmix all source channels to mono.
        const mono = new Float32Array(decoded.length);
        for (let channel = 0; channel < decoded.numberOfChannels; channel++) {
          const channelData = decoded.getChannelData(channel);
          for (let i = 0; i < decoded.length; i++) {
            mono[i] += channelData[i] / decoded.numberOfChannels;
          }
        }

        // Resample to 16 kHz using linear interpolation.
        const pcm = new ArrayBuffer(44 + outputLength * 2);
        const view = new DataView(pcm);
        const output = new Int16Array(pcm, 44, outputLength);
        const ratio = decoded.sampleRate / targetRate;

        for (let i = 0; i < outputLength; i++) {
          const sourcePosition = i * ratio;
          const leftIndex = Math.min(Math.floor(sourcePosition), mono.length - 1);
          const rightIndex = Math.min(leftIndex + 1, mono.length - 1);
          const fraction = sourcePosition - leftIndex;
          let sample = mono[leftIndex] * (1 - fraction) + mono[rightIndex] * fraction;
          sample = Math.max(-1, Math.min(1, sample));
          output[i] = sample < 0 ? Math.round(sample * 32768) : Math.round(sample * 32767);
        }

        // Standard 44-byte PCM WAV header.
        const dataBytes = outputLength * 2;
        const writeText = (offset, value) => {
          for (let i = 0; i < value.length; i++) view.setUint8(offset + i, value.charCodeAt(i));
        };
        writeText(0, 'RIFF');
        view.setUint32(4, 36 + dataBytes, true);
        writeText(8, 'WAVE');
        writeText(12, 'fmt ');
        view.setUint32(16, 16, true);
        view.setUint16(20, 1, true);
        view.setUint16(22, 1, true);
        view.setUint32(24, targetRate, true);
        view.setUint32(28, targetRate * 2, true);
        view.setUint16(32, 2, true);
        view.setUint16(34, 16, true);
        writeText(36, 'data');
        view.setUint32(40, dataBytes, true);

        return new Blob([pcm], { type: 'audio/wav' });
      } finally {
        await audioContext.close().catch(() => {});
      }
    }

    async function uploadVoiceReminder() {
      const file = document.getElementById('voiceFile').files[0];
      const drawer = document.getElementById('voiceDrawer').value;
      const status = document.getElementById('voiceUploadStatus');

      if (!file) {
        status.textContent = 'Choose an audio recording first.';
        return;
      }
      // Avoid attempting to decode an unexpectedly huge source file in browser memory.
      if (file.size > 20000000) {
        status.textContent = 'The selected source file is too large. Choose an audio file under 20 MB.';
        return;
      }

      try {
        status.textContent = 'Converting audio to 16 kHz mono WAV…';
        const wavBlob = await convertAudioToEspWav(file);

        if (wavBlob.size > 1500000) {
          throw new Error('Converted recording exceeds 1.5 MB. Use a shorter recording (about 46 seconds maximum).');
        }

        const form = new FormData();
        form.append('audio', wavBlob, 'MemoryMate-Drawer-' + drawer + '.wav');
        status.textContent = 'Uploading converted audio… keep this page open.';

        const response = await fetch('/voice-upload?drawer=' + encodeURIComponent(drawer), {
          method: 'POST',
          body: form,
          cache: 'no-store'
        });
        const message = await response.text();
        if (!response.ok) throw new Error(message || ('HTTP ' + response.status));

        status.textContent = 'Saved to Box / Drawer ' + drawer + '. ' + message;
        document.getElementById('voiceFile').value = '';
      } catch (error) {
        status.textContent = 'Upload failed: ' + (error.message || 'Please retry.');
      }
    }

    function pollSystemStatus() {
      fetch('/status', { cache: 'no-store' }).then(r => r.json()).then(data => {
        const badge = document.getElementById('watchStatus');
        if (data.watchConnected) {
          const distStr = (data.bandDistanceM > 0) ? (" (~" + data.bandDistanceM.toFixed(1) + "m, " + data.bandRssi + " dBm)") : "";
          badge.textContent = "MemoryBand: Connected" + distStr;
          badge.style.background = "#4ade80";
        } else if (!data.bandEverConnected) {
          badge.textContent = "MemoryBand: Waiting First Link";
          badge.style.background = "#facc15";
        } else {
          badge.textContent = "MemoryBand: DISCONNECTED!";
          badge.style.background = "#f87171";
        }

        const discBanner = document.getElementById('disconnectBanner');
        if (data.bandDisconnectAlert) {
          discBanner.classList.remove('hidden');
          discBanner.classList.add('ringing');
          const lastDist = (data.bandDistanceM > 0) ? (" Last seen at ~" + data.bandDistanceM.toFixed(1) + " m (" + data.bandRssi + " dBm).") : "";
          document.getElementById('disconnectDetail').textContent =
            "MemoryBand lost connection after pairing!" + lastDist;
          if (data.latestEventSeq && data.latestEventSeq !== lastAlertedEventSeq) {
            lastAlertedEventSeq = data.latestEventSeq;
            cacheReportLocally().catch(() => {});
          }
        } else {
          discBanner.classList.add('hidden');
          discBanner.classList.remove('ringing');
        }

        const rtcEl = document.getElementById('rtcTime');
        if (data.rtcTime) {
          rtcEl.textContent = data.rtcTime;
        }

        if (!anglesLoadedOnce && data.closedAngles && data.openAngles) {
          for (let i = 0; i < 4; i++) {
            document.getElementById('c' + (i + 1)).value = data.closedAngles[i];
            document.getElementById('o' + (i + 1)).value = data.openAngles[i];
          }
          anglesLoadedOnce = true;
        }

        const banner = document.getElementById('alarmBanner');
        const title = document.getElementById('alarmTitle');
        const detail = document.getElementById('alarmDetail');
        const pill = document.getElementById('alarmPill');

        if (data.alarmActive) {
          const medLabel = data.alarmMedName ? (" (" + data.alarmMedName + ")") : "";
          if (!data.motionDetected) {
            banner.classList.add('ringing');
            title.textContent = "DOSE ALARM RINGING — Box / Drawer " + data.alarmDrawer + medLabel;
            detail.textContent = "Buzzer sounding on GPIO 15. Waiting for PIR sensor motion to open Box / Drawer " + data.alarmDrawer + ".";
            pill.textContent = "WAITING PIR";
            pill.style.background = "#f87171";
            pill.style.color = "#ffffff";
          } else {
            banner.classList.remove('ringing');
            title.textContent = "PIR DETECTED — Box / Drawer " + data.alarmDrawer + medLabel + " Open";
            detail.textContent = "Buzzer stopped. Box / Drawer " + data.alarmDrawer + " opened slowly on PIR motion and will auto-close after 10s.";
            pill.textContent = "BOX OPEN";
            pill.style.background = "#4ade80";
            pill.style.color = "#1e1035";
          }
        } else if (data.testWaitingForPir) {
          banner.classList.add('ringing');
          title.textContent = "PIR TEST ARMED — Box / Drawer " + data.testDrawer;
          detail.textContent = "Buzzer sounding on GPIO 15. Move near PIR sensor to open Box / Drawer " + data.testDrawer + " slowly for 1.5s.";
          pill.textContent = "TEST ARMED";
          pill.style.background = "#facc15";
          pill.style.color = "#1e1035";
        } else {
          banner.classList.remove('ringing');
          title.textContent = "Alarm Status: Idle";
          detail.textContent = data.pirReady
            ? "RTC & PIR ready. Waiting for set alarm time."
            : "RTC running. Waiting for HC-SR501 PIR warm-up/arming.";
          pill.textContent = "STANDBY";
          pill.style.background = "#facc15";
          pill.style.color = "#1e1035";
        }
      }).catch(() => {});
    }

    toggleDayOptions();
    renderTimeSlots();
    updateSummary();
    pollSystemStatus();
    setInterval(pollSystemStatus, 1000);
  </script>
</body>
</html>
)rawliteral";

// =========================================================
// WEB SERVER ROUTE HANDLERS
// =========================================================

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleSetTime() {
  if (!server.hasArg("year") || !server.hasArg("month") || !server.hasArg("day") ||
      !server.hasArg("hour") || !server.hasArg("minute")) {
    server.send(400, "text/plain", "Missing required date/time parameters.");
    return;
  }

  int year   = server.arg("year").toInt();
  int month  = server.arg("month").toInt();
  int day    = server.arg("day").toInt();
  int hour   = server.arg("hour").toInt();
  int minute = server.arg("minute").toInt();
  int second = server.hasArg("second") ? server.arg("second").toInt() : 0;

  if (setManualRtcDateTime(year, month, day, hour, minute, second)) {
    server.send(200, "text/plain", "RTC date & time set on ESP32: " + getRtcFormattedString());
  } else {
    server.send(400, "text/plain", "Invalid date/time values.");
  }
}

void handleSyncPayload() {
  String json = "{";
  json += "\"rtcTime\":\"" + jsonEscape(getRtcFormattedString()) + "\",";
  json += "\"bandEverConnected\":" + String(bandEverConnectedThisBoot ? "true" : "false") + ",";
  json += "\"bandConnected\":" + String(bandPeerReady ? "true" : "false") + ",";
  json += "\"bandDisconnectAlert\":" + String(bandDisconnectAlertActive ? "true" : "false") + ",";
  json += "\"bandRssi\":" + String(latestBandRssi) + ",";
  json += "\"bandDistanceM\":" + String(latestBandDistanceM, 2) + ",";

  json += "\"drawers\":[";
  for (int i = 0; i < 4; i++) {
    if (i > 0) json += ",";
    float dailyDosage = computeSlotDailyDosage(slots[i]);
    json += "{";
    json += "\"drawer\":" + String(i + 1) + ",";
    json += "\"active\":" + String(slots[i].active ? "true" : "false") + ",";
    json += "\"medName\":\"" + jsonEscape(slots[i].medName) + "\",";
    json += "\"pillsPerDose\":" + String(slots[i].pillsPerDose) + ",";
    json += "\"dosagePerDay\":" + String(dailyDosage, 2) + ",";
    json += "\"pillsPutIn\":" + String(slots[i].initialPillsPutIn) + ",";
    json += "\"pillsRemaining\":" + String(slots[i].pillsLoaded) + ",";
    json += "\"dayInterval\":" + String(slots[i].dayInterval) + ",";
    json += "\"courseDays\":" + String(slots[i].courseDays);
    json += "}";
  }
  json += "],";

  json += "\"bandEvents\":[";
  for (int i = 0; i < bandEventCount; i++) {
    if (i > 0) json += ",";
    json += "{";
    json += "\"seq\":" + String(bandEvents[i].seq) + ",";
    json += "\"event\":\"" + jsonEscape(bandEvents[i].eventType) + "\",";
    json += "\"rtcTime\":\"" + jsonEscape(bandEvents[i].rtcTimestamp) + "\",";
    json += "\"rssi\":" + String(bandEvents[i].lastRssi) + ",";
    json += "\"estDistanceM\":" + String(bandEvents[i].lastDistanceM, 2);
    json += "}";
  }
  json += "]";

  json += "}";
  server.send(200, "application/json", json);
}

void handleSaveAngles() {
  for (int i = 0; i < 4; i++) {
    String cKey = "c" + String(i + 1);
    String oKey = "o" + String(i + 1);
    if (server.hasArg(cKey)) {
      servoClosedAngles[i] = constrain((int)server.arg(cKey).toInt(), 0, 180);
    }
    if (server.hasArg(oKey)) {
      servoOpenAngles[i] = constrain((int)server.arg(oKey).toInt(), 0, 180);
    }
  }
  saveServoAnglesToFlash();

  if (!alarmActive && !testWaitingForPir) {
    for (int i = 0; i < 4; i++) {
      closeDrawer(i, true);
    }
  }

  server.send(200, "text/plain", "Fine-tuned servo angles saved to ESP32 flash.");
}

void handlePreviewAngle() {
  int id = server.arg("id").toInt();
  if (id < 1 || id > 4) {
    server.send(400, "text/plain", "Invalid box id");
    return;
  }
  int idx = id - 1;
  int cAng = server.hasArg("closed") ? constrain((int)server.arg("closed").toInt(), 0, 180) : servoClosedAngles[idx];
  int oAng = server.hasArg("open")   ? constrain((int)server.arg("open").toInt(), 0, 180)   : servoOpenAngles[idx];

  servoClosedAngles[idx] = cAng;
  servoOpenAngles[idx]   = oAng;

  openDrawer(idx, true);
  delay(800);
  closeDrawer(idx, true);

  server.send(200, "text/plain", "Previewed Box " + String(id));
}

bool validateVoiceWavHeader(const uint8_t* header) {
  if (memcmp(header, "RIFF", 4) != 0 ||
      memcmp(header + 8, "WAVE", 4) != 0 ||
      memcmp(header + 12, "fmt ", 4) != 0 ||
      memcmp(header + 36, "data", 4) != 0) {
    voiceUploadError = "Invalid or unsupported WAV header.";
    return false;
  }

  uint16_t format = (uint16_t)header[20] | ((uint16_t)header[21] << 8);
  uint16_t channels = (uint16_t)header[22] | ((uint16_t)header[23] << 8);
  uint32_t sampleRate = (uint32_t)header[24] |
                        ((uint32_t)header[25] << 8) |
                        ((uint32_t)header[26] << 16) |
                        ((uint32_t)header[27] << 24);
  uint16_t blockAlign = (uint16_t)header[32] | ((uint16_t)header[33] << 8);
  uint16_t bits = (uint16_t)header[34] | ((uint16_t)header[35] << 8);

  if (format != 1 || channels != 1 || sampleRate != 16000 ||
      blockAlign != 2 || bits != 16) {
    voiceUploadError = "Audio must be PCM 16-bit, mono, 16 kHz WAV.";
    return false;
  }
  return true;
}

void handleVoiceUploadData() {
  HTTPUpload& upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    voiceUploadOk = false;
    voiceUploadError = "";
    voiceUploadBytes = 0;
    voiceUploadHeaderBytes = 0;
    voiceUploadHeaderValidated = false;
    voiceUploadDrawer = server.arg("drawer").toInt();

    if (voiceUploadDrawer < 1 || voiceUploadDrawer > 4) {
      voiceUploadError = "Invalid drawer number.";
      return;
    }

    if (!filesystemReady) {
      voiceUploadError = "Local filesystem is unavailable. Check LittleFS partition and boot log.";
      return;
    }

    voiceUploadFinalPath = "/voice" + String(voiceUploadDrawer) + ".wav";
    voiceUploadTempPath = "/voice" + String(voiceUploadDrawer) + ".tmp";

    if (LittleFS.exists(voiceUploadTempPath)) LittleFS.remove(voiceUploadTempPath);
    voiceUploadFile = LittleFS.open(voiceUploadTempPath, "w");
    if (!voiceUploadFile) {
      voiceUploadError = "Could not create the temporary voice file.";
    }

  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (voiceUploadError.length() || !voiceUploadFile) return;

    if (voiceUploadBytes + upload.currentSize > MAX_VOICE_FILE_BYTES) {
      voiceUploadError = "Recording exceeds the 1.5 MB limit.";
      voiceUploadFile.close();
      return;
    }

    size_t offset = 0;

    // The HTTP server may split the first 44 WAV-header bytes across chunks.
    // Buffer them until the complete header is available and validated.
    if (!voiceUploadHeaderValidated) {
      size_t needed = 44 - voiceUploadHeaderBytes;
      size_t copyBytes = min(needed, (size_t)upload.currentSize);

      if (copyBytes > 0) {
        memcpy(voiceUploadHeader + voiceUploadHeaderBytes, upload.buf, copyBytes);
        voiceUploadHeaderBytes += copyBytes;
        offset += copyBytes;
      }

      if (voiceUploadHeaderBytes == 44) {
        if (!validateVoiceWavHeader(voiceUploadHeader)) {
          voiceUploadFile.close();
          return;
        }

        size_t headerWritten = voiceUploadFile.write(voiceUploadHeader, 44);
        if (headerWritten != 44) {
          voiceUploadError = "Flash write failed while saving WAV header.";
          voiceUploadFile.close();
          return;
        }
        voiceUploadHeaderValidated = true;
      }
    }

    // Write any remaining bytes in this chunk after the header.
    if (voiceUploadHeaderValidated && offset < upload.currentSize) {
      size_t remaining = upload.currentSize - offset;
      size_t written = voiceUploadFile.write(upload.buf + offset, remaining);
      if (written != remaining) {
        voiceUploadError = "Flash write failed.";
        voiceUploadFile.close();
        return;
      }
    }

    voiceUploadBytes += upload.currentSize;

  } else if (upload.status == UPLOAD_FILE_END) {
    if (voiceUploadFile) voiceUploadFile.close();

    if (!voiceUploadError.length() &&
        voiceUploadHeaderValidated &&
        voiceUploadBytes >= 44 &&
        LittleFS.exists(voiceUploadTempPath)) {

      // Replace the previous recording only after the new upload is complete.
      String backupPath = "/voice" + String(voiceUploadDrawer) + ".bak";
      if (LittleFS.exists(backupPath)) LittleFS.remove(backupPath);

      bool hadPrevious = LittleFS.exists(voiceUploadFinalPath);
      if (hadPrevious && !LittleFS.rename(voiceUploadFinalPath, backupPath)) {
        voiceUploadError = "Could not preserve the previous recording.";
      } else {
        if (LittleFS.rename(voiceUploadTempPath, voiceUploadFinalPath)) {
          if (hadPrevious && LittleFS.exists(backupPath)) LittleFS.remove(backupPath);
          voiceUploadOk = true;
        } else {
          voiceUploadError = "Could not finalize the new voice recording.";
          if (hadPrevious && LittleFS.exists(backupPath)) {
            LittleFS.rename(backupPath, voiceUploadFinalPath);
          }
        }
      }
    } else if (!voiceUploadError.length()) {
      voiceUploadError = "Incomplete or empty WAV upload.";
    }

    if (!voiceUploadOk && voiceUploadTempPath.length() &&
        LittleFS.exists(voiceUploadTempPath)) {
      LittleFS.remove(voiceUploadTempPath);
    }

  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (voiceUploadFile) voiceUploadFile.close();
    if (voiceUploadTempPath.length() && LittleFS.exists(voiceUploadTempPath)) {
      LittleFS.remove(voiceUploadTempPath);
    }
    voiceUploadError = "Upload was interrupted.";
    voiceUploadOk = false;
  }
}

void handleVoiceUploadComplete() {
  if (voiceUploadOk && !voiceUploadError.length()) {
    server.send(200, "text/plain",
                "Voice reminder stored locally (" + String(voiceUploadBytes) + " bytes).");
  } else {
    server.send(400, "text/plain",
                voiceUploadError.length() ? voiceUploadError : "Voice upload failed.");
  }

  // Reset transient status after sending the response.
  voiceUploadOk = false;
}

void handleSave() {
  int drawerNum = server.arg("drawer").toInt();
  if (drawerNum < 1 || drawerNum > 4) {
    server.send(400, "text/plain", "Invalid drawer");
    return;
  }

  int idx = drawerNum - 1;
  int loadedNow = max(0, (int)server.arg("pillsLoaded").toInt());

  slots[idx].active            = true;
  slots[idx].medName           = server.arg("medName");
  slots[idx].pillsPerDose      = max(1, (int)server.arg("pillsPerDose").toInt());
  slots[idx].dayPattern        = server.arg("dayPattern");
  slots[idx].dayInterval       = max(1, (int)server.arg("dayInterval").toInt());
  slots[idx].dailyMode         = server.arg("dailyMode");
  slots[idx].dosesPerDay       = constrain((int)server.arg("dosesPerDay").toInt(), 1, 4);
  slots[idx].times[0]          = server.arg("time1");
  slots[idx].times[1]          = server.arg("time2");
  slots[idx].times[2]          = server.arg("time3");
  slots[idx].times[3]          = server.arg("time4");
  slots[idx].firstDoseTime     = server.arg("firstDoseTime");
  slots[idx].hourInterval      = constrain((int)server.arg("hourInterval").toInt(), 1, 24);
  slots[idx].initialPillsPutIn = loadedNow;
  slots[idx].pillsLoaded       = loadedNow;
  slots[idx].courseDays        = max(1, (int)server.arg("courseDays").toInt());
  slots[idx].startEpochDay     = getCurrentEpochDay();
  slots[idx].lastDispensedHM   = "";
  lastCheckedMinuteKey = UINT32_MAX;

  saveSlotToFlash(idx);
  beepBox(1, 120);

  Serial.printf("Saved Box/Drawer %d: %s | Dosage/day: %.2f | Put in: %d pills\n",
                drawerNum, slots[idx].medName.c_str(),
                computeSlotDailyDosage(slots[idx]), slots[idx].initialPillsPutIn);

  server.send(200, "text/plain", "Alarm saved on ESP32 for Box / Drawer " + String(drawerNum));
}

void handleRing() {
  if (!bandPeerReady) {
    Serial.println("Manual test ring skipped: MemoryBand not connected.");
    server.send(503, "text/plain", "MemoryBand is offline");
    return;
  }
  Serial.println("Manual test ring triggered -> MemoryBand only");
  sendToBand("RING_BAND");
  server.send(200, "text/plain", "Ringing MemoryBand");
}

void handleTestDrawer() {
  if (!server.hasArg("id")) {
    server.send(400, "text/plain", "Missing drawer id.");
    return;
  }

  int id = server.arg("id").toInt();
  if (id < 1 || id > 4) {
    server.send(400, "text/plain", "Invalid drawer id.");
    return;
  }

  int idx = id - 1;
  if (!servoReady[idx]) {
    server.send(500, "text/plain", "Servo PWM is not ready.");
    return;
  }

  if (!pirReady) {
    server.send(503, "text/plain", "PIR sensor is still warming up/arming.");
    return;
  }

  if (alarmActive) {
    server.send(409, "text/plain", "A scheduled dose cycle is currently active.");
    return;
  }

  if (testTargetDrawer >= 0 && testTargetDrawer <= 3 && testTargetDrawer != idx) {
    closeDrawer(testTargetDrawer, true);
  }

  testWaitingForPir = true;
  testTargetDrawer = idx;
  testDrawerOpened = false;
  testOpenedAtMs = 0;
  pirHighSinceMs = 0;
  lastBuzzerToggleMs = 0;
  setBuzzerOutput(true);
  lastBuzzerToggleMs = millis();

  server.send(200, "text/plain", "Drawer " + String(id) + " armed for PIR.");
}

void handleStatus() {
  bool connected = bandPeerReady && (lastWatchSeen > 0) && (millis() - lastWatchSeen < BAND_DISCONNECT_TIMEOUT_MS);
  String rtcStr = getRtcFormattedString();
  String alarmMed = (alarmActive && activeAlarmDrawer >= 0 && activeAlarmDrawer <= 3)
                    ? slots[activeAlarmDrawer].medName
                    : "";
  uint32_t latestSeq = (bandEventCount > 0) ? bandEvents[bandEventCount - 1].seq : 0;

  String json = "{";
  json += "\"watchConnected\":" + String(connected ? "true" : "false") + ",";
  json += "\"bandEverConnected\":" + String(bandEverConnectedThisBoot ? "true" : "false") + ",";
  json += "\"bandDisconnectAlert\":" + String(bandDisconnectAlertActive ? "true" : "false") + ",";
  json += "\"bandRssi\":" + String(latestBandRssi) + ",";
  json += "\"bandDistanceM\":" + String(latestBandDistanceM, 2) + ",";
  json += "\"latestEventSeq\":" + String(latestSeq) + ",";
  json += "\"rtcTime\":\"" + jsonEscape(rtcStr) + "\",";
  json += "\"pirReady\":" + String(pirReady ? "true" : "false") + ",";
  json += "\"alarmActive\":" + String(alarmActive ? "true" : "false") + ",";
  json += "\"alarmDrawer\":" + String(alarmActive ? (activeAlarmDrawer + 1) : 0) + ",";
  json += "\"alarmMedName\":\"" + jsonEscape(alarmMed) + "\",";
  json += "\"motionDetected\":" + String(motionDetectedForAlarm ? "true" : "false") + ",";
  json += "\"testWaitingForPir\":" + String(testWaitingForPir ? "true" : "false") + ",";
  json += "\"testDrawer\":" + String(testWaitingForPir ? (testTargetDrawer + 1) : 0) + ",";
  json += "\"closedAngles\":[" + String(servoClosedAngles[0]) + "," + String(servoClosedAngles[1]) + "," + String(servoClosedAngles[2]) + "," + String(servoClosedAngles[3]) + "],";
  json += "\"openAngles\":[" + String(servoOpenAngles[0]) + "," + String(servoOpenAngles[1]) + "," + String(servoOpenAngles[2]) + "," + String(servoOpenAngles[3]) + "]";
  json += "}";
  server.send(200, "application/json", json);
}

// =========================================================
// SCHEDULE CHECKER ENGINE
// =========================================================

bool isTimeMatch(const DrawerSlot& s, int curH, int curM, const String& curHM) {
  if (s.dailyMode == "fixed_times") {
    for (int i = 0; i < s.dosesPerDay; i++) {
      if (s.times[i] == curHM) return true;
    }
    return false;
  } else {
    int startH = s.firstDoseTime.substring(0, 2).toInt();
    int startM = s.firstDoseTime.substring(3, 5).toInt();
    if (curM != startM) return false;
    int diffH = (curH - startH + 24) % 24;
    return (diffH % s.hourInterval) == 0;
  }
}

void triggerDoseDispense(int idx, const String& curHM) {
  if (alarmActive || !pirReady || idx < 0 || idx > 3) return;

  if (testWaitingForPir) {
    if (testDrawerOpened && testTargetDrawer >= 0 && testTargetDrawer <= 3) {
      closeDrawer(testTargetDrawer, true);
    }
    testWaitingForPir = false;
    testTargetDrawer = -1;
    testDrawerOpened = false;
    testOpenedAtMs = 0;
  }

  slots[idx].lastDispensedHM = curHM;
  if (slots[idx].pillsLoaded >= slots[idx].pillsPerDose) {
    slots[idx].pillsLoaded -= slots[idx].pillsPerDose;
  } else {
    slots[idx].pillsLoaded = 0;
  }
  saveSlotToFlash(idx);

  activeAlarmDrawer = idx;
  activeAlarmId = nextAlarmId++;
  if (nextAlarmId == 0) nextAlarmId = 1;
  alarmActive = true;
  motionDetectedForAlarm = false;
  drawerOpenedForAlarm = false;
  firstMotionDetectedMs = 0;
  drawerClosedAtMs = 0;
  pirHighSinceMs = 0;
  ringAckedForActiveAlarm = false;
  stopAckedForActiveAlarm = false;
  drawerClosedForActiveAlarm = false;
  ringAckReceived = false;
  stopAckReceived = false;
  lastRingSendMs = 0;
  lastStopSendMs = 0;
  lastBuzzerToggleMs = 0;
  setBuzzerOutput(true);
  lastBuzzerToggleMs = millis();

  startVoicePlayback(idx);
  sendDoseCommand("RING_BAND", activeAlarmId);
  lastRingSendMs = millis();

  Serial.printf("DOSE ALARM STARTED -> Box/Drawer %d (%s), alarm ID %lu | Remaining pills: %d\n",
                idx + 1, slots[idx].medName.c_str(), (unsigned long)activeAlarmId, slots[idx].pillsLoaded);
}

bool slotDueAtCurrentTime(int idx, const RtcDateTime& now, uint32_t todayEpochDay, const String& curHM) {
  if (idx < 0 || idx > 3 || !slots[idx].active || slots[idx].pillsLoaded <= 0) return false;
  long elapsedDays = (long)(todayEpochDay - slots[idx].startEpochDay);
  if (elapsedDays < 0) elapsedDays = 0;
  if (elapsedDays >= slots[idx].courseDays) return false;
  if ((elapsedDays % slots[idx].dayInterval) != 0) return false;
  return slots[idx].lastDispensedHM != curHM &&
         isTimeMatch(slots[idx], now.Hour(), now.Minute(), curHM);
}

int findPendingDose() {
  for (int i = 0; i < 4; i++) {
    if (pendingDose[i] && slots[i].active && slots[i].pillsLoaded > 0) return i;
    if (pendingDose[i] && (!slots[i].active || slots[i].pillsLoaded <= 0)) pendingDose[i] = false;
  }
  return -1;
}

void processWirelessAcknowledgements() {
  if (ringAckReceived) {
    noInterrupts();
    uint32_t ackId = ringAckAlarmId;
    ringAckReceived = false;
    interrupts();
    if (alarmActive && ackId == activeAlarmId) {
      ringAckedForActiveAlarm = true;
      Serial.printf("PillStrap confirmed RING for alarm %lu.\n", (unsigned long)ackId);
    }
  }
  if (stopAckReceived) {
    noInterrupts();
    uint32_t ackId = stopAckAlarmId;
    stopAckReceived = false;
    interrupts();
    if (alarmActive && motionDetectedForAlarm && ackId == activeAlarmId) {
      stopAckedForActiveAlarm = true;
      Serial.printf("PillStrap confirmed STOP for alarm %lu.\n", (unsigned long)ackId);
    }
  }
}

void updatePirReadiness(unsigned long nowMs) {
  if (pirReady) return;
  if (nowMs - pirWarmupStartedMs < PIR_WARMUP_MS) return;

  if (digitalRead(PIR_PIN) == LOW) {
    if (pirLowSinceMs == 0) pirLowSinceMs = nowMs;
    if (nowMs - pirLowSinceMs >= PIR_ARM_LOW_MS) {
      pirReady = true;
      pirHighSinceMs = 0;
      Serial.println("HC-SR501 ready: 60-second warm-up complete and LOW baseline stable.");
    }
  } else {
    pirLowSinceMs = 0;
  }
}

void serviceLevel2TestDrawer(unsigned long nowMs) {
  if (!testWaitingForPir || testTargetDrawer < 0 || testTargetDrawer > 3) return;

  if (!testDrawerOpened) {
    if (isStablePirMotionDetected(nowMs)) {
      testDrawerOpened = true;
      testOpenedAtMs = millis();
      setBuzzerOutput(false);
      openDrawer(testTargetDrawer, true);
    }
  } else {
    if (nowMs - testOpenedAtMs >= TEST_DRAWER_OPEN_MS) {
      closeDrawer(testTargetDrawer, true);
      testWaitingForPir = false;
      testTargetDrawer = -1;
      testDrawerOpened = false;
      testOpenedAtMs = 0;
      pirHighSinceMs = 0;
    }
  }
}

void resetAlarmCycleState() {
  setBuzzerOutput(false);
  alarmActive = false;
  activeAlarmDrawer = -1;
  activeAlarmId = 0;
  motionDetectedForAlarm = false;
  drawerOpenedForAlarm = false;
  drawerClosedForActiveAlarm = false;
  firstMotionDetectedMs = 0;
  drawerClosedAtMs = 0;
  pirHighSinceMs = 0;
  ringAckedForActiveAlarm = false;
  stopAckedForActiveAlarm = false;
  lastCheckedMinuteKey = UINT32_MAX;
}

void serviceActiveDoseCycle(unsigned long nowMs) {
  serviceWaitingMotionBuzzer(nowMs);
  serviceLevel2TestDrawer(nowMs);

  if (!alarmActive || activeAlarmDrawer < 0) return;

  if (!motionDetectedForAlarm && !ringAckedForActiveAlarm &&
      (lastRingSendMs == 0 || nowMs - lastRingSendMs >= RING_RETRY_INTERVAL_MS)) {
    sendDoseCommand("RING_BAND", activeAlarmId);
    lastRingSendMs = nowMs;
  }

  if (!pirReady) return;

  if (!motionDetectedForAlarm) {
    if (isStablePirMotionDetected(nowMs)) {
      motionDetectedForAlarm = true;
      firstMotionDetectedMs = millis();
      setBuzzerOutput(false);
      if (!drawerOpenedForAlarm) {
        openDrawer(activeAlarmDrawer, true);
        drawerOpenedForAlarm = true;
      }
      Serial.printf("PIR HIGH stable: opened Drawer %d slowly, buzzer stopped, sending STOP to PillStrap.\n",
                    activeAlarmDrawer + 1);
    }
  }

  if (motionDetectedForAlarm && !stopAckedForActiveAlarm &&
      (lastStopSendMs == 0 || nowMs - lastStopSendMs >= STOP_RETRY_INTERVAL_MS)) {
    sendDoseCommand("STOP_BAND", activeAlarmId);
    lastStopSendMs = nowMs;
  }

  if (motionDetectedForAlarm && drawerOpenedForAlarm && !drawerClosedForActiveAlarm &&
      nowMs - firstMotionDetectedMs >= DRAWER_CLOSE_DELAY_MS) {
    closeDrawer(activeAlarmDrawer, true);
    drawerClosedForActiveAlarm = true;
    drawerClosedAtMs = millis();
    Serial.printf("Drawer %d closed slowly after 10s.\n", activeAlarmDrawer + 1);
  }

  bool stopGraceElapsed = drawerClosedForActiveAlarm &&
                          (nowMs - drawerClosedAtMs >= STOP_ACK_GRACE_MS);

  if (drawerClosedForActiveAlarm && (stopAckedForActiveAlarm || stopGraceElapsed)) {
    Serial.printf("Dose cycle %lu refreshed; Drawer %d closed.\n",
                  (unsigned long)activeAlarmId, activeAlarmDrawer + 1);
    resetAlarmCycleState();
  }
}

// =========================================================
// SETUP & LOOP
// =========================================================

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== MemoryMate Box (ESP32-S3-N16R8) Booting ===");

  // Mount LittleFS once. Formatting is attempted only if the partition cannot
  // be mounted; this can erase existing voice recordings if the filesystem
  // was corrupted or the partition was previously unformatted.
  filesystemReady = LittleFS.begin(true);
  if (filesystemReady) {
    Serial.printf("LittleFS ready: %u / %u bytes used\n",
                  (unsigned)LittleFS.usedBytes(),
                  (unsigned)LittleFS.totalBytes());
  } else {
    Serial.println("ERROR: LittleFS could not be mounted.");
  }

  initStatusDisplay();

  pinMode(BUZZER_PIN, OUTPUT);
  setBuzzerOutput(false);

  loadServoAnglesFromFlash();

  for (int i = 0; i < 4; i++) {
    servoReady[i] = ledcAttach(SERVO_PINS[i], SERVO_PWM_FREQ, SERVO_PWM_RES_BITS);
    if (servoReady[i]) {
      closeDrawer(i, false);
    }
  }

  pinMode(PIR_PIN, INPUT);
  pirWarmupStartedMs = millis();
  pirReady = false;
  pirLowSinceMs = 0;
  pirHighSinceMs = 0;

  if (ledcAttach(VOICE_AUDIO_PIN, VOICE_PWM_FREQ, VOICE_PWM_RESOLUTION)) {
    ledcWrite(VOICE_AUDIO_PIN, 128);
    xTaskCreatePinnedToCore(
      playVoiceFileTask,
      "MemoryMateVoice",
      4096,
      nullptr,
      1,
      &voicePlaybackTaskHandle,
      1
    );
  }

  Rtc.Begin();
  if (Rtc.GetIsWriteProtected()) Rtc.SetIsWriteProtected(false);
  if (!Rtc.GetIsRunning()) Rtc.SetIsRunning(true);

  RtcDateTime bootNow = Rtc.GetDateTime();
  if (!bootNow.IsValid() || bootNow.Year() < 2024 || bootNow.Year() > 2099) {
    setManualRtcDateTime(2026, 11, 20, 18, 50, 0);
  }

  loadAllSlotsFromFlash();

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS, 1);
  Serial.print("Hotspot IP: ");
  Serial.println(WiFi.softAPIP());

  WiFi.setSleep(false);
  if (esp_now_init() == ESP_OK) {
    esp_now_register_recv_cb(OnDataRecv);
    esp_now_register_send_cb(OnDataSent);
    memset(&peerInfo, 0, sizeof(peerInfo));
    memcpy(peerInfo.peer_addr, ESPNOW_BROADCAST_MAC, 6);
    peerInfo.channel = 1;
    peerInfo.ifidx = WIFI_IF_STA;
    peerInfo.encrypt = false;
    esp_now_add_peer(&peerInfo);
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/set-time", HTTP_GET, handleSetTime);
  server.on("/sync-payload", HTTP_GET, handleSyncPayload);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/save-angles", HTTP_GET, handleSaveAngles);
  server.on("/preview-angle", HTTP_GET, handlePreviewAngle);
  server.on("/ring", HTTP_GET, handleRing);
  server.on("/test-drawer", HTTP_GET, handleTestDrawer);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/voice-upload", HTTP_POST, handleVoiceUploadComplete, handleVoiceUploadData);
  server.begin();

  beepBox(1, 150);
  Serial.println("MemoryMate-S3 Ready (waiting for first MemoryBand connection before arming disconnect alerts).");
}

void loop() {
  server.handleClient();
  updateStatusDisplay();

  processPendingBandPeer();
  updatePirReadiness(millis());

  if (bandPeerReady && bandEverConnectedThisBoot && lastWatchSeen > 0 &&
      (millis() - firstBandConnectedAtMs >= POST_CONNECT_GRACE_MS) &&
      (millis() - lastWatchSeen >= BAND_DISCONNECT_TIMEOUT_MS)) {
    bandPeerReady = false;
    if (!bandDisconnectAlertActive) {
      bandDisconnectAlertActive = true;
      recordBandEvent("BAND_DISCONNECTED");
      beepBox(3, 100);
    }
    if (alarmActive) {
      if (motionDetectedForAlarm) stopAckedForActiveAlarm = false;
      else ringAckedForActiveAlarm = false;
    }
    Serial.println("ALERT: MemoryBand connection lost after initial link!");
  }

  if (!bandPeerReady && millis() - lastDiscoveryBroadcastMs >= DISCOVERY_INTERVAL_MS) {
    lastDiscoveryBroadcastMs = millis();
    sendEspNowPacket(ESPNOW_BROADCAST_MAC, "BOX_HELLO");
  }

  RtcDateTime now = Rtc.GetDateTime();
  uint32_t todayEpochDay = getCurrentEpochDay();
  char hmBuf[6];
  snprintf(hmBuf, sizeof(hmBuf), "%02d:%02d", now.Hour(), now.Minute());
  String curHM = String(hmBuf);

  uint32_t currentMinuteKey = now.TotalSeconds() / 60UL;
  if (now.IsValid() && currentMinuteKey != lastCheckedMinuteKey) {
    lastCheckedMinuteKey = currentMinuteKey;
    for (int i = 0; i < 4; i++) {
      if (slotDueAtCurrentTime(i, now, todayEpochDay, curHM)) {
        pendingDose[i] = true;
      }
    }
  }

  processWirelessAcknowledgements();
  serviceActiveDoseCycle(millis());

  if (!alarmActive && pirReady) {
    int nextDrawer = findPendingDose();
    if (nextDrawer >= 0) {
      pendingDose[nextDrawer] = false;
      triggerDoseDispense(nextDrawer, curHM);
    }
  }

  delay(10);
}
