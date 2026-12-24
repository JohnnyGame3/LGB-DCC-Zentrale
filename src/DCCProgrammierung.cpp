#include <Arduino.h>
#include "DCC.h"
#include "Defines.h"
#include "Gleis.h"

// Wiederholungen nach dem NMRA-Ablauf (S-9.2.3)
#define WDH_EINSCHALTEN  30     // Reset-Pakete, bis der Decoder Strom hat
#define WDH_RESET_VOR     3
#define WDH_SCHREIBEN     8
#define WDH_PRUEFEN       7
#define WDH_RESET_NACH    6
#define POM_WDH           4

static QueueHandle_t auftraege = nullptr;
static QueueHandle_t ergebnisse = nullptr;
static bool progUeberstrom = false;

void ProgrammierungInit()
{
  auftraege  = xQueueCreate(8, sizeof(ProgAuftrag));
  ergebnisse = xQueueCreate(8, sizeof(ProgErgebnis));
}

bool ProgEinreihen(const ProgAuftrag& a) { return auftraege && xQueueSend(auftraege, &a, 0) == pdTRUE; }
bool ProgHoleErgebnis(ProgErgebnis& e)   { return ergebnisse && xQueueReceive(ergebnisse, &e, 0) == pdTRUE; }

static void melde(uint32_t id, bool ok, int cv, int wert, const char* text)
{
  ProgErgebnis e = {};
  e.id = id; e.ok = ok; e.cv = cv; e.wert = wert;
  strlcpy(e.text, text, sizeof(e.text));
  xQueueSend(ergebnisse, &e, 0);
}

static void warteBisGesendet()
{
  while (DccPufferBelegt() > 0) vTaskDelay(1);
}

static void sendeReset(uint8_t wdh)
{
  byte p[3] = {0x00, 0x00, 0x00};
  SendeDCCPaketWdh(p, 3, wdh);
}

// Service Mode, Direct Mode: [0111 CCVV] [CV low] [Daten] [XOR]
static void sendeService(byte befehl, int cv, byte daten, uint8_t wdh)
{
  byte p[4];
  p[0] = befehl | (((cv - 1) >> 8) & 0x03);
  p[1] = (cv - 1) & 0xFF;
  p[2] = daten;
  p[3] = p[0] ^ p[1] ^ p[2];
  SendeDCCPaketWdh(p, 4, wdh);
}

// Betriebsmodus (POM): [Adresse] [1110 CCVV] [CV low] [Daten] [XOR]
static void sendePom(int adr, byte befehl, int cv, byte daten)
{
  byte p[7];
  int n = LokAdressBytes(adr, p);
  p[n++] = befehl | (((cv - 1) >> 8) & 0x03);
  p[n++] = (cv - 1) & 0xFF;
  p[n++] = daten;
  byte x = 0;
  for (int i = 0; i < n; i++) x ^= p[i];
  p[n++] = x;
  SendeDCCPaketWdh(p, n, POM_WDH);
}

// Sendet eine Prüfanfrage und misst währenddessen den ACK-Stromimpuls (mind. 60 mA für 6 ms)
static bool pruefe(byte befehl, int cv, byte daten)
{
  if (progUeberstrom) return false;
  warteBisGesendet();

  uint32_t summe = 0;
  for (int i = 0; i < 64; i++) summe += analogReadMilliVolts(PROG_SENSE_PIN);
  uint32_t schwelle = summe / 64 + PROG_ACK_MV;       // Ruhestrom + Impuls

  UBaseType_t prio = uxTaskPriorityGet(nullptr);
  vTaskPrioritySet(nullptr, 3);                       // Messung möglichst nicht unterbrechen

  sendeService(befehl, cv, daten, WDH_PRUEFEN);
  sendeReset(WDH_RESET_NACH);

  bool ack = false;
  uint32_t ackStart = 0, ackZuletzt = 0, hochSeit = 0;
  while (DccPufferBelegt() > 0)
  {
    uint32_t mv = analogReadMilliVolts(PROG_SENSE_PIN);
    uint32_t t = micros();

    if (mv >= schwelle)
    {
      if (!ackStart) ackStart = t;
      ackZuletzt = t;
      if (t - ackStart >= 4500) ack = true;
    }
    else if (ackStart && t - ackZuletzt > 500) ackStart = 0;   // kurze Einbrüche tolerieren

    if (mv < PROG_MAX_MV) hochSeit = 0;
    else if (!hochSeit) hochSeit = t;
    else if (t - hochSeit > 100000) { progUeberstrom = true; ProgGleisAus(); break; }
  }
  vTaskPrioritySet(nullptr, prio);
  vTaskDelay(2);
  return ack && !progUeberstrom;
}

// CV lesen: 8 Bits einzeln abfragen, dann das ganze Byte gegenprüfen
static int leseCv(int cv)
{
  int wert = 0;
  for (int bit = 0; bit < 8; bit++)
    if (pruefe(0b01111000, cv, 0b11101000 | bit)) wert |= (1 << bit);
  return pruefe(0b01110100, cv, wert) ? wert : -1;
}

// Eine CV (bit < 0) oder ein einzelnes Bit schreiben. Rückgabe: true = vom Decoder bestätigt
// bzw. ohne Messmöglichkeit: gesendet.
static bool schreibe(const ProgAuftrag& a, int cv, int bit, int wert)
{
  if (a.modus == 0)
  {
    if (bit < 0) sendePom(a.lok, 0b11101100, cv, wert);
    else         sendePom(a.lok, 0b11101000, cv, 0b11110000 | (wert ? 8 : 0) | bit);
    return true;
  }

  sendeReset(WDH_RESET_VOR);
  if (bit < 0) sendeService(0b01111100, cv, wert, WDH_SCHREIBEN);
  else         sendeService(0b01111000, cv, 0b11110000 | (wert ? 8 : 0) | bit, WDH_SCHREIBEN);
  sendeReset(WDH_RESET_NACH);
  warteBisGesendet();

  if (!PROGGLEIS_VORHANDEN) return true;
  if (bit < 0) return pruefe(0b01110100, cv, wert);
  return pruefe(0b01111000, cv, 0b11100000 | (wert ? 8 : 0) | bit);
}

static void fuehreAus(const ProgAuftrag& a)
{
  if (a.aktion == 5)
  {
    int w = leseCv(a.cv);
    melde(a.id, w >= 0, a.cv, w, w >= 0 ? "gelesen" : "Keine Antwort vom Decoder");
    return;
  }

  bool ok = false;
  int cv = a.cv, wert = a.wert;
  switch (a.aktion)
  {
    case 1:                                   // CV29 Bit 5 aus, dann CV1
      cv = 1;
      ok = schreibe(a, 29, 5, 0) && schreibe(a, 1, -1, a.wert);
      break;
    case 2:
      cv = 2;
      ok = schreibe(a, 2, -1, a.wert);
      break;
    case 3:
      ok = schreibe(a, a.cv, -1, a.wert);
      break;
    case 4:                                   // erst CV17, dann CV18, zuletzt CV29 Bit 5
      cv = 17;
      ok = schreibe(a, 17, -1, 192 + (a.wert >> 8)) && schreibe(a, 18, -1, a.wert & 0xFF) && schreibe(a, 29, 5, 1);
      break;
  }

  if (a.modus == 0)              melde(a.id, ok, cv, wert, "Über das Hauptgleis gesendet (keine Quittung)");
  else if (!PROGGLEIS_VORHANDEN) melde(a.id, ok, cv, wert, "Ohne Programmiergleis über das Hauptgleis gesendet (keine Quittung)");
  else                           melde(a.id, ok, cv, wert, ok ? "Vom Decoder bestätigt" : "Keine Bestätigung vom Decoder");
}

static bool gueltig(const ProgAuftrag& a)
{
  if (a.modus == 0 && (a.lok < 1 || a.lok > 10239)) return false;
  switch (a.aktion)
  {
    case 1: return a.wert >= 1 && a.wert <= 127;
    case 2: return a.wert >= 0 && a.wert <= 255;
    case 3: return a.cv >= 1 && a.cv <= 1024 && a.wert >= 0 && a.wert <= 255;
    case 4: return a.wert >= 128 && a.wert <= 10239;
    case 5: return a.cv >= 1 && a.cv <= 1024;
  }
  return false;
}

void VerarbeiteProgrammierung()
{
  ProgAuftrag a;
  if (!auftraege || xQueueReceive(auftraege, &a, 0) != pdTRUE) return;

  if (!gueltig(a)) { melde(a.id, false, a.cv, -1, "Ungültiger Auftrag"); return; }
  if (a.aktion == 5 && (a.modus != 1 || !PROGGLEIS_VORHANDEN))
  {
    melde(a.id, false, a.cv, -1, "Lesen geht nur mit angeschlossenem Programmiergleis");
    return;
  }
  if (a.modus == 0) { fuehreAus(a); return; }

  if (!PROGGLEIS_VORHANDEN && !SERVICE_UEBER_HAUPTGLEIS)
  {
    melde(a.id, false, a.cv, -1, "Programmiergleis ist nicht aktiviert");
    return;
  }

  warteBisGesendet();                  // keine Fahrbefehle mehr in der Leitung
  DccServiceModus(true);               // im Leerlauf Reset statt Idle senden
  progUeberstrom = false;
  ProgGleisEin();
  sendeReset(WDH_EINSCHALTEN);
  warteBisGesendet();

  fuehreAus(a);
  if (progUeberstrom) melde(a.id, false, a.cv, -1, "Überstrom am Programmiergleis, abgeschaltet");

  warteBisGesendet();
  ProgGleisAus();
  DccServiceModus(false);
}
