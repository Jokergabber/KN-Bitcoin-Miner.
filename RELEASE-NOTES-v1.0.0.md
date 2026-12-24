# KN Bitcoin Miner 1.0.0 – Release-Notes

Stand: 2026-12-24 (Etappe 10). Stratum-V1-Pool-Mining für Windows
10/11 x64 (C++20/Qt6/OpenSSL), portable ZIP ohne Installation,
kein Autostart, kein automatisches Mining.

## Funktionen

- Geführte deutsche Ersteinrichtung (Pool/Wallet/Worker) mit
  Wallet-Prüfsummenvalidierung (Base58Check, Bech32/Bech32m);
  private Schlüssel werden erkannt, abgelehnt und nie gespeichert.
- Mehrere Pool-Profile mit Priorität, Failover und Rückkehr zum
  Hauptpool; TLS mit Zertifikatsprüfung (VerifyPeer, TLS 1.2+),
  Reconnect mit Backoff, Schutz vor veralteten Shares.
- CPU-Mining mit Threads, Leistungsprofilen und Lastlimit,
  Benchmark, Dashboard mit Hashrate-Verlauf, Statistik
  (akzeptiert/abgelehnt/veraltet, Export CSV/JSON),
  Stromkosten- und Ertragsschätzung (Schätzung, keine Zusage).
- Experimentelles OpenCL-GPU-Mining: standardmäßig aus, nur nach
  expliziter Aktivierung, bestandenem Selbsttest auf dem Gerät und
  frischem GPU-Temperaturwert (fail-closed), CPU bleibt Fallback.
- Sicherheit: Temperatur-Sicherheitsstopp fail-closed (CPU/GPU),
  Pool-Nachrichten längenbegrenzt und validiert, Passwort wird
  nicht gespeichert/exportiert/geloggt, Fehlerlog mit
  Passwort-Redaktion, Einstellungen Export/Import mit Validierung.

## Getestet

- 12 automatisierte Tests lokal (`-DNDEBUG`) und in der
  Windows-CI: SHA-256d/Target, Mining-, App-, Pool-, Hardware-,
  GPU-, Statistik-, QA- und Wallet-Logik, Temperatur-Guard.
- Lokaler Stratum-Mock (nur 127.0.0.1): Subscribe → Authorize →
  set_difficulty → Notify → Submit; der Mock verifiziert Shares
  per SHA-256d gegen das Target. Gültige CPU- und GPU-Pfad-Shares
  (Host-Referenz statt echter GPU) wurden akzeptiert, eine
  ungültige Share abgelehnt.
- Windows-CI: Build (Qt6/OpenSSL), Tests und portable ZIP als
  Artefakt `KNMiner-windows-x64`.

## Ehrliche Grenzen / noch offen

- **Kein praktischer Pool-Test:** Es wurde noch nicht gegen einen
  echten Pool gemint; akzeptierte Shares an einem echten Pool sind
  nicht belegt. Dafür werden Pool-/Wallet-Daten des Benutzers
  gebraucht. Mining ist möglich (Pool/Wallet eintragen, Start
  bestätigen), der Live-Nachweis steht aus.
- **GPU auf echter Hardware ungetestet** (Kernel/Selbsttest/Mining
  bisher nur Host-Referenz und Mock); keine Kompatibilitätszusage
  für bestimmte Grafikkarten.
- **Keine Gewinnzusage:** CPU- und GPU-Mining sind gegenüber
  ASIC-Minern wirtschaftlich weit unterlegen; Stromkosten können
  jede Auszahlung übersteigen, der Ertrag kann null sein.
- Kein Solo-Mining, kein Stratum V2, keine Payout-API.
- Die CI-ZIP enthält noch keine `SHA256SUMS.txt`: Die vorbereitete
  Workflow-Änderung braucht die `workflows`-Berechtigung der
  GitHub-App. `scripts/package-windows.ps1` erzeugt die
  Prüfsummen-Datei lokal.
