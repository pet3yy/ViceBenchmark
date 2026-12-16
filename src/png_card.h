#pragma once
#include "stats.h"
#include <string>
#include <vector>

namespace vb {

// Render a crisp 1200x720 Vice City dark-glass PNG benchmark results card
// (inline-friendly for Discord / Fluxer) using built-in Windows GDI+.
bool saveReportPng(const BenchmarkReport& report,
                   const std::vector<FrameSample>& samples,
                   const std::string& pngPath);

} // namespace vb
