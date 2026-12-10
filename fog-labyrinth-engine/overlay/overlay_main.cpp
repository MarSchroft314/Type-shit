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

enum BtnId {
    BTN_NONE = 0,
    BTN_CLOSE = 1,
    BTN_CALIBRATE = 2,
    BTN_POV_AUTO = 3,
    BTN_POV_USER = 4,
    BTN_POV_ENEMY = 5,
    BTN_PATH_P0 = 6,
    BTN_PATH_P1 = 7,
    BTN_TIME_1500 = 8,
    BTN_TIME_3500 = 9,
    BTN_TIME_5000 = 10,
    BTN_ANALYZE = 11,
    BTN_GRID = 12,
    BTN_PAUSE = 13,
    BTN_RESET = 14,
    BTN_EXIT = 15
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

// ---------- Dual-Window Interactive Overlay + Control Panel ----------
struct UiButton {
    Gdiplus::RectF rect;
    std::wstring text;
    int id = BTN_NONE;
    bool active = false;
    bool primary = false;
    bool danger = false;
};

struct OverlayApp {
    HWND overlayHwnd = nullptr;
    HWND panelHwnd = nullptr;
    static constexpr int PANEL_W = 380;
    static constexpr int PANEL_H = 700;
    int screenW = 1920;
    int screenH = 1080;
    std::string calibPath;

    Homography H;
    bool calibrated = false;
    bool calibrating = false;
    int calibStep = 0;
    Pt2 calibCorners[4]{};
    int cursorX = 0, cursorY = 0;

    bool paused = false;
    bool showDebugGrid = false;
    int povMode = 0; // 0 = Auto, 1 = Force Your POV (P0), 2 = Force Enemy POV (P1)
    int thinkMs = 3500;
    int p0PathIdx = 0;
    int p1PathIdx = 0;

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

    std::vector<UiButton> buttons;
    int hoverBtnId = BTN_NONE;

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
        if (calibrated && !paused) triggerSearch();
        refreshWindows();
    }

    void refreshWindows() {
        renderOverlay();
        if (panelHwnd) InvalidateRect(panelHwnd, nullptr, FALSE);
    }

    void setOverlayClickThrough(bool clickThrough) {
        if (!overlayHwnd) return;
        LONG_PTR ex = GetWindowLongPtrW(overlayHwnd, GWL_EXSTYLE);
        if (clickThrough) {
            ex |= WS_EX_TRANSPARENT;
        } else {
            ex &= ~WS_EX_TRANSPARENT;
        }
        SetWindowLongPtrW(overlayHwnd, GWL_EXSTYLE, ex);
        SetWindowPos(overlayHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void startCalibration() {
        engine.stop();
        calibrating = true;
        calibStep = 0;
        POINT pt{};
        GetCursorPos(&pt);
        cursorX = pt.x;
        cursorY = pt.y;
        setOverlayClickThrough(false);
        SetForegroundWindow(overlayHwnd);
        refreshWindows();
    }

    void cancelCalibration() {
        if (!calibrating) return;
        calibrating = false;
        setOverlayClickThrough(true);
        if (calibrated && !paused) triggerSearch();
        refreshWindows();
    }

    void finishCalibrationClick(int x, int y) {
        if (!calibrating) return;
        calibCorners[calibStep] = {static_cast<double>(x), static_cast<double>(y)};
        calibStep += 1;
        if (calibStep >= 4) {
            calibrating = false;
            calibrated = H.fit(calibCorners);
            setOverlayClickThrough(true);
            if (calibrated) {
                saveCalibration(calibPath, calibCorners,
                                fog::pathwayName(DUEL_PATHWAYS[p0PathIdx]),
                                fog::pathwayName(DUEL_PATHWAYS[p1PathIdx]));
                lastCommittedSig.clear();
                stableCount = 0;
                onScanTick();
                triggerSearch();
            }
        }
        refreshWindows();
    }

    void triggerSearch() {
        if (!calibrated || paused || calibrating) return;
        if (fog::winnerOf(curState) != -1) {
            engine.stop();
            return;
        }
        fog::GameState st = curState;
        bool isPonder = false;
        if (povMode == 1) {
            st.sideToMove = 0;
            isPonder = false;
        } else if (povMode == 2) {
            st.sideToMove = 1;
            isPonder = false;
        } else {
            isPonder = (st.sideToMove == 1);
        }

        const int stm = st.sideToMove;
        const uint64_t reqId = ++activeReqId;

        engine.startSearch(st, thinkMs, 3, 8, isPonder,
            [this, reqId, stm](const fog::SearchInfo& info, bool) {
                {
                    std::lock_guard<std::mutex> lk(infoMtx);
                    if (reqId != activeReqId) return;
                    latestInfo = info;
                    infoSideToMove = stm;
                    hasInfo = true;
                }
                if (panelHwnd) PostMessageW(panelHwnd, WM_SEARCH_UPDATE, 0, 0);
            },
            true);
    }

    void onScanTick() {
        if (!calibrated || calibrating || paused) return;

        int minX, minY, maxX, maxY;
        H.boundingBox(minX, minY, maxX, maxY, 12);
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
                triggerSearch();
                refreshWindows();
            }
        } else if (showDebugGrid) {
            stableObs = obs;
            refreshWindows();
        }
    }

    void handleCommand(int id) {
        switch (id) {
            case BTN_CLOSE:
            case BTN_EXIT:
                PostQuitMessage(0);
                break;
            case BTN_CALIBRATE:
                startCalibration();
                break;
            case BTN_POV_AUTO:
                povMode = 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_POV_USER:
                povMode = 1;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_POV_ENEMY:
                povMode = 2;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_PATH_P0:
                p0PathIdx = (p0PathIdx + 1) % DUEL_PATHWAYS.size();
                curState.pathway[0] = static_cast<uint8_t>(DUEL_PATHWAYS[p0PathIdx]);
                if (calibrated) saveCalibration(calibPath, calibCorners,
                    fog::pathwayName(DUEL_PATHWAYS[p0PathIdx]),
                    fog::pathwayName(DUEL_PATHWAYS[p1PathIdx]));
                triggerSearch();
                refreshWindows();
                break;
            case BTN_PATH_P1:
                p1PathIdx = (p1PathIdx + 1) % DUEL_PATHWAYS.size();
                curState.pathway[1] = static_cast<uint8_t>(DUEL_PATHWAYS[p1PathIdx]);
                if (calibrated) saveCalibration(calibPath, calibCorners,
                    fog::pathwayName(DUEL_PATHWAYS[p0PathIdx]),
                    fog::pathwayName(DUEL_PATHWAYS[p1PathIdx]));
                triggerSearch();
                refreshWindows();
                break;
            case BTN_TIME_1500:
                thinkMs = 1500;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_TIME_3500:
                thinkMs = 3500;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_TIME_5000:
                thinkMs = 5000;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_ANALYZE:
                triggerSearch();
                break;
            case BTN_GRID:
                showDebugGrid = !showDebugGrid;
                refreshWindows();
                break;
            case BTN_PAUSE:
                paused = !paused;
                if (paused) engine.stop();
                else triggerSearch();
                refreshWindows();
                break;
            case BTN_RESET:
                resetMatch();
                break;
        }
    }

    // ---------- Board Overlay Rendering ----------
    void drawArrowOnBoard(Gdiplus::Graphics& g, double u1, double v1, double u2, double v2,
                          Gdiplus::Color col, float width) {
        Pt2 p1 = H.boardToScreen(u1, v1);
        Pt2 p2 = H.boardToScreen(u2, v2);
        Gdiplus::Pen pen(col, width);
        pen.SetStartCap(Gdiplus::LineCapRound);
        Gdiplus::AdjustableArrowCap cap(5.5f, 5.5f, true);
        pen.SetCustomEndCap(&cap);
        g.DrawLine(&pen, float(p1.x), float(p1.y), float(p2.x), float(p2.y));

        Gdiplus::Pen ringPen(col, 3.0f);
        g.DrawEllipse(&ringPen, float(p2.x - 14), float(p2.y - 14), 28.0f, 28.0f);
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
        for (int i = 0; i < 4; ++i) pts[i] = Gdiplus::PointF(float(ptsD[i].x), float(ptsD[i].y));
        Gdiplus::SolidBrush br(fillCol);
        Gdiplus::Pen pen(strokeCol, 2.8f);
        g.FillPolygon(&br, pts, 4);
        g.DrawPolygon(&pen, pts, 4);
    }

    void renderOverlay() {
        if (!overlayHwnd) return;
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
                Gdiplus::SolidBrush dim(Gdiplus::Color(95, 8, 8, 16));
                g.FillRectangle(&dim, 0, 0, screenW, screenH);

                // Crosshair at cursor
                Gdiplus::Pen crossPen(Gdiplus::Color(220, 34, 211, 238), 1.5f);
                g.DrawLine(&crossPen, cursorX - 24, cursorY, cursorX + 24, cursorY);
                g.DrawLine(&crossPen, cursorX, cursorY - 24, cursorX, cursorY + 24);
                g.DrawEllipse(&crossPen, float(cursorX - 6), float(cursorY - 6), 12.0f, 12.0f);

                static const wchar_t* PROMPTS[4] = {
                    L"STEP 1/4: Click TOP-LEFT outer corner of the GOLD row tiles",
                    L"STEP 2/4: Click TOP-RIGHT outer corner of the GOLD row tiles",
                    L"STEP 3/4: Click BOTTOM-RIGHT outer corner of the CRIMSON row tiles",
                    L"STEP 4/4: Click BOTTOM-LEFT outer corner of the CRIMSON row tiles"
                };

                const float bx = std::max(20.0f, (screenW - 680.0f) * 0.5f);
                Gdiplus::SolidBrush boxBr(Gdiplus::Color(235, 16, 16, 28));
                Gdiplus::Pen boxPen(Gdiplus::Color(255, 234, 179, 8), 2.5f);
                g.FillRectangle(&boxBr, bx, 20.0f, 680.0f, 66.0f);
                g.DrawRectangle(&boxPen, bx, 20.0f, 680.0f, 66.0f);

                Gdiplus::Font font(L"Segoe UI", 16, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font sub(L"Segoe UI", 12, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush txtBr(Gdiplus::Color(255, 254, 240, 138));
                Gdiplus::SolidBrush subBr(Gdiplus::Color(255, 180, 185, 205));
                g.DrawString(PROMPTS[calibStep], -1, &font, Gdiplus::PointF(bx + 18.0f, 29.0f), &txtBr);
                g.DrawString(L"Click right on the outer edge of the corner tile (inside the dark rim) · Right-Click or Esc to cancel",
                             -1, &sub, Gdiplus::PointF(bx + 18.0f, 56.0f), &subBr);

                Gdiplus::Pen linePen(Gdiplus::Color(220, 16, 185, 129), 2.0f);
                for (int i = 0; i < calibStep; ++i) {
                    if (i > 0) {
                        g.DrawLine(&linePen, float(calibCorners[i - 1].x), float(calibCorners[i - 1].y),
                                   float(calibCorners[i].x), float(calibCorners[i].y));
                    }
                    Gdiplus::SolidBrush dot(Gdiplus::Color(255, 16, 185, 129));
                    g.FillEllipse(&dot, float(calibCorners[i].x - 6), float(calibCorners[i].y - 6), 12.0f, 12.0f);
                }
                if (calibStep > 0) {
                    g.DrawLine(&linePen, float(calibCorners[calibStep - 1].x), float(calibCorners[calibStep - 1].y),
                               float(cursorX), float(cursorY));
                }
            } else if (calibrated && !paused) {
                // Subtle corner markers so user sees board lock
                Gdiplus::SolidBrush cBr(Gdiplus::Color(180, 34, 211, 238));
                for (int i = 0; i < 4; ++i) {
                    g.FillEllipse(&cBr, float(calibCorners[i].x - 3), float(calibCorners[i].y - 3), 6.0f, 6.0f);
                }

                if (showDebugGrid) {
                    Gdiplus::Pen gridPen(Gdiplus::Color(115, 34, 211, 238), 1.0f);
                    for (int i = 0; i <= 11; ++i) {
                        Pt2 a = H.boardToScreen(0, i), b = H.boardToScreen(11, i);
                        g.DrawLine(&gridPen, float(a.x), float(a.y), float(b.x), float(b.y));
                        Pt2 c = H.boardToScreen(i, 0), d = H.boardToScreen(i, 11);
                        g.DrawLine(&gridPen, float(c.x), float(c.y), float(d.x), float(d.y));
                    }
                    Pt2 p0 = H.boardToScreen(curState.pC[0] + 0.5, curState.pR[0] + 0.5);
                    Pt2 p1 = H.boardToScreen(curState.pC[1] + 0.5, curState.pR[1] + 0.5);
                    Gdiplus::Pen gPen(Gdiplus::Color(255, 250, 204, 21), 2.5f);
                    Gdiplus::Pen rPen(Gdiplus::Color(255, 251, 113, 133), 2.5f);
                    g.DrawEllipse(&gPen, float(p0.x - 14), float(p0.y - 14), 28.0f, 28.0f);
                    g.DrawEllipse(&rPen, float(p1.x - 14), float(p1.y - 14), 28.0f, 28.0f);
                }

                fog::SearchInfo infoCopy;
                int stmCopy = 0;
                bool okInfo = false;
                {
                    std::lock_guard<std::mutex> lk(infoMtx);
                    infoCopy = latestInfo;
                    stmCopy = infoSideToMove;
                    okInfo = hasInfo;
                }

                if (okInfo && !infoCopy.lines.empty()) {
                    const auto& top = infoCopy.lines[0];
                    const fog::MoveKind mk = fog::moveKind(top.move);
                    const int a = fog::moveA(top.move);
                    const int b = fog::moveB(top.move);
                    const Gdiplus::Color col = (stmCopy == 0)
                        ? Gdiplus::Color(240, 34, 211, 238)
                        : Gdiplus::Color(240, 251, 113, 133);

                    if (mk == fog::MoveKind::STEP || mk == fog::MoveKind::PWR_DOOR || mk == fog::MoveKind::PWR_TYRANT) {
                        drawArrowOnBoard(g, curState.pC[stmCopy] + 0.5, curState.pR[stmCopy] + 0.5,
                                         b + 0.5, a + 0.5, col, 5.0f);
                    } else if (mk == fog::MoveKind::SEAL_H || mk == fog::MoveKind::PWR_SPECTATOR_H) {
                        drawWarpedRect(g, b + 0.05, a + 0.90, b + 1.95, a + 1.10,
                                       Gdiplus::Color(115, 34, 211, 238), col);
                    } else if (mk == fog::MoveKind::SEAL_V || mk == fog::MoveKind::PWR_SPECTATOR_V) {
                        drawWarpedRect(g, b + 0.90, a + 0.05, b + 1.10, a + 1.95,
                                       Gdiplus::Color(115, 34, 211, 238), col);
                    } else if (mk == fog::MoveKind::PWR_GIANT_H) {
                        drawWarpedRect(g, b + 0.05, a + 0.90, b + 3.95, a + 1.10,
                                       Gdiplus::Color(115, 245, 158, 11), Gdiplus::Color(255, 250, 204, 21));
                    } else if (mk == fog::MoveKind::PWR_GIANT_V) {
                        drawWarpedRect(g, b + 0.90, a + 0.05, b + 1.10, a + 3.95,
                                       Gdiplus::Color(115, 245, 158, 11), Gdiplus::Color(255, 250, 204, 21));
                    } else if (mk == fog::MoveKind::PWR_MOTHER) {
                        if (b > 0) drawWarpedRect(g, 0.05, a + 0.92, b - 0.05, a + 1.08,
                                                  Gdiplus::Color(125, 16, 185, 129), Gdiplus::Color(255, 16, 185, 129));
                        if (b < 10) drawWarpedRect(g, b + 1.05, a + 0.92, 10.95, a + 1.08,
                                                   Gdiplus::Color(125, 16, 185, 129), Gdiplus::Color(255, 16, 185, 129));
                    }
                }
            }
        }

        POINT ptDst{0, 0};
        SIZE sz{screenW, screenH};
        POINT ptSrc{0, 0};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(overlayHwnd, hScreen, &ptDst, &sz, hMem, &ptSrc, 0, &bf, ULW_ALPHA);

        SelectObject(hMem, old);
        DeleteObject(hBmp);
        DeleteDC(hMem);
        ReleaseDC(nullptr, hScreen);
    }

    // ---------- Clickable Control Panel Rendering ----------
    void renderPanel(HDC hdc) {
        HDC hMem = CreateCompatibleDC(hdc);
        HBITMAP hBmp = CreateCompatibleBitmap(hdc, PANEL_W, PANEL_H);
        HGDIOBJ old = SelectObject(hMem, hBmp);

        {
            Gdiplus::Graphics g(hMem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

            buttons.clear();
            auto addBtn = [&](float x, float y, float w, float h, const std::wstring& txt,
                              int id, bool active = false, bool primary = false, bool danger = false) {
                UiButton b{Gdiplus::RectF(x, y, w, h), txt, id, active, primary, danger};
                buttons.push_back(b);

                const bool hov = (hoverBtnId == id);
                Gdiplus::Color bg(255, 30, 30, 46);
                Gdiplus::Color border(255, 58, 58, 86);
                Gdiplus::Color fg(255, 232, 234, 244);

                if (primary) {
                    bg = hov ? Gdiplus::Color(255, 250, 204, 21) : Gdiplus::Color(255, 234, 179, 8);
                    border = Gdiplus::Color(255, 253, 224, 71);
                    fg = Gdiplus::Color(255, 16, 16, 24);
                } else if (active) {
                    bg = Gdiplus::Color(255, 24, 68, 86);
                    border = Gdiplus::Color(255, 34, 211, 238);
                    fg = Gdiplus::Color(255, 165, 243, 252);
                } else if (danger) {
                    bg = hov ? Gdiplus::Color(255, 159, 18, 57) : Gdiplus::Color(255, 120, 20, 48);
                    border = Gdiplus::Color(255, 225, 29, 72);
                    fg = Gdiplus::Color(255, 254, 205, 211);
                } else if (hov) {
                    bg = Gdiplus::Color(255, 44, 44, 68);
                    border = Gdiplus::Color(255, 100, 104, 148);
                }

                Gdiplus::SolidBrush br(bg);
                Gdiplus::Pen pen(border, 1.2f);
                g.FillRectangle(&br, b.rect);
                g.DrawRectangle(&pen, b.rect);

                Gdiplus::Font f(L"Segoe UI", 11.5f, (primary || active) ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::StringFormat sf;
                sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                Gdiplus::SolidBrush tBr(fg);
                g.DrawString(txt.c_str(), -1, &f, b.rect, &sf, &tBr);
            };

            // Background + border
            Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, 16, 16, 26));
            Gdiplus::Pen framePen(Gdiplus::Color(255, 56, 56, 84), 1.5f);
            g.FillRectangle(&bgBr, 0, 0, PANEL_W, PANEL_H);
            g.DrawRectangle(&framePen, 0.5f, 0.5f, PANEL_W - 1.0f, PANEL_H - 1.0f);

            // Draggable Header
            Gdiplus::SolidBrush hdrBr(Gdiplus::Color(255, 24, 24, 38));
            g.FillRectangle(&hdrBr, 1, 1, PANEL_W - 2, 34);
            Gdiplus::Font fHdr(L"Segoe UI", 12.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fSub(L"Segoe UI", 10.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush cGold(Gdiplus::Color(255, 250, 204, 21));
            Gdiplus::SolidBrush cWhite(Gdiplus::Color(255, 238, 240, 248));
            Gdiplus::SolidBrush cMuted(Gdiplus::Color(255, 148, 152, 178));
            Gdiplus::SolidBrush cCyan(Gdiplus::Color(255, 103, 232, 249));
            Gdiplus::SolidBrush cCrim(Gdiplus::Color(255, 251, 113, 133));

            g.DrawString(L"FOG LABYRINTH ENGINE", -1, &fHdr, Gdiplus::PointF(12, 9), &cGold);
            g.DrawString(L"(Drag here)", -1, &fSub, Gdiplus::PointF(184, 11), &cMuted);
            addBtn(PANEL_W - 34, 6, 26, 22, L"✕", BTN_CLOSE, false, false, true);

            // Calibrate Button
            addBtn(14, 42, PANEL_W - 28, 30,
                   calibrated ? L"✓ Board Calibrated — Recalibrate (F9)" : L"⚠ Click to Calibrate 4 Corners (F9)",
                   BTN_CALIBRATE, calibrated, !calibrated, false);

            // POV Toggle Row
            addBtn(14, 78, 112, 26, L"POV: Auto", BTN_POV_AUTO, povMode == 0);
            addBtn(134, 78, 112, 26, L"Your POV", BTN_POV_USER, povMode == 1);
            addBtn(254, 78, 112, 26, L"Enemy POV", BTN_POV_ENEMY, povMode == 2);

            // Live Mini-Board Header
            std::wostringstream mbHdr;
            if (!calibrated) mbHdr << L"MINI-BOARD: Waiting for 4-corner calibration";
            else if (paused) mbHdr << L"MINI-BOARD: PAUSED";
            else {
                const bool flip = (povMode == 2);
                mbHdr << (flip ? L"ENEMY POV (180°)" : L"YOUR POV")
                      << L" · Vision " << std::round((lastCaptureMs + stableObs.visionMs) * 10.0) / 10.0 << L"ms";
            }
            g.DrawString(mbHdr.str().c_str(), -1, &fSub, Gdiplus::PointF(14, 110), &cMuted);

            // Live Detected 11x11 Mini-Board (242x242 centered at x=69, y=128)
            const float bx = 69.0f, by = 128.0f, cellSz = 22.0f, bw = cellSz * 11.0f;
            Gdiplus::SolidBrush mbBg(Gdiplus::Color(255, 22, 20, 32));
            Gdiplus::Pen mbBorder(Gdiplus::Color(255, 52, 50, 78), 1.5f);
            g.FillRectangle(&mbBg, bx - 4, by - 4, bw + 8, bw + 8);
            g.DrawRectangle(&mbBorder, bx - 4, by - 4, bw + 8, bw + 8);

            const bool enemyFlip = (povMode == 2);
            for (int r = 0; r < 11; ++r) {
                for (int c = 0; c < 11; ++c) {
                    const int vr = enemyFlip ? (10 - r) : r;
                    const int vc = enemyFlip ? (10 - c) : c;
                    Gdiplus::Color tileCol(255, 36, 33, 52);
                    if (r == 0) tileCol = Gdiplus::Color(255, 72, 62, 34);
                    else if (r == 10) tileCol = Gdiplus::Color(255, 76, 36, 50);
                    Gdiplus::SolidBrush tBr(tileCol);
                    g.FillRectangle(&tBr, bx + vc * cellSz + 1.5f, by + vr * cellSz + 1.5f, cellSz - 3.0f, cellSz - 3.0f);
                }
            }

            // Draw Mother Vine on Mini-Board
            if (curState.vines[0].active) {
                const int vr = enemyFlip ? (9 - curState.vines[0].r) : curState.vines[0].r;
                const int vGap = enemyFlip ? (10 - curState.vines[0].gap) : curState.vines[0].gap;
                Gdiplus::SolidBrush vBr(Gdiplus::Color(255, 16, 185, 129));
                for (int vc = 0; vc < 11; ++vc) {
                    if (vc == vGap) continue;
                    g.FillRectangle(&vBr, bx + vc * cellSz + 2.0f, by + (vr + 1) * cellSz - 1.5f, cellSz - 4.0f, 3.0f);
                }
            }

            // Draw Placed Seals on Mini-Board
            for (int i = 0; i < curState.sealCount; ++i) {
                const auto& se = curState.sealList[i];
                if (!se.active()) continue;
                Gdiplus::SolidBrush sBr(se.owner() == 0 ? Gdiplus::Color(255, 234, 179, 8) : Gdiplus::Color(255, 225, 29, 72));
                const auto sh = se.getShape();
                if (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::GIANT_H) {
                    const int span = (sh == fog::SealShape::GIANT_H) ? 4 : 2;
                    const int vr = enemyFlip ? (9 - se.r) : se.r;
                    const int vc = enemyFlip ? (11 - se.c - span) : se.c;
                    g.FillRectangle(&sBr, bx + vc * cellSz + 1.0f, by + (vr + 1) * cellSz - 2.0f, span * cellSz - 2.0f, 4.0f);
                } else if (sh == fog::SealShape::SEAL_V || sh == fog::SealShape::GIANT_V) {
                    const int span = (sh == fog::SealShape::GIANT_V) ? 4 : 2;
                    const int vr = enemyFlip ? (11 - se.r - span) : se.r;
                    const int vc = enemyFlip ? (9 - se.c) : se.c;
                    g.FillRectangle(&sBr, bx + (vc + 1) * cellSz - 2.0f, by + vr * cellSz + 1.0f, 4.0f, span * cellSz - 2.0f);
                }
            }

            // Draw Pawns on Mini-Board
            auto drawPawn = [&](int r, int c, Gdiplus::Color fill, Gdiplus::Color rim) {
                const int vr = enemyFlip ? (10 - r) : r;
                const int vc = enemyFlip ? (10 - c) : c;
                const float cx = bx + (vc + 0.5f) * cellSz;
                const float cy = by + (vr + 0.5f) * cellSz;
                Gdiplus::SolidBrush br(fill);
                Gdiplus::Pen pen(rim, 2.0f);
                g.FillEllipse(&br, cx - 7.0f, cy - 7.0f, 14.0f, 14.0f);
                g.DrawEllipse(&pen, cx - 7.0f, cy - 7.0f, 14.0f, 14.0f);
            };
            drawPawn(curState.pR[1], curState.pC[1], Gdiplus::Color(255, 190, 18, 60), Gdiplus::Color(255, 253, 164, 175));
            drawPawn(curState.pR[0], curState.pC[0], Gdiplus::Color(255, 202, 138, 4), Gdiplus::Color(255, 254, 240, 138));

            // Draw #1 Best Move inside Mini-Board
            fog::SearchInfo infoCopy;
            int stmCopy = 0;
            bool okInfo = false;
            {
                std::lock_guard<std::mutex> lk(infoMtx);
                infoCopy = latestInfo;
                stmCopy = infoSideToMove;
                okInfo = hasInfo;
            }

            if (calibrated && okInfo && !infoCopy.lines.empty()) {
                const auto& top = infoCopy.lines[0];
                const fog::MoveKind mk = fog::moveKind(top.move);
                const int a = fog::moveA(top.move);
                const int b = fog::moveB(top.move);
                const Gdiplus::Color mCol = (stmCopy == 0)
                    ? Gdiplus::Color(255, 34, 211, 238)
                    : Gdiplus::Color(255, 251, 113, 133);
                if (mk == fog::MoveKind::STEP || mk == fog::MoveKind::PWR_DOOR || mk == fog::MoveKind::PWR_TYRANT) {
                    const int r1 = enemyFlip ? (10 - curState.pR[stmCopy]) : curState.pR[stmCopy];
                    const int c1 = enemyFlip ? (10 - curState.pC[stmCopy]) : curState.pC[stmCopy];
                    const int r2 = enemyFlip ? (10 - a) : a;
                    const int c2 = enemyFlip ? (10 - b) : b;
                    Gdiplus::Pen ap(mCol, 3.0f);
                    Gdiplus::AdjustableArrowCap cap(4.0f, 4.0f, true);
                    ap.SetCustomEndCap(&cap);
                    g.DrawLine(&ap, bx + (c1 + 0.5f) * cellSz, by + (r1 + 0.5f) * cellSz,
                               bx + (c2 + 0.5f) * cellSz, by + (r2 + 0.5f) * cellSz);
                } else if (mk == fog::MoveKind::SEAL_H || mk == fog::MoveKind::PWR_GIANT_H) {
                    const int span = (mk == fog::MoveKind::PWR_GIANT_H) ? 4 : 2;
                    const int vr = enemyFlip ? (9 - a) : a;
                    const int vc = enemyFlip ? (11 - b - span) : b;
                    Gdiplus::SolidBrush sb(mCol);
                    g.FillRectangle(&sb, bx + vc * cellSz + 1.0f, by + (vr + 1) * cellSz - 2.0f, span * cellSz - 2.0f, 4.0f);
                } else if (mk == fog::MoveKind::SEAL_V || mk == fog::MoveKind::PWR_GIANT_V) {
                    const int span = (mk == fog::MoveKind::PWR_GIANT_V) ? 4 : 2;
                    const int vr = enemyFlip ? (11 - a - span) : a;
                    const int vc = enemyFlip ? (9 - b) : b;
                    Gdiplus::SolidBrush sb(mCol);
                    g.FillRectangle(&sb, bx + (vc + 1) * cellSz - 2.0f, by + vr * cellSz + 1.0f, 4.0f, span * cellSz - 2.0f);
                }
            }

            // Horizontal Eval Bar (y=382..394)
            double evalNorm = 0.0; // >0 = Gold ahead
            std::wstring evalText = L"+0.00";
            if (okInfo && !infoCopy.lines.empty()) {
                const auto& top = infoCopy.lines[0];
                const int p0Score = (stmCopy == 0) ? top.score : -top.score;
                const int p0Win = (stmCopy == 0) ? top.winInMoves : -top.winInMoves;
                const double povScore = enemyFlip ? -p0Score : p0Score;
                evalNorm = top.isWinScore ? ((enemyFlip ? -p0Win : p0Win) > 0 ? 1.0 : -1.0)
                                          : std::tanh((povScore / 100.0) / 3.5);
                if (top.isWinScore) {
                    const int w = enemyFlip ? -p0Win : p0Win;
                    evalText = (w > 0 ? L"Win in " : L"Loss in ") + std::to_wstring(std::abs(w));
                } else {
                    wchar_t buf[24];
                    std::swprintf(buf, 24, L"%+.2f", povScore / 100.0);
                    evalText = buf;
                }
            }
            const float barX = 14.0f, barY = 382.0f, barW = PANEL_W - 28.0f, barH = 12.0f;
            const float pct = std::clamp(0.5f + 0.46f * static_cast<float>(evalNorm), 0.04f, 0.96f);
            Gdiplus::SolidBrush leftBr(enemyFlip ? Gdiplus::Color(255, 225, 29, 72) : Gdiplus::Color(255, 234, 179, 8));
            Gdiplus::SolidBrush rightBr(enemyFlip ? Gdiplus::Color(255, 234, 179, 8) : Gdiplus::Color(255, 225, 29, 72));
            g.FillRectangle(&leftBr, barX, barY, barW * pct, barH);
            g.FillRectangle(&rightBr, barX + barW * pct, barY, barW * (1.0f - pct), barH);
            Gdiplus::Pen midPen(Gdiplus::Color(220, 255, 255, 255), 1.5f);
            g.DrawLine(&midPen, barX + barW * 0.5f, barY - 1, barX + barW * 0.5f, barY + barH + 1);

            // #1 Best Move Callout Box (y=402..468)
            Gdiplus::SolidBrush bestBox(Gdiplus::Color(255, 26, 26, 40));
            Gdiplus::Pen bestPen(stmCopy == 1 ? Gdiplus::Color(255, 225, 29, 72) : Gdiplus::Color(255, 234, 179, 8), 1.5f);
            g.FillRectangle(&bestBox, 14.0f, 402.0f, PANEL_W - 28.0f, 66.0f);
            g.DrawRectangle(&bestPen, 14.0f, 402.0f, PANEL_W - 28.0f, 66.0f);

            Gdiplus::Font fTag(L"Segoe UI", 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fBest(L"Segoe UI", 20.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            const std::wstring tagStr = (stmCopy == 1)
                ? L"#1 ENEMY BEST MOVE (THREAT)"
                : L"#1 BEST MOVE (YOUR TURN)";
            g.DrawString(tagStr.c_str(), -1, &fTag, Gdiplus::PointF(24, 408), stmCopy == 1 ? &cCrim : &cGold);

            std::wstring bestLabel = L"Waiting for board...";
            if (calibrated && okInfo && !infoCopy.lines.empty()) {
                bestLabel = utf8ToWide(infoCopy.lines[0].moveLabel) + L"   (" + evalText + L")";
            }
            g.DrawString(bestLabel.c_str(), -1, &fBest, Gdiplus::PointF(24, 424), stmCopy == 1 ? &cCrim : &cCyan);

            const int d0 = fog::bfsDist(curState, 0);
            const int d1 = fog::bfsDist(curState, 1);
            std::wostringstream distStr;
            distStr << L"You: " << d0 << L" to go   |   Rival: " << d1 << L" to go";
            if (okInfo) {
                distStr << L"   |   d" << infoCopy.depth << L" (" << (infoCopy.nps / 1000) << L"k nps)";
            }
            g.DrawString(distStr.str().c_str(), -1, &fSub, Gdiplus::PointF(24, 450), &cMuted);

            // Top 3 Candidate Lines (y=474..566)
            Gdiplus::Font fPv(L"Segoe UI", 11.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            for (int i = 0; i < 3; ++i) {
                const float ry = 474.0f + i * 30.0f;
                Gdiplus::SolidBrush rBg(Gdiplus::Color(255, 22, 22, 34));
                Gdiplus::Pen rPen(Gdiplus::Color(255, 44, 44, 66), 1.0f);
                g.FillRectangle(&rBg, 14.0f, ry, PANEL_W - 28.0f, 26.0f);
                g.DrawRectangle(&rPen, 14.0f, ry, PANEL_W - 28.0f, 26.0f);

                if (okInfo && i < static_cast<int>(infoCopy.lines.size())) {
                    const auto& l = infoCopy.lines[i];
                    const int lp0 = (stmCopy == 0) ? l.score : -l.score;
                    const double lev = (enemyFlip ? -lp0 : lp0) / 100.0;
                    wchar_t evBuf[24];
                    std::swprintf(evBuf, 24, L"%+.2f", lev);
                    std::wostringstream pvTxt;
                    pvTxt << L"#" << (i + 1) << L" [" << evBuf << L"] ";
                    for (size_t k = 0; k < l.pvLabels.size() && k < 3; ++k) {
                        if (k) pvTxt << L" → ";
                        pvTxt << utf8ToWide(l.pvLabels[k]);
                    }
                    g.DrawString(pvTxt.str().c_str(), -1, &fPv, Gdiplus::PointF(22, ry + 5), i == 0 ? &cWhite : &cMuted);
                } else {
                    g.DrawString(L"—", -1, &fPv, Gdiplus::PointF(22, ry + 5), &cMuted);
                }
            }

            // Pathway Cyclers (y=570..598)
            addBtn(14, 570, 172, 26, L"You: " + utf8ToWide(fog::pathwayName(DUEL_PATHWAYS[p0PathIdx])) + L" ▸", BTN_PATH_P0);
            addBtn(194, 570, 172, 26, L"Rival: " + utf8ToWide(fog::pathwayName(DUEL_PATHWAYS[p1PathIdx])) + L" ▸", BTN_PATH_P1);

            // Think-Time Presets (y=602..628)
            g.DrawString(L"Think:", -1, &fSub, Gdiplus::PointF(16, 608), &cMuted);
            addBtn(62, 602, 96, 25, L"1.5s Fast", BTN_TIME_1500, thinkMs == 1500);
            addBtn(164, 602, 100, 25, L"3.5s Deep", BTN_TIME_3500, thinkMs == 3500);
            addBtn(270, 602, 96, 25, L"5.0s Max", BTN_TIME_5000, thinkMs == 5000);

            // Bottom Action Row (y=636..668)
            addBtn(14, 636, 76, 30, L"Analyze", BTN_ANALYZE);
            addBtn(95, 636, 62, 30, L"Grid", BTN_GRID, showDebugGrid);
            addBtn(162, 636, 68, 30, paused ? L"Resume" : L"Pause", BTN_PAUSE, paused);
            addBtn(235, 636, 64, 30, L"Reset", BTN_RESET);
            addBtn(304, 636, 62, 30, L"Exit", BTN_EXIT, false, false, true);

            // Footer
            g.DrawString(L"Hotkeys: F9 Calibrate · F8 Pause · F6 Analyze · F4 Grid · F10 Exit",
                         -1, &fSub, Gdiplus::PointF(14, 675), &cMuted);
        }

        BitBlt(hdc, 0, 0, PANEL_W, PANEL_H, hMem, 0, 0, SRCCOPY);
        SelectObject(hMem, old);
        DeleteObject(hBmp);
        DeleteDC(hMem);
    }
};

static OverlayApp* g_app = nullptr;

LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_app) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_HOTKEY:
            switch (wp) {
                case HK_CALIBRATE: g_app->startCalibration(); break;
                case HK_PAUSE: g_app->handleCommand(BTN_PAUSE); break;
                case HK_PATHWAY_P0: g_app->handleCommand(BTN_PATH_P0); break;
                case HK_PATHWAY_P1: g_app->handleCommand(BTN_PATH_P1); break;
                case HK_ANALYZE_P0:
                    g_app->povMode = 1;
                    g_app->triggerSearch();
                    g_app->refreshWindows();
                    break;
                case HK_ANALYZE_THREAT:
                    g_app->povMode = 2;
                    g_app->triggerSearch();
                    g_app->refreshWindows();
                    break;
                case HK_RESET: g_app->resetMatch(); break;
                case HK_DEBUG_GRID: g_app->handleCommand(BTN_GRID); break;
                case HK_EXIT: PostQuitMessage(0); break;
            }
            return 0;

        case WM_MOUSEMOVE:
            if (g_app->calibrating) {
                g_app->cursorX = static_cast<int>(static_cast<short>(LOWORD(lp)));
                g_app->cursorY = static_cast<int>(static_cast<short>(HIWORD(lp)));
                g_app->renderOverlay();
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (g_app->calibrating) {
                const int x = static_cast<int>(static_cast<short>(LOWORD(lp)));
                const int y = static_cast<int>(static_cast<short>(HIWORD(lp)));
                g_app->finishCalibrationClick(x, y);
            }
            return 0;

        case WM_RBUTTONDOWN:
            if (g_app->calibrating) g_app->cancelCalibration();
            return 0;

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE && g_app->calibrating) g_app->cancelCalibration();
            return 0;

        case WM_TIMER:
            if (wp == TIMER_SCAN_ID) g_app->onScanTick();
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK PanelWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_app) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            g_app->renderPanel(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SEARCH_UPDATE:
            g_app->refreshWindows();
            return 0;

        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            const float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            int hit = BTN_NONE;
            for (const auto& b : g_app->buttons) {
                if (b.rect.Contains(x, y)) { hit = b.id; break; }
            }
            if (hit != g_app->hoverBtnId) {
                g_app->hoverBtnId = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            const float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            for (const auto& b : g_app->buttons) {
                if (b.rect.Contains(x, y)) {
                    g_app->handleCommand(b.id);
                    return 0;
                }
            }
            // Click anywhere on header bar (y < 36) to drag window
            if (y < 36.0f) {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }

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

    const HINSTANCE hInst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wcOv{};
    wcOv.cbSize = sizeof(wcOv);
    wcOv.lpfnWndProc = OverlayWndProc;
    wcOv.hInstance = hInst;
    wcOv.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_CROSS));
    wcOv.lpszClassName = L"FogLabyrinthOverlayWnd";
    RegisterClassExW(&wcOv);

    WNDCLASSEXW wcPanel{};
    wcPanel.cbSize = sizeof(wcPanel);
    wcPanel.lpfnWndProc = PanelWndProc;
    wcPanel.hInstance = hInst;
    wcPanel.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wcPanel.lpszClassName = L"FogLabyrinthPanelWnd";
    RegisterClassExW(&wcPanel);

    app.overlayHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wcOv.lpszClassName, L"Fog Labyrinth Board Overlay",
        WS_POPUP, 0, 0, app.screenW, app.screenH,
        nullptr, nullptr, hInst, nullptr
    );
    if (!app.overlayHwnd) return 1;
    SetWindowDisplayAffinity(app.overlayHwnd, WDA_EXCLUDEFROMCAPTURE);
    ShowWindow(app.overlayHwnd, SW_SHOWNA);

    app.panelHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        wcPanel.lpszClassName, L"Fog Labyrinth Control Panel",
        WS_POPUP | WS_VISIBLE,
        24, 40, OverlayApp::PANEL_W, OverlayApp::PANEL_H,
        nullptr, nullptr, hInst, nullptr
    );
    if (!app.panelHwnd) return 1;

    RegisterHotKey(app.overlayHwnd, HK_CALIBRATE, MOD_NOREPEAT, VK_F9);
    RegisterHotKey(app.overlayHwnd, HK_PAUSE, MOD_NOREPEAT, VK_F8);
    RegisterHotKey(app.overlayHwnd, HK_PATHWAY_P0, MOD_NOREPEAT, VK_F7);
    RegisterHotKey(app.overlayHwnd, HK_PATHWAY_P1, MOD_SHIFT | MOD_NOREPEAT, VK_F7);
    RegisterHotKey(app.overlayHwnd, HK_ANALYZE_P0, MOD_NOREPEAT, VK_F6);
    RegisterHotKey(app.overlayHwnd, HK_ANALYZE_THREAT, MOD_SHIFT | MOD_NOREPEAT, VK_F6);
    RegisterHotKey(app.overlayHwnd, HK_RESET, MOD_NOREPEAT, VK_F5);
    RegisterHotKey(app.overlayHwnd, HK_DEBUG_GRID, MOD_NOREPEAT, VK_F4);
    RegisterHotKey(app.overlayHwnd, HK_EXIT, MOD_NOREPEAT, VK_F10);

    SetTimer(app.overlayHwnd, TIMER_SCAN_ID, 150, nullptr);
    app.refreshWindows();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(app.overlayHwnd, TIMER_SCAN_ID);
    for (int id = HK_CALIBRATE; id <= HK_EXIT; ++id) UnregisterHotKey(app.overlayHwnd, id);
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

    HWND console = GetConsoleWindow();
    if (console) FreeConsole();
    return fog_overlay::runInteractiveOverlay();
}
