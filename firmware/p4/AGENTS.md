# Codex-Anweisungen – LINA SAFE P4

**Priorität: Alte, früher funktionierende P4-Software bewahren. Kein Neuaufbau.**

- Lies vor jeder Änderung `docs/BASELINE_EVIDENCE.md` und `CODEX_AUFTRAG.md`.
- Die Datei `sdkconfig.cloud-example` enthält redigierte Zugangsdaten und ist **nicht hardwaretauglich**. Niemals echte Kennwörter in Git committen.
- Das alte `main/` bleibt bis zum erfolgreichen Ausgangsaudit unverändert.
- Jede neue Funktion minimal und einzeln integrieren, Regressionen auf WLAN/C6/USB/HTTP ausschließen.
- Erst Istwerte aus `sdkconfig`, Partitionen und gegebenenfalls Hardwarelogs auslesen. Keine Hardwareparameter erraten oder von fremden Boards übernehmen.
- Kein Flashen, keine Pneumatikfreigabe, kein S3-Code, keine NVS- oder Bootloaderänderungen.
- Keine Behauptung einer realen Hardwarevalidierung durch einen GitHub-Cross-Build.
- Abweichungen von ESP32-P4/C6, SDIO 4 Bit / 40 MHz oder den vorhandenen Flashoffsets sind Stoppsignale.
- Phase 0 = nur lesen, testen und berichten. Änderungen erst nach dieser Bestandsaufnahme.

## Kontingent-Regel für Codex (Niedrig bis Ultra)
- Für Inventar, Kconfig-/Hashprüfung und den ersten Prüfbericht **Niedrig** verwenden.
- Für kleine Einzeländerungen **Mittel**, für schwere Race-/Treiberanalysen **Hoch**.
- **Ultra nur ausnahmsweise**, wenn ein konkreter Blocker und die Abnahmekriterien belegt sind; nicht für eine komplette Projektanalyse.
- Pro Auftrag genau eine Phase und ein überprüfbares Ergebnis. Phase 0 nur lesen/testen/berichten, keine Codeänderungen oder Buildschleifen.
- Zuerst deterministische lokale Prüfungen; keine unnötigen parallel laufenden Agenten.
