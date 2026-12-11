# Fog Labyrinth Engine v3

A standalone, multi-threaded C++20 analysis engine (Alpha-Beta + PVS + RFP + Razoring + Null-Move Pruning + History-LMR + Lazy SMP + incremental Zobrist + Pondering), live **Win32/GDI+ Control Panel + Window-Locked Overlay**, and browser mirror board for **Fog Labyrinth Duel** (`11×11` Quoridor + `12` Duel Pathways).

> **Note:** Intended for post-match analysis, pathway trap study, and offline sparring/practice.

## Quick Start

### Option 1: Built-In Native Control Panel + Live Overlay (`fog_overlay.exe`)

Standalone dual-window app (spawns cleanly on the right side of your screen; locks onto MuMu / `scrcpy` / Phone Link even when moved or resized):

```powershell
.\start_overlay.ps1
```

- **Click `Calibrate (F9)`** (or press **`F9`**): Click the 4 outer corners of the `11×11` tile grid in **any order** — **`Auto-Snap`** automatically refines corners to the exact outer edges of the Top Gold & Bottom Crimson rows (`Right-Click` or `Esc` to cancel)
- **`Auto-Snap` & `BOARD OK` Health Guard**: Click **`Auto-Snap`** anytime to re-snap the grid onto your MuMu/scrcpy window; header shows **`BOARD OK`**, **`COVERED`** (freezes state when Duel Chat/popups cover the board), or **`CHECK ALIGN`**
- **`Adjust`**: Drag any of the 4 corner handles 1–2px live over the `11×11` grid
- **3D Vision & Pawn Continuity Lock**: Auto-snaps corners on startup (and self-heals misalignment), samples raised 3D horizontal Seals above the groove, tracks dimmed offline & active crimson rings with temporal pawn continuity + Row-10 step-hint immunity, ignores mid-drag Seal bars, and distinguishes 2-tile vs. Giant 4-tile Seals
- **Stockfish-Style `Your POV` + `Live (Inf)` + Clickable PV Lines**: Starts in **`Your POV`** with continuous **`Live (Inf)`** iterative deepening (or **`3.5s`** / **`5.0s`**), `depth >= 4` arrow stabilization, `Win N`/`Loss N` mate scores, and **clickable `#1/#2/#3` PV rows** to preview any candidate line right on the board
- **`POV: Auto | Your POV | Enemy POV`**: Flip the live Spirit-Vision Mini-Board 180° and inspect either Your best move or Enemy's best counter/threat
- **Power / Law / Decoy / Rec Overrides**: Click `My Pwr`, `Opp Pwr`, or `Law` on the panel, Right-click any Seal on the Mini-Board to mark a `Spectator` decoy, and toggle **`Rec: ON/OFF`** if you want screen recordings/OBS to capture the board arrows
- **`#2 Arrow: ON/OFF`**, **`Grid` (`F4`)**, **`Analyze` (`F6`)**, **`Pause` (`F8`)**, **`Reset` (`F5`)**, **`Exit` (`F10`)**

Rebuild from source with `.\build_overlay.ps1`.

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
