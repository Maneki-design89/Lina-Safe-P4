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
