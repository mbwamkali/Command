// sf-client: a thin text client for sf-service. It holds no battle state: it sends what you type and prints what the
// service says. Typed lines go to the service's console for your side; a line starting with { is sent as raw JSON.
//
//   sf-client [--host 127.0.0.1] [--port 7300] [--side N] [--name Ice] [--feed 0-3] [--script file] [--frames]
//
// Clock: 'live 30', 'p', 'run 10' (minutes), 'step 10' (seconds) work as in the console, but the service owns the clock,
// so every client connected to the battle sees the same time.
#include "json.hpp"
#include "net.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <poll.h>
#include <string>
#include <unistd.h>

using namespace sf;

static std::string field(const std::string& line, const char* key) {
    std::map<std::string, json::Value> m; std::string err;
    if (!json::parseFlat(line, m, err)) return "";
    auto it = m.find(key); if (it == m.end()) return "";
    if (it->second.kind == json::Value::Str) return it->second.str;
    if (it->second.kind == json::Value::Num) { char b[32]; std::snprintf(b, sizeof b, "%g", it->second.num); return b; }
    if (it->second.kind == json::Value::Bool) return it->second.b ? "true" : "false";
    return "";
}
static std::string typeOf(const std::string& line) {   // works on nested messages too (frames): "type" comes first
    auto p = line.find("\"type\":\""); if (p == std::string::npos) return "";
    p += 8; auto e = line.find('"', p); return line.substr(p, e - p);
}

int main(int argc, char** argv) {
    std::string host = "127.0.0.1", name = "admiral", script; int port = 7300, side = -999, feed = 1; bool frames = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--host") host = next(); else if (a == "--port") port = std::atoi(next().c_str());
        else if (a == "--side") side = std::atoi(next().c_str()); else if (a == "--name") name = next();
        else if (a == "--feed") feed = std::atoi(next().c_str()); else if (a == "--script") script = next();
        else if (a == "--frames") frames = true;
        else { std::cout << "usage: sf-client [--host 127.0.0.1] [--port 7300] [--side N] [--name X] [--feed 0-3] [--script file] [--frames]\n"; return a == "-h" || a == "--help" ? 0 : 1; }
    }
    net::LineClient c; std::string err;
    if (!c.connect(host, port, err)) { std::cerr << err << "\n"; return 1; }
    // the player's side unless told otherwise: ask once, then join
    std::string hello = "{\"cmd\":\"hello\",\"name\":" + json::quote(name) + ",\"feed\":" + std::to_string(feed) + ",\"frames\":" + (frames ? "1" : "0");
    if (side != -999) hello += ",\"side\":" + std::to_string(side);
    else hello += ",\"side\":-1";
    c.send(hello + "}");
    std::string line;
    if (side == -999) {   // learn the player's side from the welcome, then join it
        while (c.readLine(line, 5000)) if (typeOf(line) == "welcome") break;
        side = std::atoi(field(line, "player_side").c_str());
        c.send("{\"cmd\":\"hello\",\"name\":" + json::quote(name) + ",\"feed\":" + std::to_string(feed) + ",\"frames\":" + (frames ? "1" : "0") + ",\"side\":" + std::to_string(side) + "}");
    }
    std::ifstream sin; if (!script.empty()) { sin.open(script); if (!sin) { std::cerr << "cannot open " << script << "\n"; return 1; } }
    bool stdinOpen = script.empty(), waitingReply = false, over = false;
    auto sendTyped = [&](std::string l) {
        if (l.empty() || l[0] == '#') return;
        if (l[0] == '{') c.send(l); else c.send("{\"cmd\":\"exec\",\"text\":" + json::quote(l) + "}");
        waitingReply = true;
    };
    auto handle = [&](const std::string& l) {
        std::string t = typeOf(l);
        if (t == "event") std::cout << field(l, "text") << "\n";
        else if (t == "reply") { std::string x = field(l, "ok") == "true" ? field(l, "text") : field(l, "reason"); if (x.empty()) x = field(l, "ok") == "true" ? "Aye." : l; std::cout << x << (x.back() == '\n' ? "" : "\n"); waitingReply = false; }
        else if (t == "welcome") { std::string b = field(l, "briefing"); if (!b.empty()) std::cout << b; else if (field(l, "side") != "-1") std::cout << "Joined side " << field(l, "side") << " (" << field(l, "sides") << ").\n"; }
        else if (t == "stop") std::cout << "-- clock paused (" << field(l, "reason") << ").\n";
        else if (t == "over") { std::cout << field(l, "summary"); over = true; }
        else if (t == "frame") { if (frames) std::cout << l << "\n"; }
        else if (t != "clock") std::cout << l << "\n";
        std::cout << std::flush;
    };
    if (!script.empty()) {   // scripted: each line waits for the service's answer before the next is sent
        std::string l;
        while (std::getline(sin, l) && !c.closed()) {
            if (l.empty() || l[0] == '#') continue;
            while (c.readLine(line, 0)) handle(line);
            std::cout << "> " << l << "\n";
            if (l.rfind("wait ", 0) == 0) {   // wait N: let the service's clock run, printing the feed, for N real seconds
                auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(long(std::atof(l.c_str() + 5) * 1000));
                while (std::chrono::steady_clock::now() < until && !over && !c.closed()) if (c.readLine(line, 100)) handle(line);
                continue;
            }
            sendTyped(l);
            while (waitingReply && !c.closed()) { if (!c.readLine(line, 30000)) break; handle(line); }
        }
        c.send("{\"cmd\":\"bye\"}");
        while (c.readLine(line, 2000)) handle(line);
        return 0;
    }
    for (;;) {
        while (c.readLine(line, 0)) handle(line);
        if (c.closed()) { std::cout << "Service closed the connection.\n"; return 0; }
        pollfd p[2] = {{c.fd(), POLLIN, 0}, {0, short(stdinOpen ? POLLIN : 0), 0}};
        ::poll(p, 2, 200);
        if (stdinOpen && (p[1].revents & (POLLIN | POLLHUP))) {
            std::string l;
            if (!std::getline(std::cin, l)) { stdinOpen = false; c.send("{\"cmd\":\"bye\"}"); continue; }
            if (l == "quit" || l == "exit") { c.send("{\"cmd\":\"bye\"}"); return 0; }
            sendTyped(l);
        }
    }
}
