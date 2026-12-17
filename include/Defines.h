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

// (Eins_Bit_Zeit / Null_Bit_Zeit werden nicht mehr gebraucht, das Timing macht der Timer)

const unsigned long LETZTE_BEFEHLE_WIEDERHOLEN = 500;

const int deadZone = 100;       // Größe des Nullbereichs (z.B. +/- 100 um die Mitte)

// Display Größe
#define SCREEN_HEIGHT 64
#define SCREEN_WIDTH 128

// Wiederholungen
const int SyncBits = 17;        // Anzahl Sync-Bits vor einem Paket (Min 14, hier 17)
const int Wiederholungen = 5;   // Wie oft ein Paket wiederholt wird (Min 2-3)

const unsigned long RELAI_AKTIV_ZEIT = 2000;

// Werte die mit ESPNow übergeben werden
extern int id;
extern int lok1;
extern int lok2;
extern int speed1;
extern int speed2;
extern int stufen1;             // 28 oder 126
extern int stufen2;             // 28 oder 126
extern bool richtung1;
extern bool richtung2;
extern int funktion1;
extern int funktion2;
extern int funktion3;
extern int weiche;
extern bool zustandLok1;
extern bool zustandLok2;
extern bool zustandWeiche;

// Speichern der bereits übergebenen Funktionen
extern bool lok1Funktionen[13];
extern bool lok2Funktionen[13];

// Flags: neue Daten (Callback schreibt, DccTask liest -> volatile)
extern volatile bool lok1Neu;
extern volatile bool lok2Neu;
extern volatile bool weicheNeu;

// Werte für die "Internen Relais"
extern int weicheRelais;
extern bool zustandRalais;
extern volatile bool relaisNeu;

// Alte Variablen
const int POTI_PIN = 12;
const int OLED_SDA_PIN = 20;
const int OLED_SCL_PIN = 21;

extern int aktuelleLokAdresse;   // Erstmal nur testweise



#endif  // End-Guard: Endet, falls DEFINES_H bereits definiert ist