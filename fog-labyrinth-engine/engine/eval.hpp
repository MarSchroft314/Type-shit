#pragma once

#include "board.hpp"
#include <algorithm>
#include <cmath>

namespace fog {

inline int pathwayPotential(const GameState& st, int p, int dOpp) {
    if (st.powerUsed[p] != 0) return 0;
    if (st.lawType[p] == static_cast<uint8_t>(LawType::NO_POWERS)) return 10;

    const int opp = p ^ 1;
    const Pathway pw = static_cast<Pathway>(st.pathway[p]);
    switch (pw) {
        case Pathway::NONE: return 0;
        case Pathway::DOOR: {
            int val = 55;
            // Worth more when walls exist on the board
            int walls = 0;
            for (int i = 0; i < st.sealCount; ++i) {
                if (st.sealList[i].active() && !st.sealList[i].isDecoy()) ++walls;
            }
            val += std::min(4, walls) * 10;
            return val;
        }
        case Pathway::TYRANT:
            return 85;
        case Pathway::ERROR:
            return std::min<int>(2, st.seals[opp]) * 40;
        case Pathway::SUN: {
            int realWalls = 0;
            for (int i = 0; i < st.sealCount; ++i) {
                if (st.sealList[i].active() && !st.sealList[i].isDecoy()) ++realWalls;
            }
            return 35 + std::min(4, realWalls) * 14;
        }
        case Pathway::GIANT:
            return (st.rules.giantCostsSeal && st.seals[p] == 0) ? 0 : 78;
        case Pathway::EMPEROR: {
            int rot = 0;
            const int minR = st.rules.emperorLastTwoLanes ? 2 : 1;
            const int maxR = st.rules.emperorLastTwoLanes ? 7 : 8;
            for (int i = 0; i < st.sealCount; ++i) {
                const auto& se = st.sealList[i];
                if (se.active() && se.isTwoTile() && se.r >= minR && se.r <= maxR) ++rot;
            }
            return 35 + std::min(3, rot) * 12;
        }
        case Pathway::SPECTATOR:
            return 25;
        case Pathway::DEATH: {
            int ownTwo = 0;
            for (int i = 0; i < st.sealCount; ++i) {
                const auto& se = st.sealList[i];
                if (se.active() && se.isTwoTile() && se.owner() == p) ++ownTwo;
            }
            return ownTwo > 0 ? 58 : 18;
        }
        case Pathway::JUSTICIAR:
            return (dOpp <= 4 && dOpp > 1) ? 105 : 75;
        case Pathway::CHAINED:
            return 78;
        case Pathway::MOON:
            return 22;
        case Pathway::MOTHER:
            return 85;
    }
    return 0;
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

    int score = (dOpp - dMe) * 100;

    // Tempo bonus for side to move
    score += 42;

    // Face-to-face leap potential
    if (std::abs(int(st.pR[0]) - int(st.pR[1])) + std::abs(int(st.pC[0]) - int(st.pC[1])) == 1 &&
        edgeOpen(st, st.pR[0], st.pC[0], st.pR[1], st.pC[1])) {
        score += 18;
    }

    // Bottleneck / corridor redundancy
    if (st.seals[opp] > 0) {
        if (exitsMe == 1) score -= 18;
        else if (exitsMe >= 3) score += 8;
    }
    if (st.seals[me] > 0) {
        if (exitsOpp == 1) score += 18;
        else if (exitsOpp >= 3) score -= 8;
    }

    // Seal economy (slightly non-linear when opponent is near goal)
    const int sealWeightMe = (dOpp <= 4) ? 38 : 31;
    const int sealWeightOpp = (dMe <= 4) ? 38 : 31;
    score += int(st.seals[me]) * sealWeightMe - int(st.seals[opp]) * sealWeightOpp;
    if (st.seals[me] == 0 && dOpp <= 6) score -= 24;
    if (st.seals[opp] == 0 && dMe <= 6) score += 24;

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

    // Slight central column preference early in the match
    if (st.plyCount < 18) {
        score -= (std::abs(int(st.pC[me]) - 5) - std::abs(int(st.pC[opp]) - 5)) * 4;
    }

    return score;
}

} // namespace fog
