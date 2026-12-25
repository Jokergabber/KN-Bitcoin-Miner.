// SHA-256d nonce scanner (Etappe 13).
//
// The previous implementation copied an OpenSSL EVP context and ran two
// EVP digests for every nonce; that overhead dominated the hashing
// (Kevin's Ryzen 7 5825U: 4.3244 MH/s over 13 threads, ~0.33 MH/s per
// thread, although the CPU has SHA-NI). This scanner instead:
//   * precomputes the SHA-256 midstate of the first 64 header bytes once
//     per batch (they do not change with the nonce),
//   * runs exactly two SHA-256 compressions per nonce via OpenSSL's
//     SHA256_Transform (which uses SHA-NI where available): the second
//     header block, then the hash of the 32-byte digest,
//   * compares the digest against the target word-wise.
// Measured in the build VM (relative only): 2.24 -> ~7.0 MH/s for one
// thread. Correctness is pinned by the Genesis test vector, target
// byte-order tests and a comparison against OpenSSL EVP in the tests.
// Mining and the local benchmark call this same engine, so their
// numbers are comparable.
#include <algorithm>
#include <cstdint>
#include <cstring>

#ifdef _WIN32
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

namespace {

// Layout matches OpenSSL's SHA256_CTX (openssl/sha.h); only the state
// words are used by SHA256_Transform. Declared here instead of including
// the deprecated low-level header, which would warn in OpenSSL 3.
struct Sha256Ctx {
    uint32_t h[8];
    uint32_t nl, nh;
    unsigned char data[64];
    unsigned int num, mdLen;
};

void initialCtx(Sha256Ctx& c) {
    c.h[0] = 0x6a09e667u; c.h[1] = 0xbb67ae85u;
    c.h[2] = 0x3c6ef372u; c.h[3] = 0xa54ff53au;
    c.h[4] = 0x510e527fu; c.h[5] = 0x9b05688cu;
    c.h[6] = 0x1f83d9abu; c.h[7] = 0x5be0cd19u;
    c.nl = c.nh = 0;
    c.num = 0;
    c.mdLen = 32;
}

inline uint32_t loadLe32(const unsigned char* p) {
    return (uint32_t(p[3]) << 24) | (uint32_t(p[2]) << 16) |
           (uint32_t(p[1]) << 8) | uint32_t(p[0]);
}

}  // namespace

extern "C" void SHA256_Transform(Sha256Ctx* c, const unsigned char* data);

// Scans `count` nonces starting at `start` (clamped at UINT32_MAX, no
// wrap-around). Writes up to `capacity` winning nonces to `out` and
// returns how many winners were found in total (may exceed capacity).
// If `scanned` is given it receives the exact number of nonces hashed,
// so callers never have to guess the hash count at the nonce boundary.
API uint32_t scan_counted(const unsigned char* header,
                          const unsigned char* target, uint32_t start,
                          uint32_t count, uint32_t* out, uint32_t capacity,
                          uint32_t* scanned) {
    if (scanned) *scanned = 0;
    if (!header || !target || (!out && capacity != 0) || count == 0)
        return 0;
    const uint64_t available = uint64_t(UINT32_MAX) - start + 1;
    const uint64_t scanCount = std::min<uint64_t>(count, available);

    // Midstate of header[0..64): constant for the whole batch.
    Sha256Ctx midstate;
    initialCtx(midstate);
    SHA256_Transform(&midstate, header);

    // Target as big-endian words of the reversed byte order, so the
    // digest state words compare word by word.
    uint32_t targetWord[8];
    for (int i = 0; i < 8; ++i) targetWord[i] = loadLe32(target + 4 * (7 - i));

    // Second header block: header[64..76), nonce (little-endian),
    // padding, 640-bit length. Only bytes 12..15 change per hash.
    unsigned char block[64] = {};
    std::memcpy(block, header + 64, 12);
    block[16] = 0x80;
    block[62] = 0x02;  // 640 = 0x280, big-endian length
    block[63] = 0x80;

    uint32_t found = 0;
    for (uint64_t i = 0; i < scanCount; ++i) {
        const uint32_t nonce = start + static_cast<uint32_t>(i);
        block[12] = static_cast<unsigned char>(nonce);
        block[13] = static_cast<unsigned char>(nonce >> 8);
        block[14] = static_cast<unsigned char>(nonce >> 16);
        block[15] = static_cast<unsigned char>(nonce >> 24);
        Sha256Ctx ctx = midstate;
        SHA256_Transform(&ctx, block);
        // Second hash: SHA-256 of the 32-byte digest.
        unsigned char block2[64] = {};
        for (int j = 0; j < 8; ++j) {
            block2[4 * j] = static_cast<unsigned char>(ctx.h[j] >> 24);
            block2[4 * j + 1] = static_cast<unsigned char>(ctx.h[j] >> 16);
            block2[4 * j + 2] = static_cast<unsigned char>(ctx.h[j] >> 8);
            block2[4 * j + 3] = static_cast<unsigned char>(ctx.h[j]);
        }
        block2[32] = 0x80;
        block2[62] = 0x01;  // 256 = 0x100
        Sha256Ctx ctx2;
        initialCtx(ctx2);
        SHA256_Transform(&ctx2, block2);
        int cmp = 0;
        for (int j = 0; j < 8; ++j) {
            if (ctx2.h[j] != targetWord[j]) {
                cmp = ctx2.h[j] < targetWord[j] ? -1 : 1;
                break;
            }
        }
        if (cmp <= 0) {
            if (found < capacity) out[found] = nonce;
            ++found;
        }
    }
    if (scanned) *scanned = static_cast<uint32_t>(scanCount);
    return found;
}

API uint32_t scan(const unsigned char* header, const unsigned char* target,
                  uint32_t start, uint32_t count, uint32_t* out,
                  uint32_t capacity) {
    return scan_counted(header, target, start, count, out, capacity, nullptr);
}
