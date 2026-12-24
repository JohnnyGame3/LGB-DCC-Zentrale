# LGB-DCC-Zentrale

Selbst gebaute DCC-Zentrale für die Gartenbahn (LGB, Spur G) auf Basis eines ESP32-S3.
Steuerbar über Home Assistant, direkt am Handy oder mit einem Handregler per ESP-NOW.

## Inhaltsverzeichnis

- [Funktionen](#funktionen)
- [Bauteile](#bauteile)
- [Schaltplan](#schaltplan)
- [Pinbelegung](#pinbelegung)
- [Installation](#installation)
- [Einstellungen](#einstellungen)
- [Handy-Oberfläche](#handy-oberfläche)
- [Home Assistant](#home-assistant)
- [Handregler](#handregler)
- [CV-Programmierung](#cv-programmierung)
- [Funk an eigene Decoder](#funk-an-eigene-decoder)
- [MQTT-Topics](#mqtt-topics)
- [Sicherheit](#sicherheit)
- [Fehlersuche](#fehlersuche)

## Funktionen

- DCC mit 28 oder 126 Fahrstufen, F0–F68, bis zu 10 gleichzeitig aufgefrischte Loks
- Weichen und Signale: DCC-Zubehör (1–127) und vier direkte Ausgänge (129–132)
- CV-Programmierung per POM, optional Programmiergleis mit Lesen und Quittung
- Weboberfläche für das Handy, Anbindung an Home Assistant, Handregler per ESP-NOW
- Optional: Strommessung mit Abschaltung, zusätzlicher Funkweg zu eigenen Decodern

## Bauteile

| Bauteil | Zweck | Nötig? |
|---|---|---|
| ESP32-S3 DevKit | Steuerung | ja |
| BTS7960-Modul | H-Brücke für das Hauptgleis | ja |
| Netzteil 24 V und Sicherung | Versorgung | ja |
| Step-down 24 V → 5 V | Versorgung der Elektronik | ja |
| 8-fach Relaismodul (low-aktiv) | Ausgänge 129–132 | nur für direkte Weichen |
| ACS758-050B | Strommessung | optional |
| L298N, 1 Ω / 2 W, 1 kΩ, 100 nF, Sicherung 2 A | Programmiergleis | optional |

## Schaltplan

![Schaltplan der Zentrale](docs/schaltplan.svg)

> ⚠️ Der ACS758 gehört **in Reihe** in die +24-V-Leitung, niemals parallel. Beim L298N mit 24 V muss der Jumper für den 5-V-Regler abgezogen sein. Das Programmiergleis muss an beiden Schienen von der Anlage getrennt sein.

## Pinbelegung

| GPIO | Funktion |
|---|---|
| 4 / 5 | RPWM / LPWM (und IN1 / IN2 am L298N) |
| 6 / 7 | R_EN / L_EN |
| 8, 9, 10, 11 | Ausgänge 129–132 „gerade“ |
| 15, 16, 17, 18 | Ausgänge 129–132 „geschaltet“ |
| 1 | ACS758 OUT (optional) |
| 2 | Messwiderstand Programmiergleis (optional) |
| 13 | ENA am L298N (optional) |

## Installation

1. Repository klonen und in PlatformIO öffnen.
2. `include/Zugangsdaten.h` anlegen (steht in `.gitignore`):

```cpp
#define WLAN_SSID      "..."
#define WLAN_PASSWORT  "..."
#define WLAN_KANAL     1            // Kanal deines Routers
#define MQTT_HOST      "..."
#define MQTT_PORT      1883
#define MQTT_USER      "..."
#define MQTT_PASSWORT  "..."
#define AP_PASSWORT    "..."        // WLAN der Zentrale, mind. 8 Zeichen
```

3. Bauen und flashen:

```bash
pio run -t upload
```

## Einstellungen

In `include/Defines.h`:

| Schalter | Standard | Wirkung |
|---|---|---|
| `STROMSENSOR_VORHANDEN` | `false` | Strommessung, Abschaltung bei 10 A (100 ms) oder 20 A (sofort) |
| `PROGGLEIS_VORHANDEN` | `false` | Programmiergleis über L298N |
| `SERVICE_UEBER_HAUPTGLEIS` | `true` | Ohne Programmiergleis Service-Befehle über das Hauptgleis senden |
| `WEB_AP_AN` | `true` | Eigenes WLAN `DCC-Zentrale` |
| `WEB_HALT_NACH_MS` | `10000` | Halt, wenn das Handy so lange weg ist (0 = nie) |
| `FUNK_AN_DECODER` | `false` | Startwert des Funkwegs |

## Handy-Oberfläche

| Wo | Adresse |
|---|---|
| Eigenes WLAN `DCC-Zentrale` | `http://192.168.4.1` |
| Heimnetz | `http://dcc-zentrale.local` |

- **Fahren:** Geschwindigkeit, Richtung, STOP, Nothalt für alle, Funktionen
- **Loks:** anlegen, bearbeiten, löschen. Änderungen gehen auch an Home Assistant
- **Weichen:** anlegen, bearbeiten, löschen, schalten. Die Liste ist unabhängig vom Gleisplan
- Am iPhone über „Teilen → Zum Home-Bildschirm“ wie eine App nutzbar

## Home Assistant

Mit eingerichteter MQTT-Integration meldet sich die Zentrale selbst an. Die Karten für Fahrpult, Gleisplan und CVs liegen im Repository [HomeAssistant-DCC-Oberfläche](https://github.com/johnnygame3/HomeAssistant-DCC-Oberfl-che).

## Handregler

Der Handregler sendet JSON per ESP-NOW auf dem WLAN-Kanal der Zentrale.

| `id` | Bedeutung | Felder |
|---|---|---|
| 1, 2 | Lok fahren | `lok`, `speed`, `richtung`, `stufen`, `funktion`, `zustand` |
| 3, 4 | Weiche oder Signal | `weiche`, `zustand` |
| 5 | CV programmieren | `aktion`, `modus`, `lok`, `cv`, `wert` |

## CV-Programmierung

- **POM** (`modus` 0): über das Hauptgleis an die Adresse der Lok, ohne Quittung.
- **Programmiergleis** (`modus` 1): mit L298N inklusive Lesen und Bestätigung.

`aktion`: 1 = kurze Adresse, 2 = Anfahrspannung, 3 = freie CV, 4 = lange Adresse, 5 = CV lesen.

> ⚠️ Ohne aktiviertes Programmiergleis gehen Service-Befehle über das Hauptgleis. Dann darf nur **eine** Lok auf der Anlage stehen.

## Funk an eigene Decoder

Die Zentrale kann die DCC-Pakete zusätzlich per ESP-NOW senden.

1. Im Decoder `FUNK_EMPFANG = true` setzen.
2. `FUNK_KANAL` auf den Wert von `WLAN_KANAL` stellen.
3. Funk auf der Handyseite oder in Home Assistant einschalten.

Der Decoder braucht weiterhin Strom vom Gleis oder aus einem Puffer.

## MQTT-Topics

**Home Assistant → Zentrale**

| Topic | Inhalt |
|---|---|
| `dcc/lok/<adr>/speed/set`, `richtung/set`, `fan/set` | Fahren |
| `dcc/lok/<adr>/f/<n>/set` und `/press` | Funktion schalten bzw. tasten |
| `dcc/lok/<adr>/nothalt`, `dcc/nothalt_alle` | Nothalt |
| `dcc/weiche/<adr>/set` | Weiche oder Signal (`ON` / `OFF`) |
| `dcc/prog/set` | Programmierauftrag (JSON) |
| `dcc/funk/set` | Funk an Decoder |

**Zentrale → Home Assistant**

| Topic | Inhalt |
|---|---|
| `dcc/status` | `online` / `offline` |
| `dcc/lok/<adr>/speed`, `richtung`, `fan`, `f/<n>`, `zustand` | Zustand der Lok |
| `dcc/weiche/<adr>`, `dcc/weichen` | Weichenzustände |
| `dcc/prog/status` | Ergebnis der Programmierung |
| `dcc/funk` | Funk an / aus |
| `dcc/strom`, `dcc/kurzschluss` | nur mit Stromsensor |

## Sicherheit

- Handyseite und Funk haben keine Anmeldung bzw. Verschlüsselung.
- Das Standardpasswort des Zentralen-WLANs ist öffentlich. Setze ein eigenes `AP_PASSWORT`.
- Sicherung und Kabel passend zum tatsächlich genutzten Strom wählen.
- Privates Bastelprojekt, Nachbau auf eigene Gefahr. Strommessung, Programmiergleis, Handyoberfläche und Funk sind noch nicht ausgiebig an Hardware erprobt.

## Fehlersuche

| Problem | Prüfen |
|---|---|
| Keine Lok reagiert | 24 V, Sicherung, Verdrahtung der BTS7960 |
| `dcc-zentrale.local` nicht erreichbar | IP im Router nachsehen |
| Handregler wirkt nicht | gleicher WLAN-Kanal? |
| Funk wirkt nicht | `FUNK_KANAL` gleich? Funk an beiden Seiten aktiv? |
