#pragma once

#include "types.hpp"
#include "zobrist.hpp"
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
