#ifndef DCCPROGRAMMIERUNG_H
#define DCCPROGRAMMIERUNG_H

#include <Arduino.h>

// aktion: 1 = kurze Adresse, 2 = Anfahrspannung, 3 = freie CV, 4 = lange Adresse, 5 = CV lesen
// modus : 0 = Betrieb (POM, Hauptgleis), 1 = Programmiergleis (Service Mode)
//         2 = Zubehördecoder Weiche (POM), 3 = Zubehördecoder Signal/erweitert (POM)
//             bei 2 und 3 steht in "lok" die Zubehöradresse, nur aktion 3
//         4 = eigener Decoder per Funk (ESP-NOW, mit Antwort): aktion 1-5 wie oben,
//             6 = alle CVs lesen, 7 = mehrere CVs schreiben ("cvs")
#define PROG_CV_MAX 48

struct ProgAuftrag
{
  uint32_t id;        // beliebige Kennung, kommt im Ergebnis zurück
  int aktion, modus, lok, cv, wert;
  uint8_t anzahl;                       // nur aktion 7
  uint16_t nr[PROG_CV_MAX];
  uint8_t daten[PROG_CV_MAX];
};

struct ProgErgebnis
{
  uint32_t id;
  bool ok;
  int cv, wert;       // wert = -1: unbekannt
  char text[96];
  uint8_t anzahl;                       // gelesene/geschriebene CVs (Funk)
  uint16_t nr[PROG_CV_MAX];
  uint8_t daten[PROG_CV_MAX];
};

void ProgrammierungInit();                        // vor dem Start der Tasks aufrufen
bool ProgEinreihen(const ProgAuftrag& a);         // thread-sicher (ESP-NOW, MQTT)
bool ProgHoleErgebnis(ProgErgebnis& e);           // nur MQTT-Task
void VerarbeiteProgrammierung();                  // nur DccTask
void ProgFunkAntwort(const uint8_t* m, int len);  // aus dem ESP-NOW-Empfang

#endif
