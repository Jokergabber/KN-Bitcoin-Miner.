// Etappe 14: local Monero MOCK pool test (127.0.0.1 only, ephemeral
// port, no real pool, no real mining). The mock speaks the CryptoNote
// stratum dialect: login -> result{id, job}, job notification,
// submit (verified by recomputing RandomX in light mode against the
// target), keepalived. A genuinely valid share must be accepted, a
// deliberately invalid one rejected. This proves protocol + engine
// against a mock, NOT against a real pool.
#include "monero_logic.h"
#include "qa_logic.h"
#include "randomx_engine.h"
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

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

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
        for (const auto& l :
             lb.feed(std::string_view(buf, static_cast<size_t>(n))))
            pending += l + "\n";
        if (lb.overflowed()) return false;
    }
}

static std::array<unsigned char, 32> mockSeed() {
    std::array<unsigned char, 32> seed{};
    for (int i = 0; i < 32; ++i) seed[i] = static_cast<unsigned char>(i + 1);
    return seed;
}

static std::vector<unsigned char> mockBlob() {
    std::vector<unsigned char> blob(76, 0);
    blob[0] = 16;  // major version-ish; content only needs to be stable
    for (size_t i = 1; i < blob.size(); ++i)
        blob[i] = static_cast<unsigned char>(i * 7 + 3);
    for (int i = 0; i < 4; ++i) blob[kn::kMoneroNonceOffset + i] = 0;
    return blob;
}

// Easy target: difficulty ~15, a valid nonce shows up quickly.
static const char* kMockTargetHex = "ffffff0f";

static std::string mockJobJson(const std::string& jobId) {
    const auto blob = mockBlob();
    const auto seed = mockSeed();
    return "{\"blob\":\"" + kn::toHex(blob.data(), blob.size()) +
           "\",\"job_id\":\"" + jobId + "\",\"target\":\"" +
           kMockTargetHex + "\",\"seed_hash\":\"" +
           kn::toHex(seed.data(), seed.size()) +
           "\",\"algo\":\"rx/0\",\"height\":3200000}";
}

// Server-side verification: rebuild blob with submitted nonce, hash
// with RandomX (light), compare result + target like a real pool.
static bool verifyShare(kn::RandomXEngine& engine, const std::string& nonceHex,
                        const std::string& resultHex) {
    const auto nonceBytes = kn::fromHex(nonceHex);
    if (nonceBytes.size() != 4) return false;
    auto blob = mockBlob();
    std::memcpy(blob.data() + kn::kMoneroNonceOffset, nonceBytes.data(), 4);
    randomx_vm* vm = engine.createVm();
    if (!vm) return false;
    unsigned char hash[32];
    kn::RandomXEngine::hash(vm, blob.data(), blob.size(), hash);
    randomx_destroy_vm(vm);
    if (kn::toHex(hash, 32) != resultHex) return false;
    const auto target = kn::parseMoneroTarget(kMockTargetHex);
    return target.ok && kn::moneroHashMeetsTarget(hash, target.expanded);
}

static std::string fieldAfter(const std::string& text, const std::string& key) {
    const std::string needle = "\"" + key + "\":\"";
    const size_t pos = text.find(needle);
    if (pos == std::string::npos) return "";
    const size_t start = pos + needle.size();
    const size_t end = text.find('"', start);
    return end == std::string::npos ? "" : text.substr(start, end - start);
}

static void mockServer(Socket listenSock, bool& serverOk) {
    serverOk = false;
    Socket client = accept(listenSock, nullptr, nullptr);
    if (client == kInvalid) return;
    kn::LineBuffer lb;
    std::string pending, line;
    // 1) login with address + worker + rx/0
    if (!readLine(client, lb, pending, line)) { closeSocket(client); return; }
    if (line.find("\"method\":\"login\"") == std::string::npos ||
        line.find("rx/0") == std::string::npos) {
        closeSocket(client);
        return;
    }
    sendAll(client, "{\"id\":1,\"jsonrpc\":\"2.0\",\"result\":{\"id\":"
                    "\"mocksession\",\"job\":" +
                        mockJobJson("mockjob1") +
                        ",\"status\":\"OK\"},\"error\":null}\n");
    kn::RandomXEngine engine;
    std::string detail;
    const auto seed = mockSeed();
    if (!engine.init(seed.data(), false, 1, detail)) {
        closeSocket(client);
        return;
    }
    // 2) valid submit -> accept; 3) keepalived; 4) job push;
    // 5) invalid submit -> reject
    for (int round = 0; round < 3; ++round) {
        if (!readLine(client, lb, pending, line)) {
            closeSocket(client);
            return;
        }
        if (line.find("\"method\":\"keepalived\"") != std::string::npos) {
            sendAll(client, "{\"id\":9,\"jsonrpc\":\"2.0\",\"result\":"
                            "{\"status\":\"KEEPALIVED\"},\"error\":null}\n");
            sendAll(client, "{\"id\":null,\"jsonrpc\":\"2.0\",\"method\":"
                            "\"job\",\"params\":" +
                                mockJobJson("mockjob2") + "}\n");
            continue;
        }
        if (line.find("\"method\":\"submit\"") == std::string::npos) {
            closeSocket(client);
            return;
        }
        const bool valid = verifyShare(engine, fieldAfter(line, "nonce"),
                                       fieldAfter(line, "result"));
        const std::string id = fieldAfter(line, "job_id") == "mockjob1"
                                   ? "11"
                                   : "12";
        if (valid) {
            sendAll(client, "{\"id\":" + id +
                                ",\"jsonrpc\":\"2.0\",\"result\":"
                                "{\"status\":\"OK\"},\"error\":null}\n");
            if (id == "12") { closeSocket(client); return; }  // must reject
        } else {
            sendAll(client,
                    "{\"id\":" + id +
                        ",\"jsonrpc\":\"2.0\",\"result\":null,\"error\":"
                        "{\"code\":-1,\"message\":\"Low difficulty share\"}}\n");
            if (id == "11") { closeSocket(client); return; }  // must accept
        }
    }
    serverOk = true;
    closeSocket(client);
}

int main() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#endif
    Socket listenSock = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(listenSock != kInvalid);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // 127.0.0.1 only
    addr.sin_port = 0;
    CHECK(bind(listenSock, reinterpret_cast<sockaddr*>(&addr),
               sizeof(addr)) == 0);
    CHECK(listen(listenSock, 1) == 0);
    socklen_t addrLen = sizeof(addr);
    CHECK(getsockname(listenSock, reinterpret_cast<sockaddr*>(&addr),
                      &addrLen) == 0);

    bool serverOk = false;
    std::thread server(mockServer, listenSock, std::ref(serverOk));

    Socket client = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(client != kInvalid);
#ifdef _WIN32
    DWORD timeoutMs = 30000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
#else
    timeval tv{30, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
    CHECK(connect(client, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) ==
          0);

    kn::LineBuffer lb;
    std::string pending, line;
    const char* address =
        "46npDJALdFvLAngwYWFPaLL3YW28SxtmWR6N8cQJU1C1DPS17D69Ju3e1GQUsvbstk"
        "EPQFmpGjSmCZDyNfSQiHzJPHHq7Ke";
    CHECK(kn::validMoneroAddress(address));
    CHECK(sendAll(client,
                  kn::moneroLoginMessage(1, address, "LX15Pro") + "\n"));
    CHECK(readLine(client, lb, pending, line));
    const auto loginMsg = kn::parseStratumLine(line);
    CHECK(!loginMsg.hasError);
    const auto login = kn::parseMoneroLoginResult(loginMsg.result);
    CHECK(login.ok && login.sessionId == "mocksession" && login.job.ok);

    // Find a genuinely valid nonce locally (light mode, mock target).
    kn::RandomXEngine engine;
    std::string detail;
    const auto seed = mockSeed();
    CHECK(engine.init(seed.data(), false, 1, detail));
    randomx_vm* vm = engine.createVm();
    CHECK(vm != nullptr);
    uint32_t foundNonce = 0;
    unsigned char foundHash[32] = {};
    bool found = false;
    for (uint32_t nonce = 0; nonce < 100000 && !found; ++nonce) {
        auto blob = login.job.blob;
        CHECK(kn::moneroSetNonce(blob, nonce));
        unsigned char hash[32];
        kn::RandomXEngine::hash(vm, blob.data(), blob.size(), hash);
        if (kn::moneroHashMeetsTarget(hash, login.job.target.expanded)) {
            foundNonce = nonce;
            std::memcpy(foundHash, hash, 32);
            found = true;
        }
    }
    CHECK(found);
    CHECK(sendAll(client,
                  kn::moneroSubmitMessage(11, login.sessionId,
                                          login.job.jobId,
                                          kn::moneroNonceHex(foundNonce),
                                          kn::toHex(foundHash, 32)) +
                      "\n"));
    CHECK(readLine(client, lb, pending, line));
    std::printf("mock reply 11: %s\n", line.c_str());
    CHECK(kn::classifyMoneroSubmit(kn::parseStratumLine(line)) ==
          kn::MoneroSubmitOutcome::Accepted);

    // keepalived -> KEEPALIVED, then a pushed job notification.
    CHECK(sendAll(client,
                  kn::moneroKeepalivedMessage(9, login.sessionId) + "\n"));
    CHECK(readLine(client, lb, pending, line));
    CHECK(line.find("KEEPALIVED") != std::string::npos);
    CHECK(readLine(client, lb, pending, line));
    const auto jobMsg = kn::parseStratumLine(line);
    CHECK(jobMsg.method == "job");
    const auto job2 = kn::parseMoneroJob(jobMsg.params);
    CHECK(job2.ok && job2.jobId == "mockjob2");

    // Deliberately invalid share for job2 must be rejected.
    uint32_t badNonce = foundNonce + 1;
    unsigned char badHash[32] = {};
    for (;;) {
        auto blob = job2.blob;
        kn::moneroSetNonce(blob, badNonce);
        kn::RandomXEngine::hash(vm, blob.data(), blob.size(), badHash);
        if (!kn::moneroHashMeetsTarget(badHash, job2.target.expanded)) break;
        ++badNonce;
    }
    randomx_destroy_vm(vm);
    CHECK(sendAll(client,
                  kn::moneroSubmitMessage(12, login.sessionId, job2.jobId,
                                          kn::moneroNonceHex(badNonce),
                                          kn::toHex(badHash, 32)) +
                      "\n"));
    CHECK(readLine(client, lb, pending, line));
    std::printf("mock reply 12: %s\n", line.c_str());
    CHECK(kn::classifyMoneroSubmit(kn::parseStratumLine(line)) ==
          kn::MoneroSubmitOutcome::Rejected);

    closeSocket(client);
    server.join();
    closeSocket(listenSock);
    CHECK(serverOk);
#ifdef _WIN32
    WSACleanup();
#endif
    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("monero_mock ok (localhost mock, kein echter Pool)\n");
    return 0;
}
