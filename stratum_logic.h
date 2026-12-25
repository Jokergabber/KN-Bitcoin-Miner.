#pragma once
// Pure, Qt-free Stratum V1 message logic (Etappe 12, v1.0.1).
//
// Why this exists (Kevin's real pool test, 2026-12-25): the GUI only
// logged "Subscribe-Antwort ungueltig oder unerwartet" and reconnected
// forever. The old inline parser in main.cpp was stricter than real
// pools: it dropped string request IDs, counted "error":false as an
// error, sent mining.subscribe with empty params (some pools reject
// that), required the exact reply id, and had no tolerance for
// asynchronous notifications or server requests arriving before the
// subscribe reply. The local mock was too well-behaved to catch that.
//
// This header parses one Stratum line tolerantly but bounded, classifies
// it (response / notification / server request), extracts subscribe and
// authorize results in the shapes real pools send, and redacts secrets
// for the debug log. Framing (fragmented / several lines per packet,
// CRLF) stays in kn::LineBuffer (qa_logic.h) and is tested there and
// in test_stratum_logic.cpp.
#include "lhm_logic.h"  // bounded detail::Json parser, reused
#include "mining_logic.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kn {

using StratumJson = detail::Json;

enum class StratumKind {
    Invalid,        // not a usable JSON object
    Response,       // result/error answer to one of our requests
    Notification,   // method without (or with null) id, e.g. mining.notify
    ServerRequest,  // method with an id, e.g. client.get_version
};

struct StratumMessage {
    StratumKind kind = StratumKind::Invalid;
    bool hasId = false;
    bool idIsString = false;
    int64_t id = 0;          // numeric id, or numeric value of a string id
    std::string idText;      // original string id (empty for numeric)
    std::string method;      // notifications / server requests
    bool hasResult = false;
    StratumJson result;
    bool hasError = false;   // real error only (not null/false/""/[])
    std::string errorText;   // human readable, bounded
    bool hasParams = false;
    StratumJson params;      // usually an array
    std::string problem;     // German reason when kind == Invalid
};

namespace detail {

inline bool parseIdValue(const Json& v, StratumMessage& m) {
    if (v.type == Json::Type::Null) return true;  // no id
    if (v.type == Json::Type::Number) {
        if (!std::isfinite(v.number) || v.number != std::floor(v.number) ||
            v.number < -9e15 || v.number > 9e15)
            return false;
        m.hasId = true;
        m.id = static_cast<int64_t>(v.number);
        return true;
    }
    if (v.type == Json::Type::String) {
        if (v.str.size() > 64) return false;
        m.hasId = true;
        m.idIsString = true;
        m.idText = v.str;
        // Numeric string ids ("1") match our numeric request ids.
        try {
            size_t used = 0;
            const long long n = std::stoll(v.str, &used);
            m.id = (used == v.str.size()) ? n : -1;
        } catch (...) {
            m.id = -1;
        }
        return true;
    }
    return false;
}

// "error":null, false, "" and [] all mean "no error" at real pools.
inline bool errorPresent(const Json& v, std::string& text) {
    switch (v.type) {
        case Json::Type::Null: return false;
        case Json::Type::Bool: return v.boolean;
        case Json::Type::String:
            if (v.str.empty()) return false;
            text = v.str;
            return true;
        case Json::Type::Array: {
            if (v.array.empty()) return false;
            // [code, "message", data]
            std::string code, msg;
            if (v.array[0].type == Json::Type::Number)
                code = std::to_string(static_cast<long long>(v.array[0].number));
            else if (v.array[0].type == Json::Type::String)
                code = v.array[0].str;
            if (v.array.size() > 1 && v.array[1].type == Json::Type::String)
                msg = v.array[1].str;
            text = msg.empty() ? code
                   : code.empty() ? msg
                                  : ("[" + code + "] " + msg);
            if (text.empty()) text = "Pool meldet einen Fehler (ohne Text)";
            return true;
        }
        case Json::Type::Object: {
            const Json* msg = v.find("message");
            if (!msg) msg = v.find("msg");
            const Json* code = v.find("code");
            std::string c, t;
            if (code && code->type == Json::Type::Number)
                c = std::to_string(static_cast<long long>(code->number));
            else if (code && code->type == Json::Type::String)
                c = code->str;
            if (msg && msg->type == Json::Type::String) t = msg->str;
            text = t.empty() ? c : (c.empty() ? t : ("[" + c + "] " + t));
            if (text.empty()) text = "Pool meldet einen Fehler (ohne Text)";
            return true;
        }
        case Json::Type::Number:
            if (v.number == 0) return false;
            text = "Fehlercode " +
                   std::to_string(static_cast<long long>(v.number));
            return true;
    }
    return false;
}

inline bool jsonInt(const Json& v, int64_t& out) {
    if (v.type == Json::Type::Number && std::isfinite(v.number) &&
        v.number == std::floor(v.number) && v.number >= -9e15 &&
        v.number <= 9e15) {
        out = static_cast<int64_t>(v.number);
        return true;
    }
    if (v.type == Json::Type::String && !v.str.empty() && v.str.size() <= 20) {
        try {
            size_t used = 0;
            const long long n = std::stoll(v.str, &used);
            if (used == v.str.size()) { out = n; return true; }
        } catch (...) {
        }
    }
    return false;
}

inline bool jsonDouble(const Json& v, double& out) {
    if (v.type == Json::Type::Number && std::isfinite(v.number)) {
        out = v.number;
        return true;
    }
    if (v.type == Json::Type::String && !v.str.empty() && v.str.size() <= 40) {
        try {
            size_t used = 0;
            const double d = std::stod(v.str, &used);
            if (used == v.str.size() && std::isfinite(d)) { out = d; return true; }
        } catch (...) {
        }
    }
    return false;
}

}  // namespace detail

// Parse one complete Stratum line (without the newline). Tolerant where
// real pools differ, strict where safety matters (sizes, types).
inline StratumMessage parseStratumLine(std::string_view line) {
    StratumMessage m;
    // Trim whitespace / stray CR.
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t' ||
                             line.front() == '\r' || line.front() == '\n'))
        line.remove_prefix(1);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' ||
                             line.back() == '\r' || line.back() == '\n'))
        line.remove_suffix(1);
    if (line.empty()) { m.problem = "leere Zeile"; return m; }
    if (line.size() > 65536) { m.problem = "Zeile zu lang (>64 KiB)"; return m; }
    detail::JsonParser parser{line};
    const detail::Json root = parser.parseValue();
    parser.ws();
    if (parser.fail || parser.pos != line.size() ||
        root.type != detail::Json::Type::Object) {
        m.problem = "kein gültiges JSON-Objekt";
        return m;
    }
    if (const detail::Json* id = root.find("id")) {
        if (!detail::parseIdValue(*id, m)) {
            m.problem = "ungültiger Typ der Request-ID";
            return m;
        }
    }
    if (const detail::Json* method = root.find("method")) {
        if (method->type == detail::Json::Type::String &&
            !method->str.empty() && method->str.size() <= 128)
            m.method = method->str;
        else if (method->type != detail::Json::Type::Null) {
            m.problem = "ungültiger Methodenname";
            return m;
        }
    }
    if (const detail::Json* result = root.find("result")) {
        m.hasResult = true;
        m.result = *result;
    }
    if (const detail::Json* error = root.find("error"))
        m.hasError = detail::errorPresent(*error, m.errorText);
    if (m.errorText.size() > 300) m.errorText.resize(300);
    if (const detail::Json* params = root.find("params")) {
        if (params->type == detail::Json::Type::Array) {
            if (params->array.size() > 64) {
                m.problem = "zu viele Parameter";
                return m;
            }
            m.hasParams = true;
            m.params = *params;
        } else if (params->type == detail::Json::Type::Object) {
            m.hasParams = true;
            m.params = *params;
        } else if (params->type != detail::Json::Type::Null) {
            // Single scalar param (some pools): wrap into an array.
            m.hasParams = true;
            m.params.type = detail::Json::Type::Array;
            m.params.array.push_back(*params);
        }
    }
    if (!m.method.empty())
        m.kind = m.hasId ? StratumKind::ServerRequest
                         : StratumKind::Notification;
    else if (m.hasResult || m.hasError || m.hasId)
        m.kind = StratumKind::Response;
    else
        m.problem = "weder Methode noch Ergebnis";
    return m;
}

// --- subscribe result -------------------------------------------------------
struct SubscribeInfo {
    bool ok = false;
    std::string extranonce1Hex;  // normalised lower-case, even length
    int extranonce2Size = 0;
    std::string problem;         // German reason when !ok
};

namespace detail {

inline bool normaliseExtranonce1(const Json& v, std::string& out,
                                 std::string& problem) {
    out.clear();
    if (v.type == Json::Type::Null) return true;  // some pools: empty
    if (v.type == Json::Type::Number) {
        int64_t n = 0;
        if (!jsonInt(v, n) || n < 0) {
            problem = "ExtraNonce1 ist keine gültige Zahl";
            return false;
        }
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%llx", static_cast<long long>(n));
        out = buf;
        if (out.size() % 2) out = "0" + out;
        return true;
    }
    if (v.type != Json::Type::String) {
        problem = "ExtraNonce1 fehlt oder hat einen ungültigen Typ";
        return false;
    }
    std::string s = v.str;
    if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0) s.erase(0, 2);
    if (s.size() > 64) {
        problem = "ExtraNonce1 ist zu lang";
        return false;
    }
    if (s.size() % 2) s = "0" + s;  // odd hex: left-pad one nibble
    if (!validHex(s, -1)) {
        problem = "ExtraNonce1 ist kein gültiges Hex";
        return false;
    }
    out = lower(s);
    return true;
}

inline bool extranonce2SizeValue(const Json& v, int& out,
                                 std::string& problem) {
    int64_t n = 0;
    if (!jsonInt(v, n)) {
        problem = "ExtraNonce2-Größe fehlt oder ist keine Zahl";
        return false;
    }
    if (n < 1 || n > 32) {
        problem = "ExtraNonce2-Größe außerhalb 1..32: " + std::to_string(n);
        return false;
    }
    out = static_cast<int>(n);
    return true;
}

}  // namespace detail

// Accept the subscribe-result shapes real Stratum V1 pools send:
//  [[[method,session],...], extranonce1, extranonce2_size]  (standard)
//  [null, extranonce1, size], [extranonce1, size],
//  {"extranonce1":..., "extranonce2_size":...} (and spelling variants),
//  extranonce1 with 0x/upper-case/odd length, size as string.
inline SubscribeInfo parseSubscribeResult(const StratumJson& result) {
    SubscribeInfo info;
    using JT = detail::Json::Type;
    if (result.type == JT::Array) {
        const auto& a = result.array;
        if (a.size() >= 3) {
            if (!detail::normaliseExtranonce1(a[1], info.extranonce1Hex,
                                              info.problem))
                return info;
            if (!detail::extranonce2SizeValue(a[2], info.extranonce2Size,
                                              info.problem))
                return info;
            info.ok = true;
            return info;
        }
        if (a.size() == 2) {
            if (!detail::normaliseExtranonce1(a[0], info.extranonce1Hex,
                                              info.problem))
                return info;
            if (!detail::extranonce2SizeValue(a[1], info.extranonce2Size,
                                              info.problem))
                return info;
            info.ok = true;
            return info;
        }
        info.problem = "Subscribe-Ergebnis hat zu wenige Elemente (" +
                       std::to_string(a.size()) + ", erwartet 3)";
        return info;
    }
    if (result.type == JT::Object) {
        const detail::Json* en1 = result.find("extranonce1");
        if (!en1) en1 = result.find("extraNonce1");
        if (!en1) en1 = result.find("extranonce_1");
        const detail::Json* size = result.find("extranonce2_size");
        if (!size) size = result.find("extraNonce2Size");
        if (!size) size = result.find("extranonce2size");
        if (!en1 || !size) {
            info.problem = "Subscribe-Ergebnis (Objekt) ohne "
                           "extranonce1/extranonce2_size";
            return info;
        }
        if (!detail::normaliseExtranonce1(*en1, info.extranonce1Hex,
                                          info.problem))
            return info;
        if (!detail::extranonce2SizeValue(*size, info.extranonce2Size,
                                          info.problem))
            return info;
        info.ok = true;
        return info;
    }
    if (result.type == JT::Bool && !result.boolean)
        info.problem = "Pool hat Subscribe mit result=false abgelehnt";
    else if (result.type == JT::Null)
        info.problem = "Pool hat Subscribe ohne Ergebnis beantwortet "
                       "(result=null) – Host/Port/TLS und Stratum V1 prüfen";
    else
        info.problem = "Subscribe-Ergebnis hat einen unerwarteten Typ";
    return info;
}

// Authorize succeeds with result=true; tolerate "true"/1 and a
// non-empty result object/array without an error. result=false/null
// or any error means failure.
inline bool authorizeSucceeded(const StratumMessage& m) {
    if (m.hasError || !m.hasResult) return false;
    using JT = detail::Json::Type;
    switch (m.result.type) {
        case JT::Bool: return m.result.boolean;
        case JT::Number: return m.result.number != 0;
        case JT::String: {
            const std::string s = detail::lower(m.result.str);
            return s == "true" || s == "ok" || s == "success";
        }
        case JT::Array: return !m.result.array.empty();
        case JT::Object: return !m.result.object.empty();
        case JT::Null: return false;
    }
    return false;
}

// mining.set_difficulty params: [difficulty] (number or numeric string).
inline bool parseDifficultyParams(const StratumMessage& m, double& out) {
    if (!m.hasParams || m.params.type != detail::Json::Type::Array ||
        m.params.array.empty())
        return false;
    return detail::jsonDouble(m.params.array[0], out);
}

// mining.set_extranonce params: [extranonce1, extranonce2_size].
inline bool parseSetExtranonceParams(const StratumMessage& m,
                                     SubscribeInfo& info) {
    info = SubscribeInfo{};
    if (!m.hasParams || m.params.type != detail::Json::Type::Array ||
        m.params.array.size() < 2) {
        info.problem = "set_extranonce ohne [extranonce1, Größe]";
        return false;
    }
    if (!detail::normaliseExtranonce1(m.params.array[0],
                                      info.extranonce1Hex, info.problem))
        return false;
    if (!detail::extranonce2SizeValue(m.params.array[1],
                                      info.extranonce2Size, info.problem))
        return false;
    info.ok = true;
    return true;
}

// --- debug-log redaction ----------------------------------------------------
// Mask a worker/wallet for logs: keep a short prefix/suffix only.
inline std::string maskWorker(std::string_view worker) {
    if (worker.size() <= 10) return "***";
    return std::string(worker.substr(0, 6)) + "…" +
           std::string(worker.substr(worker.size() - 4));
}

// Replace every occurrence of a secret (pool password) in a log line.
inline std::string redactSecret(std::string_view text,
                                std::string_view secret) {
    std::string out(text);
    if (secret.size() < 2) return out;  // e.g. default password "x"
    size_t pos = 0;
    while ((pos = out.find(secret, pos)) != std::string::npos) {
        out.replace(pos, secret.size(), "***");
        pos += 3;
    }
    return out;
}

}  // namespace kn
