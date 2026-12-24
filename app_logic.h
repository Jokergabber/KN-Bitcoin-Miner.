#pragma once
// Pure, Qt-free application logic: settings (de)serialisation with
// validation, reconnect backoff, thermal-guard decision and mining
// statistics. Unit-tested in test_app_logic.cpp without a GUI.
// The pool password is deliberately NOT part of Settings: it is never
// written to disk by this code.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace kn {

// --- settings ---------------------------------------------------------------
// Ranges mirror the GUI controls; anything outside falls back to the
// default for that field instead of being trusted blindly.
struct Settings {
    std::string host;
    int port = 3333;
    std::string worker;
    int threads = 1;
    int profile = 3;          // 0 Energiesparen, 1 Ausgewogen, 2 Leistung, 3 Manuell
    bool tls = false;
    bool reconnect = true;
    int tempLimitC = 80;
    double watts = 35.0;
    double priceEurPerKwh = 0.35;
};

inline Settings sanitized(Settings s, int maxThreads) {
    const Settings d;
    if (s.host.size() > 255) s.host = d.host;
    if (s.worker.size() > 255) s.worker = d.worker;
    if (s.port < 1 || s.port > 65535) s.port = d.port;
    const int cap = std::max(1, maxThreads);
    if (s.threads < 1 || s.threads > cap) s.threads = std::min(d.threads, cap);
    if (s.profile < 0 || s.profile > 3) s.profile = d.profile;
    if (s.tempLimitC < 60 || s.tempLimitC > 90) s.tempLimitC = d.tempLimitC;
    if (!std::isfinite(s.watts) || s.watts < 0 || s.watts > 1000) s.watts = d.watts;
    if (!std::isfinite(s.priceEurPerKwh) || s.priceEurPerKwh < 0 ||
        s.priceEurPerKwh > 5)
        s.priceEurPerKwh = d.priceEurPerKwh;
    return s;
}

namespace detail {
// Percent-escape the few characters that would break key=value lines.
inline std::string escape(std::string_view v) {
    std::string out;
    for (char c : v) {
        if (c == '%') out += "%25";
        else if (c == '\n') out += "%0A";
        else if (c == '\r') out += "%0D";
        else if (c == '=') out += "%3D";
        else out += c;
    }
    return out;
}
inline bool unescape(std::string_view v, std::string& out) {
    out.clear();
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] != '%') { out += v[i]; continue; }
        if (i + 2 >= v.size()) return false;
        const std::string code(v.substr(i + 1, 2));
        if (code == "25") out += '%';
        else if (code == "0A") out += '\n';
        else if (code == "0D") out += '\r';
        else if (code == "3D") out += '=';
        else return false;
        i += 2;
    }
    return true;
}
inline bool parseInt(std::string_view v, int& out) {
    if (v.empty() || v.size() > 10) return false;
    long long n = 0;
    for (char c : v) {
        if (c < '0' || c > '9') return false;
        n = n * 10 + (c - '0');
        if (n > 1000000000LL) return false;
    }
    out = static_cast<int>(n);
    return true;
}
inline bool parseDouble(std::string_view v, double& out) {
    if (v.empty() || v.size() > 32) return false;
    try {
        size_t used = 0;
        const double d = std::stod(std::string(v), &used);
        if (used != v.size() || !std::isfinite(d)) return false;
        out = d;
        return true;
    } catch (...) {
        return false;
    }
}
}  // namespace detail

inline std::string serializeSettings(const Settings& s) {
    std::string out = "# KN Bitcoin Miner Einstellungen (Passwort wird nicht gespeichert)\n";
    out += "host=" + detail::escape(s.host) + "\n";
    out += "port=" + std::to_string(s.port) + "\n";
    out += "worker=" + detail::escape(s.worker) + "\n";
    out += "threads=" + std::to_string(s.threads) + "\n";
    out += "profile=" + std::to_string(s.profile) + "\n";
    out += std::string("tls=") + (s.tls ? "1" : "0") + "\n";
    out += std::string("reconnect=") + (s.reconnect ? "1" : "0") + "\n";
    out += "tempLimitC=" + std::to_string(s.tempLimitC) + "\n";
    out += "watts=" + std::to_string(s.watts) + "\n";
    out += "priceEurPerKwh=" + std::to_string(s.priceEurPerKwh) + "\n";
    return out;
}

// Unknown keys and malformed lines are ignored; missing keys keep defaults
// (so a missing/empty file simply yields defaults). Result is sanitized.
inline Settings parseSettings(std::string_view text, int maxThreads) {
    Settings s;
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
        int iv = 0;
        double dv = 0;
        std::string sv;
        if (key == "host" && detail::unescape(value, sv)) s.host = sv;
        else if (key == "worker" && detail::unescape(value, sv)) s.worker = sv;
        else if (key == "port" && detail::parseInt(value, iv)) s.port = iv;
        else if (key == "threads" && detail::parseInt(value, iv)) s.threads = iv;
        else if (key == "profile" && detail::parseInt(value, iv)) s.profile = iv;
        else if (key == "tempLimitC" && detail::parseInt(value, iv)) s.tempLimitC = iv;
        else if (key == "tls" && (value == "0" || value == "1")) s.tls = value == "1";
        else if (key == "reconnect" && (value == "0" || value == "1"))
            s.reconnect = value == "1";
        else if (key == "watts" && detail::parseDouble(value, dv)) s.watts = dv;
        else if (key == "priceEurPerKwh" && detail::parseDouble(value, dv))
            s.priceEurPerKwh = dv;
        // A password key in a foreign file is ignored on purpose.
    }
    return sanitized(s, maxThreads);
}

// --- reconnect backoff ------------------------------------------------------
// 1s, 2s, 4s, ... capped at 64s. Negative attempts clamp to the first step.
inline int reconnectDelayMs(int attempt) {
    const int a = std::clamp(attempt, 0, 6);
    return 1000 * (1 << a);
}

// --- thermal guard ----------------------------------------------------------
// Fail-closed: only a fresh, plausible reading below the limit is safe.
enum class ThermalDecision { Safe, Stale, Invalid, OverLimit };

inline ThermalDecision thermalDecision(double tempC, double limitC,
                                       int64_t sampleAgeMs, int64_t maxAgeMs) {
    if (!std::isfinite(tempC) || tempC < 0 || tempC > 120 ||
        !std::isfinite(limitC))
        return ThermalDecision::Invalid;
    if (sampleAgeMs < 0 || maxAgeMs < 0 || sampleAgeMs > maxAgeMs)
        return ThermalDecision::Stale;
    if (tempC >= limitC) return ThermalDecision::OverLimit;
    return ThermalDecision::Safe;
}

// --- statistics -------------------------------------------------------------
struct MiningStats {
    uint64_t accepted = 0;
    uint64_t rejected = 0;
    uint64_t stale = 0;
    uint64_t totalHashes = 0;

    void reset() { *this = MiningStats{}; }
    double averageMhPerSec(double elapsedSec) const {
        if (!std::isfinite(elapsedSec) || elapsedSec <= 0) return 0.0;
        return static_cast<double>(totalHashes) / elapsedSec / 1e6;
    }
    // Share of submitted (accepted+rejected) shares that were accepted.
    double acceptRate() const {
        const uint64_t submitted = accepted + rejected;
        if (submitted == 0) return 0.0;
        return static_cast<double>(accepted) / static_cast<double>(submitted);
    }
};

}  // namespace kn
