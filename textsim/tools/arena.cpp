#include <set>
// Arena: plays many AI-vs-AI encounters to measure crew skill and AI doctrine.
//   arena <data dir> skill [seeds]        each matchup with side A's crew skill swept, side B at 0.5
//   arena <data dir> ai <levelA> <levelB> [seeds]   doctrine A vs doctrine B, sides swapped half the time
//   arena <data dir> grades [seeds]       every crew grade against every other, mirror matchups
//   arena <data dir> fleet <carriers> [seeds] [hours]   open-space fleet battle, equal fleets of 1-10 carrier groups a side
#include <algorithm>
#include <map>
#include "sf/ai.hpp"
#include "sf/world.hpp"
#include "../src/report/report.hpp"
#include "../src/report/lines.hpp"
#include <sstream>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace sf;

struct Unit { const char* cls; double x, y; };          // km, side A's frame (side B is mirrored)
struct Matchup { const char* name; std::vector<Unit> a, b; double gap; bool mirror; };

static std::vector<Matchup> matchups() {
    std::vector<Unit> battle = {{"battleship", 0, 0}, {"aa_cruiser", 3, 3}, {"destroyer", 6, -4}, {"destroyer", 6, 4}};
    std::vector<Unit> carrier = {{"carrier", 0, 0}, {"aa_cruiser", 3, 3}, {"destroyer", 5, -4}, {"destroyer", 5, 4}};
    std::vector<Unit> cruisers = {{"heavy_cruiser", 0, 0}, {"heavy_cruiser", 0, 6}, {"destroyer", 5, 3}};
    std::vector<Unit> flotilla = {{"destroyer", 0, 0}, {"destroyer", 0, 5}, {"destroyer", 0, -5}, {"frigate", 5, 0}};
    std::vector<Unit> shades = {{"shade_killer", 0, 0}, {"shade_hunter", 0, 20}};
    std::vector<Unit> screened = {{"battleship", 0, 0}, {"destroyer", 6, -4}, {"frigate", 8, 0}};
    return {
        {"Battle line (BB, AA, 2 DD each)", battle, battle, 130, true},
        {"Carrier duel (CV, AA, 2 DD each)", carrier, carrier, 300, true},
        {"Cruiser action (2 CA, DD each)", cruisers, cruisers, 110, true},
        {"Destroyer action (3 DD, FF each)", flotilla, flotilla, 90, true},
        {"Carrier group vs battle group", carrier, battle, 260, false},
        {"Shade raid vs screened battleship", shades, screened, 120, false},
    };
}


// Results table (2026-12-19): set SF_CSV=<file> and every run appends one row (header written when the file is new).
static void csvRow(const std::string& header, const std::string& row) {
    const char* path = std::getenv("SF_CSV"); if (!path || !*path) return;
    FILE* f = std::fopen(path, "a+"); if (!f) return;
    std::fseek(f, 0, SEEK_END); if (std::ftell(f) == 0) std::fprintf(f, "%s\n", header.c_str());
    std::fprintf(f, "%s\n", row.c_str()); std::fclose(f);
}
static std::string envOr(const char* k, const char* d) { const char* v = std::getenv(k); return v ? v : d; }
// a CSV field: commas inside a value ("veteran,cautious,Commodore Vey") become '/', so the row keeps its columns
static std::string envCsv(const char* k, const char* d) { std::string v = envOr(k, d); for (char& c : v) if (c == ',' || c == '\n') c = '/'; return v; }
struct Result { int winner; double lostA, lostB; };   // share of points lost

static Result play(const ClassDB& db, const Matchup& m, uint64_t seed, double skillA, double skillB, int levelA, int levelB, bool swap) {
    bool bFirst = std::getenv("ARENA_BFIRST") || (seed / 2) % 2;   // alternate which fleet is listed first too
    World w(db);
    w.sides.resize(2);
    // "swap" puts fleet A on side 1, so any advantage of starting west is cancelled out
    int sA = swap ? 1 : 0, sB = 1 - sA;
    w.sides[0].name = "West"; w.sides[1].name = "East";
    w.sides[0].ai = w.sides[1].ai = true;
    w.sides[0].searchDir = Vec2(1, 0); w.sides[1].searchDir = Vec2(-1, 0);
    w.seed = seed; w.timeLimit_s = 5 * 3600;
    Rng jit(seed * 7919 + 13);
    std::string err; int n = 0;
    auto place = [&](const std::vector<Unit>& us, int side, double skill) {
        for (auto& u : us) {
            double x = side == 0 ? -u.x : m.gap + u.x, y = u.y;
            double jx = jit.normal() * 4, jy = jit.normal() * 4; if (!std::getenv("ARENA_NOJIT")) { x += jx; y += jy; }
            std::string cs = (side == 0 ? "w" : "e") + std::to_string(++n);
            if (w.addShip(side, u.cls, cs, cs, Vec2(x, y), side == 0 ? 90 : 270, skill, err) < 0) { std::printf("setup: %s\n", err.c_str()); std::exit(2); }
        }
    };
    if (bFirst) { place(m.b, sB, skillB); place(m.a, sA, skillA); } else { place(m.a, sA, skillA); place(m.b, sB, skillB); }
    w.start();
    AIController ai0(0), ai1(1);
    auto cfg = [](AIController& ai, int lv) { if (lv >= 100) { ai.level = 2; ai.features = unsigned(lv - 100); } else ai.setLevel(lv); };   // 100+mask = single features
    cfg(ai0, sA == 0 ? levelA : levelB); cfg(ai1, sA == 1 ? levelA : levelB);
    bool trace = std::getenv("ARENA_TRACE");
    while (!w.result().over) { ai0.update(w); ai1.update(w); w.step(); auto ev = w.drainEvents();
        if (trace && int(w.time()) % 120 == 0 && w.time() > 0) { std::printf("t=%5.0f", w.time()); for (auto& sh : w.ships) std::printf(" %s%s:%.0f/%.0f", sh.side == sA ? "A" : "B", sh.cls->abbrev.c_str(), sh.hull, sh.shield); std::printf("\n"); }
        if (trace) for (auto& e : ev) if (e.kind == Ev::StrikeReleased || e.kind == Ev::TorpsShotDown || e.kind == Ev::AirKills || e.kind == Ev::SquadronDestroyed) { static int sd[2] = {0, 0}; if (e.kind == Ev::TorpsShotDown) { sd[e.side == sA ? 0 : 1]++; continue; } std::printf("  t=%5.0f ev%d side %s n=%d (torps shot down so far A:%d B:%d)\n", w.time(), int(e.kind), e.side == sA ? "A" : "B", e.count, sd[0], sd[1]); }
        if (trace) for (auto& e : ev) if (e.kind == Ev::SalvoResult || e.kind == Ev::ShipLost || e.kind == Ev::TorpHit || e.kind == Ev::TorpsLaunched || e.kind == Ev::ShieldsDown) {
            const Ship* a = w.ship(e.actor); if (!a) continue;
            std::printf("  t=%5.0f side%d %s %-14s kind=%d n=%d of %.0f\n", w.time(), a->side, a->side == sA ? "A" : "B", a->cls->key.c_str(), int(e.kind), e.count, e.value); } }
    if (trace) { for (auto& q : w.squads) std::printf("  squad side%d %s %s launched %d left %d mission %d t=%.0f\n", q.side, q.side == sA ? "A" : "B", q.cls->key.c_str(), q.launched, q.count, int(q.mission), q.launchedT);
        for (auto& sh : w.ships) std::printf("  ship %s %s hull %.0f%% pos %.0f,%.0f\n", sh.side == sA ? "A" : "B", sh.cls->key.c_str(), 100 * sh.hull / sh.cls->hull, sh.pos.x, sh.pos.y); }
    double startA = w.sides[sA].startPoints, startB = w.sides[sB].startPoints;
    double lostA = 1 - w.sidePoints(sA, true) / std::max(1.0, startA), lostB = 1 - w.sidePoints(sB, true) / std::max(1.0, startB);
    int win = w.result().winner == sA ? 0 : w.result().winner == sB ? 1 : -1;
    return {win, lostA, lostB};
}

struct Tally { int a = 0, b = 0, draw = 0; double lostA = 0, lostB = 0; int n = 0;
    void add(const Result& r) { (r.winner == 0 ? a : r.winner == 1 ? b : draw)++; lostA += r.lostA; lostB += r.lostB; ++n; }
    double winA() const { return n ? (a + 0.5 * draw) / n : 0; } };

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: arena <data dir> skill|ai|grades ...\n"); return 2; }
    ClassDB db; std::string err;
    if (!db.load(std::string(argv[1]) + "/classes.cfg", err)) { std::printf("%s\n", err.c_str()); return 2; }
    if (const char* d = std::getenv("MIDWAY_DEBRIS")) db.terrain.debris = std::atof(d);
    // SF_TUNE="key=value,key=value" overrides tuning.cfg for this run (2026-12-21: A/B tests without editing data files)
    if (const char* tv = std::getenv("SF_TUNE"); tv && *tv) { std::string t(tv); for (char& c : t) if (c == ',' || c == ';') c = '\n';
        std::vector<std::string> warn; db.tuning.loadText(t, "SF_TUNE", warn); for (auto& m : warn) { std::printf("%s\n", m.c_str()); return 2; } }   // space terrain: wrecks leave debris fields (overrides terrain.cfg)
    std::string mode = argv[2];
    auto ms = matchups();
    if (mode == "skill") {
        int seeds = argc > 3 ? std::atoi(argv[3]) : 40;
        std::printf("skill_weight %.2f (data/tuning.cfg)\n", db.tuning.skill_weight);
        double grid[] = {0.2, 0.35, 0.5, 0.65, 0.8, 0.95};
        std::printf("Side A crew skill swept, side B fixed at 0.50. %d battles per cell (sides swapped half the time).\n", seeds);
        std::printf("Each cell: A's win rate (draws count half) / A's points lost / B's points lost\n\n%-36s", "");
        for (double g : grid) std::printf("   A=%.2f          ", g); std::printf("\n");
        for (auto& m : ms) {
            std::printf("%-36s", m.name);
            for (double g : grid) {
                Tally t; for (int i = 0; i < seeds; ++i) t.add(play(db, m, 1000 + i, g, 0.5, 2, 2, i % 2));
                std::printf("  %3.0f%% %3.0f%%/%3.0f%%  ", 100 * t.winA(), 100 * t.lostA / t.n, 100 * t.lostB / t.n);
            }
            std::printf("\n"); std::fflush(stdout);
        }
    } else if (mode == "ai") {
        int la = std::atoi(argv[3]), lb = std::atoi(argv[4]); int seeds = argc > 5 ? std::atoi(argv[5]) : 40;
        std::printf("AI level %d (A) vs level %d (B), crews 0.50, %d battles per matchup\n", la, lb, seeds);
        Tally all;
        int only = std::getenv("ARENA_ONLY") ? std::atoi(std::getenv("ARENA_ONLY")) : -1; int mi = -1;
        for (auto& m : ms) {
            if (++mi, only >= 0 && mi != only) continue;
            Tally t, t2;
            for (int i = 0; i < seeds; ++i) { auto r = play(db, m, 5000 + i, 0.5, 0.5, la, lb, i % 2); t.add(r); all.add(r); }
            // the asymmetric matchups are also played with the fleets the other way round
            if (!m.mirror) for (int i = 0; i < seeds; ++i) { Matchup mm{m.name, m.b, m.a, m.gap, false}; auto r = play(db, mm, 7000 + i, 0.5, 0.5, la, lb, i % 2); t2.add(r); all.add(r); }
            std::printf("%-36s A wins %3.0f%%  lost A %3.0f%% B %3.0f%%  draws %d", m.name, 100 * t.winA(), 100 * t.lostA / t.n, 100 * t.lostB / t.n, t.draw);
            if (!m.mirror) std::printf("   | fleets swapped: A wins %3.0f%%  lost A %3.0f%% B %3.0f%%", 100 * t2.winA(), 100 * t2.lostA / t2.n, 100 * t2.lostB / t2.n);
            std::printf("\n"); std::fflush(stdout);
        }
        std::printf("Overall: A wins %.0f%%, A lost %.0f%% of its points, B lost %.0f%%\n", 100 * all.winA(), 100 * all.lostA / all.n, 100 * all.lostB / all.n);
    } else if (mode == "one") {   // one battle line game with a trace
        Matchup m = ms[std::atoi(argv[3])];
        if (argc > 6) {   // comma list of classes, spaced 6 km apart north-south
            static std::vector<std::string> names; names.clear(); std::string l = argv[6]; size_t p = 0;
            while (p != std::string::npos) { size_t q = l.find(',', p); names.push_back(l.substr(p, q == std::string::npos ? q : q - p)); p = q == std::string::npos ? q : q + 1; }
            m.a.clear(); for (size_t i = 0; i < names.size(); ++i) m.a.push_back({names[i].c_str(), 0, 6.0 * i});
            m.b = m.a; m.gap = std::atof(argv[7]); }
        int la = std::getenv("LA") ? std::atoi(std::getenv("LA")) : 2, lb = std::getenv("LB") ? std::atoi(std::getenv("LB")) : 2;
        auto r = play(db, m, std::atoi(argv[4]), 0.5, 0.5, la, lb, std::atoi(argv[5]));
        std::printf("winner %d lostA %.2f lostB %.2f\n", r.winner, r.lostA, r.lostB);
    } else if (mode == "midway" || mode == "siege") {   // the Outpost operation at Midway scale: day one, or the whole siege
        const bool siege = mode == "siege";
        int plan = argc > 5 ? std::atoi(argv[5]) : 0;   // attacker plan (see AIController::plan)
        int seeds = argc > 3 ? std::atoi(argv[3]) : 20; double hours = argc > 4 ? std::atof(argv[4]) * (siege ? 24 : 1) : (siege ? 240 : 12);
        // defender = side 0 (west, Outpost at the origin), attacker = side 1 (east, arriving ~450-600 km out)
        std::vector<Unit> D = {{"outpost", 0, 0},
            {"carrier", -40, 150}, {"carrier", -45, 158}, {"carrier", -35, 142}, {"aa_cruiser", -32, 152}, {"aa_cruiser", -48, 146},
            {"destroyer", -28, 160}, {"destroyer", -52, 160}, {"destroyer", -30, 138}, {"destroyer", -50, 138}, {"destroyer", -40, 168}, {"destroyer", -40, 132},
            {"battleship", 60, 0}, {"battleship", 60, 8}, {"heavy_cruiser", 66, -6}, {"heavy_cruiser", 66, 14}, {"destroyer", 72, -2}, {"destroyer", 72, 10}, {"destroyer", 54, -8}, {"destroyer", 54, 16},
            {"frigate", 180, 60}, {"destroyer", 176, 66}, {"frigate", 180, -60}, {"destroyer", 176, -66},
            {"shade_hunter", 120, 0}, {"shade_killer", 150, 40}};
        std::vector<Unit> A = {
            {"carrier", 450, 60}, {"carrier", 455, 70}, {"carrier", 445, 50}, {"carrier", 460, 55}, {"light_carrier", 440, 66},
            {"aa_cruiser", 438, 58}, {"aa_cruiser", 462, 64}, {"destroyer", 432, 52}, {"destroyer", 432, 70}, {"destroyer", 468, 48}, {"destroyer", 468, 74},
            {"destroyer", 450, 40}, {"destroyer", 450, 82}, {"destroyer", 425, 61}, {"destroyer", 475, 61},
            {"battleship", 470, -20}, {"battleship", 470, -12}, {"heavy_cruiser", 462, -26}, {"heavy_cruiser", 462, -6}, {"destroyer", 456, -16}, {"destroyer", 478, -28}, {"destroyer", 478, -4},
            {"battleship", 600, -20}, {"battleship", 600, -12}, {"aa_cruiser", 594, -16}, {"aa_cruiser", 606, -16}, {"destroyer", 592, -24}, {"destroyer", 592, -8},
            {"troop_transport", 620, 40}, {"troop_transport", 624, 46}, {"troop_transport", 616, 34}, {"destroyer", 612, 40},
            {"shade_killer", 330, 30}, {"shade_killer", 340, 70}, {"shade_hunter", 320, 50}};
        // gun-line assault on the outpost (Jared 2026-12-24): MIDWAY_GUNLINE = number of attacking battleships. No carriers on either
        // side; the station keeps its own air wing. Each pair of battleships brings 2 heavy cruisers, an AA cruiser and 4 destroyers.
        if (const char* x = std::getenv("MIDWAY_GUNLINE"); x && std::atoi(x) > 0) {
            D = {{"outpost", 0, 0}, {"heavy_cruiser", 20, 14}, {"heavy_cruiser", 20, -14}, {"destroyer", 28, 20}, {"destroyer", 28, -20}, {"destroyer", 30, 6}, {"destroyer", 30, -6}, {"frigate", 90, 40}, {"frigate", 90, -40}};
            A.clear();
            for (int k = 0; k < std::atoi(x); ++k) {
                const double ax = 250 + 14 * (k / 2), ay = (k % 2 ? 1 : -1) * 6 + (k / 2 % 2 ? 30 : -30);
                A.push_back({"battleship", ax, ay}); A.push_back({"heavy_cruiser", ax - 8, ay + 4}); A.push_back({"destroyer", ax - 14, ay - 4}); A.push_back({"destroyer", ax + 8, ay + 8});
                if (k % 2 == 0) A.push_back({"aa_cruiser", ax - 4, ay + 6});
            }
        }
        if (const char* x = std::getenv("MIDWAY_EXTRA_CV")) for (int k = 0; k < std::atoi(x); ++k) {   // what-if: a bigger attacking carrier force (each CV + AA cruiser + 2 DD)
            double yy = 100 + 14 * k; A.push_back({"carrier", 452, yy}); A.push_back({"aa_cruiser", 444, yy + 4}); A.push_back({"destroyer", 440, yy - 4}); A.push_back({"destroyer", 464, yy + 6}); }
        if (const char* x = std::getenv("MIDWAY_DE")) for (int k = 0; k < std::atoi(x); ++k) {   // what-if (weapons follow-up 4): shield-wall escorts with each side's carriers
            D.push_back({"destroyer_escort", -42.0 + 4 * k, 150}); A.push_back({"destroyer_escort", 448.0 + 4 * k, 62}); }
        if (const char* ew = std::getenv("MIDWAY_EW"); ew && std::string(ew) != "0" && std::string(ew) != "off" && *ew) {   // siege tools (Jared 2026-12-18): jammers with the carriers, radar-killers forward
            A.push_back({"ew_destroyer", 446, 62}); A.push_back({"ew_destroyer", 456, 52});
            A.push_back({"shade_artillery", 335, 15}); A.push_back({"shade_artillery", 335, 85}); }
        if (siege) { A.push_back({"ammo_ship", 800, 60}); A.push_back({"ammo_ship", 806, 66}); A.push_back({"destroyer", 798, 72}); A.push_back({"destroyer", 808, 54}); }
        // force-ratio test (Jared 2026-12-19): MIDWAY_ATT_SCALE = x scales the whole attacking fleet, support included:
        // each unit appears floor(x) times, and every unit gets one more copy at rate frac(x) (spread evenly down the list)
        if (const char* sc = std::getenv("MIDWAY_ATT_SCALE")) if (double x = std::atof(sc); x > 0 && x != 1) {
            std::vector<Unit> B; double acc = 0.5; const int whole = int(x); const double frac = x - whole;
            for (auto& u : A) { int copies = whole; acc += frac; if (acc >= 1) { ++copies; acc -= 1; }
                for (int c = 0; c < copies; ++c) B.push_back({u.cls, u.x + 9 * c, u.y + (c % 2 ? 1 : -1) * 7 * ((c + 1) / 2)}); }
            A = B; }
        // fleet-scale test (2026-12-21): MIDWAY_DEF_SCALE = whole number n copies every defending ship n times (the Outpost
        // stays single). With MIDWAY_ATT_SCALE = n too, both fleets grow together (n = 2 is about 10 carriers a side).
        if (const char* sc = std::getenv("MIDWAY_DEF_SCALE")) if (double x = std::atof(sc); x > 1) {
            std::vector<Unit> B; int whole = int(x); for (auto& u : D) { int copies = std::string(u.cls) == "outpost" ? 1 : whole;
                for (int c = 0; c < copies; ++c) B.push_back({u.cls, u.x - 9 * c, u.y + (c % 2 ? 1 : -1) * 7 * ((c + 1) / 2)}); } D = B; }
        int endedAtt = 0, endedTime = 0, endedSpent = 0; double endDaySum = 0;
        struct Agg { int captured = 0; int attWin = 0, defWin = 0, draw = 0, outpostOut = 0; std::map<std::string, int> lostD, lostA; double stnHull = 0, stnShield = 0; int bays = 0, guns = 0, sgen = 0, stores = 0; double firstD = 0, firstA = 0; int firstDn = 0, firstAn = 0, dFirst = 0, aFirst = 0; double airD = 0, airA = 0, airLD = 0, airLA = 0; double ptsD = 0, ptsA = 0; } g;
        const int firstSeed = std::getenv("SIEGE_FIRST") ? std::atoi(std::getenv("SIEGE_FIRST")) : 0;   // run seeds firstSeed .. firstSeed+seeds-1
        for (int i = firstSeed; i < firstSeed + seeds; ++i) {
            World w(db); w.sides.resize(2); w.sides[0].name = "Defender"; w.sides[1].name = "Attacker";
            w.sides[0].ai = w.sides[1].ai = true; w.sides[0].searchDir = Vec2(1, 0); w.sides[1].searchDir = Vec2(-1, 0);
            w.seed = 11000 + i; w.timeLimit_s = hours * 3600; Rng jit(w.seed * 7919 + 13); int n = 0;
            auto place = [&](const std::vector<Unit>& us, int side) { for (auto& u : us) { std::string cs = (side == 0 ? "d" : "a") + std::to_string(++n);
                double x = u.x + (u.x == 0 && u.y == 0 ? 0 : jit.normal() * 4), y = u.y + (u.x == 0 && u.y == 0 ? 0 : jit.normal() * 4);
                if (w.addShip(side, u.cls, cs, cs, Vec2(x, y), side == 0 ? 90 : 270, 0.5, err) < 0) { std::printf("setup: %s\n", err.c_str()); std::exit(2); } } };
            if (i % 2) { place(A, 1); place(D, 0); } else { place(D, 0); place(A, 1); }
            // card 1 (Jared 2026-12-18): an experienced base commander asks HQ for the picket ships the screen needs; the AI
            // chain grants it before the attack (MIDWAY_HQ=deny to refuse). They start on the outer posts.
            if (const char* cd = std::getenv("MIDWAY_CMD_D")) {
                AIController hq(0); std::string g = cd; size_t c = g.find_first_of(",/"); if (c != std::string::npos) g = g.substr(0, c);
                double gv; char* end; double x = std::strtod(g.c_str(), &end); hq.cmdSkill = *end == 0 ? x : db.tuning.gradeSkill(g, gv) ? gv : 0.5;
                for (auto& s : w.ships) if (s.cls->key == "outpost") hq.holdObjective = s.id;
                auto req = hq.requests(w);
                bool deny = std::getenv("MIDWAY_HQ") && std::string(std::getenv("MIDWAY_HQ")) == "deny";
                if (i == firstSeed && !req.empty()) std::printf("  base commander requests %zu picket ships from HQ: %s\n", req.size(), deny ? "refused" : "granted");
                if (!deny) { int k = 0; for (auto& cls : req) { const double offs[] = {0, 35, -35, 70, -70}; double off = offs[std::min(4, k / 2)]; Vec2 post = headingVec(normDeg(bearingDeg({0, 0}, w.sides[0].searchDir) + off)) * db.tuning.picket_km;
                    std::string cs = "d" + std::to_string(++n); if (w.addShip(0, cls, cs, cs, post + Vec2(0, (k % 2) * 6), 90, 0.5, err) < 0) { std::printf("setup: %s\n", err.c_str()); std::exit(2); } ++k; } }
            }
            // card 7 (Jared 2026-12-18): defender supply convoys, as often as the base's distance from home allows.
            // MIDWAY_CONVOY = near (every 2 days) | isolated (every 5 days) | none (default). Each: an ammunition ship
            // with 16 replacement fighters and two destroyers, arriving 300 km west of the Outpost.
            if (const char* cv = std::getenv("MIDWAY_CONVOY")) if (siege && std::string(cv) != "none") {
                double every = std::string(cv) == "isolated" ? 5 : 2; int outpostId = -1; for (auto& s : w.ships) if (s.cls->key == "outpost") outpostId = s.id;
                for (double day = every; day < hours / 24; day += every) {
                    auto add = [&](const char* cls, double dy, int fighters) { Reinforcement r{day * 86400, 0, cls, "", "", Vec2(-300, dy), 90, 0.5};
                        r.callsign = "c" + std::to_string(++n); r.name = r.callsign; r.convoyTo = outpostId; if (fighters) { r.cargoCraft = "multirole"; r.cargoFighters = fighters; } w.reinforcements.push_back(r); };
                    add("ammo_ship", 0, 16); add("destroyer", 4, 0); add("destroyer", -4, 0);
                }
            }
            // crews (2026-12-19): MIDWAY_CREW_D / MIDWAY_CREW_A = grade or skill for every ship of that side (default 0.5)
            for (int sd = 0; sd < 2; ++sd) if (const char* cv = std::getenv(sd ? "MIDWAY_CREW_A" : "MIDWAY_CREW_D")) {
                double gv; char* end; double x = std::strtod(cv, &end); double sk = *end == 0 ? x : db.tuning.gradeSkill(cv, gv) ? gv : 0.5;
                for (auto& s : w.ships) if (s.side == sd) s.skill = sk; }
            // space terrain (Jared 2026-12-21): MIDWAY_TERRAIN = comma list of
            //   asteroid[:radius_km]  the Outpost buried in an asteroid field (default 60 km), with cleared lanes on the
            //                         bearings in MIDWAY_LANES (default "270,90"; "none" = no lanes)
            //   nebula[:radius_km]    the Outpost inside a nebula (default 120 km)
            //   radiation[:x:y:r]     a radiation anomaly between the fleets (default 220,0 radius 40 km)
            //   glare[:bearing]       star glare toward that bearing (default 90: the attacker comes out of the star)
            if (const char* tv = std::getenv("MIDWAY_TERRAIN"); tv && *tv && std::string(tv) != "none") {
                const Ship* stn = nullptr; for (auto& s : w.ships) if (s.cls->key == "outpost") stn = &s;
                Vec2 at = stn ? stn->pos : Vec2(0, 0); int stnId = stn ? stn->id : -1;
                std::stringstream ts(tv); std::string tok;
                while (std::getline(ts, tok, ',')) {
                    std::vector<std::string> p; { std::stringstream ps(tok); std::string x; while (std::getline(ps, x, ':')) p.push_back(x); }
                    if (p.empty()) continue;
                    auto num = [&](size_t i, double d) { return p.size() > i ? std::atof(p[i].c_str()) : d; };
                    Zone z;
                    if (p[0] == "asteroid") { z.kind = ZoneKind::Asteroid; z.c = at; z.r_km = num(1, 60); w.terrain.add(z);
                        std::string ln = std::getenv("MIDWAY_LANES") ? std::getenv("MIDWAY_LANES") : "270,90";
                        if (ln != "none" && stnId >= 0) { for (char& ch : ln) if (ch == ';' || ch == '/') ch = ',';   // ',' ';' or '/' between bearings (farm sweeps use commas for lists)
                            std::stringstream ls(ln); std::string b; while (std::getline(ls, b, ',')) if (!b.empty()) w.addLane(stnId, std::atof(b.c_str())); } }
                    else if (p[0] == "nebula") { z.kind = ZoneKind::Nebula; z.c = at; z.r_km = num(1, 120); w.terrain.add(z); }
                    else if (p[0] == "radiation") { z.kind = ZoneKind::Radiation; z.c = Vec2(num(1, 220), num(2, 0)); z.r_km = num(3, 40); w.terrain.add(z); }
                    else if (p[0] == "glare") { w.terrain.glare.on = true; w.terrain.glare.bearing = num(1, 90); }
                    else { std::printf("MIDWAY_TERRAIN: unknown '%s'\n", tok.c_str()); std::exit(2); }
                }
            }
            w.start(); AIController ai0(0), ai1(1); ai0.setLevel(2); ai1.setLevel(2);
            if (!std::getenv("MIDWAY_NOOBJ")) for (auto& s : w.ships) if (s.cls->key == "outpost") { ai0.holdObjective = s.id; ai1.takeObjective = s.id; }
            ai1.plan = plan; ai0.homeGuard = std::getenv("MIDWAY_HOMEGUARD") != nullptr;
            // commanders (history lessons): MIDWAY_CMD_D / MIDWAY_CMD_A = "<grade or skill>[,<temperament>[,<name>]]" ('/' works as ',')
            // e.g. veteran,cautious or veteran,cautious,Commodore Vey (the name is a label for reports and replays)
            auto setCmd = [&](AIController& ai, const char* env, SideState& sd) { const char* v = std::getenv(env); if (!v) return; std::string s(v), g = s, t, nm; size_t c = s.find_first_of(",/");   // '/' too, so farm sweeps (comma lists) can vary it
                if (c != std::string::npos) { g = s.substr(0, c); t = s.substr(c + 1); size_t c2 = t.find_first_of(",/"); if (c2 != std::string::npos) { nm = t.substr(c2 + 1); t = t.substr(0, c2); } }
                double gv; char* end; double x = std::strtod(g.c_str(), &end); ai.cmdSkill = *end == 0 ? x : db.tuning.gradeSkill(g, gv) ? gv : 0.5; ai.temper = AIController::temperFromName(t);
                sd.cmdTemper = t; sd.cmdName = nm; };
            setCmd(ai0, "MIDWAY_CMD_D", w.sides[0]); setCmd(ai1, "MIDWAY_CMD_A", w.sides[1]); w.sides[0].cmdSkill = ai0.cmdSkill; w.sides[1].cmdSkill = ai1.cmdSkill;
            if (plan == 3 || plan == 6) for (auto& s : w.ships) if (s.side == 1 && (s.cls->key == "light_carrier" || (s.pos.x > 440 && s.pos.x < 495 && s.pos.y < 0))) ai1.decoy.insert(s.id);
            std::string fleet[2]; int craft0[2] = {0, 0}, pts0[2] = {0, 0};
            for (auto& s : w.ships) if (s.side == 0 || s.side == 1) pts0[s.side] += s.cls->cost;   // the engagement at the start (Jared 2026-12-19: show it in the farm status)
            { std::map<std::string, int> by[2]; for (auto& s : w.ships) if (s.side == 0 || s.side == 1) { by[s.side][s.cls->abbrev]++; for (auto& [k, n] : s.hangar) craft0[s.side] += n; }
              for (int sd = 0; sd < 2; ++sd) for (auto& [k, n] : by[sd]) fleet[sd] += (fleet[sd].empty() ? "" : " ") + k + ":" + std::to_string(n); }
            double found[2] = {-1, -1};   // when each side first had an enemy carrier on its plot
            bool tr = std::getenv("ARENA_TRACE") && i == firstSeed;
            // battle replay (Jared 2026-12-19: something to watch): ARENA_REPLAY=<file.json> records the first seed's
            // ships and squadrons every 3 minutes, plus the notable reports and staff lines of both sides
            const char* replayPath = i == firstSeed ? std::getenv("ARENA_REPLAY") : nullptr;
            std::ostringstream rf, rl; bool rfFirst = true, rlFirst = true;
            static LineBank rlines; static bool rlinesOk = false; if (replayPath && !rlinesOk) { std::string e2; rlinesOk = rlines.load(std::string(argv[1]) + "/lines.cfg", e2); }
            Reporter rep0(w, 0), rep1(w, 1); if (rlinesOk) rep0.lines = rep1.lines = &rlines;
            auto jstr = [](const std::string& s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if (c == '\n') { o += "\\n"; continue; } if ((unsigned char)c >= 32) o += c; } return o + "\""; };
            const char* endWhy = "time"; double outSince = -1;
            while (!w.result().over) { ai0.update(w); ai1.update(w); w.step(); auto evs = w.drainEvents();
                if (replayPath) {
                    if (int(w.time()) % 180 == 0) {
                        rf << (rfFirst ? "" : ",\n") << "[" << int(w.time()) << ",["; rfFirst = false; bool f = true;
                        for (auto& s : w.ships) if (s.alive() && (s.side == 0 || s.side == 1)) { char b2[96]; std::snprintf(b2, sizeof b2, "%s[%d,%.1f,%.1f,%d,%d,%d]", f ? "" : ",", s.id, s.pos.x, s.pos.y, int(100 * s.hull / std::max(1.0, s.cls->hull)), s.cls->shield > 0 ? int(100 * s.shield / s.cls->shield) : -1, s.cloaked ? 1 : 0); rf << b2; f = false; }
                        rf << "],["; f = true;
                        for (auto& q : w.squads) if (q.alive()) { char b2[128]; std::snprintf(b2, sizeof b2, "%s[%d,%.1f,%.1f,%d,%d,\"%s\"]", f ? "" : ",", q.side, q.pos.x, q.pos.y, q.count, int(q.mission), q.cls ? q.cls->key.c_str() : ""); rf << b2; f = false; }
                        rf << "]]";
                    }
                    for (auto& e : evs) if (e.side == 0 || e.side == 1) if (e.prio >= 2 || e.kind == Ev::Note) {
                        std::string line = (e.side ? rep1 : rep0).format(e); if (line.empty()) continue;
                        if (auto c = line.find("] "); c != std::string::npos && c < 12) line = line.substr(c + 2);
                        rl << (rlFirst ? "" : ",\n") << "[" << int(e.t) << "," << e.side << "," << e.prio << "," << (e.kind == Ev::Note ? 1 : e.kind == Ev::ShipLost ? 2 : 0) << "," << jstr(line) << "]"; rlFirst = false;
                    }
                }
                if (siege && int(w.time()) % 600 == 0) {   // operation end conditions (Jared: past 10 days the attack has failed)
                    const Ship* st = nullptr; for (auto& s : w.ships) if (s.cls->key == "outpost") st = &s;
                    auto dead = [&](Comp c) { return st->comp[size_t(c)] == CompState::Destroyed; };
                    if (st && st->alive() && st->captured()) { endWhy = "captured"; break; }   // card 8: marines hold every section
                    // test switch MIDWAY_OUT_HOLD_H: the Outpost counts as out of commission only once all four parts have stayed wrecked this long
                    static const double holdH = std::getenv("MIDWAY_OUT_HOLD_H") ? std::atof(std::getenv("MIDWAY_OUT_HOLD_H")) : 0;
                    bool allDead = st && st->alive() && dead(Comp::Guns) && dead(Comp::Bays) && dead(Comp::ShieldGen) && dead(Comp::Stores);
                    if (!allDead) outSince = -1; else if (outSince < 0) outSince = w.time();
                    if (!st || !st->alive() || (allDead && w.time() - outSince >= holdH * 3600)) { endWhy = "outpost"; break; }
                    bool punch = false; for (auto& s : w.ships) if (s.side == 1 && s.alive() && (s.cls->carrier || s.cls->abbrev == "BB")) punch = true;
                    if (!punch) { endWhy = "spent"; break; }
                }
                if (tr && int(w.time()) % 1800 == 0) { std::printf("  t=%4.1fh", w.time() / 3600); for (auto& s : w.ships) if (s.alive() && s.cls->bays > 0 && s.cls->flank_kmh > 0) {
                        double bd = -1; for (auto& [cid, c] : w.sides[s.side].contacts) if (!c.gone && c.kind == ObjKind::Ship && w.time() - c.lastSeen < 1800) if (auto t = w.ship(cid)) if (t->cls->bays > 0 && t->alive()) { double d = dist(c.estPos, s.pos); if (bd < 0 || d < bd) bd = d; }
                        int bmb = s.hangar.count("bomber") ? s.hangar.at("bomber") : 0; std::printf(" %s%s(%.0f,%.0f) b%d t%d near%.0f;", s.side ? "A" : "D", s.cls->abbrev.c_str(), s.pos.x, s.pos.y, bmb, s.airTorps, bd); }
                    for (auto& s : w.ships) if (s.cls->key == "outpost") std::printf(" STN radar %d", int(s.comp[size_t(Comp::Sensors)]));
                    for (auto& s : w.ships) if (s.alive() && s.cls->arm_count > 0) std::printf(" SA(%.0f,%.0f)%s arms%d bat%.0f", s.pos.x, s.pos.y, s.cloaked ? "c" : "", s.armsLeft, s.battery_s / 60);
                    std::printf(" overext %d\n", int(ai1.overext_)); }
                if (tr) { static std::map<int, Vec2> armSeen; std::set<int> now;
                    for (auto& t : w.torps) if (t.alive && t.cls->seeks_radar) { now.insert(t.id); armSeen[t.id] = t.pos; }
                    for (auto it = armSeen.begin(); it != armSeen.end();) { if (!now.count(it->first)) { std::printf("    t=%5.0f ARM %d ended at (%.1f,%.1f)\n", w.time(), it->first, it->second.x, it->second.y); it = armSeen.erase(it); } else ++it; } }
                if (tr) for (auto& e : evs) {
                    if (e.kind == Ev::TorpsLaunched && e.text == "anti-radiation missiles") { auto t = w.ship(e.subject); std::printf("    t=%5.0f ARM x%d at %s\n", w.time(), e.count, t ? t->cls->key.c_str() : "?"); }
                    if (e.kind == Ev::Component && e.count == int(Comp::Sensors)) { auto t = w.ship(e.actor); std::printf("    t=%5.0f radar %s on %s %s\n", w.time(), e.value > 0 ? "WRECKED" : "damaged", t && t->side == 0 ? "DEF" : "ATT", t ? t->cls->key.c_str() : "?"); }
                    if (e.kind == Ev::StrikeReleased) { auto q = w.squad(e.actor); auto t = w.ship(e.subject); std::printf("    t=%5.0f %s strike %s released %d on %s\n", w.time(), q && q->side == 0 ? "DEF" : "ATT", q ? q->cls->key.c_str() : "?", e.count, t ? t->cls->key.c_str() : "?"); }
                    if (e.kind == Ev::TorpHit && e.prio == 3) { auto t = w.ship(e.actor); std::printf("    t=%5.0f torp hits on %s %s x%d hull %.0f%%\n", w.time(), t && t->side == 0 ? "DEF" : "ATT", t ? t->cls->key.c_str() : "?", e.count, t ? 100 * t->hull / t->cls->hull : 0); }
                    if (e.kind == Ev::SquadronDestroyed) { auto q = w.squad(e.actor); std::printf("    t=%5.0f %s squad %s %s gone (%s) at (%.0f,%.0f) launched %d\n", w.time(), e.side == 0 ? "DEF" : "ATT", q ? q->cls->key.c_str() : "?", q ? missionName(q->mission) : "?", e.text.c_str(), q ? q->pos.x : 0, q ? q->pos.y : 0, q ? q->launched : 0); }
                    if (e.kind == Ev::Component) if (auto t = w.ship(e.actor)) if (t->cls->station) std::printf("    t=%5.0f OUTPOST %s %s\n", w.time(), compName(Comp(e.count)), e.value > 0 ? "WRECKED" : "damaged");
                    if (e.kind == Ev::Repaired) if (auto t = w.ship(e.actor)) if (t->cls->station) std::printf("    t=%5.0f outpost repaired %s\n", w.time(), compName(Comp(e.count)));
                    if (e.kind == Ev::ShipLost) { auto t = w.ship(e.actor); std::printf("    t=%5.0f LOST %s %s\n", w.time(), t && t->side == 0 ? "DEF" : "ATT", t ? t->cls->key.c_str() : "?"); }
                }
                if (int(w.time()) % 30 == 0) for (int sd = 0; sd < 2; ++sd) if (found[sd] < 0)
                    for (auto& s : w.ships) if (s.side != sd && s.alive() && s.cls->bays > 0 && s.cls->flank_kmh > 0) { auto c = w.contact(sd, s.id); if (c && c->best >= ContactLevel::Contact) { found[sd] = w.time(); break; } } }
            int win = w.result().winner;
            if (siege) { bool cap = std::string(endWhy) == "captured"; g.captured += cap; win = std::string(endWhy) == "outpost" || cap ? 1 : 0; (std::string(endWhy) == "outpost" || cap ? endedAtt : std::string(endWhy) == "spent" ? endedSpent : endedTime)++; endDaySum += w.time() / 86400; }
            const Ship* stn = nullptr; for (auto& s : w.ships) if (s.cls->key == "outpost") stn = &s;
            bool out = stn && (!stn->alive() || (stn->comp[size_t(Comp::Bays)] == CompState::Destroyed && stn->comp[size_t(Comp::Guns)] == CompState::Destroyed && stn->comp[size_t(Comp::ShieldGen)] == CompState::Destroyed));
            (win == 1 ? g.attWin : win == 0 ? g.defWin : g.draw)++; g.outpostOut += out;
            for (auto& s : w.ships) if (s.status == Status::Sunk) (s.side == 0 ? g.lostD : g.lostA)[s.cls->abbrev]++;
            if (stn) { g.stnHull += stn->hull / stn->cls->hull; g.stnShield += stn->shield / stn->cls->shield;
                g.bays += stn->comp[size_t(Comp::Bays)] == CompState::Destroyed; g.guns += stn->comp[size_t(Comp::Guns)] == CompState::Destroyed; g.sgen += stn->comp[size_t(Comp::ShieldGen)] == CompState::Destroyed; g.stores += stn->comp[size_t(Comp::Stores)] == CompState::Destroyed; }
            if (found[0] >= 0) { g.firstD += found[0]; g.firstDn++; } if (found[1] >= 0) { g.firstA += found[1]; g.firstAn++; }
            if (found[0] >= 0 && (found[1] < 0 || found[0] < found[1])) g.dFirst++; else if (found[1] >= 0) g.aFirst++;
            for (auto& q : w.squads) { (q.side == 0 ? g.airD : g.airA) += q.launched; (q.side == 0 ? g.airLD : g.airLA) += q.launched - q.count; }
            g.ptsD += 1 - w.sidePoints(0, true) / std::max(1.0, double(w.sides[0].startPoints)); g.ptsA += 1 - w.sidePoints(1, true) / std::max(1.0, double(w.sides[1].startPoints));
            auto cs = [&](Comp c) { return !stn ? '?' : stn->comp[size_t(c)] == CompState::Destroyed ? 'X' : stn->comp[size_t(c)] == CompState::Damaged ? 'd' : 'o'; };
            std::printf("  run %2d: parts G%c B%c S%c silo%c yard%c stock %4.0f  ", i, cs(Comp::Guns), cs(Comp::Bays), cs(Comp::ShieldGen), cs(Comp::Stores), cs(Comp::Yard), stn ? stn->supplyLeft : 0);
            { int sent = 0, arrived = 0, sunk = 0; for (auto& s : w.ships) if (s.convoyTo >= 0 && s.cls->supply > 0) { ++sent; arrived += s.delivered && s.status != Status::Sunk && (s.supplyLeft < s.cls->supply || s.cargoFighters < 16 || s.status == Status::Jumped); sunk += s.status == Status::Sunk; }
              if (sent) std::printf("convoys %d/%d in, %d sunk  ", arrived, sent, sunk); }
            if (stn && stn->boarderSide >= 0) { int held = 0; double gar = 0, brd = 0; for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) { held += stn->heldBy[size_t(c)] != stn->side; gar += stn->garrison[size_t(c)]; brd += stn->boarders[size_t(c)]; }
              std::printf("boarded: %d/5 sections held, garrison %.0f, marines %.0f  ", held, gar, brd); }
            else if (stn) { double gar = 0; for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) gar += stn->garrison[size_t(c)]; std::printf("garrison %.0f  ", gar); }
            std::printf("%-9s  t=%4.1fh  def lost %3.0f%%  att lost %3.0f%%  outpost hull %3.0f%%%s  carriers found first by %s (D %4.1fh, A %4.1fh)\n", win == 1 ? "attacker" : win == 0 ? "defender" : "draw",
                w.time() / 3600, 100 * (1 - w.sidePoints(0, true) / std::max(1.0, double(w.sides[0].startPoints))), 100 * (1 - w.sidePoints(1, true) / std::max(1.0, double(w.sides[1].startPoints))),
                stn ? 100 * stn->hull / stn->cls->hull : 0, out ? " OUT" : "", found[0] >= 0 && (found[1] < 0 || found[0] < found[1]) ? "defender" : found[1] >= 0 ? "attacker" : "nobody", found[0] / 3600, found[1] / 3600);
            std::fflush(stdout);
            {   // one table row per run
                int sent = 0, arrived = 0, sunkC = 0; for (auto& s : w.ships) if (s.convoyTo >= 0 && s.cls->supply > 0) { ++sent; arrived += s.delivered && s.status != Status::Sunk && (s.supplyLeft < s.cls->supply || s.cargoFighters < 16 || s.status == Status::Jumped); sunkC += s.status == Status::Sunk; }
                double gar = 0; if (stn) for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) gar += stn->garrison[size_t(c)];
                std::map<std::string, int> sd, sa; int airD = 0, airLD = 0, airA = 0, airLA = 0;
                for (auto& s : w.ships) if (s.status == Status::Sunk) (s.side == 0 ? sd : sa)[s.cls->abbrev]++;
                for (auto& q : w.squads) { (q.side == 0 ? airD : airA) += q.launched; (q.side == 0 ? airLD : airLA) += q.launched - q.count; }
                auto lstS = [](const std::map<std::string, int>& m) { std::string r; for (auto& [k, v] : m) { if (!r.empty()) r += ";"; r += k + ":" + std::to_string(v); } return r; };
                char b[1024]; std::snprintf(b, sizeof b, "%s,%d,%d,%.0f,%s,%s,%s,%s,%s,%s,%s,%s,%.2f,%.1f,%.1f,%c,%c,%c,%c,%c,%.1f,%.0f,%d,%d,%d,%.2f,%.2f,%d,%d,%d,%d,%s,%s",
                    mode.c_str(), i, plan, hours / 24, envCsv("MIDWAY_CMD_D", "").c_str(), envCsv("MIDWAY_CMD_A", "").c_str(), envCsv("MIDWAY_CREW_D", "").c_str(), envCsv("MIDWAY_CREW_A", "").c_str(),
                    envCsv("MIDWAY_EW", "0").c_str(), envCsv("MIDWAY_CONVOY", "none").c_str(), win == 1 ? "attacker" : win == 0 ? "defender" : "draw", endWhy, w.time() / 3600,
                    100 * (1 - w.sidePoints(0, true) / std::max(1.0, double(w.sides[0].startPoints))), 100 * (1 - w.sidePoints(1, true) / std::max(1.0, double(w.sides[1].startPoints))),
                    cs(Comp::Guns), cs(Comp::Bays), cs(Comp::ShieldGen), cs(Comp::Stores), cs(Comp::Yard), stn ? 100 * stn->hull / stn->cls->hull : 0, gar, sent, arrived, sunkC,
                    found[0] / 3600, found[1] / 3600, airD, airLD, airA, airLA, lstS(sd).c_str(), lstS(sa).c_str());
                if (replayPath) if (FILE* rfp = std::fopen(replayPath, "w")) {
                    std::fprintf(rfp, "{\"seed\":%d,\"winner\":%s,\"end\":%s,\"hours\":%.2f,\"cmd\":[%.2f,%.2f],\n\"ships\":{", i, jstr(win == 1 ? "attacker" : win == 0 ? "defender" : "draw").c_str(), jstr(endWhy).c_str(), w.time() / 3600, w.sides[0].cmdSkill, w.sides[1].cmdSkill);
                    bool f = true; for (auto& s : w.ships) if (s.side == 0 || s.side == 1) { std::fprintf(rfp, "%s\"%d\":[%d,%s,%s,%s,%d]", f ? "" : ",", s.id, s.side, jstr(s.cls->abbrev).c_str(), jstr(s.cls->name).c_str(), jstr(s.callsign).c_str(), s.cls->station ? 1 : 0); f = false; }
                    std::fprintf(rfp, "},\n\"frames\":[%s],\n\"log\":[%s]}\n", rf.str().c_str(), rl.str().c_str()); std::fclose(rfp); }
                std::string coastCol = "-,0,0,0";   // coast guns: each battery's state, shells fired, hits, degrees the station turned
                if (stn && !stn->coast.empty()) { coastCol.clear(); for (auto& bt : stn->coast) coastCol += bt.state == CompState::Destroyed ? 'X' : bt.state == CompState::Damaged ? 'd' : 'o';
                    coastCol += "," + std::to_string(stn->coastShots) + "," + std::to_string(stn->coastHits) + "," + std::to_string(int(stn->turnedDeg)); }
                csvRow("mode,seed,plan,days,cmd_d,cmd_a,crew_d,crew_a,ew,convoy,winner,end,hours,def_lost_pct,att_lost_pct,guns,bays,shieldgen,silos,yard,outpost_hull_pct,garrison,convoys_sent,convoys_in,convoys_sunk,found_by_d_h,found_by_a_h,air_sorties_d,air_lost_d,air_sorties_a,air_lost_a,sunk_d,sunk_a,hunch_ok_d,hunch_bad_d,hunch_ok_a,hunch_bad_a,rep_wrong_d,rep_fixed_d,rep_wrong_a,rep_fixed_a,ships_d,ships_a,craft_d,craft_a,pts_d,pts_a,waves_d,waves_a,pushes_a,coast,coast_shots,coast_hits,turned_deg,tune", std::string(b) + "," + std::to_string(ai0.hunchesRight) + "," + std::to_string(ai0.hunchesWrong) + "," + std::to_string(ai1.hunchesRight) + "," + std::to_string(ai1.hunchesWrong) + "," + std::to_string(w.sides[0].reportsWrong) + "," + std::to_string(w.sides[0].reportsFixed) + "," + std::to_string(w.sides[1].reportsWrong) + "," + std::to_string(w.sides[1].reportsFixed) + "," + fleet[0] + "," + fleet[1] + "," + std::to_string(craft0[0]) + "," + std::to_string(craft0[1]) + "," + std::to_string(pts0[0]) + "," + std::to_string(pts0[1]) + "," + std::to_string(ai0.waves) + "," + std::to_string(ai1.waves) + "," + std::to_string(ai1.pushes) + "," + coastCol + "," + envCsv("SF_TUNE", ""));
            }
        }
        auto lst = [](const std::map<std::string, int>& m, int n) { std::string r; for (auto& [k, v] : m) { char b[64]; std::snprintf(b, sizeof b, "%s %.1f  ", k.c_str(), double(v) / n); r += b; } return r.empty() ? std::string("none") : r; };
        static const char* planNames[] = {"none (naive)", "carrier knockout", "Shade ambush first", "decoy and hammer", "suppress the station, then storm", "starve it (not built)", "draw them out, then hit the Outpost", "gun-line assault"};
        std::printf("\nAttacker plan %d: %s\n", plan, planNames[std::clamp(plan, 0, 7)]);
        if (siege) std::printf("\nOutpost siege at Midway scale: %d runs of up to %.0f days. Attacker wins only by putting the Outpost out of commission\n(guns, bays, shield generator and silos all wrecked); otherwise the defence wins. Ended by: Outpost out %d, attacker spent %d, 10-day limit %d; mean length %.1f days.\n", seeds, hours / 24, endedAtt, endedSpent, endedTime, endDaySum / seeds);
        else std::printf("\nMidway day one: %d runs of up to %.0f h. Winner on points lost (time limit) or last side standing.\n", seeds, hours);
        std::printf("  attacker wins %d (by capture %d), defender wins %d, draws %d; Outpost out of commission (bays+guns+shield gen) in %d\n", g.attWin, g.captured, g.defWin, g.draw, g.outpostOut);
        std::printf("  points lost: defender %.0f%%, attacker %.0f%%\n", 100 * g.ptsD / seeds, 100 * g.ptsA / seeds);
        std::printf("  ships sunk per run, defender: %s\n  ships sunk per run, attacker: %s\n", lst(g.lostD, seeds).c_str(), lst(g.lostA, seeds).c_str());
        std::printf("  Outpost at the end: hull %.0f%%, shield %.0f%%; wrecked in how many runs: bays %d, guns %d, shield gen %d, silos %d (of %d)\n", 100 * g.stnHull / seeds, 100 * g.stnShield / seeds, g.bays, g.guns, g.sgen, g.stores, seeds);
        std::printf("  enemy carriers found first by: defender %d, attacker %d (mean time D %.1fh, A %.1fh)\n", g.dFirst, g.aFirst, g.firstDn ? g.firstD / g.firstDn / 3600 : -1, g.firstAn ? g.firstA / g.firstAn / 3600 : -1);
        std::printf("  aircraft sorties / lost per run: defender %.0f / %.0f, attacker %.0f / %.0f\n", g.airD / seeds, g.airLD / seeds, g.airA / seeds, g.airLA / seeds);
    } else if (mode == "ladder") {
        // Jared 2026-12-19: does experience pay at every size, from small craft to carrier groups? Mirror fights, one
        // grade against another, so the only difference is skill. Small craft fight from the carriers in the air groups.
        int seeds = argc > 3 ? std::atoi(argv[3]) : 30;
        std::vector<Unit> corv = {{"corvette_torpedo", 0, 0}, {"corvette_torpedo", 0, 4}, {"gunboat", 3, 2}};
        std::vector<Unit> frig = {{"frigate", 0, 0}, {"frigate", 0, 5}, {"frigate", 0, -5}};
        std::vector<Unit> dd = {{"destroyer", 0, 0}, {"destroyer", 0, 5}, {"destroyer", 0, -5}, {"frigate", 5, 0}};
        std::vector<Unit> ca = {{"heavy_cruiser", 0, 0}, {"heavy_cruiser", 0, 6}, {"destroyer", 5, 3}};
        std::vector<Unit> bb = {{"battleship", 0, 0}, {"aa_cruiser", 3, 3}, {"destroyer", 6, -4}, {"destroyer", 6, 4}};
        std::vector<Unit> bb2 = {{"battleship", 0, 0}, {"aa_cruiser", 3, 3}, {"aa_cruiser", 3, -3}, {"destroyer", 6, -4}, {"destroyer", 6, 4}};
        std::vector<Unit> cvl = {{"light_carrier", 0, 0}, {"destroyer", 5, -4}, {"destroyer", 5, 4}};
        std::vector<Unit> cv = {{"carrier", 0, 0}, {"aa_cruiser", 3, 3}, {"destroyer", 5, -4}, {"destroyer", 5, 4}};
        std::vector<Unit> sh = {{"shade_killer", 0, 0}, {"shade_hunter", 0, 20}};
        std::vector<Matchup> lad = {
            {"Light craft (2 torpedo corvettes, gunboat)", corv, corv, 60, true}, {"Frigates (3 FF)", frig, frig, 70, true},
            {"Destroyers (3 DD, FF)", dd, dd, 90, true}, {"Cruisers (2 CA, DD)", ca, ca, 110, true},
            {"Shades (killer, hunter)", sh, sh, 90, true}, {"Battle line (BB, AA, 2 DD)", bb, bb, 130, true},
            {"Light carriers (CVL, 2 DD): scouts, fighters, bombers", cvl, cvl, 260, true},
            {"Carriers (CV, AA, 2 DD)", cv, cv, 300, true}, {"Carrier group vs battle group (CV side skilled)", cv, bb, 260, false},
            {"Battle group vs carrier group (BB side skilled)", bb, cv, 260, false},
            {"Carrier group vs BB, 2 AA, 2 DD (CV side skilled)", cv, bb2, 260, false}};
        double sk[3]; db.tuning.gradeSkill("veteran", sk[0]); db.tuning.gradeSkill("regular", sk[1]); db.tuning.gradeSkill("green", sk[2]);
        std::printf("skill_hit %.2f skill_guard %.2f skill_crit %.2f. Win rate of the first-named grade (draws count half); %d battles each, sides swapped half the time.\n",
            db.tuning.skill_hit, db.tuning.skill_guard, db.tuning.skill_crit, seeds);
        std::printf("%-56s %16s %16s %16s\n", "", "veteran v green", "veteran v regular", "regular v regular");
        for (auto& m : lad) { std::printf("%-56s", m.name);
            double pr[3][2] = {{sk[0], sk[2]}, {sk[0], sk[1]}, {sk[1], sk[1]}};
            for (auto& p : pr) { Tally t; for (int i = 0; i < seeds; ++i) { Result r = play(db, m, 9000 + i, p[0], p[1], 2, 2, i % 2); t.add(r);
                    char b[512]; std::snprintf(b, sizeof b, "\"%s\",%d,%.2f,%.2f,%s,%.1f,%.1f", m.name, i, p[0], p[1], r.winner == 0 ? "A" : r.winner == 1 ? "B" : "draw", 100 * r.lostA, 100 * r.lostB);
                    csvRow("matchup,seed,skill_a,skill_b,winner,lost_a_pct,lost_b_pct", b); }
                std::printf(" %8.0f%% (d%2d)", 100 * t.winA(), t.draw); }
            std::printf("\n"); std::fflush(stdout); }
    } else if (mode == "fleet") {
        // Fleet-scale battles (Jared 2026-12-21: "full fleet battles, up to 10 carriers a side", open space first).
        // Two equal task forces built from N carrier groups meet in open space. Fleet A and fleet B are identical;
        // only crews and commanders differ (FLEET_CREW_A/B, FLEET_CMD_A/B = grade or skill, commander "grade[,temperament]").
        // Fleet A starts west on even seeds and east on odd seeds. FLEET_GAP = km between the carrier lines (default 500).
        // Per side: N x (CV, AA, 2 DD) carrier groups; ceil(N/2) x (BB, CA, 2 DD) battle groups 60 km ahead;
        // ceil(N/2) x (DD, FF) screens 140 km ahead; ceil(N/5) x (Shade killer, Shade hunter) 220 km ahead.
        const int N = std::clamp(argc > 3 ? std::atoi(argv[3]) : 10, 1, 40);
        const int seeds = argc > 4 ? std::atoi(argv[4]) : 8; const double hours = argc > 5 ? std::atof(argv[5]) : 24;
        const double gap = std::getenv("FLEET_GAP") ? std::atof(std::getenv("FLEET_GAP")) : 500;
        std::vector<Unit> F;   // x = km ahead of the carrier line, y = km across the front
        auto across = [](int k, int n, double spacing) { return (k - (n - 1) / 2.0) * spacing; };
        // FLEET_TG = n (2026-12-21, WWII lesson: separate task groups, not one box): the carriers form n task groups spread
        // FLEET_TG_GAP km apart (default 90) across the front, each with its share of the battle groups; default 1 = one line
        const int nb = (N + 1) / 2;
        const int ntg = std::clamp(std::getenv("FLEET_TG") ? std::atoi(std::getenv("FLEET_TG")) : 3, 1, N);
        if (ntg <= 1) {
            for (int k = 0; k < N; ++k) { double y = across(k, N, 30);
                F.push_back({"carrier", 0, y}); F.push_back({"aa_cruiser", 3, y + 3}); F.push_back({"destroyer", 5, y - 4}); F.push_back({"destroyer", 5, y + 4}); }
            for (int k = 0; k < nb; ++k) { double y = across(k, nb, 40);
                F.push_back({"battleship", 60, y}); F.push_back({"heavy_cruiser", 62, y + 6}); F.push_back({"destroyer", 66, y - 4}); F.push_back({"destroyer", 66, y + 10}); }
        } else {
            const double tgGap = std::getenv("FLEET_TG_GAP") ? std::atof(std::getenv("FLEET_TG_GAP")) : 90;
            const int per = (N + ntg - 1) / ntg; const double width = 20 * (per - 1) + tgGap;
            for (int k = 0; k < N; ++k) { int g = k * ntg / N, first = (g * N + ntg - 1) / ntg, last = ((g + 1) * N + ntg - 1) / ntg; double y = across(g, ntg, width) + across(k - first, last - first, 20);
                F.push_back({"carrier", 0, y}); F.push_back({"aa_cruiser", 3, y + 3}); F.push_back({"destroyer", 5, y - 4}); F.push_back({"destroyer", 5, y + 4}); }
            for (int k = 0; k < nb; ++k) { int g = k * ntg / nb, first = (g * nb + ntg - 1) / ntg, last = ((g + 1) * nb + ntg - 1) / ntg; double y = across(g, ntg, width) + across(k - first, std::max(1, last - first), 25);
                F.push_back({"battleship", 40, y}); F.push_back({"heavy_cruiser", 42, y + 6}); F.push_back({"destroyer", 46, y - 4}); F.push_back({"destroyer", 46, y + 10}); }
        }
        for (int k = 0; k < nb; ++k) { double y = across(k, nb, 60); F.push_back({"destroyer", 140, y}); F.push_back({"frigate", 140, y + 6}); }
        for (int k = 0; k < (N + 4) / 5; ++k) { double y = across(k, (N + 4) / 5, 80); F.push_back({"shade_killer", 220, y}); F.push_back({"shade_hunter", 215, y + 20}); }
        auto grade = [&](const char* env, double d) { const char* v = std::getenv(env); if (!v || !*v) return d; std::string g(v); size_t c = g.find_first_of(",/"); if (c != std::string::npos) g = g.substr(0, c);
            double gv; char* end; double x = std::strtod(g.c_str(), &end); return *end == 0 ? x : db.tuning.gradeSkill(g, gv) ? gv : d; };
        auto temperOf = [](const char* env) { const char* v = std::getenv(env); if (!v) return std::string(); std::string s(v); size_t c = s.find_first_of(",/"); return c == std::string::npos ? std::string() : s.substr(c + 1); };
        const double crew[2] = {grade("FLEET_CREW_A", 0.5), grade("FLEET_CREW_B", 0.5)}, cmd[2] = {grade("FLEET_CMD_A", 0.5), grade("FLEET_CMD_B", 0.5)};
        const std::string tmp[2] = {temperOf("FLEET_CMD_A"), temperOf("FLEET_CMD_B")};
        int ships1 = 0, cv1 = 0; for (auto& u : F) { ++ships1; cv1 += std::string(u.cls) == "carrier"; }
        std::printf("Open-space fleet battle: %d carrier groups a side (%d ships a side), %.0f km apart, up to %.0f h, %d seeds.\n", N, ships1, gap, hours, seeds);
        std::printf("Fleet A crew %.2f cmd %.2f%s, fleet B crew %.2f cmd %.2f%s. Fleet A starts west on even seeds, east on odd ones.\n",
            crew[0], cmd[0], tmp[0].empty() ? "" : (" " + tmp[0]).c_str(), crew[1], cmd[1], tmp[1].empty() ? "" : (" " + tmp[1]).c_str());
        Tally t; int cvLost[2] = {0, 0}, bbLost[2] = {0, 0}, foundN[2] = {0, 0}; double foundSum[2] = {0, 0}; double air[2] = {0, 0}, airL[2] = {0, 0}, hrs = 0;
        const int firstSeed = std::getenv("SIEGE_FIRST") ? std::atoi(std::getenv("SIEGE_FIRST")) : 0;
        for (int i = firstSeed; i < firstSeed + seeds; ++i) {
            const int sA = i % 2, sB = 1 - sA;   // which world side fleet A is on
            World w(db); w.sides.resize(2); w.sides[0].name = "West"; w.sides[1].name = "East";
            w.sides[0].ai = w.sides[1].ai = true; w.sides[0].searchDir = Vec2(1, 0); w.sides[1].searchDir = Vec2(-1, 0);
            w.seed = 21000 + i; w.timeLimit_s = hours * 3600; Rng jit(w.seed * 7919 + 13); int n = 0;
            auto place = [&](int side, double skill) { for (auto& u : F) { std::string cs = (side == 0 ? "w" : "e") + std::to_string(++n);
                double x = side == 0 ? u.x : gap - u.x, y = side == 0 ? u.y : -u.y; x += jit.normal() * 4; y += jit.normal() * 4;
                if (w.addShip(side, u.cls, cs, cs, Vec2(x, y), side == 0 ? 90 : 270, skill, err) < 0) { std::printf("setup: %s\n", err.c_str()); std::exit(2); } } };
            if ((i / 2) % 2) { place(1, crew[sA == 1 ? 0 : 1]); place(0, crew[sA == 0 ? 0 : 1]); } else { place(0, crew[sA == 0 ? 0 : 1]); place(1, crew[sA == 1 ? 0 : 1]); }
            w.start(); AIController ai0(0), ai1(1); ai0.setLevel(2); ai1.setLevel(2);
            AIController* aiOf[2] = {&ai0, &ai1};
            for (int f = 0; f < 2; ++f) { int sd = f == 0 ? sA : sB; aiOf[sd]->cmdSkill = cmd[f]; aiOf[sd]->temper = AIController::temperFromName(tmp[f]); w.sides[sd].cmdSkill = cmd[f]; w.sides[sd].cmdTemper = tmp[f]; }
            // replay (ARENA_REPLAY=<file.json>, first seed only), same format as the siege replay so the replay page reads it
            const char* replayPath = i == firstSeed ? std::getenv("ARENA_REPLAY") : nullptr;
            std::ostringstream rf, rl; bool rfFirst = true, rlFirst = true;
            static LineBank flines; static bool flinesOk = false; if (replayPath && !flinesOk) { std::string e2; flinesOk = flines.load(std::string(argv[1]) + "/lines.cfg", e2); }
            Reporter rep0(w, 0), rep1(w, 1); if (flinesOk) rep0.lines = rep1.lines = &flines;
            auto jstr = [](const std::string& s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if (c == '\n') { o += "\\n"; continue; } if ((unsigned char)c >= 32) o += c; } return o + "\""; };
            double found[2] = {-1, -1};   // when fleet A / B first had an enemy carrier on its plot
            while (!w.result().over) { ai0.update(w); ai1.update(w); w.step(); auto evs = w.drainEvents();
                if (int(w.time()) % 30 == 0) for (int f = 0; f < 2; ++f) if (found[f] < 0) { int sd = f == 0 ? sA : sB;
                    for (auto& s : w.ships) if (s.side != sd && s.alive() && s.cls->carrier) { auto c = w.contact(sd, s.id); if (c && c->best >= ContactLevel::Contact) { found[f] = w.time(); break; } } }
                if (!replayPath) continue;
                if (int(w.time()) % 180 == 0) {
                    rf << (rfFirst ? "" : ",\n") << "[" << int(w.time()) << ",["; rfFirst = false; bool f = true;
                    for (auto& s : w.ships) if (s.alive()) { char b2[96]; std::snprintf(b2, sizeof b2, "%s[%d,%.1f,%.1f,%d,%d,%d]", f ? "" : ",", s.id, s.pos.x, s.pos.y, int(100 * s.hull / std::max(1.0, s.cls->hull)), s.cls->shield > 0 ? int(100 * s.shield / s.cls->shield) : -1, s.cloaked ? 1 : 0); rf << b2; f = false; }
                    rf << "],["; f = true;
                    for (auto& q : w.squads) if (q.alive()) { char b2[128]; std::snprintf(b2, sizeof b2, "%s[%d,%.1f,%.1f,%d,%d,\"%s\"]", f ? "" : ",", q.side, q.pos.x, q.pos.y, q.count, int(q.mission), q.cls ? q.cls->key.c_str() : ""); rf << b2; f = false; }
                    rf << "]]"; }
                for (auto& e : evs) if ((e.side == 0 || e.side == 1) && (e.prio >= 2 || e.kind == Ev::Note)) {
                    std::string line = (e.side ? rep1 : rep0).format(e); if (line.empty()) continue;
                    if (auto c = line.find("] "); c != std::string::npos && c < 12) line = line.substr(c + 2);
                    rl << (rlFirst ? "" : ",\n") << "[" << int(e.t) << "," << e.side << "," << e.prio << "," << (e.kind == Ev::Note ? 1 : e.kind == Ev::ShipLost ? 2 : 0) << "," << jstr(line) << "]"; rlFirst = false; }
            }
            const int ws = w.result().winner; const int win = ws == sA ? 0 : ws == sB ? 1 : -1;
            double lost[2]; int cvl[2] = {0, 0}, sorties[2] = {0, 0}, airLost[2] = {0, 0}; std::map<std::string, int> sunk[2];
            for (int f = 0; f < 2; ++f) { int sd = f == 0 ? sA : sB; lost[f] = 1 - w.sidePoints(sd, true) / std::max(1.0, double(w.sides[sd].startPoints)); }
            int bbl[2] = {0, 0};
            for (auto& s : w.ships) if (s.status == Status::Sunk) { int f = s.side == sA ? 0 : 1; sunk[f][s.cls->abbrev]++; cvl[f] += s.cls->key == "carrier"; bbl[f] += s.cls->key == "battleship"; }
            for (auto& q : w.squads) { int f = q.side == sA ? 0 : 1; sorties[f] += q.launched; airLost[f] += q.launched - q.count; }
            t.add({win, lost[0], lost[1]}); hrs += w.time() / 3600;
            for (int f = 0; f < 2; ++f) { cvLost[f] += cvl[f]; bbLost[f] += bbl[f]; air[f] += sorties[f]; airL[f] += airLost[f]; if (found[f] >= 0) { foundSum[f] += found[f] / 3600; foundN[f]++; } }
            auto lstS = [](const std::map<std::string, int>& m) { std::string r; for (auto& [k, v] : m) { if (!r.empty()) r += ";"; r += k + ":" + std::to_string(v); } return r.empty() ? std::string("-") : r; };
            std::printf("  run %2d: %-6s t=%5.1fh  lost A %3.0f%% B %3.0f%%  carriers sunk A %2d B %2d  found CV A %4.1fh B %4.1fh  sorties A %5d B %5d  sunk A %s  B %s\n", i,
                win == 0 ? "A" : win == 1 ? "B" : "draw", w.time() / 3600, 100 * lost[0], 100 * lost[1], cvl[0], cvl[1], found[0] / 3600, found[1] / 3600, sorties[0], sorties[1], lstS(sunk[0]).c_str(), lstS(sunk[1]).c_str());
            std::fflush(stdout);
            char b[1400]; std::snprintf(b, sizeof b, "fleet,%d,%d,%d,%.0f,%.2f,%.2f,%.2f,%.2f,%s,%s,%s,%.2f,%.1f,%.1f,%d,%d,%d,%d,%.2f,%.2f,%d,%d,%d,%d,%s,%s,%s,%d", i, N, ships1, gap,
                crew[0], crew[1], cmd[0], cmd[1], envCsv("FLEET_CMD_A", "").c_str(), envCsv("FLEET_CMD_B", "").c_str(), win == 0 ? "A" : win == 1 ? "B" : "draw", w.time() / 3600,
                100 * lost[0], 100 * lost[1], cvl[0], cvl[1], bbl[0], bbl[1], found[0] / 3600, found[1] / 3600, sorties[0], airLost[0], sorties[1], airLost[1], lstS(sunk[0]).c_str(), lstS(sunk[1]).c_str(), envCsv("SF_TUNE", "").c_str(), ntg);
            csvRow("mode,seed,carriers,ships_per_side,gap_km,crew_a,crew_b,cmd_a,cmd_b,cmd_a_text,cmd_b_text,winner,hours,lost_a_pct,lost_b_pct,cv_sunk_a,cv_sunk_b,bb_sunk_a,bb_sunk_b,found_cv_a_h,found_cv_b_h,sorties_a,air_lost_a,sorties_b,air_lost_b,sunk_a,sunk_b,tune,task_groups", b);
            if (replayPath) if (FILE* rfp = std::fopen(replayPath, "w")) {
                const char* wname = win == -1 ? "draw" : (win == 0) == (sA == 0) ? "defender" : "attacker";   // replay page names side 0 "defender", side 1 "attacker"
                std::fprintf(rfp, "{\"seed\":%d,\"winner\":%s,\"end\":%s,\"hours\":%.2f,\"cmd\":[%.2f,%.2f],\n\"ships\":{", i, jstr(wname).c_str(), jstr("time").c_str(), w.time() / 3600, w.sides[0].cmdSkill, w.sides[1].cmdSkill);
                bool f = true; for (auto& s : w.ships) { std::fprintf(rfp, "%s\"%d\":[%d,%s,%s,%s,%d]", f ? "" : ",", s.id, s.side, jstr(s.cls->abbrev).c_str(), jstr(s.cls->name).c_str(), jstr(s.callsign).c_str(), s.cls->station ? 1 : 0); f = false; }
                std::fprintf(rfp, "},\n\"frames\":[%s],\n\"log\":[%s]}\n", rf.str().c_str(), rl.str().c_str()); std::fclose(rfp); }
        }
        std::printf("\nFleet A wins %d, fleet B wins %d, draws %d: fleet A win rate %.0f%% (draws count half). Mean length %.1f h.\n", t.a, t.b, t.draw, 100 * t.winA(), hrs / std::max(1, seeds));
        std::printf("  battleships sunk per run: A %.1f, B %.1f (of %d); enemy carriers first found after A %.1f h (%d of %d runs), B %.1f h (%d of %d)\n",
            double(bbLost[0]) / std::max(1, seeds), double(bbLost[1]) / std::max(1, seeds), nb, foundN[0] ? foundSum[0] / foundN[0] : -1.0, foundN[0], seeds, foundN[1] ? foundSum[1] / foundN[1] : -1.0, foundN[1], seeds);
        std::printf("  points lost: A %.0f%%, B %.0f%%; carriers sunk per run: A %.1f, B %.1f (of %d); sorties per run A %.0f (lost %.0f), B %.0f (lost %.0f)\n",
            100 * t.lostA / std::max(1, t.n), 100 * t.lostB / std::max(1, t.n), double(cvLost[0]) / std::max(1, seeds), double(cvLost[1]) / std::max(1, seeds), cv1,
            air[0] / std::max(1, seeds), airL[0] / std::max(1, seeds), air[1] / std::max(1, seeds), airL[1] / std::max(1, seeds));
    } else if (mode == "grades") {
        int seeds = argc > 3 ? std::atoi(argv[3]) : 30;
        struct G { std::string name; double s; }; std::vector<G> gs; for (auto& [n, v] : db.tuning.grades) gs.push_back({n, v});   // grades from tuning.cfg
        std::printf("skill_weight %.2f (data/tuning.cfg). Mirror matchups only,",db.tuning.skill_weight); std::printf(" row grade vs column grade: row's win rate. %d battles x %d matchups per cell.\n%-10s", seeds, 4, "");
        for (auto& c : gs) std::printf("%9s", c.name.c_str()); std::printf("\n");
        for (auto& r : gs) {
            std::printf("%-10s", r.name.c_str());
            for (auto& c : gs) { Tally t; for (auto& m : ms) if (m.mirror) for (int i = 0; i < seeds; ++i) t.add(play(db, m, 9000 + i, r.s, c.s, 2, 2, i % 2)); std::printf("%8.0f%%", 100 * t.winA()); }
            std::printf("\n"); std::fflush(stdout);
        }
    }
    return 0;
}
