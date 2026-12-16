ViceBenchmark v1.2.0 — Deterministic Benchmark Mod for GTA 6
=============================================================

QUICK INSTALL (1-CLICK):
1. Extract this entire ZIP file to any folder.
2. Double-click "Install-ViceBenchmark.bat".
   - Automatically searches for your GTA 6 mods folder.
   - If multiple installs are found, lets you choose which one(s).
   - Installs ViceBenchmark.asi and prompts to install the bundled
     ViceHook.dll if you don't already have it.

IN-GAME CONTROLS:
- F11            Open / close ViceBenchmark menu (or abort a running benchmark)
- Left/Right     Switch tabs (BENCHMARK / SCENES / TOOLS)
- Up/Down (W/S)  Navigate menu
- Enter / Space  Run full 5-scene suite, quick mode, or an individual scene
- Del / X        Delete a [CUSTOM] scene on the SCENES tab
- Esc/Backspace  Close overlay or abort benchmark
- C              Copy clean Discord/Fluxer results card to clipboard (Summary screen)
- R / Enter      Re-run benchmark from the Results Summary screen

WHAT IT MEASURES:
- True per-frame timing via DXGI Present / Present1 hook (with automatic
  script-tick fallback if needed).
- Avg FPS, Median FPS, 1% Low, 0.1% Low, Stability Score (Grade S-D),
  Peak VRAM & Process RAM, GPU/CPU/RAM specs, and +/- delta vs previous run.
- Auto-exports 1200px PNG Results Card, interactive HTML chart, JSON, and
  per-frame CSV to: mods\ViceBenchmark\results\
