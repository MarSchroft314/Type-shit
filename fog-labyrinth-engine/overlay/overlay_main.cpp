#include "homography.hpp"
#include "vision.hpp"
#include "../engine/board.hpp"
#include "../engine/eval.hpp"
#include "../engine/search.hpp"
#include "../engine/tt.hpp"
#include "../engine/types.hpp"

#include <algorithm>
#include <array>
#include <chrono>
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
constexpr UINT_PTR TIMER_TRACK_ID = 1002;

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
    BTN_ADJUST = 3,
    BTN_GRID = 4,
    BTN_POV_AUTO = 5,
    BTN_POV_USER = 6,
    BTN_POV_ENEMY = 7,
    BTN_PATH_P0 = 8,
    BTN_PATH_P1 = 9,
    BTN_PWR_USED_0 = 10,
    BTN_PWR_USED_1 = 11,
    BTN_LAW_CYCLE = 12,
    BTN_TIME_INF = 13,
    BTN_TIME_3500 = 14,
    BTN_TIME_5000 = 15,
    BTN_TOGGLE_2ND = 16,
    BTN_ANALYZE = 17,
    BTN_PAUSE = 18,
    BTN_RESET = 19,
    BTN_EXIT = 20,
    BTN_AUTOSNAP = 21,
    BTN_RECORD_TOGGLE = 22,
    BTN_UNPIN_PAWNS = 23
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

struct DecoyKey {
    int r = 0, c = 0;
    bool horiz = true;
    bool operator==(const DecoyKey& o) const { return r == o.r && c == o.c && horiz == o.horiz; }
};

struct ManualSeal {
    int r = 0, c = 0;
    bool horiz = true;
    int owner = 0;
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

inline std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int sz = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(sz > 0 ? sz - 1 : 0, '\0');
    if (sz > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), sz, nullptr, nullptr);
    return s;
}

inline int getPngEncoderClsid(CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<uint8_t> buf(size);
    auto* pInfo = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, pInfo);
    for (UINT j = 0; j < num; ++j) {
        if (std::wcscmp(pInfo[j].MimeType, L"image/png") == 0) {
            *pClsid = pInfo[j].Clsid;
            return static_cast<int>(j);
        }
    }
    return -1;
}

// ---------- GDI+ Vector Helpers (Zero broken Unicode) ----------
inline void addRoundedRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float rad) {
    const float d = std::min({rad * 2.0f, r.Width, r.Height});
    if (d <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fillRoundRect(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float rad, Gdiplus::Color col) {
    Gdiplus::GraphicsPath p;
    addRoundedRect(p, r, rad);
    Gdiplus::SolidBrush br(col);
    g.FillPath(&br, &p);
}

inline void drawRoundRect(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float rad, Gdiplus::Color col, float w = 1.2f) {
    Gdiplus::GraphicsPath p;
    addRoundedRect(p, r, rad);
    Gdiplus::Pen pen(col, w);
    g.DrawPath(&pen, &p);
}

inline void drawTextClipped(Gdiplus::Graphics& g, const std::wstring& txt, const Gdiplus::Font& f,
                            const Gdiplus::RectF& r, const Gdiplus::Brush& br,
                            Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
                            Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter) {
    Gdiplus::StringFormat sf(Gdiplus::StringFormatFlagsNoWrap);
    sf.SetAlignment(hAlign);
    sf.SetLineAlignment(vAlign);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    g.DrawString(txt.c_str(), -1, &f, r, &sf, &br);
}

// ---------- Window Enumeration Helpers ----------
struct FindWindowUnderPtCtx {
    POINT pt{};
    HWND ignore1 = nullptr;
    HWND ignore2 = nullptr;
    HWND found = nullptr;
};

inline BOOL CALLBACK enumTopWindowForPt(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindWindowUnderPtCtx*>(lParam);
    if (hwnd == ctx->ignore1 || hwnd == ctx->ignore2) return TRUE;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return TRUE;
    if (rc.right - rc.left < 60 || rc.bottom - rc.top < 60) return TRUE;
    if (PtInRect(&rc, ctx->pt)) {
        // Ignore system desktop/worker windows if empty title and full screen
        wchar_t cls[64]{};
        GetClassNameW(hwnd, cls, 64);
        if (std::wcscmp(cls, L"Progman") == 0 || std::wcscmp(cls, L"WorkerW") == 0) return TRUE;
        ctx->found = hwnd;
        return FALSE; // stop at topmost matching window
    }
    return TRUE;
}

struct FindWindowByTitleCtx {
    std::string needle;
    HWND ignore1 = nullptr;
    HWND ignore2 = nullptr;
    HWND found = nullptr;
};

inline BOOL CALLBACK enumWindowByTitle(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindWindowByTitleCtx*>(lParam);
    if (hwnd == ctx->ignore1 || hwnd == ctx->ignore2) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t buf[256]{};
    GetWindowTextW(hwnd, buf, 256);
    std::string title = wideToUtf8(buf);
    if (!title.empty() && title.find(ctx->needle) != std::string::npos) {
        ctx->found = hwnd;
        return FALSE;
    }
    return TRUE;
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
                                                fog::Pathway p1Path,
                                                const std::vector<DecoyKey>& decoys,
                                                int manualLawOnRival = 0,
                                                bool forcePowerUsed0 = false,
                                                bool forcePowerUsed1 = false) {
    fog::GameState st;
    st.pR[0] = static_cast<uint8_t>(obs.p0R);
    st.pC[0] = static_cast<uint8_t>(obs.p0C);
    st.pR[1] = static_cast<uint8_t>(obs.p1R);
    st.pC[1] = static_cast<uint8_t>(obs.p1C);
    st.pathway[0] = static_cast<uint8_t>(p0Path);
    st.pathway[1] = static_cast<uint8_t>(p1Path);
    st.powerUsed[0] = (prev.powerUsed[0] || forcePowerUsed0) ? 1 : 0;
    st.powerUsed[1] = (prev.powerUsed[1] || forcePowerUsed1) ? 1 : 0;
    st.rules = prev.rules;

    if (manualLawOnRival > 0) {
        st.lawType[1] = static_cast<uint8_t>(manualLawOnRival);
        st.lawTurns[1] = 2;
    }

    auto isDecoyMarked = [&](fog::SealShape sh, int r, int c) -> bool {
        const bool horiz = (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::DECOY_H);
        for (const auto& d : decoys) {
            if (d.r == r && d.c == c && d.horiz == horiz) return true;
        }
        return false;
    };

    int twoTileCount[2] = {0, 0};
    auto pushSeal = [&](fog::SealShape sh, int r, int c, int owner) {
        if (st.sealCount >= fog::MAX_SEALS_LIST) return;
        const bool isH = (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::DECOY_H);
        const bool isV = (sh == fog::SealShape::SEAL_V || sh == fog::SealShape::DECOY_V);
        if (isH || isV) {
            for (int idx = 0; idx < st.sealCount; ++idx) {
                const auto& ex = st.sealList[idx];
                if (!ex.active() || !ex.isTwoTile()) continue;
                const auto esh = ex.getShape();
                const bool exH = (esh == fog::SealShape::SEAL_H || esh == fog::SealShape::DECOY_H);
                if (ex.r == r && ex.c == c) return; // blocks identical overlap & '+' crossing
                if (isH && exH && ex.r == r && std::abs(int(ex.c) - c) <= 1) return;
                if (isV && !exH && ex.c == c && std::abs(int(ex.r) - r) <= 1) return;
            }
        }
        if ((sh == fog::SealShape::SEAL_H || sh == fog::SealShape::SEAL_V) && isDecoyMarked(sh, r, c)) {
            sh = (sh == fog::SealShape::SEAL_H) ? fog::SealShape::DECOY_H : fog::SealShape::DECOY_V;
        }
        fog::SealEntry se{};
        se.shape = static_cast<uint8_t>(sh);
        se.r = static_cast<uint8_t>(r);
        se.c = static_cast<uint8_t>(c);
        se.setActive(true);
        se.setOwner(owner);
        st.sealList[st.sealCount++] = se;
        if (se.isTwoTile()) {
            twoTileCount[owner & 1] += 1;
        } else if (!se.isDecoy()) {
            if (st.pathway[owner & 1] == static_cast<uint8_t>(fog::Pathway::GIANT)) {
                st.powerUsed[owner & 1] = 1;
            }
        }
    };

    for (const auto& ds : obs.seals) {
        const int owner = ds.owner & 1;
        if ((ds.shape == fog::SealShape::GIANT_H || ds.shape == fog::SealShape::GIANT_V) &&
            st.pathway[owner] != static_cast<uint8_t>(fog::Pathway::GIANT)) {
            if (ds.shape == fog::SealShape::GIANT_H) {
                pushSeal(fog::SealShape::SEAL_H, ds.r, ds.c, owner);
                pushSeal(fog::SealShape::SEAL_H, ds.r, ds.c + 2, owner);
            } else {
                pushSeal(fog::SealShape::SEAL_V, ds.r, ds.c, owner);
                pushSeal(fog::SealShape::SEAL_V, ds.r + 2, ds.c, owner);
            }
        } else {
            pushSeal(ds.shape, ds.r, ds.c, owner);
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
    // Verify counter-clockwise click order (TL -> BL -> BR -> TR) auto-canonicalizes cleanly
    Pt2 ccw[4] = {src[0], src[3], src[2], src[1]};
    Homography Hccw;
    if (!Hccw.fit(ccw)) return 1;
    for (int i = 0; i < 4; ++i) {
        Pt2 p = Hccw.boardToScreen(U[i], V[i]);
        double err = std::hypot(p.x - src[i].x, p.y - src[i].y);
        maxErr = std::max(maxErr, err);
    }
    std::cout << "{\"type\":\"homography_test\",\"maxErrorPx\":" << maxErr << "}\n";
    if (maxErr > 1e-4) return 1;
    std::cerr << "[PASS] Homography + corner canonicalization round-trip error < 1e-4 px (" << maxErr << ")\n";
    return 0;
}

inline const char* boardHealthName(BoardHealth h) {
    switch (h) {
        case BoardHealth::COVERED: return "COVERED";
        case BoardHealth::MISALIGNED: return "MISALIGNED";
        default: return "OK";
    }
}

inline int runImageTest(const std::string& imgPath, const std::string& cornersStr) {
    GdiplusGuard gdip;
    if (!gdip.ok) return 1;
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
    if (!H.fit(corners)) return 1;
    PixelBuffer buf;
    if (!loadImageFile(utf8ToWide(imgPath), buf)) return 1;

    fog::GameState initSt;
    fog::rebuildEdges(initSt);
    BoardObservation obs = analyzeBoard(buf, H, 10, 5, 0, 5);
    fog::GameState st = buildStateFromObservation(obs, initSt, fog::Pathway::DOOR, fog::Pathway::DOOR, {});
    st.sideToMove = 0;
    fog::rebuildEdges(st);

    const int d0 = obs.valid ? fog::bfsDist(st, 0) : 255;
    const int d1 = obs.valid ? fog::bfsDist(st, 1) : 255;

    fog::SearchEngine engine;
    fog::SearchInfo res;
    if (obs.valid && d0 < 255 && d1 < 255) {
        engine.startSearch(st, 1500, 3, 8, false, [&](const fog::SearchInfo& info, bool isFinal) {
            if (isFinal) res = info;
        }, false);
    }

    std::cout << "{"
              << "\"type\":\"image_test\""
              << ",\"visionMs\":" << obs.visionMs
              << ",\"health\":\"" << boardHealthName(obs.health) << "\""
              << ",\"goldRowTiles\":" << obs.goldRowTiles
              << ",\"crimRowTiles\":" << obs.crimRowTiles
              << ",\"dragPreview\":" << (obs.dragPreviewDetected ? "true" : "false")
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

inline int runAutoSnapTest(const std::string& imgPath, const std::string& prevCoords = "") {
    GdiplusGuard gdip;
    if (!gdip.ok) return 1;
    PixelBuffer buf;
    if (!loadImageFile(utf8ToWide(imgPath), buf)) return 1;

    Pt2 snapped[4]{};
    const bool snappedOk = autoSnapBoardCorners(buf, 0, 0, buf.width - 1, buf.height - 1, snapped);
    if (!snappedOk) {
        std::cout << "{\"type\":\"autosnap_test\",\"snapped\":false}\n";
        return 1;
    }
    Homography H;
    if (!H.fit(snapped)) return 1;

    int prevP0R = 10, prevP0C = 5, prevP1R = 0, prevP1C = 5;
    bool hasPrev = false;
    if (!prevCoords.empty()) {
        std::stringstream ss(prevCoords);
        char c1 = 0, c2 = 0, c3 = 0;
        if (ss >> prevP0R >> c1 >> prevP0C >> c2 >> prevP1R >> c3 >> prevP1C) {
            hasPrev = true;
        }
    }

    fog::GameState initSt;
    fog::rebuildEdges(initSt);
    BoardObservation obs = analyzeBoard(buf, H, prevP0R, prevP0C, prevP1R, prevP1C, false, false, hasPrev);
    fog::GameState st = buildStateFromObservation(obs, initSt, fog::Pathway::DOOR, fog::Pathway::DOOR, {});
    st.sideToMove = 0;
    fog::rebuildEdges(st);

    const int d0 = obs.valid ? fog::bfsDist(st, 0) : 255;
    const int d1 = obs.valid ? fog::bfsDist(st, 1) : 255;

    fog::SearchEngine engine;
    fog::SearchInfo res;
    if (obs.valid && d0 < 255 && d1 < 255) {
        engine.startSearch(st, 1500, 3, 8, false, [&](const fog::SearchInfo& info, bool isFinal) {
            if (isFinal) res = info;
        }, false);
    }

    std::cout << "{"
              << "\"type\":\"autosnap_test\",\"snapped\":true"
              << ",\"snappedCorners\":[";
    for (int i = 0; i < 4; ++i) {
        if (i) std::cout << ",";
        std::cout << "[" << H.corners[i].x << "," << H.corners[i].y << "]";
    }
    std::cout << "]"
              << ",\"visionMs\":" << obs.visionMs
              << ",\"health\":\"" << boardHealthName(obs.health) << "\""
              << ",\"goldRowTiles\":" << obs.goldRowTiles
              << ",\"crimRowTiles\":" << obs.crimRowTiles
              << ",\"dragPreview\":" << (obs.dragPreviewDetected ? "true" : "false")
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
    const int topScore = !res.lines.empty() ? res.lines[0].score : 0;
    const int topWin = (!res.lines.empty() && res.lines[0].isWinScore) ? res.lines[0].winInMoves : 0;
    std::cout << "],\"dist\":[" << d0 << "," << d1 << "]"
              << ",\"depth\":" << res.depth
              << ",\"nps\":" << res.nps
              << ",\"score\":" << topScore
              << ",\"winIn\":" << topWin
              << ",\"bestMove\":\"" << (!res.lines.empty() ? res.lines[0].moveLabel : "none") << "\""
              << "}\n";
    return (obs.valid && d0 < 255 && d1 < 255 && !res.lines.empty()) ? 0 : 1;
}

// ---------- Dual-Window Interactive Overlay + Polished Control Panel ----------
struct UiButton {
    Gdiplus::RectF rect;
    std::wstring text;
    int id = BTN_NONE;
    bool active = false;
    bool primary = false;
    bool danger = false;
    bool isCloseBtn = false;
};

struct OverlayApp {
    HWND overlayHwnd = nullptr;
    HWND panelHwnd = nullptr;
    static constexpr int PANEL_W = 396;
    static constexpr int PANEL_H = 744;
    int screenW = 1920;
    int screenH = 1080;
    std::string calibPath;

    Homography H;
    bool calibrated = false;
    bool calibrating = false;
    int calibStep = 0;
    Pt2 calibCorners[4]{};
    int cursorX = 0, cursorY = 0;

    // Window-locked tracking
    HWND targetHwnd = nullptr;
    std::string targetTitle;
    Pt2 relCorners[4]{};
    bool hasRel = false;
    RECT lastTargetRect{};
    bool targetMinimized = false;

    // Corner nudging (Adjust mode)
    bool adjustingCorners = false;
    int dragCornerIdx = -1;

    // Options & overrides
    bool paused = false;
    bool showDebugGrid = false;
    bool showSecondArrow = true;
    bool recordOverlayVisible = false;
    BoardHealth boardHealth = BoardHealth::OK;
    int selectedPvIdx = 0;
    Gdiplus::RectF pvRowRects[3]{};
    int povMode = 1; // 0 = Auto, 1 = Your POV, 2 = Enemy POV
    int thinkMs = 0; // 0 = Live (Continuous), 3500, 5000
    int p0PathIdx = 0;
    int p1PathIdx = 0;
    bool manualPowerUsed[2] = {false, false};
    int manualLawOnRival = 0; // 0=NONE, 1=NO_SEALS, 2=NO_STEPS, 3=NO_POWERS
    std::vector<DecoyKey> decoySeals;

    fog::GameState curState{};
    BoardObservation lastObs{};
    BoardObservation stableObs{};
    int stableCount = 0;
    int misalignedTicks = 0;
    std::chrono::steady_clock::time_point lastAutoSnapTp{};
    std::chrono::steady_clock::time_point lastRefreshTp{};
    bool hasRefreshFlash = false;
    std::string lastCommittedSig;
    double lastCaptureMs = 0.0;

    bool refreshFlashActive() const {
        if (!hasRefreshFlash) return false;
        const double ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - lastRefreshTp).count();
        return ms < 1800.0;
    }

    fog::SearchEngine engine;
    std::mutex infoMtx;
    fog::SearchInfo latestInfo{};
    int infoSideToMove = 0;
    bool hasInfo = false;
    bool searchComplete = false;
    bool searchPondering = false;
    std::chrono::steady_clock::time_point searchStartTp{};
    uint64_t activeReqId = 0;

    std::vector<UiButton> buttons;
    int hoverBtnId = BTN_NONE;
    Gdiplus::RectF miniBoardRect{}; // stored during renderPanel for Mini-Board drag/right-click hit-testing

    // Mini-Board interactive pawn dragging, wall editing, & live override pinning
    int draggingPawn = -1; // -1=none, 0=You(Gold), 1=Rival(Crimson)
    int dragHoverR = -1, dragHoverC = -1;
    bool manualPawnPin[2] = {false, false};
    int pinnedR[2] = {10, 0};
    int pinnedC[2] = {5, 5};
    std::vector<ManualSeal> manualAddedSeals;
    std::vector<DecoyKey> manualRemovedSeals;
    bool hoverGrooveValid = false;
    int hoverGrooveR = 0, hoverGrooveC = 0;
    bool hoverGrooveHoriz = true;

    bool anyPawnPinned() const { return manualPawnPin[0] || manualPawnPin[1]; }
    bool anyManualWallEdit() const { return !manualAddedSeals.empty() || !manualRemovedSeals.empty(); }
    bool anyManualEdit() const { return anyPawnPinned() || anyManualWallEdit(); }
    void clearAllManualEdits() {
        manualPawnPin[0] = manualPawnPin[1] = false;
        draggingPawn = -1;
        dragHoverR = dragHoverC = -1;
        manualAddedSeals.clear();
        manualRemovedSeals.clear();
        hoverGrooveValid = false;
    }

    void applyManualSealEdits(BoardObservation& obs) const {
        if (!manualRemovedSeals.empty()) {
            obs.seals.erase(
                std::remove_if(obs.seals.begin(), obs.seals.end(), [&](const DetectedSeal& ds) {
                    if (ds.shape != fog::SealShape::SEAL_H && ds.shape != fog::SealShape::SEAL_V) return false;
                    const bool h = (ds.shape == fog::SealShape::SEAL_H);
                    DecoyKey dk{ds.r, ds.c, h};
                    return std::find(manualRemovedSeals.begin(), manualRemovedSeals.end(), dk) != manualRemovedSeals.end();
                }),
                obs.seals.end());
        }
        for (const auto& ms : manualAddedSeals) {
            bool conflict = false;
            for (const auto& ds : obs.seals) {
                if (ds.shape != fog::SealShape::SEAL_H && ds.shape != fog::SealShape::SEAL_V) continue;
                const bool dsh = (ds.shape == fog::SealShape::SEAL_H);
                if (ds.r == ms.r && ds.c == ms.c) { conflict = true; break; }
                if (ms.horiz && dsh && ds.r == ms.r && std::abs(ds.c - ms.c) <= 1) { conflict = true; break; }
                if (!ms.horiz && !dsh && ds.c == ms.c && std::abs(ds.r - ms.r) <= 1) { conflict = true; break; }
            }
            if (!conflict) {
                DetectedSeal ds{};
                ds.shape = ms.horiz ? fog::SealShape::SEAL_H : fog::SealShape::SEAL_V;
                ds.r = ms.r;
                ds.c = ms.c;
                ds.owner = ms.owner & 1;
                obs.seals.push_back(ds);
            }
        }
    }

    bool findActiveTwoTileSeal(int r, int c, bool horiz) const {
        for (int i = 0; i < curState.sealCount; ++i) {
            const auto& se = curState.sealList[i];
            if (!se.active() || !se.isTwoTile()) continue;
            const auto sh = se.getShape();
            const bool shH = (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::DECOY_H);
            if (se.r == r && se.c == c && shH == horiz) return true;
        }
        return false;
    }

    bool canPlaceManualSeal(int r, int c, bool horiz) const {
        fog::GameState tmp = curState;
        return horiz ? fog::canPlaceSealH(tmp, r, c) : fog::canPlaceSealV(tmp, r, c);
    }

    bool hitTestMiniBoardGroove(float x, float y, int& outR, int& outC, bool& outHoriz) const {
        if (!miniBoardRect.Contains(x, y)) return false;
        const float cellSz = miniBoardRect.Width / 11.0f;
        const bool enemyFlip = (povMode == 2);
        const float vx = (x - miniBoardRect.X) / cellSz;
        const float vy = (y - miniBoardRect.Y) / cellSz;

        const int vrH = std::clamp(static_cast<int>(std::round(vy)) - 1, 0, 9);
        const int vcH = std::clamp(static_cast<int>(std::floor(vx - 0.5f)), 0, 9);
        const float distH = std::abs(vy - (vrH + 1.0f));

        const int vcV = std::clamp(static_cast<int>(std::round(vx)) - 1, 0, 9);
        const int vrV = std::clamp(static_cast<int>(std::floor(vy - 0.5f)), 0, 9);
        const float distV = std::abs(vx - (vcV + 1.0f));

        if (std::min(distH, distV) > 0.34f) return false;
        outHoriz = (distH <= distV);
        if (outHoriz) {
            outR = enemyFlip ? (9 - vrH) : vrH;
            outC = enemyFlip ? (9 - vcH) : vcH;
        } else {
            outR = enemyFlip ? (9 - vrV) : vrV;
            outC = enemyFlip ? (9 - vcV) : vcV;
        }
        return true;
    }

    void toggleManualSeal(int r, int c, bool horiz) {
        if (r < 0 || r >= 10 || c < 0 || c >= 10) return;
        for (auto it = manualAddedSeals.begin(); it != manualAddedSeals.end(); ++it) {
            if (it->r == r && it->c == c && it->horiz == horiz) {
                manualAddedSeals.erase(it);
                selectedPvIdx = 0;
                lastCommittedSig.clear();
                applyOverridesAndReevaluate();
                return;
            }
        }
        if (findActiveTwoTileSeal(r, c, horiz)) {
            DecoyKey dk{r, c, horiz};
            if (std::find(manualRemovedSeals.begin(), manualRemovedSeals.end(), dk) == manualRemovedSeals.end()) {
                manualRemovedSeals.push_back(dk);
            }
            selectedPvIdx = 0;
            lastCommittedSig.clear();
            applyOverridesAndReevaluate();
            return;
        }
        DecoyKey dk{r, c, horiz};
        auto remIt = std::find(manualRemovedSeals.begin(), manualRemovedSeals.end(), dk);
        if (remIt != manualRemovedSeals.end()) {
            manualRemovedSeals.erase(remIt);
            selectedPvIdx = 0;
            lastCommittedSig.clear();
            applyOverridesAndReevaluate();
            return;
        }
        if (canPlaceManualSeal(r, c, horiz)) {
            manualAddedSeals.push_back(ManualSeal{r, c, horiz, (povMode == 2 ? 1 : 0)});
            selectedPvIdx = 0;
            lastCommittedSig.clear();
            applyOverridesAndReevaluate();
        } else {
            refreshWindows();
        }
    }

    void commitPawnDrag(int side, int r, int c) {
        if (side < 0 || side > 1 || r < 0 || r >= fog::GRID_N || c < 0 || c >= fog::GRID_N) {
            refreshWindows();
            return;
        }
        if (r == curState.pR[side ^ 1] && c == curState.pC[side ^ 1]) {
            refreshWindows();
            return;
        }
        curState.pR[side] = static_cast<uint8_t>(r);
        curState.pC[side] = static_cast<uint8_t>(c);
        manualPawnPin[side] = true;
        pinnedR[side] = r;
        pinnedC[side] = c;
        fog::rebuildEdges(curState);
        selectedPvIdx = 0;
        lastCommittedSig.clear();
        triggerSearch();
        refreshWindows();
    }

    void init() {
        calibPath = getExeDir() + "\\calibration.json";
        std::string p0Str = "DOOR", p1Str = "DOOR";
        if (loadCalibration(calibPath, calibCorners, p0Str, p1Str, &targetTitle, relCorners, &hasRel)) {
            calibrated = H.fit(calibCorners);
            if (calibrated) {
                for (int i = 0; i < 4; ++i) calibCorners[i] = H.corners[i];
            }
            auto findIdx = [](const std::string& s) -> int {
                fog::Pathway pw = fog::parsePathway(s);
                for (size_t i = 0; i < DUEL_PATHWAYS.size(); ++i) {
                    if (DUEL_PATHWAYS[i] == pw) return static_cast<int>(i);
                }
                return 0;
            };
            p0PathIdx = findIdx(p0Str);
            p1PathIdx = findIdx(p1Str);
            if (hasRel && !targetTitle.empty()) {
                FindWindowByTitleCtx ctx{targetTitle, overlayHwnd, panelHwnd, nullptr};
                EnumWindows(enumWindowByTitle, reinterpret_cast<LPARAM>(&ctx));
                if (ctx.found) {
                    targetHwnd = ctx.found;
                    syncCornersFromTargetWindow(true);
                }
            }
        }
        resetMatch();
    }

    void saveCurrentCalib() {
        saveCalibration(calibPath, calibCorners,
                        fog::pathwayName(DUEL_PATHWAYS[p0PathIdx]),
                        fog::pathwayName(DUEL_PATHWAYS[p1PathIdx]),
                        targetTitle, relCorners, hasRel);
    }

    void computeRelativeFromTarget() {
        if (!targetHwnd || !IsWindow(targetHwnd)) {
            hasRel = false;
            return;
        }
        RECT rc{};
        if (!GetWindowRect(targetHwnd, &rc)) {
            hasRel = false;
            return;
        }
        const double w = std::max(1L, rc.right - rc.left);
        const double h = std::max(1L, rc.bottom - rc.top);
        for (int i = 0; i < 4; ++i) {
            relCorners[i] = {(calibCorners[i].x - rc.left) / w, (calibCorners[i].y - rc.top) / h};
        }
        lastTargetRect = rc;
        hasRel = true;
    }

    void syncCornersFromTargetWindow(bool force = false) {
        if (!calibrated || !hasRel || calibrating || adjustingCorners) return;
        if (!targetHwnd || !IsWindow(targetHwnd)) {
            if (!targetTitle.empty()) {
                FindWindowByTitleCtx ctx{targetTitle, overlayHwnd, panelHwnd, nullptr};
                EnumWindows(enumWindowByTitle, reinterpret_cast<LPARAM>(&ctx));
                targetHwnd = ctx.found;
            }
            if (!targetHwnd || !IsWindow(targetHwnd)) return;
        }

        const bool minNow = (IsIconic(targetHwnd) != FALSE);
        if (minNow != targetMinimized) {
            targetMinimized = minNow;
            renderOverlay();
        }
        if (targetMinimized) return;

        RECT rc{};
        if (!GetWindowRect(targetHwnd, &rc)) return;
        if (!force && std::memcmp(&rc, &lastTargetRect, sizeof(RECT)) == 0) return;

        lastTargetRect = rc;
        const double w = std::max(1L, rc.right - rc.left);
        const double h = std::max(1L, rc.bottom - rc.top);
        for (int i = 0; i < 4; ++i) {
            calibCorners[i] = {rc.left + relCorners[i].x * w, rc.top + relCorners[i].y * h};
        }
        H.fit(calibCorners);
        renderOverlay();
    }

    void resetMatch() {
        engine.stop();
        engine.clearTT();
        clearAllManualEdits();
        manualPowerUsed[0] = false;
        manualPowerUsed[1] = false;
        manualLawOnRival = 0;
        decoySeals.clear();
        curState = fog::GameState{};
        curState.pathway[0] = static_cast<uint8_t>(DUEL_PATHWAYS[p0PathIdx]);
        curState.pathway[1] = static_cast<uint8_t>(DUEL_PATHWAYS[p1PathIdx]);
        fog::rebuildEdges(curState);
        stableCount = 0;
        misalignedTicks = 0;
        selectedPvIdx = 0;
        lastObs = BoardObservation{};
        stableObs = BoardObservation{};
        lastCommittedSig.clear();
        {
            std::lock_guard<std::mutex> lk(infoMtx);
            latestInfo = fog::SearchInfo{};
            hasInfo = false;
            searchComplete = false;
            searchPondering = false;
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
        if (clickThrough) ex |= WS_EX_TRANSPARENT;
        else ex &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(overlayHwnd, GWL_EXSTYLE, ex);
        SetWindowPos(overlayHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void startCalibration() {
        engine.stop();
        adjustingCorners = false;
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
        if (!calibrating && !adjustingCorners) return;
        calibrating = false;
        adjustingCorners = false;
        dragCornerIdx = -1;
        setOverlayClickThrough(true);
        if (calibrated && !paused) triggerSearch();
        refreshWindows();
    }

    void toggleAdjustMode() {
        if (!calibrated || calibrating) return;
        adjustingCorners = !adjustingCorners;
        dragCornerIdx = -1;
        setOverlayClickThrough(!adjustingCorners);
        if (adjustingCorners) {
            SetForegroundWindow(overlayHwnd);
        } else {
            H.fit(calibCorners);
            for (int i = 0; i < 4; ++i) calibCorners[i] = H.corners[i];
            computeRelativeFromTarget();
            saveCurrentCalib();
            lastCommittedSig.clear();
            onScanTick(true);
            triggerSearch();
        }
        refreshWindows();
    }

    bool tryAutoSnapCorners(bool useTargetWindow) {
        int sx0 = 0, sy0 = 0, sx1 = screenW - 1, sy1 = screenH - 1;
        if (useTargetWindow && targetHwnd && IsWindow(targetHwnd) && !IsIconic(targetHwnd)) {
            RECT rc{};
            if (GetWindowRect(targetHwnd, &rc)) {
                sx0 = std::clamp<int>(rc.left, 0, screenW - 1);
                sy0 = std::clamp<int>(rc.top, 0, screenH - 1);
                sx1 = std::clamp<int>(rc.right, sx0 + 40, screenW) - 1;
                sy1 = std::clamp<int>(rc.bottom, sy0 + 40, screenH) - 1;
            }
        } else if (calibrated) {
            int minX = 0, minY = 0, maxX = 0, maxY = 0;
            H.boundingBox(minX, minY, maxX, maxY, 0);
            const int bw = std::max(80, maxX - minX);
            const int bh = std::max(80, maxY - minY);
            const int padX = std::max(36, bw / 6);
            const int padY = std::max(36, bh / 5);
            sx0 = std::clamp(minX - padX, 0, screenW - 1);
            sy0 = std::clamp(minY - padY, 0, screenH - 1);
            sx1 = std::clamp(maxX + padX, sx0 + 40, screenW) - 1;
            sy1 = std::clamp(maxY + padY, sy0 + 40, screenH) - 1;
        }

        if (recordOverlayVisible && overlayHwnd) {
            SetWindowDisplayAffinity(overlayHwnd, WDA_EXCLUDEFROMCAPTURE);
        }
        PixelBuffer buf;
        const bool capOk = captureRegion(sx0, sy0, sx1 + 1, sy1 + 1, buf);
        if (recordOverlayVisible && overlayHwnd) {
            SetWindowDisplayAffinity(overlayHwnd, WDA_NONE);
        }
        if (!capOk) return false;

        Pt2 snapped[4]{};
        if (!autoSnapBoardCorners(buf, sx0, sy0, sx1, sy1, snapped)) return false;
        if (!H.fit(snapped)) return false;
        for (int i = 0; i < 4; ++i) calibCorners[i] = H.corners[i];
        calibrated = true;
        computeRelativeFromTarget();
        saveCurrentCalib();
        lastCommittedSig.clear();
        stableCount = 0;
        selectedPvIdx = 0;
        onScanTick(true);
        triggerSearch();
        refreshWindows();
        return true;
    }

    void finishCalibrationClick(int x, int y) {
        if (!calibrating) return;
        if (calibStep == 0) {
            FindWindowUnderPtCtx ctx{{x, y}, overlayHwnd, panelHwnd, nullptr};
            EnumWindows(enumTopWindowForPt, reinterpret_cast<LPARAM>(&ctx));
            targetHwnd = ctx.found;
            if (targetHwnd) {
                wchar_t buf[256]{};
                GetWindowTextW(targetHwnd, buf, 256);
                targetTitle = wideToUtf8(buf);
            } else {
                targetTitle.clear();
            }
        }
        calibCorners[calibStep] = {static_cast<double>(x), static_cast<double>(y)};
        calibStep += 1;
        if (calibStep >= 4) {
            calibrating = false;
            calibrated = H.fit(calibCorners);
            if (calibrated) {
                for (int i = 0; i < 4; ++i) calibCorners[i] = H.corners[i];
            }
            setOverlayClickThrough(true);
            if (calibrated) {
                if (!tryAutoSnapCorners(false)) {
                    computeRelativeFromTarget();
                    saveCurrentCalib();
                    lastCommittedSig.clear();
                    stableCount = 0;
                    selectedPvIdx = 0;
                    onScanTick(true);
                    triggerSearch();
                }
            }
        }
        refreshWindows();
    }

    void triggerSearch() {
        if ((!calibrated && !anyManualEdit()) || paused || calibrating || adjustingCorners) return;
        if (fog::winnerOf(curState) != -1 || fog::bfsDist(curState, 0) >= 255 || fog::bfsDist(curState, 1) >= 255) {
            engine.stop();
            {
                std::lock_guard<std::mutex> lk(infoMtx);
                latestInfo = fog::SearchInfo{};
                hasInfo = false;
                searchComplete = true;
                searchPondering = false;
            }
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
        {
            std::lock_guard<std::mutex> lk(infoMtx);
            latestInfo = fog::SearchInfo{};
            hasInfo = false;
            searchComplete = false;
            searchPondering = isPonder;
            searchStartTp = std::chrono::steady_clock::now();
        }

        engine.startSearch(st, thinkMs, 3, 8, isPonder,
            [this, reqId, stm, isPonder](const fog::SearchInfo& info, bool isFinal) {
                if (info.depth < 4 && !isFinal) return;
                {
                    std::lock_guard<std::mutex> lk(infoMtx);
                    if (reqId != activeReqId) return;
                    latestInfo = info;
                    infoSideToMove = stm;
                    hasInfo = true;
                    searchPondering = isPonder;
                    if (isFinal) searchComplete = true;
                }
                if (panelHwnd) PostMessageW(panelHwnd, WM_SEARCH_UPDATE, 0, 0);
            },
            true);
    }

    void applyOverridesAndReevaluate() {
        if (stableObs.valid || lastObs.valid) {
            BoardObservation obs = stableObs.valid ? stableObs : lastObs;
            if (manualPawnPin[0]) { obs.p0R = pinnedR[0]; obs.p0C = pinnedC[0]; obs.p0Found = true; }
            if (manualPawnPin[1]) { obs.p1R = pinnedR[1]; obs.p1C = pinnedC[1]; obs.p1Found = true; }
            applyManualSealEdits(obs);
            curState = buildStateFromObservation(
                obs,
                curState,
                DUEL_PATHWAYS[p0PathIdx],
                DUEL_PATHWAYS[p1PathIdx],
                decoySeals,
                manualLawOnRival,
                manualPowerUsed[0],
                manualPowerUsed[1]);
        } else {
            BoardObservation obs{};
            obs.valid = true;
            obs.p0R = manualPawnPin[0] ? pinnedR[0] : curState.pR[0];
            obs.p0C = manualPawnPin[0] ? pinnedC[0] : curState.pC[0];
            obs.p1R = manualPawnPin[1] ? pinnedR[1] : curState.pR[1];
            obs.p1C = manualPawnPin[1] ? pinnedC[1] : curState.pC[1];
            obs.p0Found = obs.p1Found = true;
            applyManualSealEdits(obs);
            curState = buildStateFromObservation(
                obs,
                curState,
                DUEL_PATHWAYS[p0PathIdx],
                DUEL_PATHWAYS[p1PathIdx],
                decoySeals,
                manualLawOnRival,
                manualPowerUsed[0],
                manualPowerUsed[1]);
        }
        triggerSearch();
        refreshWindows();
    }

    void forceRefreshBoard(bool keepManualEdits = false) {
        paused = false;
        if (!keepManualEdits) clearAllManualEdits();
        selectedPvIdx = 0;
        engine.clearTT();
        stableObs = BoardObservation{};
        lastObs = BoardObservation{};
        lastCommittedSig.clear();
        stableCount = 0;
        if (calibrated) syncCornersFromTargetWindow(true);
        lastRefreshTp = std::chrono::steady_clock::now();
        hasRefreshFlash = true;
        if (!calibrated) {
            if (!tryAutoSnapCorners(true)) {
                tryAutoSnapCorners(false);
            }
        } else {
            onScanTick(true);
        }
        triggerSearch();
        refreshWindows();
    }

    void onScanTick(bool forceImmediate = false) {
        if (!forceImmediate && hasRefreshFlash && !refreshFlashActive()) {
            hasRefreshFlash = false;
            refreshWindows();
        }
        if (!calibrated || calibrating || adjustingCorners || targetMinimized || (!forceImmediate && paused)) return;

        int minX, minY, maxX, maxY;
        H.boundingBox(minX, minY, maxX, maxY, 12);
        minX = std::clamp(minX, 0, screenW - 1);
        minY = std::clamp(minY, 0, screenH - 1);
        maxX = std::clamp(maxX, minX + 10, screenW);
        maxY = std::clamp(maxY, minY + 10, screenH);

        const auto t0 = std::chrono::steady_clock::now();
        if (recordOverlayVisible && overlayHwnd) {
            SetWindowDisplayAffinity(overlayHwnd, WDA_EXCLUDEFROMCAPTURE);
        }
        PixelBuffer buf;
        const bool capOk = captureRegion(minX, minY, maxX, maxY, buf);
        if (recordOverlayVisible && overlayHwnd) {
            SetWindowDisplayAffinity(overlayHwnd, WDA_NONE);
        }
        if (!capOk) return;
        const auto t1 = std::chrono::steady_clock::now();
        lastCaptureMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        const bool usePrev = (!forceImmediate && stableObs.valid);
        BoardObservation obs = analyzeBoard(
            buf, H, curState.pR[0], curState.pC[0], curState.pR[1], curState.pC[1],
            DUEL_PATHWAYS[p0PathIdx] == fog::Pathway::GIANT,
            DUEL_PATHWAYS[p1PathIdx] == fog::Pathway::GIANT,
            usePrev);
        const bool healthChanged = (obs.health != boardHealth);
        boardHealth = obs.health;
        if (obs.health == BoardHealth::MISALIGNED) {
            if (forceImmediate) {
                misalignedTicks = 0;
                lastAutoSnapTp = std::chrono::steady_clock::now();
                if (tryAutoSnapCorners(true) || tryAutoSnapCorners(false)) return;
            } else {
                ++misalignedTicks;
                const auto now = std::chrono::steady_clock::now();
                const double sinceAutoMs = std::chrono::duration<double, std::milli>(now - lastAutoSnapTp).count();
                if (misalignedTicks >= 6 && sinceAutoMs >= 3000.0) {
                    misalignedTicks = 0;
                    lastAutoSnapTp = now;
                    if (tryAutoSnapCorners(true) || tryAutoSnapCorners(false)) return;
                }
            }
        } else {
            misalignedTicks = 0;
        }
        if (!obs.valid) {
            if (healthChanged && panelHwnd) InvalidateRect(panelHwnd, nullptr, FALSE);
            return;
        }
        if (obs.dragPreviewDetected && !forceImmediate) {
            if (healthChanged && panelHwnd) InvalidateRect(panelHwnd, nullptr, FALSE);
            return;
        }
        if (manualPawnPin[0]) { obs.p0R = pinnedR[0]; obs.p0C = pinnedC[0]; obs.p0Found = true; }
        if (manualPawnPin[1]) { obs.p1R = pinnedR[1]; obs.p1C = pinnedC[1]; obs.p1Found = true; }
        applyManualSealEdits(obs);
        if (!forceImmediate && stableObs.valid) {
            const bool isStartPos = (obs.p0R == 10 && obs.p0C == 5 && obs.p1R == 0 && obs.p1C == 5 && obs.seals.empty());
            if (!isStartPos &&
                ((!manualPawnPin[1] && obs.p1R == fog::GRID_N - 1 && curState.pR[1] < 8) ||
                 (!manualPawnPin[0] && obs.p0R == 0 && curState.pR[0] > 2))) {
                return;
            }
        }

        const std::string sig = observationSignature(obs);
        if (forceImmediate) {
            lastObs = obs;
            stableCount = 3;
        } else if (sig == observationSignature(lastObs)) {
            ++stableCount;
        } else {
            lastObs = obs;
            stableCount = 1;
        }

        if (forceImmediate || (stableCount >= 3 && sig != lastCommittedSig)) {
            fog::GameState nextSt = buildStateFromObservation(
                obs, curState, DUEL_PATHWAYS[p0PathIdx], DUEL_PATHWAYS[p1PathIdx],
                decoySeals, manualLawOnRival, manualPowerUsed[0], manualPowerUsed[1]);
            if (fog::bfsDist(nextSt, 0) < 255 && fog::bfsDist(nextSt, 1) < 255) {
                curState = nextSt;
                stableObs = obs;
                lastCommittedSig = sig;
                selectedPvIdx = 0;
                triggerSearch();
                refreshWindows();
            }
        } else if (povMode == 0 && stableCount >= 3 && sig == lastCommittedSig &&
                   obs.goldStepHintsDetected && curState.sideToMove == 1) {
            curState.sideToMove = 0;
            stableObs = obs;
            selectedPvIdx = 0;
            triggerSearch();
            refreshWindows();
        } else {
            // Repaint smoothly while search deepens / health badge updates
            if ((healthChanged || !searchComplete) && panelHwnd) InvalidateRect(panelHwnd, nullptr, FALSE);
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
            case BTN_AUTOSNAP:
                if (!tryAutoSnapCorners(true)) {
                    tryAutoSnapCorners(false);
                }
                break;
            case BTN_ADJUST:
                toggleAdjustMode();
                break;
            case BTN_GRID:
                showDebugGrid = !showDebugGrid;
                refreshWindows();
                break;
            case BTN_POV_AUTO:
                povMode = 0;
                selectedPvIdx = 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_POV_USER:
                povMode = 1;
                selectedPvIdx = 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_POV_ENEMY:
                povMode = 2;
                selectedPvIdx = 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_PATH_P0:
                p0PathIdx = (p0PathIdx + 1) % DUEL_PATHWAYS.size();
                curState.pathway[0] = static_cast<uint8_t>(DUEL_PATHWAYS[p0PathIdx]);
                if (calibrated) saveCurrentCalib();
                triggerSearch();
                refreshWindows();
                break;
            case BTN_PATH_P1:
                p1PathIdx = (p1PathIdx + 1) % DUEL_PATHWAYS.size();
                curState.pathway[1] = static_cast<uint8_t>(DUEL_PATHWAYS[p1PathIdx]);
                if (calibrated) saveCurrentCalib();
                triggerSearch();
                refreshWindows();
                break;
            case BTN_PWR_USED_0:
                manualPowerUsed[0] = !manualPowerUsed[0];
                curState.powerUsed[0] = manualPowerUsed[0] ? 1 : 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_PWR_USED_1:
                manualPowerUsed[1] = !manualPowerUsed[1];
                curState.powerUsed[1] = manualPowerUsed[1] ? 1 : 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_LAW_CYCLE:
                manualLawOnRival = (manualLawOnRival + 1) % 3; // 0=NONE, 1=NO_SEALS, 2=NO_STEPS
                curState.lawType[1] = static_cast<uint8_t>(manualLawOnRival);
                curState.lawTurns[1] = manualLawOnRival > 0 ? 2 : 0;
                triggerSearch();
                refreshWindows();
                break;
            case BTN_TIME_INF:
                thinkMs = 0;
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
            case BTN_TOGGLE_2ND:
                showSecondArrow = !showSecondArrow;
                refreshWindows();
                break;
            case BTN_RECORD_TOGGLE:
                recordOverlayVisible = !recordOverlayVisible;
                if (overlayHwnd) {
                    SetWindowDisplayAffinity(overlayHwnd, recordOverlayVisible ? WDA_NONE : WDA_EXCLUDEFROMCAPTURE);
                }
                refreshWindows();
                break;
            case BTN_ANALYZE:
                forceRefreshBoard(false);
                break;
            case BTN_UNPIN_PAWNS:
                forceRefreshBoard(false);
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

        Gdiplus::Pen ringPen(col, 2.8f);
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
        Gdiplus::Pen pen(strokeCol, 2.6f);
        g.FillPolygon(&br, pts, 4);
        g.DrawPolygon(&pen, pts, 4);
    }

    void drawMoveOnBoardOverlay(Gdiplus::Graphics& g, fog::Move mv, int stm,
                                Gdiplus::Color col, Gdiplus::Color fillCol, float width) {
        const fog::MoveKind mk = fog::moveKind(mv);
        const int a = fog::moveA(mv);
        const int b = fog::moveB(mv);
        if (mk == fog::MoveKind::STEP || mk == fog::MoveKind::PWR_DOOR || mk == fog::MoveKind::PWR_TYRANT) {
            drawArrowOnBoard(g, curState.pC[stm] + 0.5, curState.pR[stm] + 0.5,
                             b + 0.5, a + 0.5, col, width);
        } else if (mk == fog::MoveKind::SEAL_H || mk == fog::MoveKind::PWR_SPECTATOR_H) {
            drawWarpedRect(g, b + 0.05, a + 0.90, b + 1.95, a + 1.10, fillCol, col);
        } else if (mk == fog::MoveKind::SEAL_V || mk == fog::MoveKind::PWR_SPECTATOR_V) {
            drawWarpedRect(g, b + 0.90, a + 0.05, b + 1.10, a + 1.95, fillCol, col);
        } else if (mk == fog::MoveKind::PWR_GIANT_H) {
            drawWarpedRect(g, b + 0.05, a + 0.90, b + 3.95, a + 1.10, fillCol, col);
        } else if (mk == fog::MoveKind::PWR_GIANT_V) {
            drawWarpedRect(g, b + 0.90, a + 0.05, b + 1.10, a + 3.95, fillCol, col);
        } else if (mk == fog::MoveKind::PWR_MOTHER) {
            if (b > 0) drawWarpedRect(g, 0.05, a + 0.92, b - 0.05, a + 1.08, fillCol, col);
            if (b < 10) drawWarpedRect(g, b + 1.05, a + 0.92, 10.95, a + 1.08, fillCol, col);
        }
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
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));

            if (calibrating) {
                Gdiplus::SolidBrush dim(Gdiplus::Color(92, 8, 8, 16));
                g.FillRectangle(&dim, 0, 0, screenW, screenH);

                Gdiplus::Pen crossPen(Gdiplus::Color(230, 34, 211, 238), 1.5f);
                g.DrawLine(&crossPen, cursorX - 24, cursorY, cursorX + 24, cursorY);
                g.DrawLine(&crossPen, cursorX, cursorY - 24, cursorX, cursorY + 24);
                g.DrawEllipse(&crossPen, float(cursorX - 6), float(cursorY - 6), 12.0f, 12.0f);

                static const wchar_t* PROMPTS[4] = {
                    L"STEP 1/4: Click TOP-LEFT outer corner of GOLD row tiles",
                    L"STEP 2/4: Click TOP-RIGHT outer corner of GOLD row tiles",
                    L"STEP 3/4: Click BOTTOM-RIGHT outer corner of CRIMSON row tiles",
                    L"STEP 4/4: Click BOTTOM-LEFT outer corner of CRIMSON row tiles"
                };

                const float bx = std::max(20.0f, (screenW - 680.0f) * 0.5f);
                fillRoundRect(g, Gdiplus::RectF(bx, 20.0f, 680.0f, 66.0f), 10.0f, Gdiplus::Color(240, 16, 16, 28));
                drawRoundRect(g, Gdiplus::RectF(bx, 20.0f, 680.0f, 66.0f), 10.0f, Gdiplus::Color(255, 234, 179, 8), 2.2f);

                Gdiplus::Font font(L"Segoe UI", 16, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font sub(L"Segoe UI", 12, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush txtBr(Gdiplus::Color(255, 254, 240, 138));
                Gdiplus::SolidBrush subBr(Gdiplus::Color(255, 190, 195, 215));
                drawTextClipped(g, PROMPTS[calibStep], font, Gdiplus::RectF(bx + 18, 26, 644, 24), txtBr);
                drawTextClipped(g, L"Click any 4 outer corners (auto-sorted clockwise) - Right-Click or Esc to cancel",
                                sub, Gdiplus::RectF(bx + 18, 52, 644, 20), subBr);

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
            } else if (calibrated && adjustingCorners) {
                // Interactive corner-nudging handles + live grid
                Gdiplus::Pen gridPen(Gdiplus::Color(150, 34, 211, 238), 1.2f);
                for (int i = 0; i <= 11; ++i) {
                    Pt2 a = H.boardToScreen(0, i), b = H.boardToScreen(11, i);
                    g.DrawLine(&gridPen, float(a.x), float(a.y), float(b.x), float(b.y));
                    Pt2 c = H.boardToScreen(i, 0), d = H.boardToScreen(i, 11);
                    g.DrawLine(&gridPen, float(c.x), float(c.y), float(d.x), float(d.y));
                }
                const float bx = std::max(20.0f, (screenW - 560.0f) * 0.5f);
                fillRoundRect(g, Gdiplus::RectF(bx, 20.0f, 560.0f, 52.0f), 10.0f, Gdiplus::Color(240, 16, 16, 28));
                drawRoundRect(g, Gdiplus::RectF(bx, 20.0f, 560.0f, 52.0f), 10.0f, Gdiplus::Color(255, 34, 211, 238), 2.0f);
                Gdiplus::Font font(L"Segoe UI", 14, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush txtBr(Gdiplus::Color(255, 165, 243, 252));
                drawTextClipped(g, L"ADJUST CORNERS: Drag handles 1-4 to align grid - Right-Click or Esc when done",
                                font, Gdiplus::RectF(bx + 14, 28, 532, 36), txtBr, Gdiplus::StringAlignmentCenter);

                Gdiplus::Font hFont(L"Segoe UI", 11, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush numBr(Gdiplus::Color(255, 12, 14, 22));
                for (int i = 0; i < 4; ++i) {
                    Gdiplus::SolidBrush hBr(i == dragCornerIdx ? Gdiplus::Color(255, 250, 204, 21) : Gdiplus::Color(255, 34, 211, 238));
                    Gdiplus::Pen hPen(Gdiplus::Color(255, 255, 255, 255), 2.0f);
                    Gdiplus::RectF hr(float(calibCorners[i].x - 11), float(calibCorners[i].y - 11), 22.0f, 22.0f);
                    g.FillEllipse(&hBr, hr);
                    g.DrawEllipse(&hPen, hr);
                    drawTextClipped(g, std::to_wstring(i + 1), hFont, hr, numBr, Gdiplus::StringAlignmentCenter);
                }
            } else if (calibrated && !paused && !targetMinimized) {
                Gdiplus::SolidBrush cBr(Gdiplus::Color(180, 34, 211, 238));
                for (int i = 0; i < 4; ++i) {
                    g.FillEllipse(&cBr, float(calibCorners[i].x - 2.5f), float(calibCorners[i].y - 2.5f), 5.0f, 5.0f);
                }

                if (showDebugGrid || refreshFlashActive()) {
                    Gdiplus::Pen gridPen(Gdiplus::Color(showDebugGrid ? 95 : 70, 34, 211, 238), 1.0f);
                    for (int i = 0; i <= 11; ++i) {
                        Pt2 a = H.boardToScreen(0, i), b = H.boardToScreen(11, i);
                        g.DrawLine(&gridPen, float(a.x), float(a.y), float(b.x), float(b.y));
                        Pt2 c = H.boardToScreen(i, 0), d = H.boardToScreen(i, 11);
                        g.DrawLine(&gridPen, float(c.x), float(c.y), float(d.x), float(d.y));
                    }

                    // Detected active Seals directly on the live 3D board
                    for (int i = 0; i < curState.sealCount; ++i) {
                        const auto& se = curState.sealList[i];
                        if (!se.active()) continue;
                        const bool isDec = se.isDecoy();
                        const Gdiplus::Color fillCol = isDec
                            ? Gdiplus::Color(90, 168, 85, 247)
                            : (se.owner() == 0 ? Gdiplus::Color(95, 234, 179, 8) : Gdiplus::Color(95, 225, 29, 72));
                        const Gdiplus::Color strokeCol = isDec
                            ? Gdiplus::Color(235, 216, 180, 254)
                            : (se.owner() == 0 ? Gdiplus::Color(235, 250, 204, 21) : Gdiplus::Color(235, 251, 113, 133));
                        const auto sh = se.getShape();
                        if (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::GIANT_H || sh == fog::SealShape::DECOY_H) {
                            const int span = (sh == fog::SealShape::GIANT_H) ? 4 : 2;
                            drawWarpedRect(g, se.c + 0.06, se.r + 0.92, se.c + span - 0.06, se.r + 1.08, fillCol, strokeCol);
                        } else {
                            const int span = (sh == fog::SealShape::GIANT_V) ? 4 : 2;
                            drawWarpedRect(g, se.c + 0.92, se.r + 0.06, se.c + 1.08, se.r + span - 0.06, fillCol, strokeCol);
                        }
                    }

                    // Mother Vine directly on board
                    if (curState.vines[0].active) {
                        for (int vc = 0; vc < 11; ++vc) {
                            if (vc == curState.vines[0].gap) continue;
                            drawWarpedRect(g, vc + 0.06, curState.vines[0].r + 0.93, vc + 0.94, curState.vines[0].r + 1.07,
                                           Gdiplus::Color(110, 16, 185, 129), Gdiplus::Color(235, 110, 231, 183));
                        }
                    }

                    // Spirit Vision shortest paths directly on the live 3D board
                    auto drawBoardShortestPath = [&](int side, Gdiplus::Color col, double off) {
                        auto path = fog::extractShortestPath(curState, side);
                        if (path.size() < 2) return;
                        Gdiplus::Pen spPen(col, 2.2f);
                        spPen.SetDashStyle(Gdiplus::DashStyleDot);
                        std::vector<Gdiplus::PointF> pts;
                        pts.reserve(path.size());
                        for (const auto& cell : path) {
                            Pt2 pt = H.boardToScreen(cell.second + 0.5 + off, cell.first + 0.5 + off);
                            pts.emplace_back(float(pt.x), float(pt.y));
                        }
                        g.DrawLines(&spPen, pts.data(), static_cast<INT>(pts.size()));
                    };
                    drawBoardShortestPath(0, Gdiplus::Color(190, 250, 204, 21), -0.04);
                    drawBoardShortestPath(1, Gdiplus::Color(190, 251, 113, 133), 0.04);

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
                    const int activePv = std::clamp(selectedPvIdx, 0, static_cast<int>(infoCopy.lines.size()) - 1);
                    if (activePv == 0 && showSecondArrow && infoCopy.lines.size() >= 2) {
                        drawMoveOnBoardOverlay(
                            g, infoCopy.lines[1].move, stmCopy,
                            Gdiplus::Color(165, 168, 85, 247),
                            Gdiplus::Color(70, 168, 85, 247), 3.2f);
                    }
                    const Gdiplus::Color col1 = (stmCopy == 0)
                        ? Gdiplus::Color(240, 34, 211, 238)
                        : Gdiplus::Color(240, 251, 113, 133);
                    const Gdiplus::Color fill1 = (stmCopy == 0)
                        ? Gdiplus::Color(115, 34, 211, 238)
                        : Gdiplus::Color(115, 225, 29, 72);
                    drawMoveOnBoardOverlay(g, infoCopy.lines[activePv].move, stmCopy, col1, fill1, 5.0f);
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

    // ---------- Polished Control Panel Rendering ----------
    void renderPanelToGraphics(Gdiplus::Graphics& g) {
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        buttons.clear();
        auto addBtn = [&](float x, float y, float w, float h, const std::wstring& txt,
                          int id, bool active = false, bool primary = false, bool danger = false, bool isClose = false) {
            UiButton b{Gdiplus::RectF(x, y, w, h), txt, id, active, primary, danger, isClose};
            buttons.push_back(b);

            const bool hov = (hoverBtnId == id);
            Gdiplus::Color bg(255, 28, 30, 44);
            Gdiplus::Color border(255, 54, 58, 82);
            Gdiplus::Color fg(255, 230, 234, 244);

            if (primary) {
                bg = hov ? Gdiplus::Color(255, 250, 204, 21) : Gdiplus::Color(255, 234, 179, 8);
                border = Gdiplus::Color(255, 253, 224, 71);
                fg = Gdiplus::Color(255, 16, 16, 24);
            } else if (active) {
                bg = hov ? Gdiplus::Color(255, 28, 82, 102) : Gdiplus::Color(255, 22, 66, 84);
                border = Gdiplus::Color(255, 34, 211, 238);
                fg = Gdiplus::Color(255, 165, 243, 252);
            } else if (danger) {
                bg = hov ? Gdiplus::Color(255, 159, 18, 57) : Gdiplus::Color(255, 110, 22, 46);
                border = Gdiplus::Color(255, 225, 29, 72);
                fg = Gdiplus::Color(255, 254, 205, 211);
            } else if (hov) {
                bg = Gdiplus::Color(255, 42, 45, 68);
                border = Gdiplus::Color(255, 96, 102, 142);
            }

            fillRoundRect(g, b.rect, 6.0f, bg);
            drawRoundRect(g, b.rect, 6.0f, border, 1.2f);

            if (isClose) {
                Gdiplus::Pen xPen(fg, 1.8f);
                const float cx = x + w * 0.5f, cy = y + h * 0.5f;
                g.DrawLine(&xPen, cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f);
                g.DrawLine(&xPen, cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f);
            } else {
                Gdiplus::Font f(L"Segoe UI", 11.5f, (primary || active) ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush tBr(fg);
                drawTextClipped(g, txt, f, Gdiplus::RectF(x + 4, y, w - 8, h), tBr, Gdiplus::StringAlignmentCenter);
            }
        };

        // Main panel surface
        Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, 14, 15, 24));
        g.FillRectangle(&bgBr, 0, 0, PANEL_W, PANEL_H);
        Gdiplus::Pen framePen(Gdiplus::Color(255, 52, 56, 80), 1.5f);
        g.DrawRectangle(&framePen, 0.5f, 0.5f, PANEL_W - 1.0f, PANEL_H - 1.0f);

        // Header bar (0..38)
        Gdiplus::SolidBrush hdrBr(Gdiplus::Color(255, 22, 24, 38));
        g.FillRectangle(&hdrBr, 1, 1, PANEL_W - 2, 38);
        Gdiplus::Pen hdrLine(Gdiplus::Color(255, 44, 48, 70), 1.0f);
        g.DrawLine(&hdrLine, 1.0f, 39.0f, PANEL_W - 1.0f, 39.0f);

        Gdiplus::Font fHdr(L"Segoe UI", 13.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fSmall(L"Segoe UI", 10.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBoldSmall(L"Segoe UI", 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::SolidBrush cGold(Gdiplus::Color(255, 250, 204, 21));
        Gdiplus::SolidBrush cWhite(Gdiplus::Color(255, 236, 239, 248));
        Gdiplus::SolidBrush cMuted(Gdiplus::Color(255, 148, 154, 180));
        Gdiplus::SolidBrush cCyan(Gdiplus::Color(255, 103, 232, 249));
        Gdiplus::SolidBrush cCrim(Gdiplus::Color(255, 251, 113, 133));
        Gdiplus::SolidBrush cGreen(Gdiplus::Color(255, 110, 231, 183));

        drawTextClipped(g, L"FOG LABYRINTH ENGINE", fHdr, Gdiplus::RectF(14, 6, 186, 26), cGold);
        fillRoundRect(g, Gdiplus::RectF(202, 10, 42, 18), 4.0f, Gdiplus::Color(255, 34, 36, 54));
        drawTextClipped(g, L"DRAG", fSmall, Gdiplus::RectF(202, 10, 42, 18), cMuted, Gdiplus::StringAlignmentCenter);

        // Live Board-Health status badge in header
        if (calibrated) {
            Gdiplus::Color dotCol(255, 16, 185, 129);
            const Gdiplus::SolidBrush* txtCol = &cGreen;
            std::wstring healthTxt = L"BOARD OK";
            if (targetMinimized || boardHealth == BoardHealth::COVERED) {
                dotCol = Gdiplus::Color(255, 250, 204, 21);
                txtCol = &cGold;
                healthTxt = L"COVERED";
            } else if (boardHealth == BoardHealth::MISALIGNED) {
                dotCol = Gdiplus::Color(255, 244, 63, 94);
                txtCol = &cCrim;
                healthTxt = L"CHECK ALIGN";
            }
            Gdiplus::SolidBrush dotBr(dotCol);
            g.FillEllipse(&dotBr, 252.0f, 15.0f, 8.0f, 8.0f);
            drawTextClipped(g, healthTxt, fBoldSmall, Gdiplus::RectF(264, 10, 92, 18), *txtCol);
        }
        addBtn(PANEL_W - 36, 7, 26, 24, L"", BTN_CLOSE, false, false, true, true);

        // Row 1: Calibration + Auto-Snap + Adjust + Vision (48..76)
        addBtn(14, 48, 116, 28, L"Calibrate (F9)", BTN_CALIBRATE, false, !calibrated, false);
        addBtn(135, 48, 84, 28, L"Auto-Snap", BTN_AUTOSNAP);
        addBtn(224, 48, 76, 28, adjustingCorners ? L"Done" : L"Adjust", BTN_ADJUST, adjustingCorners);
        addBtn(305, 48, 77, 28, L"Vision (F4)", BTN_GRID, showDebugGrid);

        // Row 2: POV Switcher (84..112)
        addBtn(14, 84, 118, 26, L"POV: Auto", BTN_POV_AUTO, povMode == 0);
        addBtn(138, 84, 118, 26, L"Your POV", BTN_POV_USER, povMode == 1);
        addBtn(262, 84, 120, 26, L"Enemy POV", BTN_POV_ENEMY, povMode == 2);

        // Mini-Board Card (120..382)
        fillRoundRect(g, Gdiplus::RectF(14, 120, PANEL_W - 28, 262), 8.0f, Gdiplus::Color(255, 20, 21, 34));
        drawRoundRect(g, Gdiplus::RectF(14, 120, PANEL_W - 28, 262), 8.0f, Gdiplus::Color(255, 44, 46, 70), 1.0f);

        const bool enemyFlip = (povMode == 2);
        const bool manualAny = anyManualEdit();
        const bool hasAnalysis = calibrated || manualAny;
        const bool flashNow = refreshFlashActive();
        const int curWinner = fog::winnerOf(curState);
        int activeSeals = 0;
        for (int i = 0; i < curState.sealCount; ++i) {
            if (curState.sealList[i].active()) ++activeSeals;
        }
        std::wostringstream mbHdr;
        const Gdiplus::SolidBrush* mbHdrBr = &cMuted;
        if (manualAny) {
            mbHdr << (enemyFlip ? L"ENEMY POV" : L"YOUR POV")
                  << (anyManualWallEdit() ? L"  |  BOARD EDITED" : L"  |  PAWN PINNED");
            mbHdrBr = &cCyan;
        } else if (!calibrated) mbHdr << L"MINI-BOARD: Drag pawns, click grooves, or Calibrate (F9)";
        else if (paused) mbHdr << L"MINI-BOARD: PAUSED";
        else if (targetMinimized) mbHdr << L"MINI-BOARD: Game window minimized";
        else if (flashNow) {
            mbHdr << (enemyFlip ? L"ENEMY POV" : L"YOUR POV")
                  << L"  |  REFRESHED (" << activeSeals << L" walls)";
            mbHdrBr = &cGreen;
        } else {
            mbHdr << (enemyFlip ? L"ENEMY POV" : L"YOUR POV")
                  << L"  |  " << activeSeals << L" walls"
                  << L"  |  " << std::round((lastCaptureMs + stableObs.visionMs) * 10.0) / 10.0 << L" ms";
            if (hasRel && !targetTitle.empty()) {
                mbHdr << L"  |  " << utf8ToWide(targetTitle);
            }
        }
        drawTextClipped(g, mbHdr.str(), fSmall,
                        Gdiplus::RectF(24, 125, manualAny ? (PANEL_W - 126.0f) : (PANEL_W - 48.0f), 18),
                        *mbHdrBr);
        if (manualAny) {
            addBtn(PANEL_W - 96.0f, 123.0f, 74.0f, 19.0f, L"Sync Live", BTN_UNPIN_PAWNS, true);
        }

        const float cellSz = 20.0f;
        const float bw = cellSz * 11.0f; // 220
        const float bx = (PANEL_W - bw) * 0.5f;
        const float by = 148.0f;
        miniBoardRect = Gdiplus::RectF(bx, by, bw, bw);

        // Column & Row Labels (A-K, 1-11)
        Gdiplus::Font fAxis(L"Segoe UI", 9.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        for (int i = 0; i < 11; ++i) {
            const int colIdx = enemyFlip ? (10 - i) : i;
            std::wstring colCh(1, static_cast<wchar_t>(L'A' + colIdx));
            drawTextClipped(g, colCh, fAxis, Gdiplus::RectF(bx + i * cellSz, by + bw + 1, cellSz, 13), cMuted, Gdiplus::StringAlignmentCenter);
            const int rowNum = enemyFlip ? (i + 1) : (11 - i);
            drawTextClipped(g, std::to_wstring(rowNum), fAxis, Gdiplus::RectF(bx - 18, by + i * cellSz, 16, cellSz), cMuted, Gdiplus::StringAlignmentFar);
        }

        for (int r = 0; r < 11; ++r) {
            for (int c = 0; c < 11; ++c) {
                const int vr = enemyFlip ? (10 - r) : r;
                const int vc = enemyFlip ? (10 - c) : c;
                Gdiplus::Color tileCol(255, 36, 34, 52);
                if (r == 0) tileCol = Gdiplus::Color(255, 74, 62, 34);
                else if (r == 10) tileCol = Gdiplus::Color(255, 76, 36, 52);
                Gdiplus::SolidBrush tBr(tileCol);
                g.FillRectangle(&tBr, bx + vc * cellSz + 1.2f, by + vr * cellSz + 1.2f, cellSz - 2.4f, cellSz - 2.4f);
            }
        }

        // Spirit Vision Shortest Paths on Mini-Board
        auto drawMiniPath = [&](int side, Gdiplus::Color pCol, float off) {
            auto path = fog::extractShortestPath(curState, side);
            if (path.size() < 2) return;
            Gdiplus::Pen spPen(pCol, 1.8f);
            spPen.SetDashStyle(Gdiplus::DashStyleDot);
            std::vector<Gdiplus::PointF> pts;
            pts.reserve(path.size());
            for (const auto& cell : path) {
                const int vr = enemyFlip ? (10 - cell.first) : cell.first;
                const int vc = enemyFlip ? (10 - cell.second) : cell.second;
                pts.emplace_back(bx + (vc + 0.5f) * cellSz + off, by + (vr + 0.5f) * cellSz + off);
            }
            g.DrawLines(&spPen, pts.data(), static_cast<INT>(pts.size()));
        };
        drawMiniPath(0, Gdiplus::Color(165, 250, 204, 21), -1.0f);
        drawMiniPath(1, Gdiplus::Color(165, 251, 113, 133), 1.0f);

        // Mother Vine
        if (curState.vines[0].active) {
            const int vr = enemyFlip ? (9 - curState.vines[0].r) : curState.vines[0].r;
            const int vGap = enemyFlip ? (10 - curState.vines[0].gap) : curState.vines[0].gap;
            Gdiplus::SolidBrush vBr(Gdiplus::Color(255, 16, 185, 129));
            for (int vc = 0; vc < 11; ++vc) {
                if (vc == vGap) continue;
                g.FillRectangle(&vBr, bx + vc * cellSz + 1.5f, by + (vr + 1) * cellSz - 1.5f, cellSz - 3.0f, 3.0f);
            }
        }

        // Seals (including Decoys marked dashed violet)
        for (int i = 0; i < curState.sealCount; ++i) {
            const auto& se = curState.sealList[i];
            if (!se.active()) continue;
            const bool isDec = se.isDecoy();
            Gdiplus::Color sCol = isDec
                ? Gdiplus::Color(200, 168, 85, 247)
                : (se.owner() == 0 ? Gdiplus::Color(255, 234, 179, 8) : Gdiplus::Color(255, 225, 29, 72));
            Gdiplus::SolidBrush sBr(sCol);
            const auto sh = se.getShape();
            if (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::GIANT_H || sh == fog::SealShape::DECOY_H) {
                const int span = (sh == fog::SealShape::GIANT_H) ? 4 : 2;
                const int vr = enemyFlip ? (9 - se.r) : se.r;
                const int vc = enemyFlip ? (11 - se.c - span) : se.c;
                Gdiplus::RectF sr(bx + vc * cellSz + 1.0f, by + (vr + 1) * cellSz - 2.0f, span * cellSz - 2.0f, 4.0f);
                g.FillRectangle(&sBr, sr);
                if (isDec) {
                    Gdiplus::Pen dp(Gdiplus::Color(255, 233, 213, 255), 1.0f);
                    dp.SetDashStyle(Gdiplus::DashStyleDot);
                    g.DrawRectangle(&dp, sr);
                }
            } else {
                const int span = (sh == fog::SealShape::GIANT_V) ? 4 : 2;
                const int vr = enemyFlip ? (11 - se.r - span) : se.r;
                const int vc = enemyFlip ? (9 - se.c) : se.c;
                Gdiplus::RectF sr(bx + (vc + 1) * cellSz - 2.0f, by + vr * cellSz + 1.0f, 4.0f, span * cellSz - 2.0f);
                g.FillRectangle(&sBr, sr);
                if (isDec) {
                    Gdiplus::Pen dp(Gdiplus::Color(255, 233, 213, 255), 1.0f);
                    dp.SetDashStyle(Gdiplus::DashStyleDot);
                    g.DrawRectangle(&dp, sr);
                }
            }
        }

        // Groove Hover Preview (when adding/removing Mini-Board walls)
        if (hoverGrooveValid && draggingPawn < 0) {
            const bool exists = findActiveTwoTileSeal(hoverGrooveR, hoverGrooveC, hoverGrooveHoriz);
            const bool legal = exists || canPlaceManualSeal(hoverGrooveR, hoverGrooveC, hoverGrooveHoriz);
            if (legal) {
                Gdiplus::RectF hr;
                if (hoverGrooveHoriz) {
                    const int vr = enemyFlip ? (9 - hoverGrooveR) : hoverGrooveR;
                    const int vc = enemyFlip ? (9 - hoverGrooveC) : hoverGrooveC;
                    hr = Gdiplus::RectF(bx + vc * cellSz + 1.0f, by + (vr + 1) * cellSz - 2.5f, 2.0f * cellSz - 2.0f, 5.0f);
                } else {
                    const int vr = enemyFlip ? (9 - hoverGrooveR) : hoverGrooveR;
                    const int vc = enemyFlip ? (9 - hoverGrooveC) : hoverGrooveC;
                    hr = Gdiplus::RectF(bx + (vc + 1) * cellSz - 2.5f, by + vr * cellSz + 1.0f, 5.0f, 2.0f * cellSz - 2.0f);
                }
                if (exists) {
                    Gdiplus::Pen remPen(Gdiplus::Color(235, 251, 113, 133), 1.6f);
                    remPen.SetDashStyle(Gdiplus::DashStyleDash);
                    g.DrawRectangle(&remPen, hr);
                } else {
                    Gdiplus::SolidBrush addBr(Gdiplus::Color(150, 34, 211, 238));
                    g.FillRectangle(&addBr, hr);
                }
            }
        }

        // Pawns
        auto drawMiniPawn = [&](int side, int r, int c, Gdiplus::Color fill, Gdiplus::Color rim) {
            const int vr = enemyFlip ? (10 - r) : r;
            const int vc = enemyFlip ? (10 - c) : c;
            const float cx = bx + (vc + 0.5f) * cellSz;
            const float cy = by + (vr + 0.5f) * cellSz;
            const bool isDraggingThis = (draggingPawn == side);
            if (manualPawnPin[side] && !isDraggingThis) {
                Gdiplus::Pen pinPen(Gdiplus::Color(220, 34, 211, 238), 1.4f);
                pinPen.SetDashStyle(Gdiplus::DashStyleDash);
                g.DrawEllipse(&pinPen, cx - 8.5f, cy - 8.5f, 17.0f, 17.0f);
            }
            const BYTE alpha = isDraggingThis ? 85 : 255;
            Gdiplus::Color aFill(alpha, fill.GetR(), fill.GetG(), fill.GetB());
            Gdiplus::Color aRim(alpha, rim.GetR(), rim.GetG(), rim.GetB());
            Gdiplus::SolidBrush br(aFill);
            Gdiplus::Pen pen(aRim, 2.0f);
            g.FillEllipse(&br, cx - 6.5f, cy - 6.5f, 13.0f, 13.0f);
            g.DrawEllipse(&pen, cx - 6.5f, cy - 6.5f, 13.0f, 13.0f);
        };
        drawMiniPawn(1, curState.pR[1], curState.pC[1], Gdiplus::Color(255, 190, 18, 60), Gdiplus::Color(255, 253, 164, 175));
        drawMiniPawn(0, curState.pR[0], curState.pC[0], Gdiplus::Color(255, 202, 138, 4), Gdiplus::Color(255, 254, 240, 138));

        if (draggingPawn >= 0 && dragHoverR >= 0 && dragHoverC >= 0) {
            const int vr = enemyFlip ? (10 - dragHoverR) : dragHoverR;
            const int vc = enemyFlip ? (10 - dragHoverC) : dragHoverC;
            const bool blocked = (dragHoverR == curState.pR[draggingPawn ^ 1] && dragHoverC == curState.pC[draggingPawn ^ 1]);
            const Gdiplus::Color cellHiCol = blocked
                ? Gdiplus::Color(240, 244, 63, 94)
                : (draggingPawn == 1 ? Gdiplus::Color(240, 251, 113, 133) : Gdiplus::Color(240, 34, 211, 238));
            Gdiplus::Pen cellPen(cellHiCol, 2.0f);
            g.DrawRectangle(&cellPen, bx + vc * cellSz + 1.0f, by + vr * cellSz + 1.0f, cellSz - 2.0f, cellSz - 2.0f);

            const float cx = bx + (vc + 0.5f) * cellSz;
            const float cy = by + (vr + 0.5f) * cellSz;
            Gdiplus::SolidBrush dBr(draggingPawn == 1 ? Gdiplus::Color(235, 225, 29, 72) : Gdiplus::Color(235, 234, 179, 8));
            Gdiplus::Pen dPen(blocked ? Gdiplus::Color(255, 254, 205, 211) : Gdiplus::Color(255, 255, 255, 255), 2.2f);
            g.FillEllipse(&dBr, cx - 7.5f, cy - 7.5f, 15.0f, 15.0f);
            g.DrawEllipse(&dPen, cx - 7.5f, cy - 7.5f, 15.0f, 15.0f);
        }

        // Thread-safe copy of latest search info
        fog::SearchInfo infoCopy;
        int stmCopy = 0;
        bool okInfo = false;
        bool doneCopy = false;
        bool ponderCopy = false;
        std::chrono::steady_clock::time_point startCopy{};
        {
            std::lock_guard<std::mutex> lk(infoMtx);
            infoCopy = latestInfo;
            stmCopy = infoSideToMove;
            okInfo = hasInfo;
            doneCopy = searchComplete;
            ponderCopy = searchPondering;
            startCopy = searchStartTp;
        }

        // Active PV line inside Mini-Board & Card
        const int activePv = (okInfo && !infoCopy.lines.empty())
            ? std::clamp(selectedPvIdx, 0, static_cast<int>(infoCopy.lines.size()) - 1)
            : 0;
        if (hasAnalysis && curWinner < 0 && okInfo && !infoCopy.lines.empty()) {
            const auto& top = infoCopy.lines[activePv];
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
                Gdiplus::Pen ap(mCol, 2.8f);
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

        // Eval Bar (390..402)
        double evalNorm = 0.0;
        std::wstring evalText = L"+0.00";
        if (curWinner >= 0) {
            evalNorm = (curWinner == 0) ? (enemyFlip ? -1.0 : 1.0) : (enemyFlip ? 1.0 : -1.0);
            const bool winnerInPov = (enemyFlip ? (curWinner == 1) : (curWinner == 0));
            evalText = winnerInPov ? L"WIN" : L"LOSS";
        } else if (okInfo && !infoCopy.lines.empty()) {
            const auto& top = infoCopy.lines[activePv];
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
        const float barX = 14.0f, barY = 390.0f, barW = PANEL_W - 28.0f, barH = 12.0f;
        const float pct = std::clamp(0.5f + 0.46f * static_cast<float>(evalNorm), 0.04f, 0.96f);
        fillRoundRect(g, Gdiplus::RectF(barX, barY, barW, barH), 4.0f,
                      enemyFlip ? Gdiplus::Color(255, 234, 179, 8) : Gdiplus::Color(255, 225, 29, 72));
        fillRoundRect(g, Gdiplus::RectF(barX, barY, barW * pct, barH), 4.0f,
                      enemyFlip ? Gdiplus::Color(255, 225, 29, 72) : Gdiplus::Color(255, 234, 179, 8));
        Gdiplus::Pen midPen(Gdiplus::Color(220, 255, 255, 255), 1.5f);
        g.DrawLine(&midPen, barX + barW * 0.5f, barY - 1, barX + barW * 0.5f, barY + barH + 1);

        const int d0 = fog::bfsDist(curState, 0);
        const int d1 = fog::bfsDist(curState, 1);

        // #1 Best Move Card + Search Progress Bar (410..486)
        bool urgentThreat = (curWinner == 1) || (d1 == 1);
        if (!urgentThreat && curWinner < 0 && okInfo && !infoCopy.lines.empty()) {
            const auto& top = infoCopy.lines[activePv];
            const int p0Score = (stmCopy == 0) ? top.score : -top.score;
            const int p0Win = (stmCopy == 0) ? top.winInMoves : -top.winInMoves;
            urgentThreat = (top.isWinScore && p0Win < 0) || (!top.isWinScore && p0Score <= -200);
        }
        fillRoundRect(g, Gdiplus::RectF(14, 410, PANEL_W - 28, 76), 8.0f, Gdiplus::Color(255, 24, 26, 40));
        drawRoundRect(g, Gdiplus::RectF(14, 410, PANEL_W - 28, 76), 8.0f,
                      (stmCopy == 1 || urgentThreat) ? Gdiplus::Color(255, 225, 29, 72) : Gdiplus::Color(255, 234, 179, 8), 1.4f);

        Gdiplus::Font fTag(L"Segoe UI", 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fBest(L"Segoe UI", 20.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        std::wstring tagStr = (stmCopy == 1)
            ? (povMode == 2 ? L"#1 ENEMY BEST MOVE (THREAT)" : L"#1 RIVAL MOVE (WAITING TURN)")
            : L"#1 BEST MOVE (YOUR TURN)";
        const Gdiplus::SolidBrush* tagBr = (stmCopy == 1) ? &cCrim : &cGold;
        if (curWinner == 0) {
            tagStr = L"GOAL REACHED  |  YOU WIN!";
            tagBr = &cGold;
        } else if (curWinner == 1) {
            tagStr = L"GOAL REACHED  |  ENEMY WINS!";
            tagBr = &cCrim;
        } else if (activePv > 0) {
            tagStr = L"#" + std::to_wstring(activePv + 1) + L" LINE [PREVIEW]";
        } else if (hasAnalysis && okInfo && !infoCopy.lines.empty()) {
            const auto& top = infoCopy.lines[activePv];
            const int p0Score = (stmCopy == 0) ? top.score : -top.score;
            const int p0Win = (stmCopy == 0) ? top.winInMoves : -top.winInMoves;
            const bool enemyWinning = (top.isWinScore && p0Win < 0) || (!top.isWinScore && p0Score <= -200);
            const bool youWinning = (top.isWinScore && p0Win > 0) || (!top.isWinScore && p0Score >= 200);
            if (stmCopy == 0) {
                if (d1 == 1) {
                    tagStr = L"#1 BEST MOVE  |  ENEMY 1 STEP FROM WIN!";
                    tagBr = &cCrim;
                } else if (enemyWinning) {
                    tagStr = L"#1 BEST MOVE  |  ENEMY WINNING";
                    tagBr = &cCrim;
                } else if (youWinning) {
                    tagStr = L"#1 BEST MOVE  |  YOU WINNING";
                    tagBr = &cGold;
                }
            } else {
                if (d1 == 1) {
                    tagStr = L"#1 ENEMY THREAT  |  WINS IN 1!";
                    tagBr = &cCrim;
                } else if (enemyWinning) {
                    tagStr = L"#1 ENEMY THREAT  |  ENEMY WINNING";
                    tagBr = &cCrim;
                }
            }
        }
        drawTextClipped(g, tagStr, fTag, Gdiplus::RectF(24, 416, 274, 16), *tagBr);

        // Search status pill (LIVE / LOCKED / THINKING / PONDER)
        std::wstring sPill = L"IDLE";
        Gdiplus::Color pillBg(255, 42, 44, 62), pillFg(255, 160, 164, 190);
        double prog = 0.0;
        if (hasAnalysis && !paused && curWinner < 0) {
            if (ponderCopy) {
                sPill = L"PONDER";
                pillBg = Gdiplus::Color(255, 56, 30, 82);
                pillFg = Gdiplus::Color(255, 216, 180, 254);
                prog = 1.0;
            } else if (doneCopy && okInfo) {
                sPill = L"LOCKED";
                pillBg = Gdiplus::Color(255, 16, 72, 54);
                pillFg = Gdiplus::Color(255, 110, 231, 183);
                prog = 1.0;
            } else if (activeReqId > 0) {
                if (thinkMs <= 0) {
                    sPill = L"LIVE";
                    pillBg = Gdiplus::Color(255, 14, 78, 98);
                    pillFg = Gdiplus::Color(255, 103, 232, 249);
                    prog = okInfo ? std::clamp(infoCopy.depth / 12.0, 0.15, 0.96) : 0.12;
                } else {
                    sPill = L"THINKING";
                    pillBg = Gdiplus::Color(255, 86, 62, 16);
                    pillFg = Gdiplus::Color(255, 253, 224, 71);
                    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startCopy).count();
                    prog = std::clamp(ms / std::max(1, thinkMs), 0.05, 0.98);
                }
            }
        } else if (curWinner >= 0) {
            sPill = L"DONE";
            pillBg = (curWinner == 1) ? Gdiplus::Color(255, 110, 22, 46) : Gdiplus::Color(255, 16, 72, 54);
            pillFg = (curWinner == 1) ? Gdiplus::Color(255, 254, 205, 211) : Gdiplus::Color(255, 110, 231, 183);
            prog = 1.0;
        }
        fillRoundRect(g, Gdiplus::RectF(PANEL_W - 94, 415, 70, 18), 4.0f, pillBg);
        Gdiplus::SolidBrush pillTxtBr(pillFg);
        drawTextClipped(g, sPill, fBoldSmall, Gdiplus::RectF(PANEL_W - 94, 415, 70, 18), pillTxtBr, Gdiplus::StringAlignmentCenter);

        std::wstring bestLabel = hasAnalysis ? L"Waiting for board..." : L"Calibrate or drag pawns above";
        if (curWinner == 0) {
            bestLabel = L"You reached Goal Row (" + evalText + L")";
        } else if (curWinner == 1) {
            bestLabel = L"Enemy reached Goal Row (" + evalText + L")";
        } else if (hasAnalysis && okInfo && !infoCopy.lines.empty()) {
            bestLabel = utf8ToWide(infoCopy.lines[activePv].moveLabel) + L"  (" + evalText + L")";
        }
        const Gdiplus::SolidBrush* bestBr = (curWinner == 1 || stmCopy == 1 || urgentThreat) ? &cCrim : &cCyan;
        drawTextClipped(g, bestLabel, fBest, Gdiplus::RectF(24, 434, PANEL_W - 48, 26), *bestBr);

        std::wostringstream distStr;
        distStr << L"You: " << d0 << L" to go  |  Rival: " << d1 << L" to go";
        if (okInfo && curWinner < 0) {
            distStr << L"  |  d" << infoCopy.depth << L" (" << (infoCopy.nps / 1000) << L"k/s)";
        }
        drawTextClipped(g, distStr.str(), fSmall, Gdiplus::RectF(24, 462, PANEL_W - 48, 16), cMuted);

        // Progress bar along bottom of Best Move card
        fillRoundRect(g, Gdiplus::RectF(24, 480, PANEL_W - 48, 3), 1.5f, Gdiplus::Color(255, 36, 38, 56));
        if (prog > 0.0) {
            fillRoundRect(g, Gdiplus::RectF(24, 480, static_cast<float>((PANEL_W - 48) * prog), 3), 1.5f, pillFg);
        }

        // Top 3 Candidate Lines (494..582) — clickable to preview on Mini-Board & Board Overlay
        Gdiplus::Font fPv(L"Segoe UI", 11.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        for (int i = 0; i < 3; ++i) {
            const float ry = 494.0f + i * 29.0f;
            const bool isSel = (okInfo && i < static_cast<int>(infoCopy.lines.size()) && i == activePv);
            pvRowRects[i] = Gdiplus::RectF(14, ry, PANEL_W - 28, 25);
            const Gdiplus::Color rowBg = isSel ? Gdiplus::Color(255, 26, 36, 54) : Gdiplus::Color(255, 22, 23, 36);
            const Gdiplus::Color rowBorder = isSel
                ? (stmCopy == 1 ? Gdiplus::Color(255, 225, 29, 72) : Gdiplus::Color(255, 34, 211, 238))
                : Gdiplus::Color(255, 44, 46, 68);
            fillRoundRect(g, pvRowRects[i], 6.0f, rowBg);
            drawRoundRect(g, pvRowRects[i], 6.0f, rowBorder, isSel ? 1.4f : 1.0f);

            if (okInfo && i < static_cast<int>(infoCopy.lines.size())) {
                const auto& l = infoCopy.lines[i];
                std::wstring evStr;
                if (l.isWinScore) {
                    const int lp0Win = (stmCopy == 0) ? l.winInMoves : -l.winInMoves;
                    const int w = enemyFlip ? -lp0Win : lp0Win;
                    evStr = (w > 0 ? L"Win " : L"Loss ") + std::to_wstring(std::abs(w));
                } else {
                    const int lp0 = (stmCopy == 0) ? l.score : -l.score;
                    const double lev = (enemyFlip ? -lp0 : lp0) / 100.0;
                    wchar_t evBuf[24];
                    std::swprintf(evBuf, 24, L"%+.2f", lev);
                    evStr = evBuf;
                }
                std::wostringstream pvTxt;
                pvTxt << L"#" << (i + 1) << L" [" << evStr << L"] ";
                for (size_t k = 0; k < l.pvLabels.size() && k < 3; ++k) {
                    if (k) pvTxt << L" -> ";
                    pvTxt << utf8ToWide(l.pvLabels[k]);
                }
                drawTextClipped(g, pvTxt.str(), fPv, Gdiplus::RectF(22, ry, PANEL_W - 44, 25), isSel ? cWhite : cMuted);
            } else {
                drawTextClipped(g, L"-", fPv, Gdiplus::RectF(22, ry, PANEL_W - 44, 25), cMuted);
            }
        }

        // Pathways & State Overrides (588..650)
        addBtn(14, 588, 180, 26, L"You: " + utf8ToWide(fog::pathwayName(DUEL_PATHWAYS[p0PathIdx])), BTN_PATH_P0);
        addBtn(202, 588, 180, 26, L"Rival: " + utf8ToWide(fog::pathwayName(DUEL_PATHWAYS[p1PathIdx])), BTN_PATH_P1);

        addBtn(14, 620, 118, 26, manualPowerUsed[0] ? L"My Pwr: USED" : L"My Pwr: Ready", BTN_PWR_USED_0, manualPowerUsed[0]);
        addBtn(138, 620, 118, 26, manualPowerUsed[1] ? L"Opp Pwr: USED" : L"Opp Pwr: Ready", BTN_PWR_USED_1, manualPowerUsed[1]);
        const wchar_t* lawTxt = (manualLawOnRival == 1) ? L"Law: NoSeal"
                              : (manualLawOnRival == 2) ? L"Law: NoStep" : L"Law: None";
        addBtn(262, 620, 120, 26, lawTxt, BTN_LAW_CYCLE, manualLawOnRival > 0);

        // Think-Time + 2nd Arrow + Record Toggle (654..680)
        addBtn(14, 654, 72, 25, L"Live (Inf)", BTN_TIME_INF, thinkMs == 0);
        addBtn(91, 654, 54, 25, L"3.5s", BTN_TIME_3500, thinkMs == 3500);
        addBtn(150, 654, 54, 25, L"5.0s", BTN_TIME_5000, thinkMs == 5000);
        addBtn(209, 654, 82, 25, showSecondArrow ? L"#2: ON" : L"#2: OFF", BTN_TOGGLE_2ND, showSecondArrow);
        addBtn(296, 654, 86, 25, recordOverlayVisible ? L"Rec: ON" : L"Rec: OFF", BTN_RECORD_TOGGLE, recordOverlayVisible);

        // Action Buttons (688..718)
        addBtn(14, 688, 92, 28, L"Refresh (F6)", BTN_ANALYZE);
        addBtn(112, 688, 90, 28, paused ? L"Resume (F8)" : L"Pause (F8)", BTN_PAUSE, paused);
        addBtn(208, 688, 86, 28, L"Reset (F5)", BTN_RESET);
        addBtn(300, 688, 82, 28, L"Exit (F10)", BTN_EXIT, false, false, true);

        // Footer hint (722..740)
        drawTextClipped(g, L"Drag pawns  |  Click groove = wall  |  Right-click = decoy", fSmall,
                        Gdiplus::RectF(14, 720, PANEL_W - 28, 18), cMuted, Gdiplus::StringAlignmentCenter);
    }

    void renderPanel(HDC hdc) {
        HDC hMem = CreateCompatibleDC(hdc);
        HBITMAP hBmp = CreateCompatibleBitmap(hdc, PANEL_W, PANEL_H);
        HGDIOBJ old = SelectObject(hMem, hBmp);
        {
            Gdiplus::Graphics g(hMem);
            renderPanelToGraphics(g);
        }
        BitBlt(hdc, 0, 0, PANEL_W, PANEL_H, hMem, 0, 0, SRCCOPY);
        SelectObject(hMem, old);
        DeleteObject(hBmp);
        DeleteDC(hMem);
    }

    bool savePanelPreviewPNG(const std::wstring& outPath) {
        Gdiplus::Bitmap bmp(PANEL_W, PANEL_H, PixelFormat32bppARGB);
        {
            Gdiplus::Graphics g(&bmp);
            renderPanelToGraphics(g);
        }
        CLSID clsid{};
        if (getPngEncoderClsid(&clsid) < 0) return false;
        return bmp.Save(outPath.c_str(), &clsid, nullptr) == Gdiplus::Ok;
    }
};

static OverlayApp* g_app = nullptr;

inline int runPanelPreviewTest(const std::string& outPath) {
    GdiplusGuard gdip;
    if (!gdip.ok) return 1;
    OverlayApp app;
    app.calibrated = true;
    app.hasRel = true;
    app.targetTitle = "MuMu Player";
    app.p0PathIdx = 0; // DOOR
    app.p1PathIdx = 0; // DOOR
    app.curState.pathway[0] = static_cast<uint8_t>(fog::Pathway::DOOR);
    app.curState.pathway[1] = static_cast<uint8_t>(fog::Pathway::DOOR);
    app.curState.pR[0] = 5; app.curState.pC[0] = 5;
    app.curState.pR[1] = 9; app.curState.pC[1] = 4;
    app.manualPawnPin[1] = true;
    app.pinnedR[1] = 9; app.pinnedC[1] = 4;
    app.manualPowerUsed[0] = true;
    app.curState.powerUsed[0] = 1;
    app.curState = fog::applyMove(app.curState, fog::makeMove(fog::MoveKind::SEAL_H, 5, 6));
    app.curState = fog::applyMove(app.curState, fog::makeMove(fog::MoveKind::SEAL_H, 6, 5));
    app.curState = fog::applyMove(app.curState, fog::makeMove(fog::MoveKind::SEAL_H, 7, 4));
    app.curState = fog::applyMove(app.curState, fog::makeMove(fog::MoveKind::SEAL_V, 4, 5));
    app.curState.pR[0] = 5; app.curState.pC[0] = 5;
    app.curState.pR[1] = 9; app.curState.pC[1] = 4;
    app.curState.sideToMove = 0;
    fog::rebuildEdges(app.curState);
    app.stableObs.visionMs = 0.68;
    app.lastCaptureMs = 0.72;

    fog::SearchEngine eng;
    eng.startSearch(app.curState, 400, 3, 4, false, [&](const fog::SearchInfo& info, bool isFinal) {
        if (isFinal) {
            app.latestInfo = info;
            app.hasInfo = true;
            app.searchComplete = true;
            app.infoSideToMove = 0;
        }
    }, false);

    return app.savePanelPreviewPNG(utf8ToWide(outPath)) ? 0 : 1;
}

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
                    g_app->forceRefreshBoard(false);
                    break;
                case HK_ANALYZE_THREAT:
                    g_app->povMode = 2;
                    g_app->forceRefreshBoard(false);
                    break;
                case HK_RESET: g_app->resetMatch(); break;
                case HK_DEBUG_GRID: g_app->handleCommand(BTN_GRID); break;
                case HK_EXIT: PostQuitMessage(0); break;
            }
            return 0;

        case WM_MOUSEMOVE: {
            const int x = static_cast<int>(static_cast<short>(LOWORD(lp)));
            const int y = static_cast<int>(static_cast<short>(HIWORD(lp)));
            if (g_app->calibrating) {
                g_app->cursorX = x;
                g_app->cursorY = y;
                g_app->renderOverlay();
            } else if (g_app->adjustingCorners && g_app->dragCornerIdx >= 0) {
                g_app->calibCorners[g_app->dragCornerIdx] = {double(x), double(y)};
                g_app->H.fit(g_app->calibCorners);
                g_app->renderOverlay();
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const int x = static_cast<int>(static_cast<short>(LOWORD(lp)));
            const int y = static_cast<int>(static_cast<short>(HIWORD(lp)));
            if (g_app->calibrating) {
                g_app->finishCalibrationClick(x, y);
            } else if (g_app->adjustingCorners) {
                int best = -1;
                double bestD = 22.0;
                for (int i = 0; i < 4; ++i) {
                    double d = std::hypot(x - g_app->calibCorners[i].x, y - g_app->calibCorners[i].y);
                    if (d < bestD) { bestD = d; best = i; }
                }
                if (best >= 0) {
                    g_app->dragCornerIdx = best;
                    SetCapture(hwnd);
                    g_app->renderOverlay();
                }
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (g_app->adjustingCorners && g_app->dragCornerIdx >= 0) {
                g_app->dragCornerIdx = -1;
                ReleaseCapture();
                g_app->renderOverlay();
            }
            return 0;

        case WM_RBUTTONDOWN:
            if (g_app->calibrating) g_app->cancelCalibration();
            else if (g_app->adjustingCorners) g_app->toggleAdjustMode();
            return 0;

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (g_app->calibrating) g_app->cancelCalibration();
                else if (g_app->adjustingCorners) g_app->toggleAdjustMode();
            }
            return 0;

        case WM_TIMER:
            if (wp == TIMER_SCAN_ID) g_app->onScanTick();
            else if (wp == TIMER_TRACK_ID) g_app->syncCornersFromTargetWindow(false);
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
            if (g_app->draggingPawn >= 0) {
                const auto& mr = g_app->miniBoardRect;
                const float cellSz = mr.Width / 11.0f;
                const bool enemyFlip = (g_app->povMode == 2);
                const int vc = std::clamp(static_cast<int>(std::floor((x - mr.X) / cellSz)), 0, 10);
                const int vr = std::clamp(static_cast<int>(std::floor((y - mr.Y) / cellSz)), 0, 10);
                const int r = enemyFlip ? (10 - vr) : vr;
                const int c = enemyFlip ? (10 - vc) : vc;
                if (r != g_app->dragHoverR || c != g_app->dragHoverC) {
                    g_app->dragHoverR = r;
                    g_app->dragHoverC = c;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            bool needRepaint = false;
            bool newHovG = false;
            int gr = 0, gc = 0;
            bool gHoriz = true;
            if (g_app->miniBoardRect.Contains(x, y)) {
                const auto& mr = g_app->miniBoardRect;
                const float cellSz = mr.Width / 11.0f;
                const bool enemyFlip = (g_app->povMode == 2);
                auto pawnDist = [&](int side) -> float {
                    const int vr = enemyFlip ? (10 - g_app->curState.pR[side]) : g_app->curState.pR[side];
                    const int vc = enemyFlip ? (10 - g_app->curState.pC[side]) : g_app->curState.pC[side];
                    return std::hypot(x - (mr.X + (vc + 0.5f) * cellSz), y - (mr.Y + (vr + 0.5f) * cellSz));
                };
                if (std::min(pawnDist(0), pawnDist(1)) > cellSz * 0.72f) {
                    newHovG = g_app->hitTestMiniBoardGroove(x, y, gr, gc, gHoriz);
                }
            }
            if (newHovG != g_app->hoverGrooveValid ||
                (newHovG && (gr != g_app->hoverGrooveR || gc != g_app->hoverGrooveC || gHoriz != g_app->hoverGrooveHoriz))) {
                g_app->hoverGrooveValid = newHovG;
                g_app->hoverGrooveR = gr;
                g_app->hoverGrooveC = gc;
                g_app->hoverGrooveHoriz = gHoriz;
                needRepaint = true;
            }
            int hit = BTN_NONE;
            for (const auto& b : g_app->buttons) {
                if (b.rect.Contains(x, y)) { hit = b.id; break; }
            }
            if (hit != g_app->hoverBtnId) {
                g_app->hoverBtnId = hit;
                needRepaint = true;
            }
            if (needRepaint) InvalidateRect(hwnd, nullptr, FALSE);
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
            if (g_app->miniBoardRect.Contains(x, y)) {
                const auto& mr = g_app->miniBoardRect;
                const float cellSz = mr.Width / 11.0f;
                const bool enemyFlip = (g_app->povMode == 2);
                auto pawnCenterDist = [&](int side) -> float {
                    const int vr = enemyFlip ? (10 - g_app->curState.pR[side]) : g_app->curState.pR[side];
                    const int vc = enemyFlip ? (10 - g_app->curState.pC[side]) : g_app->curState.pC[side];
                    const float cx = mr.X + (vc + 0.5f) * cellSz;
                    const float cy = mr.Y + (vr + 0.5f) * cellSz;
                    return std::hypot(x - cx, y - cy);
                };
                const float d0 = pawnCenterDist(0);
                const float d1 = pawnCenterDist(1);
                if (std::min(d0, d1) <= cellSz * 0.72f) {
                    const int side = (d1 <= d0) ? 1 : 0;
                    g_app->draggingPawn = side;
                    g_app->dragHoverR = g_app->curState.pR[side];
                    g_app->dragHoverC = g_app->curState.pC[side];
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                int gr = 0, gc = 0;
                bool gHoriz = true;
                if (g_app->hitTestMiniBoardGroove(x, y, gr, gc, gHoriz)) {
                    g_app->toggleManualSeal(gr, gc, gHoriz);
                    return 0;
                }
            }
            for (int i = 0; i < 3; ++i) {
                if (g_app->pvRowRects[i].Contains(x, y)) {
                    bool okIdx = false;
                    {
                        std::lock_guard<std::mutex> lk(g_app->infoMtx);
                        okIdx = g_app->hasInfo && i < static_cast<int>(g_app->latestInfo.lines.size());
                    }
                    if (okIdx) {
                        g_app->selectedPvIdx = i;
                        g_app->refreshWindows();
                    }
                    return 0;
                }
            }
            if (y < 40.0f) {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (g_app->draggingPawn >= 0) {
                const int side = g_app->draggingPawn;
                const int r = g_app->dragHoverR;
                const int c = g_app->dragHoverC;
                g_app->draggingPawn = -1;
                g_app->dragHoverR = -1;
                g_app->dragHoverC = -1;
                ReleaseCapture();
                g_app->commitPawnDrag(side, r, c);
            }
            return 0;

        case WM_CAPTURECHANGED:
            if (g_app->draggingPawn >= 0) {
                g_app->draggingPawn = -1;
                g_app->dragHoverR = -1;
                g_app->dragHoverC = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_RBUTTONDOWN: {
            // Right-click a pinned pawn to unpin it, or right-click a Seal to toggle Spectator decoy status
            const float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            const float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            const auto& mr = g_app->miniBoardRect;
            if (mr.Contains(x, y)) {
                const float cellSz = mr.Width / 11.0f;
                const bool enemyFlip = (g_app->povMode == 2);
                for (int side : {1, 0}) {
                    if (!g_app->manualPawnPin[side]) continue;
                    const int vr = enemyFlip ? (10 - g_app->curState.pR[side]) : g_app->curState.pR[side];
                    const int vc = enemyFlip ? (10 - g_app->curState.pC[side]) : g_app->curState.pC[side];
                    const float cx = mr.X + (vc + 0.5f) * cellSz;
                    const float cy = mr.Y + (vr + 0.5f) * cellSz;
                    if (std::hypot(x - cx, y - cy) <= cellSz * 0.72f) {
                        g_app->manualPawnPin[side] = false;
                        g_app->lastCommittedSig.clear();
                        g_app->stableCount = 0;
                        g_app->onScanTick();
                        g_app->triggerSearch();
                        g_app->refreshWindows();
                        return 0;
                    }
                }
                const float vx = (x - mr.X) / cellSz;
                const float vy = (y - mr.Y) / cellSz;
                for (int i = 0; i < g_app->curState.sealCount; ++i) {
                    const auto& se = g_app->curState.sealList[i];
                    if (!se.active()) continue;
                    const auto sh = se.getShape();
                    if (sh == fog::SealShape::GIANT_H || sh == fog::SealShape::GIANT_V) continue;
                    const bool horiz = (sh == fog::SealShape::SEAL_H || sh == fog::SealShape::DECOY_H);
                    float cx = 0, cy = 0;
                    if (horiz) {
                        const int vr = enemyFlip ? (9 - se.r) : se.r;
                        const int vc = enemyFlip ? (9 - se.c) : se.c;
                        cx = vc + 1.0f;
                        cy = vr + 1.0f;
                    } else {
                        const int vr = enemyFlip ? (9 - se.r) : se.r;
                        const int vc = enemyFlip ? (9 - se.c) : se.c;
                        cx = vc + 1.0f;
                        cy = vr + 1.0f;
                    }
                    if (std::hypot(vx - cx, vy - cy) <= 1.2f) {
                        DecoyKey dk{se.r, se.c, horiz};
                        auto it = std::find(g_app->decoySeals.begin(), g_app->decoySeals.end(), dk);
                        if (it != g_app->decoySeals.end()) g_app->decoySeals.erase(it);
                        else g_app->decoySeals.push_back(dk);
                        g_app->applyOverridesAndReevaluate();
                        break;
                    }
                }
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

    // Spawn Control Panel cleanly on the RIGHT side of the work area (never blocking top-left sidebars)
    RECT workArea{0, 0, app.screenW, app.screenH};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int panelX = std::max<int>(workArea.left + 20, workArea.right - OverlayApp::PANEL_W - 24);
    const int panelY = std::max<int>(workArea.top + 20, workArea.top + ((workArea.bottom - workArea.top - OverlayApp::PANEL_H) / 2));

    app.panelHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        wcPanel.lpszClassName, L"Fog Labyrinth Control Panel",
        WS_POPUP | WS_VISIBLE,
        panelX, panelY, OverlayApp::PANEL_W, OverlayApp::PANEL_H,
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
    SetTimer(app.overlayHwnd, TIMER_TRACK_ID, 60, nullptr);
    if (app.calibrated && !app.paused) {
        app.lastAutoSnapTp = std::chrono::steady_clock::now();
        app.tryAutoSnapCorners(true);
    }
    app.refreshWindows();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(app.overlayHwnd, TIMER_SCAN_ID);
    KillTimer(app.overlayHwnd, TIMER_TRACK_ID);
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
        if (arg1 == "--test-autosnap" && argc >= 3) {
            return fog_overlay::runAutoSnapTest(argv[2], argc >= 4 ? argv[3] : "");
        }
        if (arg1 == "--render-panel-preview" && argc >= 3) {
            return fog_overlay::runPanelPreviewTest(argv[2]);
        }
        std::cerr << "Usage:\n"
                  << "  fog_overlay.exe\n"
                  << "  fog_overlay.exe --test-homography\n"
                  << "  fog_overlay.exe --test-image <path> <x0,y0,x1,y1,x2,y2,x3,y3>\n"
                  << "  fog_overlay.exe --test-autosnap <path>\n"
                  << "  fog_overlay.exe --render-panel-preview <out.png>\n";
        return 1;
    }

    HWND console = GetConsoleWindow();
    if (console) FreeConsole();
    return fog_overlay::runInteractiveOverlay();
}
