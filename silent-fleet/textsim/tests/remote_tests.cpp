// The table picture over the service must read back exactly (2026-12-23): a frame written by tableFrameJson and read
// by RemoteTable is written again byte for byte the same, at many moments of a real battle, plot log included.
//   remote_tests <data dir>
#include "remote.hpp"
#include "sf/battle.hpp"
#include "sf/scenario.hpp"
#include <cstdio>
#include <string>

using namespace sf;

int main(int argc, char** argv) {
    std::string data = argc > 1 ? argv[1] : "data";
    ClassDB db; std::string err;
    if (!db.load(data + "/classes.cfg", err)) { std::printf("%s\n", err.c_str()); return 1; }
    int fails = 0, checks = 0, markers = 0, logLines = 0;
    for (const char* scn : {"first_contact", "carrier_duel", "rock_harbor"}) {
        World w(db); ScenarioExtras ex;
        if (!loadScenario(data + "/scenarios/" + scn + ".scn", w, ex, err)) { std::printf("%s\n", err.c_str()); return 1; }
        for (auto& sd : w.sides) sd.ai = true;
        Battle b(w, ex.playerSide);
        TableView tv(w, ex.playerSide); RemoteTable rt; uint64_t sent = 0;
        while (w.time() < 4 * 3600 && !w.result().over) {
            tv.addEvents(b.tick());
            if (long(w.time()) % 120 != 0) continue;
            for (double fold : {0.0, 5.0}) {
                TableFrame f = tv.frame(fold);
                std::string a = tableFrameJson(f, tv.logSeq(), sent);
                if (rt.apply(a) != "table") { ++fails; std::printf("  FAIL %s t=%.0f: frame didn't parse\n", scn, w.time()); continue; }
                // what the view now holds, written again with the whole log, must equal the source with the whole log
                std::string src = tableFrameJson(f, tv.logSeq(), tv.logSeq() > f.log->size() ? tv.logSeq() - f.log->size() : 0);
                std::string back = tableFrameJson(rt.frame(), tv.logSeq(), tv.logSeq() > rt.frame().log->size() ? tv.logSeq() - rt.frame().log->size() : 0);
                ++checks; markers += int(f.markers.size());
                if (src != back) { ++fails; if (fails < 4) std::printf("  FAIL %s t=%.0f fold %.0f: read-back differs\n", scn, w.time(), fold); }
                sent = tv.logSeq();
            }
        }
        logLines += int(rt.frame().log->size());
    }
    std::printf("Table frames read back exactly: %d of %d (%d markers, %d plot log lines)\n", checks - fails, checks, markers, logLines);
    std::printf("%s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
