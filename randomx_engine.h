#pragma once
// RandomX engine wrapper (Etappe 14) around the official
// tevador/RandomX library (BSD-3-Clause, fetched pinned by CMake
// FetchContent, see CMakeLists.txt and README). Light mode uses the
// 256 MB cache; fast mode additionally builds the ~2 GB dataset
// (much faster hashing, more RAM, dataset init takes a while).
// Huge pages are tried and silently fall back to normal pages -
// they need OS privileges and must never block mining.
#include "monero_logic.h"
#include <randomx.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace kn {

class RandomXEngine {
public:
    RandomXEngine() = default;
    ~RandomXEngine() { release(); }
    RandomXEngine(const RandomXEngine&) = delete;
    RandomXEngine& operator=(const RandomXEngine&) = delete;

    // (Re)initialise for a seed_hash (32 bytes). Fast mode falls back
    // to light mode when the dataset cannot be allocated; `detail`
    // explains what happened in German for the GUI log.
    bool init(const unsigned char seed[32], bool fastMode, int initThreads,
              std::string& detail) {
        release();
        seedHex_ = toHex(seed, 32);
        const randomx_flags base = randomx_get_flags();
        // Try huge pages first, then plain allocation.
        for (int attempt = 0; attempt < 2; ++attempt) {
            const randomx_flags flags =
                attempt == 0 ? static_cast<randomx_flags>(
                                   base | RANDOMX_FLAG_LARGE_PAGES)
                             : base;
            cache_ = randomx_alloc_cache(flags);
            if (cache_) {
                flags_ = flags;
                break;
            }
        }
        if (!cache_) {
            detail = "RandomX-Cache konnte nicht angelegt werden "
                     "(Speicher?). Monero-Mining bleibt aus.";
            return false;
        }
        randomx_init_cache(cache_, seed, 32);
        fast_ = false;
        if (fastMode) {
            dataset_ = randomx_alloc_dataset(flags_);
            if (!dataset_ && (flags_ & RANDOMX_FLAG_LARGE_PAGES)) {
                // Dataset in huge pages failed: retry without, the
                // cache keeps its allocation flags.
                dataset_ = randomx_alloc_dataset(
                    static_cast<randomx_flags>(flags_ &
                                               ~RANDOMX_FLAG_LARGE_PAGES));
            }
            if (dataset_) {
                const unsigned long items = randomx_dataset_item_count();
                const int threads = std::max(1, std::min(initThreads, 32));
                std::vector<std::thread> workers;
                const unsigned long per =
                    (items + static_cast<unsigned long>(threads) - 1) /
                    static_cast<unsigned long>(threads);
                for (int t = 0; t < threads; ++t) {
                    const unsigned long start =
                        per * static_cast<unsigned long>(t);
                    if (start >= items) break;
                    const unsigned long count =
                        std::min(per, items - start);
                    workers.emplace_back([this, start, count] {
                        randomx_init_dataset(dataset_, cache_, start, count);
                    });
                }
                for (auto& w : workers) w.join();
                fast_ = true;
                detail = "RandomX Fast-Mode bereit (Dataset ~2 GB"
                         + std::string(flags_ & RANDOMX_FLAG_LARGE_PAGES
                                           ? ", Huge Pages"
                                           : "") +
                         ").";
            } else {
                detail = "RandomX-Dataset (~2 GB) konnte nicht angelegt "
                         "werden – Light-Mode (256 MB Cache, langsamer) "
                         "wird verwendet.";
            }
        } else {
            detail = "RandomX Light-Mode bereit (256 MB Cache). "
                     "Fast-Mode wäre schneller, braucht aber ~2 GB RAM.";
        }
        return true;
    }

    bool ready() const { return cache_ != nullptr; }
    bool fastMode() const { return fast_; }
    const std::string& seedHex() const { return seedHex_; }

    // One VM per mining thread. Caller owns the VM.
    randomx_vm* createVm() const {
        if (!cache_) return nullptr;
        randomx_flags flags = flags_;
        if (fast_)
            flags = static_cast<randomx_flags>(flags |
                                               RANDOMX_FLAG_FULL_MEM);
        randomx_vm* vm = randomx_create_vm(flags, cache_,
                                           fast_ ? dataset_ : nullptr);
        if (!vm && (flags & RANDOMX_FLAG_LARGE_PAGES)) {
            // Scratchpad huge pages unavailable: retry without.
            flags = static_cast<randomx_flags>(
                flags & ~RANDOMX_FLAG_LARGE_PAGES);
            vm = randomx_create_vm(flags, cache_,
                                   fast_ ? dataset_ : nullptr);
        }
        return vm;
    }

    static void hash(randomx_vm* vm, const unsigned char* input, size_t size,
                     unsigned char out[32]) {
        randomx_calculate_hash(vm, input, size, out);
    }

    // Official RandomX test vector (tevador/RandomX tests.cpp):
    // key "test key 000", input "This is a test".
    static bool selfTest(std::string& detail) {
        RandomXEngine engine;
        const char* key = "test key 000";
        // The test key is not a 32-byte seed; init the cache directly.
        engine.flags_ = randomx_get_flags();
        engine.cache_ = randomx_alloc_cache(engine.flags_);
        if (!engine.cache_) {
            detail = "RandomX-Selbsttest: Cache konnte nicht angelegt "
                     "werden.";
            return false;
        }
        randomx_init_cache(engine.cache_, key, std::strlen(key));
        randomx_vm* vm = engine.createVm();
        if (!vm) {
            detail = "RandomX-Selbsttest: VM konnte nicht erstellt werden.";
            return false;
        }
        unsigned char out[32];
        const char* input = "This is a test";
        hash(vm, reinterpret_cast<const unsigned char*>(input),
             std::strlen(input), out);
        randomx_destroy_vm(vm);
        const std::string got = toHex(out, 32);
        const bool ok =
            got == "639183aae1bf4c9a35884cb46b09cad9175f04efd7684e7262a0ac1"
                   "c2f0b4e3f";
        detail = ok ? "RandomX-Selbsttest bestanden (offizieller "
                      "Testvektor, Light-Mode)."
                    : "RandomX-Selbsttest FEHLGESCHLAGEN: " + got;
        return ok;
    }

private:
    void release() {
        if (dataset_) {
            randomx_release_dataset(dataset_);
            dataset_ = nullptr;
        }
        if (cache_) {
            randomx_release_cache(cache_);
            cache_ = nullptr;
        }
        fast_ = false;
        seedHex_.clear();
    }

    randomx_cache* cache_ = nullptr;
    randomx_dataset* dataset_ = nullptr;
    randomx_flags flags_ = RANDOMX_FLAG_DEFAULT;
    bool fast_ = false;
    std::string seedHex_;
};

}  // namespace kn
