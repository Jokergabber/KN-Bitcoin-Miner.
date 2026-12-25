#include "mining_logic.h"
#include <cstdio>
#include <cstring>
#include <string>
// Explicit checks: assert() would be compiled out in Release (NDEBUG).
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

using namespace kn;

static std::string hexOf(const std::array<unsigned char, 32>& a) {
    return toHex(a.data(), a.size());
}

int main() {
    // Hex validation / conversion
    CHECK(validHex("00ffAB", 6));
    CHECK(!validHex("00ffA", 6));       // wrong length
    CHECK(!validHex("00fg", 4));        // non-hex
    CHECK(!validHex("abc", -1));        // odd length
    CHECK(validHex("", -1));
    CHECK(fromHex("deadBEEF").size() == 4);
    CHECK(fromHex("zz").empty());
    CHECK(toHex(fromHex("0123ab").data(), 3) == "0123ab");

    // SHA-256d known vectors (computed independently)
    CHECK(hexOf(sha256d(reinterpret_cast<const unsigned char*>("abc"), 3)) ==
          "4f8b42c22dd3729b519ba6f68d2da7cc5b2d606d05daed5ad5128cc03e6c6358");
    CHECK(hexOf(sha256d(reinterpret_cast<const unsigned char*>(""), 0)) ==
          "5df6e0e2761359d30a8275058e299fcc0381534545f55cf43e41983f5d4c9456");

    // Fixed coinbase-like vector -> merkle root (expected values computed
    // independently with Python hashlib, internal byte order)
    const auto coinbaseVector = fromHex(
        "0100000001"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "ffffffff"
        "04ffff001d0104"
        "ffffffff"
        "0100f2052a01000000"
        "43"
        "4104678afdb0fe5548271967f1a67130b7105cd6a828e03909a67962e0ea1f61deb"
        "649f6bc3f4cef38c4f35504e51ec112de5c384df7ba0b8d578a4c702b6bf11d5f"
        "ac00000000");
    CHECK(coinbaseVector.size() == 133);
    std::array<unsigned char, 32> root{};
    CHECK(merkleRoot(coinbaseVector, {}, {}, {}, {}, root));
    CHECK(hexOf(root) ==
          "70420e5400afe93d9573eba5f0b2ae9edbd05d03dc621c7022ddeae3d6b2790a");
    // One merkle branch (0x00..0x1f), independently computed
    std::array<unsigned char, 32> branch{};
    for (int i = 0; i < 32; ++i) branch[static_cast<size_t>(i)] = static_cast<unsigned char>(i);
    CHECK(merkleRoot(coinbaseVector, {}, {}, {}, {branch}, root));
    CHECK(hexOf(root) ==
          "c4927cfce18e78c785e2fc0cecfeb576c98fa9942ff99ebc87e73b7db9e92d87");
    CHECK(!merkleRoot({}, {}, {}, {}, {}, root));  // empty coinbase

    // ExtraNonce2 encoding + overflow (no silent wrap into duplicate work)
    std::vector<unsigned char> en2;
    CHECK(encodeExtraNonce2(0x01020304, 4, en2));
    CHECK(toHex(en2.data(), en2.size()) == "01020304");
    CHECK(encodeExtraNonce2(255, 1, en2) && en2[0] == 255);
    CHECK(!encodeExtraNonce2(256, 1, en2));
    CHECK(!encodeExtraNonce2(0, 0, en2));
    CHECK(!encodeExtraNonce2(0, 33, en2));
    CHECK(encodeExtraNonce2(UINT64_MAX, 16, en2));
    CHECK(toHex(en2.data(), en2.size()) == "0000000000000000ffffffffffffffff");

    // Job validation
    JobFields job;
    job.jobId = "job1";
    job.prevHashHex = std::string(64, '0');
    job.coinb1Hex = "01000000";
    job.coinb2Hex = "ffffffff";
    job.versionHex = "20000000";
    job.bitsHex = "1d00ffff";
    job.ntimeHex = "5f49ab29";
    CHECK(validJobFields(job));
    JobFields bad = job; bad.prevHashHex = std::string(62, '0');
    CHECK(!validJobFields(bad));
    bad = job; bad.merkleBranchHex = {std::string(63, 'a')};
    CHECK(!validJobFields(bad));
    bad = job; bad.jobId.clear();
    CHECK(!validJobFields(bad));
    bad = job; bad.coinb1Hex.clear();
    CHECK(!validJobFields(bad));

    // Header prefix byte order: version/ntime/bits reversed, prevhash per word
    job.prevHashHex =
        "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    std::array<unsigned char, 76> header{};
    CHECK(buildHeaderPrefix(job, fromHex("aabb"), fromHex("00000001"), header));
    CHECK(toHex(header.data(), 4) == "00000020");                    // version
    CHECK(toHex(header.data() + 4, 8) == "0302010007060504");        // prevhash words
    CHECK(toHex(header.data() + 68, 4) == "29ab495f");               // ntime
    CHECK(toHex(header.data() + 72, 4) == "ffff001d");               // bits
    bad = job; bad.bitsHex = "xyz";
    CHECK(!buildHeaderPrefix(bad, {}, {}, header));

    // Subscribe result validation
    CHECK(validSubscribeResult("aabbccdd", 4));
    CHECK(validSubscribeResult("", 8));
    CHECK(!validSubscribeResult("aabb", 0));
    CHECK(!validSubscribeResult("aabb", 33));
    CHECK(!validSubscribeResult("aab", 4));
    CHECK(!validSubscribeResult(std::string(66, 'a'), 4));

    // Session state machine: subscribe -> authorize -> authorized only
    Session s;
    CHECK(!s.authorized());
    CHECK(!s.onAuthorizeResult(true));      // authorize before subscribe
    CHECK(!s.onSubscribeResult(true));      // response before connect
    CHECK(s.onConnected());
    CHECK(!s.onConnected());                // duplicate connect
    CHECK(!s.onAuthorizeResult(true));      // authorize before subscribe result
    CHECK(s.onSubscribeResult(true));       // now send authorize
    CHECK(!s.authorized());
    CHECK(!s.onSubscribeResult(true));      // duplicate subscribe result
    CHECK(s.onAuthorizeResult(true));
    CHECK(s.authorized());
    CHECK(!s.onAuthorizeResult(true));      // duplicate authorize result
    s.reset();
    CHECK(s.onConnected());
    CHECK(!s.onSubscribeResult(false));     // subscribe failed
    CHECK(s.phase() == SessionPhase::Disconnected);
    CHECK(s.onConnected());
    CHECK(s.onSubscribeResult(true));
    CHECK(!s.onAuthorizeResult(false));     // authorize failed
    CHECK(!s.authorized());

    // Submit classification: error or non-true result is never accepted
    CHECK(classifySubmit(false, true, true) == SubmitOutcome::Accepted);
    CHECK(classifySubmit(false, true, false) == SubmitOutcome::Rejected);
    CHECK(classifySubmit(true, true, false) == SubmitOutcome::Rejected);
    CHECK(classifySubmit(true, false, false) == SubmitOutcome::Rejected);
    CHECK(classifySubmit(false, false, false) == SubmitOutcome::ProtocolError);

    puts("Mining logic tests passed");
    return 0;
}
