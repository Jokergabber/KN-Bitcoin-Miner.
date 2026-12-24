#pragma once
// Platform CPU detection feeding kn::CpuInfo (see hardware_logic.h).
// x86/x64: CPUID for vendor, brand string and feature bits.
// Windows: physical cores via GetLogicalProcessorInformationEx.
// Linux: /proc/cpuinfo parsing (pure logic, unit-tested).
// Anything unknown stays 0/empty instead of being guessed.
#include "hardware_logic.h"
#include <thread>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define KN_X86 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX  // windows.h min/max macros would break std::min/std::max
#endif
#include <windows.h>
#include <vector>
#elif defined(__linux__)
#include <fstream>
#include <sstream>
#endif

namespace kn {

#ifdef KN_X86
namespace detail {
inline void cpuidRegs(unsigned leaf, unsigned subleaf, unsigned regs[4]) {
#if defined(_MSC_VER)
    __cpuidex(reinterpret_cast<int*>(regs), static_cast<int>(leaf),
              static_cast<int>(subleaf));
#else
    __cpuid_count(leaf, subleaf, regs[0], regs[1], regs[2], regs[3]);
#endif
}
inline std::string regsToString(const unsigned regs[4], const int* order, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) {
        const unsigned r = regs[order[i]];
        for (int b = 0; b < 4; ++b) {
            const char c = static_cast<char>((r >> (8 * b)) & 0xff);
            if (c) out += c;
        }
    }
    return out;
}
inline std::string trimmed(std::string s) {
    const size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}
}  // namespace detail
#endif

inline CpuInfo detectCpu() {
    CpuInfo info;
    const unsigned logical = std::thread::hardware_concurrency();
    if (logical > 0) info.logicalThreads = static_cast<int>(logical);

#if defined(__linux__)
    std::ifstream in("/proc/cpuinfo");
    if (in) {
        std::stringstream ss;
        ss << in.rdbuf();
        CpuInfo parsed = parseCpuInfo(ss.str());
        if (!parsed.vendor.empty()) info.vendor = parsed.vendor;
        if (!parsed.model.empty()) info.model = parsed.model;
        if (parsed.physicalCores > 0) info.physicalCores = parsed.physicalCores;
        if (parsed.logicalThreads > 0 && info.logicalThreads == 0)
            info.logicalThreads = parsed.logicalThreads;
        info.features = parsed.features;
    }
#endif

#ifdef KN_X86
    unsigned regs[4] = {0, 0, 0, 0};
    detail::cpuidRegs(0, 0, regs);
    const unsigned maxLeaf = regs[0];
    {
        const int order[3] = {1, 3, 2};  // EBX, EDX, ECX
        std::string vendor = detail::trimmed(detail::regsToString(regs, order, 3));
        if (!vendor.empty()) info.vendor = vendor;
    }
    if (maxLeaf >= 1) {
        detail::cpuidRegs(1, 0, regs);
        const unsigned ecx = regs[2], edx = regs[3];
        info.features.sse2 = (edx >> 26) & 1;
        info.features.ssse3 = (ecx >> 9) & 1;
        info.features.sse41 = (ecx >> 19) & 1;
        const bool osxsave = (ecx >> 27) & 1;
        bool avxUsable = false;
#if defined(_MSC_VER)
        if (osxsave) avxUsable = (_xgetbv(0) & 0x6) == 0x6;
#else
        if (osxsave) {
            unsigned eax = 0, edx2 = 0;
            __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx2) : "c"(0));
            avxUsable = (eax & 0x6) == 0x6;
        }
#endif
        info.features.avx = avxUsable && ((ecx >> 28) & 1);
        if (maxLeaf >= 7) {
            detail::cpuidRegs(7, 0, regs);
            const unsigned ebx = regs[1];
            info.features.avx2 = info.features.avx && ((ebx >> 5) & 1);
            info.features.bmi2 = (ebx >> 8) & 1;
            info.features.shaNi = (ebx >> 29) & 1;
        }
    }
    detail::cpuidRegs(0x80000000u, 0, regs);
    if (regs[0] >= 0x80000004u) {
        std::string brand;
        for (unsigned leaf = 0x80000002u; leaf <= 0x80000004u; ++leaf) {
            detail::cpuidRegs(leaf, 0, regs);
            const int order[4] = {0, 1, 2, 3};
            brand += detail::regsToString(regs, order, 4);
        }
        brand = detail::trimmed(brand);
        if (!brand.empty()) info.model = brand;
    }
#endif

#ifdef _WIN32
    // Physical cores: count RelationProcessorCore records.
    DWORD bytes = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bytes);
    if (bytes > 0) {
        std::vector<unsigned char> buffer(bytes);
        auto* first = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
            buffer.data());
        if (GetLogicalProcessorInformationEx(RelationProcessorCore, first,
                                             &bytes)) {
            int cores = 0;
            unsigned char* p = buffer.data();
            unsigned char* end = p + bytes;
            while (p < end) {
                auto* rec =
                    reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(p);
                if (rec->Size == 0) break;
                if (rec->Relationship == RelationProcessorCore) ++cores;
                p += rec->Size;
            }
            if (cores > 0) info.physicalCores = cores;
        }
    }
#endif
    return info;
}

}  // namespace kn
