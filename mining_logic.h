#pragma once
// Pure, Qt-free mining/Stratum logic so it can be unit-tested without a GUI.
// Everything here works on already-extracted values (strings/bytes/bools);
// JSON handling stays in main.cpp.
#include <openssl/sha.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace kn {

// --- hex -------------------------------------------------------------------
inline bool validHex(std::string_view v, int chars) {
    if (chars >= 0 && static_cast<int>(v.size()) != chars) return false;
    if (v.size() % 2 != 0) return false;
    for (char c : v) {
        const bool digit = c >= '0' && c <= '9';
        const bool lower = c >= 'a' && c <= 'f';
        const bool upper = c >= 'A' && c <= 'F';
        if (!digit && !lower && !upper) return false;
    }
    return true;
}

inline int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Empty result means "invalid" unless the input was empty (valid empty hex).
inline std::vector<unsigned char> fromHex(std::string_view v) {
    std::vector<unsigned char> out;
    if (!validHex(v, -1)) return out;
    out.reserve(v.size() / 2);
    for (size_t i = 0; i + 1 < v.size(); i += 2)
        out.push_back(static_cast<unsigned char>((hexValue(v[i]) << 4) | hexValue(v[i + 1])));
    return out;
}

inline std::string toHex(const unsigned char* data, size_t size) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 0x0f];
    }
    return out;
}

// --- SHA-256d / Merkle root -------------------------------------------------
inline std::array<unsigned char, 32> sha256d(const unsigned char* data, size_t size) {
    std::array<unsigned char, 32> a{}, b{};
    SHA256(data, size, a.data());
    SHA256(a.data(), a.size(), b.data());
    return b;
}

// Coinbase = coinb1 + extranonce1 + extranonce2 + coinb2; then fold branches.
inline bool merkleRoot(const std::vector<unsigned char>& coinb1,
                       const std::vector<unsigned char>& extranonce1,
                       const std::vector<unsigned char>& extranonce2,
                       const std::vector<unsigned char>& coinb2,
                       const std::vector<std::array<unsigned char, 32>>& branches,
                       std::array<unsigned char, 32>& root) {
    std::vector<unsigned char> coinbase;
    coinbase.reserve(coinb1.size() + extranonce1.size() + extranonce2.size() + coinb2.size());
    coinbase.insert(coinbase.end(), coinb1.begin(), coinb1.end());
    coinbase.insert(coinbase.end(), extranonce1.begin(), extranonce1.end());
    coinbase.insert(coinbase.end(), extranonce2.begin(), extranonce2.end());
    coinbase.insert(coinbase.end(), coinb2.begin(), coinb2.end());
    if (coinbase.empty()) return false;
    root = sha256d(coinbase.data(), coinbase.size());
    for (const auto& branch : branches) {
        unsigned char pair[64];
        std::memcpy(pair, root.data(), 32);
        std::memcpy(pair + 32, branch.data(), 32);
        root = sha256d(pair, sizeof(pair));
    }
    return true;
}

// --- ExtraNonce2 ------------------------------------------------------------
// Big-endian encoding of `counter` into `size` bytes (1..32; pools
// usually ask for 4-8, a few ask for more).
// Returns false on overflow instead of silently wrapping into duplicate work.
inline bool encodeExtraNonce2(uint64_t counter, int size,
                              std::vector<unsigned char>& out) {
    if (size < 1 || size > 32) return false;
    if (size < 8 && counter >= (uint64_t(1) << (size * 8))) return false;
    out.assign(static_cast<size_t>(size), 0);
    for (int i = 0; i < size && i < 8; ++i)
        out[static_cast<size_t>(size - 1 - i)] =
            static_cast<unsigned char>(counter >> (8 * i));
    return true;
}

// --- Stratum job / header ---------------------------------------------------
struct JobFields {
    std::string jobId;
    std::string prevHashHex;                 // 64 hex chars, Stratum word order
    std::string coinb1Hex;
    std::string coinb2Hex;
    std::vector<std::string> merkleBranchHex;  // each 64 hex chars
    std::string versionHex;                  // 8
    std::string bitsHex;                     // 8
    std::string ntimeHex;                    // 8
};

inline bool validJobFields(const JobFields& j) {
    // Length bounds (Etappe 8) against hostile/broken pool messages.
    if (j.jobId.empty() || j.jobId.size() > 128) return false;
    for (unsigned char c : j.jobId)
        if (c < ' ' || c == 0x7f) return false;
    if (j.coinb1Hex.size() > 16384 || j.coinb2Hex.size() > 16384)
        return false;
    if (j.merkleBranchHex.size() > 32) return false;
    if (!validHex(j.prevHashHex, 64) || !validHex(j.coinb1Hex, -1) ||
        !validHex(j.coinb2Hex, -1) || j.coinb1Hex.empty() || j.coinb2Hex.empty())
        return false;
    if (!validHex(j.versionHex, 8) || !validHex(j.bitsHex, 8) ||
        !validHex(j.ntimeHex, 8))
        return false;
    for (const auto& b : j.merkleBranchHex)
        if (!validHex(b, 64)) return false;
    return true;
}

// 76-byte block-header prefix (everything except the nonce), Stratum order:
// version/ntime/bits are byte-reversed, prevhash is reversed per 4-byte word,
// merkle root is used as computed (internal byte order).
inline bool buildHeaderPrefix(const JobFields& j,
                              const std::vector<unsigned char>& extranonce1,
                              const std::vector<unsigned char>& extranonce2,
                              std::array<unsigned char, 76>& header) {
    if (!validJobFields(j)) return false;
    std::vector<std::array<unsigned char, 32>> branches;
    for (const auto& b : j.merkleBranchHex) {
        const auto bytes = fromHex(b);
        if (bytes.size() != 32) return false;
        std::array<unsigned char, 32> branch{};
        std::memcpy(branch.data(), bytes.data(), 32);
        branches.push_back(branch);
    }
    std::array<unsigned char, 32> root{};
    if (!merkleRoot(fromHex(j.coinb1Hex), extranonce1, extranonce2,
                    fromHex(j.coinb2Hex), branches, root))
        return false;
    const auto version = fromHex(j.versionHex);
    const auto prev = fromHex(j.prevHashHex);
    const auto ntime = fromHex(j.ntimeHex);
    const auto bits = fromHex(j.bitsHex);
    if (version.size() != 4 || prev.size() != 32 || ntime.size() != 4 ||
        bits.size() != 4)
        return false;
    size_t o = 0;
    for (int i = 3; i >= 0; --i) header[o++] = version[static_cast<size_t>(i)];
    for (size_t w = 0; w < 32; w += 4)
        for (int i = 3; i >= 0; --i) header[o++] = prev[w + static_cast<size_t>(i)];
    std::memcpy(header.data() + o, root.data(), 32);
    o += 32;
    for (int i = 3; i >= 0; --i) header[o++] = ntime[static_cast<size_t>(i)];
    for (int i = 3; i >= 0; --i) header[o++] = bits[static_cast<size_t>(i)];
    return o == 76;
}

// --- subscribe result -------------------------------------------------------
// extranonce1: hex (may be empty for some pools), extranonce2 size 1..32.
inline bool validSubscribeResult(std::string_view extranonce1Hex, int extranonce2Size) {
    if (extranonce2Size < 1 || extranonce2Size > 32) return false;
    if (extranonce1Hex.size() > 64) return false;  // sanity bound, 32 bytes
    return validHex(extranonce1Hex, -1);
}

// --- session state machine --------------------------------------------------
// Correct Stratum order: subscribe first, authorize only after a successful
// subscribe, mining only after a successful authorize. Out-of-order or
// duplicate responses are rejected instead of being silently accepted.
enum class SessionPhase { Disconnected, AwaitingSubscribe, AwaitingAuthorize, Authorized };

class Session {
public:
    SessionPhase phase() const { return phase_; }
    bool authorized() const { return phase_ == SessionPhase::Authorized; }

    void reset() { phase_ = SessionPhase::Disconnected; }
    // Call when the socket connects; caller then sends mining.subscribe.
    bool onConnected() {
        if (phase_ != SessionPhase::Disconnected) return false;
        phase_ = SessionPhase::AwaitingSubscribe;
        return true;
    }
    // True => caller should now send mining.authorize.
    bool onSubscribeResult(bool ok) {
        if (phase_ != SessionPhase::AwaitingSubscribe) return false;
        if (!ok) { phase_ = SessionPhase::Disconnected; return false; }
        phase_ = SessionPhase::AwaitingAuthorize;
        return true;
    }
    // True => session is authorized now.
    bool onAuthorizeResult(bool ok) {
        if (phase_ != SessionPhase::AwaitingAuthorize) return false;
        phase_ = ok ? SessionPhase::Authorized : SessionPhase::Disconnected;
        return ok;
    }

private:
    SessionPhase phase_ = SessionPhase::Disconnected;
};

// --- submit response --------------------------------------------------------
enum class SubmitOutcome { Accepted, Rejected, ProtocolError };

// A Stratum submit reply is accepted only with result==true and no error.
// An error object/array counts as rejected (pool said no), a missing or
// non-boolean result without an error is a protocol error (also not accepted).
inline SubmitOutcome classifySubmit(bool hasError, bool resultIsBool, bool resultValue) {
    if (hasError) return SubmitOutcome::Rejected;
    if (!resultIsBool) return SubmitOutcome::ProtocolError;
    return resultValue ? SubmitOutcome::Accepted : SubmitOutcome::Rejected;
}

}  // namespace kn
