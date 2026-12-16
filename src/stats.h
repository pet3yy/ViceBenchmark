#pragma once
#include "dxgi_hook.h"
#include <string>
#include <vector>

namespace vb {

struct FrametimeStats {
    size_t frameCount      = 0;
    double durationSec     = 0.0;
    double avgFps          = 0.0;
    double medianFps       = 0.0;
    double low1PctFps      = 0.0; // 1000 / p99_ms
    double low01PctFps     = 0.0; // 1000 / p99.9_ms
    double avgMs           = 0.0;
    double medianMs        = 0.0;
    double p95Ms           = 0.0;
    double p99Ms           = 0.0;
    double p999Ms          = 0.0;
    double minMs           = 0.0;
    double maxMs           = 0.0;
    size_t hitchesOver33ms = 0;
    size_t hitchesOver50ms = 0;
    size_t hitchesOver100ms = 0;
    double smoothFramePct  = 0.0; // % of frames within smooth pacing threshold (<= max(p50*1.5, p50+4ms))
    char   stabilityGrade  = '-'; // S / A / B / C / D
};

struct VodkaSettings {
    std::string consoleProfile; // e.g. "Series S" / "Series X"
    std::string rtMode;         // e.g. "Hardware RT" / "Off"
    std::string upscaler;       // e.g. "DLSS" / "FSR" / "XeSS" / "TAAU"
    std::string upscalerMode;   // e.g. "Quality" / "Balanced" / "Native"
    std::string frameGen;       // e.g. "Off" / "DLSS 2x" / "FSR 2x"
    std::string summary;        // single compact line for UI / Discord
};

struct SceneResult {
    int            sceneIndex = 0;
    std::string    sceneName;
    FrametimeStats stats;
};

struct BenchmarkReport {
    std::string              timestamp;
    std::string              timingSource; // "DXGI Present" or "Script Tick (fallback)"
    AdapterInfo              adapter;
    std::string              cpuName;
    int                      cpuThreads = 0;
    uint64_t                 ramGB      = 0;
    MemoryStats              memory;
    VodkaSettings            vodka;
    int                      passes     = 1;
    bool                     quickMode  = false;
    FrametimeStats           overall;
    std::vector<SceneResult> scenes;
    std::string              jsonPath;
    std::string              csvPath;
    std::string              htmlPath;
    std::string              pngPath;
};

// Detect active VODKA graphics/profile settings from launcher-config.json, settings.ini & LARP_* env vars.
VodkaSettings detectVodkaSettings(const std::string& modsDir);

// Compute stats from a list of frametimes in milliseconds.
FrametimeStats computeStats(const std::vector<float>& frametimesMs);

// Build full overall + per-scene report from recorded samples.
BenchmarkReport buildReport(const std::vector<FrameSample>& samples,
                            const std::vector<std::string>& sceneNames,
                            const std::string& timingSource,
                            const AdapterInfo& adapter,
                            const MemoryStats& memory,
                            const std::string& modsDir,
                            int passes,
                            bool quickMode);

// Save JSON summary and per-frame CSV into resultsDir. Updates report.jsonPath & report.csvPath.
bool saveReportFiles(BenchmarkReport& report,
                     const std::vector<FrameSample>& samples,
                     const std::vector<std::string>& sceneNames,
                     const std::string& resultsDir);

// Load the overall stats of the most recent benchmark_*.json in resultsDir (for A/B delta comparison).
bool loadLatestSavedOverallStats(const std::string& resultsDir, FrametimeStats& outStats, std::string& outTimestamp);

} // namespace vb
