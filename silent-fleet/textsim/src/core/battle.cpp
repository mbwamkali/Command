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
        while (next_ < script_.size() && script_[next_].t <= world.time()) {
            const OrderRecord& r = script_[next_++];
            size_t mark = world.orderLog.size();
            world.apply(r);
            if (!r.intent.empty() && world.orderLog.size() > mark) world.noteIntent(r.intent, mark);
        }
    } else {
        for (size_t i = 0; i < ais.size(); ++i) {
            // enemy sides are AI; the player's side runs its crews (who leave recently ordered ships alone)
            if (int(i) != playerSide && !world.sides[i].ai) continue;
            ais[i]->update(world);
        }
    }
    world.step();
    auto events = world.drainEvents();
    checkStops(events);
    return events;
}

void Battle::setStopOn(int side, std::set<Ev> kinds) {
    if (side < 0) return;
    if (int(stopOn_.size()) <= side) { stopOn_.resize(side + 1); stopRaid_.resize(side + 1, 0); }
    stopOn_[side] = std::move(kinds);
}

bool Battle::setStopOnNames(int side, const std::vector<std::string>& names, std::string& err) {
    std::set<Ev> kinds; bool raid = false;
    for (auto& n : names) {
        Ev k;
        if (n == "strike_inbound" || n == "strike-inbound") raid = true;
        else if (evFromName(n, k)) kinds.insert(k);
        else { err = "unknown event '" + n + "'"; return false; }
    }
    setStopOn(side, kinds);
    if (side >= 0) stopRaid_[side] = raid;
    return true;
}

const std::set<Ev>& Battle::stopOn(int side) const {
    static const std::set<Ev> none;
    return side >= 0 && side < int(stopOn_.size()) ? stopOn_[side] : none;
}

void Battle::checkStops(const std::vector<Event>& events) {
    stopped_ = false; stopSide_ = -1; stopWasRaid_ = false;
    for (auto& e : events) {
        for (size_t s = 0; s < stopOn_.size(); ++s) {
            if (e.side != -1 && e.side != int(s)) continue;
            bool raid = stopRaid_[s] && e.kind == Ev::NewContact && e.text == "air";
            if (raid || stopOn_[s].count(e.kind)) { stopped_ = true; stopEv_ = e; stopSide_ = int(s); stopWasRaid_ = raid; return; }
        }
    }
}

std::string Battle::stopName() const { return !stopped_ ? std::string() : stopWasRaid_ ? std::string("strike_inbound") : std::string(evName(stopEv_.kind)); }

void Battle::startReplay(std::vector<OrderRecord> orders) {
    script_ = std::move(orders); next_ = 0; replaying_ = true;
    for (auto& a : ais) a->enabled = false;
}

bool Battle::saveReplay(const std::string& path, const std::string& scen, std::string& err) const {
    std::ofstream out(path);
    if (!out) { err = "cannot write " + path; return false; }
    out << "silentfleet-replay 1\nscenario " << scen << "\nseed " << world.seed << "\nend " << world.time() << "\n";
    for (size_t i = 0; i < world.sides.size(); ++i) {   // who commanded each side (older readers skip these lines)
        const SideState& sd = world.sides[i];
        out << "commander " << i << ' ' << world.db().tuning.gradeName(sd.cmdSkill) << ' ' << (sd.cmdTemper.empty() ? "balanced" : sd.cmdTemper)
            << ' ' << (sd.cmdName.empty() ? "-" : sd.cmdName) << "\n";
    }
    out << std::setprecision(17);
    for (auto& r : world.orderLog)
        out << "order " << r.t << ' ' << int(r.kind) << ' ' << r.unit << ' ' << r.target << ' ' << r.guard << ' ' << r.n << ' ' << r.m << ' '
            << r.tag << ' ' << r.p.x << ' ' << r.p.y << ' ' << r.v << ' ' << (r.str.empty() ? "-" : r.str) << "\n";
    for (size_t i = 0; i < world.orderLog.size(); ++i)
        if (!world.orderLog[i].intent.empty()) out << "intent " << i << ' ' << world.orderLog[i].intent << "\n";
    return true;
}

bool Battle::loadReplay(const std::string& path, std::string& scen, uint64_t& seed, std::vector<OrderRecord>& orders, std::string& err, double* endT, ReplayInfo* info) {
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
        } else if (kw == "intent") {
            size_t idx; std::string text;
            if (!(ss >> idx)) { err = "bad intent line in " + path; return false; }
            std::getline(ss, text); text.erase(0, text.find_first_not_of(' '));
            if (idx < orders.size()) orders[idx].intent = text;   // intents follow their orders
        } else if (kw == "commander" && info) {
            ReplayCommander c; ss >> c.side >> c.grade >> c.temper; std::getline(ss, c.name); c.name.erase(0, c.name.find_first_not_of(' '));
            if (c.name == "-") c.name.clear();
            if (ss || !c.grade.empty()) info->commanders.push_back(c);
        }
    }
    return true;
}

} // namespace sf
