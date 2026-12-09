#pragma once

#include "types.hpp"
#include <atomic>
#include <cstdint>
#include <vector>

namespace fog {

enum TTBound : uint8_t {
    TT_NONE = 0,
    TT_EXACT = 1,
    TT_LOWER = 2,
    TT_UPPER = 3
};

inline int scoreToTT(int score, int ply) {
    if (score >= WIN_SCORE - 256) return score + ply;
    if (score <= -WIN_SCORE + 256) return score - ply;
    return score;
}

inline int scoreFromTT(int score, int ply) {
    if (score >= WIN_SCORE - 256) return score - ply;
    if (score <= -WIN_SCORE + 256) return score + ply;
    return score;
}

struct Zobrist {
    uint64_t pawn[2][NUM_CELLS]{};
    uint64_t sideToMove = 0;
    uint64_t seals[2][26]{};
    uint64_t pathway[2][13]{};
    uint64_t powerUsed[2][2]{};
    uint64_t law[2][4][4]{};
    uint64_t chained[2][2]{};
    uint64_t hEdge[GRID_N - 1][GRID_N][4]{};
    uint64_t vEdge[GRID_N][GRID_N - 1][4]{};
    uint64_t hCenter[GRID_N - 1][GRID_N - 1][2]{};
    uint64_t vCenter[GRID_N - 1][GRID_N - 1][2]{};
    uint64_t vine[2][10][11][5]{};
    uint64_t fog[2][11][11][7]{};

    static uint64_t splitmix64(uint64_t& x) {
        uint64_t z = (x += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    Zobrist() {
        uint64_t seed = 0x517CC1B727220A95ULL;
        for (int p = 0; p < 2; ++p)
            for (int c = 0; c < NUM_CELLS; ++c)
                pawn[p][c] = splitmix64(seed);
        sideToMove = splitmix64(seed);
        for (int p = 0; p < 2; ++p)
            for (int s = 0; s < 26; ++s)
                seals[p][s] = splitmix64(seed);
        for (int p = 0; p < 2; ++p)
            for (int pw = 0; pw < 13; ++pw)
                pathway[p][pw] = splitmix64(seed);
        for (int p = 0; p < 2; ++p)
            for (int u = 0; u < 2; ++u)
                powerUsed[p][u] = splitmix64(seed);
        for (int p = 0; p < 2; ++p)
            for (int lt = 0; lt < 4; ++lt)
                for (int tr = 0; tr < 4; ++tr)
                    law[p][lt][tr] = splitmix64(seed);
        for (int p = 0; p < 2; ++p)
            for (int ch = 0; ch < 2; ++ch)
                chained[p][ch] = splitmix64(seed);

        for (int r = 0; r < GRID_N - 1; ++r)
            for (int c = 0; c < GRID_N; ++c)
                for (int m = 1; m < 4; ++m)
                    hEdge[r][c][m] = splitmix64(seed);
        for (int r = 0; r < GRID_N; ++r)
            for (int c = 0; c < GRID_N - 1; ++c)
                for (int m = 1; m < 4; ++m)
                    vEdge[r][c][m] = splitmix64(seed);
        for (int r = 0; r < GRID_N - 1; ++r)
            for (int c = 0; c < GRID_N - 1; ++c) {
                hCenter[r][c][1] = splitmix64(seed);
                vCenter[r][c][1] = splitmix64(seed);
            }
        for (int p = 0; p < 2; ++p)
            for (int r = 0; r < 10; ++r)
                for (int g = 0; g < 11; ++g)
                    for (int t = 1; t < 5; ++t)
                        vine[p][r][g][t] = splitmix64(seed);
        for (int p = 0; p < 2; ++p)
            for (int r = 0; r < 11; ++r)
                for (int c = 0; c < 11; ++c)
                    for (int t = 1; t < 7; ++t)
                        fog[p][r][c][t] = splitmix64(seed);
    }
};

inline const Zobrist& zobrist() {
    static const Zobrist z;
    return z;
}

inline uint64_t computeHash(const GameState& st) {
    const auto& z = zobrist();
    uint64_t h = 0;
    h ^= z.pawn[0][st.pR[0] * GRID_N + st.pC[0]];
    h ^= z.pawn[1][st.pR[1] * GRID_N + st.pC[1]];
    if (st.sideToMove) h ^= z.sideToMove;
    h ^= z.seals[0][std::min<int>(st.seals[0], 25)];
    h ^= z.seals[1][std::min<int>(st.seals[1], 25)];
    h ^= z.pathway[0][std::min<int>(st.pathway[0], 12)];
    h ^= z.pathway[1][std::min<int>(st.pathway[1], 12)];
    h ^= z.powerUsed[0][st.powerUsed[0] ? 1 : 0];
    h ^= z.powerUsed[1][st.powerUsed[1] ? 1 : 0];
    h ^= z.law[0][std::min<int>(st.lawType[0], 3)][std::min<int>(st.lawTurns[0], 3)];
    h ^= z.law[1][std::min<int>(st.lawType[1], 3)][std::min<int>(st.lawTurns[1], 3)];
    h ^= z.chained[0][st.chainedTurns[0] ? 1 : 0];
    h ^= z.chained[1][st.chainedTurns[1] ? 1 : 0];

    for (int r = 0; r < GRID_N - 1; ++r) {
        for (int c = 0; c < GRID_N; ++c) {
            const uint8_t v = st.hEdge[r][c];
            if (v) h ^= z.hEdge[r][c][std::min<int>(v, 3)];
        }
    }
    for (int r = 0; r < GRID_N; ++r) {
        for (int c = 0; c < GRID_N - 1; ++c) {
            const uint8_t v = st.vEdge[r][c];
            if (v) h ^= z.vEdge[r][c][std::min<int>(v, 3)];
        }
    }
    for (int r = 0; r < GRID_N - 1; ++r) {
        for (int c = 0; c < GRID_N - 1; ++c) {
            if (st.hCenter[r][c]) h ^= z.hCenter[r][c][1];
            if (st.vCenter[r][c]) h ^= z.vCenter[r][c][1];
        }
    }
    for (int p = 0; p < 2; ++p) {
        if (st.vines[p].active && st.vines[p].ttl > 0) {
            h ^= z.vine[p][st.vines[p].r][st.vines[p].gap][std::min<int>(st.vines[p].ttl, 4)];
        }
        if (st.fogs[p].active && st.fogs[p].ttl > 0) {
            h ^= z.fog[p][st.fogs[p].r][st.fogs[p].c][std::min<int>(st.fogs[p].ttl, 6)];
        }
    }
    return h;
}

struct alignas(16) TTEntry {
    std::atomic<uint64_t> keyXorData{0};
    std::atomic<uint64_t> data{0};
};

struct TTProbeResult {
    bool hit = false;
    Move bestMove = MOVE_NONE;
    int score = 0;
    int depth = 0;
    TTBound bound = TT_NONE;
};

class TranspositionTable {
public:
    static constexpr size_t NUM_ENTRIES = 1ULL << 22; // 4,194,304 * 16B = 64 MB
    static constexpr size_t MASK = NUM_ENTRIES - 1;

    TranspositionTable() : table_(NUM_ENTRIES) {}

    void newSearch() {
        generation_ = (generation_ + 1) & 63u;
    }

    void clear() {
        for (auto& e : table_) {
            e.keyXorData.store(0, std::memory_order_relaxed);
            e.data.store(0, std::memory_order_relaxed);
        }
        generation_ = 1;
    }

    TTProbeResult probe(uint64_t key, int ply) const {
        const TTEntry& e = table_[key & MASK];
        const uint64_t d = e.data.load(std::memory_order_relaxed);
        const uint64_t kxd = e.keyXorData.load(std::memory_order_relaxed);
        if (d == 0 || (kxd ^ d) != key) return {};

        TTProbeResult res;
        res.hit = true;
        res.bestMove = static_cast<Move>(d & 0xFFFFFFFFULL);
        const int16_t rawScore = static_cast<int16_t>((d >> 32) & 0xFFFFULL);
        res.score = scoreFromTT(rawScore, ply);
        res.depth = static_cast<int>((d >> 48) & 0xFFULL);
        res.bound = static_cast<TTBound>((d >> 56) & 0x3ULL);
        return res;
    }

    void store(uint64_t key, int ply, int depth, int score, TTBound bound, Move bestMove) {
        TTEntry& e = table_[key & MASK];
        const uint64_t oldD = e.data.load(std::memory_order_relaxed);
        const uint64_t oldKxd = e.keyXorData.load(std::memory_order_relaxed);
        const bool sameKey = (oldD != 0) && ((oldKxd ^ oldD) == key);
        const int oldDepth = static_cast<int>((oldD >> 48) & 0xFFULL);
        const uint8_t oldGen = static_cast<uint8_t>((oldD >> 58) & 0x3FULL);

        // Replace if empty, older generation, exact bound, or deeper search
        if (oldD == 0 || oldGen != generation_ || bound == TT_EXACT || !sameKey || depth >= oldDepth) {
            const uint32_t mv = (bestMove == MOVE_NONE && sameKey)
                                    ? static_cast<uint32_t>(oldD & 0xFFFFFFFFULL)
                                    : static_cast<uint32_t>(bestMove);
            const uint16_t sc = static_cast<uint16_t>(static_cast<int16_t>(scoreToTT(score, ply)));
            const uint8_t bg = static_cast<uint8_t>((bound & 0x3u) | ((generation_ & 0x3Fu) << 2));
            const uint64_t packed = static_cast<uint64_t>(mv) |
                                    (static_cast<uint64_t>(sc) << 32) |
                                    (static_cast<uint64_t>(depth & 0xFF) << 48) |
                                    (static_cast<uint64_t>(bg) << 56);
            e.data.store(packed, std::memory_order_relaxed);
            e.keyXorData.store(key ^ packed, std::memory_order_relaxed);
        }
    }

    int hashfullPermill() const {
        int used = 0;
        for (int i = 0; i < 1000; ++i) {
            const uint64_t d = table_[i].data.load(std::memory_order_relaxed);
            if (d != 0 && ((d >> 58) & 0x3FULL) == generation_) ++used;
        }
        return used;
    }

private:
    std::vector<TTEntry> table_;
    uint8_t generation_ = 1;
};

} // namespace fog
