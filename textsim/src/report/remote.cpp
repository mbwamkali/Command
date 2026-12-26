#include "remote.hpp"
#include <cstdio>

namespace sf {

namespace {
using json::exact; using json::quote;
std::string v2(Vec2 p) { return "[" + exact(p.x) + "," + exact(p.y) + "]"; }
std::string b(bool x) { return x ? "true" : "false"; }
Vec2 rv(const json::Node* n) { if (!n || n->kind != json::Node::Arr || n->arr.size() < 2) return {}; return Vec2(n->arr[0].num, n->arr[1].num); }
}

std::string tableFrameJson(const TableFrame& f, uint64_t logSeqNow, uint64_t clientSeq) {
    std::string o = "{\"type\":\"table\",\"t\":" + exact(f.t) + ",\"log_seq\":" + std::to_string(logSeqNow) + ",\"markers\":[";
    for (size_t k = 0; k < f.markers.size(); ++k) {
        const TableMarker& m = f.markers[k]; const ViewObject& v = m.v; const auto& r = m.ranges;
        if (k) o += ",";
        o += "{\"id\":" + std::to_string(v.id) + ",\"kind\":" + std::to_string(int(v.kind)) + ",\"side\":" + std::to_string(v.side) + ",\"own\":" + b(v.own)
           + ",\"level\":" + std::to_string(int(v.level)) + ",\"lost\":" + b(v.lost) + ",\"desig\":" + quote(v.desig) + ",\"class_key\":" + quote(v.classKey)
           + ",\"size_tier\":" + std::to_string(v.sizeTier) + ",\"pos\":" + v2(v.pos) + ",\"prev\":" + v2(v.prevPos) + ",\"hdg\":" + exact(v.heading)
           + ",\"prev_hdg\":" + exact(v.prevHeading) + ",\"err\":" + exact(v.errorKm) + ",\"count\":" + std::to_string(v.count)
           + ",\"type_code\":" + quote(m.typeCode) + ",\"label\":" + quote(m.label) + ",\"sub\":" + quote(m.subLabel) + ",\"class\":" + quote(m.className)
           + ",\"unit_label\":" + quote(m.unitLabel) + ",\"unit\":" + std::to_string(m.unit) + ",\"cloaked\":" + b(m.cloaked) + ",\"folded_into\":" + std::to_string(m.foldedInto)
           + ",\"folded\":[";
        for (size_t j = 0; j < m.foldedTypes.size(); ++j) o += (j ? "," : "") + quote(m.foldedTypes[j]);
        o += "],\"has_course\":" + b(m.hasCourse) + ",\"course\":" + v2(m.courseTo)
           + ",\"ranges\":[" + exact(r.radarSurface_km) + "," + exact(r.radarAir_km) + "," + exact(r.hearing_km) + "," + exact(r.ping_km) + "," + exact(r.gun_km)
           + "," + exact(r.gunMax_km) + "," + exact(r.aa_km) + "," + exact(r.pd_km) + "," + exact(r.torp_km) + "]"
           + ",\"hull\":" + exact(m.hullFrac) + ",\"shield\":" + exact(m.shieldFrac) + ",\"speed\":" + quote(m.speed) + ",\"length\":" + exact(m.lengthKm)
           + ",\"gun\":" + exact(m.gunKm) + ",\"gun_max\":" + exact(m.gunMaxKm) + ",\"ordered\":" + quote(m.ordered) + ",\"doing\":" + quote(m.doing)
           + ",\"off_orders\":" + b(m.offOrders) + ",\"status_level\":" + std::to_string(m.statusLevel) + ",\"hull_est\":" + exact(m.hullEst)
           + ",\"shield_est\":" + exact(m.shieldEst) + ",\"status\":" + quote(m.status);
        if (m.samsMax > 0) o += ",\"sams\":[" + std::to_string(m.samsLeft) + "," + std::to_string(m.samsMax) + "]";   // only with the air defence mix
        o += "}";
    }
    o += "],\"shells\":[";
    for (size_t k = 0; k < f.shells.size(); ++k) { auto& s = f.shells[k]; o += (k ? "," : "") + std::string("{\"pos\":") + v2(s.pos) + ",\"origin\":" + v2(s.origin) + ",\"aim\":" + v2(s.aim) + ",\"own\":" + b(s.own) + (s.coast ? ",\"coast\":true" : "") + "}"; }
    o += "],\"flak\":[";
    for (size_t k = 0; k < f.flak.size(); ++k) { auto& i = f.flak[k]; o += (k ? "," : "") + std::string("{\"p\":") + v2(i.p) + ",\"side\":" + std::to_string(i.side) + ",\"squad\":" + std::to_string(i.ship) + "}"; }
    o += "],\"impacts\":[";
    for (size_t k = 0; k < f.impacts.size(); ++k) { auto& i = f.impacts[k]; o += (k ? "," : "") + std::string("{\"p\":") + v2(i.p) + ",\"side\":" + std::to_string(i.side) + ",\"ship\":" + std::to_string(i.ship) + ",\"type\":" + std::to_string(int(i.type)) + "}"; }
    o += "]";
    auto streaks = [&](const char* key, const std::vector<TableShell>& v) {   // written only when there are any (air defence mix)
        if (v.empty()) return;
        o += std::string(",\"") + key + "\":[";
        for (size_t k = 0; k < v.size(); ++k) { auto& s = v[k]; o += (k ? "," : "") + std::string("{\"pos\":") + v2(s.pos) + ",\"origin\":" + v2(s.origin) + ",\"aim\":" + v2(s.aim) + ",\"own\":" + b(s.own) + "}"; }
        o += "]";
    };
    streaks("missiles", f.missiles); streaks("ciws", f.ciws);
    o += ",\"wrecks\":[";
    for (size_t k = 0; k < f.wrecks.size(); ++k) { auto& w = f.wrecks[k];
        o += (k ? "," : "") + std::string("{\"id\":") + std::to_string(w.id) + ",\"pos\":" + v2(w.pos) + ",\"own\":" + b(w.own) + ",\"type_code\":" + quote(w.typeCode)
           + ",\"label\":" + quote(w.label) + ",\"hdg\":" + exact(w.heading) + ",\"sunk_t\":" + exact(w.sunkT) + "}"; }
    // only the plot log lines the client hasn't had yet, newest first
    o += "],\"log\":[";
    size_t fresh = f.log ? size_t(std::min<uint64_t>(logSeqNow > clientSeq ? logSeqNow - clientSeq : 0, f.log->size())) : 0;
    for (size_t k = 0; k < fresh; ++k) { auto& l = (*f.log)[k];
        o += (k ? "," : "") + std::string("{\"t\":") + exact(l.t) + ",\"prio\":" + std::to_string(l.prio) + ",\"kind\":" + std::to_string(int(l.kind)) + ",\"text\":" + quote(l.text) + "}"; }
    return o + "]}";
}

bool tableFrameFromJson(const json::Node& m, TableFrame& f, std::deque<TableLogLine>& log, size_t maxLog) {
    if (m.kind != json::Node::Obj) return false;
    f.t = m.n("t"); f.markers.clear(); f.shells.clear(); f.impacts.clear(); f.flak.clear(); f.wrecks.clear(); f.missiles.clear(); f.ciws.clear();
    if (auto a = m.get("markers")) for (auto& n : a->arr) {
        TableMarker k; ViewObject& v = k.v;
        v.id = int(n.n("id", -1)); v.kind = ObjKind(int(n.n("kind"))); v.side = int(n.n("side")); v.own = n.flag("own");
        v.level = ContactLevel(int(n.n("level"))); v.lost = n.flag("lost"); v.desig = n.s("desig"); v.classKey = n.s("class_key");
        v.sizeTier = int(n.n("size_tier", -1)); v.pos = rv(n.get("pos")); v.prevPos = rv(n.get("prev")); v.heading = n.n("hdg"); v.prevHeading = n.n("prev_hdg");
        v.errorKm = n.n("err"); v.count = int(n.n("count", 1));
        k.typeCode = n.s("type_code"); k.label = n.s("label"); k.subLabel = n.s("sub"); k.className = n.s("class"); k.unitLabel = n.s("unit_label");
        k.unit = int(n.n("unit", -1)); k.cloaked = n.flag("cloaked"); k.foldedInto = int(n.n("folded_into", -1));
        if (auto ft = n.get("folded")) for (auto& x : ft->arr) k.foldedTypes.push_back(x.str);
        k.hasCourse = n.flag("has_course"); k.courseTo = rv(n.get("course"));
        if (auto r = n.get("ranges"); r && r->arr.size() >= 9) {
            auto& R = k.ranges; double* d[] = {&R.radarSurface_km, &R.radarAir_km, &R.hearing_km, &R.ping_km, &R.gun_km, &R.gunMax_km, &R.aa_km, &R.pd_km, &R.torp_km};
            for (int j = 0; j < 9; ++j) *d[j] = r->arr[size_t(j)].num;
        }
        k.hullFrac = n.n("hull", 1); k.shieldFrac = n.n("shield", 1); k.speed = n.s("speed"); k.lengthKm = n.n("length"); k.gunKm = n.n("gun"); k.gunMaxKm = n.n("gun_max");
        k.ordered = n.s("ordered"); k.doing = n.s("doing"); k.offOrders = n.flag("off_orders"); k.statusLevel = int(n.n("status_level"));
        k.hullEst = n.n("hull_est", -1); k.shieldEst = n.n("shield_est", -1); k.status = n.s("status");
        if (auto sm = n.get("sams"); sm && sm->arr.size() >= 2) { k.samsLeft = int(sm->arr[0].num); k.samsMax = int(sm->arr[1].num); }
        f.markers.push_back(std::move(k));
    }
    if (auto a = m.get("shells")) for (auto& n : a->arr) f.shells.push_back({rv(n.get("pos")), rv(n.get("origin")), rv(n.get("aim")), n.flag("own", true), n.flag("coast", false)});
    if (auto a = m.get("impacts")) for (auto& n : a->arr) { Impact i; i.p = rv(n.get("p")); i.side = int(n.n("side")); i.ship = int(n.n("ship", -1)); i.type = DmgType(int(n.n("type"))); f.impacts.push_back(i); }
    for (auto [key, dst] : {std::pair<const char*, std::vector<TableShell>*>{"missiles", &f.missiles}, {"ciws", &f.ciws}})
        if (auto a = m.get(key)) for (auto& n : a->arr) dst->push_back({rv(n.get("pos")), rv(n.get("origin")), rv(n.get("aim")), n.flag("own", true)});
    if (auto a = m.get("flak")) for (auto& n : a->arr) { Impact i; i.p = rv(n.get("p")); i.side = int(n.n("side")); i.ship = int(n.n("squad", -1)); i.type = DmgType::Beam; f.flak.push_back(i); }
    if (auto a = m.get("wrecks")) for (auto& n : a->arr) { TableWreck w; w.id = int(n.n("id", -1)); w.pos = rv(n.get("pos")); w.own = n.flag("own"); w.typeCode = n.s("type_code");
        w.label = n.s("label"); w.heading = n.n("hdg"); w.sunkT = n.n("sunk_t"); f.wrecks.push_back(w); }
    if (auto a = m.get("log")) for (size_t k = a->arr.size(); k-- > 0;) {   // oldest of the new lines first, so the newest ends up in front
        auto& n = a->arr[k]; log.push_front({n.n("t"), int(n.n("prio", 1)), Ev(int(n.n("kind"))), n.s("text")});
    }
    while (log.size() > maxLog) log.pop_back();
    f.log = &log;
    return true;
}

std::string tableMenuJson(const World& w, int side, Rank rank, const TableView& table, int shipId, const std::string& scope) {
    const Ship* s = w.ship(shipId);
    if (!s || !s->alive() || s->side != side) return "{\"type\":\"menu\",\"ok\":false,\"reason\":\"No such ship of yours.\"}";
    Selection sel; std::string title, spec;
    const Group* g = w.group(s->unit);
    if (scope == "group" && g) g = w.group(g->parent);
    if (scope == "ship" || !g) { sel.ships.push_back(shipId); spec = s->callsign; title = table.hullNumber(shipId) + " " + s->name; }
    else { sel.group = g->id; spec = g->name; title = (g->level == GroupLevel::Unit ? "TU " : "TG ") + g->number + " " + g->name + " (" + w.contents(g->id) + ")"; }
    std::string o = "{\"type\":\"menu\",\"ok\":true,\"title\":" + quote(title) + ",\"spec\":" + quote(spec) + ",\"items\":[";
    bool first = true;
    for (const MenuItem& i : menuFor(w, side, sel, rank)) {
        o += (first ? "" : ",") + std::string("{\"category\":") + quote(i.category) + ",\"label\":" + quote(i.label) + ",\"verb\":" + quote(i.verb)
           + ",\"arg\":" + quote(i.arg) + ",\"target\":" + std::to_string(int(i.target)) + "}";
        first = false;
    }
    return o + "]}";
}

std::string RemoteTable::clockText(double tt) const {
    long s = long(tt + 1e-6); char b[32]; std::snprintf(b, sizeof b, "%02ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60); return b;
}

std::string RemoteTable::apply(const std::string& line) {
    json::Node m; std::string err;
    if (!json::parse(line, m, err) || m.kind != json::Node::Obj) return "";
    std::string type = m.s("type");
    if (type == "table") { tableFrameFromJson(m, frame_, log_, maxLog); t = frame_.t; ++framesSeen; }
    else if (type == "event") { int p = int(m.n("prio", 0)); if (p > topPrio_) topPrio_ = p; }
    else if (type == "clock") { t = m.n("t", t); paused = m.flag("paused"); auto r = m.get("rate"); rate = r && r->kind == json::Node::Num ? r->num : r && r->kind == json::Node::Str ? -1 : rate; }
    else if (type == "welcome") { joined = true; side = int(m.n("side", -1)); playerSide = int(m.n("player_side", -1)); seed = uint64_t(m.n("seed")); scenario = m.s("scenario"); briefing = m.s("briefing"); t = m.n("t"); }
    else if (type == "reply") { ++replies; replyOk = m.flag("ok"); replyText = replyOk ? m.s("text") : m.s("reason"); }
    else if (type == "menu") {
        ++menus; menu = RemoteMenu(); menu.ok = m.flag("ok"); menu.reason = m.s("reason"); menu.title = m.s("title"); menu.spec = m.s("spec");
        if (auto a = m.get("items")) for (auto& n : a->arr) { MenuItem i; i.category = n.s("category"); i.label = n.s("label"); i.verb = n.s("verb"); i.arg = n.s("arg"); i.target = TargetKind(int(n.n("target"))); menu.items.push_back(i); }
    }
    else if (type == "stop") stopReason = m.s("reason");
    else if (type == "over") { over = true; overSummary = m.s("summary"); t = m.n("t", t); }
    return type;
}

} // namespace sf
