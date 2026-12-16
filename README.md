# ViceBenchmark

A deterministic, save-independent multi-scene benchmark mod for **VODKA (GTA VI)** using [ViceHook](https://github.com/0x000NULL/vicehook).

No special saves or manual setup required — load into the world, press **`F11`**, and run a repeatable road-following tour across Vice City with true **DXGI Present** frametime capture, live HUD + frametime graph, on-screen results with delta comparison vs your previous run, 1-key Discord/Fluxer copy, and full JSON/CSV exports.

---

## Download & 1-Click Install

1. Download **`ViceBenchmark-v1.2.0.zip`** from the **[Latest Release](https://github.com/pet3yy/ViceBenchmark/releases/latest)**.
2. Extract the ZIP to any folder.
3. Double-click **`Install-ViceBenchmark.bat`**:
   - Automatically searches for your VODKA installation(s) (`vodka.exe`).
   - If multiple VODKA installs are detected, lets you pick one, install to all, or enter a custom path.
   - Installs `ViceBenchmark.asi` into `mods\` and prompts to install the bundled `ViceHook.dll` if you don't already have it.

> **Manual install:** Drop `ViceBenchmark.asi` into `<VODKA>\mods\` (requires `ViceHook.dll` in `mods\`). Statically linked (`/MT`) — no Visual C++ Redistributable required.

---

## Features

- **True per-frame timing:** Hooks `IDXGISwapChain::Present` / `Present1` (lock-free QPC ring buffer, reversible on hot-reload) with automatic script-tick fallback if needed.
- **Smooth road-following camera tours:** Traces real GTA VI main-road nodes (`PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING`) and uses GTA VI's native engine interpolation (`CAM::SET_CAM_ACTIVE_WITH_INTERP`) so camera motion runs at full render FPS (60/90/120/240+ FPS) with zero 30 Hz script-thread judder.
- **Full gameplay population:** Runs a 6-second warmup per scene that stops load-scene suppression halfway through and calls `INSTANTLY_FILL_PED_POPULATION()` + `INSTANTLY_FILL_VEHICLE_POPULATION()` so sidewalks and lanes are populated before frame 1 is recorded.
- **5 Vice City scenes (locked time & weather):**
  1. **Downtown Vice City (Street)** — `12:30`, `sunny`, `3.5 m` above road
  2. **Ocean Beach & Boardwalk** — `17:45`, `am_clear`, `3.5 m` beachfront cruise
  3. **Crosstown & Catalan Blvd** — `15:00`, `highpressure`, `4.5 m` busy avenue
  4. **Ocean Beach Neon Night** — `22:30`, `am_heavyrain`, `3.2 m` wet-road RT reflection pass
  5. **Route 1 Highway (215 km/h)** — `14:00`, `sunny`, `900 m` open Keys highway streaming stress test
- **In-game custom track recorder & deletion:** Record any drive/walk route live from `F11 → TOOLS`, save to `ViceBenchmark.ini`, replay with native camera interpolation, and delete custom scenes with `Del` / `X`.
- **Peak VRAM & Process RAM telemetry:** Samples DXGI VRAM usage/budget & process RAM at 4 Hz.
- **Auto-generated PNG, HTML, JSON & CSV reports:** Every run saves an inline-ready **`1200px .png` results card** (for Discord/Fluxer), an interactive **`.html` frametime chart** (with Run A vs B JSON comparison), plus `.json` and `_frames.csv` to `<VODKA>\mods\ViceBenchmark\results\`.
- **Sleek Vice City glass HUD & results summary:**
  - Live benchmark-only HUD with hero FPS readout, live frametime (ms), rolling 1% Low FPS, progress bar, and a 90-frame frametime graph with 60/30 FPS guide lines.
  - Post-run summary card with **GPU, CPU, RAM, Resolution**, **AVG / MEDIAN / 1% LOW / 0.1% LOW**, `+X.X (+Y.Y%)` delta vs your previous run, frametime percentiles (`Min / p50 / p95 / p99 / p99.9 / Max`), hitch counters (`>33.3ms`, `>50ms`, `>100ms`), and per-scene visual FPS bars.
- **Zero-impact idle & low-overhead HUD:** 1-branch DXGI Present passthrough (`~0.3 ns`), on-demand sample buffer (0 MB RAM when idle), `WAIT(100)` idle fiber (0% CPU), and 4 Hz cached live HUD (~85% fewer D2D repaints).
- **1-click in-game auto-updater:** Checks GitHub Releases quietly on startup and adds a live **Download & Hot-Reload** button right in the `F11` menu.
- **Quick Mode (10s/scene) & Multi-Pass Average (`1x / 2x / 3x`)** right in the `F11` menu.
- **Auto-detected VODKA settings & Stability Score:** Stamps Console Profile, RT Mode, Upscaler/Scale, Frame Gen, and `% Smooth (Grade S–D)` into the Summary card, Discord copy, and JSON.
- **1-key Discord/Fluxer copy (`C`):** Copies a clean formatted results block straight to your clipboard.
- **Full data export:** Saves `benchmark_YYYYMMDD_HHMMSS.json` and `benchmark_YYYYMMDD_HHMMSS_frames.csv` to `<VODKA>\mods\ViceBenchmark\results\`.
- **Customizable & unattended runs:** Edit `<VODKA>\mods\ViceBenchmark.ini` (auto-created on first run) to tweak scenes, durations, hotkeys, or set `auto_run = 1`.

---

## Controls

| Key / Button | Action |
| :--- | :--- |
| **`F11`** | Open/close ViceBenchmark menu (or abort an active run) |
| **`Up / Down`** (`W / S` / D-Pad) | Navigate menu |
| **`Enter / Space`** (Gamepad `A`) | Run selected benchmark / action |
| **`C`** (Gamepad `X`) | Copy Discord/Fluxer summary to clipboard (on Results screen) |
| **`R / Enter`** | Re-run benchmark (on Results screen) |
| **`Esc / Backspace`** (Gamepad `B`) | Close overlay or abort benchmark |
| **`Insert`** | ViceHook hot-reload |

---

## Building from Source

Requires **Visual Studio 2022 Build Tools (x64)** with C++17:

```bat
build.bat
```

This generates `build\ViceHook.lib` from `sdk\ViceHook.def`, compiles a statically linked (`/MT`) `build\ViceBenchmark.asi`, and installs it into `%LOCALAPPDATA%\VODKA\mods\ViceBenchmark.asi`.
