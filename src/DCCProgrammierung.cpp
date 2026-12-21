#include <Arduino.h>
#include "DCC.h"
#include "Defines.h"

// Wiederholungen laut NMRA-Service-Mode-Ablauf
#define PROG_WDH_RESET_VOR   5    // mindestens 3 Reset-Pakete vorher
#define PROG_WDH_SCHREIBEN   8    // mindestens 5 gleiche Schreibpakete
#define PROG_WDH_RESET_NACH  6    // Reset-Pakete nachher
#define POM_WDH              4    // Betriebsmodus: mehrfach senden


// ---------------------------------------------------------------------------
// Hilfsfunktionen
// ---------------------------------------------------------------------------
byte CVByteErstellen(int cv)
{
  if (cv < 1) cv = 1;
  if (cv > 1024) cv = 1024;
  return (byte)((cv - 1) & 0xFF);            // untere 8 Bit von (CV-1)
}

byte CVHighBitsErstellen(int cv)
{
  if (cv < 1) cv = 1;
  if (cv > 1024) cv = 1024;
  return (byte)(((cv - 1) >> 8) & 0x03);     // obere 2 Bit von (CV-1)
}

byte CVWertByteErstellen(int wert)
{
  if (wert < 0) wert = 0;
  if (wert > 255) wert = 255;
  return (byte)wert;
}

// Bit-Manipulations-Byte: 1111 D BBB  (Bit 4 = 1 -> schreiben)
static byte BitByteErstellen(int bit, bool wert)
{
  return 0b11110000 | (wert ? 0b00001000 : 0) | (bit & 0b111);
}


// ---------------------------------------------------------------------------
// Rücksetzpaket: 00000000 00000000 00000000
// ---------------------------------------------------------------------------
void SendeRuecksetzBefehl(uint8_t wdh)
{
  byte packet[3] = {0x00, 0x00, 0x00};
  SendeDCCPaketWdh(packet, 3, wdh);
}


// ---------------------------------------------------------------------------
// Betriebsmodus (POM): [Adresse] [1110 CCVV] [CV low] [Daten] [XOR]
//   CC = 11 Byte schreiben, CC = 10 Bit schreiben
// ---------------------------------------------------------------------------
void SendeCVSchreibenBetrieb(int lokAdresse, int cv, int wert)
{
  byte packet[5];
  packet[0] = LokByteErstellen(lokAdresse);
  packet[1] = 0b11101100 | CVHighBitsErstellen(cv);
  packet[2] = CVByteErstellen(cv);
  packet[3] = CVWertByteErstellen(wert);
  packet[4] = packet[0] ^ packet[1] ^ packet[2] ^ packet[3];
  SendeDCCPaketWdh(packet, 5, POM_WDH);
}

void SendeCVBitBetrieb(int lokAdresse, int cv, int bit, bool wert)
{
  byte packet[5];
  packet[0] = LokByteErstellen(lokAdresse);
  packet[1] = 0b11101000 | CVHighBitsErstellen(cv);
  packet[2] = CVByteErstellen(cv);
  packet[3] = BitByteErstellen(bit, wert);
  packet[4] = packet[0] ^ packet[1] ^ packet[2] ^ packet[3];
  SendeDCCPaketWdh(packet, 5, POM_WDH);
}


// ---------------------------------------------------------------------------
// Service Mode, Direct Mode: [0111 CCVV] [CV low] [Daten] [XOR]  (keine Adresse!)
//   Ablauf: Reset-Pakete, Schreibpakete, Reset-Pakete
// ---------------------------------------------------------------------------
void SendeCVSchreibenService(int cv, int wert)
{
  byte packet[4];
  packet[0] = 0b01111100 | CVHighBitsErstellen(cv);            // Byte schreiben
  packet[1] = CVByteErstellen(cv);
  packet[2] = CVWertByteErstellen(wert);
  packet[3] = packet[0] ^ packet[1] ^ packet[2];

  SendeRuecksetzBefehl(PROG_WDH_RESET_VOR);
  SendeDCCPaketWdh(packet, 4, PROG_WDH_SCHREIBEN);
  SendeRuecksetzBefehl(PROG_WDH_RESET_NACH);
}

void SendeCVBitService(int cv, int bit, bool wert)
{
  byte packet[4];
  packet[0] = 0b01111000 | CVHighBitsErstellen(cv);            // Bit schreiben
  packet[1] = CVByteErstellen(cv);
  packet[2] = BitByteErstellen(bit, wert);
  packet[3] = packet[0] ^ packet[1] ^ packet[2];

  SendeRuecksetzBefehl(PROG_WDH_RESET_VOR);
  SendeDCCPaketWdh(packet, 4, PROG_WDH_SCHREIBEN);
  SendeRuecksetzBefehl(PROG_WDH_RESET_NACH);
}


// ---------------------------------------------------------------------------
// Fertige Programmierungen
// ---------------------------------------------------------------------------

// Kurze Lok-Adresse (1-127) in CV1 schreiben.
// Vorher wird in CV29 Bit 5 gelöscht, sonst ignoriert der Decoder CV1 und nutzt die lange Adresse.
bool ProgrammiereLokAdresse(bool service, int lokAdresseAlt, int neueAdresse)
{
  if (neueAdresse < 1 || neueAdresse > 127) return false;

  if (service)
  {
    SendeCVBitService(29, 5, false);
    SendeCVSchreibenService(1, neueAdresse);
  }
  else
  {
    if (lokAdresseAlt < 1 || lokAdresseAlt > 127) return false;
    SendeCVBitBetrieb(lokAdresseAlt, 29, 5, false);          // noch unter der alten Adresse
    SendeCVSchreibenBetrieb(lokAdresseAlt, 1, neueAdresse);
  }
  return true;
}

// Anfahrspannung = CV2 (0-255)
bool ProgrammiereAnfahrspannung(bool service, int lokAdresse, int wert)
{
  return ProgrammiereCV(service, lokAdresse, 2, wert);
}

bool ProgrammiereCV(bool service, int lokAdresse, int cv, int wert)
{
  if (cv < 1 || cv > 1024 || wert < 0 || wert > 255) return false;

  if (service)
  {
    SendeCVSchreibenService(cv, wert);
  }
  else
  {
    if (lokAdresse < 1 || lokAdresse > 127) return false;
    SendeCVSchreibenBetrieb(lokAdresse, cv, wert);
  }
  return true;
}


// ---------------------------------------------------------------------------
// Auftrag aus ESP-NOW abarbeiten (läuft im DccTask)
//   aktion 1 = Lok-Adresse (wert = neue Adresse)
//   aktion 2 = Anfahrspannung (wert = 0-255)
//   aktion 3 = beliebige CV (cv, wert)
// ---------------------------------------------------------------------------
void VerarbeiteProgrammierung()
{
  // Auftrag kopieren und sofort freigeben, damit der Callback nichts überschreibt
  int aktion = progAktion;
  bool service = (progModus == 1);
  int lok = progLok;
  int cv = progCv;
  int wert = progWert;
  progNeu = false;

  switch (aktion)
  {
    case 1: ProgrammiereLokAdresse(service, lok, wert);   break;
    case 2: ProgrammiereAnfahrspannung(service, lok, wert); break;
    case 3: ProgrammiereCV(service, lok, cv, wert);       break;
    default: break;
  }
}
