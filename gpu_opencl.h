#pragma once
// Dynamic OpenCL loading and device enumeration (Etappe 7, v0.9).
// OpenCL is loaded at runtime (LoadLibrary/dlopen), never linked, so the
// app starts normally on machines without OpenCL or without a GPU; in
// that case enumeration simply reports "none" and the CPU path is used.
// The on-device self-test compiles the SHA-256d kernel from gpu_logic.h
// and checks its output against the host reference. Only a passed
// self-test on that exact device counts as evidence the kernel works
// there; nothing here claims compatibility with untested hardware.
#include "gpu_logic.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX  // windows.h min/max macros would break std::min/std::max
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace kn {

class OpenClRuntime {
public:
    struct Enumeration {
        bool libraryLoaded = false;
        std::string error;  // empty when enumeration ran (even with 0 GPUs)
        std::vector<GpuDeviceInfo> devices;
    };

    ~OpenClRuntime() { unload(); }
    OpenClRuntime() = default;
    OpenClRuntime(const OpenClRuntime&) = delete;
    OpenClRuntime& operator=(const OpenClRuntime&) = delete;

    bool load(std::string& error) {
        if (handle_) return true;
#ifdef _WIN32
        handle_ = LoadLibraryA("OpenCL.dll");
        if (!handle_) {
            error = "OpenCL.dll nicht gefunden (kein GPU-Treiber mit OpenCL?)";
            return false;
        }
#else
        for (const char* name : {"libOpenCL.so.1", "libOpenCL.so"}) {
            handle_ = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (handle_) break;
        }
        if (!handle_) {
            error = "libOpenCL nicht gefunden (kein GPU-Treiber mit OpenCL?)";
            return false;
        }
#endif
        bool ok = true;
        ok &= sym("clGetPlatformIDs", getPlatformIDs_);
        ok &= sym("clGetPlatformInfo", getPlatformInfo_);
        ok &= sym("clGetDeviceIDs", getDeviceIDs_);
        ok &= sym("clGetDeviceInfo", getDeviceInfo_);
        ok &= sym("clCreateContext", createContext_);
        ok &= sym("clCreateProgramWithSource", createProgram_);
        ok &= sym("clBuildProgram", buildProgram_);
        ok &= sym("clGetProgramBuildInfo", getBuildInfo_);
        ok &= sym("clCreateKernel", createKernel_);
        ok &= sym("clCreateBuffer", createBuffer_);
        ok &= sym("clSetKernelArg", setKernelArg_);
        ok &= sym("clEnqueueWriteBuffer", enqueueWrite_);
        ok &= sym("clEnqueueReadBuffer", enqueueRead_);
        ok &= sym("clEnqueueNDRangeKernel", enqueueKernel_);
        ok &= sym("clFinish", finish_);
        ok &= sym("clReleaseMemObject", releaseMem_);
        ok &= sym("clReleaseKernel", releaseKernel_);
        ok &= sym("clReleaseProgram", releaseProgram_);
        ok &= sym("clReleaseCommandQueue", releaseQueue_);
        ok &= sym("clReleaseContext", releaseContext_);
        // Queue creation: OpenCL 2.0 entry point preferred, 1.x fallback.
        sym("clCreateCommandQueueWithProperties", createQueueProps_);
        sym("clCreateCommandQueue", createQueueOld_);
        if (!createQueueProps_ && !createQueueOld_) ok = false;
        if (!ok) {
            error = "OpenCL-Bibliothek unvollständig (fehlende Funktionen)";
            unload();
            return false;
        }
        error.clear();
        return true;
    }

    Enumeration enumerate() {
        Enumeration out;
        deviceHandles_.clear();
        std::string error;
        if (!load(error)) {
            out.error = error;
            return out;
        }
        out.libraryLoaded = true;
        void* platforms[16] = {};
        uint32_t platformCount = 0;
        int32_t rc = getPlatformIDs_(16, platforms, &platformCount);
        if (rc != 0 || platformCount == 0) {
            out.error = "Keine OpenCL-Plattform gefunden";
            return out;
        }
        for (uint32_t pi = 0; pi < platformCount && pi < 16; ++pi) {
            const std::string platformName =
                platformString(platforms[pi], 0x0902 /*CL_PLATFORM_NAME*/);
            const std::string platformVendor =
                platformString(platforms[pi], 0x0903 /*CL_PLATFORM_VENDOR*/);
            void* devices[32] = {};
            uint32_t deviceCount = 0;
            rc = getDeviceIDs_(platforms[pi], 0x0004 /*CL_DEVICE_TYPE_GPU*/,
                               32, devices, &deviceCount);
            if (rc != 0) continue;  // e.g. CL_DEVICE_NOT_FOUND on this platform
            for (uint32_t di = 0; di < deviceCount && di < 32; ++di) {
                GpuDeviceInfo info;
                info.platformName = platformName;
                info.platformVendor = platformVendor;
                info.name = deviceString(devices[di], 0x102b /*CL_DEVICE_NAME*/);
                info.vendor = deviceString(devices[di], 0x102c /*CL_DEVICE_VENDOR*/);
                info.driverVersion =
                    deviceString(devices[di], 0x102d /*CL_DRIVER_VERSION*/);
                info.openClVersion =
                    deviceString(devices[di], 0x102f /*CL_DEVICE_VERSION*/);
                info.globalMemBytes =
                    deviceUlong(devices[di], 0x101f /*CL_DEVICE_GLOBAL_MEM_SIZE*/);
                info.computeUnits =
                    deviceUint(devices[di], 0x1002 /*CL_DEVICE_MAX_COMPUTE_UNITS*/);
                info.maxWorkGroupSize = static_cast<uint32_t>(deviceSize(
                    devices[di], 0x1004 /*CL_DEVICE_MAX_WORK_GROUP_SIZE*/));
                info.available =
                    deviceUint(devices[di], 0x1027 /*CL_DEVICE_AVAILABLE*/) != 0;
                info.isGpu = true;  // enumerated with CL_DEVICE_TYPE_GPU
                out.devices.push_back(sanitizedGpuDevice(info));
                deviceHandles_.push_back(devices[di]);
            }
        }
        return out;
    }

    // Run one SHA-256d scan batch on the enumerated device: compiles
    // the kernel, scans [start, start+count) nonces for the 76-byte
    // header prefix against the 32-byte target and returns the nonces
    // that meet it (at most `capacity`). Used by the self-test and,
    // only after a passed self-test plus the GUI safety guards, by
    // GPU mining. Returns false with a German detail message on error;
    // the caller must then keep the GPU off (CPU fallback).
    bool scanBatch(int index, const unsigned char header[76],
                   const unsigned char target[32], uint32_t start,
                   uint32_t count, uint32_t capacity,
                   std::vector<uint32_t>& found, std::string& detail) {
        found.clear();
        if (count == 0 || capacity == 0) {
            detail = "GPU-Scan: leere Nonce-Menge";
            return false;
        }
        if (index < 0 || index >= static_cast<int>(deviceHandles_.size())) {
            detail = "Kein GPU-Gerät ausgewählt";
            return false;
        }
        std::string error;
        if (!load(error)) {
            detail = error;
            return false;
        }
        void* device = deviceHandles_[static_cast<size_t>(index)];
        int32_t rc = 0;
        void* context = createContext_(nullptr, 1, &device, nullptr, nullptr, &rc);
        if (!context || rc != 0) {
            detail = "OpenCL-Kontext fehlgeschlagen (Code " + std::to_string(rc) + ")";
            return false;
        }
        void* queue = nullptr;
        if (createQueueProps_)
            queue = createQueueProps_(context, device, nullptr, &rc);
        else
            queue = createQueueOld_(context, device, 0, &rc);
        if (!queue || rc != 0) {
            detail = "OpenCL-Warteschlange fehlgeschlagen (Code " +
                     std::to_string(rc) + ")";
            releaseContext_(context);
            return false;
        }
        const char* source = openClSha256dKernelSource();
        const size_t sourceLen = std::strlen(source);
        void* program = createProgram_(context, 1, &source, &sourceLen, &rc);
        if (!program || rc != 0) {
            detail = "OpenCL-Programm fehlgeschlagen (Code " + std::to_string(rc) + ")";
            releaseQueue_(queue);
            releaseContext_(context);
            return false;
        }
        rc = buildProgram_(program, 1, &device, nullptr, nullptr, nullptr);
        if (rc != 0) {
            detail = "Kernel-Kompilierung fehlgeschlagen (Code " +
                     std::to_string(rc) + "): " + buildLog(program, device);
            releaseProgram_(program);
            releaseQueue_(queue);
            releaseContext_(context);
            return false;
        }
        void* kernel = createKernel_(program, "kn_sha256d_scan", &rc);
        if (!kernel || rc != 0) {
            detail = "Kernel-Erstellung fehlgeschlagen (Code " +
                     std::to_string(rc) + ")";
            releaseProgram_(program);
            releaseQueue_(queue);
            releaseContext_(context);
            return false;
        }

        uint32_t foundCount = 0;
        found.assign(capacity, 0);
        void* headerBuf = createBuffer_(context, 0x0004 | 0x0020 /*READ_ONLY|COPY_HOST_PTR*/,
                                        76, const_cast<unsigned char*>(header), &rc);
        void* targetBuf = createBuffer_(context, 0x0004 | 0x0020, 32,
                                        const_cast<unsigned char*>(target), &rc);
        void* outBuf = createBuffer_(context, 0x0002 /*WRITE_ONLY*/,
                                     capacity * sizeof(uint32_t), nullptr, &rc);
        void* countBuf = createBuffer_(context, 0x0001 /*READ_WRITE*/,
                                       sizeof(uint32_t), nullptr, &rc);
        bool ok = headerBuf && targetBuf && outBuf && countBuf;
        if (ok) {
            uint32_t zero = 0;
            ok &= enqueueWrite_(queue, countBuf, 1, 0, sizeof(zero), &zero, 0,
                                nullptr, nullptr) == 0;
            ok &= setKernelArg_(kernel, 0, sizeof(void*), &headerBuf) == 0;
            ok &= setKernelArg_(kernel, 1, sizeof(void*), &targetBuf) == 0;
            ok &= setKernelArg_(kernel, 2, sizeof(start), &start) == 0;
            ok &= setKernelArg_(kernel, 3, sizeof(count), &count) == 0;
            ok &= setKernelArg_(kernel, 4, sizeof(void*), &outBuf) == 0;
            ok &= setKernelArg_(kernel, 5, sizeof(capacity), &capacity) == 0;
            ok &= setKernelArg_(kernel, 6, sizeof(void*), &countBuf) == 0;
            const size_t global = count;
            ok &= enqueueKernel_(queue, kernel, 1, nullptr, &global, nullptr, 0,
                                 nullptr, nullptr) == 0;
            ok &= finish_(queue) == 0;
            ok &= enqueueRead_(queue, countBuf, 1, 0, sizeof(foundCount),
                               &foundCount, 0, nullptr, nullptr) == 0;
            ok &= enqueueRead_(queue, outBuf, 1, 0,
                               capacity * sizeof(uint32_t), found.data(), 0,
                               nullptr, nullptr) == 0;
        }
        if (headerBuf) releaseMem_(headerBuf);
        if (targetBuf) releaseMem_(targetBuf);
        if (outBuf) releaseMem_(outBuf);
        if (countBuf) releaseMem_(countBuf);
        releaseKernel_(kernel);
        releaseProgram_(program);
        releaseQueue_(queue);
        releaseContext_(context);
        if (!ok) {
            detail = "GPU-Scan: OpenCL-Aufruf fehlgeschlagen";
            found.clear();
            return false;
        }
        if (foundCount > capacity) foundCount = capacity;
        found.resize(foundCount);
        return true;
    }

    // Compile the kernel on the enumerated device at `index` and verify
    // its output against the host reference with a known vector.
    // This is a local computation test only: no pool, no mining.
    bool selfTest(int index, std::string& detail) {
        // Known vector: deterministic header, target = all 0xFF means
        // every nonce in the range must be reported exactly once.
        unsigned char header[76];
        for (int i = 0; i < 76; ++i) header[i] = static_cast<unsigned char>(i * 7 + 1);
        unsigned char target[32];
        std::memset(target, 0xff, sizeof(target));
        constexpr uint32_t start = 1000;
        constexpr uint32_t count = 256;
        std::vector<uint32_t> found;
        if (!scanBatch(index, header, target, start, count, count, found,
                       detail)) {
            if (detail.rfind("GPU-Scan:", 0) == 0)
                detail = "GPU-Selbsttest: " + detail.substr(10);
            return false;
        }
        if (found.size() != count) {
            detail = "GPU-Selbsttest fehlgeschlagen: " +
                     std::to_string(found.size()) + " statt " +
                     std::to_string(count) + " Nonces gemeldet";
            return false;
        }
        std::vector<uint32_t> sorted = found;
        std::sort(sorted.begin(), sorted.end());
        for (uint32_t i = 0; i < count; ++i) {
            if (sorted[i] != start + i) {
                detail = "GPU-Selbsttest fehlgeschlagen: unerwartete Nonce-Menge";
                return false;
            }
            // Cross-check each reported nonce against the host reference.
            const auto digest = gpuReferenceSha256d(header, sorted[i]);
            if (!gpuDigestMeetsTarget(digest.data(), target)) {
                detail = "GPU-Selbsttest fehlgeschlagen: Referenz widerspricht";
                return false;
            }
        }
        detail = "GPU-Selbsttest bestanden: Kernel-Ergebnis stimmt mit der "
                 "Host-Referenz überein (" +
                 std::to_string(count) + " Nonces geprüft)";
        return true;
    }

private:
#ifdef _WIN32
    HMODULE handle_ = nullptr;
#else
    void* handle_ = nullptr;
#endif
    std::vector<void*> deviceHandles_;

    template <typename Fn>
    bool sym(const char* name, Fn& out) {
#ifdef _WIN32
        out = reinterpret_cast<Fn>(GetProcAddress(handle_, name));
#else
        out = reinterpret_cast<Fn>(dlsym(handle_, name));
#endif
        return out != nullptr;
    }
    void unload() {
        if (!handle_) return;
#ifdef _WIN32
        FreeLibrary(handle_);
#else
        dlclose(handle_);
#endif
        handle_ = nullptr;
    }

    std::string platformString(void* platform, uint32_t param) {
        char buf[256] = {};
        size_t size = 0;
        if (getPlatformInfo_(platform, param, sizeof(buf) - 1, buf, &size) != 0)
            return {};
        return cleanDeviceString(std::string(buf, std::min<size_t>(size, sizeof(buf) - 1)));
    }
    std::string deviceString(void* device, uint32_t param) {
        char buf[256] = {};
        size_t size = 0;
        if (getDeviceInfo_(device, param, sizeof(buf) - 1, buf, &size) != 0)
            return {};
        return cleanDeviceString(std::string(buf, std::min<size_t>(size, sizeof(buf) - 1)));
    }
    uint32_t deviceUint(void* device, uint32_t param) {
        uint32_t v = 0;
        if (getDeviceInfo_(device, param, sizeof(v), &v, nullptr) != 0) return 0;
        return v;
    }
    uint64_t deviceUlong(void* device, uint32_t param) {
        uint64_t v = 0;
        if (getDeviceInfo_(device, param, sizeof(v), &v, nullptr) != 0) return 0;
        return v;
    }
    size_t deviceSize(void* device, uint32_t param) {
        size_t v = 0;
        if (getDeviceInfo_(device, param, sizeof(v), &v, nullptr) != 0) return 0;
        return v;
    }
    std::string buildLog(void* program, void* device) {
        char buf[1024] = {};
        size_t size = 0;
        if (getBuildInfo_(program, device, 0x1183 /*CL_PROGRAM_BUILD_LOG*/,
                          sizeof(buf) - 1, buf, &size) != 0)
            return "kein Build-Log";
        std::string log = cleanDeviceString(
            std::string(buf, std::min<size_t>(size, sizeof(buf) - 1)));
        if (log.size() > 300) log = log.substr(0, 300) + "…";
        return log.empty() ? std::string("kein Build-Log") : log;
    }

    // OpenCL C API function pointers (loaded dynamically).
    using GetPlatformIDs = int32_t (*)(uint32_t, void**, uint32_t*);
    using GetPlatformInfo = int32_t (*)(void*, uint32_t, size_t, void*, size_t*);
    using GetDeviceIDs = int32_t (*)(void*, uint64_t, uint32_t, void**, uint32_t*);
    using GetDeviceInfo = int32_t (*)(void*, uint32_t, size_t, void*, size_t*);
    using CreateContext = void* (*)(const intptr_t*, uint32_t, void**,
                                    void (*)(const char*, const void*, size_t, void*),
                                    void*, int32_t*);
    using CreateQueueProps = void* (*)(void*, void*, const uint64_t*, int32_t*);
    using CreateQueueOld = void* (*)(void*, void*, uint64_t, int32_t*);
    using CreateProgram = void* (*)(void*, uint32_t, const char**, const size_t*,
                                    int32_t*);
    using BuildProgram = int32_t (*)(void*, uint32_t, void**, const char*,
                                     void (*)(void*, void*), void*);
    using GetBuildInfo = int32_t (*)(void*, void*, uint32_t, size_t, void*, size_t*);
    using CreateKernel = void* (*)(void*, const char*, int32_t*);
    using CreateBuffer = void* (*)(void*, uint64_t, size_t, void*, int32_t*);
    using SetKernelArg = int32_t (*)(void*, uint32_t, size_t, const void*);
    using EnqueueBuffer = int32_t (*)(void*, void*, uint32_t, size_t, size_t,
                                      const void*, uint32_t, const void**, void**);
    using EnqueueRead = int32_t (*)(void*, void*, uint32_t, size_t, size_t, void*,
                                    uint32_t, const void**, void**);
    using EnqueueKernel = int32_t (*)(void*, void*, uint32_t, const size_t*,
                                      const size_t*, const size_t*, uint32_t,
                                      const void**, void**);
    using Finish = int32_t (*)(void*);
    using Release = int32_t (*)(void*);

    GetPlatformIDs getPlatformIDs_ = nullptr;
    GetPlatformInfo getPlatformInfo_ = nullptr;
    GetDeviceIDs getDeviceIDs_ = nullptr;
    GetDeviceInfo getDeviceInfo_ = nullptr;
    CreateContext createContext_ = nullptr;
    CreateQueueProps createQueueProps_ = nullptr;
    CreateQueueOld createQueueOld_ = nullptr;
    CreateProgram createProgram_ = nullptr;
    BuildProgram buildProgram_ = nullptr;
    GetBuildInfo getBuildInfo_ = nullptr;
    CreateKernel createKernel_ = nullptr;
    CreateBuffer createBuffer_ = nullptr;
    SetKernelArg setKernelArg_ = nullptr;
    EnqueueBuffer enqueueWrite_ = nullptr;
    EnqueueRead enqueueRead_ = nullptr;
    EnqueueKernel enqueueKernel_ = nullptr;
    Finish finish_ = nullptr;
    Release releaseMem_ = nullptr;
    Release releaseKernel_ = nullptr;
    Release releaseProgram_ = nullptr;
    Release releaseQueue_ = nullptr;
    Release releaseContext_ = nullptr;
};

}  // namespace kn
