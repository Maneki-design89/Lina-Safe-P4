# P4-Diagnose mit optionalem Browser

Einmal bei ungefülltem Aufbau unter `/record.html` das 640 × 480-Livebild starten, **P4-Anschluss anlernen** wählen und den Anschluss anklicken. Nach **Referenz gespeichert** kann das Livebild geschlossen werden. Alternativ startet die vorhandene HTTP-API dieselbe Anlernfunktion. Die experimentelle Browser-Auswertung auf der Aufnahmeseite ist separat.

Der P4 speichert die lokale Anschluss- und Schlauchsignatur in der vorhandenen SPIFFS-Partition. Ein Datensatz belegt 452 Byte und enthält relative Kontrastproben und optional die frühere Anlernposition als Suchhinweis. Zwei abwechselnd geschriebene Dateien mit Version und CRC erlauben, bei einem unvollständigen Schreibvorgang die letzte gültige Signatur wiederherzustellen. `reference_saved` bestätigt die Speicherung der aktuellen Signatur. Das frühere Format mit einem Referenzbild erfordert ein einmaliges Neuanlernen. Die HTTP-Dateiausgabe sperrt die Dateien. Ein vollständiges Überschreiben der SPIFFS-Partition ersetzt auch die gespeicherten Signaturen.

Nach dem P4-Start wird die Signatur geladen. Die automatische Auswertung sucht zuerst den Anschluss und meldet den [optischen Füllbefund](P4_NOZZLE_TRACKING.md) sobald die aktuelle Kontur in der Anschlusszone die Mindestgröße erfüllt. Er erkennt damit auch einen bereits gefüllten Ballon, wenn genug von Anschluss und Kontur sichtbar ist. Bei genau einer eindeutig auswählbaren USB-Kamera mit VGA-MJPEG startet der P4 den Stream und die Diagnose selbst. Bei mehreren geeigneten Quellen pausiert die automatische Auswahl. Ohne gültige Referenz startet der automatische Betrieb nicht. Nach Trennung und Wiederanschluss werden nur frische Bilder aus der aktuellen Sitzung ausgewertet. Das Schließen der Vorschau beendet den autonomen Kamerastream nicht.

## Abnahme am Gerät

1. Einmal anlernen und die bestätigte Speicherung abwarten. Alle Browserfenster schließen und die serielle Ausgabe für Kamerastart und geladene Referenz beobachten.
2. P4 stromlos machen und ohne geöffneten Browser wieder einschalten. Die Kamera und Diagnose sollen selbst anlaufen. Erst anschließend optional `GET /api/balloon` abfragen.
3. C170 bei geschlossenem Browser abziehen und erneut anschließen. Während der Trennung darf kein alter Anschlussbefund gelten. Nach Wiederanschluss müssen die neuen Frames eine eigene Sitzungskennung erhalten.
4. Vorschau und WebM-Aufnahme parallel öffnen und schließen. Kameramodus, Bildrate und Diagnose auf Regressionen prüfen. Die Lernfunktion verlangt VGA-MJPEG.
5. Ohne gültiges Referenzprofil und zusätzlich mit zwei geeigneten Kameras testen. Der P4 soll ohne eindeutige Ausgangslage keine automatische Messung aufnehmen.

Die optische Erkennung bleibt Diagnose. NVS, Partitionslayout und die unabhängige S3-Sicherheitskette sind außerhalb dieser Änderung.
