#include "LokTabelle.h"
#include "DCC.h"
#include "Defines.h"

// ---------------------------------------------------------------------------
// Aufbau
//  zustand[1..127]: dauerhafter Zustand JEDER Lok-Adresse (Speed, Richtung, F0-F32).
//                   Bleibt erhalten, auch wenn die Lok nicht mehr aktiv aufgefrischt wird.
//  aktiv[0..9]:     die Loks, die gerade zyklisch gesendet werden (max. MAX_AKTIV_LOKS).
//                   Ein Eintrag entsteht bei jedem Befehl und verschwindet, wenn die Lok
//                   steht und LOK_AKTIV_ZEIT_MS lang kein Befehl kam. Fahrende Loks fallen nie raus.
// ---------------------------------------------------------------------------

#define DIRTY_SPEED    0x01        // Geschwindigkeitspaket senden
#define DIRTY_GRUPPE0  0x02        // Bits 1..6 = Funktionsgruppen 0..5
#define DIRTY_ALLES    0x7F
#define DIRTY_NOTHALT  0x80        // Nothalt-Paket senden

#define PUB_SPEED      0x01
#define PUB_RICHTUNG   0x02

#define ANZ_GRUPPEN    6           // F0-4, F5-8, F9-12, F13-20, F21-28, F29-36

struct LokZustand
{
  uint64_t funk;                   // Bit n = Funktion n
  uint64_t pubFunk;                // geänderte Funktionen, noch nicht per MQTT gemeldet
  uint8_t  speed;                  // 0 .. stufen
  uint8_t  stufen;                 // 28 oder 126
  uint8_t  pubFlags;
  bool     richtung;               // true = vorwärts
};

struct AktivSlot
{
  uint8_t  adr;                    // 0 = frei
  uint8_t  dirty;
  uint32_t letzterBefehl;
  uint32_t naechsterRefresh;
};

struct WeichenBefehl
{
  uint8_t adr;
  bool    zustand;
};

static LokZustand zustand[128];
static AktivSlot  aktiv[MAX_AKTIV_LOKS];
static bool       nothaltAlle = false;
static uint8_t    refreshCursor = 0;

static bool weicheZ[ZUBEHOER_ARRAY];
static bool weichePub[ZUBEHOER_ARRAY];

static SemaphoreHandle_t mtx = nullptr;
static QueueHandle_t weichenQueue = nullptr;

// Funktionsgruppen: Bitmasken innerhalb von funk
static const uint64_t GRUPPEN_MASKE[ANZ_GRUPPEN] =
{
  0x1FULL,            // F0-F4
  0x1E0ULL,           // F5-F8
  0x1E00ULL,          // F9-F12
  0x1FE000ULL,        // F13-F20
  0x1FE00000ULL,      // F21-F28
  0x1FE0000000ULL     // F29-F36
};

static int gruppeVon(int nr)
{
  if (nr <= 4)  return 0;
  if (nr <= 8)  return 1;
  if (nr <= 12) return 2;
  if (nr <= 20) return 3;
  if (nr <= 28) return 4;
  return 5;
}

// Mutex automatisch freigeben (auch bei return/continue)
struct Sperre
{
  Sperre()  { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Sperre() { xSemaphoreGive(mtx); }
};


void LokTabelleInit()
{
  mtx = xSemaphoreCreateMutex();
  weichenQueue = xQueueCreate(16, sizeof(WeichenBefehl));

  for (int a = 0; a < 128; a++)
  {
    zustand[a].funk = 0;
    zustand[a].pubFunk = 0;
    zustand[a].speed = 0;
    zustand[a].stufen = 28;
    zustand[a].pubFlags = 0;
    zustand[a].richtung = true;
    weicheZ[a] = false;
    weichePub[a] = false;
  }
  for (int i = 0; i < MAX_AKTIV_LOKS; i++) aktiv[i].adr = 0;
}


// ---------------------------------------------------------------------------
// Aktivierung (nur mit gehaltenem Mutex aufrufen)
// ---------------------------------------------------------------------------
static void initialisiereSlot(AktivSlot& s, uint8_t adr, uint32_t jetzt)
{
  s.adr = adr;
  s.letzterBefehl = jetzt;
  s.naechsterRefresh = jetzt;
  s.dirty = DIRTY_ALLES;           // neue Lok: kompletten Zustand senden
}

static AktivSlot* aktiviere(uint8_t adr, uint32_t jetzt)
{
  for (int i = 0; i < MAX_AKTIV_LOKS; i++)               // schon aktiv?
  {
    if (aktiv[i].adr == adr) { aktiv[i].letzterBefehl = jetzt; return &aktiv[i]; }
  }
  for (int i = 0; i < MAX_AKTIV_LOKS; i++)               // freier Platz?
  {
    if (aktiv[i].adr == 0) { initialisiereSlot(aktiv[i], adr, jetzt); return &aktiv[i]; }
  }
  int best = -1;                                         // sonst: stehende Lok mit ältestem Befehl verdrängen
  uint32_t bestAlter = 0;
  for (int i = 0; i < MAX_AKTIV_LOKS; i++)
  {
    if (zustand[aktiv[i].adr].speed == 0)
    {
      uint32_t alter = jetzt - aktiv[i].letzterBefehl;
      if (best < 0 || alter > bestAlter) { best = i; bestAlter = alter; }
    }
  }
  if (best < 0) return nullptr;                          // alle 10 fahren -> kein Platz
  initialisiereSlot(aktiv[best], adr, jetzt);
  return &aktiv[best];
}


// ---------------------------------------------------------------------------
// Setter
// speed < 0, richtung < 0, stufen == 0 bedeuten "unverändert"
// ---------------------------------------------------------------------------
static bool setzeFahr(int adr, int speed, int richtung, int stufen)
{
  if (adr < 1 || adr > 127) return false;

  Sperre s;
  AktivSlot* sl = aktiviere(adr, millis());
  if (!sl) return false;

  LokZustand& z = zustand[adr];
  bool geaendert = false;

  if (stufen != 0)
  {
    uint8_t st = (stufen >= 126) ? 126 : 28;
    if (z.stufen != st)
    {
      z.stufen = st;
      if (z.speed > st) { z.speed = st; z.pubFlags |= PUB_SPEED; }
      geaendert = true;
    }
  }
  if (speed >= 0)
  {
    if (speed > z.stufen) speed = z.stufen;
    if (z.speed != speed) { z.speed = speed; z.pubFlags |= PUB_SPEED; geaendert = true; }
  }
  if (richtung >= 0)
  {
    bool r = (richtung > 0);
    if (z.richtung != r) { z.richtung = r; z.pubFlags |= PUB_RICHTUNG; geaendert = true; }
  }

  if (geaendert) sl->dirty |= DIRTY_SPEED;
  return true;
}

bool LokSetzeGeschwindigkeit(int adr, int speed, bool vorwaerts, int stufen)
{
  return setzeFahr(adr, speed < 0 ? 0 : speed, vorwaerts ? 1 : 0, stufen);
}
bool LokSetzeSpeed(int adr, int speed)         { return setzeFahr(adr, speed < 0 ? 0 : speed, -1, 0); }
bool LokSetzeRichtung(int adr, bool vorwaerts) { return setzeFahr(adr, -1, vorwaerts ? 1 : 0, 0); }

void LokSetzeStufen(int adr, int stufen)
{
  if (adr < 1 || adr > 127) return;
  Sperre s;
  zustand[adr].stufen = (stufen >= 126) ? 126 : 28;
  if (zustand[adr].speed > zustand[adr].stufen) zustand[adr].speed = zustand[adr].stufen;
}

bool LokSetzeFunktion(int adr, int nr, bool an)
{
  if (adr < 1 || adr > 127 || nr < 0 || nr >= ANZAHL_FUNKTIONEN) return false;

  Sperre s;
  AktivSlot* sl = aktiviere(adr, millis());
  if (!sl) return false;

  LokZustand& z = zustand[adr];
  uint64_t m = 1ULL << nr;
  bool war = (z.funk & m) != 0;
  if (war != an)
  {
    z.funk ^= m;
    z.pubFunk |= m;
    sl->dirty |= (DIRTY_GRUPPE0 << gruppeVon(nr));
  }
  return true;
}

void LokNothalt(int adr)
{
  if (adr < 1 || adr > 127) return;

  Sperre s;
  LokZustand& z = zustand[adr];
  if (z.speed != 0) { z.speed = 0; z.pubFlags |= PUB_SPEED; }

  AktivSlot* sl = aktiviere(adr, millis());
  if (sl) sl->dirty |= (DIRTY_NOTHALT | DIRTY_SPEED);
  else nothaltAlle = true;                 // kein Platz: lieber alle anhalten als keinen
}

void LokNothaltAlle()
{
  Sperre s;
  nothaltAlle = true;                      // Broadcast-Paket wird im DccTask gesendet
  for (int a = 1; a < 128; a++)
  {
    if (zustand[a].speed != 0) { zustand[a].speed = 0; zustand[a].pubFlags |= PUB_SPEED; }
  }
  for (int i = 0; i < MAX_AKTIV_LOKS; i++)
  {
    if (aktiv[i].adr) aktiv[i].dirty |= DIRTY_SPEED;
  }
}


// ---------------------------------------------------------------------------
// MQTT-Rückmeldung
// ---------------------------------------------------------------------------
void LokMarkiereAllesFuerMqtt(int adr)
{
  if (adr < 1 || adr > 127) return;
  Sperre s;
  zustand[adr].pubFlags = PUB_SPEED | PUB_RICHTUNG;
  zustand[adr].pubFunk = (1ULL << ANZAHL_FUNKTIONEN) - 1ULL;
}

bool LokNaechsteAenderung(LokAenderung& out)
{
  Sperre s;
  for (int a = 1; a < 128; a++)
  {
    LokZustand& z = zustand[a];
    if (z.pubFlags || z.pubFunk)
    {
      out.adr = a;
      out.speedGeaendert = z.pubFlags & PUB_SPEED;
      out.richtungGeaendert = z.pubFlags & PUB_RICHTUNG;
      out.speed = z.speed;
      out.richtung = z.richtung;
      out.funkGeaendert = z.pubFunk;
      out.funk = z.funk;
      z.pubFlags = 0;
      z.pubFunk = 0;
      return true;
    }
  }
  return false;
}


// ---------------------------------------------------------------------------
// Weichen
// ---------------------------------------------------------------------------
// zustandNeu = true heißt "gerade" bzw. "Fahrt". Adressen 0-127: DCC-Zubehördecoder,
// 129-132: direkt an der Zentrale angeschlossene Ausgänge (kurzer Impuls auf die jeweilige Spule)
bool WeicheEinreihen(int adr, bool zustandNeu)
{
  bool relais = (adr >= RELAIS_ADR_MIN && adr <= RELAIS_ADR_MAX);
  if (!relais && (adr < 0 || adr > 127)) return false;

  if (relais)
  {
    if (!RelaisEinreihen(adr, zustandNeu)) return false;
  }
  else
  {
    WeichenBefehl b = { (uint8_t)adr, zustandNeu };
    if (xQueueSend(weichenQueue, &b, 0) != pdTRUE) return false;
  }

  Sperre s;
  weicheZ[adr] = zustandNeu;
  weichePub[adr] = true;
  return true;
}

bool WeicheHole(int& adr, bool& zustandOut)
{
  WeichenBefehl b;
  if (xQueueReceive(weichenQueue, &b, 0) != pdTRUE) return false;
  adr = b.adr;
  zustandOut = b.zustand;
  return true;
}

bool WeicheNaechsteAenderung(int& adr, bool& zustandOut)
{
  Sperre s;
  for (int a = 0; a < ZUBEHOER_ARRAY; a++)
  {
    if (weichePub[a])
    {
      weichePub[a] = false;
      adr = a;
      zustandOut = weicheZ[a];
      return true;
    }
  }
  return false;
}


// ---------------------------------------------------------------------------
// DccTask: senden, auffrischen, aufräumen
// ---------------------------------------------------------------------------
static void sendeRefresh(uint8_t adr, uint8_t speed, bool richtung, uint8_t stufen, uint64_t funk)
{
  SendeGeschwindigkeit(adr, speed, richtung, stufen, WDH_REFRESH);
  for (int g = 0; g < ANZ_GRUPPEN; g++)
  {
    if (funk & GRUPPEN_MASKE[g]) SendeFunktionsGruppe(adr, funk, g, WDH_REFRESH);   // nur Gruppen mit aktiven Funktionen
  }
}

void LokTabelleVerarbeite()
{
  uint32_t jetzt = millis();

  // 1. Nothalt für alle (Broadcast-Adresse 0, 28- und 126-Stufen-Decoder)
  bool alle;
  {
    Sperre s;
    alle = nothaltAlle;
    nothaltAlle = false;
  }
  if (alle)
  {
    byte p1[3] = { 0x00, 0x41, 0x41 };
    byte p2[4] = { 0x00, 0x3F, 0x01, 0x3E };
    SendeDCCPaketWdh(p1, 3, WDH_BEFEHL);
    SendeDCCPaketWdh(p2, 4, WDH_BEFEHL);
  }

  // 2. Neue / geänderte Befehle sofort senden
  for (int i = 0; i < MAX_AKTIV_LOKS; i++)
  {
    uint8_t adr, dirty, speed, stufen;
    bool richtung;
    uint64_t funk;
    {
      Sperre s;
      adr = aktiv[i].adr;
      if (adr == 0) continue;
      dirty = aktiv[i].dirty;
      if (dirty == 0) continue;
      aktiv[i].dirty = 0;
      aktiv[i].naechsterRefresh = jetzt + REFRESH_AKTIV_MS;
      const LokZustand& z = zustand[adr];
      speed = z.speed; stufen = z.stufen; richtung = z.richtung; funk = z.funk;
    }

    if (dirty & DIRTY_NOTHALT) SendeGeschwindigkeit(adr, -1, richtung, stufen, WDH_BEFEHL);
    if (dirty & DIRTY_SPEED)   SendeGeschwindigkeit(adr, speed, richtung, stufen, WDH_BEFEHL);
    for (int g = 0; g < ANZ_GRUPPEN; g++)
    {
      if (dirty & (DIRTY_GRUPPE0 << g)) SendeFunktionsGruppe(adr, funk, g, WDH_BEFEHL);
    }
  }

  // 3. Refresh: eine Lok pro Durchlauf, nur wenn der Sendepuffer fast leer ist
  //    (so müssen neue Befehle nie hinter vielen Refresh-Paketen warten)
  if (DccPufferBelegt() < 3)
  {
    for (int n = 0; n < MAX_AKTIV_LOKS; n++)
    {
      int i = (refreshCursor + n) % MAX_AKTIV_LOKS;
      uint8_t adr, speed, stufen;
      bool richtung;
      uint64_t funk;
      {
        Sperre s;
        adr = aktiv[i].adr;
        if (adr == 0) continue;
        if ((int32_t)(jetzt - aktiv[i].naechsterRefresh) < 0) continue;
        const LokZustand& z = zustand[adr];
        speed = z.speed; stufen = z.stufen; richtung = z.richtung; funk = z.funk;
        bool lebhaft = (speed > 0) || (jetzt - aktiv[i].letzterBefehl < 5000);
        aktiv[i].naechsterRefresh = jetzt + (lebhaft ? REFRESH_AKTIV_MS : REFRESH_RUHIG_MS);
      }
      refreshCursor = (i + 1) % MAX_AKTIV_LOKS;
      sendeRefresh(adr, speed, richtung, stufen, funk);
      break;
    }
  }

  // 4. Aufräumen: stehende Loks ohne neuen Befehl fallen aus dem Refresh
  {
    Sperre s;
    for (int i = 0; i < MAX_AKTIV_LOKS; i++)
    {
      if (aktiv[i].adr == 0) continue;
      if (zustand[aktiv[i].adr].speed == 0 && (jetzt - aktiv[i].letzterBefehl) > LOK_AKTIV_ZEIT_MS)
      {
        aktiv[i].adr = 0;
      }
    }
  }
}