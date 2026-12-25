#ifndef LISTESENDEN_H
#define LISTESENDEN_H

#include <Arduino.h>

// Lok- und Weichenliste an die Steuereinheit (ESP-NOW).
//   Anfrage: {"id":6,"v":<Prüfsumme der gespeicherten Liste>}
//   Unverändert: ein Paket mit Typ 'U'
//   Antwort: je Eintrag ein Paket 0xDC 0xC4 <Anzahl> <Index> <Typ> <Text>
//            Typ 'L': Name;Adresse;Funktion;Nr;Funktion;Nr...   Typ 'W': Name;Adresse   Typ 'E': Liste leer
void ListeAnfrage(const uint8_t* mac, uint32_t stand);   // aus dem ESP-NOW-Empfang
void ListeTick();                        // nur aus dem Netzwerk-Task, sendet höchstens ein Paket

#endif
