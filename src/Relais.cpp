#include "Relais.h"
#include "Defines.h"

// Eigener Task: die Impulse bleiben dadurch exakt RelaiAnZeit lang, egal wie viel der DccTask gerade zu senden hat.
// Pro Ausgang läuft ein eigener Timer, mehrere Weichen/Signale können gleichzeitig schalten.
// Die Spulen sind low-aktiv (LOW = Relais an).

struct RelaisBefehl { uint8_t index; bool gerade; };

static QueueHandle_t relaisQueue = nullptr;
static uint32_t relaisEnde[ANZ_RELAIS];
static bool     relaisLaeuft[ANZ_RELAIS];

static void ausgangAus(int i)
{
  digitalWrite(geradePins[i], HIGH);
  digitalWrite(geschaltenPins[i], HIGH);
  relaisLaeuft[i] = false;
}

static void relaisTask(void*)
{
  for (;;)
  {
    uint32_t jetzt = millis();

    for (int i = 0; i < ANZ_RELAIS; i++)                   // abgelaufene Impulse beenden
    {
      if (relaisLaeuft[i] && (int32_t)(jetzt - relaisEnde[i]) >= 0) ausgangAus(i);
    }

    RelaisBefehl b;
    while (xQueueReceive(relaisQueue, &b, 0) == pdTRUE)    // neue Befehle starten
    {
      ausgangAus(b.index);                                 // Gegenspule sicher aus, nie beide gleichzeitig
      digitalWrite(b.gerade ? geradePins[b.index] : geschaltenPins[b.index], LOW);
      relaisLaeuft[b.index] = true;
      relaisEnde[b.index] = millis() + RelaiAnZeit;
    }

    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void SetupRelais()
{
  for (int i = 0; i < ANZ_RELAIS; i++)
  {
    pinMode(geradePins[i], OUTPUT);
    pinMode(geschaltenPins[i], OUTPUT);
    digitalWrite(geradePins[i], HIGH);
    digitalWrite(geschaltenPins[i], HIGH);
    relaisLaeuft[i] = false;
    relaisEnde[i] = 0;
  }
  relaisQueue = xQueueCreate(8, sizeof(RelaisBefehl));
  xTaskCreatePinnedToCore(relaisTask, "Relais", 2048, nullptr, 2, nullptr, 0);
}

bool RelaisEinreihen(int adr, bool gerade)
{
  if (adr < RELAIS_ADR_MIN || adr > RELAIS_ADR_MAX || !relaisQueue) return false;
  RelaisBefehl b = { (uint8_t)(adr - RELAIS_ADR_MIN), gerade };
  return xQueueSend(relaisQueue, &b, 0) == pdTRUE;
}