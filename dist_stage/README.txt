ViceBenchmark v1.2.0 — Deterministic Benchmark Mod for VODKA (GTA VI)
=====================================================================

QUICK INSTALL (1-CLICK):
1. Extract this entire ZIP file to any folder.
2. Double-click "Install-ViceBenchmark.bat".
   - Automatically searches for your VODKA installation(s) (vodka.exe).
   - If multiple VODKA folders are found, lets you choose which one(s).
   - Installs ViceBenchmark.asi and prompts to install the bundled
     ViceHook.dll if you don't already have it.

IN-GAME CONTROLS:
- F11            Open / close ViceBenchmark menu (or abort a running benchmark)
- Up/Down (W/S)  Navigate menu
- Enter / Space  Run full 4-scene suite or an individual scene
- Esc/Backspace  Close overlay or abort benchmark
- C              Copy clean Discord/Fluxer results card to clipboard (Summary screen)
- R / Enter      Re-run benchmark from the Results Summary screen

WHAT IT MEASURES:
- True per-frame timing via DXGI Present / Present1 hook (with automatic
  script-tick fallback if needed).
- Avg FPS, Median FPS, 1% Low, 0.1% Low, frametime percentiles (Min, p50,
  p95, p99, p99.9, Max), hitch counts (>33.3ms, >50ms, >100ms), per-scene
  breakdown, and automatic +/- delta comparison against your previous run.
- Exports full JSON summary + per-frame CSV to:
    <VODKA>\mods\ViceBenchmark\results\

SCENES (street-level ground-following + bridge overlook):
1. Downtown Vice City (Street)  — 12:30 sunny, ~4m above road
2. Ocean Beach & Boardwalk      — 17:45 clear, ~3.5m beachfront cruise
3. Star Island Bridge & Bay     — 15:00 highpressure, ~10.5m bridge overlook
4. Ocean Beach Neon Night       — 22:30 heavy rain, ~3.5m wet-road RT pass

Edit <VODKA>\mods\ViceBenchmark.ini (auto-generated on first run) to tweak
scenes, hotkey, durations, or enable auto_run = 1 for unattended runs.
