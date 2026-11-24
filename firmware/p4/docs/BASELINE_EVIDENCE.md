# Baseline-Evidenz: P4 V01, 24.11.2026

## Nachgewiesene Binäridentität

Die folgenden vier Originaldateien aus dem **unveränderten hochgeladenen Archiv** wurden byteweise gegen die hochgeladene vollständige Flash-Sicherung `LINA_P4_backup.bin` geprüft. Sie sind **nicht** Teil der Codex-Arbeitskopie, da sie bereits in den Original-Uploads existieren.

- Backup: **33554432 Bytes**; SHA-256 `807b6feaebcc37cc1b545eb8cb84401898596c19251cf2e54bef22226d10515b`
- Quellarchiv: SHA-256 `d4dfef80bf5ec644b55ec81013be7c42dbe451c5858f41795d158849f736a58f`

| Segment | Flashoffset | Größe | SHA-256 | Abgleich |
|---|---:|---:|---|---|
| `build/bootloader/bootloader.bin` | `0x2000` | 24896 | `c3c47ed181852789d84414b727543fc52017fb7adf0af00028b30e5f5a1918d3` | bytegleich |
| `build/partition_table/partition-table.bin` | `0x9000` | 3072 | `59136d9dcef6f2f0b4a147d6929e2b15487bc9ce9bb823121de551f8ff6dee1b` | bytegleich |
| `build/lina_p4_basis.bin` | `0x20000` | 900448 | `fac0cadd915cba8fbc31124a38949692040d1f107136a743845d3c07c86601dc` | bytegleich |
| `build/storage.bin` | `0x197000` | 512000 | `12234db749fae2d19aac7b82407d7a09118901c79ffb3cf7fde40b510340c32a` | bytegleich |

## Was dieser Nachweis **nicht** bedeutet

- Die im ZIP liegenden Quelltexte wurden **nicht erneut zu einer identischen Binärdatei kompiliert**. Der Bytevergleich belegt die vorhandenen Buildartefakte, nicht deterministische Quellgleichheit.
- `projekt/main/app_wifi.c`, `app_uvc.c`, `app_https.c` sind gegenüber dem separaten Ordner `LINA_P4_V02R1_SOURCE_BACKUP/main` zum Teil unterschiedlich. Der eigentliche Projektstand muss konserviert und separat getestet werden.
- `projekt/spiffs/record.html` trägt einen ZIP-Zeitstempel vom **06.11.2026**; `projekt/build/storage.bin` ebenfalls. Das Anwendungspaket stammt vom 27.10.2026, die SPIFFS-Dateien wurden offenbar später aktualisiert. **Die Flashsicherung und die enthaltene SPIFFS-Binärdatei sind dennoch bytegleich.**
- Die Cloud-Arbeitskopie enthält die gleiche Anwendungslogik in `main/`, aber **keine operativen WLAN-Zugangsdaten**. Daher kann und darf ein daraus gebautes Image **nicht** als identisch mit dem alten Flashimage oder als sofort flashbar behauptet werden.
- ESP32-P4-Hardware, ESP32-C6-SDIO, WLAN/DHCP und Logitech C170 wurden in dieser Erstellung nicht real am Gerät getestet.

## Werte aus der vorhandenen Konfiguration (keine Annahmen)

- Ziel: `CONFIG_IDF_TARGET="esp32p4"`
- Coprozessor-Konfiguration: `CONFIG_SLAVE_IDF_TARGET_ESP32C6=y`, `CONFIG_ESP_HOSTED_CP_TARGET_ESP32C6=y`
- SDIO: Slot 1, 4 Bit, 40000 kHz, Reset-GPIO 54; CMD 19, CLK 18, D0 14, D1 15, D2 16, D3 17
- Flash-Boot/Partition: Bootloader `0x2000`, Partitionstabelle `0x9000`, Anwendung `0x20000`, SPIFFS `0x197000`; Größen anhand der Sicherung verifiziert
- USB-Control-Transfer: `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=4096`
- `CONFIG_SPIRAM_SPEED_200M=y`; die tatsächlich verbauten Speicherparameter nicht aus einer Compilerkonfiguration allein als hardwareseitig geprüft ausgeben

## Umfang der Arbeitskopie

Enthalten: unveränderte Quellen in `main/`, `spiffs/`, `frontend_source/`, `managed_components/`, CMake, Kconfig, IDF-Komponentenmanifest, Lockdatei und `sdkconfig.defaults*`.

Ausgeschlossen: `build/`, alte Source-Dumps, explizite V02-/V03-Patcharchive, mehrfach archivierte `sdkconfig`-Dateien. Die operativ konfigurierte `sdkconfig` wurde bewusst **nicht** in die Codex-Version aufgenommen. Stattdessen liegt `sdkconfig.cloud-example` mit vier deutlich gekennzeichneten Platzhaltern vor.

## Handlungssperren

1. Keine GitHub- oder Codex-Cloud-Übernahme des vollständigen Original-Flashimages oder von echten WLAN-Zugangsdaten.
2. Keine Änderung des alten `main/`-Programms vor einer Quellen-/Konfigurationsinventur.
3. Kein Flashen von aus dieser Cloud-Arbeitskopie kompilierten Dateien.
4. Bei Parameterwidersprüchen erst originale Einstellungen lesen und berichten.
