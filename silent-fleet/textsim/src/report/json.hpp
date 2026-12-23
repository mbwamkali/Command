// One side's picture and orders as JSON: the message format the engine service will speak (Unreal, a web table,
// scripts, other tools). Self-contained: a small writer and a flat parser, no outside libraries.
//
//   sideViewJson(world, side, rank)  -> {"t":..,"side":..,"commander":{..},"ships":[..],"groups":[..],
//                                        "squadrons":[..],"contacts":[..]}
//     ships carry their legal orders from menuFor; contacts are only what the side's crews have found.
//   orderFromJson(world, side, json) -> {"ok":true,...} or {"ok":false,"reason":"..."}
//     one order: {"verb":"attack","unit":"bb1","target":"K3","x":..,"y":..,"arg":"..","n":..,"dist":..,"intent":".."}
//     verbs are the menu's (move, screen, hold, attack, torp, fire, cover, strike, group add, role, override...);
//     unit is a ship callsign, a comma list of them, a task unit or group (name or number), a squadron callsign
//     (override) or a numeric id. Positions are in spans, as in the console. The order goes through the same checks
//     as a typed order (crews may adapt or refuse, with their reason) and is logged for replays.
#pragma once
#include "sf/menu.hpp"
#include "sf/world.hpp"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sf {

class AIController;

std::string sideViewJson(const World& w, int side, Rank rank, int flagship = -1);
// crews: the side's AIController, so ordered ships are left alone by their captains for a while (as typed orders are)
// and the rank check knows the flagship. May be null.
std::string orderFromJson(World& w, int side, const std::string& json, Rank rank = Rank::Admiral, AIController* crews = nullptr);

namespace json {
std::string quote(const std::string& s);           // "..." with escapes
// A flat object {"k": "v" | number | true | false | null}. Nested objects or arrays are an error.
struct Value { enum Kind { Null, Bool, Num, Str } kind = Null; double num = 0; bool b = false; std::string str; };
bool parseFlat(const std::string& text, std::map<std::string, Value>& out, std::string& err);

// Any JSON (objects and arrays too), for the service's bigger messages (table frames, menus). 2026-12-23.
struct Node {
    enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
    double num = 0; bool b = false; std::string str;
    std::vector<Node> arr;
    std::vector<std::pair<std::string, Node>> obj;   // in file order
    const Node* get(const std::string& k) const;     // object member or null
    double n(const std::string& k, double d = 0) const;
    std::string s(const std::string& k, const std::string& d = "") const;
    bool flag(const std::string& k, bool d = false) const;
};
bool parse(const std::string& text, Node& out, std::string& err);
std::string exact(double v);   // shortest text that reads back to the same double
}

} // namespace sf
