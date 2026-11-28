# P4-Diagnose für Ballonpräsenz

Der neue Kern verarbeitet BGR-Bilder auf dem ESP32-P4. Er nutzt den vorhandenen 640 × 480 MJPEG-Stream. Die JPEG-Dekodierung und Bildauswertung laufen in einem separaten P4-Task. Erst das Aufnehmen einer Referenz legt die dafür benötigten Puffer an. WLAN, SDIO-Parameter, Partitionen und die Darstellung des Webstreams bleiben auf dem geprüften V01-Stand.

Die Aufnahme vor dem Füllen dient als Referenz. Markiert werden Anschluss und Bettkante. Nach Korrektur einer globalen Belichtungsverschiebung sucht der Kern oberhalb des Betts nach einer ausreichend großen helleren zusammenhängenden Fläche mit Kontakt zur Anschlusszone im Bild. Mehrere passende Komponenten bleiben unbestätigt. Derselbe Befund muss in mindestens drei geordneten Frames über mindestens 120 ms bestehen. Diese Parameter wurden für die Diagnose der vorliegenden Aufnahmen gewählt.

## Benutzung am Prüfaufbau

Im vorhandenen Webstream eine Kamera mit MJPEG und 640 × 480 öffnen. Den Stream während der Messung geöffnet lassen. Die Beispielwerte hier stammen aus der unten genannten Aufnahme und müssen für die aktuelle Kameraposition abgelesen werden. Die Koordinaten beziehen sich auf das 160 × 120 Raster. Der volle 640 × 480 Bildpunktwert wird dazu durch vier geteilt.

```sh
curl -X POST 'http://<p4-adresse>/api/balloon/reference?camera=0&x=42&y=58&bed_left=72&bed_right=58'
curl 'http://<p4-adresse>/api/balloon'
```

`reference_pending` bedeutet, dass das nächste gültige Bild als Referenz aussteht. `reference_ready` bestätigt die Übernahme. Eine Störung liefert einen ungültigen oder veralteten Befund. Nach einem Stream-Neustart oder geänderter Kamera- oder Bettposition die Referenz neu setzen. Die API meldet Zeit seit Empfang und Bildbereich im Raster. Sie steuert keine Aktoren.

## Messung mit den drei vorhandenen Aufnahmen

Der Vergleich verwendete dieselben dekodierten WebM-Bilder mit ihren aufgezeichneten Zeitstempeln. Pro Aufnahme wurde das erste Bild ab 0,4 s als Referenz genommen. Die Markierungen wurden aus der Bildansicht abgelesen. Als gezählt gilt nur der bestätigte Zustand; Vorstufen blieben außerhalb der Zählung.

| Aufnahme | Bildabschnitt | 0.14.38 | Neuer P4-Kern |
|---|---|---:|---:|
| 15:03:42 | Vor dem Auftauchen des losen Ballons | 115 / 509 | 0 / 509 |
| 15:03:42 | Loser Ballon im Bild | 5 / 372 | 0 / 372 |
| 15:31:31 | Vor dem Füllen | 120 / 190 | 0 / 190 |
| 15:31:31 | Ballon am Anschluss | 68 / 392 | 392 / 392 |
| 15:49:43 | Vor dem Füllen | 0 / 120 | 0 / 120 |
| 15:49:43 | Ballon am Anschluss | 102 / 466 | 466 / 466 |

Mit einer auf 15 fps begrenzten Auswahl derselben Bilder bestätigte der neue Kern 264 / 264 und 316 / 316 Bilder mit Ballon am Anschluss. In den entsprechenden Abschnitten ohne Füllballon oder mit losem Ballon gab es keine Bestätigung. Die Ergebnisse beschreiben diese Entwicklungsaufnahmen. Die Erkennung dunkler Ballons, Veränderungen der Perspektive und ein loser Ballon mit direkter Überdeckung der Anschlusszone brauchen unabhängige Aufnahmen. Ein Kontakt im Bild liefert keinen Nachweis einer physischen Verbindung.

| Aufnahme | Anschluss x/y | Bettkante y links/rechts |
|---|---:|---:|
| 15:03:42 | 60 / 70 | 103 / 93 |
| 15:31:31 | 59 / 74 | 108 / 95 |
| 15:49:43 | 42 / 58 | 72 / 58 |

## Hostprüfung

Die Tests und der Replay lassen sich in `firmware/p4` ohne ESP-IDF ausführen.

```sh
mod=components/lina_balloon_presence
c++ -O2 -std=c++17 -Wall -Wextra -Werror -I "$mod/include" "$mod/balloon_presence.cpp" "$mod/nozzle_tracker.cpp" tests/test_balloon_presence.cpp -o /tmp/test_presence
/tmp/test_presence
c++ -O2 -std=c++17 -Wall -Wextra -Werror -I "$mod/include" "$mod/balloon_presence.cpp" "$mod/nozzle_tracker.cpp" tools/replay_balloon_presence.cpp -o /tmp/replay_presence
clip=LINA_P4_2026-11-03_15-49-43_640x480.webm
ffprobe -v error -select_streams v:0 -show_frames -show_entries frame=best_effort_timestamp_time -of csv=p=0 "$clip" > /tmp/presence.pts
ffmpeg -v error -i "$clip" -map 0:v:0 -fps_mode passthrough -pix_fmt bgr24 -f rawvideo - | /tmp/replay_presence /tmp/presence.pts 42 58 72 58
```

Die Hosttests liefen mit AddressSanitizer und UndefinedBehaviorSanitizer. In einer Simulation mit nachgebildeter Kameratrennung während der Dekodierung verwarf der Diagnose-Task das ausstehende Ergebnis. Auch beschädigte JPEGs und veraltete Befunde lieferten keine Bestätigung.

Der lokale ESP32-P4-Build mit ESP-IDF v6.1 lief ohne Warnungen durch. Das Anwendungsimage passt in die vorhandene Factory-Partition. SDK-Konfiguration und Abhängigkeiten stimmten mit dem geprüften V01-Stand überein. Messungen am C170-Stream mit laufender Diagnose stehen noch aus.
