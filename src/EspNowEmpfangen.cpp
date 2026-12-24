#include <esp_now.h>
#include <WiFi.h>
#include <ArduinoJson.h>

#include "Zugangsdaten.h"
#include "Defines.h"
#include "Funk.h"
#include "LokTabelle.h"
#include "DCCProgrammierung.h"


// ESP-NOW erlaubt max. 250 Byte pro Nachricht. Ein Byte mehr für die abschließende 0.
#define ESPNOW_MAX_LEN 250
static char jsonPuffer[ESPNOW_MAX_LEN + 1];

// Stufen auf erlaubte Werte begrenzen: alles ab 126 -> 126, sonst 28
static int pruefeStufen(int s)
{
  return (s >= 126) ? 126 : 28;
}

// Callback für das Empfangen von Daten
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len)   // Core 3.x
#else
void OnDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len)           // Core 2.x
#endif
{
  if (len <= 0 || len > ESPNOW_MAX_LEN) return;

  memcpy(jsonPuffer, data, len);
  jsonPuffer[len] = '\0';

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, jsonPuffer);
  if (error) return;

  int id = doc["id"];

  if (id == 1 || id == 2)                          // Lok-Befehl vom Handregler
  {
    int lok = doc["lok"];
    int speed = doc["speed"];
    bool richtung = doc["richtung"];
    int stufen = pruefeStufen(doc["stufen"] | 28);  // fehlt "stufen" -> 28
    int funktion = doc["funktion"];
    bool zustand = doc["zustand"];

    LokSetzeGeschwindigkeit(lok, speed, richtung, stufen);
    if (funktion >= 0 && funktion < ANZAHL_FUNKTIONEN)
    {
      LokSetzeFunktion(lok, funktion, zustand);
    }
  }

  if (id == 3 || id == 4)                          // Weichen und Signale (3 und 4 sind kombiniert)
  {
    int adr = doc["weiche"];
    bool zustand = doc["zustand"];

    if (adr <= 127)                                // DCC-Zubehördecoder
    {
      WeicheEinreihen(adr, zustand);
    }
    else if (adr >= RELAIS_ADR_MIN && adr <= RELAIS_ADR_MAX)   // direkt an der Zentrale
    {
      WeicheEinreihen(adr, !zustand);              // wie bisher: false = gerade-Spule
    }
  }

  if (id == 5)                                     // Programmierauftrag
  {
    ProgAuftrag a = { 0, doc["aktion"], doc["modus"], doc["lok"], doc["cv"], doc["wert"] };
    ProgEinreihen(a);
  }
}

void SetupESPNow()
{
  WiFi.mode(WEB_AP_AN ? WIFI_AP_STA : WIFI_STA);
  if (WEB_AP_AN) WiFi.softAP(AP_NAME, AP_PASSWORT, WLAN_KANAL);   // gleicher Kanal wie ESP-NOW und Router

  if (esp_now_init() != ESP_OK)
  {
    return;
  }
  esp_now_register_recv_cb(OnDataRecv);
  FunkStart();
}