// Detection: radar, passive hearing of cloaked ships, pings, and the contact ladder
// (blip -> contact -> identified). Each side only ever acts on its own contact table.
#include "sf/world.hpp"
#include "sf/grid.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace sf {

// Every detection loop below folds its results with max/min, so the order SensorGrid hands sensors back in can't change the answer.

double World::noiseFactor(const Ship& s) const {
    double n = 1.0;
    if (s.speed > s.cls->quiet_kmh + 1) n = 2.5;
    if (t_ - s.lastFiredT < 60 || t_ - s.lastLaunchT < 60) n = std::max(n, 4.0);
    if (s.pingLoudUntil > t_) n = std::max(n, 6.0);
    if (s.jumping) n = std::max(n, 10.0);
    return n;
}

double World::sigFactor(const Ship& s) const {
    double f = s.cls->signature;
    if (t_ < s.baysOpenUntil) f *= 1.3;
    if (s.jumping) f *= 3;
    if (s.speed > s.cls->cruise_kmh + 1) f *= 1.1;
    return f;
}

void World::see(int side, int obj, ObjKind kind, ContactLevel lvl, Vec2 pos, Vec2 vel, std::vector<int>& fresh) {
    auto& sd = sides[side];
    auto it = sd.contacts.find(obj);
    if (it == sd.contacts.end()) {
        Contact c; c.obj = obj; c.kind = kind; c.firstSeen = t_;
        if (kind == ObjKind::Ship) c.desig = "K" + std::to_string(sd.nextDesig++);
        else if (kind == ObjKind::Air) c.desig = "A" + std::to_string(sd.nextAirDesig++);
        else c.desig = "T";
        it = sd.contacts.emplace(obj, c).first; ++contactsVer_;
        fresh.push_back(obj);
    } else if (it->second.gone) {
        return;
    } else if (it->second.lost) {
        it->second.lost = false;
        if (kind == ObjKind::Ship) ev(side, 2, Ev::ContactReacquired, -1, obj);
    }
    Contact& c = it->second;
    if (lvl > c.level || t_ - c.lastSeen > 0.5) c.level = lvl; else c.level = std::max(c.level, lvl);
    if (c.level > c.best) {
        bool ident = c.level == ContactLevel::Identified && c.best < ContactLevel::Identified;
        c.best = c.level;
        if (ident && kind == ObjKind::Ship && c.firstSeen < t_) ev(side, 1, Ev::ContactIdentified, -1, obj);
    }
    c.lastSeen = t_;
    if (lvl == ContactLevel::Blip) { c.estPos = pos + Vec2(rng_.normal() * 3, rng_.normal() * 3); c.estVel = {}; }
    else { c.estPos = pos; c.estVel = vel; }
}

void World::doSensors() {
    // space terrain (Jared 2026-12-21): with no zones and no glare every terrain factor below is skipped, so a battle
    // without terrain sees exactly what it saw before
    const bool terr = terrain.any(); const auto& TT = db_.terrain;
    auto craftEyes = [&](const Squadron& q) { return terr && terrain.at(q.pos, ZoneKind::Nebula) ? TT.nebula_craft : 1.0; };   // half-blind in a nebula
    for (size_t si = 0; si < sides.size(); ++si) {
        int S = int(si);
        auto& sd = sides[si];
        std::vector<int> freshShips, freshAir, freshTorps, dummy;
        std::set<int> seen;
        auto mark = [&](int obj, ObjKind k, ContactLevel l, Vec2 p, Vec2 v) {
            std::vector<int>& fr = k == ObjKind::Ship ? freshShips : k == ObjKind::Air ? freshAir : freshTorps;
            see(S, obj, k, l, p, v, fr); seen.insert(obj);
        };
        // enemy jammers switched on (usually none or a few)
        std::vector<const Ship*> jammers;
        for (auto& j : ships) if (j.alive() && j.side != S && j.jamming && !j.cloaked && (j.cls->jam_km > 0 || j.cls->jam_cover_km > 0)) jammers.push_back(&j);
        const double jamResist = db_.tuning.cmd_jam_resist * cmdX(S);
        auto jam = [&](const Ship& o, const Ship* tgt) {
            if (jammers.empty()) return 1.0;
            double f = 1; int n = 0;
            for (auto* j : jammers) if (dist(j->pos, o.pos) <= j->cls->jam_km || (tgt && dist(j->pos, tgt->pos) <= j->cls->jam_cover_km)) {
                double jf = j->cls->jam_factor;
                if (terr && terrain.at(j->pos, ZoneKind::Nebula)) jf = std::pow(jf, TT.nebula_jam);   // the nebula carries the noise
                f = std::min(f, jf); n++; }
            f = n >= 2 ? f * 0.85 : f;
            if (jamResist != 0 && f < 1) f = std::clamp(1 - (1 - f) * (1 - jamResist), 0.02, 1.0);   // steady under jamming (cmd_jam_resist)
            return f;
        };
        // this side's own sensors, worked out once per step (they don't depend on what is being looked at)
        struct Own { const Ship* o; double sensSurf, sensAir, skSens, jamAir, skSensRaw; Vec2 pos; double radarSurf; };   // pos, radarSurf: copies kept close together (speed-up)
        std::vector<Own> own;
        for (auto& o : ships) {
            if (!o.alive() || o.side != S) continue;
            double sk = db_.tuning.sk(db_.tuning.sensors, crewSkill(o.side, o.skill));
            CompState cs = o.comp[size_t(Comp::Sensors)];
            own.push_back({&o, (cs == CompState::Ok ? 1.0 : cs == CompState::Damaged || o.cls->station ? 0.5 : 0.2) * sk,   // stations keep backup arrays
                           (cs == CompState::Ok ? 1.0 : 0.5) * sk, sk, 1.0, crewSkill(o.side, o.skill), o.pos, 0});
            own.back().radarSurf = o.cls->radar_surface_km * own.back().sensSurf;
        }
        for (auto& ow : own) ow.jamAir = jam(*ow.o, nullptr);   // jamming against air search depends on the sensor ship only
        std::vector<const Squadron*> ownAir;
        const std::vector<int> live = liveSquads();
        for (int i : live) { auto& f = squads[size_t(i)]; if (f.alive() && f.side == S) ownAir.push_back(&f); }
        SensorGrid shipGrid, airGrid; std::vector<int> near;
        shipGrid.build(own.size(), [&](size_t i) { return own[i].pos; });
        airGrid.build(ownAir.size(), [&](size_t i) { return ownAir[i]->pos; });
        double maxRadarSurf = 0, maxRadarAir = 0, maxCraftEye = 0;
        for (auto& ow : own) { maxRadarSurf = std::max(maxRadarSurf, ow.radarSurf); maxRadarAir = std::max(maxRadarAir, ow.o->cls->radar_air_km * ow.sensAir * ow.jamAir); }
        for (auto* f : ownAir) maxCraftEye = std::max(maxCraftEye, f->cls->sensor_km);
        // --- enemy ships
        for (auto& e : ships) {
            if (!e.alive() || e.side == S) continue;
            ContactLevel best = ContactLevel::None;
            double repSk = 0, repKm = 1e18;   // the best crew that reported it, and the closest look
            double sig = sigFactor(e), noise = noiseFactor(e);
            double shade = 1;   // terrain: cover, and a cloaking ship at home in a nebula
            if (terr) { sig *= terrain.coverSig(e.pos, TT); if (e.cls->can_cloak && terrain.at(e.pos, ZoneKind::Nebula)) { shade = TT.nebula_shade; sig *= shade; } }
            // a jammer gives itself away: every radar it jams gets a bearing on it
            if (e.jamming && !e.cloaked && e.cls->jam_km > 0) for (auto& o : ships) if (o.alive() && o.side == S && dist(o.pos, e.pos) <= e.cls->jam_km) { best = ContactLevel::Blip; break; }
            const bool pingOn = e.pingLoudUntil > t_;
            if (!e.cloaked && !pingOn) shipGrid.query(e.pos, maxRadarSurf * sig, near);
            else { near.clear(); for (size_t i = 0; i < own.size(); ++i) near.push_back(int(i)); }
            for (int oi : near) { auto& ow = own[size_t(oi)];
                const Ship& o = *ow.o;
                double sens = ow.sensSurf;
                if (!e.cloaked && !pingOn) {   // speed-up (2026-12-21): out of plain radar range, nothing below can change
                    Vec2 v = ow.pos - e.pos; double d2 = v.x * v.x + v.y * v.y, r0 = ow.radarSurf * sig;
                    if (d2 > r0 * r0 * (1 + 1e-9)) continue;
                }
                double d = dist(o.pos, e.pos); bool saw = false;
                if (!e.cloaked) {
                    // jamming only ever shrinks radar range (factor <= 1), so a target beyond the unjammed range
                    // can't be seen: skip the jammer check for it. Same answer, fewer sums.
                    double r0 = o.cls->radar_surface_km * sens * sig;
                    double r = d > r0 ? r0 : r0 * jam(o, &e);
                    if (terr && d <= r) r *= terrain.sensorFactor(o.pos, e.pos, TT);   // terrain only ever shortens it
                    saw = d <= r;
                    if (d <= r * 0.6) best = std::max(best, ContactLevel::Identified);
                    else if (d <= r) best = std::max(best, ContactLevel::Contact);
                } else {
                    double h = o.cls->hearing_km * sens * noise * shade; saw = d <= h;
                    if (d <= h * 0.5) best = std::max(best, ContactLevel::Identified);
                    else if (d <= h) best = std::max(best, ContactLevel::Contact);
                    else if (noise > 1.0 && d <= o.cls->radar_surface_km * sens * 0.04 * noise) best = std::max(best, ContactLevel::Blip);
                }
                if (pingOn && d <= e.cls->ping_km * 4) best = std::max(best, ContactLevel::Contact);
                if (saw) { repSk = std::max(repSk, ow.skSensRaw); repKm = std::min(repKm, d); }
            }
            airGrid.query(e.pos, maxCraftEye * (e.cloaked ? 0.1 : e.cls->signature), near);
            for (int ai : near) {
                const Squadron& q = *ownAir[size_t(ai)];
                double r = q.cls->sensor_km * (e.cloaked ? 0.1 : e.cls->signature);
                { Vec2 v = q.pos - e.pos; if (v.x * v.x + v.y * v.y > r * r * (1 + 1e-9)) continue; }   // out of range (terrain only shortens it)
                double d = dist(q.pos, e.pos);
                if (terr && d <= r) r *= terrain.sensorFactor(q.pos, e.pos, TT) * terrain.coverSig(e.pos, TT) * shade * craftEyes(q);
                if (d <= r * 0.5) best = std::max(best, ContactLevel::Identified);
                else if (d <= r) best = std::max(best, ContactLevel::Contact);
                if (d <= r) { repSk = std::max(repSk, crewSkill(q.side, q.skill)); repKm = std::min(repKm, d); }
            }
            if (sd.pingRevealUntil > t_ && dist(sd.pingPos, e.pos) <= sd.pingRadius) best = ContactLevel::Identified;
            if (best != ContactLevel::None) { mark(e.id, ObjKind::Ship, best, e.pos, objVel(e.id)); believe(S, e, best, repSk, repKm); }
        }
        // --- enemy squadrons
        for (int qi : live) { auto& q = squads[size_t(qi)];
            if (!q.alive() || q.side == S) continue;
            ContactLevel best = ContactLevel::None;
            double sigScale = std::sqrt(std::max(0.01, q.cls->signature / 0.1));
            shipGrid.query(q.pos, maxRadarAir * sigScale, near);
            for (int oi : near) { auto& ow = own[size_t(oi)];
                const Ship& o = *ow.o;
                double sens = ow.sensAir;
                double r = o.cls->radar_air_km * sens * sigScale * ow.jamAir;
                { Vec2 v = o.pos - q.pos; if (v.x * v.x + v.y * v.y > r * r * (1 + 1e-9)) continue; }   // out of range
                double d = dist(o.pos, q.pos);
                if (terr && d <= r) r *= terrain.sensorFactor(o.pos, q.pos, TT);
                if (d <= r * 0.4) best = std::max(best, ContactLevel::Identified);
                else if (d <= r) best = std::max(best, ContactLevel::Contact);
            }
            airGrid.query(q.pos, maxCraftEye * sigScale, near);
            for (int ai : near) {
                const Squadron& f = *ownAir[size_t(ai)];
                double r = f.cls->sensor_km * sigScale;
                { Vec2 v = f.pos - q.pos; if (v.x * v.x + v.y * v.y > r * r * (1 + 1e-9)) continue; }   // out of range
                double d = dist(f.pos, q.pos);
                if (terr && d <= r) r *= terrain.sensorFactor(f.pos, q.pos, TT) * craftEyes(f);
                if (d <= r * 0.5) best = std::max(best, ContactLevel::Identified);
                else if (d <= r) best = std::max(best, ContactLevel::Contact);
            }
            if (best != ContactLevel::None) mark(q.id, ObjKind::Air, best, q.pos, objVel(q.id));
        }
        // --- enemy torpedoes (small, fast, only seen fairly close)
        for (auto& t : torps) {
            if (!t.alive || t.side == S) continue;
            bool det = false;
            // the launch sprint is loud: every ship in earshot hears it and gets a bearing and course.
            // After it the torpedo runs cold (run_signature), so only nearby or sharp-eyed sensors keep the track.
            bool loud = t.cls->sprinting(t.cls->range_km - t.rangeLeft) || (t.homing && t.cls->sprint_kmh > 0);
            double sig = t.cls->run_signature;   // the sprint is caught by the "heard" rule above, not by brighter radar returns
            for (auto& ow : own) {
                const Ship& o = *ow.o;
                double d = dist(o.pos, t.pos);
                if (loud && d <= (t.cls->sprint_heard_km >= 0 ? t.cls->sprint_heard_km : db_.tuning.sprint_heard_km)) det = true;
                if (d <= std::min(o.cls->radar_air_km, 30.0) * 0.5 * sig * o.cls->torp_track * ow.skSens) det = true;
            }
            for (auto* fp : ownAir) if (dist(fp->pos, t.pos) <= fp->cls->sensor_km * 0.5 * sig) det = true;
            if (det) mark(t.id, ObjKind::Torp, ContactLevel::Contact, t.pos, objVel(t.id));
        }
        // --- contacts not seen this step
        for (auto& [id, cp] : contactList(S)) { Contact& c = *cp;
            if (seen.count(id) || c.gone) continue;
            c.level = ContactLevel::None;
            if (!c.lost && t_ - c.lastSeen > 60) {
                c.lost = true;
                if (c.kind == ObjKind::Ship) ev(S, 2, Ev::ContactLost, -1, id);
                else if (c.kind == ObjKind::Air) ev(S, 0, Ev::ContactLost, -1, id);
            }
            if (c.kind == ObjKind::Air && !objAlive(id)) c.gone = true;
        }
        // --- reports on fresh contacts, grouped into forces
        auto nearestOwn = [&](Vec2 p) {
            int best = -1; double bd = 1e18;
            for (auto& o : ships) if (o.alive() && o.side == S) { double d = dist(o.pos, p); if (d < bd) { bd = d; best = o.id; } }
            for (auto* fp : ownAir) { const auto& f = *fp; double d = dist(f.pos, p) * 1.5; if (d < bd) { bd = d; best = f.id; } }
            return best;
        };
        if (!freshShips.empty()) {
            Vec2 c{0, 0}; for (int id : freshShips) c += sd.contacts[id].estPos; c = c * (1.0 / freshShips.size());
            Event e; e.side = S; e.prio = 3; e.kind = freshShips.size() > 1 ? Ev::NewForce : Ev::NewContact;
            e.subject = freshShips.front(); e.count = int(freshShips.size()); e.pos = c; e.actor = nearestOwn(c); emit(e);
        }
        if (!freshAir.empty()) {
            int craft = 0; Vec2 c{0, 0};
            for (int id : freshAir) { if (auto q = squad(id)) craft += q->count; c += sd.contacts[id].estPos; }
            c = c * (1.0 / freshAir.size());
            Event e; e.side = S; e.prio = craft >= 12 ? 3 : 2; e.kind = Ev::NewContact; e.subject = freshAir.front();
            e.count = int(freshAir.size()); e.value = craft; e.pos = c; e.actor = nearestOwn(c); e.text = "air"; emit(e);
        }
        if (!freshTorps.empty()) {
            Vec2 c{0, 0}; for (int id : freshTorps) c += sd.contacts[id].estPos; c = c * (1.0 / freshTorps.size());
            Event e; e.side = S; e.prio = t_ - sd.lastTorpWarnT < 30 ? 1 : 3; e.kind = Ev::TorpsInbound; sd.lastTorpWarnT = t_; e.count = int(freshTorps.size()); e.pos = c; e.actor = nearestOwn(c); emit(e);
        }
    }
}

} // namespace sf

namespace sf {
double World::jamFactor(const Ship& o, const Ship* tgt) const {
    double f = 1; int n = 0;
    for (auto& j : ships) if (j.alive() && j.side != o.side && j.jamming && !j.cloaked && (dist(j.pos, o.pos) <= j.cls->jam_km || (tgt && dist(j.pos, tgt->pos) <= j.cls->jam_cover_km))) { f = std::min(f, j.cls->jam_factor); n++; }
    f = n >= 2 ? f * 0.85 : f;
    if (db_.tuning.cmd_jam_resist != 0 && f < 1) f = std::clamp(1 - (1 - f) * (1 - db_.tuning.cmd_jam_resist * cmdX(o.side)), 0.02, 1.0);
    return f;
}
// Crew report errors: the class a side believes a ship to be. A first report may name the wrong class (a lookalike
// within one size tier), more often from a green crew and at long range; a close look or a veteran crew corrects it.
void World::believe(int side, const Ship& e, ContactLevel level, double crewSk, double nearKm) {
    auto it = sides[size_t(side)].contacts.find(e.id); if (it == sides[size_t(side)].contacts.end()) return;
    Contact& c = it->second; const auto& T = db_.tuning;
    if (T.report_err <= 0) { c.cls = e.cls; return; }
    if (!reportSeeded_) { reportRng_ = Rng(seed * 2654435761ull + 97); reportSeeded_ = true; }
    if (level < ContactLevel::Contact) return;   // a blip says nothing about what it is
    if (!c.cls) {
        double p = T.report_err * 2 * (1 - std::clamp(crewSk, 0.0, 1.0)) * (level >= ContactLevel::Identified ? 0.5 : 1);
        c.cls = e.cls;
        if (reportRng_.chance(p)) {
            std::vector<const ShipClass*> look;
            for (auto& [k, sc] : db_.ships()) if (&sc != e.cls && !sc.station && sc.flank_kmh > 0 && std::abs(int(sc.tier) - int(e.cls->tier)) <= 1) look.push_back(&sc);
            if (!look.empty()) { c.cls = look[size_t(reportRng_.below(int(look.size())))]; ++sides[size_t(side)].reportsWrong; }
        }
    } else if (c.cls != e.cls && level >= ContactLevel::Identified && (nearKm <= T.report_fix_km || crewSk >= T.experienced_at)) {
        c.cls = e.cls; ++sides[size_t(side)].reportsFixed;
    }
}
double World::cmdX(int side) const { return side < 0 || side >= int(sides.size()) ? 0 : std::clamp((sides[side].cmdSkill - 0.5) / 0.2, -1.5, 1.5); }
double World::crewSkill(int side, double skill) const { return db_.tuning.cmd_lift == 0 ? skill : std::clamp(skill + db_.tuning.cmd_lift * cmdX(side), 0.0, 1.0); }
double World::dcMul(int side) const { return db_.tuning.vet_dc == 0 ? 1 : std::clamp(1 + db_.tuning.vet_dc * cmdX(side), 0.4, 2.5); }
double World::deckMul(int side) const { return db_.tuning.cmd_deck == 0 ? 1 : std::clamp(1 - db_.tuning.cmd_deck * cmdX(side), 0.3, 2.5); }
// Passive listening: a radar is heard well beyond the range at which it can see you.
bool World::hearsRadar(const Ship& s, const Ship& e) const {
    if (!e.alive() || e.side == s.side || e.cloaked || e.comp[size_t(Comp::Sensors)] == CompState::Destroyed) return false;
    return dist(s.pos, e.pos) <= std::max(e.cls->radar_surface_km, e.cls->radar_air_km) * 1.2;
}
}
