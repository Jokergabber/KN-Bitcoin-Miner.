#pragma once
// Pure, Qt-free statistics/finance logic (Etappe 7, v0.9): hashrate
// history ring buffer, honest electricity-cost and theoretical-yield
// estimates, persistent lifetime statistics and CSV/JSON export.
// Estimates are labelled as estimates everywhere they surface; nothing
// here promises earnings or payouts, and unknown inputs yield "no
// estimate" instead of invented numbers.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kn {

// --- hashrate history -------------------------------------------------------
// Fixed-size ring buffer of (timestamp seconds, MH/s) samples for the
// dashboard graph. Invalid samples are dropped, never stored.
class HashrateHistory {
public:
    explicit HashrateHistory(size_t capacity = 120)
        : capacity_(std::clamp<size_t>(capacity, 2, 100000)) {}

    size_t capacity() const { return capacity_; }
    size_t size() const { return samples_.size(); }
    bool empty() const { return samples_.empty(); }
    void clear() { samples_.clear(); }

    bool push(double timestampSec, double mhPerSec) {
        if (!std::isfinite(timestampSec) || !std::isfinite(mhPerSec) ||
            mhPerSec < 0)
            return false;
        if (!samples_.empty() && timestampSec < samples_.back().first)
            return false;  // time must not run backwards
        samples_.emplace_back(timestampSec, mhPerSec);
        if (samples_.size() > capacity_)
            samples_.erase(samples_.begin(),
                           samples_.begin() +
                               static_cast<long>(samples_.size() - capacity_));
        return true;
    }

    // Samples oldest -> newest.
    const std::vector<std::pair<double, double>>& samples() const {
        return samples_;
    }
    std::vector<double> values() const {
        std::vector<double> out;
        out.reserve(samples_.size());
        for (const auto& s : samples_) out.push_back(s.second);
        return out;
    }
    double latest() const { return samples_.empty() ? 0.0 : samples_.back().second; }
    double maxValue() const {
        double m = 0.0;
        for (const auto& s : samples_) m = std::max(m, s.second);
        return m;
    }
    double minValue() const {
        if (samples_.empty()) return 0.0;
        double m = samples_.front().second;
        for (const auto& s : samples_) m = std::min(m, s.second);
        return m;
    }
    double average() const {
        if (samples_.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& s : samples_) sum += s.second;
        return sum / static_cast<double>(samples_.size());
    }
    // Seconds covered by the stored samples (0 with fewer than 2).
    double spanSeconds() const {
        if (samples_.size() < 2) return 0.0;
        return samples_.back().first - samples_.front().first;
    }

private:
    size_t capacity_;
    std::vector<std::pair<double, double>> samples_;
};

// --- electricity cost -------------------------------------------------------
// Plain arithmetic from user-entered watts and price. Returns -1 for
// invalid inputs so the GUI can show "unbekannt" instead of a fake 0.
inline double electricityCostEur(double watts, double priceEurPerKwh,
                                 double hours) {
    if (!std::isfinite(watts) || !std::isfinite(priceEurPerKwh) ||
        !std::isfinite(hours) || watts < 0 || watts > 100000 ||
        priceEurPerKwh < 0 || priceEurPerKwh > 100 || hours < 0)
        return -1.0;
    return watts / 1000.0 * hours * priceEurPerKwh;
}
inline double electricityCostPerDayEur(double watts, double priceEurPerKwh) {
    return electricityCostEur(watts, priceEurPerKwh, 24.0);
}
// Average month = 365.25/12 days, stated as such in the GUI.
inline double electricityCostPerMonthEur(double watts, double priceEurPerKwh) {
    return electricityCostEur(watts, priceEurPerKwh, 24.0 * 365.25 / 12.0);
}

// --- theoretical yield estimate ---------------------------------------------
// Expected BTC per day from hashrate, network difficulty and block
// reward: E[blocks/day] = H * 86400 / (difficulty * 2^32). This is a
// statistical expectation over a long time, before pool fees, luck,
// stale shares and price changes. It is NOT a promise; with unknown
// difficulty/reward/hashrate there is no estimate at all (valid=false).
struct YieldEstimate {
    bool valid = false;
    double btcPerDay = 0.0;
    double btcPerMonth = 0.0;      // 365.25/12 days
    double eurPerDayGross = -1.0;  // -1 = BTC price unknown
    double eurPerDayNet = -1.0;    // gross minus electricity, -1 = unknown
};

inline YieldEstimate theoreticalYield(double mhPerSec, double difficulty,
                                      double blockRewardBtc,
                                      double btcPriceEur,
                                      double electricityEurPerDay) {
    YieldEstimate out;
    if (!std::isfinite(mhPerSec) || !std::isfinite(difficulty) ||
        !std::isfinite(blockRewardBtc) || mhPerSec <= 0 || difficulty <= 0 ||
        blockRewardBtc <= 0 || blockRewardBtc > 50)
        return out;
    const double hashesPerSec = mhPerSec * 1e6;
    const double expectedHashesPerBlock = difficulty * 4294967296.0;  // 2^32
    out.btcPerDay = hashesPerSec * 86400.0 / expectedHashesPerBlock * blockRewardBtc;
    out.btcPerMonth = out.btcPerDay * 365.25 / 12.0;
    out.valid = std::isfinite(out.btcPerDay);
    if (out.valid && std::isfinite(btcPriceEur) && btcPriceEur > 0) {
        out.eurPerDayGross = out.btcPerDay * btcPriceEur;
        if (std::isfinite(electricityEurPerDay) && electricityEurPerDay >= 0)
            out.eurPerDayNet = out.eurPerDayGross - electricityEurPerDay;
    }
    return out;
}

// --- persistent lifetime statistics -----------------------------------------
// Accumulated across sessions and stored locally (no password, no pool
// credentials). Session deltas are added exactly once via a snapshot of
// what was already accumulated.
struct LifetimeStats {
    uint64_t accepted = 0;
    uint64_t rejected = 0;
    uint64_t stale = 0;
    uint64_t totalHashes = 0;
    uint64_t runtimeSec = 0;
    uint64_t sessions = 0;
    double benchmarkBestMhPerSec = 0.0;
    int benchmarkBestThreads = 0;
};

inline LifetimeStats sanitizedLifetime(LifetimeStats s) {
    if (!std::isfinite(s.benchmarkBestMhPerSec) ||
        s.benchmarkBestMhPerSec < 0 || s.benchmarkBestMhPerSec > 1e6)
        s.benchmarkBestMhPerSec = 0.0;
    if (s.benchmarkBestThreads < 0 || s.benchmarkBestThreads > 1024)
        s.benchmarkBestThreads = 0;
    return s;
}

// Add the not-yet-accumulated part of a running session. `already` is the
// snapshot from the previous call for this session and is updated in
// place, so calling this repeatedly (timer, stop, close) never double
// counts. Counters that went backwards (new session) are treated as a
// fresh session baseline by the caller resetting `already`.
struct SessionSnapshot {
    uint64_t accepted = 0;
    uint64_t rejected = 0;
    uint64_t stale = 0;
    uint64_t totalHashes = 0;
    uint64_t runtimeSec = 0;
};

inline void accumulateSession(LifetimeStats& life, uint64_t accepted,
                              uint64_t rejected, uint64_t stale,
                              uint64_t totalHashes, uint64_t runtimeSec,
                              SessionSnapshot& already) {
    auto addDelta = [](uint64_t& total, uint64_t now, uint64_t& seen) {
        if (now > seen) total += now - seen;
        seen = now;
    };
    addDelta(life.accepted, accepted, already.accepted);
    addDelta(life.rejected, rejected, already.rejected);
    addDelta(life.stale, stale, already.stale);
    addDelta(life.totalHashes, totalHashes, already.totalHashes);
    addDelta(life.runtimeSec, runtimeSec, already.runtimeSec);
}

inline bool recordBenchmarkBest(LifetimeStats& life, double mhPerSec,
                                int threads) {
    if (!std::isfinite(mhPerSec) || mhPerSec <= 0 || threads <= 0) return false;
    if (mhPerSec <= life.benchmarkBestMhPerSec) return false;
    life.benchmarkBestMhPerSec = mhPerSec;
    life.benchmarkBestThreads = threads;
    return true;
}

inline std::string serializeLifetimeStats(const LifetimeStats& raw) {
    const LifetimeStats s = sanitizedLifetime(raw);
    std::string out = "# KN Bitcoin Miner Statistik (keine Zugangsdaten)\n";
    out += "accepted=" + std::to_string(s.accepted) + "\n";
    out += "rejected=" + std::to_string(s.rejected) + "\n";
    out += "stale=" + std::to_string(s.stale) + "\n";
    out += "totalHashes=" + std::to_string(s.totalHashes) + "\n";
    out += "runtimeSec=" + std::to_string(s.runtimeSec) + "\n";
    out += "sessions=" + std::to_string(s.sessions) + "\n";
    out += "benchmarkBestMhPerSec=" + std::to_string(s.benchmarkBestMhPerSec) + "\n";
    out += "benchmarkBestThreads=" + std::to_string(s.benchmarkBestThreads) + "\n";
    return out;
}

namespace detail {
inline bool parseUint64(std::string_view v, uint64_t& out) {
    if (v.empty() || v.size() > 20) return false;
    uint64_t n = 0;
    for (char c : v) {
        if (c < '0' || c > '9') return false;
        const uint64_t next = n * 10 + static_cast<uint64_t>(c - '0');
        if (next < n) return false;  // overflow
        n = next;
    }
    out = n;
    return true;
}
}  // namespace detail

// Unknown/malformed lines are ignored; missing file content yields zeros.
inline LifetimeStats parseLifetimeStats(std::string_view text) {
    LifetimeStats s;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, eq);
        const std::string_view value = line.substr(eq + 1);
        uint64_t uv = 0;
        if (key == "accepted" && detail::parseUint64(value, uv)) s.accepted = uv;
        else if (key == "rejected" && detail::parseUint64(value, uv)) s.rejected = uv;
        else if (key == "stale" && detail::parseUint64(value, uv)) s.stale = uv;
        else if (key == "totalHashes" && detail::parseUint64(value, uv)) s.totalHashes = uv;
        else if (key == "runtimeSec" && detail::parseUint64(value, uv)) s.runtimeSec = uv;
        else if (key == "sessions" && detail::parseUint64(value, uv)) s.sessions = uv;
        else if (key == "benchmarkBestThreads" && detail::parseUint64(value, uv) &&
                 uv <= 1024)
            s.benchmarkBestThreads = static_cast<int>(uv);
        else if (key == "benchmarkBestMhPerSec") {
            try {
                size_t used = 0;
                const double d = std::stod(std::string(value), &used);
                if (used == value.size() && std::isfinite(d))
                    s.benchmarkBestMhPerSec = d;
            } catch (...) {
            }
        }
    }
    return sanitizedLifetime(s);
}

// --- export -----------------------------------------------------------------
inline std::string exportLifetimeCsv(const LifetimeStats& raw) {
    const LifetimeStats s = sanitizedLifetime(raw);
    std::string out = "kennzahl,wert\n";
    out += "akzeptierte_shares," + std::to_string(s.accepted) + "\n";
    out += "abgelehnte_shares," + std::to_string(s.rejected) + "\n";
    out += "veraltete_shares," + std::to_string(s.stale) + "\n";
    out += "hashes_gesamt," + std::to_string(s.totalHashes) + "\n";
    out += "laufzeit_sekunden," + std::to_string(s.runtimeSec) + "\n";
    out += "sitzungen," + std::to_string(s.sessions) + "\n";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6f", s.benchmarkBestMhPerSec);
    out += std::string("benchmark_best_mh_pro_sekunde,") + buf + "\n";
    out += "benchmark_best_threads," + std::to_string(s.benchmarkBestThreads) + "\n";
    return out;
}

inline std::string exportLifetimeJson(const LifetimeStats& raw) {
    const LifetimeStats s = sanitizedLifetime(raw);
    char bench[64];
    std::snprintf(bench, sizeof(bench), "%.6f", s.benchmarkBestMhPerSec);
    std::string out = "{\n";
    out += "  \"akzeptierteShares\": " + std::to_string(s.accepted) + ",\n";
    out += "  \"abgelehnteShares\": " + std::to_string(s.rejected) + ",\n";
    out += "  \"veralteteShares\": " + std::to_string(s.stale) + ",\n";
    out += "  \"hashesGesamt\": " + std::to_string(s.totalHashes) + ",\n";
    out += "  \"laufzeitSekunden\": " + std::to_string(s.runtimeSec) + ",\n";
    out += "  \"sitzungen\": " + std::to_string(s.sessions) + ",\n";
    out += std::string("  \"benchmarkBestMhProSekunde\": ") + bench + ",\n";
    out += "  \"benchmarkBestThreads\": " + std::to_string(s.benchmarkBestThreads) + "\n";
    out += "}\n";
    return out;
}

}  // namespace kn
