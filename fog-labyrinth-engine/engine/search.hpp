#pragma once

#include "board.hpp"
#include "eval.hpp"
#include "tt.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace fog {

struct PVLine {
    int rank = 1;
    int score = 0;
    bool isWinScore = false;
    int winInMoves = 0;
    Move move = MOVE_NONE;
    std::vector<Move> pv;
    std::vector<std::string> pvLabels;
    std::string moveLabel;
};

struct SearchInfo {
    int depth = 0;
    uint64_t nodes = 0;
    uint64_t nps = 0;
    uint64_t timeMs = 0;
    int hashfull = 0;
    bool pondering = false;
    std::vector<PVLine> lines;
};

struct PVList {
    int count = 0;
    Move moves[MAX_PLY]{};
};

struct WorkerContext {
    int threadId = 0;
    Move killers[MAX_PLY][2]{};
    int history[18][NUM_CELLS]{};
    uint64_t localNodes = 0;
    bool aborted = false;
    std::chrono::steady_clock::time_point startTime;
    uint64_t timeBudgetMs = 0; // 0 = infinite / ponder
};

class SearchEngine {
public:
    using InfoCallback = std::function<void(const SearchInfo&, bool isFinal)>;

    SearchEngine() = default;
    ~SearchEngine() { stop(); }

    void clearTT() {
        stop();
        tt_.clear();
    }

    void stop() {
        stopFlag_.store(true, std::memory_order_release);
        for (auto& t : workers_) {
            if (t.joinable()) t.join();
        }
        workers_.clear();
        running_.store(false, std::memory_order_release);
    }

    bool isRunning() const {
        return running_.load(std::memory_order_acquire);
    }

    // Synchronous search (blocks until done or stopped) OR asynchronous if async == true
    void startSearch(const GameState& rootState, int movetimeMs, int multipv, int numThreads,
                     bool pondering, InfoCallback cb, bool async = true) {
        stop();

        std::lock_guard<std::mutex> lk(ctrlMtx_);
        stopFlag_.store(false, std::memory_order_release);
        totalNodes_.store(0, std::memory_order_relaxed);
        running_.store(true, std::memory_order_release);
        tt_.newSearch();

        int maxThreads = static_cast<int>(std::thread::hardware_concurrency());
        if (maxThreads <= 0) maxThreads = 4;
        numThreads = std::clamp(numThreads, 1, std::min(16, maxThreads));
        multipv = std::clamp(multipv, 1, 5);

        const uint64_t budget = (pondering || movetimeMs <= 0) ? 0ULL : static_cast<uint64_t>(std::max(50, movetimeMs));
        const auto t0 = std::chrono::steady_clock::now();

        GameState rs = rootState;
        if (rs.hash == 0) rs.hash = computeHash(rs);

        if (!async) {
            runCoordinator(rs, budget, multipv, numThreads, pondering, t0, std::move(cb));
            running_.store(false, std::memory_order_release);
            return;
        }

        // Launch coordinator thread which spawns helpers and cleans them up before firing isFinal
        workers_.emplace_back([this, rs, budget, multipv, numThreads, pondering, t0, cb = std::move(cb)]() mutable {
            runCoordinator(rs, budget, multipv, numThreads, pondering, t0, std::move(cb));
            running_.store(false, std::memory_order_release);
        });
    }

private:
    TranspositionTable tt_;
    std::atomic<bool> stopFlag_{false};
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> totalNodes_{0};
    std::vector<std::thread> workers_;
    std::mutex ctrlMtx_;

    static int moveSlot(Move m) {
        const int a = moveA(m);
        const int b = moveB(m);
        return (a * GRID_N + b) % NUM_CELLS;
    }

    static bool checkTimeOrStop(WorkerContext& ctx, const std::atomic<bool>& stopFlag,
                                std::atomic<uint64_t>& totalNodes) {
        if ((ctx.localNodes & 1023ULL) == 0) {
            totalNodes.fetch_add(1024, std::memory_order_relaxed);
            if (stopFlag.load(std::memory_order_relaxed)) {
                ctx.aborted = true;
                return true;
            }
            if (ctx.timeBudgetMs > 0 && (ctx.localNodes & 2047ULL) == 0) {
                const auto now = std::chrono::steady_clock::now();
                const uint64_t elapsed = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(now - ctx.startTime).count()
                );
                if (elapsed >= ctx.timeBudgetMs) {
                    ctx.aborted = true;
                    return true;
                }
            }
        }
        return false;
    }

    static void scoreMoves(const GameState& st, const WorkerContext& ctx, int ply,
                           Move ttMove, const Move* moves, int* scores, int count) {
        const int side = st.sideToMove;
        const int opp = side ^ 1;
        const int mr = st.pR[side], mc = st.pC[side];
        const int or_ = st.pR[opp], oc = st.pC[opp];
        const int goalR = (side == 0) ? 0 : (GRID_N - 1);

        for (int i = 0; i < count; ++i) {
            const Move m = moves[i];
            if (m == ttMove) {
                scores[i] = 2000000;
                continue;
            }
            const MoveKind k = moveKind(m);
            const int a = moveA(m);
            const int b = moveB(m);

            if (k == MoveKind::STEP) {
                if (a == goalR) {
                    scores[i] = 1800000;
                } else {
                    const int progress = (side == 0) ? (mr - a) : (a - mr);
                    const int centerBonus = 5 - std::abs(b - 5);
                    scores[i] = 100000 + progress * 4000 + centerBonus * 50;
                }
            } else if (k == MoveKind::PWR_TYRANT || k == MoveKind::PWR_DOOR) {
                if (a == goalR) {
                    scores[i] = 1750000;
                } else {
                    const int progress = (side == 0) ? (mr - a) : (a - mr);
                    scores[i] = 95000 + progress * 4000;
                }
            } else if (m == ctx.killers[ply][0]) {
                scores[i] = 85000;
            } else if (m == ctx.killers[ply][1]) {
                scores[i] = 82000;
            } else if (k == MoveKind::PWR_JUSTICIAR || k == MoveKind::PWR_CHAINED ||
                       k == MoveKind::PWR_MOTHER || k == MoveKind::PWR_ERROR) {
                scores[i] = 75000;
            } else if (k == MoveKind::PWR_GIANT_H || k == MoveKind::PWR_GIANT_V ||
                       k == MoveKind::PWR_SUN || k == MoveKind::PWR_EMPEROR ||
                       k == MoveKind::PWR_DEATH) {
                scores[i] = 68000;
            } else if (k == MoveKind::SEAL_H || k == MoveKind::SEAL_V) {
                int s = ctx.history[static_cast<int>(k)][moveSlot(m)];
                // Prioritize Seals right in front of rival's advance
                const int dOppR = std::abs(a - or_);
                const int dOppC = std::abs(b - oc);
                if (dOppR <= 1 && dOppC <= 1) {
                    s += 45000;
                } else if (dOppR <= 2 && dOppC <= 2) {
                    s += 25000;
                }
                const int dMeR = std::abs(a - mr);
                const int dMeC = std::abs(b - mc);
                if (dMeR <= 1 && dMeC <= 1) s += 8000;
                scores[i] = s;
            } else {
                scores[i] = 5000 + ctx.history[static_cast<int>(k)][moveSlot(m)];
            }
        }
    }

    static void pickNextMove(Move* moves, int* scores, int idx, int count) {
        int bestIdx = idx;
        int bestScore = scores[idx];
        for (int j = idx + 1; j < count; ++j) {
            if (scores[j] > bestScore) {
                bestScore = scores[j];
                bestIdx = j;
            }
        }
        if (bestIdx != idx) {
            std::swap(moves[idx], moves[bestIdx]);
            std::swap(scores[idx], scores[bestIdx]);
        }
    }

    struct WallCand {
        Move m = MOVE_NONE;
        int score = 0;
    };

    static int generateFocusedMoves(const GameState& st, const WorkerContext& ctx, int ply,
                                    Move ttMove, int maxWalls, bool includeSetupWalls,
                                    Move* outMoves, int* outScores) {
        GameState work = st;
        int count = generateMoves(work, outMoves, true, false);
        const int side = st.sideToMove;
        const int opp = side ^ 1;
        const int goalR = (side == 0) ? 0 : (GRID_N - 1);

        uint8_t myMap[NUM_CELLS], oppMap[NUM_CELLS];
        const int dMe = bfsGoalMap(work, side, myMap);
        const int dOpp = bfsGoalMap(work, opp, oppMap);

        for (int i = 0; i < count; ++i) {
            const Move m = outMoves[i];
            if (m == ttMove) {
                outScores[i] = 2000000;
                continue;
            }
            const MoveKind k = moveKind(m);
            const int a = moveA(m);
            const int b = moveB(m);
            if (k == MoveKind::STEP) {
                if (a == goalR) {
                    outScores[i] = 1800000;
                } else {
                    const int dAfter = (myMap[cellIdx(a, b)] < 255) ? int(myMap[cellIdx(a, b)]) : dMe;
                    const int gain = dMe - dAfter;
                    const int centerBonus = 5 - std::abs(b - 5);
                    outScores[i] = 100000 + gain * 6000 + centerBonus * 40;
                }
            } else if (k == MoveKind::PWR_TYRANT || k == MoveKind::PWR_DOOR) {
                if (a == goalR) {
                    outScores[i] = 1750000;
                } else {
                    const int dAfter = (myMap[cellIdx(a, b)] < 255) ? int(myMap[cellIdx(a, b)]) : dMe;
                    const int gain = dMe - dAfter;
                    outScores[i] = 94000 + gain * 6000;
                }
            } else if (m == ctx.killers[ply][0]) {
                outScores[i] = 85000;
            } else if (m == ctx.killers[ply][1]) {
                outScores[i] = 82000;
            } else if (k == MoveKind::PWR_JUSTICIAR || k == MoveKind::PWR_CHAINED ||
                       k == MoveKind::PWR_MOTHER || k == MoveKind::PWR_ERROR) {
                outScores[i] = 75000;
            } else if (k == MoveKind::PWR_GIANT_H || k == MoveKind::PWR_GIANT_V ||
                       k == MoveKind::PWR_SUN || k == MoveKind::PWR_EMPEROR ||
                       k == MoveKind::PWR_DEATH) {
                outScores[i] = 68000;
            } else {
                outScores[i] = 5000 + ctx.history[static_cast<int>(k)][moveSlot(m)];
            }
        }

        if (sealsAllowedFor(st, side) && dOpp < 255 && dMe < 255) {
            uint64_t seenH[2]{}, seenV[2]{};
            auto markSeen = [](uint64_t bits[2], int idx) -> bool {
                const uint64_t mask = 1ULL << (idx & 63);
                if (bits[idx >> 6] & mask) return false;
                bits[idx >> 6] |= mask;
                return true;
            };

            WallCand wallCands[48];
            int wallCount = 0;
            WallCand setupCands[48];
            int setupCount = 0;

            auto trySlot = [&](bool horiz, int sr, int sc) {
                if (sr < 0 || sc < 0 || sr >= GRID_N - 1 || sc >= GRID_N - 1) return;
                const int idx = sr * (GRID_N - 1) + sc;
                if (!markSeen(horiz ? seenH : seenV, idx)) return;

                if (horiz) {
                    if (work.hEdge[sr][sc] != 0 || work.hEdge[sr][sc + 1] != 0 || work.vCenter[sr][sc] != 0) return;
                    work.hEdge[sr][sc] += 1;
                    work.hEdge[sr][sc + 1] += 1;
                    work.hCenter[sr][sc] += 1;
                } else {
                    if (work.vEdge[sr][sc] != 0 || work.vEdge[sr + 1][sc] != 0 || work.hCenter[sr][sc] != 0) return;
                    work.vEdge[sr][sc] += 1;
                    work.vEdge[sr + 1][sc] += 1;
                    work.vCenter[sr][sc] += 1;
                }

                const int ndOpp = bfsDist(work, opp);
                const int ndMe = (ndOpp < 255) ? bfsDist(work, side) : 255;
                if (ndOpp < 255 && ndMe < 255) {
                    const int gainOpp = ndOpp - dOpp;
                    const int lossMe = ndMe - dMe;
                    const int net = gainOpp - lossMe;
                    const MoveKind mk = horiz ? MoveKind::SEAL_H : MoveKind::SEAL_V;
                    const Move mv = makeMove(mk, sr, sc);
                    if (gainOpp > 0) {
                        if (wallCount < 48) {
                            int s = net * 1000 - lossMe * 100 + ctx.history[static_cast<int>(mk)][moveSlot(mv)] / 32;
                            if (mv == ttMove) s = 2000000;
                            else if (mv == ctx.killers[ply][0]) s += 85000;
                            else if (mv == ctx.killers[ply][1]) s += 82000;
                            else s += 50000;
                            wallCands[wallCount++] = {mv, s};
                        }
                    } else if (includeSetupWalls && lossMe == 0 && st.seals[side] >= 2 && setupCount < 48) {
                        uint8_t tmpMap[NUM_CELLS];
                        const int tmpDOpp = bfsGoalMap(work, opp, tmpMap);
                        int rr = -1, cc = -1;
                        bool hh = true;
                        const int bg = bestWallSlot(work, side, tmpMap, tmpDOpp, ndMe, rr, cc, hh);
                        if (bg >= 2) {
                            setupCands[setupCount++] = {mv, 40000 + bg * 400};
                        }
                    }
                }

                if (horiz) {
                    work.hEdge[sr][sc] -= 1;
                    work.hEdge[sr][sc + 1] -= 1;
                    work.hCenter[sr][sc] -= 1;
                } else {
                    work.vEdge[sr][sc] -= 1;
                    work.vEdge[sr + 1][sc] -= 1;
                    work.vCenter[sr][sc] -= 1;
                }
            };

            // Trace shortest path of opponent and test crossing walls
            int r = st.pR[opp], c = st.pC[opp];
            const int oppGoalR = (opp == 0) ? 0 : (GRID_N - 1);
            for (int step = 0; step < NUM_CELLS && r != oppGoalR; ++step) {
                const int curIdx = cellIdx(r, c);
                const uint8_t d = oppMap[curIdx];
                if (d == 0 || d == 255) break;
                int nr = r, nc = c;
                bool stepped = false;
                if (r > 0 && work.hEdge[r - 1][c] == 0 && oppMap[curIdx - GRID_N] == d - 1) {
                    nr = r - 1; nc = c; stepped = true;
                } else if (r < GRID_N - 1 && work.hEdge[r][c] == 0 && oppMap[curIdx + GRID_N] == d - 1) {
                    nr = r + 1; nc = c; stepped = true;
                } else if (c > 0 && work.vEdge[r][c - 1] == 0 && oppMap[curIdx - 1] == d - 1) {
                    nr = r; nc = c - 1; stepped = true;
                } else if (c < GRID_N - 1 && work.vEdge[r][c] == 0 && oppMap[curIdx + 1] == d - 1) {
                    nr = r; nc = c + 1; stepped = true;
                }
                if (!stepped) break;
                if (nr != r) {
                    const int sr = std::min(r, nr);
                    trySlot(true, sr, c - 1);
                    trySlot(true, sr, c);
                } else {
                    const int sc = std::min(c, nc);
                    trySlot(false, r - 1, sc);
                    trySlot(false, r, sc);
                }
                r = nr;
                c = nc;
            }

            // Also scan adjacent cells around opponent at root or when opponent is close to goal
            if (includeSetupWalls || dOpp <= 4) {
                const int or_ = st.pR[opp], oc = st.pC[opp];
                for (int dr = -1; dr <= 1; ++dr) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        trySlot(true, or_ + dr, oc + dc);
                        trySlot(false, or_ + dr, oc + dc);
                    }
                }
            }

            std::sort(wallCands, wallCands + wallCount, [](const WallCand& a, const WallCand& b) {
                return a.score > b.score;
            });
            const int takeW = std::min(maxWalls, wallCount);
            for (int i = 0; i < takeW && count < MAX_MOVES; ++i) {
                outMoves[count] = wallCands[i].m;
                outScores[count] = wallCands[i].score;
                ++count;
            }

            if (includeSetupWalls && setupCount > 0) {
                std::sort(setupCands, setupCands + setupCount, [](const WallCand& a, const WallCand& b) {
                    return a.score > b.score;
                });
                const int takeS = std::min(6, setupCount);
                for (int i = 0; i < takeS && count < MAX_MOVES; ++i) {
                    outMoves[count] = setupCands[i].m;
                    outScores[count] = setupCands[i].score;
                    ++count;
                }
            }

            // Ensure TT move and killer Seals are never pruned out
            auto rescueSeal = [&](Move cand, int prio) {
                if (cand == MOVE_NONE || count >= MAX_MOVES) return;
                const MoveKind mk = moveKind(cand);
                if (mk != MoveKind::SEAL_H && mk != MoveKind::SEAL_V) return;
                for (int i = 0; i < count; ++i) {
                    if (outMoves[i] == cand) {
                        if (prio > outScores[i]) outScores[i] = prio;
                        return;
                    }
                }
                const int sr = moveA(cand), sc = moveB(cand);
                const bool ok = (mk == MoveKind::SEAL_H) ? canPlaceSealH(work, sr, sc) : canPlaceSealV(work, sr, sc);
                if (ok) {
                    outMoves[count] = cand;
                    outScores[count] = prio;
                    ++count;
                }
            };
            rescueSeal(ttMove, 2000000);
            rescueSeal(ctx.killers[ply][0], 85000);
            rescueSeal(ctx.killers[ply][1], 82000);
        }

        if (count == 0) {
            count = generateMoves(work, outMoves, false, true);
            scoreMoves(work, ctx, ply, ttMove, outMoves, outScores, count);
        }
        return count;
    }

    int alphaBeta(WorkerContext& ctx, GameState st, uint64_t key, int depth, int ply,
                  int alpha, int beta, PVList& pvOut, bool allowNull = true) {
        pvOut.count = 0;
        ctx.localNodes += 1;
        if (checkTimeOrStop(ctx, stopFlag_, totalNodes_)) return 0;

        const int w = winnerOf(st);
        if (w != -1) {
            return (w == st.sideToMove) ? (WIN_SCORE - ply) : (-WIN_SCORE + ply);
        }
        if (ply >= MAX_PLY - 1 || depth <= 0) {
            return evaluate(st);
        }

        const bool isPV = (beta - alpha > 1);
        const TTProbeResult ttRes = tt_.probe(key, ply);
        if (ttRes.hit && ttRes.depth >= depth && !isPV && ply > 0) {
            if (ttRes.bound == TT_EXACT) return ttRes.score;
            if (ttRes.bound == TT_LOWER && ttRes.score >= beta) return ttRes.score;
            if (ttRes.bound == TT_UPPER && ttRes.score <= alpha) return ttRes.score;
        }

        // Pruning on non-PV interior nodes
        if (!isPV && ply > 0 && std::abs(beta) < WIN_SCORE - 256) {
            const int staticEval = evaluate(st);

            // Reverse Futility Pruning
            if (depth <= 2 && staticEval - 240 * depth >= beta) {
                return staticEval;
            }
            // Depth-1 Razoring
            if (depth == 1 && std::abs(alpha) < WIN_SCORE - 256 && staticEval + 280 <= alpha) {
                return staticEval;
            }
            // Safe Null-Move Pruning
            if (allowNull && depth >= 3 && staticEval >= beta &&
                st.chainedTurns[st.sideToMove] == 0 &&
                !st.vines[0].active && !st.vines[1].active &&
                bfsDist(st, st.sideToMove) > 2 && bfsDist(st, st.sideToMove ^ 1) > 2) {
                GameState nullSt = st;
                nullSt.sideToMove ^= 1;
                nullSt.hash ^= zobrist().sideToMove;
                nullSt.plyCount += 1;
                PVList nullPV;
                const int nullScore = -alphaBeta(ctx, nullSt, nullSt.hash, depth - 3, ply + 1,
                                                 -beta, -beta + 1, nullPV, false);
                if (ctx.aborted) return 0;
                if (nullScore >= beta) return beta;
            }
        }

        Move moves[MAX_MOVES];
        int scores[MAX_MOVES];
        const int maxW = (depth >= 3) ? 10 : 7;
        const int count = generateFocusedMoves(st, ctx, ply, ttRes.hit ? ttRes.bestMove : MOVE_NONE,
                                               maxW, false, moves, scores);
        if (count == 0) return evaluate(st);

        int bestScore = -INF_SCORE;
        Move bestMove = moves[0];
        const int origAlpha = alpha;
        const int goalR = (st.sideToMove == 0) ? 0 : (GRID_N - 1);
        PVList childPV;

        for (int i = 0; i < count; ++i) {
            pickNextMove(moves, scores, i, count);
            const Move m = moves[i];
            const MoveKind mk = moveKind(m);
            if ((mk == MoveKind::STEP || mk == MoveKind::PWR_DOOR || mk == MoveKind::PWR_TYRANT) && moveA(m) == goalR) {
                if (isPV) {
                    pvOut.moves[0] = m;
                    pvOut.count = 1;
                }
                const int winSc = WIN_SCORE - (ply + 1);
                tt_.store(key, ply, depth, winSc, TT_EXACT, m);
                return winSc;
            }

            const GameState child = applyMove(st, m);
            const uint64_t childKey = child.hash;

            int ext = 0;
            if (depth <= 3 && ply < MAX_PLY - 6) {
                if (mk == MoveKind::PWR_DOOR || mk == MoveKind::PWR_TYRANT ||
                    mk == MoveKind::PWR_JUSTICIAR || mk == MoveKind::PWR_MOTHER ||
                    mk == MoveKind::PWR_SUN || mk == MoveKind::PWR_GIANT_H ||
                    mk == MoveKind::PWR_GIANT_V) {
                    ext = 1;
                }
            }

            const int newDepth = depth - 1 + ext;
            int score = 0;

            if (i == 0) {
                score = -alphaBeta(ctx, child, childKey, newDepth, ply + 1, -beta, -alpha, childPV, true);
            } else {
                int reduction = 0;
                if (depth >= 3 && i >= 3 && isSealMove(m) && ext == 0) {
                    reduction = 1 + (i >= 7 ? 1 : 0);
                    if (ctx.history[static_cast<int>(mk)][moveSlot(m)] > 8000 && reduction > 1) {
                        --reduction;
                    }
                    if (newDepth - reduction < 1) reduction = std::max(0, newDepth - 1);
                }

                score = -alphaBeta(ctx, child, childKey, newDepth - reduction, ply + 1,
                                   -(alpha + 1), -alpha, childPV, true);
                if (!ctx.aborted && reduction > 0 && score > alpha) {
                    score = -alphaBeta(ctx, child, childKey, newDepth, ply + 1,
                                       -(alpha + 1), -alpha, childPV, true);
                }
                if (!ctx.aborted && score > alpha && score < beta) {
                    score = -alphaBeta(ctx, child, childKey, newDepth, ply + 1,
                                       -beta, -alpha, childPV, true);
                }
            }

            if (ctx.aborted) return 0;

            if (score > bestScore) {
                bestScore = score;
                bestMove = m;
                if (score > alpha) {
                    alpha = score;
                    if (isPV) {
                        pvOut.moves[0] = m;
                        const int copyLen = std::min(childPV.count, MAX_PLY - 1);
                        for (int k = 0; k < copyLen; ++k) pvOut.moves[k + 1] = childPV.moves[k];
                        pvOut.count = copyLen + 1;
                    }
                    if (alpha >= beta) {
                        if (isSealMove(m) || isPowerMove(m)) {
                            if (ctx.killers[ply][0] != m) {
                                ctx.killers[ply][1] = ctx.killers[ply][0];
                                ctx.killers[ply][0] = m;
                            }
                            int& hist = ctx.history[static_cast<int>(moveKind(m))][moveSlot(m)];
                            hist = std::min(60000, hist + depth * depth * 4);
                        }
                        break;
                    }
                }
            }
        }

        const TTBound bnd = (bestScore <= origAlpha) ? TT_UPPER
                          : (bestScore >= beta)      ? TT_LOWER
                                                     : TT_EXACT;
        tt_.store(key, ply, depth, bestScore, bnd, bestMove);
        return bestScore;
    }

    static PVLine makePVLine(int rank, int score, Move m, const PVList& pvMoves, const GameState& root) {
        PVLine line;
        line.rank = rank;
        line.score = score;
        line.move = m;
        if (score >= WIN_SCORE - 256) {
            line.isWinScore = true;
            const int plies = std::max(1, WIN_SCORE - score);
            line.winInMoves = (plies + 1) / 2;
        } else if (score <= -WIN_SCORE + 256) {
            line.isWinScore = true;
            const int plies = std::max(1, WIN_SCORE + score);
            line.winInMoves = -((plies + 1) / 2);
        }

        GameState cur = root;
        line.moveLabel = moveToString(m, &cur);
        for (int i = 0; i < pvMoves.count; ++i) {
            const Move pm = pvMoves.moves[i];
            line.pv.push_back(pm);
            line.pvLabels.push_back(moveToString(pm, &cur));
            cur = applyMove(cur, pm);
        }
        if (line.pv.empty()) {
            line.pv.push_back(m);
            line.pvLabels.push_back(line.moveLabel);
        }
        return line;
    }

    void runHelper(GameState rootState, uint64_t budget, int threadId, std::chrono::steady_clock::time_point t0) {
        WorkerContext ctx;
        ctx.threadId = threadId;
        ctx.startTime = t0;
        ctx.timeBudgetMs = budget;

        const uint64_t rootKey = rootState.hash;
        PVList dummyPV;
        for (int depth = 1 + (threadId % 2); depth <= 28; ++depth) {
            alphaBeta(ctx, rootState, rootKey, depth, 0, -INF_SCORE, INF_SCORE, dummyPV);
            if (ctx.aborted || stopFlag_.load(std::memory_order_relaxed)) break;
        }
        totalNodes_.fetch_add(ctx.localNodes & 1023ULL, std::memory_order_relaxed);
    }

    void runCoordinator(GameState rootState, uint64_t budget, int multipv, int numThreads,
                        bool pondering, std::chrono::steady_clock::time_point t0, InfoCallback cb) {
        if (winnerOf(rootState) != -1) {
            SearchInfo emptyInfo{};
            if (cb) cb(emptyInfo, true);
            return;
        }

        // Generate focused root moves (steps + powers + top path-cutting walls + root 2-wall trap setups)
        Move rawMoves[MAX_MOVES];
        int initScores[MAX_MOVES];
        WorkerContext ctx;
        ctx.threadId = 0;
        ctx.startTime = t0;
        ctx.timeBudgetMs = budget;

        int rootCount = generateFocusedMoves(rootState, ctx, 0, MOVE_NONE, 16, true, rawMoves, initScores);
        if (rootCount == 0) {
            SearchInfo emptyInfo{};
            if (cb) cb(emptyInfo, true);
            return;
        }

        // Opening horizontal symmetry pruning when board is completely mirror-symmetric
        if (rootState.pC[0] == 5 && rootState.pC[1] == 5 && rootState.sealCount == 0 &&
            !rootState.vines[0].active && !rootState.vines[1].active &&
            !rootState.fogs[0].active && !rootState.fogs[1].active) {
            int kept = 0;
            for (int i = 0; i < rootCount; ++i) {
                const Move m = rawMoves[i];
                const MoveKind mk = moveKind(m);
                const int b = moveB(m);
                bool drop = false;
                if ((mk == MoveKind::STEP || mk == MoveKind::PWR_TYRANT || mk == MoveKind::PWR_MOTHER || mk == MoveKind::PWR_MOON) && b > 5) drop = true;
                else if ((mk == MoveKind::SEAL_H || mk == MoveKind::SEAL_V || mk == MoveKind::PWR_GIANT_V || mk == MoveKind::PWR_SPECTATOR_H || mk == MoveKind::PWR_SPECTATOR_V) && b > 4) drop = true;
                else if (mk == MoveKind::PWR_GIANT_H && b > 3) drop = true;
                if (!drop) {
                    rawMoves[kept] = m;
                    initScores[kept] = initScores[i];
                    ++kept;
                }
            }
            if (kept > 0) rootCount = kept;
        }

        struct RootMove {
            Move move = MOVE_NONE;
            int score = 0;
            PVList pv{};
        };

        std::vector<RootMove> rootMoves(rootCount);
        for (int i = 0; i < rootCount; ++i) {
            rootMoves[i].move = rawMoves[i];
            rootMoves[i].score = initScores[i];
        }
        std::sort(rootMoves.begin(), rootMoves.end(), [](const RootMove& a, const RootMove& b) {
            return a.score > b.score;
        });

        // Start Lazy SMP helper threads
        std::vector<std::thread> helpers;
        for (int tid = 1; tid < numThreads; ++tid) {
            helpers.emplace_back([this, rootState, budget, tid, t0]() {
                runHelper(rootState, budget, tid, t0);
            });
        }

        const int kPV = std::min(multipv, rootCount);
        std::vector<PVLine> bestLines;
        int bestCompletedDepth = 0;

        // Seed fallback line in case budget is tiny
        {
            PVList seedPV;
            seedPV.count = 1;
            seedPV.moves[0] = rootMoves[0].move;
            bestLines.push_back(makePVLine(1, 0, rootMoves[0].move, seedPV, rootState));
        }

        for (int depth = 1; depth <= 28; ++depth) {
            std::vector<PVLine> depthLines;
            bool depthAborted = false;

            // Search top kPV distinct moves
            for (int pvIdx = 0; pvIdx < kPV; ++pvIdx) {
                int bestMoveIdx = pvIdx;
                int bestScore = -INF_SCORE;
                PVList bestPV;

                int alpha = -INF_SCORE;
                int beta = INF_SCORE;
                if (pvIdx == 0 && depth >= 3 && bestCompletedDepth > 0) {
                    const int prevScore = rootMoves[0].score;
                    alpha = std::max(-INF_SCORE, prevScore - 65);
                    beta = std::min(INF_SCORE, prevScore + 65);
                }

                // Aspiration loop for pvIdx == 0 (or single pass for pvIdx > 0)
                int delta = 65;
                while (true) {
                    bestScore = -INF_SCORE;
                    int curAlpha = alpha;

                    for (int idx = pvIdx; idx < rootCount; ++idx) {
                        const Move m = rootMoves[idx].move;
                        const GameState child = applyMove(rootState, m);
                        const uint64_t childKey = child.hash;
                        PVList childPV;

                        int score = 0;
                        if (idx == pvIdx) {
                            score = -alphaBeta(ctx, child, childKey, depth - 1, 1, -beta, -curAlpha, childPV);
                        } else {
                            score = -alphaBeta(ctx, child, childKey, depth - 1, 1, -(curAlpha + 1), -curAlpha, childPV);
                            if (!ctx.aborted && score > curAlpha && score < beta) {
                                score = -alphaBeta(ctx, child, childKey, depth - 1, 1, -beta, -curAlpha, childPV);
                            }
                        }

                        if (ctx.aborted) {
                            depthAborted = true;
                            break;
                        }

                        if (score > bestScore) {
                            bestScore = score;
                            bestMoveIdx = idx;
                            bestPV.moves[0] = m;
                            const int copyLen = std::min(childPV.count, MAX_PLY - 1);
                            for (int c = 0; c < copyLen; ++c) bestPV.moves[c + 1] = childPV.moves[c];
                            bestPV.count = copyLen + 1;

                            if (score > curAlpha) curAlpha = score;
                            if (curAlpha >= beta) break;
                        }
                    }

                    if (depthAborted) break;

                    if (pvIdx == 0 && (bestScore <= alpha || bestScore >= beta) &&
                        (alpha > -INF_SCORE || beta < INF_SCORE)) {
                        if (bestScore <= alpha) alpha = std::max(-INF_SCORE, alpha - delta);
                        if (bestScore >= beta) beta = std::min(INF_SCORE, beta + delta);
                        delta *= 2;
                        if (delta > 1500) {
                            alpha = -INF_SCORE;
                            beta = INF_SCORE;
                        }
                        continue;
                    }
                    break;
                }

                if (depthAborted) break;

                if (bestMoveIdx != pvIdx) {
                    std::swap(rootMoves[pvIdx], rootMoves[bestMoveIdx]);
                }
                rootMoves[pvIdx].score = bestScore;
                rootMoves[pvIdx].pv = bestPV;
                depthLines.push_back(makePVLine(pvIdx + 1, bestScore, rootMoves[pvIdx].move, bestPV, rootState));
            }

            if (depthAborted) {
                // If depth 1 aborted before finishing PV1 (rare) or pvIdx>0 finished PV1, keep best complete set
                if (!depthLines.empty() && depth == 1) {
                    bestLines = std::move(depthLines);
                    bestCompletedDepth = 1;
                }
                break;
            }

            // Re-sort rootMoves[0..kPV-1] strictly descending by exact depth score
            std::sort(rootMoves.begin(), rootMoves.begin() + kPV, [](const RootMove& a, const RootMove& b) {
                return a.score > b.score;
            });
            depthLines.clear();
            for (int i = 0; i < kPV; ++i) {
                depthLines.push_back(makePVLine(i + 1, rootMoves[i].score, rootMoves[i].move, rootMoves[i].pv, rootState));
            }

            bestLines = std::move(depthLines);
            bestCompletedDepth = depth;

            // Update TT for root
            tt_.store(rootState.hash, 0, depth, rootMoves[0].score, TT_EXACT, rootMoves[0].move);

            // Emit live info update
            if (cb) {
                const auto now = std::chrono::steady_clock::now();
                const uint64_t ms = std::max<uint64_t>(1,
                    static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - t0).count()));
                const uint64_t nodes = totalNodes_.load(std::memory_order_relaxed) + (ctx.localNodes & 1023ULL);
                SearchInfo info;
                info.depth = bestCompletedDepth;
                info.nodes = nodes;
                info.timeMs = ms;
                info.nps = (nodes * 1000ULL) / ms;
                info.hashfull = tt_.hashfullPermill();
                info.pondering = pondering;
                info.lines = bestLines;
                cb(info, false);
            }

            // Stop early if forced win in 1 found at root
            if (kPV == 1 && rootMoves[0].score >= WIN_SCORE - 2) break;
        }

        // Stop helper threads cleanly before sending final result
        stopFlag_.store(true, std::memory_order_release);
        for (auto& h : helpers) {
            if (h.joinable()) h.join();
        }
        totalNodes_.fetch_add(ctx.localNodes & 1023ULL, std::memory_order_relaxed);

        if (cb) {
            const auto now = std::chrono::steady_clock::now();
            const uint64_t ms = std::max<uint64_t>(1,
                static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - t0).count()));
            const uint64_t nodes = totalNodes_.load(std::memory_order_relaxed);
            SearchInfo info;
            info.depth = std::max(1, bestCompletedDepth);
            info.nodes = nodes;
            info.timeMs = ms;
            info.nps = (nodes * 1000ULL) / ms;
            info.hashfull = tt_.hashfullPermill();
            info.pondering = pondering;
            info.lines = bestLines;
            cb(info, true);
        }
    }
};

} // namespace fog
