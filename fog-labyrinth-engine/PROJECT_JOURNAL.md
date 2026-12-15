# Fog Labyrinth Engine — Permanent Project Journal & Future Roadmap

> Everything we designed, built, fixed, and verified across this project—saved permanently inside your repository so you (or any future developer/AI) can open this folder years from now and immediately understand how it works, run it, and continue building.

**GitHub Repository:** `https://github.com/MarSchroft314/Type-shit.git` (`main`)
**Local Repo Copy:** `C:\Users\ASUS TUF\Type-shit-github\fog-labyrinth-engine\`
**Local Runnable Copy:** `C:\Users\ASUS TUF\fog-labyrinth-engine\`
**Local Full Message Archive (not pushed to GitHub):** `C:\Users\ASUS TUF\fog-labyrinth-engine\CHAT_MESSAGES_BACKUP.md`

---

## 1. Story of What We Built (Chronological Milestones)

1. **v1 — Pure C++20 Multi-Core Search Engine (`engine/`)**
   - Built an `11×11` Fog Labyrinth Duel engine modeling all **12 Pathways** (`Door`, `Tyrant`, `Error`, `Sun`, `Twilight Giant`, `Black Emperor`, `Spectator`, `Death`, `Justiciar`, `Chained`, `Moon`, `Mother`), exact wall legality, and BFS pathfinding.
   - Search stack: Iterative Deepening, Aspiration Windows, PVS, Reverse Futility Pruning, Razoring, Null-Move Pruning, History-LMR, Lazy SMP multi-threading, and 64 MB XOR incremental Zobrist Transposition Table (`engine/board.hpp`, `eval.hpp`, `search.hpp`, `tt.hpp`, `zobrist.hpp`, `main.cpp`).

2. **v2 — Local Browser Mirror Board (`server/` + `ui/`)**
   - Added a zero-dependency Node.js HTTP + SSE bridge (`server/server.mjs`) and dark interactive board (`ui/index.html`, `ui/app.js`, `ui/style.css`) with **Your POV ↔ Enemy POV (`F`)**, Mirror/Threat/Spar modes, **Spirit Vision (`V`)**, clickable PV previews, and match history replay.

3. **v3 — Standalone Native Win32/GDI+ Live Overlay (`overlay/fog_overlay.exe`)**
   - Eliminated manual clicking by building a standalone dual-window Windows app (`overlay/overlay_main.cpp`, `homography.hpp`, `vision.hpp`) locked onto MuMu / `scrcpy` / Phone Link windows:
     - **8-DOF Homography + Auto-Corner Sort**: Calibrating any 4 corners in any order (`Calibrate (F9)`) auto-sorts clockwise (`TL -> TR -> BR -> BL`) via `canonicalizeCorners()` (also illustrated interactively in `f9_calibration_visualizer.html`).
     - **`Auto-Snap` & `BoardHealth` Guard**: Automatically aligns to Row 0 Gold and Row 10 Crimson outer tile edges at startup and freezes board state (`COVERED`) when Duel Chat or popups appear instead of wiping the board.
     - **3D Vision Fixes Solved Along the Way**:
       - Raised 3D horizontal Seal upward height sampling (`OFF_H = {-0.44..-0.08, 0.0}`).
       - Strict `confirmedH` / `confirmedV` masks + `sealAbove`/`sealBelow`/`sealLeft`/`sealRight` masking + `!touchAnySeal` gate so bright 3D Seals never mimic a crimson pawn inside L/U clusters (fixed `G5` vs `E2` miss).
       - Dark crimson front-bevel Seal detection + `hCrossVertex` `T`-junction breaking (`colBreaks`) so horizontal Seals don't turn vertical `T`-junctions into illegal `+` crosses, and pawn-covered Seals beneath `DOORKILLER` remain visible.
       - Dimmed/offline pawn thresholds, Row-10 step-hint immunity (`deepDarkPts`), mid-drag preview filtering, and gentle continuity recovery.
     - **Stockfish-Style Panel & Direct Editing**:
       - Spawns on the right work area (`396×744`), defaults to `Your POV` + `Live (Inf)` with `depth >= 4` flicker protection.
       - **Drag-to-Move Pawns + Click-Groove Walls**: Drag Rival's or Your pawn directly on the Mini-Board to pin and analyze any "what-if" position; click grooves to add/remove 2-tile Seals; click **`Sync Live`** (or `Refresh (F6)`) to resume live tracking.
       - **In-Board `Vision (F4)` & Instant `Refresh (F6)`**: `Vision (F4)` renders all detected Seals, Mother Vines, pawn rings, and shortest paths directly over the 3D game board; `Refresh (F6)` forces an immediate fresh scan + 1.8 s visual confirmation flash.

4. **v4 — Strategic Brain Upgrade (`8–2` Victory vs. HTML Web Bot)**
   - Compared our C++ engine against an external single-file HTML solver (`gray-fog-solver-en.html`) using `arena_en.mjs`:
     - Before: **1–9** loss (C++ burned walls early at `0.31` steps/wall).
     - Ported **1.85-step wall economy** (`185`), **2-wall greedy chain threat lookahead** (`wallThreat` / `bestWallSlot`), and **focused shortest-path move generation + root 2-wall trap setups** (`generateFocusedMoves`).
     - Verified improvement: **3.5 s 8-thread depth** rose from Depth `8`/`10` to **Depth `11` (`3-PV`) / Depth `14` (`1-PV`)**, and 10-game equal-time Arena flipped from **1–9** to **C++ Engine `8` – `2` HTML Bot**.

---

## 2. Quick Command Cheatsheet (Always Works Offline)

```powershell
# 1) Launch the Live Overlay + Control Panel (MuMu / scrcpy / Phone Link)
cd "C:\Users\ASUS TUF\fog-labyrinth-engine"
powershell -ExecutionPolicy Bypass -File .\start_overlay.ps1

# 2) Launch Browser Mirror Board (http://127.0.0.1:8765)
powershell -ExecutionPolicy Bypass -File .\start.ps1

# 3) Rebuild Engine + Run 14 Self-Tests & Benchmarks
powershell -ExecutionPolicy Bypass -File .\build.ps1
.\engine\engine.exe --bench

# 4) Rebuild Live Overlay + Verify Homography
powershell -ExecutionPolicy Bypass -File .\build_overlay.ps1
.\overlay\fog_overlay.exe --test-homography

# 5) Run Automated C++ Engine vs. HTML Bot Arena Duel (if gray-fog-solver-en.html is present)
node .\arena_en.mjs --games 10 --engine-ms 1000 --html-ms 1000 --threads 8 --html "C:\Users\ASUS TUF\Downloads\fog-labyrinth-engine\fog-labyrinth-engine\gray-fog-solver-en.html" --out .\duel-results.json

# 6) Sync local edits (excluding calibration.json & local logs) and push to GitHub
powershell -ExecutionPolicy Bypass -File .\push_github.ps1 -Message "Your commit note"
```

---

## 3. Continuation Ideas (Where to Take This Project Next)

When you revisit this repo later and want to push it even further, these are the best high-impact upgrades to explore next:

1. **Live Visual Bot-vs-Bot Duel Tab (`ui/duel.html`)**: Watch `engine.exe` battle the HTML bot (or two C++ personalities with different Pathways) move-by-move on an interactive `11×11` board with an Eval Bar and Timeline Scrubbing, instead of reading text logs in `arena_en.mjs`.
2. **Auto-Detect Pathway Icons & Remaining Seals Count**: Extend `overlay/vision.hpp` OCR/template matching to automatically read `Door spent` / `Tyrant spent`, remaining wall bars (`||...`), and active Law banners off the MuMu top/bottom player HUD so you don't need manual `My Pwr: USED` / `Law` toggles.
3. **Pathway-Enabled Arena Match**: Expand `arena_en.mjs` beyond pure steps + walls so all 10 shared HTML skills can fight cleanly against our C++ engine's 12 Pathways.
4. **Adaptive Endgame / Opening Book**: Add a lightweight opening symmetry book for plies `1–4` and even sharper endgame Seal-saving curves when opponent is `< 3` steps away vs. `> 8` steps away.
