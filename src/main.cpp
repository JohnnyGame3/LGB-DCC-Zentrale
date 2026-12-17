#include <Arduino.h>
#include <esp_now.h>
#include <WiFi.h>

#include "DCC.h"
#include "SSD1306Display.h"

void setup()
{
  // Serial.begin(115200);
  // initDisplay();

  SetupH_Bruecke();         // Pins der H-Brücke als Ausgänge
  SetupRelais();            // Relais-Pins
  BrueckeDeaktivieren();    // Brücke erstmal aus

  DccStart();               // Timer-Interrupt starten (setup() läuft auf Core 1 -> ISR auf Core 1)

  SetupESPNow();            // WiFi/ESP-NOW läuft auf Core 0

  // Task auf Core 0: verarbeitet Daten, baut Pakete, wiederholt Befehle, schaltet Relais
  xTaskCreatePinnedToCore(DccTask, "DccTask", 4096, nullptr, 1, nullptr, 0);

  BrueckeAktivieren();      // Signal liegt schon an, jetzt Brücke freigeben
}

void loop()
{
  // Nichts zu tun: Core 1 gehört dem DCC-Interrupt
  vTaskDelay(pdMS_TO_TICKS(1000));
}

