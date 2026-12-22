#ifndef DCCPROGRAMMIERUNG_H
#define DCCPROGRAMMIERUNG_H

#include <Arduino.h>

// Hilfsfunktionen
byte CVByteErstellen(int cv);          // CV-Nummer 1..1024 -> unteres Adressbyte (CV-1, untere 8 Bit)
byte CVHighBitsErstellen(int cv);      // obere 2 Bit von (CV-1)
byte CVWertByteErstellen(int wert);    // Wert 0..255

// Rücksetzpaket (Service Mode)
void SendeRuecksetzBefehl(uint8_t wdh = 5);

// Betriebsmodus (POM, Programming on Main): Paket geht an eine Lok-Adresse
void SendeCVSchreibenBetrieb(int lokAdresse, int cv, int wert);
void SendeCVBitBetrieb(int lokAdresse, int cv, int bit, bool wert);

// Service Mode (Programmiergleis): Paket ohne Adresse, JEDER Decoder am Gleis reagiert
void SendeCVSchreibenService(int cv, int wert);
void SendeCVBitService(int cv, int bit, bool wert);

// Fertige Programmierungen
// service = false: Betriebsmodus (Lok muss unter lokAdresse ansprechbar sein)
// service = true : Programmiergleis (nur die eine Lok darf am Gleis stehen!)
bool ProgrammiereLokAdresse(bool service, int lokAdresseAlt, int neueAdresse);   // CV1 (Kurzadresse 1-127)
bool ProgrammiereLangeAdresse(bool service, int lokAdresseAlt, int neueAdresse);  // CV17, CV18, CV29 Bit 5 (128-10239)
bool ProgrammiereAnfahrspannung(bool service, int lokAdresse, int wert);         // CV2 (0-255)
bool ProgrammiereCV(bool service, int lokAdresse, int cv, int wert);             // beliebige CV

// Wird vom DccTask aufgerufen, wenn über ESP-NOW ein Programmierauftrag kam
void VerarbeiteProgrammierung();

#endif