#ifndef LOKTABELLE_H
#define LOKTABELLE_H

#include <Arduino.h>
#include "Defines.h"

#define LOK_ADR_MAX 10239      // höchste lange Lok-Adresse (1-127 kurz, 128-10239 lang)

// Änderung eines Lok-Zustands, die noch per MQTT gemeldet werden muss
struct LokAenderung
{
  uint16_t adr;
  bool     speedGeaendert;
  bool     richtungGeaendert;
  uint8_t  speed;
  bool     richtung;
  FunkBits funkGeaendert;     // Bit n = Funktion n hat sich geändert
  FunkBits funk;              // aktueller Zustand aller Funktionen (Bit n = Fn)
};

void LokTabelleInit();

// Alle Setter sind thread-sicher (ESP-NOW-Callback, MQTT-Task) und können von überall aufgerufen werden.
// Sie senden nichts selbst, sondern markieren nur. Gesendet wird im DccTask.
bool LokSetzeGeschwindigkeit(int adr, int speed, bool vorwaerts, int stufen);   // alles auf einmal (Handregler)
bool LokSetzeSpeed(int adr, int speed);                                         // nur Geschwindigkeit (HA)
bool LokSetzeRichtung(int adr, bool vorwaerts);                                 // nur Richtung (HA)
bool LokSetzeFunktion(int adr, int nr, bool an);                                // F0 bis F68
void LokSetzeStufen(int adr, int stufen);                                       // 14, 28 oder 126, ohne Aktivierung
void LokNothalt(int adr);
void LokNothaltAlle();

// Zustand lesen, ohne die Lok zu aktivieren. false = unbekannt (Werte bleiben unverändert)
bool LokLies(int adr, uint8_t& speed, bool& richtung, uint8_t& stufen, FunkBits& funk);

// Für die MQTT-Rückmeldung
void LokMarkiereAllesFuerMqtt(int adr);
bool LokNaechsteAenderung(LokAenderung& out);

// Weichen (thread-sichere Warteschlange, gesendet wird im DccTask)
bool WeicheEinreihen(int adr, bool zustand);
bool SignalEinreihen(int adr, int begriff);               // erweitertes Zubehörformat, Begriff 0-255
bool WeicheHole(int& adr, int& wert, bool& signal);       // nur DccTask, signal = Signalbegriff
bool WeicheNaechsteAenderung(int& adr, bool& zustand);    // nur MQTT-Task

// Nur DccTask: geänderte Befehle senden, Refresh, aufräumen
void LokTabelleVerarbeite();

#endif