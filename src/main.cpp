#include <Arduino.h>
#include <esp_now.h>
#include <WiFi.h>

#include "DCC.h"
#include "MqttHA.h"
#include "SSD1306Display.h"

void setup()
{
  SetupH_Bruecke();         // Pins der H-Brücke als Ausgänge
  SetupRelais();            // Relais-Pins
  BrueckeDeaktivieren();    // Brücke erstmal aus

  LokTabelleInit();         // Lok-Tabelle, Mutex, Weichen-Queue

  DccStart();               // Timer-Interrupt starten (setup() läuft auf Core 1 -> ISR auf Core 1)

  SetupESPNow();            // ESP-NOW (Handregler)

  // Task auf Core 0: sendet Befehle, Refresh, Weichen, Relais, Programmierung
  xTaskCreatePinnedToCore(DccTask, "DccTask", 4096, nullptr, 1, nullptr, 0);

  StarteMqtt();             // WLAN + MQTT + Home Assistant (eigener Task auf Core 0)

  BrueckeAktivieren();      // Signal liegt schon an, jetzt Brücke freigeben
}

void loop()
{
  vTaskDelay(pdMS_TO_TICKS(1000));   // Core 1 gehört dem DCC-Interrupt
}

