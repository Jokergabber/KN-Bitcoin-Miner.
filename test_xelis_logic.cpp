// Etappe 15: XelisHash v3 official test vectors (xelis-project/
// xelis-hash, MIT), Blake3 vectors, Bech32 address validation,
// stratum parsing, difficulty check and dual-mode logic.
#include "app_logic.h"
#include "xelis_logic.h"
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

int main() {
    // Blake3 official vectors (pattern i % 251).
    {
        auto h = kn::xelis_detail::blake3(
            reinterpret_cast<const unsigned char*>(""), 0);
        CHECK(kn::toHex(h.data(), 32) ==
              "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f"
              "3262");
        std::vector<unsigned char> in(1025);
        for (size_t i = 0; i < in.size(); ++i)
            in[i] = static_cast<unsigned char>(i % 251);
        h = kn::xelis_detail::blake3(in.data(), in.size());
        CHECK(kn::toHex(h.data(), 32) ==
              "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814"
              "b8444");
    }
    // XelisHash v3 official vectors.
    kn::XelisScratchpad pad;
    {
        unsigned char input[112] = {};
        auto h = kn::xelisHashV3(input, 112, pad);
        CHECK(kn::toHex(h.data(), 32) ==
              "69ac67285efd5ca22afc05c4ecee5bda169de4e9ef08fa39d4a6798494cd"
              "67a3");
        // Reused (dirty) scratchpad gives the same hash.
        auto h2 = kn::xelisHashV3(input, 112, pad);
        CHECK(h == h2);
    }
    {
        const unsigned char input[112] = {
            172, 236, 108, 212, 181, 31,  109, 45,  44,  242, 54,  225,
            143, 133, 89,  44,  179, 108, 39,  191, 32,  116, 229, 33,
            63,  130, 33,  120, 185, 89,  146, 141, 10,  79,  183, 107,
            238, 122, 92,  222, 25,  134, 90,  107, 116, 110, 236, 53,
            255, 5,   214, 126, 24,  216, 97,  199, 148, 239, 253, 102,
            199, 184, 232, 253, 158, 145, 86,  187, 112, 81,  78,  70,
            80,  110, 33,  37,  159, 233, 198, 1,   178, 108, 210, 100,
            109, 155, 106, 124, 124, 83,  89,  50,  197, 115, 231, 32,
            74,  2,   92,  47,  25,  220, 135, 249, 122, 172, 220, 137,
            143, 234, 68,  188};
        auto h = kn::xelisHashV3(input, 112, pad);
        CHECK(kn::toHex(h.data(), 32) ==
              "f208b0decb1b68bb162844494f4f41538a650a74c22999155ca30ccee79c4653");
    }
    // Difficulty check: D=1 accepts everything, huge D rejects the
    // zero-input hash above (first byte 0x69), boundary via crafted hash.
    {
        unsigned char hash[32] = {};
        CHECK(kn::xelisHashMeetsDifficulty(hash, 1));
        CHECK(kn::xelisHashMeetsDifficulty(hash, 1000000000ULL));
        std::memset(hash, 0xff, 32);
        CHECK(kn::xelisHashMeetsDifficulty(hash, 1));
        CHECK(!kn::xelisHashMeetsDifficulty(hash, 2));
        CHECK(!kn::xelisHashMeetsDifficulty(hash, 0));
        // Hash = 2^255: meets D=2 (target (2^256-1)/2 = 2^255-1? no:
        // (2^256-1)/2 = 2^255-1, so 2^255 must NOT meet D=2, but
        // 2^255-1 must.
        std::memset(hash, 0, 32);
        hash[0] = 0x80;
        CHECK(!kn::xelisHashMeetsDifficulty(hash, 2));
        hash[0] = 0x7f;
        std::memset(hash + 1, 0xff, 31);
        CHECK(kn::xelisHashMeetsDifficulty(hash, 2));
        CHECK(kn::xelisShareEtaSeconds(1000, 100) == 10.0);
        CHECK(kn::xelisShareEtaSeconds(0, 100) == 0.0);
    }
    // Address validation (public example address from the explorer).
    {
        const char* addr =
            "xel:fsrqxqshz265ked26pet8vkk4d24v0k59znp0ef43pfuvt4dseuqqegmq"
            "zx";
        CHECK(std::strlen(addr) == 63);
        CHECK(kn::checkXelisAddress(addr).ok);
        CHECK(kn::checkXelisAddress(std::string("  ") + addr + "\n").ok);
        std::string mutated = addr;
        mutated[10] = mutated[10] == 'q' ? 'p' : 'q';
        CHECK(!kn::checkXelisAddress(mutated).ok);  // checksum
        CHECK(!kn::checkXelisAddress("").ok);
        CHECK(!kn::checkXelisAddress(
                   "xet:fsrqxqshz265ked26pet8vkk4d24v0k59znp0ef43pfuvt4dseuq"
                   "qegmqzx")
                   .ok);
        CHECK(!kn::checkXelisAddress(std::string(addr) + "qqqq").ok);
        CHECK(!kn::checkXelisAddress(
                   "xel:fsrqxqshz265ked26pet8vkk4d24v0k59znp0ef43pfuvt4dseuqq"
                   "egmqz1")
                   .ok);  // '1' not in Bech32 charset
    }
    // Protocol messages and parsing.
    {
        CHECK(kn::xelisSubscribeMessage(1).find("xel/v3") !=
              std::string::npos);
        auto sub = kn::parseStratumLine(
            "{\"id\":1,\"result\":[\"sess\",\"" + std::string(64, 'a') +
            "\",32,\"" + std::string(64, 'b') + "\"]}");
        auto sr = kn::parseXelisSubscribeResult(sub.result);
        CHECK(sr.ok && sr.sessionId == "sess");
        CHECK(sr.extraNonce[0] == 0xaa && sr.publicKey[0] == 0xbb);
        auto bad = kn::parseStratumLine("{\"id\":1,\"result\":[\"s\",\"zz\"]}");
        CHECK(!kn::parseXelisSubscribeResult(bad.result).ok);

        auto notify = kn::parseStratumLine(
            "{\"id\":null,\"method\":\"mining.notify\",\"params\":[\"job1\","
            "\"19726D97F49\",\"" +
            std::string(64, 'c') + "\",\"xel/v3\",true]}");
        auto job = kn::parseXelisNotify(notify.params);
        CHECK(job.ok && job.jobId == "job1" && job.cleanJobs);
        CHECK(job.timestampMs == 0x19726D97F49ULL);
        auto wrongAlgo = kn::parseStratumLine(
            "{\"method\":\"mining.notify\",\"params\":[\"j\",\"1\",\"" +
            std::string(64, 'c') + "\",\"xel/v2\",true]}");
        CHECK(!kn::parseXelisNotify(wrongAlgo.params).ok);

        auto diff = kn::parseStratumLine(
            "{\"method\":\"mining.set_difficulty\",\"params\":[5000]}");
        uint64_t d = 0;
        CHECK(kn::parseXelisDifficulty(diff.params, d) && d == 5000);
        auto diffBad = kn::parseStratumLine(
            "{\"method\":\"mining.set_difficulty\",\"params\":[0]}");
        CHECK(!kn::parseXelisDifficulty(diffBad.params, d));

        // MinerWork layout: nonce big-endian at bytes 40..47.
        auto work = kn::xelisMinerWork(job, sr.extraNonce, sr.publicKey,
                                       0x0102030405060708ULL);
        CHECK(work.size() == 112);
        CHECK(work[40] == 0x01 && work[47] == 0x08);
        CHECK(work[48] == 0xaa && work[80] == 0xbb);
        CHECK(kn::xelisSubmitMessage(4, "LX15Pro", "job1",
                                     0x0102030405060708ULL)
                  .find("0102030405060708") != std::string::npos);

        auto ok = kn::parseStratumLine("{\"id\":4,\"result\":true}");
        CHECK(kn::classifyXelisSubmit(ok) ==
              kn::XelisSubmitOutcome::Accepted);
        auto rej = kn::parseStratumLine(
            "{\"id\":4,\"result\":null,\"error\":{\"code\":23,\"message\":"
            "\"Low difficulty share\"}}");
        CHECK(kn::classifyXelisSubmit(rej) ==
              kn::XelisSubmitOutcome::Rejected);
    }
    // Dual split validation and counters / shared thermal stop.
    {
        CHECK(kn::validateDualSplit(4, 4, 16).ok);
        CHECK(kn::validateDualSplit(8, 8, 16).ok);
        CHECK(!kn::validateDualSplit(9, 8, 16).ok);
        CHECK(!kn::validateDualSplit(0, 4, 16).ok);
        CHECK(!kn::validateDualSplit(4, 0, 16).ok);
        CHECK(!kn::validateDualSplit(1, 1, 1).ok);
        kn::DualCounters c;
        c.moneroAccepted = 3;
        c.xelisRejected = 2;
        CHECK(c.moneroAccepted == 3 && c.xelisAccepted == 0);
        c.reset();
        CHECK(c.moneroAccepted == 0 && c.xelisRejected == 0);
        CHECK(kn::dualMiningAllowed(true, true, true));
        CHECK(!kn::dualMiningAllowed(false, true, true));  // thermal stop
        CHECK(!kn::dualMiningAllowed(true, false, true));
        CHECK(!kn::dualMiningAllowed(true, true, false));
    }
    // Settings roundtrip for Xelis/dual (address empty by default).
    {
        kn::Settings s;
        CHECK(s.xelisAddress.empty());
        s.coin = 3;
        s.xelisAddress =
            "xel:fsrqxqshz265ked26pet8vkk4d24v0k59znp0ef43pfuvt4dseuqqegmq"
            "zx";
        s.dualMoneroThreads = 6;
        s.dualXelisThreads = 2;
        auto parsed = kn::parseSettings(kn::serializeSettings(s), 16);
        CHECK(parsed.coin == 3);
        CHECK(parsed.xelisAddress == s.xelisAddress);
        CHECK(parsed.xelisHost == "de.xelis.herominers.com");
        CHECK(parsed.xelisPort == 1225);
        CHECK(parsed.dualMoneroThreads == 6 && parsed.dualXelisThreads == 2);
    }
    if (failures == 0) std::printf("test_xelis_logic: alle Checks ok\n");
    return failures ? 1 : 0;
}
