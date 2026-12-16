#include "config.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace vb {

namespace {

static std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

static bool parseBool(const std::string& v, bool def) {
    std::string lo = trim(v);
    std::transform(lo.begin(), lo.end(), lo.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lo == "1" || lo == "true" || lo == "yes" || lo == "on") return true;
    if (lo == "0" || lo == "false" || lo == "no" || lo == "off") return false;
    return def;
}

static float parseFloat(const std::string& v, float def) {
    try { return std::stof(trim(v)); } catch (...) { return def; }
}

static int parseInt(const std::string& v, int def) {
    try { return std::stoi(trim(v), nullptr, 0); } catch (...) { return def; }
}

static Vector3 parseVec3(const std::string& v, Vector3 def) {
    float x = def.x, y = def.y, z = def.z;
    if (std::sscanf(v.c_str(), "%f , %f , %f", &x, &y, &z) == 3 ||
        std::sscanf(v.c_str(), "%f %f %f", &x, &y, &z) == 3) {
        return {x, y, z};
    }
    return def;
}

static int parseKeyName(const std::string& v, int def) {
    std::string up = trim(v);
    std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (up == "F1") return VK_F1;
    if (up == "F2") return VK_F2;
    if (up == "F3") return VK_F3;
    if (up == "F4") return VK_F4;
    if (up == "F5") return VK_F5;
    if (up == "F6") return VK_F6;
    if (up == "F7") return VK_F7;
    if (up == "F8") return VK_F8;
    if (up == "F9") return VK_F9;
    if (up == "F10") return VK_F10;
    if (up == "F11") return VK_F11;
    if (up == "F12") return VK_F12;
    return parseInt(up, def);
}

static std::string serializeVecList(const std::vector<Vector3>& pts) {
    std::string out;
    char buf[64];
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i > 0) out += '|';
        std::snprintf(buf, sizeof(buf), "%.1f,%.1f,%.1f", pts[i].x, pts[i].y, pts[i].z);
        out += buf;
    }
    return out;
}

static std::vector<Vector3> parseVecList(const std::string& v) {
    std::vector<Vector3> out;
    size_t start = 0;
    while (start < v.size()) {
        size_t bar = v.find('|', start);
        std::string tok = (bar == std::string::npos) ? v.substr(start) : v.substr(start, bar - start);
        float x = 0, y = 0, z = 0;
        if (std::sscanf(tok.c_str(), "%f , %f , %f", &x, &y, &z) == 3) {
            out.push_back({x, y, z});
        }
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return out;
}

static std::string keyNameFromVk(int vk) {
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    return std::to_string(vk);
}

static void writeSceneBlock(std::ostream& f, size_t idx1, const BenchmarkScene& sc) {
    f << "[scene." << idx1 << "]\n";
    f << "name = " << sc.name << "\n";
    f << "description = " << sc.description << "\n";
    if (sc.isCustom) f << "custom = 1\n";
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%.1f, %.1f, %.1f", sc.startPos.x, sc.startPos.y, sc.startPos.z);
    f << "start_pos = " << buf << "\n";
    std::snprintf(buf, sizeof(buf), "%.1f, %.1f, %.1f", sc.endPos.x, sc.endPos.y, sc.endPos.z);
    f << "end_pos = " << buf << "\n";
    std::snprintf(buf, sizeof(buf), "%.1f, %.1f, %.1f", sc.lookStart.x, sc.lookStart.y, sc.lookStart.z);
    f << "look_start = " << buf << "\n";
    std::snprintf(buf, sizeof(buf), "%.1f, %.1f, %.1f", sc.lookEnd.x, sc.lookEnd.y, sc.lookEnd.z);
    f << "look_end = " << buf << "\n";
    f << "height_above_ground = " << sc.heightAboveGround << "\n";
    f << "look_height_above_ground = " << sc.lookHeightAboveGround << "\n";
    f << "follow_roads = " << (sc.followRoads ? 1 : 0) << "\n";
    f << "route_length_m = " << sc.routeLengthM << "\n";
    if (!sc.recordedCamPts.empty()) {
        f << "waypoints = " << serializeVecList(sc.recordedCamPts) << "\n";
    }
    if (!sc.recordedLookPts.empty()) {
        f << "lookpoints = " << serializeVecList(sc.recordedLookPts) << "\n";
    }
    f << "fov = " << sc.fov << "\n";
    f << "warmup_sec = " << sc.warmupSec << "\n";
    f << "duration_sec = " << sc.durationSec << "\n";
    f << "hour = " << sc.hour << "\n";
    f << "minute = " << sc.minute << "\n";
    f << "weather = " << sc.weather << "\n\n";
}

static bool writeFullIni(const std::string& iniPath, const BenchmarkConfig& cfg) {
    std::ofstream f(iniPath, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << "# ViceBenchmark v1.2 Configuration\n";
    f << "# Drop ViceBenchmark.asi into VODKA\\mods\\ and press F11 in-game.\n";
    f << "# Set auto_run = 1 for unattended benchmark runs.\n\n";
    f << "[general]\n";
    f << "toggle_key = " << keyNameFromVk(cfg.toggleKey) << "\n";
    f << "auto_run = " << (cfg.autoRunOnLoad ? 1 : 0) << "\n";
    f << "auto_run_delay_sec = " << cfg.autoRunDelaySec << "\n";
    f << "hide_game_hud = " << (cfg.hideGameHud ? 1 : 0) << "\n";
    f << "show_live_hud = " << (cfg.showLiveHud ? 1 : 0) << "\n";
    f << "save_csv_and_json = " << (cfg.saveCsvAndJson ? 1 : 0) << "\n";
    f << "warmup_scale = " << cfg.warmupScale << "\n";
    f << "duration_scale = " << cfg.durationScale << "\n\n";
    f << "# Weather names supported in GTA VI (1.0.2.1):\n";
    f << "#   sunny, am_clear, highpressure, am_mixed, fog, am_fog,\n";
    f << "#   am_heavyrain, am_thunder_storm, am_thunder_lightning_au, am_tropical_storm, hurricane\n\n";

    for (size_t i = 0; i < cfg.scenes.size(); ++i) {
        writeSceneBlock(f, i + 1, cfg.scenes[i]);
    }
    return f.good();
}

} // namespace

std::vector<BenchmarkScene> defaultScenes() {
    std::vector<BenchmarkScene> list;

    // Scene 1: Dense Downtown Vice City — slow street-level road cruise (~3.5m above road)
    {
        BenchmarkScene s;
        s.name                  = "Downtown Vice City (Street)";
        s.description           = "Slow road-following cruise: traffic, peds, storefronts & shadows";
        s.startPos              = {-580.0f, -200.0f, 12.0f};
        s.endPos                = {-525.0f,   40.0f, 12.0f};
        s.lookStart             = {-560.0f,  -80.0f,  6.0f};
        s.lookEnd               = {-510.0f,  140.0f,  6.0f};
        s.heightAboveGround     = 3.5f;
        s.lookHeightAboveGround = 2.0f;
        s.followRoads           = true;
        s.routeLengthM          = 160.0f;
        s.fov                   = 55.0f;
        s.warmupSec             = 6.0f;
        s.durationSec           = 20.0f;
        s.hour                  = 12;
        s.minute                = 30;
        s.weather               = "sunny";
        list.push_back(std::move(s));
    }

    // Scene 2: Ocean Beach & Boardwalk — slow coastal street cruise (~3.5m above road)
    {
        BenchmarkScene s;
        s.name                  = "Ocean Beach & Boardwalk";
        s.description           = "Slow beachfront road cruise: palms, hotels & golden hour";
        s.startPos              = {1955.0f,  520.0f,  8.0f};
        s.endPos                = {1935.0f,  260.0f,  8.0f};
        s.lookStart             = {1945.0f,  400.0f,  5.0f};
        s.lookEnd               = {1925.0f,  140.0f,  5.0f};
        s.heightAboveGround     = 3.5f;
        s.lookHeightAboveGround = 2.0f;
        s.followRoads           = true;
        s.routeLengthM          = 160.0f;
        s.fov                   = 55.0f;
        s.warmupSec             = 6.0f;
        s.durationSec           = 20.0f;
        s.hour                  = 17;
        s.minute                = 45;
        s.weather               = "am_clear";
        list.push_back(std::move(s));
    }

    // Scene 3: Crosstown / Catalan Blvd — busy multi-lane Vice City avenue
    {
        BenchmarkScene s;
        s.name                  = "Crosstown & Catalan Blvd";
        s.description           = "Busy multi-lane avenue: heavy traffic, storefronts & skyline";
        s.startPos              = {-430.0f, 1570.0f, 12.0f};
        s.endPos                = {-470.0f, 1320.0f, 12.0f};
        s.lookStart             = {-445.0f, 1450.0f,  6.0f};
        s.lookEnd               = {-485.0f, 1200.0f,  6.0f};
        s.heightAboveGround     = 4.5f;
        s.lookHeightAboveGround = 2.5f;
        s.followRoads           = true;
        s.routeLengthM          = 170.0f;
        s.fov                   = 56.0f;
        s.warmupSec             = 6.0f;
        s.durationSec           = 20.0f;
        s.hour                  = 15;
        s.minute                = 0;
        s.weather               = "highpressure";
        list.push_back(std::move(s));
    }

    // Scene 4: Ocean Beach Neon Night — slow wet-road RT reflection cruise (~3.2m above asphalt)
    {
        BenchmarkScene s;
        s.name                  = "Ocean Beach Neon Night";
        s.description           = "Slow night rain road cruise: wet-road RT reflections & neon";
        s.startPos              = {1765.0f, 760.0f,  8.0f};
        s.endPos                = {1740.0f, 520.0f,  8.0f};
        s.lookStart             = {1755.0f, 640.0f,  5.0f};
        s.lookEnd               = {1730.0f, 400.0f,  5.0f};
        s.heightAboveGround     = 3.2f;
        s.lookHeightAboveGround = 1.8f;
        s.followRoads           = true;
        s.routeLengthM          = 150.0f;
        s.fov                   = 55.0f;
        s.warmupSec             = 6.0f;
        s.durationSec           = 20.0f;
        s.hour                  = 22;
        s.minute                = 30;
        s.weather               = "am_heavyrain";
        list.push_back(std::move(s));
    }

    // Scene 5: Route 1 Keys Highway — VERY FAST 900m overseas highway run (~216 km/h) away from Vice City
    {
        BenchmarkScene s;
        s.name                  = "Route 1 Highway (215 km/h)";
        s.description           = "Open Keys highway away from city: extreme high-speed streaming";
        s.startPos              = {-2054.6f, -5476.8f, 7.0f};
        s.endPos                = {-2050.0f, -4550.0f, 7.0f};
        s.lookStart             = {-2053.0f, -5350.0f, 4.0f};
        s.lookEnd               = {-2048.0f, -4400.0f, 4.0f};
        s.heightAboveGround     = 4.0f;
        s.lookHeightAboveGround = 2.2f;
        s.followRoads           = true;
        s.routeLengthM          = 900.0f;
        s.fov                   = 65.0f;
        s.warmupSec             = 6.0f;
        s.durationSec           = 15.0f;
        s.hour                  = 14;
        s.minute                = 0;
        s.weather               = "sunny";
        list.push_back(std::move(s));
    }

    return list;
}

BenchmarkConfig loadOrCreateConfig(const std::string& iniPath) {
    BenchmarkConfig cfg;
    cfg.scenes = defaultScenes();

    std::ifstream f(iniPath);
    if (!f) {
        writeFullIni(iniPath, cfg);
        return cfg;
    }

    std::vector<BenchmarkScene> parsedScenes;
    BenchmarkScene* curScene = nullptr;
    std::string section;
    std::string line;

    while (std::getline(f, line)) {
        // Strip comments
        auto hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        auto semi = line.find(';');
        if (semi != std::string::npos) line.resize(semi);
        line = trim(line);
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            std::string lo = section;
            std::transform(lo.begin(), lo.end(), lo.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lo.rfind("scene.", 0) == 0) {
                parsedScenes.emplace_back();
                curScene = &parsedScenes.back();
                curScene->name = "Scene " + std::to_string(parsedScenes.size());
            } else {
                curScene = nullptr;
            }
            continue;
        }

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (!curScene) {
            if (key == "toggle_key")          cfg.toggleKey       = parseKeyName(val, cfg.toggleKey);
            else if (key == "auto_run")       cfg.autoRunOnLoad   = parseBool(val, cfg.autoRunOnLoad);
            else if (key == "auto_run_delay_sec") cfg.autoRunDelaySec = parseFloat(val, cfg.autoRunDelaySec);
            else if (key == "hide_game_hud")  cfg.hideGameHud     = parseBool(val, cfg.hideGameHud);
            else if (key == "show_live_hud")  cfg.showLiveHud     = parseBool(val, cfg.showLiveHud);
            else if (key == "save_csv_and_json") cfg.saveCsvAndJson = parseBool(val, cfg.saveCsvAndJson);
            else if (key == "warmup_scale")   cfg.warmupScale     = (std::max)(0.1f, parseFloat(val, cfg.warmupScale));
            else if (key == "duration_scale") cfg.durationScale   = (std::max)(0.1f, parseFloat(val, cfg.durationScale));
        } else {
            if (key == "name")                curScene->name        = val;
            else if (key == "description")    curScene->description = val;
            else if (key == "start_pos")      curScene->startPos    = parseVec3(val, curScene->startPos);
            else if (key == "end_pos")        curScene->endPos      = parseVec3(val, curScene->endPos);
            else if (key == "look_start")     curScene->lookStart   = parseVec3(val, curScene->lookStart);
            else if (key == "look_end")       curScene->lookEnd     = parseVec3(val, curScene->lookEnd);
            else if (key == "height_above_ground")      curScene->heightAboveGround     = parseFloat(val, curScene->heightAboveGround);
            else if (key == "look_height_above_ground") curScene->lookHeightAboveGround = parseFloat(val, curScene->lookHeightAboveGround);
            else if (key == "follow_roads")             curScene->followRoads           = parseBool(val, curScene->followRoads);
            else if (key == "route_length_m")           curScene->routeLengthM          = (std::max)(30.0f, parseFloat(val, curScene->routeLengthM));
            else if (key == "custom")                   curScene->isCustom              = parseBool(val, curScene->isCustom);
            else if (key == "waypoints")                curScene->recordedCamPts        = parseVecList(val);
            else if (key == "lookpoints")               curScene->recordedLookPts       = parseVecList(val);
            else if (key == "fov")            curScene->fov         = parseFloat(val, curScene->fov);
            else if (key == "warmup_sec")     curScene->warmupSec   = (std::max)(0.5f, parseFloat(val, curScene->warmupSec));
            else if (key == "duration_sec")   curScene->durationSec = (std::max)(2.0f, parseFloat(val, curScene->durationSec));
            else if (key == "hour")           curScene->hour        = parseInt(val, curScene->hour) % 24;
            else if (key == "minute")         curScene->minute      = parseInt(val, curScene->minute) % 60;
            else if (key == "weather")        curScene->weather     = val;
        }
    }

    if (!parsedScenes.empty()) {
        cfg.scenes = std::move(parsedScenes);
    }
    return cfg;
}

bool saveConfigToIni(const std::string& iniPath, const BenchmarkConfig& cfg) {
    return writeFullIni(iniPath, cfg);
}

bool appendCustomSceneToIni(const std::string& iniPath, const BenchmarkScene& sc) {
    std::ofstream f(iniPath, std::ios::binary | std::ios::app);
    if (!f) return false;
    f << "\n";
    BenchmarkScene copy = sc;
    copy.isCustom = true;
    writeSceneBlock(f, 99, copy);
    return f.good();
}

} // namespace vb
