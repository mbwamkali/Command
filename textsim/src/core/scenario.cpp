#include "sf/scenario.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace sf {

bool loadScenario(const std::string& path, World& w, ScenarioExtras& extra, std::string& err) {
    std::string text;
    if (!readTextFile(path, text)) { err = "cannot open scenario " + path; return false; }
    return loadScenarioText(text, path, w, extra, err);
}

bool loadScenarioText(const std::string& text, const std::string& path, World& w, ScenarioExtras& extra, std::string& err) {
    std::istringstream in(text);
    std::string line; int ln = 0;
    struct PendingShip { int side; std::string cls, cs, name; Vec2 p; double h, skill; };
    std::vector<PendingShip> pend;
    struct PendingLane { std::string cs; double bearing, width; };
    std::vector<PendingLane> lanesPending;
    auto rest = [](std::istringstream& ss) { std::string r; std::getline(ss, r); size_t a = r.find_first_not_of(' '); return a == std::string::npos ? std::string() : r.substr(a); };
    while (std::getline(in, line)) {
        ++ln;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto h = line.find('#'); if (h != std::string::npos) line = line.substr(0, h);
        std::istringstream ss(line); std::string kw; if (!(ss >> kw)) continue;
        auto fail = [&](const std::string& m) { err = path + ":" + std::to_string(ln) + ": " + m; return false; };
        if (kw == "name") w.scenarioName = rest(ss);
        else if (kw == "brief") { if (!w.scenarioBrief.empty()) w.scenarioBrief += "\n"; w.scenarioBrief += rest(ss); }
        else if (kw == "seed") { ss >> w.seed; }
        else if (kw == "limit") { double m; ss >> m; w.timeLimit_s = m * 60; }
        else if (kw == "side") {
            int idx; std::string ctl; if (!(ss >> idx >> ctl)) return fail("side <index> <player|ai> <name>");
            if (idx < 0 || idx > 7) return fail("side index 0..7");
            if (int(w.sides.size()) <= idx) w.sides.resize(idx + 1);
            w.sides[idx].name = rest(ss); w.sides[idx].ai = ctl == "ai";
            if (ctl == "player") extra.playerSide = idx;
        } else if (kw == "search") {
            int s; double x, y; if (!(ss >> s >> x >> y) || s >= int(w.sides.size())) return fail("search <side> <dx> <dy>");
            double l = std::sqrt(x * x + y * y); if (l > 0) w.sides[s].searchDir = Vec2(x / l, y / l);
        } else if (kw == "ship" || kw == "reinforce") {
            int side; double minute = 0; std::string cls, cs; double x, y, hd, skill = 0.5;
            if (!(ss >> side)) return fail("missing side");
            if (kw == "reinforce" && !(ss >> minute)) return fail("missing minute");
            if (!(ss >> cls >> cs >> x >> y >> hd)) return fail(kw + " <side> " + (kw == "reinforce" ? "<minute> " : "") + "<class> <callsign> <x> <y> <heading> [skill] [name]");
            std::string tok; std::streampos pos = ss.tellg();
            if (ss >> tok) { char* end; double v = std::strtod(tok.c_str(), &end); double g; if (*end == 0) skill = v; else if (w.db().tuning.gradeSkill(tok, g)) skill = g; else ss.seekg(pos); }
            std::string name = rest(ss); if (name.empty()) name = cs;
            if (side < 0 || side >= int(w.sides.size())) return fail("declare the side before its ships");
            if (kw == "ship") pend.push_back({side, cls, cs, name, Vec2(x * SPAN_KM, y * SPAN_KM), hd, skill});
            else {
                if (!w.db().ship(cls)) return fail("unknown class " + cls);
                Reinforcement r{minute * 60, side, cls, cs, name, Vec2(x * SPAN_KM, y * SPAN_KM), hd, skill};
                w.reinforcements.push_back(r);
            }
        } else if (kw == "start") extra.startCommands.push_back(rest(ss));
        else if (kw == "ailevel") { int sd, lv; if (!(ss >> sd >> lv)) return fail("ailevel <side> <level>"); extra.aiLevel[sd] = lv; }
        else if (kw == "commander") {
            int sd; std::string g; if (!(ss >> sd >> g)) return fail("commander <side> <skill|grade> [aggressive|balanced|cautious] [name...]");
            char* end; double v = std::strtod(g.c_str(), &end); double gv;
            if (*end != 0) { if (!w.db().tuning.gradeSkill(g, gv)) return fail("unknown grade " + g); v = gv; }
            CommanderSpec c; c.skill = v;
            std::string tok; std::streampos pos = ss.tellg();
            if (ss >> tok) { if (tok == "aggressive" || tok == "balanced" || tok == "cautious") c.temper = tok; else { ss.clear(); ss.seekg(pos); } }
            c.name = rest(ss);
            extra.commander[sd] = c;
        }
        else if (kw == "chatter") {
            int sd; std::string lv; if (!(ss >> sd >> lv) || (lv != "full" && lv != "key" && lv != "terse")) return fail("chatter <side> full|key|terse");
            extra.chatter[sd] = lv;
        }
        else if (kw == "stopon") {
            int sd; if (!(ss >> sd)) return fail("stopon <side> <event names...>");
            std::string n; std::vector<std::string> names;
            while (ss >> n) { Ev k; if (n != "strike_inbound" && !evFromName(n, k)) return fail("unknown event '" + n + "' (names: strike_inbound, " + [] { std::string a; for (auto& x : evNames()) a += (a.empty() ? "" : ", ") + x; return a; }() + ")"); names.push_back(n); }
            extra.stopOn[sd] = names;
        }
        else if (kw == "zone") {   // space terrain: zone <debris|asteroid|nebula|radiation> <x> <y> <radius_km> [strength 0..1]
            std::string k; double x, y, r, st = 1; ZoneKind zk;
            if (!(ss >> k >> x >> y >> r) || !zoneKindFromName(k, zk)) return fail("zone <debris|asteroid|nebula|radiation> <x> <y> <radius_km> [strength]");
            ss >> st; Zone z; z.kind = zk; z.c = Vec2(x * SPAN_KM, y * SPAN_KM); z.r_km = r; z.strength = std::clamp(st, 0.0, 1.0);
            if (zk == ZoneKind::Debris) { z.mass0 = z.mass = 500 * z.strength; z.strength = z.mass > 0 ? 1 : 0; }   // a placed field: the mass of a cruiser's wreck
            w.terrain.add(z);
        }
        else if (kw == "lane") {   // lane <station callsign> <bearing> [width_km]: a cleared exit out of the asteroid field it sits in
            std::string cs; double b, wd = 5; if (!(ss >> cs >> b)) return fail("lane <station callsign> <bearing> [width_km]");
            ss >> wd; lanesPending.push_back({cs, b, wd});
        }
        else if (kw == "glare") {  // glare <bearing> [half_width_deg]: the star's direction; sensors looking into it are dazzled
            double b, hw = 15; if (!(ss >> b)) return fail("glare <bearing> [half_width_deg]");
            ss >> hw; w.terrain.glare.on = true; w.terrain.glare.bearing = normDeg(b); w.terrain.glare.half_deg = hw;
        }
        else if (kw == "rank") { std::string r; ss >> r; extra.rank = r == "captain" ? 0 : r == "commodore" ? 1 : 2; }
        else return fail("unknown directive '" + kw + "'");
    }
    if (w.sides.size() < 2) { err = "a scenario needs at least two sides"; return false; }
    // a commander's name and temperament are labels views and replays show; the commander's skill still reaches the
    // AI and the side through the frontend, as before
    for (auto& [sd, c] : extra.commander) if (sd >= 0 && sd < int(w.sides.size())) { w.sides[sd].cmdName = c.name; w.sides[sd].cmdTemper = c.temper; }
    for (auto& p : pend) {
        if (w.addShip(p.side, p.cls, p.cs, p.name, p.p, p.h, p.skill, err) < 0) { err = path + ": " + err; return false; }
    }
    for (auto& l : lanesPending) {
        Ship* st = w.shipByCallsign(l.cs);
        if (!st) { err = path + ": lane: no ship with callsign " + l.cs; return false; }
        bool inField = false; for (auto& z : w.terrain.zones) if (z.kind == ZoneKind::Asteroid && dist(st->pos, z.c) <= z.r_km) inField = true;
        if (!inField) { err = path + ": lane: " + l.cs + " is not inside an asteroid zone (declare the zone first)"; return false; }
        w.addLane(st->id, normDeg(l.bearing), l.width);
    }
    w.start();
    return true;
}

} // namespace sf
