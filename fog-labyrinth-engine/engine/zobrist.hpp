#pragma once

#include "types.hpp"
#include <algorithm>
#include <cstdint>

namespace fog {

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

} // namespace fog
