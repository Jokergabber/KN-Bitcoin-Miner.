# Changelog

## Unreleased (v0.8, in Arbeit, lokaler Zweig `dev/v0.8-stabilitaet`)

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

Nicht verifiziert: GUI-Build (in der Entwicklungsumgebung kein Qt6 vorhanden),
Windows-Build, Pool-Verbindung, akzeptierte Shares. Kein Mining ausgefuehrt.

## v0.7

- CPU-only Stratum-V1-Prototyp (Qt6-GUI, SHA-256d-Scanner, Temperatur-Guard,
  TLS, Reconnect, Leistungsprofile als Thread-Anzahl, Stromkosten-Schaetzung).
- SHA-256d-Target-Vergleich in korrekter Byte-Reihenfolge, Nonce-Grenze bei
  `UINT32_MAX`, Genesis-Testvektor.
- Windows-GitHub-Actions-Build mit Qt/OpenSSL-Deployment und ZIP-Artefakt
  `KNMiner-windows-x64`.
