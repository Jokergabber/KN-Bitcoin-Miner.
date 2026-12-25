// Etappe 8 (v0.9.5): local Stratum MOCK test. A test server on
// 127.0.0.1 (ephemeral port, no real pool, no real mining) speaks
// subscribe/authorize/set_difficulty/notify/submit. The client side
// uses the same pure logic as the app (Session, buildHeaderPrefix,
// scan, shareTarget, classifySubmit, LineBuffer). The mock verifies
// the submitted share by recomputing SHA-256d against the target and
// replies result=true only for a genuinely valid share; a deliberately
// invalid share must be rejected. This proves the protocol logic
// against a mock, NOT against a real pool.
#include "mining_logic.h"
#include "qa_logic.h"
#include "gpu_logic.h"
#include "stratum_logic.h"
#include "target.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
static const Socket kInvalid = INVALID_SOCKET;
static void closeSocket(Socket s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket = int;
static const Socket kInvalid = -1;
static void closeSocket(Socket s) { close(s); }
#endif

extern "C" uint32_t scan(const unsigned char*, const unsigned char*, uint32_t,
                         uint32_t, uint32_t*, uint32_t);

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static bool sendAll(Socket s, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const int n = send(s, data.data() + sent,
                           static_cast<int>(data.size() - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

// Read one '\n'-terminated line with the bounded buffer (like the app).
static bool readLine(Socket s, kn::LineBuffer& lb, std::string& pending,
                     std::string& line) {
    for (;;) {
        const size_t nl = pending.find('\n');
        if (nl != std::string::npos) {
            line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            return true;
        }
        char buf[4096];
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) return false;
        for (const auto& l : lb.feed(std::string_view(buf, static_cast<size_t>(n))))
            pending += l + "\n";
    }
}

// Extract the n-th quoted string after "params" (mock-grade parsing of
// our own client's submit; the share itself is verified for real).
static std::vector<std::string> quotedStrings(const std::string& text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '"') continue;
        const size_t end = text.find('"', i + 1);
        if (end == std::string::npos) break;
        out.push_back(text.substr(i + 1, end - i - 1));
        i = end;
    }
    return out;
}

static const double kMockDifficulty = 1e-7;  // ~1 valid nonce per 429

static kn::JobFields mockJob() {
    kn::JobFields j;
    j.jobId = "mockjob1";
    j.prevHashHex = std::string(64, '0');
    j.coinb1Hex = "01000000010000000000000000000000000000000000000000000000000000000000000000ffffffff";
    j.coinb2Hex = "ffffffff0100f2052a010000001976a914000000000000000000000000000000000000000088ac00000000";
    j.merkleBranchHex = {std::string(64, '1')};
    j.versionHex = "20000000";
    j.bitsHex = "1d00ffff";
    j.ntimeHex = "65f00000";
    return j;
}

// Server-side share verification: rebuild header, hash, compare target.
static bool verifyShare(const std::string& extranonce2Hex,
                        const std::string& ntimeHex,
                        const std::string& nonceHex) {
    kn::JobFields j = mockJob();
    j.ntimeHex = ntimeHex;
    std::array<unsigned char, 76> header{};
    const auto en1 = kn::fromHex("a1b2c3d4");
    const auto en2 = kn::fromHex(extranonce2Hex);
    if (!kn::buildHeaderPrefix(j, en1, en2, header)) return false;
    const auto nonceBytes = kn::fromHex(nonceHex);
    if (nonceBytes.size() != 4) return false;
    unsigned char block[80];
    std::memcpy(block, header.data(), 76);
    // Submit nonce is big-endian hex; header stores it little-endian.
    for (int i = 0; i < 4; ++i) block[76 + i] = nonceBytes[3 - i];
    const auto hash = kn::sha256d(block, 80);
    unsigned char target[32];
    if (!shareTarget(kMockDifficulty, target)) return false;
    for (int i = 0; i < 32; ++i) {
        const unsigned char tb = target[31 - i];
        if (hash[static_cast<size_t>(i)] != tb)
            return hash[static_cast<size_t>(i)] < tb;
    }
    return true;  // equal counts
}

static void mockServer(Socket listenSock, bool& serverOk) {
    serverOk = false;
    Socket client = accept(listenSock, nullptr, nullptr);
    if (client == kInvalid) return;
    kn::LineBuffer lb;
    std::string pending, line;
    // 1) subscribe
    if (!readLine(client, lb, pending, line)) { closeSocket(client); return; }
    if (line.find("mining.subscribe") == std::string::npos) { closeSocket(client); return; }
    if (line.find("KNMiner") == std::string::npos) { closeSocket(client); return; }
    // Etappe 12, real-pool shapes the old parser choked on: async
    // notifications BEFORE the subscribe reply, an unknown method, a
    // server request, CRLF, fragmentation, string id, error:false.
    sendAll(client, "{\"id\":null,\"method\":\"mining.set_difficulty\",\"params\":[1e-7]}\r\n");
    sendAll(client, "{\"id\":null,\"method\":\"client.show_message\",\"params\":[\"Mock bereit\"]}\n");
    sendAll(client, "{\"id\":null,\"method\":\"mining.extranonce.subscribe\",\"params\":[true]}\n");
    const std::string reply =
        "{\"id\":\"1\",\"result\":[[[\"mining.set_difficulty\",\"1\"],"
        "[\"mining.notify\",\"1\"]],\"a1b2c3d4\",4],\"error\":false}\n";
    for (size_t i = 0; i < reply.size(); i += 7)  // fragmented delivery
        sendAll(client, reply.substr(i, 7));
    // 2) authorize (mock password, never a real credential)
    if (!readLine(client, lb, pending, line)) { closeSocket(client); return; }
    if (line.find("mining.authorize") == std::string::npos) { closeSocket(client); return; }
    sendAll(client, "{\"id\":2,\"result\":true,\"error\":false}\n");
    // 3) difficulty + job; also one malformed line the client must drop.
    const kn::JobFields j = mockJob();
    sendAll(client, "this is not json\n");
    sendAll(client, "{\"id\":null,\"method\":\"mining.set_difficulty\",\"params\":[1e-7]}\n");
    sendAll(client, "{\"id\":null,\"method\":\"mining.notify\",\"params\":[\"" +
                    j.jobId + "\",\"" + j.prevHashHex + "\",\"" + j.coinb1Hex +
                    "\",\"" + j.coinb2Hex + "\",[\"" + j.merkleBranchHex[0] +
                    "\"],\"" + j.versionHex + "\",\"" + j.bitsHex + "\",\"" +
                    j.ntimeHex + "\",true]}\n");
    // 4) three submits: CPU-path valid (accept), invalid (reject),
    //    GPU-path valid with GPU ExtraNonce2 range (accept, Etappe 9).
    for (int round = 0; round < 3; ++round) {
        if (!readLine(client, lb, pending, line)) { closeSocket(client); return; }
        if (line.find("mining.submit") == std::string::npos) { closeSocket(client); return; }
        const auto strings = quotedStrings(line);
        // "id","method","mining.submit","params",worker,job,extranonce2,ntime,nonce
        if (strings.size() < 9) { closeSocket(client); return; }
        const bool valid = verifyShare(strings[6], strings[7], strings[8]);
        const std::string id = round == 0 ? "11" : (round == 1 ? "12" : "13");
        if (valid)
            sendAll(client, "{\"id\":" + id + ",\"result\":true,\"error\":null}\n");
        else
            sendAll(client, "{\"id\":" + id +
                            ",\"result\":null,\"error\":[23,\"Low difficulty share\",null]}\n");
        if (round == 0 && !valid) { closeSocket(client); return; }
        if (round == 1 && valid) { closeSocket(client); return; }
        if (round == 2 && !valid) { closeSocket(client); return; }
    }
    serverOk = true;
    closeSocket(client);
}

int main() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { std::printf("WSAStartup failed\n"); return 1; }
#endif
    Socket listenSock = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(listenSock != kInvalid);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // 127.0.0.1 only
    addr.sin_port = 0;                              // ephemeral
    CHECK(bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    CHECK(listen(listenSock, 1) == 0);
    socklen_t addrLen = sizeof(addr);
    CHECK(getsockname(listenSock, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);

    bool serverOk = false;
    std::thread server(mockServer, listenSock, std::ref(serverOk));

    Socket client = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(client != kInvalid);
#ifdef _WIN32
    DWORD timeoutMs = 10000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
#else
    timeval tv{10, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
    CHECK(connect(client, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);

    kn::Session session;
    kn::LineBuffer lb;
    std::string pending, line;
    CHECK(session.onConnected());
    CHECK(sendAll(client, "{\"id\":1,\"method\":\"mining.subscribe\","
                          "\"params\":[\"KNMiner/1.0.1\"]}\n"));
    // Notifications may arrive before the subscribe reply; route by
    // kind/id like the app does instead of expecting the reply first.
    int notifications = 0;
    kn::SubscribeInfo subInfo;
    for (;;) {
        CHECK(readLine(client, lb, pending, line));
        const auto msg = kn::parseStratumLine(line);
        if (msg.kind == kn::StratumKind::Notification) {
            ++notifications;
            if (msg.method == "mining.set_difficulty") {
                double d = 0;
                CHECK(kn::parseDifficultyParams(msg, d) &&
                      kn::validDifficulty(d));
            }
            continue;
        }
        CHECK(msg.kind == kn::StratumKind::Response && msg.id == 1);
        CHECK(!msg.hasError);  // error:false is not an error
        subInfo = kn::parseSubscribeResult(msg.result);
        break;
    }
    CHECK(notifications == 3);
    CHECK(subInfo.ok && subInfo.extranonce1Hex == "a1b2c3d4" &&
          subInfo.extranonce2Size == 4);
    CHECK(session.onSubscribeResult(subInfo.ok));
    CHECK(sendAll(client, "{\"id\":2,\"method\":\"mining.authorize\","
                          "\"params\":[\"mockworker\",\"x\"]}\n"));
    CHECK(readLine(client, lb, pending, line));
    CHECK(kn::authorizeSucceeded(kn::parseStratumLine(line)));
    CHECK(session.onAuthorizeResult(true));
    CHECK(session.authorized());

    // Malformed line, then set_difficulty, then notify.
    CHECK(readLine(client, lb, pending, line));
    CHECK(line.find("not json") != std::string::npos);  // dropped by app logic
    CHECK(readLine(client, lb, pending, line));
    CHECK(line.find("mining.set_difficulty") != std::string::npos);
    CHECK(kn::validDifficulty(kMockDifficulty));
    CHECK(readLine(client, lb, pending, line));
    CHECK(line.find("mining.notify") != std::string::npos);
    CHECK(line.find("mockjob1") != std::string::npos);

    // Find a genuinely valid nonce for the mock job (local computation,
    // mock difficulty; this is a test vector search, not pool mining).
    const kn::JobFields job = mockJob();
    CHECK(kn::validJobFields(job));
    std::array<unsigned char, 76> header{};
    const auto en1 = kn::fromHex("a1b2c3d4");
    std::vector<unsigned char> en2;
    CHECK(kn::encodeExtraNonce2(0, 4, en2));
    CHECK(kn::buildHeaderPrefix(job, en1, en2, header));
    unsigned char target[32];
    CHECK(shareTarget(kMockDifficulty, target));
    uint32_t foundNonce = 0;
    bool found = false;
    for (uint32_t start = 0; start < 1000000 && !found; start += 4096) {
        uint32_t out[16];
        const uint32_t n = scan(header.data(), target, start, 4096, out, 16);
        if (n > 0) { foundNonce = out[0]; found = true; }
    }
    CHECK(found);
    char nonceHex[16];
    std::snprintf(nonceHex, sizeof(nonceHex), "%08x", foundNonce);
    // The mock's own verification must agree before we submit.
    CHECK(verifyShare("00000000", job.ntimeHex, nonceHex));

    CHECK(sendAll(client, std::string("{\"id\":11,\"method\":\"mining.submit\","
                                      "\"params\":[\"mockworker\",\"mockjob1\","
                                      "\"00000000\",\"") +
                          job.ntimeHex + "\",\"" + nonceHex + "\"]}\n"));
    CHECK(readLine(client, lb, pending, line));
    std::printf("mock reply 11: %s\n", line.c_str());
    CHECK(line.find("\"id\":11") != std::string::npos);
    const bool accepted = line.find("\"result\":true") != std::string::npos &&
                          line.find("\"error\":null") != std::string::npos;
    CHECK(kn::classifySubmit(!accepted, accepted, accepted) ==
          kn::SubmitOutcome::Accepted);

    // Deliberately invalid share: pick a nonce the verifier rejects.
    uint32_t badNonce = foundNonce + 1;
    char badHex[16];
    for (;;) {
        std::snprintf(badHex, sizeof(badHex), "%08x", badNonce);
        if (!verifyShare("00000000", job.ntimeHex, badHex)) break;
        ++badNonce;
    }
    CHECK(sendAll(client, std::string("{\"id\":12,\"method\":\"mining.submit\","
                                      "\"params\":[\"mockworker\",\"mockjob1\","
                                      "\"00000000\",\"") +
                          job.ntimeHex + "\",\"" + badHex + "\"]}\n"));
    CHECK(readLine(client, lb, pending, line));
    CHECK(line.find("\"id\":12") != std::string::npos);
    CHECK(line.find("Low difficulty") != std::string::npos);
    CHECK(kn::classifySubmit(true, false, false) == kn::SubmitOutcome::Rejected);


    // Etappe 9 GPU submit path, honestly simulated: no GPU here, so the
    // nonce comes from the host reference with kernel semantics
    // (gpuReferenceScan) and the GPU ExtraNonce2 range (upper bit).
    // The guards are the real ones from gpu_logic.h; only a share that
    // passes gpuSubmitAllowed is sent, the mock verifies it for real.
    {
        using kn::GpuDecision;
        const auto allowed = kn::gpuDecision(true, true, true, 60, 80, true);
        CHECK(allowed == GpuDecision::Allowed);
        CHECK(kn::gpuSubmitAllowed(allowed, session.authorized(), true, true, 0, 64));
        // Every missing precondition must block the GPU submit:
        CHECK(!kn::gpuSubmitAllowed(kn::gpuDecision(false, true, true, 60, 80, true),
                                    true, true, true, 0, 64));   // not enabled
        CHECK(!kn::gpuSubmitAllowed(kn::gpuDecision(true, true, false, 60, 80, true),
                                    true, true, true, 0, 64));   // no self-test
        CHECK(!kn::gpuSubmitAllowed(kn::gpuDecision(true, true, true, 60, 80, false),
                                    true, true, true, 0, 64));   // stale temp
        CHECK(!kn::gpuSubmitAllowed(kn::gpuDecision(true, true, true, 85, 80, true),
                                    true, true, true, 0, 64));   // over limit
        CHECK(!kn::gpuSubmitAllowed(allowed, false, true, true, 0, 64));  // unauth
        CHECK(!kn::gpuSubmitAllowed(allowed, true, false, true, 0, 64));  // offline
        CHECK(!kn::gpuSubmitAllowed(allowed, true, true, false, 0, 64));  // stale job
        CHECK(!kn::gpuSubmitAllowed(allowed, true, true, true, 64, 64));  // pending cap

        std::vector<unsigned char> gpuEn2;
        CHECK(kn::encodeExtraNonce2(uint64_t(1) << 31, 4, gpuEn2));  // GPU range
        std::array<unsigned char, 76> gpuHeader{};
        CHECK(kn::buildHeaderPrefix(job, en1, gpuEn2, gpuHeader));
        std::vector<uint32_t> gpuFound;
        for (uint32_t start = 0; start < 1000000 && gpuFound.empty(); start += 4096)
            gpuFound = kn::gpuReferenceScan(gpuHeader.data(), target, start, 4096);
        CHECK(!gpuFound.empty());
        char gpuNonceHex[16];
        std::snprintf(gpuNonceHex, sizeof(gpuNonceHex), "%08x", gpuFound[0]);
        CHECK(verifyShare("80000000", job.ntimeHex, gpuNonceHex));
        CHECK(sendAll(client, std::string("{\"id\":13,\"method\":\"mining.submit\","
                                          "\"params\":[\"mockworker\",\"mockjob1\","
                                          "\"80000000\",\"") +
                              job.ntimeHex + "\",\"" + gpuNonceHex + "\"]}\n"));
        CHECK(readLine(client, lb, pending, line));
        std::printf("mock reply 13 (GPU path): %s\n", line.c_str());
        CHECK(line.find("\"id\":13") != std::string::npos);
        CHECK(line.find("\"result\":true") != std::string::npos);
        CHECK(kn::classifySubmit(false, true, true) == kn::SubmitOutcome::Accepted);
    }

    closeSocket(client);
    server.join();
    closeSocket(listenSock);
    CHECK(serverOk);
#ifdef _WIN32
    WSACleanup();
#endif
    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("stratum_mock ok (localhost mock, kein echter Pool)\n");
    return 0;
}
