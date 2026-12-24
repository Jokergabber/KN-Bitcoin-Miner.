KN Miner 0.4 – experimenteller C++-Port, kein Python.
Windows: Qt 6 (MSVC), Visual Studio C++ Build Tools, CMake und OpenSSL installieren. In der passenden Qt/MSVC-Konsole:
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:/Qt/6.x.x/msvc2022_64
cmake --build build --config Release
windeployqt build/Release/KNMiner.exe
OpenSSL-Laufzeitbibliotheken ggf. separat mitliefern.
Diese Version ist nicht kompiliert oder live getestet. Nur ganzzahlige Share-Difficulty >=1 unterstützt. Kein Temperaturschutz, GPU, Solo, Reconnect oder Rentabilitätsrechner. Nur beaufsichtigt testen. Keine Auszahlung garantiert.

Version 0.5: Share-Targets unterstützen nun auch positive gebrochene Difficulty-Werte mittels OpenSSL BIGNUM. Testprogramm test_target.cpp unter Linux erfolgreich ausgeführt. Qt-Anwendung und Windows-Build nicht getestet. Kein Temperaturschutz, GPU-Mining oder Solo-Mining; nur beaufsichtigt verwenden. Keine garantierte Pool-Kompatibilität oder Auszahlung.

Version 0.6: Wiederverbindung mit exponentieller Wartezeit, CPU-Thread-Profile und Stromkosten-Schätzung anhand manueller Eingaben. Profile gelten für den nächsten Mining-Job. Kein Temperaturschutz, keine GPU-Unterstützung. Qt-Anwendung nicht kompiliert oder live getestet; nur Target-Test ausgeführt. Kein unbeaufsichtigter Betrieb.

Version 0.7: CPU-Temperatur via LibreHardwareMonitor WMI (Windows). LibreHardwareMonitor muss separat laufen und Sensoren bereitstellen. Ohne frische CPU-Messwerte kein Mining; Stopp bei Grenzwert oder fehlenden Daten. Kein automatischer Neustart nach Sicherheitsstopp. Keine GPU-Temperaturüberwachung. Windows-Sensorintegration und Qt-Anwendung nicht getestet; kein garantierter Hardware-Schutz.
