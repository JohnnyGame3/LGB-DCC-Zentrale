#include "Gleis.h"
#include "DCC.h"
#include "Defines.h"

static portMUX_TYPE gleisMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool freigegeben = false;
static volatile bool progBetrieb = false;
static volatile bool kurzschluss = false;
static volatile float strom = 0;
static float nullpunktMv = 1650;

// Einzige Stelle, die das Hauptgleis ein- oder ausschaltet
static void hauptgleisStellen()
{
  portENTER_CRITICAL(&gleisMux);
  if (freigegeben && !progBetrieb && !kurzschluss) BrueckeAktivieren();
  else                                             BrueckeDeaktivieren();
  portEXIT_CRITICAL(&gleisMux);
}

static float leseSensorMv()
{
  uint32_t summe = 0;
  for (int i = 0; i < 4; i++) summe += analogReadMilliVolts(STROM_PIN);
  return summe / 4.0f;
}

static void stromTask(void*)
{
  uint32_t ueberSeit = 0, abgeschaltetUm = 0;
  for (;;)
  {
    float a = fabsf(leseSensorMv() - nullpunktMv) / STROM_MV_PRO_A;
    strom = strom * 0.9f + a * 0.1f;                 // geglättet für die Anzeige
    uint32_t jetzt = millis();

    if (kurzschluss)
    {
      if (jetzt - abgeschaltetUm >= STROM_PAUSE_MS) { kurzschluss = false; hauptgleisStellen(); }
    }
    else
    {
      if (a < STROM_GRENZE_A) ueberSeit = 0;
      else if (ueberSeit == 0) ueberSeit = jetzt;

      if (a >= STROM_SOFORT_A || (ueberSeit && jetzt - ueberSeit >= STROM_GRENZE_MS))
      {
        kurzschluss = true;
        abgeschaltetUm = jetzt;
        ueberSeit = 0;
        hauptgleisStellen();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

void GleisStart()
{
  pinMode(PROG_ENA_PIN, OUTPUT);
  digitalWrite(PROG_ENA_PIN, LOW);

  if (PROGGLEIS_VORHANDEN) analogSetPinAttenuation(PROG_SENSE_PIN, ADC_0db);   // kleine Spannungen

  if (STROMSENSOR_VORHANDEN)
  {
    delay(50);
    float summe = 0;                                  // Nullpunkt messen, Gleis ist noch stromlos
    for (int i = 0; i < 100; i++) summe += leseSensorMv();
    nullpunktMv = summe / 100.0f;
    xTaskCreatePinnedToCore(stromTask, "Strom", 3072, nullptr, 2, nullptr, 0);
  }
}

void HauptgleisFreigeben() { freigegeben = true; hauptgleisStellen(); }

void ProgGleisEin()
{
  if (!PROGGLEIS_VORHANDEN) return;
  progBetrieb = true;
  hauptgleisStellen();                                // erst Hauptgleis aus ...
  digitalWrite(PROG_ENA_PIN, HIGH);                   // ... dann Programmiergleis an
}

void ProgGleisAus()
{
  digitalWrite(PROG_ENA_PIN, LOW);
  progBetrieb = false;
  hauptgleisStellen();
}

float HauptgleisStrom()      { return STROMSENSOR_VORHANDEN ? strom : 0; }
bool  HauptgleisKurzschluss() { return kurzschluss; }
