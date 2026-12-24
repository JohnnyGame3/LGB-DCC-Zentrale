#ifndef DCC_H
#define DCC_H

#include <Arduino.h>
#include "Defines.h"
#include "LokTabelle.h"
#include "DCCProgrammierung.h"
#include "EspNowEmpfangen.h"
#include "Relais.h"

// H-Brücke
void SetupH_Bruecke();
void BrueckeDeaktivieren();
void BrueckeAktivieren();

// DCC-Ausgabe (Timer-Interrupt)
void DccStart();
void DccServiceModus(bool an);                                  // Leerlauf: Reset statt Idle
void DccTask(void*);                                            // FreeRTOS-Task (Core 0)
void SendeDCCPaket(byte* packet, int length);                   // Standard-Wiederholungen
void SendeDCCPaketWdh(byte* packet, int length, uint8_t wdh);   // eigene Wiederholungszahl
uint8_t DccPufferBelegt();                                      // Anzahl wartender Pakete im Ringpuffer

// Achtung: alle Sende-Funktionen dürfen nur aus dem DccTask aufgerufen werden (ein Schreiber im Ringpuffer)

// Steuer Befehle
// stufen: 14, 28 oder 126, speed -1 = Nothalt, licht = F0 (steckt bei 14 Stufen im Fahrbefehl)
void SendeGeschwindigkeit(int lokAdresse, int speed, bool fahrtrichtung, int stufen = 28, uint8_t wdh = Wiederholungen, bool licht = false);
// gruppe 0: F0-F4, 1: F5-F8, 2: F9-F12, 3: F13-F20, 4: F21-F28, 5..9: F29-F68 in Achterblöcken
void SendeFunktionsGruppe(int lokAdresse, const FunkBits& funk, int gruppe, uint8_t wdh);
void SendeWeichenFunktion(int weichenAdresse, bool zustand);
void SendeSignalBegriff(int adresse, int begriff);           // erweitertes Zubehörformat
void SignalAdressBytes(int adr, byte* out);                  // 2 Bytes

// Erstellte Bytes
int  LokAdressBytes(int adr, byte* out);                     // 1 oder 2 Adressbytes (kurz oder lang), Rückgabe = Anzahl
byte GeschwByteErstellen14(int speed, bool fahrtrichtung, bool licht);
byte GeschwByteErstellen(int speed, bool fahrtrichtung);      // 28 Stufen
byte GeschwByteErstellen128(int speed, bool fahrtrichtung);   // 126 Stufen
byte berechneWeichenBytePaket(int adresse, bool schaltzustand, int byteNum);

#endif // DCC_H