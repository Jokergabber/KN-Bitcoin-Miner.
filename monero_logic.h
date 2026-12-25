#pragma once
// Pure, Qt-free Monero/RandomX pool logic (Etappe 14): address
// validation (Base58 block decoding + Keccak-256 checksum), share
// target/difficulty conversion, job parsing and the CryptoNote
// stratum dialect (login/job/submit/keepalived) as JSON text.
// The RandomX hashing itself lives in randomx_engine.h (official
// tevador/RandomX library, BSD-3-Clause). No seed phrase or private
// key is ever handled here - only public addresses.
#include "stratum_logic.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace kn {

// --- Keccak-256 (original Keccak padding, as Monero uses) -------------------
namespace detail {
inline uint64_t rotl64(uint64_t x, int n) {
    return n == 0 ? x : ((x << n) | (x >> (64 - n)));
}
inline void keccakF1600(uint64_t st[25]) {
    static const uint64_t rc[24] = {
        0x0000000000000001ULL, 0x0000000000008082ULL, 0x800000000000808aULL,
        0x8000000080008000ULL, 0x000000000000808bULL, 0x0000000080000001ULL,
        0x8000000080008081ULL, 0x8000000000008009ULL, 0x000000000000008aULL,
        0x0000000000000088ULL, 0x0000000080008009ULL, 0x000000008000000aULL,
        0x000000008000808bULL, 0x800000000000008bULL, 0x8000000000008089ULL,
        0x8000000000008003ULL, 0x8000000000008002ULL, 0x8000000000000080ULL,
        0x000000000000800aULL, 0x800000008000000aULL, 0x8000000080008081ULL,
        0x8000000000008080ULL, 0x0000000080000001ULL, 0x8000000080008008ULL};
    static const int rho[25] = {0, 1, 62, 28, 27, 36, 44, 6, 55, 20, 3, 10, 43,
                                25, 39, 41, 45, 15, 21, 8, 18, 2, 61, 56, 14};
    static const int pi[25] = {0, 10, 20, 5, 15, 16, 1, 11, 21, 6, 7, 17, 2,
                               12, 22, 23, 8, 18, 3, 13, 14, 24, 9, 19, 4};
    for (int round = 0; round < 24; ++round) {
        uint64_t c[5], d[5], b[25];
        for (int x = 0; x < 5; ++x)
            c[x] = st[x] ^ st[x + 5] ^ st[x + 10] ^ st[x + 15] ^ st[x + 20];
        for (int x = 0; x < 5; ++x)
            d[x] = c[(x + 4) % 5] ^ rotl64(c[(x + 1) % 5], 1);
        for (int i = 0; i < 25; ++i) st[i] ^= d[i % 5];
        for (int i = 0; i < 25; ++i) b[pi[i]] = rotl64(st[i], rho[i]);
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 5; ++x)
                st[x + 5 * y] = b[x + 5 * y] ^
                                ((~b[(x + 1) % 5 + 5 * y]) & b[(x + 2) % 5 + 5 * y]);
        st[0] ^= rc[round];
    }
}
}  // namespace detail

inline std::array<unsigned char, 32> keccak256(const unsigned char* data,
                                               size_t size) {
    constexpr size_t rate = 136;  // 1088 bit for Keccak-256
    uint64_t st[25] = {};
    size_t offset = 0;
    while (size - offset >= rate) {
        for (size_t i = 0; i < rate; ++i)
            st[i / 8] ^= uint64_t(data[offset + i]) << (8 * (i % 8));
        detail::keccakF1600(st);
        offset += rate;
    }
    const size_t rem = size - offset;
    for (size_t i = 0; i < rem; ++i)
        st[i / 8] ^= uint64_t(data[offset + i]) << (8 * (i % 8));
    st[rem / 8] ^= uint64_t(0x01) << (8 * (rem % 8));       // Keccak domain
    st[(rate - 1) / 8] ^= uint64_t(0x80) << (8 * ((rate - 1) % 8));
    detail::keccakF1600(st);
    std::array<unsigned char, 32> out{};
    for (size_t i = 0; i < 32; ++i)
        out[i] = static_cast<unsigned char>(st[i / 8] >> (8 * (i % 8)));
    return out;
}

// --- Monero address validation ----------------------------------------------
// Standard mainnet address: 95 Base58 chars -> 69 bytes
// (1 prefix + 32 spend key + 32 view key + 4 checksum bytes).
// Prefix 0x12 = standard (starts '4'), 0x2a = subaddress (starts '8').
// Integrated addresses (106 chars, payment id) are rejected with a
// clear reason: pools pay to standard/subaddress, and a payment-id
// address as login is a common setup mistake.
enum class MoneroAddressKind { Invalid, Standard, Subaddress };

struct MoneroAddressCheck {
    MoneroAddressKind kind = MoneroAddressKind::Invalid;
    std::string problem;  // German reason when Invalid
};

namespace detail {
// Monero Base58 works on 8-char blocks encoding up to 8 bytes;
// encoded block length for 0..8 bytes:
inline int base58BlockBytes(int encodedChars) {
    switch (encodedChars) {
        case 0: return 0;
        case 2: return 1;
        case 3: return 2;
        case 5: return 3;
        case 6: return 4;
        case 7: return 5;
        case 9: return 6;
        case 10: return 7;
        case 11: return 8;
        default: return -1;
    }
}
inline int base58Value(char c) {
    static const char* alphabet =
        "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
    for (int i = 0; i < 58; ++i)
        if (alphabet[i] == c) return i;
    return -1;
}
// Decode one block into big-endian bytes; false on invalid char/overflow.
inline bool base58DecodeBlock(std::string_view block,
                              std::vector<unsigned char>& out) {
    const int bytes = base58BlockBytes(static_cast<int>(block.size()));
    if (bytes < 0) return false;
    uint64_t value = 0;
    for (char c : block) {
        const int v = base58Value(c);
        if (v < 0) return false;
        if (value > (UINT64_MAX - static_cast<uint64_t>(v)) / 58) return false;
        value = value * 58 + static_cast<uint64_t>(v);
    }
    if (bytes < 8 && value >= (uint64_t(1) << (bytes * 8))) return false;
    for (int i = bytes - 1; i >= 0; --i)
        out.push_back(static_cast<unsigned char>(value >> (8 * i)));
    return true;
}
}  // namespace detail

inline MoneroAddressCheck checkMoneroAddress(std::string_view address) {
    MoneroAddressCheck check;
    // Trim whitespace (copy/paste from a wallet app).
    while (!address.empty() &&
           (address.front() == ' ' || address.front() == '\t' ||
            address.front() == '\r' || address.front() == '\n'))
        address.remove_prefix(1);
    while (!address.empty() &&
           (address.back() == ' ' || address.back() == '\t' ||
            address.back() == '\r' || address.back() == '\n'))
        address.remove_suffix(1);
    if (address.size() == 106) {
        check.problem =
            "Das ist eine integrierte Adresse (mit Payment-ID). Bitte die "
            "normale öffentliche Monero-Adresse (95 Zeichen, beginnt mit 4 "
            "oder 8) aus der Wallet kopieren.";
        return check;
    }
    if (address.size() != 95) {
        check.problem = "Monero-Adresse muss 95 Zeichen haben (aktuell " +
                        std::to_string(address.size()) +
                        "). Nur die öffentliche Adresse eintragen, niemals "
                        "Seed-Phrase oder privaten Schlüssel.";
        return check;
    }
    std::vector<unsigned char> decoded;
    decoded.reserve(69);
    for (size_t i = 0; i < address.size(); i += 11) {
        const size_t n = std::min<size_t>(11, address.size() - i);
        if (!detail::base58DecodeBlock(address.substr(i, n), decoded)) {
            check.problem =
                "Monero-Adresse enthält ungültige Zeichen oder ist "
                "beschädigt (Base58-Prüfung fehlgeschlagen).";
            return check;
        }
    }
    if (decoded.size() != 69) {
        check.problem = "Monero-Adresse hat eine ungültige Länge.";
        return check;
    }
    const unsigned char prefix = decoded[0];
    if (prefix != 0x12 && prefix != 0x2a) {
        check.problem =
            "Monero-Adresse hat ein unbekanntes Präfix (kein Mainnet-"
            "Standard/Subaddress). Testnet-/Stagenet-Adressen werden "
            "nicht unterstützt.";
        return check;
    }
    const auto hash = keccak256(decoded.data(), 65);
    if (std::memcmp(hash.data(), decoded.data() + 65, 4) != 0) {
        check.problem =
            "Monero-Adresse ungültig (Prüfsumme stimmt nicht). Bitte "
            "vollständig und ohne Leerzeichen aus der Wallet kopieren.";
        return check;
    }
    check.kind = prefix == 0x12 ? MoneroAddressKind::Standard
                                : MoneroAddressKind::Subaddress;
    return check;
}

inline bool validMoneroAddress(std::string_view address) {
    return checkMoneroAddress(address).kind != MoneroAddressKind::Invalid;
}

// --- share target / difficulty ----------------------------------------------
// Pools send target as little-endian hex: 8 chars (u32) or 16 (u64).
// Difficulty (expected hashes per share) = 0xFFFFFFFF / target32
// resp. 0xFFFFFFFFFFFFFFFF / target64. A hash is a valid share when
// its last 8 bytes as little-endian u64 are below the expanded target.
struct MoneroTarget {
    bool ok = false;
    uint64_t expanded = 0;     // compare hash top u64 (LE) against this
    double difficulty = 0.0;   // expected hashes per share
    std::string problem;
};

inline MoneroTarget parseMoneroTarget(std::string_view targetHex) {
    MoneroTarget t;
    if (targetHex.size() != 8 && targetHex.size() != 16) {
        t.problem = "Target hat eine ungültige Länge (" +
                    std::to_string(targetHex.size()) + " Hex-Zeichen)";
        return t;
    }
    const auto bytes = fromHex(targetHex);
    if (bytes.size() != targetHex.size() / 2) {
        t.problem = "Target ist kein gültiges Hex";
        return t;
    }
    uint64_t value = 0;
    for (size_t i = 0; i < bytes.size(); ++i)
        value |= uint64_t(bytes[i]) << (8 * i);  // little-endian
    if (value == 0) {
        t.problem = "Target ist null";
        return t;
    }
    if (bytes.size() == 4) {
        const uint64_t diff = 0xFFFFFFFFULL / value;
        if (diff == 0) {
            t.problem = "Target ergibt Difficulty null";
            return t;
        }
        t.expanded = UINT64_MAX / diff;
        t.difficulty = static_cast<double>(diff);
    } else {
        t.expanded = value;
        t.difficulty =
            static_cast<double>(UINT64_MAX) / static_cast<double>(value);
    }
    t.ok = true;
    return t;
}

inline uint64_t moneroHashTop64(const unsigned char hash[32]) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= uint64_t(hash[24 + i]) << (8 * i);
    return v;
}

inline bool moneroHashMeetsTarget(const unsigned char hash[32],
                                  uint64_t expandedTarget) {
    return moneroHashTop64(hash) < expandedTarget;
}

// Expected seconds to a share: difficulty hashes at hashrate H/s.
// Statistical mean, not a promise. <= 0 means "unknown".
inline double moneroShareEtaSeconds(double difficulty, double hashesPerSec) {
    if (!std::isfinite(difficulty) || !std::isfinite(hashesPerSec) ||
        difficulty <= 0 || hashesPerSec <= 0)
        return 0.0;
    return difficulty / hashesPerSec;
}

// --- job --------------------------------------------------------------------
// Nonce lives at blob bytes 39..42 and is written little-endian; the
// submit nonce is the hex of those 4 bytes in blob order.
inline constexpr size_t kMoneroNonceOffset = 39;

struct MoneroJob {
    bool ok = false;
    std::string jobId;
    std::vector<unsigned char> blob;
    std::string seedHashHex;  // RandomX key, 64 hex chars
    MoneroTarget target;
    std::string algo;         // expected "rx/0"
    int64_t height = -1;
    std::string problem;
};

namespace detail {
inline const Json* jsonField(const Json& obj, const char* name) {
    return obj.type == Json::Type::Object ? obj.find(name) : nullptr;
}
inline bool jsonStringField(const Json& obj, const char* name,
                            std::string& out) {
    const Json* v = jsonField(obj, name);
    if (!v || v->type != Json::Type::String) return false;
    out = v->str;
    return true;
}
}  // namespace detail

// Parse a job object {blob, job_id, target, seed_hash, algo, height}.
inline MoneroJob parseMoneroJob(const StratumJson& job) {
    MoneroJob j;
    using JT = detail::Json::Type;
    if (job.type != JT::Object) {
        j.problem = "Job ist kein JSON-Objekt";
        return j;
    }
    std::string blobHex, targetHex;
    if (!detail::jsonStringField(job, "job_id", j.jobId) || j.jobId.empty() ||
        j.jobId.size() > 128) {
        j.problem = "Job ohne gültige job_id";
        return j;
    }
    for (unsigned char c : j.jobId)
        if (c < ' ' || c == 0x7f) {
            j.problem = "job_id enthält Steuerzeichen";
            return j;
        }
    if (!detail::jsonStringField(job, "blob", blobHex) ||
        blobHex.size() < (kMoneroNonceOffset + 4) * 2 ||
        blobHex.size() > 4096 || !validHex(blobHex, -1)) {
        j.problem = "Job-Blob fehlt, ist zu kurz/lang oder kein Hex";
        return j;
    }
    j.blob = fromHex(blobHex);
    if (!detail::jsonStringField(job, "target", targetHex)) {
        j.problem = "Job ohne Target";
        return j;
    }
    j.target = parseMoneroTarget(targetHex);
    if (!j.target.ok) {
        j.problem = j.target.problem;
        return j;
    }
    if (!detail::jsonStringField(job, "seed_hash", j.seedHashHex) ||
        !validHex(j.seedHashHex, 64)) {
        j.problem = "Job ohne gültigen seed_hash (64 Hex-Zeichen)";
        return j;
    }
    j.seedHashHex = detail::lower(j.seedHashHex);
    if (detail::jsonStringField(job, "algo", j.algo) && j.algo != "rx/0") {
        j.problem = "Pool verlangt unbekannten Algorithmus '" + j.algo +
                    "' (unterstützt wird rx/0 = RandomX Monero)";
        return j;
    }
    if (const detail::Json* h = detail::jsonField(job, "height")) {
        int64_t v = -1;
        if (detail::jsonInt(*h, v)) j.height = v;
    }
    j.ok = true;
    return j;
}

// Write nonce (little-endian) into a blob copy; false if blob too short.
inline bool moneroSetNonce(std::vector<unsigned char>& blob, uint32_t nonce) {
    if (blob.size() < kMoneroNonceOffset + 4) return false;
    for (int i = 0; i < 4; ++i)
        blob[kMoneroNonceOffset + i] =
            static_cast<unsigned char>(nonce >> (8 * i));
    return true;
}

// Submit nonce hex: the 4 nonce bytes in blob order (little-endian).
inline std::string moneroNonceHex(uint32_t nonce) {
    unsigned char bytes[4];
    for (int i = 0; i < 4; ++i)
        bytes[i] = static_cast<unsigned char>(nonce >> (8 * i));
    return toHex(bytes, 4);
}

// --- protocol messages (JSON text, one line each) ---------------------------
namespace detail {
inline std::string jsonEscape(std::string_view v) {
    std::string out;
    for (unsigned char c : v) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < ' ') {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}
}  // namespace detail

// login: address is the user, worker name travels as password field
// (CryptoNote stratum convention; it is not a secret).
inline std::string moneroLoginMessage(int64_t id, std::string_view address,
                                      std::string_view worker) {
    return "{\"id\":" + std::to_string(id) +
           ",\"jsonrpc\":\"2.0\",\"method\":\"login\",\"params\":{\"login\":\"" +
           detail::jsonEscape(address) + "\",\"pass\":\"" +
           detail::jsonEscape(worker.empty() ? "x" : worker) +
           "\",\"agent\":\"KNMiner/1.0.1\",\"algo\":[\"rx/0\"]}}";
}

inline std::string moneroSubmitMessage(int64_t id, std::string_view sessionId,
                                       std::string_view jobId,
                                       std::string_view nonceHex,
                                       std::string_view resultHex) {
    return "{\"id\":" + std::to_string(id) +
           ",\"jsonrpc\":\"2.0\",\"method\":\"submit\",\"params\":{\"id\":\"" +
           detail::jsonEscape(sessionId) + "\",\"job_id\":\"" +
           detail::jsonEscape(jobId) + "\",\"nonce\":\"" +
           detail::jsonEscape(nonceHex) + "\",\"result\":\"" +
           detail::jsonEscape(resultHex) + "\"}}";
}

inline std::string moneroKeepalivedMessage(int64_t id,
                                           std::string_view sessionId) {
    return "{\"id\":" + std::to_string(id) +
           ",\"jsonrpc\":\"2.0\",\"method\":\"keepalived\",\"params\":{\"id\":\"" +
           detail::jsonEscape(sessionId) + "\"}}";
}

struct MoneroLoginResult {
    bool ok = false;
    std::string sessionId;
    MoneroJob job;
    std::string problem;
};

// Login reply result: {id: session, job: {...}, status: "OK"}.
inline MoneroLoginResult parseMoneroLoginResult(const StratumJson& result) {
    MoneroLoginResult r;
    using JT = detail::Json::Type;
    if (result.type != JT::Object) {
        r.problem = "Login-Antwort ist kein JSON-Objekt";
        return r;
    }
    if (!detail::jsonStringField(result, "id", r.sessionId) ||
        r.sessionId.empty() || r.sessionId.size() > 128) {
        r.problem = "Login-Antwort ohne gültige Session-ID";
        return r;
    }
    const detail::Json* job = detail::jsonField(result, "job");
    if (!job) {
        r.problem = "Login-Antwort ohne Job";
        return r;
    }
    r.job = parseMoneroJob(*job);
    if (!r.job.ok) {
        r.problem = r.job.problem;
        return r;
    }
    r.ok = true;
    return r;
}

// Submit/keepalived reply: result {status:"OK"} counts as accepted;
// any error or a different status is a rejection with the pool's text.
enum class MoneroSubmitOutcome { Accepted, Rejected, ProtocolError };

inline MoneroSubmitOutcome classifyMoneroSubmit(const StratumMessage& m) {
    if (m.hasError) return MoneroSubmitOutcome::Rejected;
    if (!m.hasResult) return MoneroSubmitOutcome::ProtocolError;
    using JT = detail::Json::Type;
    if (m.result.type == JT::Object) {
        std::string status;
        if (detail::jsonStringField(m.result, "status", status))
            return detail::lower(status) == "ok"
                       ? MoneroSubmitOutcome::Accepted
                       : MoneroSubmitOutcome::Rejected;
        return MoneroSubmitOutcome::ProtocolError;
    }
    if (m.result.type == JT::Bool)
        return m.result.boolean ? MoneroSubmitOutcome::Accepted
                                : MoneroSubmitOutcome::Rejected;
    if (m.result.type == JT::String)
        return detail::lower(m.result.str) == "ok"
                   ? MoneroSubmitOutcome::Accepted
                   : MoneroSubmitOutcome::Rejected;
    return MoneroSubmitOutcome::ProtocolError;
}

}  // namespace kn
