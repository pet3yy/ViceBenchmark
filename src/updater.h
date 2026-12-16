#pragma once
#include <string>

namespace vb {

constexpr const char* kCurrentVersion = "1.2.0";

enum class UpdateState {
    Idle,
    Checking,
    UpToDate,
    Available,
    Downloading,
    ReadyToReload,
    Failed
};

struct UpdateStatus {
    UpdateState state = UpdateState::Idle;
    std::string latestVersion;
    std::string errorMsg;
    int         progressPct = 0;
};

// Trigger a background check against GitHub Releases (pet3yy/ViceBenchmark).
// Never blocks the game thread.
void updaterCheckAsync(bool userInitiated);

// Download the latest ViceBenchmark.asi in the background and atomically replace asiPath.
// Transitions to UpdateState::ReadyToReload on success.
void updaterDownloadAsync(const std::string& asiPath);

// Thread-safe snapshot of current update state.
UpdateStatus updaterGetStatus();

// Cleanly cancel & join any active worker thread before DLL unload / hot-reload.
void updaterShutdown();

} // namespace vb
