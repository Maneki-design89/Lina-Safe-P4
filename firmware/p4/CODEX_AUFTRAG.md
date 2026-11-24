# CODEX-AUFTRAG – LINA SAFE P4: stabile Basis bewahren und neue Optik kontrolliert integrieren

**Arbeitsmodus: zunächst Analyse, danach isolierte Implementierung mit Prüfgates.**

## Verbindliches Ziel

Benutze ausschließlich die gelieferte **P4-BASIS-V01-Arbeitskopie** als Ausgangspunkt. Die ursprüngliche Firmware funktionierte auf realer Hardware. **Kein Neuaufbau, keine Übernahme der gesamten späteren Patchserie.** Neue Bilderfassung, Kamerafunktionen, Ballonerkennung, Objektverfolgung und Absicherung müssen sich an die vorhandenen Systempfade anpassen.

## Bereits nachgewiesen

1. Die vorhandenen, bereits gebauten Originaldateien `bootloader.bin`, `partition-table.bin`, `lina_p4_basis.bin`, `storage.bin` wurden gegen die Original-Flashsicherung an ihren echten Flashoffsets byteweise verifiziert. Die Details stehen in `docs/BASELINE_EVIDENCE.md`.
2. Die bestehende `sdkconfig` der Basis nennt `esp32p4`, ESP32-C6, SDIO Slot 1 / 4 Bit / 40 MHz, konkrete GPIOs. Unbekannte Hardwareangaben **nicht raten**.
3. `main/` in dieser Arbeitskopie ist inhaltlich unverändert aus dem Quellarchiv; der aktuell mitgelieferte Browserstand kann nach dem alten Anwendungsbuild verändert worden sein (6. November).
4. Historische Funde V02R1 und später **nicht** ungeprüft verwenden. Entwicklungsstand und Build/Boot/Hardware-Nachweis sind voneinander zu trennen.

## Sicherheitsanforderungen

- Originales `main/app_wifi.c`, `main/app_uvc.c`, `main/app_https.c`, `main/usb_hub_dual_camera.c`, `main/Kconfig.projbuild`, `partitions.csv` **zunächst schreibgeschützt behandeln**.
- `sdkconfig.cloud-example` enthält **absichtlich falsche REDACTED-Platzhalter**. Vor einem Cloud-Build lokal im Runner nach `sdkconfig` kopieren; **niemals damit flashen**.
- Ohne explizite Freigabe niemals Änderungen an Partitionierung, Bootloader, NVS, SDIO-Pins, Flashmodus, C6-Firmware, UART, Sicherheitsschaltern oder S3-Pneumatik vornehmen.
- Optische Erkennung ist eine Messfunktion ohne Aktorfreigabe. Bei Kameraausfall, ungültigem Frame, alter Messung, Zeitüberschreitung, Warteschlangenüberlauf: Ergebnis ungültig, keine Freigabe.
- Zugangsdaten niemals in Logs, Commits oder Fehlermeldungen wiedergeben. Das Original-Backup nicht in Git speichern.
- Keine automatisierten kostenpflichtigen Ressourcen. Keine sich selbst auslösenden Build-Loops.

## Codex-Denkstufen (Niedrig bis Ultra) und Kontingentsteuerung

Codex-Stufen je nach tatsächlich verfügbarer Modellauswahl auswählen. **Nicht den gesamten Auftrag in Ultra ausführen.** Die erste Aufgabe ist ausschließlich Phase 0.

| Stufe | Geeigneter Einsatz | Vermeiden |
|---|---|---|
| **Niedrig (Low)** | Dateiinventar, Konfiguration auslesen, Hashes prüfen, vorhandene Tests ausführen, gezielte einfache Codevergleiche, Bericht erstellen | Freie großflächige Codeänderungen oder ungesicherte Sicherheitsentscheidungen |
| **Mittel (Medium)** | Kleine, klar spezifizierte Einzeländerungen, Hosttests ergänzen, überschaubare Ursachenanalyse | Gleichzeitig mehrere Subsysteme umbauen |
| **Hoch (High)** | Schwierige C/ESP-IDF-Fehler, Ownership/Races, P4-C6-SDIO-Verträge, Kamera-/Frame-Lebensdauer | Als Dauerstandard für Routinearbeit |
| **Ultra (falls verfügbar)** | Nur eng begrenzte, nachweislich besonders komplexe oder sicherheitskritische Blocker, nachdem Log, Diff und Hypothese vorliegen | Komplettes Projekt auf einmal analysieren, unbeschränkt wiederholen, ohne Entscheidungskriterium |

**Verbindliche Auftragsökonomie:**

1. **Eine Phase pro Codex-Auftrag**; nach Phase 0 Ergebnis vorlegen, keine implizite Weiterarbeit.
2. Jede Aufgabe hat **konkrete Eingaben, erwartete Dateien, 3–5 Abnahmekriterien und Stop-Bedingungen**.
3. Nicht alle Dateien und alle Historien pauschal lesen: zuerst `main/`, zentrale Kconfig, Partitionen, `AGENTS.md` und Baseline-Dokumentation; Unterverzeichnisse nur bei belegter Relevanz öffnen.
4. Zuerst kostengünstige deterministische Prüfungen (Hash, `rg`, Diff, Python-Tests); keine neuen Installations- oder Buildschleifen ohne technischen Anlass.
5. Bestehende, bereits dokumentierte Mess- und Buildbefunde wiederverwenden, aber nicht als neu bestanden ausgeben.
6. Bei Fehlern **eine konkrete Ursache + eine isolierte Korrektur + einen Test**. Maximal einen Nachbesserungsversuch pro Blocker ohne erneute Neubewertung.
7. **Ultra** nur nach expliziter Begründung, weshalb Hoch nicht ausreicht; keine parallelen Ultra-Agenten, keine offenen Delegationsketten.
8. Erfolg bemisst sich an prüfbaren Artefakten (Diff, Testlog, Firmware-Hash), nicht an der Anzahl der Agentenschritte. Verbrauch und verfügbare Kontingentgrenzen können je nach Produkt/Modell variieren; keine feste Ersparnis behaupten.

**Erster Codex-Start: Niedrig, nur Phase 0, nur Bericht; keine Codeänderungen, kein Flash, kein Cloud-Build.**

## Phase 0 – Inventarisierung (keine Codeänderung)

1. Lies `AGENTS.md`, `docs/BASELINE_EVIDENCE.md`, `docs/INCLUDED_SHA256.json`, `main/*`, `sdkconfig.cloud-example`, `partitions.csv`, `dependencies.lock`, `main/idf_component.yml`.
2. Lies vor Hardwareparameteränderungen die echten Kconfig-Werte nach; protokolliere Parametername, Wert, Quelle, Gültigkeitsbereich und Hardwarebestätigung.
3. Untersuche `app_wifi`, C6/SDIO-Initialisierung, WLAN/DHCP-Events, HTTP-Endpunkte, USB-C170 und Frame-Lebensdauer. Erstelle Callgraph/Abhängigkeitsübersicht und identifiziere besonders kritische Verträge.
4. Trenne stabile C-Anwendungsfirmware und später angepasste SPIFFS-Weboberfläche. Vergleiche nicht blind unterschiedliche Zeitstände.
5. Führe `python tools/verify_baseline.py` aus; er darf **nur** die Arbeitskopie und Quellenkonsistenz prüfen, keine Hardwarefunktion vortäuschen.
6. Lege ein Prüfraster für vorhandene Kamera/Objekterkennungs-Bausteine an, falls zusätzliche Entwicklungsquellen im Arbeitsbereich bereitliegen. Eine externe Quelle ist keine bestätigte neue Firmwarefunktion.

## Phase 1 – Unveränderten Baseline-Cross-Build herstellen

1. In einem separaten Branch; `main` nicht verändern.
2. Für den **Testbuild** `sdkconfig.cloud-example` zu `sdkconfig` kopieren, ohne Zugangsdaten. Anderen Kconfig-Zeilen müssen unverändert bleiben.
3. Bestehenden Windows-Workflow für ESP-IDF 6.1 im privaten GitHub-Repository nutzen. Windows-Workflow-Referenz: Run `45475284839` war ein erfolgreicher **ESP32-P4-hello_world-Test**, noch kein LINA-Build.
4. Erst dann den LINA-Quellstand bauen. Bei Fehlern Ursache aus echten Compilerlogs ermitteln, nicht mutmaßlich GPIO-/SDIO-/Flashparameter ändern.
5. Ausgabe nach Build: Komponentenversionen, Toolchain, `sdkconfig`-Diff zum Cloudbeispiel, App-/Partitionsgrößen, Warnungen, SHA-256, konkreter Teststatus. Eine abweichende Binärdatei ist bei absichtlich redigierten Zugangsdaten zu erwarten.
6. Keinen Flashvorgang durchführen.

## Phase 2 – Neue Erkennung modular integrieren

- Bestehende USB-Host/UVC-Erfassung unverändert halten, solange kein konkreter Defekt nachgewiesen ist.
- Neue Erkennungslogik bevorzugt an den bereits vorhandenen Frame-Schnittstellen anschließen; keine zweite unabhängige USB-Host-Pipeline oder parallele Inbetriebnahme entwickeln.
- Features einzeln, nach priorisiertem Nutzen: gültige JPEG/MJPEG-Frames, Eindeutigkeit/Alter, Framespeicher-Eigentum, verlustfeste Abbrüche, Ballonpräsenz, Kontur-/Maskenvalidität, Objektposition, zeitliche Verfolgung, räumliche Grenzen.
- Vorhandene Messdaten/Optik-V0.9.x-Algorithmen nur als **Forschung und Testfälle** behandeln, bis unabhängige Bilder echte Geometriegültigkeit zeigen.
- Alle überzähligen Altmodule erst nach bestandener Regression entfernen, nicht vorab.
- Testfälle zu Kameraverlust, gleichzeitigen Webstream-Clients, Frame-Staleness, unvollständigen JPEGs, speicherarmen Bedingungen und Null-/Mehrfachobjekten.

## Phase 3 – unabhängige Qualitätssicherung

- Tests zuerst: Unit/Host, IDF Cross-Build, anschließend mit Benutzerfreigabe echte Hardwareprüfung. Nie behaupten, GitHub-CI habe WLAN-DHCP, C170-UVC oder ESP32-C6 auf der Hardware getestet.
- Kompilierte Firmware getrennt von alter, nicht wiederherstellbarer Gerätezustandsinformation sichern; **keine** Benutzung von Offsets der späteren 0.14.x-Versionen.
- Code-Review speziell auf WiFi-IP-Event-Handling, Timeout/Queue-Races, Buffer-Lifetime, MJPEG-Grenzen, HTTP-Client-Lifetimes, Zustandsübergänge und Fail-Safe.
- Endbericht mit: unveränderte Code-Dateien, geänderte Dateien, Begründung, Kconfig-Herkunft, erfolgreiche und fehlgeschlagene Tests, offene Hardwarevalidierung, GitHub-Run-Links und SHA-256.

## Zu liefern

1. Ausgangsbasis unverändert im geschützten Branch.
2. Differenzierte, getestete Integrations-Commits in einem neuen Branch / PR.
3. Vollständige Abnahmeliste und Testberichte.
4. Fertige `.bin` erst nach erfolgreichem P4-Build. Niemals behaupten, sie sei auf echter Hardware stabil, solange das nicht getestet wurde.

**Erster Schritt von Codex: ausschließlich Phase 0 durchführen, Ergebnis liefern, KEINE Codeänderungen.**
