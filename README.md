# Fog Labyrinth Engine

A standalone, Stockfish-style **C++20 multi-core analysis engine** and live browser mirror board for **Fog Labyrinth Duel** (`11×11` Quoridor + `12` Duel Pathways), located in [`fog-labyrinth-engine/`](./fog-labyrinth-engine).

> **Note:** Intended for post-match analysis, pathway trap study, and offline sparring/practice.

---

## Key Features & Engine Architecture

- **Native C++20 Search Core** (`engine/engine.exe`):
  - **Iterative Deepening** + **Aspiration Windows**
  - **Principal Variation Search (PVS)** + **Late Move Reductions (LMR)** + tactical extensions
  - **Lazy SMP Multi-Threading** sharing a **64 MB lock-free XOR-keyed Zobrist Transposition Table**
  - **Fast-path Wall Legality**: O(1) overlap/cross check + touch-count cycle check (skips BFS on non-looping Seals)
  - **Multi-PV (Top 3 Lines)** with evaluation score, depth, NPS, and full Principal Variation sequences
  - **Pondering**: thinks continuously during the rival's turn to warm the Transposition Table
- **Verified Benchmark (8 Threads, Multi-PV 3, 3.5s)**:
  - **~858,772 nodes/sec** (`3,017,728` nodes in `3,514 ms`, Depth 5 across 3 root lines on the opening `11×11` position)
- **Zero-Dependency Local Bridge & Dark Mirror UI**:
  - Built-in Node.js HTTP + SSE server (`server/server.mjs`) streaming live engine telemetry to `ui/` (`http://127.0.0.1:8765`)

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

### Launch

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

To run the built-in self-tests and 3.5s benchmark directly:

```powershell
.\engine\engine.exe --bench
```

---

## Controls & Shortcuts

- **Click a highlighted tile**: Step / face-to-face leap
- **Hover & click any groove**: Place a 2-tile Seal (1-click, no drag/rotate needed)
- **Use Power button**: Enter interactive targeting mode for the active player's Pathway
- **Right-click any Seal**: Toggle a suspected `Spectator` decoy Seal on/off
- **Spacebar**: Apply the `#1 Recommended Move` (and auto-start **Pondering** on the rival's turn)
- **Z / Y**: Undo / Redo
- **R**: Re-analyze current position
- **Esc**: Cancel active power targeting

### Rule Toggles (`Rules` button in top bar)
- **Chained blocks whole turn** *(default off: blocks steps only)*
- **Twilight Giant also costs 1 Seal** *(default off: free Pathway power)*
- **Black Emperor cannot rotate in last 2 lanes** *(default on)*

---

## Planned v2 Roadmap

- **User POV & Enemy POV Toggle (`F`)**: Flip board orientation, row/col coordinates, and eval bar perspective 180°, plus dedicated Enemy Threat Analysis and Sparring (Play vs Engine) modes where the user can control enemy moves or test counter-lines.
- **Engine Speed Boost**: Incremental Zobrist hashing, opening symmetry pruning, and adaptive Multi-PV to push 3.5s search deeper.
- **Spirit Vision**: Live shortest-path overlays for both pawns and hover detour preview (`+N` steps added to rival) before placing a Seal.
- **Visual PV Explorer**: Step through predicted Multi-PV sequences directly on the board with numbered arrows.
- **Mid-Game Board Editor & Replay Export**: Drag pawns/Seals to set up any ongoing Duel position and export/step through match logs.
