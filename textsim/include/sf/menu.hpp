// The order menu as data, so every view (text, 2D, 3D) offers the same choices.
// It lists only the orders this selection can actually be given right now, by this commander's rank.
#pragma once
#include "sf/world.hpp"
#include <string>
#include <vector>

namespace sf {

enum class Rank { Captain = 0, Commodore = 1, Admiral = 2 };

struct Selection {
    std::vector<int> ships;   // own ships picked one by one
    int group = -1;           // or a task unit / task group
    int squad = -1;           // or one wing in the air (admiral override only)
};

enum class TargetKind { None, Contact, OwnShip, Point, Member };

struct MenuItem {
    std::string category;     // "Move", "Attack", "Air", "Sensors and stealth", "Supply and repair", "Groups", "Jump", "Override"
    std::string label;        // what the player reads
    std::string verb;         // the console command it maps to; other views map it to the order API
    std::string arg;          // fixed argument after the selection, e.g. "flank" or "torpedo"
    TargetKind target = TargetKind::None;
};

std::vector<MenuItem> menuFor(const World& w, int side, const Selection& sel, Rank rank);
std::vector<std::string> menuCategories(const std::vector<MenuItem>& items);

} // namespace sf
