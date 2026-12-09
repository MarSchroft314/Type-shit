# Fog Labyrinth Engine

A standalone, multi-threaded C++20 analysis engine (Stockfish-style Alpha-Beta + PVS + LMR + Lazy SMP + Pondering) and live local browser mirror board for **Fog Labyrinth Duel** (11×11 Quoridor + 12 Duel Pathways).

## Quick Start

From PowerShell:

```powershell
cd "C:\Users\ASUS TUF\fog-labyrinth-engine"
.\start.ps1
```

Or run the build and server separately:

```powershell
.\build.ps1
node .\server\server.mjs
```

Then open `http://127.0.0.1:8765`.

## Controls & Shortcuts

- **Click a highlighted tile**: Step / face-to-face leap
- **Hover & click any groove**: Place a 2-tile Seal (1-click, no drag/rotate needed)
- **Use Power button**: Enter targeting mode for the active player's Duel Pathway (`Door`, `Tyrant`, `Error`, `Sun`, `Twilight Giant`, `Black Emperor`, `Spectator`, `Death`, `Justiciar`, `Chained`, `Moon`, `Mother`)
- **Right-click any Seal**: Toggle a suspected `Spectator` decoy Seal on/off
- **Spacebar**: Apply the `#1 Recommended Move` (and automatically start **Pondering** during the rival's turn)
- **Z / Y**: Undo / Redo
- **R**: Re-analyze position
- **Esc**: Cancel active power targeting

## Rule Toggles (`Rules` button in top bar)

- **Chained blocks whole turn** (default off: blocks steps only)
- **Twilight Giant costs 1 Seal** (default off: free Pathway power)
- **Black Emperor last-2-lanes restriction** (default on: cannot rotate in the outermost 2 lanes on either side)
