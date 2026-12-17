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
        if (c->best >= ContactLevel::Identified && s) return c->desig + " (" + lower(s->cls->name) + ")";
        if (c->best >= ContactLevel::Contact && s) return c->desig + " (" + sizeWord(s->cls->tier) + ")";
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
    case Ev::StrikeReleased: msg = fmt("Torpedoes away, %d fish on %s! Heading home.", e.count, subj().c_str()); break;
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
    case Ev::Note: msg = e.text; break;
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
    return "[" + clock(e.t) + "] " + who + ": " + msg;
}

} // namespace sf
