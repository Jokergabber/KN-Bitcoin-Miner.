#pragma once
// Pure, Qt-free GPU/OpenCL logic (Etappe 7, v0.9): device description
// cleanup/classification, GPU safety decision, the OpenCL SHA-256d kernel
// source and a host-side reference implementation of exactly the same
// algorithm. The reference is unit-tested against OpenSSL vectors; that
// verifies the algorithm, NOT any real GPU. Actual OpenCL loading and
// enumeration lives in gpu_opencl.h (dynamic loading, no hard link), and
// GPU mining stays off by default and is never claimed to work on a
// device that has not passed the on-device self-test.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace kn {

// --- device description -----------------------------------------------------
struct GpuDeviceInfo {
    std::string platformName;
    std::string platformVendor;
    std::string name;
    std::string vendor;
    std::string driverVersion;
    std::string openClVersion;
    uint64_t globalMemBytes = 0;   // 0 = unknown
    uint32_t computeUnits = 0;     // 0 = unknown
    uint32_t maxWorkGroupSize = 0; // 0 = unknown
    bool available = false;
    bool isGpu = false;
};

// Trim whitespace/control characters and cap length; device strings come
// from drivers and are not trusted blindly for display or storage.
inline std::string cleanDeviceString(std::string_view v) {
    std::string out;
    for (char c : v) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            continue;
        }
        out += c;
        if (out.size() >= 128) break;
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    // Collapse repeated spaces from replaced control characters.
    std::string collapsed;
    for (char c : out) {
        if (c == ' ' && !collapsed.empty() && collapsed.back() == ' ') continue;
        collapsed += c;
    }
    return collapsed;
}

inline GpuDeviceInfo sanitizedGpuDevice(GpuDeviceInfo d) {
    d.platformName = cleanDeviceString(d.platformName);
    d.platformVendor = cleanDeviceString(d.platformVendor);
    d.name = cleanDeviceString(d.name);
    d.vendor = cleanDeviceString(d.vendor);
    d.driverVersion = cleanDeviceString(d.driverVersion);
    d.openClVersion = cleanDeviceString(d.openClVersion);
    if (d.globalMemBytes > (uint64_t(1) << 40)) d.globalMemBytes = 0;  // >1 TiB: implausible
    if (d.computeUnits > 100000) d.computeUnits = 0;
    if (d.maxWorkGroupSize > 1048576) d.maxWorkGroupSize = 0;
    return d;
}

enum class GpuVendor { Unknown, Nvidia, Amd, Intel, Apple, Qualcomm, Arm };

inline GpuVendor classifyGpuVendor(std::string_view vendorAndName) {
    std::string v;
    for (char c : vendorAndName)
        v += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    auto has = [&](const char* needle) { return v.find(needle) != std::string::npos; };
    if (has("nvidia")) return GpuVendor::Nvidia;
    if (has("advanced micro devices") || has("amd") || has("radeon")) return GpuVendor::Amd;
    if (has("intel")) return GpuVendor::Intel;
    if (has("apple")) return GpuVendor::Apple;
    if (has("qualcomm") || has("adreno")) return GpuVendor::Qualcomm;
    if (has("arm") || has("mali")) return GpuVendor::Arm;
    return GpuVendor::Unknown;
}

inline const char* gpuVendorName(GpuVendor v) {
    switch (v) {
        case GpuVendor::Nvidia: return "NVIDIA";
        case GpuVendor::Amd: return "AMD";
        case GpuVendor::Intel: return "Intel";
        case GpuVendor::Apple: return "Apple";
        case GpuVendor::Qualcomm: return "Qualcomm";
        case GpuVendor::Arm: return "ARM";
        default: return "unbekannt";
    }
}

// A device is a mining candidate only if it really is a GPU, reports
// available and has a name. Anything else stays display-only.
inline bool gpuCandidate(const GpuDeviceInfo& d) {
    return d.isGpu && d.available && !d.name.empty();
}

// Pick the first candidate (enumeration order); -1 when there is none,
// which always means: CPU fallback.
inline int selectGpuDevice(const std::vector<GpuDeviceInfo>& devices) {
    for (size_t i = 0; i < devices.size(); ++i)
        if (gpuCandidate(devices[i])) return static_cast<int>(i);
    return -1;
}

// German one-line summary for the GUI. Unknown values are shown as
// unknown instead of being invented.
inline std::string gpuSummary(const GpuDeviceInfo& d) {
    const GpuDeviceInfo s = sanitizedGpuDevice(d);
    std::string out = s.name.empty() ? std::string("Unbekanntes Gerät") : s.name;
    out += " (";
    out += gpuVendorName(classifyGpuVendor(s.vendor + " " + s.name));
    out += ")";
    if (s.globalMemBytes > 0) {
        const double gib = static_cast<double>(s.globalMemBytes) / 1073741824.0;
        char buf[32];
        std::snprintf(buf, sizeof(buf), ", %.1f GiB", gib);
        out += buf;
    } else {
        out += ", Speicher unbekannt";
    }
    out += s.computeUnits > 0 ? ", " + std::to_string(s.computeUnits) + " Compute Units"
                              : ", Compute Units unbekannt";
    if (!s.openClVersion.empty()) out += ", " + s.openClVersion;
    if (!s.available) out += ", nicht verfügbar";
    return out;
}

// --- GPU safety decision ----------------------------------------------------
// GPU mining is opt-in (default off) and fail-closed: without a passed
// on-device self-test, without a fresh plausible temperature below the
// limit, or with an invalid load limit, the GPU must not run and the CPU
// path remains the fallback. The load percent only throttles batches;
// it never overrides the temperature decision.
enum class GpuDecision {
    Allowed,
    Disabled,          // user did not enable GPU mining
    NoDevice,          // no candidate device
    SelfTestMissing,   // kernel not verified on this device/session
    TemperatureUnknown,// no fresh/plausible sensor value
    OverLimit
};

inline GpuDecision gpuDecision(bool userEnabled, bool hasCandidate,
                               bool selfTestPassed, double tempC,
                               double limitC, bool tempFresh) {
    if (!userEnabled) return GpuDecision::Disabled;
    if (!hasCandidate) return GpuDecision::NoDevice;
    if (!selfTestPassed) return GpuDecision::SelfTestMissing;
    if (!tempFresh || !std::isfinite(tempC) || !std::isfinite(limitC) ||
        tempC < 0 || tempC > 120 || limitC < 40 || limitC > 110)
        return GpuDecision::TemperatureUnknown;
    if (tempC >= limitC) return GpuDecision::OverLimit;
    return GpuDecision::Allowed;
}

inline const char* gpuDecisionText(GpuDecision d) {
    switch (d) {
        case GpuDecision::Allowed: return "GPU darf laufen";
        case GpuDecision::Disabled: return "GPU-Mining ist aus (Standard)";
        case GpuDecision::NoDevice: return "keine geeignete GPU erkannt, CPU-Fallback";
        case GpuDecision::SelfTestMissing:
            return "GPU-Selbsttest auf diesem Gerät noch nicht bestanden, CPU-Fallback";
        case GpuDecision::TemperatureUnknown:
            return "kein frischer GPU-Temperaturwert, GPU bleibt aus (fail-closed)";
        case GpuDecision::OverLimit: return "GPU-Temperaturgrenze erreicht, GPU gestoppt";
    }
    return "unbekannt";
}

// Effective batch duty for the GPU worker: user load limit, reduced near
// the temperature limit like the CPU path. 0 whenever not allowed.
inline int gpuDutyPercent(GpuDecision decision, double tempC, double limitC,
                          int loadLimitPercent) {
    if (decision != GpuDecision::Allowed) return 0;
    const int base = std::clamp(loadLimitPercent, 10, 100);
    const double headroom = limitC - tempC;
    if (headroom <= 3.0) return std::min(base, 25);
    if (headroom <= 6.0) return std::min(base, 50);
    if (headroom <= 10.0) return std::min(base, 75);
    return base;
}

// Same submit guards as the CPU path, plus the GPU decision: a GPU
// share may only be submitted when GPU mining is explicitly enabled,
// the on-device self-test passed and a fresh temperature is below the
// limit (all inside GpuDecision::Allowed), the session is authorized,
// the socket is connected, the job is still current and the pending
// submit cap is not reached. Anything else: share is stale, not sent.
inline bool gpuSubmitAllowed(GpuDecision decision, bool sessionAuthorized,
                             bool connected, bool jobCurrent,
                             int pendingSubmits, int maxPendingSubmits) {
    return decision == GpuDecision::Allowed && sessionAuthorized &&
           connected && jobCurrent && pendingSubmits >= 0 &&
           maxPendingSubmits > 0 && pendingSubmits < maxPendingSubmits;
}

// --- SHA-256d host reference (same algorithm as the OpenCL kernel) ----------
namespace detail {
inline uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

inline void sha256Compress(uint32_t state[8], const unsigned char block[64]) {
    static constexpr uint32_t k[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t(block[4 * i]) << 24) | (uint32_t(block[4 * i + 1]) << 16) |
               (uint32_t(block[4 * i + 2]) << 8) | uint32_t(block[4 * i + 3]);
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t t1 = h + s1 + ch + k[i] + w[i];
        const uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

inline std::array<unsigned char, 32> sha256Reference(const unsigned char* data,
                                                     size_t size) {
    uint32_t state[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                         0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    size_t offset = 0;
    while (offset + 64 <= size) {
        sha256Compress(state, data + offset);
        offset += 64;
    }
    unsigned char tail[128] = {};
    const size_t rest = size - offset;
    if (rest > 0) std::memcpy(tail, data + offset, rest);
    tail[rest] = 0x80;
    const size_t tailLen = rest < 56 ? 64 : 128;
    const uint64_t bits = static_cast<uint64_t>(size) * 8;
    for (int i = 0; i < 8; ++i)
        tail[tailLen - 1 - static_cast<size_t>(i)] =
            static_cast<unsigned char>(bits >> (8 * i));
    sha256Compress(state, tail);
    if (tailLen == 128) sha256Compress(state, tail + 64);
    std::array<unsigned char, 32> out{};
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j)
            out[static_cast<size_t>(4 * i + j)] =
                static_cast<unsigned char>(state[i] >> (24 - 8 * j));
    return out;
}
}  // namespace detail

// SHA-256d of the 80-byte header (76-byte prefix + little-endian nonce),
// exactly what the OpenCL kernel computes per work item.
inline std::array<unsigned char, 32> gpuReferenceSha256d(
    const unsigned char headerPrefix[76], uint32_t nonce) {
    unsigned char header[80];
    std::memcpy(header, headerPrefix, 76);
    for (int i = 0; i < 4; ++i)
        header[76 + i] = static_cast<unsigned char>(nonce >> (8 * i));
    const auto first = detail::sha256Reference(header, 80);
    return detail::sha256Reference(first.data(), first.size());
}

// Same target comparison as core.cpp scan(): digest (big-endian bytes)
// must be <= target given in little-endian byte order.
inline bool gpuDigestMeetsTarget(const unsigned char digest[32],
                                 const unsigned char targetLe[32]) {
    for (int j = 0; j < 32; ++j) {
        const unsigned char targetByte = targetLe[31 - j];
        if (digest[j] != targetByte) return digest[j] < targetByte;
    }
    return true;  // equal counts as meeting the target
}

// Host-side scan with kernel semantics; used by tests and as the
// reference for the on-device self-test vector.
inline std::vector<uint32_t> gpuReferenceScan(const unsigned char headerPrefix[76],
                                              const unsigned char targetLe[32],
                                              uint32_t start, uint32_t count) {
    std::vector<uint32_t> found;
    const uint64_t available = uint64_t(0xffffffffu) - start + 1;
    const uint64_t n = std::min<uint64_t>(count, available);
    for (uint64_t i = 0; i < n; ++i) {
        const uint32_t nonce = start + static_cast<uint32_t>(i);
        const auto digest = gpuReferenceSha256d(headerPrefix, nonce);
        if (gpuDigestMeetsTarget(digest.data(), targetLe)) found.push_back(nonce);
    }
    return found;
}

// --- OpenCL kernel source ---------------------------------------------------
// One work item per nonce. Mirrors gpuReferenceSha256d/gpuDigestMeetsTarget.
// This source has only been verified through the host reference above and
// (when a device is present) the runtime self-test in gpu_opencl.h; it is
// not claimed to run on any specific GPU until that self-test passes there.
inline const char* openClSha256dKernelSource() {
    return R"CLC(
typedef unsigned int uint32_t;
__constant uint32_t K256[64] = {
 0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
 0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
 0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
 0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
 0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
 0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
 0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
 0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
static uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }
static void sha256_compress(uint32_t state[8], const unsigned char block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = ((uint32_t)block[4*i] << 24) | ((uint32_t)block[4*i+1] << 16) |
               ((uint32_t)block[4*i+2] << 8) | (uint32_t)block[4*i+3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i-15],7) ^ rotr32(w[i-15],18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2],17) ^ rotr32(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=state[0],b=state[1],c=state[2],d=state[3];
    uint32_t e=state[4],f=state[5],g=state[6],h=state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = rotr32(e,6) ^ rotr32(e,11) ^ rotr32(e,25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + K256[i] + w[i];
        uint32_t s0 = rotr32(a,2) ^ rotr32(a,13) ^ rotr32(a,22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d;
    state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
}
static void sha256_once(const unsigned char* data, uint32_t size,
                        unsigned char out[32]) {
    uint32_t state[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                         0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    uint32_t offset = 0;
    while (offset + 64u <= size) { sha256_compress(state, data + offset); offset += 64u; }
    unsigned char tail[128];
    for (int i = 0; i < 128; ++i) tail[i] = 0;
    uint32_t rest = size - offset;
    for (uint32_t i = 0; i < rest; ++i) tail[i] = data[offset + i];
    tail[rest] = 0x80;
    uint32_t tailLen = rest < 56u ? 64u : 128u;
    uint32_t bits = size * 8u;
    tail[tailLen-1] = (unsigned char)bits;
    tail[tailLen-2] = (unsigned char)(bits >> 8);
    tail[tailLen-3] = (unsigned char)(bits >> 16);
    tail[tailLen-4] = (unsigned char)(bits >> 24);
    sha256_compress(state, tail);
    if (tailLen == 128u) sha256_compress(state, tail + 64);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j)
            out[4*i+j] = (unsigned char)(state[i] >> (24 - 8*j));
}
__kernel void kn_sha256d_scan(__global const unsigned char* headerPrefix,
                              __global const unsigned char* targetLe,
                              uint32_t startNonce, uint32_t count,
                              __global uint32_t* outNonces,
                              uint32_t capacity,
                              __global uint32_t* foundCount) {
    uint32_t idx = (uint32_t)get_global_id(0);
    if (idx >= count) return;
    uint32_t nonce = startNonce + idx;
    unsigned char header[80];
    for (int i = 0; i < 76; ++i) header[i] = headerPrefix[i];
    for (int i = 0; i < 4; ++i) header[76+i] = (unsigned char)(nonce >> (8*i));
    unsigned char first[32];
    unsigned char digest[32];
    sha256_once(header, 80u, first);
    sha256_once(first, 32u, digest);
    int meets = 1;
    for (int j = 0; j < 32; ++j) {
        unsigned char targetByte = targetLe[31 - j];
        if (digest[j] != targetByte) { meets = digest[j] < targetByte; break; }
    }
    if (meets) {
        uint32_t slot = atomic_add(foundCount, 1u);
        if (slot < capacity) outNonces[slot] = nonce;
    }
}
)CLC";
}

}  // namespace kn
