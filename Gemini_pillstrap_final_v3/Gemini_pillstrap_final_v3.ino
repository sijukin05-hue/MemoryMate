#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <math.h>

// =========================================================
// PILLSTRAP X WEARABLE BAND (2 PASSIVE BUZZERS + RSSI DISTANCE)
// =========================================================

const int BEEPER_1_PIN   = 4;   // Passive Buzzer 1 (+) -> GPIO 4
const int BEEPER_2_PIN   = 5;   // Passive Buzzer 2 (+) -> GPIO 5
const int STATUS_LED_PIN = 2;   // Optional status LED (set to 8 on C3 SuperMini, or -1 if unused)

const uint16_t PASSIVE_TONE_FREQ_HZ = 2000;
const uint16_t LOST_LINK_TONE_HZ    = 1200;

const uint8_t ESPNOW_CHANNEL = 1;
const uint8_t ESPNOW_BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

uint8_t boxMacAddress[6] = {0};
bool boxPaired = false;
bool boxEverConnectedThisBoot = false;
bool boxLostAlertActive = false;
volatile bool boxPeerPending = false;
uint8_t pendingBoxMac[6] = {0};

volatile int latestBoxRssi = 0;
volatile float latestEstDistanceM = -1.0f;
const int RSSI_AT_1M = -52;
const float PATH_LOSS_N = 2.4f;

float estimateDistanceMeters(int rssi) {
  if (rssi >= 0 || rssi < -110) return -1.0f;
  float ratio = (float)(RSSI_AT_1M - rssi) / (10.0f * PATH_LOSS_N);
  float dist = powf(10.0f, ratio);
  if (dist < 0.1f) dist = 0.1f;
  if (dist > 50.0f) dist = 50.0f;
  return dist;
}

typedef struct struct_message {
  char command[32];
  uint32_t alarmId;
  int16_t rssi;
  float estDistanceM;
} struct_message;

struct_message outgoingData;

volatile bool cmdRingPending = false;
volatile bool cmdStopPending = false;
volatile uint32_t pendingAlarmId = 0;

bool bandRinging = false;
uint32_t currentAlarmId = 0;
unsigned long lastBeepToggleMs = 0;
bool beepOutputState = false;
const unsigned long BAND_BEEP_ON_MS  = 250UL;
const unsigned long BAND_BEEP_OFF_MS = 350UL;

unsigned long lastHelloBroadcastMs = 0;
unsigned long lastPingSentMs = 0;
unsigned long lastBoxSeenMs = 0;
const unsigned long HELLO_INTERVAL_MS = 2000UL;
const unsigned long PING_INTERVAL_MS  = 4000UL;
const unsigned long BOX_TIMEOUT_MS    = 15000UL;

// =========================================================
// PASSIVE BUZZER HELPERS
// =========================================================

void initBeeperPin(int pin) {
  if (pin < 0) return;
  pinMode(pin, OUTPUT);
  ledcAttach(pin, PASSIVE_TONE_FREQ_HZ, 8);
  ledcWriteTone(pin, 0);
}

void setBeepers(bool on, uint16_t freqHz = PASSIVE_TONE_FREQ_HZ) {
  beepOutputState = on;
  uint32_t freq = on ? freqHz : 0;
  if (BEEPER_1_PIN >= 0) ledcWriteTone(BEEPER_1_PIN, freq);
  if (BEEPER_2_PIN >= 0) ledcWriteTone(BEEPER_2_PIN, freq);
  if (STATUS_LED_PIN >= 0) digitalWrite(STATUS_LED_PIN, on ? HIGH : LOW);
}

void startBandRing(uint32_t alarmId) {
  bandRinging = true;
  currentAlarmId = alarmId;
  lastBeepToggleMs = millis();
  setBeepers(true, PASSIVE_TONE_FREQ_HZ);
  Serial.printf("PillStrap X RINGING (Alarm ID: %lu)\n", (unsigned long)currentAlarmId);
}

void stopBandRing() {
  bandRinging = false;
  setBeepers(false);
  Serial.printf("PillStrap X STOPPED (Alarm ID: %lu)\n", (unsigned long)currentAlarmId);
}

// =========================================================
// ESP-NOW HELPERS & CALLBACKS
// =========================================================

void sendPacket(const uint8_t* destination, const char* cmd, uint32_t alarmId = 0) {
  memset(&outgoingData, 0, sizeof(outgoingData));
  strncpy(outgoingData.command, cmd, sizeof(outgoingData.command) - 1);
  outgoingData.alarmId = alarmId;
  outgoingData.rssi = (int16_t)latestBoxRssi;
  outgoingData.estDistanceM = latestEstDistanceM;
  esp_now_send(destination, (const uint8_t*)&outgoingData, sizeof(outgoingData));
}

bool addBoxPeer(const uint8_t* mac) {
  if (esp_now_is_peer_exist(mac)) return true;
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = ESPNOW_CHANNEL;
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  esp_err_t res = esp_now_add_peer(&peer);
  return (res == ESP_OK || res == ESP_ERR_ESPNOW_EXIST);
}

void processPendingBoxPeer() {
  if (!boxPeerPending) return;
  uint8_t mac[6];
  noInterrupts();
  memcpy(mac, pendingBoxMac, 6);
  boxPeerPending = false;
  interrupts();

  if (addBoxPeer(mac)) {
    memcpy(boxMacAddress, mac, 6);
    boxPaired = true;
    boxEverConnectedThisBoot = true;
    boxLostAlertActive = false;
    lastBoxSeenMs = millis();
    Serial.printf("Paired with PillMate Box: %02X:%02X:%02X:%02X:%02X:%02X | RSSI: %d dBm (~%.2f m)\n",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                  latestBoxRssi, latestEstDistanceM);
    sendPacket(boxMacAddress, "WATCH_PING", 0);
    lastPingSentMs = millis();
  }
}

void OnDataRecv(const esp_now_recv_info_t* recv_info, const uint8_t* dataBytes, int len) {
  if (recv_info == nullptr || dataBytes == nullptr || len != (int)sizeof(struct_message)) return;

  if (recv_info->rx_ctrl != nullptr && recv_info->rx_ctrl->rssi < 0) {
    latestBoxRssi = recv_info->rx_ctrl->rssi;
    latestEstDistanceM = estimateDistanceMeters(latestBoxRssi);
  }

  struct_message packet = {};
  memcpy(&packet, dataBytes, sizeof(packet));
  packet.command[sizeof(packet.command) - 1] = '\0';

  if (strcmp(packet.command, "BOX_HELLO") == 0) {
    lastBoxSeenMs = millis();
    memcpy((void*)pendingBoxMac, recv_info->src_addr, 6);
    boxPeerPending = true;
  } else if (strcmp(packet.command, "RING_BAND") == 0) {
    lastBoxSeenMs = millis();
    if (!boxPaired) {
      memcpy((void*)pendingBoxMac, recv_info->src_addr, 6);
      boxPeerPending = true;
    }
    pendingAlarmId = packet.alarmId;
    cmdRingPending = true;
  } else if (strcmp(packet.command, "STOP_BAND") == 0) {
    lastBoxSeenMs = millis();
    pendingAlarmId = packet.alarmId;
    cmdStopPending = true;
  }
}

void OnDataSent(const wifi_tx_info_t* tx_info, esp_now_send_status_t status) {
  (void)tx_info;
  (void)status;
}

// =========================================================
// SETUP & LOOP
// =========================================================

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== PillStrap X Band (2 Passive Buzzers + Distance) Booting ===");

  initBeeperPin(BEEPER_1_PIN);
  initBeeperPin(BEEPER_2_PIN);

  if (STATUS_LED_PIN >= 0) {
    pinMode(STATUS_LED_PIN, OUTPUT);
    digitalWrite(STATUS_LED_PIN, LOW);
  }

  setBeepers(true);
  delay(120);
  setBeepers(false);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    delay(1500);
    ESP.restart();
  }

  esp_now_register_recv_cb(OnDataRecv);
  esp_now_register_send_cb(OnDataSent);

  esp_now_peer_info_t bcastPeer = {};
  memcpy(bcastPeer.peer_addr, ESPNOW_BROADCAST_MAC, 6);
  bcastPeer.channel = ESPNOW_CHANNEL;
  bcastPeer.ifidx = WIFI_IF_STA;
  bcastPeer.encrypt = false;
  esp_now_add_peer(&bcastPeer);
}

void loop() {
  unsigned long nowMs = millis();

  processPendingBoxPeer();

  if (cmdRingPending) {
    noInterrupts();
    uint32_t rxAlarmId = pendingAlarmId;
    cmdRingPending = false;
    interrupts();

    lastBoxSeenMs = nowMs;
    if (!bandRinging || currentAlarmId != rxAlarmId) {
      startBandRing(rxAlarmId);
    }
    if (boxPaired) {
      sendPacket(boxMacAddress, "RING_ACK", rxAlarmId);
    }
  }

  if (cmdStopPending) {
    noInterrupts();
    uint32_t rxAlarmId = pendingAlarmId;
    cmdStopPending = false;
    interrupts();

    lastBoxSeenMs = nowMs;
    if (rxAlarmId == 0 || rxAlarmId == currentAlarmId || bandRinging) {
      stopBandRing();
    }
    if (boxPaired) {
      sendPacket(boxMacAddress, "STOP_ACK", rxAlarmId);
    }
  }

  if (bandRinging) {
    unsigned long elapsed = nowMs - lastBeepToggleMs;
    if (beepOutputState && elapsed >= BAND_BEEP_ON_MS) {
      setBeepers(false);
      lastBeepToggleMs = nowMs;
    } else if (!beepOutputState && elapsed >= BAND_BEEP_OFF_MS) {
      setBeepers(true, PASSIVE_TONE_FREQ_HZ);
      lastBeepToggleMs = nowMs;
    }
  }

  // Only alert for lost link if the band ALREADY connected once since boot
  if (boxPaired && boxEverConnectedThisBoot && (nowMs - lastBoxSeenMs >= BOX_TIMEOUT_MS)) {
    boxPaired = false;
    if (!boxLostAlertActive) {
      boxLostAlertActive = true;
      Serial.println("ALERT: Lost connection to PillMate Box!");
      if (!bandRinging) {
        setBeepers(true, LOST_LINK_TONE_HZ);
        delay(120);
        setBeepers(false);
        delay(80);
        setBeepers(true, LOST_LINK_TONE_HZ);
        delay(120);
        setBeepers(false);
      }
    }
  }

  if (!boxPaired) {
    if (nowMs - lastHelloBroadcastMs >= HELLO_INTERVAL_MS) {
      lastHelloBroadcastMs = nowMs;
      sendPacket(ESPNOW_BROADCAST_MAC, "WATCH_HELLO", 0);
    }
  } else {
    if (nowMs - lastPingSentMs >= PING_INTERVAL_MS) {
      lastPingSentMs = nowMs;
      sendPacket(boxMacAddress, "WATCH_PING", 0);
    }
  }

  delay(10);
}