#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vb {

struct FrameSample {
    double elapsedMs;    // ms since measurement start
    float  frametimeMs;  // delta from previous frame in ms
    int    sceneIndex;   // which scene this frame belongs to
};

struct AdapterInfo {
    std::string gpuName;
    uint64_t    dedicatedVramMB = 0;
    int         width = 0;
    int         height = 0;
};

// Initialize DXGI SwapChain Present/Present1 vtable hook.
// Safe to call from a background init or script thread (NOT DllMain).
bool dxgiHookInit();

// Restore original vtable pointers (safe for ViceHook hot-reload / unload).
void dxgiHookShutdown();

// Returns true if DXGI Present hook is installed AND has observed frames.
bool dxgiHookActive();

// Returns total Present calls observed since hook init (for live verification).
uint64_t dxgiTotalPresents();

// Returns the latest smoothed FPS, live rolling 1% Low FPS, & last frametime (ms) from DXGI Present.
float dxgiLastFrametimeMs();
float dxgiRecentAvgFps();
float dxgiRecentLow1PctFps();

// Copy the last N frametimes (ms) for drawing the live sparkline graph.
void dxgiCopyRecentFrametimes(float* out, int maxCount, int& outCount);

// Enable/disable Present sampling & allocate/free the sample buffer on demand.
// When inactive (normal gameplay), hookedPresent is a 1-branch passthrough (~0.3ns, 0 MB RAM).
void dxgiBeginSession();
void dxgiEndSession();

// Start/pause/resume/stop recording frames into the benchmark sample buffer.
void dxgiResetRecording();
void dxgiResumeRecording(int sceneIndex);
void dxgiPauseRecording();
void dxgiStopRecording();

// Record a fallback sample from the script tick thread if DXGI hook is inactive.
void dxgiRecordFallbackFrame(int sceneIndex);

// Retrieve recorded samples after stopping.
std::vector<FrameSample> dxgiTakeRecordedSamples();

struct MemoryStats {
    uint64_t currentVramMB = 0;
    uint64_t peakVramMB    = 0;
    uint64_t vramBudgetMB  = 0;
    uint64_t currentRamMB  = 0;
    uint64_t peakRamMB     = 0;
};

// Sample current VRAM & Process RAM (call at ~4 Hz during benchmark; updates session peaks).
void dxgiSampleMemory();
MemoryStats dxgiGetMemoryStats();

// Query GPU adapter name, VRAM, and current game window resolution.
AdapterInfo dxgiGetAdapterInfo();

} // namespace vb
