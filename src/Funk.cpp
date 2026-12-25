#include <esp_now.h>
#include <Preferences.h>
#include "Funk.h"
#include "Defines.h"
#include "Reichweite.h"

static const uint8_t ALLE[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static volatile bool an = FUNK_AN_DECODER;
static Preferences speicher;

void FunkStart()
{
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, ALLE, 6);
  p.channel = 0;                 // aktueller WLAN-Kanal
  p.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&p);
  ReichweiteRate(ALLE);

  speicher.begin("funk", false);
  an = speicher.getBool("an", FUNK_AN_DECODER);
}

void FunkSetze(bool neu)
{
  an = neu;
  speicher.putBool("an", neu);
}

bool FunkAn() { return an; }

void FunkSende(const byte* paket, int laenge, uint8_t wdh)
{
  if (!an || laenge < 3 || laenge > 8) return;
#if LANGE_REICHWEITE
  // Long Range sendet langsam: Wiederholungen höchstens alle 20 ms, neue Befehle immer
  static uint32_t zuletzt = 0;
  if (wdh <= 1 && millis() - zuletzt < 20) return;
  zuletzt = millis();
#endif
  uint8_t m[11] = {0xDC, 0xC1, (uint8_t)laenge};
  memcpy(m + 3, paket, laenge);
  esp_now_send(ALLE, m, laenge + 3);
  if (wdh > 1) esp_now_send(ALLE, m, laenge + 3);      // neue Befehle doppelt, Broadcast hat keine Quittung
}
