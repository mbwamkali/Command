// Example "view" with no console: drives a Battle and writes one JSON line per frame
// (what one side can see, plus that side's report lines). A 2D web view, a test tool or an
// Unreal actor would follow the same pattern: tick, read view(side), read events, draw.
//   frame_dump <classes.cfg> <scenario.scn> [minutes] [seconds-per-frame]
#include "report.hpp"
#include "sf/battle.hpp"
#include "sf/scenario.hpp"
#include <cstdio>
#include <cstdlib>

using namespace sf;

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: frame_dump classes.cfg scenario.scn [minutes] [seconds-per-frame]\n"); return 1; }
    ClassDB db; std::string err;
    if (!db.load(argv[1], err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    World w(db); ScenarioExtras ex;
    if (!loadScenario(argv[2], w, ex, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    double minutes = argc > 3 ? std::atof(argv[3]) : 60, every = argc > 4 ? std::atof(argv[4]) : 60;
    int side = ex.playerSide;
    w.sides[side].ai = true;               // let the crews play both sides for the demo
    Battle b(w, side);
    Reporter rep(w, side);
    for (auto& s : w.ships) if (s.side == side) { rep.flagship = s.id; break; }
    std::vector<std::string> lines;
    while (w.time() < minutes * 60 && !w.result().over) {
        for (auto& e : b.tick()) if ((e.side == side || e.side == -1) && e.prio >= 2) { auto l = rep.format(e); if (!l.empty()) lines.push_back(l); }
        if (std::fmod(w.time(), every) != 0 && !w.result().over) continue;
        std::printf("{\"t\":%.0f,\"objects\":[", w.time());
        bool first = true;
        for (auto& o : w.view(side)) {
            std::printf("%s{\"id\":%d,\"kind\":%d,\"own\":%s,\"desig\":\"%s\",\"class\":\"%s\",\"x\":%.3f,\"y\":%.3f,\"hdg\":%.1f,\"level\":%d,\"err\":%.1f}",
                        first ? "" : ",", o.id, int(o.kind), o.own ? "true" : "false", o.desig.c_str(), o.classKey.c_str(), o.pos.x, o.pos.y, o.heading, int(o.level), o.errorKm);
            first = false;
        }
        std::printf("],\"feed\":[");
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string l; for (char ch : lines[i]) { if (ch == '"' || ch == '\\') l += '\\'; l += ch; }
            std::printf("%s\"%s\"", i ? "," : "", l.c_str());
        }
        std::printf("]}\n");
        lines.clear();
    }
    return 0;
}
