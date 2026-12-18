#include "table.hpp"
#include <cctype>
#include <algorithm>
#include <map>

namespace sf {

TableView::TableView(const World& w, int side) : w_(w), side_(side), rep_(w, side) {}

std::string TableView::hullNumber(int shipId) const {
    const Ship* s = w_.ship(shipId); if (!s) return "";
    // numbered by type within the side, in setup order, so the same scenario always gives the same numbers
    int n = 0;
    for (auto& o : w_.ships) { if (o.side == s->side && o.cls->abbrev == s->cls->abbrev) ++n; if (o.id == shipId) break; }
    return s->cls->abbrev + "-" + std::to_string(n);
}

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
                m.speed = speedName(s->speedSet);
                shipMarker[s->id] = f.markers.size();
            } else {
                const ShipClass* c = v.classKey.empty() ? nullptr : w_.db().ship(v.classKey);
                m.typeCode = c ? c->abbrev : "?";
                m.label = c ? v.desig + " · " + c->abbrev : v.desig;
                m.className = c ? c->name : "";
                m.subLabel = v.lost ? "last known" : c ? c->name : contactWord(v.level);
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
    // shell tracers: own salvos, and enemy salvos falling on our ships
    for (auto& sv : w_.salvos) {
        bool own = sv.side == side_;
        const Ship* tgt = w_.ship(sv.target);
        if (!own && !(tgt && tgt->side == side_)) continue;
        for (int k = 0; k < int(sv.points.size()); ++k)
            f.shells.push_back({w_.shellPos(sv, k, w_.time()), sv.origin, sv.points[size_t(k)], own});
    }
    // impacts: own fire, and anything landing near something we can see
    for (auto& im : w_.impacts) {
        bool seen = im.side == side_;
        if (!seen) for (auto& m : f.markers) if (m.v.own && dist(m.v.pos, im.p) < 30) { seen = true; break; }
        if (seen) f.impacts.push_back(im);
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
    log_.push_front({t, prio, Ev::CrewReply, text});
    while (log_.size() > maxLog) log_.pop_back();
}

int TableView::addEvents(const std::vector<Event>& events) {
    int top = -1;
    for (auto& e : events) {
        if (e.side != side_ && e.side != -1) continue;
        std::string line = rep_.format(e); if (line.empty()) continue;
        // the log keeps the time separately, so drop the "[hh:mm:ss] " the console prints
        if (line.size() > 2 && line[0] == '[') { auto close = line.find("] "); if (close != std::string::npos) line = line.substr(close + 2); }
        log_.push_front({e.t, e.prio, e.kind, line});
        top = std::max(top, e.prio);
    }
    while (log_.size() > maxLog) log_.pop_back();
    return top;
}

} // namespace sf
