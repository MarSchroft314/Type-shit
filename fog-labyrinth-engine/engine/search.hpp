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
            const int staticEval = (depth <= 3) ? evaluate(st) : 0;

            // Reverse Futility Pruning
            if (depth <= 3 && staticEval - 135 * depth >= beta) {
                return staticEval;
            }
            // Depth-1 Razoring
            if (depth == 1 && std::abs(alpha) < WIN_SCORE - 256 && staticEval + 160 <= alpha) {
                return staticEval;
            }
            // Safe Null-Move Pruning
            if (allowNull && depth >= 3 &&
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
        const int count = generateMoves(st, moves, true);
        if (count == 0) return evaluate(st);

        scoreMoves(st, ctx, ply, ttRes.hit ? ttRes.bestMove : MOVE_NONE, moves, scores, count);

        int bestScore = -INF_SCORE;
        Move bestMove = moves[0];
        const int origAlpha = alpha;
        PVList childPV;

        for (int i = 0; i < count; ++i) {
            pickNextMove(moves, scores, i, count);
            const Move m = moves[i];
            const GameState child = applyMove(st, m);
            const uint64_t childKey = child.hash;

            int ext = 0;
            if (depth <= 3 && ply < MAX_PLY - 6) {
                const MoveKind mk = moveKind(m);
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
                if (depth >= 3 && i >= 4 && isSealMove(m) && ext == 0) {
                    reduction = 1 + (depth >= 5 && i >= 10 ? 1 : 0) + (i >= 18 ? 1 : 0);
                    if (ctx.history[static_cast<int>(moveKind(m))][moveSlot(m)] > 8000 && reduction > 1) {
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

        // Generate all legal root moves (unpruned so we never miss a tactical option at root)
        Move rawMoves[MAX_MOVES];
        int rootCount = generateMoves(rootState, rawMoves, false);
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
                if (!drop) rawMoves[kept++] = m;
            }
            if (kept > 0) rootCount = kept;
        }

        struct RootMove {
            Move move = MOVE_NONE;
            int score = 0;
            PVList pv{};
        };

        std::vector<RootMove> rootMoves(rootCount);
        WorkerContext ctx;
        ctx.threadId = 0;
        ctx.startTime = t0;
        ctx.timeBudgetMs = budget;

        int initScores[MAX_MOVES];
        scoreMoves(rootState, ctx, 0, MOVE_NONE, rawMoves, initScores, rootCount);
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
