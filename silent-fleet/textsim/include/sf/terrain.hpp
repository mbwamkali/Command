// Space terrain (Jared 2026-12-21, decisions log item 19): zones that cut sensors, hide ships, hurt them and scramble
// comms. One system, five kinds: debris fields (left by wrecks), asteroid fields, nebulae, radiation anomalies and
// star glare. Every number lives in data/terrain.cfg. A battle with no zones, no glare and debris switched off runs
// exactly as before (same results per seed).
#pragma once
#include "sf/math.hpp"
#include <string>
#include <vector>

namespace sf {

enum class ZoneKind { Debris, Asteroid, Nebula, Radiation };
const char* zoneKindName(ZoneKind k);
bool zoneKindFromName(const std::string& n, ZoneKind& out);

struct Zone {
    int id = -1;
    ZoneKind kind = ZoneKind::Asteroid;
    Vec2 c; double r_km = 10;
    double strength = 1;          // 0..1: how thick it is. Debris thins as ships push through it (mass / mass0).
    double mass0 = 0, mass = 0;   // debris only: the wreck's mass, worn down by the shield and hull damage ships take inside
    int fromShip = -1;            // debris only: the ship whose wreck this is
    bool start = true;            // in place when the battle began (stations built inside are hardened against it)
    bool alive() const { return strength > 0; }
};

// A cleared corridor out of an asteroid field (Jared 2026-12-21): from a station out along a bearing to the field's
// edge. Inside it there is no hazard and no cover, and sensors see clearly along it.
struct Lane { int station = -1; Vec2 from; double bearing = 0, width_km = 5, length_km = 0; };

// Star glare: sensors looking into a wedge toward the star are dazzled. Map-wide.
struct Glare { bool on = false; double bearing = 90, half_deg = 15; };

// data/terrain.cfg. Percentages are of the ship's full shield (or hull when it has none).
struct TerrainTuning {
    double debris = 0;                 // 1: destroyed ships leave debris fields (0 = off, results unchanged)
    double debris_r_capital = 6, debris_r_cruiser = 4, debris_r_destroyer = 2, debris_r_light = 1.5;   // km
    double debris_mass = 0.5;          // field mass = this x the wreck's hull
    double debris_radar = 0.5;         // radar looking through a full-strength field works at this share of its range
    double debris_sig = 0.8;           // ships inside are this much harder to see
    double debris_pct_min = 0.5;       // shield damage per minute inside, % of full shield, at full strength
    double debris_craft_pct_km = 1;    // craft: hull damage per km flown inside, % of one craft's hp
    double debris_gone = 0.05;         // a field worn below this strength is cleared
    double asteroid_radar = 0.6;       // radar x this for every 10 km of rock between sensor and target
    double asteroid_sig = 0.6, asteroid_gun = 0.6;   // ships inside: harder to see; gun hits x this (rocks take the rest)
    double asteroid_torp_10km = 0.15;  // chance a torpedo strikes rock per 10 km run inside
    double safe_capital = 15, safe_cruiser = 18, safe_escort = 22, safe_craft = 300;   // km/h
    double asteroid_pct_km = 2;        // above safe speed: shield (then hull) % per km x (speed/safe - 1)^2
    double nebula_radar = 0.4;         // radar into, out of or through a nebula
    double nebula_shade = 0.5;         // a cloaking ship inside: every sensor's range against it x this (radar and hearing)
    double nebula_jam = 2;             // a jammer inside: its jam factor is raised to this power (2 = squared, stronger)
    double nebula_craft = 0.3;         // craft inside fly half-blind: their sensors x this
    double radiation_radar = 0.7;
    double radiation_pct_min = 3;      // shield drain per minute inside; shields cannot regrow inside
    double radiation_delay_s = 120;    // orders to ships inside arrive this late ...
    double radiation_garble = 0.1;     // ... and this share are garbled (lost; the captain asks again)
    double radiation_seeker = 0.6;     // torpedo seeker range and turn rate inside
    double glare_factor = 0.3;         // radar and eyes looking into the glare wedge
    double station_hardened = 0.25;    // a station built inside a zone takes this share of its damage and scrambling
    double floor = 0.1;                // terrain never cuts a sensor below this share of its range
    double edge_km = 3;                // captains slow down this far before entering an asteroid field
    double avoid = 1;                  // 1: captains on a move order steer around debris and radiation; use known lanes
    bool load(const std::string& path, std::vector<std::string>& warnings);
    bool loadText(const std::string& text, const std::string& name, std::vector<std::string>& warnings);
};

struct Terrain {
    std::vector<Zone> zones;
    std::vector<Lane> lanes;
    Glare glare;
    int nextId = 1;
    bool any() const { return !zones.empty() || glare.on; }
    int add(Zone z) { z.id = nextId++; zones.push_back(z); return z.id; }
    // true if p lies in a cleared lane of asteroid zone z
    bool inLane(const Zone& z, Vec2 p) const;
    // the strongest zone of this kind containing p (asteroid: not counting lanes), or nullptr
    const Zone* at(Vec2 p, ZoneKind k) const;
    Zone* at(Vec2 p, ZoneKind k) { return const_cast<Zone*>(static_cast<const Terrain*>(this)->at(p, k)); }
    // share of a sensor's range left when looking from a to b (glare, and every zone the line crosses), >= floor
    double sensorFactor(Vec2 a, Vec2 b, const TerrainTuning& T) const;
    // signature multiplier for a ship sitting at p (cover)
    double coverSig(Vec2 p, const TerrainTuning& T) const;
};

} // namespace sf
