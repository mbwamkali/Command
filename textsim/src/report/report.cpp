#include "report.hpp"
#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace sf {

std::string fmt(const char* f, ...) {
    char buf[1024]; va_list ap; va_start(ap, f); vsnprintf(buf, sizeof buf, f, ap); va_end(ap); return buf;
}
std::string lowerStr(std::string s) { std::transform(s.begin(), s.end(), s.begin(), ::tolower); return s; }
std::string spansStr(double km) { return fmt(km < 100 ? "%.1f" : "%.0f", km / SPAN_KM); }

namespace {
std::string lower(std::string s) { return lowerStr(std::move(s)); }
std::string spans(double km) { return spansStr(km); }
const char* sizeWord(Tier t) {
    switch (t) { case Tier::Titan: return "titan-size contact"; case Tier::Capital: return "capital-size contact";
    case Tier::Cruiser: case Tier::Auxiliary: return "cruiser-size contact"; case Tier::Destroyer: return "destroyer-size contact";
    default: return "small contact"; }
}
std::string plural(const CraftClass* c, int n) { std::string s = lower(c->name); return n == 1 ? s : s + "s"; }
int pick(double t, int a, int n) { return int((uint64_t(t * 7.0) + uint64_t(a + 3) * 2654435761u) % uint64_t(n)); }
}

std::string hullNumber(const World& w, int shipId) {
    const Ship* s = w.ship(shipId); if (!s) return "";
    // numbered by type within the side, in setup order, so the same scenario always gives the same numbers
    int n = 0;
    for (auto& o : w.ships) { if (o.side == s->side && o.cls->abbrev == s->cls->abbrev) ++n; if (o.id == shipId) break; }
    return s->cls->abbrev + "-" + std::to_string(n);
}

const char* chatterName(Chatter c) { return c == Chatter::Key ? "key" : c == Chatter::Terse ? "terse" : "full"; }
bool chatterFromName(const std::string& n, Chatter& out) {
    std::string l = lowerStr(n);
    if (l == "full") out = Chatter::Full; else if (l == "key") out = Chatter::Key; else if (l == "terse") out = Chatter::Terse; else return false;
    return true;
}

bool Reporter::staffLine(const Event& e, std::string& who, std::string& msg) const {
    if (e.text.empty() || e.text[0] != '@') return false;
    std::string moment, fallback; std::map<std::string, std::string> vars;
    size_t h = e.text.find("|#"); fallback = h == std::string::npos ? "" : e.text.substr(h + 2);
    std::string head = e.text.substr(1, h == std::string::npos ? std::string::npos : h - 1);
    size_t a = 0; bool first = true;
    while (a <= head.size()) {
        size_t b = head.find('|', a); std::string part = head.substr(a, b == std::string::npos ? std::string::npos : b - a);
        if (first) moment = part; else if (auto q = part.find('='); q != std::string::npos) vars[part.substr(0, q)] = part.substr(q + 1);
        first = false; if (b == std::string::npos) break; a = b + 1;
    }
    who = moment == "hunch_doubt" || moment == "hunch_read" ? "Intelligence" : "XO";
    msg = crewLine(moment, -1, vars, fallback);
    return true;
}

std::string Reporter::crewLine(const std::string& moment, int speakerId, const std::map<std::string, std::string>& vars, const std::string& fallback) const {
    if (!lines) return fallback;
    LineSpeaker who;
    if (const Ship* s = w_.ship(speakerId)) { who.morale = s->morale; who.skill = s->skill; if (s->side >= 0 && s->side < int(w_.sides.size())) who.faction = w_.sides[s->side].name; }
    else if (const Squadron* q = w_.squad(speakerId)) { who.skill = q->skill; if (q->side >= 0 && q->side < int(w_.sides.size())) who.faction = w_.sides[q->side].name; }
    else if (side_ >= 0 && side_ < int(w_.sides.size())) { who.faction = w_.sides[side_].name; who.skill = w_.sides[side_].cmdSkill; }   // the staff speak at the commander's grade
    auto fit = lines->fitting(moment, who);
    if (fit.empty()) return fallback;
    auto key = std::make_pair(moment, speakerId);
    auto last = lastLine_.find(key);
    if (fit.size() > 1 && last != lastLine_.end()) fit.erase(std::remove(fit.begin(), fit.end(), last->second), fit.end());
    const std::string* pick = fit[size_t(rng_.below(int(fit.size())))];
    lastLine_[key] = pick;
    return fillLine(*pick, vars);
}

int Reporter::firstShip() const {
    for (auto& s : w_.ships) if (s.side == side_ && s.alive()) return s.id;
    return -1;
}

std::string Reporter::clock(double t) const {
    int s = int(t); return fmt("%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
}

Vec2 Reporter::refPos(int actor) const {
    Vec2 p;
    if (actor >= 0 && w_.objPos(actor, p)) return p;
    if (auto f = w_.ship(flagship)) return f->pos;
    int fs = firstShip(); if (auto f = w_.ship(fs)) return f->pos;
    return {};
}

std::string Reporter::where(int fromObj, Vec2 p) const {
    // Every bearing and range in the feed is measured from the flagship, so reports line up.
    Vec2 o = refPos(-1);
    return fmt("bearing %03.0f, %s spans", bearingDeg(o, p), spans(dist(o, p)).c_str());
}

std::string Reporter::speaker(int id) const {
    if (auto s = w_.ship(id)) return s->name + " (" + s->cls->abbrev + ")";
    if (auto q = w_.squad(id)) return q->callsign + " lead";
    return "Fleet ops";
}

std::string Reporter::describe(int obj) const {
    const Contact* c = w_.contact(side_, obj);
    if (!c) return "an unseen enemy";
    if (c->kind == ObjKind::Ship) {
        const Ship* s = w_.ship(obj);
        const ShipClass* bc = s ? (c->cls ? c->cls : s->cls) : nullptr;   // the class the crews reported
        if (c->best >= ContactLevel::Identified && bc) return c->desig + " (" + lower(bc->name) + ")";
        if (c->best >= ContactLevel::Contact && bc) return c->desig + " (" + sizeWord(bc->tier) + ")";
        return c->desig + " (faint blip)";
    }
    if (c->kind == ObjKind::Air) {
        const Squadron* q = w_.squad(obj);
        if (c->best >= ContactLevel::Identified && q && q->count == 0) return c->desig + " (" + plural(q->cls, 2) + ")";
        if (c->best >= ContactLevel::Identified && q) return c->desig + " (" + std::to_string(q->count) + " " + plural(q->cls, q->count) + ")";
        return c->desig + " (bogeys)";
    }
    return "torpedoes";
}

std::string Reporter::format(const Event& e) const {
    if (chatter != Chatter::Full && e.prio < 2 && e.kind != Ev::BattleOver) return "";
    if (chatter == Chatter::Terse) { std::string t = terse(e); return t.empty() ? t : "[" + clock(e.t) + "] " + t; }
    std::string who = speaker(e.actor), msg;
    auto subj = [&]() { return describe(e.subject); };
    auto subjPos = [&]() { Vec2 p; const Contact* c = w_.contact(side_, e.subject); if (c) p = c->estPos; else w_.objPos(e.subject, p); return p; };
    int v = pick(e.t, e.actor, 3);
    switch (e.kind) {
    case Ev::NewContact:
        if (e.text == "air") {
            msg = fmt("Bogeys! %d flight%s, about %d craft, %s.", e.count, e.count > 1 ? "s" : "", int(e.value), where(e.actor, e.pos).c_str());
        } else {
            const char* lead[] = {"Enemy encountered!", "Contact!", "New radar contact."};
            msg = fmt("%s %s, %s.", lead[v], subj().c_str(), where(e.actor, e.pos).c_str());
        }
        break;
    case Ev::NewForce:
        msg = fmt("New force discovered: %d ships, %s. Designating them from %s.", e.count, where(e.actor, e.pos).c_str(), subj().c_str());
        break;
    case Ev::ContactIdentified: who = "Plot"; msg = fmt("Contact identified: %s.", subj().c_str()); break;
    case Ev::ContactLost: {
        who = "Radar";
        const Contact* c = w_.contact(side_, e.subject);
        const char* l[] = {"%s is missing from radar. Last seen %s.", "We've lost %s. Last known %s.", "%s has dropped off our scopes, last seen %s."};
        msg = fmt(l[v], subj().c_str(), c ? where(-1, c->estPos).c_str() : "?");
        break;
    }
    case Ev::ContactReacquired: who = "Radar"; msg = fmt("Reacquired %s, %s.", subj().c_str(), where(-1, subjPos()).c_str()); break;
    case Ev::ContactDestroyed:
        if (e.count) { const char* l[] = {"%s destroyed!", "Scratch %s!", "%s is breaking up. Good kill!"}; msg = fmt(l[v], subj().c_str()); }
        else msg = fmt("%s has gone silent. Looks destroyed.", subj().c_str());
        break;
    case Ev::Engaging: { const char* l[] = {"Engaging %s at %s spans.", "Opening fire on %s, range %s spans.", "Guns on %s, %s spans. Fire!"}; msg = fmt(l[v], subj().c_str(), spans(e.value).c_str()); break; }
    case Ev::UnderFire:
        msg = e.count > 0 ? std::string("We're taking hits!") : std::string(v == 0 ? "Shells landing around us! We're under fire." : "Splashes close aboard. Someone has our range.");
        break;
    case Ev::SalvoResult: msg = fmt("Salvo on %s: %d hit%s of %d.", subj().c_str(), e.count, e.count == 1 ? "" : "s", int(e.value)); break;
    case Ev::ShieldsDown: msg = e.subject < 0 ? std::string("Our shields are down!") : fmt("%s's shields are down!", subj().c_str()); break;
    case Ev::ShieldsRestored: msg = "Shields coming back up."; break;
    case Ev::Component:
        msg = e.value > 0 ? fmt("%s knocked out!", compName(Comp(e.count))) : fmt("%s damaged. Damage control is on it.", compName(Comp(e.count)));
        msg[0] = char(toupper(msg[0])); break;
    case Ev::Repaired: msg = fmt("Damage control reports %s back online.", compName(Comp(e.count))); break;
    case Ev::ShipLost: { who = "Fleet ops"; const Ship* s = w_.ship(e.actor); msg = s ? fmt("We've lost %s (%s)!", s->name.c_str(), lower(s->cls->name).c_str()) : "We've lost a ship!"; break; }
    case Ev::ShipHeavyDamage: msg = fmt("Hull at %.0f%%! We're badly hurt.", e.value * 100); break;
    case Ev::TorpsLaunched: msg = fmt("%d torpedo%s away at %s. Fish in the water.", e.count, e.count == 1 ? "" : "es", subj().c_str()); break;
    case Ev::TorpsInbound: msg = fmt("Torpedoes in the water! %d inbound, %s.", e.count, where(e.actor, e.pos).c_str()); break;
    case Ev::TorpHit:
        if (e.value > 0) msg = e.count > 1 ? fmt("%d torpedo hits on %s!", e.count, subj().c_str()) : fmt("Torpedo hit on %s!", subj().c_str());
        else msg = e.count > 1 ? fmt("%d torpedo hits! We've been hit hard!", e.count) : std::string("Torpedo hit! We've been hit!");
        break;
    case Ev::AirKills: { const char* l[] = {"Splash %d! Got %s.", "%d down from %s!", "Flak got %d of %s."}; msg = fmt(l[v], e.count, subj().c_str()); break; }
    case Ev::TorpsShotDown: msg = "Splashed a torpedo."; break;
    case Ev::SquadronLaunched: {
        const Squadron* q = w_.squad(e.actor);
        if (!q) break;
        who = speaker(q->home);
        msg = fmt("%s launched: %d %s on %s", q->callsign.c_str(), e.count, plural(q->cls, e.count).c_str(), missionName(q->mission));
        if (q->mission == Mission::Strike) msg += " against " + subj();
        msg += ".";
        break;
    }
    case Ev::SquadronOnTarget: msg = e.subject >= 0 ? fmt("On target, %s in sight soon. Beginning attack run.", subj().c_str()) : std::string("On station. Eyes open."); break;
    case Ev::StrikeReleased: {
        const Squadron* q = w_.squad(e.actor);
        msg = q && q->torpsEach > 0 ? fmt("Torpedoes away, %d fish on %s! Coming round for another pass.", e.count, subj().c_str())
                                    : fmt("Torpedoes away, %d fish on %s! Heading home.", e.count, subj().c_str());
        break;
    }
    case Ev::AirCombat: if (const Squadron* q = w_.squad(e.actor)) if (q->cls->role == CraftRole::Bomber || q->cls->role == CraftRole::HeavyBomber) { msg = "Fighters on us! Close up and keep going."; break; }
        msg = fmt("Tally ho! Engaging %s.", subj().c_str()); break;
    case Ev::SquadronDestroyed: {
        const Squadron* q = w_.squad(e.actor);
        who = "Air ops";
        msg = q ? (e.text.empty() ? fmt("We've lost %s, all %d craft.", q->callsign.c_str(), e.count) : fmt("%s %s and is lost.", q->callsign.c_str(), e.text.c_str())) : "Squadron lost.";
        break;
    }
    case Ev::SquadronLanded: { const Squadron* q = w_.squad(e.actor); const Ship* c = w_.ship(e.subject); who = c ? speaker(c->id) : "Air ops"; msg = fmt("Recovered %s, %d craft aboard.", q ? q->callsign.c_str() : "?", e.count); break; }
    case Ev::Bingo: msg = "Bingo fuel. Returning to the barn."; break;
    case Ev::TargetNotFound: msg = fmt("No sign of %s at the last position. Coming home.", subj().c_str()); break;
    case Ev::PingSent: msg = "Ping out! Everyone nearby knows where we are now."; break;
    case Ev::EnemyPing: who = "Sensors"; msg = fmt("Enemy active ping, %s. They're hunting.", where(-1, e.pos).c_str()); break;
    case Ev::CloakOn: msg = "Cloak engaged. Running silent."; break;
    case Ev::CloakOff: msg = e.count ? "Battery exhausted, cloak failed! We're visible!" : "Cloak down."; break;
    case Ev::BatteryLow: msg = "Cloak battery at ten minutes."; break;
    case Ev::JumpCharging: msg = fmt("Charging the jump drive, %.0f minutes. We can't manoeuvre until then.", e.value / 60); break;
    case Ev::JumpedOut: msg = e.actor >= 0 ? std::string("Jump complete. We're out of the fight.") : fmt("%s has jumped out.", subj().c_str()); if (e.actor < 0) who = "Sensors"; break;
    case Ev::JumpSignature: who = "Sensors"; msg = fmt("Jump exit burst, %s! %s mass came through.", where(-1, e.pos).c_str(), e.value >= 200 ? "Heavy" : "Light"); break;
    case Ev::Reinforcement: msg = "Jump complete, joining the fleet. Awaiting orders."; break;
    case Ev::AmmoLow: msg = fmt("%s magazines down to a quarter.", e.text.c_str()); msg[0] = char(toupper(msg[0])); break;
    case Ev::AmmoOut: msg = fmt("Out of %s!", e.text.c_str()); break;
    case Ev::OrderAck: msg = e.text + "."; msg[0] = char(toupper(msg[0])); break;
    case Ev::BattleOver: who = "*** "; msg = "Battle over: " + e.text + ". ***"; break;
    case Ev::Note: if (!staffLine(e, who, msg)) msg = e.text; break;
    case Ev::GroupReport: {
        msg = e.text; if (!msg.empty()) msg[0] = char(toupper(msg[0]));
        if (auto s = w_.ship(e.actor)) if (auto g = w_.group(s->unit)) if (msg.find(g->name) == std::string::npos) who = g->name + ", " + who;
        break;
    }
    case Ev::CrewReply: msg = e.text; break;
    case Ev::Override: {
        const Squadron* q = w_.squad(e.actor);
        const Ship* cv = q ? w_.ship(q->home) : nullptr;
        std::string wing = q ? q->callsign : "the wing";
        std::string job = e.text == "recall" ? "return to the carrier" : e.text == "strike" ? "strike " + subj() : "cover " + (w_.ship(e.subject) ? w_.ship(e.subject)->name : std::string("the fleet"));
        who = "Fleet ops";
        msg = "Admiral's direct order to " + wing + ": disregard the carrier and " + job + ". ";
        if (e.count) msg += wing + " lead: \"Wilco, Admiral.\"";
        else msg += wing + " lead: \"Say again? We're flying the carrier's orders.\" The wing carries on.";
        if (cv) msg += fmt(" %s captain: \"%s\"", cv->name.c_str(), e.value < 0.4 ? "With respect, Admiral, my pilots don't know whose orders to follow any more." : "Understood, Admiral. Noted.");
        if (cv) msg += fmt(" (%s crew morale now %.0f%%)", cv->name.c_str(), e.value * 100);
        break;
    }
    }
    if (msg.empty()) return "";
    // captain line banks: the same moment in a crew's own words (falls back to the line above)
    if (lines) {
        std::map<std::string, std::string> vars;
        auto pos = [&](Vec2 p) { Vec2 o = refPos(-1); vars["bearing"] = fmt("%03.0f", bearingDeg(o, p)); vars["range"] = spans(dist(o, p)) + " spans"; };
        std::string moment;
        switch (e.kind) {
        case Ev::CrewReply:
            if (e.count == int(Verdict::Refused)) moment = "refuse"; else if (e.count == int(Verdict::Adapted)) moment = "adapt";
            vars["reason"] = e.text; break;
        case Ev::NewContact: if (e.text != "air") { moment = "contact"; vars["target"] = subj(); pos(e.pos); } break;
        case Ev::ContactIdentified: moment = "identified"; vars["target"] = subj(); pos(subjPos()); break;
        case Ev::ShipLost: if (const Ship* s = w_.ship(e.actor)) { moment = "ship_lost"; vars["ship"] = s->name; } break;
        case Ev::AmmoLow: moment = "low_ammo"; vars["weapon"] = e.text; break;
        case Ev::TorpsInbound: moment = "torp_inbound"; vars["count"] = std::to_string(e.count); pos(e.pos); break;
        case Ev::UnderFire: moment = "under_attack"; break;
        default: break;
        }
        if (!moment.empty()) {
            if (auto s = w_.ship(e.actor)) vars["ship"] = vars.count("ship") ? vars["ship"] : s->name;
            // a ship lost is announced by fleet ops; everything else by the ship that saw or felt it
            msg = crewLine(moment, e.kind == Ev::ShipLost ? -1 : e.actor, vars, msg);
        }
    }
    return "[" + clock(e.t) + "] " + who + ": " + msg;
}

std::string Reporter::terse(const Event& e) const {
    if (e.prio < 2 && e.kind != Ev::BattleOver) return "";
    auto tag = [&](int id) -> std::string {
        if (w_.ship(id)) return hullNumber(w_, id);
        if (auto q = w_.squad(id)) return q->callsign;
        return "";
    };
    auto desig = [&](int obj) -> std::string { const Contact* c = w_.contact(side_, obj); return c ? c->desig : std::string("?"); };
    auto cls = [&](int obj) -> std::string {
        const Contact* c = w_.contact(side_, obj);
        if (c && c->best >= ContactLevel::Identified) { if (auto s = w_.ship(obj)) return (c->cls ? c->cls : s->cls)->abbrev; if (auto q = w_.squad(obj)) return q->cls->name; }
        return "";
    };
    auto at = [&](Vec2 p) { Vec2 o = refPos(-1); return fmt("%03.0f, %s spans", bearingDeg(o, p), spans(dist(o, p)).c_str()); };
    auto subjPos = [&]() { Vec2 p; const Contact* c = w_.contact(side_, e.subject); if (c) p = c->estPos; else w_.objPos(e.subject, p); return p; };
    std::string who = tag(e.actor); if (who.empty()) who = "Plot";
    std::string f;
    switch (e.kind) {
    case Ev::NewContact:
        f = e.text == "air" ? fmt("raid, %d flight%s, ~%d craft, %s", e.count, e.count == 1 ? "" : "s", int(e.value), at(e.pos).c_str())
                            : "new contact " + desig(e.subject) + ", " + at(e.pos);
        break;
    case Ev::NewForce: f = fmt("new force, %d ships, %s", e.count, at(e.pos).c_str()); break;
    case Ev::ContactIdentified: { std::string c = cls(e.subject); f = desig(e.subject) + " identified" + (c.empty() ? "" : " as " + c) + ", " + at(subjPos()); break; }
    case Ev::ContactLost: f = desig(e.subject) + " lost, last " + at(subjPos()); break;
    case Ev::ContactReacquired: f = desig(e.subject) + " reacquired, " + at(subjPos()); break;
    case Ev::ContactDestroyed: f = desig(e.subject) + (e.count ? " destroyed" : " silent, likely destroyed"); break;
    case Ev::Engaging: f = "engaging " + desig(e.subject) + ", " + spans(e.value) + " spans"; break;
    case Ev::UnderFire: f = e.count > 0 ? "hit" : "under fire"; break;
    case Ev::ShieldsDown: f = e.subject < 0 ? "shields down" : desig(e.subject) + " shields down"; break;
    case Ev::Component: f = std::string(compName(Comp(e.count))) + (e.value > 0 ? " destroyed" : " damaged"); break;
    case Ev::ShipLost: { const Ship* s = w_.ship(e.actor); who = "Fleet"; f = s ? hullNumber(w_, s->id) + " " + s->name + " lost" : "ship lost"; break; }
    case Ev::ShipHeavyDamage: f = fmt("hull %.0f%%", e.value * 100); break;
    case Ev::TorpsLaunched: f = fmt("%d torpedoes at %s", e.count, desig(e.subject).c_str()); break;
    case Ev::TorpsInbound: f = fmt("%d torpedoes inbound, %s", e.count, at(e.pos).c_str()); break;
    case Ev::TorpHit: f = e.value > 0 ? fmt("%d torpedo hit%s on %s", e.count, e.count == 1 ? "" : "s", desig(e.subject).c_str()) : fmt("%d torpedo hit%s taken", e.count, e.count == 1 ? "" : "s"); break;
    case Ev::SquadronLaunched: { const Squadron* q = w_.squad(e.actor); if (!q) return ""; who = tag(q->home).empty() ? who : tag(q->home);
        f = fmt("%s launched, %d %s, %s", q->callsign.c_str(), e.count, q->cls->name.c_str(), missionName(q->mission)); if (q->mission == Mission::Strike) f += " " + desig(e.subject); break; }
    case Ev::StrikeReleased: f = fmt("%d torpedoes released on %s", e.count, desig(e.subject).c_str()); break;
    case Ev::AirKills: f = fmt("%d down from %s", e.count, desig(e.subject).c_str()); break;
    case Ev::SquadronDestroyed: { const Squadron* q = w_.squad(e.actor); who = "Air"; f = (q ? q->callsign : std::string("squadron")) + " lost"; break; }
    case Ev::JumpSignature: f = "jump exit, " + at(e.pos); break;
    case Ev::JumpedOut: f = e.actor >= 0 ? "jumped out" : desig(e.subject) + " jumped out"; break;
    case Ev::AmmoLow: f = e.text + " ammunition at 25%"; break;
    case Ev::AmmoOut: f = e.text + " ammunition out"; break;
    case Ev::CloakOff: f = e.count ? "cloak failed, battery flat" : "cloak off"; break;
    case Ev::CrewReply: f = std::string(e.count == int(Verdict::Refused) ? "refused: " : e.count == int(Verdict::Adapted) ? "adapting: " : "") + e.text; break;
    case Ev::BattleOver: who = "***"; f = "battle over: " + e.text; break;
    case Ev::Override: f = std::string("override ") + (e.count ? "obeyed" : "ignored"); break;
    default: {
        if (e.kind == Ev::Note && staffLine(e, who, f)) break;
        if (!e.text.empty()) f = e.text;
        else { f = evName(e.kind); for (char& c : f) if (c == '_') c = ' '; if (e.subject >= 0) f += " " + desig(e.subject); }
        break;
    }
    }
    return who + ": " + f;
}

} // namespace sf
