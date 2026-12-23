// silentfleet: text-only battle simulator console.
//   silentfleet [scenario] [--data classes.cfg] [--script orders.txt] [--seed N] [--spectate] [--feed 0-3]
//   silentfleet --replay battle.replay
#include "console.hpp"
#include "sf/scenario.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

using namespace sf;

static std::string dirOf(const std::string& p) { auto s = p.find_last_of('/'); return s == std::string::npos ? "." : p.substr(0, s); }
static bool exists(const std::string& p) { std::ifstream f(p); return bool(f); }

int main(int argc, char** argv) {
    std::string scen, data, script, replay; long long seed = -1; bool spectate = false, digest = false; int feed = -1;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--data" && i + 1 < argc) data = argv[++i];
        else if (a == "--script" && i + 1 < argc) script = argv[++i];
        else if (a == "--seed" && i + 1 < argc) seed = std::atoll(argv[++i]);
        else if (a == "--spectate") spectate = true;
        else if (a == "--replay" && i + 1 < argc) replay = argv[++i];
        else if (a == "--feed" && i + 1 < argc) feed = std::atoi(argv[++i]);
        else if (a == "--digest") digest = true;   // after a replay, print World::stateDigest (to compare runs)
        else if (a == "-h" || a == "--help") { std::cout << "usage: silentfleet [scenario.scn] [--data classes.cfg] [--script orders.txt] [--seed N] [--spectate] [--feed 0-3] | --replay file [--digest]\n"; return 0; }
        else scen = a;
    }
    std::vector<OrderRecord> replayOrders; uint64_t replaySeed = 0; double replayEnd = -1;
    if (!replay.empty()) {
        std::string e;
        if (!Battle::loadReplay(replay, scen, replaySeed, replayOrders, e, &replayEnd)) { std::cerr << e << "\n"; return 1; }
    }
    std::string root = dirOf(argv[0]);
    for (std::string cand : {std::string("data"), root + "/data", root + "/../data", root + "/../../data"}) {
        if (data.empty() && exists(cand + "/classes.cfg")) data = cand + "/classes.cfg";
        if (scen.empty() && exists(cand + "/scenarios/first_contact.scn")) scen = cand + "/scenarios/first_contact.scn";
    }
    if (data.empty() || scen.empty()) { std::cerr << "cannot find data/classes.cfg or a scenario; pass them explicitly\n"; return 1; }
    ClassDB db; std::string err;
    if (!db.load(data, err)) { std::cerr << err << "\n"; return 1; }
    for (auto& wmsg : db.warnings) std::cerr << "warning: " << wmsg << "\n";
    World w(db); ScenarioExtras ex;
    if (!loadScenario(scen, w, ex, err)) { std::cerr << err << "\n"; return 1; }
    if (seed >= 0) { w.seed = uint64_t(seed); w.start(); }
    if (!replay.empty()) { w.seed = replaySeed; w.start(); }
    Console con(w, ex.playerSide);
    con.rank = Rank(ex.rank);
    for (auto& [sd, lv] : ex.aiLevel) if (sd >= 0 && sd < int(con.battle.ais.size())) con.battle.ais[sd]->setLevel(lv);
    for (auto& [sd, c] : ex.commander) if (sd >= 0 && sd < int(con.battle.ais.size())) { con.battle.ais[sd]->cmdSkill = c.skill; con.battle.ais[sd]->temper = AIController::temperFromName(c.temper); w.sides[sd].cmdSkill = c.skill; }
    con.scenarioPath = scen;
    for (auto& [sd, lv] : ex.chatter) if (sd == ex.playerSide) { Chatter ch; if (chatterFromName(lv, ch)) con.reporter().chatter = ch; }
    for (auto& [sd, names] : ex.stopOn) { std::string e; if (!con.battle.setStopOnNames(sd, names, e)) std::cerr << "warning: " << e << "\n"; }
    // captain line banks sit beside classes.cfg; without the file crews keep their built-in words
    static LineBank lineBank;
    { std::string lp = dirOf(data) + "/lines.cfg", le; if (exists(lp)) { if (lineBank.load(lp, le)) con.reporter().lines = &lineBank; else std::cerr << "warning: " << le << "\n"; } }
    if (feed >= 0) con.verbosity = feed;
    if (spectate) { w.sides[ex.playerSide].ai = true; con.captains->flagship = -1; }
    if (!replay.empty()) {
        con.battle.startReplay(replayOrders);
        std::cout << con.briefing() << "Replaying " << replayOrders.size() << " recorded orders.\n";
        std::cout << con.runFor(replayEnd >= 0 ? replayEnd : w.timeLimit_s, 4);
        if (!w.result().over) std::cout << con.summary();
        if (digest) std::printf("digest %016llx\n", (unsigned long long)w.stateDigest());
        return 0;
    }
    for (auto& c : ex.startCommands) con.exec(c);
    std::cout << con.briefing();

    if (!script.empty()) {
        std::ifstream in(script);
        if (!in) { std::cerr << "cannot open " << script << "\n"; return 1; }
        std::string line;
        while (std::getline(in, line) && !con.quit && !w.result().over) {
            if (line.empty() || line[0] == '#') continue;
            std::cout << "> " << line << "\n";
            std::string out = con.exec(line);
            if (con.liveRequest) { con.liveRequest = false; out += con.runFor(600, 4); }
            std::cout << out;
        }
        if (!w.result().over && !con.quit) std::cout << con.summary();
        return 0;
    }

    std::mutex mx; std::atomic<bool> running{false}, done{false}; double rate = 30;
    std::thread sim([&] {
        auto last = std::chrono::steady_clock::now(); double acc = 0;
        while (!done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            auto now = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double>(now - last).count(); last = now;
            if (!running) { acc = 0; continue; }
            std::lock_guard<std::mutex> lk(mx);
            acc += dt * rate;
            while (acc >= 1 && running) {
                acc -= 1;
                std::string out = con.tick();
                if (!out.empty()) std::cout << out << std::flush;
                if (w.result().over) { running = false; std::cout << con.summary() << "> " << std::flush; }
                else if (con.lastTickHadStopEvent) { running = false; std::cout << "-- clock paused (" << (con.stopReason.empty() ? std::string("something needs your attention") : con.stopReason) << "). 'live' to resume.\n> " << std::flush; }
            }
        }
    });
    std::string line;
    std::cout << "> " << std::flush;
    while (std::getline(std::cin, line)) {
        std::lock_guard<std::mutex> lk(mx);
        if (line.empty() && running) { running = false; std::cout << "Paused.\n> " << std::flush; continue; }
        std::string out = con.exec(line);
        if (con.liveRequest) { con.liveRequest = false; rate = con.liveRate; running = !w.result().over; }
        if (con.pauseRequest) { con.pauseRequest = false; running = false; }
        std::cout << out;
        if (con.quit) break;
        if (!running) std::cout << "> ";
        std::cout << std::flush;
    }
    done = true; sim.join();
    return 0;
}
