# LINA P4 – Bildzufuhr für die optische Messung

Ausgangspunkt ist V01 mit dem Windows-Cross-Build aus Run 45502796392. Die Quellenprüfung des hochgeladenen V01-Pakets hat 1.385 Einträge bestätigt. Das heruntergeladene Buildabbild wurde gegen die protokollierte Größe und SHA-256 geprüft. Der erzeugte `sdkconfig` und die Komponenten-Lockdatei entsprachen der Testkonfiguration. Die ältere SPIFFS-Seite `record.html` verwendet Browser-Zeit und periodische Abtastung des Vorschau-Elements. Derselbe Kameraframe kann dadurch mehrfach in die experimentelle Auswertung eingehen.

## Ablauf

`app_main` startet USB/UVC, WLAN und HTTP. Die Kamera-API fordert eine Auflösung an. Der UVC-Callback erhält das fertige Frame, bevor der Zeiger in die vorhandene Queue gelangt. Dort prüft die Diagnose die JPEG-Struktur mit einer begrenzten Headerprüfung. Nach dem Einreihen verwendet sie ausschließlich Metadaten. Der HTTP-Worker entnimmt das Frame weiterhin, überträgt es und gibt es an UVC zurück.

`GET /api/frame-status` liefert für bis zu zwei aktive UVC-Sitzungen einen Schnappschuss. `session` wechselt bei einem Neustart des Streams. `sequence` zählt die vom Callback für diese Sitzung beobachteten Frames, einschließlich verworfener Frames. `received_us` ist der lokale Zeitpunkt am Eingang des Frame-Callbacks. `age_us` misst das Alter ab diesem Zeitpunkt. Der Wert `-1` steht für einen fehlenden Zeitbezug. Abfragen zwischen zwei Frames können dieselbe Kombination aus Sitzung und Sequenz liefern.

| Status | Bedeutung |
|---|---|
| `waiting` | Sitzung gestartet, bisher kein Frame beobachtet |
| `jpeg_envelope_ok` | Baseline-JPEG mit plausiblen Headersegmenten, passender Auflösung, Scanbeginn und Endmarker |
| `invalid_jpeg` | Die Strukturprüfung konnte das Frame nicht bestätigen |
| `queue_full` | Die vorhandene HTTP-Frame-Queue hat das Frame verworfen |
| `buffer_loss`, `transfer_error` | Der Treiber hat einen Pufferverlust oder Transferfehler gemeldet |
| `stale` | Seit dem Frame-Callback sind mehr als 500 ms vergangen |
| Leere Liste | Keine beobachtete Sitzung aktiv |

Im Fall von Stop oder Abziehen wird die Sitzung aus der Diagnose entfernt. Eine verspätete Meldung mit der vorherigen Sitzungskennung kann den Status der neuen Sitzung nicht überschreiben. Die 500 ms sind ein vorläufiges Diagnosefenster. Die Strukturprüfung umfasst weder die Dekodierung der Bilddaten noch die Erkennung der Ballonpräsenz. Sie prüft auch keine Belichtungszeit oder unveränderten Bildinhalt über mehrere Frames. USB-Parameter, Frame-Queue und Besitzübergabe an den Webstream werden wie bisher verwendet.

## Nachweise und offene Geräteprüfung

- Der Hosttest in `tests/test_lina_mjpeg_frame.c` prüft passende und abweichende Auflösungen, abgeschnittene Frames, fehlerhafte Segmentlängen, unvollständige Header und die Altersgrenze. Mit `cc -std=c11 -Wall -Wextra -Werror -pedantic -I main main/lina_mjpeg_frame.c tests/test_lina_mjpeg_frame.c -o /tmp/test-lina-frame` in `firmware/p4` bauen und `/tmp/test-lina-frame` ausführen.
- Die Integritätsprüfung für dieses Modul läuft mit `python tools/verify_baseline.py --phase2-frame-diagnostics`. Das V01-Manifest bleibt erhalten. Vier Dateien für UVC-Anbindung, HTTP und Buildregistrierung sind von der Bytegleichheit ausgenommen.
- Am C170 sind tatsächliche JPEG-Profile, Diagnosealter, Frame-Rate, Wiederanlauf nach Abziehen und Verhalten bei zwei Webstream-Clients zu prüfen. Die bestehende gemeinsame Stream-Queue und das Beenden eines Streams durch einen Client sind Teil dieser Regression.
- Die Ballonpräsenz wird mit separaten Aufnahmen für leeren Hintergrund, Ballon, Teilkontur, Fremdobjekte und Kameraverlust geprüft. Größen- und Abschaltwerte brauchen eigene Messreihen.

## Wiedergabe der drei Aufnahmen vom 3. November

Die Originaldateien wurden lokal als WebM mit VP8, 640 × 480, geprüft. Für die Wiedergabe wurde auf 5 Bilder pro Sekunde und 160 × 120 RGBA abgetastet. `tools/replay_observer.cjs` führt den bestehenden JavaScript-Observer aus `spiffs/record.html` mit simuliertem Canvas und Videotakt aus. Pro Aufnahme wurden Anschluss und Bettkante manuell aus der Ansicht abgelesen. Die Achse zeigte waagerecht nach rechts. Referenz ist das dritte Abtastbild bei 0,4 s vor dem Füllen. Die Intervalle sind anhand der Sichtung gesetzt. Ausgewertet wurde die bestätigte Präsenz eines aufgeblasenen Ballons **am Anschluss**.

| Clip | Zeitfenster | Bestätigte Präsenz / Auswertungen |
|---|---|---|
| 15:03:42 | 0–23 s vor dem Auftauchen des losen Ballons | 0 / 116 |
| 15:03:42 | 25–42 s mit losem Ballon im Bild | 2 / 86 Fehlmeldungen am Anschluss |
| 15:31:31 | 0–9 s vor dem Füllen | 0 / 46 |
| 15:31:31 | 10–27,6 s mit gefülltem oder wachsendem Ballon am Anschluss | 2 / 89 |
| 15:49:43 | 0–6 s vor dem Füllen | 0 / 31 |
| 15:49:43 | 7,5–28,6 s mit gefülltem oder wachsendem Ballon am Anschluss | 106 / 106 |

Der Observer meldete in diesen Zeitfenstern keine gültige Geometrie. Bei allen drei Videos konnte eine erneute Abtastung desselben unveränderten Eingabebilds allein den Präsenzzähler von Kandidat auf Bestätigung bringen. Das neue `/api/frame-status` liefert eine Sitzungs- und Sequenzkennung für die Bildzufuhr. Der alte Browser-Observer verwendet sie noch nicht. Der Status-Schnappschuss identifiziert auch nicht das gerade von einem HTTP-Client angezeigte Bild. Für eine Korrektur braucht der Observer eine Kennung zusammen mit genau dem ausgewerteten Frame.

Die Werte sind ein explorativer Replay-Befund für diese drei Aufnahmen und die unten genannten Markierungen. WebM-Zeitstempel beschreiben das aufgezeichnete Video. Sie messen weder den UVC-Empfang noch Belichtung, Ventilreaktion oder Abschaltlatenz.

### Reproduzieren

Befehle aus `firmware/p4` ausführen. Für die anderen Clips Dateinamen und Markierungen entsprechend der Tabelle einsetzen.

```sh
ffmpeg -i LINA_P4_2026-11-03_15-49-43_640x480.webm -vf 'fps=5,scale=160:120:flags=bilinear' -pix_fmt rgba -f rawvideo /tmp/lina-frames.rgba
node tools/replay_observer.cjs /tmp/lina-frames.rgba 42 58 72 58 > /tmp/lina-observer.json
```

| Clip | Anschluss x/y | Bettkante y links/rechts |
|---|---:|---:|
| 15:03:42 | 60 / 70 | 103 / 93 |
| 15:31:31 | 59 / 74 | 108 / 95 |
| 15:49:43 | 42 / 58 | 72 / 58 |

## Windows-Cross-Build

Windows-Run [45517067437](https://github.com/Maneki-design89/Lina-Safe-P4/actions/runs/45517067437) hat Commit `12024189005b1799faafb3be8b319c1cb797177b` mit ESP-IDF 6.1 und RISC-V GCC 15.2.0 gebaut. Das Compilerprotokoll meldete keine Warnungen. Der erzeugte `sdkconfig` hat keine inhaltlichen Abweichungen vom Cloud-Beispiel. Die Komponenten-Lockdatei, Partitionen und Flash-Offsets entsprechen dem V01-Testbuild. Die App umfasst 902.800 Byte. In der Factory-Partition sind 633.200 Byte frei.

Die heruntergeladene Test-BIN hatte die protokollierte SHA-256 `1a63811fbd327ae6364b320709eac38cbc4e2cc3d25005abe816dd82a2f91056`. Sie enthält Platzhalter und darf nicht geflasht werden. Der Lauf belegt die Kompilierung. Der Geräteablauf mit C170, WLAN und parallelen Webstream-Clients bleibt zu prüfen.

## Zuordnung im MJPEG-Stream

Der Folge-Branch `phase2/mjpeg-frame-identity` überträgt die Metadaten zusammen mit dem JPEG im selben Multipart-Teil. Die bestehende UVC-Queue hält dazu beim Framezeiger eine Kopie der Metadaten. Der HTTP-Worker kann so auch ein älteres Frame mit seiner eigenen Kennung verschicken. Die Kennung in `/api/frame-status` bezeichnet weiterhin den jüngsten Diagnosezustand.

| Multipart-Header | Bedeutung |
|---|---|
| `X-Lina-Frame-Session` | Sitzung des UVC-Streams seit dessen Start |
| `X-Lina-Frame-Sequence` | Nummer des Empfangs-Callbacks in der Sitzung. Verworfene Frames können Lücken hinterlassen. |
| `X-Lina-Frame-Received-Us` | Lokaler monotonic timer am Eintritt in den UVC-Frame-Callback |
| `X-Lina-Frame-Age-Us` | Alter beim Vorbereiten des Multipart-Headers. Netzwerk- und Dekodierzeit kommen hinzu. |
| `X-Lina-Jpeg-Envelope` | `ok`, `invalid` oder `unavailable` für die Strukturprüfung des jeweiligen Frames |

Kennungen mit `0` und Zeitwerte mit `-1` stehen für fehlende Metadaten. Die Kennung unterscheidet Frame-Lieferungen der laufenden Firmware. Sie ist weder ein Hash über den Bildinhalt noch eine Messung der Kamerabelichtungszeit. Darstellung und Auswertung im bisherigen Browser-Observer verwenden weiterhin das Vorschau-Element.

Ein simulierter Hosttest mit den C-Funktionen für Queue und Ausgabe hat die Zuordnung zwischen Header und JPEG-Bytes, Sequenzlücken bei voller Queue, regenerierte Kennungen nach Neustart, Alter und fehlende Metadaten geprüft. ESP32-P4-Cross-Build und Geräteprüfung stehen für diesen Folge-Branch aus. Run 45517067437 gilt für den vorherigen Diagnose-Build.

## Auswertung der Kennung im Browser

Auf dem Branch `phase2/observer-frame-identity` liest `record.html` das JPEG und seine Metadaten aus derselben MJPEG-Verbindung. Die Browser-Aufzeichnung verwendet die daraus erzeugte Vorschau. Ein V01-Stream ohne Metadaten bleibt als Vorschau und Aufnahme verwendbar. Der Observer benötigt für die Auswertung eine gültige Kennung.

Der Observer wertet eine Kombination aus Sitzung und Sequenz höchstens einmal aus. Ältere, ungültige und überalterte Frames setzen das laufende Ergebnis auf ungültig. Wiederholte Teile mit derselben Kennung verlängern die Gültigkeit des zuerst ausgewerteten Bilds nicht. Beim Ende der Verbindung wird der alte Befund verworfen. Nach einem Sitzungswechsel ist eine neue Kalibrierung erforderlich. Das Diagnosealter verwendet den im Multipart-Header gemeldeten Wert plus die ab der Header-Verarbeitung im Browser gemessene Zeit. Latenz vor dem Eintreffen des Headers wird davon nicht erfasst. Identische Bildinhalte mit verschiedenen Sequenzen bleiben möglich.

Die Parser-Tests laufen in `firmware/p4` mit `node --test tests/test_frame_stream.cjs`. Ein Chromium-Test mit simuliertem MJPEG-Server deckt Kalibrierung, Bestätigung durch verschiedene Kennungen, Wiederholungen, Altersgrenze, ungültiges JPEG, getrennte Verbindung und WebM-Aufnahme ohne Metadaten ab. Für den Test wurden aus `15-49-43` zwei JPEGs bei 0,4 und 8,0 s erzeugt.

```sh
ffmpeg -ss 0.4 -i LINA_P4_2026-11-03_15-49-43_640x480.webm -frames:v 1 -q:v 2 /tmp/lina-baseline.jpg
ffmpeg -ss 8.0 -i LINA_P4_2026-11-03_15-49-43_640x480.webm -frames:v 1 -q:v 2 /tmp/lina-balloon.jpg
CHROMIUM_PATH=/usr/bin/chromium node tests/test_observer_browser.cjs /tmp/lina-baseline.jpg /tmp/lina-balloon.jpg
```

Der Chromium-Test benötigt Playwright. Die Firmware-Integritätsprüfung verwendet `--phase2-observer-frame-identity`, um auch die geänderte Aufnahmeseite zu erlauben. Der ältere Präsenzalgorithmus wurde für diese Änderung als Prüfgegenstand beibehalten. Die bekannten Fehlmeldungen aus dem Replay und die Prüfung mit angeschlossener C170 bleiben offen. Der Browserstand wurde lokal geprüft. Ein neuer Windows-Cross-Build einschließlich SPIFFS steht aus.
