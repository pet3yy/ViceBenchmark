#include "stats.h"
#include "png_card.h"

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
                            const MemoryStats& memory,
                            const std::string& modsDir,
                            int passes,
                            bool quickMode) {
    BenchmarkReport rep;
    rep.timestamp    = currentTimestamp();
    rep.timingSource = timingSource;
    rep.adapter      = adapter;
    rep.memory       = memory;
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
    report.htmlPath  = base + ".html";
    report.pngPath   = base + ".png";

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
        jf << "    \"peak_vram_mb\": " << report.memory.peakVramMB << ",\n";
        jf << "    \"vram_budget_mb\": " << report.memory.vramBudgetMB << ",\n";
        jf << "    \"cpu\": \"" << jsonEscape(report.cpuName) << "\",\n";
        jf << "    \"cpu_threads\": " << report.cpuThreads << ",\n";
        jf << "    \"ram_gb\": " << report.ramGB << ",\n";
        jf << "    \"peak_ram_mb\": " << report.memory.peakRamMB << ",\n";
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

    // Write standalone interactive HTML report (frametime chart + per-scene breakdown + Run A vs B compare)
    {
        std::ofstream hf(report.htmlPath, std::ios::binary | std::ios::trunc);
        if (hf) {
            hf << R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ViceBenchmark Report</title>
<style>
:root{--bg:#090c14;--card:#111726;--border:#24304a;--pink:#ff2e88;--cyan:#2ce6ff;--green:#3ee68b;--amber:#ffd147;--red:#ff4d5e;--text:#f2f6ff;--muted:#8d9cb5}
*{box-sizing:border-box}body{margin:0;padding:28px;background:radial-gradient(circle at 15% 0%,#1a1130 0%,var(--bg) 50%);color:var(--text);font-family:'Segoe UI',system-ui,sans-serif}
.wrap{max-width:1120px;margin:0 auto}.bar{height:4px;border-radius:4px;background:linear-gradient(90deg,var(--pink),#a24bff,var(--cyan));margin-bottom:18px}
.hdr{display:flex;justify-content:space-between;align-items:flex-end;flex-wrap:wrap;gap:12px;margin-bottom:16px}
h1{margin:0;font-size:28px;letter-spacing:.04em}.pill{display:inline-block;padding:4px 10px;border-radius:999px;font-size:12px;font-weight:600;background:#2ce6ff1f;color:var(--cyan);border:1px solid #2ce6ff44}
.meta{color:var(--muted);font-size:13px;line-height:1.6;margin-bottom:18px}
.kpis{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:12px;margin-bottom:18px}
.card{background:var(--card);border:1px solid var(--border);border-radius:10px;padding:14px 16px}
.kpi .lbl{font-size:11px;color:var(--muted);text-transform:uppercase;letter-spacing:.08em}.kpi .val{font-size:30px;font-weight:700;margin:4px 0}.kpi .sub{font-size:12px;color:var(--muted)}
canvas{width:100%;height:240px;display:block;background:#070a10;border-radius:8px;border:1px solid var(--border)}
table{width:100%;border-collapse:collapse;font-size:13px;margin-top:8px}th,td{padding:8px 10px;border-bottom:1px solid #1d2638;text-align:right}th:first-child,td:first-child{text-align:left}th{color:var(--cyan);font-size:11px;text-transform:uppercase}
.cmp{margin-top:18px;display:flex;align-items:center;gap:12px;flex-wrap:wrap}.cmp input{color:var(--muted)}.pos{color:var(--green);font-weight:600}.neg{color:var(--red);font-weight:600}
</style></head><body><div class="wrap"><div class="bar"></div>
<div class="hdr"><div><h1>VICE BENCHMARK</h1><div class="meta" id="meta"></div></div><div><span class="pill" id="badge"></span></div></div>
<div class="kpis" id="kpis"></div>
<div class="card" style="margin-bottom:18px"><div style="display:flex;justify-content:space-between;margin-bottom:8px"><strong style="font-size:13px;letter-spacing:.06em;color:var(--cyan)">FRAMETIME TIMELINE (ms)</strong><span id="hover" style="font-size:12px;color:var(--muted)">Hover chart to inspect frames</span></div><canvas id="chart" width="1060" height="240"></canvas></div>
<div class="card">
<strong style="font-size:13px;letter-spacing:.06em;color:var(--cyan)">PER-SCENE BREAKDOWN</strong>
<table><thead><tr><th>Scene</th><th>Avg FPS</th><th>Median</th><th>1% Low</th><th>0.1% Low</th><th>Smooth %</th><th>Hitches &gt;50ms</th></tr></thead><tbody id="scenes"></tbody></table>
</div>
<div class="card cmp"><strong style="color:var(--pink);font-size:13px">COMPARE RUN B (JSON):</strong><input type="file" id="cmpFile" accept=".json"><span id="cmpOut" style="font-size:13px"></span></div>
</div><script>
const DATA=)HTML";
            // Embed compact JSON + downsampled frametime array (max 1200 points so HTML stays lightweight)
            hf << std::fixed << std::setprecision(2);
            hf << "{\"ts\":\"" << jsonEscape(report.timestamp) << "\",\"src\":\"" << jsonEscape(report.timingSource) << "\",";
            hf << "\"gpu\":\"" << jsonEscape(report.adapter.gpuName) << "\",\"cpu\":\"" << jsonEscape(report.cpuName) << "\",";
            hf << "\"threads\":" << report.cpuThreads << ",\"ramGB\":" << report.ramGB << ",";
            hf << "\"peakVramMB\":" << report.memory.peakVramMB << ",\"vramBudgetMB\":" << report.memory.vramBudgetMB << ",\"peakRamMB\":" << report.memory.peakRamMB << ",";
            hf << "\"res\":\"" << report.adapter.width << "x" << report.adapter.height << "\",\"vodka\":\"" << jsonEscape(report.vodka.summary) << "\",";
            hf << "\"overall\":{\"avg\":" << report.overall.avgFps << ",\"med\":" << report.overall.medianFps << ",\"low1\":" << report.overall.low1PctFps << ",\"low01\":" << report.overall.low01PctFps;
            hf << ",\"avgMs\":" << report.overall.avgMs << ",\"p50\":" << report.overall.medianMs << ",\"p99\":" << report.overall.p99Ms << ",\"maxMs\":" << report.overall.maxMs;
            hf << ",\"smooth\":" << report.overall.smoothFramePct << ",\"grade\":\"" << report.overall.stabilityGrade << "\",\"h50\":" << report.overall.hitchesOver50ms << ",\"frames\":" << report.overall.frameCount << "},";
            hf << "\"scenes\":[";
            for (size_t i = 0; i < report.scenes.size(); ++i) {
                const auto& sr = report.scenes[i];
                if (i > 0) hf << ",";
                hf << "{\"name\":\"" << jsonEscape(sr.sceneName) << "\",\"avg\":" << sr.stats.avgFps << ",\"med\":" << sr.stats.medianFps
                   << ",\"low1\":" << sr.stats.low1PctFps << ",\"low01\":" << sr.stats.low01PctFps << ",\"smooth\":" << sr.stats.smoothFramePct
                   << ",\"h50\":" << sr.stats.hitchesOver50ms << "}";
            }
            hf << "],\"ft\":[";
            size_t step = samples.size() > 1200 ? (samples.size() / 1200) : 1;
            bool firstFt = true;
            for (size_t i = 0; i < samples.size(); i += step) {
                if (!firstFt) hf << ",";
                firstFt = false;
                hf << samples[i].frametimeMs;
            }
            hf << "]};\n";
            hf << R"HTML(
document.getElementById('badge').textContent = DATA.src + ' · Grade ' + DATA.overall.grade;
document.getElementById('meta').innerHTML = `<b>GPU:</b> ${DATA.gpu} &nbsp;|&nbsp; <b>CPU:</b> ${DATA.cpu} (${DATA.threads}T) &nbsp;|&nbsp; <b>RAM:</b> ${DATA.ramGB} GB<br><b>VODKA:</b> ${DATA.vodka} &nbsp;|&nbsp; <b>Res:</b> ${DATA.res} &nbsp;|&nbsp; <b>Peak VRAM:</b> ${DATA.peakVramMB} MB &nbsp;|&nbsp; <b>Peak RAM:</b> ${DATA.peakRamMB} MB`;
const kpis=[
 ['Avg FPS',DATA.overall.avg.toFixed(1),DATA.overall.avgMs.toFixed(2)+' ms avg','#2ce6ff'],
 ['Median FPS',DATA.overall.med.toFixed(1),DATA.overall.p50.toFixed(2)+' ms p50','#f2f6ff'],
 ['1% Low',DATA.overall.low1.toFixed(1),DATA.overall.p99.toFixed(2)+' ms p99','#ffd147'],
 ['0.1% Low',DATA.overall.low01.toFixed(1),'Worst '+DATA.overall.maxMs.toFixed(1)+' ms','#ff4d5e'],
 ['Stability',DATA.overall.smooth.toFixed(1)+'%','Grade '+DATA.overall.grade+' · '+DATA.overall.h50+' hitches','#3ee68b'],
 ['Peak VRAM',DATA.peakVramMB+' MB','Budget '+DATA.vramBudgetMB+' MB · RAM '+DATA.peakRamMB+' MB','#a24bff']
];
document.getElementById('kpis').innerHTML=kpis.map(k=>`<div class="card kpi"><div class="lbl">${k[0]}</div><div class="val" style="color:${k[3]}">${k[1]}</div><div class="sub">${k[2]}</div></div>`).join('');
document.getElementById('scenes').innerHTML=DATA.scenes.map(s=>`<tr><td>${s.name}</td><td><b>${s.avg.toFixed(1)}</b></td><td>${s.med.toFixed(1)}</td><td>${s.low1.toFixed(1)}</td><td>${s.low01.toFixed(1)}</td><td>${s.smooth.toFixed(1)}%</td><td>${s.h50}</td></tr>`).join('');
const cv=document.getElementById('chart'),ctx=cv.getContext('2d'),ft=DATA.ft,maxY=Math.max(50,Math.min(120,Math.max(...ft)*1.1));
function draw(hi=-1){
 ctx.clearRect(0,0,cv.width,cv.height);
 [[16.67,'#3ee68b66','60 FPS (16.7ms)'],[33.33,'#ffd14766','30 FPS (33.3ms)']].forEach(([ms,col,lbl])=>{
  const y=cv.height-(ms/maxY)*cv.height;ctx.strokeStyle=col;ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(cv.width,y);ctx.stroke();
  ctx.fillStyle=col;ctx.font='11px sans-serif';ctx.fillText(lbl,8,y-4);
 });
 if(!ft.length)return;
 ctx.strokeStyle='#2ce6ff';ctx.lineWidth=1.5;ctx.beginPath();
 ft.forEach((v,i)=>{const x=(i/(ft.length-1||1))*cv.width,y=cv.height-Math.min(1,v/maxY)*cv.height;i?ctx.lineTo(x,y):ctx.moveTo(x,y);});
 ctx.stroke();
 if(hi>=0&&hi<ft.length){const x=(hi/(ft.length-1||1))*cv.width;ctx.strokeStyle='#ff2e88';ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,cv.height);ctx.stroke();}
}
draw();
cv.onmousemove=e=>{const r=cv.getBoundingClientRect(),idx=Math.round(((e.clientX-r.left)/r.width)*(ft.length-1));if(idx>=0&&idx<ft.length){document.getElementById('hover').textContent=`Sample #${idx}: ${ft[idx].toFixed(2)} ms (${(1000/ft[idx]).toFixed(1)} FPS)`;draw(idx);}};
document.getElementById('cmpFile').onchange=async e=>{const f=e.target.files[0];if(!f)return;const b=JSON.parse(await f.text());const o=b.overall;const fmt=(a,bv)=>{const d=a-bv,p=bv?(d/bv*100):0;return `<span class="${d>=0?'pos':'neg'}">${d>=0?'+':''}${d.toFixed(1)} (${p>=0?'+':''}${p.toFixed(1)}%)</span>`;};document.getElementById('cmpOut').innerHTML=`vs ${b.timestamp}: Avg ${fmt(DATA.overall.avg,o.avg_fps)} · 1% Low ${fmt(DATA.overall.low1,o.low_1pct_fps)} · Peak VRAM ${(DATA.peakVramMB-(b.system.peak_vram_mb||0))>=0?'+':''}${DATA.peakVramMB-(b.system.peak_vram_mb||0)} MB`;};
</script></body></html>)HTML";
        }
    }

    // Write inline-friendly 1200px PNG Results Card for Discord / Fluxer
    saveReportPng(report, samples, report.pngPath);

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
