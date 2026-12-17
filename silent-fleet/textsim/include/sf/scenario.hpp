// Scenario files: plain text, one directive per line. Positions are in spans (10 km).
//   name <text>                 brief <text>             seed <n>        limit <minutes>
//   side <index> <player|ai> <name...>
//   search <side> <dx> <dy>     general direction that side's scouts and AI search
//   ship <side> <class> <callsign> <x> <y> <heading> [skill 0..1 or grade: green|trained|regular|veteran|elite] [name...]
//   ailevel <side> <1|2>   AI doctrine for that side's crews (default from tuning.cfg)
//   reinforce <side> <minute> <class> <callsign> <x> <y> <heading> [skill] [name...]
//   start <command...>          console command run at time zero (player side), e.g. "start follow aa1 bb1 0.3"
#pragma once
#include <map>
#include "sf/world.hpp"
#include <string>
#include <vector>

namespace sf {

struct ScenarioExtras { std::vector<std::string> startCommands; int playerSide = 0; int rank = 2; /* 0 captain, 1 commodore, 2 admiral */ std::map<int, int> aiLevel; /* ailevel <side> <n> */ };

bool loadScenario(const std::string& path, World& w, ScenarioExtras& extra, std::string& err);
// Same, from text already in memory. `name` labels errors.
bool loadScenarioText(const std::string& text, const std::string& name, World& w, ScenarioExtras& extra, std::string& err);

} // namespace sf
