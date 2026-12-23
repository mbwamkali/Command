#include "json.hpp"
#include "report.hpp"
#include "sf/ai.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace sf {

// ---------------------------------------------------------------- writer and flat parser
namespace json {
std::string quote(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
        default: if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += char(c);
        }
    }
    return o + "\"";
}

bool parseFlat(const std::string& t, std::map<std::string, Value>& out, std::string& err) {
    size_t i = 0;
    auto ws = [&] { while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i; };
    auto str = [&](std::string& s) -> bool {
        if (i >= t.size() || t[i] != '"') return false;
        ++i;
        while (i < t.size() && t[i] != '"') {
            if (t[i] == '\\' && i + 1 < t.size()) {
                char e = t[++i];
                if (e == 'n') s += '\n'; else if (e == 't') s += '\t'; else if (e == 'r') s += '\r';
                else if (e == 'u' && i + 4 < t.size()) { s += char(std::strtol(t.substr(i + 1, 4).c_str(), nullptr, 16) & 0x7f); i += 4; }
                else s += e;
                ++i;
            } else s += t[i++];
        }
        if (i >= t.size()) return false;
        ++i; return true;
    };
    ws(); if (i >= t.size() || t[i] != '{') { err = "expected a JSON object"; return false; }
    ++i; ws();
    if (i < t.size() && t[i] == '}') return true;
    while (true) {
        ws(); std::string k; if (!str(k)) { err = "expected a quoted key"; return false; }
        ws(); if (i >= t.size() || t[i] != ':') { err = "expected ':' after \"" + k + "\""; return false; }
        ++i; ws();
        Value v;
        if (i < t.size() && t[i] == '"') { v.kind = Value::Str; if (!str(v.str)) { err = "unterminated string for \"" + k + "\""; return false; } }
        else if (t.compare(i, 4, "true") == 0) { v.kind = Value::Bool; v.b = true; i += 4; }
        else if (t.compare(i, 5, "false") == 0) { v.kind = Value::Bool; i += 5; }
        else if (t.compare(i, 4, "null") == 0) { i += 4; }
        else if (i < t.size() && (t[i] == '{' || t[i] == '[')) { err = "\"" + k + "\": nested objects and arrays aren't used in orders"; return false; }
        else {
            char* e; v.num = std::strtod(t.c_str() + i, &e);
            if (e == t.c_str() + i) { err = "bad value for \"" + k + "\""; return false; }
            v.kind = Value::Num; i = size_t(e - t.c_str());
        }
        out[k] = v;
        ws();
        if (i < t.size() && t[i] == ',') { ++i; continue; }
        if (i < t.size() && t[i] == '}') return true;
        err = "expected ',' or '}'"; return false;
    }
}
// ---------------------------------------------------------------- general parser (service messages)
const Node* Node::get(const std::string& k) const { if (kind != Obj) return nullptr; for (auto& [key, v] : obj) if (key == k) return &v; return nullptr; }
double Node::n(const std::string& k, double d) const { auto v = get(k); return v && v->kind == Num ? v->num : v && v->kind == Bool ? (v->b ? 1 : 0) : d; }
std::string Node::s(const std::string& k, const std::string& d) const { auto v = get(k); return v && v->kind == Str ? v->str : d; }
bool Node::flag(const std::string& k, bool d) const { auto v = get(k); return v && v->kind == Bool ? v->b : v && v->kind == Num ? v->num != 0 : d; }

std::string exact(double v) {
    if (!std::isfinite(v)) return "null";
    char b[40];
    for (int p = 6; p <= 17; ++p) { std::snprintf(b, sizeof b, "%.*g", p, v); if (std::strtod(b, nullptr) == v) break; }
    return b;
}

namespace {
struct Reader {
    const std::string& t; size_t i = 0; std::string err;
    void ws() { while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i; }
    bool str(std::string& s) {
        if (i >= t.size() || t[i] != '"') return false;
        ++i;
        while (i < t.size() && t[i] != '"') {
            if (t[i] == '\\' && i + 1 < t.size()) {
                char e = t[++i];
                if (e == 'n') s += '\n'; else if (e == 't') s += '\t'; else if (e == 'r') s += '\r'; else if (e == 'b') s += '\b'; else if (e == 'f') s += '\f';
                else if (e == 'u' && i + 4 < t.size()) {
                    unsigned cp = unsigned(std::strtoul(t.substr(i + 1, 4).c_str(), nullptr, 16)); i += 4;
                    if (cp < 0x80) s += char(cp);
                    else if (cp < 0x800) { s += char(0xC0 | (cp >> 6)); s += char(0x80 | (cp & 0x3F)); }
                    else { s += char(0xE0 | (cp >> 12)); s += char(0x80 | ((cp >> 6) & 0x3F)); s += char(0x80 | (cp & 0x3F)); }
                } else s += e;
                ++i;
            } else s += t[i++];
        }
        if (i >= t.size()) return false;
        ++i; return true;
    }
    bool value(Node& n, int depth) {
        if (depth > 64) { err = "nested too deep"; return false; }
        ws(); if (i >= t.size()) { err = "unexpected end"; return false; }
        char c = t[i];
        if (c == '"') { n.kind = Node::Str; if (!str(n.str)) { err = "unterminated string"; return false; } return true; }
        if (c == '{') {
            n.kind = Node::Obj; ++i; ws();
            if (i < t.size() && t[i] == '}') { ++i; return true; }
            for (;;) {
                ws(); std::string k; if (!str(k)) { err = "expected a quoted key"; return false; }
                ws(); if (i >= t.size() || t[i] != ':') { err = "expected ':'"; return false; }
                ++i; n.obj.emplace_back(k, Node()); if (!value(n.obj.back().second, depth + 1)) return false;
                ws(); if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i < t.size() && t[i] == '}') { ++i; return true; }
                err = "expected ',' or '}'"; return false;
            }
        }
        if (c == '[') {
            n.kind = Node::Arr; ++i; ws();
            if (i < t.size() && t[i] == ']') { ++i; return true; }
            for (;;) {
                n.arr.emplace_back(); if (!value(n.arr.back(), depth + 1)) return false;
                ws(); if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i < t.size() && t[i] == ']') { ++i; return true; }
                err = "expected ',' or ']'"; return false;
            }
        }
        if (t.compare(i, 4, "true") == 0) { n.kind = Node::Bool; n.b = true; i += 4; return true; }
        if (t.compare(i, 5, "false") == 0) { n.kind = Node::Bool; i += 5; return true; }
        if (t.compare(i, 4, "null") == 0) { i += 4; return true; }
        char* e; n.num = std::strtod(t.c_str() + i, &e);
        if (e == t.c_str() + i) { err = "bad value"; return false; }
        n.kind = Node::Num; i = size_t(e - t.c_str()); return true;
    }
};
}

bool parse(const std::string& text, Node& out, std::string& err) {
    Reader r{text, 0, {}}; out = Node();
    if (!r.value(out, 0)) { err = r.err; return false; }
    r.ws(); if (r.i != text.size()) { err = "extra text after the JSON value"; return false; }
    return true;
}
} // namespace json

namespace {
using json::quote;
std::string num(double v, int prec = 2) { if (!std::isfinite(v)) return "null"; char b[64]; std::snprintf(b, sizeof b, "%.*f", prec, v); return b; }
std::string pt(Vec2 p) { return "[" + num(p.x / SPAN_KM) + "," + num(p.y / SPAN_KM) + "]"; }
std::string lowerS(std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
const char* targetKindName(TargetKind k) {
    switch (k) { case TargetKind::Contact: return "contact"; case TargetKind::OwnShip: return "own_ship"; case TargetKind::Point: return "point"; case TargetKind::Member: return "member"; default: return "none"; }
}
const char* levelName(ContactLevel l) { return l == ContactLevel::Identified ? "identified" : l == ContactLevel::Contact ? "contact" : l == ContactLevel::Blip ? "blip" : "none"; }
const char* kindName(ObjKind k) { return k == ObjKind::Ship ? "ship" : k == ObjKind::Air ? "air" : "torpedo"; }
const char* groupLevelName(GroupLevel l) { return l == GroupLevel::Force ? "force" : l == GroupLevel::Group ? "group" : "unit"; }
const char* rankTitle(Rank r) { return r == Rank::Admiral ? "Admiral" : r == Rank::Commodore ? "Commodore" : "Captain"; }

std::string menuJson(const std::vector<MenuItem>& items) {
    std::string o = "[";
    for (size_t i = 0; i < items.size(); ++i) {
        auto& m = items[i];
        o += (i ? "," : "") + std::string("{\"category\":") + quote(m.category) + ",\"label\":" + quote(m.label) + ",\"verb\":" + quote(m.verb)
           + ",\"arg\":" + quote(m.arg) + ",\"target\":" + quote(targetKindName(m.target)) + "}";
    }
    return o + "]";
}

// who a commander of this rank may order (the console's rule): an admiral everyone; a captain only the flagship;
// a commodore the flagship's task group
bool commandsShip(const World& w, const Ship& s, Rank rank, int flagship) {
    if (rank == Rank::Admiral) return true;
    const Ship* f = w.ship(flagship);
    if (!f) return true;
    if (rank == Rank::Captain) return s.id == f->id;
    const Group* fu = w.group(f->unit); const Group* su = w.group(s.unit);
    return s.id == f->id || (fu && su && fu->parent == su->parent);
}

std::string shipOrderJson(const World& w, int side, const Ship& s) {
    const auto& o = s.order;
    auto tgt = [&](int id) -> std::string {
        if (const Ship* t = w.ship(id)) if (t->side == side) return quote(t->callsign);
        const Contact* c = w.contact(side, id); return c ? quote(c->desig) : "null";
    };
    switch (o.kind) {
    case ShipOrder::Move: return "{\"kind\":\"move\",\"dest\":" + pt(o.dest) + "}";
    case ShipOrder::Follow: return "{\"kind\":\"follow\",\"target\":" + tgt(o.target) + ",\"dist\":" + num(o.param / SPAN_KM) + "}";
    case ShipOrder::Attack: return "{\"kind\":\"attack\",\"target\":" + tgt(o.target) + "}";
    case ShipOrder::Retreat: return "{\"kind\":\"retreat\"}";
    default: return "{\"kind\":\"none\"}";
    }
}
std::string groupOrderJson(const World& w, int side, const Group& g) {
    const auto& o = g.order;
    switch (o.kind) {
    case GroupOrder::Move: return "{\"kind\":\"move\",\"dest\":" + pt(o.dest) + "}";
    case GroupOrder::Attack: { const Contact* c = w.contact(side, o.target); return "{\"kind\":\"attack\",\"target\":" + (c ? quote(c->desig) : std::string("null")) + "}"; }
    case GroupOrder::Hold: return "{\"kind\":\"hold\"}";
    case GroupOrder::Retreat: return "{\"kind\":\"retreat\"}";
    case GroupOrder::Screen: { const Ship* t = w.ship(o.target); return "{\"kind\":\"screen\",\"target\":" + (t ? quote(t->callsign) : std::string("null")) + "}"; }
    default: return "{\"kind\":\"none\"}";
    }
}
} // namespace

// ---------------------------------------------------------------- side view
std::string sideViewJson(const World& w, int side, Rank rank, int flagship) {
    const SideState& sd = w.sides[size_t(side)];
    std::string o = "{\"t\":" + num(w.time(), 0) + ",\"side\":" + std::to_string(side) + ",\"side_name\":" + quote(sd.name)
        + ",\"rank\":" + quote(lowerS(rankTitle(rank)))
        + ",\"commander\":{\"name\":" + quote(sd.cmdName) + ",\"temperament\":" + quote(sd.cmdTemper.empty() ? "balanced" : sd.cmdTemper)
        + ",\"grade\":" + quote(w.db().tuning.gradeName(sd.cmdSkill)) + "}";
    // own ships
    o += ",\"ships\":[";
    bool first = true;
    for (auto& s : w.ships) {
        if (s.side != side || !s.alive()) continue;
        const Group* g = w.group(s.unit);
        Selection sel; sel.ships = {s.id};
        bool mine = commandsShip(w, s, rank, flagship);
        o += std::string(first ? "" : ",") + "{\"id\":" + std::to_string(s.id) + ",\"callsign\":" + quote(s.callsign) + ",\"hull_number\":" + quote(hullNumber(w, s.id))
           + ",\"name\":" + quote(s.name) + ",\"class\":" + quote(s.cls->key) + ",\"class_name\":" + quote(s.cls->name) + ",\"type\":" + quote(s.cls->abbrev)
           + ",\"pos\":" + pt(s.pos) + ",\"heading\":" + num(s.heading, 1) + ",\"speed_kmh\":" + num(s.speed, 1) + ",\"speed_set\":" + quote(speedName(s.speedSet))
           + ",\"hull\":" + num(s.cls->hull > 0 ? s.hull / s.cls->hull : 1, 3) + ",\"shield\":" + num(s.cls->shield > 0 ? s.shield / s.cls->shield : 0, 3)
           + ",\"cloaked\":" + (s.cloaked ? "true" : "false") + ",\"order\":" + shipOrderJson(w, side, s) + ",\"intent\":" + quote(s.intent)
           + ",\"group\":" + (g ? std::to_string(g->id) : std::string("null")) + ",\"group_name\":" + (g ? quote("TU " + g->number + " " + g->name) : std::string("null"))
           + ",\"role\":" + quote(roleLabel(Role(s.role))) + ",\"commanded\":" + (mine ? "true" : "false")
           + ",\"orders\":" + (mine ? menuJson(menuFor(w, side, sel, rank)) : std::string("[]")) + "}";
        first = false;
    }
    // task force, groups and units
    o += "],\"groups\":[";
    first = true;
    for (auto& g : w.groups) {
        if (!g.alive || g.side != side) continue;
        auto members = w.membersOf(g.id);
        if (members.empty()) continue;
        bool mine = true; for (int id : members) if (const Ship* s = w.ship(id)) if (!commandsShip(w, *s, rank, flagship)) mine = false;
        Selection sel; sel.group = g.id;
        std::string ids; for (int id : members) ids += (ids.empty() ? "" : ",") + std::to_string(id);
        const Ship* ld = w.ship(g.leader);
        o += std::string(first ? "" : ",") + "{\"id\":" + std::to_string(g.id) + ",\"level\":" + quote(groupLevelName(g.level)) + ",\"number\":" + quote(g.number)
           + ",\"name\":" + quote(g.name) + ",\"parent\":" + (g.parent >= 0 ? std::to_string(g.parent) : std::string("null"))
           + ",\"leader\":" + (ld ? quote(ld->callsign) : std::string("null")) + ",\"ships\":[" + ids + "],\"contents\":" + quote(w.contents(g.id))
           + ",\"order\":" + groupOrderJson(w, side, g) + ",\"intent\":" + quote(g.intent) + ",\"commanded\":" + (mine ? "true" : "false")
           + ",\"orders\":" + (mine ? menuJson(menuFor(w, side, sel, rank)) : std::string("[]")) + "}";
        first = false;
    }
    // own squadrons in the air
    o += "],\"squadrons\":[";
    first = true;
    for (auto& q : w.squads) {
        if (q.side != side || !q.alive()) continue;
        const Ship* home = w.ship(q.home);
        std::string tgt = "null";
        if (q.target >= 0) { const Contact* c = w.contact(side, q.target); if (c) tgt = quote(c->desig); }
        o += std::string(first ? "" : ",") + "{\"id\":" + std::to_string(q.id) + ",\"callsign\":" + quote(q.callsign) + ",\"craft\":" + quote(q.cls->key)
           + ",\"count\":" + std::to_string(q.count) + ",\"home\":" + (home ? quote(home->callsign) : std::string("null")) + ",\"mission\":" + quote(missionName(q.mission))
           + ",\"target\":" + tgt + ",\"pos\":" + pt(q.pos) + ",\"heading\":" + num(q.heading, 1) + "}";
        first = false;
    }
    // contacts: only what this side's crews have found (World::view keeps the fog of war)
    o += "],\"contacts\":[";
    first = true;
    for (auto& v : w.view(side)) {
        if (v.own) continue;
        const Contact* c = w.contact(side, v.id);
        std::string cls = "null";
        if (!v.classKey.empty()) { if (const ShipClass* sc = w.db().ship(v.classKey)) cls = quote(sc->abbrev); else if (const CraftClass* cc = w.db().craft(v.classKey)) cls = quote(cc->name); }
        o += std::string(first ? "" : ",") + "{\"designation\":" + quote(v.desig) + ",\"kind\":" + quote(kindName(v.kind)) + ",\"quality\":" + quote(levelName(v.level))
           + ",\"pos\":" + pt(v.pos) + ",\"error_spans\":" + num(v.errorKm / SPAN_KM) + ",\"heading\":" + num(v.heading, 1) + ",\"class\":" + cls
           + ",\"count\":" + std::to_string(v.count) + ",\"last_seen\":" + num(c ? c->lastSeen : -1, 0) + ",\"lost\":" + (v.lost ? "true" : "false") + "}";
        first = false;
    }
    return o + "]}";
}

// ---------------------------------------------------------------- orders
std::string orderFromJson(World& w, int side, const std::string& text, Rank rank, AIController* crews) {
    auto bad = [](const std::string& why) { return "{\"ok\":false,\"reason\":" + quote(why) + "}"; };
    std::map<std::string, json::Value> m; std::string err;
    if (!json::parseFlat(text, m, err)) return bad(err);
    auto sv = [&](const char* k) -> std::string { auto it = m.find(k); if (it == m.end()) return ""; if (it->second.kind == json::Value::Str) return it->second.str;
        if (it->second.kind == json::Value::Num) { double d = it->second.num; if (d == std::floor(d)) return std::to_string(long(d)); return num(d, 6); } return ""; };
    auto nv = [&](const char* k, double& out) { auto it = m.find(k); if (it == m.end()) return false; if (it->second.kind == json::Value::Num) { out = it->second.num; return true; }
        if (it->second.kind == json::Value::Str) { char* e; out = std::strtod(it->second.str.c_str(), &e); return *e == 0 && !it->second.str.empty(); } return false; };
    std::string verb = lowerS(sv("verb")), unitS = sv("unit"), targetS = sv("target"), arg = lowerS(sv("arg")), intent = sv("intent");
    if (verb.empty()) return bad("no verb");
    if (verb == "goto") verb = "move"; if (verb == "engage") verb = "attack"; if (verb == "follow") verb = "screen"; if (verb == "torpedo") verb = "torp";
    const int flagship = crews ? crews->flagship : -1;
    const size_t mark = w.orderLog.size();
    const double now = w.time();
    const char* who = rankTitle(rank);

    // ---- resolving names
    auto ownShip = [&](const std::string& n) -> Ship* {
        if (n.empty()) return nullptr;
        for (auto& s : w.ships) if (s.side == side && lowerS(s.callsign) == lowerS(n)) return &s;
        char* e; long id = std::strtol(n.c_str(), &e, 10); if (*e == 0) if (Ship* s = w.ship(int(id))) if (s->side == side) return s;
        return nullptr;
    };
    auto contactId = [&](const std::string& n) -> int {
        int id = w.contactByDesig(side, n); if (id >= 0) return id;
        char* e; long x = std::strtol(n.c_str(), &e, 10); if (*e == 0 && !n.empty() && w.contact(side, int(x))) return int(x);
        return -1;
    };
    auto findGroup = [&](const std::string& n) -> Group* {
        if (n.empty() || ownShip(n)) return nullptr;   // a ship's callsign wins, as in the console
        if (Group* g = w.groupByName(side, n)) return g;
        char* e; long id = std::strtol(n.c_str(), &e, 10); if (*e == 0) if (Group* g = w.group(int(id))) if (g->side == side && g->alive) return g;
        return nullptr;
    };
    auto shipsOf = [&](const std::string& spec, std::vector<Ship*>& out, std::string& why) {
        std::stringstream ss(spec); std::string cs;
        while (std::getline(ss, cs, ',')) {
            if (cs == "all") { for (auto& s : w.ships) if (s.side == side && s.alive() && commandsShip(w, s, rank, flagship)) out.push_back(&s); continue; }
            Ship* s = ownShip(cs);
            if (!s) { why = "no ship called '" + cs + "' in your fleet"; return false; }
            if (!commandsShip(w, *s, rank, flagship)) { why = s->name + ": \"That order would have to come down from the flagship, " + std::string(who) + ".\" (outside your command)"; return false; }
            out.push_back(s);
        }
        if (out.empty()) { why = "which ship?"; return false; }
        return true;
    };
    std::vector<std::string> notes;   // crews' own words (adaptations, per-ship refusals)
    auto finish = [&](bool anyOk, const std::string& failWhy) {
        if (!anyOk) return bad(failWhy.empty() ? "not carried out" : failWhy);
        std::string r = "{\"ok\":true";
        if (!intent.empty() && w.orderLog.size() > mark) { std::string e = w.noteIntent(intent, mark); if (e.empty()) r += ",\"intent\":" + quote(intent); }
        r += ",\"orders_logged\":" + std::to_string(w.orderLog.size() - mark);
        if (!notes.empty()) { r += ",\"notes\":["; for (size_t i = 0; i < notes.size(); ++i) r += (i ? "," : "") + quote(notes[i]); r += "]"; }
        return r + "}";
    };
    auto manual = [&](const std::vector<Ship*>& us) { if (crews) for (auto s : us) crews->manualOrder(s->id, now); };
    // per ship: run fn, collect refusals; ok if any ship took it
    auto each = [&](std::vector<Ship*>& us, auto fn) {
        bool any = false; std::string why;
        for (auto s : us) { std::string e = fn(s); if (e.empty()) any = true; else { why = s->callsign + ": " + e; notes.push_back(why); } }
        manual(us);
        return finish(any, why);
    };
    // crews weigh a direct order first: aye, adapt (with what they'll do instead) or refuse (with why)
    auto vet = [&](std::vector<Ship*>& us, OrderKind k, int target, std::vector<Ship*>& adapted, std::string& lastRefusal) {
        std::vector<Ship*> keep;
        for (auto s : us) {
            CrewAnswer a = w.assess(s->id, k, target);
            if (a.verdict == Verdict::Refused) { lastRefusal = s->callsign + " (" + s->name + "): " + a.reason; notes.push_back(lastRefusal); continue; }
            if (a.verdict == Verdict::Adapted) { notes.push_back(s->callsign + " (" + s->name + "): " + a.reason); adapted.push_back(s); }
            keep.push_back(s);
        }
        us = keep;
    };
    double x = 0, y = 0; bool haveXY = nv("x", x) && nv("y", y);

    // ---- joint orders to a task unit, task group or the force
    if (verb == "move" || verb == "stop" || verb == "hold" || verb == "attack" || verb == "retreat" || verb == "screen") {
        if (Group* g = findGroup(unitS)) {
            GroupOrder o;
            if (verb == "move") { if (!haveXY) return bad("move needs x and y (spans)"); o.kind = GroupOrder::Move; o.dest = Vec2(x * SPAN_KM, y * SPAN_KM); }
            else if (verb == "stop" || verb == "hold") o.kind = GroupOrder::Hold;
            else if (verb == "retreat") o.kind = GroupOrder::Retreat;
            else if (verb == "attack") { o.kind = GroupOrder::Attack; o.target = contactId(targetS); if (o.target < 0) return bad("No contact " + targetS + " on the plot."); }
            else { Ship* t = ownShip(targetS); if (!t) return bad("no ship called '" + targetS + "' in your fleet"); o.kind = GroupOrder::Screen; o.target = t->id; }
            std::vector<int> members = w.membersOf(g->id);
            if (members.empty()) return bad(g->name + " has no ships left.");
            if (o.kind == GroupOrder::Attack) { const Contact* c = w.contact(side, o.target); if (c && c->kind != ObjKind::Ship)
                return bad(g->name + ": \"Ships can't chase aircraft, sir. Our AA engages anything that comes in range. Give us a ship to attack, or tell a carrier to cover us.\""); }
            for (int id : members) if (const Ship* s = w.ship(id)) if (!commandsShip(w, *s, rank, flagship))
                return bad(std::string("That's beyond your command, ") + who + ". " + g->name + " answers to the admiral.");
            std::string e = w.orderGroup(g->id, o);
            if (!e.empty()) return bad(g->name + ": " + e);
            if (crews) for (int id : members) crews->clearManual(id);
            return finish(true, "");
        }
    }
    // ---- squadrons: the admiral reaching past the carrier
    if (verb == "override") {
        if (rank < Rank::Admiral) return bad(std::string("Only the admiral can go around a carrier captain, ") + who + ".");
        Squadron* q = nullptr;
        for (auto& s : w.squads) if (s.side == side && s.alive() && lowerS(s.callsign) == lowerS(unitS)) q = &s;
        if (!q) { char* e; long id = std::strtol(unitS.c_str(), &e, 10); if (*e == 0 && !unitS.empty()) if (Squadron* s = w.squad(int(id))) if (s->side == side && s->alive()) q = s; }
        if (!q) return bad("No squadron called '" + unitS + "' aloft.");
        AirTask t; int target = -1;
        if (arg == "recall") t = AirTask::Recall;
        else if (arg == "strike") { t = AirTask::Strike; target = contactId(targetS); if (target < 0) return bad("No contact " + targetS + " on the plot."); }
        else if (arg == "cover") { t = AirTask::Cover; Ship* s = ownShip(targetS); if (!s) return bad("Cover which ship?"); target = s->id; }
        else return bad("Override with recall, strike or cover.");
        bool obeyed = false;
        std::string e = w.orderOverride(q->id, t, target, obeyed);
        if (!e.empty()) return bad(e);
        notes.push_back(obeyed ? "the wing obeyed" : "the wing carried on with the carrier's orders");
        return finish(true, "");
    }
    // ---- unit organization
    if (verb.rfind("group", 0) == 0) {
        if (rank == Rank::Captain) return bad("You command one ship, Captain. Task units are the commodore's business.");
        std::string v = verb.size() > 6 ? verb.substr(6) : arg;
        std::string why;
        if (v == "form") { std::vector<Ship*> us; if (!shipsOf(unitS, us, why)) return bad(why); std::vector<int> ids; for (auto s : us) ids.push_back(s->id);
            std::string e = w.groupForm(side, ids); return e.empty() ? finish(true, "") : bad(e); }
        if (v == "remove") { std::vector<Ship*> us; if (!shipsOf(unitS, us, why)) return bad(why); std::string e = w.groupRemove(us[0]->id); return e.empty() ? finish(true, "") : bad(e); }
        Group* g = w.groupByName(side, unitS);
        if (!g) { char* e; long id = std::strtol(unitS.c_str(), &e, 10); if (*e == 0 && !unitS.empty()) g = w.group(int(id)); }
        if (!g || g->side != side || g->level != GroupLevel::Unit) return bad("No task unit called '" + unitS + "'.");
        if (v == "disband") { std::string e = w.groupDisband(g->id); return e.empty() ? finish(true, "") : bad(e); }
        std::vector<Ship*> us; if (!shipsOf(targetS, us, why)) return bad(why);
        if (v == "add") { std::string e = w.groupAdd(g->id, us[0]->id); return e.empty() ? finish(true, "") : bad(e); }
        if (v == "leader") { std::string e = w.groupLeader(g->id, us[0]->id); return e.empty() ? finish(true, "") : bad(e); }
        return bad("group form|add|remove|leader|disband");
    }
    // ---- ship orders
    std::vector<Ship*> us; std::string why;
    if (!shipsOf(unitS, us, why)) return bad(why);
    if (verb == "move") {
        if (!haveXY) return bad("move needs x and y (spans)");
        Vec2 p(x * SPAN_KM, y * SPAN_KM); std::vector<Ship*> ad; std::string ref;
        vet(us, OrderKind::Move, -1, ad, ref);
        if (us.empty()) return bad(ref);
        for (auto s : ad) w.orderEvade(s->id, true);
        return each(us, [&](Ship* s) { return w.orderMove(s->id, p); });
    }
    if (verb == "head" || verb == "heading") { double d; if (!nv("arg", d)) return bad("head needs arg = degrees"); return each(us, [&](Ship* s) { return w.orderHeading(s->id, d); }); }
    if (verb == "speed") { SpeedSet sp = arg == "stop" ? SpeedSet::Stop : arg == "quiet" ? SpeedSet::Quiet : arg == "flank" ? SpeedSet::Flank : SpeedSet::Cruise; return each(us, [&](Ship* s) { return w.orderSpeed(s->id, sp); }); }
    if (verb == "stop" || verb == "hold") {
        std::vector<Ship*> ad; std::string ref; vet(us, OrderKind::Stop, -1, ad, ref);
        if (us.empty()) return bad(ref);
        return each(us, [&](Ship* s) { if (std::find(ad.begin(), ad.end(), s) != ad.end()) { w.orderSpeed(s->id, SpeedSet::Quiet); return w.orderEvade(s->id, true); } return w.orderStop(s->id); });
    }
    if (verb == "screen") {
        Ship* ld = ownShip(targetS); if (!ld) return bad("no ship called '" + targetS + "' in your fleet");
        double d; double km = nv("dist", d) ? d * SPAN_KM : 3;
        return each(us, [&](Ship* s) { return w.orderFollow(s->id, ld->id, km); });
    }
    if (verb == "attack") {
        int t = contactId(targetS); if (t < 0) return bad("No contact " + targetS + " on the plot.");
        if (const Contact* c = w.contact(side, t)) if (c->kind != ObjKind::Ship) return bad("Exec: \"Ships can't chase aircraft, sir. Our AA engages anything in range. For fighters, tell a carrier to cover us.\"");
        std::vector<Ship*> ad; std::string ref; vet(us, OrderKind::Attack, t, ad, ref);
        if (us.empty()) return bad(ref);
        return each(us, [&](Ship* s) { return w.orderAttack(s->id, t); });
    }
    if (verb == "retreat") return each(us, [&](Ship* s) { return w.orderRetreat(s->id); });
    if (verb == "fire") { FireMode fm = arg == "hold" ? FireMode::Hold : arg == "return" ? FireMode::Return : FireMode::Free; return each(us, [&](Ship* s) { return w.orderFire(s->id, fm); }); }
    if (verb == "ammo") { AmmoPick a = arg == "ap" ? AmmoPick::AP : arg == "he" ? AmmoPick::HE : AmmoPick::Auto; return each(us, [&](Ship* s) { return w.orderAmmo(s->id, a); }); }
    if (verb == "evade") { bool on = arg != "off"; return each(us, [&](Ship* s) { return w.orderEvade(s->id, on); }); }
    if (verb == "ping") return each(us, [&](Ship* s) { return w.orderPing(s->id); });
    if (verb == "cloak") { bool on = arg != "off"; return each(us, [&](Ship* s) { return w.orderCloak(s->id, on); }); }
    if (verb == "jump") return each(us, [&](Ship* s) { return w.orderJump(s->id); });
    if (verb == "torp") {
        int t = contactId(targetS); if (t < 0) return bad("No contact " + targetS + " on the plot.");
        double n = 0; nv("n", n);
        return each(us, [&](Ship* s) { return w.orderTorps(s->id, t, int(n)); });
    }
    if (verb == "cover" || verb == "strike" || verb == "scout" || verb == "recall") {
        bool any = false; std::string last;
        for (auto cv : us) {
            if (cv->cls->bays <= 0) { last = cv->name + ": \"We've no flight deck, sir. Did you mean a carrier?\""; notes.push_back(last); continue; }
            std::string e;
            if (verb == "cover") { int guard = cv->id; if (!targetS.empty()) { Ship* g = ownShip(targetS); if (!g) return bad("no ship called '" + targetS + "' in your fleet"); guard = g->id; }
                e = w.orderAirTask(cv->id, AirTask::Cover, guard, {}); }
            else if (verb == "strike") { int t = contactId(targetS); if (t < 0) return bad("No contact " + targetS + " on the plot."); e = w.orderAirTask(cv->id, AirTask::Strike, t, {}); }
            else if (verb == "scout") { if (!haveXY) return bad("scout needs x and y (spans)"); e = w.orderAirTask(cv->id, AirTask::Scout, -1, Vec2(x * SPAN_KM, y * SPAN_KM)); }
            else e = w.orderAirTask(cv->id, AirTask::Recall, -1, {});
            if (e.empty()) any = true; else { last = cv->callsign + " air boss: " + e; notes.push_back(last); }
        }
        return finish(any, last);
    }
    if (verb == "role") {
        Role r; int cover = -1;
        if (arg == "auto") r = Role::Auto; else if (arg == "gunfire" || arg == "guns") r = Role::Gunfire; else if (arg == "torpedo" || arg == "torp") r = Role::TorpedoRun;
        else if (arg == "cover") { r = Role::Cover; if (!targetS.empty()) { Ship* c = ownShip(targetS); if (!c) return bad("no ship called '" + targetS + "' in your fleet"); cover = c->id; } }
        else if (arg == "screen") r = Role::Screen; else if (arg == "spotter") r = Role::Spotter; else if (arg == "reserve") r = Role::Reserve; else if (arg == "hold") r = Role::HoldStill;
        else return bad("No such role. Roles: auto, gunfire, torpedo, cover, screen, spotter, reserve, hold.");
        bool any = false; std::string last;
        for (auto s : us) { std::string e = w.setRole(s->id, r, cover); if (e.empty()) any = true; else { last = s->callsign + ": " + e; notes.push_back(last); } }
        return finish(any, last);
    }
    return bad("unknown verb '" + verb + "'");
}

} // namespace sf
