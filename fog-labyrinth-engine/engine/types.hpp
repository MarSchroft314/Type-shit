#pragma once

#include <cstdint>
#include <string>
#include <cstring>

namespace fog {

constexpr int GRID_N = 11;
constexpr int NUM_CELLS = GRID_N * GRID_N; // 121
constexpr int INITIAL_SEALS = 12;
constexpr int MAX_SEALS_LIST = 32;
constexpr int MAX_MOVES = 384;
constexpr int MAX_PLY = 64;
constexpr int INF_SCORE = 32000;
constexpr int WIN_SCORE = 30000;

enum class Pathway : uint8_t {
    NONE = 0,
    DOOR = 1,
    TYRANT = 2,
    ERROR = 3,
    SUN = 4,
    GIANT = 5,
    EMPEROR = 6,
    SPECTATOR = 7,
    DEATH = 8,
    JUSTICIAR = 9,
    CHAINED = 10,
    MOON = 11,
    MOTHER = 12
};

enum class LawType : uint8_t {
    NONE = 0,
    NO_SEALS = 1,
    NO_STEPS = 2,
    NO_POWERS = 3
};

enum class MoveKind : uint8_t {
    STEP = 0,       // a = r, b = c
    SEAL_H = 1,     // a = r (0..9), b = c (0..9)
    SEAL_V = 2,     // a = r (0..9), b = c (0..9)
    PWR_DOOR = 3,   // a = r, b = c
    PWR_TYRANT = 4, // a = r, b = c
    PWR_ERROR = 5,  // a = 0, b = 0
    PWR_SUN = 6,    // a = sealIdx, b = 0
    PWR_GIANT_H = 7,// a = r (0..9), b = c (0..7)
    PWR_GIANT_V = 8,// a = r (0..7), b = c (0..9)
    PWR_EMPEROR = 9,// a = sealIdx, b = 0
    PWR_SPECTATOR_H = 10, // a = r (0..9), b = c (0..9)
    PWR_SPECTATOR_V = 11, // a = r (0..9), b = c (0..9)
    PWR_DEATH = 12, // a = sealIdx, b = 0
    PWR_JUSTICIAR = 13, // a = lawType (1..3), b = 0
    PWR_CHAINED = 14,   // a = 0, b = 0
    PWR_MOON = 15,      // a = r (1..9), b = c (1..9)
    PWR_MOTHER = 16,    // a = r (0..9), b = gap (0..10)
    PASS = 17           // a = 0, b = 0 (only when forced by law/chain)
};

// Packed 32-bit move: [kind:8][a:8][b:8][flags:8]
using Move = uint32_t;
constexpr Move MOVE_NONE = 0xFFFFFFFFu;

inline constexpr Move makeMove(MoveKind k, int a = 0, int b = 0, int flags = 0) {
    return (static_cast<uint32_t>(k) & 0xFFu) |
           ((static_cast<uint32_t>(a) & 0xFFu) << 8) |
           ((static_cast<uint32_t>(b) & 0xFFu) << 16) |
           ((static_cast<uint32_t>(flags) & 0xFFu) << 24);
}

inline constexpr MoveKind moveKind(Move m) { return static_cast<MoveKind>(m & 0xFFu); }
inline constexpr int moveA(Move m) { return static_cast<int>((m >> 8) & 0xFFu); }
inline constexpr int moveB(Move m) { return static_cast<int>((m >> 16) & 0xFFu); }
inline constexpr int moveFlags(Move m) { return static_cast<int>((m >> 24) & 0xFFu); }

inline bool isPowerMove(Move m) {
    MoveKind k = moveKind(m);
    return k >= MoveKind::PWR_DOOR && k <= MoveKind::PWR_MOTHER;
}

inline bool isSealMove(Move m) {
    MoveKind k = moveKind(m);
    return k == MoveKind::SEAL_H || k == MoveKind::SEAL_V;
}

enum class SealShape : uint8_t {
    SEAL_H = 0,
    SEAL_V = 1,
    GIANT_H = 2,
    GIANT_V = 3,
    DECOY_H = 4,
    DECOY_V = 5
};

struct SealEntry {
    uint8_t shape = 0; // SealShape
    uint8_t r = 0;
    uint8_t c = 0;
    uint8_t meta = 0;  // bit0: active, bit1: owner (0 or 1)

    bool active() const { return (meta & 1u) != 0; }
    int owner() const { return (meta >> 1) & 1u; }
    void setActive(bool v) { meta = v ? (meta | 1u) : (meta & ~1u); }
    void setOwner(int o) { meta = (meta & ~2u) | ((o & 1u) << 1); }
    SealShape getShape() const { return static_cast<SealShape>(shape); }
    bool isDecoy() const {
        auto s = getShape();
        return s == SealShape::DECOY_H || s == SealShape::DECOY_V;
    }
    bool isTwoTile() const {
        auto s = getShape();
        return s == SealShape::SEAL_H || s == SealShape::SEAL_V;
    }
};

struct MotherVine {
    uint8_t active = 0;
    uint8_t r = 0;
    uint8_t gap = 0;
    uint8_t ttl = 0; // remaining plies
};

struct MoonFog {
    uint8_t active = 0;
    uint8_t r = 0;
    uint8_t c = 0;
    uint8_t ttl = 0; // remaining plies
};

struct RulesConfig {
    uint8_t chainedBlocksAll = 0;     // 0 = blocks steps only, 1 = blocks whole turn
    uint8_t giantCostsSeal = 0;       // 0 = free power, 1 = also costs 1 seal from hand
    uint8_t emperorLastTwoLanes = 1;  // 1 = cannot rotate in last 2 lanes (r in 2..7), 0 = r in 1..8
};

struct GameState {
    uint8_t pR[2] = {10, 0};
    uint8_t pC[2] = {5, 5};
    uint8_t seals[2] = {INITIAL_SEALS, INITIAL_SEALS};
    uint8_t pathway[2] = {static_cast<uint8_t>(Pathway::DOOR), static_cast<uint8_t>(Pathway::DOOR)};
    uint8_t powerUsed[2] = {0, 0};
    uint8_t lawType[2] = {0, 0};     // LawType active ON player i
    uint8_t lawTurns[2] = {0, 0};    // turns remaining for player i
    uint8_t chainedTurns[2] = {0, 0}; // 1 if player i cannot step next turn
    uint8_t sideToMove = 0;
    uint8_t sealCount = 0;
    uint16_t plyCount = 0;
    RulesConfig rules{};

    // Edge & center occupancy counters (uint8_t reference-counted for safe Mother/Sun/Death/Emperor)
    uint8_t hEdge[GRID_N - 1][GRID_N]{};     // [10][11] between (r,c) and (r+1,c)
    uint8_t vEdge[GRID_N][GRID_N - 1]{};     // [11][10] between (r,c) and (r,c+1)
    uint8_t hCenter[GRID_N - 1][GRID_N - 1]{}; // [10][10]
    uint8_t vCenter[GRID_N - 1][GRID_N - 1]{}; // [10][10]

    SealEntry sealList[MAX_SEALS_LIST]{};
    MotherVine vines[2]{}; // 0 = P0's vine, 1 = P1's vine
    MoonFog fogs[2]{};     // 0 = P0's fog, 1 = P1's fog
    uint64_t hash = 0;
};

inline const char* pathwayName(Pathway p) {
    switch (p) {
        case Pathway::NONE: return "NONE";
        case Pathway::DOOR: return "DOOR";
        case Pathway::TYRANT: return "TYRANT";
        case Pathway::ERROR: return "ERROR";
        case Pathway::SUN: return "SUN";
        case Pathway::GIANT: return "GIANT";
        case Pathway::EMPEROR: return "EMPEROR";
        case Pathway::SPECTATOR: return "SPECTATOR";
        case Pathway::DEATH: return "DEATH";
        case Pathway::JUSTICIAR: return "JUSTICIAR";
        case Pathway::CHAINED: return "CHAINED";
        case Pathway::MOON: return "MOON";
        case Pathway::MOTHER: return "MOTHER";
    }
    return "NONE";
}

inline Pathway parsePathway(const std::string& s) {
    if (s == "DOOR") return Pathway::DOOR;
    if (s == "TYRANT") return Pathway::TYRANT;
    if (s == "ERROR") return Pathway::ERROR;
    if (s == "SUN") return Pathway::SUN;
    if (s == "GIANT") return Pathway::GIANT;
    if (s == "EMPEROR") return Pathway::EMPEROR;
    if (s == "SPECTATOR") return Pathway::SPECTATOR;
    if (s == "DEATH") return Pathway::DEATH;
    if (s == "JUSTICIAR") return Pathway::JUSTICIAR;
    if (s == "CHAINED") return Pathway::CHAINED;
    if (s == "MOON") return Pathway::MOON;
    if (s == "MOTHER") return Pathway::MOTHER;
    return Pathway::NONE;
}

inline const char* lawName(LawType l) {
    switch (l) {
        case LawType::NONE: return "NONE";
        case LawType::NO_SEALS: return "NO_SEALS";
        case LawType::NO_STEPS: return "NO_STEPS";
        case LawType::NO_POWERS: return "NO_POWERS";
    }
    return "NONE";
}

inline LawType parseLawType(const std::string& s) {
    if (s == "NO_SEALS") return LawType::NO_SEALS;
    if (s == "NO_STEPS") return LawType::NO_STEPS;
    if (s == "NO_POWERS") return LawType::NO_POWERS;
    return LawType::NONE;
}

inline std::string coordName(int r, int c) {
    char col = static_cast<char>('A' + c);
    int rowDisplay = GRID_N - r; // bottom row (r=10) -> 1, top row (r=0) -> 11
    return std::string(1, col) + std::to_string(rowDisplay);
}

inline std::string moveToString(Move m, const GameState* st = nullptr) {
    if (m == MOVE_NONE) return "none";
    MoveKind k = moveKind(m);
    int a = moveA(m);
    int b = moveB(m);
    switch (k) {
        case MoveKind::STEP:
            return "Step " + coordName(a, b);
        case MoveKind::SEAL_H:
            return "Seal H(" + coordName(a, b) + ")";
        case MoveKind::SEAL_V:
            return "Seal V(" + coordName(a, b) + ")";
        case MoveKind::PWR_DOOR:
            return "Door -> " + coordName(a, b);
        case MoveKind::PWR_TYRANT:
            return "Tyrant -> " + coordName(a, b);
        case MoveKind::PWR_ERROR:
            return "Error (Steal Seals)";
        case MoveKind::PWR_SUN:
            if (st && a < st->sealCount) {
                const auto& se = st->sealList[a];
                return std::string("Sun Burn ") +
                       ((se.getShape() == SealShape::SEAL_H || se.getShape() == SealShape::GIANT_H || se.getShape() == SealShape::DECOY_H) ? "H(" : "V(") +
                       coordName(se.r, se.c) + ")";
            }
            return "Sun Burn #" + std::to_string(a);
        case MoveKind::PWR_GIANT_H:
            return "Giant H(" + coordName(a, b) + ")";
        case MoveKind::PWR_GIANT_V:
            return "Giant V(" + coordName(a, b) + ")";
        case MoveKind::PWR_EMPEROR:
            if (st && a < st->sealCount) {
                const auto& se = st->sealList[a];
                return "Emperor Rotate(" + coordName(se.r, se.c) + ")";
            }
            return "Emperor Rotate #" + std::to_string(a);
        case MoveKind::PWR_SPECTATOR_H:
            return "Spectator H(" + coordName(a, b) + ")";
        case MoveKind::PWR_SPECTATOR_V:
            return "Spectator V(" + coordName(a, b) + ")";
        case MoveKind::PWR_DEATH:
            if (st && a < st->sealCount) {
                const auto& se = st->sealList[a];
                return "Death Reclaim(" + coordName(se.r, se.c) + ")";
            }
            return "Death Reclaim #" + std::to_string(a);
        case MoveKind::PWR_JUSTICIAR:
            return std::string("Justiciar ") + lawName(static_cast<LawType>(a));
        case MoveKind::PWR_CHAINED:
            return "Chained (Lock Rival)";
        case MoveKind::PWR_MOON:
            return "Moon Fog(" + coordName(a, b) + ")";
        case MoveKind::PWR_MOTHER:
            return "Mother Vine R" + std::to_string(GRID_N - a) + " Gap " + static_cast<char>('A' + b);
        case MoveKind::PASS:
            return "Pass (Locked)";
    }
    return "unknown";
}

} // namespace fog
