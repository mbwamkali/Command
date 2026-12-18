// Scripted battles that check the intended counters still hold after any tuning change.
// Each case runs many seeds with AI on both sides and checks how often the expected side wins.
#include "console.hpp"
#include "sf/ai.hpp"
#include "sf/battle.hpp"
#include "sf/world.hpp"
#include "sf/menu.hpp"
#include "sf/scenario.hpp"
#include "table.hpp"
#include <set>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace sf;

struct ShipSpec { int side; const char* cls; const char* cs; double xkm, ykm, hdg; };

struct Outcome { std::vector<const Ship*> ships; World* w; };

static std::unique_ptr<World> makeWorld(const ClassDB& db, uint64_t seed, const std::vector<ShipSpec>& specs, Vec2 search0, Vec2 search1) {
    auto w = std::make_unique<World>(db);
    w->sides.resize(2);
    w->sides[0].name = "Blue"; w->sides[0].ai = true; w->sides[0].searchDir = search0;
    w->sides[1].name = "Red"; w->sides[1].ai = true; w->sides[1].searchDir = search1;
    w->seed = seed;
    std::string err;
    Rng jit(seed * 31 + 7); // jitter start positions so seeds give different battles
    for (auto& s : specs) if (w->addShip(s.side, s.cls, s.cs, s.cs, Vec2(s.xkm + jit.normal() * 3, s.ykm + jit.normal() * 3), s.hdg + jit.normal() * 10, 0.5, err) < 0) { std::printf("setup error: %s\n", err.c_str()); std::exit(2); }
    w->start();
    return w;
}

static unsigned redFeatures = 0;   // doctrine switches for the red side in a case
static void runBattle(World& w, double hours) {
    AIController a0(0), a1(1); a0.setLevel(2); a1.setLevel(2); if (redFeatures) a1.features = redFeatures;   // the counters are checked against the current doctrine
    while (!w.result().over && w.time() < hours * 3600) {
        a0.update(w); a1.update(w); w.step(); w.drainEvents();
    }
}

static int failures = 0;
static bool verbose = false;
static void diag(World& w, const char* label) {
    if (!verbose) return;
    std::printf("  [%s] t=%.0fmin", label, w.time() / 60);
    for (auto& s : w.ships) std::printf(" %s:%s hull%.0f%% sh%.0f", s.callsign.c_str(), s.status == Status::Sunk ? "SUNK" : s.status == Status::Jumped ? "JUMPED" : "ok", 100 * s.hull / s.cls->hull, s.shield);
    int sent = 0, lost = 0; for (auto& q : w.squads) { sent += q.launched; lost += q.launched - q.count; }
    std::printf(" craft lost %d/%d torps left %zu\n", lost, sent, w.torps.size());
}
static void check(const char* name, int passes, int runs, double need) {
    bool ok = passes >= need * runs;
    std::printf("%-58s %2d/%2d  (need %.0f%%)  %s\n", name, passes, runs, need * 100, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

static const Ship* find(World& w, const char* cs) { return w.shipByCallsign(cs); }
static bool crippled(const Ship* s) { return s->status == Status::Sunk || s->hull < 0.5 * s->cls->hull; }

int main(int argc, char** argv) {
    std::string dir = argc > 1 ? argv[1] : "data";
    ClassDB db; std::string err;
    if (!db.load(dir + "/classes.cfg", err)) { std::printf("%s\n", err.c_str()); return 2; }
    const int N = 12;
    verbose = argc > 2;

    { // 1. An unescorted battleship loses to a carrier.
        int pass = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 100 + i, {{0, "battleship", "bb", 0, 0, 90}, {1, "carrier", "cv", 220, 30, 270}, {1, "destroyer_escort", "de", 223, 33, 270}}, {1, 0}, {-1, 0});
            runBattle(*w, 6); diag(*w, "case");
            if (crippled(find(*w, "bb")) && !crippled(find(*w, "cv"))) ++pass;
        }
        check("Lone battleship is crippled or sunk by a carrier", pass, N, 0.7);
    }
    { // 2. Two AA cruisers turn a one-squadron strike into a slaughter (Jared: one bomber squadron is no real risk).
        int pass = 0, bombersLost = 0, bombersSent = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 200 + i, {{0, "battleship", "bb", 0, 0, 90}, {0, "aa_cruiser", "aa1", 2, 2, 90}, {0, "aa_cruiser", "aa2", 2, -2, 90},
                                            {1, "carrier", "cv", 220, 30, 270}, {1, "destroyer_escort", "de", 223, 33, 270}}, {1, 0}, {-1, 0});
            { Ship* cv = const_cast<Ship*>(find(*w, "cv")); cv->hangar["bomber"] = 8; cv->airTorps = 32; }   // a single bomber squadron, one load
            runBattle(*w, 3); diag(*w, "case");
            for (auto& q : w->squads) if (q.side == 1 && q.cls->key == "bomber") { bombersSent += q.launched; bombersLost += q.launched - q.count; }
            if (!crippled(find(*w, "bb"))) ++pass;
        }
        check("Battleship with two AA cruisers survives a one-squadron strike", pass, N, 0.7);
        std::printf("    (bombers lost %d of %d sorties)\n", bombersLost, bombersSent);
    }
    { // 2b. A full carrier air group (two bomber squadrons, escorted) breaks a battleship with two AA cruisers
        // (Jared: against a large multi-squadron strike, a battleship with 2-3 cruisers loses; only air cover saves it).
        int pass = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 250 + i, {{0, "battleship", "bb", 0, 0, 90}, {0, "aa_cruiser", "aa1", 2, 2, 90}, {0, "aa_cruiser", "aa2", 2, -2, 90},
                                            {1, "carrier", "cv", 220, 30, 270}, {1, "destroyer_escort", "de", 223, 33, 270}}, {1, 0}, {-1, 0});
            runBattle(*w, 6); diag(*w, "case");
            if (crippled(find(*w, "bb"))) ++pass;
        }
        check("Full carrier strike breaks a battleship with two AA cruisers", pass, N, 0.6);
    }
    { // 3. A carrier caught inside battleship gun range dies.
        int pass = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 300 + i, {{0, "battleship", "bb", 0, 0, 90}, {1, "carrier", "cv", 18, 2, 90}}, {1, 0}, {1, 0});
            runBattle(*w, 1); diag(*w, "case");
            if (crippled(find(*w, "cv"))) ++pass;
        }
        check("Carrier inside battleship gun range is crippled or sunk", pass, N, 0.7);
    }
    { // 4. Battleship beats a heavy cruiser toe to toe.
        int pass = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 400 + i, {{0, "battleship", "bb", 0, 0, 90}, {1, "heavy_cruiser", "ca", 60, 0, 270}}, {1, 0}, {-1, 0});
            runBattle(*w, 3); diag(*w, "case");
            if (crippled(find(*w, "ca")) && !crippled(find(*w, "bb"))) ++pass;
        }
        check("Battleship beats a heavy cruiser in a gun duel", pass, N, 0.7);
    }
    { // 5. A Shade carrier-killer ambushes a lone battleship.
        int pass = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 500 + i, {{0, "battleship", "bb", 0, 0, 90}, {1, "shade_killer", "sk", 70, 10, 270}}, {1, 0}, {-1, 0});
            redFeatures = std::getenv("SHADE_FEAT") ? unsigned(std::atoi(std::getenv("SHADE_FEAT"))) : 0;
            runBattle(*w, 4); diag(*w, "case");
            redFeatures = 0;
            const Ship* bb = find(*w, "bb");
            if (bb->status == Status::Sunk || bb->hull < 0.75 * bb->cls->hull) ++pass;
        }
        check("Shade carrier-killer badly hurts a lone battleship", pass, N, 0.6);
    }
    { // 6. Destroyers and a frigate protect the battleship from the Shade.
        int pass = 0;
        for (int i = 0; i < N; ++i) {
            auto w = makeWorld(db, 600 + i, {{0, "battleship", "bb", 0, 0, 90}, {0, "destroyer", "dd1", 5, 4, 90}, {0, "destroyer", "dd2", 5, -4, 90},
                                            {0, "frigate", "ff", 8, 0, 90}, {1, "shade_killer", "sk", 70, 10, 270}}, {1, 0}, {-1, 0});
            runBattle(*w, 4); diag(*w, "case");
            const Ship* bb = find(*w, "bb"); const Ship* sk = find(*w, "sk");
            if (bb->hull >= 0.75 * bb->cls->hull || crippled(sk)) ++pass;
        }
        check("Destroyer and frigate screen protects battleship from Shade", pass, N, 0.6);
    }
    { // 7. Same seed, same battle.
        auto sig = [&](uint64_t seed) {
            auto w = makeWorld(db, seed, {{0, "battleship", "bb", 0, 0, 90}, {0, "aa_cruiser", "aa1", 2, 2, 90}, {1, "carrier", "cv", 220, 30, 270}, {1, "shade_killer", "sk", 70, 10, 270}}, {1, 0}, {-1, 0});
            runBattle(*w, 2); diag(*w, "case");
            double h = w->time(); for (auto& s : w->ships) h = h * 1.000001 + s.hull + s.pos.x * 7 + s.pos.y * 13;
            return h;
        };
        check("Deterministic replay (same seed gives the same battle)", sig(42) == sig(42) ? 1 : 0, 1, 1.0);
    }
    { // 8. Replaying the recorded order log (AI switched off) rebuilds the same battle.
        auto specs = std::vector<ShipSpec>{{0, "battleship", "bb", 0, 0, 90}, {0, "aa_cruiser", "aa1", 2, 2, 90}, {0, "destroyer", "dd", 4, -3, 90},
                                           {1, "carrier", "cv", 220, 30, 270}, {1, "shade_killer", "sk", 70, 10, 270}};
        auto hash = [](World& w) { double h = w.time(); for (auto& s : w.ships) h = h * 1.000001 + s.hull + s.shield + s.pos.x * 7 + s.pos.y * 13; return h; };
        auto a = makeWorld(db, 77, specs, {1, 0}, {-1, 0});
        { Battle b(*a, 0); a->sides[0].ai = true; while (a->time() < 3 * 3600 && !a->result().over) b.tick(); }
        auto r = makeWorld(db, 77, specs, {1, 0}, {-1, 0});
        { Battle b(*r, 0); b.startReplay(a->orderLog); while (r->time() < a->time()) b.tick(); }
        check("Replay of the order log rebuilds the same battle", hash(*a) == hash(*r) ? 1 : 0, 1, 1.0);
        if (verbose) std::printf("    (%zu orders replayed)\n", a->orderLog.size());
    }
    { // 9. Automatic organization follows naval task organization with dotted numbers.
        auto w = makeWorld(db, 900, {{0, "battleship", "bb", 0, 0, 90}, {0, "aa_cruiser", "aa1", 2, 2, 90}, {0, "heavy_cruiser", "ca", 2, -2, 90},
                                     {0, "destroyer", "dd", 4, -3, 90}, {1, "carrier", "cv", 220, 30, 270}}, {1, 0}, {-1, 0});
        int units = 0, tgs = 0, forces = 0; bool numbered = true;
        for (auto& g : w->groups) if (g.side == 0 && g.alive) {
            if (g.level == GroupLevel::Force) { ++forces; numbered &= g.number == "1"; }
            if (g.level == GroupLevel::Group) { ++tgs; numbered &= g.number.rfind("1.", 0) == 0; }
            if (g.level == GroupLevel::Unit) { ++units; numbered &= std::count(g.number.begin(), g.number.end(), '.') == 2; }
        }
        bool everyShipPlaced = true; for (auto& s : w->ships) if (s.side == 0 && s.unit < 0) everyShipPlaced = false;
        const Group* bbUnit = w->group(find(*w, "bb")->unit); const Group* aaUnit = w->group(find(*w, "aa1")->unit);
        bool aaWithCapital = bbUnit && aaUnit && bbUnit == aaUnit;   // air defence sails with the capital ship
        if (verbose) std::printf("    force %d, groups %d, units %d\n", forces, tgs, units);
        check("Automatic task organization (TF > TG > TU, numbered, AA with capital)", forces == 1 && tgs >= 1 && units >= 2 && numbered && everyShipPlaced && aaWithCapital ? 1 : 0, 1, 1.0);
    }
    { // 10. One joint order to a unit beats the same ships ordered one by one (frigate and two destroyers vs a heavy cruiser).
        auto specs = std::vector<ShipSpec>{{0, "frigate", "ff", 0, 0, 90}, {0, "destroyer", "dd1", 1, 2, 90}, {0, "destroyer", "dd2", 1, -2, 90},
                                           {1, "heavy_cruiser", "ca", 60, 0, 270}};
        auto fight = [&](uint64_t seed, bool joint, double& dealt, int& lost) {
            auto w = makeWorld(db, seed, specs, {1, 0}, {-1, 0});
            w->sides[0].ai = false;
            Battle b(*w, 0);
            int target = -1; bool ordered = false; double lastOrder = -1e9;
            while (!w->result().over && w->time() < 2 * 3600) {
                if (target < 0) for (auto& [id, c] : w->sides[0].contacts) if (c.kind == ObjKind::Ship && !c.gone) target = id;
                if (target >= 0 && joint && !ordered) {
                    std::vector<int> ids; for (auto& s : w->ships) if (s.side == 0 && s.alive()) ids.push_back(s.id);
                    w->groupForm(0, ids); w->orderGroup(w->ship(ids[0])->unit, GroupOrder{GroupOrder::Attack, {}, target, 0}); ordered = true;
                }
                if (target >= 0 && !joint && w->time() - lastOrder > 300) {   // each ship told to attack, nothing more
                    for (auto& s : w->ships) if (s.side == 0 && s.alive()) { w->orderAttack(s.id, target); b.crews().manualOrder(s.id, w->time()); }
                    lastOrder = w->time();
                }
                b.tick();
            }
            const Ship* ca = find(*w, "ca");
            dealt = 1 - ca->hull / ca->cls->hull + (ca->status == Status::Sunk ? 1 : 0);
            lost = 0; for (auto& s : w->ships) if (s.side == 0 && s.status == Status::Sunk) ++lost;
        };
        int better = 0; double dj = 0, ds = 0; int lj = 0, ls = 0;
        for (int i = 0; i < N; ++i) {
            double a, c; int la, lc;
            fight(1000 + i, true, a, la); fight(1000 + i, false, c, lc);
            dj += a; ds += c; lj += la; ls += lc;
            if (a - la * 0.5 >= c - lc * 0.5) ++better;
        }
        if (verbose) std::printf("    joint: damage %.2f, ships lost %d | one by one: damage %.2f, ships lost %d\n", dj / N, lj, ds / N, ls);
        check("Joint unit attack does at least as well as ships one by one", better, N, 0.6);
    }
    { // 11. Crews push back: a ship told to sit still under fire weaves instead; a hopeless attack is refused.
        auto w = makeWorld(db, 1100, {{0, "aa_cruiser", "aa", 0, 0, 90}, {0, "destroyer", "dd", 2, 0, 90}, {1, "battleship", "bb", 15, 0, 270}}, {1, 0}, {-1, 0});
        w->sides[0].ai = false;
        Battle b(*w, 0);
        while (w->time() < 3600 && find(*w, "aa")->lastHitT <= 0 && find(*w, "dd")->lastHitT <= 0) b.tick();
        const Ship* hit = find(*w, "aa")->lastHitT > 0 ? find(*w, "aa") : find(*w, "dd");
        bool stopAdapted = w->assess(hit->id, OrderKind::Stop, -1).verdict == Verdict::Adapted;
        int bb = find(*w, "bb")->id;
        bool refused = w->assess(find(*w, "aa")->id, OrderKind::Attack, bb).verdict == Verdict::Refused;
        // and the crew AI itself gets a stopped ship moving again once it is under fire
        w->orderStop(hit->id); b.crews().manualOrder(hit->id, w->time());
        for (int k = 0; k < 120; ++k) b.tick();
        bool moving = hit->alive() == false || hit->speed > 1;
        if (verbose) std::printf("    stop adapted %d, AA cruiser attack on battleship refused %d, stopped ship moving again %d\n", stopAdapted, refused, moving);
        check("Crews adapt or refuse bad orders", stopAdapted && refused && moving ? 1 : 0, 1, 1.0);
    }
    { // 12. Replay with group orders, carrier jobs and an admiral override rebuilds the same battle.
        auto specs = std::vector<ShipSpec>{{0, "carrier", "cv", 0, 0, 90}, {0, "aa_cruiser", "aa1", 2, 2, 90}, {0, "destroyer", "dd", 4, -3, 90},
                                           {1, "battleship", "bb", 220, 30, 270}, {1, "destroyer", "dd2", 222, 28, 270}};
        auto hash = [](World& w) { double h = w.time(); for (auto& s : w.ships) h = h * 1.000001 + s.hull + s.shield + s.pos.x * 7 + s.pos.y * 13; for (auto& q : w.squads) h += q.count * 3 + q.pos.x; return h; };
        auto a = makeWorld(db, 1200, specs, {1, 0}, {-1, 0});
        int overrides = 0, groupOrders = 0;
        {
            Battle b(*a, 0); a->sides[0].ai = false;
            a->orderAirTask(find(*a, "cv")->id, AirTask::Scout, -1, Vec2(220, 30));
            bool struck = false, overrode = false;
            while (a->time() < 3 * 3600 && !a->result().over) {
                int t = -1; for (auto& [id, c] : a->sides[0].contacts) if (c.kind == ObjKind::Ship && !c.gone) t = id;
                if (t >= 0 && !struck) { a->orderAirTask(find(*a, "cv")->id, AirTask::Strike, t, {}); a->orderGroup(find(*a, "dd")->unit, GroupOrder{GroupOrder::Screen, {}, find(*a, "cv")->id, 0}); struck = true; ++groupOrders; }
                if (struck && !overrode) for (auto& q : a->squads) if (q.side == 0 && q.alive() && q.mission == Mission::CAP) { bool ob; a->orderOverride(q.id, AirTask::Recall, -1, ob); overrode = true; ++overrides; break; }
                b.tick();
            }
        }
        auto r = makeWorld(db, 1200, specs, {1, 0}, {-1, 0});
        { Battle b(*r, 0); b.startReplay(a->orderLog); while (r->time() < a->time()) b.tick(); }
        if (verbose) std::printf("    %zu orders, %d group orders, %d overrides\n", a->orderLog.size(), groupOrders, overrides);
        check("Replay with group orders, carrier jobs and override matches", hash(*a) == hash(*r) && overrides == 1 && groupOrders == 1 ? 1 : 0, 1, 1.0);
    }
    { // 14. Loading from memory matches loading from files, and the table frame keeps fog of war.
        std::string cls, tun, scn; ClassDB mdb; bool ok = readTextFile(dir + "/classes.cfg", cls) && readTextFile(dir + "/tuning.cfg", tun)
            && readTextFile(dir + "/scenarios/first_contact.scn", scn) && mdb.loadText(cls, "classes.cfg", err) && mdb.tuning.loadText(tun, "tuning.cfg", mdb.warnings);
        ok = ok && mdb.ships().size() == db.ships().size() && mdb.crafts().size() == db.crafts().size() && mdb.tuning.skill_weight == db.tuning.skill_weight;
        World w(mdb); ScenarioExtras ex; ok = ok && loadScenarioText(scn, "first_contact.scn", w, ex, err);
        bool hullsUnique = true, fogKept = true, folded = false, labelled = true; int logged = 0;
        if (ok) {
            Battle b(w, ex.playerSide); TableView table(w, ex.playerSide);
            for (int i = 0; i < 3 * 3600 && !w.result().over; ++i) {
                if (table.addEvents(b.tick()) >= 0) ++logged;
                if (i % 300 != 0) continue;
                TableFrame f = table.frame(5.0);
                std::set<std::string> hulls;
                for (auto& m : f.markers) {
                    if (m.v.kind != ObjKind::Ship) continue;
                    if (m.v.own) { if (!hulls.insert(m.label).second) hullsUnique = false; if (!m.foldedTypes.empty()) folded = true; if (m.typeCode.empty() || m.label.empty()) labelled = false; }
                    else if (m.v.level < ContactLevel::Identified && m.typeCode != "?" && w.contact(ex.playerSide, m.v.id) && w.contact(ex.playerSide, m.v.id)->best < ContactLevel::Identified) fogKept = false;
                }
            }
        }
        if (ok) { // crew answers name the speaker the way the table does
            TableView t2(w, ex.playerSide); const Ship* bb = nullptr;
            for (auto& sh : w.ships) if (sh.side == ex.playerSide && sh.cls->abbrev == "BB") { bb = &sh; break; }
            if (bb) {
                const std::string want = t2.hullNumber(bb->id) + " " + bb->name;
                labelled = labelled && t2.speaker(bb->callsign + ": aye.") == want + ": aye."
                    && t2.speaker(bb->callsign + " (" + bb->name + "): \"No.\" Not carried out.") == want + ": \"No.\" Not carried out."
                    && t2.speaker("Alpha: aye.") == "Alpha: aye.";
            }
        }
        if (verbose) std::printf("  [table] mem-load %d hulls %d fog %d folded %d labels %d log %d %s\n", ok, hullsUnique, fogKept, folded, labelled, logged, err.c_str());
        check("Load from memory; table frame labels, folds, keeps fog of war", ok && hullsUnique && fogKept && folded && labelled && logged > 0 ? 1 : 0, 1, 1.0);
    }
    { // 15. Every order the menu offers is one the console understands (views build orders from the menu).
        std::string cls, tun, scn; ClassDB mdb;
        bool ok = readTextFile(dir + "/classes.cfg", cls) && readTextFile(dir + "/tuning.cfg", tun)
            && readTextFile(dir + "/scenarios/first_contact.scn", scn) && mdb.loadText(cls, "classes.cfg", err) && mdb.tuning.loadText(tun, "tuning.cfg", mdb.warnings);
        int tried = 0, understood = 0; std::string bad;
        auto fresh = [&](std::unique_ptr<World>& w, std::unique_ptr<Console>& c) {
            w = std::make_unique<World>(mdb); ScenarioExtras ex;
            if (!loadScenarioText(scn, "first_contact.scn", *w, ex, err)) return false;
            c = std::make_unique<Console>(*w, ex.playerSide); c->rank = Rank(ex.rank); return true;
        };
        std::unique_ptr<World> w0; std::unique_ptr<Console> c0;
        ok = ok && fresh(w0, c0);
        if (ok) {
            const int side = c0->playerSide;
            std::vector<std::pair<Selection, std::string>> picks; // selection and its spec, as the views build them
            std::set<int> groupsSeen;
            for (auto& sh : w0->ships) {
                if (sh.side != side || !sh.alive()) continue;
                Selection one; one.ships.push_back(sh.id); picks.push_back({one, sh.callsign});
                for (const Group* g = w0->group(sh.unit); g; g = w0->group(g->parent))
                    if (groupsSeen.insert(g->id).second) { Selection gs; gs.group = g->id; picks.push_back({gs, g->name}); }
            }
            std::string otherShip; for (auto& sh : w0->ships) if (sh.side == side && sh.alive()) otherShip = sh.callsign;
            for (auto& [sel, spec] : picks) for (const MenuItem& it : menuFor(*w0, side, sel, c0->rank)) {
                std::string target;
                if (it.target == TargetKind::Point) target = "3 0";
                else if (it.target == TargetKind::OwnShip) target = otherShip;
                else if (it.target != TargetKind::None) continue; // contacts and members need a battle in progress
                std::string cmd = it.verb + " " + spec + (it.arg.empty() ? "" : " " + it.arg) + (target.empty() ? "" : " " + target);
                std::unique_ptr<World> w; std::unique_ptr<Console> c; if (!fresh(w, c)) { ok = false; break; }
                const std::string ans = c->exec(cmd); ++tried;
                if (!ans.empty() && ans.find("I don't follow") == std::string::npos && ans.find("Unknown") == std::string::npos) ++understood;
                else if (bad.empty()) bad = cmd + " -> " + ans;
            }
        }
        if (verbose) std::printf("  [menu] tried %d understood %d %s\n", tried, understood, bad.c_str());
        check("Every menu order is understood by the console", ok && tried > 10 && understood == tried ? 1 : 0, 1, 1.0);
    }
    { // 16. Torpedoes: a long shot at a warned battleship can be dodged; a close one can't.
        // The launch sprint is heard, so the crew turns away; the cold run leaves time to outrun a 45 km shot.
        // Three destroyers fire together (one destroyer's spread is stopped by a battleship's point defence).
        ClassDB blind = db; blind.tuning.torp_react_km = 0;   // same shot at a crew that never reacts
        auto shoot = [&](const ClassDB& cdb, double rangeKm, uint64_t seed, int& fired) {
            auto w = makeWorld(cdb, seed, {{0, "battleship", "bb", 0, 0, 90}, {1, "destroyer", "d1", -4, rangeKm, 180}, {1, "destroyer", "d2", 0, rangeKm, 180}, {1, "destroyer", "d3", 4, rangeKm, 180}}, {1, 0}, {-1, 0});
            Ship* bb = const_cast<Ship*>(find(*w, "bb"));
            w->orderSpeed(bb->id, SpeedSet::Cruise); w->orderHeading(bb->id, 90); w->orderFire(bb->id, FireMode::Hold);
            std::vector<Ship*> dds; for (const char* cs : {"d1", "d2", "d3"}) { Ship* d = const_cast<Ship*>(find(*w, cs)); w->orderStop(d->id); w->orderFire(d->id, FireMode::Hold); dds.push_back(d); }
            int hits = 0; fired = 0; bool ordered = false;
            for (int k = 0; k < 7200 && bb->alive(); ++k) {
                if (!ordered && k > 600 && w->contact(1, bb->id)) { for (Ship* d : dds) w->orderTorps(d->id, bb->id, d->cls->torp_tubes); ordered = true; }
                w->step();
                for (auto& e : w->drainEvents()) { if (e.kind == Ev::TorpHit && e.side == 0) hits += e.count; if (e.kind == Ev::TorpsLaunched && e.side == 1) fired += e.count; }
                if (fired && w->torps.empty()) break;
            }
            return hits;
        };
        int farHits = 0, farBlind = 0, nearHits = 0, fF = 0, fB = 0, fN = 0;
        for (int i = 0; i < N; ++i) { int f; farHits += shoot(db, 45, 1500 + i, f); fF += f; farBlind += shoot(blind, 45, 1500 + i, f); fB += f; nearHits += shoot(db, 10, 1600 + i, f); fN += f; }
        if (verbose) std::printf("  [torps] far alert %d/%d far blind %d/%d near alert %d/%d\n", farHits, fF, farBlind, fB, nearHits, fN);
        check("Long torpedo shot is dodged by an alert crew, close shot is not", fF > 0 && fN > 0 && farBlind > 0 && farHits * 2 <= farBlind && double(nearHits) / fN > 0.3 ? 1 : 0, 1, 1.0);
    }
    { // 17. Jamming: an EW destroyer escorting a carrier hides it from the Outpost's long radar until much closer.
        auto spotAt = [&](bool ew) {
            std::vector<ShipSpec> sp = {{0, "outpost", "stn", 0, 0, 90}, {1, "carrier", "cv", 520, 0, 270}};
            if (ew) sp.push_back({1, "ew_destroyer", "ew", 520, 6, 270});
            auto w = makeWorld(db, 1700, sp, {1, 0}, {-1, 0}); w->timeLimit_s = 1e6;
            const Ship* cv = find(*w, "cv"); const Ship* stn = find(*w, "stn"); bool blip = false;
            for (auto* s : {cv, find(*w, "ew")}) if (s) { w->orderSpeed(s->id, SpeedSet::Cruise); w->orderMove(s->id, Vec2(0, 0)); }
            w->orderFire(stn->id, FireMode::Hold);
            for (int k = 0; k < 90000; ++k) {
                w->step(); w->drainEvents();
                if (ew) if (auto c = w->contact(0, find(*w, "ew")->id)) blip = true;
                const Contact* c = w->contact(0, cv->id);
                if (c && c->best >= ContactLevel::Contact) return std::make_pair(dist(cv->pos, stn->pos), blip);
            }
            if (verbose) std::printf("  [jam] end: cv (%.0f,%.0f) %s, ew (%.0f,%.0f)\n", cv->pos.x, cv->pos.y, cv->alive() ? "alive" : "lost", find(*w, "ew")->pos.x, find(*w, "ew")->pos.y);
            return std::make_pair(0.0, blip);
        };
        auto plain = spotAt(false), jammed = spotAt(true);
        if (verbose) std::printf("  [jam] carrier spotted at %.0f km plain, %.0f km jammed (jammer bearing known %d)\n", plain.first, jammed.first, int(jammed.second));
        check("Jammer escort makes the Outpost spot a carrier much later", plain.first > 380 && jammed.first > 0 && jammed.first < plain.first * 0.5 && jammed.second ? 1 : 0, 1, 1.0);
    }
    { // 18. Radar-killers: two Shade artillery ships firing together wreck the Outpost's radar despite its point defence.
        int pass = 0, oneShip = 0;
        for (int i = 0; i < N; ++i) for (int n : {1, 2}) {
            std::vector<ShipSpec> sp = {{0, "outpost", "stn", 0, 0, 90}, {1, "shade_artillery", "sa1", 240, -5, 270}};
            if (n == 2) sp.push_back({1, "shade_artillery", "sa2", 240, 5, 270});
            auto w = makeWorld(db, 1800 + i, sp, {1, 0}, {-1, 0});
            const Ship* stn = find(*w, "stn"); w->orderFire(stn->id, FireMode::Hold);
            std::vector<const Ship*> sas = {find(*w, "sa1")}; if (n == 2) sas.push_back(find(*w, "sa2"));
            for (int k = 0; k < 3600; ++k) {
                if (k == 10) for (auto* s : sas) w->orderArms(s->id, stn->id);
                w->step(); w->drainEvents();
            }
            bool wrecked = stn->comp[size_t(Comp::Sensors)] == CompState::Destroyed;
            (n == 2 ? pass : oneShip) += wrecked;
        }
        if (verbose) std::printf("  [arm] radar wrecked: one ship %d/%d, two ships %d/%d\n", oneShip, N, pass, N);
        check("Two Shade artillery salvos wreck the Outpost radar", pass, N, 0.75);
    }
    { // 20. Card 5 (Jared 2026-12-18): while a carrier's bay shield is down, plain fighters (no disruptor) can shoot into the bays.
        int openHurt = 0, closedHurt = 0;
        for (int i = 0; i < N; ++i) for (int open = 0; open < 2; ++open) {
            auto w = makeWorld(db, 2000 + i, {{0, "carrier", "cv", 0, 0, 90}, {1, "destroyer_escort", "de", 400, 0, 270}}, {1, 0}, {-1, 0});
            Ship* cv = const_cast<Ship*>(find(*w, "cv")); cv->hangar.clear(); cv->airTorps = 0;   // nothing to launch: no fighter cover
            if (open) cv->baysOpenUntil = 1e9;                                                      // caught launching or recovering
            Squadron q; q.id = 90000; q.side = 1; q.cls = db.craft("multirole"); q.callsign = "F1"; q.count = q.launched = 8; q.home = -1;
            q.pos = Vec2(1.5, 0); q.prevPos = q.pos; q.mission = Mission::Strike; q.target = cv->id; q.launchedT = 0; q.enduranceLeft_s = 3600;
            w->squads.push_back(q);
            { Contact c; c.obj = cv->id; c.desig = "K1"; c.level = c.best = ContactLevel::Contact; c.firstSeen = 0; c.lastSeen = 0; c.estPos = cv->pos; w->sides[1].contacts[cv->id] = c; }
            double hull0 = cv->hull;
            for (int t = 0; t < 600 && !w->result().over; ++t) { w->step(); w->drainEvents(); }
            bool hurt = cv->comp[size_t(Comp::Bays)] != CompState::Ok || cv->hull < hull0 - 1;
            (open ? openHurt : closedHurt) += hurt;
            if (verbose && open) std::printf("    bays %d hull %.0f/%.0f fighters left %d\n", int(cv->comp[size_t(Comp::Bays)]), cv->hull, hull0, w->squads.back().count);
        }
        if (verbose) std::printf("  [bay] fighters hurt the carrier: bays open %d/%d, bays shut %d/%d\n", openHurt, N, closedHurt, N);
        check("Fighters hurt a carrier only while its bay shield is down", openHurt >= N * 3 / 4 && closedHurt == 0 ? N : 0, N, 1.0);
    }
    { // 21. Card 6 (Jared 2026-12-18): the repair yard rebuilds parts between fights; advanced parts take longer; triage by experience.
        auto run = [&](double cmd, bool yardWrecked, double hours) {
            auto w = makeWorld(db, 2100, {{0, "outpost", "op", 0, 0, 90}, {1, "destroyer", "dd", 2000, 0, 90}}, {1, 0}, {-1, 0});
            w->timeLimit_s = 1e7; w->sides[0].cmdSkill = cmd;
            Ship* op = const_cast<Ship*>(find(*w, "op"));
            int k = 0; for (Comp c : {Comp::Bays, Comp::Guns, Comp::ShieldGen}) { op->comp[size_t(c)] = CompState::Destroyed; op->compDmg[size_t(c)] = op->cls->station_comp_hp; op->compHitT[size_t(c)] = ++k; }
            if (yardWrecked) op->comp[size_t(Comp::Yard)] = CompState::Destroyed;
            for (int t = 0; t < hours * 3600 && !w->result().over; ++t) { w->step(); w->drainEvents(); }
            return std::array<CompState, 3>{op->comp[size_t(Comp::Bays)], op->comp[size_t(Comp::Guns)], op->comp[size_t(Comp::ShieldGen)]};
        };
        auto vet = run(0.7, false, 7), green = run(0.2, false, 7), noYard = run(0.7, true, 48);
        bool ok = vet[1] != CompState::Destroyed && vet[0] == CompState::Destroyed      // veteran: guns + shield gen first, bays wait
               && green[0] != CompState::Destroyed && green[2] == CompState::Destroyed  // green: bays first (broke first), shield gen waits
               && noYard[0] == CompState::Destroyed && noYard[1] == CompState::Destroyed && noYard[2] == CompState::Destroyed;
        if (verbose) std::printf("  [yard] vet B%d G%d S%d  green B%d G%d S%d  no yard B%d G%d S%d\n", int(vet[0]), int(vet[1]), int(vet[2]), int(green[0]), int(green[1]), int(green[2]), int(noYard[0]), int(noYard[1]), int(noYard[2]));
        check("Repair yard: triage by experience, none when wrecked", ok, 1, 1.0);
    }
    { // 22. Card 3 (Jared 2026-12-18): a lone distant report reaches the commander late, and only an experienced one acts on it unconfirmed.
        auto seen = [&](double cmd, bool silence, double after_s) {
            auto w = makeWorld(db, 2200, {{0, "battleship", "bb", 0, 0, 90}, {1, "destroyer", "dd", 280, 0, 270}}, {1, 0}, {-1, 0});
            const Ship* dd = find(*w, "dd");
            AIController ai(0); ai.cmdSkill = cmd; ai.radioSilence = silence;
            for (int t = 0; t < after_s; ++t) {
                Contact c; c.obj = dd->id; c.desig = "K1"; c.level = c.best = ContactLevel::Contact; c.firstSeen = 1; c.lastSeen = w->time(); c.estPos = dd->pos;
                w->sides[0].contacts[dd->id] = c;   // a picket far out keeps reporting it, never identified
                ai.update(*w); w->step(); w->drainEvents();
            }
            return ai.plot().count(dd->id) > 0;
        };
        bool vetEarly = seen(0.7, false, 30), vetLate = seen(0.7, false, 240), greenLate = seen(0.2, false, 240), greenConfirmed = seen(0.2, false, 1000), silent = seen(0.7, true, 240);
        if (verbose) std::printf("  [report] vet 30s %d, vet 4min %d, green 4min %d, green 17min %d, vet under radio silence 4min %d\n", vetEarly, vetLate, greenLate, greenConfirmed, silent);
        check("Reports arrive late; green commanders wait for confirmation", !vetEarly && vetLate && !greenLate && greenConfirmed && !silent, 1, 1.0);
    }
    { // 23. Card 8 (Jared 2026-12-18): marines need about 3 to 1 to take a sheltered section; fewer bog down and die.
        auto board = [&](int marines, double hours) {
            auto w = makeWorld(db, 2300, {{0, "outpost", "op", 0, 0, 90}, {1, "troop_transport", "ap", 3, 0, 270}}, {1, 0}, {-1, 0});
            w->timeLimit_s = 1e7;
            Ship* op = const_cast<Ship*>(find(*w, "op")); Ship* ap = const_cast<Ship*>(find(*w, "ap"));
            op->comp[size_t(Comp::Guns)] = CompState::Destroyed; ap->marinesLeft = marines;
            std::string r = w->orderLand(ap->id, op->id);
            if (!r.empty()) { std::printf("    land refused: %s\n", r.c_str()); return -1; }
            for (int t = 0; t < hours * 3600 && !w->result().over; ++t) { w->step(); w->drainEvents(); }
            int held = 0; for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) held += op->heldBy[size_t(c)] != op->side;
            return held;
        };
        int big = board(900, 6), small = board(300, 6), all = board(4000, 48);
        if (verbose) std::printf("  [board] sections taken: 900 marines %d, 300 marines %d, 4000 marines (48 h) %d\n", big, small, all);
        check("Boarding: 3 to 1 takes a section, 1 to 1 doesn't", big >= 1 && small == 0 && all == 5, 1, 1.0);
    }
    { // 24. Card 2 (Jared 2026-12-18): an experienced commander vectors fighters onto a raid by radar, so fewer bombers reach the drop.
        auto run = [&](double cmd, int seed) {
            auto w = makeWorld(db, seed, {{0, "carrier", "cv", 0, 0, 90}, {1, "destroyer_escort", "de", 600, 0, 270}}, {1, 0}, {-1, 0});
            Ship* cv = const_cast<Ship*>(find(*w, "cv")); cv->hangar.clear(); cv->hangar["interceptor"] = 16;
            Squadron q; q.id = 90000; q.side = 1; q.cls = db.craft("bomber"); q.callsign = "B1"; q.count = q.launched = 8; q.home = -1;
            q.pos = Vec2(150, 10); q.prevPos = q.pos; q.mission = Mission::Strike; q.target = cv->id; q.launchedT = 0; q.enduranceLeft_s = 7200; q.torpsEach = 0;
            w->squads.push_back(q);
            { Contact c; c.obj = cv->id; c.desig = "K1"; c.level = c.best = ContactLevel::Contact; c.lastSeen = 0; c.estPos = cv->pos; w->sides[1].contacts[cv->id] = c; }
            AIController ai(0); ai.cmdSkill = cmd; ai.setLevel(2);
            int alive = 8;
            for (int t = 0; t < 3600; ++t) { ai.update(*w); w->step(); w->drainEvents();
                const Squadron* b = nullptr; for (auto& x : w->squads) if (x.id == 90000) b = &x;
                if (!b || !b->alive()) { alive = 0; break; }
                if (dist(b->pos, cv->pos) < 20) { alive = b->count; break; } }
            return alive;
        };
        int vet = 0, green = 0;
        for (int i = 0; i < N; ++i) { vet += run(0.7, 2400 + i); green += run(0.2, 2400 + i); }
        if (verbose) std::printf("  [vector] bombers reaching 20 km of the carrier: veteran %d, green %d (of %d)\n", vet, green, 8 * N);
        check("Radar-vectored fighters thin a raid before it arrives", vet < green ? N : 0, N, 1.0);
    }
    std::printf(failures ? "\n%d check(s) failed\n" : "\nall checks passed\n", failures);
    return failures ? 1 : 0;
}
