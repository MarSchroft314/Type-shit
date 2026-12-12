---
description: Guardrails, workspace boundaries, build constraints, and overlay UX invariants for Fog Labyrinth Engine.
---

# Fog Labyrinth Engine Rules

## Repository & Workspace Boundaries
- Canonical Git repository: `C:\Users\ASUS TUF\Type-shit-github\fog-labyrinth-engine\` (`origin/main` -> `https://github.com/MarSchroft314/Type-shit.git`).
- Local runnable mirror: `C:\Users\ASUS TUF\fog-labyrinth-engine\`.
- Never modify sibling projects (`C:\Users\ASUS TUF\LOTM BOT`, `C:\Users\ASUS TUF\Type Shit`).
- Never commit, overwrite, or delete `C:\Users\ASUS TUF\fog-labyrinth-engine\overlay\calibration.json` (gitignored; always exclude it with `/XF calibration.json` when mirroring).
- After verified edits, mirror `Type-shit-github\fog-labyrinth-engine\` to `C:\Users\ASUS TUF\fog-labyrinth-engine\` (excluding `calibration.json`) and push using `push_github.ps1`.

## Build & Win32/GDI+ Invariants
- Build the live overlay exclusively with `build_overlay.ps1` (static MinGW C++20, zero MSYS2 runtime DLL dependencies) and the standalone engine with `build.ps1`.
- Use Windows PowerShell 5.1 syntax (`;` + `$LASTEXITCODE`, never `&&`/`||` or POSIX `head`/`tail`/`grep`).
- `Gdiplus::SolidBrush` is non-copyable: always select brushes dynamically via `const Gdiplus::SolidBrush*`.

## Live Overlay UX Guardrails
- Spawn the Control Panel on the right side of the work area (never top-left over IDE or emulator sidebars).
- Default to `Your POV` (`povMode = 1`) and continuous `Live (Inf)` (`thinkMs = 0`), suppressing arrow updates below `depth >= 4` so moves do not flicker.
- Never wipe or reset the board when a popup (e.g., Duel Chat) covers the board (`BoardHealth::COVERED` freezes the last valid state).
- Preserve manually pinned Mini-Board pawn positions (`manualPawnPin`) across 150 ms scan ticks until the user clicks `Sync Live`, right-clicks the pinned pawn, or presses `F6`/`F5`.
