// Scripted battles that check the intended counters still hold after any tuning change.
// Each case runs many seeds with AI on both sides and checks how often the expected side wins.
#include "console.hpp"
#include "json.hpp"
#include "lines.hpp"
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
        check("Full carrier strike breaks a battleship with two AA cruisers", pass, N, 0.4);   // Jared: this fight should be about 50/50 (weapons v2, 2026-12-20)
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
      // With coast guns (2026-12-24) they also can't land under a working battery, so the batteries are wrecked first.
        bool battery = true;
        auto board = [&](int marines, double hours) {
            auto w = makeWorld(db, 2300, {{0, "outpost", "op", 0, 0, 90}, {1, "troop_transport", "ap", 3, 0, 270}}, {1, 0}, {-1, 0});
            w->timeLimit_s = 1e7;
            Ship* op = const_cast<Ship*>(find(*w, "op")); Ship* ap = const_cast<Ship*>(find(*w, "ap"));
            op->comp[size_t(Comp::Guns)] = CompState::Destroyed; ap->marinesLeft = marines;
            if (!op->coast.empty()) {
                op->heading = normDeg(bearingDeg(op->pos, ap->pos) - op->coast[0].facing);   // turn a battery onto the transport
                battery = battery && !w->orderLand(ap->id, op->id).empty();
                for (auto& b : op->coast) b.state = CompState::Destroyed;
            }
            std::string r = w->orderLand(ap->id, op->id);
            if (!r.empty()) { std::printf("    land refused: %s\n", r.c_str()); return -1; }
            for (int t = 0; t < hours * 3600 && !w->result().over; ++t) { w->step(); w->drainEvents(); }
            int held = 0; for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) held += op->heldBy[size_t(c)] != op->side;
            return held;
        };
        int big = board(900, 6), small = board(300, 6), all = board(4000, 48);
        if (verbose) std::printf("  [board] sections taken: 900 marines %d, 300 marines %d, 4000 marines (48 h) %d\n", big, small, all);
        check("Boarding: 3 to 1 takes a section, 1 to 1 doesn't", battery && big >= 1 && small == 0 && all == 5, 1, 1.0);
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
    { // 25. F2 (first-blow autopsy, Jared 2026-12-20): a veteran yard patches wrecked station guns in vet_patch_h; green crews take the full time.
        auto run = [&](double cmd, double patch) {
            const double keep = db.tuning.vet_patch_h; db.tuning.vet_patch_h = patch;
            auto w = makeWorld(db, 2500, {{0, "outpost", "op", 0, 0, 90}, {1, "destroyer", "dd", 2000, 0, 90}}, {1, 0}, {-1, 0});
            w->timeLimit_s = 1e7; w->sides[0].cmdSkill = cmd;
            Ship* op = const_cast<Ship*>(find(*w, "op"));
            op->comp[size_t(Comp::Guns)] = CompState::Destroyed; op->compDmg[size_t(Comp::Guns)] = op->cls->station_comp_hp; op->compHitT[size_t(Comp::Guns)] = 1;
            for (int t = 0; t < 1.25 * 3600 && !w->result().over; ++t) { w->step(); w->drainEvents(); }
            db.tuning.vet_patch_h = keep;
            return op->comp[size_t(Comp::Guns)];
        };
        auto vet = run(0.7, 1), green = run(0.2, 1), off = run(0.7, 0);
        if (verbose) std::printf("  [patch] guns after 1.25 h: veteran %d, green %d, switch off %d\n", int(vet), int(green), int(off));
        check("Quick patch: veteran yard gets wrecked guns working within the hour", vet == CompState::Damaged && green == CompState::Destroyed && off == CompState::Destroyed, 1, 1.0);
    }
    { // 26. F1 (first-blow autopsy, Jared 2026-12-20): with the station's guns and bays wrecked (its own fighters can't launch), a veteran defender puts fighters over it; a green one doesn't.
        auto run = [&](double cmd, double cover) {
            const double keep = db.tuning.vet_cover; db.tuning.vet_cover = cover;
            auto w = makeWorld(db, 2600, {{0, "outpost", "op", 0, 0, 90}, {0, "carrier", "cv", 0, 130, 90}, {1, "destroyer", "dd", 2000, 0, 90}}, {1, 0}, {-1, 0});
            w->timeLimit_s = 1e7; w->sides[0].cmdSkill = cmd;
            Ship* op = const_cast<Ship*>(find(*w, "op"));
            for (Comp c : {Comp::Guns, Comp::Bays}) { op->comp[size_t(c)] = CompState::Destroyed; op->compDmg[size_t(c)] = op->cls->station_comp_hp; }   // the first blow: guns and bays
            AIController ai(0); ai.cmdSkill = cmd; ai.setLevel(2); ai.holdObjective = op->id;
            int over = 0;
            for (int t = 0; t < 1800; ++t) { ai.update(*w); w->step(); w->drainEvents(); }
            for (auto& q : w->squads) if (q.alive() && q.side == 0 && q.mission == Mission::CAP && q.guard == op->id && dist(q.pos, op->pos) < 40) over += q.count;
            db.tuning.vet_cover = keep;
            return over;
        };
        int vet = run(0.7, 16), green = run(0.2, 16), off = run(0.7, 0);
        if (verbose) std::printf("  [cover] fighters over the wrecked station after 30 min: veteran %d, green %d, switch off %d\n", vet, green, off);
        check("Station cover: veteran puts fighters over a station whose guns are down", vet >= 8 && green == 0 && off == 0, 1, 1.0);
    }
    // ---- view and voice features (2026-12-19): none of these may change what happens in a battle
    std::string fcScn; readTextFile(dir + "/scenarios/first_contact.scn", fcScn);
    auto fcWorld = [&](const std::string& extraLines, ScenarioExtras& ex) { auto w = std::make_unique<World>(db); std::string e;
        if (!loadScenarioText(fcScn + "\n" + extraLines + "\n", "first_contact.scn", *w, ex, e)) { std::printf("    scenario: %s\n", e.c_str()); return std::unique_ptr<World>(); } return w; };
    auto fingerprint = [](const World& w) { double h = w.time(); for (auto& s : w.ships) h = h * 1.000001 + s.hull + s.shield + s.pos.x * 7 + s.pos.y * 13; for (auto& q : w.squads) h += q.count * 3 + q.pos.x; return h; };
    { // 25. Commander tag: name and temperament from the scenario, the old form still works, and replays carry them.
        ScenarioExtras ex, ex2;
        auto w = fcWorld("commander 1 veteran cautious Commodore Ilse Varrow", ex);
        auto w2 = fcWorld("commander 1 0.4", ex2);
        bool ok = w && w2 && w->sides[1].cmdName == "Commodore Ilse Varrow" && w->sides[1].cmdTemper == "cautious" && ex.commander[1].name == "Commodore Ilse Varrow"
               && ex2.commander[1].skill == 0.4 && ex2.commander[1].name.empty() && ex2.commander[1].temper.empty();
        auto w3 = std::unique_ptr<World>(); { ScenarioExtras e3; w3 = fcWorld("commander 0 green Rook Abernathy", e3); ok = ok && w3 && e3.commander[0].temper.empty() && e3.commander[0].name == "Rook Abernathy"; }
        std::string path = dir + "/../build/.cmdtag_test.rep", e, scn; uint64_t sd; std::vector<OrderRecord> ord; ReplayInfo info;
        if (ok) { w->sides[1].cmdSkill = ex.commander[1].skill; /* the frontend hands the skill on, as main.cpp does */ Battle b(*w, 0); b.tick(); ok = b.saveReplay(path, "x.scn", e) && Battle::loadReplay(path, scn, sd, ord, e, nullptr, &info); std::remove(path.c_str()); }
        bool found = false; for (auto& c : info.commanders) if (c.side == 1 && c.name == "Commodore Ilse Varrow" && c.temper == "cautious" && c.grade == "veteran") found = true;
        if (verbose) std::printf("  [commander] parsed %d, replay header %d %s\n", ok, found, e.c_str());
        check("Commander name and temperament reach the side and the replay", ok && found ? 1 : 0, 1, 1.0);
    }
    { // 26. Intent: a reason typed after // rides on the order, shows on the ships, and survives a replay.
        ScenarioExtras ex; auto w = fcWorld("", ex); bool ok = bool(w); double h1 = 0, h2 = 0; std::string shown, replayed;
        std::string path = dir + "/../build/.intent_test.rep", e;
        if (ok) {
            Console c(*w, ex.playerSide); for (auto& cmd : ex.startCommands) c.exec(cmd);
            for (int i = 0; i < 60; ++i) c.tick();
            std::string ans = c.exec("move bb1 6 2 // draw them toward the escorts");
            const Ship* bb = find(*w, "bb1"); shown = bb ? bb->intent : "";
            ok = ans.find("Noted") != std::string::npos && w->orderLog.back().intent == "draw them toward the escorts";
            ok = ok && c.exec("status // no order here").find("nothing to note") != std::string::npos;
            for (int i = 0; i < 1800 && !w->result().over; ++i) c.tick();
            h1 = fingerprint(*w);
            ok = ok && c.battle.saveReplay(path, "first_contact.scn", e);
        }
        if (ok) {   // replay: same battle, and the intent comes back
            std::string scn; uint64_t sd; std::vector<OrderRecord> ord; double end = 0;
            ok = Battle::loadReplay(path, scn, sd, ord, e, &end); std::remove(path.c_str());
            ScenarioExtras ex2; auto r = fcWorld("", ex2); r->seed = sd; r->start();
            Battle b(*r, ex2.playerSide); b.startReplay(ord); while (r->time() < end) b.tick();
            h2 = fingerprint(*r); if (const Ship* bb = find(*r, "bb1")) replayed = bb->intent;
            for (auto& o : r->orderLog) if (!o.intent.empty()) replayed = o.intent;
        }
        // and the same battle with no intent typed is the same battle
        double h0 = 0;
        { ScenarioExtras ex3; auto w3 = fcWorld("", ex3); Console c(*w3, ex3.playerSide); for (auto& cmd : ex3.startCommands) c.exec(cmd);
          for (int i = 0; i < 60; ++i) c.tick(); c.exec("move bb1 6 2"); for (int i = 0; i < 1800 && !w3->result().over; ++i) c.tick(); h0 = fingerprint(*w3); }
        if (verbose) std::printf("  [intent] ok %d shown '%s' replayed '%s' same %d %d %s\n", ok, shown.c_str(), replayed.c_str(), h1 == h2, h0 == h1, e.c_str());
        check("Intent notes ride on orders and replays without changing the battle", ok && shown == "draw them toward the escorts" && replayed == shown && h1 == h2 && h0 == h1 ? 1 : 0, 1, 1.0);
    }
    { // 27. Pause on chosen events: the stop list fires on the named event, names round-trip, and the battle is unchanged.
        bool names = true; for (auto& n : evNames()) { Ev k; names = names && evFromName(n, k) && n == evName(k); }
        Ev k; names = names && evFromName("Ship-Lost", k) && k == Ev::ShipLost && !evFromName("no_such_event", k);
        ScenarioExtras ex; auto w = fcWorld("stopon 0 contact_identified strike_inbound", ex);
        ScenarioExtras exb; auto wb = fcWorld("", exb);
        bool ok = w && wb && ex.stopOn[0].size() == 2;
        std::string firstStop; int stops = 0;
        if (ok) {
            Battle b(*w, 0), bb(*wb, 0); std::string e; ok = b.setStopOnNames(0, ex.stopOn[0], e) && !b.setStopOnNames(1, {"bogus"}, e);
            for (int i = 0; i < 3 * 3600 && !w->result().over; ++i) {
                b.tick(); bb.tick();
                if (b.stopped()) { ++stops; if (firstStop.empty()) firstStop = b.stopName(); ok = ok && b.stopSide() == 0; }
            }
            ok = ok && fingerprint(*w) == fingerprint(*wb);
        }
        { ScenarioExtras e2; std::string err; World w2(db); ok = ok && !loadScenarioText(fcScn + "\nstopon 0 nonsense\n", "x", w2, e2, err) && err.find("nonsense") != std::string::npos; }
        if (verbose) std::printf("  [stopon] names %d ok %d stops %d first %s\n", names, ok, stops, firstStop.c_str());
        check("Stop lists pause on chosen events without changing the battle", names && ok && stops > 0 && (firstStop == "strike_inbound" || firstStop == "contact_identified") ? 1 : 0, 1, 1.0);
    }
    { // 28. Chatter: key drops routine reports, terse drops the crew voice, and the battle is unchanged.
        ScenarioExtras ex; auto w = fcWorld("chatter 0 terse", ex);
        bool ok = w && ex.chatter[0] == "terse";
        int full = 0, key = 0, terse = 0; bool terseFlat = true, keyOnlyImportant = true; std::string sample;
        if (ok) {
            Battle b(*w, 0); Reporter rf(*w, 0), rk(*w, 0), rt(*w, 0); rk.chatter = Chatter::Key; rt.chatter = Chatter::Terse;
            for (int i = 0; i < 3 * 3600 && !w->result().over; ++i) for (auto& e : b.tick()) {
                if (e.side != 0 && e.side != -1) continue;
                std::string a = rf.format(e), bk = rk.format(e), c = rt.format(e);
                full += !a.empty(); key += !bk.empty(); terse += !c.empty();
                if (!bk.empty() && e.prio < 2 && e.kind != Ev::BattleOver) keyOnlyImportant = false;
                if (!c.empty() && (c.find('!') != std::string::npos || c.find(" sir") != std::string::npos)) terseFlat = false;
                if (sample.empty() && e.kind == Ev::ContactIdentified) sample = c;
            }
        }
        Chatter ch; ok = ok && chatterFromName("KEY", ch) && ch == Chatter::Key && !chatterFromName("loud", ch);
        if (verbose) std::printf("  [chatter] full %d key %d terse %d flat %d sample '%s'\n", full, key, terse, terseFlat, sample.c_str());
        check("Chatter levels thin and flatten the feed", ok && full > key && key == terse && terse > 0 && keyOnlyImportant && terseFlat ? 1 : 0, 1, 1.0);
    }
    { // 29. Captain line banks: conditions, placeholders, no repeats, real reasons, and the World's dice untouched.
        LineBank bank; std::string e;
        bool ok = bank.load(dir + "/lines.cfg", e);
        for (auto& m : LineBank::knownMoments()) ok = ok && bank.count(m) >= 6;
        LineBank bad; bool rejects = !bad.loadText("[refuse]\nNo.\n", "t", e) && !bad.loadText("[aye]\nfoo :: Aye.\n", "t", e) && !bad.loadText("[aye]\n{nope}\n", "t", e) && !bad.loadText("[nowhere]\nx\n", "t", e);
        LineBank small; ok = ok && small.loadText("[refuse]\nveteran :: Old hand: {reason}\ngreen :: New hand: {reason}\nfaction=reach :: Reach: {reason}\n", "t", e);
        LineSpeaker vet{0.8, 0.8, "Hearth Directorate"}, grn{0.8, 0.2, "Reach Assembly"};
        auto fv = small.fitting("refuse", vet), fg = small.fitting("refuse", grn);
        bool conds = fv.size() == 1 && *fv[0] == "Old hand: {reason}" && fg.size() == 2;
        bool fill = fillLine("{ship} sees {target} at {bearing}, {x}", {{"ship", "Lark"}, {"target", "K3"}, {"bearing", "045"}}) == "Lark sees K3 at 045, {x}";
        // the reporter's choice: never the World's random numbers; no immediate repeat; refusals keep the real reason
        ScenarioExtras ex; auto w = fcWorld("", ex); bool noRepeat = true, reasonKept = true, rngUntouched = true;
        if (w) {
            Reporter r(*w, 0); r.lines = &bank; const Ship* bb = find(*w, "bb1");
            Rng before = w->rng(); std::string last;
            for (int i = 0; i < 40; ++i) {
                std::string l = r.crewLine("refuse", bb->id, {{"reason", "The tubes are empty."}}, "fallback");
                if (l == last) noRepeat = false; last = l;
                if (l.find("The tubes are empty.") == std::string::npos) reasonKept = false;
            }
            Rng after = w->rng(); rngUntouched = before.next() == after.next();
            Reporter r0(*w, 0); reasonKept = reasonKept && r0.crewLine("refuse", bb->id, {{"reason", "x"}}, "built-in") == "built-in";
        }
        // and a battle told through the bank is the same battle
        double hA = 0, hB = 0;
        for (int pass = 0; pass < 2; ++pass) { ScenarioExtras e2; auto w2 = fcWorld("", e2); Console c(*w2, e2.playerSide); if (pass) c.reporter().lines = &bank;
            for (auto& cmd : e2.startCommands) c.exec(cmd); c.verbosity = 3; for (int i = 0; i < 2 * 3600 && !w2->result().over; ++i) c.tick(); (pass ? hB : hA) = fingerprint(*w2); }
        if (verbose) std::printf("  [lines] load %d rejects %d conds %d fill %d norepeat %d reason %d rng %d same %d %s\n", ok, rejects, conds, fill, noRepeat, reasonKept, rngUntouched, hA == hB, e.c_str());
        check("Captain line banks fit the speaker and never touch the battle", ok && rejects && conds && fill && noRepeat && reasonKept && rngUntouched && hA == hB ? 1 : 0, 1, 1.0);
    }
    { // 30. JSON side view and orders: fog of war kept, legal orders listed, orders go through the crews' checks.
        ScenarioExtras ex; auto w = fcWorld("", ex); bool ok = bool(w); std::string view, r1, r2, r3, r4, r5;
        bool fog = true, parsed = false;
        if (ok) {
            Console c(*w, ex.playerSide); for (auto& cmd : ex.startCommands) c.exec(cmd);
            for (int i = 0; i < 2 * 3600 && !w->result().over; ++i) c.tick();
            view = sideViewJson(*w, ex.playerSide, Rank::Admiral, c.captains->flagship);
            for (auto& s : w->ships) if (s.side != ex.playerSide && view.find("\"" + s.name + "\"") != std::string::npos) fog = false;   // enemy names never leak
            std::string hn; for (auto& sh : w->ships) if (sh.side == ex.playerSide && sh.alive()) { hn = hullNumber(*w, sh.id); break; }
            ok = !hn.empty() && view.find("\"hull_number\":\"" + hn + "\"") != std::string::npos && view.find("\"orders\":[{") != std::string::npos && view.find("\"contacts\":[") != std::string::npos;
            r1 = orderFromJson(*w, ex.playerSide, "{\"verb\":\"move\",\"unit\":\"dd1\",\"x\":4,\"y\":-2,\"intent\":\"scout the flank\"}", Rank::Admiral, c.captains);
            r2 = orderFromJson(*w, ex.playerSide, "{\"verb\":\"attack\",\"unit\":\"bb1\",\"target\":\"ZZ9\"}", Rank::Admiral, c.captains);
            r3 = orderFromJson(*w, ex.playerSide, "{\"verb\":\"move\",\"unit\":\"nosuch\",\"x\":1,\"y\":1}", Rank::Admiral, c.captains);
            r4 = orderFromJson(*w, ex.playerSide, "{\"verb\":\"move\", \"unit\": [1,2]}", Rank::Admiral, c.captains);
            r5 = orderFromJson(*w, ex.playerSide, "{\"verb\":\"move\",\"unit\":\"dd1\",\"x\":1,\"y\":1}", Rank::Captain, c.captains);
            const Ship* dd = find(*w, "dd1");
            ok = ok && r1.rfind("{\"ok\":true", 0) == 0 && dd && dd->intent == "scout the flank" && w->orderLog.back().intent == "scout the flank"
                    && r2.find("\"ok\":false") != std::string::npos && r2.find("No contact ZZ9") != std::string::npos
                    && r3.find("no ship called 'nosuch'") != std::string::npos && r4.find("nested") != std::string::npos
                    && r5.find("outside your command") != std::string::npos;
            std::map<std::string, json::Value> m; std::string e;
            parsed = json::parseFlat("{\"a\":\"x\\\"y\",\"b\":-2.5,\"c\":true,\"d\":null}", m, e) && m["a"].str == "x\"y" && m["b"].num == -2.5 && m["c"].b && m["d"].kind == json::Value::Null;
            // a refusal comes back with the crew's own reason, exactly as assess() gave it
            int t = -1; for (auto& [id, ct] : w->sides[ex.playerSide].contacts) if (ct.kind == ObjKind::Ship && !ct.gone) t = id;
            const Ship* aa = find(*w, "aa1");
            if (t >= 0 && aa) {
                CrewAnswer a = w->assess(aa->id, OrderKind::Attack, t);
                std::string r = orderFromJson(*w, ex.playerSide, "{\"verb\":\"attack\",\"unit\":\"aa1\",\"target\":\"" + w->contact(ex.playerSide, t)->desig + "\"}", Rank::Admiral, c.captains);
                if (verbose) std::printf("    assess %d '%s' -> %s (ok so far %d)\n", int(a.verdict), a.reason.c_str(), r.c_str(), ok);
                if (a.verdict == Verdict::Refused) ok = ok && r.find("\"ok\":false") != std::string::npos && r.find(json::quote(a.reason).substr(1, 20)) != std::string::npos;
                else ok = ok && r.find("\"ok\":true") != std::string::npos;
            }
        }
        if (verbose) std::printf("    r3 %s\n    r4 %s\n", r3.c_str(), r4.c_str());
        if (verbose) std::printf("  [json] ok %d fog %d parse %d view %zu bytes\n    %s\n    %s\n    %s\n", ok, fog, parsed, view.size(), r1.c_str(), r2.c_str(), r5.c_str());
        check("JSON side view keeps fog of war; JSON orders use the crews' checks", ok && fog && parsed ? 1 : 0, 1, 1.0);
    }
    // ---- space terrain (Jared 2026-12-21, decisions log item 19)
    {
        ClassDB dbT = db; dbT.terrain.debris = 1;
        // a quiet test bench: two sides, no AI, ships stopped where they are put
        auto bench = [&](const std::vector<ShipSpec>& specs) {
            auto w = std::make_unique<World>(dbT); w->sides.resize(2); w->sides[0].name = "Blue"; w->sides[1].name = "Red"; w->seed = 5;
            std::string err; for (auto& s : specs) if (w->addShip(s.side, s.cls, s.cs, s.cs, Vec2(s.xkm, s.ykm), s.hdg, 0.5, err) < 0) { std::printf("setup error: %s\n", err.c_str()); std::exit(2); }
            return w;
        };
        auto seen = [](World& w, int side, const char* cs) { const Ship* e = w.shipByCallsign(cs); const Contact* c = e ? w.contact(side, e->id) : nullptr; return c && c->level != ContactLevel::None; };
        auto steps = [](World& w, int n) { for (int i = 0; i < n; ++i) { w.step(); w.drainEvents(); } };
        const ShipClass* dd = db.ship("destroyer");
        const double rDD = dd->radar_surface_km * dd->signature;   // a destroyer's radar against a stopped destroyer
        { // T1. Debris: a wreck leaves a field; radar through it is halved; ships pushing through wear it away.
            bool spawned = false, blind = false, clearSight = false, worn = false, cleared = false;
            { auto w = makeWorld(dbT, 11, {{0, "battleship", "bb", 0, 0, 90}, {1, "destroyer", "dd", 18, 0, 270}}, {1, 0}, {-1, 0});
              runBattle(*w, 2); const Ship* d = find(*w, "dd");
              if (d && d->status == Status::Sunk) for (auto& z : w->terrain.zones) if (z.kind == ZoneKind::Debris && z.fromShip == d->id && dist(z.c, d->pos) < 0.01 && z.r_km == dbT.terrain.debris_r_destroyer) spawned = true; }
            { auto w = bench({{0, "destroyer", "eye", 0, 0, 90}, {1, "destroyer", "tgt", rDD * 0.8, 0, 270}}); w->start(); steps(*w, 2); clearSight = seen(*w, 0, "tgt"); }
            { auto w = bench({{0, "destroyer", "eye", 0, 0, 90}, {1, "destroyer", "tgt", rDD * 0.8, 0, 270}});
              Zone z; z.kind = ZoneKind::Debris; z.c = Vec2(rDD * 0.4, 0); z.r_km = 3; z.mass0 = z.mass = 500; w->terrain.add(z); w->start(); steps(*w, 2); blind = !seen(*w, 0, "tgt"); }
            { auto w = bench({{0, "battleship", "bb", 0, 0, 90}, {1, "frigate", "far", 2000, 0, 270}});   // someone on the other side, or the battle is over
              Zone z; z.kind = ZoneKind::Debris; z.c = Vec2(0, 0); z.r_km = 6; z.mass0 = z.mass = 60; w->terrain.add(z); w->start();
              steps(*w, 300); worn = !w->terrain.zones.empty() && w->terrain.zones[0].strength < 0.9 && w->terrain.zones[0].strength > 0;
              steps(*w, 1500); cleared = w->terrain.zones.empty(); }
            if (verbose) std::printf("  [debris] spawned %d clear %d blind %d worn %d cleared %d\n", spawned, clearSight, blind, worn, cleared);
            check("Debris: wrecks leave fields that blind radar and wear away", spawned && clearSight && blind && worn && cleared ? 1 : 0, 1, 1.0);
        }
        { // T2. Asteroid field around a station: rock blocks radar, a cleared lane gives clear sight, speed hurts.
            bool laneSight = false, rockBlind = false, fastHurt = false, slowSafe = false, capped = false;
            { auto w = bench({{0, "outpost", "stn", 0, -1, 90}, {0, "destroyer", "eye", 0, 0, 90}, {1, "destroyer", "inlane", rDD * 0.5, 0, 270}, {1, "destroyer", "inrock", 0, rDD * 0.5, 180}});
              Zone z; z.kind = ZoneKind::Asteroid; z.c = Vec2(0, 0); z.r_km = rDD; w->terrain.add(z); w->addLane(find(*w, "stn")->id, 90); w->start();
              // only the destroyer looks: wreck the station's radar so it can't share the picture
              w->ship(find(*w, "stn")->id)->comp[size_t(Comp::Sensors)] = CompState::Destroyed;
              steps(*w, 2); laneSight = seen(*w, 0, "inlane"); rockBlind = !seen(*w, 0, "inrock"); }
            { auto w = bench({{0, "destroyer", "fast", 0, 0, 90}, {0, "destroyer", "slow", 0, 5, 90}, {0, "destroyer", "cruise", 0, -5, 90}, {1, "frigate", "far", 2000, 0, 270}});
              Zone z; z.kind = ZoneKind::Asteroid; z.c = Vec2(0, 0); z.r_km = 100; w->terrain.add(z); w->start();
              Ship* f = w->ship(find(*w, "fast")->id); f->speedSet = SpeedSet::Flank; f->speed = f->cls->flank_kmh; f->evade = true;   // dodging: the captain keeps his speed
              Ship* c = w->ship(find(*w, "cruise")->id); c->speedSet = SpeedSet::Cruise;
              steps(*w, 600);
              fastHurt = f->shield < f->cls->shield * 0.9; slowSafe = find(*w, "slow")->shield >= find(*w, "slow")->cls->shield - 1e-6;
              capped = c->speed <= w->safeSpeed(*c) + 1e-6 && c->shield >= c->cls->shield - 1e-6; }
            if (verbose) std::printf("  [asteroid] lane %d rock %d fast %d slow %d capped %d\n", laneSight, rockBlind, fastHurt, slowSafe, capped);
            check("Asteroids: rock blinds, lanes see clear, speed hurts", laneSight && rockBlind && fastHurt && slowSafe && capped ? 1 : 0, 1, 1.0);
        }
        { // T3. Nebula hides a Shade; radiation drains shields and delays orders; star glare dazzles one bearing.
            const ShipClass* sh = db.ship("shade_hunter");
            const double rSh = dd->radar_surface_km * sh->signature;
            bool shadeOpen = false, shadeHid = false, drained = false, delayed = false, glareBlind = false, glareSide = false, replayOk = false;
            { auto w = bench({{0, "destroyer", "eye", 0, 0, 90}, {1, "shade_hunter", "sh", rSh * 0.8, 0, 270}}); w->start(); steps(*w, 2); shadeOpen = seen(*w, 0, "sh"); }
            { auto w = bench({{0, "destroyer", "eye", 0, 0, 90}, {1, "shade_hunter", "sh", rSh * 0.8, 0, 270}});
              Zone z; z.kind = ZoneKind::Nebula; z.c = Vec2(rSh * 0.8, 0); z.r_km = 5; w->terrain.add(z); w->start(); steps(*w, 2); shadeHid = !seen(*w, 0, "sh"); }
            { auto w = bench({{0, "battleship", "bb", 0, 0, 90}, {1, "frigate", "far", 2000, 0, 270}});
              Zone z; z.kind = ZoneKind::Radiation; z.c = Vec2(0, 0); z.r_km = 10; w->terrain.add(z); w->start();
              steps(*w, 600); const Ship* b = find(*w, "bb"); drained = b->shield < b->cls->shield * 0.75 && b->shield > b->cls->shield * 0.6;
              int id = b->id; bool garbled = false; size_t logged = w->orderLog.size();
              std::string r = w->orderMove(id, Vec2(30, 0));
              bool held = r.empty() && w->ship(id)->order.kind != ShipOrder::Move && w->orderLog.size() == logged + 1;
              for (int i = 0; i < 130; ++i) { w->step(); for (auto& e : w->drainEvents()) if (e.kind == Ev::CrewReply) garbled = true; }
              delayed = held && (w->ship(id)->order.kind == ShipOrder::Move || garbled) && w->orderLog.size() == logged + 1; }
            { auto w = bench({{0, "destroyer", "eye", 0, 0, 90}, {1, "destroyer", "east", rDD * 0.6, 0, 270}, {1, "destroyer", "north", 0, rDD * 0.6, 180}});
              w->terrain.glare.on = true; w->terrain.glare.bearing = 90; w->start(); steps(*w, 2);
              glareBlind = !seen(*w, 0, "east"); glareSide = seen(*w, 0, "north"); }
            { // a battle with a radiation zone in the middle replays exactly from its order log (delays and garbling included)
              auto specs = std::vector<ShipSpec>{{0, "battleship", "bb", 0, 0, 90}, {0, "destroyer", "dd", 4, -3, 90}, {1, "heavy_cruiser", "ca", 120, 0, 270}, {1, "destroyer", "dd2", 124, 4, 270}};
              auto hash = [](World& w) { double h = w.time(); for (auto& s : w.ships) h = h * 1.000001 + s.hull + s.shield + s.pos.x * 7 + s.pos.y * 13; return h; };
              auto mk = [&]() { auto w = std::make_unique<World>(dbT); w->sides.resize(2); w->sides[0].name = "Blue"; w->sides[1].name = "Red"; w->seed = 91;
                  w->sides[0].searchDir = {1, 0}; w->sides[1].searchDir = {-1, 0}; std::string err;
                  for (auto& s : specs) w->addShip(s.side, s.cls, s.cs, s.cs, Vec2(s.xkm, s.ykm), s.hdg, 0.5, err);
                  Zone z; z.kind = ZoneKind::Radiation; z.c = Vec2(60, 0); z.r_km = 25; w->terrain.add(z); w->start(); return w; };
              auto a = mk(); { Battle b(*a, 0); a->sides[0].ai = true; while (a->time() < 3 * 3600 && !a->result().over) b.tick(); }
              auto r = mk(); { Battle b(*r, 0); b.startReplay(a->orderLog); while (r->time() < a->time()) b.tick(); }
              replayOk = hash(*a) == hash(*r); }
            if (verbose) std::printf("  [nebula/radiation/glare] shadeOpen %d hid %d drained %d delayed %d glare %d side %d replay %d\n", shadeOpen, shadeHid, drained, delayed, glareBlind, glareSide, replayOk);
            check("Nebula hides Shades; radiation drains and delays; glare dazzles", shadeOpen && shadeHid && drained && delayed && glareBlind && glareSide && replayOk ? 1 : 0, 1, 1.0);
        }
    }
    { // Coast guns (tuning coast_guns): a stopped battleship 40 km off the dock side is safe until the
      // station has turned its batteries onto it. A wrecked yard stops the turn, and a wrecked battery stays silent.
        if (db.ship("outpost")->coast.present()) {   // older data sets have no coast guns
        ClassDB dbC = db, dbOff = db; dbC.tuning.coast_guns = 1; dbOff.tuning.coast_guns = 0;
        auto siege = [&](const ClassDB& d) { auto w = std::make_unique<World>(d); w->sides.resize(2); w->sides[0].name = "Blue"; w->sides[1].name = "Red"; w->seed = 5;
            w->sides[0].searchDir = {1, 0}; w->sides[1].searchDir = {-1, 0}; std::string err;
            w->addShip(0, "outpost", "stn", "stn", Vec2(0, 0), 90, 0.5, err); w->addShip(1, "battleship", "bb", "bb", Vec2(40, 0), 270, 0.5, err); w->start(); return w; };
        auto run = [](World& w, double minutes) { const double end = w.time() + minutes * 60; while (w.time() < end && !w.result().over) { w.step(); w.drainEvents(); } };
        auto a = siege(dbC); run(*a, 15); const Ship& s = a->ships[0]; const int early = s.coastShots; run(*a, 45); const int shots = s.coastShots, hits = s.coastHits; const double turned = s.turnedDeg;
        auto b = siege(dbC); b->ships[0].comp[size_t(Comp::Yard)] = CompState::Destroyed; b->ships[0].compDmg[size_t(Comp::Yard)] = 1e9; run(*b, 60);
        auto c = siege(dbC); for (auto& g : c->ships[0].coast) { g.state = CompState::Destroyed; g.dmg = 1e9; } run(*c, 60);
        auto d = siege(dbOff); run(*d, 60);
        if (verbose) std::printf("  [coast guns] early %d shots %d hits %d turned %.0f; yard wrecked: %d shots, %.0f deg; batteries wrecked: %d; switch off: %d batteries, heading %.0f\n", early, shots, hits, turned,
            b->ships[0].coastShots, b->ships[0].turnedDeg, c->ships[0].coastShots, int(d->ships[0].coast.size()), d->ships[0].heading);
        check("Coast guns: the station turns, then hits a stopped ship", early == 0 && shots > 0 && hits > 0 && turned > 100 && b->ships[0].coastShots == 0 && b->ships[0].turnedDeg == 0
            && c->ships[0].coastShots == 0 && d->ships[0].coast.empty() && d->ships[0].heading == 90 ? 1 : 0, 1, 1.0);
        }
    }
    std::printf(failures ? "\n%d check(s) failed\n" : "\nall checks passed\n", failures);
    return failures ? 1 : 0;
}
