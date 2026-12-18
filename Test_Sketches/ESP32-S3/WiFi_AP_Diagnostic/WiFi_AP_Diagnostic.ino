/*
  MemoryMate — ESP32-S3 Wi-Fi AP Diagnostic
  Status: NOT YET TESTED on the target board
  Board: ESP32-S3 N16R8
  Purpose: Isolate Wi-Fi SoftAP startup from the main MemoryMate firmware.

  Test setup:
  - Disconnect external modules and servo power.
  - Connect only USB to the ESP32-S3.
  - Select the correct ESP32-S3 board and USB CDC settings in Arduino IDE.
  - Open Serial Monitor at 115200 baud.

  Expected:
  - "[PASS] Wi-Fi AP started!"
  - IP address normally 192.168.4.1
  - Repeating [ALIVE] messages without rebooting.

  Safety: This is a low-voltage diagnostic. Do not connect or disconnect
  peripherals while the board is powered.
*/

#include <WiFi.h>

const char* AP_SSID = "MemoryMate-Test";
const char* AP_PASSWORD = "12345678";

void setup() {
  Serial.begin(115200);
  delay(1500);

  Serial.println();
  Serial.println("================================");
  Serial.println(" MemoryMate Wi-Fi AP Test");
  Serial.println("================================");

  Serial.println("[1] ESP32-S3 is running.");
  Serial.printf("[2] Free heap: %u bytes\n", ESP.getFreeHeap());

  Serial.println("[3] Setting Wi-Fi mode to AP...");
  WiFi.mode(WIFI_AP);
  delay(500);

  Serial.println("[4] Starting access point...");
  bool started = WiFi.softAP(AP_SSID, AP_PASSWORD);

  if (started) {
    Serial.println("[PASS] Wi-Fi AP started!");
    Serial.print("SSID: ");
    Serial.println(AP_SSID);
    Serial.print("IP address: ");
    Serial.println(WiFi.softAPIP());
  } else {
    Serial.println("[FAIL] Wi-Fi AP could not start.");
  }

  Serial.println("[5] Diagnostic running.");
}

void loop() {
  static unsigned long lastPrint = 0;

  if (millis() - lastPrint >= 3000) {
    lastPrint = millis();

    Serial.printf(
      "[ALIVE] Uptime: %lu ms | Heap: %u bytes | AP clients: %u\n",
      millis(),
      ESP.getFreeHeap(),
      WiFi.softAPgetStationNum()
    );
  }

  delay(10);
}
