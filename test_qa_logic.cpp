// Etappe 8 (v0.9.5): QA/security regression tests, incl. deterministic
// fuzz-style inputs for the parsers. No network, no mining.
#include "qa_logic.h"
#include "mining_logic.h"
#include <cmath>
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

// Deterministic PRNG so fuzz cases are reproducible.
static uint64_t rngState = 0x9e3779b97f4a7c15ULL;
static uint64_t rnd() {
    rngState ^= rngState << 13; rngState ^= rngState >> 7; rngState ^= rngState << 17;
    return rngState;
}

int main() {
    // --- difficulty bounds ---
    CHECK(kn::validDifficulty(1.0));
    CHECK(kn::validDifficulty(1e-7));
    CHECK(!kn::validDifficulty(0.0));
    CHECK(!kn::validDifficulty(-5.0));
    CHECK(!kn::validDifficulty(NAN));
    CHECK(!kn::validDifficulty(INFINITY));
    CHECK(!kn::validDifficulty(1e30));
    CHECK(!kn::validDifficulty(1e-30));

    // --- bounded line framing ---
    {
        kn::LineBuffer lb(16);
        auto lines = lb.feed("{\"id\":1}\n{\"id\"");
        CHECK(lines.size() == 1 && lines[0] == "{\"id\":1}");
        lines = lb.feed(":2}\r\n");
        CHECK(lines.size() == 1 && lines[0] == "{\"id\":2}");
        CHECK(!lb.overflowed());
        // Overlong line is dropped, next line resyncs.
        lines = lb.feed(std::string(100, 'x') + "\n{\"ok\":1}\n");
        CHECK(lb.overflowed());
        CHECK(lines.size() == 1 && lines[0] == "{\"ok\":1}");
        // No newline at all: buffer stays bounded.
        kn::LineBuffer lb2(64);
        for (int i = 0; i < 1000; ++i) lb2.feed(std::string(1024, 'y'));
        CHECK(lb2.buffered() <= 64);
        CHECK(lb2.overflowed());
    }

    // --- log sanitising / redaction ---
    {
        const std::string secret = "geheim123";
        std::string line = kn::sanitizeLogLine(
            "Pool sagte: geheim123 und password=abc123\nFake-Zeile\x1b[31m", secret);
        CHECK(line.find("geheim123") == std::string::npos);
        CHECK(line.find("abc123") == std::string::npos);
        CHECK(line.find('\n') == std::string::npos);
        CHECK(line.find('\x1b') == std::string::npos);
        CHECK(kn::sanitizeLogLine(std::string(5000, 'a')).size() <= kn::kMaxLogLineChars);
        CHECK(kn::sanitizeLogLine("{\"password\":\"xyz789\"}").find("xyz789") == std::string::npos);
        // Default pool password "x" must not mangle normal text.
        CHECK(kn::sanitizeLogLine("ExtraNonce geaendert", "x") == "ExtraNonce geaendert");
    }
    CHECK(!kn::shouldRotateLog(100, 100));
    CHECK(kn::shouldRotateLog(kn::kMaxLogFileBytes, 1));
    CHECK(!kn::shouldRotateLog(-1, 10));

    // --- settings export/import/defaults ---
    {
        kn::Settings s;
        s.host = "pool.example.org"; s.port = 3334; s.worker = "wallet.w1";
        s.threads = 4; s.tls = true;
        kn::PoolProfile p; p.name = "Haupt"; p.host = "pool.example.org";
        p.port = 3334; p.tls = true; p.worker = "wallet.w1";
        s.pools = {p}; s.activePoolName = "Haupt";
        const std::string text = kn::exportSettings(s, 8);
        CHECK(text.find("1.0.1") != std::string::npos);
        CHECK(text.find("rc1") == std::string::npos);
        kn::Settings back; std::string err;
        CHECK(kn::importSettings(text, 8, back, err));
        CHECK(back.host == "pool.example.org" && back.port == 3334 && back.tls);
        CHECK(back.pools.size() == 1 && back.pools[0].name == "Haupt");
        // Password in import file -> rejected, nothing applied.
        kn::Settings keep; keep.host = "keep.example";
        kn::Settings out = keep;
        CHECK(!kn::importSettings("host=x.example\npassword=geheim\n", 8, out, err));
        CHECK(out.host == "keep.example");
        CHECK(err.find("Passwort") != std::string::npos);
        // Garbage / oversized / binary / empty -> rejected.
        CHECK(!kn::importSettings("nur text ohne gleich\n", 8, out, err));
        CHECK(!kn::importSettings("", 8, out, err));
        CHECK(!kn::importSettings(std::string(300000, 'a'), 8, out, err));
        CHECK(!kn::importSettings(std::string("host=a\0b\n", 9), 8, out, err));
        CHECK(!kn::importSettings("unbekannt=1\n", 8, out, err));
        // Out-of-range values are sanitised on import, not trusted.
        CHECK(kn::importSettings("host=ok.example\nport=99999\nthreads=9999\n", 8, out, err));
        CHECK(out.port == 3333 && out.threads >= 1 && out.threads <= 8);
        const kn::Settings d = kn::defaultSettings(8);
        CHECK(d.port == 3333 && d.threads == 1 && !d.gpuEnabled);
    }

    // --- parser bounds (regressions) ---
    {
        kn::JobFields j;
        j.jobId = "1"; j.prevHashHex = std::string(64, '0');
        j.coinb1Hex = "01000000"; j.coinb2Hex = "ffffffff";
        j.versionHex = "20000000"; j.bitsHex = "1d00ffff"; j.ntimeHex = "65f00000";
        CHECK(kn::validJobFields(j));
        kn::JobFields big = j; big.coinb1Hex = std::string(20000, 'a');
        CHECK(!kn::validJobFields(big));
        kn::JobFields branches = j;
        branches.merkleBranchHex.assign(33, std::string(64, '0'));
        CHECK(!kn::validJobFields(branches));
        kn::JobFields ctrl = j; ctrl.jobId = "a\nb";
        CHECK(!kn::validJobFields(ctrl));
        // Oversized settings text -> defaults, no crash.
        const kn::Settings huge = kn::parseSettings(std::string(500000, 'x'), 8);
        CHECK(huge.port == 3333);
        // Host with whitespace/control is dropped.
        const kn::Settings badHost = kn::parseSettings("host=evil host\n", 8);
        CHECK(badHost.host.empty());
    }

    // --- fuzz-style: random mutations must never crash or break invariants ---
    {
        const std::string seed =
            "host=pool.example.org\nport=3334\nworker=wallet.w1\nthreads=4\n"
            "tls=1\npool.count=1\npool.0.name=Haupt\npool.0.host=pool.example.org\n"
            "pool.0.port=3334\npool.0.priority=0\nwatts=65.5\n";
        for (int iter = 0; iter < 2000; ++iter) {
            std::string mutated = seed;
            const int mutations = 1 + static_cast<int>(rnd() % 8);
            for (int m = 0; m < mutations; ++m) {
                const size_t at = static_cast<size_t>(rnd() % mutated.size());
                mutated[at] = static_cast<char>(rnd() % 128);
            }
            const kn::Settings r = kn::parseSettings(mutated, 8);
            CHECK(r.port >= 1 && r.port <= 65535);
            CHECK(r.threads >= 1 && r.threads <= 8);
            CHECK(r.pools.size() <= 16);
            CHECK(std::isfinite(r.watts) && std::isfinite(r.priceEurPerKwh));
            kn::Settings imp; std::string err;
            if (kn::importSettings(mutated, 8, imp, err)) {
                CHECK(imp.port >= 1 && imp.port <= 65535);
                CHECK(imp.pools.size() <= 16);
            }
            // Random bytes through the line buffer + log sanitiser.
            std::string chunk;
            for (int k = 0; k < 256; ++k) chunk += static_cast<char>(rnd() % 256);
            kn::LineBuffer lb(128);
            for (const auto& line : lb.feed(chunk)) CHECK(line.size() <= 128);
            const std::string clean = kn::sanitizeLogLine(chunk, "geheim123");
            CHECK(clean.size() <= kn::kMaxLogLineChars);
            CHECK(clean.find('\n') == std::string::npos);
            // Random hex/job fields.
            kn::JobFields j;
            j.jobId = chunk.substr(0, 40);
            j.prevHashHex = chunk.substr(0, 64);
            j.coinb1Hex = chunk.substr(0, 100);
            j.coinb2Hex = "ff";
            j.versionHex = "20000000"; j.bitsHex = "1d00ffff"; j.ntimeHex = "65f00000";
            std::array<unsigned char, 76> header{};
            if (kn::buildHeaderPrefix(j, {1, 2}, {3, 4}, header))
                CHECK(kn::validJobFields(j));
            if (failures > 20) break;
        }
    }

    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("qa_logic ok\n");
    return 0;
}
