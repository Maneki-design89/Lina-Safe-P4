# Anschluss- und Schlauchsignatur ohne Hintergrundreferenz

Der Anlernmodus erwartet VGA-MJPEG. Den sichtbaren Anschluss einmal im 160 × 120 Raster markieren, möglichst bevor der Ballon die Kupplung verdeckt. Der ESP32-P4 lernt relative Kontrastmuster aus dem benachbarten Schlauch- und Kupplungsbereich. Er speichert dafür keine Bildpixel, keine Bettkante und keine Bildposition.

```sh
curl -X POST 'http://<p4-adresse>/api/balloon/reference?camera=0&x=59&y=74'
curl 'http://<p4-adresse>/api/balloon'
```

- Bei `nozzle_state=found` zeigen `nozzle_x` und `nozzle_y` die geschätzte Anschlussposition. Die Bestätigung benötigt zwei aufeinanderfolgende kompatible Bilder. Fehlende, mehrdeutige und veraltete Frames liefern keine Bestätigung.
- Bei Verlust der Position durchsucht der P4 das aktuelle Bild erneut und berücksichtigt mehrere Größen und Orientierungen. Der zuletzt gesehene Punkt kann die Suche beschleunigen. Ein Positionshinweis gilt erst nach erneutem optischem Treffer. Stärkere Perspektivwechsel sowie Fremdobjekte direkt im angelernten Schlauch- und Kupplungsbereich bleiben zu prüfen.
- `nozzle_only` bedeutet, dass der Anschlussbefund vorliegt. Die gekoppelte Ballonbestätigung `anchored_present` bleibt in diesem Modus aus. Ein Konturversuch meldete im vorhandenen Negativclip einen losen Ballon am Anschluss. Erst ein eigenständig geprüfter Nachweis der sichtbaren Zuordnung von Ballon und Kupplung soll diese Bestätigung wieder ermöglichen.
- Das API-Format mit beiden Bettwerten bleibt für den vorhandenen manuellen Ballon-Replay mit fester Referenz verfügbar.
- Speicherung, Kaltstart und USB-Wiederanschluss sind im [browserunabhängigen Betrieb](P4_HEADLESS_DIAGNOSTICS.md) beschrieben. Die Werte dienen der Diagnose.

## Hosttests

In `firmware/p4` ausführen.

```sh
mod=components/lina_balloon_presence
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" tests/test_nozzle_tracker.cpp -o /tmp/test_nozzle
/tmp/test_nozzle
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" "$mod/balloon_presence.cpp" tools/replay_balloon_presence.cpp -o /tmp/replay_presence
```

Beim Replay `0 0 --nozzle` nach den Anschlusskoordinaten angeben. Die Zusatzspalten zeigen Anschlussbefund und Position. Die Tests mit Teilverdeckung verwenden synthetische Verdeckung. Echte Aufnahmen mit einer Hand am Anschluss und eine unabhängige Prüfung anderer Kameraperspektiven stehen aus.
