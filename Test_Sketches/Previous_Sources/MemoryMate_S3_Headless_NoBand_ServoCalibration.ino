#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ThreeWire.h>
#include <RtcDS1302.h>
#include <time.h>
#include <LittleFS.h>
#include <SPI.h>
#include <ESP_I2S.h>
#include <MFRC522.h>
#include <HTTPClient.h>
#include <esp_system.h>

// =========================================================
// MemoryMate BOX CONTROLLER (STANDALONE - NO BAND)
// ESP32-S3-N16R8
// HEADLESS TEMPORARY BUILD: RFID SPI (SCK=2,MOSI=1,MISO=42,SS=13,RST=47)
// MAX98357A I2S (4,5,6,7) + PIR (11) + BEEPER (20) + RTC (8,9,10)
// =========================================================

const char* AP_SSID = "MemoryMate-S3";
const char* AP_PASS = "12345678";

// Hardware Pin Definitions
const int SERVO_PINS[4] = {15, 16, 18, 17};
const int PIR_PIN       = 11;
const int BUZZER_PIN    = 20;
const int RTC_RST_PIN   = 8;
const int RTC_DAT_PIN   = 9;
const int RTC_CLK_PIN   = 10;

const int I2S_DIN_PIN   = 4;
const int I2S_BCLK_PIN  = 5;
const int I2S_LRC_PIN   = 6;
const int I2S_SD_PIN    = 7;

const int RFID_SCK_PIN  = 2;
const int RFID_MOSI_PIN = 1;

const int RFID_SS_PIN   = 13;
const int RFID_MISO_PIN = 42;
const int RFID_RST_PIN  = 47;

// Servo Configuration
const int DEFAULT_SERVO_CLOSED_ANGLE = 140;
const int DEFAULT_SERVO_OPEN_ANGLE   = 70;
int servoClosedAngles[4] = {140, 140, 140, 140};
int servoOpenAngles[4]   = {70,  70,  70,  70};

const int SERVO_STEP_DEG          = 5;
const unsigned long SERVO_STEP_PAUSE_MS = 15UL;
const uint32_t SERVO_MIN_PULSE_US = 500;
const uint32_t SERVO_MAX_PULSE_US = 2500;
const int SERVO_PWM_FREQ          = 50;
const int SERVO_PWM_RES_BITS      = 14;
bool servoReady[4]        = {false, false, false, false};
int currentServoAngle[4]  = {140, 140, 140, 140};

WebServer server(80);
Preferences prefs;
ThreeWire myWire(RTC_DAT_PIN, RTC_CLK_PIN, RTC_RST_PIN);
RtcDS1302<ThreeWire> Rtc(myWire);

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);
bool rfidReady = false;
String lastRfidUid = "None";
unsigned long lastRfidPollMs = 0;
const unsigned long RFID_POLL_INTERVAL_MS = 250UL;

I2SClass voiceI2s;
bool voiceI2sReady = false;
bool filesystemReady = false;

// Refill network peers
const char* CAMERA_URL = "http://192.168.4.2";
const char* C3_URL = "http://192.168.4.3";
enum RefillState { REFILL_IDLE, REFILL_SCANNING, REFILL_AWAIT_CONFIRM, REFILL_DRAWER_OPEN };
RefillState refillState = REFILL_IDLE;
int refillDrawer = -1;
String refillLabel = "";
unsigned long lastCameraPollMs = 0;
unsigned long refillStartedMs = 0;
void showAction(const String& a, const String& b, const String& c = "", unsigned long holdMs = 3500UL);
void printResetReason();
void serviceSerialCommands();
void handleSoftwareReset();


// Voice WAV Upload State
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

struct DrawerSlot {
  bool active;
  String medName;
  int pillsPerDose;
  String dayPattern;
  int dayInterval;
  String dailyMode;
  int dosesPerDay;
  String times[4];
  String firstDoseTime;
  int hourInterval;
  int initialPillsPutIn;
  int pillsLoaded;
  int courseDays;
  uint32_t startEpochDay;
  String lastDispensedHM;
};

DrawerSlot slots[4];

bool alarmActive = false;
int activeAlarmDrawer = -1;
bool motionDetectedForAlarm = false;
bool drawerOpenedForAlarm = false;
bool drawerClosedForActiveAlarm = false;
unsigned long firstMotionDetectedMs = 0;
uint32_t lastCheckedMinuteKey = UINT32_MAX;
const unsigned long DRAWER_CLOSE_DELAY_MS = 10000UL;

bool testWaitingForPir = false;
int testTargetDrawer = -1;
bool testDrawerOpened = false;
unsigned long testOpenedAtMs = 0;
const unsigned long TEST_DRAWER_OPEN_MS = 1500UL;

bool buzzerState = false;
unsigned long lastBuzzerToggleMs = 0;
const unsigned long BUZZER_ON_MS  = 250UL;
const unsigned long BUZZER_OFF_MS = 750UL;

bool pendingDose[4] = {false, false, false, false};

const unsigned long PIR_WARMUP_MS      = 60000UL;
const unsigned long PIR_ARM_LOW_MS     = 2000UL;
const unsigned long PIR_STABLE_HIGH_MS = 150UL;
unsigned long pirWarmupStartedMs = 0;
unsigned long pirLowSinceMs = 0;
bool pirReady = false;
unsigned long pirHighSinceMs = 0;

bool isTimeMatch(const DrawerSlot& s, int curH, int curM, const String& curHM);

String getRtcFormattedString() {
  RtcDateTime now = Rtc.GetDateTime();
  if (!now.IsValid()) return "RTC Invalid";
  char buf[24];
  snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u",
           now.Year(), now.Month(), now.Day(),
           now.Hour(), now.Minute(), now.Second());
  return String(buf);
}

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
    if (i + 1 < count) delay(durationMs);
    yield();
  }
  digitalWrite(BUZZER_PIN, prevState ? HIGH : LOW);
}

void initVoiceAmplifier() {
  pinMode(I2S_SD_PIN, OUTPUT);
  digitalWrite(I2S_SD_PIN, HIGH);
  voiceI2s.setPins(I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN, -1);
  voiceI2sReady = voiceI2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
  Serial.printf("MAX98357A I2S: %s\n", voiceI2sReady ? "OK" : "OFF");
}

void initSharedSpiAndPeripherals() {
  // TFT is intentionally not initialized in this temporary headless build.
  pinMode(RFID_SS_PIN, OUTPUT);
  digitalWrite(RFID_SS_PIN, HIGH);
  SPI.begin(RFID_SCK_PIN, RFID_MISO_PIN, RFID_MOSI_PIN, RFID_SS_PIN);
  delay(10);

  rfid.PCD_Init();
  delay(20);
  byte ver = rfid.PCD_ReadRegister(rfid.VersionReg);
  rfidReady = (ver != 0x00 && ver != 0xFF);
  digitalWrite(RFID_SS_PIN, HIGH);
  Serial.printf("RC522 VersionReg: 0x%02X (%s)\n", ver, rfidReady ? "OK" : "NOT DETECTED");
}

void pollRfidReader(unsigned long nowMs) {
  if (!rfidReady || (nowMs - lastRfidPollMs < RFID_POLL_INTERVAL_MS)) return;
  lastRfidPollMs = nowMs;

  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    digitalWrite(RFID_SS_PIN, HIGH);
    return;
  }

  String uidStr = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (i > 0) uidStr += ":";
    if (rfid.uid.uidByte[i] < 0x10) uidStr += "0";
    uidStr += String(rfid.uid.uidByte[i], HEX);
  }
  uidStr.toUpperCase();
  lastRfidUid = uidStr;

  Serial.printf("RFID Tag Scanned: %s\n", lastRfidUid.c_str());
  showAction("RFID", "DETECTED", lastRfidUid, 2500);
  beepBox(1, 70);

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  digitalWrite(RFID_SS_PIN, HIGH);
}

void showAction(const String& a, const String& b, const String& c, unsigned long holdMs) {
  (void)holdMs; // Display timing is unused in the headless temporary build.
  Serial.printf("[EVENT] %s | %s | %s\n", a.c_str(), b.c_str(), c.c_str());
}


void sendC3Beep(bool on) {
  HTTPClient http;
  http.setTimeout(300);
  String url = String(C3_URL) + (on ? "/beep?on=1" : "/beep?on=0");
  if (http.begin(url)) { http.GET(); http.end(); }
}

int drawerForLabel(String label) {
  label.trim(); label.toUpperCase();
  if (label == "BP") return 0;
  if (label == "DIABETES") return 1;
  if (label == "ALLERGY") return 2;
  if (label == "PAIN") return 3;
  return -1;
}

void startRefillSession() {
  if (refillState != REFILL_IDLE || alarmActive || testWaitingForPir) return;
  refillDrawer = -1; refillLabel = "";
  refillState = REFILL_SCANNING;
  refillStartedMs = millis();
  showAction("SCANNING", "LABEL...", "Show sticker to camera", 0);
  HTTPClient http;
  http.setTimeout(700);
  if (!http.begin(String(CAMERA_URL) + "/scan")) {
    refillState = REFILL_IDLE; showAction("CAMERA", "OFFLINE", "Check connection"); return;
  }
  int code = http.GET(); http.end();
  if (code < 200 || code >= 300) {
    refillState = REFILL_IDLE; showAction("CAMERA", "NOT READY", "Check camera");
  }
}

void serviceRefillCamera(unsigned long nowMs) {
  if (refillState != REFILL_SCANNING) return;
  if (nowMs - refillStartedMs > 30000UL) {
    refillState = REFILL_IDLE;
    showAction("SCAN", "TIMED OUT", "Press REFILL to retry");
    return;
  }
  if (nowMs - lastCameraPollMs < 500) return;
  lastCameraPollMs = nowMs;
  HTTPClient http; http.setTimeout(400);
  if (!http.begin(String(CAMERA_URL) + "/label")) return;
  int code = http.GET();
  String label = (code == 200) ? http.getString() : "";
  http.end();
  label.trim(); label.toUpperCase();
  if (!label.length() || label == "NONE" || label == "SCANNING") return;
  int idx = drawerForLabel(label);
  if (idx < 0) {
    refillState = REFILL_IDLE; showAction("UNKNOWN", "LABEL", "Try another sticker"); return;
  }
  refillLabel = label; refillDrawer = idx; refillState = REFILL_AWAIT_CONFIRM;
  showAction("RECOGNISED", label, "Confirm on webpage", 0);
}


void playVoiceFileTask(void* parameter) {
  uint8_t audioBuffer[512];
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int drawer = requestedVoiceDrawer;
    if (drawer < 0 || drawer > 3 || !voiceI2sReady) continue;

    String path = "/voice" + String(drawer + 1) + ".wav";
    if (!filesystemReady || !LittleFS.exists(path)) continue;

    File audioFile = LittleFS.open(path, "r");
    if (!audioFile || audioFile.size() <= 44 || !audioFile.seek(44)) {
      if (audioFile) audioFile.close();
      continue;
    }

    stopVoicePlayback = false;
    while (audioFile.available() >= 2 && !stopVoicePlayback) {
      size_t bytesRead = audioFile.read(audioBuffer, sizeof(audioBuffer));
      if (bytesRead < 2) break;
      voiceI2s.write(audioBuffer, bytesRead);
      taskYIELD();
    }
    audioFile.close();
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

void serviceWaitingMotionBuzzer(unsigned long nowMs) {
  bool shouldSound = (alarmActive && !motionDetectedForAlarm) ||
                     (testWaitingForPir && !testDrawerOpened);
  if (!shouldSound) {
    if (buzzerState) setBuzzerOutput(false);
    return;
  }
  unsigned long elapsed = nowMs - lastBuzzerToggleMs;
  if (buzzerState) {
    if (elapsed >= BUZZER_ON_MS) {
      setBuzzerOutput(false);
      lastBuzzerToggleMs = nowMs;
    }
  } else if (lastBuzzerToggleMs == 0 || elapsed >= BUZZER_OFF_MS) {
    setBuzzerOutput(true);
    lastBuzzerToggleMs = nowMs;
  }
}

bool isStablePirMotionDetected(unsigned long nowMs) {
  if (!pirReady) {
    pirHighSinceMs = 0;
    return false;
  }
  if (digitalRead(PIR_PIN) == HIGH) {
    if (pirHighSinceMs == 0) pirHighSinceMs = nowMs;
    if (nowMs - pirHighSinceMs >= PIR_STABLE_HIGH_MS) return true;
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
    yield();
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

void openDrawer(int index, bool slow = true) {
  if (index < 0 || index > 3) return;
  showAction("OPENING", "DRAWER " + String(index + 1), "Please wait", 0);
  if (slow) moveDrawerGradually(index, servoOpenAngles[index]);
  else writeDrawerAngleImmediate(index, servoOpenAngles[index]);
}

void closeDrawer(int index, bool slow = true) {
  if (index < 0 || index > 3) return;
  showAction("CLOSING", "DRAWER " + String(index + 1), "Please wait", 0);
  if (slow) moveDrawerGradually(index, servoClosedAngles[index]);
  else writeDrawerAngleImmediate(index, servoClosedAngles[index]);
}

bool servoManualControlAllowed() {
  return !alarmActive && !testWaitingForPir && refillState != REFILL_DRAWER_OPEN &&
         refillState != REFILL_SCANNING && refillState != REFILL_AWAIT_CONFIRM;
}

void handleServoMove() {
  int id = server.arg("id").toInt();
  int angle = server.arg("angle").toInt();
  if (id < 1 || id > 4 || angle < 0 || angle > 180) {
    server.send(400, "text/plain", "Invalid drawer or angle (0-180).");
    return;
  }
  int idx = id - 1;
  if (!servoReady[idx]) { server.send(503, "text/plain", "Servo PWM is not ready."); return; }
  if (!servoManualControlAllowed()) { server.send(409, "text/plain", "Manual servo test is locked during an active operation."); return; }
  moveDrawerGradually(idx, angle, 2, 20);
  Serial.printf("[SERVO] Drawer %d GPIO %d -> %d degrees\n", id, SERVO_PINS[idx], angle);
  server.send(200, "text/plain", "Drawer " + String(id) + " moved to " + String(angle) + " degrees.");
}

void handleServoPreset() {
  int id = server.arg("id").toInt();
  String position = server.arg("position");
  if (id < 1 || id > 4 || (position != "open" && position != "closed")) {
    server.send(400, "text/plain", "Invalid drawer or preset.");
    return;
  }
  int idx = id - 1;
  if (!servoReady[idx]) { server.send(503, "text/plain", "Servo PWM is not ready."); return; }
  if (!servoManualControlAllowed()) { server.send(409, "text/plain", "Manual servo test is locked during an active operation."); return; }
  int target = (position == "open") ? servoOpenAngles[idx] : servoClosedAngles[idx];
  moveDrawerGradually(idx, target);
  server.send(200, "text/plain", "Drawer " + String(id) + " moved to saved " + position + " angle: " + String(target));
}

bool setManualRtcDateTime(int year, int month, int day, int hour, int minute, int second) {
  if (year < 2020 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31 ||
      hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
    return false;
  }
  if (Rtc.GetIsWriteProtected()) Rtc.SetIsWriteProtected(false);
  if (!Rtc.GetIsRunning()) Rtc.SetIsRunning(true);
  RtcDateTime dt((uint16_t)year, (uint8_t)month, (uint8_t)day,
                 (uint8_t)hour, (uint8_t)minute, (uint8_t)second);
  if (!dt.IsValid()) return false;
  Rtc.SetDateTime(dt);
  lastCheckedMinuteKey = UINT32_MAX;
  for (int i = 0; i < 4; i++) slots[i].lastDispensedHM = "";
  return true;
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
  for (int t = 0; t < 4; t++) prefs.putString(("t" + String(t)).c_str(), slots[idx].times[t]);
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
    for (int t = 0; t < 4; t++) slots[idx].times[t] = prefs.getString(("t" + String(t)).c_str(), "08:00");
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

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>MemoryMate Control Panel</title>
  <style>
    * { box-sizing: border-box; font-family: system-ui, -apple-system, sans-serif; }
    body { margin: 0; padding: 16px; background: #120822; color: #fff; }
    .container { max-width: 560px; margin: 0 auto; }
    .card { background: #1e1035; border: 1px solid #6b21a8; border-radius: 14px; padding: 18px; margin-bottom: 14px; }
    h1 { margin: 0 0 8px; font-size: 20px; color: #facc15; }
    .section-title { margin: 14px 0 10px; padding-bottom: 4px; border-bottom: 1px solid #581c87; color: #fde047; font-size: 13px; font-weight: 700; text-transform: uppercase; }
    label { display: block; font-size: 13px; color: #e9d5ff; margin-bottom: 5px; }
    input, select { width: 100%; padding: 9px 11px; margin-bottom: 12px; border-radius: 8px; border: 1px solid #7e22ce; background: #2e1065; color: #fff; font-size: 14px; }
    .row { display: flex; gap: 10px; }
    .col { flex: 1; }
    .btn-y { width: 100%; padding: 12px; border: none; border-radius: 8px; background: #facc15; color: #1e1035; font-weight: 800; cursor: pointer; margin-top: 6px; }
    .btn-p { width: 100%; padding: 11px; border: 1px solid #c084fc; border-radius: 8px; background: #581c87; color: #fff; font-weight: 700; cursor: pointer; margin-top: 8px; }
    .status { font-size: 13px; color: #fde047; line-height: 1.5; }
    .hidden { display: none; }
  </style>
</head>
<body>
  <div class="container">
    <div class="card">
      <h1>MemoryMate Controller</h1>
      <div class="status" id="statusBox">Connecting...</div>
      <p id="alarmText" class="status"></p>
      <button type="button" class="btn-p" onclick="testSelectedDrawer()">Arm PIR (GPIO 11) & Test Selected Box</button>
    </div>

    <div class="card">
      <div class="section-title">Servo calibration & manual testing</div>
      <p class="status">Test one drawer at a time. Move in small steps and stop before the mechanism binds. Values are saved in ESP32 flash.</p>
      <div class="section-title">Drawer 1 — GPIO 15</div>
      <label for="angle1">Test angle: <span id="angle1Value">140</span>°</label>
      <input type="range" id="angle1" min="0" max="180" value="140" oninput="showAngle(1,this.value)" onchange="moveServo(1,this.value)">
      <div class="row"><div class="col"><label for="closed1">Closed angle</label><input type="number" id="closed1" min="0" max="180" value="140"></div><div class="col"><label for="open1">Open angle</label><input type="number" id="open1" min="0" max="180" value="70"></div></div>
      <button class="btn-p" onclick="presetServo(1,'closed')">Move to CLOSED</button><button class="btn-p" onclick="presetServo(1,'open')">Move to OPEN</button><button class="btn-p" onclick="nudgeServo(1,-2)">−2°</button><button class="btn-p" onclick="nudgeServo(1,2)">+2°</button>
      <div class="section-title">Drawer 2 — GPIO 16</div>
      <label for="angle2">Test angle: <span id="angle2Value">140</span>°</label>
      <input type="range" id="angle2" min="0" max="180" value="140" oninput="showAngle(2,this.value)" onchange="moveServo(2,this.value)">
      <div class="row"><div class="col"><label for="closed2">Closed angle</label><input type="number" id="closed2" min="0" max="180" value="140"></div><div class="col"><label for="open2">Open angle</label><input type="number" id="open2" min="0" max="180" value="70"></div></div>
      <button class="btn-p" onclick="presetServo(2,'closed')">Move to CLOSED</button><button class="btn-p" onclick="presetServo(2,'open')">Move to OPEN</button><button class="btn-p" onclick="nudgeServo(2,-2)">−2°</button><button class="btn-p" onclick="nudgeServo(2,2)">+2°</button>
      <div class="section-title">Drawer 3 — GPIO 18</div>
      <label for="angle3">Test angle: <span id="angle3Value">140</span>°</label>
      <input type="range" id="angle3" min="0" max="180" value="140" oninput="showAngle(3,this.value)" onchange="moveServo(3,this.value)">
      <div class="row"><div class="col"><label for="closed3">Closed angle</label><input type="number" id="closed3" min="0" max="180" value="140"></div><div class="col"><label for="open3">Open angle</label><input type="number" id="open3" min="0" max="180" value="70"></div></div>
      <button class="btn-p" onclick="presetServo(3,'closed')">Move to CLOSED</button><button class="btn-p" onclick="presetServo(3,'open')">Move to OPEN</button><button class="btn-p" onclick="nudgeServo(3,-2)">−2°</button><button class="btn-p" onclick="nudgeServo(3,2)">+2°</button>
      <div class="section-title">Drawer 4 — GPIO 17</div>
      <label for="angle4">Test angle: <span id="angle4Value">140</span>°</label>
      <input type="range" id="angle4" min="0" max="180" value="140" oninput="showAngle(4,this.value)" onchange="moveServo(4,this.value)">
      <div class="row"><div class="col"><label for="closed4">Closed angle</label><input type="number" id="closed4" min="0" max="180" value="140"></div><div class="col"><label for="open4">Open angle</label><input type="number" id="open4" min="0" max="180" value="70"></div></div>
      <button class="btn-p" onclick="presetServo(4,'closed')">Move to CLOSED</button><button class="btn-p" onclick="presetServo(4,'open')">Move to OPEN</button><button class="btn-p" onclick="nudgeServo(4,-2)">−2°</button><button class="btn-p" onclick="nudgeServo(4,2)">+2°</button>
      <button type="button" class="btn-y" onclick="saveAllServoAngles()">SAVE ALL CALIBRATION VALUES</button>
      <p id="servoStatus" class="status">Servo calibration ready.</p>
    </div>

    <div class="card">
      <div class="section-title">Manual RTC Date & Time</div>
      <div class="row">
        <div class="col"><label for="manualDate">Date</label><input type="date" id="manualDate" value="2026-12-16"></div>
        <div class="col"><label for="manualTime">Time</label><input type="time" id="manualTime" step="1" value="12:07:00"></div>
      </div>
      <button type="button" class="btn-p" onclick="sendManualTime()">Set Date & Time on ESP32</button>

      <form id="medForm">
        <div class="section-title">Drawer Schedule</div>
        <div class="row">
          <div class="col">
            <label for="drawer">Drawer</label>
            <select id="drawer" name="drawer">
              <option value="1">Box / Drawer 1 (GPIO 15)</option>
              <option value="2">Box / Drawer 2 (GPIO 16)</option>
              <option value="3">Box / Drawer 3 (GPIO 18)</option>
              <option value="4">Box / Drawer 4 (GPIO 17)</option>
            </select>
          </div>
          <div class="col">
            <label for="pillsPerDose">Pills / Dose</label>
            <input type="number" id="pillsPerDose" name="pillsPerDose" min="1" max="10" value="1">
          </div>
        </div>
        <label for="medName">Medicine Name</label>
        <input type="text" id="medName" name="medName" placeholder="e.g., Morning Dose" required>

        <div class="row">
          <div class="col">
            <label for="dayPattern">Day Pattern</label>
            <select id="dayPattern" name="dayPattern" onchange="toggleDayBox()">
              <option value="daily">Every Day (1d)</option>
              <option value="alternate">Alternate (2d)</option>
              <option value="weekly">Weekly (7d)</option>
              <option value="custom_days">Custom Interval</option>
            </select>
          </div>
          <div class="col" id="dayIntCol">
            <label for="dayInterval">Every N Days</label>
            <input type="number" id="dayInterval" name="dayInterval" min="1" max="60" value="1">
          </div>
        </div>

        <label for="dailyMode">Daily Mode</label>
        <select id="dailyMode" name="dailyMode" onchange="toggleDailyBox()">
          <option value="fixed_times">Fixed Times</option>
          <option value="hourly_interval">Every X Hours</option>
        </select>

        <div id="fixedBox">
          <label for="dosesPerDay">Doses / Day</label>
          <select id="dosesPerDay" name="dosesPerDay">
            <option value="1">1</option><option value="2">2</option><option value="3">3</option><option value="4">4</option>
          </select>
          <div class="row">
            <div class="col"><label for="time1">Time 1</label><input type="time" id="time1" name="time1" value="08:00"></div>
            <div class="col"><label for="time2">Time 2</label><input type="time" id="time2" name="time2" value="14:00"></div>
          </div>
          <div class="row">
            <div class="col"><label for="time3">Time 3</label><input type="time" id="time3" name="time3" value="20:00"></div>
            <div class="col"><label for="time4">Time 4</label><input type="time" id="time4" name="time4" value="23:00"></div>
          </div>
        </div>

        <div id="hourlyBox" class="hidden">
          <div class="row">
            <div class="col"><label for="firstDoseTime">First Time</label><input type="time" id="firstDoseTime" name="firstDoseTime" value="08:00"></div>
            <div class="col"><label for="hourInterval">Every (Hours)</label><input type="number" id="hourInterval" name="hourInterval" min="1" max="24" value="6"></div>
          </div>
        </div>

        <div class="row">
          <div class="col"><label for="pillsLoaded">Pills Loaded</label><input type="number" id="pillsLoaded" name="pillsLoaded" min="1" max="200" value="14"></div>
          <div class="col"><label for="courseDays">Course Days</label><input type="number" id="courseDays" name="courseDays" min="1" max="365" value="7"></div>
        </div>

        <button type="button" class="btn-y" onclick="saveSchedule()">Save Alarm to ESP32</button>
      </form>
    </div>

    <div class="card">
      <div class="section-title">Camera-assisted refill</div>
      <p class="status" id="refillStatus">Ready. Press REFILL to scan.</p>
      <button type="button" class="btn-y" onclick="startRefill()">REFILL</button>
      <p class="status" id="refillDetected"></p>
      <button type="button" class="btn-p" onclick="confirmRefill()">CONFIRM & OPEN DRAWER</button>
      <label for="refillAdded">Pills added</label>
      <input type="number" id="refillAdded" min="0" max="500" value="0">
      <button type="button" class="btn-y" onclick="finishRefill()">FINISH REFILL</button>
      <button type="button" class="btn-p" onclick="cancelRefill()">CANCEL REFILL</button>
    </div>
    <div class="card">
      <div class="section-title">Voice Reminder WAV (16kHz Mono 16-bit)</div>
      <label for="voiceDrawer">Drawer</label>
      <select id="voiceDrawer">
        <option value="1">Drawer 1</option><option value="2">Drawer 2</option>
        <option value="3">Drawer 3</option><option value="4">Drawer 4</option>
      </select>
      <input type="file" id="voiceFile" accept=".wav,audio/wav">
      <button type="button" class="btn-y" onclick="uploadVoice()">Convert & Upload Voice WAV</button>
      <p id="voiceStatus" class="status"></p>
    </div>
  </div>

  <script>
    function showAngle(id, value) {
      document.getElementById('angle' + id + 'Value').textContent = value;
    }
    async function moveServo(id, angle) {
      const st = document.getElementById('servoStatus');
      try {
        const r = await fetch('/servo-move?id=' + id + '&angle=' + encodeURIComponent(angle), {cache:'no-store'});
        st.textContent = await r.text();
      } catch (e) { st.textContent = 'Servo command failed: ' + e.message; }
    }
    async function nudgeServo(id, delta) {
      const slider = document.getElementById('angle' + id);
      slider.value = Math.max(0, Math.min(180, Number(slider.value) + delta));
      showAngle(id, slider.value);
      await moveServo(id, slider.value);
    }
    async function presetServo(id, position) {
      const st = document.getElementById('servoStatus');
      try {
        const r = await fetch('/servo-preset?id=' + id + '&position=' + position, {cache:'no-store'});
        st.textContent = await r.text();
      } catch (e) { st.textContent = 'Preset failed: ' + e.message; }
    }
    async function saveAllServoAngles() {
      const q = new URLSearchParams();
      for (let i = 1; i <= 4; i++) {
        const c = Number(document.getElementById('closed' + i).value);
        const o = Number(document.getElementById('open' + i).value);
        if (!Number.isInteger(c) || !Number.isInteger(o) || c < 0 || c > 180 || o < 0 || o > 180) {
          document.getElementById('servoStatus').textContent = 'Angles must be whole numbers from 0 to 180.'; return;
        }
        q.set('c' + i, c); q.set('o' + i, o);
      }
      const r = await fetch('/save-angles?' + q.toString(), {cache:'no-store'});
      document.getElementById('servoStatus').textContent = await r.text();
    }
    function toggleDayBox() {
      const p = document.getElementById('dayPattern').value;
      const el = document.getElementById('dayInterval');
      if (p === 'daily') el.value = 1;
      else if (p === 'alternate') el.value = 2;
      else if (p === 'weekly') el.value = 7;
    }
    function toggleDailyBox() {
      const m = document.getElementById('dailyMode').value;
      document.getElementById('fixedBox').classList.toggle('hidden', m !== 'fixed_times');
      document.getElementById('hourlyBox').classList.toggle('hidden', m !== 'hourly_interval');
    }
    async function sendManualTime() {
      const d = document.getElementById('manualDate').value;
      const t = document.getElementById('manualTime').value;
      if (!d || !t) return alert('Select date and time.');
      const [y, mo, day] = d.split('-').map(Number);
      const [h, mi, s = 0] = t.split(':').map(Number);
      const qs = new URLSearchParams({ year: y, month: mo, day: day, hour: h, minute: mi, second: s });
      const r = await fetch('/set-time?' + qs.toString(), { cache: 'no-store' });
      alert(await r.text());
    }
    async function saveSchedule() {
      const f = document.getElementById('medForm');
      if (!f.reportValidity()) return;
      const body = new URLSearchParams(new FormData(f)).toString();
      const r = await fetch('/save', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
      alert(await r.text());
    }
    async function testSelectedDrawer() {
      const id = document.getElementById('drawer').value;
      const r = await fetch('/test-drawer?id=' + encodeURIComponent(id), { cache: 'no-store' });
      alert(await r.text());
    }
    async function convertTo16kMonoWav(file) {
      const AC = window.AudioContext || window.webkitAudioContext;
      const ctx = new AC();
      try {
        const dec = await ctx.decodeAudioData((await file.arrayBuffer()).slice(0));
        const rate = 16000;
        const outLen = Math.max(1, Math.floor(dec.duration * rate));
        const mono = new Float32Array(dec.length);
        for (let ch = 0; ch < dec.numberOfChannels; ch++) {
          const data = dec.getChannelData(ch);
          for (let i = 0; i < dec.length; i++) mono[i] += data[i] / dec.numberOfChannels;
        }
        const buf = new ArrayBuffer(44 + outLen * 2);
        const view = new DataView(buf);
        const pcm = new Int16Array(buf, 44, outLen);
        const ratio = dec.sampleRate / rate;
        for (let i = 0; i < outLen; i++) {
          const pos = i * ratio;
          const idx0 = Math.min(Math.floor(pos), mono.length - 1);
          const idx1 = Math.min(idx0 + 1, mono.length - 1);
          const frac = pos - idx0;
          let s = mono[idx0] * (1 - frac) + mono[idx1] * frac;
          s = Math.max(-1, Math.min(1, s));
          pcm[i] = s < 0 ? Math.round(s * 32768) : Math.round(s * 32767);
        }
        const writeStr = (off, str) => { for (let i = 0; i < str.length; i++) view.setUint8(off + i, str.charCodeAt(i)); };
        writeStr(0, 'RIFF'); view.setUint32(4, 36 + outLen * 2, true); writeStr(8, 'WAVE');
        writeStr(12, 'fmt '); view.setUint32(16, 16, true); view.setUint16(20, 1, true);
        view.setUint16(22, 1, true); view.setUint32(24, rate, true); view.setUint32(28, rate * 2, true);
        view.setUint16(32, 2, true); view.setUint16(34, 16, true); writeStr(36, 'data');
        view.setUint32(40, outLen * 2, true);
        return new Blob([buf], { type: 'audio/wav' });
      } finally {
        await ctx.close().catch(() => {});
      }
    }
    async function uploadVoice() {
      const file = document.getElementById('voiceFile').files[0];
      const drawer = document.getElementById('voiceDrawer').value;
      const st = document.getElementById('voiceStatus');
      if (!file) { st.textContent = 'Select a WAV/audio file first.'; return; }
      try {
        st.textContent = 'Converting to 16kHz mono WAV...';
        const wav = await convertTo16kMonoWav(file);
        if (wav.size > 1500000) throw new Error('Exceeds 1.5 MB limit.');
        const fd = new FormData();
        fd.append('audio', wav, 'voice.wav');
        st.textContent = 'Uploading...';
        const r = await fetch('/voice-upload?drawer=' + encodeURIComponent(drawer), { method: 'POST', body: fd });
        st.textContent = await r.text();
      } catch (e) {
        st.textContent = 'Upload failed: ' + e.message;
      }
    }
    async function startRefill() {
      const r = await fetch('/refill-start', {method:'POST'});
      document.getElementById('refillStatus').textContent = await r.text();
    }
    async function confirmRefill() {
      const r = await fetch('/refill-confirm', {method:'POST'});
      document.getElementById('refillStatus').textContent = await r.text();
    }
    async function finishRefill() {
      const n = document.getElementById('refillAdded').value;
      const r = await fetch('/refill-finish?added='+encodeURIComponent(n), {method:'POST'});
      document.getElementById('refillStatus').textContent = await r.text();
    }
    async function cancelRefill() {
      const r = await fetch('/refill-cancel', {method:'POST'});
      document.getElementById('refillStatus').textContent = await r.text();
    }
    let servoConfigLoaded = false;
    function poll() {
      fetch('/status', { cache: 'no-store' }).then(r => r.json()).then(d => {
        if (!servoConfigLoaded && d.servoOpen && d.servoClosed && d.servoAngles) {
          for (let i = 1; i <= 4; i++) {
            document.getElementById('open' + i).value = d.servoOpen[i - 1];
            document.getElementById('closed' + i).value = d.servoClosed[i - 1];
            document.getElementById('angle' + i).value = d.servoAngles[i - 1];
            showAngle(i, d.servoAngles[i - 1]);
          }
          servoConfigLoaded = true;
        }
        const states = ['IDLE','SCANNING','AWAITING CONFIRMATION','DRAWER OPEN'];
        document.getElementById('refillStatus').textContent = 'Refill: ' + states[d.refillState] +
          (d.refillLabel ? ' — ' + d.refillLabel + ' / Drawer ' + d.refillDrawer : '');
        if (d.refillState === 2) document.getElementById('refillDetected').textContent =
          'Recognised ' + d.refillLabel + '. Target drawer: ' + d.refillDrawer;
        document.getElementById('statusBox').innerHTML =
          "RTC: " + d.rtcTime +
          " | PIR(11): " + (d.pirReady ? "READY" : "WARMING") +
          " | RFID: " + d.lastRfidUid +
          " | Heap: " + d.freeHeap + " B";
        document.getElementById('alarmText').textContent = d.alarmActive
          ? ("Alarm on Drawer " + d.alarmDrawer + " — Beeper on GPIO 20 waiting for PIR on GPIO 11.")
          : "Standby.";
      }).catch(() => {});
    }
    poll();
    setInterval(poll, 1000);
  </script>
</body>
</html>
)rawliteral";

void handleRoot() { server.send_P(200, "text/html", INDEX_HTML); }

void handleSetTime() {
  if (!server.hasArg("year") || !server.hasArg("month") || !server.hasArg("day") ||
      !server.hasArg("hour") || !server.hasArg("minute")) {
    server.send(400, "text/plain", "Missing date/time params.");
    return;
  }
  int sec = server.hasArg("second") ? server.arg("second").toInt() : 0;
  if (setManualRtcDateTime(server.arg("year").toInt(), server.arg("month").toInt(),
                           server.arg("day").toInt(), server.arg("hour").toInt(),
                           server.arg("minute").toInt(), sec)) {
    showAction("CLOCK", "UPDATED", "RTC time saved", 2500);
    server.send(200, "text/plain", "RTC set: " + getRtcFormattedString());
  } else {
    server.send(400, "text/plain", "Invalid date/time.");
  }
}

void handleSaveAngles() {
  if (!servoManualControlAllowed()) {
    server.send(409, "text/plain", "Cannot change calibration during an active operation.");
    return;
  }
  for (int i = 0; i < 4; i++) {
    String cKey = "c" + String(i + 1);
    String oKey = "o" + String(i + 1);
    if (server.hasArg(cKey)) {
      int value = server.arg(cKey).toInt();
      if (value < 0 || value > 180) { server.send(400, "text/plain", "Closed angles must be 0-180."); return; }
      servoClosedAngles[i] = value;
    }
    if (server.hasArg(oKey)) {
      int value = server.arg(oKey).toInt();
      if (value < 0 || value > 180) { server.send(400, "text/plain", "Open angles must be 0-180."); return; }
      servoOpenAngles[i] = value;
    }
  }
  saveServoAnglesToFlash();
  server.send(200, "text/plain", "All four drawer calibrations saved to flash. Use the individual controls to test movement.");
}

void handlePreviewAngle() {
  int id = server.arg("id").toInt();
  if (id < 1 || id > 4) { server.send(400, "text/plain", "Invalid drawer ID."); return; }
  int idx = id - 1;
  if (!servoManualControlAllowed()) { server.send(409, "text/plain", "Manual servo test is locked during an active operation."); return; }
  if (server.hasArg("closed")) servoClosedAngles[idx] = constrain(server.arg("closed").toInt(), 0, 180);
  if (server.hasArg("open")) servoOpenAngles[idx] = constrain(server.arg("open").toInt(), 0, 180);
  moveDrawerGradually(idx, servoOpenAngles[idx]);
  server.send(200, "text/plain", "Drawer " + String(id) + " moved to open angle. Use the CLOSED button to return it.");
}

bool validateVoiceWavHeader(const uint8_t* header) {
  if (memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0 ||
      memcmp(header + 12, "fmt ", 4) != 0 || memcmp(header + 36, "data", 4) != 0) {
    voiceUploadError = "Invalid WAV header.";
    return false;
  }
  uint16_t format = (uint16_t)header[20] | ((uint16_t)header[21] << 8);
  uint16_t channels = (uint16_t)header[22] | ((uint16_t)header[23] << 8);
  uint32_t sampleRate = (uint32_t)header[24] | ((uint32_t)header[25] << 8) |
                        ((uint32_t)header[26] << 16) | ((uint32_t)header[27] << 24);
  uint16_t blockAlign = (uint16_t)header[32] | ((uint16_t)header[33] << 8);
  uint16_t bits = (uint16_t)header[34] | ((uint16_t)header[35] << 8);
  if (format != 1 || channels != 1 || sampleRate != 16000 || blockAlign != 2 || bits != 16) {
    voiceUploadError = "Requires PCM 16-bit mono 16 kHz WAV.";
    return false;
  }
  return true;
}

void handleVoiceUploadData() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    voiceUploadOk = false; voiceUploadError = ""; voiceUploadBytes = 0;
    voiceUploadHeaderBytes = 0; voiceUploadHeaderValidated = false;
    voiceUploadDrawer = server.arg("drawer").toInt();
    if (voiceUploadDrawer < 1 || voiceUploadDrawer > 4 || !filesystemReady) {
      voiceUploadError = "Invalid drawer or filesystem unavailable.";
      return;
    }
    voiceUploadFinalPath = "/voice" + String(voiceUploadDrawer) + ".wav";
    voiceUploadTempPath = "/voice" + String(voiceUploadDrawer) + ".tmp";
    if (LittleFS.exists(voiceUploadTempPath)) LittleFS.remove(voiceUploadTempPath);
    voiceUploadFile = LittleFS.open(voiceUploadTempPath, "w");
    if (!voiceUploadFile) voiceUploadError = "Failed to open temp file.";
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (voiceUploadError.length() || !voiceUploadFile) return;
    if (voiceUploadBytes + upload.currentSize > MAX_VOICE_FILE_BYTES) {
      voiceUploadError = "Exceeds 1.5 MB limit.";
      voiceUploadFile.close();
      return;
    }
    size_t offset = 0;
    if (!voiceUploadHeaderValidated) {
      size_t needed = 44 - voiceUploadHeaderBytes;
      size_t copyBytes = min(needed, (size_t)upload.currentSize);
      if (copyBytes > 0) {
        memcpy(voiceUploadHeader + voiceUploadHeaderBytes, upload.buf, copyBytes);
        voiceUploadHeaderBytes += copyBytes;
        offset += copyBytes;
      }
      if (voiceUploadHeaderBytes == 44) {
        if (!validateVoiceWavHeader(voiceUploadHeader) || voiceUploadFile.write(voiceUploadHeader, 44) != 44) {
          voiceUploadFile.close();
          return;
        }
        voiceUploadHeaderValidated = true;
      }
    }
    if (voiceUploadHeaderValidated && offset < upload.currentSize) {
      size_t rem = upload.currentSize - offset;
      if (voiceUploadFile.write(upload.buf + offset, rem) != rem) {
        voiceUploadError = "Flash write failed.";
        voiceUploadFile.close();
        return;
      }
    }
    voiceUploadBytes += upload.currentSize;
  } else if (upload.status == UPLOAD_FILE_END) {
    if (voiceUploadFile) voiceUploadFile.close();
    if (!voiceUploadError.length() && voiceUploadHeaderValidated && voiceUploadBytes >= 44 && LittleFS.exists(voiceUploadTempPath)) {
      String bak = "/voice" + String(voiceUploadDrawer) + ".bak";
      if (LittleFS.exists(bak)) LittleFS.remove(bak);
      bool hadPrev = LittleFS.exists(voiceUploadFinalPath);
      if (hadPrev) LittleFS.rename(voiceUploadFinalPath, bak);
      if (LittleFS.rename(voiceUploadTempPath, voiceUploadFinalPath)) {
        if (hadPrev && LittleFS.exists(bak)) LittleFS.remove(bak);
        voiceUploadOk = true;
      } else {
        voiceUploadError = "Finalize failed.";
        if (hadPrev && LittleFS.exists(bak)) LittleFS.rename(bak, voiceUploadFinalPath);
      }
    } else if (!voiceUploadError.length()) {
      voiceUploadError = "Incomplete WAV upload.";
    }
    if (!voiceUploadOk && voiceUploadTempPath.length() && LittleFS.exists(voiceUploadTempPath)) {
      LittleFS.remove(voiceUploadTempPath);
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (voiceUploadFile) voiceUploadFile.close();
    if (voiceUploadTempPath.length() && LittleFS.exists(voiceUploadTempPath)) LittleFS.remove(voiceUploadTempPath);
    voiceUploadError = "Upload aborted.";
  }
}

void handleVoiceUploadComplete() {
  if (voiceUploadOk && !voiceUploadError.length()) {
    server.send(200, "text/plain", "Saved (" + String(voiceUploadBytes) + " bytes).");
  } else {
    server.send(400, "text/plain", voiceUploadError.length() ? voiceUploadError : "Upload failed.");
  }
  voiceUploadOk = false;
}

void handleSave() {
  int drawerNum = server.arg("drawer").toInt();
  if (drawerNum < 1 || drawerNum > 4) { server.send(400, "text/plain", "Invalid drawer"); return; }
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
  showAction("SCHEDULE", "SAVED", "Drawer " + String(drawerNum), 2500);
  beepBox(1, 120);
  server.send(200, "text/plain", "Saved Drawer " + String(drawerNum));
}

void handleTestDrawer() {
  int id = server.arg("id").toInt();
  if (id < 1 || id > 4) { server.send(400, "text/plain", "Invalid id"); return; }
  int idx = id - 1;
  if (!servoReady[idx]) { server.send(500, "text/plain", "Servo PWM not ready"); return; }
  if (!pirReady) { server.send(503, "text/plain", "PIR warming up"); return; }
  if (alarmActive) { server.send(409, "text/plain", "Dose cycle active"); return; }
  testWaitingForPir = true;
  testTargetDrawer = idx;
  testDrawerOpened = false;
  testOpenedAtMs = 0;
  pirHighSinceMs = 0;
  setBuzzerOutput(true);
  lastBuzzerToggleMs = millis();
  server.send(200, "text/plain", "Drawer " + String(id) + " armed for PIR on GPIO 11.");
}

void handleRefillStart() {
  if (refillState != REFILL_IDLE || alarmActive || testWaitingForPir) {
    server.send(409, "text/plain", "Busy. Finish the current action first."); return;
  }
  startRefillSession();
  server.send(refillState == REFILL_SCANNING ? 200 : 503, "text/plain",
              refillState == REFILL_SCANNING ? "Refill scan started." : "Camera unavailable.");
}
void handleRefillConfirm() {
  if (refillState != REFILL_AWAIT_CONFIRM || refillDrawer < 0 || refillDrawer > 3) {
    server.send(409, "text/plain", "No recognised refill target."); return;
  }
  int idx = refillDrawer;
  if (!servoReady[idx]) {
    server.send(503, "text/plain", "Drawer servo is not ready."); return;
  }
  showAction("OPENING", "DRAWER " + String(idx + 1), "Refill in progress", 0);
  openDrawer(idx, true);
  refillState = REFILL_DRAWER_OPEN;
  showAction("DRAWER " + String(idx + 1), "IS OPEN", "Enter added pill count", 0);
  server.send(200, "text/plain", "Drawer opened. Enter added pills, then finish.");
}
void handleRefillFinish() {
  if (refillState != REFILL_DRAWER_OPEN || refillDrawer < 0 || refillDrawer > 3) {
    server.send(409, "text/plain", "No refill drawer is open."); return;
  }
  if (!server.hasArg("added")) { server.send(400, "text/plain", "Missing count."); return; }
  int added = server.arg("added").toInt();
  if (added < 0 || added > 500) { server.send(400, "text/plain", "Count must be 0-500."); return; }
  int idx = refillDrawer;
  slots[idx].pillsLoaded = constrain(slots[idx].pillsLoaded + added, 0, 9999);
  saveSlotToFlash(idx);
  showAction("CLOSING", "DRAWER " + String(idx + 1), "Please wait", 0);
  closeDrawer(idx, true);
  int stock = slots[idx].pillsLoaded;
  refillState = REFILL_IDLE; refillDrawer = -1; refillLabel = "";
  showAction("REFILL", "COMPLETE", String(stock) + " PILLS RECORDED");
  server.send(200, "text/plain", "Refill complete. Recorded stock: " + String(stock));
}
void handleRefillCancel() {
  if (refillState == REFILL_DRAWER_OPEN && refillDrawer >= 0 && refillDrawer < 4) {
    showAction("CLOSING", "DRAWER " + String(refillDrawer + 1), "Cancelling", 0);
    closeDrawer(refillDrawer, true);
  }
  refillState = REFILL_IDLE; refillDrawer = -1; refillLabel = "";
  showAction("REFILL", "CANCELLED", "System ready");
  server.send(200, "text/plain", "Refill cancelled.");
}

void handleStatus() {
  String alarmMed = (alarmActive && activeAlarmDrawer >= 0 && activeAlarmDrawer <= 3)
                    ? slots[activeAlarmDrawer].medName : "";
  String json = "{";
  json += "\"rtcTime\":\"" + jsonEscape(getRtcFormattedString()) + "\",";
  json += "\"pirReady\":" + String(pirReady ? "true" : "false") + ",";
  json += "\"alarmActive\":" + String(alarmActive ? "true" : "false") + ",";
  json += "\"alarmDrawer\":" + String(alarmActive ? (activeAlarmDrawer + 1) : 0) + ",";
  json += "\"alarmMedName\":\"" + jsonEscape(alarmMed) + "\",";
  json += "\"rfidReady\":" + String(rfidReady ? "true" : "false") + ",";
  json += "\"lastRfidUid\":\"" + jsonEscape(lastRfidUid) + "\",";
  json += "\"refillState\":" + String((int)refillState) + ",";
  json += "\"refillDrawer\":" + String(refillDrawer >= 0 ? refillDrawer + 1 : 0) + ",";
  json += "\"refillLabel\":\"" + jsonEscape(refillLabel) + "\",";
  json += "\"uptimeMs\":" + String((unsigned long)millis()) + ",";
  json += "\"freeHeap\":" + String((unsigned)ESP.getFreeHeap()) + ",";
  json += "\"filesystemReady\":" + String(filesystemReady ? "true" : "false") + ",";
  json += "\"voiceReady\":" + String(voiceI2sReady ? "true" : "false") + ",";
  json += "\"servoReady\":[";
  for (int i = 0; i < 4; i++) { if (i) json += ","; json += servoReady[i] ? "true" : "false"; }
  json += "],\"servoAngles\":[";
  for (int i = 0; i < 4; i++) { if (i) json += ","; json += String(currentServoAngle[i]); }
  json += "],\"servoOpen\":[";
  for (int i = 0; i < 4; i++) { if (i) json += ","; json += String(servoOpenAngles[i]); }
  json += "],\"servoClosed\":[";
  for (int i = 0; i < 4; i++) { if (i) json += ","; json += String(servoClosedAngles[i]); }
  json += "]";
  json += "}";
  server.send(200, "application/json", json);
}

bool isTimeMatch(const DrawerSlot& s, int curH, int curM, const String& curHM) {
  if (s.dailyMode == "fixed_times") {
    for (int i = 0; i < s.dosesPerDay; i++) {
      if (s.times[i] == curHM) return true;
    }
    return false;
  }
  int startH = s.firstDoseTime.substring(0, 2).toInt();
  int startM = s.firstDoseTime.substring(3, 5).toInt();
  if (curM != startM) return false;
  int diffH = (curH - startH + 24) % 24;
  return (diffH % s.hourInterval) == 0;
}

void triggerDoseDispense(int idx, const String& curHM) {
  if (alarmActive || !pirReady || idx < 0 || idx > 3) return;
  slots[idx].lastDispensedHM = curHM;
  slots[idx].pillsLoaded = (slots[idx].pillsLoaded >= slots[idx].pillsPerDose)
                           ? (slots[idx].pillsLoaded - slots[idx].pillsPerDose) : 0;
  saveSlotToFlash(idx);

  activeAlarmDrawer = idx;
  alarmActive = true;
  motionDetectedForAlarm = false;
  drawerOpenedForAlarm = false;
  drawerClosedForActiveAlarm = false;
  firstMotionDetectedMs = 0;
  pirHighSinceMs = 0;
  setBuzzerOutput(true);
  lastBuzzerToggleMs = millis();
  sendC3Beep(true);
  showAction("MEDICINE", "TIME", "Drawer " + String(idx + 1), 0);
  startVoicePlayback(idx);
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

void updatePirReadiness(unsigned long nowMs) {
  if (pirReady) return;
  if (nowMs - pirWarmupStartedMs < PIR_WARMUP_MS) return;
  if (digitalRead(PIR_PIN) == LOW) {
    if (pirLowSinceMs == 0) pirLowSinceMs = nowMs;
    if (nowMs - pirLowSinceMs >= PIR_ARM_LOW_MS) {
      pirReady = true;
      pirHighSinceMs = 0;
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
  } else if (nowMs - testOpenedAtMs >= TEST_DRAWER_OPEN_MS) {
    closeDrawer(testTargetDrawer, true);
    testWaitingForPir = false;
    testTargetDrawer = -1;
    testDrawerOpened = false;
    testOpenedAtMs = 0;
    pirHighSinceMs = 0;
  }
}

void resetAlarmCycleState() {
  setBuzzerOutput(false);
  sendC3Beep(false);
  showAction("DOSE", "CYCLE DONE", "System ready");
  alarmActive = false;
  activeAlarmDrawer = -1;
  motionDetectedForAlarm = false;
  drawerOpenedForAlarm = false;
  drawerClosedForActiveAlarm = false;
  firstMotionDetectedMs = 0;
  pirHighSinceMs = 0;
  lastCheckedMinuteKey = UINT32_MAX;
}

void serviceActiveDoseCycle(unsigned long nowMs) {
  serviceWaitingMotionBuzzer(nowMs);
  serviceLevel2TestDrawer(nowMs);
  if (!alarmActive || activeAlarmDrawer < 0 || !pirReady) return;

  if (!motionDetectedForAlarm && isStablePirMotionDetected(nowMs)) {
    motionDetectedForAlarm = true;
    firstMotionDetectedMs = millis();
    setBuzzerOutput(false);
    if (!drawerOpenedForAlarm) {
      openDrawer(activeAlarmDrawer, true);
      drawerOpenedForAlarm = true;
    }
  }

  if (motionDetectedForAlarm && drawerOpenedForAlarm && !drawerClosedForActiveAlarm &&
      nowMs - firstMotionDetectedMs >= DRAWER_CLOSE_DELAY_MS) {
    closeDrawer(activeAlarmDrawer, true);
    drawerClosedForActiveAlarm = true;
    resetAlarmCycleState();
  }
}

void printResetReason() {
  esp_reset_reason_t reason = esp_reset_reason();
  const char* label = "UNKNOWN";
  switch (reason) {
    case ESP_RST_UNKNOWN:   label = "UNKNOWN"; break;
    case ESP_RST_POWERON:   label = "POWER-ON"; break;
    case ESP_RST_EXT:       label = "EXTERNAL RESET PIN"; break;
    case ESP_RST_SW:        label = "SOFTWARE RESET"; break;
    case ESP_RST_PANIC:     label = "PANIC / CRASH"; break;
    case ESP_RST_INT_WDT:   label = "INTERRUPT WATCHDOG"; break;
    case ESP_RST_TASK_WDT:  label = "TASK WATCHDOG"; break;
    case ESP_RST_WDT:       label = "OTHER WATCHDOG"; break;
    case ESP_RST_DEEPSLEEP: label = "DEEP SLEEP WAKE"; break;
    case ESP_RST_BROWNOUT:  label = "BROWNOUT / SUPPLY VOLTAGE"; break;
    case ESP_RST_SDIO:      label = "SDIO RESET"; break;
    default: break;
  }
  Serial.printf("\n[BOOT] Reset reason code=%d : %s\n", (int)reason, label);
  Serial.printf("[BOOT] Free heap: %u bytes\n", (unsigned)ESP.getFreeHeap());
}

void handleSoftwareReset() {
  server.send(200, "text/plain", "Software reset requested. Restarting ESP32-S3.");
  Serial.println("[RESET] Requested through web endpoint.");
  delay(250);
  ESP.restart();
}

void serviceSerialCommands() {
  static String command;
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\r' || ch == '\n') {
      command.trim();
      command.toUpperCase();
      if (command == "RESET" || command == "RESTART") {
        Serial.println("[RESET] Manual serial reset requested.");
        Serial.flush();
        delay(100);
        ESP.restart();
      } else if (command == "RESET_REASON" || command == "STATUS") {
        printResetReason();
        Serial.printf("[STATUS] Uptime=%lu ms, heap=%u, minHeap=%u\n",
                      (unsigned long)millis(), (unsigned)ESP.getFreeHeap(),
                      (unsigned)ESP.getMinFreeHeap());
      } else if (command.length()) {
        Serial.println("[COMMAND] Use RESET or RESET_REASON");
      }
      command = "";
    } else if (command.length() < 40) {
      command += ch;
    }
  }
}

void setup() {
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  buzzerState = false;

  Serial.begin(115200);
  delay(100);
  printResetReason();
  unsigned long waitStart = millis();
  while (!Serial && (millis() - waitStart < 2500UL)) {
    delay(10);
  }
  delay(150);

  filesystemReady = LittleFS.begin(false);
  Serial.printf("LittleFS: %s\n", filesystemReady ? "OK" : "NOT MOUNTED (no auto-format attempted)");
  yield();

  initSharedSpiAndPeripherals();
  yield();

  initVoiceAmplifier();
  yield();

  loadServoAnglesFromFlash();
  for (int i = 0; i < 4; i++) {
    servoReady[i] = ledcAttach(SERVO_PINS[i], SERVO_PWM_FREQ, SERVO_PWM_RES_BITS);
    if (servoReady[i]) {
      writeDrawerAngleImmediate(i, servoClosedAngles[i]);
      Serial.printf("[SERVO] Drawer %d GPIO %d attached; boot angle=%d\n", i + 1, SERVO_PINS[i], servoClosedAngles[i]);
    } else {
      Serial.printf("[SERVO] Drawer %d GPIO %d ATTACH FAILED\n", i + 1, SERVO_PINS[i]);
    }
    yield();
  }

  pinMode(PIR_PIN, INPUT);
  pirWarmupStartedMs = millis();

  if (voiceI2sReady) {
    xTaskCreatePinnedToCore(playVoiceFileTask, "MemoryMateVoice", 4096, nullptr, 1, &voicePlaybackTaskHandle, 1);
  }

  Rtc.Begin();
  if (Rtc.GetIsWriteProtected()) Rtc.SetIsWriteProtected(false);
  if (!Rtc.GetIsRunning()) Rtc.SetIsRunning(true);
  RtcDateTime bootNow = Rtc.GetDateTime();
  if (!bootNow.IsValid() || bootNow.Year() < 2024 || bootNow.Year() > 2099) {
    Serial.println("[RTC] Invalid clock. Set the correct date/time from the webpage before enabling schedules.");
  }
  loadAllSlotsFromFlash();
  yield();

  WiFi.mode(WIFI_AP);
  bool apStarted = WiFi.softAP(AP_SSID, AP_PASS, 1);
  WiFi.setSleep(false);
  Serial.printf("[WIFI] SoftAP start: %s\n", apStarted ? "OK" : "FAILED");

  Serial.print("MemoryMate AP IP: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/set-time", HTTP_GET, handleSetTime);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/save-angles", HTTP_GET, handleSaveAngles);
  server.on("/preview-angle", HTTP_GET, handlePreviewAngle);
  server.on("/servo-move", HTTP_GET, handleServoMove);
  server.on("/servo-preset", HTTP_GET, handleServoPreset);
  server.on("/test-drawer", HTTP_GET, handleTestDrawer);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/reset", HTTP_POST, handleSoftwareReset);
  server.on("/refill-start", HTTP_POST, handleRefillStart);
  server.on("/refill-confirm", HTTP_POST, handleRefillConfirm);
  server.on("/refill-finish", HTTP_POST, handleRefillFinish);
  server.on("/refill-cancel", HTTP_POST, handleRefillCancel);
  server.on("/voice-upload", HTTP_POST, handleVoiceUploadComplete, handleVoiceUploadData);
  server.begin();

  beepBox(1, 150);
  Serial.println("MemoryMate-S3 HEADLESS MAIN BUILD READY.");
  Serial.println("Serial commands: RESET, RESET_REASON");
  Serial.println("Web reset: POST http://192.168.4.1/reset");
}

void loop() {
  server.handleClient();
  serviceRefillCamera(millis());
  serviceSerialCommands();
  pollRfidReader(millis());
  updatePirReadiness(millis());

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
