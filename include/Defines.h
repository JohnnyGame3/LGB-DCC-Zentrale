#ifndef DEFINES_H
#define DEFINES_H

#include <Arduino.h>

// Pin belegung (H-Brücke: Pins < 32 nötig, wegen direktem Registerzugriff in der ISR)
const int RPWM_PIN = 4;        // Aktivierung der H-Brücke für RPWM
const int LPWM_PIN = 5;        // Aktivierung der H-Brücke für LPWM
const int REN_PIN = 6;         // Steuerung der H-Brücke für +24V
const int LEN_PIN = 7;         // Steuerung der H-Brücke für -24V

const int geradePins[4] = {8, 9, 10, 11};
const int geschaltenPins[4] = {15, 16, 17, 18};

const unsigned long RelaiAnZeit = 300; // Zeit für die Relais (0.3 Sekunde)

// DCC Timings
const unsigned long TICK_US = 58;      // Timer-Takt: 1-Bit = 1 Tick pro Halbwelle, 0-Bit = 2 Ticks
const unsigned long delay_Time = 2;    // Totzeit beim Umschalten der H-Brücke in µs (läuft in der ISR)

const int deadZone = 100;       // Größe des Nullbereichs (z.B. +/- 100 um die Mitte)

// Display Größe
#define SCREEN_HEIGHT 64
#define SCREEN_WIDTH 128

// Sync-Bits und Standard-Wiederholungen (Weichen, Programmierung)
const int SyncBits = 17;        // Anzahl Sync-Bits vor einem Paket (Min 14, hier 17)
const int Wiederholungen = 5;   // Wie oft ein Paket wiederholt wird (Weichen, Programmierung)

// Lok-Tabelle
const int MAX_AKTIV_LOKS = 10;                          // So viele Loks werden gleichzeitig aufgefrischt
const int ANZAHL_FUNKTIONEN = 33;                       // F0 bis F32
const unsigned long LOK_AKTIV_ZEIT_MS = 60000;          // Stehende Lok fällt nach so langer Zeit ohne Befehl aus dem Refresh
const unsigned long REFRESH_AKTIV_MS = 100;             // Refresh-Abstand fahrender / gerade angesprochener Loks
const unsigned long REFRESH_RUHIG_MS = 500;             // Refresh-Abstand stehender Loks
const uint8_t WDH_BEFEHL = 3;                           // Wiederholungen bei einem NEUEN Befehl
const uint8_t WDH_REFRESH = 1;                          // Wiederholungen beim zyklischen Refresh

const unsigned long RELAI_AKTIV_ZEIT = 2000;

// ESP-NOW
extern int id;

// Direkt an der Zentrale angeschlossene Weichen/Signale ("Relais"), Adressen 129-132
const int RELAIS_ADR_MIN = 129;
const int RELAIS_ADR_MAX = 132;
const int ANZ_RELAIS = 4;                               // passt zu geradePins[] / geschaltenPins[]
const int ZUBEHOER_ARRAY = 136;                         // Zustandsfelder für Adressen 0..135

// Programmierauftrag (ESP-NOW id 5 oder MQTT)
extern int progAktion;          // 1 = Adresse, 2 = Anfahrspannung, 3 = freie CV
extern int progModus;           // 0 = Betrieb (POM), 1 = Programmiergleis (Service Mode)
extern int progLok;             // aktuelle Lok-Adresse (für POM)
extern int progCv;
extern int progWert;
extern volatile bool progNeu;

// Alte Variablen
const int POTI_PIN = 12;
const int OLED_SDA_PIN = 20;
const int OLED_SCL_PIN = 21;

extern int aktuelleLokAdresse;   // Erstmal nur testweise

#endif  // DEFINES_H