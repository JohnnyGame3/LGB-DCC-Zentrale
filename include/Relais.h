#ifndef RELAIS_H
#define RELAIS_H

#include <Arduino.h>

// Die vier direkt an der Zentrale angeschlossenen Weichen/Signale haben die Adressen
// RELAIS_ADR_MIN bis RELAIS_ADR_MAX (129-132, siehe Defines.h).
// Jeder Ausgang hat zwei Spulen (gerade / geschaltet) und wird nur kurz bestromt (RelaiAnZeit).

void SetupRelais();                              // Pins, Warteschlange und Relais-Task starten
bool RelaisEinreihen(int adr, bool gerade);      // thread-sicher, kehrt sofort zurück. gerade = true: "gerade"-Spule

#endif