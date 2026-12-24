#ifndef GLEIS_H
#define GLEIS_H

#include <Arduino.h>

// Versorgung der beiden Gleise: Hauptgleis (BTS7960) und Programmiergleis (L298N),
// dazu die optionale Strommessung. Was angeschlossen ist, steht in Defines.h.

void GleisStart();                 // vor BrueckeAktivieren aufrufen (Brücke noch aus!)
void HauptgleisFreigeben();        // ab jetzt darf das Hauptgleis Strom bekommen
void ProgGleisEin();               // Hauptgleis aus, Programmiergleis an (nur mit L298N)
void ProgGleisAus();               // Programmiergleis aus, Hauptgleis wieder an

float HauptgleisStrom();           // Ampere (0 ohne Sensor)
bool  HauptgleisKurzschluss();     // true = wegen Überstrom abgeschaltet

#endif
