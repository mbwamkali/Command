// The fixed-step battle simulation (1 simulated second per step).
#include "sf/world.hpp"
#include "sf/grid.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace sf {

namespace {
const char* sqPrefix(CraftRole r) {
    switch (r) {
    case CraftRole::Interceptor: return "VI"; case CraftRole::Multirole: return "VF"; case CraftRole::Superiority: return "VX";
    case CraftRole::Scout: return "VS"; case CraftRole::Bomber: return "VT"; case CraftRole::HeavyBomber: return "VH";
    }
    return "V";
}
bool isBomber(const CraftClass* c) { return c->role == CraftRole::Bomber || c->role == CraftRole::HeavyBomber; }
}

void World::step() {
    if (result_.over) return;
    t_ += DT;
    impacts.clear(); aaFire.clear(); ciwsFire.clear();
    for (auto& s : ships) { s.prevPos = s.pos; s.prevHeading = s.heading; }
    for (auto& q : squads) { q.prevPos = q.pos; q.prevHeading = q.heading; }
    for (auto& t : torps) t.prevPos = t.pos;
    doReinforcements();
    if (!delayed_.empty()) deliverOrders();   // radiation: orders that were on their way arrive
    doShipMovement();
    doLaunches();
    doSquadronMovement();
    doTorpedoes();
    doSalvoImpacts();
    doSensors();
    doGunnery();
    doAirCombat();
    doAA();
    if (!sams.empty()) doMissiles();
    doShieldsAndRepair();
    if (!terrain.zones.empty()) doTerrain();
    if (int(t_) % 60 == 0) { if (db_.tuning.coast_guns > 0) faceThreats(); doSupply(); doBoarding(); if (db_.tuning.shell_refit > 0) doShellRefit(); }
    doJumps();
    maintainGroups();
    // clean up spent torpedoes and their contacts
    for (auto& t : torps) if (!t.alive) for (auto& sd : sides) if (sd.contacts.erase(t.id)) ++contactsVer_;
    torps.erase(std::remove_if(torps.begin(), torps.end(), [](const Torpedo& t) { return !t.alive; }), torps.end());
    if (!wrecks_.empty()) { for (int id : wrecks_) if (const Ship* w = ship(id)) spawnDebris(*w); wrecks_.clear(); }   // terrain: wrecks leave debris fields
    checkVictory();
}

// ---------------------------------------------------------------- reinforcements
void World::doReinforcements() {
    for (auto& r : reinforcements) {
        if (r.done || r.t > t_) continue;
        r.done = true;
        std::string err;
        int id = addShip(r.side, r.cls, r.callsign, r.name, r.pos, r.heading, r.skill, err);
        if (id < 0) continue;
        Ship* s = ship(id); s->speedSet = SpeedSet::Cruise;
        s->convoyTo = r.convoyTo; s->cargoCraft = r.cargoCraft; s->cargoFighters = r.cargoFighters; s->convoyHome = r.pos;
        ev(r.side, 3, Ev::Reinforcement, id);
        // Exit burst: everyone with a ship within 600 km hears it, with a rough position and size.
        for (size_t i = 0; i < sides.size(); ++i) {
            if (int(i) == r.side) continue;
            bool near = false;
            for (auto& o : ships) if (o.side == int(i) && o.alive() && dist(o.pos, r.pos) < 600) near = true;
            if (!near) continue;
            Event e; e.side = int(i); e.prio = 3; e.kind = Ev::JumpSignature; e.subject = id;
            e.pos = r.pos + Vec2(rng_.normal() * 8, rng_.normal() * 8); e.value = s->cls->cost; emit(e);
        }
    }
}

// Ships act in a shuffled order each step, so no side gains from being listed first.
static std::vector<size_t> fairOrder(size_t n, Rng& r) {
    std::vector<size_t> o(n); for (size_t i = 0; i < n; ++i) o[i] = i;
    for (size_t i = n; i > 1; --i) std::swap(o[i - 1], o[size_t(r.below(int(i)))]);
    return o;
}

// ---------------------------------------------------------------- ship movement
void World::doShipMovement() {
    followCentre_.clear();
    for (size_t idx : fairOrder(ships.size(), rng_)) { auto& s = ships[idx];
        if (!s.alive()) continue;
        // cloak battery
        if (s.cls->can_cloak) {
            if (s.cloaked) {
                // silent running: lying still costs a quarter of the battery, moving above quiet speed triples it
                double drain = s.speed < 1 ? 0.25 : s.speed > s.cls->quiet_kmh + 1 ? 3.0 : 1.0;
                s.battery_s -= DT * drain;
                if (s.battery_s < 600 && s.battery_s + DT * drain >= 600) ev(s.side, 2, Ev::BatteryLow, s.id, -1, 0, 10);
                if (s.battery_s <= 0) { s.battery_s = 0; s.cloaked = false; ev(s.side, 3, Ev::CloakOff, s.id, -1, 1); }
            } else {
                s.battery_s = std::min(s.cls->cloak_battery_min * 60, s.battery_s + DT * 0.5);
            }
        }
        double speedCap = 1e9;
        auto& o = s.order;
        switch (o.kind) {
        case ShipOrder::Move:
            if (dist(s.pos, o.dest) < 0.5) {
                o.kind = ShipOrder::None; s.speedSet = SpeedSet::Stop; s.steering = false;
                ev(s.side, 0, Ev::OrderAck, s.id, -1, 0, 0, "on station");
            } else { s.wantHeading = bearingDeg(s.pos, terrain.zones.empty() ? o.dest : steerAround(s, o.dest)); s.steering = true;
                     double d = dist(s.pos, o.dest); if (d < 2) speedCap = std::max(5.0, d * 20); }
            break;
        case ShipOrder::Follow: {
            Ship* l = ship(o.target);
            if (!l || !l->alive()) { o.kind = ShipOrder::None; break; }
            // Screening station: on the threat side of the leader when a threat is known,
            // otherwise spread around the leader. Each follower gets its own slot by id.
            double spread = double((s.id * 67) % 120) - 60;
            double ang = l->heading + 180 + spread;
            if (o.param <= 6) {
                // the threat centre around this leader: the same for every follower of the leader, so worked out once
                // per leader and position this step (speed-up 2026-12-21; same sums in the same order)
                Vec2 c{0, 0}; int n = 0;
                auto key = std::make_pair(s.side, l->id); auto hit = followCentre_.find(key);
                if (hit != followCentre_.end() && hit->second.at.x == l->pos.x && hit->second.at.y == l->pos.y) { c = hit->second.c; n = hit->second.n; }
                else {
                    for (auto& [cid, kp] : contactList(s.side)) { const Contact& k = *kp;
                        if (k.gone || k.kind == ObjKind::Torp || t_ - k.lastSeen > 600 || dist(k.estPos, l->pos) > 250) continue;
                        c += k.estPos; ++n;
                    }
                    followCentre_[key] = {l->pos, c, n};
                }
                if (n > 0) ang = bearingDeg(l->pos, c * (1.0 / n)) + spread;
                else ang = l->heading + spread * 1.5;
            }
            Vec2 station = l->pos + headingVec(ang) * o.param;
            double d = dist(s.pos, station);
            if (d > 1.0) {
                s.wantHeading = bearingDeg(s.pos, station); s.steering = true;
                if (s.speedSet == SpeedSet::Stop) s.speedSet = SpeedSet::Cruise;
                if (d > 4 && s.speedSet != SpeedSet::Quiet) s.speedSet = SpeedSet::Flank;
                if (d < 4) speedCap = l->speed + d * 8;
            } else {
                s.wantHeading = l->heading; s.steering = true; speedCap = l->speed;
                if (s.speedSet == SpeedSet::Flank) s.speedSet = SpeedSet::Cruise;
            }
            break;
        }
        case ShipOrder::Attack: {
            const Contact* c = contact(s.side, o.target);
            if (!c || c->gone) { o.kind = ShipOrder::None; s.steering = false; break; }
            if (c->lost && t_ - c->lastSeen > 900) {
                o.kind = ShipOrder::None; s.steering = false;
                ev(s.side, 1, Ev::OrderAck, s.id, -1, 0, 0, "no trace of " + c->desig + " for 15 minutes, breaking off the hunt");
                break;
            }
            double want;
            if (s.cls->gun.present()) want = s.cls->gun.range_km * 0.8;
            else if (s.cls->torp_count > 0) { auto tc = db_.torp(s.cls->torp_type); want = tc ? tc->range_km * 0.55 : 5; }
            else want = 20;
            double d = dist(s.pos, c->estPos), brg = bearingDeg(s.pos, c->estPos);
            if (d > want) s.wantHeading = brg;
            else s.wantHeading = normDeg(brg + (angleDiff(brg, s.heading) >= 0 ? 90 : -90)); // hold range, turn broadside
            s.steering = true;
            break;
        }
        case ShipOrder::Retreat: {
            Vec2 c{0, 0}; int n = 0;
            for (auto& [id, kp] : contactList(s.side)) { const Contact& k = *kp; if (k.kind == ObjKind::Ship && !k.gone) { c += k.estPos; ++n; } }
            if (n > 0) {
                c = c * (1.0 / n); s.wantHeading = bearingDeg(c, s.pos); s.steering = true;
                // a cloaked ship slips away off the enemy's line of advance instead of straight ahead of it
                if (s.cloaked) s.wantHeading = normDeg(s.wantHeading + (s.id % 2 ? 70 : -70));
            }
            break;
        }
        case ShipOrder::None:
            // terrain: a captain left sitting in a radiation zone with no orders takes the ship out of it by the shortest way
            if (!terrain.zones.empty() && !s.cls->station && s.cls->flank_kmh > 0)
                if (const Zone* z = terrain.at(s.pos, ZoneKind::Radiation)) {
                    s.wantHeading = dist(s.pos, z->c) < 1e-6 ? s.heading : bearingDeg(z->c, s.pos); s.steering = true;
                    if (s.speedSet == SpeedSet::Stop) s.speedSet = SpeedSet::Cruise;
                }
            break;
        }
        double want = s.steering ? s.wantHeading : s.heading;
        if (s.evade && s.speedSet != SpeedSet::Stop) {
            s.evadeTimer -= DT;
            if (s.evadeTimer <= 0) {
                s.evadeOffset = (s.evadeOffset > 0 ? -1 : 1) * rng_.range(20, 40);
                s.evadeTimer = rng_.range(20, 45);
            }
            want = normDeg(want + s.evadeOffset);
        }
        // crews turn away from a torpedo they can see closing on them and run ("combing the tracks").
        // Over-the-horizon shots run slowly after their launch sprint, so a ship that sees them early can outrun them;
        // a bomber's close-range drop arrives too fast for that to matter.
        bool combing = false, guessing = false; double gd = 1e18; Vec2 heardAt;
        s.crewAct = 0;
        if (db_.tuning.torp_react_km > 0 && s.speedSet != SpeedSet::Stop && !s.jumping) {
            double bd = db_.tuning.torp_react_km; Vec2 from;
            for (auto& [id, kp] : torpContactList(s.side)) { const Contact& k = *kp;
                if (k.kind != ObjKind::Torp || k.gone) continue;
                // heard the launch but lost the track: the crew can only guess, so it weaves
                // heard the launch but lost the track: turn away from where it was heard and run (the old "turn away" doctrine)
                if (t_ - k.lastSeen > 10) {
                    double dh = dist(k.estPos, s.pos);
                    if (t_ - k.lastSeen < 1500 && dh < db_.tuning.sprint_heard_km && dh < gd) { gd = dh; heardAt = k.estPos; guessing = true; }
                    continue;
                }
                Vec2 rel = s.pos - k.estPos; double d = len(rel);
                if (d >= bd || d < 1e-6) continue;
                double v = len(k.estVel); if (v < 1e-9) continue;
                double along = (rel.x * k.estVel.x + rel.y * k.estVel.y) / v;      // closing distance along its track
                double miss = std::sqrt(std::max(0.0, d * d - along * along));       // how far off its track we are
                if (along <= 0 || miss > 12) continue;
                bd = d; from = k.estPos; combing = true;
            }
            if (combing) { want = bearingDeg(from, s.pos); s.crewAct = 1; }
            else if (guessing) {
                // the spread was aimed where we were going to be: reverse our sideways motion relative to the shooter
                // so we end up far from that spot. Decided once per alarm, then held.
                if (t_ > s.dodgeUntil) {
                    double away = bearingDeg(heardAt, s.pos), a1 = normDeg(away + 90), a2 = normDeg(away - 90);
                    s.dodgeHeading = std::fabs(angleDiff(s.heading, a1)) > std::fabs(angleDiff(s.heading, a2)) ? a1 : a2;
                }
                s.dodgeUntil = t_ + 60;
                want = s.dodgeHeading; combing = true; s.crewAct = 2;
            }
        }
        const auto& TF = db_.tuning;
        // Follow-up 4 (Jared 2026-12-20): a shield-wall escort near a carrier steers into the track of a torpedo
        // closing on that carrier and takes it on its shell, at the risk of its own life.
        bool interposing = false;
        if (TF.interpose > 0 && s.cls->shell_kind == "block" && s.shellLeft > 0 && !s.jumping && s.cls->flank_kmh > 0) {
            double bestD = 1e18; Vec2 station;
            for (auto& cv : ships) {
                if (!cv.alive() || cv.side != s.side || cv.cls->bays <= 0 || cv.cls->station || dist(cv.pos, s.pos) > TF.interpose_km) continue;
                for (auto& [id, kp] : torpContactList(s.side)) { const Contact& k = *kp;
                    if (k.kind != ObjKind::Torp || k.gone || t_ - k.lastSeen > 10) continue;
                    double dk = dist(k.estPos, cv.pos); if (dk > TF.interpose_km || dk >= bestD || dk < 1e-6) continue;
                    Vec2 rel = cv.pos - k.estPos; double v = len(k.estVel); if (v < 1e-9) continue;
                    double along = (rel.x * k.estVel.x + rel.y * k.estVel.y) / v;
                    if (along <= 0 || std::sqrt(std::max(0.0, dk * dk - along * along)) > 3) continue;   // not running at this carrier
                    bestD = dk; station = cv.pos + (k.estPos - cv.pos) * (std::min(2.0, dk * 0.5) / dk);
                }
            }
            if (bestD < 1e17) {
                if (t_ >= s.interposeUntil) ev(s.side, 1, Ev::Note, s.id, -1, 0, 0, "Turning into the torpedo track to cover the carrier.");
                interposing = true; s.interposeUntil = t_ + 20; want = bearingDeg(s.pos, station); combing = false;
            }
        }
        // Follow-up 3 (Jared 2026-12-20): with shields low and nothing close, the captain stops on purpose so the
        // shield reactor can borrow main power, and gets under way again once they are back up or a threat shows.
        if (TF.recharge_ai > 0 && TF.wv2 > 0 && !s.cls->station && s.cls->shield > 0 && s.cls->flank_kmh > 0 && !s.jumping && !interposing && !combing
            && s.convoyTo < 0 && s.comp[size_t(Comp::ShieldGen)] != CompState::Destroyed && (s.recharging || s.shield < TF.recharge_low * s.cls->shield)) {
            bool safe = true;
            for (auto& [id, kp] : contactList(s.side)) { const Contact& k = *kp;
                if (k.gone || t_ - k.lastSeen > 300) continue;
                double dk = dist(k.estPos, s.pos);
                if (k.kind == ObjKind::Ship ? dk < TF.recharge_safe_km : dk < TF.recharge_air_km) { safe = false; break; }
            }
            if (TF.coast_guns > 0) for (auto& st : ships) if (st.alive() && st.side != s.side && knows(s.side, st.id) && coastCovers(st, s.pos, 5)) { safe = false; break; }   // never stop under coast guns
            if (!s.recharging && safe) { s.recharging = true; ev(s.side, 1, Ev::Note, s.id, -1, int(100 * s.shield / s.cls->shield), 0, "Shields low and nothing close. Stopping to recharge."); }
            else if (s.recharging && (!safe || s.shield >= TF.recharge_resume * s.cls->shield)) {
                s.recharging = false; ev(s.side, 1, Ev::Note, s.id, -1, int(100 * s.shield / s.cls->shield), 0, safe ? "Shields back up. Under way." : "Contact closing. Under way with what we have.");
            }
        } else s.recharging = false;
        double turn = s.cls->turn_dps * (s.comp[size_t(Comp::Engines)] == CompState::Destroyed ? 0.3 : 1.0) * DT;
        if (!s.coast.empty()) {   // the whole station turns to face the threat (faceThreats); a wrecked or captured yard stops it
            const bool can = s.turning && s.comp[size_t(Comp::Yard)] != CompState::Destroyed && s.heldBy[size_t(Comp::Yard)] == s.side;
            want = s.wantHeading; turn = can ? db_.tuning.coast_turn_dpm / 60 * DT : 0;
            s.turnedDeg += std::min(turn, std::fabs(angleDiff(s.heading, want)));
            if (std::fabs(angleDiff(s.heading, want)) < 1) s.turning = false;
        }
        double d = angleDiff(s.heading, want);
        s.heading = normDeg(s.heading + std::clamp(d, -turn, turn));
        double target = std::min(s.maxSpeed(), speedCap);
        // a carrier launching or recovering holds a steady, slow course
        if (s.cls->bays > 0 && t_ < s.baysOpenUntil && db_.tuning.launch_speed_kmh > 0) target = std::min(target, db_.tuning.launch_speed_kmh);
        if (s.evade && !combing) target *= 0.9;
        if (combing) target = std::min(s.maxSpeed(), speedCap);
        if (interposing) target = s.maxSpeed();
        if (s.recharging) target = 0;
        // terrain: inside an asteroid field (or about to enter one) the captain holds to safe speed, unless the ship is
        // fighting, dodging or covering: then it keeps its speed and takes the knocks (see doTerrain)
        if (!terrain.zones.empty() && !combing && !interposing && !s.evade && s.order.kind != ShipOrder::Attack) {
            Vec2 ahead = s.pos + headingVec(s.heading) * db_.terrain.edge_km;
            if (terrain.at(s.pos, ZoneKind::Asteroid) || terrain.at(ahead, ZoneKind::Asteroid)) target = std::min(target, safeSpeed(s));
        }
        double acc = s.cls->accel_kmhps * DT;
        s.speed += std::clamp(target - s.speed, -acc * 2, acc);
        if (s.speed < 0) s.speed = 0;
        s.pos += s.headingV() * (kmhToKms(s.speed) * DT);
    }
}

// ---------------------------------------------------------------- launches
void World::doLaunches() {
    for (size_t i = 0; i < ships.size(); ++i) {
        if (!ships[i].alive() || ships[i].launchQ.empty()) continue;
        if (!baysDown(ships[i])) continue;   // the bay shield must come down first (open and exposed while it does)
        if (ships[i].launchQ.front().readyAt > t_) continue;
        LaunchReq r = ships[i].launchQ.front(); ships[i].launchQ.pop_front();
        Ship& s = ships[i];
        const CraftClass* cc = db_.craft(r.craft);
        int have = s.hangar[r.craft]; int n = std::min(have, r.count);
        if (n <= 0 || !cc) continue;
        s.hangar[r.craft] -= n;
        Squadron q; q.id = nextId_++; q.side = s.side; q.cls = cc;
        int num = ++nextSquadNum_[s.side % 8];
        q.callsign = std::string(sqPrefix(cc->role)) + std::to_string(num);
        if (!sides[s.side].ai) std::transform(q.callsign.begin(), q.callsign.end(), q.callsign.begin(), ::tolower);
        q.count = q.launched = n; q.home = s.id; q.pos = s.pos; q.prevPos = s.pos; q.heading = s.heading; q.prevHeading = s.heading;
        q.skill = s.skill; q.mission = Mission(r.mission); q.target = r.target; q.point = r.point; q.guard = r.guard; q.groupTag = r.groupTag;
        if (cc->torps > 0) { int each = std::min(cc->torps, s.airTorps / n); q.torpsEach = each; s.airTorps -= each * n; q.runsLeft = std::max(1, std::min(each, int(db_.tuning.bomber_runs))); }
        q.launchedT = t_; q.enduranceLeft_s = cc->endurance_min * 60; q.boostLeft_s = cc->boost_min * 60;
        s.lastLaunchT = t_; s.baysOpenUntil = t_ + (30 + db_.tuning.bay_raise_s) * deckMul(s.side);
        squads.push_back(q);
        ev(s.side, 1, Ev::SquadronLaunched, q.id, q.target, n);
    }
    // escorts launched in the same group attach to that group's first strike squadron
    for (auto& q : squads) {
        if (!q.alive() || q.mission != Mission::Escort || q.guard >= 0) continue;
        for (auto& b : squads) if (b.alive() && b.side == q.side && b.groupTag == q.groupTag && q.groupTag != 0 && b.mission == Mission::Strike) { q.guard = b.id; break; }
        if (q.guard < 0 && t_ - q.launchedT > 120) q.mission = Mission::Return;
    }
}

bool World::baysDown(Ship& s) {
    // shield over the bays: down (open) while t < baysOpenUntil. Coming down takes bay_lower_s, and the bay is exposed meanwhile.
    if (t_ > s.baysOpenUntil && t_ >= s.bayLowerDoneT) s.bayLowerDoneT = t_ + db_.tuning.bay_lower_s * deckMul(s.side);
    s.baysOpenUntil = std::max(s.baysOpenUntil, t_ + 1);
    return t_ >= s.bayLowerDoneT;
}

Ship* World::nearestFriendlyCarrier(int side, Vec2 p) {
    Ship* best = nullptr; double bd = 1e18;
    for (auto& s : ships) if (s.alive() && s.side == side && s.cls->bays > 0 && !s.jumping) {
        double d = dist(s.pos, p); if (d < bd) { bd = d; best = &s; } }
    return best;
}

void World::landSquadron(Squadron& q, Ship& c) {
    c.hangar[q.cls->key] += q.count;
    c.airTorps += q.torpsEach * q.count;
    q.status = Status::Landed;
    c.baysOpenUntil = t_ + (30 + db_.tuning.bay_raise_s) * deckMul(c.side); c.lastLaunchT = t_;
    ev(q.side, 1, Ev::SquadronLanded, q.id, c.id, q.count);
    for (auto& sd : sides) { auto it = sd.contacts.find(q.id); if (it != sd.contacts.end()) it->second.gone = true; }
}

// ---------------------------------------------------------------- squadrons
void World::doSquadronMovement() {
    for (size_t i = 0; i < squads.size(); ++i) {
        if (!squads[i].alive()) continue;
        Squadron& q = squads[i];
        q.enduranceLeft_s -= DT;
        if (q.enduranceLeft_s <= 0) {
            q.status = Status::Lost;
            ev(q.side, 2, Ev::SquadronDestroyed, q.id, -1, q.count, 0, "ran out of fuel");
            q.count = 0; continue;
        }
        Ship* home = ship(q.home);
        if (!home || !home->alive() || home->jumping) { home = nearestFriendlyCarrier(q.side, q.pos); q.home = home ? home->id : -1; }
        double cruise = q.cls->speed_kmh;
        bool useBoost = false;
        // bingo fuel check
        if (q.mission != Mission::Return) {
            double back = home ? dist(q.pos, home->pos) / kmhToKms(cruise) : 0;
            if (back + 300 > q.enduranceLeft_s) {
                q.mission = Mission::Return;
                if (!q.bingoReported) { q.bingoReported = true; ev(q.side, 1, Ev::Bingo, q.id); }
            }
        }
        Vec2 goal = q.pos; bool haveGoal = false;
        q.engagedWith = -1;
        // two-launcher bombers: the ship with the most AA and point defence within bomber_flak_km of a target (the target itself counts)
        auto flakShip = [&](int targetId, int viewer) -> Ship* {
            Ship* t0 = ship(targetId); if (!t0 || !t0->alive()) return nullptr;
            Ship* best = nullptr; double bs = 0;
            for (auto& o : ships) if (o.alive() && o.side == t0->side && dist(o.pos, t0->pos) <= db_.tuning.bomber_flak_km) {
                if (o.id != targetId) { const Contact* k = contact(viewer, o.id); if (!k || k->gone) continue; }
                double sc = db_.tuning.aa_mix > 0 && o.cls->aaMix() ? o.cls->ciws_mounts + 2.0 * o.cls->sam_launchers + 0.5 * o.cls->flak_mounts : o.cls->aa_rating + o.cls->pd_rating; if (sc > bs) { bs = sc; best = &o; } }
            return best;
        };
        auto nearestEnemyAir = [&](Vec2 around, double radius, bool includeTorps) {
            int best = -1; double bd = radius;
            for (auto& [id, cp] : includeTorps ? contactList(q.side) : airContactList(q.side)) { const Contact& c = *cp;
                if (c.gone || c.lost || c.level < ContactLevel::Contact) continue;
                if (c.kind == ObjKind::Air || (includeTorps && c.kind == ObjKind::Torp)) {
                    double d = dist(c.estPos, around); if (d < bd) { bd = d; best = id; }
                }
            }
            return best;
        };
        switch (q.mission) {
        case Mission::CAP: {
            Ship* g = ship(q.guard); if (!g || !g->alive()) { g = home; q.guard = home ? home->id : -1; }
            if (!g) { q.mission = Mission::Return; break; }
            bool antiTorp = q.cls->anti_torp > 0;
            if (q.vectorTo >= 0) {   // vectored out by radar: meet the raid well before it reaches the ship we guard
                const Contact* vc = contact(q.side, q.vectorTo);
                if (!vc || vc->gone || t_ - vc->lastSeen > 120 || dist(vc->estPos, g->pos) > 220) q.vectorTo = -1;
                else {
                    int near = nearestEnemyAir(q.pos, 15, antiTorp);
                    int tg = near >= 0 ? near : q.vectorTo;
                    goal = contact(q.side, tg)->estPos; q.engagedWith = near; useBoost = true; haveGoal = true; break;
                }
            }
            int tgt = isBomber(q.cls) ? -1 : nearestEnemyAir(g->pos, 30, antiTorp);
            if (tgt >= 0) { goal = contact(q.side, tgt)->estPos; q.engagedWith = tgt; useBoost = true; }
            else goal = g->pos + headingVec(normDeg(t_ * 1.5 + q.id * 40)) * 5;
            haveGoal = true; break;
        }
        case Mission::Escort: {
            Squadron* g = squad(q.guard);
            if (!g || !g->alive() || g->mission == Mission::Return) { q.mission = Mission::Return; break; }
            int tgt = nearestEnemyAir(g->pos, 12, q.cls->anti_torp > 0);
            // card 5: when the strike reaches a carrier caught with its bay shield down, escorts with guns go in on the bays
            if (tgt < 0 && q.cls->ship_attack > 0) if (Ship* ts = ship(g->target)) if (ts->alive() && ts->cls->bays > 0 && t_ < ts->baysOpenUntil && dist(q.pos, ts->pos) < 12) {
                goal = ts->pos;
                if (dist(q.pos, ts->pos) <= 2.0) for (int k = 0; k < q.count; ++k) applyDamage(*ts, q.cls->ship_attack, DmgType::Beam, q.side, q.id, true);
                haveGoal = true; break;
            }
            // two-launcher bombers: while the bombers loop and reload, escorts with guns strafe the AA ship (escort_flak)
            if (tgt < 0 && q.cls->ship_attack > 0 && db_.tuning.escort_flak > 0 && g->swinging) if (Ship* fs = flakShip(g->target, q.side)) if (dist(q.pos, fs->pos) < 40) {
                goal = fs->pos; useBoost = true;
                if (dist(q.pos, fs->pos) <= 2.0) for (int k = 0; k < q.count; ++k) applyDamage(*fs, q.cls->ship_attack, DmgType::Beam, q.side, q.id, true);
                haveGoal = true; break;
            }
            if (tgt >= 0) { goal = contact(q.side, tgt)->estPos; q.engagedWith = tgt; }
            else goal = g->pos + headingVec(g->heading + 150) * 1.5;
            cruise = std::max(cruise, g->cls->speed_kmh); useBoost = tgt >= 0;
            if (dist(q.pos, g->pos) > 3 && tgt < 0) cruise = q.cls->speed_kmh * 1.1;
            haveGoal = true; break;
        }
        case Mission::Strike: {
            const Contact* c = contact(q.side, q.target);
            Ship* ts = ship(q.target);
            if (!ts || !ts->alive() || !c || c->gone) {
                // look for another target near the old one
                int best = -1; double bd = 40;
                for (auto& [id, k] : sides[q.side].contacts) if (k.kind == ObjKind::Ship && !k.gone && k.level >= ContactLevel::Contact) {
                    double d = dist(k.estPos, q.pos); if (d < bd) { bd = d; best = id; } }
                if (best >= 0) { q.target = best; c = contact(q.side, best); ts = ship(best); }
                else { q.mission = Mission::Return; break; }
            }
            Vec2 tp = c->estPos;
            // the squadron sees the target itself once close, unless it is cloaked and quiet
            double dTrue = dist(q.pos, ts->pos);
            bool ownEyes = dTrue <= q.cls->sensor_km * ts->cls->signature && !(ts->cloaked && dTrue > q.cls->sensor_km * 0.1);
            if (ownEyes) tp = ts->pos;
            if (!q.arrivedReported && dist(q.pos, tp) < 40) { q.arrivedReported = true; ev(q.side, 2, Ev::SquadronOnTarget, q.id, q.target, q.count); }
            useBoost = true;
            const Tuning& TB = db_.tuning;
            if (q.swinging) {
                // between passes: loop wide outside the AA while the launchers reload, then turn in for the next run
                if (dist(q.pos, q.point) >= 2) { goal = q.point; haveGoal = true; break; }
                bool go = t_ >= q.reloadUntil;
                if (go && TB.bomber_together > 0 && q.groupTag && t_ < q.holdUntil)   // the whole strike turns in together
                    for (auto& b : squads) if (&b != &q && b.alive() && b.side == q.side && b.groupTag == q.groupTag && b.swinging && (dist(b.pos, b.point) >= 2 || t_ < b.reloadUntil)) { go = false; break; }
                if (!go) { goal = q.point + headingVec(normDeg(t_ * 6 + q.id * 40)) * 3; useBoost = false; haveGoal = true; break; }
                q.swinging = false;
                if (q.mainTarget >= 0 && q.mainTarget != q.target) if (Ship* m = ship(q.mainTarget)) if (m->alive()) { q.target = q.mainTarget; goal = m->pos; haveGoal = true; break; }
            }
            // first pass of a two-launcher strike: go for the escorts' point defence first (bomber_flak_first)
            if (TB.bomber_runs > 1 && TB.bomber_flak_first > 0 && q.mainTarget < 0 && q.torpsEach > 0 && dist(q.pos, tp) < 40 && !(ts->cls->station && TB.bomber_flak_station == 0)) {   // a station is its own flak: strike it
                q.mainTarget = q.target;
                bool big = true;
                if (TB.bomber_flak_first >= 2) {   // automatic: only a strike whose first pass can swamp the escort's close-in defence goes for it
                    int n = 0;
                    for (auto& b : squads) if (b.alive() && b.side == q.side && b.torpsEach > 0 && (&b == &q || (q.groupTag && b.groupTag == q.groupTag)))
                        n += b.count * (b.runsLeft > 1 ? (b.torpsEach + b.runsLeft - 1) / b.runsLeft : b.torpsEach);
                    big = n >= TB.bomber_flak_auto_torps;
                }
                if (big) if (Ship* fs = flakShip(ts->id, q.side)) if (fs->id != ts->id) { q.target = fs->id; goal = fs->pos; haveGoal = true; break; }
            }
            // the strike gathers outside the AA and fires together, from two sides (bomber_together)
            if (TB.bomber_runs > 1 && TB.bomber_together > 0 && q.groupTag && q.torpsEach > 0 && !q.setupDone && dist(q.pos, tp) <= (TB.aa_mix > 0 && TB.bomber_setup_outside > 0 && ts->cls->station && ts->cls->sam_launchers > 0 ? std::max(TB.bomber_setup_km, ts->cls->sam_range_km + 3) : TB.bomber_setup_km) + 3) {
                if (!q.holding) {
                    int rank = 0; for (auto& b : squads) if (b.alive() && b.side == q.side && b.groupTag == q.groupTag && b.torpsEach > 0 && b.id < q.id) ++rank;
                    q.holding = true; q.holdUntil = t_ + TB.bomber_hold_s;
                    double setupKm = TB.bomber_setup_km;   // gather outside the target's missile reach (air defence mix), not under it
                    if (TB.aa_mix > 0 && TB.bomber_setup_outside > 0 && ts->cls->station && ts->cls->sam_launchers > 0) setupKm = std::max(setupKm, ts->cls->sam_range_km + 3);
                    q.point = tp + headingVec(normDeg(bearingDeg(tp, q.pos) + (rank % 2 ? 45 : -45))) * setupKm;
                }
                bool go = t_ >= q.holdUntil;
                if (!go) { go = true; for (auto& b : squads) if (&b != &q && b.alive() && b.side == q.side && b.groupTag == q.groupTag && b.mission == Mission::Strike && b.torpsEach > 0 && !b.setupDone && !(b.holding && dist(b.pos, b.point) < 2)) { go = false; break; } }
                if (go && dist(q.pos, q.point) >= 2 && t_ < q.holdUntil) go = false;
                if (!go) { goal = dist(q.pos, q.point) < 2 ? q.point + headingVec(normDeg(t_ * 6 + q.id * 40)) * 3 : q.point; useBoost = false; haveGoal = true; break; }
                q.setupDone = true; q.holding = false;
                for (auto& b : squads) if (b.alive() && b.side == q.side && b.groupTag == q.groupTag && b.holding && dist(b.pos, b.point) < 2) { b.setupDone = true; b.holding = false; }
            }
            if (ownEyes && q.torpsEach > 0 && dTrue <= (TB.bomber_runs > 1 && TB.bomber_release_km > 0 ? TB.bomber_release_km : q.cls->release_km)) {
                const TorpClass* tc = db_.torp(q.cls->torp_type);
                if (ts->cls->station && TB.bomber_station_one_pass > 0) q.runsLeft = 1;   // a station can't dodge: reload on the spot and ripple the whole load in one run
                const int drop = q.runsLeft > 1 ? (q.torpsEach + q.runsLeft - 1) / q.runsLeft : q.torpsEach;   // two launchers: a pair per pass
                int n = drop * q.count;
                if (tc) {
                    Vec2 lead = ts->pos + objVel(ts->id) * (dTrue / kmhToKms(tc->speed_kmh));
                    for (int k = 0; k < n; ++k) spawnTorp(q.side, q.id, tc, q.pos + Vec2(rng_.normal() * 0.3, rng_.normal() * 0.3), normDeg(bearingDeg(q.pos, lead) + rng_.normal() * 3 * db_.tuning.sk(db_.tuning.bomber_aim, crewSkill(q.side, q.skill))), ts->id);
                }
                q.torpsEach -= drop; --q.runsLeft;
                if (q.torpsEach > 0 && q.runsLeft > 0 && !(TB.bomber_breakoff > 0 && q.count < q.launched * TB.bomber_breakoff)) {
                    // fly on past the target and loop wide while the launchers reload, then come back for the next pass
                    q.swinging = true;
                    q.reloadUntil = TB.bomber_reload_s > 0 ? t_ + std::max(30.0, TB.bomber_reload_s - (q.skill - 0.5) * TB.bomber_reload_skill_s) : t_;
                    q.holdUntil = q.reloadUntil + TB.bomber_hold_s;
                    q.point = TB.bomber_turn_away > 0   // drop and turn away, back out of the AA the way they came, or fly on past the target
                        ? ts->pos + headingVec(normDeg(bearingDeg(ts->pos, q.pos) + (q.id % 2 ? 20 : -20))) * db_.tuning.bomber_swing_km
                        : ts->pos + headingVec(normDeg(q.heading + (q.id % 2 ? 50 : -50))) * db_.tuning.bomber_swing_km;
                    ev(q.side, 2, Ev::StrikeReleased, q.id, q.target, n);
                    goal = q.point; haveGoal = true; break;
                }
                q.torpsEach = 0;
                ev(q.side, 2, Ev::StrikeReleased, q.id, q.target, n);
                q.mission = Mission::Return; break;
            }
            if (ownEyes && q.torpsEach == 0 && q.cls->ship_attack > 0 && dTrue <= 2.0) {
                // strafing run: beam damage, only matters against light shields
                double hits = q.count;
                for (int k = 0; k < int(hits); ++k) applyDamage(*ts, q.cls->ship_attack, DmgType::Beam, q.side, q.id, true);
                if (q.searchUntil < 0) q.searchUntil = t_ + 60;
                if (t_ > q.searchUntil) { q.mission = Mission::Return; break; }
            }
            if (!ownEyes && dist(q.pos, tp) < 3) {
                if (q.searchUntil < 0) q.searchUntil = t_ + 180;
                if (t_ > q.searchUntil) { ev(q.side, 2, Ev::TargetNotFound, q.id, q.target); q.mission = Mission::Return; break; }
                tp = tp + headingVec(normDeg(t_ * 3)) * 6;
            }
            goal = tp; haveGoal = true; break;
        }
        case Mission::Scout: {
            if (dist(q.pos, q.point) < 2) { goal = q.point + headingVec(normDeg(t_ * 1.0 + q.id * 30)) * 8; if (!q.arrivedReported) { q.arrivedReported = true; ev(q.side, 1, Ev::SquadronOnTarget, q.id, -1, q.count); } }
            else goal = q.point;
            haveGoal = true; break;
        }
        case Mission::Return: break;
        }
        if (q.mission == Mission::Return) {
            if (home) {
                goal = home->pos; haveGoal = true;
                if (dist(q.pos, home->pos) < 1.5 && baysDown(*home)) { landSquadron(q, *home); continue; }
            } else { haveGoal = false; }
        }
        double speed = cruise;
        if (useBoost && q.boostLeft_s > 0 && q.cls->boost_kmh > 0) { speed = q.cls->boost_kmh; q.boostLeft_s -= DT; }
        if (!terrain.zones.empty() && terrain.at(q.pos, ZoneKind::Asteroid)) speed = std::min(speed, db_.terrain.safe_craft);   // pilots thread the rocks
        if (haveGoal) {
            double d = dist(q.pos, goal);
            if (d > 1e-6) {
                q.heading = bearingDeg(q.pos, goal);
                double stepKm = std::min(d, kmhToKms(speed) * DT);
                q.pos += headingVec(q.heading) * stepKm;
            }
        } else q.pos += headingVec(q.heading) * (kmhToKms(speed) * DT);
    }
}

void World::spawnTorp(int side, int launcher, const TorpClass* tc, Vec2 pos, double heading, int target) {
    Torpedo t; t.id = nextId_++; t.side = side; t.launcher = launcher; t.target = target; t.cls = tc;
    t.pos = pos; t.prevPos = pos; t.heading = heading; t.rangeLeft = tc->range_km; t.hp = tc->hp;
    torps.push_back(t);
}

void World::launchTorps(Ship& s, int targetObj, int n) {
    const TorpClass* tc = db_.torp(s.cls->torp_type);
    const Contact* c = contact(s.side, targetObj);
    if (!tc || !c) return;
    if (n <= 0) n = s.cls->torp_tubes;
    n = std::min({n, s.cls->torp_tubes, s.torpsLeft});
    if (n <= 0) return;
    double d = dist(s.pos, c->estPos);
    double sprintKm = tc->sprint_kmh > 0 ? std::min(d, tc->sprint_km) : 0;
    double runS = sprintKm / kmhToKms(tc->sprint_kmh > 0 ? tc->sprint_kmh : tc->speed_kmh) + (d - sprintKm) / kmhToKms(tc->speed_kmh);
    Vec2 lead = c->estPos + c->estVel * runS;
    double brg = bearingDeg(s.pos, lead);
    for (int k = 0; k < n; ++k) spawnTorp(s.side, s.id, tc, s.pos, normDeg(brg + (k - (n - 1) / 2.0) * 2.0), targetObj);
    s.torpsLeft -= n; s.torpReadyT = t_ + s.cls->torp_reload_s; s.lastFiredT = t_;
    ev(s.side, 2, Ev::TorpsLaunched, s.id, targetObj, n);
    if (s.torpsLeft == 0) ev(s.side, 1, Ev::AmmoOut, s.id, -1, 0, 0, "torpedoes");
}

// Anti-radiation missiles: aimed at a radar the ship can hear; no contact needed beyond the emission itself.
void World::launchArms(Ship& s, int targetObj, int n) {
    const TorpClass* tc = db_.torp(s.cls->arm_type);
    const Ship* e = ship(targetObj);
    if (!tc || !e || !hearsRadar(s, *e) || t_ < s.armReadyT) return;
    if (n <= 0) n = s.cls->arm_salvo;
    n = std::min({n, s.cls->arm_salvo, s.armsLeft});
    if (n <= 0 || dist(s.pos, e->pos) > tc->range_km * 0.95) return;
    double brg = bearingDeg(s.pos, e->pos);
    for (int k = 0; k < n; ++k) spawnTorp(s.side, s.id, tc, s.pos, normDeg(brg + (k - (n - 1) / 2.0) * 1.0), targetObj);
    s.armsLeft -= n; s.armReadyT = t_ + s.cls->arm_reload_s; s.lastFiredT = t_;
    ev(s.side, 2, Ev::TorpsLaunched, s.id, targetObj, n, 0, "anti-radiation missiles");
    if (s.armsLeft == 0) ev(s.side, 1, Ev::AmmoOut, s.id, -1, 0, 0, "anti-radiation missiles");
}

// ---------------------------------------------------------------- torpedoes
void World::doTorpedoes() {
    std::map<std::pair<int,int>, int> hits; // (victim, launcher) -> count
    struct Pending { int victim, side, launcher; double dmg; };
    std::vector<Pending> pending;
    for (auto& t : torps) {
        if (!t.alive) continue;
        Ship* tg = ship(t.target);
        if (tg && tg->alive()) {
            double d = dist(t.pos, tg->pos);
            double seek = t.cls->seeker_km * (tg->cloaked ? 0.5 : 1.0);
            double turnMul = 1;
            if (!terrain.zones.empty() && (terrain.at(t.pos, ZoneKind::Radiation) || terrain.at(tg->pos, ZoneKind::Radiation))) { seek *= db_.terrain.radiation_seeker; turnMul = db_.terrain.radiation_seeker; }   // guidance scrambled
            if (t.cls->seeks_radar) seek = tg->cloaked || tg->comp[size_t(Comp::Sensors)] == CompState::Destroyed ? 0 : 1e9;   // rides the beam while the radar radiates
            if (d <= seek) {
                t.homing = true;
                Vec2 lead = tg->pos + objVel(tg->id) * (d / kmhToKms(t.cls->speedAt(t.cls->range_km - t.rangeLeft, t.homing)));
                double want = bearingDeg(t.pos, lead);
                t.heading = normDeg(t.heading + std::clamp(angleDiff(t.heading, want), -t.cls->turn_dps * turnMul * DT, t.cls->turn_dps * turnMul * DT));
            }
        }
        double stepKm = kmhToKms(t.cls->speedAt(t.cls->range_km - t.rangeLeft, t.homing)) * DT;
        t.pos += headingVec(t.heading) * stepKm; t.rangeLeft -= stepKm;
        if (t.rangeLeft <= 0) { t.alive = false; continue; }
        if (!terrain.zones.empty()) if (const Zone* z = terrain.at(t.pos, ZoneKind::Asteroid))   // terrain: a run through rock may end on one
            if (terrRng_.chance(1 - std::pow(1 - db_.terrain.asteroid_torp_10km, stepKm / 10 * z->strength))) {
                t.alive = false; Impact im; im.p = t.pos; im.side = t.side; im.type = DmgType::Torp; impacts.push_back(im); continue; }
        for (auto& s : ships) {
            if (!s.alive() || s.side == t.side) continue;
            double catchKm = s.cls->radius_km + 0.1;
            if (db_.tuning.interpose > 0 && t_ < s.interposeUntil && s.shellLeft > 0) catchKm += db_.tuning.interpose_catch_km;   // a shield wall turning into the track
            if (dist(s.pos, t.pos) <= catchKm) {
                t.alive = false;
                if (t.cls->seeks_radar) {   // wrecks the radar it rides in on; small warhead otherwise
                    if (s.comp[size_t(Comp::Sensors)] != CompState::Destroyed) { s.comp[size_t(Comp::Sensors)] = CompState::Destroyed; ev(s.side, 2, Ev::Component, s.id, -1, int(Comp::Sensors), 1); }
                }
                hits[{s.id, t.launcher}]++;
                pending.push_back({s.id, t.side, t.launcher, t.cls->damage});
                { Impact im; im.p = t.pos; im.side = t.side; im.ship = s.id; im.type = DmgType::Torp; impacts.push_back(im); }
                break;
            }
        }
    }
    for (auto& [k, n] : hits) {
        const Ship* v = ship(k.first); if (!v) continue;
        int lside = -1; if (auto ls = ship(k.second)) lside = ls->side; else if (auto lq = squad(k.second)) lside = lq->side;
        ev(v->side, 3, Ev::TorpHit, v->id, k.second, n);
        if (lside >= 0 && knows(lside, v->id)) ev(lside, 2, Ev::TorpHit, k.second, v->id, n, 1);
    }
    for (auto& p : pending) if (Ship* v = ship(p.victim)) applyDamage(*v, p.dmg, DmgType::Torp, p.side, p.launcher);
}

// ---------------------------------------------------------------- gunnery
double World::gunAimError(const Ship& s, const Contact& c, double r, double dispersion) const {
    double sigma = r * (dispersion >= 0 ? dispersion : s.cls->gun.dispersion) * db_.tuning.sk(db_.tuning.gun_scatter, crewSkill(s.side, s.skill));
    if (s.comp[size_t(Comp::Sensors)] != CompState::Ok) sigma *= 1.5;
    if (c.level == ContactLevel::Blip) sigma += 2.0;
    return sigma;
}

int World::pickGunTarget(Ship& s) {
    const auto& g = s.cls->gun;
    auto ok = [&](int obj, double maxR, ContactLevel minL) {
        const Contact* c = contact(s.side, obj);
        if (!c || c->gone || c->kind != ObjKind::Ship || c->level < minL || t_ - c->lastSeen > 5) return false;
        return dist(s.pos, c->estPos) <= maxR;
    };
    if (s.order.kind == ShipOrder::Attack && ok(s.order.target, g.max_range_km, ContactLevel::Blip)) return s.order.target;
    if (s.fire == FireMode::Return && t_ - s.lastHitT > 120 && t_ - s.underFireReportT > 120) return -1;
    if (s.gunTarget >= 0 && ok(s.gunTarget, g.range_km, ContactLevel::Contact)) return s.gunTarget;
    int best = -1; double bd = 1e18;
    auto consider = [&](int id, const Contact& c) {
        // same test as ok(id, g.range_km, Contact), on the entry we already hold (no second map lookup)
        if (c.gone || c.kind != ObjKind::Ship || c.level < ContactLevel::Contact || t_ - c.lastSeen > 5) return;
        double d = dist(s.pos, c.estPos);
        if (!(d <= g.range_km)) return;
        if (d < bd) { bd = d; best = id; }
    };
    // speed-up (2026-12-21): during doGunnery only fresh ship contacts can pass, and none turns fresh until the next
    // sensor sweep, so scan the shortlist doGunnery built (same order, same test)
    if (gunCandsOn_) for (auto& [id, cp] : gunCands_[size_t(s.side)]) consider(id, *cp);
    else for (auto& [id, cp] : shipContactList(s.side)) consider(id, *cp);
    return best;
}

bool World::fireSalvo(Ship& s, int targetObj, const Contact& c, bool secondary, CoastBattery* coast) {
    const auto& g = coast ? s.cls->coast : secondary ? s.cls->sec : s.cls->gun;
    // turret arcs (Jared 2026-12-24): only the turrets that can point at the target fire; none bears, hold fire
    const int fitted = !coast && !secondary && !s.coast.empty() && db_.tuning.station_main_guns > 0 ? int(db_.tuning.station_main_guns) : g.shells;
    int shells = fitted;
    if (db_.tuning.gun_arcs > 0 && !g.arcs.empty()) {
        shells = int(std::lround(fitted * g.bearShare(bearingDeg(s.pos, c.estPos) - s.heading)));
        if (shells <= 0) return false;
    }
    double r = dist(s.pos, c.estPos);
    double flight = r / g.shell_kms;
    Vec2 aim = c.estPos + c.estVel * flight;
    flight = dist(s.pos, aim) / g.shell_kms; aim = c.estPos + c.estVel * flight;
    Salvo sv; sv.side = s.side; sv.firer = s.id; sv.target = targetObj; sv.fireT = t_; sv.origin = s.pos; sv.impactT = t_ + flight; sv.damage = g.damage;
    AmmoPick pick = s.ammo;
    if (coast) pick = AmmoPick::AP;
    if (secondary) pick = AmmoPick::HE;   // secondaries fire common shell at thin hulls
    if (pick == AmmoPick::Auto) {
        const Ship* ts = ship(targetObj);
        bool heavy = c.best >= ContactLevel::Identified && ts ? (ts->cls->tier <= Tier::Cruiser) : true;
        pick = heavy ? AmmoPick::AP : AmmoPick::HE;
    }
    sv.type = pick == AmmoPick::HE ? DmgType::HE : DmgType::AP;
    double sigma = secondary || coast ? gunAimError(s, c, r, g.dispersion) : gunAimError(s, c, r);
    if (db_.tuning.wv2 > 0) {   // tentative: the target jinks sideways during the shell's flight; the whole salvo shares the miss
        const Ship* ts = ship(targetObj);
        if (ts && ts->cls->jink_g > 0 && ts->speed > db_.tuning.regen_stop_kmh) {
            double a = ts->cls->jink_g * 9.81e-3, tf = dist(s.pos, aim) / g.shell_kms, J = db_.tuning.jink_skill;
            double sj = a * tf * tf / 4 * (1 + J * (crewSkill(ts->side, ts->skill) - 0.5)) * (1 - J * (crewSkill(s.side, s.skill) - 0.5));
            Vec2 los = aim - s.pos; double L = std::sqrt(los.x * los.x + los.y * los.y);
            if (L > 1e-6) { Vec2 perp(-los.y / L, los.x / L); aim = aim + perp * (rng_.normal() * sj); }
        }
    }
    for (int k = 0; k < shells; ++k) sv.points.push_back(aim + Vec2(rng_.normal() * sigma, rng_.normal() * sigma));
    sv.coast = coast != nullptr;
    salvos.push_back(sv);
    if (coast) {
        coast->rounds--; s.coastShots += shells; s.lastFiredT = t_;
        coast->readyT = t_ + g.reload_s * db_.tuning.sk(db_.tuning.gun_reload, crewSkill(s.side, s.skill)) * (coast->state == CompState::Damaged ? 2 : 1);
        return true;
    }
    if (secondary) {
        s.secLeft--; s.lastFiredT = t_;
        s.secReadyT = t_ + g.reload_s * db_.tuning.sk(db_.tuning.gun_reload, crewSkill(s.side, s.skill)) * (s.comp[size_t(Comp::Guns)] == CompState::Damaged ? 2 : 1);
        return true;
    }
    s.salvosLeft--; s.lastFiredT = t_;
    double reload = g.reload_s * db_.tuning.sk(db_.tuning.gun_reload, crewSkill(s.side, s.skill)) * (s.comp[size_t(Comp::Guns)] == CompState::Damaged ? 2 : 1);
    s.gunReadyT = t_ + reload;
    if (targetObj != s.lastEngagedTarget) { s.lastEngagedTarget = targetObj; ev(s.side, 2, Ev::Engaging, s.id, targetObj, 0, r); }
    if (s.salvosLeft == g.salvos / 4) ev(s.side, 2, Ev::AmmoLow, s.id, -1, s.salvosLeft, 0, "main battery");
    if (s.salvosLeft == 0) ev(s.side, 2, Ev::AmmoOut, s.id, -1, 0, 0, "main battery");
    return true;
}

void World::doGunnery() {
    gunCands_.assign(sides.size(), {});
    for (size_t i = 0; i < sides.size(); ++i)
        for (auto& [id, cp] : shipContactList(int(i))) { const Contact& c = *cp;
            if (!c.gone && c.level >= ContactLevel::Contact && t_ - c.lastSeen <= 5) gunCands_[i].emplace_back(id, cp); }
    gunCandsOn_ = true;
    for (size_t idx : fairOrder(ships.size(), rng_)) { auto& s = ships[idx];
        if (!s.alive() || !s.cls->gun.present() || s.salvosLeft <= 0 || s.jumping) continue;
        if (s.fire == FireMode::Hold || s.comp[size_t(Comp::Guns)] == CompState::Destroyed || t_ < s.gunReadyT) continue;
        if (s.cloaked) continue;
        int tgt = pickGunTarget(s);
        s.gunTarget = tgt;
        if (tgt < 0) continue;
        fireSalvo(s, tgt, *contact(s.side, tgt));
    }
    gunCandsOn_ = false;
    if (db_.tuning.secondary > 0) doSecondaries();
    if (db_.tuning.coast_guns > 0) doCoastGuns();
}

// Follow-up 1 (Jared 2026-12-20): the secondary battery picks its own targets, the nearest destroyer or smaller
// inside its range. It never wastes shells on a cruiser or bigger. It shares fire control with the main battery.
void World::doSecondaries() {
    for (size_t idx : fairOrder(ships.size(), rng_)) { auto& s = ships[idx];
        const auto& g = s.cls->sec;
        if (!s.alive() || !g.present() || s.secLeft <= 0 || s.jumping || s.cloaked) continue;
        if (s.fire == FireMode::Hold || s.comp[size_t(Comp::Guns)] == CompState::Destroyed || t_ < s.secReadyT) continue;
        if (s.fire == FireMode::Return && t_ - s.lastHitT > 120 && t_ - s.underFireReportT > 120) continue;
        int best = -1; double bd = 1e18;
        for (auto& [id, cp] : contactList(s.side)) { const Contact& c = *cp;
            if (c.gone || c.kind != ObjKind::Ship || c.level < ContactLevel::Contact || t_ - c.lastSeen > 5) continue;
            const ShipClass* k = c.cls; if (!k) if (const Ship* t = ship(id)) k = t->cls;
            if (!k || k->tier < Tier::Destroyer) continue;
            double d = dist(s.pos, c.estPos);
            if (d <= g.range_km && d < bd) { bd = d; best = id; }
        }
        if (best >= 0) fireSalvo(s, best, *contact(s.side, best), true);
    }
}

// Coast guns (Jared 2026-12-24): each battery picks its own target inside its arc. It wants big ships and transports, above
// all any that have stopped, and leaves small moving ships to the main guns unless they come close.
bool World::coastBears(const Ship& st, size_t i, Vec2 p, double extraKm) const {
    if (!st.coastWorking(i) || dist(st.pos, p) > st.cls->coast.range_km + extraKm) return false;
    return std::fabs(angleDiff(normDeg(st.heading + st.coast[i].facing), bearingDeg(st.pos, p))) <= st.cls->coast_arc_deg / 2;
}

void World::doCoastGuns() {
    for (auto& s : ships) {
        if (!s.alive() || s.coast.empty() || s.fire == FireMode::Hold) continue;
        if (s.fire == FireMode::Return && t_ - s.lastHitT > 120 && t_ - s.underFireReportT > 120) continue;
        for (size_t i = 0; i < s.coast.size(); ++i) {
            auto& b = s.coast[i];
            if (b.rounds <= 0 || t_ < b.readyT || !s.coastWorking(i)) continue;
            int best = -1; double bs = -1e18;
            for (auto& [id, cp] : contactList(s.side)) { const Contact& c = *cp;
                if (c.gone || c.kind != ObjKind::Ship || c.level < ContactLevel::Contact || t_ - c.lastSeen > 5 || !coastBears(s, i, c.estPos)) continue;
                const ShipClass* k = c.cls; if (!k) if (const Ship* t = ship(id)) k = t->cls;
                if (!k) continue;
                const double d = dist(s.pos, c.estPos); const bool stopped = len(c.estVel) < kmhToKms(6);
                const bool small = k->tier == Tier::Destroyer || k->tier == Tier::Light;
                if (small && !stopped && d > 25) continue;
                double score = (small ? 60 : k->tier == Tier::Cruiser ? 200 : k->tier == Tier::Auxiliary ? 250 : 300) + (stopped ? 400 : 0) - d * 4;
                if (score > bs) { bs = score; best = id; }
            }
            if (best >= 0) fireSalvo(s, best, *contact(s.side, best), false, &b);
        }
    }
}

// Once a minute the station's captain picks the bearing with the most dangerous ships on it, the near and heavy ones
// first, and turns the middle of the coast guns' cover that way. With nothing on the plot it faces the way the fleet
// expects the enemy. It ignores errors under 10 degrees, so it isn't always turning.
void World::faceThreats() {
    if (db_.tuning.coast_turn_dpm <= 0) return;
    for (auto& s : ships) {
        if (!s.alive() || s.coast.empty()) continue;
        Vec2 mid{0, 0}; for (auto& b : s.coast) mid += headingVec(b.facing);
        const double face = bearingDeg({0, 0}, mid);
        std::vector<std::pair<double, double>> seen;   // bearing, weight
        for (auto& [id, cp] : contactList(s.side)) { const Contact& c = *cp;
            if (c.gone || c.kind != ObjKind::Ship || t_ - c.lastSeen > 3 * 3600) continue;
            const ShipClass* k = c.cls; if (!k) if (const Ship* t = ship(id)) k = t->cls;
            if (!k) continue;
            const double d = dist(s.pos, c.estPos) / 60;
            const double w = k->tier <= Tier::Capital ? 3 : k->tier == Tier::Cruiser || k->tier == Tier::Auxiliary ? 2 : 0.5;
            seen.push_back({bearingDeg(s.pos, c.estPos), w / (1 + d * d)});
        }
        double brg = bearingDeg({0, 0}, sides[size_t(s.side)].searchDir), top = 0;
        for (auto& [b, bw] : seen) {
            double sum = 0, off = 0;
            for (auto& [o, w] : seen) if (double a = angleDiff(b, o); std::fabs(a) <= 60) { sum += w; off += w * a; }
            if (sum > top + 1e-9) { top = sum; brg = normDeg(b + off / sum); }
        }
        s.wantHeading = normDeg(brg - face);
        if (std::fabs(angleDiff(s.heading, s.wantHeading)) > 10) s.turning = true;
    }
}

void World::doSalvoImpacts() {
    for (size_t idx : fairOrder(salvos.size(), rng_)) { auto& sv = salvos[idx];
        if (sv.impactT > t_) continue;
        int hitsOnTarget = 0, strayHits = 0; int strayShip = -1;
        for (auto& p : sv.points) {
            Impact im; im.p = p; im.side = sv.side; im.type = sv.type;
            for (auto& s : ships) if (s.alive() && s.side != sv.side && dist(s.pos, p) <= s.cls->radius_km) { im.ship = s.id; break; }
            impacts.push_back(im);
            for (auto& s : ships) {
                if (!s.alive() || s.side == sv.side) continue;
                if (dist(s.pos, p) <= s.cls->radius_km) {
                    // terrain: a ship in an asteroid field has rock around it; some shells hit that instead
                    if (!terrain.zones.empty()) if (const Zone* z = terrain.at(s.pos, ZoneKind::Asteroid))
                        if (terrRng_.chance((1 - db_.terrain.asteroid_gun) * z->strength)) break;
                    applyDamage(s, sv.damage, sv.type, sv.side, sv.firer);
                    if (s.id == sv.target) ++hitsOnTarget; else { ++strayHits; strayShip = s.id; }
                    break;
                }
            }
        }
        Ship* tg = ship(sv.target);
        if (tg && tg->alive() && t_ - tg->underFireReportT > 120) {
            tg->underFireReportT = t_;
            ev(tg->side, 2, Ev::UnderFire, tg->id, sv.firer, hitsOnTarget);
        }
        if (sv.coast) if (Ship* f = ship(sv.firer)) f->coastHits += hitsOnTarget;
        ev(sv.side, 0, Ev::SalvoResult, sv.firer, sv.target, hitsOnTarget, double(sv.points.size()));
        if (strayHits > 0 && !knows(sv.side, strayShip))
            ev(sv.side, 2, Ev::Note, sv.firer, -1, strayHits, 0, "Secondary explosions near the fall of shot. Something else was out there.");
    }
    salvos.erase(std::remove_if(salvos.begin(), salvos.end(), [&](const Salvo& s) { return s.impactT <= t_; }), salvos.end());
}

// ---------------------------------------------------------------- damage
void World::applyDamage(Ship& s, double raw, DmgType type, int srcSide, int srcObj, bool fromAir) {
    if (!s.alive()) return;
    s.lastHitT = t_;
    if (fromAir && s.cls->bays > 0 && t_ < s.baysOpenUntil && s.comp[size_t(Comp::Bays)] != CompState::Destroyed) {
        // the bay shield is down (launching, recovering, or still lowering/raising): any fighter can shoot into the bays,
        // no disruptor needed. Only a share of the fire goes in, but it lands on the bays and the hull behind them.
        double in = raw * db_.tuning.bay_strafe_frac;
        if (s.cls->station) {
            s.compDmg[size_t(Comp::Bays)] += in * 2.5;
            auto& st = s.comp[size_t(Comp::Bays)];
            CompState ns = s.compDmg[size_t(Comp::Bays)] >= s.cls->station_comp_hp ? CompState::Destroyed : s.compDmg[size_t(Comp::Bays)] >= s.cls->station_comp_hp * 0.5 ? CompState::Damaged : CompState::Ok;
            if (int(ns) > int(st)) { st = ns; ev(s.side, 2, Ev::Component, s.id, -1, int(Comp::Bays), st == CompState::Destroyed ? 1 : 0); }
        } else {
            s.hull -= in;
            if (s.hull <= 0) { destroyShip(s, srcSide); return; }
            if (rng_.chance(db_.tuning.bay_comp_chance)) {
                if (db_.tuning.bay_share > 0) { hitBays(s, srcObj); return; }
                auto& st = s.comp[size_t(Comp::Bays)];
                st = st == CompState::Ok ? CompState::Damaged : CompState::Destroyed;
                ev(s.side, 2, Ev::Component, s.id, -1, int(Comp::Bays), st == CompState::Destroyed ? 1 : 0);
            }
        }
    }
    const auto& TW = db_.tuning;
    if (TW.wv2 > 0 && !s.cls->station) {
        // tentative weapons rules (Jared 2026-12-20): weapons comparison doc, gun rules 3, 5, 8 and the shield shell
        auto wreck = [&](std::initializer_list<Comp> l) {
            std::vector<Comp> o(l); Comp c = o[size_t(rng_.below(int(o.size())))];
            auto& st = s.comp[size_t(c)]; if (st == CompState::Destroyed) return;
            st = st == CompState::Ok ? CompState::Damaged : CompState::Destroyed; s.compHitT[size_t(c)] = t_;
            ev(s.side, 2, Ev::Component, s.id, -1, int(c), st == CompState::Destroyed ? 1 : 0);
            if (c == Comp::ShieldGen && st == CompState::Destroyed) s.shield = 0;
        };
        if (type == DmgType::AP && s.cls->tier > Tier::Cruiser) raw *= TW.overpen;   // big AP goes straight through thin hulls
        if (s.shellLeft > 0 && rng_.chance(TW.interpose > 0 && t_ < s.interposeUntil ? 1.0 : s.cls->shell_cover)) {   // turned into it: the shell takes it
            if (type != DmgType::Torp && raw < TW.shell_threshold) return;          // bounced off the shell
            double f = type == DmgType::Torp ? 1.0 : type == DmgType::AP ? 0.6 : type == DmgType::HE ? 0.3 : 0.1;
            double eff = raw * f;
            if (eff <= s.shellLeft) { s.shellLeft -= eff; raw = 0; } else { raw = (eff - s.shellLeft) / f; s.shellLeft = 0; }
            double full = s.cls->shell_t * TW.t_raw;
            if (s.cls->shell_kind == "block" && !s.emittersLost && s.shellLeft < full * 0.5) { s.emittersLost = true; s.shield *= 0.5; }
            if (s.shellLeft <= 0) ev(s.side, 2, Ev::Note, s.id, -1, 0, 0, "The shell is gone. Nothing left between us and them.");
            if (raw <= 0) return;
        }
        if (type == DmgType::Torp) raw *= 1 - s.cls->torp_armor;
        bool up = s.shield > 0 && s.comp[size_t(Comp::ShieldGen)] != CompState::Destroyed;
        if (up && (type == DmgType::AP || type == DmgType::HE) && raw < s.cls->shield_threshold) {   // small shells blind, they don't sink
            if (rng_.chance(TW.small_part_chance)) wreck({Comp::Sensors, Comp::Guns});
            return;
        }
        if (!up && type == DmgType::Beam && fromAir && s.cls->tier <= Tier::Cruiser) {          // fighters peck at exposed parts
            if (rng_.chance(TW.peck_chance)) wreck({Comp::Guns, Comp::Sensors, Comp::Engines});
            raw *= TW.peck_hull;
        }
    }
    double hullDmg = 0;
    bool shieldUp = s.shield > 0 && s.comp[size_t(Comp::ShieldGen)] != CompState::Destroyed;
    if (shieldUp) {
        if (type != DmgType::Torp && raw < s.cls->shield_threshold) return; // shrugged off
        double mult = 0.45, bypass = 0;
        switch (type) {
        case DmgType::Beam: mult = 0.1; break; case DmgType::HE: mult = 0.25; break;
        case DmgType::AP: mult = 0.6; bypass = 0.2; break; case DmgType::Torp: mult = 2.0; bypass = 0.3; break;
        }
        if (t_ < s.baysOpenUntil) bypass = std::min(1.0, bypass + 0.3);
        double toShield = raw * (1 - bypass) * mult;
        hullDmg += raw * bypass;
        if (toShield >= s.shield) {
            hullDmg += (toShield - s.shield) / mult;
            s.shield = 0;
            ev(s.side, 2, Ev::ShieldsDown, s.id);
            if (knows(srcSide, s.id)) ev(srcSide, 2, Ev::ShieldsDown, srcObj, s.id);
        } else s.shield -= toShield;
    } else {
        hullDmg = raw * (type == DmgType::HE ? 1.3 : 1.0);
    }
    if (hullDmg <= 0) return;
    // Jared 2026-12-19: experience counts on both ends of a hit. A skilled attacker knows where to aim (more damage,
    // more parts hit); a skilled crew keeps its weak spots turned away and its least vital sections exposed.
    double srcSkill = 0.5;
    if (const Ship* a = ship(srcObj)) srcSkill = crewSkill(a->side, a->skill); else if (const Squadron* q = squad(srcObj)) srcSkill = crewSkill(q->side, q->skill);
    const double tgtSkill = crewSkill(s.side, s.skill);
    const auto& T = db_.tuning;
    double skillMul = std::clamp((1 + T.skill_hit * (srcSkill - 0.5)) * (1 - T.skill_guard * (tgtSkill - 0.5)), 0.5, 1.5);
    double critMul = std::clamp(1 + T.skill_crit * (srcSkill - tgtSkill), 0.25, 2.0);
    hullDmg *= skillMul;
    double before = s.hull / s.cls->hull;
    s.hull -= hullDmg;
    if (s.cls->station && s.hull <= 0) s.hull = s.cls->hull * 0.02;   // too big to sink: a station is put out of commission part by part
    double after = s.hull / s.cls->hull;
    if (s.hull <= 0) { destroyShip(s, srcSide); return; }
    if (TW.wv2 > 0 && !s.cls->station && !shieldUp && (type == DmgType::AP || type == DmgType::Torp) && raw >= TW.magazine_min_raw && rng_.chance(TW.magazine_chance)) {
        ev(s.side, 3, Ev::Note, s.id, -1, 0, 0, "Magazine hit. She's gone.");
        destroyShip(s, srcSide); return;
    }
    if ((before > 0.5 && after <= 0.5) || (before > 0.25 && after <= 0.25))
        ev(s.side, 2, Ev::ShipHeavyDamage, s.id, -1, 0, after);
    if (s.cls->station) {
        // a station's parts are big targets of their own: every hit lands on one of them
        std::vector<int> opts; for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) if (s.comp[size_t(c)] != CompState::Destroyed) opts.push_back(int(c));
        for (size_t i = 0; i < s.coast.size(); ++i) if (s.coast[i].state != CompState::Destroyed) opts.push_back(int(Comp::Count) + int(i));
        if (opts.empty()) return;
        int c = opts[size_t(rng_.below(int(opts.size())))];
        if (s.aimPart >= 0 && s.partState(s.aimPart) != CompState::Destroyed && rng_.chance(0.6)) c = s.aimPart;   // strikes briefed on one part mostly hit it
        if (db_.tuning.raid_focus > 0) {   // a raid wrecks only its target
            if (t_ - s.lastPartWreckT >= db_.tuning.raid_lock_s) s.raidWrecks = 0;   // a new raid
            if (s.raidWrecks >= int(db_.tuning.raid_parts) && t_ - s.lastPartWreckT < db_.tuning.raid_lock_s) return;
            if (s.aimPart >= 0 && s.partState(s.aimPart) != CompState::Destroyed) c = s.aimPart;
            else { if (s.raidPart < 0 || s.partState(s.raidPart) == CompState::Destroyed) s.raidPart = c; c = s.raidPart; }
        }
        auto& st = s.partState(c); double& dmg = s.partDmg(c);
        dmg += hullDmg * 2.5 * critMul;   // parts are what the attacker aims at (skilled crews find them better)
        CompState ns = dmg >= s.cls->station_comp_hp ? CompState::Destroyed : dmg >= s.cls->station_comp_hp * 0.5 ? CompState::Damaged : CompState::Ok;
        if (ns != st && int(ns) > int(st)) {
            st = ns; if (st == CompState::Destroyed) { if (t_ - s.lastPartWreckT >= db_.tuning.raid_lock_s) s.raidWrecks = 0; s.lastPartWreckT = t_; ++s.raidWrecks; } s.partHitT(c) = t_; s.partRebuild(c) = 0;
            if (c < int(Comp::Count)) s.garrison[size_t(c)] *= 1 - db_.tuning.bombard_kill;
            ev(s.side, 2, Ev::Component, s.id, -1, c, st == CompState::Destroyed ? 1 : 0);
            if (c == int(Comp::ShieldGen) && st == CompState::Destroyed) s.shield = 0;
        }
        return;
    }
    double p = std::min(0.6, hullDmg / s.cls->hull * 3 * critMul);
    if (rng_.chance(p)) {
        std::vector<Comp> opts = {Comp::Engines, Comp::Sensors, Comp::ShieldGen};
        if (s.cls->gun.present()) opts.push_back(Comp::Guns);
        if (s.cls->bays > 0) opts.push_back(Comp::Bays);
        Comp c = opts[rng_.below(int(opts.size()))];
        if (c == Comp::Bays && db_.tuning.bay_share > 0) { hitBays(s, srcObj); return; }
        auto& st = s.comp[size_t(c)];
        if (st != CompState::Destroyed) {
            st = st == CompState::Ok ? CompState::Damaged : CompState::Destroyed; s.compHitT[size_t(c)] = t_;
            ev(s.side, 2, Ev::Component, s.id, -1, int(c), st == CompState::Destroyed ? 1 : 0);
            if (c == Comp::ShieldGen && st == CompState::Destroyed) s.shield = 0;
        }
    }
}

void World::destroyShip(Ship& s, int killerSide) {
    s.status = Status::Sunk; s.hull = 0; s.shield = 0; s.launchQ.clear(); s.jumping = false;
    ev(s.side, 3, Ev::ShipLost, s.id);
    if (db_.terrain.debris > 0) wrecks_.push_back(s.id);
    for (size_t i = 0; i < sides.size(); ++i) {
        if (int(i) == s.side) continue;
        auto it = sides[i].contacts.find(s.id);
        if (it != sides[i].contacts.end() && !it->second.gone) {
            it->second.gone = true;
            ev(int(i), 3, Ev::ContactDestroyed, -1, s.id, int(i) == killerSide ? 1 : 0);
        }
    }
}

// Follow-up 2 (Jared 2026-12-20): launch pods sit on the outer faces, so a part hit wrecks one bay on the face that
// took it (judged from where the attacker was). A face can lose only its own bays; the far face keeps flying.
int World::baysWorking(const Ship& s) const {
    int bays = s.cls->bays;
    if (db_.tuning.bay_share > 0 && !s.cls->station) return s.comp[size_t(Comp::Bays)] == CompState::Destroyed ? 0 : std::max(0, bays - s.baysLost[0] - s.baysLost[1]);
    if (s.comp[size_t(Comp::Bays)] == CompState::Damaged) bays = std::max(1, bays / 2);
    return bays;
}

void World::hitBays(Ship& s, int srcObj) {
    auto& st = s.comp[size_t(Comp::Bays)];
    if (st == CompState::Destroyed || s.cls->bays <= 0) return;
    int face; Vec2 from;
    if (objPos(srcObj, from)) {
        Vec2 h = headingVec(s.heading), r = from - s.pos;
        face = h.x * r.y - h.y * r.x >= 0 ? 0 : 1;
    } else face = rng_.below(2);
    int onFace = face == 0 ? (s.cls->bays + 1) / 2 : s.cls->bays / 2;
    if (s.baysLost[size_t(face)] >= onFace) return;   // that face is already wrecked: the hit lands on scrap
    s.baysLost[size_t(face)]++; s.compHitT[size_t(Comp::Bays)] = t_;
    bool all = s.baysLost[0] + s.baysLost[1] >= s.cls->bays;
    st = all ? CompState::Destroyed : CompState::Damaged;
    ev(s.side, 2, Ev::Component, s.id, -1, int(Comp::Bays), all ? 1 : 0);
}

// Follow-up 5 (Jared 2026-12-20): utility drones fit spare shell modules between fights, about 1 hour per 0.5 T,
// only with no enemy within refit_clear_km. Spares come from the ship's own stock, then a friendly ammunition ship
// alongside, then a station with a working yard (shell modules are made only at docks and yards).
void World::doShellRefit() {
    const auto& T = db_.tuning;
    double rate = 0.5 * T.t_raw / (T.refit_h_per_halfT * 3600) * 60;   // raw points per minute
    for (auto& s : ships) {
        if (!s.alive() || s.cls->shell_t <= 0) continue;
        double full = s.cls->shell_t * T.t_raw, need = std::min(rate, full - s.shellLeft);
        if (need <= 1e-9) continue;
        bool clear = true;
        for (auto& e : ships) if (e.alive() && e.side != s.side && dist(e.pos, s.pos) < T.refit_clear_km) { clear = false; break; }
        if (!clear) continue;
        double got = 0;
        auto draw = [&](double& stock) { double n = std::min(need - got, stock); stock -= n; got += n; };
        draw(s.shellSpare);
        for (auto& y : ships) { if (got >= need) break;
            if (!y.alive() || y.side != s.side || y.id == s.id || dist(y.pos, s.pos) > 15 + y.cls->radius_km) continue;
            if (y.cls->station && y.comp[size_t(Comp::Yard)] != CompState::Destroyed) got = need;
            else if (y.shellSpare > 0 && y.cls->shell_t <= 0) draw(y.shellSpare);
        }
        if (got <= 0) continue;
        bool wasEmpty = s.shellLeft <= 0;
        s.shellLeft += got;
        if (s.emittersLost && s.shellLeft >= full * 0.5) s.emittersLost = false;
        if (wasEmpty) ev(s.side, 1, Ev::Note, s.id, -1, 0, 0, "Drones are fitting spare shell modules.");
        if (s.shellLeft >= full - 1e-6) ev(s.side, 1, Ev::Note, s.id, -1, 0, 0, "Shell refit complete.");
    }
}

void World::loseCraft(Squadron& q, int n, int killerSide) {
    q.count -= n;
    if (q.count <= 0) {
        q.count = 0; q.status = Status::Lost;
        ev(q.side, 2, Ev::SquadronDestroyed, q.id, -1, q.launched);
        for (size_t i = 0; i < sides.size(); ++i) {
            if (int(i) == q.side) continue;
            auto it = sides[i].contacts.find(q.id);
            if (it != sides[i].contacts.end() && !it->second.gone) { it->second.gone = true; if (int(i) == killerSide) ev(int(i), 2, Ev::ContactDestroyed, -1, q.id, 1); }
        }
    }
}

// ---------------------------------------------------------------- air combat and AA
void World::doAirCombat() {
    // each squadron fires at the nearest enemy squadron within 4 km
    std::vector<std::pair<int, double>> dmg; // (squad index, damage)
    const std::vector<int> live = liveSquads();   // nobody is lost until the damage is dealt below
    for (int li : live) {
        const Squadron& a = squads[size_t(li)];
        if (!a.alive() || a.cls->air_attack <= 0) continue;
        int best = -1; double bd = 4.0;
        for (int j : live) {
            const Squadron& b = squads[size_t(j)];
            if (b.side == a.side || !b.alive()) continue;
            Vec2 v = a.pos - b.pos; if (v.x * v.x + v.y * v.y > 16.001) continue;
            double d = len(v); if (d < bd) { bd = d; best = int(j); }
        }
        if (best < 0) continue;
        dmg.push_back({best, a.count * a.cls->air_attack * DT * 0.05 * rng_.range(0.5, 1.5) * db_.tuning.sk(db_.tuning.air_dealt, crewSkill(a.side, a.skill)) * db_.tuning.sk(db_.tuning.air_taken, crewSkill(squads[best].side, squads[best].skill))});
        Squadron& b = squads[best];
        if (a.engagedWith != b.id) {
            // report the first exchange of each pairing
            auto& sa = const_cast<Squadron&>(a);
            if (sa.searchUntil != -2 - b.id) { sa.searchUntil = -2 - b.id; ev(a.side, 2, Ev::AirCombat, a.id, b.id, a.count, b.count); }
        }
    }
    for (auto& [idx, d] : dmg) {
        Squadron& b = squads[idx];
        if (!b.alive()) continue;
        b.dmgPool += d;
        int kills = 0;
        while (b.dmgPool >= b.cls->hp && kills < b.count) { b.dmgPool -= b.cls->hp; ++kills; }
        if (kills > 0) {
            int killer = -1; for (auto& s : sides) (void)s; // side of attacker is any enemy
            killer = b.side == 0 ? 1 : 0;
            loseCraft(b, kills, killer);
        }
    }
    // interceptors and other anti-torpedo craft
    for (auto& q : squads) {
        if (!q.alive() || q.cls->anti_torp <= 0) continue;
        Torpedo* best = nullptr; double bd = 3.0;
        for (auto& t : torps) if (t.alive && t.side != q.side) { double d = dist(q.pos, t.pos); if (d < bd) { bd = d; best = &t; } }
        if (!best) continue;
        double fast = std::min(1.0, 700.0 / std::max(1.0, best->cls->speedAt(best->cls->range_km - best->rangeLeft, best->homing)));   // a fast missile is hard to catch
        best->hp -= q.count * q.cls->anti_torp * DT * rng_.range(0.5, 1.5) * fast * fast;
        if (best->hp <= 0) { best->alive = false; ev(q.side, 1, Ev::TorpsShotDown, q.id, -1, 1); }
    }
}

void World::doAA() {
    const std::vector<int> live = liveSquads();   // once per step, not once per ship (no squadron launches during AA fire; dead ones are skipped below)
    // speed-up (2026-12-21): a grid of the squadrons (they don't move during AA fire); each gun only looks at nearby
    // cells, and the hits are put back in list order so ties go the same way as before
    SensorGrid grid; grid.build(live.size(), [&](size_t k) { return squads[size_t(live[k])].pos; });
    std::vector<int> near;
    const bool mix = db_.tuning.aa_mix > 0;
    for (auto& s : ships) {
        if (mix && s.alive() && s.cls->aaMix()) { doAAMix(s, live, grid, near); continue; }
        if (!s.alive() || (s.cls->aa_rating <= 0 && s.cls->pd_rating <= 0)) continue;
        double r = s.cls->aa_range_km;
        if (s.cls->aa_rating > 0) {
            // gunnery officers pick torpedo-laden bombers first, then the nearest threat
            Squadron* best = nullptr; double bd = 1e18;
            grid.query(s.pos, r, near); std::sort(near.begin(), near.end());
            for (int k : near) { auto& q = squads[size_t(live[size_t(k)])]; if (!q.alive() || q.side == s.side) continue;
                double d = dist(q.pos, s.pos); if (d > r) continue;
                double score = d - (q.torpsEach > 0 ? 100 : 0);
                if (score < bd) { bd = score; best = &q; } }
            if (best) {
                double aaMul = !s.cls->station ? 1.0 : s.comp[size_t(Comp::Guns)] == CompState::Destroyed ? 0.0 : s.comp[size_t(Comp::Guns)] == CompState::Damaged ? 0.5 : 1.0;
                if (db_.tuning.wv2 > 0 && !s.cls->station) {   // tentative: wrecked AA mounts and a chewed-up gun shell cost AA
                    aaMul = s.comp[size_t(Comp::Guns)] == CompState::Destroyed ? 0.2 : s.comp[size_t(Comp::Guns)] == CompState::Damaged ? 0.5 : 1.0;
                    if (s.cls->shell_kind == "aa" && s.cls->shell_t > 0) aaMul *= std::max(0.25, s.shellLeft / (s.cls->shell_t * db_.tuning.t_raw));
                }
                double aaR = db_.tuning.secondary > 0 ? s.cls->aa_rating + s.cls->sec_aa : s.cls->aa_rating;
                best->dmgPool += aaMul * aaR * DT * best->cls->aa_vuln * rng_.range(0.5, 1.5) * db_.tuning.sk(db_.tuning.aa_dealt, crewSkill(s.side, s.skill)) * db_.tuning.sk(db_.tuning.aa_taken, crewSkill(best->side, best->skill));
                int kills = 0;
                while (best->dmgPool >= best->cls->hp && kills < best->count) { best->dmgPool -= best->cls->hp; ++kills; }
                if (kills > 0) { int left = best->count - kills; loseCraft(*best, kills, s.side); if (left > 0) ev(s.side, 1, Ev::AirKills, s.id, best->id, kills); }
                if (s.cloaked) { s.cloaked = false; ev(s.side, 1, Ev::CloakOff, s.id); }
                s.lastFiredT = t_;
                { Impact f; f.p = best->pos; f.side = s.side; f.ship = best->id; f.type = DmgType::Beam; aaFire.push_back(f); }   // for the views (flak bursts)
            }
        }
        if (s.cls->pd_rating > 0) {
            Torpedo* best = nullptr; double bd = std::min(r * 0.5, 3.0);
            for (auto& t : torps) if (t.alive && t.side != s.side) { double d = dist(t.pos, s.pos); if (d < bd) { bd = d; best = &t; } }
            if (best) {
                double pdMul = 1;   // two-launcher flak rules: wrecked mounts cost point defence too
                if ((db_.tuning.bomber_flak_first > 0 || db_.tuning.escort_flak > 0) && !s.cls->station) pdMul = s.comp[size_t(Comp::Guns)] == CompState::Destroyed ? 0.2 : s.comp[size_t(Comp::Guns)] == CompState::Damaged ? 0.5 : 1.0;
                best->hp -= s.cls->pd_rating * DT * rng_.range(0.5, 1.5) * pdMul;
                if (best->hp <= 0) { best->alive = false; ev(s.side, 1, Ev::TorpsShotDown, s.id, -1, 1); }
            }
        }
    }
}

// Air defence mix (tuning aa_mix, Jared 2026-12-25): three layers instead of one AA number.
//  - missiles: a magazine, long reach, about an even chance to kill one craft each; a couple in the air per launcher; jamming spoils them
//  - heavy flak: a few slow mounts reaching out far, killing a plane only now and then
//  - close-in mounts (Phalanx style): each engages one thing at a time, a torpedo first, else a plane that came close.
//    A salvo with more torpedoes than mounts gets through: saturation.
// Wrecked or damaged guns cost all three.
void World::doAAMix(Ship& s, const std::vector<int>& live, SensorGrid& grid, std::vector<int>& near) {
    const ShipClass& c = *s.cls;
    const auto& T = db_.tuning;
    const CompState g = s.comp[size_t(Comp::Guns)];
    const double gunMul = c.station ? (g == CompState::Destroyed ? 0.0 : g == CompState::Damaged ? 0.5 : 1.0) : (g == CompState::Destroyed ? 0.2 : g == CompState::Damaged ? 0.5 : 1.0);
    if (gunMul <= 0) return;
    const double skOwn = T.sk(T.aa_dealt, crewSkill(s.side, s.skill));
    auto hurt = [&](Squadron& q, double rate) {   // aa_rating-style fire on one squadron for one step
        q.dmgPool += rate * DT * q.cls->aa_vuln * rng_.range(0.5, 1.5) * skOwn * T.sk(T.aa_taken, crewSkill(q.side, q.skill));
        int kills = 0;
        while (q.dmgPool >= q.cls->hp && kills < q.count) { q.dmgPool -= q.cls->hp; ++kills; }
        if (kills > 0) { int left = q.count - kills; loseCraft(q, kills, s.side); if (left > 0) ev(s.side, 1, Ev::AirKills, s.id, q.id, kills); }
        if (s.cloaked) { s.cloaked = false; ev(s.side, 1, Ev::CloakOff, s.id); }
        s.lastFiredT = t_;
        Impact f; f.p = q.pos; f.side = s.side; f.ship = q.id; f.type = DmgType::Beam; aaFire.push_back(f);
    };
    auto pick = [&](double r) -> Squadron* {   // torpedo bombers first, then the nearest
        Squadron* best = nullptr; double bd = 1e18;
        grid.query(s.pos, r, near); int bk = -1; const double r2 = r * r * (1 + 1e-9);
        for (int k : near) { auto& q = squads[size_t(live[size_t(k)])]; if (q.side == s.side || !q.alive()) continue;
            Vec2 v = q.pos - s.pos; if (v.x * v.x + v.y * v.y > r2) continue;
            double d = len(v); if (d > r) continue;
            double score = d - (q.torpsEach > 0 ? 100 : 0);
            if (score < bd || (score == bd && k < bk)) { bd = score; best = &q; bk = k; } }   // ties go to the first in list order
        return best;
    };
    // close-in mounts: one torpedo each, nearest first; spare mounts shoot planes that came close
    int mounts = int(std::lround(c.ciws_mounts * gunMul));
    if (mounts > 0) {
        std::vector<std::pair<double, Torpedo*>> tq;
        const double reach = c.ciws_range_km + c.radius_km;   // measured from the hull, not the centre
        for (auto& t : torps) if (t.alive && t.side != s.side) { double d = dist(t.pos, s.pos); if (d <= reach) tq.push_back({d, &t}); }
        std::sort(tq.begin(), tq.end(), [](const auto& a, const auto& b) { return a.first < b.first || (a.first == b.first && a.second->id < b.second->id); });
        for (auto& [d, t] : tq) {
            if (mounts == 0) break;
            --mounts;
            t->hp -= c.ciws_rate * DT * rng_.range(0.5, 1.5) * std::sqrt(std::max(1.0, t->cls->hp / 1.5));   // heavier torpedoes take a mount longer, but not in proportion to their hp (rate set against the 1.5 hp air torpedo)
            ciwsFire.push_back({s.pos, t->pos, s.side, s.id});
            if (t->hp <= 0) { t->alive = false; ev(s.side, 1, Ev::TorpsShotDown, s.id, -1, 1); }
        }
        if (mounts > 0) if (Squadron* q = pick(reach)) hurt(*q, mounts * c.ciws_air);
    }
    // heavy flak
    if (c.flak_mounts > 0) if (Squadron* q = pick(c.flak_range_km)) hurt(*q, c.flak_mounts * c.flak_rate * gunMul);
    // missiles: launchers fire one each per cycle, a couple in the air per launcher, never more at one squadron than it has craft
    if (c.sam_launchers > 0 && s.samsLeft > 0 && t_ >= s.samNext) {
        int launchers = std::max(1, int(std::lround(c.sam_launchers * gunMul)));
        int inAir = 0; std::map<int, int> onSquad;
        for (auto& m : sams) if (m.alive) { onSquad[m.target]++; if (m.firer == s.id) ++inAir; }
        grid.query(s.pos, c.sam_range_km, near); std::sort(near.begin(), near.end());
        std::vector<std::pair<double, Squadron*>> cand;
        for (int k : near) { auto& q = squads[size_t(live[size_t(k)])]; if (!q.alive() || q.side == s.side) continue;
            double d = dist(q.pos, s.pos); if (d > c.sam_range_km) continue;
            if (!knows(s.side, q.id)) continue;   // missiles need a track
            cand.push_back({d - (q.torpsEach > 0 ? 1000 : 0), &q}); }
        std::sort(cand.begin(), cand.end(), [](const auto& a, const auto& b) { return a.first < b.first || (a.first == b.first && a.second->id < b.second->id); });
        int fired = 0;
        for (auto& [sc, q] : cand) {
            while (fired < launchers && inAir < 2 * launchers && s.samsLeft > 0 && onSquad[q->id] < q->count) {
                AAMissile m; m.side = s.side; m.firer = s.id; m.target = q->id; m.pos = m.prevPos = m.from = s.pos; m.t0 = t_;
                sams.push_back(m); ++fired; ++inAir; --s.samsLeft; onSquad[q->id]++;
            }
            if (fired >= launchers || inAir >= 2 * launchers || s.samsLeft <= 0) break;
        }
        if (fired > 0) { s.samNext = t_ + c.sam_cycle_s; s.lastFiredT = t_; if (s.cloaked) { s.cloaked = false; ev(s.side, 1, Ev::CloakOff, s.id); } }
    }
}

// Missiles fly at their squadron; on reaching it each kills one craft with the firer's kill chance, less under jamming.
void World::doMissiles() {
    const auto& T = db_.tuning;
    for (auto& m : sams) {
        if (!m.alive) continue;
        m.prevPos = m.pos;
        const Ship* f = ship(m.firer);
        const ShipClass* fc = f ? f->cls : nullptr;
        Squadron* q = squad(m.target);
        const double speed = kmhToKms(fc ? fc->sam_kmh : 3000), life = fc ? fc->sam_range_km * 1.5 / speed : 20;
        if (!q || !q->alive() || t_ - m.t0 > life) { m.alive = false; continue; }
        const double d = dist(m.pos, q->pos), stepKm = speed * DT;
        if (d > stepKm) { m.pos = m.pos + (q->pos - m.pos) * (stepKm / d); continue; }
        m.pos = q->pos; m.alive = false;
        double pk = fc ? fc->sam_pk : 0.5;
        if (f) pk *= T.sk(T.aa_dealt, crewSkill(f->side, f->skill));
        pk *= T.sk(T.aa_taken, crewSkill(q->side, q->skill));
        for (auto& j : ships) if (j.alive() && j.side != m.side && j.jamming && !j.cloaked && (j.cls->jam_km > 0 || j.cls->jam_cover_km > 0)
                                && ((f && dist(j.pos, f->pos) <= j.cls->jam_km) || dist(j.pos, q->pos) <= j.cls->jam_cover_km)) pk *= j.cls->jam_factor;
        if (rng_.uni() < pk) {
            int left = q->count - 1; loseCraft(*q, 1, m.side);
            if (left > 0 && f) ev(m.side, 1, Ev::AirKills, f->id, q->id, 1);
        }
        Impact fx; fx.p = m.pos; fx.side = m.side; fx.ship = q->id; fx.type = DmgType::Beam; aaFire.push_back(fx);
    }
    sams.erase(std::remove_if(sams.begin(), sams.end(), [](const AAMissile& m) { return !m.alive; }), sams.end());
}

// ---------------------------------------------------------------- shields, damage control, jumps
void World::doShieldsAndRepair() {
    for (auto& s : ships) {
        if (!s.alive()) continue;
        auto sg = s.comp[size_t(Comp::ShieldGen)];
        bool irradiated = false;   // terrain: shields cannot regrow inside a radiation zone (a station built there is shielded against it)
        if (!terrain.zones.empty() && !s.cls->station) irradiated = terrain.at(s.pos, ZoneKind::Radiation) != nullptr;
        if (sg != CompState::Destroyed && s.shield < s.cls->shield && t_ - s.lastHitT > 20 && !irradiated) {
            bool wasDown = s.shield <= 0;
            double power = 1;
            if (db_.tuning.wv2 > 0) {   // tentative (Jared 2026-12-19): regrowth borrows main power; stop moving and firing to recharge
                const auto& T2 = db_.tuning; bool quietGuns = t_ - s.lastFiredT > T2.regen_fire_quiet_s;
                power = !quietGuns ? 0 : s.speed <= T2.regen_stop_kmh ? 1 : s.speed <= s.cls->quiet_kmh + 0.5 ? T2.regen_quiet_frac : 0;
            }
            s.shield = std::min(s.cls->shield, s.shield + power * s.cls->shield_regen * DT * (sg == CompState::Damaged ? 0.5 : 1) * dcMul(s.side));
            if (wasDown && s.shield > 0) ev(s.side, 1, Ev::ShieldsRestored, s.id);
        }
        if (s.cls->station) continue;   // stations are rebuilt by their repair yard (doSupply)
        // damage control works on one damaged system at a time. Card 6 triage: an experienced crew fixes what
        // matters most first (shields, engines, bays, guns, sensors); a green one works in the order things broke.
        int dmgIdx = -1;
        if (s.skill >= db_.tuning.experienced_at - 1e-9) {
            for (Comp c : {Comp::ShieldGen, Comp::Engines, Comp::Bays, Comp::Guns, Comp::Sensors}) if (s.comp[size_t(c)] == CompState::Damaged) { dmgIdx = int(c); break; }
        } else {
            double first = 1e18; for (size_t c = 0; c < s.comp.size(); ++c) if (s.comp[c] == CompState::Damaged && s.compHitT[c] < first) { first = s.compHitT[c]; dmgIdx = int(c); }
        }
        if (dmgIdx != s.lastRepairIdx) { s.repairProgress = 0; s.lastRepairIdx = dmgIdx; }
        if (dmgIdx >= 0) {
            s.repairProgress += DT * db_.tuning.sk(db_.tuning.repair, crewSkill(s.side, s.skill)) * dcMul(s.side);
            if (s.repairProgress >= s.cls->repair_s * db_.tuning.techOf(dmgIdx)) {
                s.repairProgress = 0;
                if (dmgIdx == int(Comp::Bays) && db_.tuning.bay_share > 0 && s.baysLost[0] + s.baysLost[1] > 0) {   // one bay back at a time
                    int f = s.baysLost[0] >= s.baysLost[1] ? 0 : 1; s.baysLost[size_t(f)]--;
                    if (s.baysLost[0] + s.baysLost[1] > 0) { ev(s.side, 1, Ev::Note, s.id, -1, baysWorking(s), 0, "One launch bay back in service."); continue; }
                }
                s.comp[dmgIdx] = CompState::Ok;
                ev(s.side, 1, Ev::Repaired, s.id, -1, dmgIdx);
            }
        } else s.repairProgress = 0;
    }
}

void World::doJumps() {
    for (auto& s : ships) {
        if (!s.alive() || !s.jumping || t_ < s.jumpDoneT) continue;
        s.status = Status::Jumped; s.jumping = false;
        ev(s.side, 3, Ev::JumpedOut, s.id);
        for (size_t i = 0; i < sides.size(); ++i) {
            if (int(i) == s.side) continue;
            auto it = sides[i].contacts.find(s.id);
            if (it != sides[i].contacts.end() && !it->second.gone) { it->second.gone = true; ev(int(i), 2, Ev::JumpedOut, -1, s.id); }
        }
    }
}

void World::checkVictory() {
    std::vector<bool> active(sides.size(), false);
    for (auto& s : ships) if (s.alive()) active[s.side] = true;
    for (auto& r : reinforcements) if (!r.done) active[r.side] = true;
    int n = 0, last = -1;
    for (size_t i = 0; i < active.size(); ++i) if (active[i]) { ++n; last = int(i); }
    if (n <= 1) {
        result_.over = true; result_.winner = last;
        result_.reason = n == 0 ? "no ships left on either side" : sides[last].name + " holds the field";
    } else if (t_ >= timeLimit_s) {
        result_.over = true;
        // winner: lowest fraction of starting points lost
        double best = 2; int w = -1;
        for (size_t i = 0; i < sides.size(); ++i) {
            double lost = 1.0 - double(sidePoints(int(i), true)) / std::max(1, sides[i].startPoints);
            if (lost < best - 0.05) { best = lost; w = int(i); } else if (std::abs(lost - best) <= 0.05) w = -1;
        }
        result_.winner = w; result_.reason = "time limit reached";
    }
    if (result_.over) { Event e; e.side = -1; e.prio = 3; e.kind = Ev::BattleOver; e.subject = result_.winner; e.text = result_.reason; emit(e); }
}

// ---------------------------------------------------------------- supply (runs once a minute)
// Ammunition ships and a station's silos rearm friendly ships close alongside, but only in a lull (no enemy ship
// within 100 km): torpedoes, aircraft torpedoes and gun salvos come out of a finite stock. A station whose silos
// survive also slowly rebuilds one wrecked part every 6 hours. Nothing new is built: lost aircraft stay lost.
// Card 6 (Jared 2026-12-18): a station's repair yard rebuilds its parts between engagements. A working yard runs two
// jobs at once, a damaged yard one, a wrecked yard none. Each step (wrecked -> damaged -> working) takes rebuild_base_h
// x the part's tech level, and needs the silos (materials). Work stops while enemy ships are within 100 km.
// Triage: an experienced commander fixes what matters most first; a green one works in the order things broke.
void World::stationRepairs(Ship& x) {
    const auto& T = db_.tuning;
    auto yard = x.comp[size_t(Comp::Yard)];
    int crews = yard == CompState::Ok ? 2 : yard == CompState::Damaged ? 1 : 0;
    if (crews == 0 || x.comp[size_t(Comp::Stores)] == CompState::Destroyed || x.heldBy[size_t(Comp::Yard)] != x.side) return;
    for (auto& e : ships) if (e.alive() && e.side != x.side && dist(e.pos, x.pos) < 100) return;   // not between engagements
    std::vector<int> jobs;
    for (int c : {int(Comp::Yard), int(Comp::ShieldGen), int(Comp::Guns), int(Comp::Bays), int(Comp::Sensors), int(Comp::Stores)}) if (x.comp[size_t(c)] != CompState::Ok && x.heldBy[size_t(c)] == x.side) jobs.push_back(c);   // a section held by boarders can't be repaired
    for (size_t i = 0; i < x.coast.size(); ++i) if (x.coast[i].state != CompState::Ok && x.heldBy[size_t(Comp::Guns)] == x.side) jobs.push_back(int(Comp::Count) + int(i));
    if (jobs.empty()) return;
    bool expert = sides[x.side].cmdSkill >= T.experienced_at - 1e-9;
    if (expert) std::stable_sort(jobs.begin(), jobs.end(), [&](int a, int b) { return int(x.partState(a)) > int(x.partState(b)); });   // wrecked parts first, in priority order
    else std::stable_sort(jobs.begin(), jobs.end(), [&](int a, int b) { return x.partHitT(a) < x.partHitT(b); });
    const double hours = 60.0 / 3600;   // called once a minute
    for (int k = 0; k < crews && k < int(jobs.size()); ++k) {
        int c = jobs[size_t(k)];
        x.partRebuild(c) += hours * dcMul(x.side);
        const bool patch = T.vet_patch_h > 0 && expert && c == int(Comp::Guns) && x.partState(c) == CompState::Destroyed;   // F2: veteran field patch
        if (x.partRebuild(c) < (patch ? T.vet_patch_h : T.rebuild_base_h * T.techOf(c < int(Comp::Count) ? c : int(Comp::Guns)))) continue;
        x.partRebuild(c) = 0;
        if (x.partState(c) == CompState::Destroyed) { x.partState(c) = CompState::Damaged; x.partDmg(c) = x.cls->station_comp_hp * 0.5; }
        else { x.partState(c) = CompState::Ok; x.partDmg(c) = 0; }
        if (c == int(Comp::Sensors) && x.partState(c) == CompState::Ok) x.partDmg(c) = 0;
        ev(x.side, 1, Ev::Repaired, x.id, -1, c);
    }
}

// Card 8 (Jared 2026-12-18): boarders and the garrison fight it out section by section, once a minute. Defenders in
// their own shelters fight defend_mult times better, so it takes about 3 to 1 to win a section in a few hours.
// A section the attacker holds stops working for the defender at once (its part is wrecked for them).
void World::doBoarding() {
    const auto& T = db_.tuning;
    for (auto& st : ships) {
        if (!st.alive() || !st.cls->station || st.boarderSide < 0) continue;
        for (Comp p : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) {
            size_t i = size_t(p); double& A = st.boarders[i]; double& G = st.garrison[i];
            if (A <= 0 || st.heldBy[i] != st.side) continue;
            double dG = T.board_rate * A, dA = T.board_rate * T.defend_mult * G;
            G = std::max(0.0, G - dG); A = std::max(0.0, A - dA);
            if (G < 1) {
                G = 0; st.heldBy[i] = st.boarderSide;
                if (st.comp[i] != CompState::Destroyed) { st.comp[i] = CompState::Destroyed; if (p == Comp::ShieldGen) st.shield = 0; }
                ev(st.boarderSide, 3, Ev::Note, st.id, -1, int(p), 0, "Our marines hold a section of the station.");
                ev(st.side, 3, Ev::Note, st.id, -1, int(p), 0, "A section of the station has fallen to boarders.");
                // the survivors push on into the next section that still holds out
                int next = -1; double nd = 1e18;
                for (Comp q : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) if (st.heldBy[size_t(q)] == st.side && st.garrison[size_t(q)] < nd) { nd = st.garrison[size_t(q)]; next = int(q); }
                if (next >= 0) { st.boarders[size_t(next)] += A; A = 0; }
            } else if (A < 1) A = 0;
        }
    }
}

void World::doSupply() {
    // convoys hand over their cargo once alongside the station
    for (auto& c : ships) {
        if (!c.alive() || c.convoyTo < 0 || c.delivered) continue;
        Ship* st = ship(c.convoyTo);
        if (!st || !st->alive()) { c.delivered = true; continue; }   // nothing left to deliver to: go home
        if (dist(c.pos, st->pos) > 15 + st->cls->radius_km) continue;
        c.delivered = true;
        if (c.supplyLeft > 0 && st->comp[size_t(Comp::Stores)] != CompState::Destroyed) {
            double room = std::max(0.0, st->cls->supply - st->supplyLeft), n = std::min(room, c.supplyLeft);
            st->supplyLeft += n; c.supplyLeft -= n;
        }
        if (c.cargoFighters > 0 && !c.cargoCraft.empty() && st->comp[size_t(Comp::Bays)] != CompState::Destroyed) {
            int cap = 0; for (auto& [k, v] : st->cls->hangar) if (k == c.cargoCraft) cap = v;
            int n = std::min(c.cargoFighters, std::max(0, cap - st->hangar[c.cargoCraft]));
            st->hangar[c.cargoCraft] += n; c.cargoFighters -= n;
        }
        ev(c.side, 2, Ev::Note, c.id, st->id, 0, 0, "Convoy alongside the station. Cargo handed over.");
    }
    for (auto& x : ships) {
        if (!x.alive()) continue;
        if (x.cls->station) stationRepairs(x);
        if (x.supplyLeft <= 0 || (x.cls->station && x.comp[size_t(Comp::Stores)] == CompState::Destroyed)) continue;
        if (!x.coast.empty() && x.heading != x.prevHeading) continue;   // nothing docks while the station turns
        bool lull = true;
        for (auto& e : ships) if (e.alive() && e.side != x.side && dist(e.pos, x.pos) < 100) { lull = false; break; }
        if (!lull) continue;
        for (auto& y : ships) {
            if (!y.alive() || y.side != x.side || dist(y.pos, x.pos) > 15 + x.cls->radius_km) continue;
            auto take = [&](double want, double cost) { double n = std::min(want, x.supplyLeft / cost); x.supplyLeft -= n * cost; return int(n); };
            if (y.torpsLeft < y.cls->torp_count) y.torpsLeft += take(std::min(4, y.cls->torp_count - y.torpsLeft), 1);
            if (y.airTorps < y.cls->air_torps) y.airTorps += take(std::min(16, y.cls->air_torps - y.airTorps), 1);
            for (auto& b : y.coast) if (b.rounds < y.cls->coast.salvos) b.rounds += take(std::min(2, y.cls->coast.salvos - b.rounds), 2);
            if (y.samsLeft < y.cls->sam_count) y.samsLeft += take(std::min(8, y.cls->sam_count - y.samsLeft), 0.5);
            if (y.salvosLeft < y.cls->gun.salvos) y.salvosLeft += take(std::min(10, y.cls->gun.salvos - y.salvosLeft), 0.25);
            if (x.supplyLeft <= 0) break;
        }
    }
}

} // namespace sf
