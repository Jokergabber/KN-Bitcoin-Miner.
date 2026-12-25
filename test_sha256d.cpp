#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
// Explicit checks: assert() would be compiled out in Release (NDEBUG),
// which made these tests pass vacuously in the Windows CI Release build.
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

extern "C" uint32_t scan(const unsigned char*, const unsigned char*, uint32_t,
                         uint32_t, uint32_t*, uint32_t);
extern "C" uint32_t scan_counted(const unsigned char*, const unsigned char*,
                                 uint32_t, uint32_t, uint32_t*, uint32_t,
                                 uint32_t*);

namespace {
int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

std::array<unsigned char, 80> genesisHeader() {
    constexpr char headerHex[] =
        "01000000"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "3ba3edfd7a7b12b27ac72c3e67768f617fc81bc3888a51323a9fb8aa4b1e5e4a"
        "29ab5f49ffff001d1dac2b7c";
    std::array<unsigned char, 80> header{};
    for (size_t i = 0; i < header.size(); ++i) {
        header[i] = static_cast<unsigned char>(
            (hexDigit(headerHex[i * 2]) << 4) | hexDigit(headerHex[i * 2 + 1]));
    }
    return header;
}
}

int main() {
    const auto header = genesisHeader();
    constexpr unsigned char genesisHash[32] = {
        0x6f,0xe2,0x8c,0x0a,0xb6,0xf1,0xb3,0x72,
        0xc1,0xa6,0xa2,0x46,0xae,0x63,0xf7,0x4f,
        0x93,0x1e,0x83,0x65,0xe1,0x5a,0x08,0x9c,
        0x68,0xd6,0x19,0x00,0x00,0x00,0x00,0x00
    };
    unsigned char target[32];
    for (size_t i = 0; i < sizeof(target); ++i) target[i] = genesisHash[31 - i];

    uint32_t nonce = 0;
    CHECK(scan(header.data(), target, 2083236893U, 1, &nonce, 1) == 1);
    CHECK(nonce == 2083236893U);

    // A target one unit below the genesis hash must reject that nonce.
    for (size_t i = 0; i < sizeof(target); ++i) {
        if (target[i]-- != 0) break;
    }
    CHECK(scan(header.data(), target, 2083236893U, 1, &nonce, 1) == 0);

    // Nonce scans must not wrap into duplicate work at UINT32_MAX.
    std::memset(target, 0xff, sizeof(target));
    CHECK(scan(header.data(), target, UINT32_MAX, 2, &nonce, 1) == 1);
    CHECK(nonce == UINT32_MAX);
    CHECK(scan(nullptr, target, 0, 1, &nonce, 1) == 0);
    // Capacity: scan reports all matches but writes at most `capacity` nonces.
    std::memset(target, 0xff, sizeof(target));
    uint32_t two[2] = {0, 0};
    CHECK(scan(header.data(), target, 100, 4, two, 2) == 4);
    CHECK(two[0] == 100 && two[1] == 101);
    CHECK(scan(header.data(), nullptr, 0, 1, &nonce, 1) == 0);
    CHECK(scan(header.data(), target, 0, 0, &nonce, 1) == 0);
    // Exact hash counting (Etappe 13): at the nonce boundary only the
    // nonces actually hashed are counted, never the requested batch.
    uint32_t scanned = 999;
    CHECK(scan_counted(header.data(), target, UINT32_MAX - 2, 8192, two, 2,
                       &scanned) == 3);
    CHECK(scanned == 3);
    CHECK(scan_counted(header.data(), target, 1000, 8192, two, 2, &scanned) ==
          8192);
    CHECK(scanned == 8192);
    scanned = 999;
    CHECK(scan_counted(nullptr, target, 0, 10, two, 2, &scanned) == 0);
    CHECK(scanned == 0);
    puts("SHA-256d, target byte order, and nonce-boundary tests passed");
    return 0;
}
