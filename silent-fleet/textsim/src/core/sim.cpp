// The fixed-step battle simulation (1 simulated second per step).
#include "sf/world.hpp"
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
    impacts.clear();
    for (auto& s : ships) { s.prevPos = s.pos; s.prevHeading = s.heading; }
    for (auto& q : squads) { q.prevPos = q.pos; q.prevHeading = q.heading; }
    for (auto& t : torps) t.prevPos = t.pos;
    doReinforcements();
    doShipMovement();
    doLaunches();
    doSquadronMovement();
    doTorpedoes();
    doSalvoImpacts();
    doSensors();
    doGunnery();
    doAirCombat();
    doAA();
    doShieldsAndRepair();
    doJumps();
    maintainGroups();
    // clean up spent torpedoes and their contacts
    for (auto& t : torps) if (!t.alive) for (auto& sd : sides) sd.contacts.erase(t.id);
    torps.erase(std::remove_if(torps.begin(), torps.end(), [](const Torpedo& t) { return !t.alive; }), torps.end());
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
            } else { s.wantHeading = bearingDeg(s.pos, o.dest); s.steering = true;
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
                Vec2 c{0, 0}; int n = 0;
                for (auto& [cid, k] : sides[s.side].contacts) {
                    if (k.gone || k.kind == ObjKind::Torp || t_ - k.lastSeen > 600 || dist(k.estPos, l->pos) > 250) continue;
                    c += k.estPos; ++n;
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
            for (auto& [id, k] : sides[s.side].contacts) if (k.kind == ObjKind::Ship && !k.gone) { c += k.estPos; ++n; }
            if (n > 0) {
                c = c * (1.0 / n); s.wantHeading = bearingDeg(c, s.pos); s.steering = true;
                // a cloaked ship slips away off the enemy's line of advance instead of straight ahead of it
                if (s.cloaked) s.wantHeading = normDeg(s.wantHeading + (s.id % 2 ? 70 : -70));
            }
            break;
        }
        case ShipOrder::None: break;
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
        if (db_.tuning.torp_react_km > 0 && s.speedSet != SpeedSet::Stop && !s.jumping) {
            double bd = db_.tuning.torp_react_km; Vec2 from;
            for (auto& [id, k] : sides[s.side].contacts) {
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
            if (combing) want = bearingDeg(from, s.pos);
            else if (guessing) {
                // the spread was aimed where we were going to be: reverse our sideways motion relative to the shooter
                // so we end up far from that spot. Decided once per alarm, then held.
                if (t_ > s.dodgeUntil) {
                    double away = bearingDeg(heardAt, s.pos), a1 = normDeg(away + 90), a2 = normDeg(away - 90);
                    s.dodgeHeading = std::fabs(angleDiff(s.heading, a1)) > std::fabs(angleDiff(s.heading, a2)) ? a1 : a2;
                }
                s.dodgeUntil = t_ + 60;
                want = s.dodgeHeading; combing = true;
            }
        }
        double turn = s.cls->turn_dps * (s.comp[size_t(Comp::Engines)] == CompState::Destroyed ? 0.3 : 1.0) * DT;
        double d = angleDiff(s.heading, want);
        s.heading = normDeg(s.heading + std::clamp(d, -turn, turn));
        double target = std::min(s.maxSpeed(), speedCap);
        // a carrier launching or recovering holds a steady, slow course
        if (s.cls->bays > 0 && t_ < s.baysOpenUntil && db_.tuning.launch_speed_kmh > 0) target = std::min(target, db_.tuning.launch_speed_kmh);
        if (s.evade && !combing) target *= 0.9;
        if (combing) target = std::min(s.maxSpeed(), speedCap);
        double acc = s.cls->accel_kmhps * DT;
        s.speed += std::clamp(target - s.speed, -acc * 2, acc);
        if (s.speed < 0) s.speed = 0;
        s.pos += headingVec(s.heading) * (kmhToKms(s.speed) * DT);
    }
}

// ---------------------------------------------------------------- launches
void World::doLaunches() {
    for (size_t i = 0; i < ships.size(); ++i) {
        if (!ships[i].alive() || ships[i].launchQ.empty()) continue;
        ships[i].baysOpenUntil = t_ + 1; // shield over the bays is down while launching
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
        if (cc->torps > 0) { int each = std::min(cc->torps, s.airTorps / n); q.torpsEach = each; s.airTorps -= each * n; }
        q.launchedT = t_; q.enduranceLeft_s = cc->endurance_min * 60; q.boostLeft_s = cc->boost_min * 60;
        s.lastLaunchT = t_; s.baysOpenUntil = t_ + 30;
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
    c.baysOpenUntil = t_ + 30; c.lastLaunchT = t_;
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
        auto nearestEnemyAir = [&](Vec2 around, double radius, bool includeTorps) {
            int best = -1; double bd = radius;
            for (auto& [id, c] : sides[q.side].contacts) {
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
            int tgt = isBomber(q.cls) ? -1 : nearestEnemyAir(g->pos, 30, antiTorp);
            if (tgt >= 0) { goal = contact(q.side, tgt)->estPos; q.engagedWith = tgt; useBoost = true; }
            else goal = g->pos + headingVec(normDeg(t_ * 1.5 + q.id * 40)) * 5;
            haveGoal = true; break;
        }
        case Mission::Escort: {
            Squadron* g = squad(q.guard);
            if (!g || !g->alive() || g->mission == Mission::Return) { q.mission = Mission::Return; break; }
            int tgt = nearestEnemyAir(g->pos, 12, q.cls->anti_torp > 0);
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
            if (ownEyes && q.torpsEach > 0 && dTrue <= q.cls->release_km) {
                const TorpClass* tc = db_.torp(q.cls->torp_type);
                int n = q.torpsEach * q.count;
                if (tc) {
                    Vec2 lead = ts->pos + objVel(ts->id) * (dTrue / kmhToKms(tc->speed_kmh));
                    for (int k = 0; k < n; ++k) spawnTorp(q.side, q.id, tc, q.pos + Vec2(rng_.normal() * 0.3, rng_.normal() * 0.3), normDeg(bearingDeg(q.pos, lead) + rng_.normal() * 3 * db_.tuning.sk(db_.tuning.bomber_aim, q.skill)), ts->id);
                }
                q.torpsEach = 0;
                ev(q.side, 2, Ev::StrikeReleased, q.id, q.target, n);
                q.mission = Mission::Return; break;
            }
            if (ownEyes && q.torpsEach == 0 && q.cls->ship_attack > 0 && dTrue <= 2.0) {
                // strafing run: beam damage, only matters against light shields
                double hits = q.count;
                for (int k = 0; k < int(hits); ++k) applyDamage(*ts, q.cls->ship_attack, DmgType::Beam, q.side, q.id);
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
                if (dist(q.pos, home->pos) < 1.5) { landSquadron(q, *home); continue; }
            } else { haveGoal = false; }
        }
        double speed = cruise;
        if (useBoost && q.boostLeft_s > 0 && q.cls->boost_kmh > 0) { speed = q.cls->boost_kmh; q.boostLeft_s -= DT; }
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
            if (d <= seek) {
                t.homing = true;
                Vec2 lead = tg->pos + objVel(tg->id) * (d / kmhToKms(t.cls->speedAt(t.cls->range_km - t.rangeLeft, t.homing)));
                double want = bearingDeg(t.pos, lead);
                t.heading = normDeg(t.heading + std::clamp(angleDiff(t.heading, want), -t.cls->turn_dps * DT, t.cls->turn_dps * DT));
            }
        }
        double stepKm = kmhToKms(t.cls->speedAt(t.cls->range_km - t.rangeLeft, t.homing)) * DT;
        t.pos += headingVec(t.heading) * stepKm; t.rangeLeft -= stepKm;
        if (t.rangeLeft <= 0) { t.alive = false; continue; }
        for (auto& s : ships) {
            if (!s.alive() || s.side == t.side) continue;
            if (dist(s.pos, t.pos) <= s.cls->radius_km + 0.1) {
                t.alive = false;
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
double World::gunAimError(const Ship& s, const Contact& c, double r) const {
    double sigma = r * s.cls->gun.dispersion * db_.tuning.sk(db_.tuning.gun_scatter, s.skill);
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
    for (auto& [id, c] : sides[s.side].contacts) {
        if (!ok(id, g.range_km, ContactLevel::Contact)) continue;
        double d = dist(s.pos, c.estPos);
        if (d < bd) { bd = d; best = id; }
    }
    return best;
}

void World::fireSalvo(Ship& s, int targetObj, const Contact& c) {
    const auto& g = s.cls->gun;
    double r = dist(s.pos, c.estPos);
    double flight = r / g.shell_kms;
    Vec2 aim = c.estPos + c.estVel * flight;
    flight = dist(s.pos, aim) / g.shell_kms; aim = c.estPos + c.estVel * flight;
    Salvo sv; sv.side = s.side; sv.firer = s.id; sv.target = targetObj; sv.fireT = t_; sv.origin = s.pos; sv.impactT = t_ + flight; sv.damage = g.damage;
    AmmoPick pick = s.ammo;
    if (pick == AmmoPick::Auto) {
        const Ship* ts = ship(targetObj);
        bool heavy = c.best >= ContactLevel::Identified && ts ? (ts->cls->tier <= Tier::Cruiser) : true;
        pick = heavy ? AmmoPick::AP : AmmoPick::HE;
    }
    sv.type = pick == AmmoPick::HE ? DmgType::HE : DmgType::AP;
    double sigma = gunAimError(s, c, r);
    for (int k = 0; k < g.shells; ++k) sv.points.push_back(aim + Vec2(rng_.normal() * sigma, rng_.normal() * sigma));
    salvos.push_back(sv);
    s.salvosLeft--; s.lastFiredT = t_;
    double reload = g.reload_s * db_.tuning.sk(db_.tuning.gun_reload, s.skill) * (s.comp[size_t(Comp::Guns)] == CompState::Damaged ? 2 : 1);
    s.gunReadyT = t_ + reload;
    if (targetObj != s.lastEngagedTarget) { s.lastEngagedTarget = targetObj; ev(s.side, 2, Ev::Engaging, s.id, targetObj, 0, r); }
    if (s.salvosLeft == g.salvos / 4) ev(s.side, 2, Ev::AmmoLow, s.id, -1, s.salvosLeft, 0, "main battery");
    if (s.salvosLeft == 0) ev(s.side, 2, Ev::AmmoOut, s.id, -1, 0, 0, "main battery");
}

void World::doGunnery() {
    for (size_t idx : fairOrder(ships.size(), rng_)) { auto& s = ships[idx];
        if (!s.alive() || !s.cls->gun.present() || s.salvosLeft <= 0 || s.jumping) continue;
        if (s.fire == FireMode::Hold || s.comp[size_t(Comp::Guns)] == CompState::Destroyed || t_ < s.gunReadyT) continue;
        if (s.cloaked) continue;
        int tgt = pickGunTarget(s);
        s.gunTarget = tgt;
        if (tgt < 0) continue;
        fireSalvo(s, tgt, *contact(s.side, tgt));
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
        ev(sv.side, 0, Ev::SalvoResult, sv.firer, sv.target, hitsOnTarget, double(sv.points.size()));
        if (strayHits > 0 && !knows(sv.side, strayShip))
            ev(sv.side, 2, Ev::Note, sv.firer, -1, strayHits, 0, "Secondary explosions near the fall of shot. Something else was out there.");
    }
    salvos.erase(std::remove_if(salvos.begin(), salvos.end(), [&](const Salvo& s) { return s.impactT <= t_; }), salvos.end());
}

// ---------------------------------------------------------------- damage
void World::applyDamage(Ship& s, double raw, DmgType type, int srcSide, int srcObj) {
    if (!s.alive()) return;
    s.lastHitT = t_;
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
    double before = s.hull / s.cls->hull;
    s.hull -= hullDmg;
    double after = s.hull / s.cls->hull;
    if (s.hull <= 0) { destroyShip(s, srcSide); return; }
    if ((before > 0.5 && after <= 0.5) || (before > 0.25 && after <= 0.25))
        ev(s.side, 2, Ev::ShipHeavyDamage, s.id, -1, 0, after);
    double p = std::min(0.6, hullDmg / s.cls->hull * 3);
    if (rng_.chance(p)) {
        std::vector<Comp> opts = {Comp::Engines, Comp::Sensors, Comp::ShieldGen};
        if (s.cls->gun.present()) opts.push_back(Comp::Guns);
        if (s.cls->bays > 0) opts.push_back(Comp::Bays);
        Comp c = opts[rng_.below(int(opts.size()))];
        auto& st = s.comp[size_t(c)];
        if (st != CompState::Destroyed) {
            st = st == CompState::Ok ? CompState::Damaged : CompState::Destroyed;
            ev(s.side, 2, Ev::Component, s.id, -1, int(c), st == CompState::Destroyed ? 1 : 0);
            if (c == Comp::ShieldGen && st == CompState::Destroyed) s.shield = 0;
        }
    }
}

void World::destroyShip(Ship& s, int killerSide) {
    s.status = Status::Sunk; s.hull = 0; s.shield = 0; s.launchQ.clear(); s.jumping = false;
    ev(s.side, 3, Ev::ShipLost, s.id);
    for (size_t i = 0; i < sides.size(); ++i) {
        if (int(i) == s.side) continue;
        auto it = sides[i].contacts.find(s.id);
        if (it != sides[i].contacts.end() && !it->second.gone) {
            it->second.gone = true;
            ev(int(i), 3, Ev::ContactDestroyed, -1, s.id, int(i) == killerSide ? 1 : 0);
        }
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
    for (size_t i = 0; i < squads.size(); ++i) {
        const Squadron& a = squads[i];
        if (!a.alive() || a.cls->air_attack <= 0) continue;
        int best = -1; double bd = 4.0;
        for (size_t j = 0; j < squads.size(); ++j) {
            const Squadron& b = squads[j];
            if (!b.alive() || b.side == a.side) continue;
            double d = dist(a.pos, b.pos); if (d < bd) { bd = d; best = int(j); }
        }
        if (best < 0) continue;
        dmg.push_back({best, a.count * a.cls->air_attack * DT * 0.05 * rng_.range(0.5, 1.5) * db_.tuning.sk(db_.tuning.air_dealt, a.skill) * db_.tuning.sk(db_.tuning.air_taken, squads[best].skill)});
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
        best->hp -= q.count * q.cls->anti_torp * DT * rng_.range(0.5, 1.5);
        if (best->hp <= 0) { best->alive = false; ev(q.side, 1, Ev::TorpsShotDown, q.id, -1, 1); }
    }
}

void World::doAA() {
    for (auto& s : ships) {
        if (!s.alive() || (s.cls->aa_rating <= 0 && s.cls->pd_rating <= 0)) continue;
        double r = s.cls->aa_range_km;
        if (s.cls->aa_rating > 0) {
            // gunnery officers pick torpedo-laden bombers first, then the nearest threat
            Squadron* best = nullptr; double bd = 1e18;
            for (auto& q : squads) if (q.alive() && q.side != s.side) {
                double d = dist(q.pos, s.pos); if (d > r) continue;
                double score = d - (q.torpsEach > 0 ? 100 : 0);
                if (score < bd) { bd = score; best = &q; } }
            if (best) {
                best->dmgPool += s.cls->aa_rating * DT * best->cls->aa_vuln * rng_.range(0.5, 1.5) * db_.tuning.sk(db_.tuning.aa_dealt, s.skill) * db_.tuning.sk(db_.tuning.aa_taken, best->skill);
                int kills = 0;
                while (best->dmgPool >= best->cls->hp && kills < best->count) { best->dmgPool -= best->cls->hp; ++kills; }
                if (kills > 0) { int left = best->count - kills; loseCraft(*best, kills, s.side); if (left > 0) ev(s.side, 1, Ev::AirKills, s.id, best->id, kills); }
                if (s.cloaked) { s.cloaked = false; ev(s.side, 1, Ev::CloakOff, s.id); }
                s.lastFiredT = t_;
            }
        }
        if (s.cls->pd_rating > 0) {
            Torpedo* best = nullptr; double bd = std::min(r * 0.5, 3.0);
            for (auto& t : torps) if (t.alive && t.side != s.side) { double d = dist(t.pos, s.pos); if (d < bd) { bd = d; best = &t; } }
            if (best) {
                best->hp -= s.cls->pd_rating * DT * rng_.range(0.5, 1.5);
                if (best->hp <= 0) { best->alive = false; ev(s.side, 1, Ev::TorpsShotDown, s.id, -1, 1); }
            }
        }
    }
}

// ---------------------------------------------------------------- shields, damage control, jumps
void World::doShieldsAndRepair() {
    for (auto& s : ships) {
        if (!s.alive()) continue;
        auto sg = s.comp[size_t(Comp::ShieldGen)];
        if (sg != CompState::Destroyed && s.shield < s.cls->shield && t_ - s.lastHitT > 20) {
            bool wasDown = s.shield <= 0;
            s.shield = std::min(s.cls->shield, s.shield + s.cls->shield_regen * DT * (sg == CompState::Damaged ? 0.5 : 1));
            if (wasDown && s.shield > 0) ev(s.side, 1, Ev::ShieldsRestored, s.id);
        }
        int dmgIdx = -1;
        for (size_t c = 0; c < s.comp.size(); ++c) if (s.comp[c] == CompState::Damaged) { dmgIdx = int(c); break; }
        if (dmgIdx >= 0) {
            s.repairProgress += DT * db_.tuning.sk(db_.tuning.repair, s.skill);
            if (s.repairProgress >= s.cls->repair_s) {
                s.repairProgress = 0; s.comp[dmgIdx] = CompState::Ok;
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

} // namespace sf
