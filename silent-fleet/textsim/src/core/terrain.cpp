// Space terrain (Jared 2026-12-21): zone geometry, data/terrain.cfg, and what zones do to ships each step.
// Proposal: https://claude.ai/artifact/6BKKwi1N4DKvS31BzftC8r (decisions log item 19).
#include "sf/terrain.hpp"
#include "sf/world.hpp"
#include "sf/data.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>

namespace sf {

const char* zoneKindName(ZoneKind k) {
    switch (k) { case ZoneKind::Debris: return "debris"; case ZoneKind::Asteroid: return "asteroid"; case ZoneKind::Nebula: return "nebula"; case ZoneKind::Radiation: return "radiation"; }
    return "?";
}
bool zoneKindFromName(const std::string& n, ZoneKind& out) {
    if (n == "debris") out = ZoneKind::Debris; else if (n == "asteroid" || n == "asteroids") out = ZoneKind::Asteroid;
    else if (n == "nebula") out = ZoneKind::Nebula; else if (n == "radiation" || n == "anomaly") out = ZoneKind::Radiation; else return false;
    return true;
}

bool TerrainTuning::load(const std::string& path, std::vector<std::string>& warnings) {
    std::string text; if (!readTextFile(path, text)) return false;
    return loadText(text, path, warnings);
}
bool TerrainTuning::loadText(const std::string& text, const std::string& path, std::vector<std::string>& warnings) {
    std::map<std::string, double*> keys = {
        {"debris", &debris}, {"debris_r_capital", &debris_r_capital}, {"debris_r_cruiser", &debris_r_cruiser}, {"debris_r_destroyer", &debris_r_destroyer},
        {"debris_r_light", &debris_r_light}, {"debris_mass", &debris_mass}, {"debris_radar", &debris_radar}, {"debris_sig", &debris_sig},
        {"debris_pct_min", &debris_pct_min}, {"debris_craft_pct_km", &debris_craft_pct_km}, {"debris_gone", &debris_gone},
        {"asteroid_radar", &asteroid_radar}, {"asteroid_sig", &asteroid_sig}, {"asteroid_gun", &asteroid_gun}, {"asteroid_torp_10km", &asteroid_torp_10km},
        {"safe_capital", &safe_capital}, {"safe_cruiser", &safe_cruiser}, {"safe_escort", &safe_escort}, {"safe_craft", &safe_craft},
        {"asteroid_pct_km", &asteroid_pct_km}, {"nebula_radar", &nebula_radar}, {"nebula_shade", &nebula_shade}, {"nebula_jam", &nebula_jam},
        {"nebula_craft", &nebula_craft}, {"radiation_radar", &radiation_radar}, {"radiation_pct_min", &radiation_pct_min},
        {"radiation_delay_s", &radiation_delay_s}, {"radiation_garble", &radiation_garble}, {"radiation_seeker", &radiation_seeker},
        {"glare_factor", &glare_factor}, {"station_hardened", &station_hardened}, {"floor", &floor}, {"edge_km", &edge_km}, {"avoid", &avoid}};
    std::istringstream in(text); std::string line;
    auto trim = [](const std::string& s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == std::string::npos ? std::string() : s.substr(a, b - a + 1); };
    while (std::getline(in, line)) {
        auto h = line.find('#'); if (h != std::string::npos) line = line.substr(0, h);
        line = trim(line); if (line.empty() || line.front() == '[') continue;
        auto eq = line.find('='); if (eq == std::string::npos) { warnings.push_back(path + ": bad line: " + line); continue; }
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        auto it = keys.find(k); if (it == keys.end()) { warnings.push_back(path + ": unknown key " + k); continue; }
        *it->second = std::atof(v.c_str());
    }
    return true;
}

namespace {
// length of segment a-b inside circle (c, r), and where it enters and leaves (as shares of the segment)
double chord(Vec2 a, Vec2 b, Vec2 c, double r, double& t1, double& t2) {
    // cheap box test first: most zones are nowhere near most sensor lines
    if (std::max(a.x, b.x) < c.x - r || std::min(a.x, b.x) > c.x + r || std::max(a.y, b.y) < c.y - r || std::min(a.y, b.y) > c.y + r) return 0;
    Vec2 d = b - a, f = a - c;
    double A = d.x * d.x + d.y * d.y, C = f.x * f.x + f.y * f.y - r * r;
    if (A < 1e-12) { t1 = 0; t2 = 1; return 0; }
    double B = 2 * (f.x * d.x + f.y * d.y), disc = B * B - 4 * A * C;
    if (disc <= 0) return 0;
    double s = std::sqrt(disc);
    t1 = std::max(0.0, (-B - s) / (2 * A)); t2 = std::min(1.0, (-B + s) / (2 * A));
    if (t2 <= t1) return 0;
    return (t2 - t1) * std::sqrt(A);
}
double thin(double f, double s) { return 1 - (1 - f) * std::clamp(s, 0.0, 1.0); }
}

bool Terrain::inLane(const Zone& z, Vec2 p) const {
    if (z.kind != ZoneKind::Asteroid) return false;
    for (auto& l : lanes) {
        if (dist(l.from, z.c) > z.r_km) continue;   // a lane belongs to the field its station sits in
        Vec2 u = headingVec(l.bearing), q = p - l.from;
        double along = q.x * u.x + q.y * u.y, across = std::fabs(q.x * u.y - q.y * u.x);
        if (across <= l.width_km * 0.5 && along >= -l.width_km && along <= l.length_km) return true;
    }
    return false;
}

const Zone* Terrain::at(Vec2 p, ZoneKind k) const {
    const Zone* best = nullptr;
    for (auto& z : zones) {
        if (z.kind != k || !z.alive() || dist(p, z.c) > z.r_km) continue;
        if (k == ZoneKind::Asteroid && inLane(z, p)) continue;
        if (!best || z.strength > best->strength) best = &z;
    }
    return best;
}

double Terrain::sensorFactor(Vec2 a, Vec2 b, const TerrainTuning& T) const {
    double f = 1;
    if (glare.on && (a.x != b.x || a.y != b.y) && std::fabs(angleDiff(bearingDeg(a, b), glare.bearing)) <= glare.half_deg) f *= T.glare_factor;
    for (auto& z : zones) {
        if (!z.alive()) continue;
        double t1 = 0, t2 = 0, L = chord(a, b, z.c, z.r_km, t1, t2);
        if (L <= 0) continue;
        switch (z.kind) {
        case ZoneKind::Debris: f *= thin(T.debris_radar, z.strength); break;
        case ZoneKind::Nebula: f *= thin(T.nebula_radar, z.strength); break;
        case ZoneKind::Radiation: f *= thin(T.radiation_radar, z.strength); break;
        case ZoneKind::Asteroid: {
            double rock = L;
            if (!lanes.empty()) {   // a cleared lane is open sight: take out the stretch of the line that runs inside one
                Vec2 d = b - a; double segLen = len(d);
                for (auto& l : lanes) {
                    if (dist(l.from, z.c) > z.r_km) continue;
                    // clip the line (between t1 and t2) to the lane's rectangle, in the lane's own frame (Liang-Barsky)
                    Vec2 u = headingVec(l.bearing), q = a - l.from;
                    double p0 = q.x * u.x + q.y * u.y, pd = d.x * u.x + d.y * u.y;          // along the lane
                    double c0 = q.x * u.y - q.y * u.x, cd = d.x * u.y - d.y * u.x;          // across it
                    double lo = t1, hi = t2;
                    auto clip = [&](double v0, double dv, double mn, double mx) {
                        if (std::fabs(dv) < 1e-12) { if (v0 < mn || v0 > mx) hi = lo - 1; return; }
                        double ta = (mn - v0) / dv, tb = (mx - v0) / dv; if (ta > tb) std::swap(ta, tb);
                        lo = std::max(lo, ta); hi = std::min(hi, tb);
                    };
                    clip(p0, pd, -l.width_km, l.length_km); clip(c0, cd, -l.width_km * 0.5, l.width_km * 0.5);
                    if (hi > lo) rock -= (hi - lo) * segLen;
                }
                rock = std::max(0.0, rock);
            }
            if (rock > 0) f *= std::pow(T.asteroid_radar, rock / 10 * z.strength);
            break;
        }
        }
        if (f <= T.floor) return T.floor;
    }
    return std::max(f, T.floor);
}

double Terrain::coverSig(Vec2 p, const TerrainTuning& T) const {
    double f = 1;
    if (auto z = at(p, ZoneKind::Debris)) f *= thin(T.debris_sig, z->strength);
    if (auto z = at(p, ZoneKind::Asteroid)) f *= thin(T.asteroid_sig, z->strength);
    return f;
}

// ---------------------------------------------------------------- World: terrain each step

double World::safeSpeed(const Ship& s) const {
    const auto& T = db_.terrain;
    switch (s.cls->tier) {
    case Tier::Titan: case Tier::Capital: case Tier::Auxiliary: return T.safe_capital;
    case Tier::Cruiser: return T.safe_cruiser;
    default: return T.safe_escort;
    }
}

double World::hardening(const Ship& s, const Zone& z) const {
    return s.cls->station && z.start ? db_.terrain.station_hardened : 1.0;
}

void World::addLane(int station, double bearing, double width_km) {
    const Ship* st = ship(station); if (!st) return;
    Lane l; l.station = station; l.from = st->pos; l.bearing = bearing; l.width_km = width_km;
    // run out to the edge of the asteroid field the station sits in, plus a little
    double len = 0; Vec2 u = headingVec(bearing);
    for (auto& z : terrain.zones) {
        if (z.kind != ZoneKind::Asteroid || dist(st->pos, z.c) > z.r_km) continue;
        Vec2 f = st->pos - z.c; double B = f.x * u.x + f.y * u.y, C = f.x * f.x + f.y * f.y - z.r_km * z.r_km;
        double s = -B + std::sqrt(std::max(0.0, B * B - C)); len = std::max(len, s);
    }
    l.length_km = len + 2;
    terrain.lanes.push_back(l);
}

bool World::knowsLane(int side, const Lane& l) const {
    const Ship* st = ship(l.station); if (!st) return false;
    if (st->side == side) return true;
    const Contact* c = contact(side, l.station);
    return c && c->best >= ContactLevel::Identified;   // their scouts have mapped the station and the way in
}

void World::spawnDebris(const Ship& s) {
    const auto& T = db_.terrain;
    if (T.debris <= 0 || s.cls->station) return;
    Zone z; z.kind = ZoneKind::Debris; z.c = s.pos; z.fromShip = s.id; z.start = false;
    switch (s.cls->tier) {
    case Tier::Titan: z.r_km = T.debris_r_capital * 1.5; break;
    case Tier::Capital: case Tier::Auxiliary: z.r_km = T.debris_r_capital; break;
    case Tier::Cruiser: z.r_km = T.debris_r_cruiser; break;
    case Tier::Destroyer: z.r_km = T.debris_r_destroyer; break;
    default: z.r_km = T.debris_r_light; break;
    }
    z.mass0 = z.mass = std::max(1.0, s.cls->hull * T.debris_mass);
    z.strength = 1;
    int id = terrain.add(z);
    for (size_t i = 0; i < sides.size(); ++i) {   // the owner knows; so does anyone who saw it go
        bool saw = int(i) == s.side; if (!saw) { const Contact* c = contact(int(i), s.id); saw = c && c->gone; }
        if (saw) { Event e; e.side = int(i); e.prio = 1; e.kind = Ev::Note; e.subject = s.id; e.count = id; e.value = z.r_km; e.pos = z.c;
                   e.text = "The wreck has left a debris field about " + std::to_string(int(z.r_km * 2 + 0.5)) + " km across. Sensors are blind through it."; emit(e); }
    }
}

// One step of terrain effects on ships, craft and debris. Called only when there is terrain.
void World::doTerrain() {
    const auto& T = db_.terrain;
    const double km1 = DT / 60.0;   // minutes per step
    auto hurt = [&](Ship& s, double pts, bool hullToo, Zone* wear) {   // shield first; hull only if hullToo
        if (hullToo && pts > 0) s.lastHitT = t_;   // rock and wreckage are hits: shields don't regrow while they keep coming
        double took = std::min(s.shield, pts); s.shield -= took; double rest = pts - took;
        if (hullToo && rest > 0) { s.hull -= rest; took += rest; }
        if (wear) { wear->mass -= took; wear->strength = std::max(0.0, wear->mass / wear->mass0); }
        if (s.hull <= 0) destroyShip(s, -1);
    };
    for (auto& s : ships) {
        if (!s.alive()) continue;
        const double full = s.cls->shield > 0 ? s.cls->shield : s.cls->hull;
        if (Zone* z = terrain.at(s.pos, ZoneKind::Debris)) {
            double wasStr = z->strength;
            hurt(s, full * T.debris_pct_min / 100 * km1 * z->strength * hardening(s, *z), true, z);
            noteZone(s, *z);
            if (wasStr >= T.debris_gone && z->strength < T.debris_gone) {
                z->strength = 0;
                ev(s.side, 1, Ev::Note, s.id, -1, z->id, 0, "We've pushed through the worst of the debris. That field is clear now.");
            }
            if (!s.alive()) continue;
        }
        if (Zone* z = terrain.at(s.pos, ZoneKind::Radiation)) {
            hurt(s, full * T.radiation_pct_min / 100 * km1 * z->strength * hardening(s, *z), false, nullptr);
            noteZone(s, *z);
        }
        if (Zone* z = terrain.at(s.pos, ZoneKind::Asteroid)) {
            double safe = safeSpeed(s);
            if (s.speed > safe) {
                double over = s.speed / safe - 1;
                hurt(s, full * T.asteroid_pct_km / 100 * over * over * kmhToKms(s.speed) * DT * z->strength * hardening(s, *z), true, nullptr);
                if (!s.alive()) continue;
            }
            noteZone(s, *z);
        }
        if (Zone* z = terrain.at(s.pos, ZoneKind::Nebula)) noteZone(s, *z);
    }
    // craft: no big shields, so the debris tears at the airframes; asteroids make the pilots slow down (see movement)
    if (T.debris > 0) for (int i : liveSquads()) {
        Squadron& q = squads[size_t(i)];
        if (!q.alive()) continue;
        Zone* z = terrain.at(q.pos, ZoneKind::Debris); if (!z) continue;
        double km = dist(q.pos, q.prevPos);
        double dmg = q.count * q.cls->hp * T.debris_craft_pct_km / 100 * km * z->strength;
        q.dmgPool += dmg;
        int lost = 0; while (q.dmgPool >= q.cls->hp && lost < q.count) { q.dmgPool -= q.cls->hp; ++lost; }
        if (lost > 0) { ev(q.side, 1, Ev::Note, q.id, -1, lost, 0, "Lost " + std::to_string(lost) + (lost == 1 ? " craft" : " craft") + " to debris."); loseCraft(q, lost, -1); }
    }
    // cleared debris fields leave the list (nothing points at them by position)
    terrain.zones.erase(std::remove_if(terrain.zones.begin(), terrain.zones.end(), [](const Zone& z) { return z.kind == ZoneKind::Debris && !z.alive(); }), terrain.zones.end());
}

void World::noteZone(const Ship& s, const Zone& z) {
    if (!zoneNoted_.insert({s.id, z.id}).second) return;
    const char* what = "";
    switch (z.kind) {
    case ZoneKind::Debris: what = "Into the debris field. Sensors are blind and the shields are taking hits."; break;
    case ZoneKind::Asteroid: what = "Entering the asteroid field. Holding to safe speed; we'll be hard to see in here."; break;
    case ZoneKind::Nebula: what = "Inside the nebula. Radar is down to a fraction."; break;
    case ZoneKind::Radiation: what = "Radiation alarm. Shields are bleeding and the comms are full of static."; break;
    }
    if (s.cls->station) return;
    ev(s.side, 1, Ev::Note, s.id, -1, z.id, 0, what);
}

// Captains on a move order keep clear of debris fields and radiation zones, and use the lanes they know of to get into
// and out of an asteroid field. Returns the point to steer at (dest itself when nothing is in the way).
Vec2 World::steerAround(const Ship& s, Vec2 dest) const {
    const auto& T = db_.terrain;
    if (T.avoid <= 0 || s.cls->flank_kmh <= 0) return dest;
    // lanes: in by the mouth, along the lane, out by the mouth
    for (auto& z : terrain.zones) {
        if (z.kind != ZoneKind::Asteroid || !z.alive()) continue;
        bool destIn = dist(dest, z.c) < z.r_km, meIn = dist(s.pos, z.c) < z.r_km;
        if (destIn == meIn && !(meIn && terrain.inLane(z, s.pos) && !terrain.inLane(z, dest))) continue;
        const Lane* best = nullptr; double bd = 1e18; Vec2 mouth;
        for (auto& l : terrain.lanes) {
            if (dist(l.from, z.c) > z.r_km || !knowsLane(s.side, l)) continue;
            Vec2 m = l.from + headingVec(l.bearing) * l.length_km;
            double d = dist(s.pos, m) + dist(m, dest); if (d < bd) { bd = d; best = &l; mouth = m; }
        }
        if (!best) continue;
        if (!meIn && destIn) return dist(s.pos, mouth) > 2 ? mouth : dest;           // to the mouth, then down the lane
        if (meIn && terrain.inLane(z, s.pos) && !destIn) return dist(s.pos, mouth) > 2 ? mouth : dest;   // out the way we came
    }
    // hazards in the way
    const Zone* hit = nullptr; double first = 2;
    for (auto& z : terrain.zones) {
        if ((z.kind != ZoneKind::Debris && z.kind != ZoneKind::Radiation) || z.strength < 0.2) continue;
        if (dist(s.pos, z.c) < z.r_km || dist(dest, z.c) < z.r_km) continue;   // already inside, or going there on purpose
        Vec2 d = dest - s.pos, f = s.pos - z.c; double A = d.x * d.x + d.y * d.y; if (A < 1e-9) continue;
        double B = 2 * (f.x * d.x + f.y * d.y), C = f.x * f.x + f.y * f.y - z.r_km * z.r_km, disc = B * B - 4 * A * C;
        if (disc <= 0) continue;
        double t1 = (-B - std::sqrt(disc)) / (2 * A); if (t1 < 0 || t1 > 1 || t1 >= first) continue;
        first = t1; hit = &z;
    }
    if (!hit) return dest;
    double dc = dist(s.pos, hit->c), R = hit->r_km + 1.5;
    if (dc <= R) return s.pos + (s.pos - hit->c) * (1.0 / std::max(dc, 1e-6));   // too close for a tangent: step straight out
    double ang = std::asin(R / dc) * 180 / kPi, b = bearingDeg(s.pos, hit->c), want = bearingDeg(s.pos, dest);
    double a1 = normDeg(b + ang), a2 = normDeg(b - ang);
    double pick = std::fabs(angleDiff(want, a1)) < std::fabs(angleDiff(want, a2)) ? a1 : a2;
    return s.pos + headingVec(pick) * dc;
}

// Comms scramble (radiation): an order to a ship inside a radiation zone arrives late, and some come through garbled.
// Garbling rolls on a hash of the battle seed, the ship and the time, not on the battle's dice, so a replay of the
// same orders gives the same battle.
bool World::scrambleOrder(const OrderRecord& r) {
    if (delivering_ || terrain.zones.empty()) return false;
    switch (r.kind) {
    case OrderKind::Move: case OrderKind::Heading: case OrderKind::Speed: case OrderKind::Stop: case OrderKind::Follow: case OrderKind::Attack:
    case OrderKind::Retreat: case OrderKind::Fire: case OrderKind::Ammo: case OrderKind::Evade: case OrderKind::Torps: case OrderKind::Launch: case OrderKind::Jump: break;
    default: return false;
    }
    const Ship* s = ship(r.unit); if (!s || !s->alive()) return false;
    const Zone* z = terrain.at(s->pos, ZoneKind::Radiation); if (!z) return false;
    const auto& T = db_.terrain;
    double h = hardening(*s, *z);
    auto key = std::make_pair(r.unit, int(r.kind));
    auto it = delayed_.find(key);
    if (it != delayed_.end()) { it->second.r = r; return true; }   // a newer order replaces the one still on its way; it keeps the earlier arrival time
    uint64_t x = seed * 0x9E3779B97F4A7C15ull ^ (uint64_t(r.unit) << 32) ^ uint64_t(std::llround(t_)) ^ (uint64_t(r.kind) << 56);
    Rng hash(x);
    if (hash.chance(T.radiation_garble * z->strength * h)) {
        ev(s->side, 1, Ev::CrewReply, s->id, -1, 0, 0, "Say again, Admiral? Your last came through as static.");
        return true;
    }
    delayed_[key] = {t_ + T.radiation_delay_s * z->strength * h, r};
    return true;
}

void World::deliverOrders() {
    if (delayed_.empty()) return;
    std::vector<OrderRecord> due;
    for (auto it = delayed_.begin(); it != delayed_.end();) {
        if (it->second.t <= t_) { due.push_back(it->second.r); it = delayed_.erase(it); } else ++it;
    }
    delivering_ = true;
    for (auto& r : due) apply(r);
    delivering_ = false;
}

} // namespace sf
