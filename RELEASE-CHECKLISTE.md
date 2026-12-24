# KN Bitcoin Miner – Release-Checkliste v1.0

Stand: Etappe 10, Version **1.0.0** (2026-12-24, auf Kevins
Freigabe „Okay bring es zuende" abgeschlossen und PR #1 nach
grüner Windows-CI in `main` gemergt). Ehrlich dazu: Der praktische
Pool-Test mit akzeptierten Shares an einem echten Pool steht
weiterhin aus – er braucht Kevins Pool-/Wallet-Daten. Siehe
`RELEASE-NOTES-v1.0.0.md`.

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

## Was nach v1.0.0 noch offen ist

- [ ] **Praktischer Pool-Test** mit Kevins Pool-/Wallet-Daten:
  Verbindung zu einem echten Stratum-V1-Pool, akzeptierte Shares
  als Beleg (Screenshot/Log). Bis dahin ist Mining möglich, aber
  live nicht belegt.
- [x] **Merge** von PR #1 (`dev/v0.8-stabilitaet` → `main`) auf
  Kevins Freigabe in Etappe 10.
- [ ] **Tag `v1.0.0` und GitHub-Release** mit ZIP +
  `SHA256SUMS.txt`: Der Connector kann keine Tags/Releases
  erstellen, das muss Kevin manuell auf GitHub anlegen
  (Release-Notes: `RELEASE-NOTES-v1.0.0.md`).
- [ ] **`workflows`-Berechtigung** für die GitHub-App, damit die
  vorbereitete CI-Paketierung mit `SHA256SUMS.txt` im Artefakt
  gepusht werden kann (lokal committet, Push bisher 403).
- [ ] GPU-Kernel auf echter Hardware: Selbsttest + Mining auf
  mindestens einer echten GPU (bisher nur Host-Referenz/Mock).
- [ ] Optional: Installer (portable ZIP ist der v1.0-Stand).

## Release-Notes

Finale Fassung: `RELEASE-NOTES-v1.0.0.md` (inkl. ehrlicher
Grenzen: kein Live-Pool-Test, GPU-Hardware ungetestet, keine
Gewinnzusage). Für ein manuelles GitHub-Release diesen Text
übernehmen und die portable ZIP anhängen.
