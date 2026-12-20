#include "esp_camera.h"
#include <WiFi.h>
#include <cstring>
#include "esp_http_server.h"
#include "Config.h"

// AI Thinker ESP32-CAM with OV2640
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

static httpd_handle_t camera_httpd = nullptr;

static const char* STREAM_CONTENT_TYPE =
    "multipart/x-mixed-replace;boundary=memorymateframe";
static const char* STREAM_BOUNDARY = "\r\n--memorymateframe\r\n";
static const char* STREAM_PART =
    "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

bool initCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = CAMERA_FRAME_SIZE;
  config.jpeg_quality = CAMERA_JPEG_QUALITY;
  config.fb_count = psramFound() ? 2 : 1;
  config.grab_mode = CAMERA_GRAB_LATEST;
  config.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }
  return true;
}

static esp_err_t indexHandler(httpd_req_t* req) {
  static const char page[] =
      "<!doctype html><html><head><meta name='viewport' "
      "content='width=device-width,initial-scale=1'>"
      "<title>MemoryMate Camera</title>"
      "<style>body{font-family:Arial;background:#101820;color:#fff;"
      "text-align:center;margin:0;padding:18px}img{width:100%;max-width:800px;"
      "height:auto;border-radius:10px}</style></head><body>"
      "<h2>MemoryMate Live Camera</h2>"
      "<img src='/stream' alt='Live camera stream'>"
      "<p>Connected directly to the MemoryMate camera access point.</p>"
      "</body></html>";

  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t streamHandler(httpd_req_t* req) {
  camera_fb_t* fb = nullptr;
  char partHeader[64];

  esp_err_t res = httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
  if (res != ESP_OK) return res;

  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");

  while (true) {
    fb = esp_camera_fb_get();
    if (!fb) {
      Serial.println("Frame capture failed");
      res = ESP_FAIL;
      break;
    }

    res = httpd_resp_send_chunk(req, STREAM_BOUNDARY, strlen(STREAM_BOUNDARY));
    if (res == ESP_OK) {
      size_t hlen = snprintf(partHeader, sizeof(partHeader), STREAM_PART, fb->len);
      res = httpd_resp_send_chunk(req, partHeader, hlen);
    }
    if (res == ESP_OK) {
      res = httpd_resp_send_chunk(req, reinterpret_cast<const char*>(fb->buf), fb->len);
    }

    esp_camera_fb_return(fb);
    fb = nullptr;

    if (res != ESP_OK) break;
    vTaskDelay(pdMS_TO_TICKS(30));
  }

  if (fb) esp_camera_fb_return(fb);
  return res;
}

bool startCameraServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 80;
  config.ctrl_port = 32768;
  config.max_uri_handlers = 4;
  config.stack_size = 8192;

  if (httpd_start(&camera_httpd, &config) != ESP_OK) {
    Serial.println("HTTP server start failed");
    return false;
  }

  httpd_uri_t indexUri = {};
  indexUri.uri = "/";
  indexUri.method = HTTP_GET;
  indexUri.handler = indexHandler;
  indexUri.user_ctx = nullptr;

  httpd_uri_t streamUri = {};
  streamUri.uri = "/stream";
  streamUri.method = HTTP_GET;
  streamUri.handler = streamHandler;
  streamUri.user_ctx = nullptr;

  if (httpd_register_uri_handler(camera_httpd, &indexUri) != ESP_OK ||
      httpd_register_uri_handler(camera_httpd, &streamUri) != ESP_OK) {
    Serial.println("HTTP route registration failed");
    httpd_stop(camera_httpd);
    camera_httpd = nullptr;
    return false;
  }
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(700);
  Serial.println();
  Serial.println("MemoryMate ESP32-CAM AP stream starting");

  if (!initCamera()) {
    Serial.println("STOP: camera initialization failed.");
    while (true) delay(1000);
  }

  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);

  IPAddress localIp(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(localIp, gateway, subnet);

  if (!WiFi.softAP(CAM_AP_SSID, CAM_AP_PASSWORD, 1, false, 2)) {
    Serial.println("STOP: camera access point failed to start.");
    while (true) delay(1000);
  }

  Serial.print("Camera AP SSID: ");
  Serial.println(CAM_AP_SSID);
  Serial.print("Camera AP IP: ");
  Serial.println(WiFi.softAPIP());

  if (!startCameraServer()) {
    Serial.println("STOP: camera web server failed to start.");
    while (true) delay(1000);
  }

  Serial.println("Ready. Connect to the camera AP and open http://192.168.4.1");
}

void loop() {
  delay(1000);
}
