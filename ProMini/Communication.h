#pragma once
#include <Arduino.h>
class Communication {
 public: void receive(void (*handler)(char*));
 private: char line[96]; uint8_t pos=0; bool overflow=false;
};
