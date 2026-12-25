// Etappe 14: Monero logic tests - address validation (incl. Kevin's
// real public address as regression vector), Keccak-256, target/
// difficulty conversion, job parsing, protocol message formats and
// the official RandomX test vector. No pool, no mining.
#include "app_logic.h"
#include "monero_logic.h"
#include "randomx_engine.h"
#include <cstdio>
#include <cstring>
#include <string>

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static const char* kKevinAddress =
    "46npDJALdFvLAngwYWFPaLL3YW28SxtmWR6N8cQJU1C1DPS17D69Ju3e1GQUsvbstkEPQ"
    "FmpGjSmCZDyNfSQiHzJPHHq7Ke";

int main() {
    // Keccak-256 empty-input vector.
    const auto empty = kn::keccak256(nullptr, 0);
    CHECK(kn::toHex(empty.data(), 32) ==
          "c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470");

    // Address validation.
    CHECK(std::strlen(kKevinAddress) == 95);
    const auto kevin = kn::checkMoneroAddress(kKevinAddress);
    CHECK(kevin.kind == kn::MoneroAddressKind::Standard);
    CHECK(kn::validMoneroAddress(std::string("  ") + kKevinAddress + "\n"));
    std::string mutated = kKevinAddress;
    mutated[20] = mutated[20] == 'A' ? 'B' : 'A';
    CHECK(!kn::validMoneroAddress(mutated));  // checksum must fail
    CHECK(!kn::validMoneroAddress(""));
    CHECK(!kn::validMoneroAddress(std::string(94, '4')));
    CHECK(!kn::validMoneroAddress(std::string(95, '0')));  // '0' not Base58
    CHECK(!kn::validMoneroAddress(std::string(106, '4')));  // integrated
    CHECK(kn::checkMoneroAddress(std::string(106, '4'))
              .problem.find("integrierte") != std::string::npos);

    // Target/difficulty: u32 LE 0x0000FFFF -> difficulty 65537-ish.
    const auto t1 = kn::parseMoneroTarget("ffff0000");
    CHECK(t1.ok);
    CHECK(t1.difficulty > 65530 && t1.difficulty < 65545);
    // Hash with top u64 just below/above the expanded target.
    unsigned char hash[32] = {};
    auto setTop = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i)
            hash[24 + i] = static_cast<unsigned char>(v >> (8 * i));
    };
    setTop(t1.expanded - 1);
    CHECK(kn::moneroHashMeetsTarget(hash, t1.expanded));
    setTop(t1.expanded);
    CHECK(!kn::moneroHashMeetsTarget(hash, t1.expanded));
    setTop(0);
    CHECK(kn::moneroHashMeetsTarget(hash, t1.expanded));
    // u64 target form.
    const auto t2 = kn::parseMoneroTarget("ffffffffffffff0f");
    CHECK(t2.ok && t2.difficulty > 15 && t2.difficulty < 17);
    CHECK(!kn::parseMoneroTarget("").ok);
    CHECK(!kn::parseMoneroTarget("00000000").ok);
    CHECK(!kn::parseMoneroTarget("zzzzzzzz").ok);
    CHECK(!kn::parseMoneroTarget("ffff").ok);
    // ETA: difficulty hashes at H/s.
    CHECK(kn::moneroShareEtaSeconds(6000, 100) == 60.0);
    CHECK(kn::moneroShareEtaSeconds(0, 100) == 0.0);
    CHECK(kn::moneroShareEtaSeconds(6000, 0) == 0.0);

    // Nonce placement + hex (little-endian, blob order).
    std::vector<unsigned char> blob(76, 0);
    CHECK(kn::moneroSetNonce(blob, 0xAABBCCDDu));
    CHECK(blob[39] == 0xDD && blob[40] == 0xCC && blob[41] == 0xBB &&
          blob[42] == 0xAA);
    CHECK(kn::moneroNonceHex(0xAABBCCDDu) == "ddccbbaa");
    std::vector<unsigned char> shortBlob(40, 0);
    CHECK(!kn::moneroSetNonce(shortBlob, 1));

    // Job parsing from a pool-shaped object.
    const std::string blobHex(152, 'a');
    const std::string jobJson =
        "{\"blob\":\"" + blobHex +
        "\",\"job_id\":\"j1\",\"target\":\"ffffff0f\",\"seed_hash\":\"" +
        std::string(64, 'b') + "\",\"algo\":\"rx/0\",\"height\":3200000}";
    const auto jobMsg = kn::parseStratumLine(
        "{\"id\":null,\"method\":\"job\",\"params\":" + jobJson + "}");
    CHECK(jobMsg.kind == kn::StratumKind::Notification);
    const auto job = kn::parseMoneroJob(jobMsg.params);
    CHECK(job.ok && job.jobId == "j1" && job.blob.size() == 76 &&
          job.height == 3200000 && job.target.ok);
    // Wrong algo / bad seed / short blob are rejected.
    const auto badAlgo = kn::parseStratumLine(
        "{\"method\":\"job\",\"params\":{\"blob\":\"" + blobHex +
        "\",\"job_id\":\"j\",\"target\":\"ffffff0f\",\"seed_hash\":\"" +
        std::string(64, 'b') + "\",\"algo\":\"rx/2\"}}");
    CHECK(!kn::parseMoneroJob(badAlgo.params).ok);
    const auto badSeed = kn::parseStratumLine(
        "{\"method\":\"job\",\"params\":{\"blob\":\"" + blobHex +
        "\",\"job_id\":\"j\",\"target\":\"ffffff0f\",\"seed_hash\":\"xyz\"}}");
    CHECK(!kn::parseMoneroJob(badSeed.params).ok);

    // Login result parsing.
    const auto loginMsg = kn::parseStratumLine(
        "{\"id\":1,\"jsonrpc\":\"2.0\",\"result\":{\"id\":\"sess42\",\"job\":" +
        jobJson + ",\"status\":\"OK\"},\"error\":null}");
    CHECK(!loginMsg.hasError);
    const auto login = kn::parseMoneroLoginResult(loginMsg.result);
    CHECK(login.ok && login.sessionId == "sess42" && login.job.ok);

    // Outgoing message formats (exact fields the pool expects).
    const std::string loginWire =
        kn::moneroLoginMessage(1, kKevinAddress, "LX15Pro");
    CHECK(loginWire.find("\"method\":\"login\"") != std::string::npos);
    CHECK(loginWire.find(kKevinAddress) != std::string::npos);
    CHECK(loginWire.find("\"pass\":\"LX15Pro\"") != std::string::npos);
    CHECK(loginWire.find("\"rx/0\"") != std::string::npos);
    const std::string submitWire = kn::moneroSubmitMessage(
        7, "sess42", "j1", "ddccbbaa", std::string(64, 'c'));
    CHECK(submitWire.find("\"method\":\"submit\"") != std::string::npos);
    CHECK(submitWire.find("\"job_id\":\"j1\"") != std::string::npos);
    CHECK(submitWire.find("\"nonce\":\"ddccbbaa\"") != std::string::npos);
    CHECK(kn::moneroKeepalivedMessage(9, "sess42")
              .find("\"method\":\"keepalived\"") != std::string::npos);

    // Submit classification: only status OK without error counts.
    CHECK(kn::classifyMoneroSubmit(kn::parseStratumLine(
              "{\"id\":7,\"result\":{\"status\":\"OK\"},\"error\":null}")) ==
          kn::MoneroSubmitOutcome::Accepted);
    CHECK(kn::classifyMoneroSubmit(kn::parseStratumLine(
              "{\"id\":7,\"result\":null,\"error\":{\"code\":-1,"
              "\"message\":\"Low difficulty share\"}}")) ==
          kn::MoneroSubmitOutcome::Rejected);
    CHECK(kn::classifyMoneroSubmit(kn::parseStratumLine(
              "{\"id\":7,\"result\":{\"status\":\"REJECTED\"}}")) ==
          kn::MoneroSubmitOutcome::Rejected);
    CHECK(kn::classifyMoneroSubmit(
              kn::parseStratumLine("{\"id\":7,\"result\":{}}")) ==
          kn::MoneroSubmitOutcome::ProtocolError);

    // Settings roundtrip for the Monero fields (no secrets stored).
    kn::Settings s;
    s.coin = 1;
    s.moneroAddress = kKevinAddress;
    s.moneroWorker = "LX15Pro";
    s.moneroFastMode = false;
    const std::string text = kn::serializeSettings(s);
    CHECK(text.find("password") == std::string::npos);
    const auto back = kn::parseSettings(text, 16);
    CHECK(back.coin == 1 && back.moneroAddress == kKevinAddress &&
          back.moneroWorker == "LX15Pro" && !back.moneroFastMode &&
          back.moneroHost == "de.monero.herominers.com" &&
          back.moneroPort == 1111);
    kn::Settings bad;
    bad.coin = 7;
    bad.moneroPort = 99999;
    const auto sanitized = kn::sanitized(bad, 16);
    CHECK(sanitized.coin == 0 && sanitized.moneroPort == 1111);

    // Official RandomX test vector through the engine wrapper.
    std::string detail;
    CHECK(kn::RandomXEngine::selfTest(detail));
    std::printf("%s\n", detail.c_str());

    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("monero_logic ok\n");
    return 0;
}
