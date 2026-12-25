// Etappe 12: simulated real-pool Stratum answers. The old inline
// parser rejected shapes real pools send (string ids, error:false,
// notifications before the subscribe reply, fragmented/multiple lines)
// and the GUI only said "Subscribe-Antwort ungueltig oder unerwartet".
// These tests pin the tolerant parser in stratum_logic.h plus the
// LineBuffer framing. No network, no real pool, no mining.
#include "stratum_logic.h"
#include "qa_logic.h"
#include <cstdio>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static kn::SubscribeInfo subscribeOf(const std::string& line) {
    const auto m = kn::parseStratumLine(line);
    CHECK(m.kind == kn::StratumKind::Response);
    return kn::parseSubscribeResult(m.result);
}

int main() {
    // Standard subscribe reply (Braiins/ckpool style).
    {
        const auto info = subscribeOf(
            "{\"id\":1,\"result\":[[[\"mining.set_difficulty\",\"b4b6693b\"],"
            "[\"mining.notify\",\"b4b6693b\"]],\"08000002\",4],\"error\":null}");
        CHECK(info.ok && info.extranonce1Hex == "08000002" &&
              info.extranonce2Size == 4);
    }
    // error:false must NOT count as an error (old parser bug).
    {
        const auto m = kn::parseStratumLine(
            "{\"id\":1,\"result\":[[],\"a1b2\",4],\"error\":false}");
        CHECK(!m.hasError);
        CHECK(kn::parseSubscribeResult(m.result).ok);
    }
    // String request id "1" (old parser dropped the whole message).
    {
        const auto m = kn::parseStratumLine(
            "{\"id\":\"1\",\"result\":[[[\"mining.notify\",\"x\"]],\"ff00\",8],"
            "\"error\":null}");
        CHECK(m.kind == kn::StratumKind::Response && m.hasId && m.id == 1);
        CHECK(kn::parseSubscribeResult(m.result).extranonce2Size == 8);
    }
    // null subscriptions, upper-case / 0x / odd-length extranonce1,
    // size as string, larger size.
    CHECK(subscribeOf("{\"id\":1,\"result\":[null,\"A1B2C3\",4],\"error\":null}")
              .extranonce1Hex == "a1b2c3");
    CHECK(subscribeOf("{\"id\":1,\"result\":[[],\"0xabc\",\"4\"],\"error\":null}")
              .extranonce1Hex == "0abc");
    CHECK(subscribeOf("{\"id\":1,\"result\":[[],\"\",16],\"error\":null}").ok);
    CHECK(subscribeOf("{\"id\":1,\"result\":[[],\"aabb\",32],\"error\":null}").ok);
    CHECK(!subscribeOf("{\"id\":1,\"result\":[[],\"aabb\",0],\"error\":null}").ok);
    CHECK(!subscribeOf("{\"id\":1,\"result\":[[],\"zz\",4],\"error\":null}").ok);
    // Two-element and object shapes.
    CHECK(subscribeOf("{\"id\":1,\"result\":[\"aabbcc\",4],\"error\":null}").ok);
    CHECK(subscribeOf("{\"id\":1,\"result\":{\"extranonce1\":\"aabb\","
                      "\"extranonce2_size\":4},\"error\":null}").ok);
    // Rejections carry a German reason instead of a bare "ungueltig".
    {
        const auto info = subscribeOf(
            "{\"id\":1,\"result\":false,\"error\":null}");
        CHECK(!info.ok && !info.problem.empty());
        const auto info2 = subscribeOf(
            "{\"id\":1,\"result\":null,\"error\":null}");
        CHECK(!info2.ok && info2.problem.find("Stratum V1") != std::string::npos);
        const auto m = kn::parseStratumLine(
            "{\"id\":1,\"result\":null,\"error\":[20,\"Invalid method\",null]}");
        CHECK(m.hasError && m.errorText.find("Invalid method") != std::string::npos);
    }
    // Asynchronous notifications BEFORE the subscribe reply, several
    // lines in one packet, CRLF, and byte-wise fragmentation.
    {
        const std::string stream =
            "{\"id\":null,\"method\":\"mining.set_difficulty\",\"params\":[512]}\r\n"
            "{\"id\":null,\"method\":\"mining.notify\",\"params\":[\"job1\"]}\n"
            "{\"id\":1,\"result\":[[[\"mining.notify\",\"s\"]],\"08000002\",4],\"error\":null}\n";
        kn::LineBuffer lb;
        std::vector<std::string> lines;
        for (char c : stream)  // worst-case fragmentation: 1 byte each
            for (auto& l : lb.feed(std::string_view(&c, 1)))
                lines.push_back(l);
        CHECK(lines.size() == 3);
        const auto d = kn::parseStratumLine(lines[0]);
        CHECK(d.kind == kn::StratumKind::Notification &&
              d.method == "mining.set_difficulty");
        double diff = 0;
        CHECK(kn::parseDifficultyParams(d, diff) && diff == 512);
        const auto n = kn::parseStratumLine(lines[1]);
        CHECK(n.kind == kn::StratumKind::Notification &&
              n.method == "mining.notify");
        CHECK(subscribeOf(lines[2]).ok);
        // Same stream in one chunk gives the same three lines.
        kn::LineBuffer lb2;
        CHECK(lb2.feed(stream).size() == 3);
    }
    // Difficulty as string, unknown methods tolerated, server requests.
    {
        double diff = 0;
        CHECK(kn::parseDifficultyParams(
            kn::parseStratumLine("{\"method\":\"mining.set_difficulty\","
                                 "\"params\":[\"0.001\"]}"), diff) &&
              diff == 0.001);
        const auto unknown = kn::parseStratumLine(
            "{\"id\":null,\"method\":\"mining.extranonce.subscribe\","
            "\"params\":[true]}");
        CHECK(unknown.kind == kn::StratumKind::Notification);
        const auto req = kn::parseStratumLine(
            "{\"id\":7,\"method\":\"client.get_version\",\"params\":[]}");
        CHECK(req.kind == kn::StratumKind::ServerRequest && req.id == 7);
        const auto msg = kn::parseStratumLine(
            "{\"id\":null,\"method\":\"client.show_message\","
            "\"params\":[\"Pool wartet\"]}");
        CHECK(msg.kind == kn::StratumKind::Notification);
    }
    // set_extranonce params.
    {
        kn::SubscribeInfo info;
        CHECK(kn::parseSetExtranonceParams(
            kn::parseStratumLine("{\"method\":\"mining.set_extranonce\","
                                 "\"params\":[\"11223344\",4]}"), info) &&
              info.ok && info.extranonce1Hex == "11223344");
    }
    // Authorize variants.
    CHECK(kn::authorizeSucceeded(kn::parseStratumLine(
        "{\"id\":2,\"result\":true,\"error\":null}")));
    CHECK(kn::authorizeSucceeded(kn::parseStratumLine(
        "{\"id\":\"2\",\"result\":true,\"error\":false}")));
    CHECK(!kn::authorizeSucceeded(kn::parseStratumLine(
        "{\"id\":2,\"result\":false,\"error\":null}")));
    CHECK(!kn::authorizeSucceeded(kn::parseStratumLine(
        "{\"id\":2,\"result\":null,\"error\":[24,\"Unauthorized worker\",null]}")));
    // Garbage is Invalid with a reason, never a crash.
    CHECK(kn::parseStratumLine("this is not json").kind ==
          kn::StratumKind::Invalid);
    CHECK(kn::parseStratumLine("").kind == kn::StratumKind::Invalid);
    CHECK(kn::parseStratumLine("[1,2,3]").kind == kn::StratumKind::Invalid);
    CHECK(kn::parseStratumLine("{\"id\":true,\"result\":true}").kind ==
          kn::StratumKind::Invalid);
    // Debug redaction: password never survives, worker is masked.
    {
        const std::string line =
            "{\"id\":2,\"method\":\"mining.authorize\",\"params\":"
            "[\"bc1qexamplewallet.worker1\",\"geheim123\"]}";
        const std::string clean = kn::redactSecret(line, "geheim123");
        CHECK(clean.find("geheim123") == std::string::npos);
        CHECK(kn::maskWorker("bc1qexamplewallet.worker1").find("example") ==
              std::string::npos);
    }
    // ExtraNonce2 up to 32 bytes, overflow still refused.
    {
        std::vector<unsigned char> out;
        CHECK(kn::encodeExtraNonce2(0x0102030405060708ULL, 32, out) &&
              out.size() == 32 && out[24] == 1 && out[31] == 8);
        CHECK(!kn::encodeExtraNonce2(256, 1, out));
        CHECK(kn::validSubscribeResult("aabb", 32));
    }
    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("stratum_logic ok (simulierte Pool-Antworten, kein echter Pool)\n");
    return 0;
}
