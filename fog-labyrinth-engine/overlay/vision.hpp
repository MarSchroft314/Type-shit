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

struct DetectedSeal {
    fog::SealShape shape = fog::SealShape::SEAL_H;
    int r = 0;
    int c = 0;
    int owner = 0;
};

struct BoardObservation {
    bool valid = false;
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

inline bool isGoldSealPx(RGB px) {
    return (px.r >= 135 && px.g >= 105 && (int(px.r) - int(px.b)) >= 40) ||
           (px.r >= 78 && px.g >= 56 && px.b <= 32 &&
            (int(px.r) - int(px.b)) >= 52 && (int(px.g) - int(px.b)) >= 35);
}

inline bool isCrimsonSealPx(RGB px) {
    return px.r >= 132 && (int(px.r) - int(px.g)) >= 52 && (int(px.r) - int(px.b)) >= 45;
}

inline bool isGreenVinePx(RGB px) {
    return px.g >= 110 && (int(px.g) - int(px.r)) >= 25 && (int(px.g) - int(px.b)) >= 20;
}

inline SegColor classifyEdgeSegment(const PixelBuffer& buf, const Homography& H,
                                    bool horizontal, int r, int c) {
    static constexpr double T[5] = {0.25, 0.375, 0.50, 0.625, 0.75};
    static constexpr double OFF[5] = {-0.14, -0.07, 0.0, 0.07, 0.14};

    int bestGold = 0, bestCrimson = 0, bestGreen = 0;
    for (int oi = 0; oi < 5; ++oi) {
        int gCnt = 0, cCnt = 0, vCnt = 0;
        for (int ti = 0; ti < 5; ++ti) {
            const double u = horizontal ? (c + T[ti]) : (c + 1.0 + OFF[oi]);
            const double v = horizontal ? (r + 1.0 + OFF[oi]) : (r + T[ti]);
            const Pt2 pt = H.boardToScreen(u, v);
            // Check 3 pixels perpendicular (-1, 0, +1 px) so thin 2px vertical grooves never miss
            bool hitG = false, hitC = false, hitV = false;
            for (int d = -1; d <= 1; ++d) {
                const RGB px = buf.sampleScreen(pt.x + (horizontal ? 0 : d), pt.y + (horizontal ? d : 0));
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

inline void groupLinearSegments(const SegColor segs[], int len, bool horizontal, int fixedIdx,
                                std::vector<DetectedSeal>& out,
                                bool allowGiant0 = false, bool allowGiant1 = false) {
    int i = 0;
    while (i < len) {
        if (segs[i] != SegColor::GOLD && segs[i] != SegColor::CRIMSON) {
            ++i;
            continue;
        }
        const SegColor col = segs[i];
        int j = i;
        while (j < len && segs[j] == col) ++j;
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
                                     bool allowGiant0 = false, bool allowGiant1 = false) {
    const auto t0 = std::chrono::steady_clock::now();
    BoardObservation obs{};
    if (!H.valid || buf.width <= 0 || buf.height <= 0) return obs;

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

    for (int r = 0; r < fog::GRID_N; ++r) {
        for (int c = 0; c < fog::GRID_N; ++c) {
            CellScore cs{r, c, 0, 0, 0, 0, 0, 0, 0, 0};
            int minLum = 255, maxLum = 0;

            // 5x5 inner disc inside [c+0.30, c+0.70] x [r+0.30, r+0.70] to stay clear of raised Seal grooves
            for (int dy = 0; dy < 5; ++dy) {
                const double v = r + 0.30 + dy * 0.10;
                for (int dx = 0; dx < 5; ++dx) {
                    const double u = c + 0.30 + dx * 0.10;
                    const Pt2 pt = H.boardToScreen(u, v);
                    const RGB px = buf.sampleScreen(pt.x, pt.y);
                    const int lum = (int(px.r) + int(px.g) + int(px.b)) / 3;
                    minLum = std::min(minLum, lum);
                    maxLum = std::max(maxLum, lum);
                    if (lum < 48) cs.innerDarkPts += 1;
                    if (px.b >= 145 && px.g >= 135) cs.cyanPts += 1;
                    if (px.r >= 135 && (int(px.r) - int(px.g)) >= 55 && (int(px.r) - int(px.b)) >= 65) {
                        cs.innerCrimPts += 1;
                    }
                }
            }
            cs.innerContrast = maxLum - minLum;

            // 16-point outer perimeter ring at radius 0.36 and 0.41; track 4-quadrant coverage
            // so a flat horizontal/vertical Seal along one tile edge cannot mimic a round pawn ring.
            static constexpr double PI2 = 6.283185307179586;
            int goldMask = 0, crimMask = 0;
            for (int ri = 0; ri < 2; ++ri) {
                const double rad = (ri == 0) ? 0.36 : 0.41;
                for (int k = 0; k < 16; ++k) {
                    const double ang = (PI2 * k) / 16.0;
                    const double u = c + 0.5 + rad * std::cos(ang);
                    const double v = r + 0.5 + rad * std::sin(ang);
                    const Pt2 pt = H.boardToScreen(u, v);
                    const RGB px = buf.sampleScreen(pt.x, pt.y);
                    const int quad = (k <= 1 || k == 15) ? 1 : (k <= 5) ? 2 : (k <= 9) ? 4 : 8;
                    const bool isGold = (px.r >= 145 && px.g >= 120 && (int(px.r) - int(px.b)) >= 32);
                    if (isGold) {
                        cs.ringGold += 1;
                        goldMask |= quad;
                    } else if (px.r >= 82 && (int(px.r) - int(px.g)) >= 24 && (int(px.r) - int(px.b)) >= 10) {
                        cs.ringCrim += 1;
                        crimMask |= quad;
                    }
                }
            }
            const int goldQuads = ((goldMask & 1) ? 1 : 0) + ((goldMask & 2) ? 1 : 0) +
                                  ((goldMask & 4) ? 1 : 0) + ((goldMask & 8) ? 1 : 0);
            const int crimQuads = ((crimMask & 1) ? 1 : 0) + ((crimMask & 2) ? 1 : 0) +
                                  ((crimMask & 4) ? 1 : 0) + ((crimMask & 8) ? 1 : 0);

            const bool isCandidate =
                (cs.innerDarkPts >= 2 && cs.innerContrast >= 75) ||
                (cs.cyanPts >= 4) ||
                (cs.innerCrimPts >= 5 && crimQuads >= 3);

            if (isCandidate) {
                const bool hasPawnBody = (cs.innerDarkPts >= 6 || cs.cyanPts >= 4);
                const int effGoldQuads = (r == 0 && !hasPawnBody) ? 0 : goldQuads;
                const int effCrimQuads = (r == fog::GRID_N - 1 && !hasPawnBody) ? 0 : crimQuads;
                const int effRingGold = (effGoldQuads >= 3) ? cs.ringGold : (effGoldQuads > 0 ? cs.ringGold / 4 : 0);
                const int effRingCrim = (effCrimQuads >= 3) ? cs.ringCrim : (effCrimQuads > 0 ? cs.ringCrim / 4 : 0);
                const int penCrimForP0 = (r == fog::GRID_N - 1) ? 0 : effRingCrim * 4;
                const int penGoldForP1 = (r == 0) ? 0 : effRingGold * 8;
                cs.p0Score = effRingGold * 10 + effGoldQuads * 12 + cs.cyanPts * 4 + cs.innerDarkPts * 2 + cs.innerContrast / 3 - penCrimForP0 +
                             ((std::abs(r - prevP0R) + std::abs(c - prevP0C) <= 2) ? 4 : 0);
                cs.p1Score = effRingCrim * 12 + effCrimQuads * 14 + cs.innerCrimPts * 6 + cs.innerDarkPts * 4 + cs.innerContrast / 2 - penGoldForP1 +
                             ((std::abs(r - prevP1R) + std::abs(c - prevP1C) <= 2) ? 4 : 0);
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

    // Sample all 10x11 horizontal & 11x10 vertical grooves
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

    for (int c = 0; c < 10; ++c) {
        SegColor vSeg[11]{};
        for (int r = 0; r < 11; ++r) {
            vSeg[r] = classifyEdgeSegment(buf, H, false, r, c);
        }
        groupLinearSegments(vSeg, 11, false, c, obs.seals, allowGiant0, allowGiant1);
    }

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

    obs.valid = obs.p0Found && obs.p1Found;
    const auto t1 = std::chrono::steady_clock::now();
    obs.visionMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return obs;
}

} // namespace fog_overlay
