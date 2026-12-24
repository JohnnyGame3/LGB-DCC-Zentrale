#ifndef FUNK_H
#define FUNK_H

#include <Arduino.h>

// Zusätzlicher Funkweg zu eigenen Decodern: dieselben DCC-Pakete wie auf dem Gleis, per ESP-NOW-Broadcast.
// Nachricht: 0xDC 0xC1 <Länge> <DCC-Bytes inkl. Prüfbyte>
void FunkStart();                                        // nach esp_now_init()
void FunkSetze(bool an);                                 // wird im Flash gemerkt
bool FunkAn();
void FunkSende(const byte* paket, int laenge, uint8_t wdh);

#endif
