// Command organization (task force > task group > task unit), group orders, carrier tasking,
// admiral overrides and crew answers.
#include <unordered_map>
#include "sf/world.hpp"
#include <algorithm>
#include <map>
#include <sstream>

namespace sf {

const char* roleLabel(Role r) {
    switch (r) {
    case Role::Auto: return "captain's choice"; case Role::Cover: return "cover"; case Role::TorpedoRun: return "torpedo run";
    case Role::Gunfire: return "gunfire support"; case Role::Screen: return "screen"; case Role::Spotter: return "spotter";
    case Role::Reserve: return "reserve"; case Role::HoldStill: return "hold still";
    }
    return "?";
}

namespace {
const char* GREEK[] = {"Alpha", "Beta", "Gamma", "Delta", "Epsilon", "Zeta", "Eta", "Theta", "Iota", "Kappa", "Lambda", "Mu",
                       "Nu", "Xi", "Omicron", "Pi", "Rho", "Sigma", "Tau", "Upsilon", "Phi", "Chi", "Psi", "Omega"};
bool isCapitalShip(const Ship& s) { return s.cls->carrier || s.cls->tier <= Tier::Capital; }
int escortsNeeded(const Ship& s) {
    if (s.cls->tier == Tier::Titan) return 4;
    if (s.cls->tier == Tier::Capital) return 2;
    return 1; // cruiser- or destroyer-size carrier hulls
}
std::string lowerName(std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; }
}

std::string World::nextName(int side) {
    int& n = nextGroupName_[side % 8];
    std::string nm = GREEK[n % 24]; if (n >= 24) nm += " " + std::to_string(n / 24 + 1);
    ++n; return nm;
}

int World::newGroup(int side, GroupLevel lv, int parent, const std::string& number) {
    Group g; g.id = nextId_++; g.side = side; g.level = lv; g.parent = parent; g.number = number;
    g.name = lv == GroupLevel::Force ? sides[side].name : nextName(side);
    groups.push_back(g);
    return g.id;
}

Group* World::group(int id) { int i = groupIdx_.find(groups, id); return i < 0 ? nullptr : &groups[size_t(i)]; }
const Group* World::group(int id) const { int i = groupIdx_.find(groups, id); return i < 0 ? nullptr : &groups[size_t(i)]; }
Group* World::groupByName(int side, const std::string& n) {
    std::string l = lowerName(n);
    for (auto& g : groups) if (g.alive && g.side == side && (lowerName(g.name) == l || g.number == n || "tu" + g.number == l || "tg" + g.number == l)) return &g;
    return nullptr;
}

std::vector<int> World::membersOf(int gid) const {
    const Group* g = group(gid); std::vector<int> ids; if (!g) return ids;
    if (g->level == GroupLevel::Unit) ids = g->ships;
    else for (auto& u : groups) if (u.alive && u.level == GroupLevel::Unit) {
        // units below this group (directly or through a task group)
        const Group* p = group(u.parent);
        if (u.parent == g->id || (p && p->parent == g->id)) ids.insert(ids.end(), u.ships.begin(), u.ships.end());
    }
    std::vector<int> alive; for (int id : ids) if (auto s = ship(id)) if (s->alive()) alive.push_back(id);
    return alive;
}

std::string World::contents(int gid) const {
    if (!group(gid)) return "";
    std::vector<int> ids = membersOf(gid);
    std::map<std::string, int> count; std::vector<std::string> order;
    for (int id : ids) if (auto s = ship(id)) if (s->alive()) { std::string n = lowerName(s->cls->name); if (!count[n]++) order.push_back(n); }
    std::string out;
    for (auto& n : order) { if (!out.empty()) out += ", "; out += std::to_string(count[n]) + " " + n + (count[n] > 1 ? (n.back() == 's' ? "es" : "s") : ""); }
    return out.empty() ? "no ships" : out;
}

// Build the organization the way a fleet staff would: one task group per capital ship with the escorts it
// needs, split into a core unit (capital ship plus air defence) and a screen; leftover light forces and
// Shades get their own groups. Units the player has edited are left alone.
void World::organize(int side) {
    // drop automatic structure, keep player-edited units
    std::vector<int> keepShips;
    for (auto& g : groups) if (g.side == side && g.alive) {
        if (g.level == GroupLevel::Unit && g.playerEdited) { for (int id : g.ships) keepShips.push_back(id); continue; }
        g.alive = false;
    }
    for (auto& s : ships) if (s.side == side && std::find(keepShips.begin(), keepShips.end(), s.id) == keepShips.end()) s.unit = -1;
    int force = newGroup(side, GroupLevel::Force, -1, std::to_string(side + 1));
    std::string fnum = std::to_string(side + 1);
    for (auto& g : groups) if (g.side == side && g.alive && g.playerEdited) g.parent = force;
    std::vector<Ship*> caps, escorts, shades, others;
    for (auto& s : ships) {
        if (s.side != side || !s.alive() || s.unit >= 0) continue;
        if (isCapitalShip(s)) caps.push_back(&s);
        else if (s.cls->can_cloak) shades.push_back(&s);
        else escorts.push_back(&s);
    }
    std::stable_sort(caps.begin(), caps.end(), [](Ship* a, Ship* b) { return a->cls->cost > b->cls->cost; });
    // escorts: AA ships first (they go to carriers first), then destroyers, then the rest
    std::stable_sort(escorts.begin(), escorts.end(), [](Ship* a, Ship* b) { return a->cls->aa_rating > b->cls->aa_rating; });
    std::vector<std::vector<Ship*>> assigned(caps.size());
    std::vector<bool> used(escorts.size(), false);
    for (int pass = 0; pass < 2; ++pass)               // pass 0: AA ships to carriers; pass 1: fill needs
        for (size_t c = 0; c < caps.size(); ++c)
            for (size_t e = 0; e < escorts.size() && int(assigned[c].size()) < escortsNeeded(*caps[c]); ++e) {
                if (used[e]) continue;
                if (pass == 0 && !(caps[c]->cls->carrier && escorts[e]->cls->aa_rating >= 1.5)) continue;
                used[e] = true; assigned[c].push_back(escorts[e]);
            }
    for (size_t e = 0; e < escorts.size(); ++e) if (!used[e]) others.push_back(escorts[e]);
    int gi = 1;
    auto makeUnit = [&](int parent, const std::string& num, std::vector<Ship*> members) {
        if (members.empty()) return;
        int u = newGroup(side, GroupLevel::Unit, parent, num);
        Group* g = group(u);
        for (auto* s : members) { g->ships.push_back(s->id); s->unit = u; }
        g->leader = members.front()->id;
    };
    for (size_t c = 0; c < caps.size(); ++c) {
        std::string num = fnum + "." + std::to_string(gi++);
        int tg = newGroup(side, GroupLevel::Group, force, num);
        std::vector<Ship*> core{caps[c]}, screen;
        for (auto* e : assigned[c]) (e->cls->aa_rating >= 1.5 ? core : screen).push_back(e);
        makeUnit(tg, num + ".1", core);
        makeUnit(tg, num + ".2", screen);
        Group* g = group(tg); g->leader = caps[c]->id;
        // duties, as in a composite warfare set-up
        double bestAA = -1, bestEar = -1;
        std::vector<Ship*> all = core; all.insert(all.end(), screen.begin(), screen.end());
        for (auto* s : all) {
            if (s->cls->aa_rating > bestAA) { bestAA = s->cls->aa_rating; g->airDefence = s->id; }
            if (s->cls->ping_km > 0 && s->cls->hearing_km > bestEar) { bestEar = s->cls->hearing_km; g->stealthHunt = s->id; }
            if (s->cls->bays > 0 && g->strike < 0) g->strike = s->id;
        }
    }
    if (!others.empty()) {
        std::string num = fnum + "." + std::to_string(gi++);
        int tg = newGroup(side, GroupLevel::Group, force, num);
        // light forces: units of up to three ships of the same size class
        std::stable_sort(others.begin(), others.end(), [](Ship* a, Ship* b) { return int(a->cls->tier) < int(b->cls->tier); });
        int ui = 1; std::vector<Ship*> cur;
        for (size_t i = 0; i < others.size(); ++i) {
            if (!cur.empty() && (cur.size() == 3 || cur.front()->cls->tier != others[i]->cls->tier)) { makeUnit(tg, num + "." + std::to_string(ui++), cur); cur.clear(); }
            cur.push_back(others[i]);
        }
        makeUnit(tg, num + "." + std::to_string(ui++), cur);
        group(tg)->leader = others.front()->id;
        double bestEar = -1;
        for (auto* s : others) if (s->cls->ping_km > 0 && s->cls->hearing_km > bestEar) { bestEar = s->cls->hearing_km; group(tg)->stealthHunt = s->id; }
    }
    if (!shades.empty()) {
        std::string num = fnum + "." + std::to_string(gi++);
        int tg = newGroup(side, GroupLevel::Group, force, num);
        int ui = 1;
        for (auto* s : shades) makeUnit(tg, num + "." + std::to_string(ui++), {s}); // Shades hunt alone
        group(tg)->leader = shades.front()->id;
    }
}

// Keep units consistent as ships are lost, jump out or arrive.
void World::maintainGroups() {
    // nothing below can change unless a ship was lost, moved unit or arrived, or a group was edited since a pass that changed nothing
    auto sig = [&](std::vector<int>& v) { v.clear();
        for (auto& s : ships) { v.push_back(s.id); v.push_back(s.alive() ? s.unit : -2 - (s.unit < 0)); }
        for (auto& g : groups) { v.push_back(g.alive ? int(g.level) : -1); v.push_back(g.parent); v.push_back(g.leader); v.push_back(g.airDefence); v.push_back(g.stealthHunt); v.push_back(g.strike); v.push_back(int(g.ships.size())); v.insert(v.end(), g.ships.begin(), g.ships.end()); }
    };
    sig(groupSigNow_);
    if (t_ > 1 && groupSigNow_ == groupSig_) return;
    groupSig_ = groupSigNow_;   // the state this pass starts from: if it changes anything, the next step's signature differs and it runs again
    for (auto& g : groups) {
        if (!g.alive || g.level != GroupLevel::Unit) continue;
        std::vector<int> keep;
        for (int id : g.ships) if (auto s = ship(id)) if (s->alive() && s->unit == g.id) keep.push_back(id);
        if (keep.size() == g.ships.size()) continue;
        g.ships = keep;
        if (keep.empty()) { g.alive = false; continue; }
        if (std::find(keep.begin(), keep.end(), g.leader) == keep.end()) {
            int best = keep.front();
            for (int id : keep) if (ship(id)->cls->cost > ship(best)->cls->cost || (ship(id)->cls->cost == ship(best)->cls->cost && ship(id)->skill > ship(best)->skill)) best = id;
            g.leader = best;
            ev(g.side, 2, Ev::GroupReport, best, -1, 0, 0, "taking command of " + g.name + ".");
        }
    }
    // task groups with no ships left stand down; a lost flagship or duty holder is replaced.
    // Members of every task group gathered in one pass over the units (2026-12-21 speed-up): the same ships in the same
    // order as membersOf(g), which walks every unit once per group.
    std::unordered_map<int, std::vector<int>> under;
    for (auto& u : groups) if (u.alive && u.level == GroupLevel::Unit) {
        auto& a = under[u.parent]; a.insert(a.end(), u.ships.begin(), u.ships.end());
        if (const Group* p = group(u.parent)) { auto& b = under[p->parent]; b.insert(b.end(), u.ships.begin(), u.ships.end()); }
    }
    for (auto& g : groups) {
        if (!g.alive || g.level != GroupLevel::Group) continue;
        std::vector<int> m; if (auto it = under.find(g.id); it != under.end()) for (int id : it->second) if (auto s = ship(id)) if (s->alive()) m.push_back(id);
        if (m.empty()) { g.alive = false; continue; }
        auto gone = [&](int id) { auto s = ship(id); return id >= 0 && (!s || !s->alive()); };
        if (gone(g.leader)) { int best = m.front(); for (int id : m) if (ship(id)->cls->cost > ship(best)->cls->cost) best = id; g.leader = best; }
        if (gone(g.airDefence)) { g.airDefence = -1; double b = 0; for (int id : m) if (ship(id)->cls->aa_rating > b) { b = ship(id)->cls->aa_rating; g.airDefence = id; } }
        if (gone(g.stealthHunt)) { g.stealthHunt = -1; for (int id : m) if (ship(id)->cls->ping_km > 0) { g.stealthHunt = id; break; } }
        if (gone(g.strike)) { g.strike = -1; for (int id : m) if (ship(id)->cls->bays > 0) { g.strike = id; break; } }
    }
    for (auto& s : ships) if (s.alive() && s.unit < 0 && t_ > 0) {
        // a newcomer: give it a unit of its own under the force
        int force = -1; for (auto& g : groups) if (g.alive && g.side == s.side && g.level == GroupLevel::Force) force = g.id;
        if (force < 0) continue;
        int n = 1; for (auto& g : groups) if (g.side == s.side && g.parent == force) ++n;
        int u = newGroup(s.side, GroupLevel::Unit, force, std::to_string(s.side + 1) + "." + std::to_string(n));
        group(u)->ships.push_back(s.id); group(u)->leader = s.id; s.unit = u;
    }
}

// ---------------------------------------------------------------- player edits (recorded for replay)
static std::string joinIds(const std::vector<int>& v) { std::string s; for (int i : v) { if (!s.empty()) s += ","; s += std::to_string(i); } return s; }

std::string World::groupForm(int side, const std::vector<int>& ids) {
    if (ids.empty()) return "no ships named";
    for (int id : ids) { auto s = ship(id); if (!s || !s->alive() || s->side != side) return "only your own ships can form a unit"; }
    for (int id : ids) groupRemove(id);
    int force = -1; for (auto& g : groups) if (g.alive && g.side == side && g.level == GroupLevel::Force) force = g.id;
    int n = 1; for (auto& g : groups) if (g.side == side && g.parent == force) ++n;
    int u = newGroup(side, GroupLevel::Unit, force, std::to_string(side + 1) + "." + std::to_string(n));
    Group* g = group(u); g->playerEdited = true; g->leader = ids.front();
    for (int id : ids) { g->ships.push_back(id); ship(id)->unit = u; }
    OrderRecord r; r.t = t_; r.kind = OrderKind::GroupForm; r.n = side; r.str = joinIds(ids); logOrder(r);
    ev(side, 2, Ev::GroupReport, g->leader, -1, 0, 0, "task unit " + g->name + " formed (" + contents(u) + "), leading.");
    return "";
}
std::string World::groupAdd(int gid, int id) {
    Group* g = group(gid); Ship* s = ship(id);
    if (!g || !g->alive || g->level != GroupLevel::Unit) return "no such task unit";
    if (!s || !s->alive() || s->side != g->side) return "only your own ships can join";
    if (s->unit == gid) return "";
    groupRemove(id);
    g = group(gid); g->ships.push_back(id); s->unit = gid; g->playerEdited = true;
    OrderRecord r; r.t = t_; r.kind = OrderKind::GroupAdd; r.target = gid; r.unit = id; logOrder(r);
    return "";
}
std::string World::groupRemove(int id) {
    Ship* s = ship(id); if (!s) return "no such ship";
    Group* g = group(s->unit); s->unit = -1; s->role = 0; s->roleTarget = -1;
    if (!g) return "";
    g->ships.erase(std::remove(g->ships.begin(), g->ships.end(), id), g->ships.end()); g->playerEdited = true;
    if (g->ships.empty()) g->alive = false; else if (g->leader == id) g->leader = g->ships.front();
    OrderRecord r; r.t = t_; r.kind = OrderKind::GroupRemove; r.unit = id; logOrder(r);
    return "";
}
std::string World::groupLeader(int gid, int id) {
    Group* g = group(gid); if (!g || !g->alive) return "no such group";
    if (std::find(g->ships.begin(), g->ships.end(), id) == g->ships.end()) return "that ship is not in " + g->name;
    g->leader = id; g->playerEdited = true;
    OrderRecord r; r.t = t_; r.kind = OrderKind::GroupLeader; r.target = gid; r.unit = id; logOrder(r);
    return "";
}
std::string World::groupDisband(int gid) {
    Group* g = group(gid); if (!g || !g->alive || g->level != GroupLevel::Unit) return "no such task unit";
    // each ship becomes a unit of its own, keeping its last orders
    std::vector<int> ids = g->ships; int side = g->side;
    g->alive = false;
    for (int id : ids) if (Ship* s = ship(id)) { s->unit = -1; s->role = 0; }
    OrderRecord r; r.t = t_; r.kind = OrderKind::GroupDisband; r.target = gid; logOrder(r);
    for (int id : ids) {
        int force = -1; for (auto& gg : groups) if (gg.alive && gg.side == side && gg.level == GroupLevel::Force) force = gg.id;
        int n = 1; for (auto& gg : groups) if (gg.side == side && gg.parent == force) ++n;
        int u = newGroup(side, GroupLevel::Unit, force, std::to_string(side + 1) + "." + std::to_string(n));
        group(u)->ships.push_back(id); group(u)->leader = id; group(u)->playerEdited = true; ship(id)->unit = u;
    }
    return "";
}
std::string World::setRole(int id, Role role, int cover) {
    Ship* s = ship(id); if (!s || !s->alive()) return "no such ship";
    if (role == Role::TorpedoRun && s->cls->torp_count == 0) return "we carry no torpedoes";
    if (role == Role::Gunfire && !s->cls->gun.present()) return "we have no guns worth the name";
    if (role == Role::Cover) { Ship* c = ship(cover); if (!c || !c->alive() || c->side != s->side || c->id == id) cover = -1; }
    s->role = int(role); s->roleTarget = cover;
    OrderRecord r; r.t = t_; r.kind = OrderKind::SetRole; r.unit = id; r.n = int(role); r.target = cover; logOrder(r);
    return "";
}
std::string World::orderGroup(int gid, GroupOrder o) {
    Group* g = group(gid); if (!g || !g->alive) return "no such group";
    if (o.kind == GroupOrder::Attack && !knows(g->side, o.target)) return "no such contact";
    o.issuedT = t_;
    // an order to a task group goes to all its units
    std::vector<Group*> targets;
    if (g->level == GroupLevel::Unit) targets.push_back(g);
    else for (auto& u : groups) if (u.alive && u.level == GroupLevel::Unit) { const Group* p = group(u.parent); if (u.parent == gid || (p && p->parent == gid)) targets.push_back(&u); }
    for (auto* u : targets) u->order = o;
    OrderRecord r; r.t = t_; r.kind = OrderKind::GroupOrd; r.target = gid; r.n = int(o.kind); r.m = o.target; r.p = o.dest; logOrder(r);
    return "";
}

// ---------------------------------------------------------------- carriers and overrides
std::string World::orderAirTask(int id, AirTask task, int target, Vec2 point) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (s->cls->bays <= 0) return "no launch bays aboard";
    if (task == AirTask::Strike && !knows(s->side, target)) return "no such contact";
    if (task == AirTask::Cover) { Ship* c = ship(target); if (!c || !c->alive() || c->side != s->side) target = s->id; }
    s->airTask = int(task); s->airTaskTarget = target; s->airTaskPoint = point; s->airTaskSetT = t_;
    OrderRecord r; r.t = t_; r.kind = OrderKind::AirTaskOrd; r.unit = id; r.n = int(task); r.target = target; r.p = point; logOrder(r);
    return "";
}

std::string World::orderOverride(int sq, AirTask task, int target, bool& obeyed) {
    Squadron* q = squad(sq); obeyed = false;
    if (!q || !q->alive()) return "no such squadron aloft";
    if (task == AirTask::Strike && !knows(q->side, target)) return "no such contact";
    Ship* carrier = ship(q->home);
    // the more often the admiral goes around this carrier, and the lower its morale, the less likely the wing obeys
    double morale = carrier ? carrier->morale : 0.7;
    double p = std::clamp(0.35 + 0.55 * morale, 0.1, 0.95);
    obeyed = rng_.chance(p);
    if (carrier) { carrier->morale = std::max(0.0, carrier->morale - 0.1); }
    OrderRecord r; r.t = t_; r.kind = OrderKind::Override; r.unit = sq; r.n = int(task); r.target = target; logOrder(r);
    Event e; e.side = q->side; e.prio = 2; e.kind = Ev::Override; e.actor = q->id; e.subject = target; e.count = obeyed; e.value = carrier ? carrier->morale : 0;
    e.text = task == AirTask::Recall ? "recall" : task == AirTask::Strike ? "strike" : "cover"; emit(e);
    if (obeyed) {
        if (task == AirTask::Recall) { q->mission = Mission::Return; q->target = -1; }
        else if (task == AirTask::Strike) { q->mission = Mission::Strike; q->target = target; q->arrivedReported = false; q->searchUntil = -1; }
        else if (task == AirTask::Cover) { Ship* c = ship(target); q->mission = Mission::CAP; q->guard = c ? c->id : q->home; }
    }
    return "";
}

// ---------------------------------------------------------------- crew answers
CrewAnswer World::assess(int id, OrderKind k, int target) const {
    CrewAnswer a;
    const Ship* s = ship(id); if (!s || !s->alive()) return a;
    bool underFire = t_ - s->underFireReportT < 90 || t_ - s->lastHitT < 90;
    double hullFrac = s->hull / s->cls->hull;
    const Ship* t = ship(target);
    if (k == OrderKind::Attack && t) {
        bool gunsHurt = s->cls->gun.present() && s->salvosLeft > 0 && s->cls->gun.damage >= t->cls->shield_threshold;
        bool haveTorps = s->torpsLeft > 0;
        bool bays = s->cls->bays > 0;
        if (!gunsHurt && !haveTorps && !bays) { a.verdict = Verdict::Refused; a.reason = "Our guns won't scratch her and the tubes are empty. Closing in would just get us killed."; return a; }
        if (s->cls->shield <= 40 && t->cls->tier <= Tier::Capital && !haveTorps) { a.verdict = Verdict::Refused; a.reason = "That's a capital ship and we've got no shields to speak of. We'd be dead before we did any harm."; return a; }
        if (hullFrac < 0.25 && s->skill + s->morale < 1.6) { a.verdict = Verdict::Adapted; a.reason = "We're too badly hurt to go in close. Engaging from long range."; return a; }
        if (s->morale < 0.4) { a.verdict = Verdict::Adapted; a.reason = "The crew is shaken, sir. We'll engage, but from the edge of range."; return a; }
    }
    if ((k == OrderKind::Stop) && underFire) { a.verdict = Verdict::Adapted; a.reason = "Can't sit here and take it, sir. Weaving in place and keeping out of their guns."; return a; }
    if (k == OrderKind::Move && underFire && hullFrac < 0.3) { a.verdict = Verdict::Adapted; a.reason = "Moving, but we're weaving as we go. They've got our range."; return a; }
    return a;
}

} // namespace sf
