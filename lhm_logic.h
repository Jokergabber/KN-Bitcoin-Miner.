#pragma once
// Pure, Qt-free LibreHardwareMonitor data.json logic (Etappe 11, v1.0.1).
//
// Background (confirmed on Kevin's LX15 Pro / Ryzen 7 5825U): the miner
// only asked PowerShell/WMI (root/LibreHardwareMonitor) for temperatures,
// while LibreHardwareMonitor served valid data via its web server
// http://localhost:8085/data.json (sensor /amdcpu/0/temperature/2,
// "Core (Tctl/Tdie)", "55,1 °C"). WMI returned nothing, so the GUI showed
// "Sensor fehlt (-1 °C)" and mining stayed fail-closed blocked.
//
// This header parses that JSON (nested Children, German decimal comma,
// Unicode degree sign) without any external JSON dependency, selects CPU
// (AMD/Intel) and GPU temperature sensors by priority, and reports a
// precise status instead of a bare -1. It never invents a value: missing,
// unparsable or implausible readings stay invalid so callers remain
// fail-closed.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kn {

inline constexpr size_t kMaxLhmJsonBytes = 2 * 1024 * 1024;

enum class LhmStatus {
    Ok,            // at least the requested sensor was found and plausible
    ParseError,    // body was not usable JSON / too large / too deep
    NoSensor,      // JSON ok, but no matching temperature sensor
    InvalidValue,  // sensor present, value missing/unparsable/implausible
};

inline const char* lhmStatusText(LhmStatus s) {
    switch (s) {
        case LhmStatus::Ok: return "Sensor gefunden";
        case LhmStatus::ParseError: return "LibreHardwareMonitor-Antwort ist kein gültiges JSON";
        case LhmStatus::NoSensor: return "kein passender Temperatursensor in den LibreHardwareMonitor-Daten";
        case LhmStatus::InvalidValue: return "Temperatursensor liefert keinen plausiblen Wert";
    }
    return "unbekannter Sensorstatus";
}

struct LhmReading {
    bool valid = false;
    double valueC = -1.0;
    std::string sensorId;   // e.g. /amdcpu/0/temperature/2
    std::string sensorName; // e.g. Core (Tctl/Tdie)
};

// One temperature sensor as delivered by LHM, for diagnostics: Kevin's
// data.json contained 7 temperature sensors but none classified as GPU,
// so the GUI can now list them all (id, name, value, hardware) instead
// of only saying "no GPU sensor". Values are reported, never invented.
struct LhmSensorInfo {
    std::string sensorId;
    std::string sensorName;
    std::string hardwareId;
    std::string hardwareName;
    double valueC = -1.0;
    bool plausible = false;
    std::string classification;  // "CPU", "GPU" or "sonstige"
};

struct LhmResult {
    LhmStatus cpuStatus = LhmStatus::NoSensor;
    LhmStatus gpuStatus = LhmStatus::NoSensor;
    LhmReading cpu;
    LhmReading gpu;
    size_t temperatureSensorsSeen = 0;
    std::vector<LhmSensorInfo> allTemperatureSensors;
};

// Plausible hardware temperature. Anything outside is treated as invalid
// (fail-closed), matching thermalDecision()/thermalSafe().
inline bool plausibleTemperatureC(double v) {
    return std::isfinite(v) && v >= 0.0 && v <= 120.0;
}

// Parse a localised temperature string: "55,1 °C", "55.1 °C", "55 °C",
// "1.234,5" style thousands separators, NBSP, leading +/-. Returns false
// when there is no clean number. Plausibility is checked by the caller.
inline bool parseTemperatureText(std::string_view text, double& out) {
    std::string s;
    s.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        // Skip UTF-8 degree sign (C2 B0), NBSP (C2 A0) and the letter C
        // of "°C" at the end; keep digits, sign and separators.
        if (c == 0xC2 && i + 1 < text.size()) { i += 2; continue; }
        if (c == ' ' || c == '\t') { ++i; continue; }
        s += static_cast<char>(c);
        ++i;
    }
    while (!s.empty() && (s.back() == 'C' || s.back() == 'c')) s.pop_back();
    if (s.empty() || s.size() > 32) return false;
    const size_t comma = s.rfind(',');
    const size_t dot = s.rfind('.');
    if (comma != std::string::npos && dot != std::string::npos) {
        // Both present: the last one is the decimal separator, the other
        // is a thousands separator and is removed.
        const char decimal = comma > dot ? ',' : '.';
        const char thousands = comma > dot ? '.' : ',';
        std::string cleaned;
        for (char c : s) {
            if (c == thousands) continue;
            cleaned += (c == decimal ? '.' : c);
        }
        s = cleaned;
    } else if (comma != std::string::npos) {
        std::replace(s.begin(), s.end(), ',', '.');
    }
    try {
        size_t used = 0;
        const double v = std::stod(s, &used);
        if (used != s.size() || !std::isfinite(v)) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

namespace detail {

// Minimal bounded JSON value + parser (objects, arrays, strings with
// \u escapes, numbers, bool, null). Enough for LHM data.json; hostile or
// broken input fails cleanly instead of growing without bound.
struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string str;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;
    const Json* find(std::string_view key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : object)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

struct JsonParser {
    std::string_view in;
    size_t pos = 0;
    int depth = 0;
    size_t nodes = 0;
    bool fail = false;

    void ws() {
        while (pos < in.size() &&
               (in[pos] == ' ' || in[pos] == '\t' || in[pos] == '\n' || in[pos] == '\r'))
            ++pos;
    }
    bool consume(char c) {
        ws();
        if (pos < in.size() && in[pos] == c) { ++pos; return true; }
        return false;
    }
    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    bool hex4(uint32_t& cp) {
        if (pos + 4 > in.size()) return false;
        cp = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = in[pos++];
            cp <<= 4;
            if (c >= '0' && c <= '9') cp += static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') cp += static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') cp += static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool parseString(std::string& out) {
        if (!consume('"')) return false;
        out.clear();
        while (pos < in.size()) {
            const char c = in[pos++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') { out += c; continue; }
            if (pos >= in.size()) return false;
            const char e = in[pos++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos + 1 < in.size() &&
                        in[pos] == '\\' && in[pos + 1] == 'u') {
                        pos += 2;
                        uint32_t lo = 0;
                        if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
            if (out.size() > 65536) return false;
        }
        return false;
    }
    Json parseValue() {
        Json v;
        if (fail || ++nodes > 200000 || depth > 64) { fail = true; return v; }
        ws();
        if (pos >= in.size()) { fail = true; return v; }
        const char c = in[pos];
        if (c == '{') {
            ++pos; ++depth;
            v.type = Json::Type::Object;
            if (consume('}')) { --depth; return v; }
            while (true) {
                std::string key;
                if (!parseString(key) || !consume(':')) { fail = true; return v; }
                Json child = parseValue();
                if (fail) return v;
                v.object.emplace_back(std::move(key), std::move(child));
                if (v.object.size() > 10000) { fail = true; return v; }
                if (consume('}')) break;
                if (!consume(',')) { fail = true; return v; }
            }
            --depth;
            return v;
        }
        if (c == '[') {
            ++pos; ++depth;
            v.type = Json::Type::Array;
            if (consume(']')) { --depth; return v; }
            while (true) {
                Json child = parseValue();
                if (fail) return v;
                v.array.push_back(std::move(child));
                if (v.array.size() > 10000) { fail = true; return v; }
                if (consume(']')) break;
                if (!consume(',')) { fail = true; return v; }
            }
            --depth;
            return v;
        }
        if (c == '"') {
            v.type = Json::Type::String;
            if (!parseString(v.str)) fail = true;
            return v;
        }
        if (in.substr(pos, 4) == "true") { pos += 4; v.type = Json::Type::Bool; v.boolean = true; return v; }
        if (in.substr(pos, 5) == "false") { pos += 5; v.type = Json::Type::Bool; return v; }
        if (in.substr(pos, 4) == "null") { pos += 4; return v; }
        // Number (JSON syntax only; localised strings are handled above).
        const size_t start = pos;
        if (pos < in.size() && in[pos] == '-') ++pos;
        bool anyDigit = false;
        while (pos < in.size() &&
               (std::isdigit(static_cast<unsigned char>(in[pos])) || in[pos] == '.' ||
                in[pos] == 'e' || in[pos] == 'E' || in[pos] == '+' || in[pos] == '-')) {
            if (std::isdigit(static_cast<unsigned char>(in[pos]))) anyDigit = true;
            ++pos;
        }
        if (!anyDigit) { fail = true; return v; }
        try {
            size_t used = 0;
            const std::string num(in.substr(start, pos - start));
            v.number = std::stod(num, &used);
            if (used != num.size() || !std::isfinite(v.number)) { fail = true; return v; }
        } catch (...) { fail = true; return v; }
        v.type = Json::Type::Number;
        return v;
    }
};

inline std::string lower(std::string_view v) {
    std::string out(v);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}
inline bool contains(std::string_view hay, std::string_view needle) {
    return hay.find(needle) != std::string_view::npos;
}
inline std::string jsonText(const Json& node, const char* key) {
    const Json* v = node.find(key);
    return (v && v->type == Json::Type::String) ? v->str : std::string{};
}

struct Candidate {
    LhmReading reading;
    int priority = 100;  // lower = preferred
    bool plausible = false;
};

// CPU priority: AMD Tctl/Tdie and Intel Package are the package-level
// values that matter for the safety stop; per-core values rank lower.
inline int cpuPriority(const std::string& idLower, const std::string& nameLower) {
    if (contains(nameLower, "tctl") || contains(nameLower, "tdie")) return 0;
    if (contains(nameLower, "cpu package") || nameLower == "package") return 1;
    if (contains(nameLower, "core max")) return 2;
    if (contains(nameLower, "core average") || contains(nameLower, "cpu core")) return 3;
    if (contains(nameLower, "die") || contains(nameLower, "cpu")) return 4;
    if (contains(idLower, "/amdcpu/") || contains(idLower, "/intelcpu/")) return 5;
    return 6;
}
inline int gpuPriority(const std::string& idLower, const std::string& nameLower) {
    if (contains(nameLower, "hot spot") || contains(nameLower, "hotspot") ||
        contains(nameLower, "junction")) return 0;
    if (contains(nameLower, "gpu core") || nameLower == "gpu") return 1;
    if (contains(nameLower, "gpu")) return 2;
    if (contains(idLower, "gpu")) return 3;
    return 4;
}

inline void collectSensors(const Json& node, const std::string& ancestorHardwareId,
                           const std::string& ancestorHardwareName,
                           std::vector<Candidate>& cpu,
                           std::vector<Candidate>& gpu, size_t& seen,
                           std::vector<LhmSensorInfo>& all) {
    if (node.type == Json::Type::Array) {
        for (const auto& child : node.array)
            collectSensors(child, ancestorHardwareId, ancestorHardwareName,
                           cpu, gpu, seen, all);
        return;
    }
    if (node.type != Json::Type::Object) return;
    std::string hardwareId = jsonText(node, "HardwareId");
    std::string hardwareName = ancestorHardwareName;
    if (!hardwareId.empty()) hardwareName = jsonText(node, "Text");
    if (hardwareId.empty()) hardwareId = ancestorHardwareId;
    const std::string sensorId = [&] {
        std::string id = jsonText(node, "SensorId");
        if (id.empty()) id = jsonText(node, "Identifier");
        return id;
    }();
    const std::string type = lower(jsonText(node, "Type"));
    const std::string name = jsonText(node, "Text");
    const bool isTemperature =
        type == "temperature" || contains(lower(sensorId), "/temperature/");
    if (isTemperature && !sensorId.empty()) {
        ++seen;
        double value = -1.0;
        bool parsed = false;
        const Json* raw = node.find("RawValue");
        const Json* val = node.find("Value");
        if (raw && raw->type == Json::Type::Number) { value = raw->number; parsed = true; }
        else if (val && val->type == Json::Type::Number) { value = val->number; parsed = true; }
        else if (val && val->type == Json::Type::String) parsed = parseTemperatureText(val->str, value);
        else if (raw && raw->type == Json::Type::String) parsed = parseTemperatureText(raw->str, value);
        Candidate cand;
        cand.reading.sensorId = sensorId;
        cand.reading.sensorName = name.empty() ? sensorId : name;
        cand.reading.valueC = parsed ? value : -1.0;
        cand.plausible = parsed && plausibleTemperatureC(value);
        cand.reading.valid = cand.plausible;
        const std::string idLower = lower(sensorId);
        const std::string hwLower = lower(hardwareId);
        const std::string nameLower = lower(name);
        const std::string hwNameLower = lower(hardwareName);
        const bool isCpu = contains(idLower, "/amdcpu/") || contains(idLower, "/intelcpu/") ||
                           contains(hwLower, "/amdcpu/") || contains(hwLower, "/intelcpu/");
        // Integrated AMD GPUs appear as /gpu-amd/0 (newer LHM) or
        // /amdgpu/0; NVIDIA as /gpu-nvidia/0, Intel as /gpu-intel/0.
        // A sensor literally named "GPU ..." under graphics hardware
        // also counts. The CPU package sensor must never become "GPU".
        const bool isGpu = !isCpu &&
            (contains(idLower, "gpu") || contains(hwLower, "gpu") ||
             contains(hwNameLower, "radeon") ||
             contains(hwNameLower, "geforce") ||
             contains(hwNameLower, "graphics") ||
             nameLower.rfind("gpu", 0) == 0);
        LhmSensorInfo info;
        info.sensorId = sensorId;
        info.sensorName = cand.reading.sensorName;
        info.hardwareId = hardwareId;
        info.hardwareName = hardwareName;
        info.valueC = cand.reading.valueC;
        info.plausible = cand.plausible;
        info.classification = isCpu ? "CPU" : (isGpu ? "GPU" : "sonstige");
        all.push_back(info);
        if (isCpu) {
            cand.priority = cpuPriority(idLower, nameLower);
            cpu.push_back(cand);
        } else if (isGpu) {
            cand.priority = gpuPriority(idLower, nameLower);
            gpu.push_back(cand);
        }
    }
    if (const Json* children = node.find("Children"))
        collectSensors(*children, hardwareId, hardwareName, cpu, gpu, seen, all);
    // Some LHM variants nest hardware below other keys; Children is the
    // documented shape, so other keys are deliberately not traversed.
}

inline void pickBest(const std::vector<Candidate>& candidates,
                     const std::string& manualSensorId,
                     LhmReading& out, LhmStatus& status) {
    out = LhmReading{};
    if (candidates.empty()) { status = LhmStatus::NoSensor; return; }
    const Candidate* best = nullptr;
    if (!manualSensorId.empty()) {
        for (const auto& c : candidates)
            if (c.reading.sensorId == manualSensorId) { best = &c; break; }
        if (!best) { status = LhmStatus::NoSensor; return; }
    } else {
        for (const auto& c : candidates) {
            if (!c.plausible) continue;
            if (!best || c.priority < best->priority ||
                (c.priority == best->priority && c.reading.valueC > best->reading.valueC))
                best = &c;
        }
        if (!best) {
            // Sensors exist but none plausible: keep the best-ranked one
            // for display, still invalid (fail-closed).
            best = &candidates.front();
            for (const auto& c : candidates)
                if (c.priority < best->priority) best = &c;
            out = best->reading;
            out.valid = false;
            status = LhmStatus::InvalidValue;
            return;
        }
    }
    out = best->reading;
    status = best->plausible ? LhmStatus::Ok : LhmStatus::InvalidValue;
    out.valid = best->plausible;
}

}  // namespace detail

// Parse a full LHM data.json body. manualCpuSensorId/manualGpuSensorId
// (exact SensorId, empty = automatic) implement the manual selection.
inline LhmResult parseLhmDataJson(std::string_view body,
                                  const std::string& manualCpuSensorId = {},
                                  const std::string& manualGpuSensorId = {}) {
    LhmResult result;
    if (body.empty() || body.size() > kMaxLhmJsonBytes) {
        result.cpuStatus = result.gpuStatus = LhmStatus::ParseError;
        return result;
    }
    detail::JsonParser parser{body};
    const detail::Json root = parser.parseValue();
    parser.ws();
    if (parser.fail || parser.pos != body.size()) {
        result.cpuStatus = result.gpuStatus = LhmStatus::ParseError;
        return result;
    }
    std::vector<detail::Candidate> cpu, gpu;
    detail::collectSensors(root, {}, {}, cpu, gpu,
                           result.temperatureSensorsSeen,
                           result.allTemperatureSensors);
    detail::pickBest(cpu, manualCpuSensorId, result.cpu, result.cpuStatus);
    detail::pickBest(gpu, manualGpuSensorId, result.gpu, result.gpuStatus);
    // Manual selection may name any delivered sensor (e.g. an integrated
    // GPU sensor LHM exposes under an unexpected id/name). Honour the
    // exact id from the full list; plausibility still applies.
    auto manualFromAll = [&](const std::string& id, LhmReading& out,
                             LhmStatus& status) {
        if (id.empty() || status == LhmStatus::Ok) return;
        for (const auto& info : result.allTemperatureSensors) {
            if (info.sensorId != id) continue;
            out.valid = info.plausible;
            out.valueC = info.valueC;
            out.sensorId = info.sensorId;
            out.sensorName = info.sensorName;
            status = info.plausible ? LhmStatus::Ok
                                    : LhmStatus::InvalidValue;
            return;
        }
    };
    manualFromAll(manualCpuSensorId, result.cpu, result.cpuStatus);
    manualFromAll(manualGpuSensorId, result.gpu, result.gpuStatus);
    return result;
}

}  // namespace kn
