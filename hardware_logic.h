#pragma once
// Pure, Qt-free hardware/benchmark/profile logic (Etappe 6, v0.9 start).
// Detection itself lives in cpu_detect.h; everything here is testable
// without touching the machine. No benchmark numbers are invented here:
// results are only computed from measured hashes and elapsed time.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kn {

struct CpuFeatures {
    bool sse2 = false;
    bool ssse3 = false;
    bool sse41 = false;
    bool avx = false;
    bool avx2 = false;
    bool bmi2 = false;
    bool shaNi = false;
};

struct CpuInfo {
    std::string vendor;
    std::string model;
    int physicalCores = 0;   // 0 = unknown
    int logicalThreads = 0;  // 0 = unknown
    CpuFeatures features;
};

// Parse Linux /proc/cpuinfo text. Pure function so it can be unit-tested
// with fixed samples. Physical cores are counted as distinct
// (physical id, core id) pairs when present; otherwise left unknown (0)
// instead of guessing.
inline CpuInfo parseCpuInfo(std::string_view text) {
    CpuInfo info;
    std::set<std::pair<std::string, std::string>> cores;
    std::string physId, coreId;
    int processors = 0;
    auto flushCore = [&]() {
        if (!physId.empty() && !coreId.empty()) cores.emplace(physId, coreId);
        physId.clear();
        coreId.clear();
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        if (line.empty()) { flushCore(); continue; }
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view key = line.substr(0, colon);
        std::string_view value = line.substr(colon + 1);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t'))
            key.remove_suffix(1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            value.remove_prefix(1);
        if (key == "processor") ++processors;
        else if (key == "vendor_id" && info.vendor.empty())
            info.vendor = std::string(value);
        else if (key == "model name" && info.model.empty())
            info.model = std::string(value);
        else if (key == "physical id") physId = std::string(value);
        else if (key == "core id") coreId = std::string(value);
        else if (key == "flags" && !info.features.shaNi) {
            // Token match, not substring: "avx2" must not imply "avx" etc.
            size_t p = 0;
            while (p < value.size()) {
                size_t sp = value.find(' ', p);
                if (sp == std::string_view::npos) sp = value.size();
                const std::string_view tok = value.substr(p, sp - p);
                if (tok == "sse2") info.features.sse2 = true;
                else if (tok == "ssse3") info.features.ssse3 = true;
                else if (tok == "sse4_1") info.features.sse41 = true;
                else if (tok == "avx") info.features.avx = true;
                else if (tok == "avx2") info.features.avx2 = true;
                else if (tok == "bmi2") info.features.bmi2 = true;
                else if (tok == "sha_ni") info.features.shaNi = true;
                p = sp + 1;
            }
        }
    }
    flushCore();
    info.logicalThreads = processors;
    info.physicalCores = static_cast<int>(cores.size());
    return info;
}

// Short German feature summary for the GUI, e.g. "SHA-NI, AVX2, SSE4.1".
inline std::string featureSummary(const CpuFeatures& f) {
    std::string out;
    auto add = [&](bool on, const char* name) {
        if (!on) return;
        if (!out.empty()) out += ", ";
        out += name;
    };
    add(f.shaNi, "SHA-NI");
    add(f.avx2, "AVX2");
    add(f.avx, "AVX");
    add(f.bmi2, "BMI2");
    add(f.sse41, "SSE4.1");
    add(f.ssse3, "SSSE3");
    add(f.sse2, "SSE2");
    return out.empty() ? std::string("keine erkannt") : out;
}

// --- performance profiles ---------------------------------------------------
// Profiles now control thread count AND a CPU duty limit (percent of time
// the worker threads may compute; the rest is sleep). Manual keeps the
// user's thread count and limit.
struct ProfilePlan {
    int threads = 1;
    int dutyPercent = 100;
};

inline ProfilePlan profilePlan(int profile, int logicalThreads,
                               int manualThreads, int manualDutyPercent) {
    const int logical = std::max(1, logicalThreads);
    const int duty = std::clamp(manualDutyPercent, 10, 100);
    switch (profile) {
        case 0:  // Energiesparen
            return {1, 50};
        case 1:  // Ausgewogen
            return {std::max(1, logical / 2), 75};
        case 2:  // Leistung
            return {logical, 100};
        default:  // Manuell (3) and anything unexpected
            return {std::clamp(manualThreads, 1, logical), duty};
    }
}

// Thermal throttling before the hard limit: reduce the duty cycle as the
// temperature approaches the limit. Unsafe readings (stale/invalid/over
// limit) yield 0; the GUI additionally stops mining fail-closed.
inline int throttledDutyPercent(double tempC, double limitC, bool fresh,
                                int baseDutyPercent) {
    const int base = std::clamp(baseDutyPercent, 0, 100);
    if (!fresh || !std::isfinite(tempC) || !std::isfinite(limitC) ||
        tempC < 0 || tempC > 120 || tempC >= limitC)
        return 0;
    const double headroom = limitC - tempC;
    if (headroom <= 3.0) return std::min(base, 25);
    if (headroom <= 6.0) return std::min(base, 50);
    if (headroom <= 10.0) return std::min(base, 75);
    return base;
}

// --- benchmark --------------------------------------------------------------
// A local SHA-256d benchmark (no pool, no mining). The result is computed
// only from measured hashes and elapsed wall time.
struct BenchmarkResult {
    int threads = 0;
    uint64_t hashes = 0;
    double seconds = 0.0;
    double mhPerSec() const {
        if (!std::isfinite(seconds) || seconds <= 0) return 0.0;
        return static_cast<double>(hashes) / seconds / 1e6;
    }
    bool valid() const { return threads > 0 && hashes > 0 && seconds > 0; }
};

// Pick the fastest valid result (for the thread comparison summary).
inline const BenchmarkResult* bestBenchmark(
    const std::vector<BenchmarkResult>& results) {
    const BenchmarkResult* best = nullptr;
    for (const auto& r : results) {
        if (!r.valid()) continue;
        if (!best || r.mhPerSec() > best->mhPerSec()) best = &r;
    }
    return best;
}

// Scaling efficiency of a multi-thread result vs. the single-thread one
// (1.0 = perfect). Returns 0 when not computable.
inline double scalingEfficiency(const BenchmarkResult& single,
                                const BenchmarkResult& multi) {
    if (!single.valid() || !multi.valid() || multi.threads <= 1 ||
        single.mhPerSec() <= 0)
        return 0.0;
    return multi.mhPerSec() / (single.mhPerSec() * multi.threads);
}

// --- share ETA (Etappe 13) --------------------------------------------------
// Expected hashes for one share at pool difficulty d is d * 2^32 (the
// difficulty-1 target). This is a statistical mean, not a promise: a
// share can come much earlier or much later (Poisson process).
inline double expectedShareSeconds(double difficulty, double mhPerSec) {
    if (!std::isfinite(difficulty) || !std::isfinite(mhPerSec) ||
        difficulty <= 0 || mhPerSec <= 0)
        return -1.0;
    return difficulty * 4294967296.0 / (mhPerSec * 1e6);
}

// German, honest duration text for the expected time to one share.
inline std::string formatShareEta(double difficulty, double mhPerSec) {
    const double sec = expectedShareSeconds(difficulty, mhPerSec);
    if (sec < 0) return "unbekannt (Hashrate/Difficulty fehlt)";
    char buf[96];
    if (sec < 120)
        std::snprintf(buf, sizeof(buf), "ca. %.0f Sekunden", sec);
    else if (sec < 7200)
        std::snprintf(buf, sizeof(buf), "ca. %.1f Minuten", sec / 60.0);
    else if (sec < 172800)
        std::snprintf(buf, sizeof(buf), "ca. %.1f Stunden", sec / 3600.0);
    else if (sec < 7776000)
        std::snprintf(buf, sizeof(buf), "ca. %.1f Tage", sec / 86400.0);
    else if (sec < 3155760000.0)
        std::snprintf(buf, sizeof(buf), "ca. %.1f Jahre", sec / 31557600.0);
    else
        std::snprintf(buf, sizeof(buf), "ca. %.0f Jahre", sec / 31557600.0);
    return buf;
}

// True when a share is statistically unrealistic on a human timescale
// (expected wait over a week): the GUI then warns and points at the
// pool's vardiff / low-difficulty port instead of letting the user wait
// silently. The pool itself is never guessed here.
inline bool shareEtaUnrealistic(double difficulty, double mhPerSec) {
    const double sec = expectedShareSeconds(difficulty, mhPerSec);
    return sec > 7.0 * 86400.0;
}

// Why is the effective CPU duty what it is? Pure explanation for the
// dashboard so a scrolled/manual limit is visible instead of looking
// like a hashrate bug. profile: 0 Energiesparen, 1 Ausgewogen,
// 2 Leistung, 3 Manuell.
inline std::string dutyExplanation(int profile, int baseDutyPercent,
                                   int effectiveDutyPercent) {
    const char* name = profile == 0   ? "Energiesparen"
                       : profile == 1 ? "Ausgewogen"
                       : profile == 2 ? "Leistung"
                                      : "Manuell";
    std::string out = "Profil ";
    out += name;
    out += ", Basis-Limit " + std::to_string(baseDutyPercent) + " %";
    if (effectiveDutyPercent < baseDutyPercent)
        out += ", durch Temperatur-Drosselung effektiv " +
               std::to_string(effectiveDutyPercent) + " %";
    else
        out += ", effektiv " + std::to_string(effectiveDutyPercent) + " %";
    return out;
}

// Expected mining hashrate from a saved benchmark, scaled by thread
// count and duty. 0 when no usable benchmark exists (nothing invented).
inline double expectedMhPerSec(double benchmarkMhPerSec, int benchmarkThreads,
                               int activeThreads, int dutyPercent) {
    if (!std::isfinite(benchmarkMhPerSec) || benchmarkMhPerSec <= 0 ||
        benchmarkThreads <= 0 || activeThreads <= 0 || dutyPercent <= 0)
        return 0.0;
    return benchmarkMhPerSec * double(activeThreads) /
           double(benchmarkThreads) * double(std::min(dutyPercent, 100)) /
           100.0;
}

}  // namespace kn
