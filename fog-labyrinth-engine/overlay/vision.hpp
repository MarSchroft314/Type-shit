#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#ifdef ERROR
#undef ERROR
#endif

#include "homography.hpp"
#include "../engine/board.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace fog_overlay {

struct RGB {
    uint8_t r = 0, g = 0, b = 0;
};

struct PixelBuffer {
    int width = 0;
    int height = 0;
    int originX = 0;
    int originY = 0;
    std::vector<uint8_t> bgra; // 4 bytes per pixel: B, G, R, A

    RGB sampleScreen(double sx, double sy) const {
        if (width <= 0 || height <= 0 || bgra.empty()) return {};
        const int ix = std::clamp(static_cast<int>(std::lround(sx)) - originX, 0, width - 1);
        const int iy = std::clamp(static_cast<int>(std::lround(sy)) - originY, 0, height - 1);
        const size_t idx = (static_cast<size_t>(iy) * width + ix) * 4;
        return {bgra[idx + 2], bgra[idx + 1], bgra[idx + 0]};
    }
};

struct GdiplusGuard {
    ULONG_PTR token = 0;
    bool ok = false;
    GdiplusGuard() {
        Gdiplus::GdiplusStartupInput in;
        ok = (Gdiplus::GdiplusStartup(&token, &in, nullptr) == Gdiplus::Ok);
    }
    ~GdiplusGuard() {
        if (ok) Gdiplus::GdiplusShutdown(token);
    }
};

inline bool captureRegion(int minX, int minY, int maxX, int maxY, PixelBuffer& out) {
    const int w = std::max(1, maxX - minX);
    const int h = std::max(1, maxY - minY);

    HDC hScreen = GetDC(nullptr);
    if (!hScreen) return false;
    HDC hMem = CreateCompatibleDC(hScreen);
    if (!hMem) {
        ReleaseDC(nullptr, hScreen);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(hMem);
        ReleaseDC(nullptr, hScreen);
        return false;
    }

    HGDIOBJ old = SelectObject(hMem, hBmp);
    const BOOL bltOk = BitBlt(hMem, 0, 0, w, h, hScreen, minX, minY, SRCCOPY | CAPTUREBLT);
    if (bltOk) {
        out.width = w;
        out.height = h;
        out.originX = minX;
        out.originY = minY;
        out.bgra.resize(static_cast<size_t>(w) * h * 4);
        std::memcpy(out.bgra.data(), bits, out.bgra.size());
    }

    SelectObject(hMem, old);
    DeleteObject(hBmp);
    DeleteDC(hMem);
    ReleaseDC(nullptr, hScreen);
    return bltOk != FALSE;
}

inline bool loadImageFile(const std::wstring& path, PixelBuffer& out) {
    Gdiplus::Bitmap bmp(path.c_str());
    if (bmp.GetLastStatus() != Gdiplus::Ok) return false;
    const UINT w = bmp.GetWidth();
    const UINT h = bmp.GetHeight();
    if (w == 0 || h == 0) return false;

    Gdiplus::Rect rect(0, 0, static_cast<INT>(w), static_cast<INT>(h));
    Gdiplus::BitmapData data{};
    if (bmp.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
        return false;
    }

    out.width = static_cast<int>(w);
    out.height = static_cast<int>(h);
    out.originX = 0;
    out.originY = 0;
    out.bgra.resize(static_cast<size_t>(w) * h * 4);
    for (UINT y = 0; y < h; ++y) {
        const uint8_t* row = static_cast<const uint8_t*>(data.Scan0) + static_cast<size_t>(y) * data.Stride;
        std::memcpy(&out.bgra[static_cast<size_t>(y) * w * 4], row, static_cast<size_t>(w) * 4);
    }
    bmp.UnlockBits(&data);
    return true;
}

enum class SegColor : uint8_t {
    NONE = 0,
    GOLD = 1,
    CRIMSON = 2,
    GREEN_VINE = 3
};

enum class BoardHealth {
    OK = 0,
    COVERED = 1,
    MISALIGNED = 2
};

struct DetectedSeal {
    fog::SealShape shape = fog::SealShape::SEAL_H;
    int r = 0;
    int c = 0;
    int owner = 0;
};

struct BoardObservation {
    bool valid = false;
    BoardHealth health = BoardHealth::OK;
    int goldRowTiles = 0;
    int crimRowTiles = 0;
    bool dragPreviewDetected = false;
    int p0R = 10, p0C = 5;
    int p1R = 0, p1C = 5;
    bool p0Found = false;
    bool p1Found = false;
    std::vector<DetectedSeal> seals;
    bool vineActive = false;
    int vineRow = 0;
    int vineGap = 0;
    bool goldStepHintsDetected = false;
    double visionMs = 0.0;
};

inline bool isGoldGoalTilePx(RGB px) {
    return px.r >= 78 && px.g >= 62 && (int(px.r) - int(px.b)) >= 14 &&
           (int(px.r) - int(px.g)) <= 38 && px.r <= 175;
}

inline bool isCrimGoalTilePx(RGB px) {
    return px.r >= 75 && (int(px.r) - int(px.g)) >= 16 &&
           (int(px.r) - int(px.b)) >= 8 && px.g <= 95 && px.r <= 170;
}

inline bool isGoldSealPx(RGB px) {
    return (px.r >= 135 && px.g >= 105 && (int(px.r) - int(px.b)) >= 40) ||
           (px.r >= 78 && px.g >= 56 && px.b <= 32 &&
            (int(px.r) - int(px.b)) >= 52 && (int(px.g) - int(px.b)) >= 35);
}

inline bool isCrimsonSealPx(RGB px) {
    return (px.r >= 132 && (int(px.r) - int(px.g)) >= 52 && (int(px.r) - int(px.b)) >= 45) ||
           (px.r >= 66 && px.g <= 30 && px.b <= 48 &&
            (int(px.r) - int(px.g)) >= 46 && (int(px.r) - int(px.b)) >= 32);
}

inline bool isGreenVinePx(RGB px) {
    return px.g >= 110 && (int(px.g) - int(px.r)) >= 25 && (int(px.g) - int(px.b)) >= 20;
}

inline SegColor classifyEdgeSegment(const PixelBuffer& buf, const Homography& H,
                                    bool horizontal, int r, int c) {
    int bestGold = 0, bestCrimson = 0, bestGreen = 0;

    if (horizontal) {
        static constexpr double T_H[5] = {0.15, 0.32, 0.50, 0.68, 0.85};
        // Raised 3D horizontal Seals sit above the floor groove (v = r + 1.0); 0.0 keeps Mother Vine detection intact.
        static constexpr double OFF_H[6] = {-0.44, -0.36, -0.28, -0.18, -0.08, 0.0};
        for (int oi = 0; oi < 6; ++oi) {
            int gCnt = 0, cCnt = 0, vCnt = 0;
            for (int ti = 0; ti < 5; ++ti) {
                const Pt2 pt = H.boardToScreen(c + T_H[ti], r + 1.0 + OFF_H[oi]);
                bool hitG = false, hitC = false, hitV = false;
                for (int d = -1; d <= 1; ++d) {
                    const RGB px = buf.sampleScreen(pt.x, pt.y + d);
                    if (isGoldSealPx(px)) hitG = true;
                    else if (isCrimsonSealPx(px)) hitC = true;
                    else if (isGreenVinePx(px)) hitV = true;
                }
                if (hitG) ++gCnt;
                if (hitC) ++cCnt;
                if (hitV) ++vCnt;
            }
            bestGold = std::max(bestGold, gCnt);
            bestCrimson = std::max(bestCrimson, cCnt);
            bestGreen = std::max(bestGreen, vCnt);
        }
        if (bestGreen >= 3) return SegColor::GREEN_VINE;
        if (bestCrimson >= 4 && bestCrimson >= bestGold) return SegColor::CRIMSON;
        if (bestGold >= 4) return SegColor::GOLD;
        return SegColor::NONE;
    } else {
        // Sample upper/mid vertical groove [0.08..0.56] so horizontal Seals along v = r + 1.0 never bleed into vertical segments.
        static constexpr double T_V[5] = {0.08, 0.20, 0.32, 0.44, 0.56};
        static constexpr double OFF_V[5] = {-0.14, -0.07, 0.0, 0.07, 0.14};
        for (int oi = 0; oi < 5; ++oi) {
            int gCnt = 0, cCnt = 0, vCnt = 0;
            for (int ti = 0; ti < 5; ++ti) {
                const Pt2 pt = H.boardToScreen(c + 1.0 + OFF_V[oi], r + T_V[ti]);
                bool hitG = false, hitC = false, hitV = false;
                for (int d = -1; d <= 1; ++d) {
                    const RGB px = buf.sampleScreen(pt.x + d, pt.y);
                    if (isGoldSealPx(px)) hitG = true;
                    else if (isCrimsonSealPx(px)) hitC = true;
                    else if (isGreenVinePx(px)) hitV = true;
                }
                if (hitG) ++gCnt;
                if (hitC) ++cCnt;
                if (hitV) ++vCnt;
            }
            bestGold = std::max(bestGold, gCnt);
            bestCrimson = std::max(bestCrimson, cCnt);
            bestGreen = std::max(bestGreen, vCnt);
        }
        if (bestGreen >= 3) return SegColor::GREEN_VINE;
        if (bestCrimson >= 3 && bestCrimson >= bestGold) return SegColor::CRIMSON;
        if (bestGold >= 3) return SegColor::GOLD;
        return SegColor::NONE;
    }
}

inline void groupLinearSegments(const SegColor segs[], int len, bool horizontal, int fixedIdx,
                                std::vector<DetectedSeal>& out,
                                bool allowGiant0 = false, bool allowGiant1 = false,
                                const bool* crossBreaks = nullptr) {
    int i = 0;
    while (i < len) {
        if (segs[i] != SegColor::GOLD && segs[i] != SegColor::CRIMSON) {
            ++i;
            continue;
        }
        const SegColor col = segs[i];
        int j = i + 1;
        while (j < len && segs[j] == col && !(crossBreaks && crossBreaks[j - 1])) ++j;
        const int run = j - i;
        const int owner = (col == SegColor::GOLD) ? 0 : 1;
        const bool allowGiant = (owner == 0) ? allowGiant0 : allowGiant1;

        if (run == 4 && allowGiant) {
            DetectedSeal ds{};
            ds.shape = horizontal ? fog::SealShape::GIANT_H : fog::SealShape::GIANT_V;
            ds.r = horizontal ? fixedIdx : i;
            ds.c = horizontal ? i : fixedIdx;
            ds.owner = owner;
            out.push_back(ds);
        } else if (run >= 2) {
            for (int k = i; k + 1 < j; k += 2) {
                DetectedSeal ds{};
                ds.shape = horizontal ? fog::SealShape::SEAL_H : fog::SealShape::SEAL_V;
                ds.r = horizontal ? fixedIdx : k;
                ds.c = horizontal ? k : fixedIdx;
                ds.owner = owner;
                out.push_back(ds);
            }
        }
        i = j;
    }
}

inline BoardObservation analyzeBoard(const PixelBuffer& buf, const Homography& H,
                                     int prevP0R, int prevP0C, int prevP1R, int prevP1C,
                                     bool allowGiant0 = false, bool allowGiant1 = false,
                                     bool hasPrev = false) {
    const auto t0 = std::chrono::steady_clock::now();
    BoardObservation obs{};
    if (!H.valid || buf.width <= 0 || buf.height <= 0) {
        obs.health = BoardHealth::MISALIGNED;
        return obs;
    }

    // Step A: Board Visibility & Alignment Health Guard (Goal rows r=0 Gold, r=10 Crimson)
    auto countGoalTileRow = [&](int row, bool goldRow) -> int {
        static constexpr double DU[5] = {0.0, -0.22, 0.22, 0.0, 0.0};
        static constexpr double DV[5] = {0.0, 0.0, 0.0, -0.22, 0.22};
        int matchingTiles = 0;
        for (int c = 0; c < fog::GRID_N; ++c) {
            int hits = 0;
            for (int k = 0; k < 5; ++k) {
                const Pt2 pt = H.boardToScreen(c + 0.5 + DU[k], row + 0.5 + DV[k]);
                const RGB px = buf.sampleScreen(pt.x, pt.y);
                if (goldRow ? isGoldGoalTilePx(px) : isCrimGoalTilePx(px)) {
                    ++hits;
                }
            }
            if (hits >= 1) ++matchingTiles;
        }
        return matchingTiles;
    };

    obs.goldRowTiles = countGoalTileRow(0, true);
    obs.crimRowTiles = countGoalTileRow(fog::GRID_N - 1, false);
    if (obs.goldRowTiles <= 2 && obs.crimRowTiles <= 2) {
        obs.health = BoardHealth::COVERED;
        obs.valid = false;
        obs.visionMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return obs;
    }
    if (obs.goldRowTiles < 5 || obs.crimRowTiles < 5) {
        obs.health = BoardHealth::MISALIGNED;
        obs.valid = false;
        obs.visionMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return obs;
    }
    obs.health = BoardHealth::OK;

    // Step B: Sample all 10x11 horizontal & 10x11 vertical grooves FIRST so pawn detection masks out Seal bars
    SegColor hSeg[10][11]{};
    for (int r = 0; r < 10; ++r) {
        int greenCount = 0;
        int nonGreenCol = -1;
        for (int c = 0; c < 11; ++c) {
            hSeg[r][c] = classifyEdgeSegment(buf, H, true, r, c);
            if (hSeg[r][c] == SegColor::GREEN_VINE) {
                ++greenCount;
            } else {
                nonGreenCol = c;
            }
        }
        if (greenCount >= 8 && nonGreenCol >= 0) {
            obs.vineActive = true;
            obs.vineRow = r;
            obs.vineGap = nonGreenCol;
        } else {
            groupLinearSegments(hSeg[r], 11, true, r, obs.seals, allowGiant0, allowGiant1);
        }
    }

    bool hCrossVertex[10][10]{};
    for (const auto& ds : obs.seals) {
        if (ds.shape == fog::SealShape::SEAL_H) {
            if (ds.r >= 0 && ds.r < 10 && ds.c >= 0 && ds.c < 10) hCrossVertex[ds.r][ds.c] = true;
        } else if (ds.shape == fog::SealShape::GIANT_H) {
            for (int k = 0; k < 3 && ds.c + k < 10; ++k) {
                if (ds.r >= 0 && ds.r < 10) hCrossVertex[ds.r][ds.c + k] = true;
            }
        }
    }
    if (obs.vineActive && obs.vineRow >= 0 && obs.vineRow < 10) {
        for (int c = 0; c < 10; ++c) {
            if (c != obs.vineGap && c + 1 != obs.vineGap) hCrossVertex[obs.vineRow][c] = true;
        }
    }

    SegColor vSeg[10][11]{};
    for (int c = 0; c < 10; ++c) {
        for (int r = 0; r < 11; ++r) {
            vSeg[c][r] = classifyEdgeSegment(buf, H, false, r, c);
        }
        bool colBreaks[10]{};
        for (int r = 0; r < 10; ++r) colBreaks[r] = hCrossVertex[r][c];
        groupLinearSegments(vSeg[c], 11, false, c, obs.seals, allowGiant0, allowGiant1, colBreaks);
    }

    // Mark only confirmed multi-tile Seals (and active vine) so a glowing pawn ring never masks itself out
    bool confirmedH[10][11]{};
    bool confirmedV[10][11]{};
    for (const auto& ds : obs.seals) {
        if (ds.shape == fog::SealShape::SEAL_H || ds.shape == fog::SealShape::GIANT_H) {
            const int span = (ds.shape == fog::SealShape::GIANT_H) ? 4 : 2;
            for (int k = 0; k < span && ds.c + k < 11; ++k) {
                if (ds.r >= 0 && ds.r < 10) confirmedH[ds.r][ds.c + k] = true;
            }
        } else {
            const int span = (ds.shape == fog::SealShape::GIANT_V) ? 4 : 2;
            for (int k = 0; k < span && ds.r + k < 11; ++k) {
                if (ds.c >= 0 && ds.c < 10) confirmedV[ds.c][ds.r + k] = true;
            }
        }
    }
    if (obs.vineActive && obs.vineRow >= 0 && obs.vineRow < 10) {
        for (int c = 0; c < 11; ++c) {
            if (c != obs.vineGap) confirmedH[obs.vineRow][c] = true;
        }
    }

    struct CellScore {
        int r = 0, c = 0;
        int cyanPts = 0;
        int innerDarkPts = 0;
        int innerCrimPts = 0;
        int ringGold = 0;
        int ringCrim = 0;
        int innerContrast = 0;
        int p0Score = -1;
        int p1Score = -1;
    };

    CellScore bestP0{}, bestP1{};
    std::vector<CellScore> candidates;
    candidates.reserve(24);

    // Step C: Seal-masked Pawn Detection
    for (int r = 0; r < fog::GRID_N; ++r) {
        for (int c = 0; c < fog::GRID_N; ++c) {
            CellScore cs{r, c, 0, 0, 0, 0, 0, 0, 0, 0};
            int minLum = 255, maxLum = 0;
            const bool sealAbove = (r > 0 && confirmedH[r - 1][c]);
            const bool sealBelow = (r < 10 && confirmedH[r][c]);
            const bool sealLeft = (c > 0 && confirmedV[c - 1][r]);
            const bool sealRight = (c < 10 && confirmedV[c][r]);
            const bool touchAnySeal = (sealAbove || sealBelow || sealLeft || sealRight);
            const double uMin = sealLeft ? 0.40 : 0.30;
            const double uMax = sealRight ? 0.60 : 0.70;
            const double vMin = sealAbove ? 0.24 : (sealBelow ? 0.16 : 0.30);
            const double vMax = sealBelow ? 0.42 : 0.70;
            int deepDarkPts = 0;

            // 5x5 inner disc; keep clear of raised horizontal & vertical Seals along tile borders
            for (int dy = 0; dy < 5; ++dy) {
                const double v = r + vMin + (dy / 4.0) * (vMax - vMin);
                for (int dx = 0; dx < 5; ++dx) {
                    const double u = c + uMin + (dx / 4.0) * (uMax - uMin);
                    const Pt2 pt = H.boardToScreen(u, v);
                    const RGB px = buf.sampleScreen(pt.x, pt.y);
                    const int lum = (int(px.r) + int(px.g) + int(px.b)) / 3;
                    minLum = std::min(minLum, lum);
                    maxLum = std::max(maxLum, lum);
                    if (lum < 48) cs.innerDarkPts += 1;
                    if (lum <= 32) ++deepDarkPts;
                    if (px.b >= 145 && px.g >= 135) cs.cyanPts += 1;
                    if (!touchAnySeal && px.r >= 135 && (int(px.r) - int(px.g)) >= 55 && (int(px.r) - int(px.b)) >= 65) {
                        cs.innerCrimPts += 1;
                    }
                }
            }
            cs.innerContrast = maxLum - minLum;

            // 16-point outer perimeter ring; aspect-matched (RAD_U, RAD_V) for 3D ~1.25:1 tiles so Left/Right stay on circular pawn rings.
            static constexpr double PI2 = 6.283185307179586;
            static constexpr double RAD_U[2] = {0.29, 0.35};
            static constexpr double RAD_V[2] = {0.35, 0.41};
            int goldMask = 0, crimMask = 0, availMask = 0;
            for (int ri = 0; ri < 2; ++ri) {
                for (int k = 0; k < 16; ++k) {
                    const double ang = (PI2 * k) / 16.0;
                    const double u = c + 0.5 + RAD_U[ri] * std::cos(ang);
                    const double v = r + 0.5 + RAD_V[ri] * std::sin(ang);
                    if ((sealBelow && v > r + 0.44) ||
                        (sealAbove && v < r + 0.18) ||
                        (sealRight && u > c + 0.66) ||
                        (sealLeft && u < c + 0.34)) {
                        continue;
                    }
                    const int quad = (k <= 1 || k == 15) ? 1 : (k <= 5) ? 2 : (k <= 9) ? 4 : 8;
                    availMask |= quad;
                    const Pt2 pt = H.boardToScreen(u, v);
                    const RGB px = buf.sampleScreen(pt.x, pt.y);
                    const bool isGold = (px.r >= 95 && px.g >= 78 && (int(px.r) - int(px.b)) >= 32 && (int(px.g) - int(px.b)) >= 20);
                    if (isGold) {
                        cs.ringGold += 1;
                        goldMask |= quad;
                    } else if (px.r >= 46 && (int(px.r) - int(px.g)) >= 24 && (int(px.r) - int(px.b)) >= 10) {
                        cs.ringCrim += 1;
                        crimMask |= quad;
                    }
                }
            }
            auto pop4 = [](int m) -> int {
                return ((m & 1) ? 1 : 0) + ((m & 2) ? 1 : 0) + ((m & 4) ? 1 : 0) + ((m & 8) ? 1 : 0);
            };
            const int goldQuads = pop4(goldMask);
            const int crimQuads = pop4(crimMask);
            const int availQuads = pop4(availMask);
            const int needQuads = std::min(3, std::max(2, availQuads));

            const bool isCandidate =
                (cs.innerDarkPts >= 2 && cs.innerContrast >= 75) ||
                (cs.cyanPts >= 4) ||
                (cs.innerCrimPts >= 5 && crimQuads >= needQuads);

            if (isCandidate) {
                const bool hasPawnBody = (deepDarkPts >= 3 || cs.cyanPts >= 4);
                const int effGoldQuads = (r == 0 && !hasPawnBody) ? 0 : goldQuads;
                const int effCrimQuads = (r == fog::GRID_N - 1 && !hasPawnBody) ? 0 : crimQuads;
                const int effRingGold = (effGoldQuads >= needQuads) ? cs.ringGold : (effGoldQuads > 0 ? cs.ringGold / 4 : 0);
                const int effRingCrim = (effCrimQuads >= needQuads) ? cs.ringCrim : (effCrimQuads > 0 ? cs.ringCrim / 4 : 0);
                const int penCrimForP0 = (r == fog::GRID_N - 1) ? 0 : effRingCrim * 4;
                const int penGoldForP1 = (r == 0) ? 0 : effRingGold * 8;
                const int missP0 = (effRingGold < 2) ? 500 : 0;
                const int missP1 = (effRingCrim < 2 && cs.innerCrimPts < 3) ? 500 : 0;
                const int noBodyPen = (deepDarkPts < 2 && cs.cyanPts < 4 && cs.innerCrimPts < 5) ? 350 : 0;
                const int dP0 = std::abs(r - prevP0R) + std::abs(c - prevP0C);
                const int dP1 = std::abs(r - prevP1R) + std::abs(c - prevP1C);
                int contP0 = 0, contP1 = 0;
                if (hasPrev) {
                    if (dP0 == 0) contP0 = 35;
                    else if (dP0 <= 2) contP0 = 20;
                    else if (dP0 >= 4) contP0 = -45;

                    if (dP1 == 0) contP1 = 35;
                    else if (dP1 <= 2) contP1 = 20;
                    else if (dP1 >= 4) contP1 = -45;

                    if (prevP0R > 2 && r == 0) contP0 -= 600;
                    if (prevP1R < 8 && r == fog::GRID_N - 1) contP1 -= 600;
                } else {
                    if (dP0 <= 2) contP0 = 4;
                    if (dP1 <= 2) contP1 = 4;
                }
                cs.p0Score = effRingGold * 10 + effGoldQuads * 12 + cs.cyanPts * 4 + cs.innerDarkPts * 2 + cs.innerContrast / 3 - penCrimForP0 - missP0 - noBodyPen + contP0;
                cs.p1Score = effRingCrim * 12 + effCrimQuads * 14 + cs.innerCrimPts * 6 + cs.innerDarkPts * 4 + cs.innerContrast / 2 - penGoldForP1 - missP1 - noBodyPen + contP1;
                candidates.push_back(cs);
            }
        }
    }

    if (candidates.size() >= 2) {
        // Pick best distinct pair (P0, P1) maximizing p0Score + p1Score
        int bestPair = -100000;
        for (size_t i = 0; i < candidates.size(); ++i) {
            for (size_t j = 0; j < candidates.size(); ++j) {
                if (i == j) continue;
                const int total = candidates[i].p0Score + candidates[j].p1Score;
                if (total > bestPair) {
                    bestPair = total;
                    bestP0 = candidates[i];
                    bestP1 = candidates[j];
                    obs.p0Found = true;
                    obs.p1Found = true;
                }
            }
        }
    } else if (candidates.size() == 1) {
        if (candidates[0].ringGold >= candidates[0].ringCrim) {
            bestP0 = candidates[0];
            obs.p0Found = true;
        } else {
            bestP1 = candidates[0];
            obs.p1Found = true;
        }
    }

    obs.p0R = obs.p0Found ? bestP0.r : prevP0R;
    obs.p0C = obs.p0Found ? bestP0.c : prevP0C;
    obs.p1R = obs.p1Found ? bestP1.r : prevP1R;
    obs.p1C = obs.p1Found ? bestP1.c : prevP1C;

    // Check adjacent open tiles of P0 for bright gold step-hint ring (3x3 patch around center)
    static constexpr int DR[4] = {-1, 1, 0, 0};
    static constexpr int DC[4] = {0, 0, -1, 1};
    for (int d = 0; d < 4 && !obs.goldStepHintsDetected; ++d) {
        const int nr = obs.p0R + DR[d];
        const int nc = obs.p0C + DC[d];
        if (nr < 0 || nr >= 11 || nc < 0 || nc >= 11) continue;
        if (nr == obs.p1R && nc == obs.p1C) continue;
        for (int dy = -1; dy <= 1 && !obs.goldStepHintsDetected; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const Pt2 pt = H.boardToScreen(nc + 0.5 + dx * 0.08, nr + 0.5 + dy * 0.08);
                const RGB px = buf.sampleScreen(pt.x, pt.y);
                if (px.r >= 145 && px.g >= 115 && (int(px.r) - int(px.b)) >= 30) {
                    obs.goldStepHintsDetected = true;
                    break;
                }
            }
        }
    }

    // Step D: Mid-Drag Seal Preview Filter (tilted beige bar hovering across non-pawn tile centers)
    int dragHits = 0;
    for (int r = 1; r < fog::GRID_N - 1; ++r) {
        for (int c = 0; c < fog::GRID_N; ++c) {
            if ((std::abs(r - obs.p0R) + std::abs(c - obs.p0C) <= 1) ||
                (r == obs.p1R && c == obs.p1C)) {
                continue;
            }
            const Pt2 pt = H.boardToScreen(c + 0.5, r + 0.5);
            const RGB px = buf.sampleScreen(pt.x, pt.y);
            if (px.r >= 170 && px.g >= 155 && px.b >= 115 &&
                (int(px.r) - int(px.b)) <= 65 && std::abs(int(px.r) - int(px.g)) <= 25) {
                ++dragHits;
            }
        }
    }
    obs.dragPreviewDetected = (dragHits >= 2);

    obs.valid = obs.p0Found && obs.p1Found;
    const auto t1 = std::chrono::steady_clock::now();
    obs.visionMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return obs;
}

inline bool autoSnapBoardCorners(const PixelBuffer& buf, int sx0, int sy0, int sx1, int sy1, Pt2 outCorners[4]) {
    if (buf.width <= 0 || buf.height <= 0) return false;
    const int bx0 = buf.originX;
    const int by0 = buf.originY;
    const int bx1 = bx0 + buf.width - 1;
    const int by1 = by0 + buf.height - 1;
    sx0 = std::clamp(sx0, bx0, bx1);
    sx1 = std::clamp(sx1, bx0, bx1);
    sy0 = std::clamp(sy0, by0, by1);
    sy1 = std::clamp(sy1, by0, by1);
    const int w = sx1 - sx0 + 1;
    const int h = sy1 - sy0 + 1;
    if (w < 120 || h < 120) return false;

    const int minRun = (w < 400) ? 4 : 6;
    struct RowSpan { int y = 0, cnt = 0, minX = 0, maxX = 0; };
    auto scanBand = [&](int yStart, int yEnd, bool gold, int maxGap, int minRowPx, int minBandH, int maxBandH) -> RowSpan {
        std::vector<RowSpan> rows;
        rows.reserve(yEnd - yStart + 1);
        for (int y = yStart; y <= yEnd; ++y) {
            int curTot = 0, curMin = 999999, curMax = -1;
            int bestRowTot = 0, bestRowMin = 999999, bestRowMax = -1;
            int x = sx0;
            while (x <= sx1) {
                const RGB px = buf.sampleScreen(x, y);
                const bool match = gold ? isGoldGoalTilePx(px) : isCrimGoalTilePx(px);
                if (!match) { ++x; continue; }
                int j = x + 1;
                while (j <= sx1) {
                    const RGB p2 = buf.sampleScreen(j, y);
                    if (!(gold ? isGoldGoalTilePx(p2) : isCrimGoalTilePx(p2))) break;
                    ++j;
                }
                if (j - x >= minRun) {
                    // Cluster adjacent tile runs (tolerates Turn-1 pawn/hints gap in goal row); ignore distant UI icons
                    if (curMax >= 0 && (x - curMax) <= maxGap) {
                        curTot += (j - x);
                        curMax = j - 1;
                    } else {
                        if (curTot > bestRowTot) {
                            bestRowTot = curTot;
                            bestRowMin = curMin;
                            bestRowMax = curMax;
                        }
                        curTot = (j - x);
                        curMin = x;
                        curMax = j - 1;
                    }
                }
                x = j;
            }
            if (curTot > bestRowTot) {
                bestRowTot = curTot;
                bestRowMin = curMin;
                bestRowMax = curMax;
            }
            if (bestRowTot >= minRowPx && bestRowMax > bestRowMin) {
                rows.push_back({y, bestRowTot, bestRowMin, bestRowMax});
            }
        }
        RowSpan best{};
        int bestScore = -1;
        size_t i = 0;
        while (i < rows.size()) {
            size_t j = i;
            int sumCnt = rows[i].cnt;
            while (j + 1 < rows.size() && rows[j + 1].y - rows[j].y <= 3) {
                ++j;
                sumCnt += rows[j].cnt;
            }
            const int bh = rows[j].y - rows[i].y + 1;
            if (bh >= minBandH && bh <= maxBandH && sumCnt > bestScore) {
                int peakCnt = 0;
                for (size_t k = i; k <= j; ++k) peakCnt = std::max(peakCnt, rows[k].cnt);
                std::vector<int> minXs, maxXs;
                for (size_t k = i; k <= j; ++k) {
                    if (rows[k].cnt >= (peakCnt * 3) / 4) {
                        minXs.push_back(rows[k].minX);
                        maxXs.push_back(rows[k].maxX);
                    }
                }
                if (minXs.empty()) {
                    minXs.push_back(rows[i].minX);
                    maxXs.push_back(rows[i].maxX);
                }
                std::sort(minXs.begin(), minXs.end());
                std::sort(maxXs.begin(), maxXs.end());
                bestScore = sumCnt;
                best.y = gold ? rows[i].y : rows[j].y;
                best.cnt = bh;
                best.minX = minXs[minXs.size() / 2];
                best.maxX = maxXs[maxXs.size() / 2];
            }
            i = j + 1;
        }
        return best;
    };

    const RowSpan topBand = scanBand(sy0, sy0 + static_cast<int>(h * 0.65), true,
                                     std::clamp(w / 8, 52, 95),
                                     std::clamp(w / 14, 36, 110), 5, std::max(14, static_cast<int>(h * 0.14)));
    if (topBand.cnt <= 0 || topBand.maxX <= topBand.minX) return false;
    const int topW = topBand.maxX - topBand.minX;
    if (topW < 120) return false;

    const int botSearchStart = std::min(sy1, topBand.y + topBand.cnt + static_cast<int>(topW * 0.45));
    const RowSpan botBand = scanBand(botSearchStart, sy1, false,
                                     std::clamp(topW / 2, 70, 150),
                                     std::clamp(topW / 4, 36, 110), 6, std::max(16, static_cast<int>(h * 0.16)));
    if (botBand.cnt <= 0 || botBand.maxX <= botBand.minX) return false;

    const int botW = botBand.maxX - botBand.minX;
    const int boardH = botBand.y - topBand.y;
    if (botW < topW * 0.96 || botW > topW * 1.28) return false;
    if (boardH < topW * 0.58 || boardH > topW * 1.15) return false;
    const double topMid = 0.5 * (topBand.minX + topBand.maxX);
    const double botMid = 0.5 * (botBand.minX + botBand.maxX);
    if (std::abs(topMid - botMid) > topW * 0.12) return false;

    outCorners[0] = {static_cast<double>(topBand.minX), static_cast<double>(topBand.y)};
    outCorners[1] = {static_cast<double>(topBand.maxX), static_cast<double>(topBand.y)};
    outCorners[2] = {static_cast<double>(botBand.maxX), static_cast<double>(botBand.y)};
    outCorners[3] = {static_cast<double>(botBand.minX), static_cast<double>(botBand.y)};
    canonicalizeCorners(outCorners);
    return true;
}

} // namespace fog_overlay
