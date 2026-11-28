# Anschluss- und Schlauchsignatur ohne Hintergrundreferenz

Der Anlernmodus erwartet VGA-MJPEG. Den sichtbaren Anschluss einmal im 160 × 120 Raster markieren, möglichst bevor der Ballon die Kupplung verdeckt. Der ESP32-P4 lernt relative Kontrastmuster aus dem benachbarten Schlauch- und Kupplungsbereich. Der Datensatz enthält Kontrastproben und einen optionalen Suchhinweis aus der Anlernposition. Für die Erkennung dienen ausschließlich aktuelle Bilder. Ältere Signaturen ohne Suchhinweis lassen sich weiterhin laden.

```sh
curl -X POST 'http://<p4-adresse>/api/balloon/reference?camera=0&x=59&y=74'
curl 'http://<p4-adresse>/api/balloon'
```

- Bei `nozzle_state=found` zeigen `nozzle_x` und `nozzle_y` die geschätzte Anschlussposition. Die Bestätigung benötigt zwei aufeinanderfolgende kompatible Bilder. Fehlende, mehrdeutige und veraltete Frames liefern keine Bestätigung.
- Der P4 sucht beim Start im Bild und lässt mehrdeutige Treffer offen. Bei fehlendem Treffer kann er die Umgebung der früheren Anlernposition genauer prüfen. Im Betrieb beschleunigt der zuletzt gesehene Punkt die Suche. Jeder Positionsbefund erfordert weiterhin aktuelle Merkmale. Stärkere Perspektivwechsel sowie Fremdobjekte direkt im angelernten Schlauch- und Kupplungsbereich bleiben zu prüfen.
- `nozzle_only` bedeutet, dass der Anschluss sichtbar ist und die aktuelle Ballonkontur unbestimmt bleibt. `candidate` meldet eine Konturschätzung. `anchored_present` setzt den sichtbaren Anschluss und eine in seiner Nähe liegende Ballonkontur voraus. Der Befund benötigt mindestens drei frische, zusammenpassende Bilder über mindestens 120 ms oberhalb der optischen Mindestgröße. Ein bereits gefüllter Ballon kann nach einem Neustart oder nach erneuter Sichtbarkeit sofort in diese Prüfung eingehen. Für die Kontur können ausreichend viele sichtbare Abschnitte genügen, auch bei Teilverdeckung.
- Die Startschwelle beträgt 36 Einheiten im 160 × 120 Raster bei Anlernmaßstab. `fill_diameter_grid` ist der geschätzte, auf den Maßstab der Anschlussmerkmale normalisierte Bilddurchmesser. `fill_threshold_grid` enthält die Schwelle. Dabei handelt es sich um einen Diagnosewert auf Grundlage der Bildgröße. Druck, Volumen, mechanische Verbindung und Abschaltfreigabe liegen außerhalb dieser Messung.
- Wenn der Anschluss verdeckt oder die verbleibende Kontur mehrdeutig ist, gilt der Befund als ungültig. Nach der Unterbrechung genügen wieder frische Bilder oberhalb der Schwelle. Die Lageprüfung ist für die vorhandenen Blickwinkel ausgelegt. Starke Änderungen von Kameraneigung und Perspektive müssen separat geprüft werden.
- Das API-Format mit beiden Bettwerten bleibt für den vorhandenen manuellen Ballon-Replay mit fester Referenz verfügbar.
- Speicherung, Kaltstart und USB-Wiederanschluss sind im [browserunabhängigen Betrieb](P4_HEADLESS_DIAGNOSTICS.md) beschrieben. Die Werte dienen der Diagnose.

## Hosttests

In `firmware/p4` ausführen.

```sh
mod=components/lina_balloon_presence
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" tests/test_nozzle_tracker.cpp -o /tmp/test_nozzle
/tmp/test_nozzle
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" "$mod/balloon_presence.cpp" tests/test_balloon_fill.cpp -o /tmp/test_balloon_fill
/tmp/test_balloon_fill
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" "$mod/balloon_presence.cpp" tools/replay_balloon_presence.cpp -o /tmp/replay_presence
```

Beim Replay `0 0 --nozzle` nach den Anschlusskoordinaten angeben. Die Zusatzspalten zeigen Anschlussbefund, Position und optischen Durchmesser. Die Tests mit Teilverdeckung verwenden synthetische Verdeckung. Echte Aufnahmen mit einer Hand am Anschluss und eine unabhängige Prüfung anderer Kameraperspektiven stehen aus.


## Replay mit optischer Mindestgröße

| Aufnahme | Bestätigte Bilder bei Originalzeitstempeln | Erste Bestätigung ab Clipbeginn | Bestätigte Bilder bei 15 fps |
|---|---:|---:|---:|
| 15:03:42, loser Ballon | 0 / 1.044 | — | 0 / 699 |
| 15:31:31, Füllen am Anschluss | 202 / 613 | 17,076 s | 137 / 410 |
| 15:49:43, Füllen am Anschluss | 445 / 625 | 8,590 s | 302 / 424 |

Die Nenner umfassen das gesamte Replay nach dem Referenzbild, einschließlich der Zeit vor dem Füllen. Die Clips dienten auch zur Entwicklung der Regel. Die Werte sind ein Host-Replay mit dekodierten Bildern. Seitliche Perspektiven, Handverdeckung und noch unbekannte Ballons bleiben Geräteprüffälle.


### Bereits gefüllter Ballon nach simuliertem Neustart

Das zusätzliche Replay lernt vom frühen Bild und startet mit einer frisch geladenen Signatur erst im ausgewählten Abschnitt. In beiden Füllclips ab 20 s gab es 42 von 45 Bestätigungen, jeweils ab dem vierten Bild. Drei Abschnitte aus dem Negativclip ab 30,8 s, 36 s und 43,1 s ergaben jeweils 0 von 45 Bestätigungen. Die folgende Beispielwiedergabe verwendet 70 ms pro Bild als simulierten Takt. Sie misst keine Geräte- oder Kamera-Latenz.

```sh
clip=LINA_P4_2026-11-03_15-49-43_640x480.webm
ffmpeg -v error -ss 0.4 -i "$clip" -frames:v 1 -pix_fmt bgr24 -f rawvideo /tmp/lina-teach.bgr
awk 'BEGIN {for(i=1;i<=45;i++) printf "%.3f\n",i*0.07}' > /tmp/lina-cold.pts
ffmpeg -v error -ss 20 -i "$clip" -frames:v 45 -pix_fmt bgr24 -f rawvideo - |
  /tmp/replay_presence /tmp/lina-cold.pts 42 58 0 0 --nozzle /tmp/lina-teach.bgr
```
