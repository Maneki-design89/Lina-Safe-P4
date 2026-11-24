# LINA SAFE – Bestandsaudit (2026-11-24)

Status: nur Analyse und Übergabe. Es wurde hier **keine** LINA-Firmware gebaut, verändert oder geflasht.

## Primärreferenz: `LINA_P4_backup.bin`
- Quelle: vom Nutzer bereitgestellte, nach eigener Aussage früher stabil laufende P4-Flashsicherung.
- Dateigröße: **33.554.432 Bytes** (32 MiB).
- SHA-256 der Rohdatei: `807b6feaebcc37cc1b545eb8cb84401898596c19251cf2e54bef22226d10515b`.
- Binäre Partitionstabelle bei **0x9000** ausgelesen, keine angenommenen Werte:
  - `nvs`: Offset `0xA000`, Größe `0x6000`
  - `phy_init`: Offset `0x10000`, Größe `0x1000`
  - `factory`: Offset `0x20000`, Größe `0x177000`
  - `storage`: Offset `0x197000`, Größe `0x7D000`
- ESP-Image-Header an `0x20000`, lesbarer App-Name `lina_p4_basis`.
- In der Sicherung sind ESP-IDF-`v6.1` und Datumsstring `Oct 27 2026` zu finden. Die genaue Herkunft des passenden Quellprojekts ist noch nicht bestätigt.
- **Wichtig:** Die spätere P4-App-Partition `0x50000`/`0x300000` ist NICHT die Partition dieser Sicherung; sie darf nicht als deren Ist-Konfiguration ausgegeben werden.

## Historisches Quellprojekt
Ein älteres Buildprotokoll in der LINA-Library erwähnt:
`LINA_P4_Basis_V01_Doppelklick_2026-10-27/LINA_P4_BASIS_V01/projekt`
und `lina_p4_basis.bin` mit ca. 897.232 Byte an Offset `0x20000`.
Diese Korrelation macht das Projekt zu einem naheliegenden Suchziel, beweist jedoch **noch keine Byte- oder Quellgleichheit**. Exakter Quellstand derzeit nicht verfügbar/verifiziert.

## Zugängliche Quellarchive – nur Forschungsquellen
- `LINA_P4_INTEGRATED_FIRMWARE_SOURCE_0_14_0.zip`: analysiertes ESP-IDF-Quellprojekt; README und `sdkconfig.defaults` behaupten **ESP32-C5** als SDIO-Slave (`CONFIG_SLAVE_IDF_TARGET_ESP32C5=y`).
- `LINA_P4_0_14_34_BALLON_PRESENCE_INTEGRIERT_QUELLCODE_HOSTGETESTET.zip`: enthält ebenfalls diese C5-Konfiguration.
- Der später dokumentierte LINA-Hardwarestand verwendet **ESP32-C6**. Dieser Widerspruch ist vor jeder Wiederverwendung aufzulösen, insbesondere Boardprofil, GPIOs, ESP-Hosted und Firmwarestand.
- Beide Archive enthalten eine Datei `main/secrets.h`. Niemals ungeprüft in GitHub übernehmen.
- `LINA_P4_V09_WLAN_RESTORE_QUELLPAKET.zip`: Wiederherstellungs-/Testskript, **nicht** das alte vollständige V01-Firmwareprojekt.
- Weitere historische Dateien sind in der ChatGPT-Library gelistet, aber Teile sind aktuell **nicht als Original-Archivbytes exportierbar**. Aus Dateinamen allein darf weder Integrität noch Übereinstimmung behauptet werden.

## Validierte externe Buildtechnik
Privates Repo `Maneki-design89/Lina-Safe-P4`.
GitHub Actions Windows-Test `45475284839` hat `hello_world.bin` für ESP32-P4 mit ESP-IDF 6.1 gebaut und als Artefakt hochgeladen.
Dies validiert den **externen Cross-Build**, nicht eine LINA-Firmware oder Hardwarefunktionen.

## Pflichtentscheidungen vor Entwicklung
1. Exaktes V01-Quellprojekt in der Library oder an einem bereits vorhandenen Speicherort auffinden und Rohdateien tatsächlich abrufen.
2. Dessen Konfiguration mit der Binärreferenz und dem früheren Buildlog vergleichen.
3. Fehlende Hardwarewerte nicht raten. Wenn nur am Gerät auslesbar, separat als hardwareseitig unbestätigt dokumentieren.
4. Neues Erkennungssystem als isolierte Funktion aus späteren Quellen beurteilen und nur nach Tests in alten Code integrieren.
5. Keine Änderung des stabilen Basiscodes, solange die Quelle nicht glaubhaft identifiziert wurde.

**Status: SOURCE_BASELINE_NOT_VERIFIED, NO_LINA_BUILD, NO_HARDWARE_TEST.**
