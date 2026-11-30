#include "Communication.h"
void Communication::receive(void (*handler)(char*)) {
 while(Serial.available()) {
  char c=Serial.read();
  if(c=='\n') { if(!overflow) {line[pos]=0; handler(line);} pos=0; overflow=false; }
  else if(c!='\r') {if(pos<sizeof(line)-1 && !overflow) line[pos++]=c; else overflow=true;}
 }
}
