# Anschluss als eigene P4-Diagnose

Der Anlernmodus erwartet VGA-MJPEG. Im ungefüllten Aufbau einmal den Anschluss im 160 × 120 Raster markieren. Der ESP32-P4 lernt Kontrastmerkmale auf der Schlauch- und Kupplungsseite sowie Referenz und Bettkante. Ohne deutliche Merkmale oder eindeutige Bettkante meldet er `reference_unsuitable`. Zwischen den beiden Anlernmodi entscheidet, ob beide Bettparameter weggelassen oder beide angegeben werden.

```sh
curl -X POST 'http://<p4-adresse>/api/balloon/reference?camera=0&x=59&y=74'
curl 'http://<p4-adresse>/api/balloon'
```

- `nozzle_state` beschreibt den Anschluss. `found` benötigt zwei aufeinanderfolgende, kompatible Beobachtungen. `nozzle_x` und `nozzle_y` nennen die geschätzte Lage. `missing`, `searching` und `ambiguous` gelten als fehlender Befund. Der Beobachter prüft mehrere Teile des Merkmals, sodass eine einzelne Teilverdeckung nicht zwingend zum Verlust führt.
- `present` beschreibt weiterhin den optischen Ballonkörper. `anchored_present` braucht zusätzlich im selben Bild einen lokalisierten Anschluss nahe der Komponente. Die Felder messen visuelle Nähe. Die mechanische Verbindung liegt außerhalb der Bildmessung.
- Nach einer Änderung des Bildausschnitts sucht der P4 das Merkmal im ganzen Bild. Zu den Kandidaten gehören mehrere Abstände und Orientierungen. Bei einer hinreichend gut registrierten Verschiebung verschiebt der P4 die Referenz und die Bettgrenze mit. Andernfalls kann ein Anschlussbefund vorliegen, während die Ballonmessung `view_changed` bleibt.
- Nach einem Stream-Neustart derselben Kamera-ID verwendet der P4 im laufenden Betrieb den eingelernten Zustand erneut und setzt die Bestätigungssequenz zurück. Das Anlernen bleibt im RAM. Persistenz über einen P4-Neustart und das eigenständige Öffnen eines Kamerastreams stehen noch aus.
- Das bisherige API-Format mit beiden Bettwerten behält die feste Kalibrierung. Die neue Diagnose hat keine Aktorverbindung.

## Hosttests

In `firmware/p4` ausführen.

```sh
mod=components/lina_balloon_presence
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" tests/test_nozzle_tracker.cpp -o /tmp/test_nozzle
/tmp/test_nozzle
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$mod/include" "$mod/nozzle_tracker.cpp" "$mod/balloon_presence.cpp" tools/replay_balloon_presence.cpp -o /tmp/replay_presence
```

Beim Replay `0 0 --nozzle` nach den Anschlusskoordinaten angeben. Die Zusatzspalten zeigen Anschlussbefund, Position und gemeinsame Bestätigung. Die Tests mit Teilverdeckung verwenden synthetische Verdeckung. Echte Aufnahmen mit einer Hand am Anschluss und eine unabhängige Prüfung anderer Kameraperspektiven stehen aus.
