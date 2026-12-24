#include <Arduino.h>
#include "DCC.h"
#include "Funk.h"
#include "Defines.h"

#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "esp_rom_sys.h"

#pragma region H-Brücke //----------------------------H-Brücke------------------------------------

void SetupH_Bruecke()
{
  pinMode(RPWM_PIN, OUTPUT);
  pinMode(LPWM_PIN, OUTPUT);
  pinMode(REN_PIN, OUTPUT);
  pinMode(LEN_PIN, OUTPUT);
}

// Deaktiviert beide Seiten der H-Brücke
void BrueckeDeaktivieren()
{
  digitalWrite(RPWM_PIN, LOW);
  digitalWrite(REN_PIN, LOW);
  digitalWrite(LPWM_PIN, LOW);
  digitalWrite(LEN_PIN, LOW);
}

// Aktiviert beide Seiten der H-Brücke
void BrueckeAktivieren()
{
  digitalWrite(REN_PIN, HIGH);
  digitalWrite(LEN_PIN, HIGH);
}
#pragma endregion


#pragma region DCC-Ausgabe //----------------Timer-ISR + Ringpuffer-------------------------

#define MAX_BITS   96        // 17 Sync + max. 6 Bytes * 9 + Endbit = 72 -> reicht
#define RING_SIZE  16        // Zweierpotenz

struct DccPaket
{
  uint8_t bits[MAX_BITS];    // jedes Element 0 oder 1
  uint8_t len;
  uint8_t wiederholungen;
};

// Ringpuffer: Schreiber = DccTask (Core 0), Leser = ISR (Core 1)
static DccPaket ring[RING_SIZE];
static DccPaket idlePaket;
static DccPaket resetPaket;
static volatile bool serviceAktiv = false;
static volatile uint8_t head = 0;    // schreibt nur der Task
static volatile uint8_t tail = 0;    // schreibt nur die ISR

// ISR-Zustand (nur von der ISR benutzt)
static DccPaket* aktivPtr     = &idlePaket;
static bool      aktivImRing  = false;
static uint8_t   bitIndex     = 0;
static uint8_t   wiederholRest = 0;
static uint8_t   ticksRest    = 1;
static bool      aktuellesBit = true;
static bool      zweiteHaelfte = false;

static hw_timer_t* dccTimer = nullptr;

// Polarität der Brücke umschalten (mit Totzeit)
static inline void IRAM_ATTR setzePolaritaet(bool positiv)
{
  if (positiv)
  {
    REG_WRITE(GPIO_OUT_W1TC_REG, (1UL << LPWM_PIN));   // erst Links aus
    esp_rom_delay_us(delay_Time);                      // Totzeit
    REG_WRITE(GPIO_OUT_W1TS_REG, (1UL << RPWM_PIN));   // dann Rechts an
  }
  else
  {
    REG_WRITE(GPIO_OUT_W1TC_REG, (1UL << RPWM_PIN));
    esp_rom_delay_us(delay_Time);
    REG_WRITE(GPIO_OUT_W1TS_REG, (1UL << LPWM_PIN));
  }
}

static inline bool IRAM_ATTR holeNaechstesBit()
{
  if (bitIndex >= aktivPtr->len)                       // Paketende erreicht
  {
    bitIndex = 0;
    if (wiederholRest > 0)
    {
      wiederholRest--;                                 // gleiches Paket nochmal
    }
    else
    {
      if (aktivImRing)                                 // Slot freigeben
      {
        tail = (tail + 1) & (RING_SIZE - 1);
        aktivImRing = false;
      }
      if (tail != head)                                // neues Paket vorhanden
      {
        aktivPtr = &ring[tail];
        aktivImRing = true;
        wiederholRest = aktivPtr->wiederholungen - 1;
      }
      else                                             // nichts da -> Leerlaufpaket
      {
        aktivPtr = serviceAktiv ? &resetPaket : &idlePaket;
        wiederholRest = 0;
      }
    }
  }
  return aktivPtr->bits[bitIndex++];
}

// Läuft alle TICK_US (58 µs)
static void IRAM_ATTR onDccTimer()
{
  if (ticksRest > 1) { ticksRest--; return; }

  if (!zweiteHaelfte)
  {
    aktuellesBit = holeNaechstesBit();
    setzePolaritaet(true);
    zweiteHaelfte = true;
  }
  else
  {
    setzePolaritaet(false);
    zweiteHaelfte = false;
  }
  ticksRest = aktuellesBit ? 1 : 2;     // 1-Bit: 58 µs, 0-Bit: 116 µs pro Halbwelle
}

// Paket -> Bit-Array (läuft im Task, nicht in der ISR)
static bool baueBits(DccPaket& p, const byte* daten, int laenge, uint8_t wdh)
{
  if (laenge < 1 || SyncBits + laenge * 9 + 1 > MAX_BITS) return false;
  uint8_t n = 0;
  for (int i = 0; i < SyncBits; i++) p.bits[n++] = 1;
  for (int i = 0; i < laenge; i++)
  {
    p.bits[n++] = 0;                                   // Startbit vor jedem Byte
    for (int m = 0x80; m > 0; m >>= 1) p.bits[n++] = (daten[i] & m) ? 1 : 0;
  }
  p.bits[n++] = 1;                                     // Endbit
  p.len = n;
  p.wiederholungen = (wdh < 1) ? 1 : wdh;
  return true;
}

// Reiht ein Paket mit frei wählbarer Wiederholungszahl ein und kehrt sofort zurück.
// Nur aus DccTask aufrufen (ein Schreiber!).
void SendeDCCPaketWdh(byte* packet, int length, uint8_t wdh)
{
  uint8_t h = head;
  uint8_t next = (h + 1) & (RING_SIZE - 1);

  unsigned long start = millis();
  while (next == tail)                                 // Puffer voll: kurz warten
  {
    if (millis() - start > 500) return;                // Notausstieg
    vTaskDelay(1);
  }

  if (!baueBits(ring[h], packet, length, wdh)) return;
  // Zusätzlich per Funk an eigene Decoder (keine Programmiergleis- und Reset-Pakete)
  if (!serviceAktiv && !(length == 3 && packet[0] == 0 && packet[1] == 0)) FunkSende(packet, length, wdh);

  __sync_synchronize();                                // erst Daten fertig schreiben ...
  head = next;                                         // ... dann der ISR zeigen
}

// Standard-Variante mit den Wiederholungen aus Defines.h
void SendeDCCPaket(byte* packet, int length)
{
  SendeDCCPaketWdh(packet, length, Wiederholungen);
}

uint8_t DccPufferBelegt()
{
  return (uint8_t)((head - tail) & (RING_SIZE - 1));
}

void DccStart()
{
  const byte idle[] = {0xFF, 0x00, 0xFF};
  baueBits(idlePaket, idle, 3, 1);
  const byte reset[] = {0x00, 0x00, 0x00};
  baueBits(resetPaket, reset, 3, 1);
  aktivPtr = &idlePaket;

  digitalWrite(RPWM_PIN, LOW);
  digitalWrite(LPWM_PIN, LOW);

#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  dccTimer = timerBegin(1000000);                      // 1 MHz
  timerAttachInterrupt(dccTimer, &onDccTimer);
  timerAlarm(dccTimer, TICK_US, true, 0);
#else
  dccTimer = timerBegin(0, 80, true);                  // 80 MHz / 80 = 1 MHz
  timerAttachInterrupt(dccTimer, &onDccTimer, true);
  timerAlarmWrite(dccTimer, TICK_US, true);
  timerAlarmEnable(dccTimer);
#endif
}

void DccServiceModus(bool an) { serviceAktiv = an; }

// Läuft auf Core 0
void DccTask(void*)
{
  for (;;)
  {
    VerarbeiteProgrammierung();         // hat Vorrang, ungestört von Fahrbefehlen

    LokTabelleVerarbeite();             // neue Befehle senden, Refresh, aufräumen

    int wAdr, wWert; bool wSignal;
    while (WeicheHole(wAdr, wWert, wSignal))
    {
      if (wSignal) SendeSignalBegriff(wAdr, wWert);
      else         SendeWeichenFunktion(wAdr, wWert != 0);
    }

    vTaskDelay(1);
  }
}
#pragma endregion


// Adressbytes einer Lok: kurze Adresse 1-127 = 1 Byte, lange Adresse 128-10239 = 2 Bytes
// (erstes Byte 11AAAAAA mit den oberen 6 Adressbits, zweites Byte die unteren 8 Bit).
// Rückgabe: Anzahl der Bytes (1 oder 2)
int LokAdressBytes(int adr, byte* out)
{
  if (adr < 1) adr = 1;
  if (adr > 10239) adr = 10239;
  if (adr <= 127)
  {
    out[0] = (byte)adr;
    return 1;
  }
  out[0] = (byte)(0xC0 | (adr >> 8));
  out[1] = (byte)(adr & 0xFF);
  return 2;
}


// Befehls-Byte für 14 Fahrstufen: 01DLSSSS, L = Licht (F0), SSSS: 0 = Halt, 1 = Not-Halt, 2..15 = Stufe 1..14
byte GeschwByteErstellen14(int speed, bool fahrtrichtung, bool licht)
{
  byte command = 0b01000000;
  if (fahrtrichtung) command |= 0b00100000;
  if (licht)         command |= 0b00010000;

  if (speed == -1) return command | 0x01;   // Not-Halt
  if (speed <= 0)  return command;          // Halt
  if (speed > 14) speed = 14;

  return command | (byte)(speed + 1);
}


// Befehls-Byte für 28 Fahrstufen
byte GeschwByteErstellen(int speed, bool fahrtrichtung)
{
  byte command = 0b01000000;

  const byte geschwBits[] =
  {
      0b00000, 0b00010, 0b10010, 0b00011, 0b10011, 0b00100, 0b10100,
      0b00101, 0b10101, 0b00110, 0b10110, 0b00111, 0b10111, 0b01000,
      0b11000, 0b01001, 0b11001, 0b01010, 0b11010, 0b01011, 0b11011,
      0b01100, 0b11100, 0b01101, 0b11101, 0b01110, 0b11110, 0b01111, 0b11111
  };

  if (speed == -1)                 // Not-Halt
  {
    command |= 0b00000001;
    return command;
  }

  if (speed < 0) speed = 0;
  if (speed > 28) speed = 28;

  if (fahrtrichtung)
  {
    command |= 0b00100000;         // vorwärts
  }

  command |= geschwBits[speed];

  return command;
}


// Geschwindigkeits-Byte für 126 Fahrstufen (Advanced Operations Instruction 0x3F)
// Bit 7 = Richtung (1 = vorwärts), Bits 0-6: 0 = Halt, 1 = Not-Halt, 2..127 = Stufe 1..126
byte GeschwByteErstellen128(int speed, bool fahrtrichtung)
{
  byte command = fahrtrichtung ? 0b10000000 : 0b00000000;

  if (speed == -1) return command | 0x01;   // Not-Halt
  if (speed <= 0)  return command;          // Halt
  if (speed > 126) speed = 126;

  return command | (byte)(speed + 1);
}


// Weichen-Paket (Ein-Byte-Version)
// Adresse: Adresse des Zubehördecoders (z.B. 1 für Adresse 4)
// Schaltzustand: 0 für Abzweig (links), 1 für Gerade (rechts)
// byteNum: 1 für erstes Byte, 2 für zweites Byte
byte berechneWeichenBytePaket(int adresse, bool schaltzustand, int byteNum)
{
  int volleAdresse = adresse + 3;
  int A0_A10 = volleAdresse & 0x7FF;

  byte result = 0;

  if (byteNum == 1)
  {
      result = 0b10000000 | ((A0_A10 >> 2) & 0x3F);
  }
  else if (byteNum == 2)
  {
      result = 0b10000000;
      result |= ((~A0_A10 >> 8) & 0b0111) << 4;
      result |= (1 << 3);
      result |= (schaltzustand << 0);
      result = (result & 0b11111101) | ((A0_A10 & 0b00000011) << 1);
  }

  return result;
}


// Geschwindigkeitsbefehl senden (14, 28 oder 126 Stufen), speed -1 = Nothalt. Adressen 1-10239 (kurz oder lang)
void SendeGeschwindigkeit(int lokAdresse, int speed, bool fahrtrichtung, int stufen, uint8_t wdh, bool licht)
{
  byte packet[6];
  int n = LokAdressBytes(lokAdresse, packet);
  if (stufen >= 126)
  {
    packet[n++] = 0x3F;                                        // 126-Stufen-Befehl
    packet[n++] = GeschwByteErstellen128(speed, fahrtrichtung);
  }
  else if (stufen == 14)
  {
    packet[n++] = GeschwByteErstellen14(speed, fahrtrichtung, licht);
  }
  else
  {
    packet[n++] = GeschwByteErstellen(speed, fahrtrichtung);
  }
  byte x = 0;
  for (int i = 0; i < n; i++) x ^= packet[i];
  packet[n++] = x;
  SendeDCCPaketWdh(packet, n, wdh);
}


// Eine Funktionsgruppe senden. funk: Bit n = Funktion n
//   gruppe 0: F0-F4   100D DDDD (F0 = Bit 4, F1-F4 = Bits 0-3)
//   gruppe 1: F5-F8   1011 DDDD
//   gruppe 2: F9-F12  1010 DDDD
//   gruppe 3: F13-F20 0xDE + Datenbyte (F13 = Bit 0)
//   gruppe 4: F21-F28 0xDF + Datenbyte (F21 = Bit 0)
//   gruppe 5-9: F29-F36, F37-F44 ... F61-F68: 0xD8 bis 0xDC + Datenbyte
void SendeFunktionsGruppe(int lokAdresse, const FunkBits& funk, int gruppe, uint8_t wdh)
{
  byte packet[6];
  int n = LokAdressBytes(lokAdresse, packet);

  auto b = [&](int k) -> byte { return funk.test(k) ? 1 : 0; };
  auto byteAb = [&](int start) -> byte
  {
    byte w = 0;
    for (int k = 0; k < 8; k++) w |= b(start + k) << k;
    return w;
  };

  switch (gruppe)
  {
    case 0:
      packet[n++] = 0x80 | (b(0) << 4) | b(1) | (b(2) << 1) | (b(3) << 2) | (b(4) << 3);
      break;
    case 1:
      packet[n++] = 0xB0 | b(5) | (b(6) << 1) | (b(7) << 2) | (b(8) << 3);
      break;
    case 2:
      packet[n++] = 0xA0 | b(9) | (b(10) << 1) | (b(11) << 2) | (b(12) << 3);
      break;
    case 3:
      packet[n++] = 0xDE;
      packet[n++] = byteAb(13);
      break;
    case 4:
      packet[n++] = 0xDF;
      packet[n++] = byteAb(21);
      break;
    default:                                   // 5..9 = F29-F68
      if (gruppe > 9) return;
      packet[n++] = 0xD8 + (gruppe - 5);
      packet[n++] = byteAb(29 + (gruppe - 5) * 8);
      break;
  }

  byte x = 0;
  for (int i = 0; i < n; i++) x ^= packet[i];
  packet[n++] = x;
  SendeDCCPaketWdh(packet, n, wdh);
}


// Erweitertes Zubehörformat: [10AAAAAA] [0AAA0AA1] - gleiche Adresslage wie bei Weichen
void SignalAdressBytes(int adr, byte* out)
{
  int a = (adr + 3) & 0x7FF;
  out[0] = 0x80 | ((a >> 2) & 0x3F);
  out[1] = (((~a >> 8) & 0x07) << 4) | ((a & 0x03) << 1) | 0x01;
}


// Signalbegriff senden: [Adresse 2 Bytes] [Begriff] [XOR]
void SendeSignalBegriff(int adresse, int begriff)
{
  byte packet[4];
  SignalAdressBytes(adresse, packet);
  packet[2] = (byte)begriff;
  packet[3] = packet[0] ^ packet[1] ^ packet[2];
  SendeDCCPaket(packet, 4);
}


// Weichenbefehl senden
void SendeWeichenFunktion(int weichenAdresse, bool zustand)
{
  byte packet[3];

  packet[0] = berechneWeichenBytePaket(weichenAdresse, zustand, 1);
  packet[1] = berechneWeichenBytePaket(weichenAdresse, zustand, 2);
  packet[2] = packet[0] ^ packet[1];

  SendeDCCPaket(packet, 3);
}