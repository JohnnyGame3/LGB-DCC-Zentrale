#include <Arduino.h>
#include <esp_now.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "ListeSenden.h"
#include "MqttHA.h"
#include "Reichweite.h"

static uint8_t ziel[6];
static volatile bool angefragt = false;

void ListeAnfrage(const uint8_t* mac)
{
  memcpy(ziel, mac, 6);
  angefragt = true;
}

static const size_t MAX_ZEILE = 245;       // passt mit 5 Byte Kopf in eine ESP-NOW-Nachricht

// ';' und Zeilenumbruch trennen und dürfen deshalb nicht in Namen stehen
static String feld(const char* s)
{
  String t = s;
  t.replace(';', ',');
  t.replace('\n', ' ');
  return t;
}

// Alle Einträge als Text, je Zeile <Typ><Felder>. Genau diesen Text speichert auch die Steuereinheit.
static String baueListe(int& anzahl)
{
  String liste;
  anzahl = 0;
  for (int l = 0; l < LokKonfigAnzahl(); l++)
  {
    const LokKonfig& k = LokKonfigHole(l);
    String zeile = "L" + feld(k.name) + ";" + k.adr;
    for (int i = 0; i < k.nF; i++)
    {
      String teil = ";" + feld(k.f[i].name) + ";" + k.f[i].nr;
      if (zeile.length() + teil.length() > MAX_ZEILE) break;
      zeile += teil;
    }
    liste += zeile + "\n";
    anzahl++;
  }

  JsonDocument d;
  File f = LittleFS.open("/weichen.json", "r");
  if (!f || deserializeJson(d, f)) d.to<JsonArray>();
  if (f) f.close();
  for (JsonObject o : d.as<JsonArray>())
  {
    int adr = o["a"] | 0;
    String name = feld(o["n"] | "");
    if (!name.length()) name = String("Weiche ") + adr;
    liste += "W" + name + ";" + adr + "\n";
    anzahl++;
  }
  return liste;
}

// Prüfsumme (FNV-1a) über die Liste, gleich wie in der Steuereinheit
static uint32_t pruefsumme(const String& s)
{
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < s.length(); i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
  return h;
}

static uint8_t ziel[6];
static volatile bool angefragt = false;
static volatile uint32_t bekannt = 0;      // Stand, den die Steuereinheit schon hat

void ListeAnfrage(const uint8_t* mac, uint32_t stand)
{
  memcpy(ziel, mac, 6);
  bekannt = stand;
  angefragt = true;
}

static void sende(int anzahl, int index, char typ, const char* text, size_t laenge)
{
  uint8_t m[250] = {0xDC, 0xC4, (uint8_t)anzahl, (uint8_t)index, (uint8_t)typ};
  if (laenge) memcpy(m + 5, text, laenge);
  esp_now_send(ziel, m, 5 + laenge);
}

void ListeTick()
{
  static String liste;
  static int anzahl = 0, index = 0;
  static size_t pos = 0;
  static uint32_t zuletzt = 0;

  if (angefragt)                                   // neue Anfrage: von vorn
  {
    angefragt = false;
    if (!esp_now_is_peer_exist(ziel))
    {
      esp_now_peer_info_t p = {};
      memcpy(p.peer_addr, ziel, 6);
      p.channel = 0;
      p.ifidx = WIFI_IF_STA;
      esp_now_add_peer(&p);
      ReichweiteRate(ziel);
    }
    liste = baueListe(anzahl);
    index = 0;
    pos = 0;
    if (pruefsumme(liste) == bekannt) { sende(0, 0, 'U', nullptr, 0); index = anzahl = 0; return; }   // unverändert
    if (anzahl == 0) { sende(0, 0, 'E', nullptr, 0); return; }
  }
  if (index >= anzahl || millis() - zuletzt < 8) return;
  zuletzt = millis();

  int ende = liste.indexOf('\n', pos);
  if (ende < 0) { index = anzahl; return; }
  sende(anzahl, index, liste[pos], liste.c_str() + pos + 1, ende - pos - 1);
  pos = ende + 1;
  index++;
}
