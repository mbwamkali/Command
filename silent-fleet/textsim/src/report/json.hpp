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
}

} // namespace sf
