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
    FrametimeStats           overall;
    std::vector<SceneResult> scenes;
    std::string              jsonPath;
    std::string              csvPath;
};

// Compute stats from a list of frametimes in milliseconds.
FrametimeStats computeStats(const std::vector<float>& frametimesMs);

// Build full overall + per-scene report from recorded samples.
BenchmarkReport buildReport(const std::vector<FrameSample>& samples,
                            const std::vector<std::string>& sceneNames,
                            const std::string& timingSource,
                            const AdapterInfo& adapter);

// Save JSON summary and per-frame CSV into resultsDir. Updates report.jsonPath & report.csvPath.
bool saveReportFiles(BenchmarkReport& report,
                     const std::vector<FrameSample>& samples,
                     const std::vector<std::string>& sceneNames,
                     const std::string& resultsDir);

// Load the overall stats of the most recent benchmark_*.json in resultsDir (for A/B delta comparison).
bool loadLatestSavedOverallStats(const std::string& resultsDir, FrametimeStats& outStats, std::string& outTimestamp);

} // namespace vb
