#pragma once
#include <windows.h>
#include "types.h"
#include <string>
#include <vector>

namespace vb {

struct BenchmarkScene {
    std::string name;
    std::string description;
    Vector3     startPos{};
    Vector3     endPos{};
    Vector3     lookStart{};
    Vector3     lookEnd{};
    float       heightAboveGround     = 3.5f;   // >0: height above road/terrain
    float       lookHeightAboveGround = 2.0f;   // >0: look-at height above road/terrain
    bool        followRoads           = true;   // trace real GTA VI road nodes via PATHFIND
    float       routeLengthM          = 160.0f; // total travel distance along the road (~8 m/s over 20s)
    bool        isCustom              = false;  // true for user-recorded/captured custom scenes (deletable in F11)
    std::vector<Vector3> recordedCamPts;        // optional exact multi-waypoint track recorded in-game
    std::vector<Vector3> recordedLookPts;       // matching look-at targets for recordedCamPts
    float       fov          = 55.0f;
    float       warmupSec    = 6.0f;
    float       durationSec  = 20.0f;
    int         hour         = 12;
    int         minute       = 30;
    std::string weather      = "sunny";
};

struct BenchmarkConfig {
    int         toggleKey       = VK_F11;   // Default F11
    bool        autoRunOnLoad   = false;    // Optional unattended run after world loads
    float       autoRunDelaySec = 8.0f;     // Seconds to wait after player ped is valid
    bool        hideGameHud     = true;
    bool        showLiveHud     = true;
    bool        saveCsvAndJson  = true;
    float       warmupScale     = 1.0f;
    float       durationScale   = 1.0f;
    std::vector<BenchmarkScene> scenes;
};

// Default 5-scene Vice City tour covering downtown, beachfront, avenue, RT neon night, and highway streaming.
std::vector<BenchmarkScene> defaultScenes();

// Load config from iniPath. Creates a well-documented default INI if it does not exist.
BenchmarkConfig loadOrCreateConfig(const std::string& iniPath);

// Rewrite the full INI file (used after adding or deleting custom scenes).
bool saveConfigToIni(const std::string& iniPath, const BenchmarkConfig& cfg);

// Append a custom scene captured/recorded in-game into the INI file.
bool appendCustomSceneToIni(const std::string& iniPath, const BenchmarkScene& scene);

} // namespace vb
