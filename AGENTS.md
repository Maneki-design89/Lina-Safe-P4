# LINA SAFE – verbindliche Regeln für Codex

Arbeitsstand: Audit, noch KEINE freigegebene alte Quellbasis und KEIN LINA-Build.

## Nicht verhandelbar
- Kein vollständiger Neuaufbau. Historisch stabil laufende P4-Firmware als Verhaltensreferenz, identischen Quellstand erst nachweisen.
- Die stabile 32-MiB-Flashsicherung `LINA_P4_backup.bin` ist ein unveränderlicher Referenzdatensatz, kein C++-Quellcode. Ihre Kopie ist in der ChatGPT-Konversation vorhanden, NICHT automatisch in diesem Repository.
- Vor jeder Parameteränderung den tatsächlich ausgelesenen Wert, seinen Geltungsbereich und seine Quelle angeben. Unbekannt ist unbekannt: nicht raten.
- Alte funktionierende Systempfade (P4, C6/SDIO, WLAN, DHCP, HTTP, USB-C170) nicht ohne isolierten Nachweis ersetzen.
- Neue Kamera-/Frame-/Ballonerkennungsbausteine nur einzeln übernehmen, wenn Abhängigkeiten und Tests geprüft sind.
- Bei jedem Änderungsvorschlag Regressionen gegen die alte Funktionalität und Fail-Safe-Prüfungen definieren.
- **Keine Änderungen an S3-Pneumatik/keine optische Aktorfreigabe.**
- Keine Bootloader-, NVS-, Partitions- oder Flashänderungen ohne explizite Freigabe.
- Historische Quellarchive können `secrets.h` enthalten: nie Geheimnisse, echte WLAN-Zugangsdaten oder Flash-Sicherungsrohdatensätze ins Git-Repository hochladen.
- Tests strikt benennen: Analyse, Host-Test, ESP32-P4-Cross-Build oder realer Hardwaretest. Build-Erfolg ist kein Hardware-Nachweis.
- Kein automatisches Flashen. Keine kostenpflichtigen Cloud-Ressourcen. Keine Endlosschleifen mit GitHub-Actions-Builds.
- Vor Änderungen zuerst `docs/STABLE_BASELINE_AUDIT_2026-11-24.md` lesen.

## Vor dem ersten Firmware-Commit
1. Identisches historisches Quellprojekt zur stabilen BIN nachweislich identifizieren.
2. `sdkconfig`, `sdkconfig.defaults`, Partitionstabelle, Komponenten und C6/SDIO-Konfiguration aus tatsächlichen Dateien vergleichen.
3. Fehlende Werte markieren und die Änderung ggf. blockieren.
4. Änderungen zuerst als isolierten Integrations-Branch, niemals ungeprüft auf `main`.
5. Nur mit reproduzierbaren Host-Tests und dokumentiertem Windows-ESP-IDF-6.1-P4-Build fortfahren.
