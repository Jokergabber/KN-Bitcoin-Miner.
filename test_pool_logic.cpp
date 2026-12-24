#include "app_logic.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static kn::PoolProfile pool(const char* name, const char* host, int prio,
                            bool enabled = true) {
    kn::PoolProfile p;
    p.name = name; p.host = host; p.port = 3333; p.priority = prio;
    p.enabled = enabled; p.worker = "wallet.w1";
    return p;
}

int main() {
    // Validation.
    CHECK(kn::validPoolProfile(pool("A", "a.example", 0)));
    CHECK(!kn::validPoolProfile(pool("", "a.example", 0)));
    CHECK(!kn::validPoolProfile(pool("A", "", 0)));
    CHECK(!kn::validPoolProfile(pool("A", "a b.example", 0)));
    CHECK(!kn::validPoolProfile(pool("A", "a.example", -1)));
    { auto p = pool("A", "a.example", 0); p.port = 0; CHECK(!kn::validPoolProfile(p)); }
    { auto p = pool("A", "a.example", 0); p.port = 65536; CHECK(!kn::validPoolProfile(p)); }
    { auto p = pool("A", "a.example", 0); p.port = 65535; CHECK(kn::validPoolProfile(p)); }

    // Sanitising: invalid dropped, duplicate names (case-insensitive) dropped,
    // sorted by priority, disabled kept in list but not in enabled list.
    auto clean = kn::sanitizedPools({pool("Backup", "b.example", 10),
                                     pool("Haupt", "a.example", 0),
                                     pool("haupt", "dup.example", 1),
                                     pool("Kaputt", "", 2),
                                     pool("Aus", "c.example", 5, false)});
    CHECK(clean.size() == 3);
    CHECK(clean[0].name == "Haupt" && clean[1].name == "Aus" &&
          clean[2].name == "Backup");
    auto enabled = kn::enabledPools(clean);
    CHECK(enabled.size() == 2 && enabled[0].name == "Haupt" &&
          enabled[1].name == "Backup");
    CHECK(kn::sanitizedPools({}).empty());

    // Settings roundtrip with several pools; no password anywhere.
    kn::Settings s;
    s.pools = {pool("Haupt=Pool%", "a.example", 0), pool("Backup", "b.example", 10)};
    s.pools[1].tls = true; s.pools[1].port = 4444; s.pools[1].worker = "wallet.bak";
    s.activePoolName = "Backup";
    s.failoverReturnMinutes = 15;
    const std::string text = kn::serializeSettings(kn::sanitized(s, 8));
    CHECK(text.find("pool.count=2") != std::string::npos);
    CHECK(text.find("password=") == std::string::npos);
    const kn::Settings r = kn::parseSettings(text, 8);
    CHECK(r.pools.size() == 2);
    CHECK(r.pools[0].name == "Haupt=Pool%" && r.pools[0].host == "a.example");
    CHECK(r.pools[1].name == "Backup" && r.pools[1].tls && r.pools[1].port == 4444);
    CHECK(r.activePoolName == "Backup");
    CHECK(r.host == "b.example" && r.port == 4444);  // legacy fields mirror selection
    CHECK(r.failoverReturnMinutes == 15);

    // Backward compatibility: Etappe-4 file without pool keys -> one profile.
    const kn::Settings old = kn::parseSettings(
        "host=alt.example\nport=3334\nworker=wallet.alt\ntls=1\n", 8);
    CHECK(old.pools.size() == 1 && old.pools[0].name == "Pool 1" &&
          old.pools[0].host == "alt.example" && old.pools[0].port == 3334 &&
          old.pools[0].tls && old.activePoolName == "Pool 1");

    // Empty/invalid pool section -> no pools, defaults stay safe.
    CHECK(kn::parseSettings("pool.count=0\n", 8).pools.empty());
    const kn::Settings broken = kn::parseSettings(
        "pool.count=2\npool.0.name=X\npool.0.host=\npool.1.name=Y\n"
        "pool.1.host=y.example\npool.1.port=99999\npool.9.name=Z\n"
        "pool.9.host=z.example\nfailoverReturnMinutes=99999\n", 8);
    CHECK(broken.pools.empty());  // X: no host, Y: bad port, index 9 > count
    CHECK(broken.failoverReturnMinutes == 10);

    // Failover: primary fails -> backup, backoff grows, generation changes.
    kn::PoolFailover fo;
    fo.configure({pool("Haupt", "a.example", 0), pool("Backup", "b.example", 10),
                  pool("Dritter", "c.example", 20)}, 600000);
    CHECK(fo.poolCount() == 3 && fo.currentIndex() == 0 && fo.onPrimary());
    const auto gen0 = fo.generation();
    CHECK(fo.onFailure(kn::PoolFailure::ConnectError, 1000) == 1);
    CHECK(fo.current() && fo.current()->name == "Backup");
    CHECK(fo.generation() != gen0);
    CHECK(fo.consecutiveFailures() == 1 && fo.nextDelayMs() == 2000);
    CHECK(fo.onFailure(kn::PoolFailure::AuthorizeError, 2000) == 2);
    CHECK(fo.onFailure(kn::PoolFailure::Timeout, 3000) == 0);  // wraps around
    fo.onSuccess(4000);
    CHECK(fo.consecutiveFailures() == 0 && fo.nextDelayMs() == 1000);

    // Return to primary only after the configured time on a backup pool.
    CHECK(fo.onFailure(kn::PoolFailure::Disconnected, 10000) == 1);
    CHECK(!fo.shouldReturnToPrimary(10000 + 599999));
    CHECK(fo.shouldReturnToPrimary(10000 + 600000));
    CHECK(fo.returnToPrimary(610000) == 0 && fo.onPrimary());
    CHECK(!fo.shouldReturnToPrimary(9999999));

    // Return disabled (0) and single-pool behaviour.
    kn::PoolFailover single;
    single.configure({pool("Nur", "a.example", 0)}, 0);
    CHECK(single.onFailure(kn::PoolFailure::ConnectError, 0) == 0);
    CHECK(!single.shouldReturnToPrimary(100000000));
    kn::PoolFailover none;
    none.configure({}, 600000);
    CHECK(none.currentIndex() == -1 && none.current() == nullptr);
    CHECK(none.onFailure(kn::PoolFailure::ConnectError, 0) == -1);
    CHECK(!none.select(0, 0));

    // Manual selection validates the index.
    CHECK(fo.select(2, 700000) && fo.currentIndex() == 2);
    CHECK(!fo.select(3, 700000) && fo.currentIndex() == 2);
    CHECK(!fo.select(-1, 700000));

    // Disabled pools are skipped by failover.
    kn::PoolFailover withDisabled;
    withDisabled.configure({pool("Haupt", "a.example", 0),
                            pool("Aus", "b.example", 5, false),
                            pool("Backup", "c.example", 10)}, 600000);
    CHECK(withDisabled.poolCount() == 2);
    CHECK(withDisabled.onFailure(kn::PoolFailure::ConnectError, 0) == 1);
    CHECK(withDisabled.current()->name == "Backup");

    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("pool_logic ok\n");
    return 0;
}
