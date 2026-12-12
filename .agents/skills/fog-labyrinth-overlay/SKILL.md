---
name: fog-labyrinth-overlay
description: >-
  Runbook for modifying, calibrating, debugging 3D vision, and verifying the
  Fog Labyrinth C++20 live overlay (fog_overlay.exe) and search engine. Use when
  fixing pawn/Seal misdetections, editing overlay_main.cpp or vision.hpp, or
  building, testing, mirroring, and pushing Fog Labyrinth Engine updates.
---

# Fog Labyrinth Overlay Engineering & Verification Runbook

## 3D Vision & Homography Invariants (`overlay/homography.hpp`, `overlay/vision.hpp`)
1. **Corner Canonicalization**: Always sort any 4 clicked corners clockwise (`TL -> TR -> BR -> BL`) via `canonicalizeCorners()` in `fit()` and `loadCalibration()`, and copy `H.corners` back into `calibCorners`.
2. **Auto-Snap Clustering**: Use horizontal run clustering with `maxGap` and peak-row `>= 75%` median filtering in `autoSnapBoardCorners()` so Turn-1 starting pawns/step hints and off-window desktop icons do not split or skew goal-row bounds.
3. **Board Health Guard**: Validate Row 0 Gold and Row 10 Crimson floor tiles in `countGoalTileRow()` without matching dark popup backgrounds (`lum < 46` must not count as a goal tile).
4. **3D Seal Masking & T-Junction Splitting Before Pawn Detection**:
   - Sample raised 3D horizontal Seals upward above grooves (`OFF_H = {-0.44..-0.08, 0.0}`), including dark crimson front bevels (`R>=66, G<=30, B<=48, R-G>=46, R-B>=32`) exposed beneath pawns, and vertical Seals on upper/mid segments (`T_V = {0.08..0.56}`).
   - Record horizontal crossing vertices in `hCrossVertex` and pass `colBreaks` into `groupLinearSegments()` for vertical Seals so vertical runs split cleanly at horizontal `T`-junctions instead of forming illegal `+` crosses.
   - Build `confirmedH`/`confirmedV` strictly from confirmed multi-tile `obs.seals` and active vines—never raw 1-segment `hSeg`/`vSeg`, which lets glowing pawn rings mask themselves out.
   - Mask all four adjacent Seal borders (`sealAbove` `v < r + 0.18`, `sealBelow` `v > r + 0.44`, `sealLeft` `u < c + 0.34`, `sealRight` `u > c + 0.66`) and disable `innerCrimPts` whenever `touchAnySeal` is true so bright 3D Crimson Seals never masquerade as a Rival pawn or bypass `noBodyPen`.
   - Note interactive Mini-Board overrides: left-clicking grooves toggles legal 2-tile walls via `manualAddedSeals`/`manualRemovedSeals` (`applyManualSealEdits`) and `Sync Live` resets all manual edits cleanly.
5. **Dimmed Pawns & Continuity Recovery**:
   - Keep aspect-matched outer ring radii `(RAD_U, RAD_V)` and thresholds covering dimmed off-turn gold (`R>=95, G>=78`) and dimmed offline crimson (`R>=46, R-G>=24, R-B>=10`).
   - Protect against Row-10 step-hint rings using `hasPawnBody` (`deepDarkPts >= 3 || cyanPts >= 4`) and `-600` impossible goal-row teleport guards, while keeping non-goal `hasPrev` continuity gentle (`+35 / +20 / -45`) so vision recovers immediately from stale tiles or Door jumps.

## Mandatory Build & Verification Pipeline
Run from PowerShell 5.1 before mirroring or pushing:

1. **Build**:
   ```powershell
   powershell -ExecutionPolicy Bypass -File 'C:\Users\ASUS TUF\Type-shit-github\fog-labyrinth-engine\build_overlay.ps1'
   ```
   *(If `engine/*.hpp` changed, also run `.\build.ps1` and `.\engine\engine.exe --bench`.)*

2. **Homography & Vision Regression**:
   ```powershell
   $exe = 'C:\Users\ASUS TUF\Type-shit-github\fog-labyrinth-engine\overlay\fog_overlay.exe'
   & $exe --test-homography
   & $exe --test-autosnap '<screenshot_path>'
   & $exe --test-autosnap '<screenshot_path>' '<prevP0R,prevP0C,prevP1R,prevP1C>'
   ```
   - Verify `maxErrorPx < 1e-4`, accurate `p0`/`p1`/`sealCount`/`dist`, stale-prev recovery, and `health:"COVERED"` on popup-covered frames via `--test-image`.

3. **UI Layout & Launch Smoke Test**:
   ```powershell
   & $exe --render-panel-preview '<scratch_dir>\panel_preview.png'
   $p = Start-Process -FilePath $exe -PassThru; Start-Sleep -Seconds 2
   $alive = -not $p.HasExited; if ($alive) { Stop-Process -Id $p.Id -Force }
   Write-Host "ALIVE_AFTER_2S=$alive"
   ```
   - Visually inspect `panel_preview.png` via `read_file` to confirm zero text clipping or button overlap.

4. **Mirror & Push (Preserving Local Calibration)**:
   ```powershell
   robocopy 'C:\Users\ASUS TUF\Type-shit-github\fog-labyrinth-engine' 'C:\Users\ASUS TUF\fog-labyrinth-engine' /E /XF calibration.json /XD .git
   powershell -ExecutionPolicy Bypass -File 'C:\Users\ASUS TUF\fog-labyrinth-engine\push_github.ps1' -Message '<commit summary>'
   ```
