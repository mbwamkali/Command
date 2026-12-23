// sf-service: the sim as its own program (fleet-scale step 5, 2026-12-22).
// It owns the one World, the one clock and every rule; clients (sf-client, scripts, later Unreal) connect over TCP and
// trade one JSON object per line. Each client joins one side and only ever receives that side's picture (fog of war
// is enforced here, not in the client).
//
//   sf-service [scenario.scn] [--data classes.cfg] [--port 7300] [--listen 127.0.0.1] [--seed N] [--rate 30]
//              [--frame-hz 2] [--replay-out file] [--exit-when-over] [--max-ticks N]
//
// Client -> service (one line each; unknown keys are ignored):
//   {"cmd":"hello","side":0,"name":"Ice","feed":1,"frames":2}  join a side (side -1 = no side: clock and status only)
//       add "view":"table","fold":5 for the planning-table picture ({"type":"table"}, remote.hpp) instead of side frames
//   {"cmd":"menu","ship":3,"scope":"ship|unit|group"}         the order menu for a selection -> {"type":"menu",...}
//   {"cmd":"order","verb":"attack","unit":"bb1","target":"K3"}  any menu order, same fields as orderFromJson
//   {"cmd":"exec","text":"status"}                             a typed console command (the scenario's player side)
//   {"cmd":"clock","rate":30} | {"cmd":"clock","pause":true} | {"cmd":"clock","run":600} | {"cmd":"clock","step":10}
//   {"cmd":"view"}   send a frame now          {"cmd":"stopon","names":"ship_lost strike_inbound"}
//   {"cmd":"save","path":"x.replay"}  {"cmd":"digest"} (state fingerprint, World::stateDigest)  {"cmd":"bye"}
// Service -> client:
//   {"type":"welcome","scenario","seed","side","player_side","sides":"West,East","t","briefing"}  {"type":"frame","view":{sideViewJson}}  {"type":"event","t":..,"prio":..,"kind":"..","text":".."}
//   {"type":"reply","ok":true|false,"text"|"reason":..}  {"type":"clock","t":..,"rate":..,"paused":..}
//   {"type":"stop","reason":".."}  {"type":"over","winner":..,"reason":".."}
// Orders arrive between ticks and go into the order log, so a battle played over the socket replays exactly.
#include "console.hpp"
#include "json.hpp"
#include "net.hpp"
#include "remote.hpp"
#include "table.hpp"
#include "sf/scenario.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>

using namespace sf;
using Clock = std::chrono::steady_clock;

static std::string dirOf(const std::string& p) { auto s = p.find_last_of('/'); return s == std::string::npos ? "." : p.substr(0, s); }
static bool exists(const std::string& p) { std::ifstream f(p); return bool(f); }
static std::string num(double d) { char b[32]; std::snprintf(b, sizeof b, "%.10g", d); return b; }
static std::string q(const std::string& s) { return json::quote(s); }

namespace {
struct Client {
    int side = -2;            // -2 = not joined yet, -1 = clock/status only
    std::string name;
    int feed = 1;             // like the console's feed level: events with prio >= 3 - feed
    double frameHz = 2;       // 0 = frames only when asked
    Clock::time_point lastFrame{};
    bool table = false;       // "view":"table": the planning-table picture (remote.hpp) instead of the side view
    double foldKm = 5;
    uint64_t logSeq = 0;      // table plot log lines already sent
};
}

int main(int argc, char** argv) {
    std::string scen, data, host = "127.0.0.1", replayOut; int port = 7300; long long seed = -1;
    double rate = 0, frameHz = 2; bool exitWhenOver = false; long long maxTicks = -1;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--data") data = next();
        else if (a == "--port") port = std::atoi(next().c_str());
        else if (a == "--listen") host = next();
        else if (a == "--seed") seed = std::atoll(next().c_str());
        else if (a == "--rate") { std::string r = next(); rate = r == "max" ? -1 : std::atof(r.c_str()); }
        else if (a == "--frame-hz") frameHz = std::atof(next().c_str());
        else if (a == "--replay-out") replayOut = next();
        else if (a == "--exit-when-over") exitWhenOver = true;
        else if (a == "--max-ticks") maxTicks = std::atoll(next().c_str());
        else if (a == "-h" || a == "--help") {
            std::cout << "usage: sf-service [scenario.scn] [--data classes.cfg] [--port 7300] [--listen 127.0.0.1] [--seed N]\n"
                         "                  [--rate R|max (sim seconds per real second; 0 = paused, the default)] [--frame-hz 2]\n"
                         "                  [--replay-out file] [--exit-when-over] [--max-ticks N]\n";
            return 0;
        } else scen = a;
    }
    std::string root = dirOf(argv[0]);
    for (std::string cand : {std::string("data"), root + "/data", root + "/../data", root + "/../../data"}) {
        if (data.empty() && exists(cand + "/classes.cfg")) data = cand + "/classes.cfg";
        if (scen.empty() && exists(cand + "/scenarios/first_contact.scn")) scen = cand + "/scenarios/first_contact.scn";
    }
    if (data.empty() || scen.empty()) { std::cerr << "cannot find data/classes.cfg or a scenario; pass them explicitly\n"; return 1; }

    // ---- the battle: set up exactly as the console does, so the same scenario and seed give the same battle
    ClassDB db; std::string err;
    if (!db.load(data, err)) { std::cerr << err << "\n"; return 1; }
    World w(db); ScenarioExtras ex;
    if (!loadScenario(scen, w, ex, err)) { std::cerr << err << "\n"; return 1; }
    if (seed >= 0) { w.seed = uint64_t(seed); w.start(); }
    Console con(w, ex.playerSide);
    con.rank = Rank(ex.rank);
    for (auto& [sd, lv] : ex.aiLevel) if (sd >= 0 && sd < int(con.battle.ais.size())) con.battle.ais[sd]->setLevel(lv);
    for (auto& [sd, c] : ex.commander) if (sd >= 0 && sd < int(con.battle.ais.size())) { con.battle.ais[sd]->cmdSkill = c.skill; con.battle.ais[sd]->temper = AIController::temperFromName(c.temper); w.sides[sd].cmdSkill = c.skill; }
    con.scenarioPath = scen;
    for (auto& [sd, lv] : ex.chatter) if (sd == ex.playerSide) { Chatter ch; if (chatterFromName(lv, ch)) con.reporter().chatter = ch; }
    for (auto& [sd, names] : ex.stopOn) { std::string e; if (!con.battle.setStopOnNames(sd, names, e)) std::cerr << "warning: " << e << "\n"; }
    static LineBank lineBank;
    { std::string lp = dirOf(data) + "/lines.cfg", le; if (exists(lp)) { if (lineBank.load(lp, le)) con.reporter().lines = &lineBank; else std::cerr << "warning: " << le << "\n"; } }
    for (auto& c : ex.startCommands) con.exec(c);
    // a feed voice for every other side (the player's side speaks through the console's own reporter)
    std::map<int, std::unique_ptr<Reporter>> voices;
    for (size_t s = 0; s < w.sides.size(); ++s) if (int(s) != ex.playerSide) {
        auto r = std::make_unique<Reporter>(w, int(s)); r->lines = con.reporter().lines;
        for (auto& o : w.ships) if (o.side == int(s) && o.alive()) { r->flagship = o.id; break; }
        voices[int(s)] = std::move(r);
    }
    // the planning-table picture and plot log for every side, kept up to date for table clients (the Unreal table)
    std::vector<std::unique_ptr<TableView>> tables;
    for (size_t s = 0; s < w.sides.size(); ++s) tables.push_back(std::make_unique<TableView>(w, int(s)));
    auto crewsOf = [&](int side) -> AIController* { return side >= 0 && side < int(con.battle.ais.size()) ? con.battle.ais[size_t(side)].get() : nullptr; };

    net::LineServer srv;
    if (!srv.listen(host, port, err)) { std::cerr << err << "\n"; return 1; }
    std::cout << "sf-service: " << scen << " (seed " << w.seed << "), listening on " << host << ":" << srv.port() << "\n" << std::flush;

    std::map<int, Client> cl;
    double runUntil = -1;           // pause when the clock reaches this time (-1 = no target)
    bool overSent = false;
    long long ticks = 0;
    auto clockMsg = [&] { return "{\"type\":\"clock\",\"t\":" + num(w.time()) + ",\"rate\":" + (rate < 0 ? std::string("\"max\"") : num(rate)) + ",\"paused\":" + (rate == 0 ? "true" : "false") + "}"; };
    auto toAll = [&](const std::string& m) { for (auto& [fd, c] : cl) if (c.side >= -1) srv.send(fd, m); };
    auto frameFor = [&](int fd, Client& c) {
        if (c.side < 0 || c.side >= int(w.sides.size())) return;
        if (c.table) {
            TableView& tv = *tables[size_t(c.side)];
            srv.send(fd, tableFrameJson(tv.frame(c.foldKm), tv.logSeq(), c.logSeq));
            c.logSeq = tv.logSeq(); c.lastFrame = Clock::now();
            return;
        }
        int flag = c.side == ex.playerSide ? con.captains->flagship : (voices.count(c.side) ? voices[c.side]->flagship : -1);
        srv.send(fd, "{\"type\":\"frame\",\"view\":" + sideViewJson(w, c.side, c.side == ex.playerSide ? con.rank : Rank::Admiral, flag) + "}");
        c.lastFrame = Clock::now();
    };
    auto pause = [&](const std::string& why) { rate = 0; runUntil = -1; if (!why.empty()) toAll("{\"type\":\"stop\",\"t\":" + num(w.time()) + ",\"reason\":" + q(why) + "}"); toAll(clockMsg()); };
    auto saveReplay = [&](const std::string& path, std::string& e) { return con.battle.saveReplay(path, scen, e); };

    auto onLine = [&](int fd, const std::string& line) {
        Client& c = cl[fd];
        std::map<std::string, json::Value> m; std::string perr;
        auto reply = [&](bool ok, const std::string& key, const std::string& text) { srv.send(fd, std::string("{\"type\":\"reply\",\"ok\":") + (ok ? "true" : "false") + ",\"" + key + "\":" + q(text) + "}"); };
        if (!json::parseFlat(line, m, perr)) { reply(false, "reason", "bad message: " + perr); return; }
        auto str = [&](const char* k) { auto it = m.find(k); return it == m.end() ? std::string() : it->second.kind == json::Value::Str ? it->second.str : it->second.kind == json::Value::Num ? num(it->second.num) : std::string(); };
        auto has = [&](const char* k) { return m.count(k) > 0; };
        auto dnum = [&](const char* k, double d) { auto it = m.find(k); if (it == m.end()) return d; if (it->second.kind == json::Value::Num) return it->second.num; if (it->second.kind == json::Value::Str) return it->second.str == "max" ? -1.0 : std::atof(it->second.str.c_str()); if (it->second.kind == json::Value::Bool) return it->second.b ? 1.0 : 0.0; return d; };
        std::string cmd = str("cmd");
        if (cmd == "hello") {
            int side = int(dnum("side", -1));
            if (side < -1 || side >= int(w.sides.size())) { reply(false, "reason", "no side " + std::to_string(side) + " in this battle"); return; }
            c.side = side; c.name = str("name"); c.feed = int(dnum("feed", 1)); c.frameHz = dnum("frames", frameHz);
            c.table = str("view") == "table"; c.foldKm = dnum("fold", 5); c.logSeq = 0;
            std::string sides;   // a comma list, so the welcome stays a flat object any client can parse
            for (size_t s = 0; s < w.sides.size(); ++s) sides += (s ? "," : "") + w.sides[s].name;
            srv.send(fd, "{\"type\":\"welcome\",\"scenario\":" + q(scen) + ",\"seed\":" + std::to_string(w.seed) + ",\"side\":" + std::to_string(side)
                + ",\"player_side\":" + std::to_string(ex.playerSide) + ",\"sides\":" + q(sides) + ",\"t\":" + num(w.time())
                + ",\"briefing\":" + q(side == ex.playerSide ? con.briefing() : "") + "}");
            srv.send(fd, clockMsg());
            frameFor(fd, c);
            std::cout << "client " << fd << " (" << (c.name.empty() ? "?" : c.name) << ") joined side " << side << "\n" << std::flush;
            return;
        }
        if (c.side < -1) { reply(false, "reason", "say hello first: {\"cmd\":\"hello\",\"side\":0}"); return; }
        if (cmd == "bye") { srv.close(fd); return; }
        if (cmd == "view") { if (c.side < 0) srv.send(fd, clockMsg()); else frameFor(fd, c); return; }
        if (cmd == "clock") {
            if (w.result().over) { reply(false, "reason", "The battle is over."); return; }
            if (has("pause") && dnum("pause", 1) != 0) pause("");
            else if (has("run") || has("step")) { runUntil = w.time() + std::max(1.0, dnum(has("run") ? "run" : "step", 1)); if (rate == 0) rate = -1; toAll(clockMsg()); }
            else if (has("rate")) { rate = dnum("rate", 0); runUntil = -1; toAll(clockMsg()); }
            else srv.send(fd, clockMsg());
            return;
        }
        if (c.side < 0) { reply(false, "reason", "join a side to give orders"); return; }
        if (cmd == "order") {
            if (w.result().over) { reply(false, "reason", "The battle is over."); return; }
            Rank rk = c.side == ex.playerSide ? con.rank : Rank::Admiral;
            std::string r = orderFromJson(w, c.side, line, rk, crewsOf(c.side));
            srv.send(fd, "{\"type\":\"reply\"," + r.substr(1));
            return;
        }
        if (cmd == "exec") {
            if (c.side != ex.playerSide) { reply(false, "reason", "typed commands are for the player's side; send JSON orders for this side"); return; }
            std::string text = str("text");
            std::istringstream ss(text); std::string w0, w1; ss >> w0 >> w1;
            // the clock belongs to the service: clock commands become service clock changes, so every client sees the same battle
            if (w0 == "run" || w0 == "until" || w0 == "step") {
                double v = w1.empty() ? (w0 == "step" ? 10 : w0 == "run" ? 5 : 120) : std::atof(w1.c_str());
                runUntil = w.time() + (w0 == "step" ? v : v * 60); if (rate == 0) rate = -1; toAll(clockMsg());
                reply(true, "text", "Clock running to " + con.reporter().clock(runUntil) + ".\n"); return;
            }
            if (w0 == "live") { rate = w1.empty() ? 30 : std::max(0.1, std::atof(w1.c_str())); runUntil = -1; toAll(clockMsg()); reply(true, "text", "Clock running at " + num(rate) + "x.\n"); return; }
            if (w0 == "p" || w0 == "pause") { pause(""); reply(true, "text", "Paused.\n"); return; }
            if (w0 == "quit" || w0 == "exit") { srv.close(fd); return; }
            // as the Unreal table does with its own sim: each answer line goes into the plot log under the speaker's hull number
            std::string out = con.exec(text);
            TableView& tv = *tables[size_t(c.side)];
            std::istringstream in(out); std::string l; std::vector<std::string> lines;
            while (std::getline(in, l)) if (!l.empty() && l[0] != '>') lines.push_back(tv.speaker(l));
            for (size_t k = lines.size(); k-- > 0;) tv.addNote(w.time(), 2, lines[k]);
            std::string shown; for (auto& x : lines) shown += x + "\n";
            reply(true, "text", c.table ? (shown.empty() ? out : shown) : out);
            return;
        }
        if (cmd == "stopon") {
            std::istringstream ss(str("names")); std::vector<std::string> names; std::string n;
            while (ss >> n) if (n != "none") names.push_back(n);
            std::string e; if (!con.battle.setStopOnNames(c.side, names, e)) { reply(false, "reason", e); return; }
            reply(true, "text", names.empty() ? "No stop events." : "Clock stops on: " + str("names")); return;
        }
        if (cmd == "menu") {   // the order menu for one of this side's ships, its task unit ("unit") or task group ("group")
            Rank rk = c.side == ex.playerSide ? con.rank : Rank::Admiral;
            std::string scope = str("scope"); if (scope.empty()) scope = "ship";
            srv.send(fd, tableMenuJson(w, c.side, rk, *tables[size_t(c.side)], int(dnum("ship", -1)), scope));
            return;
        }
        if (cmd == "digest") { char b[32]; std::snprintf(b, sizeof b, "%016llx", (unsigned long long)w.stateDigest()); reply(true, "text", b); return; }   // a state fingerprint (tests, desync checks)
        if (cmd == "save") {
            std::string path = str("path"), e; if (path.empty()) path = "service.replay";
            if (!saveReplay(path, e)) reply(false, "reason", e); else reply(true, "text", "Replay saved to " + path);
            return;
        }
        reply(false, "reason", "unknown cmd '" + cmd + "'");
    };

    // ---- the loop: network, then as many ticks as the clock allows, then frames
    auto last = Clock::now(); double acc = 0;
    for (;;) {
        bool running = rate != 0 && !w.result().over;
        srv.poll(running && rate < 0 ? 0 : (running ? 10 : 100),
                 [&](int fd) { cl[fd] = Client{}; },
                 onLine,
                 [&](int fd) { std::cout << "client " << fd << " left\n" << std::flush; cl.erase(fd); });
        auto now = Clock::now(); double dt = std::chrono::duration<double>(now - last).count(); last = now;
        running = rate != 0 && !w.result().over;
        if (!running) acc = 0;
        else {
            acc += rate < 0 ? 1e9 : dt * rate;
            auto budget = now + std::chrono::milliseconds(50);   // stay responsive: at most 50 ms of ticks per pass
            while (acc >= 1 && rate != 0 && !w.result().over && Clock::now() < budget) {
                acc -= 1;
                con.tick(); ++ticks;
                for (auto& tv : tables) tv->addEvents(con.lastEvents);
                for (auto& e : con.lastEvents) for (auto& [fd, c] : cl) {
                    if (c.side < 0 || (e.side != -1 && e.side != c.side) || e.prio < 3 - c.feed) continue;
                    std::string text = c.side == ex.playerSide ? con.formatEvent(e) : voices[c.side]->format(e);
                    if (text.empty()) continue;
                    srv.send(fd, "{\"type\":\"event\",\"t\":" + num(e.t) + ",\"prio\":" + std::to_string(e.prio) + ",\"kind\":" + q(evName(e.kind)) + ",\"text\":" + q(text) + "}");
                }
                if (con.battle.stopped()) { pause(con.stopReason.empty() ? con.battle.stopName() : con.stopReason); break; }   // a side's stop list (scenario or 'stopon')
                if (runUntil >= 0 && w.time() >= runUntil - 1e-9) { pause(""); break; }
                if (maxTicks >= 0 && ticks >= maxTicks) { pause(""); break; }
            }
            if (rate < 0) acc = 0;
        }
        for (auto& [fd, c] : cl) if (c.side >= 0 && c.frameHz > 0 && std::chrono::duration<double>(Clock::now() - c.lastFrame).count() >= 1.0 / c.frameHz && running) frameFor(fd, c);
        if (w.result().over && !overSent) {
            overSent = true; auto r = w.result();
            for (auto& [fd, c] : cl) if (c.side >= 0) frameFor(fd, c);
            toAll("{\"type\":\"over\",\"t\":" + num(w.time()) + ",\"winner\":" + std::to_string(r.winner) + ",\"reason\":" + q(r.reason) + ",\"summary\":" + q(con.summary()) + "}");
            std::cout << "battle over at " << con.reporter().clock(w.time()) << ": " << r.reason << "\n" << std::flush;
            if (!replayOut.empty()) { std::string e; if (!saveReplay(replayOut, e)) std::cerr << e << "\n"; }
            if (exitWhenOver) { srv.poll(50, [](int) {}, [](int, const std::string&) {}, [](int) {}); return 0; }
        }
        if (maxTicks >= 0 && ticks >= maxTicks && !replayOut.empty() && exitWhenOver) {
            std::string e; if (!saveReplay(replayOut, e)) std::cerr << e << "\n";
            for (auto& [fd, c] : cl) if (c.side >= 0) frameFor(fd, c);
            srv.poll(50, [](int) {}, [](int, const std::string&) {}, [](int) {});
            return 0;
        }
    }
}
