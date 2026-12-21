#include <esp_now.h>
#include <WiFi.h>
#include <ArduinoJson.h>

#include "Defines.h"
#include "LokTabelle.h"

// id zum checken welche daten empfangen wurden
int id = 1;

// Programmierauftrag
int progAktion = 0;
int progModus = 0;
int progLok = 0;
int progCv = 0;
int progWert = 0;
volatile bool progNeu = false;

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

  id = doc["id"];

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
    progAktion = doc["aktion"];
    progModus = doc["modus"];
    progLok = doc["lok"];
    progCv = doc["cv"];
    progWert = doc["wert"];
    progNeu = true;                                // Flag zuletzt setzen
  }
}

void SetupESPNow()
{
  WiFi.mode(WIFI_STA);

  if (esp_now_init() != ESP_OK)
  {
    return;
  }
  esp_now_register_recv_cb(OnDataRecv);
}