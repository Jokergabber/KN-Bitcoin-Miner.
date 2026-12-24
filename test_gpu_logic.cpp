// Unit tests for gpu_logic.h / gpu_opencl.h (Etappe 7).
// Explicit CHECKs (not assert) so they also run in NDEBUG release builds.
// The host reference is verified against OpenSSL and core.cpp scan();
// enumeration must degrade gracefully without OpenCL/GPU. No real GPU
// result is claimed here.
#include "app_logic.h"
#include "gpu_logic.h"
#include "gpu_opencl.h"
#include "mining_logic.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" uint32_t scan(const unsigned char*, const unsigned char*, uint32_t,
                         uint32_t, uint32_t*, uint32_t);

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    // --- device string cleanup / classification ---------------------------
    CHECK(kn::cleanDeviceString("  GeForce\tRTX\n4070  ") == "GeForce RTX 4070");
    CHECK(kn::cleanDeviceString("").empty());
    CHECK(kn::classifyGpuVendor("NVIDIA Corporation") == kn::GpuVendor::Nvidia);
    CHECK(kn::classifyGpuVendor("Advanced Micro Devices, Inc.") == kn::GpuVendor::Amd);
    CHECK(kn::classifyGpuVendor("Intel(R) Corporation") == kn::GpuVendor::Intel);
    CHECK(kn::classifyGpuVendor("Something Else") == kn::GpuVendor::Unknown);

    kn::GpuDeviceInfo gpu;
    gpu.name = "Test GPU";
    gpu.vendor = "NVIDIA";
    gpu.globalMemBytes = uint64_t(8) << 30;
    gpu.computeUnits = 46;
    gpu.available = true;
    gpu.isGpu = true;
    CHECK(kn::gpuCandidate(gpu));
    CHECK(kn::gpuSummary(gpu).find("8.0 GiB") != std::string::npos);
    CHECK(kn::gpuSummary(gpu).find("46 Compute Units") != std::string::npos);

    kn::GpuDeviceInfo cpuDev = gpu;
    cpuDev.isGpu = false;
    CHECK(!kn::gpuCandidate(cpuDev));
    kn::GpuDeviceInfo unavailable = gpu;
    unavailable.available = false;
    CHECK(!kn::gpuCandidate(unavailable));
    kn::GpuDeviceInfo implausible = gpu;
    implausible.globalMemBytes = uint64_t(1) << 50;
    implausible.computeUnits = 999999;
    kn::GpuDeviceInfo cleaned = kn::sanitizedGpuDevice(implausible);
    CHECK(cleaned.globalMemBytes == 0);   // unknown instead of invented
    CHECK(cleaned.computeUnits == 0);
    CHECK(kn::gpuSummary(cleaned).find("unbekannt") != std::string::npos);
    CHECK(kn::selectGpuDevice({cpuDev, unavailable}) == -1);
    CHECK(kn::selectGpuDevice({cpuDev, gpu}) == 1);
    CHECK(kn::selectGpuDevice({}) == -1);

    // --- GPU safety decision: default off, fail-closed ----------------------
    using kn::GpuDecision;
    CHECK(kn::gpuDecision(false, true, true, 60, 80, true) == GpuDecision::Disabled);
    CHECK(kn::gpuDecision(true, false, true, 60, 80, true) == GpuDecision::NoDevice);
    CHECK(kn::gpuDecision(true, true, false, 60, 80, true) ==
          GpuDecision::SelfTestMissing);
    CHECK(kn::gpuDecision(true, true, true, -1, 80, true) ==
          GpuDecision::TemperatureUnknown);
    CHECK(kn::gpuDecision(true, true, true, 60, 80, false) ==
          GpuDecision::TemperatureUnknown);  // stale sensor
    CHECK(kn::gpuDecision(true, true, true, NAN, 80, true) ==
          GpuDecision::TemperatureUnknown);
    CHECK(kn::gpuDecision(true, true, true, 80, 80, true) == GpuDecision::OverLimit);
    CHECK(kn::gpuDecision(true, true, true, 60, 80, true) == GpuDecision::Allowed);
    CHECK(kn::gpuDutyPercent(GpuDecision::Disabled, 60, 80, 100) == 0);
    CHECK(kn::gpuDutyPercent(GpuDecision::Allowed, 60, 80, 100) == 100);
    CHECK(kn::gpuDutyPercent(GpuDecision::Allowed, 71, 80, 100) == 75);
    CHECK(kn::gpuDutyPercent(GpuDecision::Allowed, 78, 80, 100) == 25);
    CHECK(kn::gpuDutyPercent(GpuDecision::Allowed, 60, 80, 5) == 10);  // clamped

    // --- host reference vs OpenSSL ------------------------------------------
    unsigned char header[76];
    for (int i = 0; i < 76; ++i) header[i] = static_cast<unsigned char>(i * 7 + 1);
    for (uint32_t nonce : {0u, 1u, 1000u, 0xdeadbeefu, 0xffffffffu}) {
        unsigned char full[80];
        std::memcpy(full, header, 76);
        for (int i = 0; i < 4; ++i)
            full[76 + i] = static_cast<unsigned char>(nonce >> (8 * i));
        const auto expected = kn::sha256d(full, 80);
        const auto got = kn::gpuReferenceSha256d(header, nonce);
        CHECK(got == expected);
    }
    // Genesis block header prefix/nonce is a well-known vector; the
    // reference must reproduce the known double-SHA256 (display order is
    // the byte-reversed digest).
    const auto genesisPrefix = kn::fromHex(
        "01000000"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "3ba3edfd7a7b12b27ac72c3e67768f617fc81bc3888a51323a9fb8aa4b1e5e4a"
        "29ab5f49"
        "ffff001d");
    CHECK(genesisPrefix.size() == 76);
    if (genesisPrefix.size() == 76) {
        const auto digest = kn::gpuReferenceSha256d(genesisPrefix.data(), 2083236893u);
        std::string display;
        for (int i = 31; i >= 0; --i) {
            char buf[3];
            std::snprintf(buf, sizeof(buf), "%02x", digest[static_cast<size_t>(i)]);
            display += buf;
        }
        CHECK(display ==
              "000000000019d6689c085ae165831e934ff763ae46a2a6c172b3f1b60a8ce26f");
    }

    // --- reference scan vs core.cpp scan() ----------------------------------
    unsigned char allTarget[32];
    std::memset(allTarget, 0xff, sizeof(allTarget));
    std::vector<uint32_t> reference =
        kn::gpuReferenceScan(header, allTarget, 1000, 64);
    CHECK(reference.size() == 64);
    CHECK(!reference.empty() && reference.front() == 1000 &&
          reference.back() == 1063);
    uint32_t out[64] = {};
    uint32_t found = scan(header, allTarget, 1000, 64, out, 64);
    CHECK(found == 64);
    for (uint32_t i = 0; i < found && i < 64; ++i) CHECK(out[i] == reference[i]);

    // Target exactly equal to one nonce's digest (little-endian) must
    // include that nonce in both implementations.
    const auto digest1005 = kn::gpuReferenceSha256d(header, 1005);
    unsigned char exactTarget[32];
    for (int i = 0; i < 32; ++i) exactTarget[i] = digest1005[31 - i];
    CHECK(kn::gpuDigestMeetsTarget(digest1005.data(), exactTarget));
    reference = kn::gpuReferenceScan(header, exactTarget, 1000, 64);
    bool contains1005 = false;
    for (uint32_t n : reference) contains1005 |= n == 1005;
    CHECK(contains1005);
    found = scan(header, exactTarget, 1000, 64, out, 64);
    CHECK(found == reference.size());
    // Zero target: no nonce in a small range (digest would have to be 0).
    unsigned char zeroTarget[32] = {};
    CHECK(kn::gpuReferenceScan(header, zeroTarget, 0, 128).empty());
    // Nonce range must not wrap past UINT32_MAX.
    CHECK(kn::gpuReferenceScan(header, allTarget, 0xfffffffeu, 100).size() == 2);

    // Kernel source sanity: entry point and atomic counter present.
    const std::string kernel = kn::openClSha256dKernelSource();
    CHECK(kernel.find("kn_sha256d_scan") != std::string::npos);
    CHECK(kernel.find("atomic_add") != std::string::npos);

    // --- dynamic enumeration degrades gracefully ----------------------------
    kn::OpenClRuntime runtime;
    kn::OpenClRuntime::Enumeration enumeration = runtime.enumerate();
    std::printf("OpenCL: Bibliothek %s, %zu GPU(s)%s%s\n",
                enumeration.libraryLoaded ? "geladen" : "nicht geladen",
                enumeration.devices.size(),
                enumeration.error.empty() ? "" : ", Hinweis: ",
                enumeration.error.c_str());
    for (const auto& d : enumeration.devices)
        std::printf("  GPU: %s\n", kn::gpuSummary(d).c_str());
    // Self-test without a device must fail cleanly, never crash.
    std::string detail;
    CHECK(!runtime.selfTest(-1, detail));
    CHECK(!detail.empty());

    // --- settings: GPU defaults off, roundtrip, fallbacks -------------------
    kn::Settings defaults;
    CHECK(!defaults.gpuEnabled);
    kn::Settings s;
    s.gpuEnabled = true;
    s.gpuTempLimitC = 75;
    s.gpuLoadPercent = 60;
    s.networkDifficulty = 1.0e14;
    s.blockRewardBtc = 3.125;
    s.btcPriceEur = 90000.0;
    kn::Settings back = kn::parseSettings(kn::serializeSettings(s), 8);
    CHECK(back.gpuEnabled);
    CHECK(back.gpuTempLimitC == 75);
    CHECK(back.gpuLoadPercent == 60);
    CHECK(std::fabs(back.networkDifficulty - 1.0e14) < 1.0);
    CHECK(std::fabs(back.blockRewardBtc - 3.125) < 1e-9);
    CHECK(std::fabs(back.btcPriceEur - 90000.0) < 1e-6);
    kn::Settings bad = kn::parseSettings(
        "gpuTempLimitC=5\ngpuLoadPercent=2\nnetworkDifficulty=-1\n"
        "blockRewardBtc=0\nbtcPriceEur=-5\n",
        8);
    CHECK(!bad.gpuEnabled);  // stays off unless explicitly enabled
    CHECK(bad.gpuTempLimitC == 80);
    CHECK(bad.gpuLoadPercent == 100);
    CHECK(bad.networkDifficulty == 0.0);
    CHECK(std::fabs(bad.blockRewardBtc - 3.125) < 1e-9);
    CHECK(bad.btcPriceEur == 0.0);

    if (failures == 0) std::printf("test_gpu_logic: alle Checks ok\n");
    return failures == 0 ? 0 : 1;
}
