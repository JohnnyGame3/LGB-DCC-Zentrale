#include <esp_now.h>
#include <WiFi.h>
#include <ArduinoJson.h>

#include "Zugangsdaten.h"
#include "Defines.h"
#include "Funk.h"
#include "LokTabelle.h"
#include "DCCProgrammierung.h"
#include "ListeSenden.h"
#include "Reichweite.h"


// ESP-NOW erlaubt max. 250 Byte pro Nachricht. Ein Byte mehr für die abschließende 0.
#define ESPNOW_MAX_LEN 250
static char jsonPuffer[ESPNOW_MAX_LEN + 1];

// Callback für das Empfangen von Daten
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len)   // Core 3.x
#else
void OnDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len)           // Core 2.x
#endif
{
  if (len <= 0 || len > ESPNOW_MAX_LEN) return;
  if (len >= 7 && data[0] == 0xDC && data[1] == 0xC3)      // CV-Antwort eines Decoders
  {
    ProgFunkAntwort(data, len);
    return;
  }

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
    int stufen = normStufen(doc["stufen"] | 28);    // 14, 28 oder 126; fehlt "stufen" -> 28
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

    if (adr >= RELAIS_ADR_MIN && adr <= RELAIS_ADR_MAX)        // direkt an der Zentrale
    {
      WeicheEinreihen(adr, !zustand);              // wie bisher: false = gerade-Spule
    }
    else if (!doc["begriff"].isNull())             // optional: Signalbegriff 0-255
    {
      SignalEinreihen(adr, doc["begriff"]);
    }
    else                                           // DCC-Zubehördecoder
    {
      WeicheEinreihen(adr, zustand);
    }
  }

  if (id == 6)                                     // Steuereinheit will die Lok- und Weichenliste
  {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ListeAnfrage(info->src_addr, doc["v"] | 0U);
#else
    ListeAnfrage(mac_addr, doc["v"] | 0U);
#endif
  }

  if (id == 7)                                     // Nothalt vom Handregler
  {
    LokNothaltAlle();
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

  ReichweiteProtokoll();

  if (esp_now_init() != ESP_OK)
  {
    return;
  }
  esp_now_register_recv_cb(OnDataRecv);
  FunkStart();
}