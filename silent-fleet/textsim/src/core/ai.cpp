#include "sf/ai.hpp"
#include <algorithm>
#include <cmath>

namespace sf {

namespace {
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
    Ship* best = nullptr; double bd = 1e18;
    for (auto& o : w.ships) {
        if (!o.alive() || o.side != side_ || o.id == s.id || !isCapital(o) || o.jumping) continue;
        double d = dist(o.pos, s.pos) - (carriersFirst && o.cls->carrier ? 1000 : 0);
        if (d < bd) { bd = d; best = &o; }
    }
    if (!best) for (auto& o : w.ships) {
        if (!o.alive() || o.side != side_ || o.id == s.id || o.cls->tier != Tier::Cruiser || isAAEscort(o)) continue;
        double d = dist(o.pos, s.pos); if (d < bd) { bd = d; best = &o; }
    }
    return best;
}

int AIController::bestTarget(World& w, const Ship& s, double maxKm, bool preferCarriers) {
    int best = -1; double bs = -1e18;
    for (auto& [id, c] : w.sides[side_].contacts) {
        if (c.kind != ObjKind::Ship || c.gone || c.best < ContactLevel::Contact || w.time() - c.lastSeen > 900) continue;
        double d = dist(s.pos, c.estPos); if (d > maxKm) continue;
        const Ship* t = w.ship(id); if (!t) continue;
        double score = -d + (preferCarriers ? targetValue(t->cls) * 40 : 0);
        if (score > bs) { bs = score; best = id; }
    }
    return best;
}

void AIController::attackIfNew(World& w, Ship& s, int target) {
    if (s.order.kind == ShipOrder::Attack && s.order.target == target) return;
    w.orderAttack(s.id, target);
}

// ---------------------------------------------------------------- doctrine level 2
static bool gunsCanHurt(const Ship& s, const Ship& t) { return s.cls->gun.present() && s.cls->gun.damage >= t.cls->shield_threshold; }

int AIController::focusTarget(World& w, const Ship& s, double maxKm) {
    // pick the target the whole side should pile onto: one we can hurt, already hurt, valuable, close
    std::map<int, int> friendsOn;
    for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.order.kind == ShipOrder::Attack) friendsOn[o.order.target]++;
    int best = -1; double bs = -1e18;
    for (auto& [id, c] : w.sides[side_].contacts) {
        if (c.kind != ObjKind::Ship || c.gone || c.best < ContactLevel::Contact || w.time() - c.lastSeen > 900) continue;
        const Ship* t = w.ship(id); if (!t) continue;
        double d = dist(s.pos, c.estPos); if (d > maxKm) continue;
        bool canHurt = gunsCanHurt(s, *t) || (s.torpsLeft > 0);
        double score = -d * 0.5 + targetValue(t->cls) * 25 + friendsOn[id] * 30;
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
    for (auto& [id, c] : w.sides[side_].contacts) {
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

void AIController::trackRaids(World& w) {
    for (auto& [id, c] : w.sides[side_].contacts) {
        if (c.kind != ObjKind::Air || c.gone || raidSeen_.count(id)) continue;
        double v = std::sqrt(c.estVel.x * c.estVel.x + c.estVel.y * c.estVel.y);
        if (v < 1e-4) continue;   // need a heading to back-track
        raidSeen_.insert(id);
        raidGuess_ = c.estPos - c.estVel * (150.0 / v); haveRaidGuess_ = true;
    }
    // a known enemy carrier beats any guess
    for (auto& [id, c] : w.sides[side_].contacts) if (c.kind == ObjKind::Ship && !c.gone) if (auto t = w.ship(id)) if (t->cls->bays > 0 && c.best >= ContactLevel::Contact) { raidGuess_ = c.estPos; haveRaidGuess_ = true; }
}

void AIController::runShade2(World& w, Ship& s) {
    double now = w.time();
    auto& sd = w.sides[side_];
    const TorpClass* tc = w.db().torp(s.cls->torp_type);
    double trange = tc ? tc->range_km : 30;
    // nearest known enemy ship, and nearest one that can ping
    double nearest = 1e18, nearPinger = 1e18; Vec2 nearPos, pingerPos;
    for (auto& [id, c] : sd.contacts) {
        if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 900) continue;
        const Ship* t = w.ship(id); if (!t) continue;
        double d = dist(c.estPos, s.pos);
        if (d < nearest) { nearest = d; nearPos = c.estPos; }
        if (t->cls->ping_km > 0 && d < nearPinger) { nearPinger = d; pingerPos = c.estPos; }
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
    auto& sd = w.sides[side_];
    // our own carriers must be out of bombers (aboard and aloft), or we have none
    int bombers = 0;
    for (auto& o : w.ships) if (o.alive() && o.side == side_ && o.cls->bays > 0) for (auto& [k, n] : o.hangar) if (k == "bomber" || k == "heavy_bomber") bombers += n;
    for (auto& q : w.squads) if (q.alive() && q.side == side_ && (q.cls->key == "bomber" || q.cls->key == "heavy_bomber")) bombers += q.count;
    if (bombers > 0) return false;
    int best = -1; double bd = 200;
    for (auto& [id, c] : sd.contacts) {
        if (c.kind != ObjKind::Ship || c.gone || w.time() - c.lastSeen > 1200) continue;
        const Ship* t = w.ship(id); if (!t || t->cls->bays <= 0 || c.best < ContactLevel::Contact) continue;
        // don't run torpedo boats into a battle line
        bool guarded = false;
        for (auto& [id2, c2] : sd.contacts) if (c2.kind == ObjKind::Ship && !c2.gone) if (auto g = w.ship(id2)) if (g->cls->tier <= Tier::Capital && g->cls->bays == 0 && dist(c2.estPos, c.estPos) < 40) guarded = true;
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
    auto& sd = w.sides[side_];
    // Withdraw when badly beaten and the enemy still looks strong.
    int mine = w.sidePoints(side_, true);
    int seenEnemy = 0;
    for (auto& [id, c] : sd.contacts) if (c.kind == ObjKind::Ship && !c.gone) if (auto t = w.ship(id)) seenEnemy += t->cls->cost;
    if (fleetTurn && has(HuntRaids)) trackRaids(w);
    if (fleetTurn && !sd.retreating && sd.startPoints > 0 && mine < sd.startPoints * 0.35 && seenEnemy > mine) {
        sd.retreating = true;
    }
    for (size_t i = 0; i < w.ships.size(); ++i) {
        Ship& s = w.ships[i];
        if (!s.alive() || s.side != side_ || s.jumping) continue;
        // each captain re-thinks on its own clock: 5 s for an average crew, faster for good ones
        auto it = nextThink_.find(s.id);
        if (it != nextThink_.end() && now < it->second) continue;
        nextThink_[s.id] = now + w.db().tuning.reaction_base_s * w.db().tuning.sk(w.db().tuning.reaction, s.skill);
        // carriers run their own flight deck: the job you gave them is carried out even right after an order
        if (s.cls->bays > 0 && s.airTask != int(AirTask::None)) runAirTask(w, s);
        if (isManual(s.id, now)) { selfPreservation(w, s); continue; }
        if (sd.retreating) { w.orderJump(s.id); continue; }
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
        if (s.cls->bays > 0) { if (s.airTask == int(AirTask::None)) runCarrier(w, s); else carrierKeepClear(w, s); }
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
    for (auto& q : w.squads) {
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
    // 2. strike the best known target within reach
    double reach = 350;
    int tgt = bestTarget(w, s, reach, true);
    const Contact* tc = tgt >= 0 ? w.contact(side_, tgt) : nullptr;
    if (!initialBombers_.count(s.id)) initialBombers_[s.id] = aboard("bomber") + aboard("heavy_bomber");
    bool deckReady = true;
    if (has(MassStrike)) {
        // doctrine: one big coordinated strike, not a trickle. Wait for the last wave to land and rearm.
        int aloft = 0; for (auto& q : w.squads) if (q.alive() && q.side == side_ && q.home == s.id && q.mission != Mission::CAP && q.mission != Mission::Scout) aloft += q.count;
        int b = aboard("bomber") + aboard("heavy_bomber");
        deckReady = aloft == 0 && (b * 2 >= initialBombers_[s.id] || b >= 6);
    }
    if (deckReady && tgt >= 0 && tc && !tc->lost && strikeUp == 0 && !queued && now - lastStrikeT_[s.id] > 300) {
        int tag = 1000 * (side_ + 1) + groupTag_++;
        int bombers = aboard("bomber") + aboard("heavy_bomber");
        if (bombers > 0) {
            if (aboard("heavy_bomber")) w.orderLaunch(s.id, "heavy_bomber", 0, Mission::Strike, tgt, {}, -1, tag);
            if (aboard("bomber")) w.orderLaunch(s.id, "bomber", 0, Mission::Strike, tgt, {}, -1, tag);
            int mr = aboard("multirole") - (has(MassStrike) && capUp > 0 ? 0 : 8);   // mass strike: every spare fighter escorts
            if (mr > 0) w.orderLaunch(s.id, "multirole", mr, Mission::Escort, -1, {}, -1, tag);
            if (aboard("superiority")) w.orderLaunch(s.id, "superiority", 0, Mission::Escort, -1, {}, -1, tag);
            lastStrikeT_[s.id] = now;
        } else if (aboard("multirole") > 8) {
            const Ship* t = w.ship(tgt);
            if (t && t->cls->tier >= Tier::Destroyer) { w.orderLaunch(s.id, "multirole", aboard("multirole") - 8, Mission::Strike, tgt, {}, -1, tag); lastStrikeT_[s.id] = now; }
        }
    }
    // 3. scouting when nothing is known
    bool anyKnown = false;
    for (auto& [id, c] : sd.contacts) if (c.kind == ObjKind::Ship && !c.gone) anyKnown = true;
    if (!anyKnown && scoutUp == 0 && !queued && aboard("scout") > 0) {
        Vec2 p = s.pos + sd.searchDir * 200;
        w.orderLaunch(s.id, "scout", std::min(2, aboard("scout")), Mission::Scout, -1, p, -1);
    }
    carrierKeepClear(w, s);
}

void AIController::carrierKeepClear(World& w, Ship& s) {
    double now = w.time(); auto& sd = w.sides[side_];
    // keep away from enemy gun ships
    bool danger = false;
    for (auto& [id, c] : sd.contacts) {
        if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 600) continue;
        const Ship* t = w.ship(id);
        if (t && t->cls->gun.present() && t->cls->tier <= Tier::Cruiser && dist(c.estPos, s.pos) < 90) danger = true;
    }
    if (danger && s.order.kind != ShipOrder::Retreat) w.orderRetreat(s.id);
    else if (!danger && s.order.kind == ShipOrder::Retreat) w.orderStop(s.id);
}

void AIController::runShade(World& w, Ship& s) {
    double now = w.time();
    if (!s.cloaked) {
        double nearest = 1e18;
        for (auto& [id, c] : w.sides[side_].contacts) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 600) nearest = std::min(nearest, dist(c.estPos, s.pos));
        bool threatened = nearest < 110;
        if ((threatened && s.battery_s > 120) || (s.battery_s > 3000 && shadeRunUntil_[s.id] <= now) || (shadeRunUntil_[s.id] <= now && s.battery_s > 600)) {
            w.orderCloak(s.id, true);
            if (threatened && s.battery_s < 1800) { w.orderStop(s.id); return; }
        }
    }
    // never let the battery run flat near the enemy: slip away and recharge far out
    if (s.battery_s < 1800 && s.cloaked) {
        double nearest = 1e18;
        for (auto& [id, c] : w.sides[side_].contacts) if (c.kind == ObjKind::Ship && !c.gone && now - c.lastSeen < 1800) nearest = std::min(nearest, dist(c.estPos, s.pos));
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
        for (auto& [id, c] : w.sides[side_].contacts) {
            if (c.kind != ObjKind::Ship || c.gone || w.time() - c.lastSeen > 300) continue;
            const Ship* t = w.ship(id);
            if (!t || !t->cls->can_cloak) continue;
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
        for (auto& [id, c] : w.sides[side_].contacts) {
            if (c.kind != ObjKind::Ship || c.gone || now - c.lastSeen > 300) continue;
            const Ship* t = w.ship(id); if (!t || !t->cls->can_cloak) continue;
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
            if (t && t->cls->tier <= Tier::Cruiser) { w.orderTorps(s.id, tgt, has(FullSpread) ? s.cls->torp_tubes : std::max(1, s.cls->torp_tubes / 2)); }
        }
    }
    Ship* cap = nearestCapital(w, s, false);
    int tgt = has(Focus) ? focusTarget(w, s, 120) : bestTarget(w, s, 120, true);
    if (tgt >= 0 && (!cap || dist(w.contact(side_, tgt)->estPos, s.pos) < 60)) { attackIfNew(w, s, tgt); return; }
    if (cap) { if (s.order.kind != ShipOrder::Follow || s.order.target != cap->id) w.orderFollow(s.id, cap->id, 7); return; }
    if (tgt < 0 && s.order.kind == ShipOrder::None) w.orderMove(s.id, s.pos + w.sides[side_].searchDir * 30);
}

void AIController::runGunShip(World& w, Ship& s) {
    auto& sd = w.sides[side_];
    bool light = s.cls->tier >= Tier::Light;
    int tgt = -1;
    if (light) {
        double bd = 1e18;
        for (auto& [id, c] : sd.contacts) {
            if (c.kind != ObjKind::Ship || c.gone) continue;
            const Ship* t = w.ship(id); if (!t || t->cls->tier < Tier::Destroyer) continue;
            double d = dist(c.estPos, s.pos); if (d < bd) { bd = d; tgt = id; }
        }
    } else tgt = bestTarget(w, s, 400, true);
    if (has(Focus)) tgt = focusTarget(w, s, 400);
    // escorts (not capital ships) keep station unless the enemy comes close to the group
    Ship* group = isCapital(s) ? nullptr : nearestCapital(w, s, false);
    if (tgt >= 0 && group && dist(w.contact(side_, tgt)->estPos, group->pos) > std::max(40.0, s.cls->gun.range_km * 2)) tgt = -1;
    if (tgt >= 0) { attackIfNew(w, s, tgt); if (s.speedSet != SpeedSet::Flank && dist(w.contact(side_, tgt)->estPos, s.pos) > 60) w.orderSpeed(s.id, SpeedSet::Flank); return; }
    if (group) { if (s.order.kind != ShipOrder::Follow || s.order.target != group->id) w.orderFollow(s.id, group->id, 5); return; }
    if (has(HuntRaids) && haveRaidGuess_) {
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
    for (auto& q : w.squads) {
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
        std::string plan;
        for (int id : g.ships) if (const Ship* m = w.ship(id)) if (m->alive()) {
            if (!plan.empty()) plan += ", ";
            plan += m->name + " " + roleLabel(effectiveRole(w, *m, g, o.target));
        }
        groupReport(w, g, "attack" + std::to_string(o.target), "engaging " + c->desig + ". " + plan + ".");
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
