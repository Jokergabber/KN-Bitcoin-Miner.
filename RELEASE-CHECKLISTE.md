# KN Bitcoin Miner – Release-Checkliste v1.0

Stand: Etappe 9, Version **1.0.0-rc1 (Release-Kandidat)**.
Das ist **noch nicht v1.0**: Der praktische Pool-Test mit akzeptierten
Shares steht aus. Erst wenn alle Punkte unten abgehakt sind, wird die
Version auf 1.0.0 gesetzt und ein Release veröffentlicht.

## Was getestet ist

- [x] Unit-Tests (lokal mit `-DNDEBUG` und in der Windows-CI):
  SHA-256d/Target, Mining-Logik (Merkle, ExtraNonce2, Session,
  Submit-Klassifikation), App-/Pool-/Hardware-/GPU-/Statistik-/
  QA-Logik inkl. Fuzz-artiger Parser-Tests, Temperatur-Guard.
- [x] Wallet-Validierung (`test_wallet_logic`): Base58Check
  (P2PKH/P2SH) und Bech32/Bech32m (SegWit v0, Taproot v1) mit
  bekannten Testvektoren und Prüfsummen; private Schlüssel
  (WIF/xprv/Hex/Seed-Phrase) werden abgelehnt und nie gespeichert.
- [x] Lokaler Stratum-Mock (`test_stratum_mock`, nur 127.0.0.1):
  Subscribe → Authorize → set_difficulty → Notify → Submit;
  der Mock verifiziert Shares per SHA-256d gegen das Target.
  CPU-Share akzeptiert, ungültige Share abgelehnt, GPU-Share
  (Host-Referenz statt echter GPU, eigener ExtraNonce2-Bereich)
  akzeptiert; GPU-Submit-Guards blockieren ohne Aktivierung,
  Selbsttest, frische Temperatur, Autorisierung oder bei vollem
  Pending-Limit.
- [x] Windows-CI: Build (Qt6/OpenSSL), Tests, portable ZIP als
  Artefakt `KNMiner-windows-x64`.
- [x] Ersteinrichtung deutsch mit Validierung; Mining startet nie
  automatisch, nur über Start-Button mit Bestätigung.
- [x] GPU-Shares verdrahtet, aber fail-closed: nur nach expliziter
  Aktivierung, bestandenem GPU-Selbsttest auf dem Gerät und
  frischem GPU-Temperaturwert (LibreHardwareMonitor); gleiche
  Submit-Guards wie CPU, CPU bleibt Fallback.

## Was noch fehlt für v1.0 (Blocker)

- [ ] **Praktischer Pool-Test** mit Kevins ausdrücklichem Go und
  seinen Pool-/Wallet-Daten: Verbindung zu einem echten
  Stratum-V1-Pool, akzeptierte Shares als Beleg (Screenshot/Log),
  danach erst Version 1.0.0.
- [ ] **Merge** von PR #1 (`dev/v0.8-stabilitaet` → `main`) – erst
  auf Kevins Wort.
- [ ] **Tag und GitHub-Release** mit ZIP + `SHA256SUMS.txt`
  (Connector kann keine Tags erstellen; Release erst nach
  Pool-Test und Merge).
- [ ] **`workflows`-Berechtigung** für die GitHub-App, damit die
  vorbereitete CI-Paketierung mit `SHA256SUMS.txt` im Artefakt
  gepusht werden kann (lokal committet, Push bisher 403).
- [ ] GPU-Kernel auf echter Hardware: Selbsttest + Mining auf
  mindestens einer echten GPU (bisher nur Host-Referenz/Mock).
- [ ] Optional: Installer (portable ZIP ist der v1.0-Stand).

## Release-Notes-Entwurf v1.0 (erst nach Pool-Test verwenden)

> **KN Bitcoin Miner 1.0.0** – Stratum-V1-Pool-Mining für Windows
> 10/11 x64 (C++20/Qt6/OpenSSL), portable ZIP ohne Installation.
>
> - Geführte Ersteinrichtung (Pool/Wallet/Worker) mit
>   Wallet-Prüfsummenvalidierung (Base58Check, Bech32/Bech32m);
>   private Schlüssel werden abgelehnt und nie gespeichert.
> - Mehrere Pool-Profile mit Failover und Rückkehr zum Hauptpool,
>   TLS mit Zertifikatsprüfung, Reconnect mit Backoff.
> - CPU-Mining mit Threads/Profilen/Lastlimit, Benchmark,
>   Dashboard mit Hashrate-Verlauf, Statistik (akzeptiert/
>   abgelehnt/veraltet), Stromkosten- und Ertragsschätzung
>   (Schätzung, keine Zusage).
> - Experimentelles OpenCL-GPU-Mining (Standard aus, nur nach
>   Selbsttest + frischem Temperaturwert), CPU-Fallback.
> - Sicherheit: Temperatur-Sicherheitsstopp fail-closed (CPU/GPU),
>   kein Autostart, kein automatisches Mining, Passwort wird nicht
>   gespeichert, Fehlerlog mit Passwort-Redaktion.
>
> **Ehrliche Grenzen:** CPU/GPU-Mining ist gegenüber ASICs
> wirtschaftlich weit unterlegen; Stromkosten können jede
> Auszahlung übersteigen. Keine Gewinnzusage. Kein Solo-Mining,
> kein Stratum V2.
>
> **Praktischer Test:** [Pool, Datum, akzeptierte Shares hier
> eintragen – erst nach dem echten Test, nichts erfinden.]
