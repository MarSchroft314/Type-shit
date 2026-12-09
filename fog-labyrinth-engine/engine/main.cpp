#include "board.hpp"
#include "eval.hpp"
#include "search.hpp"
#include "tt.hpp"
#include "types.hpp"

#include <cctype>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace fog {

// Minimal self-contained JSON parser
struct JVal {
    enum Type { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } type = J_NULL;
    bool bval = false;
    int64_t nval = 0;
    std::string sval;
    std::vector<JVal> arr;
    std::map<std::string, JVal> obj;

    const JVal* get(const std::string& k) const {
        if (type != J_OBJ) return nullptr;
        auto it = obj.find(k);
        return (it == obj.end()) ? nullptr : &it->second;
    }
    std::string asStr(const std::string& def = "") const {
        return type == J_STR ? sval : def;
    }
    int64_t asInt(int64_t def = 0) const {
        return type == J_NUM ? nval : def;
    }
    bool asBool(bool def = false) const {
        return type == J_BOOL ? bval : def;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src), pos_(0) {}

    bool parse(JVal& out) {
        skipWs();
        if (!parseValue(out)) return false;
        skipWs();
        return pos_ == s_.size();
    }

private:
    const std::string& s_;
    size_t pos_;

    void skipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool parseValue(JVal& out) {
        skipWs();
        if (pos_ >= s_.size()) return false;
        char ch = s_[pos_];
        if (ch == '{') return parseObj(out);
        if (ch == '[') return parseArr(out);
        if (ch == '"') {
            out.type = JVal::J_STR;
            return parseStr(out.sval);
        }
        if (ch == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out.type = JVal::J_BOOL;
            out.bval = true;
            return true;
        }
        if (ch == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out.type = JVal::J_BOOL;
            out.bval = false;
            return true;
        }
        if (ch == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out.type = JVal::J_NULL;
            return true;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            return parseNum(out);
        }
        return false;
    }

    bool parseStr(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\' && pos_ < s_.size()) {
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNum(JVal& out) {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        try {
            out.type = JVal::J_NUM;
            out.nval = std::stoll(s_.substr(start, pos_ - start));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool parseArr(JVal& out) {
        ++pos_; // '['
        out.type = JVal::J_ARR;
        out.arr.clear();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            JVal item;
            if (!parseValue(item)) return false;
            out.arr.push_back(std::move(item));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }

    bool parseObj(JVal& out) {
        ++pos_; // '{'
        out.type = JVal::J_OBJ;
        out.obj.clear();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            skipWs();
            std::string k;
            if (!parseStr(k)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            JVal v;
            if (!parseValue(v)) return false;
            out.obj[std::move(k)] = std::move(v);
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }
};

inline std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

inline GameState parseGameState(const JVal& v) {
    GameState st;
    if (const auto* pr = v.get("pR"); pr && pr->type == JVal::J_ARR && pr->arr.size() >= 2) {
        st.pR[0] = static_cast<uint8_t>(std::clamp<int64_t>(pr->arr[0].asInt(10), 0, GRID_N - 1));
        st.pR[1] = static_cast<uint8_t>(std::clamp<int64_t>(pr->arr[1].asInt(0), 0, GRID_N - 1));
    }
    if (const auto* pc = v.get("pC"); pc && pc->type == JVal::J_ARR && pc->arr.size() >= 2) {
        st.pC[0] = static_cast<uint8_t>(std::clamp<int64_t>(pc->arr[0].asInt(5), 0, GRID_N - 1));
        st.pC[1] = static_cast<uint8_t>(std::clamp<int64_t>(pc->arr[1].asInt(5), 0, GRID_N - 1));
    }
    if (const auto* sl = v.get("seals"); sl && sl->type == JVal::J_ARR && sl->arr.size() >= 2) {
        st.seals[0] = static_cast<uint8_t>(std::clamp<int64_t>(sl->arr[0].asInt(12), 0, 25));
        st.seals[1] = static_cast<uint8_t>(std::clamp<int64_t>(sl->arr[1].asInt(12), 0, 25));
    }
    if (const auto* pw = v.get("pathway"); pw && pw->type == JVal::J_ARR && pw->arr.size() >= 2) {
        st.pathway[0] = static_cast<uint8_t>(parsePathway(pw->arr[0].asStr("DOOR")));
        st.pathway[1] = static_cast<uint8_t>(parsePathway(pw->arr[1].asStr("DOOR")));
    }
    if (const auto* pu = v.get("powerUsed"); pu && pu->type == JVal::J_ARR && pu->arr.size() >= 2) {
        st.powerUsed[0] = pu->arr[0].asInt(0) ? 1 : 0;
        st.powerUsed[1] = pu->arr[1].asInt(0) ? 1 : 0;
    }
    if (const auto* lt = v.get("lawType"); lt && lt->type == JVal::J_ARR && lt->arr.size() >= 2) {
        st.lawType[0] = static_cast<uint8_t>(parseLawType(lt->arr[0].asStr("NONE")));
        st.lawType[1] = static_cast<uint8_t>(parseLawType(lt->arr[1].asStr("NONE")));
    }
    if (const auto* ltr = v.get("lawTurns"); ltr && ltr->type == JVal::J_ARR && ltr->arr.size() >= 2) {
        st.lawTurns[0] = static_cast<uint8_t>(std::clamp<int64_t>(ltr->arr[0].asInt(0), 0, 3));
        st.lawTurns[1] = static_cast<uint8_t>(std::clamp<int64_t>(ltr->arr[1].asInt(0), 0, 3));
    }
    if (const auto* ch = v.get("chainedTurns"); ch && ch->type == JVal::J_ARR && ch->arr.size() >= 2) {
        st.chainedTurns[0] = ch->arr[0].asInt(0) ? 1 : 0;
        st.chainedTurns[1] = ch->arr[1].asInt(0) ? 1 : 0;
    }
    if (const auto* stm = v.get("sideToMove")) {
        st.sideToMove = stm->asInt(0) ? 1 : 0;
    }
    if (const auto* ply = v.get("plyCount")) {
        st.plyCount = static_cast<uint16_t>(std::max<int64_t>(0, ply->asInt(0)));
    }
    if (const auto* rules = v.get("rules")) {
        if (const auto* r1 = rules->get("chainedBlocksAll")) st.rules.chainedBlocksAll = r1->asBool(false) ? 1 : 0;
        if (const auto* r2 = rules->get("giantCostsSeal")) st.rules.giantCostsSeal = r2->asBool(false) ? 1 : 0;
        if (const auto* r3 = rules->get("emperorLastTwoLanes")) st.rules.emperorLastTwoLanes = r3->asBool(true) ? 1 : 0;
    }
    if (const auto* sList = v.get("sealList"); sList && sList->type == JVal::J_ARR) {
        st.sealCount = 0;
        for (const auto& item : sList->arr) {
            if (st.sealCount >= MAX_SEALS_LIST) break;
            SealEntry se{};
            if (const auto* sh = item.get("shape")) se.shape = static_cast<uint8_t>(parseShape(sh->asStr("SEAL_H")));
            if (const auto* r = item.get("r")) se.r = static_cast<uint8_t>(r->asInt(0));
            if (const auto* c = item.get("c")) se.c = static_cast<uint8_t>(c->asInt(0));
            bool act = true;
            if (const auto* a = item.get("active")) act = a->asBool(true);
            int own = 0;
            if (const auto* o = item.get("owner")) own = o->asInt(0) ? 1 : 0;
            se.setActive(act);
            se.setOwner(own);
            st.sealList[st.sealCount++] = se;
        }
    }
    if (const auto* vines = v.get("vines"); vines && vines->type == JVal::J_ARR) {
        for (size_t i = 0; i < 2 && i < vines->arr.size(); ++i) {
            const auto& vi = vines->arr[i];
            if (const auto* a = vi.get("active")) st.vines[i].active = a->asBool(false) ? 1 : 0;
            if (const auto* r = vi.get("r")) st.vines[i].r = static_cast<uint8_t>(r->asInt(0));
            if (const auto* g = vi.get("gap")) st.vines[i].gap = static_cast<uint8_t>(g->asInt(0));
            if (const auto* t = vi.get("ttl")) st.vines[i].ttl = static_cast<uint8_t>(t->asInt(0));
        }
    }
    if (const auto* fogs = v.get("fogs"); fogs && fogs->type == JVal::J_ARR) {
        for (size_t i = 0; i < 2 && i < fogs->arr.size(); ++i) {
            const auto& fi = fogs->arr[i];
            if (const auto* a = fi.get("active")) st.fogs[i].active = a->asBool(false) ? 1 : 0;
            if (const auto* r = fi.get("r")) st.fogs[i].r = static_cast<uint8_t>(r->asInt(0));
            if (const auto* c = fi.get("c")) st.fogs[i].c = static_cast<uint8_t>(c->asInt(0));
            if (const auto* t = fi.get("ttl")) st.fogs[i].ttl = static_cast<uint8_t>(t->asInt(0));
        }
    }
    rebuildEdges(st);
    return st;
}

inline const char* moveKindStr(MoveKind k) {
    switch (k) {
        case MoveKind::STEP: return "STEP";
        case MoveKind::SEAL_H: return "SEAL_H";
        case MoveKind::SEAL_V: return "SEAL_V";
        case MoveKind::PWR_DOOR: return "PWR_DOOR";
        case MoveKind::PWR_TYRANT: return "PWR_TYRANT";
        case MoveKind::PWR_ERROR: return "PWR_ERROR";
        case MoveKind::PWR_SUN: return "PWR_SUN";
        case MoveKind::PWR_GIANT_H: return "PWR_GIANT_H";
        case MoveKind::PWR_GIANT_V: return "PWR_GIANT_V";
        case MoveKind::PWR_EMPEROR: return "PWR_EMPEROR";
        case MoveKind::PWR_SPECTATOR_H: return "PWR_SPECTATOR_H";
        case MoveKind::PWR_SPECTATOR_V: return "PWR_SPECTATOR_V";
        case MoveKind::PWR_DEATH: return "PWR_DEATH";
        case MoveKind::PWR_JUSTICIAR: return "PWR_JUSTICIAR";
        case MoveKind::PWR_CHAINED: return "PWR_CHAINED";
        case MoveKind::PWR_MOON: return "PWR_MOON";
        case MoveKind::PWR_MOTHER: return "PWR_MOTHER";
        case MoveKind::PASS: return "PASS";
    }
    return "STEP";
}

inline std::string serializePathsJSON(const GameState& st) {
    std::ostringstream os;
    os << "[";
    for (int side = 0; side < 2; ++side) {
        if (side) os << ",";
        auto path = extractShortestPath(st, side);
        os << "[";
        for (size_t i = 0; i < path.size(); ++i) {
            if (i) os << ",";
            os << "[" << path[i].first << "," << path[i].second << "]";
        }
        os << "]";
    }
    os << "]";
    return os.str();
}

inline std::string serializeMovesArray(GameState& st) {
    Move moves[MAX_MOVES];
    const int n = generateMoves(st, moves, false);
    std::ostringstream os;
    os << "[";
    for (int i = 0; i < n; ++i) {
        if (i) os << ",";
        const Move m = moves[i];
        os << "{\"id\":" << m
           << ",\"kind\":\"" << moveKindStr(moveKind(m))
           << "\",\"a\":" << moveA(m)
           << ",\"b\":" << moveB(m)
           << ",\"label\":\"" << jsonEscape(moveToString(m, &st)) << "\"}";
    }
    os << "]";
    return os.str();
}

inline std::string serializeSearchInfo(const SearchInfo& info, const GameState& st, const char* typeName) {
    std::ostringstream os;
    os << "{\"type\":\"" << typeName << "\""
       << ",\"depth\":" << info.depth
       << ",\"nodes\":" << info.nodes
       << ",\"nps\":" << info.nps
       << ",\"timeMs\":" << info.timeMs
       << ",\"hashfull\":" << info.hashfull
       << ",\"pondering\":" << (info.pondering ? "true" : "false")
       << ",\"sideToMove\":" << int(st.sideToMove)
       << ",\"lines\":[";
    for (size_t i = 0; i < info.lines.size(); ++i) {
        if (i) os << ",";
        const auto& l = info.lines[i];
        // Normalize score to P0's perspective ("+ means P0 winning, - means P1 winning")
        const int p0Score = (st.sideToMove == 0) ? l.score : -l.score;
        const int p0Win = (st.sideToMove == 0) ? l.winInMoves : -l.winInMoves;
        os << "{\"rank\":" << l.rank
           << ",\"score\":" << l.score
           << ",\"p0Score\":" << p0Score
           << ",\"isWin\":" << (l.isWinScore ? "true" : "false")
           << ",\"winIn\":" << l.winInMoves
           << ",\"p0WinIn\":" << p0Win
           << ",\"move\":" << l.move
           << ",\"kind\":\"" << moveKindStr(moveKind(l.move)) << "\""
           << ",\"a\":" << moveA(l.move)
           << ",\"b\":" << moveB(l.move)
           << ",\"label\":\"" << jsonEscape(l.moveLabel) << "\""
           << ",\"pv\":[";
        for (size_t j = 0; j < l.pv.size(); ++j) {
            if (j) os << ",";
            os << "{\"id\":" << l.pv[j]
               << ",\"kind\":\"" << moveKindStr(moveKind(l.pv[j])) << "\""
               << ",\"a\":" << moveA(l.pv[j])
               << ",\"b\":" << moveB(l.pv[j])
               << ",\"label\":\"" << jsonEscape(l.pvLabels[j]) << "\"}";
        }
        os << "]}";
    }
    os << "]}";
    return os.str();
}

inline int runSelfTestsAndBench(SearchEngine& engine) {
    int failures = 0;
    auto check = [&](bool cond, const char* name) {
        if (!cond) {
            std::cerr << "[FAIL] " << name << "\n";
            ++failures;
        } else {
            std::cerr << "[PASS] " << name << "\n";
        }
    };

    // 1. Initial distances
    GameState init;
    check(bfsDist(init, 0) == 10 && bfsDist(init, 1) == 10 && winnerOf(init) == -1,
          "Initial 11x11 distances == 10");

    // 2. Wall-trap rejection across entire row
    {
        GameState trap;
        trap.pR[0] = 10; trap.pC[0] = 5;
        // Place H walls across columns 0..8, leaving only cols 9..10 open
        for (int c = 0; c <= 6; c += 2) {
            trap = applyMove(trap, makeMove(MoveKind::SEAL_H, 8, c));
            trap.sideToMove = 0;
        }
        // Now placing SEAL_H(8, 8) leaves col 10 open, legal:
        check(canPlaceSealH(trap, 8, 8), "Leaving 1-column gap is legal");
        trap = applyMove(trap, makeMove(MoveKind::SEAL_H, 8, 8));
        // Now cols 0..9 are blocked; only col 10 is open.
        // Putting SEAL_V(8, 9) blocks col 10 vertical exit if row 9..10 is walled off,
        // or SEAL_H(7, 9) + SEAL_V(7, 9) can enclose. Test explicit enclosure of P0 at (10,5):
        GameState box;
        box.hEdge[9][5] = 1;
        box.vEdge[10][4] = 1;
        box.vEdge[10][5] = 1;
        // Wait: P0 at (10,5) has top blocked, left blocked, right blocked -> trapped!
        check(bfsDist(box, 0) == 255, "BFS detects full enclosure");
        GameState boxTest;
        boxTest = applyMove(boxTest, makeMove(MoveKind::SEAL_H, 9, 4)); // blocks (10,4)-(9,4) and (10,5)-(9,5)
        boxTest.sideToMove = 0;
        boxTest = applyMove(boxTest, makeMove(MoveKind::SEAL_V, 9, 3)); // blocks left of (10,4)
        boxTest.sideToMove = 0;
        // Now placing SEAL_V(9, 5) closes the box around (10,4)&(10,5) -> must be rejected!
        check(!canPlaceSealV(boxTest, 9, 5), "Wall-trap rejection blocks closing enclosure");
    }

    // 3. Door last-two-lane restriction
    {
        GameState doorSt;
        doorSt.pathway[0] = static_cast<uint8_t>(Pathway::DOOR);
        doorSt.pR[0] = 2; doorSt.pC[0] = 5;
        doorSt.hEdge[1][5] = 1; // wall directly north between row 2 and row 1
        doorSt.vEdge[2][5] = 1; // wall directly east between col 5 and col 6
        Move moves[MAX_MOVES];
        int n = generateMoves(doorSt, moves, false);
        bool hasDoorNorthToRow1 = false;
        bool hasDoorEastToRow2 = false;
        for (int i = 0; i < n; ++i) {
            if (moveKind(moves[i]) == MoveKind::PWR_DOOR) {
                if (moveA(moves[i]) == 1 && moveB(moves[i]) == 5) hasDoorNorthToRow1 = true;
                if (moveA(moves[i]) == 2 && moveB(moves[i]) == 6) hasDoorEastToRow2 = true;
            }
        }
        check(!hasDoorNorthToRow1 && hasDoorEastToRow2, "Door forbids landing in last 2 lanes (r<=1) but allows r=2");
    }

    // 4. Justiciar 1-step-from-goal restriction
    {
        GameState justSt;
        justSt.pathway[0] = static_cast<uint8_t>(Pathway::JUSTICIAR);
        justSt.pR[1] = 9; justSt.pC[1] = 5; // P1 is 1 step from goal r=10
        Move moves[MAX_MOVES];
        int n = generateMoves(justSt, moves, false);
        bool hasNoSeals = false, hasNoSteps = false, hasNoPowers = false;
        for (int i = 0; i < n; ++i) {
            if (moveKind(moves[i]) == MoveKind::PWR_JUSTICIAR) {
                if (moveA(moves[i]) == int(LawType::NO_SEALS)) hasNoSeals = true;
                if (moveA(moves[i]) == int(LawType::NO_STEPS)) hasNoSteps = true;
                if (moveA(moves[i]) == int(LawType::NO_POWERS)) hasNoPowers = true;
            }
        }
        check(hasNoSeals && !hasNoSteps && !hasNoPowers, "Justiciar allows only NO_SEALS when rival is 1 step from goal");
    }

    // 5. Mother Vine expiration after 4 plies
    {
        GameState mSt;
        mSt.pathway[0] = static_cast<uint8_t>(Pathway::MOTHER);
        mSt = applyMove(mSt, makeMove(MoveKind::PWR_MOTHER, 5, 10));
        check(mSt.vines[0].active == 1 && mSt.hEdge[5][0] == 1 && mSt.hEdge[5][10] == 0,
              "Mother vine sets hEdge across row except gap");
        for (int p = 0; p < 4; ++p) {
            mSt = applyMove(mSt, makeMove(MoveKind::PASS, 0, 0));
        }
        check(mSt.vines[0].active == 0 && mSt.hEdge[5][0] == 0,
              "Mother vine expires cleanly after 4 plies");
    }

    // 6. Forced Win-in-1 detection
    {
        GameState wSt;
        wSt.pR[0] = 1; wSt.pC[0] = 5;
        SearchInfo res;
        engine.startSearch(wSt, 500, 1, 4, false, [&](const SearchInfo& info, bool isFinal) {
            if (isFinal) res = info;
        }, false);
        check(!res.lines.empty() && moveKind(res.lines[0].move) == MoveKind::STEP &&
              moveA(res.lines[0].move) == 0 && res.lines[0].isWinScore,
              "Engine finds forced Win-in-1 immediately");
    }

    // 7. Ponder -> Stop clean cancellation
    {
        GameState pSt;
        int infoCount = 0;
        engine.startSearch(pSt, 0, 3, 4, true, [&](const SearchInfo&, bool) {
            ++infoCount;
        }, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        engine.stop();
        check(!engine.isRunning(), "Ponder stops cleanly on stop()");
    }

    // 8. Incremental Zobrist hash exactness
    {
        GameState hSt;
        rebuildEdges(hSt);
        bool hashOk = (hSt.hash == computeHash(hSt));
        hSt.pathway[0] = static_cast<uint8_t>(Pathway::DOOR);
        hSt.pathway[1] = static_cast<uint8_t>(Pathway::JUSTICIAR);
        rebuildEdges(hSt);

        hSt = applyMove(hSt, makeMove(MoveKind::STEP, 9, 5));
        hashOk = hashOk && (hSt.hash == computeHash(hSt));
        hSt = applyMove(hSt, makeMove(MoveKind::SEAL_H, 8, 5));
        hashOk = hashOk && (hSt.hash == computeHash(hSt));
        hSt = applyMove(hSt, makeMove(MoveKind::SEAL_V, 2, 4));
        hashOk = hashOk && (hSt.hash == computeHash(hSt));
        hSt = applyMove(hSt, makeMove(MoveKind::PWR_JUSTICIAR, int(LawType::NO_SEALS), 0));
        hashOk = hashOk && (hSt.hash == computeHash(hSt));
        hSt = applyMove(hSt, makeMove(MoveKind::STEP, 8, 5));
        hashOk = hashOk && (hSt.hash == computeHash(hSt));
        hSt = applyMove(hSt, makeMove(MoveKind::PWR_DOOR, 7, 5));
        hashOk = hashOk && (hSt.hash == computeHash(hSt));
        check(hashOk, "Incremental Zobrist hash matches computeHash across moves");
    }

    // 9. Shortest path extraction
    {
        GameState pSt;
        rebuildEdges(pSt);
        auto p0 = extractShortestPath(pSt, 0);
        auto p1 = extractShortestPath(pSt, 1);
        check(p0.size() == 11 && p0.back().first == 0 && p1.size() == 11 && p1.back().first == 10,
              "Shortest path extraction returns valid goal paths");
    }

    // 10. 3.5s Multi-threaded Benchmarks (8 threads, Multi-PV 3 and Multi-PV 1)
    {
        engine.clearTT();
        GameState bSt;
        rebuildEdges(bSt);
        SearchInfo finalInfo3;
        engine.startSearch(bSt, 3500, 3, 8, false, [&](const SearchInfo& info, bool isFinal) {
            if (isFinal) finalInfo3 = info;
        }, false);
        std::cout << serializeSearchInfo(finalInfo3, bSt, "bench") << "\n";
        check(finalInfo3.depth >= 4 && finalInfo3.nodes > 50000,
              "3.5s 8-thread Multi-PV 3 benchmark completed >= depth 4");

        engine.clearTT();
        SearchInfo finalInfo1;
        engine.startSearch(bSt, 3500, 1, 8, false, [&](const SearchInfo& info, bool isFinal) {
            if (isFinal) finalInfo1 = info;
        }, false);
        std::cout << serializeSearchInfo(finalInfo1, bSt, "bench_1pv") << "\n";
        check(finalInfo1.depth >= 5 && finalInfo1.nodes > 50000,
              "3.5s 8-thread Multi-PV 1 benchmark completed >= depth 5");
    }

    return failures;
}

} // namespace fog

int main(int argc, char** argv) {
    using namespace fog;
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout.setf(std::ios::unitbuf);

    SearchEngine engine;
    std::mutex outMtx;

    auto emit = [&](const std::string& line) {
        std::lock_guard<std::mutex> lk(outMtx);
        std::cout << line << "\n" << std::flush;
    };

    // CLI quick bench flag
    if (argc > 1 && std::string(argv[1]) == "--bench") {
        int fails = runSelfTestsAndBench(engine);
        return fails == 0 ? 0 : 1;
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        JVal msg;
        JsonParser parser(line);
        if (!parser.parse(msg) || msg.type != JVal::J_OBJ) {
            emit("{\"type\":\"error\",\"message\":\"Invalid JSON\"}");
            continue;
        }
        const auto* cmdVal = msg.get("cmd");
        if (!cmdVal) {
            emit("{\"type\":\"error\",\"message\":\"Missing cmd\"}");
            continue;
        }
        const std::string cmd = cmdVal->asStr();

        if (cmd == "quit") {
            engine.stop();
            emit("{\"type\":\"bye\"}");
            break;
        } else if (cmd == "stop") {
            engine.stop();
            emit("{\"type\":\"stopped\"}");
        } else if (cmd == "clear") {
            engine.clearTT();
            emit("{\"type\":\"cleared\"}");
        } else if (cmd == "init") {
            engine.stop();
            GameState st;
            if (const auto* p0 = msg.get("p0Pathway")) st.pathway[0] = static_cast<uint8_t>(parsePathway(p0->asStr("DOOR")));
            if (const auto* p1 = msg.get("p1Pathway")) st.pathway[1] = static_cast<uint8_t>(parsePathway(p1->asStr("DOOR")));
            if (const auto* ft = msg.get("firstTurn")) st.sideToMove = ft->asInt(0) ? 1 : 0;
            if (const auto* rules = msg.get("rules")) {
                if (const auto* r1 = rules->get("chainedBlocksAll")) st.rules.chainedBlocksAll = r1->asBool(false) ? 1 : 0;
                if (const auto* r2 = rules->get("giantCostsSeal")) st.rules.giantCostsSeal = r2->asBool(false) ? 1 : 0;
                if (const auto* r3 = rules->get("emperorLastTwoLanes")) st.rules.emperorLastTwoLanes = r3->asBool(true) ? 1 : 0;
            }
            rebuildEdges(st);
            const int d0 = bfsDist(st, 0);
            const int d1 = bfsDist(st, 1);
            std::ostringstream os;
            os << "{\"type\":\"state\",\"state\":" << serializeStateJSON(st)
               << ",\"dist\":[" << d0 << "," << d1 << "]"
               << ",\"winner\":" << winnerOf(st)
               << ",\"paths\":" << serializePathsJSON(st)
               << ",\"moves\":" << serializeMovesArray(st) << "}";
            emit(os.str());
        } else if (cmd == "legal") {
            const auto* stVal = msg.get("state");
            if (!stVal) {
                emit("{\"type\":\"error\",\"message\":\"Missing state\"}");
                continue;
            }
            GameState st = parseGameState(*stVal);
            const int d0 = bfsDist(st, 0);
            const int d1 = bfsDist(st, 1);
            std::ostringstream os;
            os << "{\"type\":\"legal\",\"dist\":[" << d0 << "," << d1 << "]"
               << ",\"winner\":" << winnerOf(st)
               << ",\"paths\":" << serializePathsJSON(st)
               << ",\"moves\":" << serializeMovesArray(st) << "}";
            emit(os.str());
        } else if (cmd == "preview") {
            const auto* stVal = msg.get("state");
            const auto* mvVal = msg.get("move");
            if (!stVal || !mvVal) {
                emit("{\"type\":\"error\",\"message\":\"Missing state or move\"}");
                continue;
            }
            GameState st = parseGameState(*stVal);
            const int oldD0 = bfsDist(st, 0);
            const int oldD1 = bfsDist(st, 1);
            const Move m = static_cast<Move>(mvVal->asInt(0));
            GameState nextSt = applyMove(st, m);
            const int d0 = bfsDist(nextSt, 0);
            const int d1 = bfsDist(nextSt, 1);
            std::ostringstream os;
            os << "{\"type\":\"preview\",\"dist\":[" << d0 << "," << d1 << "]"
               << ",\"delta\":[" << (d0 - oldD0) << "," << (d1 - oldD1) << "]"
               << ",\"paths\":" << serializePathsJSON(nextSt) << "}";
            emit(os.str());
        } else if (cmd == "apply") {
            const auto* stVal = msg.get("state");
            const auto* mvVal = msg.get("move");
            if (!stVal || !mvVal) {
                emit("{\"type\":\"error\",\"message\":\"Missing state or move\"}");
                continue;
            }
            GameState st = parseGameState(*stVal);
            const Move m = static_cast<Move>(mvVal->asInt(0));
            // Validate legality against full move list
            Move legalMoves[MAX_MOVES];
            const int n = generateMoves(st, legalMoves, false);
            bool found = false;
            for (int i = 0; i < n; ++i) {
                if (legalMoves[i] == m) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                emit("{\"type\":\"error\",\"message\":\"Illegal move\"}");
                continue;
            }
            GameState nextSt = applyMove(st, m);
            const int d0 = bfsDist(nextSt, 0);
            const int d1 = bfsDist(nextSt, 1);
            std::ostringstream os;
            os << "{\"type\":\"state\",\"state\":" << serializeStateJSON(nextSt)
               << ",\"dist\":[" << d0 << "," << d1 << "]"
               << ",\"winner\":" << winnerOf(nextSt)
               << ",\"paths\":" << serializePathsJSON(nextSt)
               << ",\"moves\":" << serializeMovesArray(nextSt) << "}";
            emit(os.str());
        } else if (cmd == "go" || cmd == "ponder") {
            const auto* stVal = msg.get("state");
            if (!stVal) {
                emit("{\"type\":\"error\",\"message\":\"Missing state\"}");
                continue;
            }
            GameState st = parseGameState(*stVal);
            const int movetime = static_cast<int>(msg.get("movetime") ? msg.get("movetime")->asInt(3500) : 3500);
            const int multipv = static_cast<int>(msg.get("multipv") ? msg.get("multipv")->asInt(3) : 3);
            const int threads = static_cast<int>(msg.get("threads") ? msg.get("threads")->asInt(8) : 8);
            const bool isPonder = (cmd == "ponder");
            const uint64_t reqId = static_cast<uint64_t>(msg.get("reqId") ? msg.get("reqId")->asInt(0) : 0);

            engine.startSearch(st, movetime, multipv, threads, isPonder,
                [&, st, reqId, isPonder](const SearchInfo& info, bool isFinal) {
                    std::string body = serializeSearchInfo(info, st, isFinal ? "bestmove" : "info");
                    // Inject reqId cleanly
                    if (reqId > 0 && body.size() > 2) {
                        body = "{\"reqId\":" + std::to_string(reqId) + "," + body.substr(1);
                    }
                    emit(body);
                },
                true);
        } else if (cmd == "bench") {
            engine.stop();
            int fails = runSelfTestsAndBench(engine);
            emit("{\"type\":\"bench_done\",\"failures\":" + std::to_string(fails) + "}");
        } else {
            emit("{\"type\":\"error\",\"message\":\"Unknown command\"}");
        }
    }

    engine.stop();
    return 0;
}
