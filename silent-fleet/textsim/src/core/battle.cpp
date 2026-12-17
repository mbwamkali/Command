#include "sf/battle.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>

namespace sf {

Battle::Battle(World& w, int ps) : world(w), playerSide(ps) {
    for (size_t i = 0; i < w.sides.size(); ++i) { ais.push_back(std::make_unique<AIController>(int(i))); ais.back()->setLevel(w.db().tuning.ai_level); }
}

std::vector<Event> Battle::tick() {
    if (replaying_) {
        while (next_ < script_.size() && script_[next_].t <= world.time()) world.apply(script_[next_++]);
    } else {
        for (size_t i = 0; i < ais.size(); ++i) {
            // enemy sides are AI; the player's side runs its crews (who leave recently ordered ships alone)
            if (int(i) != playerSide && !world.sides[i].ai) continue;
            ais[i]->update(world);
        }
    }
    world.step();
    return world.drainEvents();
}

void Battle::startReplay(std::vector<OrderRecord> orders) {
    script_ = std::move(orders); next_ = 0; replaying_ = true;
    for (auto& a : ais) a->enabled = false;
}

bool Battle::saveReplay(const std::string& path, const std::string& scen, std::string& err) const {
    std::ofstream out(path);
    if (!out) { err = "cannot write " + path; return false; }
    out << "silentfleet-replay 1\nscenario " << scen << "\nseed " << world.seed << "\nend " << world.time() << "\n";
    out << std::setprecision(17);
    for (auto& r : world.orderLog)
        out << "order " << r.t << ' ' << int(r.kind) << ' ' << r.unit << ' ' << r.target << ' ' << r.guard << ' ' << r.n << ' ' << r.m << ' '
            << r.tag << ' ' << r.p.x << ' ' << r.p.y << ' ' << r.v << ' ' << (r.str.empty() ? "-" : r.str) << "\n";
    return true;
}

bool Battle::loadReplay(const std::string& path, std::string& scen, uint64_t& seed, std::vector<OrderRecord>& orders, std::string& err, double* endT) {
    std::ifstream in(path);
    if (!in) { err = "cannot open " + path; return false; }
    std::string line;
    if (!std::getline(in, line) || line.rfind("silentfleet-replay", 0) != 0) { err = path + " is not a replay file"; return false; }
    while (std::getline(in, line)) {
        std::istringstream ss(line); std::string kw; ss >> kw;
        if (kw == "scenario") { std::getline(ss, scen); scen.erase(0, scen.find_first_not_of(' ')); }
        else if (kw == "seed") ss >> seed;
        else if (kw == "end") { double e; ss >> e; if (endT) *endT = e; }
        else if (kw == "order") {
            OrderRecord r; int k;
            ss >> r.t >> k >> r.unit >> r.target >> r.guard >> r.n >> r.m >> r.tag >> r.p.x >> r.p.y >> r.v >> r.str;
            if (!ss) { err = "bad order line in " + path; return false; }
            r.kind = OrderKind(k); if (r.str == "-") r.str.clear();
            orders.push_back(r);
        }
    }
    return true;
}

} // namespace sf
