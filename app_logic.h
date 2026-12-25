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
#include <vector>

namespace kn {

// --- settings ---------------------------------------------------------------
// Ranges mirror the GUI controls; anything outside falls back to the
// default for that field instead of being trusted blindly.
// One configurable pool. The password is deliberately not stored here.
struct PoolProfile {
    std::string name;
    std::string host;
    int port = 3333;
    bool tls = false;
    std::string worker;
    int priority = 0;   // lower = tried earlier
    bool enabled = true;
};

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
    std::vector<PoolProfile> pools;
    std::string activePoolName;
    int failoverReturnMinutes = 10;  // 0 = never return automatically
    int cpuLimitPercent = 100;       // duty limit for manual profile
    double benchmarkMhPerSec = 0.0;  // last measured local benchmark (0 = none)
    int benchmarkThreads = 0;
    bool gpuEnabled = false;         // GPU mining opt-in, default OFF
    int gpuTempLimitC = 80;          // GPU stop temperature
    int gpuLoadPercent = 100;        // GPU batch duty limit 10..100
    double networkDifficulty = 0.0;  // 0 = unknown -> no yield estimate
    double blockRewardBtc = 3.125;   // user-editable assumption for estimates
    double btcPriceEur = 0.0;        // 0 = unknown -> no EUR estimate
    // LibreHardwareMonitor web server (data.json), Etappe 11. The WMI
    // path alone missed Kevin's sensor; HTTP is now primary.
    std::string lhmHost = "localhost";
    int lhmPort = 8085;
    std::string cpuSensorId;  // exact SensorId, empty = automatic
    std::string gpuSensorId;  // exact SensorId, empty = automatic
    bool stratumDebug = false;  // log Stratum traffic (redacted), Etappe 12
    // Coin modes: 0 = Bitcoin, 1 = Monero (Etappe 14),
    // 2 = Xelis, 3 = Dual Monero+Xelis (Etappe 15).
    // The Monero address is public (payout target), never a secret.
    int coin = 0;
    std::string moneroHost = "de.monero.herominers.com";
    int moneroPort = 1111;
    bool moneroTls = false;
    std::string moneroAddress =
        "46npDJALdFvLAngwYWFPaLL3YW28SxtmWR6N8cQJU1C1DPS17D69Ju3e1GQUsvbstk"
        "EPQFmpGjSmCZDyNfSQiHzJPHHq7Ke";
    std::string moneroWorker = "LX15Pro";
    bool moneroFastMode = true;  // dataset ~2 GB, falls back to light
    // Xelis/XelisHash v3 (Etappe 15). Address empty on purpose:
    // Kevin has no Xelis wallet yet, none is invented here.
    std::string xelisHost = "de.xelis.herominers.com";
    int xelisPort = 1225;
    bool xelisTls = false;
    std::string xelisAddress;
    std::string xelisWorker = "LX15Pro";
    // Dual mode thread split (sum validated against hardware).
    int dualMoneroThreads = 4;
    int dualXelisThreads = 4;
};

// --- pool profiles ----------------------------------------------------------
// A profile is usable only with a name, a plausible host and a valid port.
// Hosts with whitespace/control characters are rejected (they would break
// the connection call and the settings file alike).
inline bool validPoolProfile(const PoolProfile& p) {
    if (p.name.empty() || p.name.size() > 64) return false;
    for (unsigned char c : p.name)
        if (c < ' ' || c == 0x7f) return false;
    for (unsigned char c : p.worker)
        if (c < ' ' || c == 0x7f) return false;
    if (p.host.empty() || p.host.size() > 255) return false;
    for (unsigned char c : p.host)
        if (c <= ' ' || c == 0x7f) return false;
    if (p.port < 1 || p.port > 65535) return false;
    if (p.worker.size() > 255) return false;
    if (p.priority < 0 || p.priority > 999) return false;
    return true;
}

inline std::string lowerAscii(std::string v) {
    for (char& c : v)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return v;
}

// Drop invalid profiles and duplicate names (case-insensitive, first one
// wins), cap the list, and sort by priority (stable for equal priorities).
inline std::vector<PoolProfile> sanitizedPools(std::vector<PoolProfile> pools) {
    std::vector<PoolProfile> out;
    for (auto& p : pools) {
        if (!validPoolProfile(p)) continue;
        const std::string key = lowerAscii(p.name);
        bool dup = false;
        for (const auto& q : out)
            if (lowerAscii(q.name) == key) { dup = true; break; }
        if (!dup) out.push_back(p);
        if (out.size() >= 16) break;
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const PoolProfile& a, const PoolProfile& b) {
                         return a.priority < b.priority;
                     });
    return out;
}

// Enabled profiles in failover order.
inline std::vector<PoolProfile> enabledPools(const std::vector<PoolProfile>& pools) {
    std::vector<PoolProfile> out;
    for (const auto& p : sanitizedPools(pools))
        if (p.enabled) out.push_back(p);
    return out;
}

inline Settings sanitized(Settings s, int maxThreads) {
    const Settings d;
    if (s.host.size() > 255) s.host = d.host;
    for (unsigned char c : s.host)
        if (c <= ' ' || c == 0x7f) { s.host = d.host; break; }
    if (s.worker.size() > 255) s.worker = d.worker;
    for (unsigned char c : s.worker)
        if (c < ' ' || c == 0x7f) { s.worker = d.worker; break; }
    if (s.activePoolName.size() > 64) s.activePoolName.clear();
    if (s.port < 1 || s.port > 65535) s.port = d.port;
    const int cap = std::max(1, maxThreads);
    if (s.threads < 1 || s.threads > cap) s.threads = std::min(d.threads, cap);
    if (s.profile < 0 || s.profile > 3) s.profile = d.profile;
    if (s.tempLimitC < 60 || s.tempLimitC > 90) s.tempLimitC = d.tempLimitC;
    if (!std::isfinite(s.watts) || s.watts < 0 || s.watts > 1000) s.watts = d.watts;
    if (!std::isfinite(s.priceEurPerKwh) || s.priceEurPerKwh < 0 ||
        s.priceEurPerKwh > 5)
        s.priceEurPerKwh = d.priceEurPerKwh;
    if (s.failoverReturnMinutes < 0 || s.failoverReturnMinutes > 1440)
        s.failoverReturnMinutes = d.failoverReturnMinutes;
    if (s.cpuLimitPercent < 10 || s.cpuLimitPercent > 100)
        s.cpuLimitPercent = d.cpuLimitPercent;
    if (!std::isfinite(s.benchmarkMhPerSec) || s.benchmarkMhPerSec < 0 ||
        s.benchmarkMhPerSec > 1e6)
        s.benchmarkMhPerSec = 0.0;
    if (s.benchmarkThreads < 0 || s.benchmarkThreads > 1024)
        s.benchmarkThreads = 0;
    if (s.gpuTempLimitC < 40 || s.gpuTempLimitC > 110)
        s.gpuTempLimitC = d.gpuTempLimitC;
    if (s.gpuLoadPercent < 10 || s.gpuLoadPercent > 100)
        s.gpuLoadPercent = d.gpuLoadPercent;
    if (!std::isfinite(s.networkDifficulty) || s.networkDifficulty < 0 ||
        s.networkDifficulty > 1e18)
        s.networkDifficulty = 0.0;
    if (!std::isfinite(s.blockRewardBtc) || s.blockRewardBtc <= 0 ||
        s.blockRewardBtc > 50)
        s.blockRewardBtc = d.blockRewardBtc;
    if (!std::isfinite(s.btcPriceEur) || s.btcPriceEur < 0 ||
        s.btcPriceEur > 1e9)
        s.btcPriceEur = 0.0;
    // LHM host must be a plain host/IP: no scheme, path or whitespace,
    // otherwise the data.json URL could be redirected elsewhere.
    if (s.lhmHost.empty() || s.lhmHost.size() > 255) s.lhmHost = d.lhmHost;
    for (unsigned char c : s.lhmHost)
        if (c <= ' ' || c == 0x7f || c == '/' || c == ':' || c == '?' ||
            c == '#' || c == '@') { s.lhmHost = d.lhmHost; break; }
    if (s.lhmPort < 1 || s.lhmPort > 65535) s.lhmPort = d.lhmPort;
    for (std::string* id : {&s.cpuSensorId, &s.gpuSensorId}) {
        if (id->size() > 255) id->clear();
        for (unsigned char c : *id)
            if (c <= ' ' || c == 0x7f) { id->clear(); break; }
    }
    if (s.coin < 0 || s.coin > 3) s.coin = d.coin;
    if (s.moneroHost.empty() || s.moneroHost.size() > 255)
        s.moneroHost = d.moneroHost;
    for (unsigned char c : s.moneroHost)
        if (c <= ' ' || c == 0x7f) { s.moneroHost = d.moneroHost; break; }
    if (s.moneroPort < 1 || s.moneroPort > 65535) s.moneroPort = d.moneroPort;
    if (s.moneroAddress.size() > 128) s.moneroAddress.clear();
    for (unsigned char c : s.moneroAddress)
        if (c <= ' ' || c == 0x7f) { s.moneroAddress.clear(); break; }
    if (s.moneroWorker.size() > 64) s.moneroWorker = d.moneroWorker;
    for (unsigned char c : s.moneroWorker)
        if (c < ' ' || c == 0x7f) { s.moneroWorker = d.moneroWorker; break; }
    if (s.xelisHost.empty() || s.xelisHost.size() > 255)
        s.xelisHost = d.xelisHost;
    for (unsigned char c : s.xelisHost)
        if (c <= ' ' || c == 0x7f) { s.xelisHost = d.xelisHost; break; }
    if (s.xelisPort < 1 || s.xelisPort > 65535) s.xelisPort = d.xelisPort;
    if (s.xelisAddress.size() > 256) s.xelisAddress.clear();
    for (unsigned char c : s.xelisAddress)
        if (c <= ' ' || c == 0x7f) { s.xelisAddress.clear(); break; }
    if (s.xelisWorker.size() > 64) s.xelisWorker = d.xelisWorker;
    for (unsigned char c : s.xelisWorker)
        if (c < ' ' || c == 0x7f) { s.xelisWorker = d.xelisWorker; break; }
    if (s.dualMoneroThreads < 1 || s.dualMoneroThreads > cap)
        s.dualMoneroThreads = std::min(d.dualMoneroThreads, cap);
    if (s.dualXelisThreads < 1 || s.dualXelisThreads > cap)
        s.dualXelisThreads = std::min(d.dualXelisThreads, cap);
    s.pools = sanitizedPools(s.pools);
    if (s.pools.empty() && !s.host.empty()) {
        // Legacy single-pool settings become the primary profile.
        PoolProfile p;
        p.name = "Pool 1";
        p.host = s.host;
        p.port = s.port;
        p.tls = s.tls;
        p.worker = s.worker;
        p.priority = 0;
        p.enabled = true;
        if (validPoolProfile(p)) s.pools.push_back(p);
    }
    if (!s.pools.empty()) {
        // Keep the legacy fields mirroring the selected (or first) profile
        // so older versions and the GUI fields stay consistent.
        const PoolProfile* sel = &s.pools.front();
        for (const auto& p : s.pools)
            if (p.name == s.activePoolName) { sel = &p; break; }
        s.activePoolName = sel->name;
        s.host = sel->host;
        s.port = sel->port;
        s.tls = sel->tls;
        if (!sel->worker.empty()) s.worker = sel->worker;
    } else {
        s.activePoolName.clear();
    }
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
    out += "activePool=" + detail::escape(s.activePoolName) + "\n";
    out += "failoverReturnMinutes=" + std::to_string(s.failoverReturnMinutes) + "\n";
    out += "cpuLimitPercent=" + std::to_string(s.cpuLimitPercent) + "\n";
    out += "benchmarkMhPerSec=" + std::to_string(s.benchmarkMhPerSec) + "\n";
    out += "benchmarkThreads=" + std::to_string(s.benchmarkThreads) + "\n";
    out += std::string("gpuEnabled=") + (s.gpuEnabled ? "1" : "0") + "\n";
    out += "gpuTempLimitC=" + std::to_string(s.gpuTempLimitC) + "\n";
    out += "gpuLoadPercent=" + std::to_string(s.gpuLoadPercent) + "\n";
    out += "networkDifficulty=" + std::to_string(s.networkDifficulty) + "\n";
    out += "blockRewardBtc=" + std::to_string(s.blockRewardBtc) + "\n";
    out += "btcPriceEur=" + std::to_string(s.btcPriceEur) + "\n";
    out += "lhmHost=" + detail::escape(s.lhmHost) + "\n";
    out += "lhmPort=" + std::to_string(s.lhmPort) + "\n";
    out += "cpuSensorId=" + detail::escape(s.cpuSensorId) + "\n";
    out += "gpuSensorId=" + detail::escape(s.gpuSensorId) + "\n";
    out += std::string("stratumDebug=") + (s.stratumDebug ? "1" : "0") + "\n";
    out += "coin=" + std::to_string(s.coin) + "\n";
    out += "moneroHost=" + detail::escape(s.moneroHost) + "\n";
    out += "moneroPort=" + std::to_string(s.moneroPort) + "\n";
    out += std::string("moneroTls=") + (s.moneroTls ? "1" : "0") + "\n";
    out += "moneroAddress=" + detail::escape(s.moneroAddress) + "\n";
    out += "moneroWorker=" + detail::escape(s.moneroWorker) + "\n";
    out += std::string("moneroFastMode=") + (s.moneroFastMode ? "1" : "0") + "\n";
    out += "xelisHost=" + detail::escape(s.xelisHost) + "\n";
    out += "xelisPort=" + std::to_string(s.xelisPort) + "\n";
    out += std::string("xelisTls=") + (s.xelisTls ? "1" : "0") + "\n";
    out += "xelisAddress=" + detail::escape(s.xelisAddress) + "\n";
    out += "xelisWorker=" + detail::escape(s.xelisWorker) + "\n";
    out += "dualMoneroThreads=" + std::to_string(s.dualMoneroThreads) + "\n";
    out += "dualXelisThreads=" + std::to_string(s.dualXelisThreads) + "\n";
    out += "pool.count=" + std::to_string(s.pools.size()) + "\n";
    for (size_t i = 0; i < s.pools.size(); ++i) {
        const PoolProfile& p = s.pools[i];
        const std::string pre = "pool." + std::to_string(i) + ".";
        out += pre + "name=" + detail::escape(p.name) + "\n";
        out += pre + "host=" + detail::escape(p.host) + "\n";
        out += pre + "port=" + std::to_string(p.port) + "\n";
        out += pre + "tls=" + (p.tls ? "1" : "0") + "\n";
        out += pre + "worker=" + detail::escape(p.worker) + "\n";
        out += pre + "priority=" + std::to_string(p.priority) + "\n";
        out += pre + "enabled=" + (p.enabled ? "1" : "0") + "\n";
    }
    return out;
}

// Unknown keys and malformed lines are ignored; missing keys keep defaults
// (so a missing/empty file simply yields defaults). Result is sanitized.
inline Settings parseSettings(std::string_view text, int maxThreads) {
    Settings s;
    // Bounded input (Etappe 8): an oversized/foreign file yields defaults
    // instead of being parsed without limit.
    if (text.size() > 262144) return sanitized(s, maxThreads);
    std::vector<PoolProfile> pools(16);
    std::vector<bool> poolSeen(16, false);
    int poolCount = -1;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() > 4096) continue;  // overlong line: ignore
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
        else if (key == "activePool" && detail::unescape(value, sv))
            s.activePoolName = sv;
        else if (key == "failoverReturnMinutes" && detail::parseInt(value, iv))
            s.failoverReturnMinutes = iv;
        else if (key == "cpuLimitPercent" && detail::parseInt(value, iv))
            s.cpuLimitPercent = iv;
        else if (key == "benchmarkMhPerSec" && detail::parseDouble(value, dv))
            s.benchmarkMhPerSec = dv;
        else if (key == "benchmarkThreads" && detail::parseInt(value, iv))
            s.benchmarkThreads = iv;
        else if (key == "gpuEnabled" && (value == "0" || value == "1"))
            s.gpuEnabled = value == "1";
        else if (key == "gpuTempLimitC" && detail::parseInt(value, iv))
            s.gpuTempLimitC = iv;
        else if (key == "gpuLoadPercent" && detail::parseInt(value, iv))
            s.gpuLoadPercent = iv;
        else if (key == "networkDifficulty" && detail::parseDouble(value, dv))
            s.networkDifficulty = dv;
        else if (key == "blockRewardBtc" && detail::parseDouble(value, dv))
            s.blockRewardBtc = dv;
        else if (key == "btcPriceEur" && detail::parseDouble(value, dv))
            s.btcPriceEur = dv;
        else if (key == "lhmHost" && detail::unescape(value, sv)) s.lhmHost = sv;
        else if (key == "lhmPort" && detail::parseInt(value, iv)) s.lhmPort = iv;
        else if (key == "cpuSensorId" && detail::unescape(value, sv)) s.cpuSensorId = sv;
        else if (key == "gpuSensorId" && detail::unescape(value, sv)) s.gpuSensorId = sv;
        else if (key == "stratumDebug" && (value == "0" || value == "1"))
            s.stratumDebug = value == "1";
        else if (key == "coin" && detail::parseInt(value, iv)) s.coin = iv;
        else if (key == "moneroHost" && detail::unescape(value, sv))
            s.moneroHost = sv;
        else if (key == "moneroPort" && detail::parseInt(value, iv))
            s.moneroPort = iv;
        else if (key == "moneroTls" && (value == "0" || value == "1"))
            s.moneroTls = value == "1";
        else if (key == "moneroAddress" && detail::unescape(value, sv))
            s.moneroAddress = sv;
        else if (key == "moneroWorker" && detail::unescape(value, sv))
            s.moneroWorker = sv;
        else if (key == "moneroFastMode" && (value == "0" || value == "1"))
            s.moneroFastMode = value == "1";
        else if (key == "xelisHost" && detail::unescape(value, sv))
            s.xelisHost = sv;
        else if (key == "xelisPort" && detail::parseInt(value, iv))
            s.xelisPort = iv;
        else if (key == "xelisTls" && (value == "0" || value == "1"))
            s.xelisTls = value == "1";
        else if (key == "xelisAddress" && detail::unescape(value, sv))
            s.xelisAddress = sv;
        else if (key == "xelisWorker" && detail::unescape(value, sv))
            s.xelisWorker = sv;
        else if (key == "dualMoneroThreads" && detail::parseInt(value, iv))
            s.dualMoneroThreads = iv;
        else if (key == "dualXelisThreads" && detail::parseInt(value, iv))
            s.dualXelisThreads = iv;
        else if (key == "pool.count" && detail::parseInt(value, iv))
            poolCount = iv;
        else if (key.rfind("pool.", 0) == 0) {
            // pool.<index>.<field>; anything malformed is ignored and the
            // profile is dropped later by validation if incomplete.
            const size_t dot = key.find('.', 5);
            int idx = -1;
            if (dot != std::string_view::npos &&
                detail::parseInt(key.substr(5, dot - 5), idx) && idx >= 0 &&
                idx < 16) {
                PoolProfile& p = pools[static_cast<size_t>(idx)];
                poolSeen[static_cast<size_t>(idx)] = true;
                const std::string_view field = key.substr(dot + 1);
                if (field == "name" && detail::unescape(value, sv)) p.name = sv;
                else if (field == "host" && detail::unescape(value, sv)) p.host = sv;
                else if (field == "worker" && detail::unescape(value, sv)) p.worker = sv;
                else if (field == "port" && detail::parseInt(value, iv)) p.port = iv;
                else if (field == "priority" && detail::parseInt(value, iv)) p.priority = iv;
                else if (field == "tls" && (value == "0" || value == "1")) p.tls = value == "1";
                else if (field == "enabled" && (value == "0" || value == "1"))
                    p.enabled = value == "1";
            }
        }
        // A password key in a foreign file is ignored on purpose.
    }
    if (poolCount >= 0) {
        const int n = std::min(poolCount, 16);
        for (int i = 0; i < n; ++i)
            if (poolSeen[static_cast<size_t>(i)])
                s.pools.push_back(pools[static_cast<size_t>(i)]);
    }
    return sanitized(s, maxThreads);
}

// --- reconnect backoff ------------------------------------------------------
// 1s, 2s, 4s, ... capped at 64s. Negative attempts clamp to the first step.
inline int reconnectDelayMs(int attempt) {
    const int a = std::clamp(attempt, 0, 6);
    return 1000 * (1 << a);
}


// --- pool failover ----------------------------------------------------------
// Pure state machine over the enabled pools in priority order. It never
// touches the network: the GUI feeds it connect/authorize outcomes and
// timers, and asks which pool to try next. Every pool switch bumps the
// generation so shares from a previous session count as stale.
enum class PoolFailure { ConnectError, AuthorizeError, Timeout, Disconnected };

class PoolFailover {
public:
    // returnAfterMs <= 0 disables the automatic return to the primary pool.
    void configure(std::vector<PoolProfile> enabled, int64_t returnAfterMs) {
        pools_ = enabledPools(enabled);
        returnAfterMs_ = returnAfterMs;
        current_ = pools_.empty() ? -1 : 0;
        failures_ = 0;
        switchedAtMs_ = 0;
        ++generation_;
    }
    int poolCount() const { return static_cast<int>(pools_.size()); }
    int currentIndex() const { return current_; }
    const PoolProfile* current() const {
        return current_ >= 0 ? &pools_[static_cast<size_t>(current_)] : nullptr;
    }
    bool onPrimary() const { return current_ == 0; }
    int consecutiveFailures() const { return failures_; }
    uint64_t generation() const { return generation_; }

    // Delay before the next attempt, from the shared backoff curve.
    int nextDelayMs() const { return reconnectDelayMs(failures_); }

    // Record a failure of the current pool and advance to the next enabled
    // pool (wrapping around). Returns the new index, or -1 with no pools.
    // With a single pool it stays on that pool (plain reconnect).
    int onFailure(PoolFailure /*kind*/, int64_t nowMs) {
        if (pools_.empty()) return -1;
        ++failures_;
        if (pools_.size() > 1) {
            current_ = (current_ + 1) % static_cast<int>(pools_.size());
            switchedAtMs_ = nowMs;
            ++generation_;
        }
        return current_;
    }
    void onSuccess(int64_t /*nowMs*/) { failures_ = 0; }

    bool shouldReturnToPrimary(int64_t nowMs) const {
        return pools_.size() > 1 && current_ > 0 && returnAfterMs_ > 0 &&
               nowMs - switchedAtMs_ >= returnAfterMs_;
    }
    // Switch back to the primary pool; returns its index or -1.
    int returnToPrimary(int64_t nowMs) {
        if (pools_.empty()) return -1;
        if (current_ != 0) {
            current_ = 0;
            switchedAtMs_ = nowMs;
            ++generation_;
        }
        failures_ = 0;
        return current_;
    }
    // Manual selection (GUI): index into the enabled list.
    bool select(int index, int64_t nowMs) {
        if (index < 0 || index >= static_cast<int>(pools_.size())) return false;
        if (index != current_) {
            current_ = index;
            switchedAtMs_ = nowMs;
            ++generation_;
        }
        failures_ = 0;
        return true;
    }

private:
    std::vector<PoolProfile> pools_;
    int current_ = -1;
    int failures_ = 0;
    int64_t switchedAtMs_ = 0;
    int64_t returnAfterMs_ = 0;
    uint64_t generation_ = 0;
};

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
    uint64_t submitted = 0;  // shares actually sent to the pool
    uint64_t accepted = 0;   // pool confirmed result=true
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

// --- LibreHardwareMonitor port UX (Etappe 13) -------------------------------
// Kevin's port silently changed 8085 -> 8091 (mouse wheel over the
// spinbox while scrolling); the GUI now blocks wheel changes, and this
// hint names the concrete check instead of a generic failure. The port
// is never switched automatically.
inline bool validLhmPort(int port) { return port >= 1 && port <= 65535; }

inline std::string lhmPortHint(int port) {
    if (port == 8085)
        return "Standard-Port 8085: Läuft LibreHardwareMonitor mit "
               "aktiviertem Webserver (Options > Remote Web Server)?";
    return "Port " + std::to_string(port) +
           " ist nicht der Standard-Port 8085. Falls du ihn nicht "
           "absichtlich geändert hast (z. B. Mausrad), stelle ihn "
           "zurück auf 8085 und teste die Verbindung erneut.";
}

}  // namespace kn
