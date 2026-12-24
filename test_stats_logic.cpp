// Unit tests for stats_logic.h (Etappe 7): hashrate history, honest
// finance estimates, persistent lifetime statistics and export.
// Explicit CHECKs (not assert) so they also run in NDEBUG release builds.
#include "stats_logic.h"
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

static bool near(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) <= eps;
}

int main() {
    // --- hashrate history ring buffer ---------------------------------------
    kn::HashrateHistory history(3);
    CHECK(history.empty());
    CHECK(history.push(0, 1.0));
    CHECK(history.push(1, 2.0));
    CHECK(history.push(2, 3.0));
    CHECK(history.size() == 3);
    CHECK(history.push(3, 4.0));            // oldest sample drops out
    CHECK(history.size() == 3);
    CHECK(near(history.values().front(), 2.0));
    CHECK(near(history.latest(), 4.0));
    CHECK(near(history.maxValue(), 4.0));
    CHECK(near(history.minValue(), 2.0));
    CHECK(near(history.average(), 3.0));
    CHECK(near(history.spanSeconds(), 2.0));
    CHECK(!history.push(2, 5.0));           // time must not run backwards
    CHECK(!history.push(4, -1.0));          // negative hashrate invalid
    CHECK(!history.push(4, NAN));
    CHECK(!history.push(NAN, 1.0));
    history.clear();
    CHECK(history.empty() && history.average() == 0.0 && history.maxValue() == 0.0);
    kn::HashrateHistory clamped(1);         // capacity at least 2
    CHECK(clamped.capacity() == 2);

    // --- electricity cost -----------------------------------------------------
    // 100 W at 0.35 EUR/kWh: 2.4 kWh/day = 0.84 EUR/day.
    CHECK(near(kn::electricityCostPerDayEur(100, 0.35), 0.84, 1e-12));
    CHECK(near(kn::electricityCostPerMonthEur(100, 0.35),
               0.84 * 365.25 / 12.0, 1e-12));
    CHECK(near(kn::electricityCostEur(0, 0.35, 24), 0.0));
    CHECK(kn::electricityCostPerDayEur(-1, 0.35) == -1.0);   // invalid -> unknown
    CHECK(kn::electricityCostPerDayEur(100, NAN) == -1.0);
    CHECK(kn::electricityCostEur(100, 0.35, -1) == -1.0);

    // --- theoretical yield: estimate only, unknown inputs -> none -----------
    // 1 MH/s, difficulty 1: expected blocks/day = 1e6*86400/2^32.
    kn::YieldEstimate est = kn::theoreticalYield(1.0, 1.0, 3.125, 0.0, -1.0);
    CHECK(est.valid);
    CHECK(near(est.btcPerDay, 1e6 * 86400.0 / 4294967296.0 * 3.125, 1e-12));
    CHECK(near(est.btcPerMonth, est.btcPerDay * 365.25 / 12.0, 1e-12));
    CHECK(est.eurPerDayGross == -1.0);  // BTC price unknown
    CHECK(est.eurPerDayNet == -1.0);
    est = kn::theoreticalYield(1.0, 1.0, 3.125, 100000.0, 0.84);
    CHECK(est.valid);
    CHECK(near(est.eurPerDayGross, est.btcPerDay * 100000.0, 1e-9));
    CHECK(near(est.eurPerDayNet, est.eurPerDayGross - 0.84, 1e-9));
    // Higher difficulty / lower hashrate must lower the estimate.
    CHECK(kn::theoreticalYield(1.0, 2.0, 3.125, 0, -1).btcPerDay <
          kn::theoreticalYield(1.0, 1.0, 3.125, 0, -1).btcPerDay);
    CHECK(!kn::theoreticalYield(0.0, 1.0, 3.125, 0, -1).valid);
    CHECK(!kn::theoreticalYield(1.0, 0.0, 3.125, 0, -1).valid);  // difficulty unknown
    CHECK(!kn::theoreticalYield(1.0, 1.0, 0.0, 0, -1).valid);
    CHECK(!kn::theoreticalYield(NAN, 1.0, 3.125, 0, -1).valid);
    CHECK(!kn::theoreticalYield(1.0, NAN, 3.125, 0, -1).valid);

    // --- lifetime statistics: accumulate exactly once -------------------------
    kn::LifetimeStats life;
    life.sessions = 2;
    kn::SessionSnapshot snapshot;
    kn::accumulateSession(life, 3, 1, 2, 1000000, 60, snapshot);
    CHECK(life.accepted == 3 && life.rejected == 1 && life.stale == 2);
    CHECK(life.totalHashes == 1000000 && life.runtimeSec == 60);
    // Same session values again (timer/stop/close) must not double count.
    kn::accumulateSession(life, 3, 1, 2, 1000000, 60, snapshot);
    CHECK(life.accepted == 3 && life.totalHashes == 1000000);
    kn::accumulateSession(life, 5, 1, 4, 2500000, 120, snapshot);
    CHECK(life.accepted == 5 && life.stale == 4);
    CHECK(life.totalHashes == 2500000 && life.runtimeSec == 120);

    CHECK(kn::recordBenchmarkBest(life, 1.5, 4));
    CHECK(!kn::recordBenchmarkBest(life, 1.2, 2));   // not better
    CHECK(!kn::recordBenchmarkBest(life, NAN, 4));
    CHECK(near(life.benchmarkBestMhPerSec, 1.5));
    CHECK(life.benchmarkBestThreads == 4);

    // --- persistence roundtrip + malformed input ------------------------------
    kn::LifetimeStats back =
        kn::parseLifetimeStats(kn::serializeLifetimeStats(life));
    CHECK(back.accepted == life.accepted && back.rejected == life.rejected);
    CHECK(back.stale == life.stale && back.totalHashes == life.totalHashes);
    CHECK(back.runtimeSec == life.runtimeSec && back.sessions == 2);
    CHECK(near(back.benchmarkBestMhPerSec, 1.5, 1e-6));
    CHECK(back.benchmarkBestThreads == 4);
    kn::LifetimeStats empty = kn::parseLifetimeStats("");
    CHECK(empty.accepted == 0 && empty.totalHashes == 0);
    kn::LifetimeStats malformed = kn::parseLifetimeStats(
        "accepted=-3\nrejected=abc\nstale=7\nunknown=9\npassword=geheim\n"
        "benchmarkBestMhPerSec=-2\n");
    CHECK(malformed.accepted == 0);
    CHECK(malformed.rejected == 0);
    CHECK(malformed.stale == 7);
    CHECK(malformed.benchmarkBestMhPerSec == 0.0);
    // Serialized form never contains a password field.
    CHECK(kn::serializeLifetimeStats(life).find("password") ==
          std::string::npos);

    // --- export -----------------------------------------------------------------
    const std::string csv = kn::exportLifetimeCsv(life);
    CHECK(csv.find("kennzahl,wert\n") == 0);
    CHECK(csv.find("akzeptierte_shares,5\n") != std::string::npos);
    CHECK(csv.find("hashes_gesamt,2500000\n") != std::string::npos);
    CHECK(csv.find("password") == std::string::npos);
    const std::string json = kn::exportLifetimeJson(life);
    CHECK(json.find("\"akzeptierteShares\": 5") != std::string::npos);
    CHECK(json.find("\"laufzeitSekunden\": 120") != std::string::npos);
    CHECK(json.find("\"benchmarkBestThreads\": 4") != std::string::npos);
    CHECK(json.front() == '{' && json.find('}') != std::string::npos);

    if (failures == 0) std::printf("test_stats_logic: alle Checks ok\n");
    return failures == 0 ? 0 : 1;
}
