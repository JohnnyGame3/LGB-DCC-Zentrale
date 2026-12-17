#include <esp_now.h>
#include <WiFi.h>
#include <ArduinoJson.h>

#include "Defines.h"   // damit Deklarationen und Definitionen zusammenpassen

// id zum checken welche daten empfangen wurden
int id = 1;

// Daten für Lok 1
int lok1 = 0;
int speed1 = 0;
int stufen1 = 28;               // 28 oder 126 Fahrstufen
int funktion1 = 0;
bool zustandLok1 = false;
bool richtung1 = true;

// Daten für Lok 2
int lok2 = 0;
int speed2 = 0;
int stufen2 = 28;
int funktion2 = 0;
bool zustandLok2 = false;
bool richtung2 = true;

// Daten für Weichen
int weiche = 0;
int funktion3 = 0;
bool zustandWeiche = false;

// Flags um zu checken ob neue Daten erhalten wurden
volatile bool lok1Neu = false;
volatile bool lok2Neu = false;
volatile bool weicheNeu = false;

// Daten für Relais
int weicheRelais = 128;
bool zustandRalais = false;
volatile bool relaisNeu = false;

// Funktionsstatus für zwei Loks
bool lok1Funktionen[13] = {false};
bool lok2Funktionen[13] = {false};
int aktuelleLok1 = -1;
int aktuelleLok2 = -1;

// ESP-NOW erlaubt max. 250 Byte pro Nachricht. Ein Byte mehr für die abschließende 0.
#define ESPNOW_MAX_LEN 250

typedef struct struct_message
{
  char jsonData[ESPNOW_MAX_LEN + 1];
} struct_message;

struct_message receivedData;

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

  memcpy(receivedData.jsonData, data, len);
  receivedData.jsonData[len] = '\0';           // sonst liest der Parser alte Reste mit

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, receivedData.jsonData);
  if (error) return;

  id = doc["id"];

  if (id == 1)
  {
    int neueLok = doc["lok"];

    // Falls sich die Lokadresse geändert hat, Funktions-Array zurücksetzen
    if (neueLok != aktuelleLok1)
    {
      memset(lok1Funktionen, false, sizeof(lok1Funktionen));
      aktuelleLok1 = neueLok;
    }

    funktion1 = doc["funktion"];
    zustandLok1 = doc["zustand"];
    richtung1 = doc["richtung"];
    stufen1 = pruefeStufen(doc["stufen"] | 28);   // fehlt "stufen" -> 28
    speed1 = doc["speed"];
    lok1 = neueLok;

    if (funktion1 >= 0 && funktion1 < 13)
    {
      lok1Funktionen[funktion1] = zustandLok1;
    }

    lok1Neu = true;                                // Flag zuletzt setzen
  }
  else if (id == 2)
  {
    int neueLok = doc["lok"];

    if (neueLok != aktuelleLok2)
    {
      memset(lok2Funktionen, false, sizeof(lok2Funktionen));
      aktuelleLok2 = neueLok;
    }

    funktion2 = doc["funktion"];
    zustandLok2 = doc["zustand"];
    richtung2 = doc["richtung"];
    stufen2 = pruefeStufen(doc["stufen"] | 28);
    speed2 = doc["speed"];
    lok2 = neueLok;

    if (funktion2 >= 0 && funktion2 < 13)
    {
      lok2Funktionen[funktion2] = zustandLok2;
    }

    lok2Neu = true;
  }

  if (id == 3 || id == 4) // 3 und 4 sind kombiniert
  {
    int tempWeichenAdresse = doc["weiche"];
    if (tempWeichenAdresse <= 127)
    {
      weiche = tempWeichenAdresse;
      zustandWeiche = doc["zustand"];

      weicheNeu = true;
    }
    if (tempWeichenAdresse <= 133)
    {
      weicheRelais = tempWeichenAdresse;
      zustandRalais = doc["zustand"];

      relaisNeu = true;
    }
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
