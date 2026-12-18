#include "sf/scenario.hpp"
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
            int sd; std::string g, t; if (!(ss >> sd >> g)) return fail("commander <side> <skill|grade> [aggressive|balanced|cautious]");
            char* end; double v = std::strtod(g.c_str(), &end); double gv;
            if (*end != 0) { if (!w.db().tuning.gradeSkill(g, gv)) return fail("unknown grade " + g); v = gv; }
            ss >> t; extra.commander[sd] = {v, t};
        }
        else if (kw == "rank") { std::string r; ss >> r; extra.rank = r == "captain" ? 0 : r == "commodore" ? 1 : 2; }
        else return fail("unknown directive '" + kw + "'");
    }
    if (w.sides.size() < 2) { err = "a scenario needs at least two sides"; return false; }
    for (auto& p : pend) {
        if (w.addShip(p.side, p.cls, p.cs, p.name, p.p, p.h, p.skill, err) < 0) { err = path + ": " + err; return false; }
    }
    w.start();
    return true;
}

} // namespace sf
