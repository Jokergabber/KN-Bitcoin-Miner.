# Changelog

## Unreleased (v1.0.1 Entwicklung, Etappe 15)

- **Xelis-Modus (XelisHash v3):** Dritter Coin in derselben GUI.
  XelisHash v3 (seit Block 3.282.150 auf dem Xelis-Mainnet aktiv)
  ist aus der Algorithmus-Beschreibung selbst implementiert
  (ChaCha8-Scratchpad 544 KiB, AES-Runden-Seed, zufällige
  Speicherzugriffe, Blake3-Finalisierung) und gegen die
  offiziellen Testvektoren des xelis-project/xelis-hash-Repos
  (MIT) verifiziert – kein Code von dort kopiert. Xelis-Stratum
  nach docs.xelis.io (subscribe/authorize/set_difficulty/notify/
  submit/ping-pong, MinerWork 112 Bytes, Nonce big-endian),
  Bech32-Adressvalidierung (`xel:`, 63 Zeichen, Prüfsumme;
  Testnet/integrierte Adressen werden mit Erklärung abgelehnt).
  Pool-Vorschlag `de.xelis.herominers.com:1225`, Worker `LX15Pro`;
  das Adressfeld bleibt leer, bis Kevin eine Xelis-Wallet hat –
  keine Adresse erfunden, keine Seeds/Keys.
- **Dual-Modus (Monero + Xelis):** Zwei CPU-Coins gleichzeitig mit
  einstellbarer Thread-Aufteilung (Summe wird gegen die Hardware
  validiert), getrennte Pool-Verbindungen und getrenntes Dashboard
  je Coin (Hashrate, Difficulty/Share-Erwartung,
  eingereicht/akzeptiert/abgelehnt/veraltet getrennt).
  Gemeinsamer fail-closed Temperaturschutz stoppt beide, CPU-Limit/
  Profil gilt für beide zusammen. Ehrlicher GUI-Hinweis:
  Aufteilung bringt keinen Mehrertrag, jeder Coin läuft langsamer.
- **Scrollen ändert keine Einstellung:** Mausrad-Schutz gilt auch
  für alle neuen Xelis-/Dual-Felder inkl. Slider.
- **Tests:** 18 Tests gesamt (neu: `test_xelis_logic` mit
  offiziellen XelisHash-v3- und Blake3-Vektoren, Adress-/
  Protokoll-/Difficulty-Tests und Dual-Logik, `test_xelis_mock`
  mit lokalem Mock-Pool auf 127.0.0.1 – gültige Share durch
  Nachrechnen verifiziert und akzeptiert, ungültige abgelehnt).
  Ehrlich: Xelis- und Dual-Modus sind praktisch noch ungetestet
  (kein echter Pool-Test), Xelis hat einen dünnen Markt und der
  Kurs kann schnell fallen; keine Gewinnzusage.

## Etappe 14

- **Monero/RandomX-Modus in derselben GUI:** Coinwahl Bitcoin
  (SHA-256d, unverändert) vs. Monero (RandomX rx/0). Offizielle
  tevador/RandomX-Bibliothek v1.2.3 (BSD-3-Clause) per CMake
  FetchContent gepinnt; Light-Mode (256 MB Cache) und Fast-Mode
  (~2 GB Dataset, Huge Pages optional mit Rückfall), Threads/
  Profile/CPU-Limit und Temperaturschutz fail-closed wie bei
  Bitcoin, Hashrate in kH/s, Dashboard mit Difficulty und
  Share-Erwartung (Difficulty / Hashrate), eingereicht vs.
  pool-akzeptiert getrennt.
- **Monero-Protokoll:** CryptoNote-Stratum login (öffentliche
  Adresse als User, Workername als Passwortfeld), job-Notifications
  (blob/job_id/target/seed_hash/algo), submit (Nonce an Blob-Bytes
  39–42 little-endian, Target-Vergleich little-endian), keepalived,
  Reconnect mit Backoff, Stale-Schutz bei Jobwechsel,
  Debug-Log mit maskierter Adresse. Adressvalidierung: 95 Zeichen
  Base58-Blockdekodierung + Keccak-256-Prüfsumme + Präfix
  (Standard/Subaddress; integrierte Adressen werden mit Erklärung
  abgelehnt). Einstellungen (Coin, Pool, Adresse, Worker, Modus)
  werden persistiert; keine Passwörter/Keys/Seeds.
- **Scrollen ändert keine Einstellung:** Mausrad-Schutz aus
  Etappe 13 gilt auch für alle neuen Monero-Felder inkl. Slider.
- **Tests:** 16 Tests gesamt (neu: `test_monero_logic` mit
  Adress-/Target-/Job-/Protokoll-Tests und offiziellem
  RandomX-Testvektor, `test_monero_mock` mit lokalem Mock-Pool auf
  127.0.0.1 – gültige Share akzeptiert, ungültige abgelehnt).
  Ehrlich: echter Monero-Pool-Test und pool-akzeptierte
  Monero-Share stehen noch aus; keine Gewinnzusage, Stromkosten
  können den Ertrag übersteigen.

## Etappe 13

- **Hardware-Test Etappe 12 bestätigt:** Stratum funktioniert gegen
  Kevins echten Pool (Job `mining.notify`, Pool-Difficulty 10000,
  Authorize `result:true`, „Autorisierung ok“). Akzeptierte Share
  steht aus: erwartete Zeit bei Difficulty 10000 und 4,3244 MH/s
  ca. 115 Tage (statistischer Mittelwert, keine Zusage).
- **Hashrate-Diskrepanz erklärt:** Mining zeigte ~0,85 MH/s statt
  Benchmark 4,3244 MH/s. Ursache war kein Scanner-Fehler, sondern
  ein unbemerkt verstelltes CPU-Limit (30 % aktiv bei ~47 °C, also
  kein Thermal-Throttling; bei 100 % Limit maß Kevin 4,13–4,24 MH/s,
  nahe Benchmark). Einstellungen änderten sich beim Scrollen:
  Mausrad über Spinboxen in der Scrollfläche verstellte Werte
  (LHM-Port 8085 → 8091, GPU-Stopp 80 → 66 °C, GPU-Last 96 → 70–86 %,
  CPU-Limit). **Fix:** Alle Spinboxen/Auswahlfelder ignorieren
  Mausrad-Ereignisse; Scrollen scrollt die Seite, Werte ändern sich
  nur per Klick/Tastatur.
- **Dashboard-Erklärung:** Aktive Threads, Profil, Basis- und
  Effektiv-Limit (inkl. Temperatur-Drosselung) und die aus dem
  gespeicherten Benchmark erwartete Hashrate werden angezeigt.
  Aktuelle Hashrate wird mit dem echten Messintervall berechnet
  statt pauschal 1 s anzunehmen.
- **Scanner optimiert (gleiche Engine für Mining und Benchmark):**
  Midstate des ersten Header-Blocks + zwei SHA-256-Kompressionen pro
  Nonce über OpenSSL `SHA256_Transform` (SHA-NI) statt EVP-Kontext-
  Kopie pro Nonce. In der Build-VM relativ gemessen: 2,24 → ~6,8 MH/s
  (1 Thread). Exakte Hashzählung auch an der Nonce-Grenze
  (`scan_counted`), Batch 8192. Korrektheit über Genesis-Vektor,
  Target-Byteordnung und OpenSSL-Vergleich in den Tests gepinnt.
- **Difficulty-UX:** Dashboard zeigt Pool-Difficulty und erwartete
  Zeit bis zu einer Share (Difficulty × 2^32 / Hashrate) mit
  Warnung bei unrealistischer Erwartung (> 7 Tage) und Hinweis auf
  Vardiff/Niedrig-Difficulty-Port des Pools (Pool wird nicht geraten).
  Eingereicht vs. pool-akzeptiert bleibt getrennt.
- **LHM-Port-UX:** Feld zeigt „Standard: 8085“; bei nicht erreichbarem
  Server nennt die Meldung den konkreten Prüfpunkt (Standard-Port
  bzw. LHM-Webserver). Der Port wird nie automatisch gewechselt;
  fail-closed bleibt.
- **Tests:** Alle 14 Tests lokal mit `-DNDEBUG -Wall -Wextra`
  bestanden, keine Warnungen; neue Checks für Share-ETA, Duty-
  Erklärung/erwartete Hashrate, Port-Validierung/Hinweis und exakte
  Hashzählung. Kein Mining/keine Pool-Verbindung in dieser Etappe.

## Unreleased (v1.0.1 Entwicklung, Etappe 12)

- **Hardware-Test Etappe 11 bestätigt:** CPU-Temperatur über LHM
  `data.json` funktioniert auf Kevins LX15 Pro (46,8 °C, Sensor
  „Core (Tctl/Tdie)“), Benchmark 4,3244 MH/s mit 13 Threads,
  GPU gfx90c erkannt (6,1 GiB, 8 CU, OpenCL 2.0). GPU-Temperatur-
  sensor fehlt weiterhin (7 Temperatursensoren in `data.json`,
  keiner davon GPU) – GPU-Mining bleibt deaktiviert.
- **Stratum-Fehler behoben:** Der Miner meldete dauerhaft
  „Subscribe-Antwort ungültig oder unerwartet“ und reconnectete
  endlos. Ursachen im alten Inline-Parser: String-Request-IDs wurden
  verworfen, `error:false` zählte als Fehler, `mining.subscribe`
  ging mit leeren Parametern raus (manche Pools lehnen das ab),
  nur die exakte Antwort-ID wurde akzeptiert, und asynchrone
  Pool-Nachrichten/Server-Requests waren nicht sauber getrennt.
  Der lokale Mock war zu brav, um das zu zeigen.
- Neue pure Logik `stratum_logic.h`: tolerantes, begrenztes Parsen
  echter Pool-Antwortformen (Standard-/Null-/Objekt-Subscribe,
  ExtraNonce1 mit `0x`/Großschreibung/ungerader Länge, Größe als
  String bis 32 Byte, `error` als null/false/Array/Objekt),
  Zuordnung per Request-ID, Benachrichtigungen unabhängig von
  Antworten, `client.get_version`/`show_message`/`reconnect`
  (kein Folgen auf fremde Hosts), `mining.set_extranonce`,
  unbekannte Methoden werden geloggt statt abzubrechen.
  Subscribe sendet jetzt den User-Agent `KNMiner/1.0.1`.
- **Stratum-Debug-Modus** (Checkbox, gespeichert): ein-/ausgehende
  Nachrichten maskiert ins Log (Passwort nie, Worker/Wallet
  gekürzt). Fehlermeldungen nennen jetzt Grund und empfangene
  Nachricht (gekürzt/redigiert) plus Prüfpunkte Host/Port/TLS/
  Stratum V1.
- **GPU-Temperatur-Diagnose:** Alle Temperatursensoren aus
  `data.json` werden mit ID/Name/Wert/Hardware/Klassifikation
  erfasst und bei fehlendem GPU-Sensor ins Log geschrieben
  (Schaltfläche zum erneuten Schreiben). Integrierte AMD-GPUs
  (`/gpu-amd/…`, `/amdgpu/…`, Radeon-/Graphics-Hardware) werden
  erkannt; eine manuell eingetragene Sensor-ID darf jetzt jeden
  gelieferten Sensor benennen. Keine erfundenen Werte, Sperre bei
  fehlenden/veralteten Daten bleibt. AMD ADL wurde geprüft, aber
  nicht eingebaut (versionsabhängige ABI, ohne Testhardware zu
  riskant) – LHM bleibt die unterstützte Quelle.
- **QA:** Neuer Test `test_stratum_logic` (simulierte echte
  Pool-Antworten, Fragmentierung byteweise, mehrere Zeilen/CRLF,
  Benachrichtigungen vor Subscribe-Antwort), Stratum-Mock um
  diese Formen erweitert, LHM-Tests um Sensorliste/manuelle ID/
  integrierte GPU ergänzt. GUI zählt jetzt eingereichte Shares
  getrennt von pool-akzeptierten. SHA-256d-Genesis-Vektor und
  Benchmark-Formel erneut verifiziert.
- **Nicht praktisch getestet:** Verbindung zu Kevins echtem Pool
  (Host/Port hier unbekannt) und GPU-Temperatur auf seiner
  Hardware. Kein Mining und keine echte Pool-Verbindung in dieser
  Etappe; der nächste Hardware-Test zeigt, ob Subscribe/Authorize
  jetzt durchlaufen (Debug-Log hilft bei der Diagnose).

## Unreleased (v1.0.1 Entwicklung, Etappe 11)

- **CPU-Temperaturfehler behoben:** Ursache war, dass der Miner die
  Temperatur nur per PowerShell/WMI (`root/LibreHardwareMonitor`)
  abfragte. Auf Kevins LX15 Pro (Ryzen 7 5825U) lieferte WMI nichts,
  obwohl der LibreHardwareMonitor-Webserver
  `http://localhost:8085/data.json` den Sensor
  `/amdcpu/0/temperature/2` („Core (Tctl/Tdie)“, `55,1 °C`) meldete –
  GUI: „Sensor fehlt (-1 °C)“, Mining fail-closed blockiert.
- Neue pure Logik `lhm_logic.h` (ohne Qt, ohne JSON-Abhängigkeit):
  rekursive `Children`-Auswertung, deutsches Dezimalkomma und
  Dezimalpunkt, Unicode-°C, CPU-Sensor-Priorität AMD/Intel
  (Tctl/Tdie, CPU Package, Core Max …), GPU-Sensoren
  (Hot Spot, GPU Core …), Plausibilitätsprüfung und klare Status
  (nicht erreichbar / kein Sensor / ungültiger Wert / veraltet).
  Neuer Test `test_lhm_logic` mit Kevins bestätigtem Sensor als
  Regressionstest (55,1 °C), Intel-/GPU-Beispielen und
  Fail-closed-Fällen.
- GUI: `data.json` ist jetzt die primäre Quelle (HTTP-Timeout
  2,5 s, Antwort größenbegrenzt), WMI nur noch Fallback.
  LibreHardwareMonitor-Host/Port und optionale feste CPU-/GPU-
  Sensor-ID sind einstellbar und werden gespeichert; Anzeige des
  verwendeten Sensors mit Quelle plus Verbindungstest-Button.
  Ohne frischen plausiblen Wert bleibt Mining blockiert.
- Version ehrlich **1.0.1 (Entwicklung)** in GUI/EXE/CMake/README.
  **Nicht praktisch getestet:** der Fix auf Kevins echter Hardware
  (dafür ist der neue Build dort zu starten), echter Pool-Test und
  GPU-Mining auf echter Hardware bleiben offen. Kein Mining,
  keine Pool-Verbindung in dieser Etappe.

## 1.0.0 (2026-12-24, Etappe 10)

- Version 1.0.0-rc1 -> **1.0.0** (GUI, EXE-Versionsinfo, CMake,
  README) auf Kevins Freigabe („Okay bring es zuende"). Merge von
  PR #1 (`dev/v0.8-stabilitaet` -> `main`) nach grüner Windows-CI.
- `RELEASE-NOTES-v1.0.0.md` finalisiert, `RELEASE-CHECKLISTE.md`
  auf den Abschlussstand gebracht.
- **Ehrlich offen:** Es wurde weiterhin **nicht** gegen einen
  echten Pool gemint; akzeptierte Shares sind nur gegen den
  lokalen Stratum-Mock belegt. Der praktische Pool-Test braucht
  Kevins Pool-/Wallet-Daten. GPU auf echter Hardware ungetestet.
  Keine Gewinnversprechen (CPU/GPU vs. ASIC).

## Unreleased (v1.0.0-rc1 Release-Kandidat, Etappe 9)

- Wallet-Validierung als pure Logik (`wallet_logic.h`,
  `test_wallet_logic`): Base58Check (P2PKH/P2SH, Mainnet/Testnet)
  und Bech32/Bech32m (SegWit v0, Taproot v1) mit echten
  Prüfsummen und bekannten Testvektoren. Private Schlüssel
  (WIF, xprv, rohes Hex, Seed-Phrase) werden erkannt, abgelehnt
  und nie gespeichert. Worker = Wallet + optional `.Workername`
  wird zusammengesetzt und geprüft; GUI warnt bei ungültiger
  Adresse und blockiert den Start, reines Pool-Konto
  (`account.worker`) nur mit ausdrücklicher Bestätigung.
- Ersteinrichtung deutsch: geführter Dialog Pool/Wallet/Worker
  mit Validierung (erscheint automatisch, wenn nichts
  konfiguriert ist), klarer Hinweis, dass Mining nie automatisch
  startet, plus Stromkosten-/ASIC-Realität ohne Gewinnversprechen.
  Jeder Start braucht zusätzlich eine ausdrückliche Bestätigung
  mit Pool, Worker und Stromkosten.
- GPU-Shares verdrahtet: GPU-Worker (OpenCL-Scan-Batch, eigener
  ExtraNonce2-Bereich) läuft nur nach expliziter Aktivierung,
  bestandenem Selbsttest auf dem Gerät und frischem
  GPU-Temperaturwert (LibreHardwareMonitor, fail-closed);
  Einreichung über denselben Submit-Pfad mit denselben Guards wie
  die CPU plus GPU-Freigabe. Mock-Test um GPU-Submit-Pfad
  erweitert (Host-Referenz statt echter GPU, ehrlich markiert).
  Kernel wird je Batch neu kompiliert; auf echter GPU-Hardware
  noch ungetestet.
- Version ehrlich als **1.0.0-rc1 (Release-Kandidat – echter
  Pool-Test ausstehend)** in GUI/EXE/CMake gekennzeichnet;
  `RELEASE-CHECKLISTE.md` mit getesteten Punkten, Blockern
  (echter Pool-Test, Merge, Tag/Release, `workflows`-
  Berechtigung) und Release-Notes-Entwurf. Keine v1.0-Behauptung
  ohne praktischen Pool-Test.


## Unreleased (v0.9.5 QA/Sicherheit/Paketierung, Etappe 8)

- QA/Sicherheits-Review der kritischen Pfade, gefundene Punkte behoben:
  Pool-Zeilen jetzt längenbegrenzt (64 KiB, sonst Trennung/Failover
  statt unbegrenztem Puffer), JSON-ID/Parameter/Methodenname validiert,
  Difficulty-Bereich begrenzt, Job-Felder längenbegrenzt
  (job_id/coinbase/Merkle-Branches), offene Submit-Anfragen begrenzt,
  Submit-ID-Overflow behoben, Difficulty wird bei Poolwechsel
  zurückgesetzt, Einstellungen/Statistik/Sensor-Ausgabe größenbegrenzt,
  Host/Worker/Poolname mit Steuerzeichen werden verworfen.
- TLS explizit: Zertifikatsprüfung (VerifyPeer), TLS 1.2+, TLS-Fehler
  werden protokolliert und die Verbindung getrennt (nie ignoriert).
- Fehlerlog in GUI (max. 500 Zeilen) und Datei `knminer.log`
  (rotierend, ca. 1 MiB + eine alte Datei), mit Zeitstempel,
  Steuerzeichen-Bereinigung und Passwort-Redaktion.
- Einstellungen exportieren/importieren (validiert, Import mit
  Passwort wird abgelehnt, Passwort wird nie exportiert) und
  Standardwerte wiederherstellen.
- Benchmark-Thread wird nicht mehr detached gestartet (sauberer
  Shutdown, kein Zugriff auf zerstörte GUI).
- Lokaler Stratum-Mock-Test (`test_stratum_mock`, nur 127.0.0.1, kein
  echter Pool, kein echtes Mining): Subscribe/Authorize/
  set_difficulty/Notify/Submit, Mock verifiziert die Share per
  SHA-256d gegen das Target und akzeptiert nur die gültige;
  ungültige Share wird abgelehnt. Plus QA-/Fuzz-Tests
  (`test_qa_logic`) für Parser, Log-Redaktion und Import.
- Paketierung: Version 0.9.5 in GUI, EXE-Versionsinfo und CMake;
  `scripts/package-windows.ps1` erzeugt die portable ZIP mit
  README/CHANGELOG, `SHA256SUMS.txt` (Prüfsummen aller Dateien) und
  TLS-Plugin-/OpenSSL-Prüfung. Die gleiche Änderung am CI-Workflow
  ist lokal vorbereitet, konnte aber nicht gepusht werden: Der
  GitHub-App fehlt die `workflows`-Berechtigung (403). Bis dahin
  erzeugt die CI die ZIP wie bisher ohne Prüfsummen-Datei.
- README komplett auf Deutsch (Installation, Pool/Wallet,
  Sicherheit, ehrliche Grenzen CPU/GPU vs. ASIC).

## Unreleased (v0.9 in Entwicklung, Zweig `dev/v0.8-stabilitaet`, PR #1 offen)

Basis: `fix/sha256d-target-windows-ci` @ `da993d7` (v0.7-Stand + Windows-CI).
Vor den Aenderungen wurde ein verifiziertes lokales Backup erstellt
(Mirror + Git-Bundle + ZIPs + SHA256, Wiederherstellung getestet).

- Tests: `assert()` durch explizite `CHECK`-Pruefungen ersetzt. Grund:
  `assert` wird im Release-Build (NDEBUG, Windows-CI) herauskompiliert, die
  Tests liefen dort leer durch. Zusaetzliche Grenzfaelle (scan-Kapazitaet,
  nullptr, count=0; Thermal NaN-Grenze, >120 °C). Lokal mit `-DNDEBUG`
  ausgefuehrt und per Mutanten-Test verifiziert (Fehler => Exit 1).
- Stratum-Submit-Guard: Ein Share wird nur gesendet, wenn die Sitzung
  angefordert und autorisiert ist, der Temperatur-Sensor frisch/sicher meldet,
  der Socket verbunden ist und der Job noch der aktuelle ist. Sonst wird der
  Share als veraltet/verworfen gezaehlt statt gesendet.
- `mining.set_difficulty`: Wert wird validiert (endlich, > 0) und die Worker
  werden mit dem neuen Target neu gestartet.
- `mining.notify`: Hex-Laengen werden geprueft (prevhash und Merkle-Branches
  je 64 Zeichen, version/bits/ntime je 8); ungueltige Nachrichten werden
  verworfen statt still fehlzuschlagen.

- Pure Logik extrahiert (`mining_logic.h`, ohne Qt): Hex-Validierung/-Konvertierung,
  SHA-256d, Merkle-Root, ExtraNonce2-Kodierung mit Overflow-Schutz statt
  stillem Wrap, Job-Validierung, 76-Byte-Header-Aufbau in Stratum-Byteordnung,
  Subscribe-Validierung, Session-Zustandsautomat und Submit-Klassifizierung.
  Neuer Unit-Test `test_mining_logic` (CTest `mining_logic`) mit unabhaengig
  berechneten Vektoren; lokal mit `-DNDEBUG` bestanden, ebenso die drei
  bestehenden Tests.
- Stratum-Haertung: `mining.authorize` wird erst nach erfolgreichem
  `mining.subscribe` gesendet (vorher beides sofort); Mining nur im Zustand
  „autorisiert". Doppelte/unerwartete Subscribe-/Authorize-Antworten werden
  verworfen. Fehlerantworten (`error`) bei Subscribe/Authorize/Submit werden
  ausgewertet und protokolliert; ein Share zaehlt nur mit `result=true` ohne
  Fehler als akzeptiert, Fehler/ungueltige Ergebnisse als abgelehnt.
  Kaputte JSON-Nachrichten und unbekannte Pool-Nachrichten werden verworfen
  bzw. ignoriert und protokolliert statt still fehlzuschlagen.
  `mining.notify` prueft zusaetzlich Typen (job_id String, Branches Array aus
  Strings, clean_jobs Bool).

- Etappe 4: Einstellungen werden dauerhaft gespeichert/geladen (Pool, Worker,
  Threads/Profil, TLS, Reconnect, Temperaturgrenze, Leistung/Strompreis) mit
  Validierung und sicheren Defaults; das Pool-Passwort wird nicht gespeichert.
  Pure Logik in `app_logic.h` (ohne Qt) mit Unit-Tests: Settings-Roundtrip,
  ungueltige Werte, fehlende Datei, Reconnect-Backoff (1 s bis max. 64 s),
  Thermal-Entscheidung (veraltete Sensordaten = fail-closed) und
  Statistik-Grundlage (akzeptiert/abgelehnt/veraltet, Durchschnitts-Hashrate,
  Laufzeit in der GUI). Reconnect nutzt jetzt die getestete Backoff-Funktion,
  der Temperatur-Guard die getestete Stale-Pruefung.

- Etappe 5: Mehrere Pool-Profile (Name, Host, Port, TLS, Worker, Prioritaet,
  Aktiv-Flag) in den Einstellungen, abwaertskompatibel zum Etappe-4-Format
  (alte Einzelpool-Datei wird zu „Pool 1"); Validierung verwirft ungueltige
  Profile und doppelte Namen, Passwoerter werden weiterhin nicht gespeichert.
  Failover als pure Zustandsmaschine (`PoolFailover` in `app_logic.h`, ohne
  Qt): Bei Verbindungs-/Autorisierungsfehler, Timeout (15 s ohne
  Autorisierung) oder Verbindungsabbruch geht es mit Backoff zum naechsten
  aktivierten Pool nach Prioritaet, Rueckkehr zum Hauptpool nach
  konfigurierbarer Zeit (Standard 10 Min, 0 = nie); jeder Poolwechsel erhoeht
  die Session-Generation, Shares der alten Sitzung zaehlen als veraltet.
  GUI: Profil-Auswahl, Pool hinzufuegen/entfernen, Anzeige des aktiven Pools.
  Neuer Unit-Test `test_pool_logic` (CTest `pool_logic`); lokal mit
  `-DNDEBUG` alle 6 Tests bestanden. Kein praktischer Pool-/Failover-Test
  gegen echte Pools.

- Etappe 6 (v0.9-Start): CPU-Erkennung (Hersteller/Modell, physische und
  logische Kerne, Befehlssaetze inkl. SHA-NI/AVX2; Windows per CPUID +
  GetLogicalProcessorInformationEx, Linux per /proc/cpuinfo, pure
  Auswertungslogik in `hardware_logic.h`/`cpu_detect.h` mit Unit-Tests).
  Ehrlich: Es gibt keinen eigenen SHA-NI-Codepfad; der Scanner nutzt
  OpenSSL EVP, das intern Hardwarebeschleunigung waehlen kann.
  Benchmark-Modus in der GUI: zeitlich begrenzter lokaler SHA-256d-Test
  ohne Pool (ausdruecklich kein Mining), 1 Thread vs. gewaehlte
  Thread-Anzahl, Ergebnis in MH/s mit Skalierung, bestes Ergebnis wird in
  den Einstellungen gespeichert. Leistungsprofile steuern jetzt Threads
  UND ein CPU-Duty-Limit (Energiesparen 1 Thread/50 %, Ausgewogen halbe
  Threads/75 %, Leistung alle/100 %, Manuell einstellbar); nahe der
  Temperaturgrenze wird die Duty stufenweise reduziert (75/50/25 %),
  unsichere Sensorwerte bleiben fail-closed. Dashboard-Grundlage
  (deutsch, Dark Mode): Hashrate aktuell/Durchschnitt/Maximum, Laufzeit,
  Verbindungsstatus, aktiver Pool, Shares, CPU-Info und aktives CPU-Limit.
  Neuer Unit-Test `test_hardware_logic`; lokal mit `-DNDEBUG` alle
  7 Tests bestanden. Benchmark-Werte sind nur die jeweils gemessenen
  Werte des Rechners, keine versprochenen Hashraten.


- Etappe 7 (v0.9 weiter): GPU-Erkennung ueber dynamisch geladenes OpenCL
  (kein hartes Linken, App startet auch ohne OpenCL/GPU, CPU-Fallback
  immer): Plattformen/Geraete mit Name, Hersteller, Speicher, Compute
  Units und OpenCL-Version in der GUI. OpenCL-SHA-256d-Kernel als Quelle
  plus Host-Referenz derselben Logik (`gpu_logic.h`), gegen OpenSSL und
  den CPU-Scanner mit Testvektoren verifiziert (inkl. Genesis-Header);
  auf echter GPU ist der Kernel damit noch NICHT praktisch getestet.
  GPU-Selbsttest in der GUI kompiliert den Kernel auf dem Geraet und
  prueft das Ergebnis gegen die Referenz (lokal, kein Mining).
  GPU-Mining ist standardmaessig AUS, separat aktivierbar, mit
  Temperatur-/Lastgrenzen als getesteter fail-closed Logik; ohne
  bestandenen Selbsttest und frischen GPU-Temperaturwert bleibt die GPU
  aus, GPU-Shares werden in dieser Etappe noch nicht eingereicht.
  Hashrate-Verlauf als Ringpuffer (pure Logik + Tests) mit
  Verlaufsgraph im Dashboard (Qt-Zeichnen, keine neue Abhaengigkeit).
  Finanzen ehrlich: Stromkosten pro Tag/Monat aus Leistung und Preis,
  theoretische Ertragsschaetzung nur mit eingetragener
  Netzwerk-Difficulty/Blockbelohnung (EUR nur mit eingetragenem
  BTC-Preis), klar als Schaetzung ohne Gewinn-/Auszahlungsversprechen
  gekennzeichnet; unbekannte Werte ergeben keine Schaetzung.
  Statistik wird lokal persistiert (Shares, Hashes, Laufzeit,
  Sitzungen, Benchmark-Bestwert, keine Zugangsdaten) und kann als
  CSV/JSON exportiert werden. Neue Unit-Tests `test_gpu_logic` und
  `test_stats_logic`; lokal mit `-DNDEBUG` alle 9 Tests bestanden.
  In der Entwicklungsumgebung wurde die OpenCL-Bibliothek geladen, aber
  keine GPU-Plattform gefunden (sauberer Fallback, keine GPU-Aussage).

Nicht verifiziert: GUI-Build lokal (in der Entwicklungsumgebung kein Qt6
vorhanden; Windows-CI prueft den Build), Pool-Verbindung, akzeptierte
Shares. Kein Mining ausgefuehrt.

## v0.7

- CPU-only Stratum-V1-Prototyp (Qt6-GUI, SHA-256d-Scanner, Temperatur-Guard,
  TLS, Reconnect, Leistungsprofile als Thread-Anzahl, Stromkosten-Schaetzung).
- SHA-256d-Target-Vergleich in korrekter Byte-Reihenfolge, Nonce-Grenze bei
  `UINT32_MAX`, Genesis-Testvektor.
- Windows-GitHub-Actions-Build mit Qt/OpenSSL-Deployment und ZIP-Artefakt
  `KNMiner-windows-x64`.
