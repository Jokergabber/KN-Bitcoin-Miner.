# KN Bitcoin Miner: portable Windows-Paketierung (Etappe 8, v0.9.5).
# Erzeugt portable\ mit KNMiner.exe + Qt/OpenSSL/TLS-Runtime,
# README/CHANGELOG, SHA256SUMS.txt und KNMiner-windows-x64.zip
# samt .sha256-Datei. Kein Mining, keine Netzwerkverbindung.
# Aufruf aus dem Repo-Wurzelverzeichnis nach dem Release-Build:
#   powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1
$ErrorActionPreference = 'Stop'
$stage = Join-Path $PWD 'portable'
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item 'build/Release/KNMiner.exe' $stage -Force
windeployqt --release --no-translations (Join-Path $stage 'KNMiner.exe')
if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed.' }
$opensslBin = $env:OPENSSL_BIN_DIR
if (-not $opensslBin -and $env:VCPKG_INSTALLATION_ROOT) {
    $opensslBin = Join-Path $env:VCPKG_INSTALLATION_ROOT 'installed/x64-windows/bin'
}
if (-not $opensslBin) { throw 'Set OPENSSL_BIN_DIR to the OpenSSL bin directory.' }
$cryptoDlls = @(Get-ChildItem (Join-Path $opensslBin 'libcrypto-*.dll'))
$sslDlls = @(Get-ChildItem (Join-Path $opensslBin 'libssl-*.dll'))
if (-not $cryptoDlls -or -not $sslDlls) { throw 'OpenSSL runtime DLLs were not found.' }
Copy-Item -Path $cryptoDlls.FullName -Destination $stage -Force
Copy-Item -Path $sslDlls.FullName -Destination $stage -Force
$tlsPlugin = @(Get-ChildItem -Path (Join-Path $stage 'tls') -Filter 'qopensslbackend*.dll' -ErrorAction SilentlyContinue)
if (-not $tlsPlugin) { throw 'Qt OpenSSL TLS backend plugin missing in package.' }
Copy-Item 'README.md' $stage -Force
Copy-Item 'CHANGELOG.md' $stage -Force
$sumLines = Get-ChildItem -Path $stage -Recurse -File |
    Where-Object { $_.Name -ne 'SHA256SUMS.txt' } |
    Sort-Object FullName | ForEach-Object {
        $rel = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
        $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $rel"
    }
Set-Content -Path (Join-Path $stage 'SHA256SUMS.txt') -Value $sumLines -Encoding ascii
Compress-Archive -Path "$stage/*" -DestinationPath 'KNMiner-windows-x64.zip' -Force
$zipHash = (Get-FileHash 'KNMiner-windows-x64.zip' -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -Path 'KNMiner-windows-x64.zip.sha256' -Value "$zipHash  KNMiner-windows-x64.zip" -Encoding ascii
Write-Host "Paket erstellt: KNMiner-windows-x64.zip (SHA256 $zipHash)"
