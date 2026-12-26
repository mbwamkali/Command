#include "table.hpp"
#include <cctype>
#include <algorithm>
#include <map>
#include <cmath>

namespace sf {

TableView::TableView(const World& w, int side) : w_(w), side_(side), rep_(w, side) {}

std::string TableView::hullNumber(int shipId) const { return sf::hullNumber(w_, shipId); }

static const char* contactWord(ContactLevel l) {
    switch (l) { case ContactLevel::Blip: return "faint return"; case ContactLevel::Contact: return "unknown contact"; default: return ""; }
}

TableFrame TableView::frame(double foldKm) const {
    TableFrame f; f.t = w_.time(); f.log = &log_;
    std::map<int, size_t> shipMarker;
    for (auto& v : w_.view(side_)) {
        TableMarker m; m.v = v;
        if (v.kind == ObjKind::Ship) {
            const Ship* s = w_.ship(v.id);
            if (v.own && s) {
                m.typeCode = s->cls->abbrev; m.label = hullNumber(s->id); m.subLabel = s->name.empty() ? s->callsign : s->name;
                m.className = s->cls->name; m.cloaked = s->cloaked; m.unit = s->unit;
                if (auto g = w_.group(s->unit)) m.unitLabel = "TU " + g->number + " " + g->name;
                if (s->order.kind == ShipOrder::Move) { m.hasCourse = true; m.courseTo = s->order.dest; }
                m.ranges = w_.sensorRanges(*s);
                m.hullFrac = s->cls->hull > 0 ? s->hull / s->cls->hull : 1;
                m.shieldFrac = s->cls->shield > 0 ? s->shield / s->cls->shield : 0;
                if (w_.db().tuning.aa_mix > 0 && s->cls->sam_count > 0) { m.samsLeft = s->samsLeft; m.samsMax = s->cls->sam_count; }
                m.speed = speedName(s->speedSet);
                m.lengthKm = 2 * s->cls->radius_km;
                orderedAndDoing(m, *s);
                shipMarker[s->id] = f.markers.size();
            } else {
                const ShipClass* c = v.classKey.empty() ? nullptr : w_.db().ship(v.classKey);
                m.typeCode = c ? c->abbrev : "?";
                m.label = c ? v.desig + " · " + c->abbrev : v.desig;
                m.className = c ? c->name : "";
                m.subLabel = v.lost ? "last known" : c ? c->name : contactWord(v.level);
                if (c) {
                    m.lengthKm = 2 * c->radius_km;
                    if (c->gun.present()) { m.gunKm = c->gun.range_km; m.gunMaxKm = c->gun.max_range_km; }
                }
                enemyStatus(m);
            }
        } else if (v.kind == ObjKind::Air) {
            const CraftClass* c = v.classKey.empty() ? nullptr : w_.db().craft(v.classKey);
            m.typeCode = c ? c->abbrev : "?";
            m.label = v.desig; m.className = c ? c->name : "";
            m.subLabel = c ? std::to_string(v.count) + " " + c->name : v.lost ? "last known" : "air contact";
        } else {
            m.typeCode = "T"; m.label = v.own ? "" : v.desig; m.subLabel = "torpedo";
        }
        f.markers.push_back(std::move(m));
    }
    // fold escorts that sit on their leader: the unit leader, or for a unit leader the task group's flagship
    // (no own move order, inside foldKm); chains end at the top marker that is still drawn
    if (foldKm > 0) {
        auto anchorOf = [&](const Ship* s) -> const Ship* {
            for (const Group* g = w_.group(s->unit); g; g = w_.group(g->parent)) {
                if (g->leader >= 0 && g->leader != s->id) { const Ship* L = w_.ship(g->leader); if (L && L->alive()) return L; }
                if (g->parent < 0) break;
            }
            return nullptr;
        };
        std::map<int, int> into; // ship id -> ship id it folds into
        for (auto& [id, mi] : shipMarker) {
            const Ship* s = w_.ship(id);
            if (f.markers[mi].hasCourse) continue;
            const Ship* L = anchorOf(s);
            if (!L || !shipMarker.count(L->id) || dist(s->pos, L->pos) > foldKm) continue;
            into[id] = L->id;
        }
        std::map<int, std::vector<std::pair<int, std::string>>> extra; // top leader marker -> (rank, type)
        for (auto& [id, to] : into) {
            int top = to; for (int guard = 0; guard < 8 && into.count(top); ++guard) top = into[top];
            if (top == id) continue;
            const Ship* s = w_.ship(id);
            f.markers[shipMarker[id]].foldedInto = top;
            extra[int(shipMarker[top])].push_back({int(s->cls->tier) * 10 + (s->cls->carrier ? 0 : 1), s->cls->abbrev});
        }
        for (auto& [mi, v] : extra) {
            std::sort(v.begin(), v.end());
            for (auto& e : v) f.markers[size_t(mi)].foldedTypes.push_back(e.second);
        }
    }
    // wrecks, newest first
    for (auto it = sunk_.rbegin(); it != sunk_.rend(); ++it) {
        const Ship* s = w_.ship(it->first); if (!s) continue;
        TableWreck k; k.id = s->id; k.pos = s->pos; k.heading = s->heading; k.sunkT = it->second; k.own = s->side == side_;
        if (k.own) { k.typeCode = s->cls->abbrev; k.label = hullNumber(s->id); }
        else if (const Contact* c = w_.contact(side_, s->id)) { k.typeCode = c->cls ? c->cls->abbrev : "?"; k.label = c->desig; }
        else { k.typeCode = "?"; k.label = "wreck"; }
        f.wrecks.push_back(std::move(k));
    }
    // shell tracers: own salvos, and enemy salvos falling on our ships
    for (auto& sv : w_.salvos) {
        bool own = sv.side == side_;
        const Ship* tgt = w_.ship(sv.target);
        if (!own && !(tgt && tgt->side == side_)) continue;
        for (int k = 0; k < int(sv.points.size()); ++k)
            f.shells.push_back({w_.shellPos(sv, k, w_.time()), sv.origin, sv.points[size_t(k)], own, sv.coast});
    }
    // impacts: own fire, and anything landing near something we can see
    for (auto& im : w_.impacts) {
        bool seen = im.side == side_;
        if (!seen) for (auto& m : f.markers) if (m.v.own && dist(m.v.pos, im.p) < 30) { seen = true; break; }
        if (seen) f.impacts.push_back(im);
    }
    // flak: our own AA, and AA fired at our squadrons or near something we can see
    for (auto& fl : w_.aaFire) {
        bool seen = fl.side == side_;
        if (!seen) { const Squadron* q = w_.squad(fl.ship); seen = q && q->side == side_; }
        if (!seen) for (auto& m : f.markers) if (m.v.own && dist(m.v.pos, fl.p) < 30) { seen = true; break; }
        if (seen) f.flak.push_back(fl);
    }
    // air defence mix: missiles (ours, at our squadrons, or near something we can see) and close-in fire
    auto nearOwn = [&](Vec2 p) { for (auto& m : f.markers) if (m.v.own && dist(m.v.pos, p) < 30) return true; return false; };
    for (auto& ms : w_.sams) {
        if (!ms.alive) continue;
        const Squadron* q = w_.squad(ms.target);
        bool own = ms.side == side_;
        if (!own && !(q && q->side == side_) && !nearOwn(ms.pos)) continue;
        f.missiles.push_back({ms.pos, ms.from, q ? q->pos : ms.pos, own});
    }
    for (auto& g : w_.ciwsFire) {
        bool own = g.side == side_;
        if (!own && !nearOwn(g.from)) continue;
        f.ciws.push_back({g.to, g.from, g.to, own});
    }
    return f;
}

std::string TableView::speaker(const std::string& line) const {
    size_t end = 0;
    while (end < line.size() && (std::isalnum((unsigned char)line[end]) || line[end] == '_' || line[end] == '-')) ++end;
    if (end == 0 || end >= line.size()) return line;
    auto lower = [](std::string x) { for (auto& c : x) c = (char)std::tolower((unsigned char)c); return x; };
    const std::string cs = lower(line.substr(0, end));
    const Ship* s = nullptr;
    for (auto& o : w_.ships) if (o.side == side_ && lower(o.callsign) == cs) { s = &o; break; }
    if (!s) return line;
    std::string rest = line.substr(end);
    if (rest.compare(0, 2, " (") == 0) { size_t close = rest.find(')'); if (close != std::string::npos) rest = rest.substr(close + 1); }
    if (rest.empty() || (rest[0] != ':' && rest[0] != ' ')) return line;
    return hullNumber(s->id) + (s->name.empty() ? "" : " " + s->name) + rest;
}

void TableView::addNote(double t, int prio, const std::string& text) {
    if (text.empty()) return;
    log_.push_front({t, prio, Ev::CrewReply, text}); ++logSeq_;
    while (log_.size() > maxLog) log_.pop_back();
}

int TableView::addEvents(const std::vector<Event>& events) {
    int top = -1;
    for (auto& e : events) {
        if (e.side != side_ && e.side != -1) continue;
        // remember where ships died: our own losses, and enemy ships we saw destroyed
        if (e.side == side_ && (e.kind == Ev::ShipLost || e.kind == Ev::ContactDestroyed)) {
            const int id = e.kind == Ev::ShipLost ? e.actor : e.subject;
            const Ship* s = w_.ship(id);
            if (s && s->status == Status::Sunk && std::none_of(sunk_.begin(), sunk_.end(), [&](auto& p) { return p.first == id; }))
                sunk_.push_back({id, e.t});
        }
        std::string line = rep_.format(e); if (line.empty()) continue;
        // the log keeps the time separately, so drop the "[hh:mm:ss] " the console prints
        if (line.size() > 2 && line[0] == '[') { auto close = line.find("] "); if (close != std::string::npos) line = line.substr(close + 2); }
        log_.push_front({e.t, e.prio, e.kind, line}); ++logSeq_;
        top = std::max(top, e.prio);
    }
    while (log_.size() > maxLog) log_.pop_back();
    return top;
}

static std::string pct(double f) { return std::to_string(int(std::lround(std::clamp(f, 0.0, 1.0) * 100))) + "%"; }

void TableView::enemyStatus(TableMarker& m) const {
    if (m.v.kind != ObjKind::Ship || m.v.lost || m.v.level < ContactLevel::Contact) return;
    const Ship* s = w_.ship(m.v.id);
    if (!s || !s->alive()) return;
    // how good a look we have: the nearest own ship, against its radar range
    double best = 1e18;
    for (auto& o : w_.ships) {
        if (o.side != side_ || !o.alive()) continue;
        const double r = w_.sensorRanges(o).radarSurface_km;
        if (r > 0) best = std::min(best, dist(o.pos, s->pos) / r);
    }
    const bool identified = m.v.level >= ContactLevel::Identified;
    int lvl = 0;
    if (exactEnemyStatus && identified) lvl = 3;
    else if (identified && best <= 0.4) lvl = 2;
    else if (best <= 1.0) lvl = 1;
    m.statusLevel = lvl;
    if (lvl == 0) return;
    const double h = s->cls->hull > 0 ? s->hull / s->cls->hull : 1;
    const bool hasShield = s->cls->shield > 0;
    const double sh = hasShield ? s->shield / s->cls->shield : 0;
    if (lvl == 3) {
        m.hullEst = h; m.shieldEst = hasShield ? sh : -1;
        m.status = "hull " + pct(h) + (hasShield ? ", shields " + pct(sh) : "") + " (exact)";
    } else if (lvl == 2) {
        auto ten = [](double f) { return std::round(std::clamp(f, 0.0, 1.0) * 10) / 10; };
        m.hullEst = ten(h); m.shieldEst = hasShield ? ten(sh) : -1;
        m.status = "hull about " + pct(m.hullEst) + (hasShield ? ", shields about " + pct(m.shieldEst) : "");
    } else {
        const char* hw = h > 0.9 ? "undamaged" : h > 0.6 ? "damaged" : h > 0.3 ? "heavily damaged" : "crippled";
        m.hullEst = h > 0.9 ? 0.95 : h > 0.6 ? 0.75 : h > 0.3 ? 0.45 : 0.15;
        m.status = hw;
        if (hasShield) {
            const char* sw = sh > 0.66 ? "shields strong" : sh > 0.33 ? "shields weakened" : sh > 0.05 ? "shields failing" : "shields down";
            m.shieldEst = sh > 0.66 ? 0.83 : sh > 0.33 ? 0.5 : sh > 0.05 ? 0.2 : 0;
            m.status += std::string(", ") + sw;
        }
    }
}

void TableView::orderedAndDoing(TableMarker& m, const Ship& s) const {
    auto desig = [&](int obj) { const Contact* c = w_.contact(side_, obj); return c ? c->desig : std::string("a contact"); };
    const double now = w_.time();
    switch (s.order.kind) {
    case ShipOrder::Move: m.ordered = fmt("move to %.1f, %.1f", s.order.dest.x / SPAN_KM, s.order.dest.y / SPAN_KM); break;
    case ShipOrder::Follow: m.ordered = "follow " + hullNumber(s.order.target); break;
    case ShipOrder::Attack: m.ordered = "attack " + desig(s.order.target); break;
    case ShipOrder::Retreat: m.ordered = "retreat"; break;
    case ShipOrder::None: {
        const Group* g = w_.group(s.unit);
        static const char* gk[] = {"", "unit: move", "unit: attack", "unit: hold", "unit: retreat", "unit: screen"};
        m.ordered = g && g->order.kind != GroupOrder::None ? gk[int(g->order.kind)] : "no order (captain's choice)";
        break;
    }
    }
    m.ordered += std::string(" at ") + speedName(s.speedSet);
    if (s.evade) m.ordered += ", weaving";
    const bool firing = s.gunTarget >= 0 && now - s.lastFiredT < 60;
    if (s.jumping) m.doing = "charging the jump drive";
    else if (s.crewAct == 1) { m.doing = fmt("turning away from a torpedo track, course %03d", int(std::lround(s.heading)) % 360); m.offOrders = true; }
    else if (s.crewAct == 2) { m.doing = fmt("dodging a torpedo spread it heard, course %03d", int(std::lround(s.heading)) % 360); m.offOrders = true; }
    else if (s.order.kind == ShipOrder::Attack && firing && s.gunTarget != s.order.target) { m.doing = "firing on " + desig(s.gunTarget) + " instead"; m.offOrders = true; }
    else if (firing) m.doing = "firing on " + desig(s.gunTarget);
    else if (s.speed < 1) m.doing = "stopped";
    else m.doing = fmt("under way, course %03d", int(std::lround(s.heading)) % 360);
}

} // namespace sf
