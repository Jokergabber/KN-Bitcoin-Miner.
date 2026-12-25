# KN Bitcoin Miner

Version **1.0.1 (Entwicklung)**. Ehrlich dazu: Verbindung, Job-Empfang
und Autorisierung gegen einen echten Pool sind seit Etappe 12/13 auf
echter Hardware belegt; eine pool-akzeptierte Share steht noch aus
(Pool-Difficulty 10000 ist für eine CPU statistisch sehr hoch). C++20/Qt6/OpenSSL,
Windows 10/11 x64. Stratum-V1-CPU-Mining mit Pool-Profilen/Failover,
TLS, Temperatur-Sicherheitsstopp (fail-closed), Statistik, Benchmark
und experimenteller OpenCL-GPU-Erkennung/Selbsttest. Seit Etappe 14
zusätzlich ein **Monero-Modus (RandomX)** in derselben GUI (Coinwahl
oben): echte RandomX-Berechnungen über die offizielle
tevador/RandomX-Bibliothek, CryptoNote-Stratum
(login/job/submit/keepalived), Adressvalidierung mit Prüfsumme,
Temperaturschutz fail-closed wie bei Bitcoin. Seit Etappe 15
zusätzlich ein **Xelis-Modus (XelisHash v3)** und ein
**Dual-Modus (Monero + Xelis gleichzeitig, Thread-Aufteilung)**.

## Ehrliche Grenzen (bitte lesen)

- **Kein Gewinnversprechen.** CPU- und GPU-Mining sind gegenüber
  ASIC-Minern wirtschaftlich weit unterlegen. Stromkosten können jede
  Auszahlung übersteigen; der Ertrag kann null sein.
- **Pool-Test teilweise belegt:** Subscribe/Authorize/Job gegen einen
  echten Pool funktionieren (Etappe 12/13, echte Hardware). Eine
  pool-akzeptierte Share ist noch nicht belegt: Bei Difficulty 10000
  und ~4 MH/s liegt die erwartete Zeit bis zu einer Share bei
  ~115 Tagen (statistischer Mittelwert). Das Dashboard zeigt diese
  Erwartung und warnt; prüfe beim Pool Vardiff bzw. einen Port für
  niedrige Difficulty.
- **Einstellungen und Mausrad:** Scrollen ändert keine Einstellungen
  mehr. Spinboxen/Auswahlfelder ignorieren Mausrad-Ereignisse
  (Etappe 13); Werte ändern sich nur per Klick/Tastatur. Das
  Dashboard zeigt aktive Threads, Profil, Basis-/Effektiv-Limit und
  die aus dem Benchmark erwartete Hashrate, damit ein Limit nicht
  wie ein Hashrate-Fehler aussieht.
- **GPU:** OpenCL-Erkennung, Kernel-Selbsttest und GPU-Shares sind
  verdrahtet, GPU-Mining ist aber standardmäßig **aus** und bleibt
  ohne explizite Aktivierung, bestandenen Selbsttest auf dem Gerät
  und frischen GPU-Temperaturwert deaktiviert (fail-closed, CPU ist
  der Fallback). Auf echter GPU-Hardware noch ungetestet, keine
  Kompatibilitätszusage für bestimmte Grafikkarten.
- Finanzanzeigen sind Schätzungen aus deinen Eingaben
  (Leistung/Strompreis, optional Difficulty/BTC-Preis), keine
  Auszahlungs- oder Ertragszusage. Unbekannte Werte werden als
  unbekannt gezeigt statt erfunden.
- **Monero-Modus (Etappe 14):** Implementiert und automatisch
  getestet (Adressvalidierung inkl. Prüfsumme, Target/Difficulty,
  Job-Parsing, offizieller RandomX-Testvektor, lokaler Mock-Pool auf
  127.0.0.1 mit gültiger/abgelehnter Share). Ein echter Monero-
  Pool-Test steht noch aus. Fast-Mode baut ein ~2-GB-Dataset auf
  (dauert, braucht RAM), Light-Mode nutzt einen 256-MB-Cache und ist
  langsamer; Huge Pages werden versucht und fallen sonst zurück.
  RandomX-Bibliothek: tevador/RandomX v1.2.3 (die von Monero
  ausgelieferte Version), BSD-3-Clause-Lizenz, per CMake
  FetchContent gepinnt eingebunden. Ertrag ist klein, hängt von
  Pool-Difficulty, Gebühren, Kurs und Auszahlungsgrenze ab und kann
  unter den Stromkosten liegen – keine Gewinnzusage. Nur die
  öffentliche Monero-Adresse eintragen, niemals Seed-Phrase oder
  privaten Schlüssel (wird nirgends abgefragt/gespeichert).
- **Xelis-/Dual-Modus (Etappe 15):** Implementiert und automatisch
  getestet (offizielle XelisHash-v3-Testvektoren, Bech32-Adress-
  prüfung, lokaler Mock-Pool auf 127.0.0.1 mit gültiger/abgelehnter
  Share, Dual-Aufteilung und gemeinsamer Temperaturstopp). Ein
  echter Xelis-Pool-Test steht noch aus; das Adressfeld bleibt
  leer, bis eine Xelis-Wallet vorhanden ist. Xelis hat einen
  dünnen Markt – der Kurs und damit der Ertrag können schnell
  fallen, Stromkosten können ihn übersteigen, keine Gewinnzusage.
  Dual-Modus teilt die CPU auf zwei Coins auf und bringt dadurch
  keinen Mehrertrag; jeder Coin läuft langsamer als allein.
- **Scrollen ändert keine Einstellung** – das gilt auch für alle
  neuen Monero-/Xelis-/Dual-Felder (Spinboxen, Auswahlfelder und
  Slider ignorieren Mausrad-Ereignisse; Etappe 13–15).
- Kein Solo-Mining, kein Stratum V2, keine Payout-API.

## Installation (Windows, portable)

1. `KNMiner-windows-x64.zip` aus dem GitHub-Actions-Artefakt
   herunterladen und in einen Ordner entpacken (keine Installation,
   kein Autostart, keine versteckten Prozesse).
2. Optional Integrität prüfen: In der ZIP liegt `SHA256SUMS.txt`
   mit SHA256-Prüfsummen aller enthaltenen Dateien, z. B. in
   PowerShell: `Get-FileHash .\KNMiner.exe -Algorithm SHA256`.
3. `KNMiner.exe` starten. Qt-, OpenSSL- und TLS-Laufzeitdateien
   liegen im selben Ordner; nichts muss systemweit installiert
   werden.
4. Für den CPU-Temperatursensor muss LibreHardwareMonitor laufen,
   am besten mit aktiviertem Webserver (Standard
   `http://localhost:8085/data.json`). Host/Port und optional eine
   feste CPU-/GPU-Sensor-ID lassen sich in der GUI einstellen;
   „Sensor-Verbindung testen“ prüft die Verbindung und zeigt den
   verwendeten Sensor. WMI ist nur noch Fallback. Ohne frischen,
   plausiblen Temperaturwert bleibt Mining blockiert (fail-closed)
   – das ist Absicht.

## Pool und Wallet einrichten

1. Pool-Profil anlegen: Host, Port und TLS nach den Angaben deines
   Pools. TLS nur deaktivieren, wenn der Pool kein TLS anbietet –
   ohne TLS sind Worker/Passwort im Klartext unterwegs.
2. Als Worker deine **öffentliche** BTC-Empfangsadresse bzw. den vom
   Pool vorgegebenen Worker-Namen eintragen. **Niemals** private
   Schlüssel oder Seed-Phrasen eingeben – die App fragt nie danach.
3. Pool-Passwort eintragen (oft einfach `x`). Es wird **nicht**
   gespeichert, nicht exportiert und nicht ins Fehlerlog geschrieben;
   nach einem Neustart muss es ggf. erneut eingegeben werden.
4. Optional weitere Pool-Profile als Failover anlegen (Reihenfolge =
   Priorität). Bei Ausfall wechselt die App mit Wartezeit zum
   nächsten Pool und kehrt später zum Hauptpool zurück.
5. Mining startet ausschließlich per Klick auf **Mining starten**
   und nur mit sicherem Temperaturwert. Kein automatischer Start.
6. Bei Verbindungsproblemen hilft **Stratum-Debug ins Log**
   (Checkbox in der GUI): Ein- und ausgehende Pool-Nachrichten werden
   protokolliert, Passwort und Worker/Wallet dabei maskiert. Das Log
   unterscheidet eingereichte Shares von Shares, die der Pool
   tatsächlich akzeptiert hat. Nur Stratum V1 wird unterstützt –
   Host, Port und TLS müssen zum Stratum-V1-Endpunkt des Pools passen.
7. Fehlt die GPU-Temperatur, schreibt die GUI alle in `data.json`
   gefundenen Temperatursensoren ins Log (auch per Schaltfläche
   „Alle Temperatursensoren ins Log schreiben“). Läuft die GPU unter
   anderem Namen, kann ihre Sensor-ID als GPU-Sensor-ID eingetragen
   werden. Ohne GPU-Temperaturwert bleibt GPU-Mining deaktiviert.

## Einstellungen, Statistik, Fehlerlog

- Einstellungen (ohne Passwort) liegen im App-Config-Verzeichnis
  (`settings.txt`), Statistik in `statistics.txt`, das Fehlerlog in
  `knminer.log` (rotierend, max. ca. 1 MiB plus eine alte Datei,
  Passwort wird redigiert).
- Einstellungen lassen sich exportieren/importieren (Import wird
  validiert; Dateien mit Passwort werden abgelehnt) und auf
  Standardwerte zurücksetzen.
- Statistik-Export als CSV/JSON über die Dashboard-Schaltflächen.

## Sicherheit

- TLS mit Zertifikatsprüfung (VerifyPeer, TLS 1.2+); Zertifikatsfehler
  werden **nicht** ignoriert, die Verbindung wird getrennt.
- Pool-Nachrichten sind längenbegrenzt und werden validiert
  (Job-Felder, Difficulty, Session-Reihenfolge); kaputte oder
  überlange Nachrichten werden verworfen bzw. führen zum Failover.
- Temperaturgrenzen mit Sicherheitsstopp; veraltete/fehlende
  Sensordaten stoppen das Mining.
- Keine Umgehung von Sicherheitssoftware, kein Autostart, keine
  versteckten Hintergrundprozesse.

## Aus dem Quellcode bauen (Windows)

Visual Studio 2022 (C++), CMake, Qt 6 (MSVC 2022 64-bit) und OpenSSL
installieren, dann in einer passenden Entwickler-PowerShell:

```powershell
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
windeployqt --release build/Release/KNMiner.exe
```

Die Tests minen nicht und verbinden sich mit keinem echten Pool;
der Stratum-Mock-Test läuft nur gegen `127.0.0.1`.
`.github/workflows/windows-build.yml` baut die portable Windows-x64-
Version, führt die Tests aus und erzeugt die ZIP als Artefakt.
Die erweiterte Paketierung mit `SHA256SUMS.txt` liegt als
`scripts/package-windows.ps1` bei; die Übernahme in den
CI-Workflow ist vorbereitet, braucht aber die
`workflows`-Berechtigung der GitHub-App (Stand Etappe 8 offen).

## Entwicklung

Versionen: v0.8 Stabilität, v0.9 Leistung/Hardware/GUI,
v0.9.5 QA/Sicherheit/Paketierung, v1.0.0-rc1 Release-Kandidat
(Etappe 9), v1.0.0 (Etappe 10, Merge nach Kevins Freigabe),
v1.0.1 Entwicklung (Etappe 11 Temperaturfix über LHM `data.json`,
Etappe 12 robuster Stratum-Client + GPU-Sensor-Diagnose;
praktischer Pool-Test weiterhin offen). Siehe `CHANGELOG.md`,
`RELEASE-CHECKLISTE.md` und `RELEASE-NOTES-v1.0.0.md`.
