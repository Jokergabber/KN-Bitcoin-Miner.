// Etappe 15: local Xelis MOCK pool test (127.0.0.1 only, ephemeral
// port, no real pool, no real mining). The mock speaks the Xelis
// stratum dialect: subscribe -> [session, extranonce, len, pubkey],
// authorize -> true, set_difficulty, notify, submit (verified by
// recomputing XelisHash v3 against the difficulty). A genuinely
// valid share must be accepted, a deliberately invalid one
// rejected. This proves protocol + engine against a mock, NOT
// against a real pool.
#include "qa_logic.h"
#include "xelis_logic.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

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

static const uint64_t kDifficulty = 64;  // low: share found quickly
static std::array<unsigned char, 32> mockExtra() {
    std::array<unsigned char, 32> a{};
    for (int i = 0; i < 32; ++i) a[i] = static_cast<unsigned char>(0xa0 + i);
    return a;
}
static std::array<unsigned char, 32> mockPub() {
    std::array<unsigned char, 32> a{};
    for (int i = 0; i < 32; ++i) a[i] = static_cast<unsigned char>(0x50 + i);
    return a;
}
static kn::XelisJob mockJob() {
    kn::XelisJob j;
    j.ok = true;
    j.jobId = "mockjob1";
    j.timestampMs = 1766620800000ULL;
    for (int i = 0; i < 32; ++i)
        j.headerWorkHash[i] = static_cast<unsigned char>(i * 7 + 3);
    return j;
}

int main() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#endif
    Socket listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(listener != kInvalid);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) ==
          0);
    CHECK(listen(listener, 1) == 0);
    socklen_t addrLen = sizeof(addr);
    getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &addrLen);
    const int port = ntohs(addr.sin_port);

    std::thread server([listener] {
        Socket client = accept(listener, nullptr, nullptr);
        if (client == kInvalid) return;
        kn::LineBuffer lb;
        std::string pending, line;
        kn::XelisScratchpad pad;
        int submits = 0;
        while (readLine(client, lb, pending, line)) {
            auto msg = kn::parseStratumLine(line);
            if (msg.method == "mining.subscribe") {
                auto extra = mockExtra();
                auto pub = mockPub();
                sendAll(client,
                        "{\"id\":1,\"result\":[\"mock-session\",\"" +
                            kn::toHex(extra.data(), 32) + "\",32,\"" +
                            kn::toHex(pub.data(), 32) + "\"]}\n");
            } else if (msg.method == "mining.authorize") {
                sendAll(client, "{\"id\":2,\"result\":true}\n");
                sendAll(client,
                        "{\"id\":null,\"method\":\"mining.set_difficulty\","
                        "\"params\":[" +
                            std::to_string(kDifficulty) + "]}\n");
                auto job = mockJob();
                char tsHex[32];
                std::snprintf(tsHex, sizeof(tsHex), "%llx",
                              static_cast<unsigned long long>(
                                  job.timestampMs));
                sendAll(client,
                        "{\"id\":null,\"method\":\"mining.notify\","
                        "\"params\":[\"mockjob1\",\"" +
                            std::string(tsHex) + "\",\"" +
                            kn::toHex(job.headerWorkHash.data(), 32) +
                            "\",\"xel/v3\",true]}\n");
                // Pool ping: client must answer mining.pong.
                sendAll(client, "{\"id\":77,\"method\":\"mining.ping\"}\n");
            } else if (msg.method == "mining.pong") {
                // expected, no reply
            } else if (msg.method == "mining.submit") {
                ++submits;
                bool valid = false;
                if (msg.params.type == kn::StratumJson::Type::Array &&
                    msg.params.array.size() >= 3 &&
                    msg.params.array[2].type ==
                        kn::StratumJson::Type::String) {
                    auto nonceBytes = kn::fromHex(msg.params.array[2].str);
                    if (nonceBytes.size() == 8) {
                        uint64_t nonce = 0;
                        for (int i = 0; i < 8; ++i)
                            nonce = (nonce << 8) | nonceBytes[i];
                        auto work = kn::xelisMinerWork(
                            mockJob(), mockExtra(), mockPub(), nonce);
                        auto hash =
                            kn::xelisHashV3(work.data(), work.size(), pad);
                        valid = kn::xelisHashMeetsDifficulty(hash.data(),
                                                             kDifficulty);
                    }
                }
                if (valid) {
                    sendAll(client, "{\"id\":" + std::to_string(msg.id) +
                                        ",\"result\":true}\n");
                } else {
                    sendAll(client,
                            "{\"id\":" + std::to_string(msg.id) +
                                ",\"result\":null,\"error\":{\"code\":23,"
                                "\"message\":\"Low difficulty share\"}}\n");
                }
                if (submits >= 2) break;
            }
        }
        closeSocket(client);
    });

    Socket client = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(client != kInvalid);
    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    serverAddr.sin_port = htons(static_cast<uint16_t>(port));
    CHECK(connect(client, reinterpret_cast<sockaddr*>(&serverAddr),
                  sizeof(serverAddr)) == 0);
    kn::LineBuffer lb;
    std::string pending, line;
    CHECK(sendAll(client, kn::xelisSubscribeMessage(1) + "\n"));
    CHECK(readLine(client, lb, pending, line));
    auto subMsg = kn::parseStratumLine(line);
    auto sub = kn::parseXelisSubscribeResult(subMsg.result);
    CHECK(sub.ok);
    const char* address =
        "xel:fsrqxqshz265ked26pet8vkk4d24v0k59znp0ef43pfuvt4dseuqqegmqzx";
    CHECK(sendAll(client,
                  kn::xelisAuthorizeMessage(2, address, "LX15Pro") + "\n"));
    kn::XelisJob job;
    uint64_t difficulty = 0;
    bool authorized = false, pinged = false;
    for (int i = 0; i < 6 && (!job.ok || !pinged); ++i) {
        CHECK(readLine(client, lb, pending, line));
        auto msg = kn::parseStratumLine(line);
        if (msg.method == "mining.set_difficulty")
            CHECK(kn::parseXelisDifficulty(msg.params, difficulty));
        else if (msg.method == "mining.notify")
            job = kn::parseXelisNotify(msg.params);
        else if (msg.method == "mining.ping") {
            pinged = true;
            CHECK(sendAll(client, kn::xelisPongMessage(msg.id) + "\n"));
        } else if (msg.hasId && msg.id == 2)
            authorized = msg.hasResult && !msg.hasError;
    }
    CHECK(authorized);
    CHECK(job.ok && difficulty == kDifficulty);
    CHECK(pinged);

    // Find a genuinely valid share locally (difficulty 64).
    kn::XelisScratchpad pad;
    uint64_t validNonce = 0;
    bool found = false;
    for (uint64_t nonce = 0; nonce < 100000 && !found; ++nonce) {
        auto work =
            kn::xelisMinerWork(job, sub.extraNonce, sub.publicKey, nonce);
        auto hash = kn::xelisHashV3(work.data(), work.size(), pad);
        if (kn::xelisHashMeetsDifficulty(hash.data(), difficulty)) {
            validNonce = nonce;
            found = true;
        }
    }
    CHECK(found);
    CHECK(sendAll(client,
                  kn::xelisSubmitMessage(4, "LX15Pro", job.jobId,
                                         validNonce) +
                      "\n"));
    CHECK(readLine(client, lb, pending, line));
    CHECK(kn::classifyXelisSubmit(kn::parseStratumLine(line)) ==
          kn::XelisSubmitOutcome::Accepted);

    // Deliberately invalid share: a nonce that does not meet difficulty.
    uint64_t invalidNonce = validNonce + 1;
    for (;; ++invalidNonce) {
        auto work =
            kn::xelisMinerWork(job, sub.extraNonce, sub.publicKey,
                               invalidNonce);
        auto hash = kn::xelisHashV3(work.data(), work.size(), pad);
        if (!kn::xelisHashMeetsDifficulty(hash.data(), difficulty)) break;
    }
    CHECK(sendAll(client,
                  kn::xelisSubmitMessage(5, "LX15Pro", job.jobId,
                                         invalidNonce) +
                      "\n"));
    CHECK(readLine(client, lb, pending, line));
    CHECK(kn::classifyXelisSubmit(kn::parseStratumLine(line)) ==
          kn::XelisSubmitOutcome::Rejected);

    closeSocket(client);
    server.join();
    closeSocket(listener);
#ifdef _WIN32
    WSACleanup();
#endif
    if (failures == 0) std::printf("test_xelis_mock: alle Checks ok\n");
    return failures ? 1 : 0;
}
