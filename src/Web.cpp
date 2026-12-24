#include <Arduino.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "Zugangsdaten.h"
#include "Web.h"
#include "Defines.h"
#include "LokTabelle.h"
#include "MqttHA.h"
#include "Funk.h"
#include "Gleis.h"
#include "WebSeite.h"

static WebServer server(80);
static uint16_t webLoks[MAX_AKTIV_LOKS];       // vom Handy gefahrene Loks (für Halt bei Verbindungsabbruch)
static uint32_t letzterKontakt = 0;

static void merke(uint16_t adr)
{
  for (auto& a : webLoks) if (a == adr) return;
  for (auto& a : webLoks) if (a == 0) { a = adr; return; }
}

static void sendeJson(JsonDocument& d)
{
  String s;
  serializeJson(d, s);
  server.send(200, "application/json", s);
}

static void loks()
{
  letzterKontakt = millis();
  server.send(200, "application/json", LokListeJson());
}

static void lokSpeichern()
{
  letzterKontakt = millis();
  if (LokSpeichern(server.arg("plain"))) server.send(204);
  else server.send(400, "text/plain", "Ungültig oder schon 20 Loks angelegt");
}

static void lokLoeschen()
{
  letzterKontakt = millis();
  LokLoeschen(server.arg("a").toInt());
  server.send(204);
}

// ---------------------------------------------------------------------------
// Weichenliste der Handyseite: /weichen.json = [{"a":1,"n":"Bahnhof"}]
// ---------------------------------------------------------------------------
#define MAX_WEICHEN 40

static bool weichenAdrOk(int a) { return a >= 1 && a <= ZUBEHOER_ADR_MAX; }

static void ladeWeichen(JsonDocument& d)
{
  File f = LittleFS.open("/weichen.json", "r");
  if (!f || deserializeJson(d, f)) d.to<JsonArray>();
  if (f) f.close();
}

static void weichen()
{
  letzterKontakt = millis();
  JsonDocument d;
  ladeWeichen(d);
  for (JsonObject o : d.as<JsonArray>()) o["s"] = WeicheStand(o["a"] | -1);
  sendeJson(d);
}

// alt = bisherige Adresse (0 = neue Weiche), a = neue Adresse (0 = löschen)
static void weicheSpeichern()
{
  letzterKontakt = millis();
  int alt = server.arg("alt").toInt();
  int a = server.arg("a").toInt();
  String name = server.arg("n").substring(0, 30);

  JsonDocument d;
  ladeWeichen(d);
  JsonDocument neu;
  JsonArray liste = neu.to<JsonArray>();
  bool doppelt = false;
  for (JsonObject o : d.as<JsonArray>())
  {
    if (o["a"] == alt) continue;
    if (o["a"] == a) doppelt = true;
    liste.add(o);
  }
  if (a != 0)
  {
    if (!weichenAdrOk(a) || doppelt || liste.size() >= MAX_WEICHEN)
    {
      server.send(400, "text/plain", "Adresse ungültig oder schon vergeben (1-2044)");
      return;
    }
    JsonObject o = liste.add<JsonObject>();
    o["a"] = a;
    o["n"] = name;
  }
  File f = LittleFS.open("/weichen.json", "w");
  if (!f) { server.send(500, "text/plain", "Speichern fehlgeschlagen"); return; }
  serializeJson(neu, f);
  f.close();
  server.send(204);
}

static void status()
{
  letzterKontakt = millis();
  int adr = server.arg("a").toInt();
  uint8_t speed = 0, stufen = 28;
  bool richtung = true;
  FunkBits funk;
  LokLies(adr, speed, richtung, stufen, funk);      // unbekannte Lok: Standardwerte

  char f[ANZAHL_FUNKTIONEN + 1];
  for (int n = 0; n < ANZAHL_FUNKTIONEN; n++) f[n] = funk.test(n) ? '1' : '0';
  f[ANZAHL_FUNKTIONEN] = 0;

  JsonDocument d;
  d["v"] = speed; d["r"] = richtung; d["st"] = stufen; d["f"] = (const char*)f;
  d["funk"] = FunkAn();
  d["kurz"] = HauptgleisKurzschluss();
  sendeJson(d);
}

static void befehl()
{
  letzterKontakt = millis();
  String k = server.arg("k");
  int adr = server.arg("a").toInt();
  int v = server.arg("v").toInt();
  int n = server.arg("n").toInt();

  if      (k == "stopall") LokNothaltAlle();
  else if (k == "funk")    FunkSetze(v != 0);
  else if (k == "weiche")  WeicheEinreihen(adr, v != 0);
  else if (k == "signal")  SignalEinreihen(adr, v);
  else if (adr >= 1 && adr <= LOK_ADR_MAX)
  {
    if      (k == "speed") { LokSetzeSpeed(adr, v); merke(adr); }
    else if (k == "dir")   LokSetzeRichtung(adr, v != 0);
    else if (k == "stop")  LokNothalt(adr);
    else if (k == "f")     LokSetzeFunktion(adr, n, v != 0);
    else if (k == "press") StarteImpuls(adr, n);
    else if (k == "st")    LokSetzeStufen(adr, v);
  }
  server.send(204);
}

void WebStart()
{
  server.on("/", []() { server.send(200, "text/html; charset=utf-8", WEB_SEITE); });
  server.on("/loks", loks);
  server.on("/lok", HTTP_POST, lokSpeichern);
  server.on("/lok/del", HTTP_POST, lokLoeschen);
  server.on("/w", HTTP_GET, weichen);
  server.on("/w", HTTP_POST, weicheSpeichern);
  server.on("/s", status);
  server.on("/c", HTTP_POST, befehl);
  server.begin();
}

void WebTick()
{
  static bool mdns = false;
  if (!mdns) mdns = MDNS.begin("dcc-zentrale");
  server.handleClient();

  if (WEB_HALT_NACH_MS && millis() - letzterKontakt > WEB_HALT_NACH_MS)
  {
    for (auto& a : webLoks)
    {
      if (a) { LokSetzeSpeed(a, 0); a = 0; }          // Handy weg: diese Loks anhalten
    }
  }
}
