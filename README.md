# Fog Labyrinth Engine v3

A standalone, Stockfish-style **C++20 multi-core analysis engine** and live **Win32/GDI+ overlay + Control Panel** (plus local browser mirror board) for **Fog Labyrinth Duel** (`11×11` Quoridor + `12` Duel Pathways), located in [`fog-labyrinth-engine/`](./fog-labyrinth-engine).

> **Note:** Intended for post-match analysis, pathway trap study, and offline sparring/practice.

---

## What's New in v2

- **User POV ↔ Enemy POV (`F`)**: Flip the entire `11×11` board, coordinates, Seals, Moon fog, Mother vines, player cards, and Eval Bar 180°.
- **Control Modes (`Mirror` | `Threat` | `Spar vs AI`)**:
  - **Mirror**: Control both Your moves and Enemy moves from User POV (or Enemy POV) with distinct Gold vs. Crimson turn cues.
  - **Threat**: Run full search on Enemy turns to uncover their best traps and counter-Seals.
  - **Spar vs AI**: Play the bottom POV side while the engine automatically plays the opposite side.
- **Spirit Vision (`V`)**: Live dotted shortest-path lines for both pawns, plus a Seal hover detour badge (`Detour: You +0 · Rival +4`) and rerouted preview paths.
- **Visual PV Explorer**: Hover any Multi-PV row to draw numbered `1 → 2 → 3` board arrows, or click any move chip inside a PV line to preview the future board state (`Commit Line` or `Esc` to exit).
- **Mid-Game Board Editor**: Drag/place pawns, toggle H/V Seals, erase Seals, and adjust Seal counts, used powers, and turn order.
- **Timeline Replay & Match Export/Import**: Scrub through every ply (`⏮` / `←` / `→` / `⏭`) or copy/paste full JSON match logs.
- **1-PV / 3-PV Toggle + Faster Engine**: Incremental Zobrist hashing, opening symmetry pruning, and tightened tactical Seal pruning push 3.5s 8-thread search to **Depth 6 at ~925k nodes/sec**.

---

## Engine Architecture & Verified Benchmark

- **Native C++20 Search Core** (`engine/engine.exe` & embedded in `overlay/fog_overlay.exe`):
  - **Iterative Deepening** + **Aspiration Windows** + **1.85-step Wall-Economy & 2-Wall Chain Threat Evaluation** (`eval.hpp`)
  - **Focused Shortest-Path Move Generation + Root 2-Wall Trap Setups** (`search.hpp`) + **PVS** + **RFP** + **Razoring** + **Null-Move Pruning** + **History-Weighted LMR**
  - **Lazy SMP Multi-Threading** sharing a **64 MB lock-free XOR-keyed incremental Zobrist Transposition Table**
  - **Fast-path Wall Legality**: O(1) overlap/cross check + touch-count cycle check
  - **Multi-PV (`1-PV` or `3-PV`)** & **Pondering** during the rival's turn
- **Verified Benchmark & Arena (8 Threads, Opening `11×11` Position)**:
  - **3.5s Multi-PV 3**: **Depth 11**, `430,080` nodes
  - **3.5s Multi-PV 1**: **Depth 14**, `387,072` nodes
  - **10-Game Equal-Time Arena (`1000 ms/move` vs. `gray-fog-solver-en.html`)**: **C++ Engine `8` – `2` HTML Bot** (`5–0` first, `3–2` second, `0` draws)
- **Zero-Dependency Local Bridge & Dark UI**:
  - Node.js HTTP + SSE server (`server/server.mjs`) streaming live engine updates to `ui/` (`http://127.0.0.1:8765`)

---

## Supported Duel Pathways (12)

All 12 Duel-legal Pathways (once per match, uses the player's turn) are modeled in search and interactive UI targeting:

| Pathway | Effect |
| :--- | :--- |
| **Door** | Step straight through 1 blocking Seal (never onto the last 2 goal lanes) |
| **Tyrant** | Dash 2 tiles in a straight line |
| **Error** | Steal up to 2 Seals from the rival's hand |
| **Sun** | Burn away any Seal anywhere on the board |
| **Twilight Giant** | Raise a 4-tile wall anywhere |
| **Black Emperor** | Rotate any 2-tile Seal 90° around its center |
| **Spectator** | Lay a hollow decoy Seal (walked into or burned, it fades) |
| **Death** | Reclaim one of your own placed 2-tile Seals back into your hand |
| **Justiciar** | Impose a 2-turn law on the rival (`No Seals`, `No Steps`, or `No Powers`; `No Seals` only if 1 step from goal) |
| **Chained** | Prevent the rival from stepping on their next turn |
| **Moon** | Place a 3×3 fog patch lasting 3 rounds (6 plies) |
| **Mother** | Grow a temporary 10-tile horizontal vine with a 1-tile gap lasting 2 turns (4 plies) |

---

## Quick Start

### Prerequisites
- **Node.js** (to run the local HTTP + SSE server)
- **MSYS2 MinGW `g++` (C++20)** *(only needed if rebuilding `engine/engine.exe` from source)*

### Launch Live Native Overlay (Recommended — Zero Manual Clicking)

`overlay/fog_overlay.exe` is a standalone dual-window Windows app (`Win32` + `GDI+`) with the C++20 engine embedded in-process:
- **Draggable Control Panel (`396×744`, spawns on right side of screen)**: Live **`BOARD OK` / `COVERED` / `CHECK ALIGN`** health badge (freezes the board when Duel Chat or a popup covers it), **`Calibrate` | `Auto-Snap` | `Adjust` | `Vision (F4)`**, **`POV: Auto | Your POV | Enemy POV`** (defaults to **`Your POV`** + **`Live (Inf)`** continuous Stockfish-style deepening), **`depth >= 4` arrow stabilization**, **`11×11` Mini-Board with Spirit Vision paths, drag-to-move pawns & click-to-toggle walls** (drag Your Gold or Rival's Crimson pawn to any open tile, click any groove between squares to add/remove a 2-tile Seal, then click **`Sync Live`**, right-click a pinned pawn, or press **`Refresh (F6)`** / **`Reset (F5)`** to unlock live tracking), instant **`Refresh (F6)`** (forces fresh immediate scan + 1.8 s in-board overlay flash showing all detected Seals, pawns, and shortest paths directly over the 3D board), **`Vision (F4)`** persistent in-board visualization toggle, clear **`ENEMY WINNING` / `ENEMY 1 STEP FROM WIN!`** threat banners, **`clickable Top 3 PV lines`**, Pathway & Power/Law overrides (`My Pwr`, `Opp Pwr`, `Law`), Right-Click Seal decoy toggle, **`#2` Arrow**, and **`Rec: ON/OFF`** capture-visibility toggle.
- **Window-Locked Board Overlay**: Automatically tracks the target window (`MuMu`, `scrcpy`, `Phone Link`, etc.) if moved/resized/minimized, auto-runs **`Auto-Snap`** on startup (and auto-heals drift), calibrates corners in any click order, uses 3D horizontal Seal height sampling + dimmed/active crimson pawn continuity locking (immune to Row-10 step-hint circles & Seal clusters), filters mid-drag previews, and projects **`#1` (Cyan/Crimson) + `#2` (Violet)** arrows & tilted Seal bars directly onto the 3D board.

```powershell
cd "C:\Users\ASUS TUF\fog-labyrinth-engine"
powershell -ExecutionPolicy Bypass -File .\start_overlay.ps1
```

#### Step-by-Step: How It Functionally Runs
1. **Launch & Startup Auto-Snap**: Running `start_overlay.ps1` starts `overlay/fog_overlay.exe`, which creates a transparent click-through overlay over the screen plus a draggable Control Panel on the right work area, loads `calibration.json`, locks onto the game window (`MuMu`, `scrcpy`, `Phone Link`), and runs **`Auto-Snap`** to lock the 4 trapezoid corners to the Top Gold & Bottom Crimson outer tile edges.
2. **150 ms Screen Capture & Board Health Guard**: Every 150 ms it captures only the calibrated board bounding box via Win32 GDI and validates Row 0 Gold and Row 10 Crimson goal tiles (`BOARD OK` / `COVERED` / `CHECK ALIGN`). Popups like **Duel Chat** freeze the last valid board state, while persistent misalignment auto-triggers `Auto-Snap`.
3. **Sub-2 ms 3D Vision Parsing**: Maps normalized `(u, v)` coordinates with an 8-DOF projective homography, samples raised 3D horizontal Seals (plus dark crimson front bevels under pawns) and breaks vertical runs at horizontal Seal `T`-junctions (`hCrossVertex`), detects bright & dimmed pawns using aspect-matched `(RAD_U, RAD_V)` rings + Row-10 step-hint immunity + temporal continuity lock, and ignores mid-drag preview bars.
4. **Multi-Core C++20 Engine Search**: Commits stable board transitions after 3 frames and runs 8-thread Lazy SMP PVS + 64 MB incremental Zobrist Transposition Table search in continuous **`Live (Inf)`** mode, waiting until `depth >= 4` before updating arrows so shallow moves never flicker.
5. **Live Overlay & Interactive Controls**: Projects **`#1`** (Cyan/Crimson) and **`#2`** (Violet) arrows or tilted Seal bars onto the 3D board, supports clickable **`#1`/`#2`/`#3` PV rows**, **`Your POV` / `POV: Auto` / `Enemy POV`**, Pathway/Power/Law/Decoy overrides, and **`Rec: ON/OFF`** capture visibility.

1. Click **`Calibrate (F9)`** (or press **`F9`**) and click the **4 outer corners** of the `11×11` tile grid in **any order** — **`Auto-Snap`** automatically refines them to the exact outer edges of the top Gold and bottom Crimson rows (or click **`Auto-Snap`** anytime if your saved calibration drifts).
2. Click **`Adjust`** anytime to drag any corner handle 1–2 pixels live while viewing the `11×11` cyan grid.
3. Choose **`Live (Inf)`** for continuous Stockfish-style analysis (or **`3.5s`** / **`5.0s`**), click any **`#1`/`#2`/`#3` PV row** to preview alternate lines, toggle **`Rec: ON`** if recording the screen, and switch between **`Your POV`**, **`POV: Auto`**, and **`Enemy POV`**.

#### Overlay Hotkeys (Optional Global Shortcuts)
- **`F9`**: Calibrate 4 board corners (`Right-Click` or `Esc` to cancel)
- **`F4`**: Toggle persistent **`Vision (F4)`** in-board visualization (draws all detected Gold/Crimson/Decoy walls, Mother vines, pawn rings, and Spirit Vision shortest paths directly over the 3D game board)
- **`F7`** / **`Shift+F7`**: Cycle Your Pathway / Rival Pathway
- **`F6`** / **`Shift+F6`**: Instant **`Refresh (F6)`** (fresh scan + clears stale state + 1.8 s in-board wall flash) in Your POV / Enemy POV
- **`F8`**: Pause / Resume live scanning & overlay
- **`F5`**: Reset match state
- **`F10`**: Exit overlay

To rebuild `fog_overlay.exe` from source, or automatically sync local edits (excluding `calibration.json`) and push to GitHub:

```powershell
# Rebuild overlay from source
powershell -ExecutionPolicy Bypass -File .\build_overlay.ps1

# Auto-sync local edits (excluding calibration.json) and push to origin/main
powershell -ExecutionPolicy Bypass -File .\push_github.ps1 -Message "Your commit note"
```

---

### Launch Browser Mirror Board (v2 Web UI)

```powershell
cd fog-labyrinth-engine
.\start.ps1
```

Or build and start manually:

```powershell
cd fog-labyrinth-engine
.\build.ps1
node .\server\server.mjs
```

Then open **`http://127.0.0.1:8765`** in your browser.

To run the built-in self-tests and 3.5s benchmarks directly:

```powershell
.\engine\engine.exe --bench
```

---

## Controls & Shortcuts

- **Click a highlighted tile**: Step / face-to-face leap
- **Hover & click any groove**: Place a 2-tile Seal (1-click, no drag/rotate needed)
- **Use Power button**: Enter interactive targeting mode for the active player's Pathway
- **Right-click any Seal**: Toggle a suspected `Spectator` decoy Seal on/off
- **F**: Flip between **User POV** and **Enemy POV**
- **V**: Toggle **Spirit Vision** (shortest paths + Seal hover detour preview)
- **Spacebar**: Apply the `#1 Recommended Move` (and auto-start **Pondering** on the rival's turn in Mirror mode)
- **← / →** (or **Z / Y**): Scrub backward / forward through match history
- **R**: Re-analyze current position
- **Esc**: Cancel active power targeting or exit PV Explorer preview

### Rule Toggles (`Rules` button in top bar)
- **Chained blocks whole turn** *(default off: blocks steps only)*
- **Twilight Giant also costs 1 Seal** *(default off: free Pathway power)*
- **Black Emperor cannot rotate in last 2 lanes** *(default on)*
