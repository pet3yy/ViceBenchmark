#include "stats.h"

#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace vb {

namespace {

static double percentile(const std::vector<float>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1) return sorted[0];
    double idx = (p / 100.0) * static_cast<double>(sorted.size() - 1);
    size_t lo  = static_cast<size_t>(std::floor(idx));
    size_t hi  = static_cast<size_t>(std::ceil(idx));
    if (hi >= sorted.size()) hi = sorted.size() - 1;
    double frac = idx - static_cast<double>(lo);
    return static_cast<double>(sorted[lo]) * (1.0 - frac) + static_cast<double>(sorted[hi]) * frac;
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:   out += c;      break;
        }
    }
    return out;
}

static void writeStatsJson(std::ostream& os, const FrametimeStats& st, const char* indent) {
    os << std::fixed << std::setprecision(2);
    os << "{\n";
    os << indent << "  \"frames\": " << st.frameCount << ",\n";
    os << indent << "  \"duration_sec\": " << st.durationSec << ",\n";
    os << indent << "  \"avg_fps\": " << st.avgFps << ",\n";
    os << indent << "  \"median_fps\": " << st.medianFps << ",\n";
    os << indent << "  \"low_1pct_fps\": " << st.low1PctFps << ",\n";
    os << indent << "  \"low_0_1pct_fps\": " << st.low01PctFps << ",\n";
    os << indent << "  \"frametime_avg_ms\": " << st.avgMs << ",\n";
    os << indent << "  \"frametime_median_ms\": " << st.medianMs << ",\n";
    os << indent << "  \"frametime_p95_ms\": " << st.p95Ms << ",\n";
    os << indent << "  \"frametime_p99_ms\": " << st.p99Ms << ",\n";
    os << indent << "  \"frametime_p99_9_ms\": " << st.p999Ms << ",\n";
    os << indent << "  \"frametime_min_ms\": " << st.minMs << ",\n";
    os << indent << "  \"frametime_max_ms\": " << st.maxMs << ",\n";
    os << indent << "  \"hitches_over_33ms\": " << st.hitchesOver33ms << ",\n";
    os << indent << "  \"hitches_over_50ms\": " << st.hitchesOver50ms << ",\n";
    os << indent << "  \"hitches_over_100ms\": " << st.hitchesOver100ms << ",\n";
    os << indent << "  \"smooth_frame_pct\": " << st.smoothFramePct << ",\n";
    os << indent << "  \"stability_grade\": \"" << st.stabilityGrade << "\"\n";
    os << indent << "}";
}

static std::string currentTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

static std::string detectCpuName() {
    int info[4] = {};
    __cpuid(info, 0x80000000);
    unsigned int maxExt = static_cast<unsigned int>(info[0]);
    if (maxExt < 0x80000004u) return "Unknown CPU";
    char brand[64] = {};
    __cpuid(reinterpret_cast<int*>(brand +  0), 0x80000002);
    __cpuid(reinterpret_cast<int*>(brand + 16), 0x80000003);
    __cpuid(reinterpret_cast<int*>(brand + 32), 0x80000004);
    brand[48] = '\0';
    // Trim leading/trailing spaces and collapse repeated internal spaces
    std::string s;
    bool prevSpace = true;
    for (int i = 0; brand[i] != '\0'; ++i) {
        char c = brand[i];
        if (c == ' ' || c == '\t') {
            if (!prevSpace) { s += ' '; prevSpace = true; }
        } else {
            s += c;
            prevSpace = false;
        }
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s.empty() ? "Unknown CPU" : s;
}

static uint64_t detectRamGB() {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) return 0;
    // Round to nearest GiB (1024^3)
    return (ms.ullTotalPhys + (512ull * 1024ull * 1024ull)) / (1024ull * 1024ull * 1024ull);
}

static void ensureDirRecursive(const std::string& path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        char c = path[i];
        cur += c;
        if ((c == '\\' || c == '/') && cur.size() > 3) {
            CreateDirectoryA(cur.c_str(), nullptr);
        }
    }
    CreateDirectoryA(path.c_str(), nullptr);
}

} // namespace

FrametimeStats computeStats(const std::vector<float>& frametimesMs) {
    FrametimeStats st{};
    if (frametimesMs.empty()) return st;

    st.frameCount = frametimesMs.size();
    double sumMs = 0.0;
    for (float ft : frametimesMs) {
        sumMs += static_cast<double>(ft);
        if (ft > 33.333f) st.hitchesOver33ms++;
        if (ft > 50.0f)   st.hitchesOver50ms++;
        if (ft > 100.0f)  st.hitchesOver100ms++;
    }

    st.durationSec = sumMs / 1000.0;
    st.avgMs       = sumMs / static_cast<double>(st.frameCount);

    std::vector<float> sorted = frametimesMs;
    std::sort(sorted.begin(), sorted.end());

    st.minMs    = sorted.front();
    st.maxMs    = sorted.back();
    st.medianMs = percentile(sorted, 50.0);
    st.p95Ms    = percentile(sorted, 95.0);
    st.p99Ms    = percentile(sorted, 99.0);
    st.p999Ms   = percentile(sorted, 99.9);

    st.avgFps      = st.avgMs    > 0.001 ? (1000.0 / st.avgMs)    : 0.0;
    st.medianFps   = st.medianMs > 0.001 ? (1000.0 / st.medianMs) : 0.0;
    st.low1PctFps  = st.p99Ms    > 0.001 ? (1000.0 / st.p99Ms)    : 0.0;
    st.low01PctFps = st.p999Ms   > 0.001 ? (1000.0 / st.p999Ms)   : 0.0;

    // Frame-pacing stability score: % of frames without a noticeable stutter spike
    double smoothCeiling = (std::max)(st.medianMs * 1.5, st.medianMs + 4.0);
    size_t smoothCount   = 0;
    for (float ft : frametimesMs) {
        if (static_cast<double>(ft) <= smoothCeiling) smoothCount++;
    }
    st.smoothFramePct = (static_cast<double>(smoothCount) / static_cast<double>(st.frameCount)) * 100.0;
    if (st.smoothFramePct >= 97.0 && st.hitchesOver50ms == 0)      st.stabilityGrade = 'S';
    else if (st.smoothFramePct >= 93.0)                            st.stabilityGrade = 'A';
    else if (st.smoothFramePct >= 85.0)                            st.stabilityGrade = 'B';
    else if (st.smoothFramePct >= 75.0)                            st.stabilityGrade = 'C';
    else                                                           st.stabilityGrade = 'D';

    return st;
}

static std::string extractJsonString(const std::string& text, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    auto pos = text.find(needle);
    if (pos == std::string::npos) return {};
    pos = text.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = text.find('\"', pos + 1);
    if (pos == std::string::npos) return {};
    std::string out;
    for (size_t i = pos + 1; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            out += text[++i];
        } else if (text[i] == '\"') {
            break;
        } else {
            out += text[i];
        }
    }
    return out;
}

static std::string getEnvStr(const char* name) {
    char buf[256] = {};
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    return (n > 0 && n < sizeof(buf)) ? std::string(buf, n) : std::string();
}

static std::string trimStr(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static std::string niceLabel(const std::string& raw) {
    std::string lo = raw;
    for (char& c : lo) if (c >= 'A' && c <= 'Z') c += 32;
    if (lo == "series-s") return "Series S";
    if (lo == "series-x") return "Series X";
    if (lo == "dlss") return "DLSS";
    if (lo == "fsr") return "FSR";
    if (lo == "xess") return "XeSS";
    if (lo == "off") return "Off";
    if (lo == "hardware") return "Hardware RT";
    if (lo == "software") return "Software RT";
    if (lo == "native") return "Native/DLAA";
    if (lo == "quality") return "Quality";
    if (lo == "balanced") return "Balanced";
    if (lo == "performance") return "Performance";
    if (lo == "ultra quality") return "Ultra Quality";
    if (lo == "ultra performance") return "Ultra Perf";
    return raw;
}

VodkaSettings detectVodkaSettings(const std::string& modsDir) {
    VodkaSettings vs;
    std::string appData = getEnvStr("APPDATA");
    std::string dataDir = getEnvStr("LARP_DATA_DIR");

    // 1. Read launcher-config.json (console profile, RT mode, dataDir)
    if (!appData.empty()) {
        std::ifstream lf(appData + "\\app.skuza.vodka\\launcher-config.json", std::ios::binary);
        if (lf) {
            std::ostringstream ss;
            ss << lf.rdbuf();
            std::string txt = ss.str();
            std::string con = extractJsonString(txt, "console");
            std::string rt  = extractJsonString(txt, "rt");
            std::string dd  = extractJsonString(txt, "dataDir");
            if (!con.empty()) vs.consoleProfile = niceLabel(con);
            if (!rt.empty())  vs.rtMode         = niceLabel(rt);
            if (dataDir.empty() && !dd.empty()) dataDir = dd;
        }
    }

    // 2. Locate title settings.ini (dataDir\7952987A\settings.ini or portable data\)
    std::vector<std::string> iniCandidates;
    if (!dataDir.empty()) iniCandidates.push_back(dataDir + "\\7952987A\\settings.ini");
    if (!appData.empty()) iniCandidates.push_back(appData + "\\app.skuza.vodka\\data\\7952987A\\settings.ini");
    std::string localApp = getEnvStr("LOCALAPPDATA");
    if (!localApp.empty()) iniCandidates.push_back(localApp + "\\larp\\data\\7952987A\\settings.ini");
    auto slash = modsDir.find_last_of("\\/");
    if (slash != std::string::npos) {
        std::string vodkaRoot = modsDir.substr(0, slash);
        iniCandidates.push_back(vodkaRoot + "\\data\\7952987A\\settings.ini");
    }

    std::string rawUp, rawUpMode, rawFg, rawFgGen;
    for (const auto& cand : iniCandidates) {
        std::ifstream sf(cand);
        if (!sf) continue;
        std::string line;
        while (std::getline(sf, line)) {
            auto sc = line.find(';');
            if (sc != std::string::npos) line.resize(sc);
            auto hc = line.find('#');
            if (hc != std::string::npos) line.resize(hc);
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = trimStr(line.substr(0, eq));
            std::string v = trimStr(line.substr(eq + 1));
            for (char& c : k) if (c >= 'A' && c <= 'Z') c += 32;
            if (k == "upscaler")         rawUp     = v;
            else if (k == "upscaler_mode")    rawUpMode = v;
            else if (k == "frame_generation") rawFg     = v;
            else if (k == "frame_generator")  rawFgGen  = v;
        }
        break;
    }

    // Environment overrides take precedence (per VODKA docs)
    if (!getEnvStr("LARP_UPSCALER").empty())       rawUp     = getEnvStr("LARP_UPSCALER");
    if (!getEnvStr("LARP_UPSCALER_SCALE").empty()) rawUpMode = getEnvStr("LARP_UPSCALER_SCALE");
    if (!getEnvStr("LARP_FRAME_GEN").empty())      rawFg     = getEnvStr("LARP_FRAME_GEN");

    vs.upscaler     = (!rawUp.empty() && rawUp != "default") ? niceLabel(rawUp) : "TAAU";
    vs.upscalerMode = (!rawUpMode.empty() && rawUpMode != "default") ? niceLabel(rawUpMode) : "Auto";

    if (!rawFg.empty() && rawFg != "off" && rawFg != "default" && rawFg != "0") {
        std::string gen = (!rawFgGen.empty() && rawFgGen != "default") ? (niceLabel(rawFgGen) + " ") : "";
        vs.frameGen = gen + rawFg;
    } else {
        vs.frameGen = "Off";
    }

    if (vs.consoleProfile.empty()) vs.consoleProfile = "Series S";
    if (vs.rtMode.empty())         vs.rtMode         = "Default RT";

    vs.summary = vs.consoleProfile + " | " + vs.rtMode + " | " + vs.upscaler +
                 " (" + vs.upscalerMode + ") | FG: " + vs.frameGen;
    return vs;
}

BenchmarkReport buildReport(const std::vector<FrameSample>& samples,
                            const std::vector<std::string>& sceneNames,
                            const std::string& timingSource,
                            const AdapterInfo& adapter,
                            const std::string& modsDir,
                            int passes,
                            bool quickMode) {
    BenchmarkReport rep;
    rep.timestamp    = currentTimestamp();
    rep.timingSource = timingSource;
    rep.adapter      = adapter;
    rep.vodka        = detectVodkaSettings(modsDir);
    rep.passes       = passes;
    rep.quickMode    = quickMode;

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    rep.cpuName    = detectCpuName();
    rep.cpuThreads = static_cast<int>(si.dwNumberOfProcessors);
    rep.ramGB      = detectRamGB();

    std::vector<float> allFt;
    allFt.reserve(samples.size());
    std::vector<std::vector<float>> perScene(sceneNames.size());

    for (const auto& s : samples) {
        allFt.push_back(s.frametimeMs);
        if (s.sceneIndex >= 0 && static_cast<size_t>(s.sceneIndex) < perScene.size()) {
            perScene[static_cast<size_t>(s.sceneIndex)].push_back(s.frametimeMs);
        }
    }

    rep.overall = computeStats(allFt);
    for (size_t i = 0; i < sceneNames.size(); ++i) {
        if (!perScene[i].empty()) {
            SceneResult sr;
            sr.sceneIndex = static_cast<int>(i);
            sr.sceneName  = sceneNames[i];
            sr.stats      = computeStats(perScene[i]);
            rep.scenes.push_back(std::move(sr));
        }
    }
    return rep;
}

bool saveReportFiles(BenchmarkReport& report,
                     const std::vector<FrameSample>& samples,
                     const std::vector<std::string>& sceneNames,
                     const std::string& resultsDir) {
    ensureDirRecursive(resultsDir);

    std::string base = resultsDir + "\\benchmark_" + report.timestamp;
    report.jsonPath  = base + ".json";
    report.csvPath   = base + "_frames.csv";

    // Write JSON summary
    {
        std::ofstream jf(report.jsonPath, std::ios::binary | std::ios::trunc);
        if (!jf) return false;
        jf << "{\n";
        jf << "  \"timestamp\": \"" << jsonEscape(report.timestamp) << "\",\n";
        jf << "  \"timing_source\": \"" << jsonEscape(report.timingSource) << "\",\n";
        jf << "  \"system\": {\n";
        jf << "    \"gpu\": \"" << jsonEscape(report.adapter.gpuName) << "\",\n";
        jf << "    \"vram_mb\": " << report.adapter.dedicatedVramMB << ",\n";
        jf << "    \"cpu\": \"" << jsonEscape(report.cpuName) << "\",\n";
        jf << "    \"cpu_threads\": " << report.cpuThreads << ",\n";
        jf << "    \"ram_gb\": " << report.ramGB << ",\n";
        jf << "    \"resolution\": \"" << report.adapter.width << "x" << report.adapter.height << "\",\n";
        jf << "    \"vodka_settings\": \"" << jsonEscape(report.vodka.summary) << "\",\n";
        jf << "    \"passes\": " << report.passes << ",\n";
        jf << "    \"quick_mode\": " << (report.quickMode ? "true" : "false") << "\n";
        jf << "  },\n";
        jf << "  \"overall\": ";
        writeStatsJson(jf, report.overall, "  ");
        jf << ",\n";
        jf << "  \"scenes\": [\n";
        for (size_t i = 0; i < report.scenes.size(); ++i) {
            const auto& sr = report.scenes[i];
            jf << "    {\n";
            jf << "      \"index\": " << sr.sceneIndex << ",\n";
            jf << "      \"name\": \"" << jsonEscape(sr.sceneName) << "\",\n";
            jf << "      \"stats\": ";
            writeStatsJson(jf, sr.stats, "      ");
            jf << "\n    }" << (i + 1 < report.scenes.size() ? "," : "") << "\n";
        }
        jf << "  ]\n";
        jf << "}\n";
    }

    // Write per-frame CSV
    {
        std::ofstream cf(report.csvPath, std::ios::binary | std::ios::trunc);
        if (!cf) return false;
        cf << "frame_index,scene_index,scene_name,elapsed_ms,frametime_ms,instant_fps\n";
        cf << std::fixed << std::setprecision(3);
        for (size_t i = 0; i < samples.size(); ++i) {
            const auto& s = samples[i];
            const char* sname = (s.sceneIndex >= 0 && static_cast<size_t>(s.sceneIndex) < sceneNames.size())
                                    ? sceneNames[static_cast<size_t>(s.sceneIndex)].c_str()
                                    : "Unknown";
            double fps = s.frametimeMs > 0.001f ? (1000.0 / static_cast<double>(s.frametimeMs)) : 0.0;
            cf << i << ',' << s.sceneIndex << ",\"" << sname << "\","
               << s.elapsedMs << ',' << s.frametimeMs << ',' << fps << '\n';
        }
    }

    return true;
}

static bool extractJsonDouble(const std::string& block, const char* key, double& out) {
    std::string needle = std::string("\"") + key + "\":";
    auto pos = block.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < block.size() && (block[pos] == ' ' || block[pos] == '\t')) ++pos;
    try {
        out = std::stod(block.substr(pos));
        return true;
    } catch (...) {
        return false;
    }
}

bool loadLatestSavedOverallStats(const std::string& resultsDir, FrametimeStats& outStats, std::string& outTimestamp) {
    std::string pattern = resultsDir + "\\benchmark_*.json";
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;

    std::string latestName;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            std::string name = fd.cFileName;
            if (name > latestName) latestName = name; // YYYYMMDD_HHMMSS sorts chronologically
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);

    if (latestName.empty()) return false;

    std::ifstream f(resultsDir + "\\" + latestName, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();

    auto ovPos = text.find("\"overall\"");
    if (ovPos == std::string::npos) return false;
    auto braceStart = text.find('{', ovPos);
    auto braceEnd   = text.find('}', braceStart);
    if (braceStart == std::string::npos || braceEnd == std::string::npos) return false;
    std::string block = text.substr(braceStart, braceEnd - braceStart + 1);

    FrametimeStats st{};
    if (!extractJsonDouble(block, "avg_fps", st.avgFps)) return false;
    extractJsonDouble(block, "median_fps", st.medianFps);
    extractJsonDouble(block, "low_1pct_fps", st.low1PctFps);
    extractJsonDouble(block, "low_0_1pct_fps", st.low01PctFps);
    extractJsonDouble(block, "frametime_avg_ms", st.avgMs);
    extractJsonDouble(block, "frametime_median_ms", st.medianMs);
    extractJsonDouble(block, "frametime_p99_ms", st.p99Ms);
    extractJsonDouble(block, "frametime_p99_9_ms", st.p999Ms);

    outStats = st;
    // Extract timestamp from filename "benchmark_YYYYMMDD_HHMMSS.json"
    if (latestName.size() >= 25) {
        outTimestamp = latestName.substr(10, 15);
    } else {
        outTimestamp = latestName;
    }
    return true;
}

} // namespace vb
