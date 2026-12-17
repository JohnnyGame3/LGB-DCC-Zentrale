#ifndef DCC_H
#define DCC_H

#include <Arduino.h>
#include "Defines.h"
//#include "InputFunktionen.h"
#include "DCCProgrammierung.h"
#include "EspNowEmpfangen.h"
#include "Relais.h"

// H-Brücke
void SetupH_Bruecke();
void BrueckeDeaktivieren();
void BrueckeAktivieren();
// Funktionsprototypen
//void DCC_Bit(int microDelay);
//void SendeDCCPaket(byte* packet, int length);
//void Leerlaufpaket();


// Programmier Befehl
void NeueDecoderAddresseFestlegen(int address);

// Steuer Befehle
// stufen: 28 oder 126 (Standard 28, damit alter Code weiter funktioniert)
void SendeGeschwindigkeit(int lokAdresse, int speed, bool fahrtrichtung, int stufen = 28);
void SendeFunktion(int lokAdresse, bool funktionen[]);
void SendeWeichenFunktion(int weichenAdresse, bool zustand);

void WiederholeBefehle();
void VerarbeiteNeueDaten();

// Erstellte Bytes
byte LokByteErstellen(int lokAdresse);
byte GeschwByteErstellen(int speed, bool fahrtrichtung);      // 28 Stufen
byte GeschwByteErstellen128(int speed, bool fahrtrichtung);   // 126 Stufen
byte FunktionsByteErstellen(bool funktionen[], int gruppe);   // gruppe 1: F0-F4, 2: F5-F8, 3: F9-F12
byte berechneWeichenBytePaket(int adresse, bool schaltzustand, int byteNum);

// DCC-Ausgabe (Timer-Interrupt)
void DccStart();                                  // Timer starten
void DccTask(void*);                              // FreeRTOS-Task (Core 0)
void SendeDCCPaket(byte* packet, int length);     // reiht Paket ein, kehrt sofort zurück

#endif // DCC_H

