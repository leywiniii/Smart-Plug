#include "Sensors.h"
void Sensors::setEnabled(bool on) {
  if (enabled == on) return;
  enabled=on; good=false; state=GAP; since=millis();
  pinMode(3, INPUT); digitalWrite(3, LOW);
}
void Sensors::update() {
  if (!enabled) return;
  unsigned long now=millis();
  if (state==GAP) {
    if (now-since<250UL) return;
    bus.reset_search();
    if (!bus.search(address) || address[0]!=0x28 || OneWire::crc8(address,7)!=address[7] || !bus.reset()) {
      good=false; since=millis(); return;
    }
    bus.select(address); bus.write(0x44,0);
    since=millis(); state=WAIT; return;
  }
  if (now-since<750UL) return;
  good=false;
  if (bus.read_bit() && bus.reset()) {
    bus.select(address); bus.write(0xBE);
    uint8_t data[9]; for (uint8_t i=0;i<9;i++) data[i]=bus.read();
    if (OneWire::crc8(data,8)==data[8] && (data[4]&0x9F)==0x1F) {
      int16_t raw=(int16_t)(((uint16_t)data[1]<<8)|data[0]);
      switch(data[4]&0x60) {case 0: raw &= ~7; break; case 0x20: raw &= ~3; break; case 0x40: raw &= ~1; break;}
      float t=raw/16.0f;
      if(t>=-55 && t<=125) {value=t; good=true; lastGood=millis();}
    }
  }
  since=millis(); state=GAP;
}

#include <EEPROM.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
struct VoltageCal { uint32_t magic; float factor; };
static const uint32_t CAL_MAGIC=0x564F4C32UL;
// Provisional conversion from ESP32 0.2404 V/mV, nominal 5 V ADC.
static const float DEFAULT_VOLTAGE_FACTOR = 0.2404f * 5000.0f / 1024.0f;
void Sensors::beginVoltage() {
  factor=DEFAULT_VOLTAGE_FACTOR;
  VoltageCal c; EEPROM.get(0,c);
  if(c.magic==CAL_MAGIC && isfinite(c.factor) && c.factor>0 && c.factor<1000) factor=c.factor;
}
void Sensors::clearVoltageWindow() {
  count=0; sum=0; squares=0; lo=1023; hi=0; clipped=false; windowAt=millis();
}
void Sensors::enableVoltage(bool on) {
  if(on==voltageEnabled) return;
  voltageEnabled=on; voltageGood=false; enabledAt=millis(); clearVoltageWindow();
}
void Sensors::updateVoltage() {
  if(!voltageEnabled) return;
  if(millis()-enabledAt<300UL) { clearVoltageWindow(); return; }
  unsigned long now=micros();
  if(now-sampleAt<500UL) return;
  sampleAt=now;
  if(!count) windowAt=millis();
  analogRead(A1); // settle ADC multiplexer after A0
  int adc=analogRead(A1); int32_t x=adc-512;
  sum+=x; squares+=x*x; ++count;
  if(adc<lo) lo=adc; if(adc>hi) hi=adc;
  clipped |= adc<=2 || adc>=1021;
  if(millis()-windowAt<200UL) return;
  float m=(float)sum/count;
  rms=sqrtf(max(0.0f,(float)squares/count-m*m));
  mean=m+512; lastCount=count; lastLo=lo; lastHi=hi; lastClip=clipped;
  voltageGood=!clipped && count>=100 && fabsf(m)<400;
  voltageAt=millis(); clearVoltageWindow();
}
void Sensors::voltageCommand(const char* cmd) {
  if(!strcmp(cmd,"show")) {
    Serial.print(F("VTEST,count=")); Serial.print(lastCount);
    Serial.print(F(",min=")); Serial.print(lastLo);
    Serial.print(F(",max=")); Serial.print(lastHi);
    Serial.print(F(",mean=")); Serial.print(mean,2);
    Serial.print(F(",rms=")); Serial.print(rms,4);
    Serial.print(F(",clip=")); Serial.print(lastClip);
    Serial.print(F(",valid=")); Serial.print(rawValid());
    Serial.print(F(",factor=")); Serial.println(factor,6);
  } else if(!strncmp(cmd,"cv ",3)) {
    char* end; float ref=strtod(cmd+3,&end);
    float k=ref/rms;
    if(end!=cmd+3 && !*end && isfinite(ref) && ref>0 && rawValid() && rms>=3 && isfinite(k) && k>0 && k<1000) {
      factor=k; Serial.println(F("CAL,OK"));
    } else Serial.println(F("CAL,REJECTED"));
  } else if(!strcmp(cmd,"save")) {
    if(factor>0) { VoltageCal c={CAL_MAGIC,factor}; EEPROM.put(0,c); Serial.println(F("CAL,SAVED")); }
    else Serial.println(F("CAL,REJECTED"));
  } else if(!strcmp(cmd,"resetcal")) {
    factor=0; VoltageCal c={0,0}; EEPROM.put(0,c); Serial.println(F("CAL,CLEARED"));
  }
}

void Sensors::clearCurrentWindow() {
  currentCount=0; currentSum=0; currentSquares=0; currentClip=false;
  currentWindowAt=millis();
}
void Sensors::enableCurrent(bool on) {
  if(on==currentEnabled) return;
  currentEnabled=on; currentGood=false; currentEnabledAt=millis(); clearCurrentWindow();
}
void Sensors::updateCurrent() {
  if(!currentEnabled) return;
  if(millis()-currentEnabledAt<300UL) { clearCurrentWindow(); return; }
  unsigned long now=micros();
  if(now-currentSampleAt<500UL) return;
  currentSampleAt=now;
  if(!currentCount) currentWindowAt=millis();
  analogRead(A0); // settle ADC multiplexer after A1
  int adc=analogRead(A0); int32_t x=adc-512;
  currentSum+=x; currentSquares+=x*x; ++currentCount;
  currentClip |= adc<=2 || adc>=1021;
  if(millis()-currentWindowAt<200UL) return;
  float m=(float)currentSum/currentCount;
  currentRms=sqrtf(max(0.0f,(float)currentSquares/currentCount-m*m));
  currentGood=!currentClip && currentCount>=100 && fabsf(m)<400;
  currentAt=millis(); clearCurrentWindow();
}
