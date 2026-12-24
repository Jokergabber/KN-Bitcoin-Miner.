# KN-Bitcoin-Miner

The repository currently contains an early, opt-in Stratum V1 **CPU-mining
prototype**. It is not a finished v1.0 application. It has no OpenCL miner,
solo-mining/RPC support, Stratum V2, or guaranteed profitability. A laptop CPU
is not competitive Bitcoin-mining hardware; expected proceeds may be zero and
electricity costs may exceed any pool payout.

Mining starts only after the user presses **Mining starten** and the configured
CPU temperature sensor reports a fresh, safe reading. The application does not
request private keys or seed phrases. Never enter a wallet secret; configure
only a public receiving address or pool worker name. Temperature values are
never fabricated: without LibreHardwareMonitor sensor data, mining remains
blocked. A sensor failure is not proof of hardware safety.

## Build on Windows

Install Visual Studio 2022 C++ tools, CMake, Qt 6 (MSVC 2022 64-bit), and
OpenSSL. From a matching developer PowerShell:

```powershell
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
windeployqt --release build/Release/KNMiner.exe
```

`.github/workflows/windows-build.yml` performs a Windows x64 build, runs short
local tests (it does not mine), deploys Qt runtime files, and publishes a
downloadable ZIP artifact. The current workflow packages the OpenSSL crypto
runtime DLL as well.

## Current scope and known limitations

- CPU-only SHA-256d nonce scanning with Stratum V1 share difficulty.
- Pool TLS, reconnection, and the existing temperature fail-closed guard.
- SHA-256d/nonce-order regression test and target/thermal tests.
- No OpenCL/GPU backend, combined CPU/GPU mode, Qt live charts, payout API,
  solo mining, profitability feed, or Stratum V2 yet.
- Existing UI reports a manually entered power estimate, not measured power;
  it does not display actual wallet credits or confirmed payouts.
- The miner and its pool protocol have not yet been audited against a real
  pool or validated on Windows. Do not treat successful local tests as proof
  of a valid share or a payout.

## Development status

The v0.7 review found that the CPU scanner compared SHA-256d digest bytes to a
little-endian target in the wrong order. The scanner now compares numeric
values in the correct byte order, bounds nonce ranges at `UINT32_MAX`, and is
compiled into the application and regression tests through one CMake target.
Version 1.0 requirements remain incomplete.
