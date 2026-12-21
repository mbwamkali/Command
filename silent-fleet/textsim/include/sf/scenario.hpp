// Scenario files: plain text, one directive per line. Positions are in spans (10 km).
//   name <text>                 brief <text>             seed <n>        limit <minutes>
//   side <index> <player|ai> <name...>
//   search <side> <dx> <dy>     general direction that side's scouts and AI search
//   ship <side> <class> <callsign> <x> <y> <heading> [skill 0..1 or grade: green|trained|regular|veteran|elite] [name...]
//   ailevel <side> <1|2>   AI doctrine for that side's crews (default from tuning.cfg)
//   commander <side> <skill or grade> [aggressive|balanced|cautious] [name...]   the commander running that side
//   chatter <side> full|key|terse   how much that side's crews say in the report feed (views read it)
//   stopon <side> <event names...>  pause a live clock on these events for that side (see evNames(); also strike_inbound)
//   reinforce <side> <minute> <class> <callsign> <x> <y> <heading> [skill] [name...]
//   zone <debris|asteroid|nebula|radiation> <x> <y> <radius_km> [strength 0..1]   space terrain (see data/terrain.cfg)
//   lane <station callsign> <bearing> [width_km]   a cleared exit lane out of the asteroid zone that station sits in
//   glare <bearing> [half_width_deg]   star glare: sensors looking toward that bearing are dazzled
//   start <command...>          console command run at time zero (player side), e.g. "start follow aa1 bb1 0.3"
#pragma once
#include <map>
#include "sf/world.hpp"
#include <string>
#include <vector>

namespace sf {

struct CommanderSpec { double skill = 0.5; std::string temper; std::string name; };   // temper "" = balanced, name "" = unnamed
struct ScenarioExtras {
    std::vector<std::string> startCommands; int playerSide = 0; int rank = 2; /* 0 captain, 1 commodore, 2 admiral */
    std::map<int, int> aiLevel;                    // ailevel <side> <n>
    std::map<int, CommanderSpec> commander;        // commander <side> <skill|grade> [temperament] [name...]
    std::map<int, std::string> chatter;            // chatter <side> full|key|terse
    std::map<int, std::vector<std::string>> stopOn; // stopon <side> <event names...>
};

bool loadScenario(const std::string& path, World& w, ScenarioExtras& extra, std::string& err);
// Same, from text already in memory. `name` labels errors.
bool loadScenarioText(const std::string& text, const std::string& name, World& w, ScenarioExtras& extra, std::string& err);

} // namespace sf
