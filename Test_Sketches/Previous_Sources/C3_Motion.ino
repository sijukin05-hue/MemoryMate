#include <WiFi.h>
#include <HTTPClient.h>
#include "Config.h"

unsigned long lastMotionSent = 0;
unsigned long lastWiFiAttempt = 0;
int previousPirState = LOW;

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("C3 connecting");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(400); Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("C3 IP: "); Serial.println(WiFi.localIP());
  }
}

void sendMotionEvent() {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  String url = String("http://") + S3_IP + ":" + String(S3_PORT) + "/api/motion";
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  String body = "{\"device\":\"ESP32-C3\",\"event\":\"motion_detected\",\"millis\":" +
                String(millis()) + "}";
  int code = http.POST(body);
  Serial.printf("Motion POST result: %d\n", code);
  http.end();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIR_PIN, INPUT);
  connectWiFi();
  previousPirState = digitalRead(PIR_PIN);
  Serial.println("MemoryMate C3 motion node ready");
}

void loop() {
  if (WiFi.status() != WL_CONNECTED && millis() - lastWiFiAttempt > 10000) {
    lastWiFiAttempt = millis();
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
  int pirState = digitalRead(PIR_PIN);
  if (pirState == HIGH && previousPirState == LOW &&
      millis() - lastMotionSent >= MOTION_COOLDOWN_MS) {
    Serial.println("Motion detected");
    sendMotionEvent();
    lastMotionSent = millis();
  }
  previousPirState = pirState;
  delay(30);
}
