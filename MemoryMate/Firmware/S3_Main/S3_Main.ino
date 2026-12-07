#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>
#include <ESPmDNS.h>
#include "Config.h"

WebServer server(HTTP_PORT);
Servo servos[4];

String cameraIP;
unsigned long cameraLastSeen = 0;
unsigned long lastWiFiAttempt = 0;
String lastMotionEvent = "No motion event received";
unsigned long motionEventCount = 0;

const char DASHBOARD[] PROGMEM = R"HTML(
<!doctype html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MemoryMate</title>
<style>
body{font-family:system-ui,Arial;margin:0;background:#101722;color:#eef3fa}
main{max-width:850px;margin:auto;padding:20px}
section{background:#1b2838;border-radius:14px;padding:16px;margin:14px 0}
small,.muted{color:#aab8c8}button{padding:10px 14px;margin:4px;border:0;border-radius:8px;background:#3478d4;color:white}
input{width:100%}.status{font-family:monospace;white-space:pre-wrap;overflow-wrap:anywhere}
img{max-width:100%;border-radius:10px;background:#0b1119}
</style></head><body><main>
<h1>MemoryMate</h1><div class="muted">Local device dashboard</div>
<section><h2>System status</h2><div id="status" class="status">Connecting...</div><button onclick="refresh()">Refresh</button></section>
<section><h2>Servo controls</h2><p class="muted">Test with mechanisms unloaded and calibrated.</p><div id="servos"></div></section>
<section><h2>Camera</h2><div id="camstatus">Checking camera...</div><img id="photo" alt="Camera snapshot">
<p><button onclick="snapshot()">Take snapshot</button></p></section>
<section><h2>Motion</h2><div id="motion" class="status">No event yet</div></section>
</main><script>
async function api(path,opts={}){const r=await fetch(path,opts);if(!r.ok)throw Error(await r.text());return r}
async function refresh(){try{const d=await(await api('/api/status')).json();
document.getElementById('status').textContent=JSON.stringify(d,null,2);
document.getElementById('motion').textContent=d.lastMotionEvent+'\nEvents: '+d.motionEventCount;
document.getElementById('camstatus').textContent=d.cameraOnline?'Camera online: '+d.cameraIP:'Camera offline / not registered';
}catch(e){document.getElementById('status').textContent='S3 connection error: '+e}}
async function moveServo(i){const a=Number(document.getElementById('a'+i).value);
try{await api('/api/servo?index='+i+'&angle='+a,{method:'POST'});}catch(e){alert(e)}}
function makeControls(){let h='';for(let i=0;i<4;i++)h+=
'<div><b>Servo '+(i+1)+'</b><input id="a'+i+'" type="range" min="0" max="180" value="90" oninput="document.getElementById(\'v'+i+'\').textContent=this.value"><span id="v'+i+'">90</span>° <button onclick="moveServo('+i+')">Move</button></div>';
document.getElementById('servos').innerHTML=h}
async function snapshot(){try{const d=await(await api('/api/camera')).json();if(!d.online){alert('Camera is not registered yet');return}
document.getElementById('photo').src='http://'+d.ip+'/capture?t='+Date.now();}catch(e){alert('Camera request failed: '+e)}}
makeControls();refresh();setInterval(refresh,4000);
</script></body></html>
)HTML";

void sendJson(int code, const String &body) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(code, "application/json", body);
}

void handleRoot() { server.send(200, "text/html", DASHBOARD); }

void handleStatus() {
  bool online = cameraIP.length() && millis() - cameraLastSeen < CAMERA_HEARTBEAT_TIMEOUT_MS;
  String json = "{";
  json += "\"device\":\"MemoryMate-S3\",";
  json += "\"wifiConnected\":true,";
  json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  json += "\"cameraOnline\":" + String(online ? "true" : "false") + ",";
  json += "\"cameraIP\":\"" + (online ? cameraIP : "") + "\",";
  json += "\"motionEventCount\":" + String(motionEventCount) + ",";
  json += "\"lastMotionEvent\":\"" + lastMotionEvent + "\"}";
  sendJson(200, json);
}

void handleCameraRegister() {
  String body = server.arg("plain");
  int p = body.indexOf("\"ip\"");
  int colon = body.indexOf(':', p);
  int q1 = body.indexOf('"', colon + 1);
  int q2 = body.indexOf('"', q1 + 1);
  if (p < 0 || colon < 0 || q1 < 0 || q2 < 0) {
    sendJson(400, "{\"error\":\"Expected JSON body with ip\"}");
    return;
  }
  cameraIP = body.substring(q1 + 1, q2);
  cameraLastSeen = millis();
  sendJson(200, "{\"ok\":true}");
}

void handleCameraInfo() {
  bool online = cameraIP.length() && millis() - cameraLastSeen < CAMERA_HEARTBEAT_TIMEOUT_MS;
  sendJson(200, String("{\"online\":") + (online ? "true" : "false") +
           ",\"ip\":\"" + (online ? cameraIP : "") + "\"}");
}

void handleMotion() {
  if (!server.hasArg("plain")) {
    sendJson(400, "{\"error\":\"Expected JSON body\"}");
    return;
  }
  lastMotionEvent = server.arg("plain");
  motionEventCount++;
  Serial.println("Motion event: " + lastMotionEvent);
  sendJson(200, "{\"ok\":true}");
}

void handleServo() {
  if (!server.hasArg("index") || !server.hasArg("angle")) {
    sendJson(400, "{\"error\":\"Use index and angle\"}");
    return;
  }
  int index = server.arg("index").toInt();
  int angle = server.arg("angle").toInt();
  if (index < 0 || index > 3 || angle < 0 || angle > 180) {
    sendJson(400, "{\"error\":\"index 0-3; angle 0-180\"}");
    return;
  }
  servos[index].write(angle);
  sendJson(200, "{\"ok\":true,\"index\":" + String(index) +
                 ",\"angle\":" + String(angle) + "}");
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(S3_HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to hotspot");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(400); Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("S3 IP: "); Serial.println(WiFi.localIP());
    Serial.println("Use this IP in C3_Motion/Config.h and ESP32_CAM/Config.h");
    MDNS.begin(S3_HOSTNAME);
  } else Serial.println("Wi-Fi not connected; retrying in loop");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nMemoryMate S3 starting");
  for (int i = 0; i < 4; i++) {
    servos[i].setPeriodHertz(50);
    servos[i].attach(SERVO_PINS[i], SERVO_MIN_US, SERVO_MAX_US);
    servos[i].write(90);
  }

  connectWiFi();
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/camera/register", HTTP_POST, handleCameraRegister);
  server.on("/api/camera", HTTP_GET, handleCameraInfo);
  server.on("/api/motion", HTTP_POST, handleMotion);
  server.on("/api/servo", HTTP_POST, handleServo);
  server.begin();
  Serial.println("MemoryMate dashboard server started");
}

void loop() {
  server.handleClient();
  if (WiFi.status() != WL_CONNECTED && millis() - lastWiFiAttempt > 10000) {
    lastWiFiAttempt = millis();
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}
