#pragma once
// Pure, Qt-free Xelis logic (Etappe 15): XelisHash v3 (the PoW
// algorithm active on Xelis mainnet since block 3,282,150,
// 2025-12-14), Bech32 address validation and the Xelis stratum
// dialect (docs.xelis.io/developers-api/stratum).
//
// XelisHash v3 is implemented here from the algorithm description
// (ChaCha8 scratchpad fill, AES-round-seeded random-access stage,
// Blake3 finalisation; 544 KiB scratchpad) and verified against the
// official test vectors of the xelis-project/xelis-hash repository
// (MIT licence) in test_xelis_logic.cpp. No code was copied from
// that repository; Blake3/ChaCha8/AES-round are implemented from
// their public specifications. Only public addresses are handled,
// never seed phrases or private keys.
#include "monero_logic.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace kn {
namespace xelis_detail {

inline uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
inline uint32_t load32le(const unsigned char* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
           (uint32_t(p[3]) << 24);
}
inline void store32le(unsigned char* p, uint32_t v) {
    p[0] = static_cast<unsigned char>(v);
    p[1] = static_cast<unsigned char>(v >> 8);
    p[2] = static_cast<unsigned char>(v >> 16);
    p[3] = static_cast<unsigned char>(v >> 24);
}
inline uint64_t load64le(const unsigned char* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
inline void store64le(unsigned char* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = static_cast<unsigned char>(v >> (8 * i));
}

// --- Blake3 (hash mode, 32-byte output) -------------------------------------
inline constexpr uint32_t kBlake3Iv[8] = {0x6A09E667u, 0xBB67AE85u,
                                          0x3C6EF372u, 0xA54FF53Au,
                                          0x510E527Fu, 0x9B05688Cu,
                                          0x1F83D9ABu, 0x5BE0CD19u};
inline constexpr int kBlake3Perm[16] = {2, 6, 3, 10, 7, 0, 4, 13,
                                        1, 11, 12, 5, 9, 14, 15, 8};
enum : uint32_t {
    kChunkStart = 1u << 0,
    kChunkEnd = 1u << 1,
    kParent = 1u << 2,
    kRoot = 1u << 3
};

inline void blake3G(uint32_t st[16], int a, int b, int c, int d, uint32_t mx,
                    uint32_t my) {
    st[a] = st[a] + st[b] + mx;
    st[d] = rotr32(st[d] ^ st[a], 16);
    st[c] = st[c] + st[d];
    st[b] = rotr32(st[b] ^ st[c], 12);
    st[a] = st[a] + st[b] + my;
    st[d] = rotr32(st[d] ^ st[a], 8);
    st[c] = st[c] + st[d];
    st[b] = rotr32(st[b] ^ st[c], 7);
}

struct Blake3Output {
    uint32_t cv[8];
    uint32_t blockWords[16];
    uint64_t counter;
    uint32_t blockLen;
    uint32_t flags;
    std::array<uint32_t, 8> chainingValue() const {
        uint32_t st[16];
        compress(st);
        std::array<uint32_t, 8> out;
        for (int i = 0; i < 8; ++i) out[i] = st[i];  // compress already XORed
        return out;
    }
    void compress(uint32_t st[16]) const {
        for (int i = 0; i < 8; ++i) st[i] = cv[i];
        st[8] = kBlake3Iv[0]; st[9] = kBlake3Iv[1];
        st[10] = kBlake3Iv[2]; st[11] = kBlake3Iv[3];
        st[12] = static_cast<uint32_t>(counter);
        st[13] = static_cast<uint32_t>(counter >> 32);
        st[14] = blockLen;
        st[15] = flags;
        uint32_t msg[16];
        for (int i = 0; i < 16; ++i) msg[i] = blockWords[i];
        for (int round = 0; round < 7; ++round) {
            blake3G(st, 0, 4, 8, 12, msg[0], msg[1]);
            blake3G(st, 1, 5, 9, 13, msg[2], msg[3]);
            blake3G(st, 2, 6, 10, 14, msg[4], msg[5]);
            blake3G(st, 3, 7, 11, 15, msg[6], msg[7]);
            blake3G(st, 0, 5, 10, 15, msg[8], msg[9]);
            blake3G(st, 1, 6, 11, 12, msg[10], msg[11]);
            blake3G(st, 2, 7, 8, 13, msg[12], msg[13]);
            blake3G(st, 3, 4, 9, 14, msg[14], msg[15]);
            if (round != 6) {
                uint32_t permuted[16];
                for (int i = 0; i < 16; ++i) permuted[i] = msg[kBlake3Perm[i]];
                for (int i = 0; i < 16; ++i) msg[i] = permuted[i];
            }
        }
        for (int i = 0; i < 8; ++i) st[i] ^= st[i + 8];
        for (int i = 0; i < 8; ++i) st[i + 8] ^= cv[i];
    }
};

inline Blake3Output blake3ChunkOutput(const unsigned char* chunk, size_t len,
                                      uint64_t chunkCounter) {
    uint32_t cv[8];
    for (int i = 0; i < 8; ++i) cv[i] = kBlake3Iv[i];
    size_t offset = 0;
    // All but the last block are compressed into the chaining value.
    while (len - offset > 64) {
        Blake3Output block{};
        for (int i = 0; i < 8; ++i) block.cv[i] = cv[i];
        for (int i = 0; i < 16; ++i)
            block.blockWords[i] = load32le(chunk + offset + 4 * i);
        block.counter = chunkCounter;
        block.blockLen = 64;
        block.flags = (offset == 0) ? uint32_t(kChunkStart) : 0u;
        auto next = block.chainingValue();
        for (int i = 0; i < 8; ++i) cv[i] = next[i];
        offset += 64;
    }
    Blake3Output out{};
    for (int i = 0; i < 8; ++i) out.cv[i] = cv[i];
    unsigned char last[64] = {};
    std::memcpy(last, chunk + offset, len - offset);
    for (int i = 0; i < 16; ++i) out.blockWords[i] = load32le(last + 4 * i);
    out.counter = chunkCounter;
    out.blockLen = static_cast<uint32_t>(len - offset);
    out.flags = uint32_t(kChunkEnd) | (offset == 0 ? uint32_t(kChunkStart) : 0u);
    return out;
}

inline Blake3Output blake3ParentOutput(const std::array<uint32_t, 8>& left,
                                       const std::array<uint32_t, 8>& right) {
    Blake3Output out{};
    for (int i = 0; i < 8; ++i) out.cv[i] = kBlake3Iv[i];
    for (int i = 0; i < 8; ++i) out.blockWords[i] = left[i];
    for (int i = 0; i < 8; ++i) out.blockWords[8 + i] = right[i];
    out.counter = 0;
    out.blockLen = 64;
    out.flags = kParent;
    return out;
}

inline std::array<unsigned char, 32> blake3(const unsigned char* data,
                                            size_t len) {
    // Chunk CV stack (1024-byte chunks), standard Blake3 tree.
    std::array<uint32_t, 8> stack[54];
    int stackLen = 0;
    uint64_t chunkCounter = 0;
    size_t offset = 0;
    Blake3Output last{};
    bool haveLast = false;
    while (true) {
        const size_t remaining = len - offset;
        if (remaining <= 1024) {
            last = blake3ChunkOutput(data + offset, remaining, chunkCounter);
            haveLast = true;
            break;
        }
        auto cv = blake3ChunkOutput(data + offset, 1024, chunkCounter)
                      .chainingValue();
        ++chunkCounter;
        offset += 1024;
        // Merge while the new chunk count is even.
        uint64_t totalChunks = chunkCounter;
        while ((totalChunks & 1u) == 0) {
            cv = blake3ParentOutput(stack[--stackLen], cv).chainingValue();
            totalChunks >>= 1;
        }
        stack[stackLen++] = cv;
    }
    (void)haveLast;
    Blake3Output out = last;
    while (stackLen > 0)
        out = blake3ParentOutput(stack[--stackLen], out.chainingValue());
    out.flags |= kRoot;
    uint32_t st[16];
    out.compress(st);
    std::array<unsigned char, 32> digest{};
    for (int i = 0; i < 8; ++i) store32le(digest.data() + 4 * i, st[i]);
    return digest;
}

// --- ChaCha8 keystream (32-byte key, 12-byte nonce, counter 0) --------------
inline void chacha8Block(const unsigned char key[32],
                         const unsigned char nonce[12], uint32_t counter,
                         unsigned char out[64]) {
    uint32_t st[16];
    st[0] = 0x61707865u; st[1] = 0x3320646eu;
    st[2] = 0x79622d32u; st[3] = 0x6b206574u;
    for (int i = 0; i < 8; ++i) st[4 + i] = load32le(key + 4 * i);
    st[12] = counter;
    for (int i = 0; i < 3; ++i) st[13 + i] = load32le(nonce + 4 * i);
    uint32_t w[16];
    for (int i = 0; i < 16; ++i) w[i] = st[i];
    auto qr = [&w](int a, int b, int c, int d) {
        w[a] += w[b]; w[d] ^= w[a]; w[d] = (w[d] << 16) | (w[d] >> 16);
        w[c] += w[d]; w[b] ^= w[c]; w[b] = (w[b] << 12) | (w[b] >> 20);
        w[a] += w[b]; w[d] ^= w[a]; w[d] = (w[d] << 8) | (w[d] >> 24);
        w[c] += w[d]; w[b] ^= w[c]; w[b] = (w[b] << 7) | (w[b] >> 25);
    };
    for (int round = 0; round < 4; ++round) {  // 8 rounds = 4 double rounds
        qr(0, 4, 8, 12); qr(1, 5, 9, 13); qr(2, 6, 10, 14); qr(3, 7, 11, 15);
        qr(0, 5, 10, 15); qr(1, 6, 11, 12); qr(2, 7, 8, 13); qr(3, 4, 9, 14);
    }
    for (int i = 0; i < 16; ++i) store32le(out + 4 * i, w[i] + st[i]);
}

inline void chacha8Xor(const unsigned char key[32],
                       const unsigned char nonce[12], unsigned char* data,
                       size_t len) {
    uint32_t counter = 0;
    size_t offset = 0;
    while (offset < len) {
        unsigned char block[64];
        chacha8Block(key, nonce, counter++, block);
        const size_t n = std::min<size_t>(64, len - offset);
        for (size_t i = 0; i < n; ++i) data[offset + i] ^= block[i];
        offset += n;
    }
}

// --- single AES round (SubBytes/ShiftRows/MixColumns/AddRoundKey) ----------
inline unsigned char aesSbox(unsigned char x) {
    // Multiplicative inverse in GF(2^8) + affine transform (FIPS-197).
    auto gmul = [](unsigned char a, unsigned char b) {
        unsigned char r = 0;
        while (b) {
            if (b & 1) r ^= a;
            a = static_cast<unsigned char>((a << 1) ^ ((a & 0x80) ? 0x1b : 0));
            b = static_cast<unsigned char>(b >> 1);
        }
        return r;
    };
    unsigned char inv = 0;
    if (x != 0) {
        inv = 1;
        for (int i = 0; i < 254; ++i) inv = gmul(inv, x);  // x^254 = x^-1
    }
    unsigned char s = inv;
    for (int i = 1; i <= 4; ++i)
        s ^= static_cast<unsigned char>((inv << i) | (inv >> (8 - i)));
    return static_cast<unsigned char>(s ^ 0x63);
}

inline void aesCipherRound(unsigned char block[16],
                           const unsigned char key[16]) {
    static const std::array<unsigned char, 256> sbox = [] {
        std::array<unsigned char, 256> t{};
        for (int i = 0; i < 256; ++i)
            t[size_t(i)] = aesSbox(static_cast<unsigned char>(i));
        return t;
    }();
    for (int i = 0; i < 16; ++i) block[i] = sbox[block[i]];
    // ShiftRows (column-major state, as in FIPS-197 / aes hazmat).
    unsigned char t;
    t = block[1]; block[1] = block[5]; block[5] = block[9];
    block[9] = block[13]; block[13] = t;
    t = block[2]; block[2] = block[10]; block[10] = t;
    t = block[6]; block[6] = block[14]; block[14] = t;
    t = block[15]; block[15] = block[11]; block[11] = block[7];
    block[7] = block[3]; block[3] = t;
    auto gmul2 = [](unsigned char b) {
        return static_cast<unsigned char>((b << 1) ^ ((b & 0x80) ? 0x1b : 0));
    };
    for (int col = 0; col < 4; ++col) {
        unsigned char* s = block + 4 * col;
        const unsigned char s0 = s[0], s1 = s[1], s2 = s[2], s3 = s[3];
        s[0] = static_cast<unsigned char>(gmul2(s0) ^ (gmul2(s1) ^ s1) ^ s2 ^ s3);
        s[1] = static_cast<unsigned char>(s0 ^ gmul2(s1) ^ (gmul2(s2) ^ s2) ^ s3);
        s[2] = static_cast<unsigned char>(s0 ^ s1 ^ gmul2(s2) ^ (gmul2(s3) ^ s3));
        s[3] = static_cast<unsigned char>((gmul2(s0) ^ s0) ^ s1 ^ s2 ^ gmul2(s3));
    }
    for (int i = 0; i < 16; ++i) block[i] ^= key[i];
}

// --- portable unsigned __int128 replacement (MSVC has none) -----------------
struct U128 {
    uint64_t lo = 0, hi = 0;
};
inline U128 u128From64(uint64_t v) { return U128{v, 0}; }
inline U128 u128Combine(uint64_t lo, uint64_t hi) { return U128{lo, hi}; }
inline int u128Cmp(const U128& a, const U128& b) {
    if (a.hi != b.hi) return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo) return a.lo < b.lo ? -1 : 1;
    return 0;
}
inline U128 u128Mul64(uint64_t a, uint64_t b) {
    const uint64_t aLo = uint32_t(a), aHi = a >> 32;
    const uint64_t bLo = uint32_t(b), bHi = b >> 32;
    const uint64_t ll = aLo * bLo, lh = aLo * bHi;
    const uint64_t hl = aHi * bLo, hh = aHi * bHi;
    const uint64_t mid = (ll >> 32) + uint32_t(lh) + uint32_t(hl);
    U128 r;
    r.lo = (mid << 32) | uint32_t(ll);
    r.hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    return r;
}
inline U128 u128Add(const U128& a, const U128& b) {
    U128 r;
    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo ? 1 : 0);
    return r;
}
inline U128 u128Mul(const U128& a, const U128& b) {  // low 128 bits
    U128 r = u128Mul64(a.lo, b.lo);
    r.hi += a.lo * b.hi + a.hi * b.lo;
    return r;
}
inline U128 u128Mul64x(const U128& a, uint64_t b) {
    U128 r = u128Mul64(a.lo, b);
    r.hi += a.hi * b;
    return r;
}
// Quotient and remainder by binary long division (divisor != 0).
inline U128 u128DivMod(const U128& n, const U128& d, U128* remOut) {
    U128 q{0, 0}, r{0, 0};
    for (int i = 127; i >= 0; --i) {
        const uint64_t bit = (i >= 64) ? (n.hi >> (i - 64)) & 1
                                       : (n.lo >> i) & 1;
        r.hi = (r.hi << 1) | (r.lo >> 63);
        r.lo = (r.lo << 1) | bit;
        if (u128Cmp(r, d) >= 0) {
            const uint64_t borrow = (r.lo < d.lo) ? 1 : 0;
            r.lo -= d.lo;
            r.hi = r.hi - d.hi - borrow;
            if (i >= 64) q.hi |= uint64_t(1) << (i - 64);
            else q.lo |= uint64_t(1) << i;
        }
    }
    if (remOut) *remOut = r;
    return q;
}
inline uint64_t u128Mod64(const U128& n, uint64_t d) {
    U128 rem;
    u128DivMod(n, u128From64(d), &rem);
    return rem.lo;
}

inline uint64_t murmurHash3(uint64_t seed) {
    seed ^= seed >> 55;
    seed *= 0xff51afd7ed558ccdULL;
    seed ^= seed >> 32;
    seed *= 0xc4ceb9fe1a85ec53ULL;
    seed ^= seed >> 15;
    return seed;
}
inline uint64_t rotl64(uint64_t x, uint64_t k) {
    const int s = static_cast<int>(k & 63);
    return s == 0 ? x : ((x << s) | (x >> (64 - s)));
}
inline uint64_t rotr64(uint64_t x, uint64_t k) {
    const int s = static_cast<int>(k & 63);
    return s == 0 ? x : ((x >> s) | (x << (64 - s)));
}
// Matches the reference exactly, including its f64 rounding and
// wrapping-square behaviour for very large n (approx can be 2^32).
inline uint64_t isqrt64(uint64_t n) {
    if (n < 2) return n;
    const uint64_t approx =
        static_cast<uint64_t>(std::sqrt(static_cast<double>(n)));
    if (approx * approx > n) return approx - 1;
    if ((approx + 1) * (approx + 1) <= n) return approx + 1;
    return approx;
}
inline uint64_t mulMod64(uint64_t a, uint64_t b, uint64_t mod) {
    return u128Mod64(u128Mul64(a, b), mod);
}
inline uint64_t modularPower(uint64_t base, uint64_t exp, uint64_t mod) {
    if (mod == 0) return 0;  // cannot happen for real scratchpads
    uint64_t result = 1 % mod;
    base %= mod;
    while (exp > 0) {
        if (exp & 1) result = mulMod64(result, base, mod);
        base = mulMod64(base, base, mod);
        exp >>= 1;
    }
    return result;
}

}  // namespace xelis_detail

// --- XelisHash v3 -------------------------------------------------------------
inline constexpr size_t kXelisMemorySize = 531 * 128;        // u64 words
inline constexpr size_t kXelisBufferSize = kXelisMemorySize / 2;
inline constexpr size_t kXelisScratchpadBytes = kXelisMemorySize * 8;

struct XelisScratchpad {
    std::vector<uint64_t> words = std::vector<uint64_t>(kXelisMemorySize);
};

inline std::array<unsigned char, 32> xelisHashV3(const unsigned char* input,
                                                 size_t inputLen,
                                                 XelisScratchpad& pad) {
    using namespace xelis_detail;
    unsigned char* bytes = reinterpret_cast<unsigned char*>(pad.words.data());
    std::memset(bytes, 0, kXelisScratchpadBytes);
    // Stage 1: ChaCha8 fill, keyed per 32-byte input chunk via Blake3.
    auto inputHash = blake3(input, inputLen);
    unsigned char nonce[12];
    std::memcpy(nonce, inputHash.data(), 12);
    const size_t chunkSize = 32;
    const size_t numChunks = (inputLen + chunkSize - 1) / chunkSize;
    size_t outputOffset = 0;
    for (size_t chunkIndex = 0; chunkIndex * chunkSize < inputLen;
         ++chunkIndex) {
        const size_t start = chunkIndex * chunkSize;
        const size_t n = std::min(chunkSize, inputLen - start);
        unsigned char tmp[64] = {};
        std::memcpy(tmp, inputHash.data(), 32);
        std::memcpy(tmp + 32, input + start, n);
        inputHash = blake3(tmp, 64);
        const size_t remaining = kXelisScratchpadBytes - outputOffset;
        const size_t chunksLeft = numChunks - chunkIndex;
        const size_t current = std::min(remaining, remaining / chunksLeft);
        const size_t offset = chunkIndex * current;
        chacha8Xor(inputHash.data(), nonce, bytes + offset, current);
        outputOffset += current;
        const size_t nonceStart = current >= 12 ? current - 12 : 0;
        std::memcpy(nonce, bytes + offset + nonceStart, 12);
    }
    // Stage 3: random-access mixing, two passes over half the pad.
    uint64_t* memA = pad.words.data();
    uint64_t* memB = pad.words.data() + kXelisBufferSize;
    auto mapIndex = [](uint64_t x) -> size_t {
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdULL;
        return static_cast<size_t>(
            u128Mul64(x, kXelisBufferSize).hi);
    };
    static const unsigned char kAesKey[16] = {'x', 'e', 'l', 'i', 's', 'h',
                                              'a', 's', 'h', '-', 'p', 'o',
                                              'w', '-', 'v', '3'};
    uint64_t addrA = memB[kXelisBufferSize - 1];
    uint64_t addrB = memA[kXelisBufferSize - 1] >> 32;
    size_t r = 0;
    for (uint64_t i = 0; i < 2; ++i) {
        const uint64_t memAval = memA[mapIndex(addrA)];
        const uint64_t memBval = memB[mapIndex(memAval ^ addrB)];
        unsigned char block[16];
        store64le(block, memBval);
        store64le(block + 8, memAval);
        aesCipherRound(block, kAesKey);
        uint64_t result = ~(load64le(block) ^ load64le(block + 8));
        for (uint64_t j = 0; j < kXelisBufferSize; ++j) {
            const size_t indexA = mapIndex(result);
            const uint64_t a = memA[indexA];
            const size_t indexB =
                mapIndex(a ^ ~rotr64(result, r));
            const uint64_t b = memB[indexB];
            const uint64_t c = (r < kXelisBufferSize)
                                   ? memA[r]
                                   : memB[r - kXelisBufferSize];
            r = (r < kXelisMemorySize - 1) ? r + 1 : 0;
            const unsigned branch =
                static_cast<unsigned>(rotl64(result, c) & 0xf);
            uint64_t v = 0;
            switch (branch) {
                case 0: {
                    U128 t = u128Combine(isqrt64(b + j), a + i);
                    v = u128Mod64(t, murmurHash3(c ^ result ^ i ^ j) | 1);
                    break;
                }
                case 1: {
                    uint64_t sq = isqrt64(b | 2);
                    if (sq == 0) sq = 1;
                    v = rotl64((c + i) % sq, i + j) * isqrt64(a + j);
                    break;
                }
                case 2:
                    v = (isqrt64(a + i) * isqrt64(c + j)) ^ (b + i + j);
                    break;
                case 3: v = (a + b) * c; break;
                case 4: v = (b - c) * a; break;
                case 5: v = c - a + b; break;
                case 6: v = a - b + c; break;
                case 7: v = b * c + a; break;
                case 8: v = c * a + b; break;
                case 9: v = a * b * c; break;
                case 10:
                    v = u128Mod64(u128Combine(b, a), c | 1);
                    break;
                case 11: {
                    U128 t1 = u128Combine(c, b);
                    U128 t2 = u128Combine(a | 2, rotl64(result, r));
                    if (u128Cmp(t2, t1) > 0) {
                        v = c;
                    } else {
                        U128 rem;
                        u128DivMod(t1, t2, &rem);
                        v = rem.lo;
                    }
                    break;
                }
                case 12:
                    v = u128DivMod(u128Combine(a, c), u128From64(b | 4),
                                   nullptr)
                            .lo;
                    break;
                case 13: {
                    U128 t1 = u128Combine(b, rotl64(result, r));
                    U128 t2 = u128Combine(c | 8, a);
                    v = (u128Cmp(t1, t2) > 0)
                            ? u128DivMod(t1, t2, nullptr).lo
                            : (a ^ b);
                    break;
                }
                case 14:
                    v = u128Mul64x(u128Combine(a, b), c).hi;
                    break;
                default: {  // 15
                    const uint64_t rr = rotr64(result, r);
                    v = u128Mul(u128Combine(c, a), u128Combine(b, rr)).hi;
                    break;
                }
            }
            const uint64_t seed = v ^ result;
            result = rotl64(seed, r);
            const bool useB = (murmurHash3(v) & (uint64_t(1) << 58)) != 0;
            const size_t indexT = mapIndex(seed);
            const uint64_t t = (useB ? memB[indexT] : memA[indexT]) ^ result;
            const size_t indexA2 = mapIndex(t ^ result ^ 0x9e3779b97f4a7c15ULL);
            const size_t indexB2 =
                mapIndex(uint64_t(indexA2) ^ ~result ^ 0xd2b74407b1ce6e93ULL);
            const uint64_t oldA = memA[indexA2];
            memA[indexA2] = t;
            memB[indexB2] ^= oldA ^ rotr64(t, i + j);
        }
        addrA = modularPower(addrA, addrB, result);
        addrB = isqrt64(result) * uint64_t(r + 1) * isqrt64(addrA);
    }
    // Stage 4: Blake3 over the whole scratchpad (little-endian words;
    // x86-64 and ARM64 Windows are little-endian).
    return blake3(bytes, kXelisScratchpadBytes);
}

// A share meets difficulty D when the hash, read as a big-endian
// 256-bit integer, is <= (2^256-1)/D. Expected hashes per share = D.
inline bool xelisHashMeetsDifficulty(const unsigned char hash[32],
                                     uint64_t difficulty) {
    if (difficulty == 0) return false;
    // Compare hash * difficulty <= 2^256-1 via 512-bit product check:
    // equivalent to hash <= floor((2^256-1)/difficulty).
    // Compute quotient q = (2^256-1)/difficulty as 4 u64 limbs (BE).
    // Long division of all-ones by a u64.
    uint64_t q[4];
    xelis_detail::U128 rem{0, 0};
    for (int limb = 0; limb < 4; ++limb) {
        // rem < difficulty; next 64 bits are all ones.
        xelis_detail::U128 cur{0xFFFFFFFFFFFFFFFFULL, rem.lo};
        xelis_detail::U128 r;
        const xelis_detail::U128 quot =
            xelis_detail::u128DivMod(cur, xelis_detail::u128From64(difficulty),
                                     &r);
        q[limb] = quot.lo;
        rem = r;
    }
    for (int limb = 0; limb < 4; ++limb) {
        uint64_t h = 0;
        for (int i = 0; i < 8; ++i) h = (h << 8) | hash[limb * 8 + i];
        if (h < q[limb]) return true;
        if (h > q[limb]) return false;
    }
    return true;  // exactly equal
}

inline double xelisShareEtaSeconds(double difficulty, double hashesPerSec) {
    if (!std::isfinite(difficulty) || !std::isfinite(hashesPerSec) ||
        difficulty <= 0 || hashesPerSec <= 0)
        return 0.0;
    return difficulty / hashesPerSec;
}

// --- address validation (Bech32, hrp "xel", ':' separator) -------------------
// Mainnet address: "xel:" + 59 Bech32 chars = 63 chars total,
// encoding 33 bytes (public key + flag byte) with a 6-char checksum.
// Integrated addresses are longer and rejected with an explanation.
struct XelisAddressCheck {
    bool ok = false;
    std::string problem;  // German reason when not ok
};

inline XelisAddressCheck checkXelisAddress(std::string_view address) {
    XelisAddressCheck check;
    while (!address.empty() &&
           (address.front() == ' ' || address.front() == '\t' ||
            address.front() == '\r' || address.front() == '\n'))
        address.remove_prefix(1);
    while (!address.empty() &&
           (address.back() == ' ' || address.back() == '\t' ||
            address.back() == '\r' || address.back() == '\n'))
        address.remove_suffix(1);
    if (address.empty()) {
        check.problem =
            "Keine Xelis-Adresse eingetragen. Kevin braucht zuerst eine "
            "Xelis-Wallet; hier nur die öffentliche Adresse (beginnt mit "
            "xel:) eintragen, niemals Seed-Phrase oder privaten Schlüssel.";
        return check;
    }
    if (address.substr(0, 4) == "xet:") {
        check.problem =
            "Das ist eine Xelis-Testnet-Adresse (xet:). Für Mining wird "
            "die Mainnet-Adresse (xel:) gebraucht.";
        return check;
    }
    if (address.size() > 63 && address.substr(0, 4) == "xel:") {
        check.problem =
            "Das sieht nach einer integrierten Xelis-Adresse (mit "
            "Zusatzdaten) aus. Bitte die normale öffentliche Adresse "
            "(63 Zeichen, beginnt mit xel:) aus der Wallet kopieren.";
        return check;
    }
    if (address.size() != 63 || address.substr(0, 4) != "xel:") {
        check.problem =
            "Xelis-Adresse muss 63 Zeichen haben und mit xel: beginnen "
            "(aktuell " +
            std::to_string(address.size()) +
            " Zeichen). Nur die öffentliche Adresse eintragen.";
        return check;
    }
    static const char* charset = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
    uint32_t chk = 1;
    auto polymodStep = [&chk](uint32_t v) {
        static const uint32_t gen[5] = {0x3b6a57b2u, 0x26508e6du,
                                        0x1ea119fau, 0x3d4233ddu,
                                        0x2a1462b3u};
        const uint32_t b = chk >> 25;
        chk = ((chk & 0x1ffffffu) << 5) ^ v;
        for (int i = 0; i < 5; ++i)
            if ((b >> i) & 1u) chk ^= gen[i];
    };
    for (char c : std::string_view("xel")) polymodStep(uint32_t(c) >> 5);
    polymodStep(0);
    for (char c : std::string_view("xel")) polymodStep(uint32_t(c) & 31);
    for (size_t i = 4; i < address.size(); ++i) {
        const char* pos = std::strchr(charset, address[i]);
        if (!pos) {
            check.problem =
                "Xelis-Adresse enthält ungültige Zeichen (Bech32-Prüfung "
                "fehlgeschlagen). Bitte vollständig aus der Wallet "
                "kopieren.";
            return check;
        }
        polymodStep(static_cast<uint32_t>(pos - charset));
    }
    if (chk != 1) {
        check.problem =
            "Xelis-Adresse ungültig (Prüfsumme stimmt nicht). Bitte "
            "vollständig und ohne Leerzeichen aus der Wallet kopieren.";
        return check;
    }
    check.ok = true;
    return check;
}

// --- stratum dialect (docs.xelis.io/developers-api/stratum) ------------------
// subscribe -> [session, extranonce hex, extranonce len, public key hex]
// authorize [address, worker, password] -> true
// set_difficulty [int], notify [jobId, timestamp hex, headerWorkHash hex,
// algo, cleanJobs], submit [worker, jobId, nonce hex] -> true
// MinerWork (112 bytes): headerWorkHash 32 | timestamp u64 BE |
// nonce u64 BE | extranonce 32 | public key 32.
inline constexpr size_t kXelisWorkSize = 112;
inline constexpr size_t kXelisNonceOffset = 40;

struct XelisJob {
    bool ok = false;
    std::string jobId;
    uint64_t timestampMs = 0;
    std::array<unsigned char, 32> headerWorkHash{};
    bool cleanJobs = true;
    std::string problem;
};

inline std::string xelisSubscribeMessage(int64_t id) {
    return "{\"id\":" + std::to_string(id) +
           ",\"method\":\"mining.subscribe\",\"params\":[\"KNMiner/1.0.1\","
           "[\"xel/v3\"]]}";
}
inline std::string xelisAuthorizeMessage(int64_t id, std::string_view address,
                                         std::string_view worker) {
    return "{\"id\":" + std::to_string(id) +
           ",\"method\":\"mining.authorize\",\"params\":[\"" +
           detail::jsonEscape(address) + "\",\"" +
           detail::jsonEscape(worker.empty() ? "LX15Pro" : worker) +
           "\",\"x\"]}";
}
inline std::string xelisSubmitMessage(int64_t id, std::string_view worker,
                                      std::string_view jobId,
                                      uint64_t nonce) {
    unsigned char nonceBytes[8];
    for (int i = 0; i < 8; ++i)
        nonceBytes[i] = static_cast<unsigned char>(nonce >> (56 - 8 * i));
    return "{\"id\":" + std::to_string(id) +
           ",\"method\":\"mining.submit\",\"params\":[\"" +
           detail::jsonEscape(worker.empty() ? "LX15Pro" : worker) +
           "\",\"" + detail::jsonEscape(jobId) + "\",\"" +
           toHex(nonceBytes, 8) + "\"]}";
}
inline std::string xelisPongMessage(int64_t id) {
    return "{\"id\":" + std::to_string(id) + ",\"method\":\"mining.pong\"}";
}

struct XelisSubscribeResult {
    bool ok = false;
    std::string sessionId;
    std::array<unsigned char, 32> extraNonce{};
    std::array<unsigned char, 32> publicKey{};
    std::string problem;
};

inline XelisSubscribeResult parseXelisSubscribeResult(
    const StratumJson& result) {
    XelisSubscribeResult r;
    using JT = detail::Json::Type;
    if (result.type != JT::Array || result.array.size() < 4) {
        r.problem = "Subscribe-Antwort hat nicht das erwartete Format "
                    "[Session, ExtraNonce, Länge, PublicKey]";
        return r;
    }
    if (result.array[0].type == JT::String) r.sessionId = result.array[0].str;
    std::string extraHex, pubHex;
    if (result.array[1].type == JT::String) extraHex = result.array[1].str;
    if (result.array[3].type == JT::String) pubHex = result.array[3].str;
    if (!validHex(extraHex, 64) || !validHex(pubHex, 64)) {
        r.problem = "Subscribe-Antwort ohne gültige ExtraNonce/PublicKey "
                    "(je 32 Bytes Hex erwartet)";
        return r;
    }
    auto extra = fromHex(extraHex);
    auto pub = fromHex(pubHex);
    std::memcpy(r.extraNonce.data(), extra.data(), 32);
    std::memcpy(r.publicKey.data(), pub.data(), 32);
    r.ok = true;
    return r;
}

inline XelisJob parseXelisNotify(const StratumJson& params) {
    XelisJob j;
    using JT = detail::Json::Type;
    if (params.type != JT::Array || params.array.size() < 5) {
        j.problem = "mining.notify ohne erwartete Parameter";
        return j;
    }
    if (params.array[0].type != JT::String || params.array[0].str.empty() ||
        params.array[0].str.size() > 128) {
        j.problem = "Job ohne gültige Job-ID";
        return j;
    }
    j.jobId = params.array[0].str;
    // Timestamp: hex string of milliseconds (docs), tolerate a number.
    if (params.array[1].type == JT::String) {
        const std::string& hex = params.array[1].str;
        bool hexOk = !hex.empty() && hex.size() <= 16;
        for (char c : hex)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                  (c >= 'A' && c <= 'F')))
                hexOk = false;
        if (!hexOk) {
            j.problem = "Job mit ungültigem Zeitstempel";
            return j;
        }
        uint64_t v = 0;
        for (char c : hex) {
            v <<= 4;
            v |= uint64_t(c >= '0' && c <= '9'   ? c - '0'
                          : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                                 : c - 'A' + 10);
        }
        j.timestampMs = v;
    } else {
        int64_t v = 0;
        if (!detail::jsonInt(params.array[1], v) || v < 0) {
            j.problem = "Job mit ungültigem Zeitstempel";
            return j;
        }
        j.timestampMs = static_cast<uint64_t>(v);
    }
    if (params.array[2].type != JT::String ||
        !validHex(params.array[2].str, 64)) {
        j.problem = "Job ohne gültigen Header-Work-Hash (32 Bytes Hex)";
        return j;
    }
    auto header = fromHex(params.array[2].str);
    std::memcpy(j.headerWorkHash.data(), header.data(), 32);
    if (params.array[3].type == JT::String) {
        const std::string& algo = params.array[3].str;
        if (algo != "xel/v3" && algo != "xel/2") {
            j.problem = "Pool verlangt unbekannten Algorithmus '" + algo +
                        "' (unterstützt wird xel/v3 = XelisHash v3)";
            return j;
        }
    }
    if (params.array[4].type == JT::Bool) j.cleanJobs = params.array[4].boolean;
    j.ok = true;
    return j;
}

inline bool parseXelisDifficulty(const StratumJson& params,
                                 uint64_t& difficulty) {
    using JT = detail::Json::Type;
    if (params.type != JT::Array || params.array.empty()) return false;
    double v = 0;
    if (!detail::jsonDouble(params.array[0], v) || v < 1 || v > 9e18)
        return false;
    difficulty = static_cast<uint64_t>(v);
    return difficulty >= 1;
    (void)JT::Null;
}

// Build the 112-byte MinerWork; nonce is written big-endian at 40..47.
inline std::array<unsigned char, kXelisWorkSize> xelisMinerWork(
    const XelisJob& job, const std::array<unsigned char, 32>& extraNonce,
    const std::array<unsigned char, 32>& publicKey, uint64_t nonce) {
    std::array<unsigned char, kXelisWorkSize> work{};
    std::memcpy(work.data(), job.headerWorkHash.data(), 32);
    for (int i = 0; i < 8; ++i)
        work[32 + i] =
            static_cast<unsigned char>(job.timestampMs >> (56 - 8 * i));
    for (int i = 0; i < 8; ++i)
        work[kXelisNonceOffset + i] =
            static_cast<unsigned char>(nonce >> (56 - 8 * i));
    std::memcpy(work.data() + 48, extraNonce.data(), 32);
    std::memcpy(work.data() + 80, publicKey.data(), 32);
    return work;
}

inline void xelisSetNonce(
    std::array<unsigned char, kXelisWorkSize>& work, uint64_t nonce) {
    for (int i = 0; i < 8; ++i)
        work[kXelisNonceOffset + i] =
            static_cast<unsigned char>(nonce >> (56 - 8 * i));
}

// Submit reply: result true counts as accepted; error/false rejected.
enum class XelisSubmitOutcome { Accepted, Rejected, ProtocolError };
inline XelisSubmitOutcome classifyXelisSubmit(const StratumMessage& m) {
    if (m.hasError) return XelisSubmitOutcome::Rejected;
    if (!m.hasResult) return XelisSubmitOutcome::ProtocolError;
    using JT = detail::Json::Type;
    if (m.result.type == JT::Bool)
        return m.result.boolean ? XelisSubmitOutcome::Accepted
                                : XelisSubmitOutcome::Rejected;
    if (m.result.type == JT::String)
        return detail::lower(m.result.str) == "ok" ||
                       detail::lower(m.result.str) == "true"
                   ? XelisSubmitOutcome::Accepted
                   : XelisSubmitOutcome::Rejected;
    return XelisSubmitOutcome::ProtocolError;
}

// --- dual mode thread split (Etappe 15) --------------------------------------
// Two CPU coins share the machine: each gets its own thread count,
// the sum must fit the hardware/profile budget. Splitting does not
// create extra hashrate - each coin runs slower than alone.
struct DualSplit {
    bool ok = false;
    int moneroThreads = 0;
    int xelisThreads = 0;
    std::string problem;  // German reason when not ok
};

inline DualSplit validateDualSplit(int moneroThreads, int xelisThreads,
                                   int maxThreads) {
    DualSplit s;
    s.moneroThreads = moneroThreads;
    s.xelisThreads = xelisThreads;
    if (maxThreads < 2) {
        s.problem = "Dual-Modus braucht mindestens 2 Threads (Hardware "
                    "meldet nur " +
                    std::to_string(maxThreads) + ").";
        return s;
    }
    if (moneroThreads < 1 || xelisThreads < 1) {
        s.problem = "Dual-Modus: Jeder Coin braucht mindestens 1 Thread "
                    "(Monero " +
                    std::to_string(moneroThreads) + ", Xelis " +
                    std::to_string(xelisThreads) + ").";
        return s;
    }
    if (moneroThreads + xelisThreads > maxThreads) {
        s.problem = "Dual-Modus: Thread-Summe " +
                    std::to_string(moneroThreads + xelisThreads) +
                    " übersteigt die verfügbaren " +
                    std::to_string(maxThreads) +
                    " Threads. Bitte Aufteilung reduzieren.";
        return s;
    }
    s.ok = true;
    return s;
}

// Separate counters per coin; a shared thermal stop blocks both.
struct DualCounters {
    uint64_t moneroSubmitted = 0, moneroAccepted = 0, moneroRejected = 0,
             moneroStale = 0;
    uint64_t xelisSubmitted = 0, xelisAccepted = 0, xelisRejected = 0,
             xelisStale = 0;
    void reset() { *this = DualCounters{}; }
};

// Both coins may only mine while the shared temperature guard is
// safe; one unsafe reading stops/blocks both (fail-closed).
inline bool dualMiningAllowed(bool temperatureSafe, bool moneroReady,
                              bool xelisReady) {
    return temperatureSafe && moneroReady && xelisReady;
}

}  // namespace kn
