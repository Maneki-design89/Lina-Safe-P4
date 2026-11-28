# Anschluss- und Schlauchsignatur ohne Hintergrundreferenz

Der Anlernmodus erwartet VGA-MJPEG. Den sichtbaren Anschluss einmal im 160 × 120 Raster markieren, möglichst bevor der Ballon die Kupplung verdeckt. Der ESP32-P4 lernt relative Kontrastmuster aus dem benachbarten Schlauch- und Kupplungsbereich. Er speichert dafür keine Bildpixel, keine Bettkante und keine Bildposition.

```sh
curl -X POST 'http://<p4-adresse>/api/balloon/reference?camera=0&x=59&y=74'
curl 'http://<p4-adresse>/api/balloon'
```

- Bei `nozzle_state=found` zeigen `nozzle_x` und `nozzle_y` die geschätzte Anschlussposition. Die Bestätigung benötigt zwei aufeinanderfolgende kompatible Bilder. Fehlende, mehrdeutige und veraltete Frames liefern keine Bestätigung.
- Bei Verlust der Position durchsucht der P4 das aktuelle Bild erneut und berücksichtigt mehrere Größen und Orientierungen. Der zuletzt gesehene Punkt kann die Suche beschleunigen. Ein Positionshinweis gilt erst nach erneutem optischem Treffer. Stärkere Perspektivwechsel sowie Fremdobjekte direkt im angelernten Schlauch- und Kupplungsbereich bleiben zu prüfen.
- `nozzle_only` bedeutet, dass der Anschluss sichtbar ist und die aktuelle Ballonkontur unbestimmt bleibt. `candidate` meldet eine Konturschätzung. `anchored_present` setzt einen bestätigten Anschluss, ein über mehrere Bilder beobachtetes Wachstum am Anschluss und mindestens drei frische Bilder über mindestens 120 ms oberhalb der optischen Mindestgröße voraus. Eine bereits große Kontur beim Einschalten oder nach einem verlorenen Track genügt nicht.
- Die Startschwelle beträgt 36 Einheiten im 160 × 120 Raster bei Anlernmaßstab. `fill_diameter_grid` ist der geschätzte, auf den Maßstab der Anschlussmerkmale normalisierte Bilddurchmesser. `fill_threshold_grid` enthält die Schwelle. Dabei handelt es sich um einen Diagnosewert auf Grundlage der Bildgröße. Druck, Volumen, mechanische Verbindung und Abschaltfreigabe liegen außerhalb dieser Messung.
- Während einer kurzen Sichtunterbrechung ist der Befund ungültig. Ein bereits bestätigter Verlauf kann für höchstens eine Sekunde als Suchhilfe erhalten bleiben. Für eine weitere Bestätigung sind aktuelle Bilder mit wieder sichtbarem Anschluss und passender Kontur nötig. Streamabbrüche und ungültige Frames löschen den Verlauf.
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
| 15:31:31, Füllen am Anschluss | 264 / 613 | 11,877 s | 178 / 410 |
| 15:49:43, Füllen am Anschluss | 461 / 625 | 7,527 s | 312 / 424 |

Die Nenner umfassen das gesamte Replay nach dem Referenzbild, einschließlich der Zeit vor dem Füllen. Die Clips dienten auch zur Entwicklung der Regel. Die Werte sind ein Host-Replay mit dekodierten Bildern. Seitliche Perspektiven, Handverdeckung und noch unbekannte Ballons bleiben Geräteprüffälle.
