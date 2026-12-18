// Arena: plays many AI-vs-AI encounters to measure crew skill and AI doctrine.
//   arena <data dir> skill [seeds]        each matchup with side A's crew skill swept, side B at 0.5
//   arena <data dir> ai <levelA> <levelB> [seeds]   doctrine A vs doctrine B, sides swapped half the time
//   arena <data dir> grades [seeds]       every crew grade against every other, mirror matchups
#include "sf/ai.hpp"
#include "sf/world.hpp"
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
