#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <time.h>
#include "TrustRoots.h"
#include <DNSServer.h>
#include <EEPROM.h>
#include <ArduinoJson.h>
// Public HTTPS endpoint. Configure matching server API key.
const char*SERVER_URL = "https://mysmartplug.online/api/readings";
const char*API_KEY = "psu-smartplug-2026";
const char*AP_SSID = "MySmartPlug-Setup";
const char*AP_PASS = "12345678";
struct Config {
  uint32_t magic;
  char ssid[33], pass[65];
};
Config cfg;
ESP8266WebServer server(80);
DNSServer dns;
IPAddress apIP(192, 168, 4, 1);
bool ap = false, connecting = false, candidate = false, started = false, closePending = false;
const unsigned long UPLOAD_INTERVAL_MS = 3000UL;
unsigned long attempt = 0, retry = 0, closeAt = 0, lastUpload = 0, lastData = 0;
String ssid, pass, message, rx, latest;
bool overflow = false;
void status() {
  Serial.println(WiFi.status() == WL_CONNECTED ? "WIFI_CONNECTED" : connecting ? "CONNECTING" : ap ? "AP_MODE" : "IDLE");
}

void setupAP() {
  connecting = false;
  candidate = false;
  closePending = false;
  WiFi.disconnect();
  if (!ap) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
    ap = WiFi.softAP(AP_SSID, AP_PASS);
    if (ap) dns.start(53, "*", apIP);
  }
  retry = millis();
  status();
}

void connectTo(String s, String p, bool fresh) {
  if (!s.length()) {
    setupAP();
    return;
  }
  ssid = s;
  pass = p;
  candidate = fresh;
  closePending = false;
  WiFi.disconnect();
  WiFi.mode(ap ? WIFI_AP_STA : WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  attempt = millis();
  connecting = true;
  status();
}

String esc(String s) {
  s.replace("&", "&amp;");
  s.replace("<", "&lt;");
  s.replace(">", "&gt;");
  s.replace("'", "&#39;");
  s.replace("\"", "&quot;");
  return s;
}

bool allowed() {
  if (ap && server.client().localIP() == apIP) return true;
  server.send(403, "text/plain", "Setup hotspot only");
  return false;
}

void root() {
  if (!allowed()) return;
  String h = F("<!doctype html><meta name='viewport' content='width=device-width,initial-scale=1'><style>body{font:16px Arial;max-width:420px;margin:24px auto;padding:16px}input,select,button{box-sizing:border-box;width:100%;padding:12px;margin:8px 0}</style><h1>MySmartPlug</h1><h2>Wi-Fi setup</h2>");
  h += esc(message);
  if (connecting) {
    h += F("<p>Connecting...</p><script>setTimeout(()=>location.reload(),2000)</script>");
  } else {
    int n = WiFi.scanComplete();
    if (n == - 2) {
      WiFi.scanNetworks(true, true);
      n = - 1;
    }
    h += F("<form method='POST' action='/save'><select onchange=\"document.getElementById('s').value=this.value\"><option value=''>Select network</option>");
    for (int j = 0; j < n && j < 30; j++) {
      String s = WiFi.SSID(j);
      if (s.length()) h += "<option value='" + esc(s) + "'>" + esc(s) + " (" + String(WiFi.RSSI(j)) + " dBm)</option>";
    }
    h += F("</select><a href='/scan'>Refresh networks</a><input id='s' name='ssid' placeholder='SSID' required maxlength='32'><input name='pass' type='password' placeholder='Wi-Fi password' maxlength='64'><button>Connect &amp; Save</button></form>");
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html", h);
}

void save() {
  if (!allowed()) return;
  if (connecting || WiFi.scanComplete() == - 1) {
    server.send(409, "text/plain", "Busy; retry in a few seconds");
    return;
  }
  String s = server.arg("ssid"), p = server.arg("pass");
  if (!s.length() || s.length() > 32 || p.length() > 64 || (p.length() && p.length() < 8)) {
    server.send(400, "text/plain", "Invalid credentials");
    return;
  }
  WiFi.scanDelete();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
  message = "Connecting to " + s;
  connectTo(s, p, true);
}

void monitor() {
  unsigned long now = millis();
  if (connecting) {
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == ssid && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
      connecting = false;
      bool ok = true;
      if (candidate) {
        Config next = {
        };
        next.magic = 0xC0FFEE04;
        strlcpy(next.ssid, ssid.c_str(), 33);
        strlcpy(next.pass, pass.c_str(), 65);
        EEPROM.put(0, next);
        ok = EEPROM.commit();
        if (ok) cfg = next;
      }
      candidate = false;
      pass = "";
      message = ok ? "Connected; credentials saved." : "Connected but flash save failed.";
      closePending = ap && ok;
      closeAt = now;
      status();
    } else if (now - attempt >= 30000) {
      message = "Connection failed. Try again.";
      setupAP();
    }
  } else if (started && WiFi.status() != WL_CONNECTED) {
    if (!ap || (!WiFi.softAPgetStationNum() && now - retry >= 60000)) {
      if (cfg.ssid[0]) connectTo(cfg.ssid, cfg.pass, false);
      else setupAP();
    }
  } else if (closePending && now - closeAt >= 8000) {
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    ap = false;
    closePending = false;
  }
}

void command(String s) {
  if (s == "PING") Serial.println("PONG");
  else if (s == "STATUS") status();
  else if (s == "CONNECT") {
    if (!started) {
      started = true;
      connectTo(cfg.ssid, cfg.pass, false);
    } else status();
  } else if (s == "SETUP") {
    started = true;
    setupAP();
  } else if (s.startsWith("DATA,")) {
    latest = s;
    lastData = millis();
  }
}

void receive() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') {
      if (!overflow) command(rx);
      rx = "";
      overflow = false;
    } else if (c != '\r') {
      if (rx.length() < 256 && !overflow) rx += c;
      else overflow = true;
    }
  }
}

void upload() {
  if (WiFi.status() != WL_CONNECTED || ap || !latest.length() || millis() - lastData > 8000 || millis() - lastUpload < UPLOAD_INTERVAL_MS) return;
  lastUpload = millis();
  String fields[15];
  int start = 5, fieldCount = 0;
  while (fieldCount < 15) {
    int end = latest.indexOf(',', start);
    if (end < 0) { fields[fieldCount++] = latest.substring(start); break; }
    fields[fieldCount++] = latest.substring(start, end);
    start = end + 1;
    if (fieldCount == 15) return; // unexpected extra fields
  }
  // Fixed 15-field RMS/protection packet; field 3 reserved as NA.
  if (fieldCount != 15) return;
  StaticJsonDocument < 1024 > d;
  // Phase 6B.2B: calibrated voltage and raw RMS counts.
  char* endV=nullptr;
  const char* vText=fields[0].c_str();
  double v=strtod(vText,&endV);
  bool vValid=endV!=vText && !*endV && isfinite(v) && v>=0;
  if(vValid) d["voltage"]=v; else d["voltage"]=nullptr;
  const char* rawText=fields[13].c_str();
  char* endRaw=nullptr;
  double raw=strtod(rawText,&endRaw);
  if(endRaw!=rawText && !*endRaw && isfinite(raw) && raw>=0 && raw<=512) d["voltage_raw_counts"]=raw;
  else d["voltage_raw_counts"]=nullptr;
  const char* iText=fields[1].c_str();
  char* endI=nullptr;
  double amps=strtod(iText,&endI);
  bool iValid=endI!=iText && !*endI && isfinite(amps) && amps>=0 && amps<=20;
  if(iValid) d["current"]=amps; else d["current"]=nullptr;
  const char* iRawText=fields[14].c_str();
  char* endIRaw=nullptr;
  double iRaw=strtod(iRawText,&endIRaw);
  if(endIRaw!=iRawText && !*endIRaw && isfinite(iRaw) && iRaw>=0 && iRaw<=512) d["current_raw_counts"]=iRaw;
  else d["current_raw_counts"]=nullptr;
  char* endTemp = nullptr;
  const char* tempText = fields[2].c_str();
  double temp = strtod(tempText, &endTemp);
  bool tempValid = endTemp != tempText && *endTemp == 0 && temp >= -55.0 && temp <= 125.0;
  if (tempValid) d["temperature"] = temp;
  else d["temperature"] = nullptr;
  d["device_test_mask"] = fields[12].toInt();
  d["relay"] = fields[4];
  d["test_mask"] = fields[12].toInt();
  d["system_status"] = fields[5];
  d["trip_reason"] = fields[6];
  d["device_mode"] = fields[7];
  d["ack_id"] = fields[8].toInt();
  d["uptime_s"] = fields[10].toInt();
  d["esp_uptime_s"] = millis() / 1000UL;
  d["esp_reset_reason"] = ESP.getResetReason();
  d["esp_free_heap"] = ESP.getFreeHeap();
  d["wifi_rssi"] = WiFi.RSSI();
  d["temperature_valid"] = tempValid;
  d["voltage_source"] = vValid ? "sensor" : "unavailable";
  d["current_source"] = iValid ? "sensor" : "unavailable";
  String body;
  if (d.overflowed()) {
    Serial.println(F("JSON_OVERFLOW"));
    return;
  }
  serializeJson(d, body);
  if (time(nullptr) < 1700000000) return;
  BearSSL::WiFiClientSecure client;
  static BearSSL::X509List roots(TRUST_ROOTS);
  client.setTrustAnchors(&roots);
  HTTPClient http;
  http.setTimeout(5000);
  if (!http.begin(client, SERVER_URL)) return;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-API-Key", API_KEY);
  int code = http.POST(body);
  Serial.printf("HTTP:%d\n", code);
  if (code == 200) {
    StaticJsonDocument < 512 > reply;
    if (!deserializeJson(reply, http.getString())) {
      const char*m = reply["mode_command"] | "AUTO";
      const char*r = reply["relay_command"] | "none";
      Serial.printf("CMD,%s,%s,%lu,%lu,%u\n", m, r, reply["command_id"].as < unsigned long > (), reply["mode_command_id"].as < unsigned long > (), reply["test_mask"].as<unsigned int>());
    }
  }
  http.end();
}

void setup() {
  Serial.begin(9600);
  Serial.setDebugOutput(false);
  rx.reserve(181);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  WiFi.setAutoReconnect(false);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  EEPROM.begin(sizeof(Config));
  EEPROM.get(0, cfg);
  if (cfg.magic != 0xC0FFEE04) memset(&cfg, 0, sizeof(cfg));
  cfg.ssid[32] = 0;
  cfg.pass[64] = 0;
  server.on("/", HTTP_GET, root);
  server.on("/save", HTTP_POST, save);
  server.on("/scan", HTTP_GET, [] {
    if (!allowed()) return; if (!connecting && WiFi.scanComplete() != - 1) {
      WiFi.scanDelete(); WiFi.scanNetworks(true, true);
    }
    server.sendHeader("Location", "/"); server.send(302, "text/plain", "");
  });
  server.onNotFound([] {
    if (!allowed()) return; server.sendHeader("Location", "http://192.168.4.1/"); server.send(302, "text/plain", "");
  });
  server.begin();
  Serial.println("ESP_READY");
}

void loop() {
  receive();
  if (ap) {
    dns.processNextRequest();
    server.handleClient();
  }
  monitor();
  upload();
  delay(1);
}

