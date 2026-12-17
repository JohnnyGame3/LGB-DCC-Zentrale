#include <Arduino.h>
#include "DCC.h"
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
        aktivPtr = &idlePaket;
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

// Gleicher Name wie vorher, reiht das Paket aber nur ein und kehrt sofort zurück.
// Nur aus DccTask aufrufen (ein Schreiber!).
void SendeDCCPaket(byte* packet, int length)
{
  uint8_t h = head;
  uint8_t next = (h + 1) & (RING_SIZE - 1);

  unsigned long start = millis();
  while (next == tail)                                 // Puffer voll: kurz warten
  {
    if (millis() - start > 500) return;                // Notausstieg
    vTaskDelay(1);
  }

  if (!baueBits(ring[h], packet, length, Wiederholungen)) return;
  __sync_synchronize();                                // erst Daten fertig schreiben ...
  head = next;                                         // ... dann der ISR zeigen
}

void DccStart()
{
  const byte idle[] = {0xFF, 0x00, 0xFF};
  baueBits(idlePaket, idle, 3, 1);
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

// Läuft auf Core 0: ersetzt den Inhalt des alten loop()
void DccTask(void*)
{
  unsigned long vergangeneMillis = 0;
  for (;;)
  {
    if (lok1Neu || lok2Neu || weicheNeu)
    {
      VerarbeiteNeueDaten();
    }
    else if (millis() - vergangeneMillis >= LETZTE_BEFEHLE_WIEDERHOLEN)
    {
      vergangeneMillis = millis();
      WiederholeBefehle();
    }
    if (relaisNeu)
    {
      SchalteRelais();
    }
    vTaskDelay(1);
  }
}
#pragma endregion


// Funktion zum Erstellen des Adress-Bytes für die Lok
byte LokByteErstellen(int lokAdresse)
{
  if (lokAdresse < 1) lokAdresse = 1;
  if (lokAdresse > 127) lokAdresse = 127;
  return (lokAdresse & 0b01111111);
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


// Funktionsbyte für eine Funktionsgruppe
// gruppe 1: F0-F4  (100D DDDD, F0 = Bit 4, F1-F4 = Bits 0-3)
// gruppe 2: F5-F8  (1011 DDDD)
// gruppe 3: F9-F12 (1010 DDDD)
byte FunktionsByteErstellen(bool funktionen[], int gruppe)
{
  byte command = 0;

  if (gruppe == 1)
  {
    command = 0b10000000;
    if (funktionen[0]) command |= (1 << 4);
    if (funktionen[1]) command |= (1 << 0);
    if (funktionen[2]) command |= (1 << 1);
    if (funktionen[3]) command |= (1 << 2);
    if (funktionen[4]) command |= (1 << 3);
  }
  else if (gruppe == 2)
  {
    command = 0b10110000;
    if (funktionen[5]) command |= (1 << 0);
    if (funktionen[6]) command |= (1 << 1);
    if (funktionen[7]) command |= (1 << 2);
    if (funktionen[8]) command |= (1 << 3);
  }
  else
  {
    command = 0b10100000;
    if (funktionen[9])  command |= (1 << 0);
    if (funktionen[10]) command |= (1 << 1);
    if (funktionen[11]) command |= (1 << 2);
    if (funktionen[12]) command |= (1 << 3);
  }

  return command;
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


// Geschwindigkeitsbefehl senden (28 oder 126 Stufen)
void SendeGeschwindigkeit(int lokAdresse, int speed, bool fahrtrichtung, int stufen)
{
  if (stufen >= 126)
  {
    byte packet[4];
    packet[0] = LokByteErstellen(lokAdresse);
    packet[1] = 0x3F;                                          // 126-Stufen-Befehl
    packet[2] = GeschwByteErstellen128(speed, fahrtrichtung);
    packet[3] = packet[0] ^ packet[1] ^ packet[2];
    SendeDCCPaket(packet, 4);
  }
  else
  {
    byte packet[3];
    packet[0] = LokByteErstellen(lokAdresse);
    packet[1] = GeschwByteErstellen(speed, fahrtrichtung);
    packet[2] = packet[0] ^ packet[1];
    SendeDCCPaket(packet, 3);
  }
}


// Funktionsbefehle senden: jede der drei Gruppen als eigenes Paket,
// damit auch das Ausschalten einzelner Funktionen beim Decoder ankommt
void SendeFunktion(int lokAdresse, bool funktionArray[])
{
  for (int gruppe = 1; gruppe <= 3; gruppe++)
  {
    byte packet[3];
    packet[0] = LokByteErstellen(lokAdresse);
    packet[1] = FunktionsByteErstellen(funktionArray, gruppe);
    packet[2] = packet[0] ^ packet[1];
    SendeDCCPaket(packet, 3);
  }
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


// Gespeicherte Befehle erneut senden
void WiederholeBefehle()
{
  if (lok1 > 0)                                   // erst senden, wenn die Lok bekannt ist
  {
    SendeGeschwindigkeit(lok1, speed1, richtung1, stufen1);
    SendeFunktion(lok1, lok1Funktionen);
  }
  if (lok2 > 0)
  {
    SendeGeschwindigkeit(lok2, speed2, richtung2, stufen2);
    SendeFunktion(lok2, lok2Funktionen);
  }
}


// Neu empfangene Daten verarbeiten
void VerarbeiteNeueDaten()
{
  if (lok1Neu)
  {
    lok1Neu = false;                              // Flag zuerst löschen, damit nichts verloren geht
    SendeGeschwindigkeit(lok1, speed1, richtung1, stufen1);
    SendeFunktion(lok1, lok1Funktionen);
  }
  if (lok2Neu)
  {
    lok2Neu = false;
    SendeGeschwindigkeit(lok2, speed2, richtung2, stufen2);
    SendeFunktion(lok2, lok2Funktionen);
  }
  if (weicheNeu)
  {
    weicheNeu = false;
    if (weiche <= 127)
    {
      SendeWeichenFunktion(weiche, zustandWeiche);
    }
    else
    {
      // Methode für die Relais der Zentrale
    }
  }
}
