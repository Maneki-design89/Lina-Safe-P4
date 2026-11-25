# V01 – Kameramodus und Stream-Lebensdauer

Die Änderungen basieren auf V01-Cross-Build-Commit `6964ed8`. Der Startpfad bleibt USB-Host, UVC-Treiber, WLAN, HTTP. Das Öffnen eines Kamerastreams erfolgt später auf Anforderung. Die Netzdiagnose aus 0.14.38 liefert keinen Gerätenachweis für eine falsche Reihenfolge. Dort können NVS-, PSRAM- oder JPEG-Initialisierungsfehler den Aufruf des Netzwerkstarts verhindern. Die dokumentierten C6-SDIO-Pins, Slot, Breite und Takt der beiden vorliegenden Konfigurationen sind gleich. WLAN-Quellcode, Abhängigkeiten und Konfiguration werden hier aus V01 verwendet.

## Änderungen

- Bei MJPEG mit 640 × 480 wird der Kamera ein Intervall um 66,67 ms angefordert, sofern ihr USB-Deskriptor den entsprechenden diskreten Wert oder Bereich anbietet. Andere Modi verwenden das bisherige Standardintervall. Das UVC-Log nennt die angeforderte und die ausgehandelte Bildrate. Frame-Puffer, URBs, USB-Host- und PSRAM-Einstellungen entsprechen V01.
- Jede HTTP-Stream-Anfrage hält eine Referenz auf ihr Kameragerät. Ein beendeter Client gibt sie frei. Die Kamera wird nach dem letzten Client gestoppt. Trifft ein neuer Client während dieses Stopps ein, wird die zuletzt angeforderte Auflösung anschließend erneut gestartet. Ein Deaktivierungsaufruf kann die Kamera stoppen, sobald keine Stream-Anfrage mehr offen ist. Die alte Frame-Queue wird weiterhin gemeinsam genutzt. Parallele Clients können sich die ankommenden Frames teilen.
- Entliehene Frames werden zum ursprünglichen Stream zurückgegeben. Schlägt das Schließen des UVC-Streams fehl, bleiben Treiberkontext und Queue bis zum erfolgreichen Schließen erhalten. Eine getrennte Kamera wird bis zum Ende ihrer offenen Clients als nicht verfügbar geführt. Erst dann kann ihre ID erneut verwendet werden.
- Der HTTP-Worker erhält den ursprünglichen Sende- oder Frame-Rückgabefehler. Eine Startanforderung für die bereits aktive Auflösung ist idempotent. Nicht angebotene Auflösungsindizes werden abgelehnt.

## Prüfnachweis

Der Hosttest mit den unveränderten ESP-Aufrufstellen und simuliertem Treiber prüfte diskrete und kontinuierliche USB-Intervalle, den Rückfall auf die Standardbildrate, V01-Pufferparameter, zwei HTTP-Clients einschließlich Deaktivierungsaufruf und erneutem Beitritt beim Stopp, Sendefehler, Startfehler des HTTP-Workers, ausstehende Frames und das verzögerte Schließen nach Abziehen. Die C-Hostprüfung lief mit ASan und UBSan. Die Quellenprüfung `python tools/verify_baseline.py --camera-stream-stability` bestätigte 1.382 unveränderte V01-Manifest-Einträge.

Am Gerät sind C6-Verbindung, tatsächliche UVC-Bildrate, Hotplug bei aktiven und inaktiven Streams sowie die Wirkung zweier gleichzeitiger Clients zu prüfen.

## ESP32-P4-Cross-Build

Der lokale Linux-Cross-Build von `71ed59c4f5d6e6493018888f527b0a8e22bfd0bc` bestand mit ESP-IDF v6.1 (`fff9895c82d744c7237be8847347bdd1b07c6643`) und RISC-V GCC 15.2.0. Der Build lief ohne Compilerwarnungen. Der erzeugte `sdkconfig` ist bytegleich mit dem Cloud-Beispiel. Komponenten-Lockdatei, Partitionen und Flash-Offsets entsprechen dem V01-Testbuild.

Die Test-App umfasst 901.808 Byte. In der Factory-Partition bleiben 634.192 Byte frei. SHA-256 der überprüften Test-App ist `3ba2d210d20e396355a5702bb1921838024a7531b6b06e1a3adab6eca06503fb`. Das erzeugte SPIFFS-Abbild umfasst 512.000 Byte. Die Testkonfiguration enthält Platzhalter. Es wurde nichts geflasht.

## Lokaler WLAN-Build mit `secrets.h`

Die vorhandene `secrets.h` nach `firmware/p4/main/secrets.h` kopieren. Anschließend in der ESP-IDF-6.1-Umgebung aus `firmware/p4` wie gewohnt `idf.py build` ausführen. Fehlt die lokale `sdkconfig` bei einem frischen Checkout mit Secret-Datei, legt CMake sie aus der V01-Vorlage an. Eine vorhandene oder ausdrücklich gewählte `sdkconfig` bleibt die Hardwarekonfiguration.

`LINA_WIFI_SSID` und `LINA_WIFI_PASSWORD` konfigurieren das Router-WLAN. `LINA_WIFI_AP_SSID` und `LINA_WIFI_AP_PASSWORD` konfigurieren den V01-Fallback-AP. Eine ältere Secret-Datei mit nur den Routerwerten kann die AP-Werte aus einer vorhandenen Geräte-`sdkconfig` verwenden. Bei einem frischen Checkout beide AP-Werte in dieselbe Secret-Datei eintragen. Die Vorlage liegt in `main/secrets.example.h`. Leere Routerwerte erlauben den bisherigen AP-only-Modus.

Git ignoriert `main/secrets.h`. Der Cloud-Testbuild verweigert eine vorhandene Secret-Datei. Eine lokal mit echten WLAN-Werten gebaute BIN enthält diese Werte.

Prüfung für Commit `0cba885` mit ESP-IDF 6.1 auf ESP32-P4:

- Ein frischer Checkout mit lokaler Testdatei und ohne `sdkconfig` baute mit der bytegleichen V01-Standardkonfiguration. Die Test-BIN enthielt die vier eigens erzeugten Testwerte.
- Nach Entfernen der Secret-Datei baute der Cloud-Testpfad ohne Compilerwarnungen und ohne diese Testwerte. Bei vorhandener Secret-Datei hatte derselbe Einstieg den Build abgelehnt.
- Erneutes Einsetzen der Datei wurde im bestehenden Build erkannt. Die lokale `sdkconfig` blieb bytegleich. Der Hosttest bestätigte zusätzlich die ältere Router-Datei mit AP-Werten aus der Geräte-`sdkconfig` und die Ablehnung unvollständiger Makropaare.
