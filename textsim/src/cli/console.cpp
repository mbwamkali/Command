#include "console.hpp"
#include "json.hpp"
#include "report.hpp"
#include <sstream>
#include <algorithm>
#include <set>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace sf {

namespace {
std::string lower(std::string s) { return lowerStr(std::move(s)); }
std::string spans(double km) { return spansStr(km); }
bool isNum(const std::string& t) { if (t.empty()) return false; char* e = nullptr; std::strtod(t.c_str(), &e); return e && *e == 0; }
const char* title(Rank r) { return r == Rank::Admiral ? "Admiral" : r == Rank::Commodore ? "Commodore" : "Captain"; }
std::vector<std::string> split(const std::string& s) { std::istringstream ss(s); std::vector<std::string> v; std::string t; while (ss >> t) v.push_back(t); return v; }
}
Console::Console(World& w, int playerSide) : playerSide(playerSide), battle(w, playerSide), w_(w), rep_(w, playerSide) {
    captains = &battle.crews();
    for (auto& s : w.ships) if (s.side == playerSide && s.alive()) { captains->flagship = s.id; break; }
    rep_.flagship = captains->flagship;
}
int Console::flagship() const { return captains->flagship; }

bool Console::feedPasses(const Event& e) const {
    if (e.side != -1 && e.side != playerSide) return false;
    return e.prio >= 3 - verbosity;
}

std::string Console::tick() {
    rep_.flagship = captains->flagship;
    auto events = battle.tick();
    lastEvents = events;
    std::string out; lastTickHadStopEvent = false; stopReason.clear();
    // the side's own stop list (scenario 'stopon', or the 'stopon' command): pauses whenever the clock may pause
    if (battle.stopped() && (battle.stopSide() == playerSide) && autoPausePrio <= 3) {
        lastTickHadStopEvent = true;
        std::string what = rep_.terse(battle.stopEvent());
        size_t colon = what.find(": "); if (colon != std::string::npos && colon < 24) what = what.substr(colon + 2);
        if (what.empty()) { what = battle.stopEvent().text; }
        stopReason = battle.stopName() + (what.empty() ? "" : ": " + what);
    }
    for (auto& e : events) {
        if (e.side != -1 && e.side != playerSide) continue;
        if (e.prio >= autoPausePrio) {
            // don't stop the clock again for the same kind of report from the same unit within 2 minutes
            long key = long(e.kind) * 100000 + e.actor;
            auto it = lastStop_.find(key);
            if (it == lastStop_.end() || w_.time() - it->second > 120) lastTickHadStopEvent = true;
            lastStop_[key] = w_.time();
        }
        if (!feedPasses(e)) continue;
        std::string l = formatEvent(e); if (!l.empty()) out += l + "\n";
    }
    return out;
}

std::string Console::runFor(double seconds, int stopPrio) {
    std::string out; double end = w_.time() + seconds;
    int keep = autoPausePrio; autoPausePrio = stopPrio;
    while (w_.time() < end && !w_.result().over) {
        out += tick();
        if (lastTickHadStopEvent) { out += fmt("-- paused at %s (%s)\n", clock(w_.time()).c_str(), stopReason.empty() ? "something needs your attention" : stopReason.c_str()); break; }
    }
    autoPausePrio = keep;
    if (w_.result().over) out += summary();
    return out;
}

std::vector<Ship*> Console::units(const std::string& spec, std::string& err) {
    std::vector<Ship*> r;
    std::stringstream ss(spec); std::string cs;
    while (std::getline(ss, cs, ',')) {
        if (cs == "all") { for (auto& s : w_.ships) if (s.side == playerSide && s.alive() && commands(s)) r.push_back(&s); continue; }
        Ship* found = nullptr;
        for (auto& s : w_.ships) if (s.side == playerSide && lower(s.callsign) == lower(cs)) found = &s;
        if (!found) { err = "no ship called '" + cs + "' in your fleet"; return {}; }
        if (!commands(*found)) { err = found->name + ": \"That order would have to come down from the flagship, " + std::string(title(rank)) + ".\" (outside your command)"; return {}; }
        r.push_back(found);
    }
    if (r.empty()) err = "which ship?";
    return r;
}
int Console::resolveContact(const std::string& d) const { return w_.contactByDesig(playerSide, d); }
void Console::noteManual(const std::vector<Ship*>& us) { for (auto s : us) captains->manualOrder(s->id, w_.time()); }

std::string Console::exec(const std::string& line) {
    size_t cut = line.find(" //");
    if (cut == std::string::npos && line.rfind("//", 0) == 0) cut = 0;
    if (cut == std::string::npos) return execOne(line);
    std::string intent = line.substr(cut + (line[cut] == ' ' ? 3 : 2));
    size_t mark = w_.orderLog.size();
    std::string out = execOne(line.substr(0, cut));
    size_t b = intent.find_first_not_of(' '); intent = b == std::string::npos ? "" : intent.substr(b);
    if (intent.empty()) return out;
    if (w_.orderLog.size() == mark) return out + "(No order was given, so there was nothing to note the reason on.)\n";
    std::string e = w_.noteIntent(intent, mark);
    return out + (e.empty() ? "Noted: " + intent + "\n" : e + "\n");
}

std::string Console::execOne(const std::string& line) {
    auto a = split(line);
    if (a.empty()) return "";
    std::string c = lower(a[0]);
    if (menu_.open && (isNum(a[0]) || c == "back" || c == "b")) return menuInput(a);
    if (isNum(a[0])) return "No menu is open. Type 'sel' for the order menu.\n";
    std::string err;
    std::set<Ship*> quietAck;   // ships that already answered in their own words
    auto need = [&](size_t n) { if (a.size() < n) { err = "not enough arguments; try 'help'"; return false; } return true; };
    auto each = [&](const std::vector<Ship*>& us, auto fn) {
        std::string out;
        for (auto s : us) { std::string e = fn(s); if (e.empty() && quietAck.count(s)) continue; out += e.empty() ? s->callsign + ": aye.\n" : s->callsign + ": " + e + "\n"; }
        noteManual(us); return out;
    };
    if (c == "help" || c == "?") return help();
    if (c == "quit" || c == "exit" || c == "end") { quit = true; return summary(); }
    if (c == "status" || c == "st") return cmdStatus(a.size() > 1 ? a[1] : "");
    if (c == "contacts" || c == "con") return cmdContacts();
    if (c == "air") return cmdAir();
    if (c == "map") return cmdMap(a.size() > 1 ? std::atof(a[1].c_str()) : 0);
    if (c == "classes" || c == "class") return cmdClasses(a.size() > 1 ? a[1] : "");
    if (c == "brief") return briefing();
    if (c == "save") {
        if (!need(2)) return "save <file>: writes a replay (scenario, seed and every order so far).\n";
        return battle.saveReplay(a[1], scenarioPath, err) ? "Replay saved to " + a[1] + ". Watch it with: silentfleet --replay " + a[1] + "\n" : err + "\n";
    }
    if (c == "time") return "Battle clock " + clock(w_.time()) + "\n";
    if (c == "feed") { if (a.size() > 1) verbosity = std::clamp(std::atoi(a[1].c_str()), 0, 3); return fmt("Feed detail %d (0 = only critical, 3 = everything).\n", verbosity); }
    if (c == "autopause") { if (a.size() > 1) autoPausePrio = lower(a[1]) == "off" ? 4 : std::clamp(std::atoi(a[1].c_str()), 1, 4); return fmt("Live mode pauses on events of priority %d+%s.\n", autoPausePrio, autoPausePrio > 3 ? " (never)" : ""); }
    if (c == "chatter") {
        if (a.size() > 1) { Chatter ch; if (!chatterFromName(a[1], ch)) return "chatter full|key|terse\n"; rep_.chatter = ch; }
        return std::string("Crew chatter: ") + chatterName(rep_.chatter) + (rep_.chatter == Chatter::Full ? " (everything, in their own words).\n" : rep_.chatter == Chatter::Key ? " (only what matters).\n" : " (only what matters, as plain facts).\n");
    }
    if (c == "stopon") {
        if (a.size() > 1) {
            std::vector<std::string> names(a.begin() + 1, a.end());
            if (names.size() == 1 && (lower(names[0]) == "none" || lower(names[0]) == "off")) names.clear();
            std::string e; if (!battle.setStopOnNames(playerSide, names, e)) {
                std::string all = "strike_inbound"; for (auto& n : evNames()) all += ", " + n;
                return e + ". Events: " + all + "\n";
            }
        }
        std::string cur; for (Ev k : battle.stopOn(playerSide)) cur += std::string(cur.empty() ? "" : " ") + evName(k);
        return "The clock stops on: " + (cur.empty() ? std::string("(nothing extra; autopause still applies)") : cur) + "\n";
    }
    if (c == "json") {
        // json            -> this side's picture and legal orders, as the engine service will send it
        // json {...}      -> one order as JSON, e.g. json {"verb":"attack","unit":"bb1","target":"K3"}
        size_t brace = line.find('{');
        if (brace == std::string::npos) return sideViewJson(w_, playerSide, rank, flagship()) + "\n";
        return orderFromJson(w_, playerSide, line.substr(brace), rank, captains) + "\n";
    }
    if (c == "captains") {
        if (a.size() > 1) captains->enabled = lower(a[1]) == "on";
        return std::string("AI captains are ") + (captains->enabled ? "on: every crew, your flagship's included, acts on its own judgement when you haven't ordered that ship in the last 10 minutes.\n" : "off: ships only do what you order.\n");
    }
    if (c == "flag") { if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n"; captains->flagship = us[0]->id; rep_.flagship = us[0]->id; return "You shift your flag to " + us[0]->name + ". Reports now give bearings from her.\n"; }
    if (c == "run") { double m = a.size() > 1 ? std::atof(a[1].c_str()) : 5; return runFor(m * 60, 4); }
    if (c == "until") { double m = a.size() > 1 ? std::atof(a[1].c_str()) : 120; return runFor(m * 60, 3); }
    if (c == "step") { double s = a.size() > 1 ? std::atof(a[1].c_str()) : 10; return runFor(s, 4); }
    if (c == "live") { liveRate = a.size() > 1 ? std::atof(a[1].c_str()) : 30; if (liveRate <= 0) liveRate = 30; liveRequest = true; return fmt("Clock running at %gx. Type orders any time; 'p' pauses.\n", liveRate); }
    if (c == "pause" || c == "p") { pauseRequest = true; return "Paused.\n"; }

    // crews weigh a direct order before carrying it out: aye, adapt it, or refuse with a reason
    auto vet = [&](std::vector<Ship*>& us, OrderKind k, int target, std::string& out) {
        std::vector<Ship*> keep, adapted;
        for (auto s : us) {
            CrewAnswer ans = w_.assess(s->id, k, target);
            if (ans.verdict == Verdict::Refused) { out += s->callsign + " (" + s->name + "): \"" + rep_.crewLine("refuse", s->id, {{"reason", ans.reason}}, ans.reason) + "\" Not carried out.\n"; continue; }
            if (ans.verdict == Verdict::Adapted) { out += s->callsign + " (" + s->name + "): \"" + rep_.crewLine("adapt", s->id, {{"reason", ans.reason}}, ans.reason) + "\"\n"; adapted.push_back(s); quietAck.insert(s); }
            keep.push_back(s);
        }
        us = keep; return adapted;
    };
    // ---- orders to a whole task unit, task group or the force: one order, the unit shares out the work
    if ((c == "move" || c == "goto" || c == "stop" || c == "hold" || c == "attack" || c == "engage" || c == "retreat" || c == "screen" || c == "follow") && a.size() > 1) {
        if (Group* g = findGroup(a[1])) {
            GroupOrder o;
            if (c == "move" || c == "goto") { if (!need(4)) return err + "\n"; o.kind = GroupOrder::Move; o.dest = Vec2(std::atof(a[2].c_str()) * SPAN_KM, std::atof(a[3].c_str()) * SPAN_KM); }
            else if (c == "stop" || c == "hold") o.kind = GroupOrder::Hold;
            else if (c == "retreat") o.kind = GroupOrder::Retreat;
            else if (c == "attack" || c == "engage") { if (!need(3)) return err + "\n"; o.kind = GroupOrder::Attack; o.target = resolveContact(a[2]); if (o.target < 0) return "No contact " + a[2] + " on the plot.\n"; }
            else { if (!need(3)) return err + "\n"; auto ld = units(a[2], err); if (ld.empty()) return err + "\n"; o.kind = GroupOrder::Screen; o.target = ld[0]->id; }
            return groupOrder(g, o);
        }
    }
    if (c == "org" || c == "groups") return cmdOrg();
    if (c == "group") return cmdGroup(a);
    if (c == "role") return cmdRole(a);
    if (c == "cover" || c == "strike" || c == "scout") return cmdAirJob(a);
    if (c == "override") return cmdOverride(a);
    if (c == "sel" || c == "select" || c == "menu") return cmdSel(a.size() > 1 ? a[1] : "");
    if (c == "rank") return std::string("You hold the rank of ") + title(rank) + ".\n";

    // ---- ship orders
    if (c == "move" || c == "goto") {
        if (!need(4)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        Vec2 p(std::atof(a[2].c_str()) * SPAN_KM, std::atof(a[3].c_str()) * SPAN_KM);
        std::string out; auto ad = vet(us, OrderKind::Move, -1, out);
        for (auto s : ad) w_.orderEvade(s->id, true);
        return out + each(us, [&](Ship* s) { return w_.orderMove(s->id, p); });
    }
    if (c == "head" || c == "heading") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        return each(us, [&](Ship* s) { return w_.orderHeading(s->id, std::atof(a[2].c_str())); });
    }
    if (c == "speed") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        std::string v = lower(a[2]); SpeedSet sp = v == "stop" ? SpeedSet::Stop : v == "quiet" ? SpeedSet::Quiet : v == "flank" ? SpeedSet::Flank : SpeedSet::Cruise;
        return each(us, [&](Ship* s) { return w_.orderSpeed(s->id, sp); });
    }
    if (c == "stop" || c == "hold") {
        if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        std::string out; auto ad = vet(us, OrderKind::Stop, -1, out);
        std::set<Ship*> adSet(ad.begin(), ad.end());
        return out + each(us, [&](Ship* s) {   // a crew under fire won't sit still: quiet speed and weaving instead
            if (adSet.count(s)) { w_.orderSpeed(s->id, SpeedSet::Quiet); return w_.orderEvade(s->id, true); }
            return w_.orderStop(s->id); });
    }
    if (c == "follow" || c == "screen") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        auto ld = units(a[2], err); if (ld.empty()) return err + "\n";
        double d = a.size() > 3 ? std::atof(a[3].c_str()) * SPAN_KM : (c == "screen" ? 3 : 5);
        return each(us, [&](Ship* s) { return w_.orderFollow(s->id, ld[0]->id, d); });
    }
    if (c == "attack" || c == "engage") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        int t = resolveContact(a[2]); if (t < 0) return "No contact " + a[2] + " on the plot.\n";
        if (const Contact* ct = w_.contact(playerSide, t)) if (ct->kind != ObjKind::Ship) return "Exec: \"Ships can't chase aircraft, sir. Our AA engages anything in range. For fighters, tell a carrier to cover us.\"\n";
        std::string out; vet(us, OrderKind::Attack, t, out);
        if (us.empty()) return out;
        return out + each(us, [&](Ship* s) { return w_.orderAttack(s->id, t); });
    }
    if (c == "retreat") { if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n"; return each(us, [&](Ship* s) { return w_.orderRetreat(s->id); }); }
    if (c == "fire") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        std::string v = lower(a[2]); FireMode m = v == "hold" ? FireMode::Hold : v == "return" ? FireMode::Return : FireMode::Free;
        return each(us, [&](Ship* s) { return w_.orderFire(s->id, m); });
    }
    if (c == "ammo") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        std::string v = lower(a[2]); AmmoPick m = v == "ap" ? AmmoPick::AP : v == "he" ? AmmoPick::HE : AmmoPick::Auto;
        return each(us, [&](Ship* s) { return w_.orderAmmo(s->id, m); });
    }
    if (c == "evade") {
        if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        bool on = a.size() < 3 || lower(a[2]) != "off";
        return each(us, [&](Ship* s) { return w_.orderEvade(s->id, on); });
    }
    if (c == "ping") { if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n"; return each(us, [&](Ship* s) { return w_.orderPing(s->id); }); }
    if (c == "cloak") {
        if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        bool on = a.size() < 3 || lower(a[2]) != "off";
        return each(us, [&](Ship* s) { return w_.orderCloak(s->id, on); });
    }
    if (c == "torp" || c == "torpedo") {
        if (!need(3)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n";
        int t = resolveContact(a[2]); if (t < 0) return "No contact " + a[2] + " on the plot.\n";
        int n = a.size() > 3 ? std::atoi(a[3].c_str()) : 0;
        return each(us, [&](Ship* s) { return w_.orderTorps(s->id, t, n); });
    }
    if (c == "jump") { if (!need(2)) return err + "\n"; auto us = units(a[1], err); if (us.empty()) return err + "\n"; return each(us, [&](Ship* s) { return w_.orderJump(s->id); }); }
    if (c == "launch") {
        // The admiral gives the carrier a job; the air boss picks the aircraft. Old 'launch <carrier> <craft> ... <mission>' maps to the job.
        if (!need(3)) return err + "\n";
        size_t i = 2; while (i < a.size() && lower(a[i]) != "cap" && lower(a[i]) != "strike" && lower(a[i]) != "scout") ++i;
        if (i >= a.size()) return "Air boss: \"Launch for what, sir? Give us the job: cover, strike or scout, and we'll pick the aircraft.\"\n";
        std::vector<std::string> b{lower(a[i]) == "cap" ? "cover" : lower(a[i]), a[1]};
        for (size_t k = i + 1; k < a.size() && lower(a[k]) != "escort"; ++k) b.push_back(a[k]);
        std::string pre = i > 2 ? "Air boss: \"We'll choose the aircraft and numbers ourselves, sir. Taking it as a " + b[0] + " job.\"\n" : "";
        return pre + cmdAirJob(b);
    }
    if (c == "recall") {
        if (!need(2)) return err + "\n";
        if (lower(a[1]) == "all") { std::string out; for (auto& sh : w_.ships) if (sh.side == playerSide && sh.alive() && sh.cls->bays > 0 && commands(sh)) out += cmdAirJob({"recall", sh.callsign}); return out.empty() ? "No carriers under your command.\n" : out; }
        for (auto& q : w_.squads) if (q.side == playerSide && q.alive() && lower(q.callsign) == lower(a[1])) {
            const Ship* cv = w_.ship(q.home);
            std::string out = (cv ? cv->name : std::string("Her carrier")) + " air boss: \"" + q.callsign + " flies for us, sir. Tell us to recall, or go around us.\" Use 'recall " + (cv ? cv->callsign : std::string("<carrier>")) + "'";
            return out + (rank >= Rank::Admiral ? " or 'override " + q.callsign + " recall'.\n" : ".\n");
        }
        return cmdAirJob(a);
    }
    if (c == "resupply" || c == "rearm" || c == "reload" || c == "refuel" || c == "repair" || c == "dock" || c == "tow" || c == "board" || c == "salvage" ||
        c == "build" || c == "reinforce" || c == "reinforcements" || c == "surrender" || c == "ram" || c == "land" || c == "transfer")
        return inCharacter(c);
    return inCharacter(a[0]);
}

std::string Console::help() const {
    return
"Easiest:   sel [ship|unit] opens the numbered order menu (only orders that apply; 0 goes back).\n"
"           Every menu pick runs, and shows, one of the typed commands below.\n"
"Clock:     run <min> | until [max min] (stops when something important happens) | step <sec>\n"
"           live [rate] (clock keeps running while you type; 'p' pauses) | time\n"
"Look:      status [ship] | org (task force > group > unit) | contacts | air | map [spans] | classes [name] | brief\n"
"Feed:      feed <0-3> (detail) | autopause <1-4|off> | captains on|off | flag <ship> | rank\n"
"           chatter full|key|terse (how much crews say) | stopon <events...>|none (extra reasons to stop the clock)\n"
"Why:       end any order with // <reason> to note your intent on it (shown in views, kept in replays)\n"
"Data:      json (your side's picture and legal orders as JSON) | json {\"verb\":..,\"unit\":..,...} (an order as JSON)\n"
"Who:       a ship callsign, a comma list, 'all', or a task unit/group by name or number (Alpha, 1.1.2, tu1.1.2)\n"
"           An order to a unit is one joint order: the leader shares out the work and roles.\n"
"Move:      move <who> <x> <y> | screen <who> <ship> [spans] | hold <who> | retreat <who>\n"
"           head <ships> <deg> | speed <ships> stop|quiet|cruise|flank | evade <ships> [off] | jump <ships>\n"
"Attack:    attack <who> <contact> | torp <ship> <contact> [n] | fire <ships> free|return|hold | ammo <ships> auto|ap|he\n"
"Carriers:  cover <carrier> [ship] | strike <carrier> <contact> | scout <carrier> <x> <y> | recall <carrier|all>\n"
"           (you give the job; the air boss picks the aircraft)\n"
"Units:     group form <ships> | group add <unit> <ship> | group remove <ship> | group leader <unit> <ship> | group disband <unit>\n"
"           role <ship> auto|gunfire|torpedo|cover <ship>|screen|spotter|reserve|hold\n"
"Admiral:   override <squadron> recall|strike <contact>|cover <ship>  (around the carrier; not guaranteed, costs morale)\n"
"Sensors:   ping <ship> | cloak <ship> [off]\n"
"Other:     save <file> (replay) | help | quit.  Crews answer anything else in their own words.\n";
}

std::string Console::briefing() const {
    std::string out = "=== " + w_.scenarioName + " ===\n";
    if (!w_.scenarioBrief.empty()) out += w_.scenarioBrief + "\n";
    out += "You command: " + w_.sides[playerSide].name + ". Flagship: " + speaker(captains->flagship) + ".\n";
    out += "Type 'help' for orders, 'status' for your fleet, 'until' to run the clock to the next event.\n";
    return out;
}

std::string Console::summary() const {
    std::string out = fmt("=== After-action report at %s ===\n", clock(w_.time()).c_str());
    if (w_.result().over) out += "Result: " + (w_.result().winner >= 0 ? w_.sides[w_.result().winner].name + " wins" : std::string("draw")) + " (" + w_.result().reason + ")\n";
    for (size_t i = 0; i < w_.sides.size(); ++i) {
        int lost = 0, jumped = 0, nl = 0; int craftLost = 0;
        for (auto& s : w_.ships) if (s.side == int(i)) { if (s.status == Status::Sunk) { lost += s.cls->cost; ++nl; } if (s.status == Status::Jumped) ++jumped; }
        for (auto& q : w_.squads) if (q.side == int(i)) craftLost += q.launched - q.count;
        out += fmt("%-22s ships lost %d (%d pts of %d), jumped out %d, craft lost %d\n", w_.sides[i].name.c_str(), nl, lost, w_.sides[i].startPoints, jumped, craftLost);
    }
    return out;
}

std::string Console::formatEvent(const Event& e) const { return rep_.format(e); }
std::string Console::clock(double t) const { return rep_.clock(t); }
std::string Console::speaker(int id) const { return rep_.speaker(id); }
std::string Console::subjectDesc(int obj) const { return rep_.describe(obj); }
std::string Console::where(int fromObj, Vec2 p) const { return rep_.where(fromObj, p); }

std::string Console::cmdStatus(const std::string& arg) {
    std::string out = fmt("Battle clock %s\n%-6s %-18s %-4s %5s %5s %6s %4s %13s %-14s %s\n", clock(w_.time()).c_str(), "Call", "Name", "Cls", "Hull", "Shld", "km/h", "Hdg", "Pos(spans)", "Order", "Notes");
    for (auto& s : w_.ships) {
        if (s.side != playerSide) continue;
        if (!arg.empty() && lower(s.callsign) != lower(arg)) continue;
        std::string ord;
        switch (s.order.kind) {
        case ShipOrder::None: ord = s.speedSet == SpeedSet::Stop ? "holding" : "steady"; break;
        case ShipOrder::Move: ord = fmt("move %s,%s", spans(s.order.dest.x).c_str(), spans(s.order.dest.y).c_str()); break;
        case ShipOrder::Follow: { auto l = w_.ship(s.order.target); ord = "follow " + (l ? l->callsign : "?"); break; }
        case ShipOrder::Attack: { auto c = w_.contact(playerSide, s.order.target); ord = "attack " + (c ? c->desig : "?"); break; }
        case ShipOrder::Retreat: ord = "retreat"; break;
        }
        std::string notes;
        if (!s.alive()) notes = s.status == Status::Sunk ? "SUNK" : "jumped out";
        else {
            notes = speedName(s.speedSet);
            if (s.cls->gun.present()) notes += fmt(", %d salvos", s.salvosLeft);
            if (s.cls->torp_count) notes += fmt(", %d torps", s.torpsLeft);
            if (s.cloaked) notes += fmt(", CLOAKED (%.0f min)", s.battery_s / 60);
            if (s.evade) notes += ", evading";
            if (s.fire != FireMode::Free) notes += s.fire == FireMode::Hold ? ", holding fire" : ", return fire";
            if (s.jumping) notes += fmt(", JUMP in %.0f s", s.jumpDoneT - w_.time());
            for (size_t k = 0; k < s.comp.size(); ++k) if (s.comp[k] != CompState::Ok) notes += std::string(", ") + compName(Comp(k)) + (s.comp[k] == CompState::Damaged ? " dmg" : " OUT");
            for (size_t k = 0; k < s.coast.size(); ++k) if (s.coast[k].state != CompState::Ok) notes += ", coast battery " + std::to_string(k + 1) + (s.coast[k].state == CompState::Damaged ? " dmg" : " OUT");
            if (s.cls->bays > 0) { notes += ", aboard:"; for (auto& [k, n] : s.hangar) if (n) notes += fmt(" %s %d", k.c_str(), n); if (s.airTorps) notes += fmt(", air torps %d", s.airTorps); }
            if (auto g = w_.group(s.unit)) notes += ", TU " + g->number + " " + g->name + (g->leader == s.id ? " lead" : "") + (s.role ? std::string(" (") + roleLabel(Role(s.role)) + ")" : "");
            notes += ", " + w_.db().tuning.gradeName(s.skill) + " crew";
            if (s.id == captains->flagship) notes += ", FLAG";
        }
        out += fmt("%-6s %-18.18s %-4s %4.0f%% %4.0f%% %6.1f %4.0f %6s,%6s %-14.14s %s\n", s.callsign.c_str(), s.name.c_str(), s.cls->abbrev.c_str(),
                   100 * s.hull / s.cls->hull, s.cls->shield > 0 ? 100 * s.shield / s.cls->shield : 0.0, s.speed, s.heading,
                   spans(s.pos.x).c_str(), spans(s.pos.y).c_str(), ord.c_str(), notes.c_str());
    }
    return out;
}

std::string Console::cmdContacts() {
    std::string out = fmt("%-6s %-34s %-24s %-10s %s\n", "Desig", "What", "From flagship", "Quality", "Last seen");
    const char* q[] = {"none", "blip", "contact", "identified"};
    int n = 0;
    for (auto& [id, c] : w_.sides[playerSide].contacts) {
        if (c.gone || c.kind == ObjKind::Torp) continue;
        double age = w_.time() - c.lastSeen;
        out += fmt("%-6s %-34.34s %-24s %-10s %s\n", c.desig.c_str(), subjectDesc(id).c_str(), where(-1, c.estPos).c_str(),
                   c.lost ? "LOST" : q[int(c.level)], age < 2 ? "now" : fmt("%.0f s ago", age).c_str());
        ++n;
    }
    int torpsSeen = 0; for (auto& [id, c] : w_.sides[playerSide].contacts) if (c.kind == ObjKind::Torp && !c.gone && w_.time() - c.lastSeen < 2) ++torpsSeen;
    if (torpsSeen) out += fmt("Torpedoes tracked: %d\n", torpsSeen);
    if (!n) out += "No contacts. The sky looks empty, which proves nothing.\n";
    return out;
}

std::string Console::cmdAir() {
    std::string out = fmt("%-6s %-13s %5s %-10s %-22s %6s %s\n", "Call", "Type", "Craft", "Mission", "Target/guard", "Fuel", "Where");
    int n = 0;
    for (auto& q : w_.squads) {
        if (q.side != playerSide || !q.alive()) continue;
        std::string tg;
        if (q.mission == Mission::Strike) tg = subjectDesc(q.target);
        else if (q.mission == Mission::CAP) { auto g = w_.ship(q.guard); tg = g ? "over " + g->callsign : ""; }
        else if (q.mission == Mission::Escort) { auto g = w_.squad(q.guard); tg = g ? "escorting " + g->callsign : ""; }
        else if (q.mission == Mission::Scout) tg = fmt("to %s,%s", spans(q.point.x).c_str(), spans(q.point.y).c_str());
        out += fmt("%-6s %-13s %5d %-10s %-22.22s %4.0fm %s%s\n", q.callsign.c_str(), q.cls->name.c_str(), q.count, missionName(q.mission), tg.c_str(),
                   q.enduranceLeft_s / 60, where(-1, q.pos).c_str(), q.torpsEach ? fmt(", %d torps each", q.torpsEach).c_str() : "");
        ++n;
    }
    for (auto& s : w_.ships) if (s.side == playerSide && s.alive()) for (auto& r : s.launchQ)
        out += fmt("  queued on %s: %d %s (%s) in %.0f s\n", s.callsign.c_str(), r.count, r.craft.c_str(), missionName(Mission(r.mission)), r.readyAt - w_.time());
    if (!n) out += "No squadrons aloft.\n";
    return out;
}

std::string Console::cmdMap(double spanW) {
    const int W = 72, H = 26;
    std::vector<Vec2> pts;
    for (auto& s : w_.ships) if (s.side == playerSide && s.alive()) pts.push_back(s.pos);
    for (auto& [id, c] : w_.sides[playerSide].contacts) if (!c.gone && c.kind == ObjKind::Ship) pts.push_back(c.estPos);
    if (pts.empty()) return "Nothing to plot.\n";
    Vec2 lo = pts[0], hi = pts[0];
    for (auto& p : pts) { lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); }
    Vec2 mid = (lo + hi) * 0.5;
    double wkm = spanW > 0 ? spanW * SPAN_KM : std::max({hi.x - lo.x, (hi.y - lo.y) * 2.0, 20.0}) * 1.15;
    double cell = wkm / W;
    std::vector<std::string> g(H, std::string(W, ' '));
    auto put = [&](Vec2 p, char ch) {
        int x = int((p.x - mid.x) / cell + W / 2.0), y = int(H / 2.0 - (p.y - mid.y) / (cell * 2));
        if (x >= 0 && x < W && y >= 0 && y < H) { if (g[y][x] == ' ' || g[y][x] == '.') g[y][x] = ch; else if (g[y][x] != ch) g[y][x] = '#'; }
    };
    for (int y = 0; y < H; y += 5) for (int x = 0; x < W; x += 6) g[y][x] = '.';
    std::string legend;
    int k = 0;
    for (auto& [id, c] : w_.sides[playerSide].contacts) if (!c.gone && c.kind == ObjKind::Torp) put(c.estPos, '*');
    for (auto& q : w_.squads) if (q.alive() && q.side == playerSide) put(q.pos, '^');
    for (auto& [id, c] : w_.sides[playerSide].contacts) if (!c.gone && c.kind == ObjKind::Air) put(c.estPos, 'v');
    for (auto& [id, c] : w_.sides[playerSide].contacts) {
        if (c.gone || c.kind != ObjKind::Ship) continue;
        char ch = char('a' + (k++ % 26)); put(c.estPos, c.lost ? '?' : ch);
        legend += fmt("  %c=%s%s", c.lost ? '?' : ch, c.desig.c_str(), c.lost ? "(lost)" : "");
    }
    std::string own; int n = 0;
    for (auto& s : w_.ships) if (s.side == playerSide && s.alive()) {
        char ch = n < 9 ? char('1' + n) : char('A' + n - 9); ++n; put(s.pos, ch);
        own += fmt("  %c=%s", ch, s.callsign.c_str());
    }
    std::string out = fmt("Plot: %.0f spans across, north up, centre %s,%s. 1 char = %.1f spans.\n", wkm / SPAN_KM, spans(mid.x).c_str(), spans(mid.y).c_str(), cell / SPAN_KM);
    out += "+" + std::string(W, '-') + "+\n";
    for (auto& r : g) out += "|" + r + "|\n";
    out += "+" + std::string(W, '-') + "+\n";
    out += "Ours:" + own + "\nContacts:" + (legend.empty() ? " none" : legend) + "\n^ our air  v enemy air  * torpedoes  # overlap\n";
    return out;
}

std::string Console::cmdClasses(const std::string& arg) {
    std::string out;
    if (arg.empty()) {
        out += "Ships:\n";
        for (auto& [k, c] : w_.db().ships()) out += fmt("  %-16s %-4s %-22s %-9s cost %d\n", k.c_str(), c.abbrev.c_str(), c.name.c_str(), tierName(c.tier), c.cost);
        out += "Craft:\n";
        for (auto& [k, c] : w_.db().crafts()) out += fmt("  %-16s %-22s %s\n", k.c_str(), c.name.c_str(), roleName(c.role));
        out += "Use 'classes <name>' for details.\n";
        return out;
    }
    if (auto c = w_.db().ship(arg)) {
        out += fmt("%s (%s), %s tier, cost %d\n", c->name.c_str(), c->abbrev.c_str(), tierName(c->tier), c->cost);
        out += fmt("  speed quiet/cruise/flank %.0f/%.0f/%.0f km/h, turn %.1f deg/s\n", c->quiet_kmh, c->cruise_kmh, c->flank_kmh, c->turn_dps);
        out += fmt("  shield %.0f (ignores hits under %.0f), hull %.0f\n", c->shield, c->shield_threshold, c->hull);
        out += fmt("  radar surface %s / air %s spans, hearing %s spans%s\n", spans(c->radar_surface_km).c_str(), spans(c->radar_air_km).c_str(), spans(c->hearing_km).c_str(), c->ping_km > 0 ? (", ping " + spans(c->ping_km) + " spans").c_str() : "");
        if (c->gun.present()) out += fmt("  guns: %d shells x %.0f, every %.0f s, effective %s spans, %d salvos\n", c->gun.shells, c->gun.damage, c->gun.reload_s, spans(c->gun.range_km).c_str(), c->gun.salvos);
        if (c->aa_rating > 0 || c->pd_rating > 0) out += fmt("  AA %.1f, point defence %.1f, out to %s spans\n", c->aa_rating, c->pd_rating, spans(c->aa_range_km).c_str());
        if (c->torp_count) out += fmt("  torpedoes: %d (%d tubes), type %s\n", c->torp_count, c->torp_tubes, c->torp_type.c_str());
        if (c->can_cloak) out += fmt("  cloak, battery %.0f min\n", c->cloak_battery_min);
        if (c->bays) { out += fmt("  %d bays, air wing:", c->bays); for (auto& h : c->hangar) out += fmt(" %s %d", h.first.c_str(), h.second); out += "\n"; }
        out += fmt("  jump charge %.0f min\n", c->jump_charge_s / 60);
        return out;
    }
    if (auto c = w_.db().craft(arg)) {
        out += fmt("%s, %s: %.0f km/h%s, endurance %.0f min, sensor %s spans\n", c->name.c_str(), roleName(c->role), c->speed_kmh,
                   c->boost_kmh > 0 ? fmt(" (boost %.0f for %.0f min)", c->boost_kmh, c->boost_min).c_str() : "", c->endurance_min, spans(c->sensor_km).c_str());
        out += fmt("  air attack %.1f, toughness %.0f, anti-torpedo %.1f, torpedoes %d\n", c->air_attack, c->hp, c->anti_torp, c->torps);
        return out;
    }
    return "No class called '" + arg + "'.\n";
}

// ======================================================================= groups, carriers, crews, menus

bool Console::commands(const Ship& s) const {
    if (rank == Rank::Admiral) return true;
    const Ship* f = w_.ship(captains->flagship);
    if (!f) return true;
    if (rank == Rank::Captain) return s.id == f->id;
    // a commodore commands the task group the flagship sails in
    const Group* fu = w_.group(f->unit); const Group* su = w_.group(s.unit);
    return s.id == f->id || (fu && su && fu->parent == su->parent);
}

Group* Console::findGroup(const std::string& spec) {
    for (auto& s : w_.ships) if (s.side == playerSide && lower(s.callsign) == lower(spec)) return nullptr; // a ship's callsign wins
    return w_.groupByName(playerSide, spec);
}

std::string Console::groupOrder(Group* g, GroupOrder o) {
    // members of the group (a task unit, or every unit under a task group / the force)
    std::vector<int> members = w_.membersOf(g->id);
    if (members.empty()) return g->name + " has no ships left.\n";
    if (o.kind == GroupOrder::Attack) { const Contact* c = w_.contact(playerSide, o.target); if (c && c->kind != ObjKind::Ship)
        return g->name + ": \"Ships can't chase aircraft, sir. Our AA engages anything that comes in range. Give us a ship to attack, or tell a carrier to cover us.\"\n"; }
    for (int id : members) if (const Ship* s = w_.ship(id)) if (!commands(*s))
        return std::string("That's beyond your command, ") + title(rank) + ". " + g->name + " answers to the admiral.\n";
    std::string e = w_.orderGroup(g->id, o);
    if (!e.empty()) return g->name + ": " + e + "\n";
    for (int id : members) captains->clearManual(id);
    const Ship* ld = w_.ship(g->leader);
    std::string what;
    switch (o.kind) {
    case GroupOrder::Move: what = fmt("moving to %s,%s together", spans(o.dest.x).c_str(), spans(o.dest.y).c_str()); break;
    case GroupOrder::Attack: { auto c = w_.contact(playerSide, o.target); what = "joint attack on " + (c ? c->desig : std::string("the target")) + ". We'll share out the work"; break; }
    case GroupOrder::Hold: what = "holding station on the leader"; break;
    case GroupOrder::Retreat: what = "withdrawing"; break;
    case GroupOrder::Screen: { auto t = w_.ship(o.target); what = "screening " + (t ? t->name : std::string("her")); break; }
    default: what = "standing by"; break;
    }
    return fmt("%s %s (%s): aye, %s. %s has the lead.\n", g->level == GroupLevel::Unit ? "TU" : g->level == GroupLevel::Group ? "TG" : "TF",
               g->number.c_str(), (g->name + ", " + w_.contents(g->id)).c_str(), what.c_str(), ld ? ld->name.c_str() : "The senior ship");
}

std::string Console::cmdOrg() {
    std::string out = "Fleet organization (orders to a name or number go to every ship under it):\n";
    auto orderText = [&](const Group& g) -> std::string {
        switch (g.order.kind) {
        case GroupOrder::Move: return fmt("  [moving to %s,%s]", spans(g.order.dest.x).c_str(), spans(g.order.dest.y).c_str());
        case GroupOrder::Attack: { auto c = w_.contact(playerSide, g.order.target); return "  [attacking " + (c ? c->desig : std::string("?")) + "]"; }
        case GroupOrder::Hold: return "  [holding]";
        case GroupOrder::Retreat: return "  [withdrawing]";
        case GroupOrder::Screen: { auto t = w_.ship(g.order.target); return "  [screening " + (t ? t->callsign : std::string("?")) + "]"; }
        default: return "";
        }
    };
    auto shipName = [&](int id) { auto s = w_.ship(id); return s ? s->callsign + " " + s->name : std::string("?"); };
    for (auto& f : w_.groups) {
        if (!f.alive || f.side != playerSide || f.level != GroupLevel::Force) continue;
        out += fmt("TF %s  %s\n     %s\n", f.number.c_str(), f.name.c_str(), w_.contents(f.id).c_str());
        for (auto& tg : w_.groups) {
            if (!tg.alive || tg.parent != f.id || tg.level != GroupLevel::Group) continue;
            out += fmt("  TG %s  %s%s\n       %s\n", tg.number.c_str(), tg.name.c_str(), orderText(tg).c_str(), w_.contents(tg.id).c_str());
            std::string duties;
            if (tg.airDefence >= 0) duties += "air defence " + (w_.ship(tg.airDefence) ? w_.ship(tg.airDefence)->callsign : "?");
            if (tg.stealthHunt >= 0) duties += std::string(duties.empty() ? "" : ", ") + "anti-stealth " + (w_.ship(tg.stealthHunt) ? w_.ship(tg.stealthHunt)->callsign : "?");
            if (tg.strike >= 0) duties += std::string(duties.empty() ? "" : ", ") + "strike " + (w_.ship(tg.strike) ? w_.ship(tg.strike)->callsign : "?");
            if (!duties.empty()) out += "       duties: " + duties + "\n";
            for (auto& u : w_.groups) {
                if (!u.alive || u.parent != tg.id || u.level != GroupLevel::Unit) continue;
                if (u.ships.empty()) continue;
                out += fmt("    TU %s  %s%s%s\n         %s\n", u.number.c_str(), u.name.c_str(), u.playerEdited ? " (yours)" : "", orderText(u).c_str(), w_.contents(u.id).c_str());
                for (int id : u.ships) {
                    auto s = w_.ship(id); if (!s || !s->alive()) continue;
                    out += fmt("         - %s%s%s\n", shipName(id).c_str(), id == u.leader ? ", leader" : "", s->role ? (std::string(", role: ") + roleLabel(Role(s->role))).c_str() : "");
                }
            }
        }
    }
    // units the player formed outside the automatic tree, and newcomers placed straight under the force
    for (auto& u : w_.groups) if (u.alive && u.side == playerSide && u.level == GroupLevel::Unit && (u.parent < 0 || (w_.group(u.parent) && w_.group(u.parent)->level == GroupLevel::Force))) {
        out += fmt("TU %s  %s (yours)%s\n     %s\n", u.number.c_str(), u.name.c_str(), orderText(u).c_str(), w_.contents(u.id).c_str());
        for (int id : u.ships) if (auto s = w_.ship(id)) if (s->alive()) out += fmt("     - %s%s\n", shipName(id).c_str(), id == u.leader ? ", leader" : "");
    }
    return out;
}

std::string Console::cmdGroup(const std::vector<std::string>& a) {
    std::string use = "group form <ships> | group add <unit> <ship> | group remove <ship> | group leader <unit> <ship> | group disband <unit>\n";
    if (a.size() < 3) return use;
    if (rank == Rank::Captain) return "You command one ship, Captain. Task units are the commodore's business.\n";
    std::string v = lower(a[1]), err;
    if (v == "form") {
        auto us = units(a[2], err); if (us.empty()) return err + "\n";
        std::vector<int> ids; for (auto s : us) ids.push_back(s->id);
        std::string e = w_.groupForm(playerSide, ids);
        return e.empty() ? "Task unit formed. 'org' shows it.\n" : e + "\n";
    }
    if (v == "remove") { auto us = units(a[2], err); if (us.empty()) return err + "\n"; std::string e = w_.groupRemove(us[0]->id); return e.empty() ? us[0]->name + " leaves her unit and sails on her own.\n" : e + "\n"; }
    Group* g = w_.groupByName(playerSide, a[2]);
    if (!g || g->level != GroupLevel::Unit) return "No task unit called '" + a[2] + "'. 'org' lists them.\n";
    if (v == "disband") { std::string e = w_.groupDisband(g->id); return e.empty() ? "Unit disbanded; each ship sails on her own.\n" : e + "\n"; }
    if (a.size() < 4) return use;
    auto us = units(a[3], err); if (us.empty()) return err + "\n";
    if (v == "add") { std::string e = w_.groupAdd(g->id, us[0]->id); return e.empty() ? us[0]->name + " joins " + g->name + ".\n" : e + "\n"; }
    if (v == "leader") { std::string e = w_.groupLeader(g->id, us[0]->id); return e.empty() ? us[0]->name + " takes the lead of " + g->name + ".\n" : e + "\n"; }
    return use;
}

std::string Console::cmdRole(const std::vector<std::string>& a) {
    if (a.size() < 3) return "role <ship> auto|gunfire|torpedo|cover <ship>|screen|spotter|reserve|hold\n";
    std::string err; auto us = units(a[1], err); if (us.empty()) return err + "\n";
    std::string v = lower(a[2]); Role r; int cover = -1;
    if (v == "auto") r = Role::Auto; else if (v == "gunfire" || v == "guns") r = Role::Gunfire; else if (v == "torpedo" || v == "torp") r = Role::TorpedoRun;
    else if (v == "cover") { r = Role::Cover; if (a.size() > 3) { auto c = units(a[3], err); if (c.empty()) return err + "\n"; cover = c[0]->id; } }
    else if (v == "screen") r = Role::Screen; else if (v == "spotter") r = Role::Spotter; else if (v == "reserve") r = Role::Reserve; else if (v == "hold") r = Role::HoldStill;
    else return "No such role. Roles: auto, gunfire, torpedo, cover, screen, spotter, reserve, hold.\n";
    std::string out;
    for (auto s : us) { std::string e = w_.setRole(s->id, r, cover); out += s->callsign + ": " + (e.empty() ? std::string("aye, ") + roleLabel(r) + ".\n" : e + "\n"); }
    return out;
}

std::string Console::cmdAirJob(const std::vector<std::string>& a) {
    std::string c = lower(a[0]);
    if (a.size() < 2) return c + " <carrier> ...: cover <carrier> [ship] | strike <carrier> <contact> | scout <carrier> <x> <y> | recall <carrier>\n";
    std::string err; auto us = units(a[1], err); if (us.empty()) return err + "\n";
    std::string out;
    for (auto cv : us) {
        if (cv->cls->bays <= 0) { out += cv->name + ": \"We've no flight deck, sir. Did you mean a carrier?\"\n"; continue; }
        std::string e, ack;
        if (c == "cover") {
            int guard = cv->id;
            if (a.size() > 2) { auto g = units(a[2], err); if (g.empty()) return out + err + "\n"; guard = g[0]->id; }
            e = w_.orderAirTask(cv->id, AirTask::Cover, guard, {});
            ack = "keeping fighters over " + (guard == cv->id ? std::string("ourselves") : w_.ship(guard)->name) + ". We'll rotate them as fuel runs down.";
        } else if (c == "strike") {
            if (a.size() < 3) return "Strike which contact?\n";
            int t = resolveContact(a[2]); if (t < 0) return "No contact " + a[2] + " on the plot.\n";
            e = w_.orderAirTask(cv->id, AirTask::Strike, t, {});
            ack = "strike on " + a[2] + ". We'll pick the aircraft and escort and tell you when they're away.";
        } else if (c == "scout") {
            if (a.size() < 4) return "Scout where? scout <carrier> <x> <y> in spans.\n";
            Vec2 p(std::atof(a[2].c_str()) * SPAN_KM, std::atof(a[3].c_str()) * SPAN_KM);
            e = w_.orderAirTask(cv->id, AirTask::Scout, -1, p);
            ack = "sending scouts toward " + spans(p.x) + "," + spans(p.y) + ".";
        } else {
            e = w_.orderAirTask(cv->id, AirTask::Recall, -1, {});
            ack = "recalling everything aloft.";
        }
        out += cv->callsign + " air boss: " + (e.empty() ? "aye, " + ack : e) + "\n";
    }
    return out;
}

std::string Console::cmdOverride(const std::vector<std::string>& a) {
    if (rank < Rank::Admiral) return std::string("Only the admiral can go around a carrier captain, ") + title(rank) + ".\n";
    if (a.size() < 3) return "override <squadron> recall | strike <contact> | cover <ship>   (not guaranteed; costs the carrier's morale)\n";
    Squadron* q = nullptr;
    for (auto& s : w_.squads) if (s.side == playerSide && s.alive() && lower(s.callsign) == lower(a[1])) q = &s;
    if (!q) return "No squadron called '" + a[1] + "' aloft. 'air' lists them.\n";
    std::string v = lower(a[2]); AirTask t; int target = -1; std::string err;
    if (v == "recall") t = AirTask::Recall;
    else if (v == "strike") { if (a.size() < 4) return "Strike which contact?\n"; t = AirTask::Strike; target = resolveContact(a[3]); if (target < 0) return "No contact " + a[3] + " on the plot.\n"; }
    else if (v == "cover") { if (a.size() < 4) return "Cover which ship?\n"; t = AirTask::Cover; auto us = units(a[3], err); if (us.empty()) return err + "\n"; target = us[0]->id; }
    else return "Override with recall, strike or cover.\n";
    bool obeyed = false;
    std::string e = w_.orderOverride(q->id, t, target, obeyed);
    if (!e.empty()) return e + "\n";
    return "Signal sent past the carrier. Watch the feed for the answer.\n";
}

std::string Console::inCharacter(const std::string& verb) const {
    std::string v = lower(verb), who = title(rank);
    if (v == "resupply" || v == "rearm" || v == "reload" || v == "refuel" || v == "transfer")
        return "Exec: \"What are you talking about, " + who + "? We don't have the ability to order " + (v == "refuel" ? std::string("fuel") : std::string("resupply")) + ". There's no oiler or ammunition ship with this fleet. We fight with what's in the magazines.\"\n";
    if (v == "repair") return "Exec: \"Damage control is already on everything they can reach, " + who + ". Hull damage waits for a yard.\"\n";
    if (v == "dock" || v == "tow" || v == "board" || v == "salvage" || v == "land") return "Exec: \"With what, " + who + "? We've no tug, dock or boarding party in this fleet.\"\n";
    if (v == "build" || v == "reinforce" || v == "reinforcements") return "Exec: \"Nobody's coming, " + who + ". We end this with what we brought.\"\n";
    if (v == "surrender") return "Exec: \"Not today, " + who + ".\"\n";
    if (v == "ram") return "Exec: \"Ram her? Through her shields? I'd rather not, " + who + ".\"\n";
    return "Exec: \"Say again, " + who + "? I don't follow '" + verb + "'.\" (type 'help' for commands or 'sel' for the order menu)\n";
}

// ---- numbered order menu: pick who, then a category, then an order, then a target. Every pick runs the raw command it shows.
std::string Console::cmdSel(const std::string& spec) {
    menu_ = MenuState{}; menu_.open = true;
    if (spec.empty()) { menu_.level = 0; return menuShow(); }
    std::string err;
    if (Group* g = findGroup(spec)) { menu_.sel.group = g->id; menu_.spec = g->name; menu_.title = g->name + " (" + w_.contents(g->id) + ")"; }
    else {
        for (auto& q : w_.squads) if (q.side == playerSide && q.alive() && lower(q.callsign) == lower(spec)) { menu_.sel.squad = q.id; menu_.spec = q.callsign; menu_.title = q.callsign + " (going around her carrier)"; }
        if (menu_.sel.squad < 0) {
            auto us = units(spec, err); if (us.empty()) { menu_.open = false; return err + "\n"; }
            for (auto s : us) { menu_.sel.ships.push_back(s->id); menu_.spec += (menu_.spec.empty() ? "" : ",") + s->callsign; menu_.title += (menu_.title.empty() ? "" : ", ") + s->name; }
        }
    }
    menu_.level = 1;
    return menuShow();
}

std::string Console::menuShow() {
    std::string out;
    if (menu_.level == 0) {
        menu_.pickSpecs.clear();
        out = "Who gets the order?\n";
        if (rank == Rank::Admiral) for (auto& g : w_.groups) if (g.alive && g.side == playerSide && g.level == GroupLevel::Group) {
            menu_.pickSpecs.push_back(g.name);
            out += fmt("  %2zu  TG %-8s %-8s %s\n", menu_.pickSpecs.size(), g.number.c_str(), g.name.c_str(), w_.contents(g.id).c_str());
        }
        for (auto& g : w_.groups) if (g.alive && g.side == playerSide && g.level == GroupLevel::Unit) {
            bool mine = false; for (int id : g.ships) if (auto s = w_.ship(id)) if (s->alive() && commands(*s)) mine = true;
            if (!mine || (rank == Rank::Captain)) continue;
            menu_.pickSpecs.push_back(g.name);
            out += fmt("  %2zu  TU %-8s %-8s %s\n", menu_.pickSpecs.size(), g.number.c_str(), g.name.c_str(), w_.contents(g.id).c_str());
        }
        for (auto& s : w_.ships) if (s.side == playerSide && s.alive() && commands(s)) {
            menu_.pickSpecs.push_back(s.callsign);
            out += fmt("  %2zu  %-11s %-8s %s\n", menu_.pickSpecs.size(), "ship", s.callsign.c_str(), (s.name + ", " + lower(s.cls->name)).c_str());
        }
        if (rank == Rank::Admiral) for (auto& q : w_.squads) if (q.side == playerSide && q.alive()) {
            menu_.pickSpecs.push_back(q.callsign);
            out += fmt("  %2zu  %-11s %-8s %d %s (override only)\n", menu_.pickSpecs.size(), "wing", q.callsign.c_str(), q.count, lower(q.cls->name).c_str());
        }
        return out + "   0  close menu\n";
    }
    menu_.items = menuFor(w_, playerSide, menu_.sel, rank);
    if (menu_.items.empty()) { menu_.open = false; return "No orders you can give " + menu_.title + " right now. Menu closed.\n"; }
    if (menu_.level == 1) {
        out = "Orders for " + menu_.title + ":\n";
        auto cats = menuCategories(menu_.items);
        for (size_t i = 0; i < cats.size(); ++i) out += fmt("  %2zu  %s\n", i + 1, cats[i].c_str());
        return out + "   0  close menu\n";
    }
    if (menu_.level == 2) {
        out = menu_.cat + " - " + menu_.title + ":\n"; int n = 0;
        for (auto& it : menu_.items) if (it.category == menu_.cat) out += fmt("  %2d  %s\n", ++n, it.label.c_str());
        return out + "   0  back\n";
    }
    // level 3: target
    menu_.targets.clear();
    switch (menu_.item.target) {
    case TargetKind::Point: {
        const Ship* f = w_.ship(captains->flagship);
        return menu_.item.label + ": type the point as two numbers, x y in spans" + (f ? " (flagship is at " + spans(f->pos.x) + " " + spans(f->pos.y) + ")" : std::string()) + ", or 0 to go back.\n";
    }
    case TargetKind::Contact:
        out = menu_.item.label + " - which contact?\n";
        for (auto& [id, c] : w_.sides[playerSide].contacts) if (!c.gone && c.kind == ObjKind::Ship) { menu_.targets.push_back(c.desig); out += fmt("  %2zu  %s, %s\n", menu_.targets.size(), subjectDesc(id).c_str(), where(-1, c.estPos).c_str()); }
        break;
    case TargetKind::OwnShip:
        out = menu_.item.label + " - which ship?\n";
        for (auto& s : w_.ships) if (s.side == playerSide && s.alive()) { menu_.targets.push_back(s.callsign); out += fmt("  %2zu  %s %s\n", menu_.targets.size(), s.callsign.c_str(), s.name.c_str()); }
        break;
    case TargetKind::Member: {
        out = menu_.item.label + " - which ship?\n";
        const Group* g = w_.group(menu_.sel.group >= 0 ? menu_.sel.group : (menu_.sel.ships.empty() ? -1 : w_.ship(menu_.sel.ships[0])->unit));
        if (g) for (int id : g->ships) if (auto s = w_.ship(id)) if (s->alive()) { menu_.targets.push_back(s->callsign); out += fmt("  %2zu  %s %s\n", menu_.targets.size(), s->callsign.c_str(), s->name.c_str()); }
        break;
    }
    default: break;
    }
    return out + "   0  back\n";
}

std::string Console::menuInput(const std::vector<std::string>& a) {
    std::string c = lower(a[0]);
    int n = (c == "back" || c == "b") ? 0 : std::atoi(a[0].c_str());
    if (n == 0 && !(menu_.level == 3 && menu_.item.target == TargetKind::Point && a.size() >= 2)) {
        if (menu_.level <= 1) { menu_.open = false; return "Menu closed.\n"; }
        --menu_.level; return menuShow();
    }
    auto runItem = [&](const std::string& target) {
        std::string cmd = menu_.item.verb + " " + menu_.spec + (menu_.item.arg.empty() ? "" : " " + menu_.item.arg) + (target.empty() ? "" : " " + target);
        menu_.open = false;                 // run as a raw command, then come back to this selection
        std::string out = "> " + cmd + "\n" + exec(cmd);
        bool stillAlive = !menuFor(w_, playerSide, menu_.sel, rank).empty();
        if (stillAlive) { menu_.open = true; menu_.level = 1; out += "(Back at orders for " + menu_.title + ". Pick another, or 0 to close.)\n"; }
        return out;
    };
    switch (menu_.level) {
    case 0:
        if (n < 1 || n > int(menu_.pickSpecs.size())) return "Pick 1 to " + std::to_string(menu_.pickSpecs.size()) + ", or 0.\n";
        return cmdSel(menu_.pickSpecs[n - 1]);
    case 1: {
        auto cats = menuCategories(menu_.items);
        if (n < 1 || n > int(cats.size())) return "Pick 1 to " + std::to_string(cats.size()) + ", or 0.\n";
        menu_.cat = cats[n - 1]; menu_.level = 2; return menuShow();
    }
    case 2: {
        std::vector<MenuItem> in; for (auto& it : menu_.items) if (it.category == menu_.cat) in.push_back(it);
        if (n < 1 || n > int(in.size())) return "Pick 1 to " + std::to_string(in.size()) + ", or 0.\n";
        menu_.item = in[n - 1];
        if (menu_.item.target == TargetKind::None) return runItem("");
        menu_.level = 3; return menuShow();
    }
    default:
        if (menu_.item.target == TargetKind::Point) {
            if (a.size() < 2 || !isNum(a[1])) return "Two numbers please: x y in spans.\n";
            return runItem(a[0] + " " + a[1]);
        }
        if (n < 1 || n > int(menu_.targets.size())) return "Pick 1 to " + std::to_string(menu_.targets.size()) + ", or 0.\n";
        return runItem(menu_.targets[n - 1]);
    }
}

} // namespace sf
