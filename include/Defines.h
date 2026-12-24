#ifndef DEFINES_H
#define DEFINES_H

#include <Arduino.h>
#include <bitset>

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


// Sync-Bits und Standard-Wiederholungen (Weichen, Programmierung)
const int SyncBits = 20;        // Sync-Bits vor einem Paket (Service Mode verlangt mind. 20)
const int Wiederholungen = 5;   // Wie oft ein Paket wiederholt wird (Weichen, Programmierung)

// Lok-Tabelle
const int MAX_AKTIV_LOKS = 10;                          // So viele Loks werden gleichzeitig aufgefrischt
const int ANZAHL_FUNKTIONEN = 69;                       // F0 bis F68
using FunkBits = std::bitset<ANZAHL_FUNKTIONEN>;       // Bit n = Funktion n
const unsigned long LOK_AKTIV_ZEIT_MS = 60000;          // Stehende Lok fällt nach so langer Zeit ohne Befehl aus dem Refresh
const unsigned long REFRESH_AKTIV_MS = 100;             // Refresh-Abstand fahrender / gerade angesprochener Loks
const unsigned long REFRESH_RUHIG_MS = 500;             // Refresh-Abstand stehender Loks
const uint8_t WDH_BEFEHL = 3;                           // Wiederholungen bei einem NEUEN Befehl
const uint8_t WDH_REFRESH = 1;                          // Wiederholungen beim zyklischen Refresh

const unsigned long RELAI_AKTIV_ZEIT = 2000;


// Direkt an der Zentrale angeschlossene Weichen/Signale ("Relais"), Adressen 129-132
const int RELAIS_ADR_MIN = 129;
const int RELAIS_ADR_MAX = 132;
const int ANZ_RELAIS = 4;                               // passt zu geradePins[] / geschaltenPins[]

// Fahrstufen auf die erlaubten Werte 14, 28 oder 126 bringen
inline uint8_t normStufen(int s) { return s >= 126 ? 126 : (s == 14 ? 14 : 28); }

const int ZUBEHOER_ADR_MAX = 2044;                      // höchste DCC-Zubehöradresse (RCN-213), 129-132 bleiben die Relais
const int ZUBEHOER_ARRAY = ZUBEHOER_ADR_MAX + 1;        // Zustandsfelder für Adressen 0..2044

// ---------------------------------------------------------------------------
// Optionale Hardware. false = nicht angeschlossen, alles läuft wie bisher.
// ---------------------------------------------------------------------------
// Stromsensor ACS758-050B in der +24-V-Leitung zur BTS7960, an 3,3 V versorgt
const bool  STROMSENSOR_VORHANDEN = false;
const int   STROM_PIN        = 1;
const float STROM_MV_PRO_A   = 26.4f;      // 40 mV/A bei 5 V, umgerechnet auf 3,3 V
const float STROM_GRENZE_A   = 10.0f;      // länger als STROM_GRENZE_MS -> aus
const uint32_t STROM_GRENZE_MS = 100;
const float STROM_SOFORT_A   = 20.0f;      // sofort aus
const uint32_t STROM_PAUSE_MS  = 3000;     // danach neuer Versuch

// Programmiergleis über L298N: IN1/IN2 parallel an RPWM/LPWM, ENA an PROG_ENA_PIN,
// SENSE A über 1 Ohm nach GND und an PROG_SENSE_PIN
const bool PROGGLEIS_VORHANDEN = false;
const int  PROG_ENA_PIN   = 13;
const int  PROG_SENSE_PIN = 2;
const uint32_t PROG_ACK_MV = 50;           // Anstieg für ACK (1 mV = 1 mA bei 1 Ohm)
const uint32_t PROG_MAX_MV = 250;          // Überstrom am Programmiergleis

const bool FUNK_AN_DECODER = false;          // Startwert, umschaltbar auf der Handyseite und in HA

// Solange PROGGLEIS_VORHANDEN = false: Befehle "Programmiergleis" wie bisher über das Hauptgleis
// senden (dann darf nur EINE Lok darauf stehen). false = stattdessen ablehnen.
const bool SERVICE_UEBER_HAUPTGLEIS = true;


/*
die Zogangsdaten.h wird nicht ins GitHub hochgeladen, dort die eigenen WLAN- und MQTT-Zugangsdaten eintragen diese muss selbst erstellt werden, der inhalt ist wie folgt:

#ifndef ZUGANGSDATEN_H
#define ZUGANGSDATEN_H

// DIESE DATEI NICHT IN GIT EINCHECKEN (in .gitignore eintragen)

#define WLAN_SSID       "XXX"               // Name ihres WLANs mitdem sie die Zentrale verbinden wollen
#define WLAN_PASSWORT   "XXXXXXXX"          // Passwort ihres WLANs
#define WLAN_KANAL      1                   // fester 2,4-GHz-Kanal des Routers (muss mit dem Handregler übereinstimmen! wenn sie einen handregler verwenden wollen)

#define MQTT_HOST       "XXX.XXX.XXX.XXX"   // IP ihres Home Assistant
#define MQTT_PORT       1883
#define MQTT_USER       "XXX"               // Muss in Home Assistant als Benutzer angelegt sein, unter: Einstellungen -> Benutzer -> Benutzer hinzufügen
#define MQTT_PASSWORT   "XXXXXXXX"

// ---------------------------------------------------------------------------
// Handy und Funk
// ---------------------------------------------------------------------------
const bool WEB_AP_AN = true;                 // eigenes WLAN der Zentrale (zusätzlich zum Heimnetz)
#define AP_NAME "XXX"
#ifndef AP_PASSWORT                          // besser in Zugangsdaten.h selbst festlegen (mind. 8 Zeichen)
#define AP_PASSWORT "XXXXXXXX"
#endif
const uint32_t WEB_HALT_NACH_MS = 10000;     // Handy so lange weg -> seine Loks halten an (0 = nie)

#endif

*/
#endif  // DEFINES_H