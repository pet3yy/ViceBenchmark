#include "natives.h"
#include "config.h"
#include "dxgi_hook.h"
#include "stats.h"
#include "updater.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

// ---- Helpers --------------------------------------------------------------

static uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c += 32;
        h += static_cast<uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

static inline Vector3 vlerp(Vector3 a, Vector3 b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

static inline float smoothstep(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static inline double nowSec() {
    static double invFreq = []() {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * invFreq;
}

static void vlog(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::string line = std::string("[ViceBenchmark] ") + buf;
    logLine(line.c_str());
}

static std::string getModuleDir(HMODULE mod) {
    char path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(mod, path, MAX_PATH);
    if (len == 0) return ".";
    std::string s(path, len);
    auto slash = s.find_last_of("\\/");
    return (slash == std::string::npos) ? "." : s.substr(0, slash);
}

// ---- Theme palette (0xRRGGBBAA) -------------------------------------------
constexpr uint32_t kBgShadow    = 0x03050A99;
constexpr uint32_t kBgDark      = 0x0B0E17EA;
constexpr uint32_t kBgCard      = 0x131926EE;
constexpr uint32_t kBgRowAlt    = 0x171F2FA8;
constexpr uint32_t kBgSelect    = 0xFF2E8842;
constexpr uint32_t kBorderGlass = 0xFFFFFF22;
constexpr uint32_t kBorderSub   = 0x2B3750CC;
constexpr uint32_t kAccentPink  = 0xFF2E88FF;
constexpr uint32_t kAccentPurp  = 0xA24BFFDD;
constexpr uint32_t kAccentCyan  = 0x2CE6FFFF;
constexpr uint32_t kTextWhite   = 0xF5F8FFFF;
constexpr uint32_t kTextSoft    = 0xCBD5E8FF;
constexpr uint32_t kTextMuted   = 0x8D9CB5FF;
constexpr uint32_t kGoodGreen   = 0x3EE68BFF;
constexpr uint32_t kWarnYellow  = 0xFFD147FF;
constexpr uint32_t kBadRed      = 0xFF4D5EFF;
constexpr uint32_t kBarBg       = 0x1D2638EE;

static void drawGlassPanel(float x, float y, float w, float h, uint32_t bg = kBgDark) {
    // Soft outer drop shadow
    drawRect(x + 0.004f, y + 0.006f, w, h, kBgShadow);
    // Main translucent glass fill
    drawRect(x, y, w, h, bg);
    // Crisp 1px-equivalent glass border
    const float bx = 0.0008f;
    const float by = 0.0014f;
    drawRect(x, y, w, by, kBorderGlass);
    drawRect(x, y + h - by, w, by, kBorderGlass);
    drawRect(x, y, bx, h, kBorderGlass);
    drawRect(x + w - bx, y, bx, h, kBorderGlass);
}

static void drawViceAccentBar(float x, float y, float w, float h) {
    // Smooth 3-stop Vice City neon gradient strip (Pink -> Violet -> Cyan)
    drawRect(x,              y, w * 0.36f, h, kAccentPink);
    drawRect(x + w * 0.36f,  y, w * 0.28f, h, kAccentPurp);
    drawRect(x + w * 0.64f,  y, w * 0.36f, h, kAccentCyan);
}

static uint32_t fpsColor(double fps) {
    if (fps >= 60.0) return kGoodGreen;
    if (fps >= 45.0) return kAccentCyan;
    if (fps >= 30.0) return kWarnYellow;
    return kBadRed;
}

static uint32_t ftColor(float ms) {
    if (ms <= 16.7f) return kGoodGreen;
    if (ms <= 22.2f) return kAccentCyan;
    if (ms <= 33.4f) return kWarnYellow;
    return kBadRed;
}

// ---- Road-Following Waypoint Tracer (Main Roads + Native Cam Interp) ------

struct RoadRoute {
    std::vector<Vector3> camPts;   // road waypoint + camH
    std::vector<Vector3> lookPts;  // look-ahead point along the road
    std::vector<float>   segLen;   // distance of segment i -> i+1
    float                totalLen = 0.0f;
    bool                 usedRealRoads = false;

    bool valid() const { return camPts.size() >= 2 && totalLen > 1.0f; }

    void clear() {
        camPts.clear();
        lookPts.clear();
        segLen.clear();
        totalLen = 0.0f;
        usedRealRoads = false;
    }

    static float dist2D(Vector3 a, Vector3 b) {
        float dx = b.x - a.x, dy = b.y - a.y;
        return std::sqrt(dx * dx + dy * dy);
    }

    static float dist3D(Vector3 a, Vector3 b) {
        float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    void buildFromNodes(const std::vector<Vector3>& nodes, float camH, float lookH, bool realRoads) {
        clear();
        if (nodes.size() < 2) return;
        usedRealRoads = realRoads;

        size_t n = nodes.size();
        camPts.reserve(n);
        lookPts.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            camPts.push_back({nodes[i].x, nodes[i].y, nodes[i].z + camH});
        }

        // Compute smooth look-ahead target at each node (pointing down the road toward the next node)
        for (size_t i = 0; i < n; ++i) {
            Vector3 dir{};
            if (i + 1 < n) {
                float dx = nodes[i + 1].x - nodes[i].x;
                float dy = nodes[i + 1].y - nodes[i].y;
                float dz = nodes[i + 1].z - nodes[i].z;
                float d  = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d > 0.01f) dir = {dx / d, dy / d, dz / d};
            } else {
                float dx = nodes[i].x - nodes[i - 1].x;
                float dy = nodes[i].y - nodes[i - 1].y;
                float dz = nodes[i].z - nodes[i - 1].z;
                float d  = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d > 0.01f) dir = {dx / d, dy / d, dz / d};
            }
            lookPts.push_back({
                nodes[i].x + dir.x * 35.0f,
                nodes[i].y + dir.y * 35.0f,
                nodes[i].z + lookH + dir.z * 35.0f
            });
        }

        for (size_t i = 0; i + 1 < n; ++i) {
            float d = dist3D(camPts[i], camPts[i + 1]);
            segLen.push_back(d);
            totalLen += d;
        }
    }

    Vector3 midpoint() const {
        if (camPts.empty()) return {};
        return camPts[camPts.size() / 2];
    }
};

static bool queryRoadNode(Vector3 probe, int nodeType, Vector3& outPos, float& outHeading) {
    alignas(16) Vector3 posBuf{};
    float headingBuf[4] = {};
    BOOL ok = PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(
        probe,
        reinterpret_cast<Any>(&posBuf),
        reinterpret_cast<Any>(&headingBuf[0]),
        nodeType, 3.0f, FALSE
    );
    if (!ok) return false;
    if (!std::isfinite(posBuf.x) || !std::isfinite(posBuf.y) || !std::isfinite(posBuf.z)) return false;
    outPos     = posBuf;
    outHeading = headingBuf[0];
    return true;
}

static bool tryBuildRoadRoute(const vb::BenchmarkScene& sc, RoadRoute& out) {
    float camH  = (sc.heightAboveGround > 0.0f) ? sc.heightAboveGround : 3.5f;
    float lookH = (sc.lookHeightAboveGround > 0.0f) ? sc.lookHeightAboveGround : (camH * 0.6f);

    if (!sc.followRoads) return false;

    // Try nodeType = 0 (major paved roads / highways / bridges ONLY) first!
    int chosenNodeType = 0;
    Vector3 startNode{};
    float   startHeading = 0.0f;
    if (!queryRoadNode(sc.startPos, 0, startNode, startHeading)) {
        chosenNodeType = 1;
        if (!queryRoadNode(sc.startPos, 1, startNode, startHeading)) {
            return false;
        }
    }

    std::vector<Vector3> nodes;
    nodes.push_back(startNode);

    // Preferred horizontal travel direction from config
    float pdx = sc.endPos.x - sc.startPos.x;
    float pdy = sc.endPos.y - sc.startPos.y;
    float plen = std::sqrt(pdx * pdx + pdy * pdy);
    float dirX = (plen > 0.1f) ? (pdx / plen) : 0.0f;
    float dirY = (plen > 0.1f) ? (pdy / plen) : 1.0f;

    // Align initial direction with the road's own heading so we start straight down the street
    float rhX = -std::sin(startHeading);
    float rhY =  std::cos(startHeading);
    if (rhX * dirX + rhY * dirY < 0.0f) { rhX = -rhX; rhY = -rhY; }
    dirX = rhX;
    dirY = rhY;

    float walked = 0.0f;
    // Probe multiple step distances so bridges & boulevards with 40-70m node spacing never snap back to cur!
    const float stepDists[] = {24.0f, 40.0f, 58.0f, 78.0f};
    const float anglesDeg[] = {0.0f, 15.0f, -15.0f, 30.0f, -30.0f};

    for (int iter = 0; iter < 16 && walked < sc.routeLengthM; ++iter) {
        Vector3 cur = nodes.back();
        bool foundNext = false;

        for (float stepM : stepDists) {
            for (float deg : anglesDeg) {
                float rad = deg * 0.0174532925f;
                float cs  = std::cos(rad);
                float sn  = std::sin(rad);
                float rx  = dirX * cs - dirY * sn;
                float ry  = dirX * sn + dirY * cs;

                Vector3 probe = {cur.x + rx * stepM, cur.y + ry * stepM, cur.z};
                Vector3 cand{};
                float   candH = 0.0f;
                if (!queryRoadNode(probe, chosenNodeType, cand, candH)) continue;

                float dx  = cand.x - cur.x;
                float dy  = cand.y - cur.y;
                float d2  = std::sqrt(dx * dx + dy * dy);
                float dz  = std::fabs(cand.z - cur.z);
                float fwd = dx * dirX + dy * dirY;

                // Must move cleanly forward on the same road deck, never jumping sideways through buildings
                if (d2 < 10.0f || d2 > 95.0f || dz > 8.0f || fwd < d2 * 0.65f) continue;

                bool tooClose = false;
                for (const auto& prev : nodes) {
                    if (RoadRoute::dist2D(prev, cand) < 10.0f) { tooClose = true; break; }
                }
                if (tooClose) continue;

                nodes.push_back(cand);
                walked += d2;

                // Follow the road smoothly
                float ndx = dx / d2;
                float ndy = dy / d2;
                float bx  = dirX * 0.20f + ndx * 0.80f;
                float by  = dirY * 0.20f + ndy * 0.80f;
                float bl  = std::sqrt(bx * bx + by * by);
                if (bl > 0.001f) { dirX = bx / bl; dirY = by / bl; }
                foundNext = true;
                break;
            }
            if (foundNext) break;
        }
        if (!foundNext) break;
    }

    if (nodes.size() < 2 || walked < 30.0f) {
        return false;
    }

    out.buildFromNodes(nodes, camH, lookH, true);
    vlog("Main-road route ready (type=%d): %zu nodes, %.1fm (start %.0f,%.0f,%.1f -> end %.0f,%.0f,%.1f)",
         chosenNodeType, nodes.size(), out.totalLen,
         nodes.front().x, nodes.front().y, nodes.front().z,
         nodes.back().x, nodes.back().y, nodes.back().z);
    return true;
}

static void buildFallbackRoute(const vb::BenchmarkScene& sc, RoadRoute& out) {
    float camH  = (sc.heightAboveGround > 0.0f) ? sc.heightAboveGround : 3.5f;
    float lookH = (sc.lookHeightAboveGround > 0.0f) ? sc.lookHeightAboveGround : (camH * 0.6f);

    std::vector<Vector3> nodes;
    float dx = sc.endPos.x - sc.startPos.x;
    float dy = sc.endPos.y - sc.startPos.y;
    float d2 = std::sqrt(dx * dx + dy * dy);
    float len = (std::min)(sc.routeLengthM, (d2 > 10.0f) ? d2 : sc.routeLengthM);
    float ux = (d2 > 0.1f) ? (dx / d2) : 1.0f;
    float uy = (d2 > 0.1f) ? (dy / d2) : 0.0f;

    float lastZ = sc.startPos.z;
    for (int i = 0; i <= 4; ++i) {
        float frac = static_cast<float>(i) / 4.0f;
        Vector3 p = {sc.startPos.x + ux * (len * frac), sc.startPos.y + uy * (len * frac), lastZ};
        float gz = 0.0f;
        Vector3 normal{};
        if (MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD({p.x, p.y, lastZ + 120.0f},
                                                       reinterpret_cast<Any>(&gz),
                                                       reinterpret_cast<Any>(&normal))) {
            p.z   = gz;
            lastZ = gz;
        }
        nodes.push_back(p);
    }
    out.buildFromNodes(nodes, camH, lookH, false);
    vlog("Fallback route ready: %zu nodes, %.1fm", nodes.size(), out.totalLen);
}

// ---- State Machine --------------------------------------------------------

enum class BenchState {
    Idle,
    Menu,
    Warmup,
    Measuring,
    Summary
};

struct SavedPlayerState {
    bool    valid = false;
    Vector3 coords{};
};

HMODULE             g_module = nullptr;
std::string         g_asiPath;
std::string         g_modsDir;
std::string         g_iniPath;
std::string         g_resultsDir;
vb::BenchmarkConfig g_cfg;
bool                g_notifiedUpdate    = false;
bool                g_manualUpdateCheck = false;
bool                g_reloadTriggered   = false;

BenchState          g_state           = BenchState::Idle;
int                 g_menuIndex       = 0;
std::vector<int>    g_baseQueue;      // original scene selection (for re-running)
std::vector<int>    g_runQueue;       // expanded queue (g_baseQueue repeated g_numPasses times)
size_t              g_queuePos        = 0;
int                 g_numPasses       = 1;     // 1x, 2x, or 3x multi-pass average
bool                g_quickMode       = false; // 10s/scene quick mode vs 20s standard
int                 g_cam             = 0;     // current active / from camera
int                 g_camNext         = 0;     // target camera during native SET_CAM_ACTIVE_WITH_INTERP
double              g_phaseStartSec   = 0.0;
double              g_lastRouteTrySec = 0.0;
RoadRoute           g_route;
bool                g_routeBuilt      = false;
bool                g_popFilled       = false;
size_t              g_segIndex        = 0;
double              g_segEndSec       = 0.0;
SavedPlayerState    g_savedPlayer;
bool                g_hasReport       = false;
vb::BenchmarkReport g_lastReport;
bool                g_hasPrevStats    = false;
vb::FrametimeStats  g_prevOverall{};
std::string         g_prevTimestamp;
bool                g_autoRunDone     = false;
double              g_worldReadySec   = 0.0;
double              g_copiedUntilSec  = 0.0;

// 4 Hz cached live HUD state (cuts per-tick sorting, formatting & D2D overlay repaints by ~85%)
struct LiveHudCache {
    double lastRefreshSec = 0.0;
    float  liveFps        = 0.0f;
    float  liveFt         = 0.0f;
    float  live1p         = 0.0f;
    float  elapsed        = 0.0f;
    float  targetS        = 1.0f;
    float  frac           = 0.0f;
    float  recent[90]     = {};
    int    recentCount    = 0;
    char   phaseBuf[80]   = {};
    char   timeBuf[32]    = {};
    char   heroBuf[24]    = {};
    char   ftBuf[32]      = {};
    char   lowBuf[32]     = {};
};
LiveHudCache g_hudCache;

// Key event queue from KeyboardHandler -> script fiber
std::mutex          g_keyMutex;
std::vector<DWORD>  g_pendingKeys;

void onKey(DWORD key, WORD /*repeats*/, BYTE /*scanCode*/, BOOL /*isExtended*/,
           BOOL /*isWithAlt*/, BOOL wasDownBefore, BOOL isUpNow) {
    if (isUpNow || wasDownBefore) return; // fresh key-down only
    std::lock_guard<std::mutex> lk(g_keyMutex);
    g_pendingKeys.push_back(key);
}

static std::vector<DWORD> drainKeys() {
    std::lock_guard<std::mutex> lk(g_keyMutex);
    std::vector<DWORD> out;
    out.swap(g_pendingKeys);
    return out;
}

// ---- Game / Camera Helpers ------------------------------------------------

static void destroyBenchCams() {
    if (g_camNext != 0) {
        CAM::DESTROY_CAM(g_camNext, FALSE);
        g_camNext = 0;
    }
    if (g_cam != 0) {
        CAM::DESTROY_CAM(g_cam, FALSE);
        g_cam = 0;
    }
}

static void startNativeInterpSegment(const vb::BenchmarkScene& sc, size_t segIdx, double totalDurationSec) {
    if (!g_route.valid() || segIdx >= g_route.segLen.size()) return;

    float frac = (g_route.totalLen > 0.01f) ? (g_route.segLen[segIdx] / g_route.totalLen) : 1.0f;
    int segMs  = static_cast<int>(totalDurationSec * static_cast<double>(frac) * 1000.0);
    if (segMs < 400) segMs = 400;

    // Create target camera at waypoint segIdx + 1 and let RAGE's native C++ engine
    // interpolate position + rotation at FULL render framerate (90/120/240 FPS)!
    if (g_camNext != 0) {
        // Previous target becomes the new "from" camera
        if (g_cam != 0) CAM::DESTROY_CAM(g_cam, FALSE);
        g_cam     = g_camNext;
        g_camNext = 0;
    }

    g_camNext = CAM::CREATE_CAMERA_WITH_PARAMS(
        joaat("DEFAULT_SCRIPTED_CAMERA"),
        g_route.camPts[segIdx + 1],
        {0.0f, 0.0f, 0.0f},
        sc.fov,
        FALSE,
        2
    );
    CAM::POINT_CAM_AT_COORD(g_camNext, g_route.lookPts[segIdx + 1]);
    CAM::SET_CAM_ACTIVE_WITH_INTERP(g_camNext, g_cam, segMs, 0, 0);

    g_segIndex  = segIdx;
    g_segEndSec = nowSec() + (static_cast<double>(segMs) / 1000.0);
}

static void safeRestoreWorld() {
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    destroyBenchCams();
    STREAMING::NEW_LOAD_SCENE_STOP();
    STREAMING::CLEAR_FOCUS();
    CLOCK::PAUSE_CLOCK(FALSE, FALSE);
    MISC::CLEAR_OVERRIDE_WEATHER();
    MISC::CLEAR_WEATHER_TYPE_PERSIST();

    Entity ped = PLAYER::PLAYER_PED_ID();
    if (ped.valid()) {
        if (g_savedPlayer.valid) {
            ENTITY::SET_ENTITY_COORDS(ped, g_savedPlayer.coords, FALSE, FALSE, FALSE, FALSE, -1.0f);
        }
        ENTITY::FREEZE_ENTITY_POSITION(ped, FALSE);
        ENTITY::SET_ENTITY_VISIBLE(ped, TRUE);
        ENTITY::SET_ENTITY_INVINCIBLE(ped, FALSE);
    }
    g_savedPlayer.valid = false;
}

static void applySceneEnvironment(const vb::BenchmarkScene& sc) {
    CLOCK::SET_CLOCK_TIME(sc.hour, sc.minute, 0, FALSE);
    CLOCK::PAUSE_CLOCK(TRUE, FALSE);
    if (!sc.weather.empty()) {
        MISC::SET_WEATHER_TYPE(joaat(sc.weather.c_str()), TRUE, FALSE, TRUE, 0.0f, FALSE, FALSE);
    }
}

static void beginSceneWarmup(int sceneIdx) {
    const auto& sc = g_cfg.scenes[static_cast<size_t>(sceneIdx)];
    Entity ped = PLAYER::PLAYER_PED_ID();

    // Save player position once at start of benchmark
    if (!g_savedPlayer.valid && ped.valid()) {
        g_savedPlayer.coords = ENTITY::GET_ENTITY_COORDS(ped, FALSE);
        g_savedPlayer.valid  = true;
    }

    // Lock time & weather
    applySceneEnvironment(sc);

    // Move frozen invisible player ped to scene start so world streams naturally
    if (ped.valid()) {
        ENTITY::SET_ENTITY_INVINCIBLE(ped, TRUE);
        ENTITY::SET_ENTITY_VISIBLE(ped, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(ped, TRUE);
        ENTITY::SET_ENTITY_COORDS(ped, sc.startPos, FALSE, FALSE, FALSE, FALSE, -1.0f);
    }

    // Force streaming focus & sphere load
    STREAMING::SET_FOCUS_POS_AND_VEL(sc.startPos, {0.0f, 0.0f, 0.0f});
    STREAMING::NEW_LOAD_SCENE_START_SPHERE(sc.startPos, 250.0f, 0);

    // Destroy previous cams if any, create fresh scripted camera
    destroyBenchCams();
    g_route.clear();
    g_routeBuilt      = false;
    g_popFilled       = false;
    g_lastRouteTrySec = 0.0;
    g_segIndex        = 0;
    g_cam = CAM::CREATE_CAMERA_WITH_PARAMS(
        joaat("DEFAULT_SCRIPTED_CAMERA"),
        sc.startPos,
        {0.0f, 0.0f, 0.0f},
        sc.fov,
        TRUE,
        2
    );
    CAM::POINT_CAM_AT_COORD(g_cam, sc.lookStart);
    CAM::SET_CAM_ACTIVE(g_cam, TRUE);
    CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);

    g_state         = BenchState::Warmup;
    g_phaseStartSec = nowSec();
    vlog("Warmup scene %d/%d: %s", static_cast<int>(g_queuePos) + 1,
         static_cast<int>(g_runQueue.size()), sc.name.c_str());
}

static double effectiveSceneDuration(const vb::BenchmarkScene& sc) {
    double base = g_quickMode ? (std::min)(10.0, static_cast<double>(sc.durationSec))
                              : static_cast<double>(sc.durationSec);
    return base * static_cast<double>(g_cfg.durationScale);
}

static void startBenchmark(const std::vector<int>& sceneIndices, bool quickMode) {
    if (sceneIndices.empty() || g_cfg.scenes.empty()) return;
    g_baseQueue = sceneIndices;
    g_quickMode = quickMode;
    g_runQueue.clear();
    for (int p = 0; p < g_numPasses; ++p) {
        for (int idx : sceneIndices) g_runQueue.push_back(idx);
    }
    g_queuePos = 0;
    g_hudCache.lastRefreshSec = 0.0;
    vb::dxgiBeginSession();
    vb::dxgiResetRecording();
    beginSceneWarmup(g_runQueue[0]);
    char nbuf[96];
    std::snprintf(nbuf, sizeof(nbuf), "ViceBenchmark started (%s, %dx pass%s)",
                  quickMode ? "Quick 10s" : "Standard",
                  g_numPasses, g_numPasses > 1 ? "es" : "");
    showNotification(nbuf);
}

static void abortBenchmark() {
    vb::dxgiEndSession();
    safeRestoreWorld();
    g_state = BenchState::Idle;
    showNotification("ViceBenchmark aborted");
    vlog("Benchmark aborted by user");
}

static void finishBenchmark() {
    vb::dxgiStopRecording();
    auto samples = vb::dxgiTakeRecordedSamples();
    bool dxgiWasActive = vb::dxgiHookActive();
    vb::dxgiEndSession(); // frees sample buffer & returns Present hook to 1-branch passthrough
    safeRestoreWorld();

    // Preserve previous run for A/B delta comparison before replacing g_lastReport
    if (g_hasReport && g_lastReport.overall.frameCount > 0) {
        g_prevOverall   = g_lastReport.overall;
        g_prevTimestamp = g_lastReport.timestamp;
        g_hasPrevStats  = true;
    }

    std::vector<std::string> names;
    names.reserve(g_cfg.scenes.size());
    for (const auto& s : g_cfg.scenes) names.push_back(s.name);

    std::string timingSrc = dxgiWasActive ? "DXGI Present" : "Script Tick (fallback)";
    auto adapter = vb::dxgiGetAdapterInfo();

    g_lastReport = vb::buildReport(samples, names, timingSrc, adapter, g_modsDir, g_numPasses, g_quickMode);
    if (g_cfg.saveCsvAndJson) {
        if (vb::saveReportFiles(g_lastReport, samples, names, g_resultsDir)) {
            vlog("Saved report: %s and %s", g_lastReport.jsonPath.c_str(), g_lastReport.csvPath.c_str());
        } else {
            vlog("Failed to save report files in %s", g_resultsDir.c_str());
        }
    }
    g_hasReport = true;
    g_state     = BenchState::Summary;

    char msg[160];
    std::snprintf(msg, sizeof(msg), "Benchmark done: %.1f Avg FPS | %.1f 1%% Low | Grade %c",
                  g_lastReport.overall.avgFps, g_lastReport.overall.low1PctFps,
                  g_lastReport.overall.stabilityGrade);
    showNotification(msg);
    vlog("%s", msg);
}

static void captureCurrentCameraScene() {
    Vector3 pos = CAM::GET_FINAL_RENDERED_CAM_COORD();
    float   fov = CAM::GET_FINAL_RENDERED_CAM_FOV();
    if (fov < 20.0f || fov > 120.0f) fov = 55.0f;

    // Look 120m ahead in current heading/forward approximation or offset slightly
    Vector3 endPos  = {pos.x + 120.0f, pos.y + 120.0f, pos.z};
    Vector3 lookA   = {pos.x + 80.0f,  pos.y + 80.0f,  pos.z - 8.0f};
    Vector3 lookB   = {endPos.x + 80.0f, endPos.y + 80.0f, endPos.z - 8.0f};

    vb::BenchmarkScene sc;
    sc.name        = "Custom Scene " + std::to_string(g_cfg.scenes.size() + 1);
    sc.description = "Captured from in-game camera";
    sc.startPos    = pos;
    sc.endPos      = endPos;
    sc.lookStart   = lookA;
    sc.lookEnd     = lookB;
    sc.fov         = fov;
    sc.warmupSec   = 4.0f;
    sc.durationSec = 15.0f;
    sc.hour        = CLOCK::GET_CLOCK_HOURS();
    sc.minute      = 0;
    sc.weather     = "sunny";

    if (vb::appendCustomSceneToIni(g_iniPath, sc)) {
        g_cfg.scenes.push_back(sc);
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Saved custom scene at (%.0f, %.0f, %.0f) to ViceBenchmark.ini",
                      pos.x, pos.y, pos.z);
        showNotification(msg);
        vlog("%s", msg);
    } else {
        showNotification("Failed to write ViceBenchmark.ini");
    }
}

static bool copyTextToClipboard(const std::string& utf8) {
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (wlen <= 0) return false;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(wlen) * sizeof(wchar_t));
    if (!hMem) return false;
    wchar_t* dst = static_cast<wchar_t*>(GlobalLock(hMem));
    if (!dst) { GlobalFree(hMem); return false; }
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, dst, wlen);
    GlobalUnlock(hMem);
    if (!OpenClipboard(nullptr)) { GlobalFree(hMem); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        CloseClipboard();
        GlobalFree(hMem);
        return false;
    }
    CloseClipboard();
    return true;
}

static void copyReportToClipboard() {
    if (!g_hasReport) return;
    const auto& r  = g_lastReport;
    const auto& ov = r.overall;

    char buf[2048];
    int pos = 0;
    pos += std::snprintf(buf + pos, sizeof(buf) - pos,
        "**ViceBenchmark v1.1 Results (VODKA / GTA VI)**\n"
        "```text\n"
        "GPU   : %s (%llu MB) | Res: %dx%d\n"
        "CPU   : %s (%dT) | RAM: %llu GB\n"
        "VODKA : %s\n"
        "Run   : %s (%dx pass%s) | %s | %zu frames (%.1fs)\n"
        "---------------------------------------------------------------\n"
        "AVG FPS   : %6.1f  (%.2f ms avg)",
        r.adapter.gpuName.empty() ? "Unknown GPU" : r.adapter.gpuName.c_str(),
        static_cast<unsigned long long>(r.adapter.dedicatedVramMB),
        r.adapter.width, r.adapter.height,
        r.cpuName.empty() ? "Unknown CPU" : r.cpuName.c_str(),
        r.cpuThreads,
        static_cast<unsigned long long>(r.ramGB),
        r.vodka.summary.c_str(),
        r.quickMode ? "Quick 10s" : "Standard",
        r.passes, r.passes > 1 ? "es" : "",
        r.timingSource.c_str(),
        ov.frameCount, ov.durationSec,
        ov.avgFps, ov.avgMs);

    if (g_hasPrevStats && g_prevOverall.avgFps > 0.1) {
        double d = ov.avgFps - g_prevOverall.avgFps;
        pos += std::snprintf(buf + pos, sizeof(buf) - pos, "  [%+.1f / %+.1f%%]", d, (d / g_prevOverall.avgFps) * 100.0);
    }
    pos += std::snprintf(buf + pos, sizeof(buf) - pos,
        "\nMEDIAN FPS: %6.1f  (%.2f ms p50)\n"
        "1%% LOW    : %6.1f  (%.2f ms p99)\n"
        "0.1%% LOW  : %6.1f  (%.2f ms p99.9)\n"
        "Stability : %.1f%% Smooth (Grade %c) | Worst Spike: %.1f ms\n"
        "Frametime : Min %.2f | p95 %.2f | p99 %.2f | Max %.2f ms\n"
        "Hitches   : >33ms: %zu | >50ms: %zu | >100ms: %zu\n",
        ov.medianFps, ov.medianMs,
        ov.low1PctFps, ov.p99Ms,
        ov.low01PctFps, ov.p999Ms,
        ov.smoothFramePct, ov.stabilityGrade, ov.maxMs,
        ov.minMs, ov.p95Ms, ov.p99Ms, ov.maxMs,
        ov.hitchesOver33ms, ov.hitchesOver50ms, ov.hitchesOver100ms);

    if (!r.scenes.empty()) {
        pos += std::snprintf(buf + pos, sizeof(buf) - pos,
            "---------------------------------------------------------------\n"
            "Scene                          Avg    Med   1%%Low  0.1%%Low\n");
        for (const auto& sr : r.scenes) {
            pos += std::snprintf(buf + pos, sizeof(buf) - pos,
                "%-28.28s %5.1f  %5.1f   %5.1f    %5.1f\n",
                sr.sceneName.c_str(), sr.stats.avgFps, sr.stats.medianFps,
                sr.stats.low1PctFps, sr.stats.low01PctFps);
        }
    }
    std::snprintf(buf + pos, sizeof(buf) - pos, "```");

    if (copyTextToClipboard(buf)) {
        g_copiedUntilSec = nowSec() + 3.0;
        showNotification("Copied Discord/Fluxer results to clipboard!");
    } else {
        showNotification("Failed to access Windows clipboard");
    }
}

// ---- Overlay Drawing ------------------------------------------------------

static void drawMenuOverlay() {
    const float x = 0.028f;
    const float y = 0.075f;
    const float w = 0.315f;

    std::vector<std::string> items;
    items.push_back("Run Full Suite (" + std::to_string(g_cfg.scenes.size()) + " Scenes · 20s)");
    items.push_back("Run Quick Suite (" + std::to_string(g_cfg.scenes.size()) + " Scenes · 10s)");
    items.push_back("Multi-Pass Average: " + std::to_string(g_numPasses) + "x Pass" + (g_numPasses > 1 ? "es" : "") + "  [Enter to cycle]");
    for (size_t i = 0; i < g_cfg.scenes.size(); ++i) {
        items.push_back("Scene " + std::to_string(i + 1) + ": " + g_cfg.scenes[i].name);
    }
    items.push_back("Capture Current Camera -> INI");
    items.push_back("Reload ViceBenchmark.ini");

    auto up = vb::updaterGetStatus();
    int updateRowIdx = static_cast<int>(items.size());
    switch (up.state) {
        case vb::UpdateState::Available:
            items.push_back(">> Update to " + up.latestVersion + " (Download & Reload)");
            break;
        case vb::UpdateState::Downloading:
            items.push_back("Downloading " + up.latestVersion + "... (" + std::to_string(up.progressPct) + "%)");
            break;
        case vb::UpdateState::Checking:
            items.push_back("Checking GitHub for Updates...");
            break;
        case vb::UpdateState::UpToDate:
            items.push_back(std::string("Check for Updates (v") + vb::kCurrentVersion + " · Up to date)");
            break;
        case vb::UpdateState::Failed:
            items.push_back("Update Failed (" + up.errorMsg + ") · Retry");
            break;
        default:
            items.push_back(std::string("Check for Updates (v") + vb::kCurrentVersion + ")");
            break;
    }

    if (g_hasReport) {
        items.push_back("View Last Benchmark Results");
    }

    if (g_menuIndex < 0) g_menuIndex = static_cast<int>(items.size()) - 1;
    if (g_menuIndex >= static_cast<int>(items.size())) g_menuIndex = 0;

    const float headerH = 0.082f;
    const float rowH    = 0.036f;
    const float footerH = 0.062f;
    const float totalH  = headerH + rowH * static_cast<float>(items.size()) + footerH;

    drawGlassPanel(x, y, w, totalH, kBgDark);
    drawViceAccentBar(x, y, w, 0.0045f);

    // Header
    drawText("VICE BENCHMARK", x + 0.014f, y + 0.015f, 0.025f, kTextWhite, 0);

    bool dxgiOk = vb::dxgiHookActive();
    const float badgeW = 0.092f;
    const float badgeX = x + w - badgeW - 0.012f;
    if (up.state == vb::UpdateState::Available) {
        std::string upTag = "NEW " + up.latestVersion;
        drawRect(badgeX, y + 0.016f, badgeW, 0.022f, 0x3EE68B33);
        drawText(upTag.c_str(), badgeX + badgeW * 0.5f, y + 0.019f, 0.012f, kGoodGreen, 1);
    } else {
        drawRect(badgeX, y + 0.016f, badgeW, 0.022f, dxgiOk ? 0x3EE68B22 : 0xFFD14722);
        drawText(dxgiOk ? "DXGI PRESENT" : "SCRIPT TICK", badgeX + badgeW * 0.5f, y + 0.019f, 0.012f,
                 dxgiOk ? kGoodGreen : kWarnYellow, 1);
    }

    auto adapter = vb::dxgiGetAdapterInfo();
    char sub[128];
    if (!adapter.gpuName.empty()) {
        std::snprintf(sub, sizeof(sub), "%s  |  Live: %.1f FPS",
                      adapter.gpuName.c_str(), vb::dxgiRecentAvgFps());
    } else {
        std::snprintf(sub, sizeof(sub), "Deterministic Multi-Scene Road Benchmark");
    }
    drawText(sub, x + 0.014f, y + 0.050f, 0.013f, kTextMuted, 0);
    drawRect(x + 0.012f, y + headerH - 0.006f, w - 0.024f, 0.0012f, kBorderSub);

    // Menu rows
    float ry = y + headerH;
    for (size_t i = 0; i < items.size(); ++i) {
        bool sel = (static_cast<int>(i) == g_menuIndex);
        if (sel) {
            drawRect(x + 0.008f, ry, w - 0.016f, rowH - 0.003f, kBgSelect);
            drawRect(x + 0.008f, ry, 0.004f, rowH - 0.003f, kAccentPink);
            drawRect(x + 0.012f, ry, 0.0015f, rowH - 0.003f, kAccentCyan);
        } else if (i % 2 == 1) {
            drawRect(x + 0.008f, ry, w - 0.016f, rowH - 0.003f, kBgRowAlt);
        }
        uint32_t textCol = sel ? kTextWhite : kTextSoft;
        if (static_cast<int>(i) == updateRowIdx && up.state == vb::UpdateState::Available) {
            textCol = kGoodGreen;
        }
        drawText(items[i].c_str(), x + 0.020f, ry + 0.008f, 0.0155f, textCol, 0);
        ry += rowH;
    }

    // Footer
    drawRect(x + 0.012f, ry + 0.004f, w - 0.024f, 0.0012f, kBorderSub);
    if (g_menuIndex >= 3 && g_menuIndex < 3 + static_cast<int>(g_cfg.scenes.size())) {
        const auto& sc = g_cfg.scenes[static_cast<size_t>(g_menuIndex - 3)];
        drawText(sc.description.c_str(), x + 0.014f, ry + 0.012f, 0.0125f, kAccentCyan, 0);
    } else if (g_menuIndex == 1) {
        drawText("Fast 10s/scene pass for rapid graphics & build A/B testing", x + 0.014f, ry + 0.012f, 0.0125f, kAccentCyan, 0);
    } else if (g_menuIndex == 2) {
        drawText("Run 2x or 3x back-to-back passes to average out traffic variance", x + 0.014f, ry + 0.012f, 0.0125f, kAccentCyan, 0);
    } else {
        drawText("Zero-idle overhead · 4 Hz HUD · Native road-following camera", x + 0.014f, ry + 0.012f, 0.0125f, kAccentCyan, 0);
    }
    drawText("Up/Down: Select   |   Enter: Run   |   F11 / Esc: Close",
             x + 0.014f, ry + 0.036f, 0.0115f, kTextMuted, 0);
}

static void drawLiveHudOverlay() {
    if (!g_cfg.showLiveHud) return;
    const auto& sc = g_cfg.scenes[static_cast<size_t>(g_runQueue[g_queuePos])];
    bool isWarmup  = (g_state == BenchState::Warmup);

    // Throttle telemetry math & string/graph updates to 4 Hz (every 250ms) to cut D2D repaints by ~85%
    double now = nowSec();
    if (now - g_hudCache.lastRefreshSec >= 0.25) {
        g_hudCache.lastRefreshSec = now;
        g_hudCache.targetS = isWarmup ? (sc.warmupSec * g_cfg.warmupScale)
                                      : static_cast<float>(effectiveSceneDuration(sc));
        g_hudCache.elapsed = static_cast<float>(now - g_phaseStartSec);
        g_hudCache.frac    = (g_hudCache.targetS > 0.01f)
                                 ? (std::min)(1.0f, (std::max)(0.0f, g_hudCache.elapsed / g_hudCache.targetS))
                                 : 0.0f;
        g_hudCache.liveFps = vb::dxgiRecentAvgFps();
        g_hudCache.liveFt  = vb::dxgiLastFrametimeMs();
        g_hudCache.live1p  = vb::dxgiRecentLow1PctFps();
        vb::dxgiCopyRecentFrametimes(g_hudCache.recent, 90, g_hudCache.recentCount);

        size_t baseLen   = g_baseQueue.empty() ? 1 : g_baseQueue.size();
        int curPass      = static_cast<int>(g_queuePos / baseLen) + 1;
        int sceneInPass  = static_cast<int>(g_queuePos % baseLen) + 1;
        if (g_numPasses > 1) {
            std::snprintf(g_hudCache.phaseBuf, sizeof(g_hudCache.phaseBuf), "PASS %d/%d · SCENE %d/%d · %s",
                          curPass, g_numPasses, sceneInPass, static_cast<int>(baseLen),
                          isWarmup ? "WARMUP" : "REC");
        } else {
            std::snprintf(g_hudCache.phaseBuf, sizeof(g_hudCache.phaseBuf), "SCENE %d/%d · %s",
                          sceneInPass, static_cast<int>(baseLen),
                          isWarmup ? "WARMUP" : "BENCHMARKING");
        }
        std::snprintf(g_hudCache.timeBuf, sizeof(g_hudCache.timeBuf), "%.1fs / %.0fs",
                      g_hudCache.elapsed, g_hudCache.targetS);
        std::snprintf(g_hudCache.heroBuf, sizeof(g_hudCache.heroBuf), "%.0f", g_hudCache.liveFps);
        std::snprintf(g_hudCache.ftBuf,   sizeof(g_hudCache.ftBuf),   "FT  %.1f ms", g_hudCache.liveFt);
        std::snprintf(g_hudCache.lowBuf,  sizeof(g_hudCache.lowBuf),  "1%%  %.1f fps", g_hudCache.live1p);
    }

    // Sleek Vice City glass HUD card (top-right, benchmark-only, 4 Hz refresh)
    const float w = 0.255f;
    const float h = 0.198f;
    const float x = 1.0f - w - 0.018f;
    const float y = 0.022f;

    drawGlassPanel(x, y, w, h, kBgDark);
    if (isWarmup) {
        drawRect(x, y, w, 0.004f, kWarnYellow);
    } else {
        drawViceAccentBar(x, y, w, 0.004f);
    }

    drawText(g_hudCache.phaseBuf, x + 0.012f, y + 0.010f, 0.0125f, isWarmup ? kWarnYellow : kAccentCyan, 0);
    drawText(g_hudCache.timeBuf,  x + w - 0.012f, y + 0.010f, 0.0125f, kTextMuted, 2);
    drawText(sc.name.c_str(),     x + 0.012f, y + 0.028f, 0.016f, kTextWhite, 0);

    drawText(g_hudCache.heroBuf, x + 0.012f, y + 0.050f, 0.036f, fpsColor(g_hudCache.liveFps), 0);
    drawText("FPS",              x + 0.068f, y + 0.068f, 0.013f, kTextMuted, 0);

    drawText(g_hudCache.ftBuf,  x + w - 0.012f, y + 0.054f, 0.0135f, ftColor(g_hudCache.liveFt), 2);
    drawText(g_hudCache.lowBuf, x + w - 0.012f, y + 0.074f, 0.0135f,
             g_hudCache.live1p > 0.1f ? fpsColor(g_hudCache.live1p) : kTextMuted, 2);

    const float pbX = x + 0.012f;
    const float pbY = y + 0.098f;
    const float pbW = w - 0.024f;
    const float pbH = 0.006f;
    drawRect(pbX, pbY, pbW, pbH, kBarBg);
    drawRect(pbX, pbY, pbW * g_hudCache.frac, pbH, isWarmup ? kWarnYellow : kAccentPink);

    const float gx = x + 0.012f;
    const float gy = y + 0.112f;
    const float gw = w - 0.024f;
    const float gh = 0.062f;
    drawRect(gx, gy, gw, gh, 0x06080EE8);
    drawRect(gx, gy, gw, 0.001f, kBorderSub);
    drawRect(gx, gy + gh - 0.001f, gw, 0.001f, kBorderSub);

    const float maxMs = 50.0f;
    float y60 = gy + gh * (1.0f - 16.67f / maxMs);
    float y30 = gy + gh * (1.0f - 33.33f / maxMs);
    drawRect(gx, y60, gw, 0.001f, 0x3EE68B55);
    drawRect(gx, y30, gw, 0.001f, 0xFFD14755);
    drawText("60", gx + 0.003f, y60 - 0.013f, 0.010f, 0x3EE68B99, 0);
    drawText("30", gx + 0.003f, y30 - 0.013f, 0.010f, 0xFFD14799, 0);

    if (g_hudCache.recentCount > 0) {
        float barW = gw / 90.0f;
        for (int i = 0; i < g_hudCache.recentCount; ++i) {
            float ft = g_hudCache.recent[i];
            float bh = (std::min)(1.0f, ft / maxMs) * (gh - 0.003f);
            float bx = gx + static_cast<float>(90 - g_hudCache.recentCount + i) * barW;
            drawRect(bx, gy + gh - 0.0015f - bh, (std::max)(0.0012f, barW - 0.0003f), bh, ftColor(ft));
        }
    }

    drawText("FRAMETIME (0-50 ms · 4Hz)", gx, y + h - 0.019f, 0.0105f, kTextMuted, 0);
    drawText("F11 / Esc: Abort", x + w - 0.012f, y + h - 0.019f, 0.0105f, kTextMuted, 2);
}

static void drawSummaryOverlay() {
    const auto& r  = g_lastReport;
    const auto& ov = r.overall;

    const float w = 0.68f;
    const float x = (1.0f - w) * 0.5f;
    const float sceneRows = static_cast<float>(r.scenes.size());
    const float h = 0.505f + sceneRows * 0.036f;
    const float y = (std::max)(0.035f, (1.0f - h) * 0.5f);

    drawGlassPanel(x, y, w, h, kBgDark);
    drawViceAccentBar(x, y, w, 0.0055f);

    // Header + timing source badge
    drawText("VICE BENCHMARK RESULTS", x + 0.022f, y + 0.018f, 0.028f, kTextWhite, 0);

    bool isDxgi = (r.timingSource == "DXGI Present");
    const float bW = 0.098f;
    const float bX = x + w - bW - 0.022f;
    drawRect(bX, y + 0.020f, bW, 0.024f, isDxgi ? 0x3EE68B22 : 0xFFD14722);
    drawText(r.timingSource.c_str(), bX + bW * 0.5f, y + 0.024f, 0.0125f,
             isDxgi ? kGoodGreen : kWarnYellow, 1);

    // System metadata lines (GPU, CPU, RAM, VODKA Settings)
    char sysBuf1[256];
    std::snprintf(sysBuf1, sizeof(sysBuf1), "GPU: %s   |   CPU: %s (%dT)   |   RAM: %llu GB",
                  r.adapter.gpuName.empty() ? "Unknown GPU" : r.adapter.gpuName.c_str(),
                  r.cpuName.empty() ? "Unknown CPU" : r.cpuName.c_str(),
                  r.cpuThreads, static_cast<unsigned long long>(r.ramGB));
    drawText(sysBuf1, x + 0.022f, y + 0.052f, 0.0125f, kTextSoft, 0);

    char sysBuf2[256];
    std::snprintf(sysBuf2, sizeof(sysBuf2), "VODKA: %s   |   %dx%d   |   %s (%dx) · %zu frames",
                  r.vodka.summary.c_str(), r.adapter.width, r.adapter.height,
                  r.quickMode ? "Quick" : "Std", r.passes, ov.frameCount);
    drawText(sysBuf2, x + 0.022f, y + 0.070f, 0.012f, kAccentCyan, 0);

    // 4 Elevated KPI cards with delta vs previous run
    const float kpiY  = y + 0.094f;
    const float kpiH  = 0.118f;
    const float gap   = 0.012f;
    const float cardW = (w - 0.044f - gap * 3.0f) / 4.0f;

    struct Kpi { const char* label; double val; double prevVal; char sub[48]; uint32_t col; };
    Kpi kpis[4];
    kpis[0] = {"AVG FPS",    ov.avgFps,      g_prevOverall.avgFps,      "", fpsColor(ov.avgFps)};
    kpis[1] = {"MEDIAN FPS", ov.medianFps,   g_prevOverall.medianFps,   "", fpsColor(ov.medianFps)};
    kpis[2] = {"1% LOW",     ov.low1PctFps,  g_prevOverall.low1PctFps,  "", fpsColor(ov.low1PctFps)};
    kpis[3] = {"0.1% LOW",   ov.low01PctFps, g_prevOverall.low01PctFps, "", fpsColor(ov.low01PctFps)};
    std::snprintf(kpis[0].sub, sizeof(kpis[0].sub), "%.2f ms avg",   ov.avgMs);
    std::snprintf(kpis[1].sub, sizeof(kpis[1].sub), "%.2f ms p50",   ov.medianMs);
    std::snprintf(kpis[2].sub, sizeof(kpis[2].sub), "%.2f ms p99",   ov.p99Ms);
    std::snprintf(kpis[3].sub, sizeof(kpis[3].sub), "%.2f ms p99.9", ov.p999Ms);

    for (int i = 0; i < 4; ++i) {
        float cx = x + 0.022f + static_cast<float>(i) * (cardW + gap);
        drawGlassPanel(cx, kpiY, cardW, kpiH, kBgCard);
        drawRect(cx, kpiY, cardW, 0.003f, kpis[i].col);
        drawText(kpis[i].label, cx + cardW * 0.5f, kpiY + 0.010f, 0.0125f, kTextMuted, 1);

        char vbuf[32];
        std::snprintf(vbuf, sizeof(vbuf), "%.1f", kpis[i].val);
        drawText(vbuf, cx + cardW * 0.5f, kpiY + 0.030f, 0.032f, kpis[i].col, 1);
        drawText(kpis[i].sub, cx + cardW * 0.5f, kpiY + 0.070f, 0.012f, kTextSoft, 1);

        if (g_hasPrevStats && kpis[i].prevVal > 0.1) {
            double diff = kpis[i].val - kpis[i].prevVal;
            double pct  = (diff / kpis[i].prevVal) * 100.0;
            char dbuf[48];
            std::snprintf(dbuf, sizeof(dbuf), "%+.1f (%+.1f%%)", diff, pct);
            uint32_t dcol = (diff >= 0.2) ? kGoodGreen : ((diff <= -0.2) ? kBadRed : kTextMuted);
            uint32_t dbg  = (diff >= 0.2) ? 0x3EE68B1E : ((diff <= -0.2) ? 0xFF4D5E1E : 0xFFFFFF10);
            drawRect(cx + 0.012f, kpiY + 0.089f, cardW - 0.024f, 0.020f, dbg);
            drawText(dbuf, cx + cardW * 0.5f, kpiY + 0.092f, 0.0115f, dcol, 1);
        } else {
            drawText("baseline run", cx + cardW * 0.5f, kpiY + 0.092f, 0.011f, 0x64748BFF, 1);
        }
    }

    // Frametime, Stability Score & Hitch detail strip
    const float detY = kpiY + kpiH + 0.014f;
    drawGlassPanel(x + 0.022f, detY, w - 0.044f, 0.050f, kBgCard);
    char det1[200];
    std::snprintf(det1, sizeof(det1),
                  "Frametime (ms)   Min: %.2f   |   p50: %.2f   |   p95: %.2f   |   p99: %.2f   |   Worst Spike: %.1f",
                  ov.minMs, ov.medianMs, ov.p95Ms, ov.p99Ms, ov.maxMs);
    drawText(det1, x + 0.034f, detY + 0.007f, 0.013f, kTextWhite, 0);

    char det2[200];
    std::snprintf(det2, sizeof(det2),
                  "Stability: %.1f%% Smooth (Grade %c)   |   Hitches  >33ms: %zu   >50ms: %zu   >100ms: %zu",
                  ov.smoothFramePct, ov.stabilityGrade,
                  ov.hitchesOver33ms, ov.hitchesOver50ms, ov.hitchesOver100ms);
    uint32_t stabCol = (ov.stabilityGrade == 'S' || ov.stabilityGrade == 'A') ? kGoodGreen
                     : (ov.stabilityGrade == 'B' ? kAccentCyan
                     : (ov.stabilityGrade == 'C' ? kWarnYellow : kBadRed));
    drawText(det2, x + 0.034f, detY + 0.028f, 0.013f, stabCol, 0);

    // Per-scene breakdown table WITH horizontal visual FPS bars
    float ty = detY + 0.062f;
    drawText("SCENE",         x + 0.026f, ty, 0.0125f, kAccentCyan, 0);
    drawText("FPS BAR",       x + 0.255f, ty, 0.0125f, kAccentCyan, 0);
    drawText("AVG",           x + 0.435f, ty, 0.0125f, kAccentCyan, 2);
    drawText("MED",           x + 0.495f, ty, 0.0125f, kAccentCyan, 2);
    drawText("1% LOW",        x + 0.560f, ty, 0.0125f, kAccentCyan, 2);
    drawText("0.1% LOW",      x + 0.620f, ty, 0.0125f, kAccentCyan, 2);
    drawText("H>50",          x + w - 0.024f, ty, 0.0125f, kAccentCyan, 2);
    ty += 0.024f;
    drawRect(x + 0.022f, ty - 0.003f, w - 0.044f, 0.0012f, kBorderSub);

    // Find max scene FPS to scale visual bars cleanly (minimum scale 60 FPS)
    double barMaxFps = 60.0;
    for (const auto& sr : r.scenes) {
        if (sr.stats.avgFps > barMaxFps) barMaxFps = sr.stats.avgFps * 1.1;
    }

    for (size_t i = 0; i < r.scenes.size(); ++i) {
        const auto& sr = r.scenes[i];
        if (i % 2 == 0) {
            drawRect(x + 0.022f, ty, w - 0.044f, 0.033f, kBgRowAlt);
        }
        drawText(sr.sceneName.c_str(), x + 0.026f, ty + 0.008f, 0.0135f, kTextWhite, 0);

        // Visual horizontal FPS bar (avg + subtle 1% low marker)
        const float bx = x + 0.255f;
        const float by = ty + 0.011f;
        const float bw = 0.125f;
        const float bh = 0.011f;
        float avgFrac  = static_cast<float>((std::min)(1.0, sr.stats.avgFps / barMaxFps));
        float lowFrac  = static_cast<float>((std::min)(1.0, sr.stats.low1PctFps / barMaxFps));
        drawRect(bx, by, bw, bh, kBarBg);
        drawRect(bx, by, bw * avgFrac, bh, fpsColor(sr.stats.avgFps));
        drawRect(bx + bw * lowFrac, by - 0.002f, 0.0016f, bh + 0.004f, kTextWhite);

        char b[32];
        std::snprintf(b, sizeof(b), "%.1f", sr.stats.avgFps);
        drawText(b, x + 0.435f, ty + 0.008f, 0.0135f, fpsColor(sr.stats.avgFps), 2);
        std::snprintf(b, sizeof(b), "%.1f", sr.stats.medianFps);
        drawText(b, x + 0.495f, ty + 0.008f, 0.0135f, kTextSoft, 2);
        std::snprintf(b, sizeof(b), "%.1f", sr.stats.low1PctFps);
        drawText(b, x + 0.560f, ty + 0.008f, 0.0135f, fpsColor(sr.stats.low1PctFps), 2);
        std::snprintf(b, sizeof(b), "%.1f", sr.stats.low01PctFps);
        drawText(b, x + 0.620f, ty + 0.008f, 0.0135f, fpsColor(sr.stats.low01PctFps), 2);
        std::snprintf(b, sizeof(b), "%zu", sr.stats.hitchesOver50ms);
        drawText(b, x + w - 0.024f, ty + 0.008f, 0.0135f,
                 sr.stats.hitchesOver50ms == 0 ? kGoodGreen : kWarnYellow, 2);
        ty += 0.036f;
    }

    // Footer: saved path + clipboard toast + controls
    float fy = y + h - 0.052f;
    drawRect(x + 0.022f, fy - 0.006f, w - 0.044f, 0.0012f, kBorderSub);
    if (nowSec() < g_copiedUntilSec) {
        drawText("COPIED DISCORD / FLUXER RESULTS TO CLIPBOARD!", x + 0.022f, fy, 0.0125f, kGoodGreen, 0);
    } else if (!r.jsonPath.empty()) {
        std::string saved = "Saved JSON & CSV -> " + r.jsonPath;
        drawText(saved.c_str(), x + 0.022f, fy, 0.0115f, kTextMuted, 0);
    }
    drawText("C: Copy Discord Summary   |   Enter / R: Run Again   |   F11 / Esc: Close",
             x + w * 0.5f, fy + 0.024f, 0.0135f, kAccentCyan, 1);
}

// ---- Main Script Fiber ----------------------------------------------------

void scriptMain() {
    char modPath[MAX_PATH] = {};
    DWORD mpLen = GetModuleFileNameA(g_module, modPath, MAX_PATH);
    g_asiPath    = (mpLen > 0) ? std::string(modPath, mpLen) : (getModuleDir(g_module) + "\\ViceBenchmark.asi");
    g_modsDir    = getModuleDir(g_module);
    g_iniPath    = g_modsDir + "\\ViceBenchmark.ini";
    g_resultsDir = g_modsDir + "\\ViceBenchmark\\results";
    g_cfg        = vb::loadOrCreateConfig(g_iniPath);

    // Load previous run from disk (if any) for immediate A/B delta comparison
    if (vb::loadLatestSavedOverallStats(g_resultsDir, g_prevOverall, g_prevTimestamp)) {
        g_hasPrevStats = true;
        vlog("Loaded previous baseline (%s): %.1f Avg FPS, %.1f 1%% Low",
             g_prevTimestamp.c_str(), g_prevOverall.avgFps, g_prevOverall.low1PctFps);
    }

    bool hooked = vb::dxgiHookInit();
    vb::updaterCheckAsync(false); // quiet 1-time background update check on startup
    vlog("Initialized v%s | DXGI hook: %s | Scenes: %zu | Toggle key: 0x%X",
         vb::kCurrentVersion,
         hooked ? "installed" : "unavailable (fallback to script tick)",
         g_cfg.scenes.size(), g_cfg.toggleKey);
    showNotification("ViceBenchmark v1.1.0 ready (Press F11)");

    for (;;) {
        // Handle background updater state transitions
        {
            auto up = vb::updaterGetStatus();
            if (up.state == vb::UpdateState::Available && !g_notifiedUpdate) {
                g_notifiedUpdate = true;
                g_manualUpdateCheck = false;
                std::string msg = "ViceBenchmark " + up.latestVersion + " available! Press F11 to update";
                showNotification(msg.c_str());
                vlog("%s", msg.c_str());
            } else if (up.state == vb::UpdateState::UpToDate && g_manualUpdateCheck) {
                g_manualUpdateCheck = false;
                std::string msg = std::string("ViceBenchmark v") + vb::kCurrentVersion + " is up to date!";
                showNotification(msg.c_str());
            } else if (up.state == vb::UpdateState::Failed && g_manualUpdateCheck) {
                g_manualUpdateCheck = false;
                std::string msg = "Update check failed: " + up.errorMsg;
                showNotification(msg.c_str());
            } else if (up.state == vb::UpdateState::ReadyToReload && !g_reloadTriggered) {
                g_reloadTriggered = true;
                std::string msg = "Updated to " + up.latestVersion + "! Hot-reloading...";
                showNotification(msg.c_str());
                vlog("%s", msg.c_str());
                requestPluginReload();
            }
        }
        // Auto-run support after world finishes loading
        if (g_cfg.autoRunOnLoad && !g_autoRunDone && g_state == BenchState::Idle) {
            Entity ped = PLAYER::PLAYER_PED_ID();
            if (ped.valid()) {
                if (g_worldReadySec == 0.0) {
                    g_worldReadySec = nowSec();
                } else if (nowSec() - g_worldReadySec >= static_cast<double>(g_cfg.autoRunDelaySec)) {
                    g_autoRunDone = true;
                    std::vector<int> all;
                    for (size_t i = 0; i < g_cfg.scenes.size(); ++i) all.push_back(static_cast<int>(i));
                    startBenchmark(all, false);
                }
            }
        }

        // Process pending keys
        auto keys = drainKeys();
        for (DWORD k : keys) {
            if (g_state == BenchState::Idle) {
                if (static_cast<int>(k) == g_cfg.toggleKey) {
                    g_state = BenchState::Menu;
                }
            } else if (g_state == BenchState::Menu) {
                int nScenes = static_cast<int>(g_cfg.scenes.size());
                int totalItems = 3 + nScenes + 3 + (g_hasReport ? 1 : 0);
                if (static_cast<int>(k) == g_cfg.toggleKey || k == VK_ESCAPE || k == VK_BACK || k == VK_GAMEPAD_B) {
                    g_state = BenchState::Idle;
                } else if (k == VK_UP || k == 'W' || k == VK_GAMEPAD_DPAD_UP) {
                    g_menuIndex = (g_menuIndex - 1 + totalItems) % totalItems;
                } else if (k == VK_DOWN || k == 'S' || k == VK_GAMEPAD_DPAD_DOWN) {
                    g_menuIndex = (g_menuIndex + 1) % totalItems;
                } else if (k == VK_RETURN || k == VK_SPACE || k == VK_GAMEPAD_A) {
                    if (g_menuIndex == 0) {
                        std::vector<int> all;
                        for (int i = 0; i < nScenes; ++i) all.push_back(i);
                        startBenchmark(all, false);
                    } else if (g_menuIndex == 1) {
                        std::vector<int> all;
                        for (int i = 0; i < nScenes; ++i) all.push_back(i);
                        startBenchmark(all, true);
                    } else if (g_menuIndex == 2) {
                        g_numPasses = (g_numPasses % 3) + 1; // 1x -> 2x -> 3x -> 1x
                    } else if (g_menuIndex >= 3 && g_menuIndex < 3 + nScenes) {
                        startBenchmark({g_menuIndex - 3}, false);
                    } else if (g_menuIndex == 3 + nScenes) {
                        captureCurrentCameraScene();
                    } else if (g_menuIndex == 4 + nScenes) {
                        g_cfg = vb::loadOrCreateConfig(g_iniPath);
                        showNotification("Reloaded ViceBenchmark.ini");
                    } else if (g_menuIndex == 5 + nScenes) {
                        auto up = vb::updaterGetStatus();
                        if (up.state == vb::UpdateState::Available) {
                            showNotification(("Downloading ViceBenchmark " + up.latestVersion + "...").c_str());
                            vb::updaterDownloadAsync(g_asiPath);
                        } else if (up.state != vb::UpdateState::Checking && up.state != vb::UpdateState::Downloading) {
                            g_manualUpdateCheck = true;
                            g_notifiedUpdate    = false;
                            vb::updaterCheckAsync(true);
                        }
                    } else if (g_hasReport && g_menuIndex == 6 + nScenes) {
                        g_state = BenchState::Summary;
                    }
                }
            } else if (g_state == BenchState::Warmup || g_state == BenchState::Measuring) {
                if (static_cast<int>(k) == g_cfg.toggleKey || k == VK_ESCAPE || k == VK_BACK) {
                    abortBenchmark();
                    break;
                }
            } else if (g_state == BenchState::Summary) {
                if (static_cast<int>(k) == g_cfg.toggleKey || k == VK_ESCAPE || k == VK_BACK || k == VK_GAMEPAD_B) {
                    g_state = BenchState::Idle;
                } else if (k == 'C' || k == VK_GAMEPAD_X) {
                    copyReportToClipboard();
                } else if (k == VK_RETURN || k == 'R' || k == VK_GAMEPAD_A) {
                    startBenchmark(g_baseQueue, g_quickMode);
                    break;
                }
            }
        }

        // Update active state
        if (g_state == BenchState::Menu || g_state == BenchState::Summary) {
            blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
            if (g_state == BenchState::Menu) drawMenuOverlay();
            else drawSummaryOverlay();
        } else if (g_state == BenchState::Warmup) {
            blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
            int sceneIdx = g_runQueue[g_queuePos];
            const auto& sc = g_cfg.scenes[static_cast<size_t>(sceneIdx)];
            double now     = nowSec();
            double elapsed = now - g_phaseStartSec;

            // Retry tracing main road nodes every 0.5s after 1.0s until road nodes stream in
            if (!g_routeBuilt && elapsed >= 1.0 && (now - g_lastRouteTrySec) >= 0.5) {
                g_lastRouteTrySec = now;
                if (tryBuildRoadRoute(sc, g_route)) {
                    g_routeBuilt = true;
                    Vector3 midPt = g_route.midpoint();
                    CAM::SET_CAM_COORD(g_cam, g_route.camPts[0], FALSE);
                    CAM::POINT_CAM_AT_COORD(g_cam, g_route.lookPts[0]);

                    Entity ped = PLAYER::PLAYER_PED_ID();
                    if (ped.valid()) {
                        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(ped, {midPt.x, midPt.y, midPt.z - 2.0f}, FALSE, FALSE, FALSE, 0.0f);
                    }
                    STREAMING::SET_FOCUS_POS_AND_VEL(midPt, {0.0f, 0.0f, 0.0f});
                    STREAMING::NEW_LOAD_SCENE_START_SPHERE(midPt, 260.0f, 0);
                }
            }

            // Halfway through warmup (~3.0s): stop load-scene suppression, clear focus override,
            // and trigger GTA VI's native instant ped & vehicle population fill so sidewalks and
            // lanes are fully populated BEFORE measurement frame 1!
            double warmupTarget = static_cast<double>(sc.warmupSec * g_cfg.warmupScale);
            if (!g_popFilled && elapsed >= (std::min)(3.0, warmupTarget * 0.5)) {
                g_popFilled = true;
                STREAMING::NEW_LOAD_SCENE_STOP();
                STREAMING::CLEAR_FOCUS();
                PED::INSTANTLY_FILL_PED_POPULATION();
                VEHICLE::INSTANTLY_FILL_VEHICLE_POPULATION();
                vlog("Triggered INSTANTLY_FILL_PED/VEHICLE_POPULATION for %s", sc.name.c_str());
            }

            drawLiveHudOverlay();

            if (elapsed >= warmupTarget) {
                if (!g_routeBuilt) {
                    buildFallbackRoute(sc, g_route);
                    g_routeBuilt = true;
                    CAM::SET_CAM_COORD(g_cam, g_route.camPts[0], FALSE);
                    CAM::POINT_CAM_AT_COORD(g_cam, g_route.lookPts[0]);
                }
                if (!g_popFilled) {
                    STREAMING::NEW_LOAD_SCENE_STOP();
                    STREAMING::CLEAR_FOCUS();
                    PED::INSTANTLY_FILL_PED_POPULATION();
                    VEHICLE::INSTANTLY_FILL_VEHICLE_POPULATION();
                    g_popFilled = true;
                }
                g_state         = BenchState::Measuring;
                g_phaseStartSec = nowSec();
                double totalDur = effectiveSceneDuration(sc);
                startNativeInterpSegment(sc, 0, totalDur);
                vb::dxgiResumeRecording(sceneIdx);
                vlog("Measuring scene %d/%d: %s (%s, route=%.1fm, speed=%.1f m/s, native interp)",
                     static_cast<int>(g_queuePos) + 1,
                     static_cast<int>(g_runQueue.size()),
                     sc.name.c_str(),
                     g_route.usedRealRoads ? "MAIN ROADS" : "FALLBACK",
                     g_route.totalLen,
                     g_route.totalLen / totalDur);
            }
        } else if (g_state == BenchState::Measuring) {
            blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
            int sceneIdx = g_runQueue[g_queuePos];
            const auto& sc = g_cfg.scenes[static_cast<size_t>(sceneIdx)];

            double duration = effectiveSceneDuration(sc);
            double now      = nowSec();
            double elapsed  = now - g_phaseStartSec;

            // Camera motion is driven 100% by GTA VI's native engine interpolation (full render FPS!).
            // Script thread ONLY triggers the next road waypoint segment when the current one finishes.
            if (now >= g_segEndSec && (g_segIndex + 1) < g_route.segLen.size()) {
                startNativeInterpSegment(sc, g_segIndex + 1, duration);
            }

            // Fallback timing sample (no-op when DXGI Present hook is active)
            vb::dxgiRecordFallbackFrame(sceneIdx);

            drawLiveHudOverlay();

            if (elapsed >= duration) {
                vb::dxgiPauseRecording();
                g_queuePos++;
                if (g_queuePos < g_runQueue.size()) {
                    beginSceneWarmup(g_runQueue[g_queuePos]);
                } else {
                    finishBenchmark();
                }
            }
        }

        // Zero-CPU idle sleep during normal gameplay (10 Hz check vs per-frame)
        WAIT(g_state == BenchState::Idle ? 100 : 0);
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        g_module = module;
        scriptRegister(module, scriptMain);
        keyboardHandlerRegister(onKey);
    } else if (reason == DLL_PROCESS_DETACH) {
        keyboardHandlerUnregister(onKey);
        scriptUnregister(module);
        vb::updaterShutdown();
        vb::dxgiHookShutdown();
    }
    return TRUE;
}
