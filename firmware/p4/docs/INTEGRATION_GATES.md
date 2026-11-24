# Integrations- und Sicherheits-Gates

| Gate | Nachweis | Status bei Ausgabe |
|---|---|---|
| Referenz-Flash vs mitgelieferte Original-Buildimages | Bytegleiche Segmente, README | PASS (alte Archivdatei) |
| Originalquelle gegen diese Arbeitskopie | SHA-256 für jeden nicht redigierten Quellcode | PASS |
| C6/SDIO/USB/Partition-Konfiguration | Aus `sdkconfig.cloud-example` bzw. originaler Flashpartition | PASS als archivierte Konfiguration, NICHT als Hardwaretest |
| Zugriffsdaten aus Cloud-Arbeitskopie entfernt | Vier Kconfig-Schlüssel, lokales Manifest | PASS; weitere personenbezogene Daten nicht sicher ausgeschlossen |
| Native LINA-Neukompilierung | Echter GitHub Actions Windows ESP-IDF 6.1 P4 Build | OFFEN |
| WLAN/DHCP, C6, Logitech C170 auf Hardware | Reales P4-Log, Live-IP und UVC-Messung | OFFEN |
| Neuer Kamera-/Erkennungsalgorithmus | Reproduzierbare Messdaten, Regression und Negativtests | OFFEN |
| S3/Pneumatik-Sicherheit | Unverändert, keine Aktorfreigabe aus P4 | DESIGN-GATE |

Bei jedem fehlgeschlagenen Gate: Änderung nicht als erledigt markieren. Keine blinkenden Statusanzeigen als Nachweis interpretieren.
