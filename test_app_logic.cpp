#include "app_logic.h"
#include <cmath>
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

int main() {
    // Settings roundtrip, including characters that need escaping.
    kn::Settings s;
    s.host = "pool.example.org";
    s.port = 3334;
    s.worker = "wallet.worker=1%";
    s.threads = 4;
    s.profile = 1;
    s.tls = true;
    s.reconnect = false;
    s.tempLimitC = 75;
    s.watts = 65.5;
    s.priceEurPerKwh = 0.42;
    const std::string text = kn::serializeSettings(s);
    CHECK(text.find("password") == std::string::npos ||
          text.find("Passwort wird nicht gespeichert") != std::string::npos);
    const kn::Settings r = kn::parseSettings(text, 8);
    CHECK(r.host == s.host);
    CHECK(r.port == s.port);
    CHECK(r.worker == s.worker);
    CHECK(r.threads == s.threads);
    CHECK(r.profile == s.profile);
    CHECK(r.tls == s.tls);
    CHECK(r.reconnect == s.reconnect);
    CHECK(r.tempLimitC == s.tempLimitC);
    CHECK(near(r.watts, s.watts));
    CHECK(near(r.priceEurPerKwh, s.priceEurPerKwh));

    // Missing/empty file content -> defaults.
    const kn::Settings d = kn::parseSettings("", 8);
    CHECK(d.port == 3333 && d.threads == 1 && d.tempLimitC == 80 && d.reconnect);

    // Invalid values fall back per-field; unknown/password keys ignored.
    const kn::Settings bad = kn::parseSettings(
        "port=99999\nthreads=-3\nprofile=9\ntempLimitC=200\nwatts=nan\n"
        "priceEurPerKwh=-1\ntls=maybe\npassword=secret\nunknown=1\nkaputt\n"
        "host=ok.example\n", 8);
    CHECK(bad.port == 3333);
    CHECK(bad.threads == 1);
    CHECK(bad.profile == 3);
    CHECK(bad.tempLimitC == 80);
    CHECK(near(bad.watts, 35.0));
    CHECK(near(bad.priceEurPerKwh, 0.35));
    CHECK(bad.host == "ok.example");

    // Thread count is capped by the machine's maximum.
    CHECK(kn::parseSettings("threads=64\n", 8).threads == 1);
    CHECK(kn::parseSettings("threads=8\n", 8).threads == 8);

    // Reconnect backoff: doubling, capped, negative clamped.
    CHECK(kn::reconnectDelayMs(-1) == 1000);
    CHECK(kn::reconnectDelayMs(0) == 1000);
    CHECK(kn::reconnectDelayMs(1) == 2000);
    CHECK(kn::reconnectDelayMs(5) == 32000);
    CHECK(kn::reconnectDelayMs(6) == 64000);
    CHECK(kn::reconnectDelayMs(100) == 64000);

    // Thermal guard: fresh+below limit only.
    CHECK(kn::thermalDecision(70, 80, 1000, 12000) == kn::ThermalDecision::Safe);
    CHECK(kn::thermalDecision(80, 80, 1000, 12000) == kn::ThermalDecision::OverLimit);
    CHECK(kn::thermalDecision(70, 80, 12001, 12000) == kn::ThermalDecision::Stale);
    CHECK(kn::thermalDecision(70, 80, -1, 12000) == kn::ThermalDecision::Stale);
    CHECK(kn::thermalDecision(-1, 80, 0, 12000) == kn::ThermalDecision::Invalid);
    CHECK(kn::thermalDecision(121, 80, 0, 12000) == kn::ThermalDecision::Invalid);
    CHECK(kn::thermalDecision(NAN, 80, 0, 12000) == kn::ThermalDecision::Invalid);

    // Statistics.
    kn::MiningStats st;
    CHECK(near(st.averageMhPerSec(10), 0.0));
    CHECK(near(st.acceptRate(), 0.0));
    st.accepted = 3; st.rejected = 1; st.stale = 2; st.totalHashes = 20000000;
    CHECK(near(st.acceptRate(), 0.75));
    CHECK(near(st.averageMhPerSec(10), 2.0));
    CHECK(near(st.averageMhPerSec(0), 0.0));
    st.reset();
    CHECK(st.accepted == 0 && st.totalHashes == 0);

    // LHM port validation + hint (Etappe 13: 8085 silently became 8091).
    CHECK(kn::validLhmPort(8085));
    CHECK(!kn::validLhmPort(0));
    CHECK(!kn::validLhmPort(65536));
    CHECK(kn::lhmPortHint(8085).find("Standard-Port 8085") != std::string::npos);
    CHECK(kn::lhmPortHint(8091).find("8091") != std::string::npos);
    CHECK(kn::lhmPortHint(8091).find("8085") != std::string::npos);
    // A scrolled-to port persists as-is (no silent auto-correction);
    // out-of-range falls back to the standard port.
    CHECK(kn::parseSettings("lhmPort=8091\n", 8).lhmPort == 8091);
    CHECK(kn::parseSettings("lhmPort=99999\n", 8).lhmPort == 8085);
    CHECK(kn::parseSettings("lhmPort=0\n", 8).lhmPort == 8085);

    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("app_logic ok\n");
    return 0;
}
