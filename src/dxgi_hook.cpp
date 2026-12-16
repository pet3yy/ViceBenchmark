#include "dxgi_hook.h"

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "psapi.lib")

namespace vb {

namespace {

using PresentFn  = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);

void**     g_vtable          = nullptr;
PresentFn  g_origPresent     = nullptr;
Present1Fn g_origPresent1    = nullptr;
bool       g_hookInstalled   = false;

double     g_qpcToMs         = 0.0;
std::atomic<bool>     g_samplingActive{false}; // false during normal gameplay -> 1-branch passthrough!
std::atomic<uint64_t> g_totalPresents{0};
std::atomic<bool>     g_recording{false};
std::atomic<int>      g_currentScene{0};

// On-demand sample buffer (allocated only while a benchmark session runs; 0 MB during normal gameplay).
constexpr size_t kMaxSamples = 180000;
std::atomic<FrameSample*> g_samples{nullptr};
std::atomic<size_t>       g_sampleCount{0};
std::atomic<int64_t>      g_recordStartQpc{0};
std::atomic<int64_t>      g_lastPresentQpc{0};

// Rolling ring buffer of last 120 frametimes for live HUD / sparkline.
constexpr int kRingSize = 120;
float                 g_ring[kRingSize] = {};
std::atomic<uint32_t> g_ringHead{0};
std::atomic<float>    g_lastFtMs{0.0f};

// Cached adapter info & VRAM/RAM telemetry
std::mutex     g_infoMutex;
AdapterInfo    g_adapterInfo;
IDXGIAdapter3* g_adapter3 = nullptr;
MemoryStats    g_memStats{};

// Prevent double counting if Present calls Present1 internally on the same thread.
thread_local int tl_presentDepth = 0;

static inline int64_t queryQpc() {
    LARGE_INTEGER li;
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

static void onFramePresented(IDXGISwapChain* swapChain) {
    int64_t now = queryQpc();
    int64_t prev = g_lastPresentQpc.exchange(now, std::memory_order_relaxed);
    g_totalPresents.fetch_add(1, std::memory_order_relaxed);

    if (prev == 0) {
        return;
    }

    double dtMs = static_cast<double>(now - prev) * g_qpcToMs;
    if (dtMs <= 0.001 || dtMs > 10000.0) {
        return;
    }

    float ft = static_cast<float>(dtMs);
    g_lastFtMs.store(ft, std::memory_order_relaxed);
    uint32_t idx = g_ringHead.fetch_add(1, std::memory_order_relaxed);
    g_ring[idx % kRingSize] = ft;

    // Update resolution from swapchain if not yet known
    if (swapChain && g_adapterInfo.width == 0) {
        DXGI_SWAP_CHAIN_DESC desc{};
        if (SUCCEEDED(swapChain->GetDesc(&desc))) {
            std::lock_guard<std::mutex> lk(g_infoMutex);
            g_adapterInfo.width  = static_cast<int>(desc.BufferDesc.Width);
            g_adapterInfo.height = static_cast<int>(desc.BufferDesc.Height);
        }
    }

    FrameSample* buf = g_samples.load(std::memory_order_acquire);
    if (g_recording.load(std::memory_order_acquire) && buf) {
        int64_t startQpc = g_recordStartQpc.load(std::memory_order_relaxed);
        if (startQpc == 0) {
            g_recordStartQpc.compare_exchange_strong(startQpc, now, std::memory_order_relaxed);
            startQpc = now;
        }
        size_t pos = g_sampleCount.fetch_add(1, std::memory_order_relaxed);
        if (pos < kMaxSamples) {
            buf[pos].elapsedMs   = static_cast<double>(now - startQpc) * g_qpcToMs;
            buf[pos].frametimeMs = ft;
            buf[pos].sceneIndex  = g_currentScene.load(std::memory_order_relaxed);
        }
    }
}

HRESULT STDMETHODCALLTYPE hookedPresent(IDXGISwapChain* self, UINT syncInterval, UINT flags) {
    // Zero-overhead fast path during normal gameplay (1 predicted branch, no QPC, no atomics)
    if (!g_samplingActive.load(std::memory_order_relaxed)) {
        return g_origPresent(self, syncInterval, flags);
    }
    tl_presentDepth++;
    HRESULT hr = g_origPresent(self, syncInterval, flags);
    tl_presentDepth--;
    if (tl_presentDepth == 0 && !(flags & DXGI_PRESENT_TEST)) {
        onFramePresented(self);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE hookedPresent1(IDXGISwapChain1* self, UINT syncInterval, UINT flags,
                                         const DXGI_PRESENT_PARAMETERS* params) {
    if (!g_samplingActive.load(std::memory_order_relaxed)) {
        return g_origPresent1(self, syncInterval, flags, params);
    }
    tl_presentDepth++;
    HRESULT hr = g_origPresent1(self, syncInterval, flags, params);
    tl_presentDepth--;
    if (tl_presentDepth == 0 && !(flags & DXGI_PRESENT_TEST)) {
        onFramePresented(self);
    }
    return hr;
}

static bool patchVtableSlot(void** vtable, size_t index, void* newFn, void** outOrig) {
    DWORD oldProt = 0;
    if (!VirtualProtect(&vtable[index], sizeof(void*), PAGE_READWRITE, &oldProt)) {
        return false;
    }
    if (outOrig) {
        *outOrig = vtable[index];
    }
    vtable[index] = newFn;
    DWORD dummy = 0;
    VirtualProtect(&vtable[index], sizeof(void*), oldProt, &dummy);
    return true;
}

static std::string wideToUtf8(const wchar_t* w) {
    if (!w || !w[0]) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

bool dxgiHookInit() {
    if (g_hookInstalled) return true;

    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    g_qpcToMs = 1000.0 / static_cast<double>(freq.QuadPart);

    // Sample buffer is allocated lazily in dxgiBeginSession() so idle RAM usage is 0 MB.

    // Create a hidden dummy window for a temporary D3D12 swap chain to discover the exact DXGI vtable.
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = DefWindowProcW;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ViceBenchmarkDummyDXGI";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                                0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    IDXGIFactory4*      factory = nullptr;
    IDXGIAdapter1*      adapter = nullptr;
    ID3D12Device*       device  = nullptr;
    ID3D12CommandQueue* queue   = nullptr;
    IDXGISwapChain1*    sc1     = nullptr;

    bool ok = false;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        // Query primary hardware adapter info
        for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                {
                    std::lock_guard<std::mutex> lk(g_infoMutex);
                    g_adapterInfo.gpuName         = wideToUtf8(desc.Description);
                    g_adapterInfo.dedicatedVramMB = desc.DedicatedVideoMemory / (1024ull * 1024ull);
                    if (!g_adapter3) {
                        adapter->QueryInterface(IID_PPV_ARGS(&g_adapter3));
                    }
                }
                break;
            }
            adapter->Release();
            adapter = nullptr;
        }

        if (SUCCEEDED(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
            D3D12_COMMAND_QUEUE_DESC qdesc{};
            qdesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            if (SUCCEEDED(device->CreateCommandQueue(&qdesc, IID_PPV_ARGS(&queue)))) {
                DXGI_SWAP_CHAIN_DESC1 scDesc{};
                scDesc.Width       = 128;
                scDesc.Height      = 128;
                scDesc.Format      = DXGI_FORMAT_R8G8B8A8_UNORM;
                scDesc.SampleDesc  = {1, 0};
                scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                scDesc.BufferCount = 2;
                scDesc.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;

                if (SUCCEEDED(factory->CreateSwapChainForHwnd(queue, hwnd, &scDesc, nullptr, nullptr, &sc1))) {
                    void** vtable = *reinterpret_cast<void***>(sc1);
                    if (vtable) {
                        void* origP  = nullptr;
                        void* origP1 = nullptr;
                        // IDXGISwapChain::Present = vtable[8], IDXGISwapChain1::Present1 = vtable[22]
                        bool pOk  = patchVtableSlot(vtable, 8,  reinterpret_cast<void*>(&hookedPresent),  &origP);
                        bool p1Ok = patchVtableSlot(vtable, 22, reinterpret_cast<void*>(&hookedPresent1), &origP1);
                        if (pOk) {
                            g_vtable        = vtable;
                            g_origPresent   = reinterpret_cast<PresentFn>(origP);
                            g_origPresent1  = p1Ok ? reinterpret_cast<Present1Fn>(origP1) : nullptr;
                            g_hookInstalled = true;
                            ok              = true;
                        }
                    }
                }
            }
        }
    }

    if (sc1)     sc1->Release();
    if (queue)   queue->Release();
    if (device)  device->Release();
    if (adapter) adapter->Release();
    if (factory) factory->Release();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return ok;
}

void dxgiHookShutdown() {
    g_recording.store(false, std::memory_order_release);
    g_samplingActive.store(false, std::memory_order_release);
    if (g_hookInstalled && g_vtable) {
        if (g_origPresent) {
            patchVtableSlot(g_vtable, 8, reinterpret_cast<void*>(g_origPresent), nullptr);
        }
        if (g_origPresent1) {
            patchVtableSlot(g_vtable, 22, reinterpret_cast<void*>(g_origPresent1), nullptr);
        }
        g_hookInstalled = false;
        g_vtable        = nullptr;
    }
    Sleep(20);
    FrameSample* old = g_samples.exchange(nullptr, std::memory_order_acq_rel);
    delete[] old;
    {
        std::lock_guard<std::mutex> lk(g_infoMutex);
        if (g_adapter3) {
            g_adapter3->Release();
            g_adapter3 = nullptr;
        }
    }
}

void dxgiBeginSession() {
    if (!g_samples.load(std::memory_order_acquire)) {
        g_samples.store(new FrameSample[kMaxSamples], std::memory_order_release);
    }
    g_lastPresentQpc.store(0, std::memory_order_relaxed);
    g_ringHead.store(0, std::memory_order_relaxed);
    g_totalPresents.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_infoMutex);
        g_memStats = {};
    }
    g_samplingActive.store(true, std::memory_order_release);
    dxgiSampleMemory();
}

void dxgiEndSession() {
    g_recording.store(false, std::memory_order_release);
    g_samplingActive.store(false, std::memory_order_release);
    Sleep(15); // let any in-flight Present exit
    FrameSample* old = g_samples.exchange(nullptr, std::memory_order_acq_rel);
    delete[] old;
}

bool dxgiHookActive() {
    return g_hookInstalled && (!g_samplingActive.load(std::memory_order_relaxed) ||
                               g_totalPresents.load(std::memory_order_relaxed) > 5);
}

uint64_t dxgiTotalPresents() {
    return g_totalPresents.load(std::memory_order_relaxed);
}

float dxgiLastFrametimeMs() {
    return g_lastFtMs.load(std::memory_order_relaxed);
}

float dxgiRecentAvgFps() {
    uint32_t head = g_ringHead.load(std::memory_order_relaxed);
    int count = head < kRingSize ? static_cast<int>(head) : kRingSize;
    if (count < 2) return 0.0f;
    double sum = 0.0;
    int window = count < 30 ? count : 30;
    for (int i = 0; i < window; ++i) {
        uint32_t idx = (head - 1 - static_cast<uint32_t>(i)) % kRingSize;
        sum += g_ring[idx];
    }
    double avgMs = sum / window;
    return avgMs > 0.01 ? static_cast<float>(1000.0 / avgMs) : 0.0f;
}

float dxgiRecentLow1PctFps() {
    uint32_t head = g_ringHead.load(std::memory_order_relaxed);
    int count = head < kRingSize ? static_cast<int>(head) : kRingSize;
    if (count < 10) return 0.0f;
    float tmp[kRingSize];
    for (int i = 0; i < count; ++i) {
        uint32_t idx = (head - 1 - static_cast<uint32_t>(i)) % kRingSize;
        tmp[i] = g_ring[idx];
    }
    std::sort(tmp, tmp + count);
    // 99th percentile index (worst 1% frametime)
    int p99Idx = static_cast<int>(std::floor(0.99 * static_cast<double>(count - 1)));
    if (p99Idx < 0) p99Idx = 0;
    if (p99Idx >= count) p99Idx = count - 1;
    float p99Ms = tmp[p99Idx];
    return p99Ms > 0.01f ? (1000.0f / p99Ms) : 0.0f;
}

void dxgiCopyRecentFrametimes(float* out, int maxCount, int& outCount) {
    uint32_t head = g_ringHead.load(std::memory_order_relaxed);
    int avail = head < kRingSize ? static_cast<int>(head) : kRingSize;
    int n = avail < maxCount ? avail : maxCount;
    outCount = n;
    for (int i = 0; i < n; ++i) {
        // oldest to newest
        uint32_t idx = (head - static_cast<uint32_t>(n) + static_cast<uint32_t>(i)) % kRingSize;
        out[i] = g_ring[idx];
    }
}

void dxgiResetRecording() {
    g_recording.store(false, std::memory_order_release);
    g_sampleCount.store(0, std::memory_order_relaxed);
    g_recordStartQpc.store(0, std::memory_order_relaxed);
}

void dxgiResumeRecording(int sceneIndex) {
    g_currentScene.store(sceneIndex, std::memory_order_relaxed);
    g_recording.store(true, std::memory_order_release);
}

void dxgiPauseRecording() {
    g_recording.store(false, std::memory_order_release);
}

void dxgiStopRecording() {
    g_recording.store(false, std::memory_order_release);
}

void dxgiRecordFallbackFrame(int sceneIndex) {
    if (dxgiHookActive()) return; // DXGI Present is already recording real frames!
    if (g_qpcToMs == 0.0) {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        g_qpcToMs = 1000.0 / static_cast<double>(freq.QuadPart);
    }
    if (!g_samples.load(std::memory_order_acquire)) {
        g_samples.store(new FrameSample[kMaxSamples], std::memory_order_release);
    }
    g_currentScene.store(sceneIndex, std::memory_order_relaxed);
    onFramePresented(nullptr);
}

std::vector<FrameSample> dxgiTakeRecordedSamples() {
    size_t n = g_sampleCount.load(std::memory_order_acquire);
    if (n > kMaxSamples) n = kMaxSamples;
    std::vector<FrameSample> out;
    FrameSample* buf = g_samples.load(std::memory_order_acquire);
    if (buf && n > 0) {
        out.assign(buf, buf + n);
    }
    return out;
}

void dxgiSampleMemory() {
    uint64_t curVram = 0, budget = 0, curRam = 0;

    {
        std::lock_guard<std::mutex> lk(g_infoMutex);
        if (g_adapter3) {
            DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
            if (SUCCEEDED(g_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                curVram = vmi.CurrentUsage / (1024ull * 1024ull);
                budget  = vmi.Budget       / (1024ull * 1024ull);
            }
        }
    }

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        curRam = pmc.WorkingSetSize / (1024ull * 1024ull);
    }

    std::lock_guard<std::mutex> lk(g_infoMutex);
    g_memStats.currentVramMB = curVram;
    g_memStats.vramBudgetMB  = budget;
    g_memStats.currentRamMB  = curRam;
    if (curVram > g_memStats.peakVramMB) g_memStats.peakVramMB = curVram;
    if (curRam  > g_memStats.peakRamMB)  g_memStats.peakRamMB  = curRam;
}

MemoryStats dxgiGetMemoryStats() {
    std::lock_guard<std::mutex> lk(g_infoMutex);
    return g_memStats;
}

AdapterInfo dxgiGetAdapterInfo() {
    std::lock_guard<std::mutex> lk(g_infoMutex);
    return g_adapterInfo;
}

} // namespace vb
