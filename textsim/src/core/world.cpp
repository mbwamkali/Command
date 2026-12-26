// World setup, lookups and the order API.
#include "sf/world.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace sf {

const char* compName(Comp c) {
    if (int(c) >= int(Comp::Count)) return "coast battery";
    switch (c) {
    case Comp::Engines: return "engines"; case Comp::Sensors: return "sensors"; case Comp::Guns: return "main guns";
    case Comp::ShieldGen: return "shield generator"; case Comp::Bays: return "launch bays"; case Comp::Stores: return "supply silos"; case Comp::Yard: return "repair yard"; default: return "?";
    }
}
const char* speedName(SpeedSet s) {
    switch (s) { case SpeedSet::Stop: return "all stop"; case SpeedSet::Quiet: return "quiet"; case SpeedSet::Cruise: return "cruise"; case SpeedSet::Flank: return "flank"; }
    return "?";
}
const char* missionName(Mission m) {
    switch (m) { case Mission::CAP: return "CAP"; case Mission::Strike: return "strike"; case Mission::Escort: return "escort"; case Mission::Scout: return "scout"; case Mission::Return: return "returning"; }
    return "?";
}

double Ship::maxSpeed() const {
    double v = 0;
    switch (speedSet) {
    case SpeedSet::Stop: v = 0; break; case SpeedSet::Quiet: v = cls->quiet_kmh; break;
    case SpeedSet::Cruise: v = cls->cruise_kmh; break; case SpeedSet::Flank: v = cls->flank_kmh; break;
    }
    if (comp[size_t(Comp::Engines)] == CompState::Damaged) v = std::min(v, cls->flank_kmh * 0.5);
    if (comp[size_t(Comp::Engines)] == CompState::Destroyed) v = std::min(v, cls->flank_kmh * 0.1);
    if (jumping) v = 0;
    return v;
}

int World::addShip(int side, const std::string& cls, const std::string& callsign, const std::string& name,
                   Vec2 pos, double heading, double skill, std::string& err) {
    const ShipClass* c = db_.ship(cls);
    if (!c) { err = "unknown ship class '" + cls + "'"; return -1; }
    if (side < 0 || side >= int(sides.size())) { err = "bad side"; return -1; }
    if (shipByCallsign(callsign)) { err = "duplicate callsign " + callsign; return -1; }
    Ship s; s.id = nextId_++; s.side = side; s.cls = c; s.callsign = callsign; s.name = name;
    s.pos = pos; s.prevPos = pos; s.heading = heading; s.prevHeading = heading; s.wantHeading = heading; s.skill = skill;
    s.shield = c->shield; s.hull = c->hull; s.shellLeft = c->shell_t * db_.tuning.t_raw; s.shellSpare = db_.tuning.shell_refit > 0 ? c->shell_spare_t * db_.tuning.t_raw : 0; s.secLeft = c->sec.salvos; s.salvosLeft = c->gun.salvos; s.torpsLeft = c->torp_count; s.samsLeft = c->sam_count; s.armsLeft = c->arm_count; s.marinesLeft = c->marines;
    for (auto& h : s.heldBy) h = side;
    if (c->station && c->garrison > 0) for (Comp p : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) s.garrison[size_t(p)] = c->garrison / 5.0;
    if (db_.tuning.coast_guns > 0 && c->station && c->coast.present()) for (double f : c->coast_facings) { CoastBattery b; b.facing = f; b.rounds = c->coast.salvos; s.coast.push_back(b); }
    s.battery_s = c->cloak_battery_min * 60; s.airTorps = c->air_torps; s.supplyLeft = c->supply;
    for (auto& h : c->hangar) s.hangar[h.first] += h.second;
    s.speedSet = SpeedSet::Stop;
    ships.push_back(s);
    return s.id;
}

void World::start() {
    rng_ = Rng(seed);
    terrRng_ = Rng(seed * 31 + 7);
    groups.clear(); for (auto& g : nextGroupName_) g = 0;
    { int mx = 0; for (auto& s : ships) mx = std::max(mx, s.id); nextId_ = mx + 1; } // same ids however often start() runs
    for (auto& s : ships) s.unit = -1;
    for (size_t i = 0; i < sides.size(); ++i) organize(int(i));
    for (size_t i = 0; i < sides.size(); ++i) sides[i].startPoints = sidePoints(int(i), true);
    for (auto& r : reinforcements) {
        const ShipClass* c = db_.ship(r.cls);
        if (c && r.convoyTo < 0) sides[r.side].startPoints += c->cost;   // convoys come and go; they aren't part of the fighting force
    }
}

Squadron* World::squad(int id) { int i = squadIdx_.find(squads, id); return i < 0 ? nullptr : &squads[size_t(i)]; }
const Squadron* World::squad(int id) const { int i = squadIdx_.find(squads, id); return i < 0 ? nullptr : &squads[size_t(i)]; }
const std::vector<std::pair<int, Contact*>>& World::contactList(int side) {
    if (flat_.size() < sides.size()) flat_.resize(sides.size());
    auto& m = sides[size_t(side)].contacts; auto& f = flat_[size_t(side)];
    if (f.of != &m || f.n != m.size() || f.ver != contactsVer_) {
        f.v.clear(); f.v.reserve(m.size());
        for (auto& [id, c] : m) f.v.emplace_back(id, &c);
        f.of = &m; f.n = m.size(); f.ver = contactsVer_;
    }
    return f.v;
}
const std::vector<std::pair<int, Contact*>>& World::shipContactList(int side) {
    if (flatShips_.size() < sides.size()) flatShips_.resize(sides.size());
    auto& m = sides[size_t(side)].contacts; auto& f = flatShips_[size_t(side)];
    if (f.of != &m || f.n != m.size() || f.ver != contactsVer_) {
        f.v.clear();
        for (auto& [id, c] : m) if (c.kind == ObjKind::Ship) f.v.emplace_back(id, &c);
        f.of = &m; f.n = m.size(); f.ver = contactsVer_;
    }
    return f.v;
}
const std::vector<std::pair<int, Contact*>>& World::torpContactList(int side) {
    if (flatTorps_.size() < sides.size()) flatTorps_.resize(sides.size());
    auto& m = sides[size_t(side)].contacts; auto& f = flatTorps_[size_t(side)];
    if (f.of != &m || f.n != m.size() || f.ver != contactsVer_) {
        f.v.clear();
        for (auto& [id, c] : m) if (c.kind == ObjKind::Torp) f.v.emplace_back(id, &c);
        f.of = &m; f.n = m.size(); f.ver = contactsVer_;
    }
    return f.v;
}
std::vector<int> World::liveSquads() const {
    if (squads.size() < liveSqSeen_) { liveSq_.clear(); liveSqSeen_ = 0; }
    size_t k = 0;   // drop the ones that landed or were lost (a squadron never becomes active again)
    for (int i : liveSq_) if (squads[size_t(i)].alive()) liveSq_[k++] = i;
    liveSq_.resize(k);
    for (; liveSqSeen_ < squads.size(); ++liveSqSeen_) if (squads[liveSqSeen_].alive()) liveSq_.push_back(int(liveSqSeen_));
    return liveSq_;
}
Ship* World::shipByCallsign(const std::string& cs) { for (auto& s : ships) if (s.callsign == cs) return &s; return nullptr; }
Squadron* World::squadByCallsign(const std::string& cs) { for (auto& q : squads) if (q.callsign == cs) return &q; return nullptr; }

bool World::objPos(int id, Vec2& p) const {
    if (auto s = ship(id)) { p = s->pos; return true; }
    if (auto q = squad(id)) { p = q->pos; return true; }
    for (auto& t : torps) if (t.id == id) { p = t.pos; return true; }
    return false;
}
bool World::objAlive(int id) const {
    if (auto s = ship(id)) return s->alive();
    if (auto q = squad(id)) return q->alive();
    for (auto& t : torps) if (t.id == id) return t.alive;
    return false;
}
Vec2 World::objVel(int id) const { // km/s
    if (auto s = ship(id)) return headingVec(s->heading) * kmhToKms(s->speed);
    if (auto q = squad(id)) return headingVec(q->heading) * kmhToKms(q->cls->speed_kmh);
    for (auto& t : torps) if (t.id == id) return headingVec(t.heading) * kmhToKms(t.cls->speedAt(t.cls->range_km - t.rangeLeft, t.homing));
    return {};
}
const Contact* World::contact(int side, int obj) const {
    auto& m = sides[side].contacts; auto it = m.find(obj); return it == m.end() ? nullptr : &it->second;
}
int World::contactByDesig(int side, const std::string& d) const {
    for (auto& [id, c] : sides[side].contacts) {
        std::string a = c.desig, b = d;
        std::transform(a.begin(), a.end(), a.begin(), ::tolower); std::transform(b.begin(), b.end(), b.begin(), ::tolower);
        if (a == b) return id;
    }
    return -1;
}
int World::shipCost(const Ship& s) const {
    // better crews cost more: grade_cost_pct per grade above Regular
    int steps = std::max(0, db_.tuning.gradeStep(s.skill));
    return int(std::lround(s.cls->cost * (1 + db_.tuning.grade_cost_pct / 100.0 * steps)));
}
int World::sidePoints(int side, bool aliveOnly) const {
    int p = 0;
    for (auto& s : ships) if (s.side == side && (!aliveOnly || s.alive())) p += shipCost(s);
    return p;
}
bool World::knows(int side, int obj) const {
    auto c = contact(side, obj);
    return c && !c->gone && c->best >= ContactLevel::Blip;
}

std::string World::checkOwn(int id, Ship*& s) {
    s = ship(id);
    if (!s) return "no such ship";
    if (!s->alive()) return s->callsign + " is no longer in the battle";
    return "";
}

std::string World::impl_orderMove(int id, Vec2 dest) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    s->order = {}; s->order.kind = ShipOrder::Move; s->order.dest = dest;
    if (s->speedSet == SpeedSet::Stop) s->speedSet = SpeedSet::Cruise;
    return "";
}
std::string World::impl_orderHeading(int id, double deg) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    s->order = {}; s->wantHeading = normDeg(deg); s->steering = true;
    if (s->speedSet == SpeedSet::Stop) s->speedSet = SpeedSet::Cruise;
    return "";
}
std::string World::impl_orderSpeed(int id, SpeedSet sp) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    s->speedSet = sp; return "";
}
std::string World::impl_orderStop(int id) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    s->order = {}; s->speedSet = SpeedSet::Stop; s->evade = false; return "";
}
std::string World::impl_orderFollow(int id, int leader, double d) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    Ship* l = ship(leader);
    if (!l || !l->alive() || l->side != s->side) return "leader must be a friendly ship";
    if (l->id == s->id) return "a ship cannot follow itself";
    s->order = {}; s->order.kind = ShipOrder::Follow; s->order.target = leader; s->order.param = d > 0 ? d : 3;
    if (s->speedSet == SpeedSet::Stop) s->speedSet = SpeedSet::Cruise;
    return "";
}
std::string World::impl_orderAttack(int id, int enemy) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (!knows(s->side, enemy)) return "no such contact";
    s->order = {}; s->order.kind = ShipOrder::Attack; s->order.target = enemy;
    if (s->fire == FireMode::Hold) s->fire = FireMode::Free;
    if (s->speedSet == SpeedSet::Stop || s->speedSet == SpeedSet::Quiet) s->speedSet = s->cls->can_cloak ? SpeedSet::Quiet : SpeedSet::Cruise;
    return "";
}
std::string World::impl_orderRetreat(int id) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    s->order = {}; s->order.kind = ShipOrder::Retreat; s->speedSet = SpeedSet::Flank; return "";
}
std::string World::impl_orderFire(int id, FireMode m) { Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e; s->fire = m; return ""; }
std::string World::impl_orderAmmo(int id, AmmoPick a) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (!s->cls->gun.present()) return s->callsign + " has no main guns";
    s->ammo = a; return "";
}
std::string World::impl_orderEvade(int id, bool on) { Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e; s->evade = on; s->evadeTimer = 0; return ""; }
std::string World::impl_orderPing(int id) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (s->cls->ping_km <= 0) return s->callsign + " has no active sonar-style ping";
    if (t_ < s->pingReadyT) return "ping still recharging";
    if (s->cloaked) { s->cloaked = false; ev(s->side, 1, Ev::CloakOff, s->id); }
    s->pingReadyT = t_ + 60; s->pingLoudUntil = t_ + 60;
    auto& sd = sides[s->side]; sd.pingRevealUntil = t_ + 30; sd.pingPos = s->pos; sd.pingRadius = s->cls->ping_km;
    ev(s->side, 1, Ev::PingSent, s->id);
    for (size_t i = 0; i < sides.size(); ++i) if (int(i) != s->side) {
        bool heard = false;
        for (auto& o : ships) if (o.side == int(i) && o.alive() && dist(o.pos, s->pos) < s->cls->ping_km * 4) heard = true;
        if (heard) { Event x; x.side = int(i); x.prio = 2; x.kind = Ev::EnemyPing; x.subject = s->id; x.pos = s->pos; emit(x); }
    }
    return "";
}
std::string World::impl_orderCloak(int id, bool on) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (!s->cls->can_cloak) return s->callsign + " cannot cloak";
    if (on && s->battery_s < 30) return "cloak battery too low";
    if (s->cloaked == on) return "";
    s->cloaked = on; ev(s->side, 1, on ? Ev::CloakOn : Ev::CloakOff, s->id);
    if (on && s->speedSet == SpeedSet::Flank) s->speedSet = SpeedSet::Quiet;
    return "";
}
std::string World::impl_orderTorps(int id, int enemy, int n) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (s->cls->torp_count <= 0) return s->callsign + " carries no torpedoes";
    if (s->torpsLeft <= 0) return s->callsign + " is out of torpedoes";
    if (t_ < s->torpReadyT) return "tubes still reloading";
    if (!knows(s->side, enemy)) return "no such contact";
    auto c = contact(s->side, enemy);
    const TorpClass* tc = db_.torp(s->cls->torp_type);
    if (!tc) return "bad torpedo type";
    if (dist(c->estPos, s->pos) > tc->range_km * 0.95) return "target beyond torpedo range";
    launchTorps(*s, enemy, n);
    return "";
}
std::string World::impl_orderLaunch(int id, const std::string& craft, int count, Mission m, int target, Vec2 point, int guard, int groupTag) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (s->cls->bays <= 0) return s->callsign + " has no launch bays";
    if (s->comp[size_t(Comp::Bays)] == CompState::Destroyed) return "launch bays are wrecked";
    if (s->jumping) return "cannot launch while charging the jump";
    auto it = s->hangar.find(craft);
    int queued = 0; for (auto& r : s->launchQ) if (r.craft == craft) queued += r.count;
    int avail = it == s->hangar.end() ? 0 : it->second - queued;
    if (avail <= 0) return "no " + craft + " left aboard";
    if (count <= 0 || count > avail) count = avail;
    if (m == Mission::Strike && !knows(s->side, target)) return "no such contact to strike";
    const CraftClass* cc = db_.craft(craft);
    // Bays cycle 8 fighter slots per bay every 30 s (a bomber takes 4 slots).
    int slots = count * cc->slot_size;
    int bays = baysWorking(*s);
    double cycles = std::ceil(double(slots) / (8.0 * bays));
    double startAt = std::max(t_, s->launchQ.empty() ? t_ : s->launchQ.back().readyAt);
    LaunchReq r; r.craft = craft; r.count = count; r.mission = int(m); r.target = target; r.point = point;
    r.guard = guard < 0 && m == Mission::CAP ? s->id : guard; r.readyAt = startAt + cycles * 30 * deckMul(s->side); r.groupTag = groupTag;
    s->launchQ.push_back(r);
    return "";
}
std::string World::impl_orderRecall(int sq) {
    Squadron* q = squad(sq);
    if (!q || !q->alive()) return "no such squadron aloft";
    q->mission = Mission::Return; q->target = -1; return "";
}
std::string World::impl_orderJump(int id) {
    Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
    if (s->jumping) return "already charging";
    s->jumping = true; s->jumpDoneT = t_ + s->cls->jump_charge_s; s->order = {};
    if (s->cloaked) { s->cloaked = false; }
    ev(s->side, 2, Ev::JumpCharging, s->id, -1, 0, s->cls->jump_charge_s);
    return "";
}

// ---------------------------------------------------------------- recorded order API
// Every successful order is appended to orderLog, so a battle can be saved and replayed exactly.
namespace {
OrderRecord rec(double t, OrderKind k, int unit) { OrderRecord r; r.t = t; r.kind = k; r.unit = unit; return r; }
}
// Radiation (space terrain): an order to a ship inside a radiation zone is logged as given, then held back or lost
// on its way (scrambleOrder); when it arrives it is carried out without being logged a second time.
#define SF_RECORD(expr, build) do { if (!terrain.zones.empty() && !delivering_) { OrderRecord q_ = build; if (scrambleOrder(q_)) { logOrder(q_); return std::string(); } } \
    std::string e_ = (expr); if (e_.empty() && !delivering_) { OrderRecord r_ = build; logOrder(r_); } return e_; } while (0)
std::string World::orderMove(int s, Vec2 d) { SF_RECORD(impl_orderMove(s, d), ([&]{ auto r = rec(t_, OrderKind::Move, s); r.p = d; return r; })()); }
std::string World::orderHeading(int s, double deg) { SF_RECORD(impl_orderHeading(s, deg), ([&]{ auto r = rec(t_, OrderKind::Heading, s); r.v = deg; return r; })()); }
std::string World::orderSpeed(int s, SpeedSet sp) { SF_RECORD(impl_orderSpeed(s, sp), ([&]{ auto r = rec(t_, OrderKind::Speed, s); r.n = int(sp); return r; })()); }
std::string World::orderStop(int s) { SF_RECORD(impl_orderStop(s), rec(t_, OrderKind::Stop, s)); }
std::string World::orderFollow(int s, int l, double d) { SF_RECORD(impl_orderFollow(s, l, d), ([&]{ auto r = rec(t_, OrderKind::Follow, s); r.target = l; r.v = d; return r; })()); }
std::string World::orderAttack(int s, int e) { SF_RECORD(impl_orderAttack(s, e), ([&]{ auto r = rec(t_, OrderKind::Attack, s); r.target = e; return r; })()); }
std::string World::orderRetreat(int s) { SF_RECORD(impl_orderRetreat(s), rec(t_, OrderKind::Retreat, s)); }
std::string World::orderFire(int s, FireMode m) { SF_RECORD(impl_orderFire(s, m), ([&]{ auto r = rec(t_, OrderKind::Fire, s); r.n = int(m); return r; })()); }
std::string World::orderAmmo(int s, AmmoPick a) { SF_RECORD(impl_orderAmmo(s, a), ([&]{ auto r = rec(t_, OrderKind::Ammo, s); r.n = int(a); return r; })()); }
std::string World::orderEvade(int s, bool on) { SF_RECORD(impl_orderEvade(s, on), ([&]{ auto r = rec(t_, OrderKind::Evade, s); r.n = on; return r; })()); }
std::string World::orderPing(int s) { SF_RECORD(impl_orderPing(s), rec(t_, OrderKind::Ping, s)); }
std::string World::orderCloak(int s, bool on) { SF_RECORD(impl_orderCloak(s, on), ([&]{ auto r = rec(t_, OrderKind::Cloak, s); r.n = on; return r; })()); }
std::string World::orderTorps(int s, int e, int n) { SF_RECORD(impl_orderTorps(s, e, n), ([&]{ auto r = rec(t_, OrderKind::Torps, s); r.target = e; r.n = n; return r; })()); }
std::string World::orderLaunch(int s, const std::string& craft, int count, Mission m, int target, Vec2 point, int guard, int tag) {
    SF_RECORD(impl_orderLaunch(s, craft, count, m, target, point, guard, tag), ([&]{ auto r = rec(t_, OrderKind::Launch, s); r.str = craft; r.n = count; r.m = int(m); r.target = target; r.p = point; r.guard = guard; r.tag = tag; return r; })());
}
std::string World::orderRecall(int q) { SF_RECORD(impl_orderRecall(q), rec(t_, OrderKind::Recall, q)); }
std::string World::orderJump(int s) { SF_RECORD(impl_orderJump(s), rec(t_, OrderKind::Jump, s)); }
std::string World::orderArms(int id, int enemy) {
    std::string res = [&]() -> std::string {
        Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
        if (s->armsLeft <= 0) return s->callsign + " has no anti-radiation missiles";
        if (t_ < s->armReadyT) return "launcher still reloading";
        const Ship* em = ship(enemy); if (!em || !hearsRadar(*s, *em)) return "no radar on that bearing";
        const TorpClass* tc = db_.torp(s->cls->arm_type); if (!tc) return "bad missile type";
        if (dist(em->pos, s->pos) > tc->range_km * 0.95) return "radar beyond missile range";
        launchArms(*s, enemy); return "";
    }();
    if (res.empty()) { OrderRecord r = rec(t_, OrderKind::Arms, id); r.target = enemy; logOrder(r); }
    return res;
}
std::string World::orderVector(int sq, int enemy) {
    std::string res = [&]() -> std::string {
        Squadron* q = squad(sq); if (!q || !q->alive()) return "no such squadron aloft";
        if (q->mission != Mission::CAP) return q->callsign + " is not on patrol";
        if (enemy >= 0) { const Contact* c = contact(q->side, enemy); if (!c || c->gone || c->kind != ObjKind::Air) return "no such raid on the plot"; }
        q->vectorTo = enemy; return "";
    }();
    if (res.empty()) { OrderRecord r = rec(t_, OrderKind::Vector, sq); r.target = enemy; logOrder(r); }
    return res;
}
std::string World::orderLand(int id, int stn) {
    std::string res = [&]() -> std::string {
        Ship* s; auto e = checkOwn(id, s); if (!e.empty()) return e;
        if (s->marinesLeft <= 0) return s->callsign + " has no marines aboard";
        Ship* st = ship(stn); if (!st || !st->alive() || !st->cls->station || st->side == s->side) return "no enemy station there";
        if (st->comp[size_t(Comp::Guns)] != CompState::Destroyed) return "the station's guns would cut the boats to pieces";
        if (coastCovers(*st, s->pos)) return "a coast battery covers this approach";
        if (dist(s->pos, st->pos) > db_.tuning.land_km + st->cls->radius_km) return "too far out to land";
        if (st->boarderSide >= 0 && st->boarderSide != s->side) return "someone else is already aboard";
        // land on the section with the fewest defenders still holding out
        int best = -1; double bd = 1e18;
        for (Comp p : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) if (st->heldBy[size_t(p)] == st->side && st->garrison[size_t(p)] < bd) { bd = st->garrison[size_t(p)]; best = int(p); }
        if (best < 0) return "every section is already ours";
        st->boarders[size_t(best)] += s->marinesLeft; st->boarderSide = s->side; s->marinesLeft = 0;
        ev(s->side, 2, Ev::Note, s->id, st->id, best, 0, "Marines are aboard the station.");
        ev(st->side, 3, Ev::Note, st->id, -1, best, 0, "Enemy marines have landed. Fighting in the passageways.");
        return "";
    }();
    if (res.empty()) { OrderRecord r = rec(t_, OrderKind::Land, id); r.target = stn; logOrder(r); }
    return res;
}
#undef SF_RECORD

std::string World::apply(const OrderRecord& r) {
    switch (r.kind) {
    case OrderKind::Move: return orderMove(r.unit, r.p);
    case OrderKind::Heading: return orderHeading(r.unit, r.v);
    case OrderKind::Speed: return orderSpeed(r.unit, SpeedSet(r.n));
    case OrderKind::Stop: return orderStop(r.unit);
    case OrderKind::Follow: return orderFollow(r.unit, r.target, r.v);
    case OrderKind::Attack: return orderAttack(r.unit, r.target);
    case OrderKind::Retreat: return orderRetreat(r.unit);
    case OrderKind::Fire: return orderFire(r.unit, FireMode(r.n));
    case OrderKind::Ammo: return orderAmmo(r.unit, AmmoPick(r.n));
    case OrderKind::Evade: return orderEvade(r.unit, r.n != 0);
    case OrderKind::Ping: return orderPing(r.unit);
    case OrderKind::Cloak: return orderCloak(r.unit, r.n != 0);
    case OrderKind::Torps: return orderTorps(r.unit, r.target, r.n);
    case OrderKind::Launch: return orderLaunch(r.unit, r.str, r.n, Mission(r.m), r.target, r.p, r.guard, r.tag);
    case OrderKind::Recall: return orderRecall(r.unit);
    case OrderKind::Jump: return orderJump(r.unit);
    case OrderKind::GroupForm: { std::vector<int> ids; std::stringstream ss(r.str); std::string x; while (std::getline(ss, x, ',')) ids.push_back(std::atoi(x.c_str())); return groupForm(r.n, ids); }
    case OrderKind::GroupAdd: return groupAdd(r.target, r.unit);
    case OrderKind::GroupRemove: return groupRemove(r.unit);
    case OrderKind::GroupLeader: return groupLeader(r.target, r.unit);
    case OrderKind::GroupDisband: return groupDisband(r.target);
    case OrderKind::SetRole: return setRole(r.unit, Role(r.n), r.target);
    case OrderKind::GroupOrd: { GroupOrder o; o.kind = GroupOrder::Kind(r.n); o.target = r.m; o.dest = r.p; return orderGroup(r.target, o); }
    case OrderKind::AirTaskOrd: return orderAirTask(r.unit, AirTask(r.n), r.target, r.p);
    case OrderKind::Arms: return orderArms(r.unit, r.target);
    case OrderKind::Vector: return orderVector(r.unit, r.target);
    case OrderKind::Land: return orderLand(r.unit, r.target);
    case OrderKind::Override: { bool ob; return orderOverride(r.unit, AirTask(r.n), r.target, ob); }
    }
    return "unknown order";
}

World::SensorRanges World::sensorRanges(const Ship& s) const {
    SensorRanges r;
    auto st = s.comp[size_t(Comp::Sensors)];
    double sens = st == CompState::Ok ? 1.0 : st == CompState::Damaged ? 0.5 : 0.2;
    r.radarSurface_km = s.cls->radar_surface_km * sens; r.radarAir_km = s.cls->radar_air_km * sens;
    r.hearing_km = s.cls->hearing_km * sens; r.ping_km = s.cls->ping_km;
    r.gun_km = s.cls->gun.present() ? s.cls->gun.range_km : 0; r.gunMax_km = s.cls->gun.present() ? s.cls->gun.max_range_km : 0;
    r.aa_km = s.cls->aa_rating > 0 ? s.cls->aa_range_km : 0; r.pd_km = s.cls->pd_rating > 0 ? std::min(s.cls->aa_range_km * 0.5, 3.0) : 0;
    if (db_.tuning.aa_mix > 0 && s.cls->aaMix()) {   // air defence mix: the longest air layer, and the close-in mounts
        r.aa_km = std::max(s.cls->sam_launchers > 0 ? s.cls->sam_range_km : 0.0, s.cls->flak_mounts > 0 ? s.cls->flak_range_km : 0.0);
        r.pd_km = s.cls->ciws_mounts > 0 ? s.cls->ciws_range_km : 0;
    }
    if (auto tc = db_.torp(s.cls->torp_type)) r.torp_km = tc->range_km;
    return r;
}

Vec2 World::shellPos(const Salvo& sv, int k, double t) const {
    double span = sv.impactT - sv.fireT; if (span <= 0 || k < 0 || k >= int(sv.points.size())) return sv.origin;
    double a = std::clamp((t - sv.fireT) / span, 0.0, 1.0);
    return sv.origin + (sv.points[k] - sv.origin) * a;
}

std::vector<ViewObject> World::view(int side) const {
    std::vector<ViewObject> v;
    for (auto& s : ships) if (s.side == side && s.alive()) {
        ViewObject o; o.id = s.id; o.kind = ObjKind::Ship; o.side = side; o.own = true; o.desig = s.callsign; o.classKey = s.cls->key;
        o.sizeTier = int(s.cls->tier); o.pos = s.pos; o.prevPos = s.prevPos; o.heading = s.heading; o.prevHeading = s.prevHeading; v.push_back(o);
    }
    for (auto& q : squads) if (q.side == side && q.alive()) {
        ViewObject o; o.id = q.id; o.kind = ObjKind::Air; o.side = side; o.own = true; o.desig = q.callsign; o.classKey = q.cls->key;
        o.pos = q.pos; o.prevPos = q.prevPos; o.heading = q.heading; o.prevHeading = q.prevHeading; o.count = q.count; v.push_back(o);
    }
    for (auto& t : torps) if (t.side == side && t.alive) {
        ViewObject o; o.id = t.id; o.kind = ObjKind::Torp; o.side = side; o.own = true; o.classKey = t.cls->key;
        o.pos = t.pos; o.prevPos = t.prevPos; o.heading = t.heading; o.prevHeading = t.heading; v.push_back(o);
    }
    for (auto& [id, c] : sides[side].contacts) {
        if (c.gone) continue;
        ViewObject o; o.id = id; o.kind = c.kind; o.own = false; o.level = c.level; o.lost = c.lost; o.desig = c.desig;
        o.pos = c.estPos; o.prevPos = c.estPos - c.estVel * DT; o.heading = len(c.estVel) > 1e-9 ? bearingDeg({0, 0}, c.estVel) : 0; o.prevHeading = o.heading;
        o.errorKm = c.level == ContactLevel::Blip ? 3.0 : 0.0;
        if (auto s = ship(id)) { const ShipClass* bc = c.cls ? c.cls : s->cls; o.side = s->side; if (c.best >= ContactLevel::Contact) o.sizeTier = int(bc->tier); if (c.best >= ContactLevel::Identified) o.classKey = bc->key;
            if (s->cls->station && c.level >= ContactLevel::Identified && !c.lost) o.heading = o.prevHeading = s->heading; }   // what the crews reported; a station seen clearly shows which way it faces
        else if (auto q = squad(id)) { o.side = q->side; if (c.best >= ContactLevel::Identified) { o.classKey = q->cls->key; o.count = q->count; } }
        else for (auto& t : torps) if (t.id == id) o.side = t.side;
        v.push_back(o);
    }
    return v;
}

} // namespace sf

namespace sf {

// ---------------------------------------------------------------- commander's intent (flavour: the rules never read it)
void World::logOrder(const OrderRecord& r) {
    orderLog.push_back(r);
    if (r.kind == OrderKind::GroupOrd || r.kind == OrderKind::GroupDisband) {
        if (Group* g = group(r.target)) { g->intent.clear(); for (int id : membersOf(g->id)) if (Ship* s = ship(id)) s->intent.clear(); }
    } else if (Ship* s = ship(r.unit)) s->intent.clear();
}

std::string World::noteIntent(const std::string& text, size_t since) {
    std::string t = text;
    for (char& c : t) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
    t = a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
    if (t.empty()) return "no intent text";
    size_t from = since;
    if (since == size_t(-1)) {
        if (orderLog.empty() || orderLog.back().t != t_) return "no order was given just now to attach the intent to";
        from = orderLog.size() - 1;
    }
    if (from >= orderLog.size()) return "no order was given just now to attach the intent to";
    for (size_t i = from; i < orderLog.size(); ++i) {
        OrderRecord& r = orderLog[i];
        r.intent = t;
        if (r.kind == OrderKind::GroupOrd) {
            if (Group* g = group(r.target)) { g->intent = t; for (int id : membersOf(g->id)) if (Ship* s = ship(id)) s->intent = t; }
        } else if (r.kind == OrderKind::GroupForm) {
            std::stringstream ss(r.str); std::string x;
            while (std::getline(ss, x, ',')) if (Ship* s = ship(std::atoi(x.c_str()))) s->intent = t;
        } else if (Ship* s = ship(r.unit)) s->intent = t;
    }
    return "";
}

// ---------------------------------------------------------------- event names
namespace {
struct EvN { Ev k; const char* n; };
const EvN kEvNames[] = {
    {Ev::NewContact, "new_contact"}, {Ev::NewForce, "new_force"}, {Ev::ContactIdentified, "contact_identified"},
    {Ev::ContactLost, "contact_lost"}, {Ev::ContactReacquired, "contact_reacquired"}, {Ev::ContactDestroyed, "contact_destroyed"},
    {Ev::Engaging, "engaging"}, {Ev::UnderFire, "under_fire"}, {Ev::SalvoResult, "salvo_result"}, {Ev::ShieldsDown, "shields_down"},
    {Ev::ShieldsRestored, "shields_restored"}, {Ev::Component, "component_hit"}, {Ev::Repaired, "repaired"}, {Ev::ShipLost, "ship_lost"},
    {Ev::ShipHeavyDamage, "heavy_damage"}, {Ev::TorpsLaunched, "torpedoes_launched"}, {Ev::TorpsInbound, "torpedo_inbound"},
    {Ev::TorpHit, "torpedo_hit"}, {Ev::TorpsShotDown, "torpedo_shot_down"}, {Ev::SquadronLaunched, "squadron_launched"},
    {Ev::SquadronOnTarget, "squadron_on_target"}, {Ev::StrikeReleased, "strike_released"}, {Ev::AirCombat, "air_combat"},
    {Ev::SquadronDestroyed, "squadron_destroyed"}, {Ev::SquadronLanded, "squadron_landed"}, {Ev::AirKills, "air_kills"},
    {Ev::Bingo, "bingo"}, {Ev::TargetNotFound, "target_not_found"}, {Ev::PingSent, "ping_sent"}, {Ev::EnemyPing, "enemy_ping"},
    {Ev::CloakOn, "cloak_on"}, {Ev::CloakOff, "cloak_off"}, {Ev::BatteryLow, "battery_low"}, {Ev::JumpCharging, "jump_charging"},
    {Ev::JumpedOut, "jumped_out"}, {Ev::JumpSignature, "jump_signature"}, {Ev::Reinforcement, "reinforcement"},
    {Ev::AmmoLow, "ammo_low"}, {Ev::AmmoOut, "ammo_out"}, {Ev::OrderAck, "order_ack"}, {Ev::BattleOver, "battle_over"},
    {Ev::Note, "note"}, {Ev::GroupReport, "group_report"}, {Ev::CrewReply, "crew_reply"}, {Ev::Override, "override"},
};
}
const char* evName(Ev k) { for (auto& e : kEvNames) if (e.k == k) return e.n; return "unknown"; }
bool evFromName(const std::string& name, Ev& out) {
    std::string n = name; for (char& c : n) c = c == '-' ? '_' : char(std::tolower(static_cast<unsigned char>(c)));
    for (auto& e : kEvNames) if (n == e.n) { out = e.k; return true; }
    return false;
}
std::vector<std::string> evNames() { std::vector<std::string> v; for (auto& e : kEvNames) v.push_back(e.n); return v; }

uint64_t World::stateDigest() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) { auto b = static_cast<const unsigned char*>(p); for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; } };
    auto d = [&](double v) { mix(&v, sizeof v); };
    auto i = [&](long long v) { mix(&v, sizeof v); };
    d(t_);
    for (auto& s : ships) { i(s.id); i(s.side); i(int(s.status)); d(s.pos.x); d(s.pos.y); d(s.heading); d(s.speed); d(s.hull); d(s.shield); i(s.salvosLeft); i(s.torpsLeft);
        for (auto c : s.comp) i(int(c));
        for (auto& b : s.coast) { i(int(b.state)); i(b.rounds); } }
    for (auto& q : squads) { i(q.id); i(q.count); d(q.pos.x); d(q.pos.y); i(q.torpsEach); i(q.runsLeft); i(q.swinging); d(q.reloadUntil); i(q.holding); i(q.setupDone); i(q.mainTarget); }
    for (auto& t : torps) { i(t.id); i(t.alive); d(t.pos.x); d(t.pos.y); d(t.hp); }
    for (auto& sd : sides) for (auto& [id, c] : sd.contacts) { i(id); i(int(c.level)); d(c.estPos.x); d(c.estPos.y); }
    i(result_.over); i(result_.winner);
    return h;
}

} // namespace sf
