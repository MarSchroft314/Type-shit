#include "homography.hpp"
#include "vision.hpp"
#include "../engine/board.hpp"
#include "../engine/eval.hpp"
#include "../engine/search.hpp"
#include "../engine/tt.hpp"
#include "../engine/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace fog_overlay {

constexpr UINT WM_SEARCH_UPDATE = WM_APP + 1;
constexpr UINT_PTR TIMER_SCAN_ID = 1001;
constexpr UINT_PTR TIMER_ANIM_ID = 1002;

enum HotkeyId {
    HK_CALIBRATE = 1,
    HK_PAUSE = 2,
    HK_PATHWAY_P0 = 3,
    HK_PATHWAY_P1 = 4,
    HK_ANALYZE_P0 = 5,
    HK_ANALYZE_THREAT = 6,
    HK_RESET = 7,
    HK_DEBUG_GRID = 8,
    HK_EXIT = 9
};

static const std::array<fog::Pathway, 12> DUEL_PATHWAYS = {
    fog::Pathway::DOOR,
    fog::Pathway::TYRANT,
    fog::Pathway::ERROR,
    fog::Pathway::SUN,
    fog::Pathway::GIANT,
    fog::Pathway::EMPEROR,
    fog::Pathway::SPECTATOR,
    fog::Pathway::DEATH,
    fog::Pathway::JUSTICIAR,
    fog::Pathway::CHAINED,
    fog::Pathway::MOON,
    fog::Pathway::MOTHER
};

inline std::string getExeDir() {
    char buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string full(buf, len);
    size_t slash = full.find_last_of("\\/");
    return (slash == std::string::npos) ? "." : full.substr(0, slash);
}

inline std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int sz = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(sz > 0 ? sz - 1 : 0, L'\0');
    if (sz > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), sz);
    return w;
}

inline std::string observationSignature(const BoardObservation& obs) {
    std::ostringstream os;
    os << obs.p0R << "," << obs.p0C << "|" << obs.p1R << "," << obs.p1C << "|"
       << (obs.vineActive ? 1 : 0) << ":" << obs.vineRow << ":" << obs.vineGap << "|";
    std::vector<std::string> items;
    items.reserve(obs.seals.size());
    for (const auto& s : obs.seals) {
        items.push_back(std::to_string(int(s.shape)) + ":" + std::to_string(s.r) + ":" +
                        std::to_string(s.c) + ":" + std::to_string(s.owner));
    }
    std::sort(items.begin(), items.end());
    for (const auto& it : items) os << it << ";";
    return os.str();
}

inline fog::GameState buildStateFromObservation(const BoardObservation& obs,
                                                const fog::GameState& prev,
                                                fog::Pathway p0Path,
                                                fog::Pathway p1Path) {
    fog::GameState st;
    st.pR[0] = static_cast<uint8_t>(obs.p0R);
    st.pC[0] = static_cast<uint8_t>(obs.p0C);
    st.pR[1] = static_cast<uint8_t>(obs.p1R);
    st.pC[1] = static_cast<uint8_t>(obs.p1C);
    st.pathway[0] = static_cast<uint8_t>(p0Path);
    st.pathway[1] = static_cast<uint8_t>(p1Path);
    st.powerUsed[0] = prev.powerUsed[0];
    st.powerUsed[1] = prev.powerUsed[1];
    st.rules = prev.rules;

    int twoTileCount[2] = {0, 0};
    for (const auto& ds : obs.seals) {
        if (st.sealCount >= fog::MAX_SEALS_LIST) break;
        fog::SealEntry se{};
        se.shape = static_cast<uint8_t>(ds.shape);
        se.r = static_cast<uint8_t>(ds.r);
        se.c = static_cast<uint8_t>(ds.c);
        se.setActive(true);
        se.setOwner(ds.owner);
        st.sealList[st.sealCount++] = se;
        if (se.isTwoTile()) {
            twoTileCount[ds.owner & 1] += 1;
        } else {
            // Giant wall seen -> mark owner's Giant power used if matching pathway
            if (st.pathway[ds.owner & 1] == static_cast<uint8_t>(fog::Pathway::GIANT)) {
                st.powerUsed[ds.owner & 1] = 1;
            }
        }
    }

    st.seals[0] = static_cast<uint8_t>(std::clamp(fog::INITIAL_SEALS - twoTileCount[0], 0, 20));
    st.seals[1] = static_cast<uint8_t>(std::clamp(fog::INITIAL_SEALS - twoTileCount[1], 0, 20));

    if (obs.vineActive) {
        st.vines[0] = {1, static_cast<uint8_t>(obs.vineRow), static_cast<uint8_t>(obs.vineGap), 3};
    }

    // Infer side to move
    if (obs.goldStepHintsDetected) {
        st.sideToMove = 0;
    } else {
        const bool p1Moved = (obs.p1R != prev.pR[1] || obs.p1C != prev.pC[1]);
        const bool p0Moved = (obs.p0R != prev.pR[0] || obs.p0C != prev.pC[0]);
        if (p1Moved && !p0Moved) {
            st.sideToMove = 0;
        } else if (p0Moved && !p1Moved) {
            st.sideToMove = 1;
        } else {
            // Count newly added seals by owner
            int prevSeals[2] = {0, 0};
            for (int i = 0; i < prev.sealCount; ++i) {
                if (prev.sealList[i].active()) prevSeals[prev.sealList[i].owner()] += 1;
            }
            int curSeals[2] = {0, 0};
            for (int i = 0; i < st.sealCount; ++i) {
                if (st.sealList[i].active()) curSeals[st.sealList[i].owner()] += 1;
            }
            if (curSeals[1] > prevSeals[1]) st.sideToMove = 0;
            else if (curSeals[0] > prevSeals[0]) st.sideToMove = 1;
            else st.sideToMove = prev.sideToMove;
        }
    }
    st.plyCount = prev.plyCount + 1;
    fog::rebuildEdges(st);
    return st;
}

// ---------- CLI Self-Tests ----------
inline int runHomographyTest() {
    Pt2 src[4] = {{49.0, 340.0}, {410.0, 340.0}, {429.0, 628.0}, {31.0, 628.0}};
    Homography H;
    if (!H.fit(src)) {
        std::cerr << "[FAIL] Homography fit failed\n";
        return 1;
    }
    static constexpr double U[4] = {0.0, 11.0, 11.0, 0.0};
    static constexpr double V[4] = {0.0, 0.0, 11.0, 11.0};
    double maxErr = 0.0;
    for (int i = 0; i < 4; ++i) {
        Pt2 p = H.boardToScreen(U[i], V[i]);
        double err = std::hypot(p.x - src[i].x, p.y - src[i].y);
        maxErr = std::max(maxErr, err);
    }
    std::cout << "{\"type\":\"homography_test\",\"maxErrorPx\":" << maxErr << "}\n";
    if (maxErr > 1e-4) {
        std::cerr << "[FAIL] Homography round-trip error too large: " << maxErr << "\n";
        return 1;
    }
    std::cerr << "[PASS] Homography round-trip error < 1e-4 px (" << maxErr << ")\n";
    return 0;
}

inline int runImageTest(const std::string& imgPath, const std::string& cornersStr) {
    GdiplusGuard gdip;
    if (!gdip.ok) {
        std::cerr << "Failed to initialize GDI+\n";
        return 1;
    }
    Pt2 corners[4]{};
    {
        std::stringstream ss(cornersStr);
        char comma = 0;
        for (int i = 0; i < 4; ++i) {
            if (!(ss >> corners[i].x)) return 1;
            if (ss.peek() == ',') ss >> comma;
            if (!(ss >> corners[i].y)) return 1;
            if (ss.peek() == ',') ss >> comma;
        }
    }
    Homography H;
    if (!H.fit(corners)) {
        std::cerr << "Invalid corners\n";
        return 1;
    }
    PixelBuffer buf;
    if (!loadImageFile(utf8ToWide(imgPath), buf)) {
        std::cerr << "Failed to load image: " << imgPath << "\n";
        return 1;
    }

    fog::GameState initSt;
    fog::rebuildEdges(initSt);
    BoardObservation obs = analyzeBoard(buf, H, 10, 5, 0, 5);
    fog::GameState st = buildStateFromObservation(obs, initSt, fog::Pathway::DOOR, fog::Pathway::DOOR);
    st.sideToMove = 0;
    fog::rebuildEdges(st);

    const int d0 = fog::bfsDist(st, 0);
    const int d1 = fog::bfsDist(st, 1);

    fog::SearchEngine engine;
    fog::SearchInfo res;
    engine.startSearch(st, 1500, 3, 8, false, [&](const fog::SearchInfo& info, bool isFinal) {
        if (isFinal) res = info;
    }, false);

    std::cout << "{"
              << "\"type\":\"image_test\""
              << ",\"visionMs\":" << obs.visionMs
              << ",\"p0Found\":" << (obs.p0Found ? "true" : "false")
              << ",\"p1Found\":" << (obs.p1Found ? "true" : "false")
              << ",\"p0\":[" << obs.p0R << "," << obs.p0C << "]"
              << ",\"p1\":[" << obs.p1R << "," << obs.p1C << "]"
              << ",\"goldStepHints\":" << (obs.goldStepHintsDetected ? "true" : "false")
              << ",\"sealCount\":" << obs.seals.size()
              << ",\"seals\":[";
    for (size_t i = 0; i < obs.seals.size(); ++i) {
        if (i) std::cout << ",";
        std::cout << "{\"shape\":\"" << fog::shapeName(obs.seals[i].shape)
                  << "\",\"r\":" << obs.seals[i].r
                  << ",\"c\":" << obs.seals[i].c
                  << ",\"owner\":" << obs.seals[i].owner << "}";
    }
    std::cout << "],\"dist\":[" << d0 << "," << d1 << "]"
              << ",\"depth\":" << res.depth
              << ",\"nps\":" << res.nps
              << ",\"bestMove\":\"" << (!res.lines.empty() ? res.lines[0].moveLabel : "none") << "\""
              << "}\n";
    return (obs.valid && d0 < 255 && d1 < 255 && !res.lines.empty()) ? 0 : 1;
}

// ---------- Live Interactive Win32 Overlay App ----------
struct OverlayApp {
    HWND hwnd = nullptr;
    int screenW = 1920;
    int screenH = 1080;
    std::string calibPath;

    Homography H;
    bool calibrated = false;
    bool calibrating = false;
    int calibStep = 0;
    Pt2 calibCorners[4]{};

    bool paused = false;
    bool showDebugGrid = false;
    int p0PathIdx = 0; // DOOR
    int p1PathIdx = 0; // DOOR

    fog::GameState curState{};
    BoardObservation lastObs{};
    BoardObservation stableObs{};
    int stableCount = 0;
    std::string lastCommittedSig;
    double lastCaptureMs = 0.0;

    fog::SearchEngine engine;
    std::mutex infoMtx;
    fog::SearchInfo latestInfo{};
    int infoSideToMove = 0;
    bool hasInfo = false;
    uint64_t activeReqId = 0;

    void init() {
        calibPath = getExeDir() + "\\calibration.json";
        std::string p0Str = "DOOR", p1Str = "DOOR";
        if (loadCalibration(calibPath, calibCorners, p0Str, p1Str)) {
            calibrated = H.fit(calibCorners);
            auto findIdx = [](const std::string& s) -> int {
                fog::Pathway pw = fog::parsePathway(s);
                for (size_t i = 0; i < DUEL_PATHWAYS.size(); ++i) {
                    if (DUEL_PATHWAYS[i] == pw) return static_cast<int>(i);
                }
                return 0;
            };
            p0PathIdx = findIdx(p0Str);
            p1PathIdx = findIdx(p1Str);
        }
        resetMatch();
    }

    void resetMatch() {
        engine.stop();
        engine.clearTT();
        curState = fog::GameState{};
        curState.pathway[0] = static_cast<uint8_t>(DUEL_PATHWAYS[p0PathIdx]);
        curState.pathway[1] = static_cast<uint8_t>(DUEL_PATHWAYS[p1PathIdx]);
        fog::rebuildEdges(curState);
        stableCount = 0;
        lastCommittedSig.clear();
        {
            std::lock_guard<std::mutex> lk(infoMtx);
            latestInfo = fog::SearchInfo{};
            hasInfo = false;
        }
        if (calibrated && !paused) triggerSearch(false);
        render();
    }

    void setClickThrough(bool clickThrough) {
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (clickThrough) {
            ex |= WS_EX_TRANSPARENT;
        } else {
            ex &= ~WS_EX_TRANSPARENT;
        }
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void startCalibration() {
        engine.stop();
        calibrating = true;
        calibStep = 0;
        setClickThrough(false);
        SetForegroundWindow(hwnd);
        render();
    }

    void finishCalibrationClick(int x, int y) {
        if (!calibrating) return;
        calibCorners[calibStep] = {static_cast<double>(x), static_cast<double>(y)};
        calibStep += 1;
        if (calibStep >= 4) {
            calibrating = false;
            calibrated = H.fit(calibCorners);
            setClickThrough(true);
            if (calibrated) {
                saveCalibration(calibPath, calibCorners,
                                fog::pathwayName(DUEL_PATHWAYS[p0PathIdx]),
                                fog::pathwayName(DUEL_PATHWAYS[p1PathIdx]));
                resetMatch();
            }
        }
        render();
    }

    void triggerSearch(bool forceThreat) {
        if (!calibrated || paused) return;
        if (fog::winnerOf(curState) != -1) {
            engine.stop();
            return;
        }
        fog::GameState st = curState;
        if (forceThreat) st.sideToMove = 1;
        const bool isPonder = (!forceThreat && st.sideToMove == 1);
        const uint64_t reqId = ++activeReqId;

        const int stm = st.sideToMove;
        engine.startSearch(st, 3500, 3, 8, isPonder,
            [this, reqId, stm](const fog::SearchInfo& info, bool) {
                {
                    std::lock_guard<std::mutex> lk(infoMtx);
                    if (reqId != activeReqId) return;
                    latestInfo = info;
                    infoSideToMove = stm;
                    hasInfo = true;
                }
                PostMessageW(hwnd, WM_SEARCH_UPDATE, 0, 0);
            },
            true);
    }

    void onScanTick() {
        if (!calibrated || calibrating || paused) return;

        int minX, minY, maxX, maxY;
        H.boundingBox(minX, minY, maxX, maxY, 10);
        minX = std::clamp(minX, 0, screenW - 1);
        minY = std::clamp(minY, 0, screenH - 1);
        maxX = std::clamp(maxX, minX + 10, screenW);
        maxY = std::clamp(maxY, minY + 10, screenH);

        const auto t0 = std::chrono::steady_clock::now();
        PixelBuffer buf;
        if (!captureRegion(minX, minY, maxX, maxY, buf)) return;
        const auto t1 = std::chrono::steady_clock::now();
        lastCaptureMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        BoardObservation obs = analyzeBoard(buf, H, curState.pR[0], curState.pC[0], curState.pR[1], curState.pC[1]);
        if (!obs.valid) return;

        const std::string sig = observationSignature(obs);
        if (sig == observationSignature(lastObs)) {
            ++stableCount;
        } else {
            lastObs = obs;
            stableCount = 1;
        }

        if (stableCount >= 2 && sig != lastCommittedSig) {
            fog::GameState nextSt = buildStateFromObservation(
                obs, curState, DUEL_PATHWAYS[p0PathIdx], DUEL_PATHWAYS[p1PathIdx]);
            if (fog::bfsDist(nextSt, 0) < 255 && fog::bfsDist(nextSt, 1) < 255) {
                curState = nextSt;
                stableObs = obs;
                lastCommittedSig = sig;
                if (curState.sideToMove == 0) {
                    triggerSearch(false);
                } else {
                    triggerSearch(false); // ponders on enemy turn
                }
                render();
            }
        } else if (showDebugGrid) {
            stableObs = obs;
            render();
        }
    }

    void drawArrowOnBoard(Gdiplus::Graphics& g, double u1, double v1, double u2, double v2,
                          Gdiplus::Color col, float width) {
        Pt2 p1 = H.boardToScreen(u1, v1);
        Pt2 p2 = H.boardToScreen(u2, v2);
        Gdiplus::Pen pen(col, width);
        pen.SetStartCap(Gdiplus::LineCapRound);
        Gdiplus::AdjustableArrowCap cap(5.0f, 5.0f, true);
        pen.SetCustomEndCap(&cap);
        g.DrawLine(&pen, static_cast<float>(p1.x), static_cast<float>(p1.y),
                   static_cast<float>(p2.x), static_cast<float>(p2.y));

        Gdiplus::Pen ringPen(col, 3.0f);
        g.DrawEllipse(&ringPen, static_cast<float>(p2.x - 14), static_cast<float>(p2.y - 14), 28.0f, 28.0f);
    }

    void drawWarpedRect(Gdiplus::Graphics& g, double u0, double v0, double u1, double v1,
                        Gdiplus::Color fillCol, Gdiplus::Color strokeCol) {
        Pt2 ptsD[4] = {
            H.boardToScreen(u0, v0),
            H.boardToScreen(u1, v0),
            H.boardToScreen(u1, v1),
            H.boardToScreen(u0, v1)
        };
        Gdiplus::PointF pts[4];
        for (int i = 0; i < 4; ++i) {
            pts[i] = Gdiplus::PointF(static_cast<float>(ptsD[i].x), static_cast<float>(ptsD[i].y));
        }
        Gdiplus::SolidBrush br(fillCol);
        Gdiplus::Pen pen(strokeCol, 2.5f);
        g.FillPolygon(&br, pts, 4);
        g.DrawPolygon(&pen, pts, 4);
    }

    void render() {
        if (!hwnd) return;
        HDC hScreen = GetDC(nullptr);
        HDC hMem = CreateCompatibleDC(hScreen);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = screenW;
        bmi.bmiHeader.biHeight = -screenH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP hBmp = CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(hMem, hBmp);

        {
            Gdiplus::Graphics g(hMem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));

            if (calibrating) {
                Gdiplus::SolidBrush dim(Gdiplus::Color(115, 10, 10, 18));
                g.FillRectangle(&dim, 0, 0, screenW, screenH);

                static const wchar_t* PROMPTS[4] = {
                    L"CALIBRATE (1/4): Click TOP-LEFT outer corner of the 11x11 board",
                    L"CALIBRATE (2/4): Click TOP-RIGHT outer corner of the 11x11 board",
                    L"CALIBRATE (3/4): Click BOTTOM-RIGHT outer corner of the 11x11 board",
                    L"CALIBRATE (4/4): Click BOTTOM-LEFT outer corner of the 11x11 board"
                };
                Gdiplus::SolidBrush boxBr(Gdiplus::Color(225, 18, 18, 30));
                Gdiplus::Pen boxPen(Gdiplus::Color(255, 234, 179, 8), 2.0f);
                g.FillRectangle(&boxBr, 24.0f, 24.0f, 620.0f, 58.0f);
                g.DrawRectangle(&boxPen, 24.0f, 24.0f, 620.0f, 58.0f);

                Gdiplus::Font font(L"Segoe UI", 14, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush txtBr(Gdiplus::Color(255, 254, 240, 138));
                g.DrawString(PROMPTS[calibStep], -1, &font, Gdiplus::PointF(38.0f, 42.0f), &txtBr);

                for (int i = 0; i < calibStep; ++i) {
                    Gdiplus::SolidBrush dot(Gdiplus::Color(255, 34, 211, 238));
                    g.FillEllipse(&dot, static_cast<float>(calibCorners[i].x - 6),
                                  static_cast<float>(calibCorners[i].y - 6), 12.0f, 12.0f);
                }
            } else {
                // Draw warped grid debug if toggled
                if (calibrated && showDebugGrid && !paused) {
                    Gdiplus::Pen gridPen(Gdiplus::Color(110, 34, 211, 238), 1.0f);
                    for (int i = 0; i <= 11; ++i) {
                        Pt2 a = H.boardToScreen(0, i), b = H.boardToScreen(11, i);
                        g.DrawLine(&gridPen, float(a.x), float(a.y), float(b.x), float(b.y));
                        Pt2 c = H.boardToScreen(i, 0), d = H.boardToScreen(i, 11);
                        g.DrawLine(&gridPen, float(c.x), float(c.y), float(d.x), float(d.y));
                    }
                    Pt2 p0 = H.boardToScreen(curState.pC[0] + 0.5, curState.pR[0] + 0.5);
                    Pt2 p1 = H.boardToScreen(curState.pC[1] + 0.5, curState.pR[1] + 0.5);
                    Gdiplus::Pen gPen(Gdiplus::Color(255, 234, 179, 8), 2.5f);
                    Gdiplus::Pen rPen(Gdiplus::Color(255, 225, 29, 72), 2.5f);
                    g.DrawEllipse(&gPen, float(p0.x - 16), float(p0.y - 16), 32.0f, 32.0f);
                    g.DrawEllipse(&rPen, float(p1.x - 16), float(p1.y - 16), 32.0f, 32.0f);
                }

                // Draw #1 Best Move on the tilted board
                fog::SearchInfo infoCopy;
                int stmCopy = 0;
                bool okInfo = false;
                {
                    std::lock_guard<std::mutex> lk(infoMtx);
                    infoCopy = latestInfo;
                    stmCopy = infoSideToMove;
                    okInfo = hasInfo;
                }

                if (calibrated && !paused && okInfo && !infoCopy.lines.empty()) {
                    const auto& top = infoCopy.lines[0];
                    const fog::MoveKind mk = fog::moveKind(top.move);
                    const int a = fog::moveA(top.move);
                    const int b = fog::moveB(top.move);
                    const int stm = stmCopy;
                    const Gdiplus::Color col = (stm == 0)
                        ? Gdiplus::Color(235, 34, 211, 238)
                        : Gdiplus::Color(235, 251, 113, 133);

                    if (mk == fog::MoveKind::STEP || mk == fog::MoveKind::PWR_DOOR || mk == fog::MoveKind::PWR_TYRANT) {
                        drawArrowOnBoard(g, curState.pC[stm] + 0.5, curState.pR[stm] + 0.5,
                                         b + 0.5, a + 0.5, col, 5.0f);
                    } else if (mk == fog::MoveKind::SEAL_H || mk == fog::MoveKind::PWR_SPECTATOR_H) {
                        drawWarpedRect(g, b + 0.05, a + 0.92, b + 1.95, a + 1.08,
                                       Gdiplus::Color(110, 34, 211, 238), col);
                    } else if (mk == fog::MoveKind::SEAL_V || mk == fog::MoveKind::PWR_SPECTATOR_V) {
                        drawWarpedRect(g, b + 0.92, a + 0.05, b + 1.08, a + 1.95,
                                       Gdiplus::Color(110, 34, 211, 238), col);
                    } else if (mk == fog::MoveKind::PWR_GIANT_H) {
                        drawWarpedRect(g, b + 0.05, a + 0.92, b + 3.95, a + 1.08,
                                       Gdiplus::Color(110, 245, 158, 11), Gdiplus::Color(255, 250, 204, 21));
                    } else if (mk == fog::MoveKind::PWR_GIANT_V) {
                        drawWarpedRect(g, b + 0.92, a + 0.05, b + 1.08, a + 3.95,
                                       Gdiplus::Color(110, 245, 158, 11), Gdiplus::Color(255, 250, 204, 21));
                    } else if (mk == fog::MoveKind::PWR_MOTHER) {
                        if (b > 0) drawWarpedRect(g, 0.05, a + 0.93, b - 0.05, a + 1.07,
                                                  Gdiplus::Color(120, 16, 185, 129), Gdiplus::Color(255, 16, 185, 129));
                        if (b < 10) drawWarpedRect(g, b + 1.05, a + 0.93, 10.95, a + 1.07,
                                                   Gdiplus::Color(120, 16, 185, 129), Gdiplus::Color(255, 16, 185, 129));
                    }
                }

                // Compact top-left HUD Card
                const float hx = 18.0f, hy = 18.0f, hw = 340.0f, hh = 212.0f;
                Gdiplus::SolidBrush cardBr(Gdiplus::Color(215, 14, 14, 24));
                Gdiplus::Pen cardPen(Gdiplus::Color(210, 62, 60, 92), 1.5f);
                g.FillRectangle(&cardBr, hx, hy, hw, hh);
                g.DrawRectangle(&cardPen, hx, hy, hw, hh);

                Gdiplus::Font fTitle(L"Segoe UI", 12, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font fBig(L"Segoe UI", 18, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font fBody(L"Segoe UI", 12, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::Font fSmall(L"Segoe UI", 10.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

                Gdiplus::SolidBrush cGold(Gdiplus::Color(255, 250, 204, 21));
                Gdiplus::SolidBrush cCyan(Gdiplus::Color(255, 103, 232, 249));
                Gdiplus::SolidBrush cWhite(Gdiplus::Color(255, 238, 238, 246));
                Gdiplus::SolidBrush cMuted(Gdiplus::Color(255, 155, 158, 182));

                g.DrawString(L"FOG LABYRINTH OVERLAY", -1, &fTitle, Gdiplus::PointF(hx + 12, hy + 10), &cGold);

                std::wostringstream status;
                if (!calibrated) status << L"NOT CALIBRATED — Press F9 to click 4 corners";
                else if (paused) status << L"PAUSED (Press F8 to resume)";
                else if (okInfo) {
                    status << (infoCopy.pondering ? L"PONDER " : L"THINK ")
                           << L"d" << infoCopy.depth
                           << L" · " << (infoCopy.nps / 1000) << L"k nps"
                           << L" · Vision " << std::round((lastCaptureMs + stableObs.visionMs) * 10.0) / 10.0 << L"ms";
                } else {
                    status << L"Watching board...";
                }
                g.DrawString(status.str().c_str(), -1, &fSmall, Gdiplus::PointF(hx + 12, hy + 28), &cMuted);

                if (calibrated && okInfo && !infoCopy.lines.empty()) {
                    const auto& top = infoCopy.lines[0];
                    std::wostringstream best;
                    best << utf8ToWide(top.moveLabel);
                    if (top.isWinScore) {
                        best << L"  (" << (top.winInMoves > 0 ? L"Win in " : L"Loss in ") << std::abs(top.winInMoves) << L")";
                    } else {
                        const double ev = ((stmCopy == 0 ? top.score : -top.score) / 100.0);
                        wchar_t bufEv[32];
                        std::swprintf(bufEv, 32, L"  (%+.2f)", ev);
                        best << bufEv;
                    }
                    g.DrawString(best.str().c_str(), -1, &fBig, Gdiplus::PointF(hx + 12, hy + 48), &cCyan);

                    for (size_t i = 0; i < infoCopy.lines.size() && i < 3; ++i) {
                        const auto& l = infoCopy.lines[i];
                        std::wostringstream lineTxt;
                        const double ev = ((stmCopy == 0 ? l.score : -l.score) / 100.0);
                        wchar_t bufEv[24];
                        std::swprintf(bufEv, 24, L"%+.2f", ev);
                        lineTxt << L"#" << (i + 1) << L" [" << bufEv << L"] " << utf8ToWide(l.moveLabel);
                        g.DrawString(lineTxt.str().c_str(), -1, &fBody,
                                     Gdiplus::PointF(hx + 12, hy + 78 + static_cast<float>(i) * 19.0f),
                                     i == 0 ? &cWhite : &cMuted);
                    }
                } else {
                    g.DrawString(L"Waiting for position...", -1, &fBody, Gdiplus::PointF(hx + 12, hy + 56), &cWhite);
                }

                const int d0 = fog::bfsDist(curState, 0);
                const int d1 = fog::bfsDist(curState, 1);
                std::wostringstream meta;
                meta << L"You (" << utf8ToWide(fog::pathwayName(DUEL_PATHWAYS[p0PathIdx])) << L"): " << d0
                     << L" to go   |   Rival (" << utf8ToWide(fog::pathwayName(DUEL_PATHWAYS[p1PathIdx])) << L"): " << d1 << L" to go";
                g.DrawString(meta.str().c_str(), -1, &fSmall, Gdiplus::PointF(hx + 12, hy + 144), &cWhite);

                g.DrawString(L"F9 Calibrate  |  F8 Pause  |  F6 Analyze  |  Shift+F6 Threat", -1,
                             &fSmall, Gdiplus::PointF(hx + 12, hy + 166), &cMuted);
                g.DrawString(L"F7/Shift+F7 Pathway  |  F5 Reset  |  F4 Grid  |  F10 Exit", -1,
                             &fSmall, Gdiplus::PointF(hx + 12, hy + 184), &cMuted);
            }
        }

        POINT ptDst{0, 0};
        SIZE sz{screenW, screenH};
        POINT ptSrc{0, 0};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd, hScreen, &ptDst, &sz, hMem, &ptSrc, 0, &bf, ULW_ALPHA);

        SelectObject(hMem, old);
        DeleteObject(hBmp);
        DeleteDC(hMem);
        ReleaseDC(nullptr, hScreen);
    }
};

static OverlayApp* g_app = nullptr;

LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_app) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_HOTKEY:
            switch (wp) {
                case HK_CALIBRATE:
                    g_app->startCalibration();
                    break;
                case HK_PAUSE:
                    g_app->paused = !g_app->paused;
                    if (g_app->paused) g_app->engine.stop();
                    else g_app->triggerSearch(false);
                    g_app->render();
                    break;
                case HK_PATHWAY_P0:
                    g_app->p0PathIdx = (g_app->p0PathIdx + 1) % DUEL_PATHWAYS.size();
                    g_app->curState.pathway[0] = static_cast<uint8_t>(DUEL_PATHWAYS[g_app->p0PathIdx]);
                    g_app->triggerSearch(false);
                    g_app->render();
                    break;
                case HK_PATHWAY_P1:
                    g_app->p1PathIdx = (g_app->p1PathIdx + 1) % DUEL_PATHWAYS.size();
                    g_app->curState.pathway[1] = static_cast<uint8_t>(DUEL_PATHWAYS[g_app->p1PathIdx]);
                    g_app->triggerSearch(false);
                    g_app->render();
                    break;
                case HK_ANALYZE_P0:
                    g_app->curState.sideToMove = 0;
                    g_app->triggerSearch(false);
                    break;
                case HK_ANALYZE_THREAT:
                    g_app->triggerSearch(true);
                    break;
                case HK_RESET:
                    g_app->resetMatch();
                    break;
                case HK_DEBUG_GRID:
                    g_app->showDebugGrid = !g_app->showDebugGrid;
                    g_app->render();
                    break;
                case HK_EXIT:
                    PostQuitMessage(0);
                    break;
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (g_app->calibrating) {
                const int x = static_cast<int>(static_cast<short>(LOWORD(lp)));
                const int y = static_cast<int>(static_cast<short>(HIWORD(lp)));
                g_app->finishCalibrationClick(x, y);
            }
            return 0;

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE && g_app->calibrating) {
                g_app->calibrating = false;
                g_app->setClickThrough(true);
                g_app->render();
            }
            return 0;

        case WM_TIMER:
            if (wp == TIMER_SCAN_ID) g_app->onScanTick();
            return 0;

        case WM_SEARCH_UPDATE:
            g_app->render();
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

inline int runInteractiveOverlay() {
    SetProcessDPIAware();
    GdiplusGuard gdip;
    if (!gdip.ok) return 1;

    OverlayApp app;
    g_app = &app;
    app.screenW = GetSystemMetrics(SM_CXSCREEN);
    app.screenH = GetSystemMetrics(SM_CYSCREEN);
    app.init();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_CROSS));
    wc.lpszClassName = L"FogLabyrinthOverlayWnd";
    RegisterClassExW(&wc);

    app.hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName,
        L"Fog Labyrinth Overlay",
        WS_POPUP,
        0, 0, app.screenW, app.screenH,
        nullptr, nullptr, wc.hInstance, nullptr
    );
    if (!app.hwnd) return 1;

    // Exclude overlay from BitBlt capture so it never self-detects its own cyan arrows
    SetWindowDisplayAffinity(app.hwnd, WDA_EXCLUDEFROMCAPTURE);

    ShowWindow(app.hwnd, SW_SHOWNA);

    RegisterHotKey(app.hwnd, HK_CALIBRATE, MOD_NOREPEAT, VK_F9);
    RegisterHotKey(app.hwnd, HK_PAUSE, MOD_NOREPEAT, VK_F8);
    RegisterHotKey(app.hwnd, HK_PATHWAY_P0, MOD_NOREPEAT, VK_F7);
    RegisterHotKey(app.hwnd, HK_PATHWAY_P1, MOD_SHIFT | MOD_NOREPEAT, VK_F7);
    RegisterHotKey(app.hwnd, HK_ANALYZE_P0, MOD_NOREPEAT, VK_F6);
    RegisterHotKey(app.hwnd, HK_ANALYZE_THREAT, MOD_SHIFT | MOD_NOREPEAT, VK_F6);
    RegisterHotKey(app.hwnd, HK_RESET, MOD_NOREPEAT, VK_F5);
    RegisterHotKey(app.hwnd, HK_DEBUG_GRID, MOD_NOREPEAT, VK_F4);
    RegisterHotKey(app.hwnd, HK_EXIT, MOD_NOREPEAT, VK_F10);

    SetTimer(app.hwnd, TIMER_SCAN_ID, 150, nullptr);
    app.render();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(app.hwnd, TIMER_SCAN_ID);
    for (int id = HK_CALIBRATE; id <= HK_EXIT; ++id) UnregisterHotKey(app.hwnd, id);
    app.engine.stop();
    g_app = nullptr;
    return 0;
}

} // namespace fog_overlay

int main(int argc, char** argv) {
    if (argc > 1) {
        std::string arg1 = argv[1];
        if (arg1 == "--test-homography") {
            return fog_overlay::runHomographyTest();
        }
        if (arg1 == "--test-image" && argc >= 4) {
            return fog_overlay::runImageTest(argv[2], argv[3]);
        }
        std::cerr << "Usage:\n"
                  << "  fog_overlay.exe\n"
                  << "  fog_overlay.exe --test-homography\n"
                  << "  fog_overlay.exe --test-image <path> <x0,y0,x1,y1,x2,y2,x3,y3>\n";
        return 1;
    }

    // Hide console if launched interactively without arguments
    HWND console = GetConsoleWindow();
    if (console) FreeConsole();
    return fog_overlay::runInteractiveOverlay();
}
