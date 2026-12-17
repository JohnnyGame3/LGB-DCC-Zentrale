#ifndef ESPNOWEMPFANGEN_H
#define ESPNOWEMPFANGEN_H

#include <Arduino.h>
#include <esp_now.h>

#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len);
#else
void OnDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len);
#endif

void SetupESPNow();

#endif  // ESPNOWEMPFANGEN_H
