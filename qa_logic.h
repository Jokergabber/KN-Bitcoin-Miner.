#pragma once
// Pure, Qt-free QA/security logic (Etappe 8-10, v0.9.5/v1.0.0): bounded Stratum
// line framing, log sanitising/redaction, difficulty bounds, validated
// settings export/import and log-rotation decision. Unit-tested in
// test_qa_logic.cpp, including deterministic fuzz-style inputs.
// The pool password is never stored, exported or logged by this code.
#include "app_logic.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kn {

inline constexpr const char* kAppVersion = "1.0.1";
inline constexpr const char* kAppVersionLabel = "1.0.1 (Entwicklung, echter Pool-Test noch ausstehend)";

// Hard bounds against a hostile or broken pool / config file.
inline constexpr size_t kMaxStratumLineBytes = 65536;   // one JSON line
inline constexpr size_t kMaxSettingsBytes = 262144;     // settings/import
inline constexpr size_t kMaxLogLineChars = 500;
inline constexpr int64_t kMaxLogFileBytes = 1024 * 1024;  // then rotate
inline constexpr size_t kMaxPendingShares = 64;

// Share difficulty a pool may ask for. Outside this range the value is
// rejected instead of producing a nonsense target or a share flood.
inline bool validDifficulty(double d) {
    return std::isfinite(d) && d >= 1e-12 && d <= 1e15;
}

// --- bounded line framing ---------------------------------------------------
// Feed raw socket chunks, get complete lines. A line longer than the
// limit sets overflowed() and is discarded up to its newline, so a pool
// that never sends '\n' cannot grow our buffer without bound.
class LineBuffer {
public:
    explicit LineBuffer(size_t maxLineBytes = kMaxStratumLineBytes)
        : max_(maxLineBytes == 0 ? 1 : maxLineBytes) {}

    void reset() { buf_.clear(); discarding_ = false; overflowed_ = false; }
    bool overflowed() const { return overflowed_; }
    size_t buffered() const { return buf_.size(); }

    std::vector<std::string> feed(std::string_view chunk) {
        std::vector<std::string> lines;
        for (char c : chunk) {
            if (discarding_) {
                if (c == '\n') discarding_ = false;
                continue;
            }
            if (c == '\n') {
                if (!buf_.empty() && buf_.back() == '\r') buf_.pop_back();
                lines.push_back(buf_);
                buf_.clear();
                continue;
            }
            if (buf_.size() >= max_) {
                // Overlong line: drop it entirely, resync at next '\n'.
                overflowed_ = true;
                discarding_ = true;
                buf_.clear();
                continue;
            }
            buf_ += c;
        }
        return lines;
    }

private:
    size_t max_;
    std::string buf_;
    bool discarding_ = false;
    bool overflowed_ = false;
};

// --- log sanitising / redaction ---------------------------------------------
// One log line: control characters become spaces (no terminal/log
// injection from pool messages), the current pool password and common
// password patterns are redacted, and the line is length-capped.
inline std::string sanitizeLogLine(std::string_view text,
                                   std::string_view secret = {}) {
    std::string out;
    out.reserve(std::min(text.size(), kMaxLogLineChars));
    for (unsigned char c : text) {
        if (out.size() >= kMaxLogLineChars) break;
        out += (c < 0x20 || c == 0x7f) ? ' ' : static_cast<char>(c);
    }
    auto redactAll = [&out](std::string_view needle) {
        if (needle.size() < 4) return;  // e.g. default pool password "x"
        size_t pos = 0;
        while ((pos = out.find(needle, pos)) != std::string::npos) {
            out.replace(pos, needle.size(), "***");
            pos += 3;
        }
    };
    redactAll(secret);
    // password=..., passwort: ..., "password":"..." style patterns.
    const std::string lower = lowerAscii(out);
    for (const char* key : {"password", "passwort", "passwd"}) {
        size_t pos = 0;
        while ((pos = lower.find(key, pos)) != std::string::npos) {
            size_t v = pos + std::string_view(key).size();
            while (v < out.size() &&
                   (out[v] == ' ' || out[v] == '=' || out[v] == ':' ||
                    out[v] == '"' || out[v] == '\''))
                ++v;
            size_t end = v;
            while (end < out.size() && out[end] != ' ' && out[end] != '"' &&
                   out[end] != '\'' && out[end] != ',' && out[end] != '}')
                ++end;
            if (end > v) out.replace(v, end - v, "***");
            pos = v + 3;
        }
    }
    return out;
}

// Rotate the log file once it would exceed the cap (keep one old file).
inline bool shouldRotateLog(int64_t currentBytes, int64_t addBytes) {
    if (currentBytes < 0 || addBytes < 0) return false;
    return currentBytes + addBytes > kMaxLogFileBytes;
}

// --- settings export / import / defaults ------------------------------------
inline Settings defaultSettings(int maxThreads) {
    return sanitized(Settings{}, maxThreads);
}

// Export text = settings serialisation with a version marker. Contains
// no password (Settings has no password field at all).
inline std::string exportSettings(const Settings& s, int maxThreads) {
    std::string out = "# KN Bitcoin Miner Einstellungen, Version ";
    out += kAppVersion;
    out += " (Export ohne Passwort)\n";
    out += serializeSettings(sanitized(s, maxThreads));
    return out;
}

// Strict import: bounded size, no binary/control content, no password
// key, at least one recognised key, every non-comment line key=value.
// Values still pass through the normal sanitising ranges.
inline bool importSettings(std::string_view text, int maxThreads,
                           Settings& out, std::string& error) {
    if (text.size() > kMaxSettingsBytes) {
        error = "Datei zu gross (max. 256 KiB).";
        return false;
    }
    for (unsigned char c : text) {
        if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c == 0x7f) {
            error = "Datei enthaelt ungueltige Steuerzeichen.";
            return false;
        }
    }
    static const char* known[] = {
        "host", "port", "worker", "threads", "profile", "tls", "reconnect",
        "tempLimitC", "watts", "priceEurPerKwh", "activePool",
        "failoverReturnMinutes", "cpuLimitPercent", "benchmarkMhPerSec",
        "benchmarkThreads", "gpuEnabled", "gpuTempLimitC", "gpuLoadPercent",
        "networkDifficulty", "blockRewardBtc", "btcPriceEur", "pool.count",
        "lhmHost", "lhmPort", "cpuSensorId", "gpuSensorId", "stratumDebug"};
    bool anyKnown = false;
    size_t pos = 0;
    int lines = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (++lines > 10000) { error = "Zu viele Zeilen."; return false; }
        if (line.size() > 4096) { error = "Zeile zu lang."; return false; }
        if (line.empty() || line.front() == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos || eq == 0) {
            error = "Ungueltige Zeile (erwartet schluessel=wert).";
            return false;
        }
        const std::string key = lowerAscii(std::string(line.substr(0, eq)));
        if (key == "password" || key == "passwort" || key == "passwd" ||
            key == "pass") {
            error = "Import abgelehnt: Datei enthaelt ein Passwort. "
                    "Passwoerter werden nicht importiert.";
            return false;
        }
        for (const char* k : known)
            if (key == lowerAscii(k)) anyKnown = true;
        if (key.rfind("pool.", 0) == 0) anyKnown = true;
    }
    if (!anyKnown) {
        error = "Keine gueltigen Einstellungen in der Datei gefunden.";
        return false;
    }
    out = parseSettings(text, maxThreads);
    error.clear();
    return true;
}

}  // namespace kn
