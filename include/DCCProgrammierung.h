#ifndef DCCPROGRAMMIERUNG_H
#define DCCPROGRAMMIERUNG_H

#include <Arduino.h>

// aktion: 1 = kurze Adresse, 2 = Anfahrspannung, 3 = freie CV, 4 = lange Adresse, 5 = CV lesen
// modus : 0 = Betrieb (POM, Hauptgleis), 1 = Programmiergleis (Service Mode)
struct ProgAuftrag
{
  uint32_t id;        // beliebige Kennung, kommt im Ergebnis zurück
  int aktion, modus, lok, cv, wert;
};

struct ProgErgebnis
{
  uint32_t id;
  bool ok;
  int cv, wert;       // wert = -1: unbekannt
  char text[96];
};

void ProgrammierungInit();                        // vor dem Start der Tasks aufrufen
bool ProgEinreihen(const ProgAuftrag& a);         // thread-sicher (ESP-NOW, MQTT)
bool ProgHoleErgebnis(ProgErgebnis& e);           // nur MQTT-Task
void VerarbeiteProgrammierung();                  // nur DccTask

#endif
