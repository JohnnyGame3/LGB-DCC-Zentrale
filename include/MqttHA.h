#ifndef MQTTHA_H
#define MQTTHA_H

#include <Arduino.h>
#include "Defines.h"

struct LokFunktion { uint8_t nr; uint8_t taster; char name[24]; };
struct LokKonfig   { uint16_t adr; uint8_t stufen; uint8_t nF; char name[32]; LokFunktion f[ANZAHL_FUNKTIONEN]; };

void StarteMqtt();     // WLAN, MQTT und Webserver in einem Task auf Core 0 (nach LokTabelleInit())

// Nur aus diesem Task (also auch aus Web.cpp):
int LokKonfigAnzahl();
const LokKonfig& LokKonfigHole(int i);
void StarteImpuls(int adr, int nr);      // Funktion kurz einschalten (Taster)

String LokListeJson();                   // alle Loks als JSON-Array (inkl. Symbole und Bild)
bool LokSpeichern(const String& json);   // anlegen / ändern; false = ungültig oder Liste voll
void LokLoeschen(int adr);
int  WeicheStand(int adr);               // -1 = unbekannt, 0 = Abzweig, 1 = gerade

#endif
