#include <esp_now.h>
#include <esp_wifi.h>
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
static QueueHandle_t funkAntworten = nullptr;
struct FunkNachricht { uint8_t laenge; uint8_t daten[250]; };
static bool progUeberstrom = false;

void ProgrammierungInit()
{
  auftraege  = xQueueCreate(8, sizeof(ProgAuftrag));
  ergebnisse = xQueueCreate(8, sizeof(ProgErgebnis));
  funkAntworten = xQueueCreate(2, sizeof(FunkNachricht));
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

// CV eines Zubehördecoders auf dem Hauptgleis schreiben (RCN-214):
// [10AAAAAA] [1AAA1AA0 bzw. 0AAA0AA1] [1110 11VV] [CV low] [Daten] [XOR]
static void sendePomZubehoer(int adr, bool erweitert, int cv, byte daten)
{
  byte p[6];
  if (erweitert) SignalAdressBytes(adr, p);
  else
  {
    p[0] = berechneWeichenBytePaket(adr, false, 1);
    p[1] = berechneWeichenBytePaket(adr, false, 2);
  }
  p[2] = 0b11101100 | (((cv - 1) >> 8) & 0x03);
  p[3] = (cv - 1) & 0xFF;
  p[4] = daten;
  p[5] = p[0] ^ p[1] ^ p[2] ^ p[3] ^ p[4];
  SendeDCCPaketWdh(p, 6, POM_WDH);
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

static const uint8_t FUNK_ALLE[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ---------------- CVs per Funk: läuft in Schritten, damit die DCC-Ausgabe nicht stehen bleibt
static const uint8_t FUNK_VERSUCHE = 25;          // alle 200 ms, zusammen rund 5 s
static const uint8_t CV_FUNK_JETZT = 98;          // schaltet den Funk im Decoder ein (Wert = Kanal)

static FunkNachricht anfrage;
static uint32_t funkId;
static uint8_t funkVersuche = 0;                  // 0 = kein Auftrag offen
static uint32_t funkZuletzt;

void ProgFunkAntwort(const uint8_t* m, int len)
{
  if (!funkAntworten || len < 7 || len > 250) return;
  static FunkNachricht n;
  n.laenge = len;
  memcpy(n.daten, m, len);
  xQueueSend(funkAntworten, &n, 0);
}

static void funkEintrag(int cv, int wert, int maske)
{
  uint8_t* z = anfrage.daten + anfrage.laenge;
  z[0] = cv & 0xFF; z[1] = cv >> 8; z[2] = wert; z[3] = maske;
  anfrage.laenge += 4;
  anfrage.daten[6]++;
}

static void funkStarten(const ProgAuftrag& a)
{
  static uint8_t nummer = esp_random();
  uint8_t befehl = a.aktion == 6 ? 3 : (a.aktion == 5 ? 1 : 2);
  const uint8_t kopf[7] = {0xDC, 0xC2, (uint8_t)(a.lok >> 8), (uint8_t)a.lok, ++nummer, befehl, 0};
  memcpy(anfrage.daten, kopf, 7);
  anfrage.laenge = 7;

  switch (a.aktion)
  {
    case 1: funkEintrag(1, a.wert, 0xFF); funkEintrag(29, 0, 0x20); break;
    case 2: funkEintrag(2, a.wert, 0xFF); break;
    case 3: funkEintrag(a.cv, a.wert, 0xFF); break;
    case 4: funkEintrag(17, 192 + (a.wert >> 8), 0xFF); funkEintrag(18, a.wert & 0xFF, 0xFF); funkEintrag(29, 0x20, 0x20); break;
    case 5: funkEintrag(a.cv, 0, 0); break;
    case 7: for (uint8_t i = 0; i < a.anzahl; i++) funkEintrag(a.nr[i], a.daten[i], 0xFF); break;
  }

  // Funk im Decoder über das Gleis einschalten. Ohne Gleis muss dort CV60 bereits eingeschaltet sein.
  ProgAuftrag gleis = a;
  gleis.modus = 0;
  uint8_t kanal; wifi_second_chan_t zweiter;
  esp_wifi_get_channel(&kanal, &zweiter);
  schreibe(gleis, CV_FUNK_JETZT, -1, kanal);

  xQueueReset(funkAntworten);
  funkId = a.id;
  funkVersuche = FUNK_VERSUCHE;
  funkZuletzt = millis();
}

static void funkSchritt()
{
  static FunkNachricht n;
  while (xQueueReceive(funkAntworten, &n, 0) == pdTRUE)
  {
    if (memcmp(n.daten + 2, anfrage.daten + 2, 4) != 0 || n.laenge < 7 + 4 * n.daten[6]) continue;   // fremde Antwort

    static ProgErgebnis e;
    e = {};
    e.id = funkId; e.wert = -1;
    int fehler = 0;
    for (uint8_t i = 0; i < n.daten[6]; i++)
    {
      const uint8_t* z = n.daten + 7 + 4 * i;
      if (!z[3]) { fehler++; continue; }
      if (e.anzahl >= PROG_CV_MAX) break;
      e.nr[e.anzahl] = z[0] | (z[1] << 8);
      e.daten[e.anzahl++] = z[2];
    }
    if (e.anzahl) { e.cv = e.nr[0]; e.wert = e.daten[0]; }
    e.ok = fehler == 0 && e.anzahl > 0;
    if (e.ok) snprintf(e.text, sizeof(e.text), "%u CV(s) per Funk %s", e.anzahl, anfrage.daten[5] == 2 ? "geschrieben" : "gelesen");
    else      snprintf(e.text, sizeof(e.text), "Decoder hat %d CV(s) abgelehnt", fehler);
    xQueueSend(ergebnisse, &e, 0);
    funkVersuche = 0;
    return;
  }

  if (millis() - funkZuletzt < 200) return;
  funkZuletzt = millis();
  if (--funkVersuche == 0)
  {
    melde(funkId, false, 0, -1, "Keine Funkantwort (Adresse, Reichweite, Decoder-Firmware prüfen)");
    return;
  }
  esp_now_send(FUNK_ALLE, anfrage.daten, anfrage.laenge);
}

static void fuehreAus(const ProgAuftrag& a)
{
  if (a.aktion == 5)
  {
    int w = leseCv(a.cv);
    melde(a.id, w >= 0, a.cv, w, w >= 0 ? "gelesen" : "Keine Antwort vom Decoder");
    return;
  }

  if (a.modus >= 2)                                        // Zubehördecoder
  {
    sendePomZubehoer(a.lok, a.modus == 3, a.cv, a.wert);
    melde(a.id, true, a.cv, a.wert, "An Zubehördecoder gesendet (keine Quittung)");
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
  if (a.modus == 4)                                        // per Funk an einen eigenen Decoder
  {
    if (a.lok < 1 || a.lok > 10239 || a.aktion < 1 || a.aktion > 7) return false;
    if (a.aktion == 6) return true;
    if (a.aktion == 7) return a.anzahl >= 1;
  }
  if (a.modus == 0 && (a.lok < 1 || a.lok > 10239)) return false;
  if (a.modus == 2 || a.modus == 3)                        // nur "freie CV schreiben"
    return a.aktion == 3 && a.lok >= 1 && a.lok <= ZUBEHOER_ADR_MAX
        && a.cv >= 1 && a.cv <= 1024 && a.wert >= 0 && a.wert <= 255;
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
  if (funkVersuche) { funkSchritt(); return; }            // erst den Funkauftrag abschließen

  static ProgAuftrag a;
  if (!auftraege || xQueueReceive(auftraege, &a, 0) != pdTRUE) return;

  if (!gueltig(a)) { melde(a.id, false, a.cv, -1, "Ungültiger Auftrag"); return; }
  if (a.modus == 4) { funkStarten(a); return; }
  if (a.aktion == 5 && (a.modus != 1 || !PROGGLEIS_VORHANDEN))
  {
    melde(a.id, false, a.cv, -1, "Lesen geht nur mit angeschlossenem Programmiergleis");
    return;
  }
  if (a.modus == 0 || a.modus >= 2) { fuehreAus(a); return; }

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
