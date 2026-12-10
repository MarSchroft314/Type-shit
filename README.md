# Fog Labyrinth Engine v2

A standalone, Stockfish-style **C++20 multi-core analysis engine** and live browser mirror board for **Fog Labyrinth Duel** (`11×11` Quoridor + `12` Duel Pathways), located in [`fog-labyrinth-engine/`](./fog-labyrinth-engine).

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

- **Native C++20 Search Core** (`engine/engine.exe`):
  - **Iterative Deepening** + **Aspiration Windows**
  - **Principal Variation Search (PVS)** + **Late Move Reductions (LMR)** + tactical extensions
  - **Lazy SMP Multi-Threading** sharing a **64 MB lock-free XOR-keyed incremental Zobrist Transposition Table**
  - **Fast-path Wall Legality**: O(1) overlap/cross check + touch-count cycle check
  - **Multi-PV (`1-PV` or `3-PV`)** & **Pondering** during the rival's turn
- **Verified Benchmark (8 Threads, 3.5s, Opening `11×11` Position)**:
  - **Multi-PV 3**: **Depth 6**, `3,243,008` nodes in `3,506 ms` (**924,988 nodes/sec**)
  - **Multi-PV 1**: **Depth 6**, `3,148,800` nodes in `3,517 ms` (**895,308 nodes/sec**)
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
- **Draggable Control Panel (`380×700`)**: Clickable buttons, **`POV: Auto | Your POV | Enemy POV`** toggle, live detected **`11×11` Mini-Board** (flips 180° in Enemy POV), horizontal Eval Bar, `#1 Best Move`, Top 3 PV lines, Pathway cyclers, and Think-Time presets (`1.5s` / `3.5s` / `5.0s`).
- **Click-Through Board Overlay**: Projects the `#1` move arrow or tilted Seal bar directly on top of MuMu / `scrcpy` / Phone Link / recordings.

```powershell
cd fog-labyrinth-engine
.\start_overlay.ps1
```

1. Click **`Calibrate 4 Corners (F9)`** (or press **`F9`**) and click the **4 outer corners** of the `11×11` tile grid (`Top-Left → Top-Right → Bottom-Right → Bottom-Left`, right inside the dark outer rim). Saved automatically to `calibration.json`.
2. Click **`Grid`** (or press **`F4`**) anytime to confirm the cyan grid lines sit cleanly on the grooves and the rings lock onto both pawns.
3. Switch between **`POV: Auto`**, **`Your POV`**, and **`Enemy POV`** (180° Mini-Board flip + Rival's best move/threat in Crimson).

#### Overlay Hotkeys (Optional Global Shortcuts)
- **`F9`**: Calibrate 4 board corners (`Right-Click` or `Esc` to cancel)
- **`F4`**: Toggle warped `11×11` Debug Grid
- **`F7`** / **`Shift+F7`**: Cycle Your Pathway / Rival Pathway
- **`F6`** / **`Shift+F6`**: Force Your POV / Enemy Threat Analysis
- **`F8`**: Pause / Resume live scanning & overlay
- **`F5`**: Reset match state
- **`F10`**: Exit overlay

To rebuild `fog_overlay.exe` from source:

```powershell
.\build_overlay.ps1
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
