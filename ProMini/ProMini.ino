#include <Arduino.h>
#include <string.h>
#include "Communication.h"
#include "Sensors.h"
#include "Protection.h"
Sensors temperatureSensor;
// DS18B20 acquisition and existing bench controls.
Communication communication;
// Bench testing only. Keep mains disconnected.
const bool COMMON_ANODE = false;
const byte RGB_R = 5, RGB_G = 6, RGB_B = 9;
const bool ACS_ACTIVE_HIGH = false, ZMPT_ACTIVE_HIGH = false, TEMP_ACTIVE_HIGH = false, RELAY_ACTIVE_HIGH = false, BUZZER_ACTIVE_HIGH = true;
const char*mode = "AUTO";
const char* fault = nullptr;
bool restartArmed = false;
bool controlSeen = false;
bool outlet = false;
unsigned long ack = 0, modeAck = 0, lastRx = 0, lastPoll = 0, lastReport = 0;
byte link = 0;
bool seen = false;
byte mask = 0;
unsigned long lastControl = 0;
void applyOutputs(bool relayOn, byte sensorMask) {
  // Relay is controlled independently from sensor power.
  digitalWrite(7, relayOn ? RELAY_ACTIVE_HIGH : !RELAY_ACTIVE_HIGH);
  digitalWrite(A3, (sensorMask & 2) ? ZMPT_ACTIVE_HIGH : !ZMPT_ACTIVE_HIGH);
  digitalWrite(4, (sensorMask & 4) ? ACS_ACTIVE_HIGH : !ACS_ACTIVE_HIGH);
  if ((mask ^ sensorMask) & 8) {
    digitalWrite(A4, (sensorMask & 8) ? TEMP_ACTIVE_HIGH : !TEMP_ACTIVE_HIGH);
    temperatureSensor.setEnabled((sensorMask & 8) != 0);
  }

  temperatureSensor.enableVoltage((sensorMask & 2) != 0);
  temperatureSensor.enableCurrent((sensorMask & 4) != 0);
  outlet = relayOn;
  mask = (sensorMask & 14) | (relayOn ? 1 : 0);
}

void trip(const char* reason) {
  fault = reason;
  restartArmed = false;
  applyOutputs(false, mask & 14);
}
const char* presentFault() {
  return electricalFault(temperatureSensor.voltageValid(), temperatureSensor.currentValid(),
                         temperatureSensor.voltage(), temperatureSensor.current());
}
void protect() {
  if (outlet) {
    const char* reason = presentFault();
    if (reason) trip(reason);
  }
}
const char* systemStatus() {
  if (fault) return "critical";
  if (!strcmp(mode,"SLEEP")) return "sleep";
  if ((mask & 6) != 6) return "unavailable";
  if (presentFault()) return "warning";
  return outlet ? "normal" : "standby";
}
const char* statusReason() {
  if (fault) return fault;
  if (!strcmp(mode,"SLEEP")) return "none";
  const char* reason = presentFault();
  return reason ? reason : "none";
}

void color(byte r, byte g, byte b) {
  analogWrite(RGB_R, COMMON_ANODE ? 255 - r : r);
  analogWrite(RGB_G, COMMON_ANODE ? 255 - g : g);
  analogWrite(RGB_B, COMMON_ANODE ? 255 - b : b);
}

void inactive(byte pin, bool activeHigh) {
  digitalWrite(pin, !activeHigh);
  pinMode(pin, OUTPUT);
}

void command(char*s) {
  if (!strcmp(s,"show") || !strncmp(s,"cv ",3) || !strcmp(s,"save") || !strcmp(s,"resetcal")) { temperatureSensor.voltageCommand(s); return; }
  if (!strcmp(s, "PONG") || !strcmp(s, "ESP_READY")) {
    seen = true;
    lastRx = millis();
    // PONG confirms UART, not a Wi-Fi state. Preserve a known link state.
    if (!strcmp(s, "ESP_READY") || link == 0) link = 1;
    Serial.println(F("CONNECT"));
    return;
  }
  if (!strcmp(s, "WIFI_CONNECTED")) link = 3;
  else if (!strcmp(s, "AP_MODE") || !strcmp(s, "WIFI_FAILED")) link = 2;
  else if (!strcmp(s, "CONNECTING") || !strcmp(s, "WIFI_DISCONNECTED") || !strcmp(s, "IDLE")) link = 1;
  else if (!strncmp(s, "CMD,", 4)) {
    char *m = strtok(s + 4, ",");
    char *r = strtok(NULL, ",");
    char *a = strtok(NULL, ",");
    char *b = strtok(NULL, ",");
    char *bits = strtok(NULL, ",");
    if (!m || !r || !a || !b || !bits) return;

    const char *next = !strcmp(m, "AUTO") ? "AUTO" :
                       !strcmp(m, "MAINTENANCE") ? "MAINTENANCE" :
                       !strcmp(m, "SLEEP") ? "SLEEP" : NULL;
    if (!next) return;

    unsigned long mid = strtoul(b, NULL, 10);
    unsigned long cid = strtoul(a, NULL, 10);
    char *maskEnd = NULL;
    unsigned long requested = strtoul(bits, &maskEnd, 10);
    if (maskEnd == bits || *maskEnd || requested > 15) return;

    // A validated CMD is sent by the ESP after a successful HTTPS response.
    seen = true;
    lastRx = millis();
    link = 3;

    bool newCommand = cid != ack && (!strcmp(r,"on") || !strcmp(r,"off"));
    bool modeChanged = strcmp(mode, next) != 0;
    mode = next;
    modeAck = mid;
    if (!strcmp(r,"on") || !strcmp(r,"off")) ack = cid;
    if (controlSeen && millis() - lastControl > 10000UL) restartArmed = false;
    lastControl = millis();
    controlSeen = true;
    if (modeChanged) { restartArmed = false; applyOutputs(false, mask & 14); }
    if (!strcmp(mode, "SLEEP")) {
      restartArmed = false;
      applyOutputs(false, 0);
      return;
    }
    byte sensors = !strcmp(mode, "AUTO") ? 14 : ((byte)requested & 14);
    if (outlet && (sensors & 6) != 6) trip("sensor_disabled");
    applyOutputs(outlet, sensors);
    protect();
    if (newCommand && !strcmp(r, "off")) {
      applyOutputs(false, sensors);
      restartArmed = true; // explicit OFF, then fresh ON; fault remains visible
    } else if (newCommand && !strcmp(r, "on")) {
      if (restartArmed && (sensors & 6) == 6 && !presentFault()) {
        fault = nullptr;
        applyOutputs(true, sensors);
      }
      restartArmed = false; // rejected ON also requires a new OFF
    }
    return;
  } else return;
  seen = true;
  lastRx = millis();
}

void report() {
  Serial.print(F("DATA,"));
  if (temperatureSensor.voltageValid()) Serial.print(temperatureSensor.voltage(),2);
  else Serial.print(F("NA"));
  Serial.print(',');
  if (temperatureSensor.currentValid()) Serial.print(temperatureSensor.current(),3);
  else Serial.print(F("NA"));
  Serial.print(',');
  if (temperatureSensor.valid()) Serial.print(temperatureSensor.temperature(), 2);
  else Serial.print(F("NA"));
  Serial.print(F(",NA,"));
  Serial.print(outlet ? F("on") : F("off"));
  Serial.print(','); Serial.print(systemStatus());
  Serial.print(','); Serial.print(statusReason());
  Serial.print(',');
  Serial.print(mode);
  Serial.print(',');
  Serial.print(ack);
  Serial.print(',');
  Serial.print(modeAck);
  Serial.print(',');
  Serial.print(millis() / 1000);
  Serial.print(F(",NA,")); Serial.print(mask);
  Serial.print(',');
  if (temperatureSensor.rawValid()) Serial.print(temperatureSensor.rawVoltage(),4);
  else Serial.print(F("NA"));
  Serial.print(',');
  if (temperatureSensor.currentRawValid()) Serial.println(temperatureSensor.rawCurrent(),4);
  else Serial.println(F("NA"));
}

void setup() {
  inactive(7, RELAY_ACTIVE_HIGH);
  inactive(8, BUZZER_ACTIVE_HIGH);
  inactive(4, ACS_ACTIVE_HIGH);
  inactive(A3, ZMPT_ACTIVE_HIGH);
  inactive(A4, TEMP_ACTIVE_HIGH);
  pinMode(2, INPUT);
  pinMode(RGB_R, OUTPUT);
  pinMode(RGB_G, OUTPUT);
  pinMode(RGB_B, OUTPUT);
  color(255, 0, 0);
  Serial.begin(9600);
  temperatureSensor.beginVoltage();
  pinMode(3, INPUT); pinMode(A0, INPUT); pinMode(A1, INPUT);
}

void loop() {
  communication.receive(command);
  temperatureSensor.update();
  temperatureSensor.updateVoltage();
  temperatureSensor.updateCurrent();
  protect();
  if (controlSeen && millis() - lastControl > 10000UL) {
    // Expire remote restart authorization, but keep local electrical protection active.
    restartArmed = false;
  }
  unsigned long now = millis();
  if (now - lastRx > 30000UL) { seen = false; link = 0; }
  if (now - lastPoll >= 2000) {
    lastPoll = now;
    Serial.println(seen ? F("STATUS") : F("PING"));
    if (seen && link == 1) Serial.println(F("CONNECT"));
  }
  digitalWrite(8, fault ? BUZZER_ACTIVE_HIGH : !BUZZER_ACTIVE_HIGH);
  // Connectivity only; electrical faults still control the buzzer and protection.
  if (!seen) color(255, 0, 0);
  else if (link == 3) color(0, 255, 0);
  else if (link == 2) color(255, 255, 0);
  else color(0, 0, 255);
  if (now - lastReport >= 2000) {
    lastReport = now;
    report();
  }
}

