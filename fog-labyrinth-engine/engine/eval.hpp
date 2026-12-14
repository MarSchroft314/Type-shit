#pragma once

#include "board.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fog {

struct EvalTune {
    int sealW;
    int threatW;
};

inline const EvalTune& evalTune() {
    static const EvalTune t = [] {
        auto env = [](const char* name, int def) {
            const char* v = std::getenv(name);
            return (v && *v) ? std::atoi(v) : def;
        };
        return EvalTune{ env("FOG_SEAL_W", 185), env("FOG_THREAT_W", 4) };
    }();
    return t;
}

inline int pathwayPotential(const GameState& st, int p, int dOpp) {
    if (st.powerUsed[p] != 0) return 0;
    if (st.lawType[p] == static_cast<uint8_t>(LawType::NO_POWERS)) return 10;

    const int opp = p ^ 1;
    const Pathway pw = static_cast<Pathway>(st.pathway[p]);
    switch (pw) {
        case Pathway::NONE: return 0;
        case Pathway::DOOR: {
            int val = 70;
            int walls = 0;
            for (int i = 0; i < st.sealCount; ++i) {
                if (st.sealList[i].active() && !st.sealList[i].isDecoy()) ++walls;
            }
            val += std::min(4, walls) * 12;
            return val;
        }
        case Pathway::TYRANT:
            return 100;
        case Pathway::ERROR:
            return std::min<int>(2, st.seals[opp]) * 90;
        case Pathway::SUN: {
            int realWalls = 0;
            for (int i = 0; i < st.sealCount; ++i) {
                if (st.sealList[i].active() && !st.sealList[i].isDecoy()) ++realWalls;
            }
            return 55 + std::min(4, realWalls) * 18;
        }
        case Pathway::GIANT:
            return (st.rules.giantCostsSeal && st.seals[p] == 0) ? 0 : 120;
        case Pathway::EMPEROR: {
            int rot = 0;
            const int minR = st.rules.emperorLastTwoLanes ? 2 : 1;
            const int maxR = st.rules.emperorLastTwoLanes ? 7 : 8;
            for (int i = 0; i < st.sealCount; ++i) {
                const auto& se = st.sealList[i];
                if (se.active() && se.isTwoTile() && se.r >= minR && se.r <= maxR) ++rot;
            }
            return 55 + std::min(3, rot) * 15;
        }
        case Pathway::SPECTATOR:
            return 45;
        case Pathway::DEATH: {
            int ownTwo = 0;
            for (int i = 0; i < st.sealCount; ++i) {
                const auto& se = st.sealList[i];
                if (se.active() && se.isTwoTile() && se.owner() == p) ++ownTwo;
            }
            return ownTwo > 0 ? 110 : 35;
        }
        case Pathway::JUSTICIAR:
            return (dOpp <= 4 && dOpp > 1) ? 130 : 95;
        case Pathway::CHAINED:
            return 115;
        case Pathway::MOON:
            return 40;
        case Pathway::MOTHER:
            return 115;
    }
    return 0;
}

inline bool sealsAllowedFor(const GameState& st, int p) {
    if (st.seals[p] == 0 || st.sealCount >= MAX_SEALS_LIST) return false;
    if (st.lawTurns[p] > 0 && st.lawType[p] == static_cast<uint8_t>(LawType::NO_SEALS)) return false;
    if (st.chainedTurns[p] > 0 && st.rules.chainedBlocksAll) return false;
    return true;
}

// Evaluates the single strongest 2-tile wall placement side `p` has right now along `opp`'s shortest path.
// Returns net gain (opp_detour - self_detour) in steps, and outputs its slot coordinates.
inline int bestWallSlot(GameState& st, int p, const uint8_t oppMap[NUM_CELLS], int dOpp0, int dMe0,
                        int& outR, int& outC, bool& outHoriz) {
    outR = -1;
    outC = -1;
    outHoriz = true;
    if (!sealsAllowedFor(st, p) || dOpp0 <= 0 || dOpp0 >= 255) return 0;

    const int opp = p ^ 1;
    int r = st.pR[opp], c = st.pC[opp];
    const int goalR = (opp == 0) ? 0 : (GRID_N - 1);

    uint64_t seenH[2]{};
    uint64_t seenV[2]{};
    auto markSeen = [](uint64_t bits[2], int idx) -> bool {
        const uint64_t mask = 1ULL << (idx & 63);
        if (bits[idx >> 6] & mask) return false;
        bits[idx >> 6] |= mask;
        return true;
    };

    int bestNet = 0;
    auto testSlot = [&](bool horiz, int sr, int sc) {
        if (sr < 0 || sc < 0 || sr >= GRID_N - 1 || sc >= GRID_N - 1) return;
        const int idx = sr * (GRID_N - 1) + sc;
        if (!markSeen(horiz ? seenH : seenV, idx)) return;

        if (horiz) {
            if (st.hEdge[sr][sc] != 0 || st.hEdge[sr][sc + 1] != 0 || st.vCenter[sr][sc] != 0) return;
            st.hEdge[sr][sc] += 1;
            st.hEdge[sr][sc + 1] += 1;
            const int ndOpp = bfsDist(st, opp);
            if (ndOpp < 255 && (ndOpp - dOpp0) > bestNet) {
                const int ndMe = bfsDist(st, p);
                if (ndMe < 255) {
                    const int net = (ndOpp - dOpp0) - (ndMe - dMe0);
                    if (net > bestNet) {
                        bestNet = net;
                        outR = sr;
                        outC = sc;
                        outHoriz = true;
                    }
                }
            }
            st.hEdge[sr][sc] -= 1;
            st.hEdge[sr][sc + 1] -= 1;
        } else {
            if (st.vEdge[sr][sc] != 0 || st.vEdge[sr + 1][sc] != 0 || st.hCenter[sr][sc] != 0) return;
            st.vEdge[sr][sc] += 1;
            st.vEdge[sr + 1][sc] += 1;
            const int ndOpp = bfsDist(st, opp);
            if (ndOpp < 255 && (ndOpp - dOpp0) > bestNet) {
                const int ndMe = bfsDist(st, p);
                if (ndMe < 255) {
                    const int net = (ndOpp - dOpp0) - (ndMe - dMe0);
                    if (net > bestNet) {
                        bestNet = net;
                        outR = sr;
                        outC = sc;
                        outHoriz = false;
                    }
                }
            }
            st.vEdge[sr][sc] -= 1;
            st.vEdge[sr + 1][sc] -= 1;
        }
    };

    for (int step = 0; step < NUM_CELLS && r != goalR; ++step) {
        const int curIdx = cellIdx(r, c);
        const uint8_t d = oppMap[curIdx];
        if (d == 0 || d == 255) break;

        int nr = r, nc = c;
        bool stepped = false;
        if (r > 0 && st.hEdge[r - 1][c] == 0 && oppMap[curIdx - GRID_N] == d - 1) {
            nr = r - 1; nc = c; stepped = true;
        } else if (r < GRID_N - 1 && st.hEdge[r][c] == 0 && oppMap[curIdx + GRID_N] == d - 1) {
            nr = r + 1; nc = c; stepped = true;
        } else if (c > 0 && st.vEdge[r][c - 1] == 0 && oppMap[curIdx - 1] == d - 1) {
            nr = r; nc = c - 1; stepped = true;
        } else if (c < GRID_N - 1 && st.vEdge[r][c] == 0 && oppMap[curIdx + 1] == d - 1) {
            nr = r; nc = c + 1; stepped = true;
        }
        if (!stepped) break;

        if (nr != r) {
            const int sr = std::min(r, nr);
            testSlot(true, sr, c - 1);
            testSlot(true, sr, c);
        } else {
            const int sc = std::min(c, nc);
            testSlot(false, r - 1, sc);
            testSlot(false, r, sc);
        }
        r = nr;
        c = nc;
    }
    return bestNet;
}

// 2-wall greedy chain threat lookahead for side `p` (returns tenths of a step, 1 step = 10).
inline int wallThreat(GameState& st, int p, const uint8_t oppMap0[NUM_CELLS], int dOpp0, int dMe0) {
    if (!sealsAllowedFor(st, p)) return 0;

    int r1 = -1, c1 = -1;
    bool h1 = true;
    const int g1 = bestWallSlot(st, p, oppMap0, dOpp0, dMe0, r1, c1, h1);
    if (g1 <= 0 || r1 < 0) return 0;
    if (st.seals[p] <= 1 || st.sealCount + 1 >= MAX_SEALS_LIST) return g1 * 10;

    const int opp = p ^ 1;
    if (h1) {
        st.hEdge[r1][c1] += 1;
        st.hEdge[r1][c1 + 1] += 1;
        st.hCenter[r1][c1] += 1;
    } else {
        st.vEdge[r1][c1] += 1;
        st.vEdge[r1 + 1][c1] += 1;
        st.vCenter[r1][c1] += 1;
    }

    uint8_t oppMap1[NUM_CELLS];
    const int dOpp1 = bfsGoalMap(st, opp, oppMap1);
    const int dMe1 = bfsDist(st, p);
    int g2 = 0;
    if (dOpp1 < 255 && dMe1 < 255) {
        int r2 = -1, c2 = -1;
        bool h2 = true;
        g2 = bestWallSlot(st, p, oppMap1, dOpp1, dMe1, r2, c2, h2);
    }

    if (h1) {
        st.hEdge[r1][c1] -= 1;
        st.hEdge[r1][c1 + 1] -= 1;
        st.hCenter[r1][c1] -= 1;
    } else {
        st.vEdge[r1][c1] -= 1;
        st.vEdge[r1 + 1][c1] -= 1;
        st.vCenter[r1][c1] -= 1;
    }

    return g1 * 10 + (g2 > 0 ? g2 * 4 : 0);
}

// Static evaluation from sideToMove's perspective in centipawn-like units (100 ~= 1 step).
inline int evaluate(const GameState& st) {
    const int me = st.sideToMove;
    const int opp = me ^ 1;

    const int w = winnerOf(st);
    if (w == me) return WIN_SCORE;
    if (w == opp) return -WIN_SCORE;

    uint8_t mapMe[NUM_CELLS], mapOpp[NUM_CELLS];
    int exitsMe = 0, exitsOpp = 0;
    const int dMe = bfsGoalMap(st, me, mapMe, &exitsMe);
    const int dOpp = bfsGoalMap(st, opp, mapOpp, &exitsOpp);

    if (dMe >= 255 && dOpp >= 255) return 0;
    if (dMe >= 255) return -WIN_SCORE / 2;
    if (dOpp >= 255) return WIN_SCORE / 2;

    int score = (dOpp - dMe) * 100 + 48;

    // 1. High wall-in-hand economy + 2-wall chain threat lookahead
    const EvalTune& tune = evalTune();
    score += (int(st.seals[me]) - int(st.seals[opp])) * tune.sealW;
    if (st.seals[me] == 0 && dOpp <= 6) score -= 25;
    if (st.seals[opp] == 0 && dMe <= 6) score += 25;

    if (tune.threatW != 0 && (st.seals[me] > 0 || st.seals[opp] > 0)) {
        GameState work = st;
        const int thrMe = wallThreat(work, me, mapOpp, dOpp, dMe);
        const int thrOpp = wallThreat(work, opp, mapMe, dMe, dOpp);
        score += (thrMe - thrOpp) * tune.threatW;
    }

    // Face-to-face leap potential
    if (std::abs(int(st.pR[0]) - int(st.pR[1])) + std::abs(int(st.pC[0]) - int(st.pC[1])) == 1 &&
        edgeOpen(st, st.pR[0], st.pC[0], st.pR[1], st.pC[1])) {
        score += 18;
    }

    // Active restrictions
    if (st.chainedTurns[me] > 0) score -= (st.rules.chainedBlocksAll ? 95 : 70);
    if (st.chainedTurns[opp] > 0) score += (st.rules.chainedBlocksAll ? 95 : 70);

    auto lawPenalty = [&](int p, int dPlayer) -> int {
        if (st.lawTurns[p] == 0) return 0;
        const LawType lt = static_cast<LawType>(st.lawType[p]);
        if (lt == LawType::NO_STEPS) return 65 * int(st.lawTurns[p]);
        if (lt == LawType::NO_SEALS && st.seals[p] > 0) return (dPlayer <= 5 ? 45 : 30) * int(st.lawTurns[p]);
        if (lt == LawType::NO_POWERS && st.powerUsed[p] == 0) return 18 * int(st.lawTurns[p]);
        return 0;
    };
    score -= lawPenalty(me, dOpp);
    score += lawPenalty(opp, dMe);

    // Pathway potential
    score += pathwayPotential(st, me, dOpp);
    score -= pathwayPotential(st, opp, dMe);

    return score;
}

} // namespace fog
