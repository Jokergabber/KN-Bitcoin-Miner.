#pragma once
// Pure, Qt-free wallet-address and first-setup validation (Etappe 9,
// v1.0 release candidate). Only PUBLIC Bitcoin addresses are accepted:
// Base58Check (P2PKH/P2SH, mainnet + testnet) and Bech32/Bech32m
// (BIP 173/350: SegWit v0 and Taproot v1). Private keys (WIF, xprv,
// raw hex), seed phrases and anything else secret-looking are rejected
// with a dedicated result so the GUI can warn clearly; nothing secret
// is ever stored by this code. Checksums are verified for real
// (double-SHA-256 for Base58Check, BCH polymod for Bech32/Bech32m).
#include "mining_logic.h"  // sha256d
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kn {

enum class WalletKind {
    Invalid,        // not a recognisable/valid public address
    PrivateKey,     // looks like a private key / seed: never enter this
    Base58P2pkh,    // 1... (mainnet) / m,n... (testnet)
    Base58P2sh,     // 3... (mainnet) / 2... (testnet)
    SegwitV0,       // bc1q... / tb1q... (Bech32)
    TaprootV1       // bc1p... / tb1p... (Bech32m)
};

struct WalletCheck {
    WalletKind kind = WalletKind::Invalid;
    bool mainnet = false;
    bool valid() const {
        return kind == WalletKind::Base58P2pkh ||
               kind == WalletKind::Base58P2sh ||
               kind == WalletKind::SegwitV0 ||
               kind == WalletKind::TaprootV1;
    }
};

namespace wallet_detail {

inline std::string trim(std::string_view v) {
    size_t b = 0, e = v.size();
    while (b < e && (v[b] == ' ' || v[b] == '\t')) ++b;
    while (e > b && (v[e - 1] == ' ' || v[e - 1] == '\t')) --e;
    return std::string(v.substr(b, e - b));
}

inline std::string lower(std::string v) {
    for (char& c : v)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return v;
}

// Base58 decode; empty result = invalid character / too long.
inline std::vector<unsigned char> base58Decode(std::string_view v) {
    static constexpr char alphabet[] =
        "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
    if (v.empty() || v.size() > 128) return {};
    std::vector<unsigned char> bytes(1, 0);
    for (char c : v) {
        int digit = -1;
        for (int i = 0; i < 58; ++i)
            if (alphabet[i] == c) { digit = i; break; }
        if (digit < 0) return {};
        int carry = digit;
        for (size_t i = 0; i < bytes.size(); ++i) {
            carry += 58 * bytes[i];
            bytes[i] = static_cast<unsigned char>(carry & 0xff);
            carry >>= 8;
        }
        while (carry) {
            bytes.push_back(static_cast<unsigned char>(carry & 0xff));
            carry >>= 8;
        }
    }
    size_t leadingZeros = 0;
    while (leadingZeros < v.size() && v[leadingZeros] == '1') ++leadingZeros;
    std::vector<unsigned char> out(leadingZeros, 0);
    for (size_t i = bytes.size(); i-- > 0;) {
        if (out.size() == leadingZeros && bytes[i] == 0 && i == bytes.size() - 1 &&
            leadingZeros > 0)
            continue;  // the initial zero byte is already counted
        out.push_back(bytes[i]);
    }
    if (out.size() > 64) return {};
    return out;
}

inline bool base58CheckValid(const std::vector<unsigned char>& raw) {
    if (raw.size() < 5) return false;
    const auto digest = sha256d(raw.data(), raw.size() - 4);
    for (int i = 0; i < 4; ++i)
        if (raw[raw.size() - 4 + static_cast<size_t>(i)] !=
            digest[static_cast<size_t>(i)])
            return false;
    return true;
}

// --- Bech32 / Bech32m (BIP 173 / BIP 350) -----------------------------------
inline uint32_t bech32Polymod(const std::vector<unsigned char>& values) {
    static constexpr uint32_t gen[5] = {0x3b6a57b2u, 0x26508e6du, 0x1ea119fau,
                                        0x3d4233ddu, 0x2a1462b3u};
    uint32_t chk = 1;
    for (unsigned char v : values) {
        const uint32_t top = chk >> 25;
        chk = ((chk & 0x1ffffffu) << 5) ^ v;
        for (int i = 0; i < 5; ++i)
            if ((top >> i) & 1u) chk ^= gen[i];
    }
    return chk;
}

inline bool convertBits(const std::vector<unsigned char>& in, int from, int to,
                        std::vector<unsigned char>& out) {
    int acc = 0, bits = 0;
    const int maxv = (1 << to) - 1;
    for (unsigned char v : in) {
        acc = (acc << from) | v;
        bits += from;
        while (bits >= to) {
            bits -= to;
            out.push_back(static_cast<unsigned char>((acc >> bits) & maxv));
        }
    }
    if (bits >= from) return false;                       // excess padding
    if (((acc << (to - bits)) & maxv) != 0) return false; // non-zero padding
    return true;
}

}  // namespace wallet_detail

// Classify and checksum-verify a candidate public Bitcoin address.
inline WalletCheck checkWalletAddress(std::string_view input) {
    WalletCheck out;
    const std::string v = wallet_detail::trim(input);
    if (v.empty() || v.size() > 128) return out;

    // Secret-looking input is rejected before anything else: seed
    // phrases (spaces), extended private keys, raw 64-hex private keys.
    if (v.find(' ') != std::string::npos ||
        v.find('\t') != std::string::npos) {
        out.kind = WalletKind::PrivateKey;  // e.g. a seed phrase
        return out;
    }
    const std::string lv = wallet_detail::lower(v);
    if (lv.rfind("xprv", 0) == 0 || lv.rfind("tprv", 0) == 0 ||
        lv.rfind("yprv", 0) == 0 || lv.rfind("zprv", 0) == 0) {
        out.kind = WalletKind::PrivateKey;
        return out;
    }
    if (v.size() == 64 && validHex(v, 64)) {
        out.kind = WalletKind::PrivateKey;  // raw private key hex
        return out;
    }

    // Bech32/Bech32m SegWit addresses.
    if (lv.rfind("bc1", 0) == 0 || lv.rfind("tb1", 0) == 0) {
        const bool mainnet = lv.rfind("bc1", 0) == 0;
        // BIP 173: either all-lower or all-upper, never mixed.
        bool hasLower = false, hasUpper = false;
        for (char c : v) {
            if (c >= 'a' && c <= 'z') hasLower = true;
            if (c >= 'A' && c <= 'Z') hasUpper = true;
        }
        if (hasLower && hasUpper) return out;
        const size_t sep = lv.rfind('1');
        if (sep == std::string::npos || sep < 1 || sep + 7 > lv.size())
            return out;
        const std::string hrp = lv.substr(0, sep);
        if (hrp != "bc" && hrp != "tb") return out;
        static constexpr char charset[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
        std::vector<unsigned char> data;
        for (size_t i = sep + 1; i < lv.size(); ++i) {
            int digit = -1;
            for (int k = 0; k < 32; ++k)
                if (charset[k] == lv[i]) { digit = k; break; }
            if (digit < 0) return out;
            data.push_back(static_cast<unsigned char>(digit));
        }
        if (data.size() < 6) return out;
        std::vector<unsigned char> values;
        for (char c : hrp) values.push_back(static_cast<unsigned char>(c >> 5));
        values.push_back(0);
        for (char c : hrp) values.push_back(static_cast<unsigned char>(c & 31));
        values.insert(values.end(), data.begin(), data.end());
        const uint32_t polymod = wallet_detail::bech32Polymod(values);
        const int witnessVersion = data[0];
        std::vector<unsigned char> program;
        if (!wallet_detail::convertBits(
                std::vector<unsigned char>(data.begin() + 1, data.end() - 6),
                5, 8, program))
            return out;
        if (witnessVersion == 0) {
            if (polymod != 1u) return out;  // Bech32 constant
            if (program.size() != 20 && program.size() != 32) return out;
            out.kind = WalletKind::SegwitV0;
        } else if (witnessVersion == 1) {
            if (polymod != 0x2bc830a3u) return out;  // Bech32m constant
            if (program.size() != 32) return out;
            out.kind = WalletKind::TaprootV1;
        } else {
            return out;  // future witness versions: not claimed as valid
        }
        out.mainnet = mainnet;
        return out;
    }

    // Base58Check addresses (and WIF private keys, which we reject).
    const auto raw = wallet_detail::base58Decode(v);
    if (raw.empty() || !wallet_detail::base58CheckValid(raw)) return out;
    const unsigned char version = raw[0];
    if (raw.size() == 25) {  // version + 20-byte hash + 4-byte checksum
        if (version == 0x00) { out.kind = WalletKind::Base58P2pkh; out.mainnet = true; }
        else if (version == 0x05) { out.kind = WalletKind::Base58P2sh; out.mainnet = true; }
        else if (version == 0x6f) { out.kind = WalletKind::Base58P2pkh; }
        else if (version == 0xc4) { out.kind = WalletKind::Base58P2sh; }
        return out;
    }
    // WIF private key: 0x80/0xef + 32-byte key (+ optional 0x01) + checksum.
    if ((version == 0x80 || version == 0xef) &&
        (raw.size() == 37 || raw.size() == 38)) {
        out.kind = WalletKind::PrivateKey;
        return out;
    }
    return out;
}

// Worker names: letters/digits/underscore/hyphen, 1..64 chars.
inline bool validWorkerName(std::string_view name) {
    if (name.empty() || name.size() > 64) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// Compose the Stratum worker string "wallet" or "wallet.workername".
// Empty result = invalid wallet or invalid worker name.
inline std::string composeWorker(std::string_view wallet,
                                 std::string_view workerName) {
    const std::string w = wallet_detail::trim(wallet);
    if (!checkWalletAddress(w).valid()) return {};
    if (workerName.empty()) return w;
    if (!validWorkerName(workerName)) return {};
    return w + "." + std::string(workerName);
}

enum class WorkerKind {
    Wallet,         // valid public address, optionally .workername
    Account,        // not a wallet (some pools use account.worker)
    InvalidWallet,  // looks like a wallet but checksum/format is wrong
    PrivateKey      // secret material: must never be used/stored
};

// Classify a full worker string as entered in the GUI.
inline WorkerKind classifyWorker(std::string_view input) {
    const std::string v = wallet_detail::trim(input);
    if (v.empty()) return WorkerKind::InvalidWallet;
    const size_t dot = v.find('.');
    const std::string head = dot == std::string::npos ? v : v.substr(0, dot);
    const std::string tail =
        dot == std::string::npos ? std::string() : v.substr(dot + 1);
    const WalletCheck check = checkWalletAddress(head);
    if (check.kind == WalletKind::PrivateKey) return WorkerKind::PrivateKey;
    if (check.valid()) {
        if (dot == std::string::npos) return WorkerKind::Wallet;
        return validWorkerName(tail) ? WorkerKind::Wallet
                                     : WorkerKind::InvalidWallet;
    }
    // Wallet-shaped but invalid (typo in the address/checksum)?
    const std::string lh = wallet_detail::lower(head);
    const bool walletShaped =
        lh.rfind("bc1", 0) == 0 || lh.rfind("tb1", 0) == 0 ||
        (head.size() >= 26 && head.size() <= 62 &&
         (head[0] == '1' || head[0] == '3' || head[0] == 'm' ||
          head[0] == 'n' || head[0] == '2'));
    if (walletShaped) return WorkerKind::InvalidWallet;
    // Plain account name (optionally account.worker): allowed, the GUI
    // only warns that payouts then depend on the pool account.
    if (validWorkerName(head) &&
        (dot == std::string::npos || validWorkerName(tail)))
        return WorkerKind::Account;
    return WorkerKind::InvalidWallet;
}

// --- first-setup validation -------------------------------------------------
struct SetupInput {
    std::string host;
    int port = 3333;
    bool tls = false;
    std::string wallet;
    std::string workerName;  // optional
};

// German, user-facing problems; empty = setup is complete and valid.
// Mining still only starts after the explicit start click in the GUI.
inline std::vector<std::string> validateSetup(const SetupInput& in) {
    std::vector<std::string> problems;
    const std::string host = wallet_detail::trim(in.host);
    if (host.empty()) {
        problems.push_back("Pool-Host fehlt (z. B. stratum.example.com).");
    } else {
        for (unsigned char c : host)
            if (c <= ' ' || c == 0x7f) {
                problems.push_back("Pool-Host enthält ungültige Zeichen.");
                break;
            }
        if (host.size() > 255)
            problems.push_back("Pool-Host ist zu lang.");
    }
    if (in.port < 1 || in.port > 65535)
        problems.push_back("Port muss zwischen 1 und 65535 liegen.");
    const WalletCheck check = checkWalletAddress(in.wallet);
    if (check.kind == WalletKind::PrivateKey)
        problems.push_back(
            "Das sieht nach einem privaten Schlüssel oder einer Seed-Phrase "
            "aus. Niemals hier eingeben – nur die öffentliche "
            "Bitcoin-Adresse (beginnt mit 1, 3, bc1q oder bc1p).");
    else if (!check.valid())
        problems.push_back(
            "Bitcoin-Adresse ungültig (Prüfsumme/Format). Bitte die "
            "öffentliche Adresse aus der Wallet kopieren und prüfen.");
    else if (!check.mainnet)
        problems.push_back(
            "Das ist eine Testnet-Adresse. Für echtes Mining wird eine "
            "Mainnet-Adresse gebraucht (1…, 3…, bc1q… oder bc1p…).");
    if (!in.workerName.empty() && !validWorkerName(in.workerName))
        problems.push_back(
            "Workername darf nur Buchstaben, Ziffern, _ und - enthalten "
            "(max. 64 Zeichen).");
    return problems;
}

// True when nothing usable is configured yet (first start): the GUI
// then offers the guided setup instead of a bare form.
inline bool needsSetup(std::string_view host, std::string_view worker) {
    return wallet_detail::trim(host).empty() ||
           wallet_detail::trim(worker).empty();
}

}  // namespace kn
