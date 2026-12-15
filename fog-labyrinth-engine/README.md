# Fog Labyrinth Engine v4

A standalone, multi-threaded C++20 analysis engine (Alpha-Beta + PVS + RFP + Razoring + Null-Move Pruning + Focused Shortest-Path Search + 1.85-step Wall-Economy & 2-Wall Chain Threat Eval + Root 2-Wall Trap Setups + Lazy SMP + incremental Zobrist; **8–2 vs `gray-fog-solver-en.html`**, **Depth 11 `3-PV` / Depth 14 `1-PV` in 3.5s**), live **Win32/GDI+ Control Panel + Window-Locked Overlay**, and browser mirror board for **Fog Labyrinth Duel** (`11×11` Quoridor + `12` Duel Pathways).

> **Note:** Intended for post-match analysis, pathway trap study, and offline sparring/practice. See [PROJECT_JOURNAL.md](./PROJECT_JOURNAL.md) for the full chronological build history, command cheatsheet, and future roadmap (plus `arena_en.mjs` for automated bot-vs-bot duels and `f9_calibration_visualizer.html` for an interactive calibration diagram).

## Quick Start

### Option 1: Built-In Native Control Panel + Live Overlay (`fog_overlay.exe`)

Standalone dual-window app (spawns cleanly on the right side of your screen; locks onto MuMu / `scrcpy` / Phone Link even when moved or resized):

```powershell
cd "C:\Users\ASUS TUF\fog-labyrinth-engine"
powershell -ExecutionPolicy Bypass -File .\start_overlay.ps1
```

#### Step-by-Step: How It Functionally Runs
1. **Launch & Startup Auto-Snap**: `start_overlay.ps1` launches `overlay\fog_overlay.exe`, spawning the click-through screen overlay + right-side Control Panel, loading `calibration.json`, locking onto the game window (`MuMu`, `scrcpy`, `Phone Link`), and running **`Auto-Snap`** to align the 4 corners to the Top Gold & Bottom Crimson outer tile edges.
2. **150 ms Capture & Health Guard**: Captures the board bounding box every 150 ms via Win32 GDI and checks Row 0 Gold and Row 10 Crimson goal tiles (`BOARD OK` / `COVERED` / `CHECK ALIGN`). Popups freeze the last valid state; persistent misalignment triggers automatic `Auto-Snap`.
3. **Sub-2 ms 3D Vision Parsing**: Maps `(u, v)` via 8-DOF homography, samples 3D horizontal Seals (including dark crimson front bevels under pawns) and splits vertical `T`-junctions cleanly at horizontal Seal crossings into `confirmedH`/`confirmedV` masks, detects bright & dimmed pawns (immune to Row-10 step hints & L-corner Seals) with temporal continuity lock, and filters mid-drag preview bars.
4. **Multi-Core C++20 Engine Search**: Commits settled states after 3 frames and runs 8-thread Lazy SMP PVS + 64 MB Zobrist TT in continuous **`Live (Inf)`** mode starting at `depth >= 4` for stable non-flickering suggestions across all 12 Pathways.
5. **Overlay & Controls**: Draws `#1` (Cyan/Crimson) and `#2` (Violet) arrows/Seals over the board, with clickable **`#1`/`#2`/`#3` PV lines**, **`Your POV` / `POV: Auto` / `Enemy POV`**, Pathway/Power/Law/Decoy overrides, and **`Rec: ON/OFF`**.

- **Click `Calibrate (F9)`** (or press **`F9`**): Click the 4 outer corners of the `11×11` tile grid in **any order** — **`Auto-Snap`** automatically refines corners to the exact outer edges of the Top Gold & Bottom Crimson rows (`Right-Click` or `Esc` to cancel)
- **`Auto-Snap` & `BOARD OK` Health Guard**: Click **`Auto-Snap`** anytime to re-snap the grid onto your MuMu/scrcpy window; header shows **`BOARD OK`**, **`COVERED`** (freezes state when Duel Chat/popups cover the board), or **`CHECK ALIGN`**
- **`Adjust`**: Drag any of the 4 corner handles 1–2px live over the `11×11` grid
- **3D Vision & Pawn Continuity Lock**: Auto-snaps corners on startup (and self-heals misalignment), samples raised 3D horizontal Seals above the groove, tracks dimmed offline & active crimson rings with temporal pawn continuity + Row-10 step-hint immunity, ignores mid-drag Seal bars, and distinguishes 2-tile vs. Giant 4-tile Seals
- **Stockfish-Style `Your POV` + `Live (Inf)` + Clickable PV Lines**: Starts in **`Your POV`** with continuous **`Live (Inf)`** iterative deepening (or **`3.5s`** / **`5.0s`**), `depth >= 4` arrow stabilization, `Win N`/`Loss N` mate scores, and **clickable `#1/#2/#3` PV rows** to preview any candidate line right on the board
- **`POV: Auto | Your POV | Enemy POV` & Clear Threat Banners**: Flip the live Spirit-Vision Mini-Board 180° and inspect either Your best move or Enemy's best counter/threat, with explicit **`ENEMY 1 STEP FROM WIN!`** / **`ENEMY WINNING`** crimson alerts when the rival leads
- **Interactive Mini-Board Pawn Dragging & Wall Editing**: Left-click and drag Rival's (Crimson) or Your (Gold) pawn to any open tile, or left-click any groove between tiles on the `11×11` Mini-Board to legally add/remove a 2-tile Seal and immediately re-evaluate; click **`Sync Live`** (or right-click a pinned pawn / press **`Refresh (F6)`** or **`F5`**) to resume live screen tracking
- **Power / Law / Decoy / Rec Overrides**: Click `My Pwr`, `Opp Pwr`, or `Law` on the panel, Right-click any Seal on the Mini-Board to mark a `Spectator` decoy, and toggle **`Rec: ON/OFF`** if you want screen recordings/OBS to capture the board arrows
- **`Vision (F4)` & Instant `Refresh (F6)`**: Click **`Vision (F4)`** to project every detected Gold/Crimson/Decoy wall, Mother vine, pawn ring, and Spirit Vision shortest path directly on top of the 3D game board, or click **`Refresh (F6)`** to force an immediate fresh board re-scan + 1.8 s in-board confirmation flash alongside **`#2 Arrow`**, **`Pause (F8)`**, **`Reset (F5)`**, and **`Exit (F10)`**

Rebuild from source or auto-sync & push local edits to GitHub:

```powershell
# Rebuild overlay
powershell -ExecutionPolicy Bypass -File .\build_overlay.ps1

# Auto-sync local edits (excluding calibration.json) and push to origin/main
powershell -ExecutionPolicy Bypass -File .\push_github.ps1 -Message "Your commit note"
```

### Option 2: Browser Mirror Board (v2 Web UI)

From PowerShell inside `fog-labyrinth-engine`:

```powershell
.\start.ps1
```

Or run the build and server separately:

```powershell
.\build.ps1
node .\server\server.mjs
```

Then open `http://127.0.0.1:8765`.

To run the 14 engine self-tests and 3.5s multi-threaded benchmarks:

```powershell
.\engine\engine.exe --bench
```

## v2 Features & Controls

- **User POV ↔ Enemy POV (`F`)**: 180° board, coordinate, Seal, and Eval Bar flip
- **Control Modes (`Mirror` | `Threat` | `Spar vs AI`)**: Control both sides from User POV, run full Enemy Threat Analysis, or play vs. the engine
- **Spirit Vision (`V`)**: Live shortest-path overlays for both players + hover detour preview (`Detour: You +N · Rival +M`)
- **Visual PV Explorer**: Hover Multi-PV rows for numbered `1 → 2 → 3` arrows, or click any PV chip to preview future board states
- **Edit Board**: Move pawns, toggle/erase Seals, and customize Seal counts or used powers mid-game
- **Match Replay & Export/Import**: Scrub with `⏮` / `←` / `→` / `⏭` or copy/paste match JSON
- **1-PV / 3-PV Switch**: Toggle between max single-line depth and Top 3 candidate lines
- **Right-click any Seal**: Toggle a suspected `Spectator` decoy Seal on/off
- **Spacebar / R / Esc**: Play `#1` move / Re-analyze / Cancel targeting or preview

## Rule Toggles (`Rules` button in top bar)

- **Chained blocks whole turn** (default off: blocks steps only)
- **Twilight Giant costs 1 Seal** (default off: free Pathway power)
- **Black Emperor last-2-lanes restriction** (default on: cannot rotate in the outermost 2 lanes on either side)
