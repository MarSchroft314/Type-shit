#pragma once

#include "types.hpp"
#include "zobrist.hpp"
#include <algorithm>
#include <array>
#include <sstream>
#include <utility>
#include <vector>

namespace fog {

inline int cellIdx(int r, int c) { return r * GRID_N + c; }

// Fast BFS from player's current cell to their goal row (0 for P0, 10 for P1).
// Returns shortest distance in steps, or 255 if no path exists.
inline int bfsDist(const GameState& st, int side) {
    const int goalR = (side == 0) ? 0 : (GRID_N - 1);
    const int startR = st.pR[side];
    const int startC = st.pC[side];
    if (startR == goalR) return 0;

    uint8_t dist[NUM_CELLS];
    std::memset(dist, 255, sizeof(dist));
    uint8_t q[NUM_CELLS];
    int head = 0, tail = 0;

    const int startIdx = cellIdx(startR, startC);
    dist[startIdx] = 0;
    q[tail++] = static_cast<uint8_t>(startIdx);

    while (head < tail) {
        const int cur = q[head++];
        const int r = cur / GRID_N;
        const int c = cur % GRID_N;
        const uint8_t nd = static_cast<uint8_t>(dist[cur] + 1);

        // North
        if (r > 0 && st.hEdge[r - 1][c] == 0) {
            if (r - 1 == goalR) return nd;
            const int nxt = cur - GRID_N;
            if (dist[nxt] == 255) {
                dist[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
        // South
        if (r < GRID_N - 1 && st.hEdge[r][c] == 0) {
            if (r + 1 == goalR) return nd;
            const int nxt = cur + GRID_N;
            if (dist[nxt] == 255) {
                dist[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
        // West
        if (c > 0 && st.vEdge[r][c - 1] == 0) {
            const int nxt = cur - 1;
            if (dist[nxt] == 255) {
                dist[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
        // East
        if (c < GRID_N - 1 && st.vEdge[r][c] == 0) {
            const int nxt = cur + 1;
            if (dist[nxt] == 255) {
                dist[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
    }
    return 255;
}

// Backward BFS from goal row to compute distance-to-goal for every cell,
// primary shortest path edges (for tactical Seal pruning), and exit count.
inline int bfsGoalMap(const GameState& st, int side, uint8_t distToGoal[NUM_CELLS], int* outExits = nullptr) {
    const int goalR = (side == 0) ? 0 : (GRID_N - 1);
    std::memset(distToGoal, 255, NUM_CELLS);
    uint8_t q[NUM_CELLS];
    int head = 0, tail = 0;

    for (int c = 0; c < GRID_N; ++c) {
        const int idx = cellIdx(goalR, c);
        distToGoal[idx] = 0;
        q[tail++] = static_cast<uint8_t>(idx);
    }

    while (head < tail) {
        const int cur = q[head++];
        const int r = cur / GRID_N;
        const int c = cur % GRID_N;
        const uint8_t nd = static_cast<uint8_t>(distToGoal[cur] + 1);

        if (r > 0 && st.hEdge[r - 1][c] == 0) {
            const int nxt = cur - GRID_N;
            if (distToGoal[nxt] == 255) {
                distToGoal[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
        if (r < GRID_N - 1 && st.hEdge[r][c] == 0) {
            const int nxt = cur + GRID_N;
            if (distToGoal[nxt] == 255) {
                distToGoal[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
        if (c > 0 && st.vEdge[r][c - 1] == 0) {
            const int nxt = cur - 1;
            if (distToGoal[nxt] == 255) {
                distToGoal[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
        if (c < GRID_N - 1 && st.vEdge[r][c] == 0) {
            const int nxt = cur + 1;
            if (distToGoal[nxt] == 255) {
                distToGoal[nxt] = nd;
                q[tail++] = static_cast<uint8_t>(nxt);
            }
        }
    }

    const int pIdx = cellIdx(st.pR[side], st.pC[side]);
    const int myDist = distToGoal[pIdx];

    if (outExits) {
        int exits = 0;
        if (myDist < 255 && myDist > 0) {
            const int r = st.pR[side], c = st.pC[side];
            if (r > 0 && st.hEdge[r - 1][c] == 0 && distToGoal[pIdx - GRID_N] == myDist - 1) ++exits;
            if (r < GRID_N - 1 && st.hEdge[r][c] == 0 && distToGoal[pIdx + GRID_N] == myDist - 1) ++exits;
            if (c > 0 && st.vEdge[r][c - 1] == 0 && distToGoal[pIdx - 1] == myDist - 1) ++exits;
            if (c < GRID_N - 1 && st.vEdge[r][c] == 0 && distToGoal[pIdx + 1] == myDist - 1) ++exits;
        }
        *outExits = exits;
    }
    return myDist;
}

inline int winnerOf(const GameState& st) {
    if (st.pR[0] == 0) return 0;
    if (st.pR[1] == GRID_N - 1) return 1;
    return -1;
}

inline bool canPlaceSealH(GameState& st, int r, int c) {
    if (r < 0 || r >= GRID_N - 1 || c < 0 || c >= GRID_N - 1) return false;
    if (st.hEdge[r][c] != 0 || st.hEdge[r][c + 1] != 0 || st.vCenter[r][c] != 0) return false;

    int touches = 0;
    // Left endpoint (r+1, c)
    if (c == 0 || st.hEdge[r][c - 1] > 0 || st.vEdge[r][c - 1] > 0 || st.vEdge[r + 1][c - 1] > 0) {
        ++touches;
    }
    // Midpoint (r+1, c+1)
    if (st.vEdge[r][c] > 0 || st.vEdge[r + 1][c] > 0) {
        ++touches;
    }
    // Right endpoint (r+1, c+2)
    if (c == GRID_N - 2 || st.hEdge[r][c + 2] > 0 || st.vEdge[r][c + 1] > 0 || st.vEdge[r + 1][c + 1] > 0) {
        ++touches;
    }
    if (touches <= 1) return true;

    st.hEdge[r][c] += 1;
    st.hEdge[r][c + 1] += 1;
    const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
    st.hEdge[r][c] -= 1;
    st.hEdge[r][c + 1] -= 1;
    return ok;
}

inline bool canPlaceSealV(GameState& st, int r, int c) {
    if (r < 0 || r >= GRID_N - 1 || c < 0 || c >= GRID_N - 1) return false;
    if (st.vEdge[r][c] != 0 || st.vEdge[r + 1][c] != 0 || st.hCenter[r][c] != 0) return false;

    int touches = 0;
    // Top endpoint
    if (r == 0 || st.vEdge[r - 1][c] > 0 || st.hEdge[r - 1][c] > 0 || st.hEdge[r - 1][c + 1] > 0) {
        ++touches;
    }
    // Midpoint
    if (st.hEdge[r][c] > 0 || st.hEdge[r][c + 1] > 0) {
        ++touches;
    }
    // Bottom endpoint
    if (r == GRID_N - 2 || st.vEdge[r + 2][c] > 0 || st.hEdge[r + 1][c] > 0 || st.hEdge[r + 1][c + 1] > 0) {
        ++touches;
    }
    if (touches <= 1) return true;

    st.vEdge[r][c] += 1;
    st.vEdge[r + 1][c] += 1;
    const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
    st.vEdge[r][c] -= 1;
    st.vEdge[r + 1][c] -= 1;
    return ok;
}

inline bool canPlaceGiantH(GameState& st, int r, int c) {
    if (r < 0 || r >= GRID_N - 1 || c < 0 || c > GRID_N - 4) return false;
    for (int k = 0; k < 4; ++k) {
        if (st.hEdge[r][c + k] != 0) return false;
    }
    for (int k = 0; k < 3; ++k) {
        if (st.vCenter[r][c + k] != 0) return false;
    }
    for (int k = 0; k < 4; ++k) st.hEdge[r][c + k] += 1;
    const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
    for (int k = 0; k < 4; ++k) st.hEdge[r][c + k] -= 1;
    return ok;
}

inline bool canPlaceGiantV(GameState& st, int r, int c) {
    if (r < 0 || r > GRID_N - 4 || c < 0 || c >= GRID_N - 1) return false;
    for (int k = 0; k < 4; ++k) {
        if (st.vEdge[r + k][c] != 0) return false;
    }
    for (int k = 0; k < 3; ++k) {
        if (st.hCenter[r + k][c] != 0) return false;
    }
    for (int k = 0; k < 4; ++k) st.vEdge[r + k][c] += 1;
    const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
    for (int k = 0; k < 4; ++k) st.vEdge[r + k][c] -= 1;
    return ok;
}

inline bool canRotateEmperor(GameState& st, int sealIdx) {
    if (sealIdx < 0 || sealIdx >= st.sealCount) return false;
    const SealEntry& se = st.sealList[sealIdx];
    if (!se.active() || !se.isTwoTile()) return false;
    const int r = se.r, c = se.c;
    const int minR = st.rules.emperorLastTwoLanes ? 2 : 1;
    const int maxR = st.rules.emperorLastTwoLanes ? 7 : 8;
    if (r < minR || r > maxR) return false;

    if (se.getShape() == SealShape::SEAL_H) {
        // Rotating H -> V at (r, c): check vEdge[r][c] and vEdge[r+1][c] are free
        if (st.vEdge[r][c] != 0 || st.vEdge[r + 1][c] != 0) return false;
        st.hEdge[r][c] -= 1;
        st.hEdge[r][c + 1] -= 1;
        st.vEdge[r][c] += 1;
        st.vEdge[r + 1][c] += 1;
        const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
        st.vEdge[r][c] -= 1;
        st.vEdge[r + 1][c] -= 1;
        st.hEdge[r][c] += 1;
        st.hEdge[r][c + 1] += 1;
        return ok;
    } else {
        if (st.hEdge[r][c] != 0 || st.hEdge[r][c + 1] != 0) return false;
        st.vEdge[r][c] -= 1;
        st.vEdge[r + 1][c] -= 1;
        st.hEdge[r][c] += 1;
        st.hEdge[r][c + 1] += 1;
        const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
        st.hEdge[r][c] -= 1;
        st.hEdge[r][c + 1] -= 1;
        st.vEdge[r][c] += 1;
        st.vEdge[r + 1][c] += 1;
        return ok;
    }
}

inline bool canPlaceMotherVine(GameState& st, int r, int gap) {
    if (r < 0 || r >= GRID_N - 1 || gap < 0 || gap >= GRID_N) return false;
    for (int c = 0; c < GRID_N; ++c) {
        if (c != gap) st.hEdge[r][c] += 1;
    }
    const bool ok = (bfsDist(st, 0) < 255) && (bfsDist(st, 1) < 255);
    for (int c = 0; c < GRID_N; ++c) {
        if (c != gap) st.hEdge[r][c] -= 1;
    }
    return ok;
}

// Helper: check if edge between adjacent (r1,c1) and (r2,c2) is open
inline bool edgeOpen(const GameState& st, int r1, int c1, int r2, int c2) {
    if (r2 < 0 || r2 >= GRID_N || c2 < 0 || c2 >= GRID_N) return false;
    if (r2 == r1 - 1 && c2 == c1) return st.hEdge[r1 - 1][c1] == 0;
    if (r2 == r1 + 1 && c2 == c1) return st.hEdge[r1][c1] == 0;
    if (c2 == c1 - 1 && r2 == r1) return st.vEdge[r1][c1 - 1] == 0;
    if (c2 == c1 + 1 && r2 == r1) return st.vEdge[r1][c1] == 0;
    return false;
}

// Clear any Spectator decoy Seals whose edge segment is crossed by a pawn moving from (r1,c1) to (r2,c2)
inline void clearDecoysOnEdge(GameState& st, int r1, int c1, int r2, int c2) {
    for (int i = 0; i < st.sealCount; ++i) {
        SealEntry& se = st.sealList[i];
        if (!se.active() || !se.isDecoy()) continue;
        if (se.getShape() == SealShape::DECOY_H && c1 == c2) {
            const int er = (r1 < r2) ? r1 : r2;
            if (std::abs(r1 - r2) == 1 && er == se.r && (c1 == se.c || c1 == se.c + 1)) {
                se.setActive(false);
            }
        } else if (se.getShape() == SealShape::DECOY_V && r1 == r2) {
            const int ec = (c1 < c2) ? c1 : c2;
            if (std::abs(c1 - c2) == 1 && ec == se.c && (r1 == se.r || r1 == se.r + 1)) {
                se.setActive(false);
            }
        }
    }
}

inline void generatePawnSteps(const GameState& st, int side, Move* out, int& count) {
    const int mr = st.pR[side], mc = st.pC[side];
    const int or_ = st.pR[side ^ 1], oc = st.pC[side ^ 1];
    static constexpr int DR[4] = {-1, 1, 0, 0};
    static constexpr int DC[4] = {0, 0, -1, 1};

    for (int d = 0; d < 4; ++d) {
        const int nr = mr + DR[d];
        const int nc = mc + DC[d];
        if (!edgeOpen(st, mr, mc, nr, nc)) continue;

        if (nr == or_ && nc == oc) {
            // Face-to-face: try straight leap
            const int jr = nr + DR[d];
            const int jc = nc + DC[d];
            if (edgeOpen(st, nr, nc, jr, jc)) {
                out[count++] = makeMove(MoveKind::STEP, jr, jc);
            } else {
                // Diagonal side-steps around rival
                if (DR[d] != 0) {
                    // Moving N or S, try W and E from rival
                    if (edgeOpen(st, nr, nc, nr, nc - 1)) out[count++] = makeMove(MoveKind::STEP, nr, nc - 1);
                    if (edgeOpen(st, nr, nc, nr, nc + 1)) out[count++] = makeMove(MoveKind::STEP, nr, nc + 1);
                } else {
                    // Moving W or E, try N and S from rival
                    if (edgeOpen(st, nr, nc, nr - 1, nc)) out[count++] = makeMove(MoveKind::STEP, nr - 1, nc);
                    if (edgeOpen(st, nr, nc, nr + 1, nc)) out[count++] = makeMove(MoveKind::STEP, nr + 1, nc);
                }
            }
        } else {
            out[count++] = makeMove(MoveKind::STEP, nr, nc);
        }
    }
}

// Generates legal moves.
// If prunedForSearch == true, restricts 2-tile Seals and wide-fanout powers (Giant/Mother/Moon/Spectator)
// to high-relevance tactical candidates so Alpha-Beta reaches deep plies cleanly.
// Set includeTwoTileSeals = false when generating focused Seal candidates separately in search.
inline int generateMoves(GameState& st, Move* out, bool prunedForSearch, bool includeTwoTileSeals = true) {
    if (winnerOf(st) != -1) return 0;

    int count = 0;
    const int side = st.sideToMove;
    const int opp = side ^ 1;
    const LawType law = static_cast<LawType>(st.lawType[side]);
    const bool chained = (st.chainedTurns[side] > 0);

    if (chained && st.rules.chainedBlocksAll) {
        out[count++] = makeMove(MoveKind::PASS, 0, 0);
        return count;
    }

    const bool stepsAllowed = !chained && (law != LawType::NO_STEPS);
    const bool sealsAllowed = (law != LawType::NO_SEALS) && (st.seals[side] > 0) && (st.sealCount < MAX_SEALS_LIST);
    const bool powerAllowed = (law != LawType::NO_POWERS) && (st.powerUsed[side] == 0) &&
                              (static_cast<Pathway>(st.pathway[side]) != Pathway::NONE);

    // 1. Pawn Steps
    if (stepsAllowed) {
        generatePawnSteps(st, side, out, count);
    }

    // Precompute opponent's shortest-path cells/distMap when pruning inside search
    uint8_t oppDistMap[NUM_CELLS]{};
    bool oppOnPath[NUM_CELLS]{};
    int oppDist = 0;
    if (prunedForSearch && (sealsAllowed || powerAllowed)) {
        oppDist = bfsGoalMap(st, opp, oppDistMap);
        // Trace one shortest path + mark cells adjacent to shortest-path transitions
        int curR = st.pR[opp], curC = st.pC[opp];
        const int goalR = (opp == 0) ? 0 : (GRID_N - 1);
        for (int step = 0; step < GRID_N * GRID_N && curR != goalR; ++step) {
            const int curIdx = cellIdx(curR, curC);
            oppOnPath[curIdx] = true;
            const uint8_t d = oppDistMap[curIdx];
            if (d == 255) break;
            if (curR > 0 && st.hEdge[curR - 1][curC] == 0 && oppDistMap[curIdx - GRID_N] == d - 1) { --curR; continue; }
            if (curR < GRID_N - 1 && st.hEdge[curR][curC] == 0 && oppDistMap[curIdx + GRID_N] == d - 1) { ++curR; continue; }
            if (curC > 0 && st.vEdge[curR][curC - 1] == 0 && oppDistMap[curIdx - 1] == d - 1) { --curC; continue; }
            if (curC < GRID_N - 1 && st.vEdge[curR][curC] == 0 && oppDistMap[curIdx + 1] == d - 1) { ++curC; continue; }
            break;
        }
        oppOnPath[cellIdx(curR, curC)] = true;
    }

    // 2. Seals (2-tile)
    if (sealsAllowed && includeTwoTileSeals) {
        const int mr = st.pR[side], mc = st.pC[side];
        const int or_ = st.pR[opp], oc = st.pC[opp];

        for (int r = 0; r < GRID_N - 1; ++r) {
            for (int c = 0; c < GRID_N - 1; ++c) {
                if (prunedForSearch) {
                    bool relH = false, relV = false;
                    // Near either pawn (Chebyshev <= 2)
                    const bool nearOpp = (std::abs(r - or_) <= 2 && std::abs(c - oc) <= 2);
                    const bool nearMe  = (std::abs(r - mr) <= 2 && std::abs(c - mc) <= 2);
                    const bool nearP   = nearOpp || nearMe;
                    // On opponent's shortest path cells
                    const bool onOppPath = oppOnPath[cellIdx(r, c)] || oppOnPath[cellIdx(r, c + 1)] ||
                                           oppOnPath[cellIdx(r + 1, c)] || oppOnPath[cellIdx(r + 1, c + 1)];
                    // Extends existing walls (within 3 rows/cols of either pawn or on path),
                    // or anchors to board border when near a pawn or path
                    const bool rowNear = (std::abs(r - or_) <= 3) || (std::abs(r - mr) <= 3);
                    const bool colNear = (std::abs(c - oc) <= 3) || (std::abs(c - mc) <= 3);
                    const bool adjWallH = (c > 0 && st.hEdge[r][c - 1] > 0) || (c + 2 < GRID_N && st.hEdge[r][c + 2] > 0) ||
                                          st.vEdge[r][c] > 0 || st.vEdge[r + 1][c] > 0 ||
                                          (c > 0 && (st.vEdge[r][c - 1] > 0 || st.vEdge[r + 1][c - 1] > 0)) ||
                                          st.vEdge[r][c + 1] > 0 || st.vEdge[r + 1][c + 1] > 0;
                    const bool adjWallV = (r > 0 && st.vEdge[r - 1][c] > 0) || (r + 2 < GRID_N && st.vEdge[r + 2][c] > 0) ||
                                          st.hEdge[r][c] > 0 || st.hEdge[r][c + 1] > 0 ||
                                          (r > 0 && (st.hEdge[r - 1][c] > 0 || st.hEdge[r - 1][c + 1] > 0)) ||
                                          st.hEdge[r + 1][c] > 0 || st.hEdge[r + 1][c + 1] > 0;
                    const bool touchesH = (rowNear && adjWallH) || ((nearP || onOppPath) && (c == 0 || c == GRID_N - 2));
                    const bool touchesV = (colNear && adjWallV) || ((nearP || onOppPath) && (r == 0 || r == GRID_N - 2));

                    relH = nearP || onOppPath || touchesH;
                    relV = nearP || onOppPath || touchesV;

                    if (relH && canPlaceSealH(st, r, c)) {
                        out[count++] = makeMove(MoveKind::SEAL_H, r, c);
                    }
                    if (relV && canPlaceSealV(st, r, c)) {
                        out[count++] = makeMove(MoveKind::SEAL_V, r, c);
                    }
                } else {
                    if (canPlaceSealH(st, r, c)) out[count++] = makeMove(MoveKind::SEAL_H, r, c);
                    if (canPlaceSealV(st, r, c)) out[count++] = makeMove(MoveKind::SEAL_V, r, c);
                }
            }
        }
    }

    // 3. Pathway Powers
    if (powerAllowed) {
        const Pathway pw = static_cast<Pathway>(st.pathway[side]);
        const int mr = st.pR[side], mc = st.pC[side];
        const int or_ = st.pR[opp], oc = st.pC[opp];
        static constexpr int DR[4] = {-1, 1, 0, 0};
        static constexpr int DC[4] = {0, 0, -1, 1};

        switch (pw) {
            case Pathway::DOOR: {
                for (int d = 0; d < 4; ++d) {
                    const int nr = mr + DR[d];
                    const int nc = mc + DC[d];
                    if (nr < 0 || nr >= GRID_N || nc < 0 || nc >= GRID_N) continue;
                    // Never onto last two lanes
                    if (side == 0 && nr <= 1) continue;
                    if (side == 1 && nr >= GRID_N - 2) continue;
                    // Must step straight THROUGH a Seal (edge is blocked) onto empty tile
                    if (!edgeOpen(st, mr, mc, nr, nc) && !(nr == or_ && nc == oc)) {
                        out[count++] = makeMove(MoveKind::PWR_DOOR, nr, nc);
                    }
                }
                break;
            }
            case Pathway::TYRANT: {
                for (int d = 0; d < 4; ++d) {
                    const int r1 = mr + DR[d], c1 = mc + DC[d];
                    const int r2 = mr + 2 * DR[d], c2 = mc + 2 * DC[d];
                    if (r2 < 0 || r2 >= GRID_N || c2 < 0 || c2 >= GRID_N) continue;
                    if (edgeOpen(st, mr, mc, r1, c1) && !(r1 == or_ && c1 == oc) &&
                        edgeOpen(st, r1, c1, r2, c2) && !(r2 == or_ && c2 == oc)) {
                        out[count++] = makeMove(MoveKind::PWR_TYRANT, r2, c2);
                    }
                }
                break;
            }
            case Pathway::ERROR: {
                if (!prunedForSearch || st.seals[opp] > 0) {
                    out[count++] = makeMove(MoveKind::PWR_ERROR, 0, 0);
                }
                break;
            }
            case Pathway::SUN: {
                for (int i = 0; i < st.sealCount; ++i) {
                    if (st.sealList[i].active()) {
                        out[count++] = makeMove(MoveKind::PWR_SUN, i, 0);
                    }
                }
                break;
            }
            case Pathway::GIANT: {
                if ((!st.rules.giantCostsSeal || st.seals[side] > 0) && st.sealCount < MAX_SEALS_LIST) {
                    for (int r = 0; r < GRID_N - 1; ++r) {
                        for (int c = 0; c <= GRID_N - 4; ++c) {
                            if (prunedForSearch) {
                                const bool nearOpp = (std::abs(r - or_) <= 2 && oc >= c - 1 && oc <= c + 4);
                                const bool cutsPath = oppOnPath[cellIdx(r, c)] || oppOnPath[cellIdx(r, c + 1)] ||
                                                      oppOnPath[cellIdx(r, c + 2)] || oppOnPath[cellIdx(r, c + 3)];
                                if (!nearOpp && !cutsPath) continue;
                            }
                            if (canPlaceGiantH(st, r, c)) out[count++] = makeMove(MoveKind::PWR_GIANT_H, r, c);
                        }
                    }
                    for (int r = 0; r <= GRID_N - 4; ++r) {
                        for (int c = 0; c < GRID_N - 1; ++c) {
                            if (prunedForSearch) {
                                const bool nearOpp = (std::abs(c - oc) <= 2 && or_ >= r - 1 && or_ <= r + 4);
                                const bool cutsPath = oppOnPath[cellIdx(r, c)] || oppOnPath[cellIdx(r + 1, c)] ||
                                                      oppOnPath[cellIdx(r + 2, c)] || oppOnPath[cellIdx(r + 3, c)];
                                if (!nearOpp && !cutsPath) continue;
                            }
                            if (canPlaceGiantV(st, r, c)) out[count++] = makeMove(MoveKind::PWR_GIANT_V, r, c);
                        }
                    }
                }
                break;
            }
            case Pathway::EMPEROR: {
                for (int i = 0; i < st.sealCount; ++i) {
                    if (canRotateEmperor(st, i)) {
                        out[count++] = makeMove(MoveKind::PWR_EMPEROR, i, 0);
                    }
                }
                break;
            }
            case Pathway::SPECTATOR: {
                if (st.sealCount < MAX_SEALS_LIST) {
                    if (!prunedForSearch) {
                        for (int r = 0; r < GRID_N - 1; ++r) {
                            for (int c = 0; c < GRID_N - 1; ++c) {
                                if (st.hEdge[r][c] == 0 && st.hEdge[r][c + 1] == 0 && st.vCenter[r][c] == 0) {
                                    out[count++] = makeMove(MoveKind::PWR_SPECTATOR_H, r, c);
                                }
                                if (st.vEdge[r][c] == 0 && st.vEdge[r + 1][c] == 0 && st.hCenter[r][c] == 0) {
                                    out[count++] = makeMove(MoveKind::PWR_SPECTATOR_V, r, c);
                                }
                            }
                        }
                    } else {
                        // In perfect-info search, only try 1-2 decoy candidates near opponent so search stays focused
                        int r = std::clamp(or_ - (opp == 0 ? 1 : 0), 0, GRID_N - 2);
                        int c = std::clamp(oc, 0, GRID_N - 2);
                        if (st.hEdge[r][c] == 0 && st.hEdge[r][c + 1] == 0 && st.vCenter[r][c] == 0) {
                            out[count++] = makeMove(MoveKind::PWR_SPECTATOR_H, r, c);
                        }
                    }
                }
                break;
            }
            case Pathway::DEATH: {
                for (int i = 0; i < st.sealCount; ++i) {
                    const auto& se = st.sealList[i];
                    if (se.active() && se.isTwoTile() && se.owner() == side) {
                        out[count++] = makeMove(MoveKind::PWR_DEATH, i, 0);
                    }
                }
                break;
            }
            case Pathway::JUSTICIAR: {
                const int dOpp = prunedForSearch ? oppDist : bfsDist(st, opp);
                out[count++] = makeMove(MoveKind::PWR_JUSTICIAR, static_cast<int>(LawType::NO_SEALS), 0);
                if (dOpp > 1) {
                    out[count++] = makeMove(MoveKind::PWR_JUSTICIAR, static_cast<int>(LawType::NO_STEPS), 0);
                    if (!prunedForSearch || st.powerUsed[opp] == 0) {
                        out[count++] = makeMove(MoveKind::PWR_JUSTICIAR, static_cast<int>(LawType::NO_POWERS), 0);
                    }
                }
                break;
            }
            case Pathway::CHAINED: {
                out[count++] = makeMove(MoveKind::PWR_CHAINED, 0, 0);
                break;
            }
            case Pathway::MOON: {
                if (!prunedForSearch) {
                    for (int r = 1; r < GRID_N - 1; ++r) {
                        for (int c = 1; c < GRID_N - 1; ++c) {
                            out[count++] = makeMove(MoveKind::PWR_MOON, r, c);
                        }
                    }
                } else {
                    int r = std::clamp(mr, 1, GRID_N - 2);
                    int c = std::clamp(mc, 1, GRID_N - 2);
                    out[count++] = makeMove(MoveKind::PWR_MOON, r, c);
                }
                break;
            }
            case Pathway::MOTHER: {
                if (!prunedForSearch) {
                    for (int r = 0; r < GRID_N - 1; ++r) {
                        for (int gap = 0; gap < GRID_N; ++gap) {
                            if (canPlaceMotherVine(st, r, gap)) {
                                out[count++] = makeMove(MoveKind::PWR_MOTHER, r, gap);
                            }
                        }
                    }
                } else {
                    // Focus on rows right in front of opponent, with gaps on the far edge from opponent
                    const int rCand[2] = {
                        std::clamp(opp == 0 ? or_ - 1 : or_, 0, GRID_N - 2),
                        std::clamp(opp == 0 ? 1 : GRID_N - 3, 0, GRID_N - 2)
                    };
                    const int gCand[3] = {0, GRID_N - 1, (oc < 5 ? GRID_N - 1 : 0)};
                    for (int ri = 0; ri < 2; ++ri) {
                        if (ri == 1 && rCand[1] == rCand[0]) continue;
                        for (int gi = 0; gi < 3; ++gi) {
                            if (gi == 2 && (gCand[2] == gCand[0] || gCand[2] == gCand[1])) continue;
                            if (canPlaceMotherVine(st, rCand[ri], gCand[gi])) {
                                out[count++] = makeMove(MoveKind::PWR_MOTHER, rCand[ri], gCand[gi]);
                            }
                        }
                    }
                }
                break;
            }
            case Pathway::NONE:
                break;
        }
    }

    if (count == 0) {
        out[count++] = makeMove(MoveKind::PASS, 0, 0);
    }
    return count;
}

inline void addSealEdges(GameState& st, const SealEntry& se, int delta) {
    switch (se.getShape()) {
        case SealShape::SEAL_H:
            st.hEdge[se.r][se.c] += delta;
            st.hEdge[se.r][se.c + 1] += delta;
            st.hCenter[se.r][se.c] += delta;
            break;
        case SealShape::SEAL_V:
            st.vEdge[se.r][se.c] += delta;
            st.vEdge[se.r + 1][se.c] += delta;
            st.vCenter[se.r][se.c] += delta;
            break;
        case SealShape::GIANT_H:
            for (int k = 0; k < 4; ++k) st.hEdge[se.r][se.c + k] += delta;
            for (int k = 0; k < 3; ++k) st.hCenter[se.r][se.c + k] += delta;
            break;
        case SealShape::GIANT_V:
            for (int k = 0; k < 4; ++k) st.vEdge[se.r + k][se.c] += delta;
            for (int k = 0; k < 3; ++k) st.vCenter[se.r + k][se.c] += delta;
            break;
        case SealShape::DECOY_H:
        case SealShape::DECOY_V:
            break;
    }
}

inline GameState applyMove(const GameState& prev, Move m) {
    GameState st = prev;
    if (st.hash == 0) st.hash = computeHash(st);
    const int side = st.sideToMove;
    const int opp = side ^ 1;
    const MoveKind k = moveKind(m);
    const int a = moveA(m);
    const int b = moveB(m);

    const bool fastHash = !isPowerMove(m) && k != MoveKind::PASS &&
                          !prev.vines[0].active && !prev.vines[1].active &&
                          !prev.fogs[0].active && !prev.fogs[1].active;

    int newlyCreatedVine = -1;
    int newlyCreatedFog = -1;

    switch (k) {
        case MoveKind::STEP: {
            const int oldR = st.pR[side], oldC = st.pC[side];
            if (std::abs(a - oldR) + std::abs(b - oldC) == 1) {
                clearDecoysOnEdge(st, oldR, oldC, a, b);
            }
            st.pR[side] = static_cast<uint8_t>(a);
            st.pC[side] = static_cast<uint8_t>(b);
            break;
        }
        case MoveKind::SEAL_H: {
            st.seals[side] -= 1;
            SealEntry se{};
            se.shape = static_cast<uint8_t>(SealShape::SEAL_H);
            se.r = static_cast<uint8_t>(a);
            se.c = static_cast<uint8_t>(b);
            se.setActive(true);
            se.setOwner(side);
            addSealEdges(st, se, +1);
            st.sealList[st.sealCount++] = se;
            break;
        }
        case MoveKind::SEAL_V: {
            st.seals[side] -= 1;
            SealEntry se{};
            se.shape = static_cast<uint8_t>(SealShape::SEAL_V);
            se.r = static_cast<uint8_t>(a);
            se.c = static_cast<uint8_t>(b);
            se.setActive(true);
            se.setOwner(side);
            addSealEdges(st, se, +1);
            st.sealList[st.sealCount++] = se;
            break;
        }
        case MoveKind::PWR_DOOR: {
            st.powerUsed[side] = 1;
            clearDecoysOnEdge(st, st.pR[side], st.pC[side], a, b);
            st.pR[side] = static_cast<uint8_t>(a);
            st.pC[side] = static_cast<uint8_t>(b);
            break;
        }
        case MoveKind::PWR_TYRANT: {
            st.powerUsed[side] = 1;
            const int midR = (st.pR[side] + a) / 2;
            const int midC = (st.pC[side] + b) / 2;
            clearDecoysOnEdge(st, st.pR[side], st.pC[side], midR, midC);
            clearDecoysOnEdge(st, midR, midC, a, b);
            st.pR[side] = static_cast<uint8_t>(a);
            st.pC[side] = static_cast<uint8_t>(b);
            break;
        }
        case MoveKind::PWR_ERROR: {
            st.powerUsed[side] = 1;
            const uint8_t stolen = std::min<uint8_t>(2, st.seals[opp]);
            st.seals[opp] -= stolen;
            st.seals[side] += stolen;
            break;
        }
        case MoveKind::PWR_SUN: {
            st.powerUsed[side] = 1;
            if (a >= 0 && a < st.sealCount && st.sealList[a].active()) {
                addSealEdges(st, st.sealList[a], -1);
                st.sealList[a].setActive(false);
            }
            break;
        }
        case MoveKind::PWR_GIANT_H: {
            st.powerUsed[side] = 1;
            if (st.rules.giantCostsSeal && st.seals[side] > 0) st.seals[side] -= 1;
            SealEntry se{};
            se.shape = static_cast<uint8_t>(SealShape::GIANT_H);
            se.r = static_cast<uint8_t>(a);
            se.c = static_cast<uint8_t>(b);
            se.setActive(true);
            se.setOwner(side);
            addSealEdges(st, se, +1);
            st.sealList[st.sealCount++] = se;
            break;
        }
        case MoveKind::PWR_GIANT_V: {
            st.powerUsed[side] = 1;
            if (st.rules.giantCostsSeal && st.seals[side] > 0) st.seals[side] -= 1;
            SealEntry se{};
            se.shape = static_cast<uint8_t>(SealShape::GIANT_V);
            se.r = static_cast<uint8_t>(a);
            se.c = static_cast<uint8_t>(b);
            se.setActive(true);
            se.setOwner(side);
            addSealEdges(st, se, +1);
            st.sealList[st.sealCount++] = se;
            break;
        }
        case MoveKind::PWR_EMPEROR: {
            st.powerUsed[side] = 1;
            if (a >= 0 && a < st.sealCount && st.sealList[a].active() && st.sealList[a].isTwoTile()) {
                SealEntry& se = st.sealList[a];
                addSealEdges(st, se, -1);
                se.shape = static_cast<uint8_t>(
                    se.getShape() == SealShape::SEAL_H ? SealShape::SEAL_V : SealShape::SEAL_H
                );
                addSealEdges(st, se, +1);
            }
            break;
        }
        case MoveKind::PWR_SPECTATOR_H: {
            st.powerUsed[side] = 1;
            SealEntry se{};
            se.shape = static_cast<uint8_t>(SealShape::DECOY_H);
            se.r = static_cast<uint8_t>(a);
            se.c = static_cast<uint8_t>(b);
            se.setActive(true);
            se.setOwner(side);
            st.sealList[st.sealCount++] = se;
            break;
        }
        case MoveKind::PWR_SPECTATOR_V: {
            st.powerUsed[side] = 1;
            SealEntry se{};
            se.shape = static_cast<uint8_t>(SealShape::DECOY_V);
            se.r = static_cast<uint8_t>(a);
            se.c = static_cast<uint8_t>(b);
            se.setActive(true);
            se.setOwner(side);
            st.sealList[st.sealCount++] = se;
            break;
        }
        case MoveKind::PWR_DEATH: {
            st.powerUsed[side] = 1;
            if (a >= 0 && a < st.sealCount && st.sealList[a].active() && st.sealList[a].isTwoTile()) {
                addSealEdges(st, st.sealList[a], -1);
                st.sealList[a].setActive(false);
                st.seals[side] += 1;
            }
            break;
        }
        case MoveKind::PWR_JUSTICIAR: {
            st.powerUsed[side] = 1;
            st.lawType[opp] = static_cast<uint8_t>(a);
            st.lawTurns[opp] = 2;
            break;
        }
        case MoveKind::PWR_CHAINED: {
            st.powerUsed[side] = 1;
            st.chainedTurns[opp] = 1;
            break;
        }
        case MoveKind::PWR_MOON: {
            st.powerUsed[side] = 1;
            st.fogs[side] = {1, static_cast<uint8_t>(a), static_cast<uint8_t>(b), 6};
            newlyCreatedFog = side;
            break;
        }
        case MoveKind::PWR_MOTHER: {
            st.powerUsed[side] = 1;
            st.vines[side] = {1, static_cast<uint8_t>(a), static_cast<uint8_t>(b), 4};
            for (int c = 0; c < GRID_N; ++c) {
                if (c != b) st.hEdge[a][c] += 1;
            }
            newlyCreatedVine = side;
            break;
        }
        case MoveKind::PASS:
            break;
    }

    // Consume side's active law / chained turns after taking their turn
    if (st.lawTurns[side] > 0) {
        st.lawTurns[side] -= 1;
        if (st.lawTurns[side] == 0) st.lawType[side] = 0;
    }
    if (st.chainedTurns[side] > 0) {
        st.chainedTurns[side] = 0;
    }

    // Tick down existing Mother vines & Moon fogs (excluding ones placed this turn)
    for (int i = 0; i < 2; ++i) {
        if (st.vines[i].active && i != newlyCreatedVine) {
            st.vines[i].ttl -= 1;
            if (st.vines[i].ttl == 0) {
                for (int c = 0; c < GRID_N; ++c) {
                    if (c != st.vines[i].gap && st.hEdge[st.vines[i].r][c] > 0) {
                        st.hEdge[st.vines[i].r][c] -= 1;
                    }
                }
                st.vines[i].active = 0;
            }
        }
        if (st.fogs[i].active && i != newlyCreatedFog) {
            st.fogs[i].ttl -= 1;
            if (st.fogs[i].ttl == 0) {
                st.fogs[i].active = 0;
            }
        }
    }

    st.sideToMove = static_cast<uint8_t>(opp);
    st.plyCount += 1;

    if (fastHash) {
        const auto& z = zobrist();
        uint64_t h = st.hash ^ z.sideToMove;
        if (k == MoveKind::STEP) {
            h ^= z.pawn[side][prev.pR[side] * GRID_N + prev.pC[side]];
            h ^= z.pawn[side][st.pR[side] * GRID_N + st.pC[side]];
        } else if (k == MoveKind::SEAL_H) {
            h ^= z.seals[side][std::min<int>(prev.seals[side], 25)];
            h ^= z.seals[side][std::min<int>(st.seals[side], 25)];
            h ^= z.hEdge[a][b][1];
            h ^= z.hEdge[a][b + 1][1];
            h ^= z.hCenter[a][b][1];
        } else if (k == MoveKind::SEAL_V) {
            h ^= z.seals[side][std::min<int>(prev.seals[side], 25)];
            h ^= z.seals[side][std::min<int>(st.seals[side], 25)];
            h ^= z.vEdge[a][b][1];
            h ^= z.vEdge[a + 1][b][1];
            h ^= z.vCenter[a][b][1];
        }
        if (prev.lawTurns[side] > 0) {
            h ^= z.law[side][std::min<int>(prev.lawType[side], 3)][std::min<int>(prev.lawTurns[side], 3)];
            h ^= z.law[side][std::min<int>(st.lawType[side], 3)][std::min<int>(st.lawTurns[side], 3)];
        }
        if (prev.chainedTurns[side] > 0) {
            h ^= z.chained[side][1];
            h ^= z.chained[side][0];
        }
        st.hash = h;
    } else {
        st.hash = computeHash(st);
    }
    return st;
}

inline std::vector<std::pair<int, int>> extractShortestPath(const GameState& st, int side) {
    std::vector<std::pair<int, int>> path;
    uint8_t distMap[NUM_CELLS]{};
    const int d0 = bfsGoalMap(st, side, distMap);
    if (d0 >= 255) return path;

    int r = st.pR[side], c = st.pC[side];
    const int goalR = (side == 0) ? 0 : (GRID_N - 1);
    path.emplace_back(r, c);
    for (int step = 0; step < GRID_N * GRID_N && r != goalR; ++step) {
        const int idx = cellIdx(r, c);
        const uint8_t d = distMap[idx];
        if (d == 255 || d == 0) break;
        if (r > 0 && st.hEdge[r - 1][c] == 0 && distMap[idx - GRID_N] == d - 1) { --r; path.emplace_back(r, c); continue; }
        if (r < GRID_N - 1 && st.hEdge[r][c] == 0 && distMap[idx + GRID_N] == d - 1) { ++r; path.emplace_back(r, c); continue; }
        if (c > 0 && st.vEdge[r][c - 1] == 0 && distMap[idx - 1] == d - 1) { --c; path.emplace_back(r, c); continue; }
        if (c < GRID_N - 1 && st.vEdge[r][c] == 0 && distMap[idx + 1] == d - 1) { ++c; path.emplace_back(r, c); continue; }
        break;
    }
    return path;
}

// Rebuilds hEdge/vEdge/hCenter/vCenter cleanly from sealList + vines (used when importing JSON state)
inline void rebuildEdges(GameState& st) {
    std::memset(st.hEdge, 0, sizeof(st.hEdge));
    std::memset(st.vEdge, 0, sizeof(st.vEdge));
    std::memset(st.hCenter, 0, sizeof(st.hCenter));
    std::memset(st.vCenter, 0, sizeof(st.vCenter));

    for (int i = 0; i < st.sealCount; ++i) {
        if (st.sealList[i].active()) {
            addSealEdges(st, st.sealList[i], +1);
        }
    }
    for (int i = 0; i < 2; ++i) {
        if (st.vines[i].active) {
            for (int c = 0; c < GRID_N; ++c) {
                if (c != st.vines[i].gap) {
                    st.hEdge[st.vines[i].r][c] += 1;
                }
            }
        }
    }
    st.hash = computeHash(st);
}

inline const char* shapeName(SealShape s) {
    switch (s) {
        case SealShape::SEAL_H: return "SEAL_H";
        case SealShape::SEAL_V: return "SEAL_V";
        case SealShape::GIANT_H: return "GIANT_H";
        case SealShape::GIANT_V: return "GIANT_V";
        case SealShape::DECOY_H: return "DECOY_H";
        case SealShape::DECOY_V: return "DECOY_V";
    }
    return "SEAL_H";
}

inline SealShape parseShape(const std::string& s) {
    if (s == "SEAL_V") return SealShape::SEAL_V;
    if (s == "GIANT_H") return SealShape::GIANT_H;
    if (s == "GIANT_V") return SealShape::GIANT_V;
    if (s == "DECOY_H") return SealShape::DECOY_H;
    if (s == "DECOY_V") return SealShape::DECOY_V;
    return SealShape::SEAL_H;
}

inline std::string serializeStateJSON(const GameState& st) {
    std::ostringstream os;
    os << "{";
    os << "\"pR\":[" << int(st.pR[0]) << "," << int(st.pR[1]) << "],";
    os << "\"pC\":[" << int(st.pC[0]) << "," << int(st.pC[1]) << "],";
    os << "\"seals\":[" << int(st.seals[0]) << "," << int(st.seals[1]) << "],";
    os << "\"pathway\":[\"" << pathwayName(static_cast<Pathway>(st.pathway[0])) << "\",\""
       << pathwayName(static_cast<Pathway>(st.pathway[1])) << "\"],";
    os << "\"powerUsed\":[" << int(st.powerUsed[0]) << "," << int(st.powerUsed[1]) << "],";
    os << "\"lawType\":[\"" << lawName(static_cast<LawType>(st.lawType[0])) << "\",\""
       << lawName(static_cast<LawType>(st.lawType[1])) << "\"],";
    os << "\"lawTurns\":[" << int(st.lawTurns[0]) << "," << int(st.lawTurns[1]) << "],";
    os << "\"chainedTurns\":[" << int(st.chainedTurns[0]) << "," << int(st.chainedTurns[1]) << "],";
    os << "\"sideToMove\":" << int(st.sideToMove) << ",";
    os << "\"plyCount\":" << int(st.plyCount) << ",";
    os << "\"rules\":{\"chainedBlocksAll\":" << (st.rules.chainedBlocksAll ? "true" : "false")
       << ",\"giantCostsSeal\":" << (st.rules.giantCostsSeal ? "true" : "false")
       << ",\"emperorLastTwoLanes\":" << (st.rules.emperorLastTwoLanes ? "true" : "false") << "},";
    os << "\"sealList\":[";
    for (int i = 0; i < st.sealCount; ++i) {
        if (i) os << ",";
        const auto& se = st.sealList[i];
        os << "{\"shape\":\"" << shapeName(se.getShape()) << "\",\"r\":" << int(se.r)
           << ",\"c\":" << int(se.c) << ",\"active\":" << (se.active() ? "true" : "false")
           << ",\"owner\":" << se.owner() << "}";
    }
    os << "],\"vines\":[";
    for (int i = 0; i < 2; ++i) {
        if (i) os << ",";
        os << "{\"active\":" << (st.vines[i].active ? "true" : "false")
           << ",\"r\":" << int(st.vines[i].r)
           << ",\"gap\":" << int(st.vines[i].gap)
           << ",\"ttl\":" << int(st.vines[i].ttl) << "}";
    }
    os << "],\"fogs\":[";
    for (int i = 0; i < 2; ++i) {
        if (i) os << ",";
        os << "{\"active\":" << (st.fogs[i].active ? "true" : "false")
           << ",\"r\":" << int(st.fogs[i].r)
           << ",\"c\":" << int(st.fogs[i].c)
           << ",\"ttl\":" << int(st.fogs[i].ttl) << "}";
    }
    os << "]}";
    return os.str();
}

} // namespace fog
