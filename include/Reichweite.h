#ifndef REICHWEITE_H
#define REICHWEITE_H

#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>

// 1 = ESP-NOW mit Long Range (nur zwischen ESP32), 0 = normaler Funk.
// Muss in Zentrale, Steuereinheit und Decoder GLEICH eingestellt sein.
#define LANGE_REICHWEITE 1

// 500K ist ein guter Start. WIFI_PHY_RATE_LORA_250K reicht etwas weiter, sendet aber doppelt so lange.
#define FUNK_RATE WIFI_PHY_RATE_LORA_500K

// Nach WiFi.mode() aufrufen. 11b/g/n bleiben an, damit der Router weiter funktioniert.
inline void ReichweiteProtokoll()
{
#if LANGE_REICHWEITE
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);
#endif
}

// Nach jedem esp_now_add_peer() aufrufen: an diese Gegenstelle mit Long-Range-Rate senden
inline void ReichweiteRate(const uint8_t* mac)
{
#if LANGE_REICHWEITE
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 1, 0)
  esp_now_rate_config_t r = {};
  r.phymode = WIFI_PHY_MODE_LR;
  r.rate = FUNK_RATE;
  esp_now_set_peer_rate_config(mac, &r);
#else
  (void)mac;
  esp_wifi_config_espnow_rate(WIFI_IF_STA, FUNK_RATE);
#endif
#endif
}

#endif
