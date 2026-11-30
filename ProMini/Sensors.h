#pragma once
#include <Arduino.h>
#include <OneWire.h>
class Sensors {
 public:
  void beginVoltage();
  void enableVoltage(bool on);
  void updateVoltage();
  bool rawValid() const { return voltageEnabled && voltageGood && millis()-voltageAt < 1500UL; }
  bool voltageValid() const { return rawValid() && factor > 0; }
  float rawVoltage() const { return rms; }
  float voltage() const { return rms * factor; }
  void voltageCommand(const char* cmd);

  void enableCurrent(bool on);
  void updateCurrent();
  bool currentRawValid() const { return currentEnabled && currentGood && millis()-currentAt < 1500UL; }
  bool currentValid() const { return currentRawValid() && rawCurrent()*CURRENT_FACTOR <= 20.0f; }
  float rawCurrent() const { return currentRms; }
  float current() const { float a=currentRms*CURRENT_FACTOR; return a<0.08f ? 0.0f : a; }
  void setEnabled(bool on);
  void update();
  bool valid() const { return enabled && good && millis()-lastGood < 4000UL; }
  float temperature() const { return value; }
 private:
  bool voltageEnabled=false, voltageGood=false, clipped=false;
  unsigned long enabledAt=0, voltageAt=0, windowAt=0, sampleAt=0;
  uint16_t count=0, lo=1023, hi=0;
  int32_t sum=0;
  uint32_t squares=0;
  float rms=0, factor=0, mean=0;
  uint16_t lastCount=0, lastLo=0, lastHi=0;
  bool lastClip=false;
  void clearVoltageWindow();

  // Direct 5 V ADC input; change scale if a divider is present.
  static constexpr float CURRENT_FACTOR=5000.0f/(1024.0f*100.0f*1.0f);
  bool currentEnabled=false, currentGood=false, currentClip=false;
  unsigned long currentEnabledAt=0, currentAt=0, currentWindowAt=0, currentSampleAt=0;
  uint16_t currentCount=0;
  int32_t currentSum=0;
  uint32_t currentSquares=0;
  float currentRms=0;
  void clearCurrentWindow();
  OneWire bus{3};
  enum State { GAP, WAIT } state = GAP;
  bool enabled=false, good=false;
  unsigned long since=0, lastGood=0;
  float value=0;
  uint8_t address[8];
};
