// Unit tests for hardware_logic.h / cpu_detect.h / benchmark logic.
// Explicit CHECKs (not assert) so they also run in NDEBUG release builds.
#include "app_logic.h"
#include "cpu_detect.h"
#include "hardware_logic.h"
#include <cmath>
#include <cstdio>
#include <string>

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    // --- /proc/cpuinfo parsing -------------------------------------------
    const char* sample =
        "processor\t: 0\n"
        "vendor_id\t: GenuineIntel\n"
        "model name\t: Intel(R) Core(TM) i7-8700 CPU @ 3.20GHz\n"
        "physical id\t: 0\n"
        "core id\t: 0\n"
        "flags\t\t: fpu sse2 ssse3 sse4_1 avx avx2 bmi2 sha_ni\n"
        "\n"
        "processor\t: 1\n"
        "vendor_id\t: GenuineIntel\n"
        "model name\t: Intel(R) Core(TM) i7-8700 CPU @ 3.20GHz\n"
        "physical id\t: 0\n"
        "core id\t: 0\n"
        "flags\t\t: fpu sse2 ssse3 sse4_1 avx avx2 bmi2 sha_ni\n"
        "\n"
        "processor\t: 2\n"
        "physical id\t: 0\n"
        "core id\t: 1\n"
        "flags\t\t: fpu sse2\n"
        "\n";
    kn::CpuInfo info = kn::parseCpuInfo(sample);
    CHECK(info.vendor == "GenuineIntel");
    CHECK(info.model.find("i7-8700") != std::string::npos);
    CHECK(info.logicalThreads == 3);
    CHECK(info.physicalCores == 2);  // core 0 twice (SMT) + core 1
    CHECK(info.features.shaNi && info.features.avx2 && info.features.avx);
    CHECK(info.features.sse41 && info.features.ssse3 && info.features.sse2);
    CHECK(info.features.bmi2);

    // Token matching: "avx2" alone must not set avx, unknown flags ignored.
    kn::CpuInfo tok = kn::parseCpuInfo(
        "processor : 0\nflags : avx2 sha_ni2 notavx\n\n");
    CHECK(tok.features.avx2);
    CHECK(!tok.features.avx);
    CHECK(!tok.features.shaNi);
    CHECK(tok.physicalCores == 0);  // unknown, not guessed

    kn::CpuInfo empty = kn::parseCpuInfo("");
    CHECK(empty.logicalThreads == 0 && empty.model.empty());
    CHECK(kn::featureSummary(empty.features) == "keine erkannt");
    CHECK(kn::featureSummary(info.features).find("SHA-NI") == 0);

    // --- live detection sanity (values are machine-dependent) ------------
    kn::CpuInfo live = kn::detectCpu();
    CHECK(live.logicalThreads >= 1);
    std::printf("CPU: %s | %s | physisch %d, logisch %d | %s\n",
                live.vendor.c_str(), live.model.c_str(), live.physicalCores,
                live.logicalThreads,
                kn::featureSummary(live.features).c_str());

    // --- performance profiles ---------------------------------------------
    CHECK(kn::profilePlan(0, 8, 8, 100).threads == 1);
    CHECK(kn::profilePlan(0, 8, 8, 100).dutyPercent == 50);
    CHECK(kn::profilePlan(1, 8, 8, 100).threads == 4);
    CHECK(kn::profilePlan(1, 8, 8, 100).dutyPercent == 75);
    CHECK(kn::profilePlan(1, 1, 1, 100).threads == 1);
    CHECK(kn::profilePlan(2, 8, 1, 10).threads == 8);
    CHECK(kn::profilePlan(2, 8, 1, 10).dutyPercent == 100);
    CHECK(kn::profilePlan(3, 8, 3, 60).threads == 3);
    CHECK(kn::profilePlan(3, 8, 3, 60).dutyPercent == 60);
    CHECK(kn::profilePlan(3, 8, 99, 5).threads == 8);       // clamped
    CHECK(kn::profilePlan(3, 8, 99, 5).dutyPercent == 10);  // clamped
    CHECK(kn::profilePlan(99, 0, 0, 0).threads == 1);       // safe fallback

    // --- thermal throttling -------------------------------------------------
    CHECK(kn::throttledDutyPercent(60, 80, true, 100) == 100);
    CHECK(kn::throttledDutyPercent(71, 80, true, 100) == 75);
    CHECK(kn::throttledDutyPercent(75, 80, true, 100) == 50);
    CHECK(kn::throttledDutyPercent(78, 80, true, 100) == 25);
    CHECK(kn::throttledDutyPercent(78, 80, true, 10) == 10);  // never raises
    CHECK(kn::throttledDutyPercent(80, 80, true, 100) == 0);  // at limit
    CHECK(kn::throttledDutyPercent(60, 80, false, 100) == 0); // stale
    CHECK(kn::throttledDutyPercent(-1, 80, true, 100) == 0);  // invalid
    CHECK(kn::throttledDutyPercent(NAN, 80, true, 100) == 0);

    // --- benchmark evaluation ------------------------------------------------
    kn::BenchmarkResult single{1, 2000000, 2.0};
    kn::BenchmarkResult multi{4, 6000000, 2.0};
    kn::BenchmarkResult broken{0, 0, 0.0};
    CHECK(std::fabs(single.mhPerSec() - 1.0) < 1e-9);
    CHECK(std::fabs(multi.mhPerSec() - 3.0) < 1e-9);
    CHECK(!broken.valid() && broken.mhPerSec() == 0.0);
    const auto* best = kn::bestBenchmark({single, broken, multi});
    CHECK(best != nullptr && best->threads == 4);
    CHECK(kn::bestBenchmark({broken}) == nullptr);
    CHECK(std::fabs(kn::scalingEfficiency(single, multi) - 0.75) < 1e-9);
    CHECK(kn::scalingEfficiency(single, single) == 0.0);

    // --- settings roundtrip for the new fields -------------------------------
    kn::Settings s;
    s.cpuLimitPercent = 60;
    s.benchmarkMhPerSec = 1.2345;
    s.benchmarkThreads = 4;
    kn::Settings back = kn::parseSettings(kn::serializeSettings(s), 8);
    CHECK(back.cpuLimitPercent == 60);
    CHECK(std::fabs(back.benchmarkMhPerSec - 1.2345) < 1e-6);
    CHECK(back.benchmarkThreads == 4);
    // Out-of-range values fall back instead of being trusted.
    kn::Settings bad = kn::parseSettings(
        "cpuLimitPercent=5\nbenchmarkMhPerSec=-3\nbenchmarkThreads=99999\n", 8);
    CHECK(bad.cpuLimitPercent == 100);
    CHECK(bad.benchmarkMhPerSec == 0.0);
    CHECK(bad.benchmarkThreads == 0);

    // --- share ETA (Etappe 13): Kevin's real numbers -------------------------
    // Difficulty 10000 at 0.85 MH/s: ~1.6 years expected; at
    // benchmark speed still ~115 days. Formula: d * 2^32 / hashrate.
    const double etaKevin = kn::expectedShareSeconds(10000, 0.85);
    CHECK(etaKevin > 1.5 * 31557600.0 && etaKevin < 1.7 * 31557600.0);  // ~1.6 Jahre
    CHECK(kn::shareEtaUnrealistic(10000, 0.85));
    CHECK(kn::shareEtaUnrealistic(10000, 4.3244));
    CHECK(!kn::shareEtaUnrealistic(1, 4.3244));
    CHECK(std::fabs(kn::expectedShareSeconds(1, 4.294967296) - 1000.0) < 1e-6);
    CHECK(kn::expectedShareSeconds(0, 1) < 0);
    CHECK(kn::expectedShareSeconds(10, 0) < 0);
    CHECK(kn::formatShareEta(10000, 0.85).find("Jahre") != std::string::npos);
    CHECK(kn::formatShareEta(1, 100).find("Sekunden") != std::string::npos);
    CHECK(kn::formatShareEta(0, 0).find("unbekannt") != std::string::npos);

    // --- duty explanation / expected hashrate --------------------------------
    CHECK(kn::dutyExplanation(3, 30, 30).find("Manuell") != std::string::npos);
    CHECK(kn::dutyExplanation(3, 30, 30).find("30 %") != std::string::npos);
    CHECK(kn::dutyExplanation(2, 100, 25).find("Drosselung") !=
          std::string::npos);
    // 20 % duty of the 4.3244 MH/s benchmark is 0.8649 MH/s: exactly the
    // order Kevin saw, i.e. a limit, not a scanner bug.
    CHECK(std::fabs(kn::expectedMhPerSec(4.3244, 13, 13, 20) - 0.86488) <
          1e-9);
    CHECK(kn::expectedMhPerSec(0, 13, 13, 100) == 0.0);
    CHECK(kn::expectedMhPerSec(4.3244, 0, 13, 100) == 0.0);

    if (failures == 0) std::printf("test_hardware_logic: alle Checks ok\n");
    return failures == 0 ? 0 : 1;
}
