# LINA SAFE P4 – saubere Codex-Arbeitskopie

**Quelle:** `LINA_P4_Basis_V01_Doppelklick_2026-10-27 (2).zip` – Projektordner `projekt/`.

Dies ist KEIN Neuaufbau. `main/*.c` und `spiffs/*` stammen bytegetreu aus dem echten Quellprojekt, nicht aus den fehlerhaften 0.14.x-Archiven. Der Source-Hashindex kontrolliert das.

## Nutzung

1. Im privaten GitHub-Repository einen eigenen Entwicklungsbranch anlegen und die Dateien aus diesem ZIP in ein neues Verzeichnis, z.B. `firmware/p4`, einspielen. **Nicht** auf `main` überschreiben.
2. `CODEX_AUFTRAG.md` als Codex-Auftrag übergeben; `AGENTS.md` im Projekt behalten.
3. Zuerst `python tools/verify_baseline.py` ausführen. Erfordert nur Python 3 und verändert nichts.
4. Für **Cloud-Testbuilds** erst `sdkconfig.cloud-example` nach `sdkconfig` kopieren. Diese Kconfig-Datei hat absichtlich Platzhalter statt WLAN-Zugangswerten. Nur Compiler-/Host-Tests, **niemals flashen**.
5. Erst nach bestandenem Ausgangsaudit weitere Optik-Bausteine übernehmen. Die ausstehenden Hardwaretests explizit offen lassen.

## Größen / Bestand

Original-Flash: 32 MiB; originaler App-Offset `0x20000` und SPIFFS `0x197000`. Der Quellcode wurde hier noch **nicht** erneut gebaut.

Die Datei `sdkconfig` mit echten Zugangswerten sowie alle binären Firmwareabbilder, historischen Code-Dumps und Patch-Backups sind in dieser Codex-Kopie ausgeschlossen. Sie bleiben im **vom Nutzer hochgeladenen unveränderten Originalarchiv**.

**Wichtig:** Codex hat keinen automatischen Zugriff auf ChatGPT-Dateianhänge; dieses ZIP muss ihm über den verbundenen GitHub-Projektzweig oder als Datei zugänglich gemacht werden.
