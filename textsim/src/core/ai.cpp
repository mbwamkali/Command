#include "sf/ai.hpp"
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cctype>

namespace sf {

namespace {
std::string lowerStr(std::string t) { if (t.size() > 1 && std::isupper((unsigned char)t[1])) return t; if (!t.empty()) t[0] = char(std::tolower((unsigned char)t[0])); return t; }   // "Heavy cruiser" -> "heavy cruiser", "AA cruiser" kept
std::string aName(const std::string& n) { std::string l = lowerStr(n); return (std::string("aeiou").find(l.empty() ? 'x' : l[0]) != std::string::npos ? "an " : "a ") + l; }
bool isCapital(const Ship& s) { return s.cls->carrier || s.cls->tier <= Tier::Capital; }
bool isAAEscort(const Ship& s) { return s.cls->aa_rating >= 1.5 && !isCapital(s) && s.cls->bays == 0; }
int targetValue(const ShipClass* c) {
    if (c->carrier) return 5;
    switch (c->tier) { case Tier::Titan: return 6; case Tier::Capital: return 4; case Tier::Cruiser: return 3; case Tier::Destroyer: return 2; default: return 1; }
}
}

bool AIController::isManual(int id, double now) const {
    auto it = manualUntil_.find(id); return it != manualUntil_.end() && it->second > now;
}

Ship* AIController::nearestCapital(World& w, const Ship& s, bool carriersFirst) {
    if (capShips_ != w.ships.size() || capData_ != w.ships.data()) {   // the lists only change when a ship joins the battle
        capIdx_.clear(); cruIdx_.clear();
        for (size_t i = 0; i < w.ships.size(); ++i) { const Ship& o = w.ships[i]; if (o.side != side_) continue;
            if (isCapital(o)) capIdx_.push_back(i);
            if (o.cls->tier == Tier::Cruiser && !isAAEscort(o)) cruIdx_.push_back(i); }
        capShips_ = w.ships.size(); capData_ = w.ships.data();
    }
    Ship* best = nullptr; double bd = 1e18;
    for (size_t i : capIdx_) { Ship& o = w.ships[i];
        if (!o.alive() || o.side != side_ || o.id == s.id || !isCapital(o) || o.jumping) continue;
        double d = dist(o.pos, s.pos) - (carriersFirst && o.cls->carrier ? 1000 : 0);
        if (d < bd) { bd = d; best = &o; }
    }
    if (!best) for (size_t i : cruIdx_) { Ship& o = w.ships[i];
        if (!o.alive() || o.side != side_ || o.id == s.id || o.cls->tier != Tier::Cruiser || isAAEscort(o)) continue;
        double d = dist(o.pos, s.pos); if (d < bd) { bd = d; best = &o; }
    }
    return best;
}

int AIController::strikeCap(World& w, int id) const {
    const Ship* t = w.ship(id); if (!t) return 1 << 20;
    const ShipClass* k = cl(t, id);
    if (k->carrier || k->station) return 1 << 20;   // a carrier or a station: no cap
    const auto& T = w.db().tuning;
    return int(k->tier <= Tier::Capital ? T.strike_cap_capital : T.strike_cap_light);
}

Ship* AIController::nearestOwnCarrier(World& w, const Ship& s) {
    Ship* best = nullptr; double bd = 1e18;
    for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.id != s.id && o.cls->carrier && o.cls->flank_kmh > 0 && !o.jumping) {
        double d = dist(o.pos, s.pos); if (d < bd) { bd = d; best = &o; } }
    return best;
}

int AIController::bestTarget(World& w, const Ship& s, double maxKm, bool preferCarriers) {
    // a raid wrecks only its target, so once the Outpost has a wrecked part the bait plan keeps hitting it before the yard repairs it
    bool pressing = false;
    if (plan == 6 && takeObjective >= 0) if (const Ship* st = w.ship(takeObjective)) for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores}) if (st->comp[size_t(c)] == CompState::Destroyed) pressing = true;
    int best = -1; double bs = -1e18;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || c.best < ContactLevel::Contact || w.time() - c.lastSeen > 900) continue;
        double d = dist(s.pos, c.estPos); if (d > maxKm) continue;
        if (auto dt = doubted_.find(id); dt != doubted_.end() && dt->second > w.time()) continue;   // a report the commander doubts: confirm first
        const Ship* t = w.ship(id); if (!t) continue;
        if (s.cls->bays > 0 && w.db().tuning.strike_coord > 0) { auto ci = committed_.find(id); if (ci != committed_.end() && ci->second >= strikeCap(w, id)) continue; }   // the fleet already has enough on it
        double score = -d + (preferCarriers ? targetValue(cl(t, id)) * 40 : 0);
        // carrier doctrine (the Midway lesson): an enemy carrier in reach comes before anything else
        if (preferCarriers && cl(t, id)->carrier && cl(t, id)->flank_kmh > 0) score += 1000;
        if (id == takeObjective) score += plan == 4 ? 1500 : plan == 6 && (overext_ || pressing) ? 3000 : 600;   // the prize comes right after the carriers (plan 4: first)
        if (plan > 0 && s.cls->bays == 0 && holdOff(w)) { const Ship* st = enemyStation(w); if (st && dist(c.estPos, st->pos) < 45) continue; }   // never under the station's guns
        if ((plan > 0 || homeGuard) && s.cls->bays > 0) {
            // planned air ops: no strikes into the station's AA umbrella (except plan 4, whose target is the station itself),
            // and no full deck spent on light ships while the enemy carriers are still out there
            const Ship* st = enemyStation(w);
            if (st && id != takeObjective && stationGunsUp(w) && dist(c.estPos, st->pos) < st->cls->aa_range_km + 12) continue;
            if (id != takeObjective && !t->cls->carrier && t->cls->tier > Tier::Capital) continue;   // decks are for carriers and capital ships
            if (id == takeObjective && plan != 4 && !(plan == 6 && (overext_ || pressing)) && enemyCarriersKnown(w)) continue;   // plans 1-3: their carriers first, the station after
        }
        if (s.cls->bays == 0 && outsideHold(w, c.estPos)) continue;   // air strikes may reach out; surface ships stay near
        if (score > bs) { bs = score; best = id; }
    }
    return best;
}

void AIController::rebuildPlot(World& w) {
    const auto& T = w.db().tuning; double now = w.time();
    bool expert = experienced(w) && w.db().tuning.doubt_expert <= 0;
    plot_.clear();
    std::vector<Vec2> posts, mine;   // command ships (station, carriers, capital ships) relay reports; any ship sees what is close
    for (auto& o : w.ships) if (o.alive() && o.side == side_) { mine.push_back(o.pos); if (o.cls->station || o.cls->bays > 0 || o.cls->tier <= Tier::Capital) posts.push_back(o.pos); }
    for (auto& [id, c] : w.sides[side_].contacts) {
        if (c.kind != ObjKind::Ship) { if (!c.gone) plot_.emplace(id, c); continue; }   // air and torpedo tracks come from the air plot at once (finished ones are never read)
        bool local = false; for (auto& p : mine) if (dist(p, c.estPos) < T.local_km) { local = true; break; }
        if (local) { plot_.emplace(id, c); continue; }
        double dPost = 1e18; for (auto& p : posts) dPost = std::min(dPost, dist(p, c.estPos));
        double delay = T.report_min_s + (T.report_max_s - T.report_min_s) * std::min(1.0, (posts.empty() ? T.report_far_km : dPost) / T.report_far_km);
        if (radioSilence) delay *= T.silence_mult;
        if (now - c.firstSeen < delay) continue;                                                       // the report hasn't arrived yet
        if (!expert && c.best < ContactLevel::Identified && c.lastSeen - c.firstSeen < T.doubt_s) continue;   // a lone report: wait for confirmation
        Contact r = c;
        if (now - c.lastSeen < delay) { double back = c.lastSeen - (now - delay); r.estPos = c.estPos - c.estVel * back; r.lastSeen = now - delay; }   // the latest report is one delay old
        plot_.emplace(id, r);
    }
    for (auto& [id, g] : guessCls_) { auto it = plot_.find(id); if (it != plot_.end()) it->second.cls = g; }   // the commander's own read wins
    plot_.index();
}

// ---------------------------------------------------------------- experienced commanders (history lessons, 2026-12-18)
static bool isBomberKey(const std::string& k) { return k == "bomber" || k == "heavy_bomber"; }
static bool picketClass(const Ship& s) { return !s.cls->station && s.cls->bays == 0 && !s.cls->can_cloak && s.cls->arm_count == 0 && s.convoyTo < 0 && (s.cls->tier == Tier::Light || s.cls->tier == Tier::Destroyer) && s.cls->flank_kmh > 0; }

// Card 1: before the siege an experienced base commander asks HQ for what the picket screen needs (a frigate and a
// destroyer per missing pair). A green one asks for nothing. The answer comes from the AI chain (the scenario or arena
// grants it); only a 4-star player would see the request.
std::vector<std::string> AIController::requests(const World& w) const {
    std::vector<std::string> out;
    if (holdObjective < 0 || !experienced(w)) return out;
    // the outer line is extra to whatever close screen the base already has (frigates well inside picket_km stay there)
    const Ship* st = w.ship(holdObjective); if (!st) return out;
    const auto& T = w.db().tuning; const double postKm = T.picket_cover_km > 0 ? std::min(T.picket_km, T.picket_cover_km) : T.picket_km;
    int outer = 0; for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.cls->key == "frigate" && dist(o.pos, st->pos) > 0.8 * postKm) ++outer;
    for (int k = outer; k < T.picket_pairs; ++k) { out.push_back("frigate"); out.push_back("destroyer"); }
    return out;
}

// Card 1: post picket pairs (a frigate with the nearest free destroyer) on an arc picket_km out toward the threat.
void AIController::postPickets(World& w) {
    picketsSet_ = true;
    const Ship* st = holdObjective >= 0 ? w.ship(holdObjective) : nullptr; if (!st) return;
    const auto& T = w.db().tuning;
    double axis = bearingDeg({0, 0}, w.sides[side_].searchDir);
    const double offs[] = {0, 35, -35, 70, -70};
    std::set<int> used; int pair = 0;
    std::vector<Ship*> fr; for (auto& f : w.ships) if (f.alive() && f.side == side_ && f.cls->key == "frigate") fr.push_back(&f);
    std::stable_sort(fr.begin(), fr.end(), [&](Ship* a, Ship* b) { return dist(a->pos, st->pos) > dist(b->pos, st->pos); });   // the outermost go first
    for (Ship* fp : fr) { Ship& f = *fp;
        if (pair >= T.picket_pairs || pair >= 5) break;
        if (used.count(f.id)) continue;
        const Ship* mate = nullptr;
        for (auto& d : w.ships) if (d.alive() && d.side == side_ && d.id != f.id && !used.count(d.id) && picketClass(d) && d.cls->key != "frigate" && dist(d.pos, f.pos) < 30 && (!mate || dist(d.pos, f.pos) < dist(mate->pos, f.pos))) mate = &d;
        const double postKm = T.picket_cover_km > 0 ? std::min(T.picket_km, T.picket_cover_km) : T.picket_km;   // fix 2: stay under the station's cover
        Vec2 post = st->pos + headingVec(normDeg(axis + offs[pair])) * postKm;
        pickets_[f.id] = post; used.insert(f.id);
        if (mate) { pickets_[mate->id] = post + headingVec(normDeg(axis + offs[pair] + 90)) * 6; used.insert(mate->id); }
        ++pair;
    }
}

// A picket holds its post and reports; it falls back toward the station when a real force comes at it, and returns later.
bool AIController::runPicket(World& w, Ship& s) {
    double now = w.time();
    Vec2 post = pickets_[s.id];
    int heavy = 0, near = -1; double nd = 1e18;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 600) continue;
        double d = dist(c.estPos, s.pos); if (d > 70) continue;
        const Ship* t = w.ship(id); if (!t) continue;
        if ((cl(t, id)->tier <= Tier::Cruiser && cl(t, id)->arm_count == 0 && cl(t, id)->gun.present()) || cl(t, id)->bays > 0) ++heavy;   // radar-killers are the prey, not a reason to run
        if (d < nd) { nd = d; near = id; }
    }
    if (heavy > 0 || (near >= 0 && now - s.lastHitT < 120)) picketFallBackT_[s.id] = now;
    const Ship* st = w.ship(holdObjective);
    // fix 1: a jammed picket can't warn anyone, so it comes back under the station's cover until the jamming stops
    const bool jammed = w.db().tuning.picket_jam_recall > 0 && w.jamFactor(s, nullptr) < 1;
    if ((now - picketFallBackT_[s.id] < 1800 || jammed) && st) {   // fall back on the station's umbrella, keep reporting
        Vec2 dest = st->pos + (s.pos - st->pos) * (60 / std::max(60.0, dist(s.pos, st->pos)));
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, dest) > 10) w.orderMove(s.id, dest);
        if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
        return true;
    }
    if (near >= 0 && nd < 70) { attackIfNew(w, s, near); return true; }   // light raiders and radar-killers: go after them
    if (dist(s.pos, post) > 5) { if (s.order.kind != ShipOrder::Move || dist(s.order.dest, post) > 1) w.orderMove(s.id, post); if (s.speedSet == SpeedSet::Stop || s.speedSet == SpeedSet::Quiet) w.orderSpeed(s.id, SpeedSet::Cruise); }
    else if (s.order.kind != ShipOrder::None) w.orderStop(s.id);
    return true;
}

// Card 2: an experienced commander's fighter controllers vector patrolling fighters onto raids seen on radar,
// so they meet the bombers far out. A green commander's fighters only fight what reaches the ship they guard.
void AIController::vectorFighters(World& w) {
    double now = w.time(); double reach = w.db().tuning.vector_km;
    const double vv = w.db().tuning.vet_vector; const bool sharp = vv > 0 && experienced(w) && holdObjective >= 0;   // defenders only: an attacker's patrols leave its carriers bare (round 2)
    if (sharp) reach *= 1 + vv;   // vet_vector: a veteran fighter director reaches further out
    std::map<int, int> claimed;   // raid -> fighters already sent
    for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.mission == Mission::CAP && q.vectorTo >= 0) claimed[q.vectorTo] += q.count;
    // vet_vector (veterans only; regulars sending patrols out stripped the station of cover, tested 2026-12-20): bombers first and lets an escort-only raid come on to the guns
    std::vector<int> order; bool bombersIn = false;
    for (int pass = 0; pass < 2; ++pass) for (auto& [id, c] : plot_.air()) {
        if (c.kind != ObjKind::Air || c.gone || now - c.lastSeen > 60) continue;
        const Squadron* r = w.squad(id); if (!r) continue;
        bool bomb = r->mission == Mission::Strike && isBomberKey(r->cls->key);
        if (!sharp) { if (pass == 0) order.push_back(id); continue; }
        if ((pass == 0) == bomb) { order.push_back(id); bombersIn |= bomb; }
    }
    for (int id : order) {
        const Contact& c = plot_.find(id)->second;
        const Squadron* r = w.squad(id); if (!r || r->mission == Mission::Return || r->mission == Mission::Scout) continue;
        if (sharp && bombersIn && r->mission == Mission::Escort) continue;
        if (claimed[id] >= std::max(8, r->count)) continue;
        Squadron* best = nullptr; double bd = 1e18;
        for (auto& q : w.squads) {
            if (!q.alive() || q.side != side_ || q.mission != Mission::CAP || q.vectorTo >= 0 || isBomberKey(q.cls->key)) continue;
            const Ship* g = w.ship(q.guard); if (!g) continue;
            double dg = dist(c.estPos, g->pos); if (dg > reach || dg < 25) continue;
            // only a raid closing on the ship this patrol guards: chasing raids bound elsewhere strips the ship of its cover
            { Vec2 to = g->pos - c.estPos; double v = std::sqrt(c.estVel.x * c.estVel.x + c.estVel.y * c.estVel.y);
              if (v < 1e-6 || (to.x * c.estVel.x + to.y * c.estVel.y) / (dg * v) < 0.9) continue; }
            double d = dist(q.pos, c.estPos); if (d < bd) { bd = d; best = &q; }
        }
        if (best) { w.orderVector(best->id, id); claimed[id] += best->count; }
    }
}

// Card 9: an experienced attacker picks off the enemy's light ships screening their station before the main blow.
int AIController::huntTarget(World& w, const Ship& cv) {
    const Ship* st = enemyStation(w); if (!st) return -1;
    double now = w.time(); const auto& T = w.db().tuning;
    int best = -1; double bd = 1e18;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || c.best < ContactLevel::Contact || now - c.lastSeen > 600) continue;
        const Ship* t = w.ship(id); if (!t || !picketClass(*t)) continue;
        if (dist(c.estPos, st->pos) > T.hunt_km || dist(c.estPos, st->pos) < st->cls->aa_range_km + 20) continue;
        if (dist(c.estPos, cv.pos) > (decoy.count(cv.id) ? 330 : 150)) continue;   // a strike from the main carriers would give them away: only at pickets that are close anyway (the bait group hunts further)
        if (now - huntedT_[id] < 1800) continue;   // a hunt is already out after it
        double d = dist(c.estPos, cv.pos); if (d < bd) { bd = d; best = id; }
    }
    return best;
}

// Card 5: enemy aircraft on the plot heading back toward one of their carriers mean that carrier will drop its bay
// shield to recover them. An experienced commander times a strike for that window.
int AIController::bayWindowTarget(World& w) const {
    double now = w.time();
    for (auto& [cid, cc] : plot_.ships()) {
        if (cc.kind != ObjKind::Ship || cc.gone || now - cc.lastSeen > 900) continue;
        const Ship* cv = w.ship(cid); if (!cv || !cv->alive() || !cv->cls->carrier || cv->cls->flank_kmh <= 0) continue;
        for (auto& [aid, ac] : plot_.air()) {
            if (ac.kind != ObjKind::Air || ac.gone || now - ac.lastSeen > 120) continue;
            double v = std::sqrt(ac.estVel.x * ac.estVel.x + ac.estVel.y * ac.estVel.y); if (v < 1e-6) continue;
            Vec2 to = cc.estPos - ac.estPos; double d = std::sqrt(to.x * to.x + to.y * to.y); if (d < 1 || d / v > w.db().tuning.bay_window_s) continue;
            if ((to.x * ac.estVel.x + to.y * ac.estVel.y) / (d * v) > 0.95) return cid;   // flying straight at their own carrier
        }
    }
    return -1;
}

bool AIController::runMarines(World& w, Ship& s) {
    const Ship* st = w.ship(takeObjective);
    if (!st || !st->alive() || st->side == side_ || stationGunsUp(w)) return false;
    bool transport = s.cls->tier == Tier::Auxiliary;
    double d = dist(s.pos, st->pos);
    if (!transport && d > 60) return false;   // big ships land their detachment only if they are already close
    if (!st->coast.empty() && w.coastCovers(*st, st->pos + (s.pos - st->pos) * (20 / std::max(20.0, d)))) {   // a coast battery covers the way in: wait outside its reach
        if (!transport) return false;
        const double hold = st->cls->coast.range_km + 8; Vec2 spot = st->pos + (s.pos - st->pos) * (hold / std::max(1.0, d));
        if (d > hold - 3 && d < hold + 6) { if (s.order.kind != ShipOrder::None) w.orderMove(s.id, s.pos); return true; }
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, spot) > 5) w.orderMove(s.id, spot);
        return true;
    }
    if (d <= w.db().tuning.land_km + st->cls->radius_km) { w.orderLand(s.id, st->id); return true; }
    if (s.order.kind != ShipOrder::Move || dist(s.order.dest, st->pos) > 1) w.orderMove(s.id, st->pos);
    if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
    return true;
}

void AIController::runConvoy(World& w, Ship& s) {
    const Ship* st = w.ship(s.convoyTo);
    if (s.delivered || !st || !st->alive()) {
        if (dist(s.pos, s.convoyHome) < 25) { w.orderJump(s.id); return; }
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, s.convoyHome) > 1) { w.orderMove(s.id, s.convoyHome); if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank); }
        return;
    }
    if (s.cargoFighters > 0 || s.cls->supply > 0) {   // the cargo ship heads straight in at best speed
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, st->pos) > 1) { w.orderMove(s.id, st->pos); if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank); }
        return;
    }
    // escort: stay with the cargo ship; turn on anything that comes within 30 km of it
    const Ship* lead = nullptr;
    for (auto& o : w.ships) if (o.alive() && o.side == s.side && o.convoyTo == s.convoyTo && !o.delivered && (o.cargoFighters > 0 || o.cls->supply > 0) && (!lead || dist(o.pos, s.pos) < dist(lead->pos, s.pos))) lead = &o;
    if (!lead) { if (s.order.kind != ShipOrder::Move || dist(s.order.dest, st->pos) > 1) w.orderMove(s.id, st->pos); return; }
    int threat = -1; double td = 30;
    for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && c.best >= ContactLevel::Contact && w.time() - c.lastSeen < 300) { double d = dist(c.estPos, lead->pos); if (d < td) { td = d; threat = id; } }
    if (threat >= 0) { attackIfNew(w, s, threat); return; }
    if (s.order.kind != ShipOrder::Follow || s.order.target != lead->id) w.orderFollow(s.id, lead->id, 3);
    if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
}

void AIController::attackIfNew(World& w, Ship& s, int target) {
    if (s.order.kind == ShipOrder::Attack && s.order.target == target) return;
    w.orderAttack(s.id, target);
}

// ---------------------------------------------------------------- doctrine level 2
static bool gunsCanHurt(const Ship& s, const Ship& t) { return s.cls->gun.present() && s.cls->gun.damage >= t.cls->shield_threshold; }

int AIController::focusTarget(World& w, const Ship& s, double maxKm) {
    // pick the target the whole side should pile onto: one we can hurt, already hurt, valuable, close
    std::vector<int> friendsOn; bool counted = false;   // targets our ships are attacking; gathered only if some contact passes the checks
    auto friendsAt = [&](int id) {
        if (!counted) { counted = true; for (auto& o : w.ships) if (o.side == side_ && o.order.kind == ShipOrder::Attack && o.alive()) friendsOn.push_back(o.order.target); }
        return int(std::count(friendsOn.begin(), friendsOn.end(), id)); };
    int best = -1; double bs = -1e18;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || c.best < ContactLevel::Contact || w.time() - c.lastSeen > 900) continue;
        double d = dist(s.pos, c.estPos); if (d > maxKm) continue;
        const Ship* t = w.ship(id); if (!t) continue;
        bool canHurt = gunsCanHurt(s, *t) || (s.torpsLeft > 0);
        if (s.cls->bays == 0 && outsideHold(w, c.estPos)) continue;
        if (plan > 0 && holdOff(w)) { const Ship* st = enemyStation(w); if (st && dist(c.estPos, st->pos) < 45) continue; }
        double score = -d * 0.5 + targetValue(t->cls) * 25 + friendsAt(id) * 30 + (id == takeObjective ? 300 : 0);
        if (c.best >= ContactLevel::Identified) score += (1 - t->hull / t->cls->hull) * 120 + (t->shield <= 0 ? 60 : 0);
        if (!canHurt) score -= 400;
        if (score > bs) { bs = score; best = id; }
    }
    return best;
}

bool AIController::nurseDamaged(World& w, Ship& s) {
    if (s.hull > 0.3 * s.cls->hull || s.cls->can_cloak) return false;
    // nearest known enemy gun ship
    double nd = 1e18; Vec2 from;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || w.time() - c.lastSeen > 300) continue;
        const Ship* t = w.ship(id); if (!t || !t->cls->gun.present()) continue;
        double d = dist(c.estPos, s.pos); if (d < nd) { nd = d; from = c.estPos; }
    }
    if (nd > 60) return false;
    Vec2 away = s.pos + (s.pos - from) * (40.0 / std::max(1.0, nd));
    if (s.order.kind != ShipOrder::Move || dist(s.order.dest, away) > 10) w.orderMove(s.id, away);
    if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
    if (!s.evade) w.orderEvade(s.id, true);
    return true;
}

// ---------------------------------------------------------------- commander hunches (Jared 2026-12-19)
// A hidden roll on the commander's own dice: right hunches for a commander above regular, wrong ones below.
bool AIController::hunchRoll(World& w, bool right) {
    if (!hunchSeeded_) { hunchRng_ = Rng(w.seed * 1000003ull + 7919ull * uint64_t(side_ + 1)); hunchSeeded_ = true; }
    double x = w.cmdX(side_), p = right ? w.db().tuning.hunch_skill * x : w.db().tuning.hunch_wrong * -x;
    return p > 0 && hunchRng_.chance(std::min(1.0, p));
}

void AIController::hunches(World& w) {
    const auto& T = w.db().tuning; double now = w.time();
    const double x = w.cmdX(side_);
    if (x == 0) return;   // a regular commander goes by the book
    if (fleetPts_ < 0) { fleetPts_ = 0; for (auto& o : w.ships) if (o.alive() && o.side == side_ && !o.cls->station) fleetPts_ += o.cls->cost; }
    int seenPts = 0; bool fresh = false;
    for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 1800) if (const Ship* t = w.ship(id)) {
        seenPts += cl(t, id)->cost; lastEnemyT_ = std::max(lastEnemyT_, c.lastSeen);
        if (!hunchSeen_.count(id)) { hunchSeen_.insert(id); fresh = true; }
    }
    // "Too small: this is probably a distraction." Weighed again each time a new enemy ship is reported.
    if (T.hunch_distract > 0 && holdObjective >= 0 && fresh) {
        const bool small = seenPts < T.hunch_small_frac * std::max(1, fleetPts_);
        bool felt = false;
        if (small && x > 0 && hunchRoll(w, true)) { felt = true; ++hunchesRight; hunchLog.push_back({now, "Too small a force for a real attack. This is a distraction: where is the main force?"}); w.staffNote(side_, T.hunch_distract >= 2 ? "@hunch_find_main|#Too small a force for a real attack, sir. That's the decoy. Recommend we find their main force." : "@hunch_distract|#Too small a force for a real attack, sir. I think it's a distraction. Recommend we hold the deck home."); }
        else if (!small && x < 0 && hunchRoll(w, false)) { felt = true; ++hunchesWrong; hunchLog.push_back({now, T.hunch_distract >= 2 ? "That's only a feint. Find their main force." : "That's only a feint. Hold the deck home."}); w.staffNote(side_, T.hunch_distract >= 2 ? "@hunch_find_main|#Too small a force for a real attack, sir. That's the decoy. Recommend we find their main force." : "@hunch_distract|#Too small a force for a real attack, sir. I think it's a distraction. Recommend we hold the deck home."); }   // a wrong hunch sounds just as sure
        else if (x < 0 && small && distraction_) { distraction_ = false; }   // a green commander drops a wary mood at the next report
        if (felt) { distraction_ = true; distractionUntil_ = now + 3600; }
        else if (x > 0 && !small) distraction_ = false;   // the real force is in sight: strike
    }
    if (distraction_ && now > distractionUntil_) distraction_ = false;
    // Gut roll on each new ship report: a veteran may feel a wrong report is wrong (and sometimes read it right);
    // a green commander may doubt a good one. Only the roll touches the truth; the AI acts on the result.
    if (T.hunch_doubt > 0) for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && c.cls && !doubtSeen_.count(id)) if (const Ship* t = w.ship(id)) {
        doubtSeen_.insert(id);
        const bool wrongReport = c.cls != t->cls;
        if (x > 0 && wrongReport && hunchRoll(w, true)) {
            ++hunchesRight;
            if (hunchRng_.chance(0.5)) { guessCls_[id] = t->cls; hunchLog.push_back({now, "That's no " + c.cls->name + ". Look at how it moves: it's a " + t->cls->name + "."}); w.staffNote(side_, "@hunch_read|target=" + c.desig + "|class=" + lowerStr(c.cls->name) + "|a_class=" + aName(c.cls->name) + "|real=" + lowerStr(t->cls->name) + "|a_real=" + aName(t->cls->name) + "|#" + c.desig + " doesn't move like " + aName(c.cls->name) + ", sir. I'd say it's " + aName(t->cls->name) + "."); }
            else { doubted_[id] = now + 1800; hunchLog.push_back({now, "That " + c.cls->name + " report doesn't add up. Confirm it before we commit."}); w.staffNote(side_, "@hunch_doubt|target=" + c.desig + "|class=" + lowerStr(c.cls->name) + "|a_class=" + aName(c.cls->name) + "|#The report on " + c.desig + " doesn't add up, sir. Reported as " + lowerStr(c.cls->name) + "? Recommend we confirm before we commit."); }
        } else if (x < 0 && !wrongReport && hunchRoll(w, false)) {
            ++hunchesWrong; doubted_[id] = now + 1800; hunchLog.push_back({now, "I don't trust that " + c.cls->name + " report. Confirm it first."}); w.staffNote(side_, "@hunch_doubt|target=" + c.desig + "|class=" + lowerStr(c.cls->name) + "|a_class=" + aName(c.cls->name) + "|#The report on " + c.desig + " doesn't add up, sir. Reported as " + lowerStr(c.cls->name) + "? Recommend we confirm before we commit.");
        }
    }
    // "It's been too quiet." Once per quiet spell; a new sighting ends it.
    if (T.hunch_quiet > 0 && x > 0) {
        if (now - lastEnemyT_ < T.hunch_quiet_s) { alert_ = false; quietRolled_ = false; }
        else if (!quietRolled_ && now > T.hunch_quiet_s) {
            quietRolled_ = true;
            if (hunchRoll(w, true)) { alert_ = true; ++hunchesRight; hunchLog.push_back({now, "It's been too quiet. They're coming: more fighters up, scouts down the approach."}); w.staffNote(side_, "@hunch_quiet|#It's been quiet too long, sir. I don't like it. Recommend more fighters up and scouts down the approach."); }
        }
    }
}

void AIController::trackRaids(World& w) {
    for (auto& [id, c] : plot_.air()) {
        if (c.kind != ObjKind::Air || c.gone || raidSeen_.count(id)) continue;
        double v = std::sqrt(c.estVel.x * c.estVel.x + c.estVel.y * c.estVel.y);
        if (v < 1e-4) continue;   // need a heading to back-track
        raidSeen_.insert(id);
        raidGuess_ = c.estPos - c.estVel * (150.0 / v); haveRaidGuess_ = true;
    }
    // a known enemy carrier beats any guess
    for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone) if (auto t = w.ship(id)) if (cl(t, id)->bays > 0 && c.best >= ContactLevel::Contact) { raidGuess_ = c.estPos; haveRaidGuess_ = true; }
}

void AIController::runShade2(World& w, Ship& s) {
    double now = w.time();
    auto& sd = w.sides[side_];
    const TorpClass* tc = w.db().torp(s.cls->torp_type);
    double trange = tc ? tc->range_km : 30;
    // nearest known enemy ship, and nearest one that can ping
    double nearest = 1e18, nearPinger = 1e18; Vec2 nearPos, pingerPos;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 900) continue;
        const Ship* t = w.ship(id); if (!t) continue;
        double d = dist(c.estPos, s.pos);
        if (d < nearest) { nearest = d; nearPos = c.estPos; }
        if (cl(t, id)->ping_km > 0 && d < nearPinger) { nearPinger = d; pingerPos = c.estPos; }
    }
    // battery: recharge only when nobody is near
    if (!s.cloaked) {
        if (nearest < 100 && s.battery_s > 60) w.orderCloak(s.id, true);
        else if (s.battery_s >= s.cls->cloak_battery_min * 60 * 0.9) w.orderCloak(s.id, true);
        else { if (s.speedSet != SpeedSet::Stop) w.orderStop(s.id); return; }
    } else if (nearest > 110 && s.battery_s < s.cls->cloak_battery_min * 60 * 0.35) { w.orderCloak(s.id, false); w.orderStop(s.id); return; }
    if (s.speedSet != SpeedSet::Quiet && s.speedSet != SpeedSet::Stop) w.orderSpeed(s.id, SpeedSet::Quiet);
    // out of torpedoes: go home
    if (s.torpsLeft <= 0) {
        if (s.order.kind != ShipOrder::Retreat) w.orderRetreat(s.id);
        if (s.cloaked && nearest > 50 && s.battery_s < s.cls->cloak_battery_min * 60 * 0.2) w.orderCloak(s.id, false);
        return;
    }
    // with no pinging escorts about, close right in; with them, fire from long range
    double fireAt = nearPinger > 1e17 ? 0.3 : 0.8, standAt = nearPinger > 1e17 ? 0.28 : 0.75;
    // keep clear of anything that can ping us
    if (nearPinger < 18) {
        Vec2 away = s.pos + (s.pos - pingerPos) * (30.0 / std::max(1.0, nearPinger));
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, away) > 8) w.orderMove(s.id, away);
        return;
    }
    if (withdrawUntil_[s.id] > now) { if (s.order.kind != ShipOrder::Move || dist(s.order.dest, withdrawTo_[s.id]) > 1) w.orderMove(s.id, withdrawTo_[s.id]); return; }
    int tgt = bestTarget(w, s, 400, true);
    if (tgt < 0) {
        // nothing on the plot: creep along the search line
        if (s.order.kind == ShipOrder::None || s.order.kind == ShipOrder::Attack || dist(s.pos, s.order.dest) < 3) w.orderMove(s.id, s.pos + sd.searchDir * 40);
        return;
    }
    const Contact* c = w.contact(side_, tgt);
    double d = dist(s.pos, c->estPos);
    if (d <= trange * fireAt && now >= s.torpReadyT) {
        w.orderTorps(s.id, tgt, s.cls->torp_tubes);
        // slip away sideways, then come back for the next spread
        Vec2 rel = s.pos - c->estPos; Vec2 side(-rel.y, rel.x);
        double L = std::sqrt(side.x * side.x + side.y * side.y); if (L < 1e-6) side = Vec2(0, 1), L = 1;
        withdrawTo_[s.id] = s.pos + side * (20.0 / L) + rel * (30.0 / std::max(1.0, d));
        withdrawUntil_[s.id] = now + std::max(240.0, s.cls->torp_reload_s);
        w.orderMove(s.id, withdrawTo_[s.id]);
        return;
    }
    // approach to firing range, from the side away from the escorts' pingers
    Vec2 dirIn = s.pos - c->estPos; double L = std::sqrt(dirIn.x * dirIn.x + dirIn.y * dirIn.y); if (L < 1e-6) { dirIn = Vec2(1, 0); L = 1; }
    if (nearPinger < 1e17) { Vec2 fromPinger = c->estPos - pingerPos; double P = std::sqrt(fromPinger.x * fromPinger.x + fromPinger.y * fromPinger.y); if (P > 1e-6) dirIn = dirIn * (1.0 / L) + fromPinger * (1.0 / P), L = std::sqrt(dirIn.x * dirIn.x + dirIn.y * dirIn.y); }
    Vec2 spot = c->estPos + dirIn * (trange * standAt / std::max(1e-6, L));
    if (s.order.kind != ShipOrder::Move || dist(s.order.dest, spot) > 4) w.orderMove(s.id, spot);
}

bool AIController::finishCarrier(World& w, Ship& s) {
    if (s.torpsLeft <= 0 || s.cls->bays > 0 || s.cls->can_cloak || isAAEscort(s)) return false;
    // our own carriers must be out of bombers (aboard and aloft), or we have none
    for (auto& o : w.ships) if (o.side == side_ && o.cls->bays > 0 && o.alive()) for (auto& [k, n] : o.hangar) if (n > 0 && (k == "bomber" || k == "heavy_bomber")) return false;
    for (int i : w.liveSquadsRef()) { auto& q = w.squads[size_t(i)]; if (q.alive() && q.side == side_ && (q.cls->key == "bomber" || q.cls->key == "heavy_bomber") && q.count > 0) return false; }
    int best = -1; double bd = 200;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || w.time() - c.lastSeen > 1200) continue;
        const Ship* t = w.ship(id); if (!t || cl(t, id)->bays <= 0 || c.best < ContactLevel::Contact) continue;
        // don't run torpedo boats into a battle line
        bool guarded = false;
        for (auto& [id2, c2] : plot_.ships()) if (c2.kind == ObjKind::Ship && !c2.gone) if (auto g = w.ship(id2)) if (cl(g, id2)->tier <= Tier::Capital && cl(g, id2)->bays == 0 && dist(c2.estPos, c.estPos) < 40) guarded = true;
        if (guarded) continue;
        double d = dist(c.estPos, s.pos); if (d < bd) { bd = d; best = id; }
    }
    if (best < 0) return false;
    attackIfNew(w, s, best);
    if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
    const TorpClass* tc = w.db().torp(s.cls->torp_type);
    if (tc && dist(w.contact(side_, best)->estPos, s.pos) <= tc->range_km * 0.55 && w.time() >= s.torpReadyT) w.orderTorps(s.id, best, s.cls->torp_tubes);
    return true;
}

void AIController::update(World& w) {
    if (!enabled) return;
    double now = w.time();
    bool fleetTurn = now >= nextT_;
    if (fleetTurn) nextT_ = now + 5;
    if (fleetTurn || !plotBuilt_) { rebuildPlot(w); plotBuilt_ = true; }
    if (fleetTurn && w.db().tuning.strike_coord > 0) {   // what the whole fleet already has in the air against each target
        committed_.clear();
        for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.mission == Mission::Strike && q.target >= 0 && q.cls && (q.cls->role == CraftRole::Bomber || q.cls->role == CraftRole::HeavyBomber)) committed_[q.target] += q.count;
    }
    auto& sd = w.sides[side_];
    if (fleetTurn && plan == 6) overext_ = overextended(w);
    if (fleetTurn && plan == 7 && !assaultGo_) assaultCheck(w);
    // Planned air ops: a strike whose target runs under the station's working AA turns back (with its escorts)
    // instead of flying into the umbrella. Plan 4 strikes the station itself and accepts that.
    if (fleetTurn && plan > 0 && plan != 4 && stationGunsUp(w)) if (const Ship* st = enemyStation(w)) {
        std::set<int> abort;
        for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.mission == Mission::Strike && q.target >= 0 && q.target != takeObjective) {
            const Contact* c = w.contact(side_, q.target);
                    if (c && !c->gone && dist(c->estPos, st->pos) < st->cls->aa_range_km + 12) abort.insert(q.groupTag ? q.groupTag : -q.id);
        }
        for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.mission != Mission::Return && q.mission != Mission::CAP && q.mission != Mission::Scout && (abort.count(q.groupTag ? q.groupTag : -q.id))) w.orderRecall(q.id);
    }
    // Withdraw when badly beaten and the enemy still looks strong.
    int mine = fleetTurn ? w.sidePoints(side_, true) : 0;
    int seenEnemy = 0;
    if (fleetTurn) for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone) if (auto t = w.ship(id)) seenEnemy += cl(t, id)->cost;
    if (fleetTurn && has(HuntRaids)) trackRaids(w);
    if (fleetTurn && experienced(w)) { if (!picketsSet_) postPickets(w); vectorFighters(w); }
    if (fleetTurn && w.db().tuning.regroup > 0 && takeObjective >= 0) regroupCheck(w);
    if (fleetTurn && w.db().tuning.vet_cover > 0 && holdObjective >= 0 && experienced(w)) coverStation(w);
    if (fleetTurn && w.db().tuning.hunch_skill > 0) hunches(w);
    if (fleetTurn && !sd.retreating && sd.startPoints > 0 && mine < sd.startPoints * (temper == Aggressive ? 0.25 : temper == Cautious ? 0.5 : 0.35) && seenEnemy > mine) {
        sd.retreating = true;
    }
    for (size_t i = 0; i < w.ships.size(); ++i) {
        Ship& s = w.ships[i];
        if (!s.alive() || s.side != side_ || s.jumping) continue;
        // each captain re-thinks on its own clock: 5 s for an average crew, faster for good ones
        auto it = nextThink_.find(s.id);
        if (it != nextThink_.end() && now < it->second) continue;
        nextThink_[s.id] = now + w.db().tuning.reaction_base_s * w.db().tuning.sk(w.db().tuning.reaction, w.crewSkill(s.side, s.skill));
        // carriers run their own flight deck: the job you gave them is carried out even right after an order
        if (s.cls->bays > 0 && s.airTask != int(AirTask::None)) runAirTask(w, s);
        if (isManual(s.id, now)) { selfPreservation(w, s); continue; }
        if (sd.retreating) { w.orderJump(s.id); continue; }
        if (s.convoyTo >= 0) { runConvoy(w, s); continue; }
        if (pickets_.count(s.id) && runPicket(w, s)) continue;
        if (s.marinesLeft > 0 && takeObjective >= 0 && runMarines(w, s)) continue;
        if (rgPhase_ && regroupShip(w, s)) continue;
        if (doctrineHunt(w, s)) continue;
        // card 9: an experienced attacker's destroyers go after enemy pickets they come near
        const bool hunter = takeObjective >= 0 && experienced(w) && s.cls->tier == Tier::Destroyer && s.cls->bays == 0 && s.cls->arm_count == 0 && s.cls->jam_km <= 0 && !isAAEscort(s);
        bool screening = false;   // destroyers screening our carriers stay with them: hunting leaves the carriers open
        if (hunter) for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.cls->bays > 0 && o.cls->flank_kmh > 0 && !decoy.count(o.id) && dist(o.pos, s.pos) < 40) screening = true;
        if (hunter && !screening) {
            int prey = -1; double pd = w.db().tuning.hunt_ship_km;
            for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 300) if (const Ship* t = w.ship(id)) if (picketClass(*t)) { double d = dist(c.estPos, s.pos); if (d < pd) { pd = d; prey = id; } }
            if (prey >= 0) { attackIfNew(w, s, prey); if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank); continue; }
        }
        if (const Group* g = w.group(s.unit)) if (g->alive && g->order.kind != GroupOrder::None) {
            bool shotAt = now - s.underFireReportT < 90 || now - s.lastHitT < 90;
            if (shotAt && !s.evade && !s.cloaked) w.orderEvade(s.id, true);
            runGroupMember(w, s, *g);
            continue;
        }
        // evasive steering while under long-range fire
        bool shotAt = now - s.underFireReportT < 90 || now - s.lastHitT < 90;
        if (shotAt && !s.evade && !s.cloaked) w.orderEvade(s.id, true);
        else if (!shotAt && s.evade && now - s.underFireReportT > 240) w.orderEvade(s.id, false);
        if (has(Nurse) && nurseDamaged(w, s)) continue;
        if (goRearm(w, s)) continue;
        if (keepWithCarriers(w, s)) continue;
        if ((plan == 3 || plan == 6) && decoy.count(s.id) && s.cls->bays == 0 && advanceDecoy(w, s)) continue;
        if (plan > 0 && takeObjective >= 0 && (s.cls->bays > 0 || plan == 7)) { if (const Ship* st = enemyStation(w)) w.ship(st->id)->aimPart = aimFor(w, *st, plan == 4 || plan == 6 || plan == 7 ? nextPart(*st, {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores}) : nextPart(*st, {Comp::Guns, Comp::Stores, Comp::Bays, Comp::ShieldGen})); }
        if (s.cls->bays > 0) { if (s.airTask == int(AirTask::None)) runCarrier(w, s); else carrierKeepClear(w, s); }
        else if (s.cls->arm_count > 0) runArmShip(w, s);
        else if (s.cls->can_cloak) { if (has(ShadeStandoff)) runShade2(w, s); else runShade(w, s); }
        else if (has(FinishCarrier) && finishCarrier(w, s)) {}
        else if (isAAEscort(s) || (!s.cls->gun.present() && s.cls->torp_count == 0)) runEscort(w, s);
        else if (s.cls->torp_count > 0 && s.cls->tier >= Tier::Destroyer) runTorpShip(w, s);
        else runGunShip(w, s);
    }
}

void AIController::runCarrier(World& w, Ship& s) {
    double now = w.time();
    auto& sd = w.sides[side_];
    int capUp = 0, strikeUp = 0, scoutUp = 0;
    for (int qi : w.liveSquadsRef()) { auto& q = w.squads[size_t(qi)];
        if (!q.alive() || q.side != side_ || q.home != s.id) continue;
        if (q.mission == Mission::CAP) capUp += q.count;
        if (q.mission == Mission::Strike || q.mission == Mission::Escort) strikeUp += q.count;
        if (q.mission == Mission::Scout) scoutUp += q.count;
    }
    bool queued = !s.launchQ.empty();
    auto aboard = [&](const std::string& k) { auto it = s.hangar.find(k); return it == s.hangar.end() ? 0 : it->second; };
    // 1. combat air patrol
    if (capUp == 0 && !queued) {
        int n = 0;
        if (aboard("interceptor") > 0) { w.orderLaunch(s.id, "interceptor", std::min(8, aboard("interceptor")), Mission::CAP, -1, {}, s.id); n++; }
        if (aboard("multirole") > 8) { w.orderLaunch(s.id, "multirole", 8, Mission::CAP, -1, {}, s.id); n++; }
        if (n) return;
    }
    if (alert_ && !queued && capUp > 0 && capUp < 16 && aboard("multirole") > 16) { w.orderLaunch(s.id, "multirole", 8, Mission::CAP, -1, {}, s.id); return; }   // hunch "too quiet": more cover up
    if (alert_ && !queued && scoutUp == 0 && aboard("scout") > 0 && now - lastHunchScoutT_ > 1800) {
        lastHunchScoutT_ = now;   // ... and look down the likely approach
        Vec2 p = s.pos + headingVec(bearingDeg({0, 0}, sd.searchDir)) * 300;
        w.orderLaunch(s.id, "scout", std::min(2, aboard("scout")), Mission::Scout, -1, p, -1); return;
    }
    // 2. strike the best known target within reach
    double reach = 350;
    int tgt = bestTarget(w, s, reach, true);
    const auto& FT = w.db().tuning;
    // fleet battles: until the enemy carriers are found (or deck_reserve_h has passed), a share of the fleet's carriers holds
    // its whole deck back, and the rest strike only capital ships (Japanese doctrine 1942: half in one package, half held back).
    // Whole decks, not half decks: a lone carrier still strikes with everything (half a deck can't break a screened battleship).
    const bool reserveDeck = FT.deck_reserve > 0 && openSpace() && !enemyCarriersKnown(w) && now < FT.deck_reserve_h * 3600;
    if (reserveDeck) {
        std::vector<int> cvs; for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.cls->carrier && o.cls->flank_kmh > 0) cvs.push_back(o.id);
        int k = int(std::find(cvs.begin(), cvs.end(), s.id) - cvs.begin()), held = int(cvs.size() * FT.deck_reserve);
        if (k >= int(cvs.size()) - held) tgt = -1;   // a reserve carrier: its deck waits for the enemy carriers
        if (tgt >= 0) { const Ship* rt = w.ship(tgt); if (!rt || !(cl(rt, tgt)->carrier || cl(rt, tgt)->tier <= Tier::Capital)) tgt = -1; }
    }
    const bool expert = experienced(w);
    // hunch "too small, probably a distraction", sharpened (Jared 2026-12-19): "that's the decoy, so where's the main force?"
    // Strike a carrier or battleship if one is on the plot; otherwise send scouts off the decoy's bearing to find it.
    if (distraction_ && holdObjective >= 0 && w.db().tuning.hunch_distract >= 2) {
        int cap = -1; double cd = reach;
        for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone) if (const Ship* t = w.ship(id)) {
            const ShipClass* k = cl(t, id); if (!(k->carrier || k->abbrev == "BB") || k->station) continue;
            if (auto dt = doubted_.find(id); dt != doubted_.end() && dt->second > now) continue;
            if (double d = dist(c.estPos, s.pos); d < cd) { cd = d; cap = id; }
        }
        if (cap >= 0) tgt = cap;
        else if (!queued && scoutUp == 0 && aboard("scout") > 0 && now - lastHunchScoutT_ > 1800) {
            lastHunchScoutT_ = now;
            double axis = bearingDeg({0, 0}, sd.searchDir), off = 40;
            if (tgt >= 0) if (const Contact* dc = w.contact(side_, tgt)) off = normDeg(bearingDeg(s.pos, dc->estPos) - axis) > 180 ? 40 : -40;   // the side away from the decoy
            w.orderLaunch(s.id, "scout", std::min(2, aboard("scout")), Mission::Scout, -1, s.pos + headingVec(normDeg(axis + off)) * 300, -1); return;
        }
    }
    // hunch "too small, probably a distraction": the deck stays home for anything outside the hold radius
    if (distraction_ && holdObjective >= 0 && tgt >= 0 && w.db().tuning.hunch_distract < 2) if (const Contact* hc = w.contact(side_, tgt)) if (outsideHold(w, hc->estPos)) {
        const Ship* ht = w.ship(tgt); if (!(ht && cl(ht, tgt)->bays >= 4 && cl(ht, tgt)->flank_kmh > 0)) tgt = -1;   // a fleet carrier is never the distraction
    }
    // strike leash (Jared 2026-12-19): an experienced commander's bombers only go at contacts close to home, unless it is a known carrier
    if (expert && tgt >= 0 && w.db().tuning.strike_leash_km > 0) {
        const Contact* lc = w.contact(side_, tgt); const Ship* lt = w.ship(tgt);
        if (lc && !(lt && cl(lt, tgt)->carrier && lc->best >= ContactLevel::Identified) && dist(lc->estPos, s.pos) > w.db().tuning.strike_leash_km)
            tgt = bestTarget(w, s, w.db().tuning.strike_leash_km, true);
    }
    // card 5: an experienced attacker strikes a carrier that is about to recover its raid (bay shield down)
    bool windowStrike = false;
    if (expert && takeObjective >= 0) { int bw = bayWindowTarget(w); if (bw >= 0) { const Contact* bc = w.contact(side_, bw); if (bc && dist(bc->estPos, s.pos) < reach) { tgt = bw; windowStrike = true; } } }
    // card 9: an experienced attacker clears the enemy's picket screen first, with small strikes
    if (expert && takeObjective >= 0 && !windowStrike && !queued && strikeUp == 0) {
        int ht = huntTarget(w, s);
        // fighters only: bombers spent on pickets were missing from the main blow and delayed it (tested 2026-12-19)
        if (ht >= 0 && now - lastStrikeT_[s.id] > 600 && aboard("multirole") >= 16) {
            int tag = 1000 * (side_ + 1) + groupTag_++;
            w.orderLaunch(s.id, "multirole", 8, Mission::Strike, ht, {}, -1, tag);
            huntedT_[ht] = now; lastStrikeT_[s.id] = now; return;
        }
    }
    const Contact* tc = tgt >= 0 ? w.contact(side_, tgt) : nullptr;
    if (!initialBombers_.count(s.id)) initialBombers_[s.id] = aboard("bomber") + aboard("heavy_bomber");
    bool deckReady = true;
    if (has(MassStrike)) {
        // doctrine: one big coordinated strike, not a trickle. Wait for the last wave to land and rearm.
        int aloft = 0; for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.home == s.id && q.mission != Mission::CAP && q.mission != Mission::Scout) aloft += q.count;
        int b = aboard("bomber") + aboard("heavy_bomber");
        deckReady = aloft == 0 && (b * 2 >= initialBombers_[s.id] || b >= 6);
    }
    if (holdStrikes(w, s) && !windowStrike) deckReady = false;
    if (rgPhase_ == 1) { tgt = -1; tc = nullptr; }   // regroup: no strikes while pulling back and rearming
    if (rgPhase_ == 2 && takeObjective >= 0) { tgt = takeObjective; tc = w.contact(side_, tgt); deckReady = aboard("bomber") + aboard("heavy_bomber") > 0; }   // the push: everything at the station
    if (windowStrike && strikeUp == 0 && aboard("bomber") + aboard("heavy_bomber") >= 4) deckReady = true;
    if (deckReady && tgt >= 0 && tc && !tc->lost && strikeUp == 0 && !queued && now - lastStrikeT_[s.id] > 300) {
        int tag = 1000 * (side_ + 1) + groupTag_++;
        int bombers = aboard("bomber") + aboard("heavy_bomber");
        if (bombers > 0 && now - lastWaveT_ > 1800) { ++waves; lastWaveT_ = now; }
        // card 4: an experienced defender doesn't throw the whole deck at what may be bait (no enemy carriers found yet,
        // target not a carrier and not threatening the station): half the bombers go, the rest wait
        const Ship* tship = w.ship(tgt);
        bool maybeBait = expert && holdObjective >= 0 && !enemyCarriersKnown(w) && tship && !cl(tship, tgt)->carrier && outsideHold(w, tc->estPos);
        const double keepF = expert ? std::clamp(w.db().tuning.strike_keep_frac, 0.0, 0.9) : 0;   // strike leash: a share of the bombers stays aboard
        if (bombers > 0) {
            int nb = maybeBait ? std::max(1, aboard("bomber") / 2) : keepF > 0 ? std::max(1, int(aboard("bomber") * (1 - keepF))) : 0;
            int nh = maybeBait ? std::max(1, aboard("heavy_bomber") / 2) : 0;
            if (FT.strike_coord > 0) {   // tell the rest of the fleet what is on its way, and send no more than the cap
                int room = strikeCap(w, tgt) - committed_[tgt];
                int sendB = nb > 0 ? std::min(nb, aboard("bomber")) : aboard("bomber"), sendH = nh > 0 ? std::min(nh, aboard("heavy_bomber")) : aboard("heavy_bomber");
                if (sendH > room) sendH = std::max(room, 1); room -= sendH; if (sendB > room) sendB = std::max(room, 1);
                if (aboard("heavy_bomber")) nh = sendH; if (aboard("bomber")) nb = sendB;
                committed_[tgt] += (aboard("heavy_bomber") ? sendH : 0) + (aboard("bomber") ? sendB : 0);
            }
            if (aboard("heavy_bomber")) w.orderLaunch(s.id, "heavy_bomber", nh, Mission::Strike, tgt, {}, -1, tag);
            if (aboard("bomber")) w.orderLaunch(s.id, "bomber", nb, Mission::Strike, tgt, {}, -1, tag);
            int keep = homeGuard ? 16 : has(MassStrike) && capUp > 0 ? 0 : 8;
            if (expert && holdObjective >= 0) keep = std::max(keep, int(w.db().tuning.reserve_fighters));   // a defender keeps a home reserve; an attacker's strikes need every escort (tested 2026-12-19)   // card 4: experienced commanders keep a reserve
            int mr = aboard("multirole") - keep;   // mass strike: every spare fighter escorts
            if (mr > 0) w.orderLaunch(s.id, "multirole", mr, Mission::Escort, -1, {}, -1, tag);
            if (aboard("superiority")) w.orderLaunch(s.id, "superiority", 0, Mission::Escort, -1, {}, -1, tag);
            lastStrikeT_[s.id] = now;
        } else if (aboard("multirole") > 8) {
            const Ship* t = w.ship(tgt);
            if (t && cl(t, tgt)->tier >= Tier::Destroyer) { w.orderLaunch(s.id, "multirole", aboard("multirole") - 8, Mission::Strike, tgt, {}, -1, tag); lastStrikeT_[s.id] = now; }
        }
    }
    // 3. scouting: keep looking until the enemy carriers are tracked (knowing other ships is not enough).
    // Search where carriers were last seen, else where raids came from, else fan out along the search direction.
    bool carrierTracked = false; double lastCvT = -1; Vec2 lastCv;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone) continue;
        const Ship* t = w.ship(id); if (!t || !cl(t, id)->carrier || cl(t, id)->flank_kmh <= 0) continue;
        if (now - c.lastSeen < 600) carrierTracked = true;
        if (c.lastSeen > lastCvT) { lastCvT = c.lastSeen; lastCv = c.estPos; }
    }
    // fleet search (WWII: dedicated searches in sectors, flown in two waves): each carrier owns a sector of the fan;
    // with search_waves the second half of the carriers flies the same sectors one wave later
    const bool fleetSearch = FT.fleet_search > 0 && openSpace();
    int sector = 0, sectors = 1; bool secondWave = false;
    if (fleetSearch) {
        std::vector<int> cvs; for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.cls->carrier && o.cls->flank_kmh > 0) cvs.push_back(o.id);
        int k = int(std::find(cvs.begin(), cvs.end(), s.id) - cvs.begin()), n = std::max<int>(1, int(cvs.size()));
        sectors = FT.search_waves > 0 ? (n + 1) / 2 : n; sector = k % sectors; secondWave = FT.search_waves > 0 && k >= sectors;
    }
    bool waveReady = !secondWave || now >= FT.search_wave_gap_s;
    if (!carrierTracked && scoutUp == 0 && !queued && aboard("scout") > 0 && waveReady) {
        Vec2 p; const double maxOut = fleetSearch ? FT.fleet_search_km : 350;
        if (lastCvT >= 0) p = lastCv;
        else if (haveRaidGuess_) p = raidGuess_;
        else if (fleetSearch) { double off = sectors > 1 ? (double(sector) / (sectors - 1) - 0.5) * FT.fleet_search_fan_deg : 0;
            p = s.pos + headingVec(normDeg(bearingDeg({0, 0}, sd.searchDir) + off)) * FT.fleet_search_km; }
        else { double fan = ((s.id * 37) % 5 - 2) * 20.0; p = s.pos + headingVec(normDeg(bearingDeg({0, 0}, sd.searchDir) + fan)) * 250; }
        if (dist(p, s.pos) > maxOut) p = s.pos + (p - s.pos) * (maxOut / dist(p, s.pos));
        w.orderLaunch(s.id, "scout", std::min(2, aboard("scout")), Mission::Scout, -1, p, -1);
    }
    if (rgPhase_ == 1) return;   // regroup: the carrier is on its way to the rally point
    carrierKeepClear(w, s);
}

void AIController::carrierKeepClear(World& w, Ship& s) {
    double now = w.time();
    // keep away from enemy gun ships
    bool danger = false;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 600) continue;
        const Ship* t = w.ship(id);
        if (t && cl(t, id)->gun.present() && cl(t, id)->tier <= Tier::Cruiser && dist(c.estPos, s.pos) < 90) danger = true;
    }
    if (danger && s.order.kind != ShipOrder::Retreat) w.orderRetreat(s.id);
    else if (!danger && s.order.kind == ShipOrder::Retreat) w.orderStop(s.id);
    if (danger || s.cls->flank_kmh <= 0) return;
    if (homeGuard && holdObjective >= 0 && holdObjective != s.id) {   // stay home under the station's umbrella
        const Ship* st = w.ship(holdObjective);
        if (st && st->alive()) { double d = dist(s.pos, st->pos);
            if (d > 100) { Vec2 dest = st->pos + (s.pos - st->pos) * (60 / d); if (s.order.kind != ShipOrder::Move || dist(s.order.dest, dest) > 15) w.orderMove(s.id, dest); }
            return; }
    }
    // close to strike range of a known enemy carrier, but no nearer than needed (stay at ~280 km)
    double bestD = 1e18; Vec2 cv;
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 3600) continue;
        const Ship* t = w.ship(id); if (!t || !cl(t, id)->carrier || cl(t, id)->flank_kmh <= 0) continue;
        double d = dist(c.estPos, s.pos); if (d < bestD) { bestD = d; cv = c.estPos; }
    }
    if (bestD > 1e17 && takeObjective >= 0) {   // no enemy carrier known: close on the station instead
        const Contact* oc = w.contact(side_, takeObjective);
        if (oc && !oc->gone) { bestD = dist(oc->estPos, s.pos); cv = oc->estPos; }
    }
    if (bestD > 1e17 && w.db().tuning.fleet_search > 0 && openSpace()) {   // fleet search: no enemy carrier known yet, so go and find them
        Vec2 dest = s.pos + w.sides[side_].searchDir * 60;
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, s.pos) < 20) w.orderMove(s.id, dest);
        if (s.speedSet != SpeedSet::Cruise) w.orderSpeed(s.id, SpeedSet::Cruise);
        return;
    }
    if (bestD < 1e17 && bestD > 320) {
        Vec2 dest = cv + (s.pos - cv) * (280 * temperScale(0.8, 1.2) / bestD);   // card 4: aggressive carriers close in, cautious ones hang back
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, dest) > 30) w.orderMove(s.id, dest);
    } else if (bestD <= 300 && s.order.kind == ShipOrder::Move) w.orderStop(s.id);
}

void AIController::runShade(World& w, Ship& s) {
    double now = w.time();
    if (!s.cloaked) {
        double nearest = 1e18;
        for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 600) nearest = std::min(nearest, dist(c.estPos, s.pos));
        bool threatened = nearest < 110;
        if ((threatened && s.battery_s > 120) || (s.battery_s > 3000 && shadeRunUntil_[s.id] <= now) || (shadeRunUntil_[s.id] <= now && s.battery_s > 600)) {
            w.orderCloak(s.id, true);
            if (threatened && s.battery_s < 1800) { w.orderStop(s.id); return; }
        }
    }
    // never let the battery run flat near the enemy: slip away and recharge far out
    if (s.battery_s < 1800 && s.cloaked) {
        double nearest = 1e18;
        for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 1800) nearest = std::min(nearest, dist(c.estPos, s.pos));
        if (nearest > 120) { w.orderCloak(s.id, false); w.orderStop(s.id); shadeRunUntil_[s.id] = now + 3600; return; } // recharge far from anyone
        // enemy close: lie still and silent until they move off
        if (s.speedSet != SpeedSet::Stop) w.orderStop(s.id);
        shadeRunUntil_[s.id] = now + 600; return;
    }
    if (s.speedSet == SpeedSet::Flank || s.speedSet == SpeedSet::Cruise) w.orderSpeed(s.id, SpeedSet::Quiet);
    if (shadeRunUntil_[s.id] > now) return;
    int tgt = bestTarget(w, s, 300, true);
    if (tgt < 0) return;
    const Contact* c = w.contact(side_, tgt);
    const TorpClass* tc = w.db().torp(s.cls->torp_type);
    double d = dist(s.pos, c->estPos);
    if (tc && s.torpsLeft > 0 && now >= s.torpReadyT && d < tc->range_km * 0.6) {
        w.orderTorps(s.id, tgt, 0);
        // slip away at quiet speed
        w.orderMove(s.id, s.pos + (s.pos - c->estPos) * (15.0 / std::max(1.0, d)));
        w.orderSpeed(s.id, SpeedSet::Quiet);
        shadeRunUntil_[s.id] = now + 400;
        return;
    }
    if (s.torpsLeft == 0) { w.orderRetreat(s.id); w.orderSpeed(s.id, SpeedSet::Quiet); return; }
    attackIfNew(w, s, tgt);
    w.orderSpeed(s.id, SpeedSet::Quiet);
}

void AIController::runEscort(World& w, Ship& s) {
    Ship* cap = nearestCapital(w, s, s.cls->aa_rating >= 1.5);
    // stealth hunting for ships with a ping
    if (s.cls->ping_km > 0) {
        for (auto& [id, c] : plot_.ships()) {
            if (c.kind != ObjKind::Ship || c.gone || w.time() - c.lastSeen > 300) continue;
            const Ship* t = w.ship(id);
            if (!t || !cl(t, id)->can_cloak) continue;
            double d = dist(c.estPos, s.pos);
            if (d < 60) {
                if (d < s.cls->ping_km * 0.8 && w.time() >= s.pingReadyT && w.time() - lastPingT_[s.id] > 90) { w.orderPing(s.id); lastPingT_[s.id] = w.time(); }
                if (s.cls->gun.present() && c.level >= ContactLevel::Contact) attackIfNew(w, s, id);
                else if (dist(s.order.dest, c.estPos) > 2 || s.order.kind != ShipOrder::Move) { w.orderMove(s.id, c.estPos); w.orderSpeed(s.id, SpeedSet::Flank); }
                return;
            }
        }
    }
    if (cap) {
        double want = s.cls->aa_rating >= 1.5 ? 3 : 6;
        if (s.order.kind != ShipOrder::Follow || s.order.target != cap->id) w.orderFollow(s.id, cap->id, want);
    } else if (s.cls->gun.present()) {
        int tgt = bestTarget(w, s, 300, false); if (tgt >= 0) attackIfNew(w, s, tgt);
    }
}

void AIController::runTorpShip(World& w, Ship& s) {
    double now = w.time();
    const TorpClass* tc = w.db().torp(s.cls->torp_type);
    // stealth hunting first
    if (s.cls->ping_km > 0) {
        for (auto& [id, c] : plot_.ships()) {
            if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 300) continue;
            const Ship* t = w.ship(id); if (!t || !cl(t, id)->can_cloak) continue;
            double d = dist(c.estPos, s.pos);
            if (d < 50) {
                if (d < s.cls->ping_km * 0.8 && now >= s.pingReadyT && now - lastPingT_[s.id] > 90) { w.orderPing(s.id); lastPingT_[s.id] = now; }
                attackIfNew(w, s, id); w.orderSpeed(s.id, SpeedSet::Flank);
                return;
            }
        }
    }
    // torpedo attack on big ships in reach
    if (tc && s.torpsLeft > 0 && now >= s.torpReadyT) {
        int tgt = has(FullSpread) ? (has(Focus) ? focusTarget(w, s, tc->range_km * 0.55) : bestTarget(w, s, tc->range_km * 0.55, true)) : bestTarget(w, s, tc->range_km * 0.7, true);
        if (tgt >= 0) {
            const Ship* t = w.ship(tgt);
            // level 2: close in and fire a full spread, so the target can't comb the torpedoes
            if (t && cl(t, tgt)->tier <= Tier::Cruiser) { w.orderTorps(s.id, tgt, has(FullSpread) ? s.cls->torp_tubes : std::max(1, s.cls->torp_tubes / 2)); }
        }
    }
    Ship* cap = nearestCapital(w, s, false);
    int tgt = has(Focus) ? focusTarget(w, s, 120) : bestTarget(w, s, 120, true);
    if (tgt >= 0 && (!cap || dist(w.contact(side_, tgt)->estPos, s.pos) < 60)) { attackIfNew(w, s, tgt); return; }
    if (cap) { if (s.order.kind != ShipOrder::Follow || s.order.target != cap->id) w.orderFollow(s.id, cap->id, 7); return; }
    if (pursueObjective(w, s)) return;
    if (tgt < 0 && s.order.kind == ShipOrder::None) w.orderMove(s.id, s.pos + w.sides[side_].searchDir * 30);
}

// Out of torpedoes, aircraft torpedoes or shells: go alongside the nearest friendly supplier (ammunition ship or
// our station's silos) and wait there until topped up, unless the enemy is close. Rearming only happens in a lull.
bool AIController::goRearm(World& w, Ship& s) {
    const ShipClass* c = s.cls;
    if (c->flank_kmh <= 0 || c->supply > 0 || s.cloaked) return false;
    bool low = (c->air_torps > 0 && s.airTorps < c->air_torps / 4) || (c->torp_count > 0 && s.torpsLeft == 0) || (c->gun.present() && s.salvosLeft < c->gun.salvos / 5);
    bool full = (c->air_torps == 0 || s.airTorps >= c->air_torps * 9 / 10) && s.torpsLeft >= c->torp_count && (!c->gun.present() || s.salvosLeft >= c->gun.salvos * 4 / 5);
    if (low) s.rearming = true; else if (full) s.rearming = false;
    if (!s.rearming) return false;
    for (auto& [id, c] : plot_.ships()) if (w.time() - c.lastSeen < 300 && dist(c.estPos, s.pos) < 50) return false;
    const Ship* best = nullptr; double bd = 1e18;
    for (auto& x : w.ships) {
        if (!x.alive() || x.side != side_ || x.supplyLeft <= 0 || x.id == s.id) continue;
        if (x.cls->station && x.comp[size_t(Comp::Stores)] == CompState::Destroyed) continue;
        double d = dist(x.pos, s.pos); if (d < bd) { bd = d; best = &x; }
    }
    if (!best) { s.rearming = false; return false; }
    if (s.order.kind != ShipOrder::Follow || s.order.target != best->id) w.orderFollow(s.id, best->id, best->cls->radius_km + 4);
    return true;
}

const Ship* AIController::enemyStation(World& w) const {
    if (takeObjective < 0) return nullptr; const Ship* st = w.ship(takeObjective); return st && st->alive() ? st : nullptr;
}
bool AIController::stationGunsUp(World& w) const {
    const Ship* st = enemyStation(w); return st && st->comp[size_t(Comp::Guns)] != CompState::Destroyed;
}
// When the battle line may leave the carriers and go for the station.
bool AIController::lineReleased(World& w) const {
    if (plan == 4) return !stationGunsUp(w);
    if (plan == 6) return !stationGunsUp(w) || !enemyCarriersKnown(w);
    return !enemyCarriersKnown(w);
}
// Plans 2 and 3: the main carriers hold their strikes until the Shades have struck / the enemy has launched at the decoy.
bool AIController::holdStrikes(World& w, const Ship& s) const {
    double now = w.time();
    if (decoy.count(s.id)) return false;
    if (plan == 2 && now < 8 * 3600) {
        for (auto& x : w.ships) if (x.side == side_ && x.cls->can_cloak && (x.torpsLeft < x.cls->torp_count || !x.alive())) return false;
        return true;
    }
    if (plan == 6 && now < 12 * 3600) return !overext_;
    if (plan == 3 && now < 6 * 3600) {
        int enemyAir = 0;
        for (auto& [id, c] : plot_.air()) if (c.kind == ObjKind::Air && !c.gone && now - c.lastSeen < 120) if (auto q = w.squad(id)) for (int d : decoy) if (auto ds = w.ship(d)) if (ds->alive() && dist(c.estPos, ds->pos) < 150) { enemyAir += q->count; break; }
        return enemyAir < 16;
    }
    return false;
}
// Plans 1-4: until released, capital gun ships and their escorts ride with the carriers (more AA, no piecemeal losses).
bool AIController::keepWithCarriers(World& w, Ship& s) {
    if (plan == 0 || takeObjective < 0 || decoy.count(s.id) || s.cls->bays > 0 || s.cls->can_cloak || s.cls->supply > 0 || lineReleased(w)) return false;
    if (s.cls->gun.present() == false && s.cls->torp_count == 0 && s.cls->aa_rating < 1.5) return false;   // transports etc. keep their own place
    const Ship* cv = nullptr; double bd = 1e18;
    for (auto& x : w.ships) if (x.alive() && x.side == side_ && x.cls->bays > 0 && x.cls->flank_kmh > 0 && !decoy.count(x.id)) { double d = dist(x.pos, s.pos); if (d < bd) { bd = d; cv = &x; } }
    if (!cv) return false;
    // still fight anything that comes close to the carriers
    for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && w.time() - c.lastSeen < 300 && dist(c.estPos, cv->pos) < 40) { attackIfNew(w, s, id); return true; }
    if (s.order.kind != ShipOrder::Follow || s.order.target != cv->id) w.orderFollow(s.id, cv->id, 6 + (s.id % 5) * 2);
    return true;
}

// Plan 3: the bait goes forward towards the enemy carriers (or the station) and makes itself seen.
bool AIController::advanceDecoy(World& w, Ship& s) {
    if (w.time() > 10 * 3600) return false;
    Vec2 to; bool have = false; double bd = 1e18;
    for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone) if (auto t = w.ship(id)) if (cl(t, id)->carrier && cl(t, id)->flank_kmh > 0) { double d = dist(c.estPos, s.pos); if (d < bd) { bd = d; to = c.estPos; have = true; } }
    if (!have) { const Ship* st = enemyStation(w); if (!st) return false; to = st->pos; bd = dist(to, s.pos); }
    if (bd < 80) return false;   // close enough: fight as usual
    Vec2 spot = to + (s.pos - to) * (70 / bd);
    if (s.order.kind != ShipOrder::Move || dist(s.order.dest, spot) > 15) w.orderMove(s.id, spot);
    return true;
}
Comp AIController::nextPart(const Ship& st, std::initializer_list<Comp> order) {
    for (Comp c : order) if (st.comp[size_t(c)] != CompState::Destroyed) return c;
    return Comp::Guns;
}

// Coast guns don't threaten aircraft, so a strike goes for one only when it stands in the way of our big ships or
// transports: the main guns are wrecked, and a working battery covers one of ours that is close to going in.
int AIController::aimFor(World& w, const Ship& st, Comp usual) const {
    if (st.coast.empty() || usual == Comp::Guns) return int(usual);
    for (size_t i = 0; i < st.coast.size(); ++i)
        for (auto& x : w.ships) if (x.alive() && x.side == side_ && x.cls->bays == 0 && (x.cls->tier <= Tier::Capital || x.marinesLeft > 0) && w.coastBears(st, i, x.pos, 20)) return int(Comp::Count) + int(i);
    return int(usual);
}

// Two sides at once: a station can only turn its coast guns to one of them. The second half of the battle line (in the
// order the ships joined, so losses never reshuffle it) goes round, and escorts go with the nearest big gun ship.
int AIController::secondProng(World& w, const Ship& s) const {
    auto heavy = [&](const Ship& x) { return x.side == side_ && x.cls->tier <= Tier::Capital && x.cls->bays == 0 && !x.cls->station && x.cls->gun.present(); };
    int n = 0; for (auto& x : w.ships) n += heavy(x);
    if (n < 2) return 0;
    int k = 0, own = 0; double bd = 1e18;
    for (auto& x : w.ships) if (heavy(x)) { const int prong = k++ >= (n + 1) / 2;
        if (!x.alive()) continue;
        if (x.id == s.id) return prong;
        if (double d = dist(x.pos, s.pos); d < bd) { bd = d; own = prong; } }
    return own;
}

// Plan 7, gun-line assault: a battle line with no carriers has to beat the station's guns itself. Against coast guns
// (tuning coast_two_sides) both forces first take their places outside the guns' reach, then go in at the same time.
void AIController::assaultCheck(World& w) {
    const Ship* st = enemyStation(w); if (!st) return;
    if (st->coast.empty() || w.db().tuning.coast_two_sides <= 0 || cmdSkill < 0.45) { assaultGo_ = true; return; }
    const double base = normDeg(bearingDeg({0, 0}, w.sides[side_].searchDir) + 180);
    int first = 0, second = 0, ready = 0;
    for (auto& x : w.ships) if (x.alive() && x.side == side_ && x.cls->tier <= Tier::Capital && x.cls->bays == 0 && x.cls->gun.present()) {
        const int prong = secondProng(w, x); (prong ? second : first)++;
        const double off = std::fabs(angleDiff(bearingDeg(st->pos, x.pos), normDeg(base + (prong ? 150 : 0)))), d = dist(x.pos, st->pos);
        if (d < 85 && (off < 20 || !prong)) ++ready;
        if (d < 85 && assaultT_ < 0) assaultT_ = w.time();
    }
    // nobody left on one side, everybody in place, or six hours of waiting: go
    if (!first || !second || ready == first + second || (assaultT_ >= 0 && w.time() - assaultT_ > 6 * 3600)) {
        assaultGo_ = true;
        Event e; e.side = side_; e.prio = 2; e.kind = Ev::Note; e.text = "Both forces in place. All ships, go in together."; w.pushEvent(e);
    }
}

bool AIController::enemyCarriersKnown(World& w) const {
    for (auto& [id, c] : plot_.ships()) {
        if (c.kind != ObjKind::Ship || c.gone || w.time() - c.lastSeen > 3 * 3600) continue;
        if (c.best < ContactLevel::Identified && c.lastSeen - c.firstSeen < w.db().tuning.doubt_s) continue;   // a plan changes only on confirmed carriers, not a lone report
        const Ship* t = w.ship(id); if (t && t->alive() && cl(t, id)->carrier && cl(t, id)->flank_kmh > 0) return true;
    }
    return false;
}

// A target too far from the station we hold isn't worth chasing: the fleet's job is the station.
bool AIController::outsideHold(World& w, Vec2 p) const {
    if (holdObjective < 0) return false;
    const Ship* st = w.ship(holdObjective); if (!st || !st->alive()) return false;
    return dist(p, st->pos) > holdRadiusKm * temperScale(1.6, 0.6);   // card 4: aggressive commanders chase further
}

// With nothing better to do: attackers go for the station they came to take; defenders fall back on the one they hold.
bool AIController::pursueObjective(World& w, Ship& s) {
    if (takeObjective >= 0 && (plan == 0 ? !enemyCarriersKnown(w) : lineReleased(w))) {   // the battle line goes in once the way is clear
        const Contact* c = w.contact(side_, takeObjective); const Ship* st = w.ship(takeObjective);
        if (c && !c->gone && st && st->alive()) {
            if (plan > 0 && holdOff(w)) {   // guns still working: wait just outside their reach
                Vec2 spot = st->pos + (s.pos - st->pos) * ((plan == 7 ? 70 : 55) / std::max(1.0, dist(s.pos, st->pos)));
                if (!st->coast.empty() && w.db().tuning.coast_two_sides > 0 && cmdSkill >= 0.45 && secondProng(w, s)) {   // the second force circles outside the guns' reach
                    const double now = bearingDeg(st->pos, s.pos), to = normDeg(bearingDeg({0, 0}, w.sides[side_].searchDir) + 180 + 150), off = angleDiff(now, to);
                    if (std::fabs(off) > 10) spot = st->pos + headingVec(normDeg(now + std::clamp(off, -25.0, 25.0))) * 70;
                }
                if (s.order.kind != ShipOrder::Move || dist(s.order.dest, spot) > 8) w.orderMove(s.id, spot);
                return true;
            }
            attackIfNew(w, s, takeObjective); return true;
        }
    }
    if (holdObjective >= 0 && holdObjective != s.id) {
        const Ship* st = w.ship(holdObjective);
        if (st && st->alive() && dist(s.pos, st->pos) > 40) {
            if (s.order.kind != ShipOrder::Follow || s.order.target != st->id) w.orderFollow(s.id, st->id, 20);
            return true;
        }
    }
    return false;
}

void AIController::runGunShip(World& w, Ship& s) {
    auto& sd = w.sides[side_];
    const auto& FT = w.db().tuning;
    // break off (any battle): a badly hurt ship falls back to the carriers instead of fighting to the last
    if (FT.break_off_hull > 0 && s.hull < FT.break_off_hull * s.cls->hull) {
        if (Ship* cv = nearestOwnCarrier(w, s)) { if (s.order.kind != ShipOrder::Follow || s.order.target != cv->id) w.orderFollow(s.id, cv->id, 8); }
        else if (s.order.kind != ShipOrder::Retreat) w.orderRetreat(s.id);
        if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
        return;
    }
    // battleships as carrier screen (WWII fast carrier task force): ride with the carriers and fight only what comes near them
    if (FT.bb_screen > 0 && openSpace() && isCapital(s) && !s.cls->carrier) if (Ship* cv = nearestOwnCarrier(w, s)) {
        int best = -1; double bd = 1e18;
        for (auto& [id, c] : plot_.ships()) {
            if (c.kind != ObjKind::Ship || c.gone || c.best < ContactLevel::Contact || w.time() - c.lastSeen > 900) continue;
            const Ship* t = w.ship(id); if (!t || cl(t, id)->tier > Tier::Destroyer) continue;
            double dc = dist(c.estPos, cv->pos), ds = dist(c.estPos, s.pos);
            if (dc > FT.bb_screen_km && ds > s.cls->gun.range_km) continue;
            if (ds < bd) { bd = ds; best = id; }
        }
        if (best >= 0) { attackIfNew(w, s, best); return; }
        if (s.order.kind != ShipOrder::Follow || s.order.target != cv->id) w.orderFollow(s.id, cv->id, 20);
        return;
    }
    bool light = s.cls->tier >= Tier::Light;
    int tgt = -1;
    if (light) {
        double bd = 1e18;
        for (auto& [id, c] : plot_.ships()) {
            if (c.kind != ObjKind::Ship || c.gone) continue;
            const Ship* t = w.ship(id); if (!t || cl(t, id)->tier < Tier::Destroyer) continue;
            double d = dist(c.estPos, s.pos); if (d < bd) { bd = d; tgt = id; }
        }
    } else tgt = bestTarget(w, s, 400, true);
    if (has(Focus)) tgt = focusTarget(w, s, 400);
    // escorts (not capital ships) keep station unless the enemy comes close to the group
    Ship* group = isCapital(s) ? nullptr : nearestCapital(w, s, false);
    if (tgt >= 0 && group && dist(w.contact(side_, tgt)->estPos, group->pos) > std::max(40.0, s.cls->gun.range_km * 2)) tgt = -1;
    if (tgt >= 0) { attackIfNew(w, s, tgt); if (s.speedSet != SpeedSet::Flank && dist(w.contact(side_, tgt)->estPos, s.pos) > 60) w.orderSpeed(s.id, SpeedSet::Flank); return; }
    if (group) { if (s.order.kind != ShipOrder::Follow || s.order.target != group->id) w.orderFollow(s.id, group->id, 5); return; }
    if (pursueObjective(w, s)) return;
    if (has(HuntRaids) && haveRaidGuess_ && holdObjective < 0) {
        // hunt the carrier: steer for where its strikes came from, at a speed the screen can hold
        if (dist(s.pos, raidGuess_) < 10) haveRaidGuess_ = false;
        else {
            if (s.order.kind != ShipOrder::Move || dist(s.order.dest, raidGuess_) > 10) w.orderMove(s.id, raidGuess_);
            if (s.speedSet != SpeedSet::Cruise) w.orderSpeed(s.id, SpeedSet::Cruise);
            return;
        }
    }
    if (s.order.kind == ShipOrder::None || s.order.kind == ShipOrder::Attack) w.orderMove(s.id, s.pos + sd.searchDir * 40);
}


// ---------------------------------------------------------------- crews under direct orders
void AIController::selfPreservation(World& w, Ship& s) {
    double now = w.time();
    bool shotAt = now - s.underFireReportT < 60 || now - s.lastHitT < 60;
    // a crew told to sit still won't sit under fire: it weaves and gets moving
    if (shotAt && s.speedSet == SpeedSet::Stop && !s.jumping && !s.cloaked) {
        w.orderEvade(s.id, true); w.orderSpeed(s.id, SpeedSet::Cruise);
        if (now - adaptedT_[s.id] > 300) {
            adaptedT_[s.id] = now;
            Event e; e.side = side_; e.prio = 2; e.kind = Ev::CrewReply; e.actor = s.id; e.count = int(Verdict::Adapted);
            e.text = "Can't sit here and take it, sir. Getting under way and weaving."; w.pushEvent(e);
        }
    }
}

// ---------------------------------------------------------------- carrier jobs
void AIController::runAirTask(World& w, Ship& s) {
    double now = w.time();
    auto aboard = [&](const std::string& k) { auto it = s.hangar.find(k); return it == s.hangar.end() ? 0 : it->second; };
    int capUp = 0, strikeUp = 0, scoutUp = 0;
    for (int qi : w.liveSquadsRef()) { auto& q = w.squads[size_t(qi)];
        if (!q.alive() || q.side != side_ || q.home != s.id) continue;
        if (q.mission == Mission::CAP) capUp += q.count;
        if (q.mission == Mission::Strike || q.mission == Mission::Escort) strikeUp += q.count;
        if (q.mission == Mission::Scout) scoutUp += q.count;
    }
    bool queued = !s.launchQ.empty();
    switch (AirTask(s.airTask)) {
    case AirTask::Cover: {
        int guard = s.airTaskTarget >= 0 ? s.airTaskTarget : s.id;
        if (capUp == 0 && !queued) {
            if (aboard("interceptor")) w.orderLaunch(s.id, "interceptor", std::min(8, aboard("interceptor")), Mission::CAP, -1, {}, guard);
            if (aboard("multirole") > 0) w.orderLaunch(s.id, "multirole", std::min(8, aboard("multirole")), Mission::CAP, -1, {}, guard);
        }
        break;
    }
    case AirTask::Strike: {
        const Contact* c = w.contact(side_, s.airTaskTarget);
        if (!c || c->gone) { s.airTask = int(AirTask::Cover); s.airTaskTarget = s.id;
            Event e; e.side = side_; e.prio = 2; e.kind = Ev::CrewReply; e.actor = s.id; e.text = "Strike target is gone. Keeping air cover up over the group."; w.pushEvent(e); break; }
        if (strikeUp == 0 && !queued && now - lastStrikeT_[s.id] > 240) {
            int tag = 1000 * (side_ + 1) + groupTag_++;
            int bombers = aboard("bomber") + aboard("heavy_bomber");
            int bombersAloft = 0;
            for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.home == s.id && (q.cls->key == "bomber" || q.cls->key == "heavy_bomber")) bombersAloft += q.count;
            const Ship* t = w.ship(s.airTaskTarget);
            if (bombers == 0 && bombersAloft > 0) {
                // the last wave is on its way home: wait to recover, rearm and go again
            } else if (bombers > 0) {
                if (aboard("heavy_bomber")) w.orderLaunch(s.id, "heavy_bomber", 0, Mission::Strike, s.airTaskTarget, {}, -1, tag);
                if (aboard("bomber")) w.orderLaunch(s.id, "bomber", 0, Mission::Strike, s.airTaskTarget, {}, -1, tag);
                int mr = aboard("multirole") - (capUp > 0 ? 0 : 8);
                if (mr > 0) w.orderLaunch(s.id, "multirole", mr, Mission::Escort, -1, {}, -1, tag);
                if (aboard("superiority")) w.orderLaunch(s.id, "superiority", 0, Mission::Escort, -1, {}, -1, tag);
            } else if (t && t->cls->tier >= Tier::Destroyer && aboard("multirole") > 0) {
                w.orderLaunch(s.id, "multirole", aboard("multirole"), Mission::Strike, s.airTaskTarget, {}, -1, tag);
            } else if (now - adaptedT_[s.id] > 600) {
                adaptedT_[s.id] = now;
                Event e; e.side = side_; e.prio = 2; e.kind = Ev::CrewReply; e.actor = s.id; e.count = int(Verdict::Refused);
                e.text = "Nothing left that can hurt that target, sir. Our bombers are all gone."; w.pushEvent(e);
            }
            lastStrikeT_[s.id] = now;
        }
        // keep some cover overhead while the strike is out
        if (capUp == 0 && !queued && aboard("interceptor")) w.orderLaunch(s.id, "interceptor", std::min(8, aboard("interceptor")), Mission::CAP, -1, {}, s.id);
        break;
    }
    case AirTask::Scout:
        if (scoutUp == 0 && !queued && aboard("scout")) w.orderLaunch(s.id, "scout", std::min(2, aboard("scout")), Mission::Scout, -1, s.airTaskPoint, -1);
        s.airTask = int(AirTask::Cover); s.airTaskTarget = s.id;
        break;
    case AirTask::Recall:
        for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.home == s.id && q.mission != Mission::Return) w.orderRecall(q.id);
        s.airTask = int(AirTask::None);
        break;
    case AirTask::None: break;
    }
}

// ---------------------------------------------------------------- task units
Role AIController::effectiveRole(World& w, const Ship& s, const Group& g, int target) {
    Role r = Role(s.role);
    if (r != Role::Auto) return r;
    const Ship* t = w.ship(target);
    if (s.cls->bays > 0) return Role::Reserve;                       // carriers stay back and fly
    if (s.torpsLeft > 0 && t && t->cls->tier <= Tier::Cruiser && !torpRunDone_[s.id]) return Role::TorpedoRun;
    if (s.cls->ping_km > 0 && s.cls->tier >= Tier::Light && !(s.cls->gun.present() && t && s.cls->gun.damage >= t->cls->shield_threshold * 1.5)) return Role::Spotter;
    if (s.cls->aa_rating >= 1.5 && s.id != g.leader) return Role::Cover;
    if (s.cls->gun.present() && t && s.cls->gun.damage >= t->cls->shield_threshold) return Role::Gunfire;
    return Role::Reserve;
}

void AIController::groupReport(World& w, const Group& g, const std::string& key, const std::string& text) {
    std::string& last = groupLastReport_[g.id];
    if (last == key) return;
    last = key;
    Event e; e.side = side_; e.prio = 2; e.kind = Ev::GroupReport; e.actor = g.leader; e.text = text; w.pushEvent(e);
}

void AIController::runGroupMember(World& w, Ship& s, const Group& g) {
    double now = w.time();
    Ship* leader = w.ship(g.leader);
    if (!leader || !leader->alive()) leader = &s;
    const GroupOrder& o = g.order;
    auto followLeader = [&](double km) { if (leader->id == s.id) return; if (s.order.kind != ShipOrder::Follow || s.order.target != leader->id || std::abs(s.order.param - km) > 0.5) w.orderFollow(s.id, leader->id, km); };
    switch (o.kind) {
    case GroupOrder::None: return;
    case GroupOrder::Move:
        if (s.id == leader->id) { if (s.order.kind != ShipOrder::Move || dist(s.order.dest, o.dest) > 0.5) { if (dist(s.pos, o.dest) > 1) w.orderMove(s.id, o.dest); } }
        else followLeader(Role(s.role) == Role::Screen ? 5 : 3);
        return;
    case GroupOrder::Hold:
        if (s.id == leader->id) { if (s.speedSet != SpeedSet::Stop) w.orderStop(s.id); } else followLeader(3);
        return;
    case GroupOrder::Retreat:
        if (s.order.kind != ShipOrder::Retreat) w.orderRetreat(s.id);
        return;
    case GroupOrder::Screen: {
        Ship* t = w.ship(o.target);
        if (s.id == leader->id && t && t->alive()) { if (s.order.kind != ShipOrder::Follow || s.order.target != t->id) w.orderFollow(s.id, t->id, 5); }
        else followLeader(3);
        return;
    }
    case GroupOrder::Attack: break;
    }
    // ---- joint attack
    const Contact* c = w.contact(side_, o.target);
    if (!c || c->gone) {
        groupReport(w, g, "done" + std::to_string(o.target), c && c->gone ? "target is finished. Regrouping on me." : "lost the target. Regrouping on me.");
        if (Group* gg = w.group(g.id)) gg->order.kind = GroupOrder::Hold;
        return;
    }
    Vec2 tp = c->estPos;
    Role r = effectiveRole(w, s, g, o.target);
    // the leader tells you once how it shared out the work
    if (s.id == leader->id) {
        std::string shares;
        for (int id : g.ships) if (const Ship* m = w.ship(id)) if (m->alive()) {
            if (!shares.empty()) shares += ", ";
            shares += m->name + " " + roleLabel(effectiveRole(w, *m, g, o.target));
        }
        groupReport(w, g, "attack" + std::to_string(o.target), "engaging " + c->desig + ". " + shares + ".");
    }
    double d = dist(s.pos, tp);
    switch (r) {
    case Role::Gunfire: case Role::Auto:
        attackIfNew(w, s, o.target);
        if (d > s.cls->gun.range_km * 1.5 && s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
        break;
    case Role::TorpedoRun: {
        const TorpClass* tc = w.db().torp(s.cls->torp_type);
        if (!tc || s.torpsLeft <= 0 || torpRunDone_[s.id]) { torpRunDone_[s.id] = true; attackIfNew(w, s, o.target); break; }
        if (d <= tc->range_km * 0.55 && now >= s.torpReadyT) {
            w.orderTorps(s.id, o.target, s.cls->torp_tubes);
            if (s.torpsLeft <= s.cls->torp_count / 2) torpRunDone_[s.id] = true;
            if (torpRunDone_[s.id]) followLeader(6);
            break;
        }
        // come in from a different bearing than the other torpedo ships, so the target can't turn away from all
        int idx = 0, n = 0;
        for (int id : g.ships) if (const Ship* m = w.ship(id)) if (m->alive() && m->torpsLeft > 0) { if (id == s.id) idx = n; ++n; }
        double spread = n > 1 ? (idx * 2.0 / (n - 1) - 1.0) * 50.0 : 0.0;
        double brg = normDeg(bearingDeg(tp, leader->pos) + spread);
        Vec2 ap = tp + headingVec(brg) * (tc->range_km * 0.5);
        if (dist(s.pos, ap) > 2 && (s.order.kind != ShipOrder::Move || dist(s.order.dest, ap) > 3)) w.orderMove(s.id, ap);
        if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
        break;
    }
    case Role::Spotter: {
        const Ship* t = w.ship(o.target);
        double want = std::min(60.0, s.cls->radar_surface_km * (t ? t->cls->signature : 1.0) * 0.7);
        if (t && t->cls->gun.present()) want = std::max(want, t->cls->gun.max_range_km + 5);
        Vec2 dir = len(s.pos - tp) > 1e-6 ? (s.pos - tp) * (1.0 / len(s.pos - tp)) : Vec2(0, 1);
        Vec2 p = tp + dir * want;
        if (dist(s.pos, p) > 3 && (s.order.kind != ShipOrder::Move || dist(s.order.dest, p) > 3)) w.orderMove(s.id, p);
        break;
    }
    case Role::Cover: {
        int who = s.roleTarget >= 0 ? s.roleTarget : leader->id;
        Ship* m = w.ship(who); if (!m || !m->alive() || m->id == s.id) m = leader;
        if (m->id != s.id && (s.order.kind != ShipOrder::Follow || s.order.target != m->id)) w.orderFollow(s.id, m->id, 2);
        break;
    }
    case Role::Screen: {
        Vec2 dir = len(tp - leader->pos) > 1e-6 ? (tp - leader->pos) * (1.0 / len(tp - leader->pos)) : Vec2(0, 1);
        Vec2 p = leader->pos + dir * 6;
        if (dist(s.pos, p) > 2) w.orderMove(s.id, p);
        break;
    }
    case Role::Reserve: {
        bool trouble = false;
        for (int id : g.ships) if (const Ship* m = w.ship(id)) if (m->alive() && m->hull < 0.5 * m->cls->hull) trouble = true;
        if (trouble && s.cls->gun.present()) { attackIfNew(w, s, o.target); break; }
        if (s.id == leader->id) { if (s.speedSet != SpeedSet::Stop && s.order.kind != ShipOrder::Move) w.orderStop(s.id); }
        else followLeader(8);
        break;
    }
    case Role::HoldStill: {
        bool shotAt = now - s.underFireReportT < 90 || now - s.lastHitT < 90;
        if (!shotAt) { if (s.speedSet != SpeedSet::Stop) w.orderStop(s.id); break; }
        // pushback: nobody sits still under the guns
        const Ship* t = w.ship(o.target);
        double safe = t && t->cls->gun.present() ? t->cls->gun.max_range_km + 3 : 30;
        Vec2 dir = len(s.pos - tp) > 1e-6 ? (s.pos - tp) * (1.0 / len(s.pos - tp)) : Vec2(0, 1);
        w.orderMove(s.id, tp + dir * safe); w.orderEvade(s.id, true);
        if (now - adaptedT_[s.id] > 300) {
            adaptedT_[s.id] = now;
            Event e; e.side = side_; e.prio = 2; e.kind = Ev::CrewReply; e.actor = s.id; e.count = int(Verdict::Adapted);
            e.text = "Can't sit under their guns. Pulling back out of range and keeping " + c->desig + " in sight."; w.pushEvent(e);
        }
        break;
    }
    }
    // the whole unit is out of torpedoes and can't hurt the target with guns: break off
    if (s.id == leader->id) {
        bool anyHurt = false; const Ship* t = w.ship(o.target);
        for (int id : g.ships) if (const Ship* m = w.ship(id)) if (m->alive()) {
            if (m->torpsLeft > 0) anyHurt = true;
            if (t && m->cls->gun.present() && m->salvosLeft > 0 && m->cls->gun.damage >= t->cls->shield_threshold) anyHurt = true;
            if (m->cls->bays > 0) anyHurt = true;
        }
        if (!anyHurt) {
            groupReport(w, g, "empty", "tubes empty and our guns can't hurt " + c->desig + ". Breaking off.");
            if (Group* gg = w.group(g.id)) gg->order.kind = GroupOrder::Hold;
        }
    }
}

} // namespace sf

namespace sf {
// Plan 6: the Outpost is overextended when its carriers are well away from it, or a big part of its air
// strength is aloft far from home (typically chasing the bait).
bool AIController::overextended(World& w) const {
    const Ship* st = enemyStation(w); if (!st) return false;
    double now = w.time(); int away = 0;
    for (auto& [id, c] : plot_) {
        if (c.gone || now - c.lastSeen > 300) continue;
        if (c.kind == ObjKind::Air) { if (dist(c.estPos, st->pos) > 150) if (auto q = w.squad(id)) away += q->count; }
        else if (c.kind == ObjKind::Ship) if (auto t = w.ship(id)) if (t->alive() && cl(t, id)->carrier && cl(t, id)->flank_kmh > 0 && dist(c.estPos, st->pos) > 170) away += 12;
    }
    return away >= 24;
}

// Anti-radiation missile ship: listens for enemy radars, creeps to just inside missile range of the best one
// (the station we came for first, then carriers, then the longest radar), fires, and goes home when empty.
void AIController::runArmShip(World& w, Ship& s) {
    double now = w.time();
    const TorpClass* tc = w.db().torp(s.cls->arm_type);
    bool threatened = false;
    for (auto& [id, c] : plot_) if (!c.gone && now - c.lastSeen < 300 && ((c.kind == ObjKind::Ship && dist(c.estPos, s.pos) < 120) || (c.kind == ObjKind::Air && dist(c.estPos, s.pos) < 80))) threatened = true;
    if (now - s.lastHitT < 120 || now - s.lastFiredT < 300) threatened = true;   // shot at, or just gave ourselves away
    if (s.cls->can_cloak) {
        if (threatened && !s.cloaked && s.battery_s > 300) w.orderCloak(s.id, true);
        else if (!threatened && s.cloaked) w.orderCloak(s.id, false);   // save the battery for when it's needed
    }
    if (!tc || s.armsLeft <= 0) {   // spent: withdraw
        Vec2 away = s.pos - w.sides[side_].searchDir * 150;
        if (s.order.kind != ShipOrder::Move || dist(s.order.dest, away) > 60) w.orderMove(s.id, away);
        return;
    }
    SpeedSet want = s.cloaked || threatened ? SpeedSet::Quiet : SpeedSet::Flank;   // dash while nobody is near, creep when they are
    if (s.speedSet != want) w.orderSpeed(s.id, want);
    const Ship* best = nullptr; double bs = -1e18;
    for (auto& e : w.ships) if (w.hearsRadar(s, e)) {
        double sc = std::max(e.cls->radar_surface_km, e.cls->radar_air_km) - dist(s.pos, e.pos) * 0.2 + (e.id == takeObjective ? 1000 : 0) + (e.cls->carrier ? 300 : 0);
        if (sc > bs) { bs = sc; best = &e; }
    }
    Vec2 goal; bool have = false;
    if (best) {
        double d = dist(s.pos, best->pos);
        if (d <= tc->range_km * 0.9) { if (now >= s.armReadyT) w.orderArms(s.id, best->id); return; }
        goal = best->pos; have = true;
    } else if (const Ship* st = enemyStation(w)) { goal = st->pos; have = true; }
    if (!have) return;
    double d = dist(s.pos, goal);
    Vec2 spot = goal + (s.pos - goal) * (tc->range_km * 0.85 / std::max(1.0, d));
    if (s.order.kind != ShipOrder::Move || dist(s.order.dest, spot) > 10) w.orderMove(s.id, spot);
}
// ---------------------------------------------------------------- experience matters (Jared 2026-12-20)
// A. Second strikes. An attacker whose blow has stalled (no hit on the station for regroup_quiet_h, nothing in the
// air) regroups. Stalled (round 2): bombers spent (below regroup_spent_frac of the start) and an hour quiet, or regroup_quiet_h quiet. A veteran pulls back to a rally point on a new axis, rearms, then sends the battle line and every
// aircraft in together; it does this up to regroup_tries_vet times. A regular reforms on the same axis, rearms and
// pushes once more. A green commander gives up and withdraws.
void AIController::regroupCheck(World& w) {
    const auto& T = w.db().tuning; double now = w.time();
    if (rgBombers0_ < 0) {
        rgBombers0_ = 0;
        for (auto& x : w.ships) if (x.alive() && x.side == side_ && x.cls->bays > 0) for (const char* k : {"bomber", "heavy_bomber"}) if (auto it = x.hangar.find(k); it != x.hangar.end()) rgBombers0_ += it->second;
    }
    const Ship* st = enemyStation(w); if (!st) { rgPhase_ = 0; return; }
    if (rgPhase_ == 1) {
        if (now < rgT_ + rgHold_) return;
        rgPhase_ = 2; rgT_ = now; ++pushes;
        Event e; e.side = side_; e.prio = 2; e.kind = Ev::Note; e.text = "All ships: we go in again. Battle line on the station, every aircraft with them."; w.pushEvent(e);
        return;
    }
    if (st->lastHitT < 0) return;   // no blow struck yet: nothing has stalled
    for (auto& q : w.squads) if (q.alive() && q.side == side_ && (q.mission == Mission::Strike || q.mission == Mission::Escort)) return;
    // stalled: the air arm is spent (and an hour has gone quiet), or nothing has hit the station for regroup_quiet_h.
    // Never while the carriers still have bombers for another wave and the last hit was recent.
    int bombers = 0;
    for (auto& x : w.ships) if (x.alive() && x.side == side_ && x.cls->bays > 0) for (const char* k : {"bomber", "heavy_bomber"}) if (auto it = x.hangar.find(k); it != x.hangar.end()) bombers += it->second;
    for (auto& q : w.squads) if (q.alive() && q.side == side_ && isBomberKey(q.cls->key)) bombers += q.count;
    const bool spent = bombers < T.regroup_spent_frac * rgBombers0_;
    const double quiet = now - std::max(st->lastHitT, rgT_), push = rgPhase_ == 2 ? 4 * 3600 : 0;   // a push gets time to get there
    if (!(spent && quiet >= 3600 + push) && quiet < T.regroup_quiet_h * 3600 + push) return;
    const bool vet = experienced(w), green = cmdSkill < 0.45;
    auto& sd = w.sides[side_];
    if (green) {
        if (!sd.retreating) { sd.retreating = true; Event e; e.side = side_; e.prio = 2; e.kind = Ev::Note; e.text = "The attack has failed. All ships, withdraw."; w.pushEvent(e); }
        return;
    }
    if (rgTries_ >= int(vet ? T.regroup_tries_vet : T.regroup_tries_reg)) { rgPhase_ = 0; return; }
    ++rgTries_; rgPhase_ = 1; rgT_ = now; rgHold_ = (vet ? T.regroup_h_vet : T.regroup_h_reg) * 3600;
    Vec2 c{0, 0}; int n = 0;
    for (auto& x : w.ships) if (x.alive() && x.side == side_ && !x.cls->station && x.cls->flank_kmh > 0 && x.convoyTo < 0) { c = c + x.pos; ++n; }
    if (n) c = c * (1.0 / n); else c = st->pos + sd.searchDir * -150;
    double brg = bearingDeg(st->pos, c);
    if (vet) brg = normDeg(brg + (rgTries_ % 2 ? 1 : -1) * T.regroup_axis_deg);
    rgRally_ = st->pos + headingVec(brg) * 150;
    Event e; e.side = side_; e.prio = 2; e.kind = Ev::Note;
    e.text = vet ? "The blow didn't finish it. Pull back, rearm, and we come in again from a new bearing." : "Pull back and rearm. We go again.";
    w.pushEvent(e);
}

bool AIController::regroupShip(World& w, Ship& s) {
    if (s.cls->station || s.cls->flank_kmh <= 0 || s.convoyTo >= 0 || s.cls->can_cloak) return false;
    const Ship* st = enemyStation(w); if (!st) return false;
    if (rgPhase_ == 1) {
        if (goRearm(w, s)) return true;
        Vec2 spot = rgRally_ + headingVec(double((s.id * 47) % 360)) * double(4 + s.id % 9);
        if (dist(s.pos, spot) > 6 && (s.order.kind != ShipOrder::Move || dist(s.order.dest, spot) > 6)) w.orderMove(s.id, spot);
        return s.cls->bays == 0;   // carriers still keep their patrols up (runCarrier, no strikes)
    }
    if (s.cls->bays > 0 || s.cls->supply > 0 || (!s.cls->gun.present() && s.cls->torp_count == 0)) return false;
    if (goRearm(w, s)) return true;
    w.ship(st->id)->aimPart = aimFor(w, *st, nextPart(*st, {Comp::Guns, Comp::Stores, Comp::Bays, Comp::ShieldGen}));
    attackIfNew(w, s, takeObjective);
    if (s.speedSet != SpeedSet::Flank && dist(s.pos, st->pos) > 60) w.orderSpeed(s.id, SpeedSet::Flank);
    return true;
}

// F1 (first-blow autopsy 2026-12-20): every lost siege fell to a second wave that met no fighters over a station whose
// guns and bays were already wrecked. An experienced defender keeps vet_cover fighters patrolling over it until repaired.
void AIController::coverStation(World& w) {
    double now = w.time(); if (now < coverT_) return;
    const Ship* st = w.ship(holdObjective); if (!st || !st->alive()) return;
    if (st->comp[size_t(Comp::Guns)] != CompState::Destroyed && st->comp[size_t(Comp::Bays)] != CompState::Destroyed) return;
    int up = 0;
    for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.mission == Mission::CAP && q.guard == st->id && !isBomberKey(q.cls->key)) up += q.count;
    int need = int(w.db().tuning.vet_cover) - up; if (need <= 0) return;
    Ship* cv = nullptr; double bd = 1e18;
    for (auto& x : w.ships) if (x.alive() && x.side == side_ && x.cls->bays > 0 && x.cls->flank_kmh > 0 && x.launchQ.empty() && x.comp[size_t(Comp::Bays)] != CompState::Destroyed) {
        int f = 0; for (const char* k : {"multirole", "interceptor", "superiority"}) if (auto it = x.hangar.find(k); it != x.hangar.end()) f += it->second;
        if (f == 0) continue;
        double d = dist(x.pos, st->pos); if (d < bd) { bd = d; cv = &x; }
    }
    if (!cv) return;
    for (const char* k : {"interceptor", "multirole", "superiority"}) {
        auto it = cv->hangar.find(k); if (it == cv->hangar.end() || it->second <= 0 || need <= 0) continue;
        int n = std::min(need, it->second); w.orderLaunch(cv->id, k, n, Mission::CAP, -1, {}, st->id); need -= n;
    }
    coverT_ = now + 300;
    Event e; e.side = side_; e.prio = 2; e.kind = Ev::Note; e.text = "The station's guns are down. Fighters over the station, now."; w.pushEvent(e);
}

// B. Veteran doctrine: an experienced defender's destroyers go after radar-killer and jammer ships near the station first.
bool AIController::doctrineHunt(World& w, Ship& s) {
    const auto& T = w.db().tuning;
    if (T.vet_doctrine <= 0 || holdObjective < 0 || !experienced(w)) return false;
    if (s.cls->tier != Tier::Destroyer || s.cls->bays > 0 || isAAEscort(s) || !s.cls->gun.present()) return false;
    const Ship* home = w.ship(holdObjective); if (!home || !home->alive()) return false;
    double now = w.time(); int prey = -1; double pd = 1e18;
    for (auto& [id, c] : plot_.ships()) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 300) if (const Ship* t = w.ship(id)) {
        const ShipClass* k = cl(t, id); if (k->arm_count == 0 && k->jam_km <= 0) continue;
        if (dist(c.estPos, home->pos) > T.vet_doctrine_km) continue;
        double d = dist(c.estPos, s.pos); if (d < pd) { pd = d; prey = id; }
    }
    if (prey < 0) return false;
    attackIfNew(w, s, prey); if (s.speedSet != SpeedSet::Flank) w.orderSpeed(s.id, SpeedSet::Flank);
    return true;
}

}
