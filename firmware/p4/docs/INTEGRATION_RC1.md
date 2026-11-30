# LINA P4 V01 Integration RC1

## Inhalt und Herkunft

Die V01-Änderungen für Kamera-Lebensdauer, VGA-MJPEG (angestrebt 15 fps), WLAN mit lokaler `secrets.h` und die native Präsenzdiagnose bilden den Ausgangspunkt. Die historische Diagnose-Linie liefert den JPEG-Headerparser, die Multipart-Header und die Browseraufzeichnung. Ihre konkurrierende USB-/HTTP-Lebensdauerverwaltung wurde zugunsten der stabilisierten V01-Verwaltung weggelassen. Browser-Observer V0.9.3 bleibt eine experimentelle Anzeige. Der P4-Befund wird über `/api/balloon` abgerufen.

Der gemeinsame Ausgangscommit beider Linien ist `6964ed842ddfcca15f2d3d5112e0e9259485c485`. Für den Integrationsvergleich wurden außerdem die Referenzen für MJPEG-Diagnose (`f5d3db6e632b1979beed9a1fb9c6d71227b771c1`), Frame-Zuordnung (`de9ba5d4b3740b1c457399d4bbfbdfcae799594a`), Browser-Observer (`91d0e1b0bbad90d3a3cd205706d882f335892e1e`), stabile Kamera (`d4b0132b07244f931b5c9d0bdea3573b41ec48e1`) und native Ballondiagnose (`2a57f44ecec7e15ba60529f35582cb602b528abd`) geprüft.

## Build- und Hardwarestatus des aktuellen Erkennungsstands

Quellstand `9d3c9880a8527ac7aca256a21036a30e0fddcb02` auf `phase2/p4-current-balloon-position`.

- 2026-11-28: ESP32-P4-Cross-Build mit ESP-IDF 6.1 und RISC-V GCC 15.2.0 bestanden. Test-Binärdateien mit WLAN-Platzhaltern sind nicht zum Flashen freigegeben.
- 2026-11-30: Der Nutzer hat einen erfolgreichen Build auf seinem Rechner gemeldet. Buildprotokoll und Binärprüfsummen dieses Laufs liegen zur Prüfung nicht vor.
- Offen: Hardwareprüfung von Kamerastart und WLAN, P4-Erkennung ohne geöffneten Browser sowie Verhalten bei anderer Kameraposition und teilweiser Verdeckung.

## Lokal bauen

1. ESP-IDF v6.1 mit ESP32-P4-Ziel und RISC-V GCC 15.2.0 aktivieren.
2. Die eigene `secrets.h` nach `firmware/p4/main/secrets.h` legen. `main/secrets.example.h` zeigt die erwarteten Namen. Die Datei bleibt lokal. Bei frischem Quellstand erzeugt CMake die passende `sdkconfig` aus der mitgelieferten Vorlage.
3. In `firmware/p4` `idf.py build` ausführen. Beim ersten Komponentenbezug kann Zugriff auf die ESP-IDF-Komponentenregistrierung erforderlich sein. Die gelockten Versionen sind in `dependencies.lock` festgelegt und liegen dem Paket als Quellen bei.
4. Build-Ausgaben befinden sich unter `build/`. `build/flasher_args.json` enthält die erzeugte Flashkonfiguration. Keinen Geräteanschluss für die Buildprüfung verwenden. Die beiliegenden BINs stammen aus einem Build mit absichtlichen Platzhaltern und sind **nicht zum Flashen freigegeben**.

## Diagnose und Hardwareverifikation

- Vor dem Test auf dem Gerät Originalstand und passende Gerätesicherung lokal zuordnen. Der P4-Befund bleibt eine optische Diagnose. Aktorfreigabe und unabhängige S3-Sicherheitsfunktionen sind außerhalb dieses Tests.
- Beim Hochlauf USB/UVC, C6, WLAN-Anmeldung und DHCP protokollieren. Kamera in VGA-MJPEG wählen. Sollanforderung und ausgehandelten Modus im seriellen Log vergleichen. Den Webstream in einem zweiten Tab und eine WebM-Aufzeichnung prüfen. Zwei Clients teilen die vorhandene Queue und können daher verschiedene Teilmengen erhalten.
- `GET /api/system` zeigt freien Heap und freies PSRAM. `GET /api/frame-status` zeigt pro aktiver Sitzung Empfangszeit, Alter, durchschnittliche Empfangsrate in Tausendstel FPS und Verlustzähler. `queue_drops` betrifft die HTTP-Queue. `buffer_losses` zählt Ereignisse des USB-Treibers. Die Zahlen sind keine Messung intern von der Kamera ausgelassener Frames.
- Referenz bei leerem Aufbau gemäß [P4-Diagnose](P4_BALLOON_PRESENCE.md) setzen. `GET /api/balloon` liefert die Kennung des verarbeiteten Frames, JPEG-/Analysezeit und Gesamtdauer ab UVC-Empfang. Bei fehlendem Referenzbild endet die Anforderung nach zwei Sekunden mit `reference_timeout`. Das Diagnosefenster für verarbeitete Frames beträgt 500 ms.
- Stream stoppen und neu starten, USB abziehen und wieder verbinden. Prüfen, ob der alte Befund verfällt und eine neue Sitzung und Referenz entstehen. Die Erkennung mit neuen Aufnahmen prüfen, darunter dunkle und verdeckte Ballons, Lichtwechsel und ein Fremdobjekt direkt vor dem Anschluss. Ein Kontakt in der Optik bestätigt keine physische Verbindung. Zeit-, Flächen- und Abschaltwerte benötigen getrennte Messungen am realen Aufbau.

## Wiederherstellung

Die bestehende vollständige Original-Sicherung und die geprüften Originalsegmente privat behalten, auch wenn die Hardwareverifikation beginnt. Vor einer später ausdrücklich freigegebenen Wiederherstellung das Gerät identifizieren und Dateigröße und SHA-256 mit [Baseline-Evidenz](BASELINE_EVIDENCE.md) vergleichen. Die dort dokumentierten vier Originalsegmente sind eigene Dateien mit Offsets. Sie sind von der vollständigen gerätebezogenen 32-MiB-Sicherung zu unterscheiden. Die mitgelieferten RC1-Test-BINs sind kein Ersatz für Originalstand oder NVS. Der Original-Upload und die Flashsicherung liegen außerhalb dieses Pakets.
