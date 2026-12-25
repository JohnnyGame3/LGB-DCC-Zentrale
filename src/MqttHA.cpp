#include <Arduino.h>
#include <strings.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <functional>

#include "Zugangsdaten.h"
#include "Defines.h"
#include "LokTabelle.h"
#include "MqttHA.h"
#include "DCCProgrammierung.h"
#include "Gleis.h"
#include "Funk.h"
#include "Web.h"
#include "ListeSenden.h"

// Die Konfiguration der Loks und der Gleisplan liegen NICHT in der Zentrale, sondern als "retained"
// Nachrichten im MQTT-Broker (Home Assistant). Die Karten in Home Assistant schreiben sie, auch wenn
// die Zentrale offline ist. Die Zentrale liest sie beim Verbinden:
//   dcc/lok/<adr>/info   Konfiguration einer Lok (JSON), leer = Lok gelöscht
//   dcc/weichen          zuletzt bekannte Weichenzustände (JSON), wird von der Zentrale selbst gepflegt
// Zentrale -> Home Assistant:
//   dcc/lok/<adr>/speed | richtung | fan | f/<n> | zustand     dcc/weiche/<adr>     dcc/weichen    dcc/status
// Home Assistant -> Zentrale:
//   dcc/lok/<adr>/speed/set | richtung/set | fan/set | f/<n>/set | f/<n>/press | nothalt
//   dcc/weiche/<adr>/set    dcc/signal/<adr>/set    dcc/nothalt_alle    dcc/prog/set
#define T "dcc"

#define MAX_HA_LOKS     20
#define MAX_IMPULSE     16
#define TASTER_ZEIT_MS  600        // so lange bleibt eine Funktion nach einem Tasterdruck an

static LokKonfig loks[MAX_HA_LOKS];
static int anzLoks = 0;
static String lokRoh[MAX_HA_LOKS];            // Original-JSON je Lok, gleiche Reihenfolge wie loks[]

static WiFiClient wifiClient;
static PubSubClient mqtt(wifiClient);

static int8_t weicheStand[ZUBEHOER_ARRAY];  // -1 = unbekannt, 0 = Abzweig, 1 = gerade (logischer Zustand)
static bool   weichenGeladen = false;

struct Impuls { uint16_t adr; uint8_t nr; uint32_t ende; bool aktiv; };
static Impuls impulse[MAX_IMPULSE];


// ---------------------------------------------------------------------------
// Hilfen
// ---------------------------------------------------------------------------
static String lt(int adr, const char* rest) { return String(T "/lok/") + adr + rest; }
static String lf(int adr, int nr)           { return String(T "/lok/") + adr + "/f/" + nr; }

static int findeLok(int adr)
{
  for (int i = 0; i < anzLoks; i++) if (loks[i].adr == adr) return i;
  return -1;
}

static void entferneLok(int adr)
{
  int i = findeLok(adr);
  if (i < 0) return;
  for (int j = i; j < anzLoks - 1; j++) { loks[j] = loks[j + 1]; lokRoh[j] = lokRoh[j + 1]; }
  anzLoks--;
}

// {"adr":3,"name":"Lok 3","stufen":126,"f":[[0,"Licht",0],[2,"Pfeife",1]]}   Typ 0 = Schalter, 1 = Taster
static bool parseLok(JsonVariantConst v, LokKonfig& k)
{
  int adr = v["adr"] | 0;
  if (adr < 1 || adr > LOK_ADR_MAX) return false;

  memset(&k, 0, sizeof(k));
  k.adr = adr;
  const char* n = v["name"] | "";
  if (n[0]) strlcpy(k.name, n, sizeof(k.name)); else snprintf(k.name, sizeof(k.name), "Lok %d", adr);
  k.stufen = normStufen(v["stufen"] | 28);

  JsonArrayConst fa = v["f"].as<JsonArrayConst>();
  for (JsonVariantConst e : fa)
  {
    if (k.nF >= ANZAHL_FUNKTIONEN) break;
    int nr = e[0] | -1;
    if (nr < 0 || nr >= ANZAHL_FUNKTIONEN) continue;
    bool doppelt = false;
    for (int i = 0; i < k.nF; i++) if (k.f[i].nr == nr) doppelt = true;
    if (doppelt) continue;

    LokFunktion& f = k.f[k.nF++];
    f.nr = nr;
    f.taster = (e[2] | 0) ? 1 : 0;
    const char* fn = e[1] | "";
    if (fn[0]) strlcpy(f.name, fn, sizeof(f.name)); else snprintf(f.name, sizeof(f.name), "F%d", nr);
  }
  return true;
}


// ---------------------------------------------------------------------------
// Discovery nur für die Zentrale selbst (Loks und Weichen legen die Karten in Home Assistant an)
// ---------------------------------------------------------------------------
static void sendeConfig(const String& topic, JsonDocument& doc)
{
  static char buf[1024];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  mqtt.publish(topic.c_str(), (const uint8_t*)buf, n, true);
}

int LokKonfigAnzahl()                 { return anzLoks; }
const LokKonfig& LokKonfigHole(int i) { return loks[i]; }
int WeicheStand(int adr)              { return (adr >= 0 && adr < ZUBEHOER_ARRAY) ? weicheStand[adr] : -1; }

// ---------------------------------------------------------------------------
// Loks speichern (Flash), auch Änderungen vom Handy an Home Assistant weitergeben
//   /loks.json  die Lok-Konfigurationen wie in "dcc/lok/<adr>/info" (inkl. Symbole und Bild)
//   /offen.json am Handy geänderte Loks, die der Broker noch nicht kennt: [{adr, alt}]
// ---------------------------------------------------------------------------
static JsonDocument offen;

static String leseDatei(const char* pfad)
{
  File f = LittleFS.open(pfad, "r");
  if (!f) return "[]";
  String s = f.readString();
  f.close();
  return s;
}

static void schreibeDatei(const char* pfad, const String& inhalt)
{
  if (leseDatei(pfad) == inhalt) return;               // Flash schonen
  File f = LittleFS.open(pfad, "w");
  if (!f) return;
  f.print(inhalt);
  f.close();
}

String LokListeJson()
{
  String s = "[";
  for (int i = 0; i < anzLoks; i++) { if (i) s += ','; s += lokRoh[i]; }
  s += ']';
  return s;
}

static void speichereLoks() { schreibeDatei("/loks.json", LokListeJson()); }

static void speichereOffen()
{
  String s;
  serializeJson(offen, s);
  schreibeDatei("/offen.json", s);
}

// Lok in die Tabelle übernehmen. false = ungültig oder Liste voll
static bool setzeLok(const String& roh)
{
  JsonDocument d;
  if (roh.length() > 3900 || deserializeJson(d, roh)) return false;
  LokKonfig neu;
  if (!parseLok(d.as<JsonVariantConst>(), neu)) return false;

  int i = findeLok(neu.adr);
  if (i < 0)
  {
    if (anzLoks >= MAX_HA_LOKS) return false;
    i = anzLoks++;
  }
  loks[i] = neu;
  lokRoh[i] = roh;
  LokSetzeStufen(neu.adr, neu.stufen);
  return true;
}

static void ladeLoks()
{
  LittleFS.begin(true);
  JsonDocument d;
  if (!deserializeJson(d, leseDatei("/loks.json")))
  {
    for (JsonVariantConst v : d.as<JsonArrayConst>())
    {
      String roh;
      serializeJson(v, roh);
      setzeLok(roh);
    }
  }
  if (deserializeJson(offen, leseDatei("/offen.json"))) offen.to<JsonArray>();
}

// Vor der ersten Änderung den Stand merken, den Home Assistant kennt
static void merkeOffen(int adr)
{
  for (JsonObjectConst o : offen.as<JsonArrayConst>()) if (o["adr"] == adr) return;
  JsonObject o = offen.add<JsonObject>();
  o["adr"] = adr;
  int i = findeLok(adr);
  JsonDocument alt;
  if (i >= 0 && !deserializeJson(alt, lokRoh[i])) o["alt"] = alt.as<JsonVariantConst>();
  speichereOffen();
}

// Ein Discovery-Eintrag wie ihn auch die Lok-Karte anlegt. daten = false: Eintrag löschen
static void eintrag(const LokKonfig& k, const char* art, const String& id, const char* name, bool daten,
                    std::function<void(JsonDocument&)> extra, bool verfuegbarkeit = true)
{
  String topic = String("homeassistant/") + art + "/dcc_lok" + k.adr + "_" + id + "/config";
  if (!daten) { mqtt.publish(topic.c_str(), "", true); return; }

  JsonDocument doc;
  JsonObject dev = doc["device"].to<JsonObject>();
  dev["identifiers"].to<JsonArray>().add(String("dcc_lok_") + k.adr);
  dev["name"] = k.name;
  dev["manufacturer"] = "DCC-Zentrale";
  dev["model"] = "ESP32-S3";
  doc["has_entity_name"] = true;
  if (verfuegbarkeit) doc["availability_topic"] = T "/status";
  doc["name"] = name;
  doc["unique_id"] = String("dcc_lok") + k.adr + "_" + id;
  extra(doc);
  sendeConfig(topic, doc);
}

static void entdeckungFunktion(const LokKonfig& k, const LokFunktion& f, bool daten)
{
  String b = lf(k.adr, f.nr);
  if (f.taster)
    eintrag(k, "button", String("f") + f.nr + "t", f.name, daten, [&](JsonDocument& d) {
      d["command_topic"] = b + "/press"; d["payload_press"] = "PRESS"; });
  else
    eintrag(k, "switch", String("f") + f.nr, f.name, daten, [&](JsonDocument& d) {
      d["command_topic"] = b + "/set"; d["state_topic"] = b; });
}

static void entdeckungGrund(const LokKonfig& k, bool daten)
{
  int a = k.adr;
  eintrag(k, "fan", "fahrt", "Fahrt", daten, [&](JsonDocument& d) {
    d["command_topic"] = lt(a, "/fan/set");               d["state_topic"] = lt(a, "/fan");
    d["percentage_command_topic"] = lt(a, "/speed/set");  d["percentage_state_topic"] = lt(a, "/speed");
    d["speed_range_min"] = 1;                             d["speed_range_max"] = k.stufen;
    d["direction_command_topic"] = lt(a, "/richtung/set"); d["direction_state_topic"] = lt(a, "/richtung");
    d["icon"] = "mdi:train"; });
  eintrag(k, "button", "nothalt", "Nothalt", daten, [&](JsonDocument& d) {
    d["command_topic"] = lt(a, "/nothalt"); d["payload_press"] = "STOP"; d["icon"] = "mdi:alert-octagon"; });
  eintrag(k, "sensor", "zustand", "Zustand", daten, [&](JsonDocument& d) {
    d["state_topic"] = lt(a, "/zustand"); d["value_template"] = "{{ value_json.speed }}";
    d["json_attributes_topic"] = lt(a, "/zustand"); d["entity_category"] = "diagnostic"; d["icon"] = "mdi:speedometer"; });
  eintrag(k, "sensor", "info", "Info", daten, [&](JsonDocument& d) {
    d["state_topic"] = lt(a, "/info"); d["value_template"] = "{{ value_json.name }}";
    d["json_attributes_topic"] = lt(a, "/info"); d["entity_category"] = "diagnostic"; d["icon"] = "mdi:information-outline"; }, false);
}

// Offene Handy-Änderungen an den Broker schicken (nur wenn verbunden)
static void sendeOffen()
{
  for (JsonObjectConst o : offen.as<JsonArrayConst>())
  {
    int adr = o["adr"];
    int i = findeLok(adr);
    LokKonfig alt;
    bool hatAlt = parseLok(o["alt"], alt);

    if (hatAlt)                                          // weggefallene Funktionen entfernen
    {
      for (int a = 0; a < alt.nF; a++)
      {
        bool bleibt = false;
        if (i >= 0)
          for (int n = 0; n < loks[i].nF; n++)
            if (loks[i].f[n].nr == alt.f[a].nr && loks[i].f[n].taster == alt.f[a].taster) bleibt = true;
        if (!bleibt) entdeckungFunktion(alt, alt.f[a], false);
      }
    }

    if (i >= 0)
    {
      entdeckungGrund(loks[i], true);
      for (int n = 0; n < loks[i].nF; n++) entdeckungFunktion(loks[i], loks[i].f[n], true);
      mqtt.publish(lt(adr, "/info").c_str(), lokRoh[i].c_str(), true);
      LokMarkiereAllesFuerMqtt(adr);
    }
    else
    {
      if (hatAlt) entdeckungGrund(alt, false);
      mqtt.publish(lt(adr, "/info").c_str(), "", true);
    }
    mqtt.loop();
  }
  offen.to<JsonArray>();
  speichereOffen();
}

bool LokSpeichern(const String& json)
{
  JsonDocument d;
  LokKonfig k;
  if (json.length() > 3900 || deserializeJson(d, json) || !parseLok(d.as<JsonVariantConst>(), k)) return false;
  if (findeLok(k.adr) < 0 && anzLoks >= MAX_HA_LOKS) return false;

  d["dcc_info"] = true;                                  // daran erkennt die Lok-Karte ihre Loks
  String roh;
  serializeJson(d, roh);
  if (roh.length() > 3900) return false;

  merkeOffen(k.adr);
  setzeLok(roh);
  speichereLoks();
  if (mqtt.connected()) sendeOffen();
  return true;
}

void LokLoeschen(int adr)
{
  if (findeLok(adr) < 0) return;
  LokSetzeSpeed(adr, 0);
  merkeOffen(adr);
  entferneLok(adr);
  speichereLoks();
  if (mqtt.connected()) sendeOffen();
}


static void geraetZentrale(JsonDocument& doc)
{
  JsonObject dev = doc["device"].to<JsonObject>();
  dev["identifiers"].to<JsonArray>().add("dcc_zentrale");
  dev["name"] = "DCC-Zentrale";
  dev["manufacturer"] = "DCC-Zentrale";
  dev["model"] = "ESP32-S3";
  doc["has_entity_name"] = true;
}

static void publiziereZentrale()
{
  {
    JsonDocument doc;                                      // Nothalt für alle
    geraetZentrale(doc);
    doc["availability_topic"] = T "/status";
    doc["name"] = "Nothalt alle Loks";
    doc["unique_id"] = "dcc_nothalt_alle";
    doc["command_topic"] = T "/nothalt_alle";
    doc["payload_press"] = "STOP";
    doc["icon"] = "mdi:alert-octagon";
    sendeConfig("homeassistant/button/dcc_nothalt_alle/config", doc);
  }
  {
    JsonDocument doc;                                      // Status (ohne availability, zeigt auch "offline" an)
    geraetZentrale(doc);
    doc["name"] = "Status";
    doc["unique_id"] = "dcc_zentrale_status";
    doc["state_topic"] = T "/status";
    doc["icon"] = "mdi:server-network";
    sendeConfig("homeassistant/sensor/dcc_zentrale_status/config", doc);
  }
  {
    JsonDocument doc;                                      // Weichenzustände für den Gleisplan (immer verfügbar)
    geraetZentrale(doc);
    doc["name"] = "Weichenzustand";
    doc["unique_id"] = "dcc_weichenzustand";
    doc["state_topic"] = T "/weichen";
    doc["value_template"] = "{{ value_json.w | length }}";
    doc["json_attributes_topic"] = T "/weichen";
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:call-split";
    sendeConfig("homeassistant/sensor/dcc_weichenzustand/config", doc);
  }
  {
    JsonDocument doc;                                      // Funkweg zu eigenen Decodern
    geraetZentrale(doc);
    doc["availability_topic"] = T "/status";
    doc["name"] = "Funk an Decoder";
    doc["unique_id"] = "dcc_funk";
    doc["state_topic"] = T "/funk";
    doc["command_topic"] = T "/funk/set";
    doc["icon"] = "mdi:radio-tower";
    sendeConfig("homeassistant/switch/dcc_funk/config", doc);
  }
  {
    JsonDocument doc;                                      // Rückmeldung der CV-Programmierung
    geraetZentrale(doc);
    doc["name"] = "Programmierung";
    doc["unique_id"] = "dcc_programmierung";
    doc["state_topic"] = T "/prog/status";
    doc["value_template"] = "{{ value_json.text }}";
    doc["json_attributes_topic"] = T "/prog/status";
    doc["icon"] = "mdi:chip";
    sendeConfig("homeassistant/sensor/dcc_programmierung/config", doc);
  }
  if (STROMSENSOR_VORHANDEN)                               // nur mit Sensor anlegen
  {
    {
      JsonDocument doc;
      geraetZentrale(doc);
      doc["availability_topic"] = T "/status";
      doc["name"] = "Gleisstrom";
      doc["unique_id"] = "dcc_gleisstrom";
      doc["state_topic"] = T "/strom";
      doc["unit_of_measurement"] = "A";
      doc["device_class"] = "current";
      sendeConfig("homeassistant/sensor/dcc_gleisstrom/config", doc);
    }
    {
      JsonDocument doc;
      geraetZentrale(doc);
      doc["availability_topic"] = T "/status";
      doc["name"] = "Kurzschluss";
      doc["unique_id"] = "dcc_kurzschluss";
      doc["state_topic"] = T "/kurzschluss";
      doc["device_class"] = "problem";
      sendeConfig("homeassistant/binary_sensor/dcc_kurzschluss/config", doc);
    }
  }
  else                                                     // ohne Sensor: alte Einträge entfernen
  {
    mqtt.publish("homeassistant/sensor/dcc_gleisstrom/config", "", true);
    mqtt.publish("homeassistant/binary_sensor/dcc_kurzschluss/config", "", true);
  }
}


// ---------------------------------------------------------------------------
// Taster-Impulse
// ---------------------------------------------------------------------------
void StarteImpuls(int adr, int nr)
{
  if (!LokSetzeFunktion(adr, nr, true)) return;
  int frei = -1;
  for (int i = 0; i < MAX_IMPULSE; i++)
  {
    if (impulse[i].aktiv && impulse[i].adr == adr && impulse[i].nr == nr) { frei = i; break; }
    if (!impulse[i].aktiv && frei < 0) frei = i;
  }
  if (frei < 0) { LokSetzeFunktion(adr, nr, false); return; }
  impulse[frei] = { (uint16_t)adr, (uint8_t)nr, millis() + TASTER_ZEIT_MS, true };
}

static void pruefeImpulse()
{
  uint32_t jetzt = millis();
  for (int i = 0; i < MAX_IMPULSE; i++)
  {
    if (impulse[i].aktiv && (int32_t)(jetzt - impulse[i].ende) >= 0)
    {
      LokSetzeFunktion(impulse[i].adr, impulse[i].nr, false);
      impulse[i].aktiv = false;
    }
  }
}


// ---------------------------------------------------------------------------
// Zustände nach Home Assistant melden
// ---------------------------------------------------------------------------
static void publiziereAenderung(const LokAenderung& a)
{
  int i = findeLok(a.adr);
  if (i < 0) return;                                       // nur Loks, die in Home Assistant angelegt sind
  const LokKonfig& k = loks[i];

  if (a.speedGeaendert)
  {
    mqtt.publish(lt(a.adr, "/speed").c_str(), String(a.speed).c_str(), true);
    mqtt.publish(lt(a.adr, "/fan").c_str(), a.speed > 0 ? "ON" : "OFF", true);
  }
  if (a.richtungGeaendert)
  {
    mqtt.publish(lt(a.adr, "/richtung").c_str(), a.richtung ? "forward" : "reverse", true);
  }
  for (int j = 0; j < k.nF; j++)
  {
    int nr = k.f[j].nr;
    if (!k.f[j].taster && a.funkGeaendert.test(nr))
    {
      mqtt.publish(lf(a.adr, nr).c_str(), a.funk.test(nr) ? "ON" : "OFF", true);
    }
  }

  // Gesamtzustand als JSON für die Karte
  char fs[ANZAHL_FUNKTIONEN + 1];
  for (int n = 0; n < ANZAHL_FUNKTIONEN; n++) fs[n] = a.funk.test(n) ? '1' : '0';
  fs[ANZAHL_FUNKTIONEN] = '\0';
  char js[96 + ANZAHL_FUNKTIONEN];
  snprintf(js, sizeof(js), "{\"dcc_lok\":%d,\"speed\":%d,\"richtung\":%d,\"f\":\"%s\"}", a.adr, a.speed, a.richtung ? 1 : 0, fs);
  mqtt.publish(lt(a.adr, "/zustand").c_str(), js, true);
}

static void publiziereWeichen()
{
  static char js[4096];                // reicht für rund 400 geschaltete Adressen
  int n = snprintf(js, sizeof(js), "{\"dcc_weichen\":true,\"w\":{");
  bool erste = true;
  for (int a = 0; a < ZUBEHOER_ARRAY; a++)
  {
    if (weicheStand[a] < 0) continue;
    if (n > (int)sizeof(js) - 64) break;
    n += snprintf(js + n, sizeof(js) - n, "%s\"%d\":%d", erste ? "" : ",", a, weicheStand[a]);
    erste = false;
  }
  snprintf(js + n, sizeof(js) - n, "}}");
  mqtt.publish(T "/weichen", (const uint8_t*)js, strlen(js), true);
}


// ---------------------------------------------------------------------------
// Nachrichten von Home Assistant
// ---------------------------------------------------------------------------
static void mqttCallback(char* topic, byte* payload, unsigned int len)
{
  static char buf[4096];              // Lok-Konfiguration mit bis zu 69 Funktionen
  unsigned int origLen = len;
  if (len >= sizeof(buf)) len = sizeof(buf) - 1;
  memcpy(buf, payload, len);
  buf[len] = '\0';
  bool an = (strcasecmp(buf, "ON") == 0 || strcmp(buf, "1") == 0 || strcasecmp(buf, "TRUE") == 0);

  char t[96];
  strlcpy(t, topic, sizeof(t));
  char* p[6];
  int n = 0;
  for (char* tok = strtok(t, "/"); tok && n < 6; tok = strtok(nullptr, "/")) p[n++] = tok;
  if (n < 2 || strcmp(p[0], T) != 0) return;

  // --- Konfiguration einer Lok (retained): dcc/lok/<adr>/info ---
  if (strcmp(p[1], "lok") == 0 && n == 4 && strcmp(p[3], "info") == 0)
  {
    int adr = atoi(p[2]);
    if (origLen == 0) { entferneLok(adr); speichereLoks(); return; }   // leer = gelöscht
    if (!setzeLok(String(buf))) return;
    speichereLoks();
    LokMarkiereAllesFuerMqtt(adr);                         // aktuellen Zustand neu melden
    return;
  }

  // --- zuletzt bekannte Weichenzustände (einmalig beim Start laden) ---
  if (strcmp(p[1], "weichen") == 0 && n == 2)
  {
    if (weichenGeladen) return;
    weichenGeladen = true;
    JsonDocument d;
    if (deserializeJson(d, buf)) return;
    for (JsonPairConst kv : d["w"].as<JsonObjectConst>())
    {
      int a = atoi(kv.key().c_str());
      if (a >= 0 && a < ZUBEHOER_ARRAY && weicheStand[a] < 0) weicheStand[a] = kv.value().as<int>() ? 1 : 0;
    }
    return;
  }

  // --- Steuerung einer Lok ---
  if (strcmp(p[1], "lok") == 0 && n >= 4)
  {
    int adr = atoi(p[2]);
    if (strcmp(p[3], "speed") == 0)                         LokSetzeSpeed(adr, (int)atof(buf));
    else if (strcmp(p[3], "fan") == 0)                      { if (!an) LokSetzeSpeed(adr, 0); }      // OFF = Halt, ON wird ignoriert
    else if (strcmp(p[3], "richtung") == 0)
    {
      bool rueck = (strcasecmp(buf, "reverse") == 0 || strcasecmp(buf, "OFF") == 0 || strcmp(buf, "0") == 0);
      LokSetzeRichtung(adr, !rueck);
    }
    else if (strcmp(p[3], "nothalt") == 0)                  LokNothalt(adr);
    else if (strcmp(p[3], "f") == 0 && n >= 6)
    {
      int nr = atoi(p[4]);
      if (strcmp(p[5], "set") == 0)        LokSetzeFunktion(adr, nr, an);
      else if (strcmp(p[5], "press") == 0) StarteImpuls(adr, nr);
    }
  }
  else if (strcmp(p[1], "weiche") == 0 && n >= 3)
  {
    WeicheEinreihen(atoi(p[2]), an);                        // AN = gerade
  }
  else if (strcmp(p[1], "signal") == 0 && n == 4 && strcmp(p[3], "set") == 0)
  {
    int adr = atoi(p[2]);                                   // Nutzlast = Signalbegriff 0-255
    if (len > 0 && isdigit((unsigned char)buf[0]) && SignalEinreihen(adr, atoi(buf)))
    {
      mqtt.publish((String(T "/signal/") + adr).c_str(), String(atoi(buf)).c_str(), true);
    }
  }
  else if (strcmp(p[1], "funk") == 0 && n == 3)
  {
    FunkSetze(an);
  }
  else if (strcmp(p[1], "nothalt_alle") == 0)
  {
    LokNothaltAlle();
  }
  else if (strcmp(p[1], "prog") == 0)                       // Programmierauftrag als JSON, wie ESP-NOW id 5
  {
    JsonDocument doc;
    if (!deserializeJson(doc, buf))
    {
      static ProgAuftrag a;
      a = { doc["id"] | 0U, doc["aktion"], doc["modus"], doc["lok"], doc["cv"], doc["wert"] };
      for (JsonPair p : doc["cvs"].as<JsonObject>())       // {"3":10,"4":8}
      {
        if (a.anzahl >= PROG_CV_MAX) break;
        a.nr[a.anzahl] = atoi(p.key().c_str());
        a.daten[a.anzahl++] = p.value().as<int>();
      }
      ProgEinreihen(a);
    }
  }
}


// ---------------------------------------------------------------------------
// Verbindung und Task
// ---------------------------------------------------------------------------
static bool verbindeMqtt()
{
  const char* user = MQTT_USER[0] ? MQTT_USER : nullptr;
  const char* pass = MQTT_USER[0] ? MQTT_PASSWORT : nullptr;

  if (!mqtt.connect("dcc-zentrale", user, pass, T "/status", 0, true, "offline")) return false;

  sendeOffen();                                            // erst Handy-Änderungen, dann die gespeicherten lesen
  mqtt.subscribe(T "/lok/+/info");                         // Konfiguration (retained)
  mqtt.subscribe(T "/weichen");                            // letzter bekannter Weichenzustand (retained)
  mqtt.subscribe(T "/lok/+/speed/set");
  mqtt.subscribe(T "/lok/+/fan/set");
  mqtt.subscribe(T "/lok/+/richtung/set");
  mqtt.subscribe(T "/lok/+/f/+/set");
  mqtt.subscribe(T "/lok/+/f/+/press");
  mqtt.subscribe(T "/lok/+/nothalt");
  mqtt.subscribe(T "/weiche/+/set");
  mqtt.subscribe(T "/signal/+/set");
  mqtt.subscribe(T "/nothalt_alle");
  mqtt.subscribe(T "/funk/set");
  mqtt.subscribe(T "/prog/set");

  publiziereZentrale();
  mqtt.publish(T "/status", "online", true);
  for (int i = 0; i < anzLoks; i++) LokMarkiereAllesFuerMqtt(loks[i].adr);
  return true;
}

static void mqttTask(void*)
{
  WiFi.setSleep(false);                                    // wichtig für zuverlässigen ESP-NOW-Empfang
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(4096);
  mqtt.setCallback(mqttCallback);

  ladeLoks();
  WebStart();
  uint32_t wlanVersuch = 0, mqttVersuch = 0;

  for (;;)
  {
    // Nichts hier darf lange warten, sonst reagiert die Handyseite nicht
    WebTick();
    ListeTick();
    pruefeImpulse();
    uint32_t jetzt = millis();

    if (WiFi.status() != WL_CONNECTED)
    {
      // ohne Router seltener suchen, solange ein Handy am eigenen WLAN hängt
      uint32_t pause = WiFi.softAPgetStationNum() ? 60000 : 15000;
      if (!wlanVersuch || jetzt - wlanVersuch > pause) { wlanVersuch = jetzt; WiFi.begin(WLAN_SSID, WLAN_PASSWORT, WLAN_KANAL); }
    }
    else if (!mqtt.connected() && (!mqttVersuch || jetzt - mqttVersuch > 15000))
    {
      mqttVersuch = jetzt;
      verbindeMqtt();
    }

    int wAdr; bool wZ;                                     // Weichenstand auch ohne Broker mitführen
    if (WeicheNaechsteAenderung(wAdr, wZ))
    {
      weicheStand[wAdr] = wZ ? 1 : 0;
      if (mqtt.connected())
      {
        mqtt.publish((String(T "/weiche/") + wAdr).c_str(), wZ ? "ON" : "OFF", true);
        publiziereWeichen();
      }
    }

    if (!mqtt.connected())
    {
      LokAenderung weg;
      while (LokNaechsteAenderung(weg)) {}                 // verwerfen, nach dem Verbinden wird alles neu gemeldet
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }

    mqtt.loop();

    static int funkAlt = -1;
    static uint32_t funkGesendet = 0;
    if ((int)FunkAn() != funkAlt || millis() - funkGesendet > 30000)
    {
      funkAlt = FunkAn();
      funkGesendet = millis();
      mqtt.publish(T "/funk", funkAlt ? "ON" : "OFF", true);
    }

    static ProgErgebnis e;
    if (ProgHoleErgebnis(e))
    {
      JsonDocument d;
      d["dcc_prog"] = true;
      d["id"] = e.id;
      d["ok"] = e.ok;
      d["cv"] = e.cv;
      d["wert"] = e.wert;
      d["text"] = e.text;
      for (uint8_t i = 0; i < e.anzahl; i++) d["cvs"][String(e.nr[i])] = e.daten[i];
      static char out[1024];
      serializeJson(d, out, sizeof(out));
      mqtt.publish(T "/prog/status", out, true);
    }

    if (STROMSENSOR_VORHANDEN)
    {
      static uint32_t zuletzt = 0;
      static int kurzAlt = -1;
      int kurz = HauptgleisKurzschluss() ? 1 : 0;
      if (kurz != kurzAlt || millis() - zuletzt >= 1000)
      {
        zuletzt = millis();
        kurzAlt = kurz;
        mqtt.publish(T "/strom", String(HauptgleisStrom(), 1).c_str(), false);
        mqtt.publish(T "/kurzschluss", kurz ? "ON" : "OFF", true);
      }
    }

    LokAenderung a;
    if (LokNaechsteAenderung(a)) publiziereAenderung(a);

    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void StarteMqtt()
{
  for (int a = 0; a < ZUBEHOER_ARRAY; a++) weicheStand[a] = -1;
  xTaskCreatePinnedToCore(mqttTask, "MqttTask", 10240, nullptr, 1, nullptr, 0);
}