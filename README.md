<p align="center">
  <img src="assets/banner.png" alt="ViceBenchmark — Deterministic GTA 6 Benchmark Mod" width="100%">
</p>

<p align="center">
  <a href="https://github.com/pet3yy/ViceBenchmark/releases/latest">
    <img src="https://img.shields.io/github/v/release/pet3yy/ViceBenchmark?style=for-the-badge&color=ff2e88&labelColor=0b0e17" alt="Latest Release">
  </a>
  <img src="https://img.shields.io/badge/Game-GTA%206-2ce6ff?style=for-the-badge&labelColor=0b0e17" alt="GTA 6">
  <img src="https://img.shields.io/badge/Platform-Windows%20x64-a24bff?style=for-the-badge&labelColor=0b0e17" alt="Windows x64">
  <img src="https://img.shields.io/badge/Idle%20Overhead-0%25%20CPU%20%7C%200%20MB-3ee68b?style=for-the-badge&labelColor=0b0e17" alt="Zero Idle Overhead">
</p>

<p align="center">
  <strong>A deterministic, save-independent multi-scene benchmark mod for GTA 6 using ViceHook.</strong><br>
  No special saves or CLI setup required — load into the world, press <code>F11</code>, and get accurate DXGI Present frametime metrics, a shareable PNG results card, and interactive HTML charts.
</p>

---

## Quick Install

1. Download **`ViceBenchmark-v1.2.0.zip`** from the **[Latest Release](https://github.com/pet3yy/ViceBenchmark/releases/latest)**.
2. Extract the ZIP to any folder.
3. Double-click **`Install-ViceBenchmark.bat`** (auto-detects your GTA 6 `mods\` folder, lets you choose if multiple installs exist, and optionally installs the bundled `ViceHook.dll`).
4. Launch GTA 6 and press **`F11`** in-game.

> **Manual install:** Drop `ViceBenchmark.asi` into your `mods\` folder (requires `ViceHook.dll`). Statically linked (`/MT`) — no Visual C++ Redistributable needed.

---

## Highlights

| Feature | Details |
| :--- | :--- |
| **True DXGI Present Timing** | Hooks `IDXGISwapChain::Present` / `Present1` with a lock-free QPC buffer for accurate Avg, Median, 1% Low, and 0.1% Low FPS (with automatic script-tick fallback). |
| **Zero-Impact Idle & 4 Hz HUD** | 1-branch passthrough (`~0.3 ns`), on-demand sample buffer (**0 MB RAM** when idle), `WAIT(100)` idle fiber (**0% CPU**), and a 4 Hz cached live frametime graph during runs. |
| **Native Road-Following Camera** | Traces real GTA 6 main-road nodes (`PATHFIND`) and uses native engine interpolation (`SET_CAM_ACTIVE_WITH_INTERP`) for buttery-smooth full-framerate motion. |
| **Full Gameplay Population** | 6-second warmup fills sidewalks & traffic via `INSTANTLY_FILL_PED_POPULATION` and `INSTANTLY_FILL_VEHICLE_POPULATION` before frame 1 is recorded. |
| **Branded 3-Tab `F11` Menu** | Clean `BENCHMARK` · `SCENES` · `TOOLS` layout with Quick Mode (`10s/scene`), Multi-Pass Averaging (`1x / 2x / 3x`), and delta comparison (`+FPS / %`) vs your previous run. |
| **Custom Track Recorder** | Drive or walk anywhere in-game to record custom replayable benchmark tracks, saved to `ViceBenchmark.ini` — delete any `[CUSTOM]` scene anytime with `Del` / `X`. |
| **1-Click In-Game Auto-Updater** | Quietly checks GitHub Releases on startup and lets you download & hot-reload new versions live in-game without restarting. |
| **Instant Shareable Outputs** | Automatically saves a **1200 px `.png` results card** (inline-ready for Discord/Fluxer), an interactive **`.html` frametime chart** (with Run A vs B JSON compare), `.json`, and `_frames.csv` — plus 1-key clipboard copy (`C`). |

---

## Built-In Benchmark Scenes

All scenes lock time-of-day and weather, hold autosaves during the run, and track **Peak VRAM / Budget** & **Peak Process RAM**:

| # | Scene | Time & Weather | Focus |
| :-: | :--- | :--- | :--- |
| **1** | **Downtown Vice City (Street)** | `12:30` · `sunny` | Dense skyline, draw calls, traffic, pedestrians & midday shadows |
| **2** | **Ocean Beach & Boardwalk** | `17:45` · `am_clear` | Coastal water shaders, palms, beachfront hotels & golden-hour lighting |
| **3** | **Crosstown & Catalan Blvd** | `15:00` · `highpressure` | Busy multi-lane avenue, storefronts & heavy ambient traffic |
| **4** | **Ocean Beach Neon Night** | `22:30` · `am_heavyrain` | Wet-road RT reflections, rain & emissive neon lighting |
| **5** | **Route 1 Highway (215 km/h)** | `14:00` · `sunny` | `900 m` high-speed Keys highway pass to stress LOD & texture streaming |

---

## Controls

| Key / Gamepad | Action |
| :--- | :--- |
| **`F11`** | Open/close ViceBenchmark menu (or abort an active run) |
| **`Left / Right`** (`A / D` · `LB / RB`) | Switch menu tabs (`BENCHMARK` / `SCENES` / `TOOLS`) |
| **`Up / Down`** (`W / S` · D-Pad) | Navigate menu items |
| **`Enter / Space`** (Gamepad `A`) | Start benchmark / select option |
| **`Del / X`** (Gamepad `X`) | Delete highlighted `[CUSTOM]` scene on `SCENES` tab |
| **`C`** (Gamepad `X`) | Copy formatted results block to clipboard (Results screen) |
| **`R / Enter`** | Re-run benchmark (Results screen) |
| **`Esc / Backspace`** (Gamepad `B`) | Close overlay or abort benchmark |
| **`Insert`** | ViceHook live hot-reload |

---

## Exported Reports

Every completed run writes four files to `mods\ViceBenchmark\results\`:

- **`benchmark_YYYYMMDD_HHMMSS.png`** — High-res dark-glass results card ready to drop straight into Discord or Fluxer
- **`benchmark_YYYYMMDD_HHMMSS.html`** — Standalone interactive frametime timeline chart + Run A vs Run B JSON comparator
- **`benchmark_YYYYMMDD_HHMMSS.json`** — Structured summary, GPU/CPU/RAM/Peak VRAM specs, Stability Grade (`S`–`D`), and per-scene stats
- **`benchmark_YYYYMMDD_HHMMSS_frames.csv`** — Complete per-frame frametime log (`frame_index, scene_index, scene_name, elapsed_ms, frametime_ms, instant_fps`)

---

## Building from Source

Requires **Visual Studio 2022 Build Tools (x64)** with C++17:

```bat
build.bat
```

Generates `build\ViceHook.lib` from `sdk\ViceHook.def` and compiles a standalone statically linked (`/MT`) `build\ViceBenchmark.asi`.
