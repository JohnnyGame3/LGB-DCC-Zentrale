#ifndef WEB_H
#define WEB_H

#include <Arduino.h>

// Weboberfläche für das Handy. Beide Funktionen nur aus dem Netzwerk-Task (MqttHA.cpp) aufrufen.
void WebStart();
void WebTick();

#endif
