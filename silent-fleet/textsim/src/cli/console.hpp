// Text frontend: turns typed commands into orders, and the event stream into a report feed
// written in the voice of crews and pilots. Nothing here changes the rules of the simulation.
#pragma once
#include "report.hpp"
#include "sf/battle.hpp"
#include "sf/menu.hpp"
#include "sf/world.hpp"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sf {

class Console {
public:
    Console(World& w, int playerSide);
    // one command; returns text to print. Any command may end with " // why": the reason is noted on the order
    // (World::noteIntent), shown in views and kept in replays.
    std::string exec(const std::string& line);
    std::string tick();                              // one sim step incl. AI; returns feed lines
    std::vector<Event> lastEvents;                   // every event of the last tick(), all sides (for the sim service)
    std::string runFor(double seconds, int stopPrio); // stopPrio > 3 never stops early
    std::string formatEvent(const Event& e) const;
    std::string briefing() const;
    std::string summary() const;
    int verbosity = 1;          // show events with prio >= 3 - verbosity... see feedPasses
    int autoPausePrio = 3;      // live mode pauses on events this important (4 = never)
    bool quit = false;
    bool liveRequest = false; double liveRate = 0; bool pauseRequest = false;
    bool lastTickHadStopEvent = false;
    std::string stopReason;     // why the last tick stopped the clock ("" if it didn't), e.g. "ship_lost: Resolute lost"
    Reporter& reporter() { return rep_; }   // chatter level, line banks
    int playerSide;
    Battle battle;                 // engine driver: crews, AI, replay
    AIController* captains = nullptr; // the player's crews
    std::string scenarioPath;
    Rank rank = Rank::Admiral;  // what this commander may order (scenario 'rank' directive)
private:
    World& w_;
    Reporter rep_;
    std::map<long, double> lastStop_;
    bool feedPasses(const Event& e) const;
    std::string execOne(const std::string& line);
    std::string clock(double t) const;
    std::string speaker(int id) const;
    std::string subjectDesc(int obj) const;
    std::string where(int fromObj, Vec2 p) const;
    int flagship() const;
    std::vector<Ship*> units(const std::string& spec, std::string& err);
    int resolveContact(const std::string& d) const;
    void noteManual(const std::vector<Ship*>& us);
    std::string cmdStatus(const std::string& arg);
    std::string cmdContacts();
    std::string cmdAir();
    std::string cmdMap(double spans);
    std::string cmdClasses(const std::string& arg);
    std::string help() const;
    // groups, carriers, crews, menus
    Group* findGroup(const std::string& spec);
    std::string groupOrder(Group* g, GroupOrder o);
    bool commands(const Ship& s) const;
    std::string cmdOrg();
    std::string cmdGroup(const std::vector<std::string>& a);
    std::string cmdRole(const std::vector<std::string>& a);
    std::string cmdAirJob(const std::vector<std::string>& a);
    std::string cmdOverride(const std::vector<std::string>& a);
    std::string inCharacter(const std::string& verb) const;
    struct MenuState {
        bool open = false; int level = 0;          // 0 pick selection, 1 categories, 2 items, 3 target
        Selection sel; std::string spec, title;
        std::vector<std::string> pickSpecs;        // level 0 choices
        std::vector<MenuItem> items; std::string cat; MenuItem item;
        std::vector<std::string> targets;          // level 3 choices (designations / callsigns)
    } menu_;
    std::string cmdSel(const std::string& spec);
    std::string menuInput(const std::vector<std::string>& a);
    std::string menuShow();
};

} // namespace sf
