#include <Arduino.h>
#include <strings.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

#include "Zugangsdaten.h"
#include "Defines.h"
#include "LokTabelle.h"
#include "MqttHA.h"

// Die Konfiguration der Loks und der Gleisplan liegen NICHT in der Zentrale, sondern als "retained"
// Nachrichten im MQTT-Broker (Home Assistant). Die Karten in Home Assistant schreiben sie, auch wenn
// die Zentrale offline ist. Die Zentrale liest sie beim Verbinden:
//   dcc/lok/<adr>/info   Konfiguration einer Lok (JSON), leer = Lok gelöscht
//   dcc/weichen          zuletzt bekannte Weichenzustände (JSON), wird von der Zentrale selbst gepflegt
// Zentrale -> Home Assistant:
//   dcc/lok/<adr>/speed | richtung | fan | f/<n> | zustand     dcc/weiche/<adr>     dcc/weichen    dcc/status
// Home Assistant -> Zentrale:
//   dcc/lok/<adr>/speed/set | richtung/set | fan/set | f/<n>/set | f/<n>/press | nothalt
//   dcc/weiche/<adr>/set    dcc/nothalt_alle    dcc/prog/set
#define T "dcc"

#define MAX_HA_LOKS     20
#define MAX_IMPULSE     16
#define TASTER_ZEIT_MS  600        // so lange bleibt eine Funktion nach einem Tasterdruck an

struct LokFunktion { uint8_t nr; uint8_t taster; char name[24]; };
struct LokKonfig   { uint16_t adr; uint8_t stufen; uint8_t nF; char name[32]; LokFunktion f[ANZAHL_FUNKTIONEN]; };

static LokKonfig loks[MAX_HA_LOKS];
static int anzLoks = 0;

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
  for (int j = i; j < anzLoks - 1; j++) loks[j] = loks[j + 1];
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
  k.stufen = ((v["stufen"] | 28) >= 126) ? 126 : 28;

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
}


// ---------------------------------------------------------------------------
// Taster-Impulse
// ---------------------------------------------------------------------------
static void startImpuls(int adr, int nr)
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
    if (!k.f[j].taster && ((a.funkGeaendert >> nr) & 1ULL))
    {
      mqtt.publish(lf(a.adr, nr).c_str(), ((a.funk >> nr) & 1ULL) ? "ON" : "OFF", true);
    }
  }

  // Gesamtzustand als JSON für die Karte
  char fs[ANZAHL_FUNKTIONEN + 1];
  for (int n = 0; n < ANZAHL_FUNKTIONEN; n++) fs[n] = ((a.funk >> n) & 1ULL) ? '1' : '0';
  fs[ANZAHL_FUNKTIONEN] = '\0';
  char js[160];
  snprintf(js, sizeof(js), "{\"dcc_lok\":%d,\"speed\":%d,\"richtung\":%d,\"f\":\"%s\"}", a.adr, a.speed, a.richtung ? 1 : 0, fs);
  mqtt.publish(lt(a.adr, "/zustand").c_str(), js, true);
}

static void publiziereWeichen()
{
  static char js[1400];
  int n = snprintf(js, sizeof(js), "{\"dcc_weichen\":true,\"w\":{");
  bool erste = true;
  for (int a = 0; a < ZUBEHOER_ARRAY; a++)
  {
    if (weicheStand[a] < 0) continue;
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
  static char buf[2048];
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
    if (origLen == 0) { entferneLok(adr); return; }        // leer = gelöscht
    JsonDocument d;
    if (deserializeJson(d, buf)) return;
    LokKonfig neu;
    if (!parseLok(d.as<JsonVariantConst>(), neu)) return;

    int i = findeLok(neu.adr);
    if (i >= 0) loks[i] = neu;
    else if (anzLoks < MAX_HA_LOKS) loks[anzLoks++] = neu;
    else return;

    LokSetzeStufen(neu.adr, neu.stufen);
    LokMarkiereAllesFuerMqtt(neu.adr);                     // aktuellen Zustand neu melden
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
      else if (strcmp(p[5], "press") == 0) startImpuls(adr, nr);
    }
  }
  else if (strcmp(p[1], "weiche") == 0 && n >= 3)
  {
    WeicheEinreihen(atoi(p[2]), an);                        // AN = gerade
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
      progAktion = doc["aktion"];
      progModus = doc["modus"];
      progLok = doc["lok"];
      progCv = doc["cv"];
      progWert = doc["wert"];
      progNeu = true;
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

  mqtt.subscribe(T "/lok/+/info");                         // Konfiguration (retained)
  mqtt.subscribe(T "/weichen");                            // letzter bekannter Weichenzustand (retained)
  mqtt.subscribe(T "/lok/+/speed/set");
  mqtt.subscribe(T "/lok/+/fan/set");
  mqtt.subscribe(T "/lok/+/richtung/set");
  mqtt.subscribe(T "/lok/+/f/+/set");
  mqtt.subscribe(T "/lok/+/f/+/press");
  mqtt.subscribe(T "/lok/+/nothalt");
  mqtt.subscribe(T "/weiche/+/set");
  mqtt.subscribe(T "/nothalt_alle");
  mqtt.subscribe(T "/prog/set");

  publiziereZentrale();
  mqtt.publish(T "/status", "online", true);
  return true;
}

static void mqttTask(void*)
{
  WiFi.setSleep(false);                                    // wichtig für zuverlässigen ESP-NOW-Empfang
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(2048);
  mqtt.setCallback(mqttCallback);

  for (;;)
  {
    if (WiFi.status() != WL_CONNECTED)
    {
      WiFi.begin(WLAN_SSID, WLAN_PASSWORT, WLAN_KANAL);
      uint32_t start = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) vTaskDelay(pdMS_TO_TICKS(250));
      if (WiFi.status() != WL_CONNECTED) { vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
    }

    if (!mqtt.connected())
    {
      if (!verbindeMqtt()) { vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
    }

    mqtt.loop();
    pruefeImpulse();

    LokAenderung a;
    if (LokNaechsteAenderung(a)) publiziereAenderung(a);

    int wAdr; bool wZ;
    if (WeicheNaechsteAenderung(wAdr, wZ))
    {
      weicheStand[wAdr] = wZ ? 1 : 0;
      mqtt.publish((String(T "/weiche/") + wAdr).c_str(), wZ ? "ON" : "OFF", true);
      publiziereWeichen();
    }

    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void StarteMqtt()
{
  for (int a = 0; a < ZUBEHOER_ARRAY; a++) weicheStand[a] = -1;
  xTaskCreatePinnedToCore(mqttTask, "MqttTask", 10240, nullptr, 1, nullptr, 0);
}