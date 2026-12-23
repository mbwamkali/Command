#include "sf/menu.hpp"
#include <algorithm>

namespace sf {

std::vector<MenuItem> menuFor(const World& w, int side, const Selection& sel, Rank rank) {
    std::vector<MenuItem> m;
    auto add = [&](const char* cat, const char* label, const char* verb, const char* arg = "", TargetKind t = TargetKind::None) { m.push_back({cat, label, verb, arg, t}); };
    bool haveContacts = false;
    for (auto& [id, c] : w.sides[side].contacts) if (!c.gone && c.kind == ObjKind::Ship) haveContacts = true;

    if (sel.squad >= 0) { // reaching past the carrier to one wing
        if (rank < Rank::Admiral) return m;
        add("Override", "Disregard your orders and return to the carrier", "override", "recall");
        if (haveContacts) add("Override", "Disregard your orders and strike a contact", "override", "strike", TargetKind::Contact);
        add("Override", "Disregard your orders and cover a ship", "override", "cover", TargetKind::OwnShip);
        return m;
    }
    std::vector<const Ship*> ss;
    if (sel.group >= 0) { for (int id : w.membersOf(sel.group)) ss.push_back(w.ship(id)); }
    else for (int id : sel.ships) if (auto s = w.ship(id)) if (s->alive()) ss.push_back(s);
    if (ss.empty()) return m;
    bool isGroup = sel.group >= 0;
    bool guns = false, torps = false, bays = false, ping = false, cloak = false;
    for (auto s : ss) {
        guns |= s->cls->gun.present() && s->salvosLeft > 0; torps |= s->torpsLeft > 0; bays |= s->cls->bays > 0 && s->comp[size_t(Comp::Bays)] != CompState::Destroyed;
        ping |= s->cls->ping_km > 0; cloak |= s->cls->can_cloak;
    }
    // Move
    add("Move", "Go to a point", "move", "", TargetKind::Point);
    add("Move", "Screen or follow a ship", "screen", "", TargetKind::OwnShip);
    add("Move", "Hold station", isGroup ? "hold" : "stop");
    if (!isGroup) {
        add("Move", "Speed: quiet", "speed", "quiet"); add("Move", "Speed: cruise", "speed", "cruise"); add("Move", "Speed: flank", "speed", "flank");
        add("Move", "Evade (weave)", "evade");
    }
    add("Move", "Retreat", "retreat");
    // Attack
    if (haveContacts && (guns || torps || isGroup)) add("Attack", isGroup ? "Joint attack on a contact" : "Engage a contact", "attack", "", TargetKind::Contact);
    if (haveContacts && torps && !isGroup) add("Attack", "Torpedo attack", "torp", "", TargetKind::Contact);
    if (guns) {
        add("Attack", "Weapons free", "fire", "free"); add("Attack", "Return fire only", "fire", "return"); add("Attack", "Hold fire", "fire", "hold");
        add("Attack", "Rounds: crew's choice", "ammo", "auto"); add("Attack", "Rounds: armour-piercing", "ammo", "ap"); add("Attack", "Rounds: high explosive", "ammo", "he");
    }
    // Air: you give the carrier a job; it picks what to launch
    if (bays) {
        add("Air", "Keep air cover over a ship", "cover", "", TargetKind::OwnShip);
        if (haveContacts) add("Air", "Strike a contact", "strike", "", TargetKind::Contact);
        add("Air", "Scout an area", "scout", "", TargetKind::Point);
        add("Air", "Recall all aircraft", "recall");
    }
    // Sensors and stealth
    if (ping) add("Sensors and stealth", "Active ping", "ping");
    if (cloak) { add("Sensors and stealth", "Cloak on", "cloak", "on"); add("Sensors and stealth", "Cloak off", "cloak", "off"); }
    // Supply and repair: only once the fleet has support ships (none in this version), so nothing is listed.
    // Groups
    const Group* sg = isGroup ? w.group(sel.group) : nullptr;
    if (rank == Rank::Captain) {
        // a ship's captain sails in a unit but doesn't organize it
    } else if (sg && sg->level != GroupLevel::Unit) {
        // task groups and the force take joint orders only; edit their units one by one
    } else if (isGroup) {
        add("Groups", "Add a ship to this unit", "group add", "", TargetKind::OwnShip);
        add("Groups", "Change the leader", "group leader", "", TargetKind::Member);
        add("Groups", "Disband the unit", "group disband");
    } else if (ss.size() > 1) {
        add("Groups", "Form a task unit", "group form");
    } else {
        const Ship* s = ss.front();
        if (s->unit >= 0) {
            add("Groups", "Role: captain's choice", "role", "auto");
            if (guns) add("Groups", "Role: gunfire support", "role", "gunfire");
            if (torps) add("Groups", "Role: torpedo run", "role", "torpedo");
            add("Groups", "Role: cover another ship", "role", "cover", TargetKind::Member);
            add("Groups", "Role: screen", "role", "screen");
            add("Groups", "Role: spotter", "role", "spotter");
            add("Groups", "Role: reserve", "role", "reserve");
            add("Groups", "Role: hold still", "role", "hold");
            add("Groups", "Leave the unit", "group remove");
        }
    }
    add("Jump", "Charge the jump drive and leave", "jump");
    return m;
}

std::vector<std::string> menuCategories(const std::vector<MenuItem>& items) {
    std::vector<std::string> c;
    for (auto& i : items) if (std::find(c.begin(), c.end(), i.category) == c.end()) c.push_back(i.category);
    return c;
}

} // namespace sf
