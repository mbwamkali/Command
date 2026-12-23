// Captain line banks: what crews say at set moments (refusing an order, a new contact, a ship lost...), read from
// data/lines.cfg so writers can add lines without touching code. Flavour only: picking a line never touches the
// World or its random numbers, so the battle is the same whatever is said.
//
// File format:
//   [moment]                       refuse, adapt, aye, contact, identified, ship_lost, low_ammo, torp_inbound, under_attack
//   text with {placeholders}       a line anyone may say
//   cond cond :: text              a line only for speakers that meet every condition
// Conditions: morale<0.4  morale>0.7  skill>=0.7  skill<0.3  veteran (skill >= 0.7)  green (skill < 0.3)
//             faction=directorate|reach   (matched against the speaker's side name)
// Placeholders: {reason} {target} {ship} {bearing} {range} {weapon} {count}
// Every refuse and adapt line must carry {reason}: the crew always says why.
#pragma once
#include <map>
#include <string>
#include <vector>

namespace sf {

struct LineSpeaker { double morale = 1.0, skill = 0.5; std::string faction; };   // faction: the side's name, any case

class LineBank {
public:
    bool load(const std::string& path, std::string& err);
    bool loadText(const std::string& text, const std::string& name, std::string& err);
    // Lines for a moment that this speaker may say (pointers stay valid while the bank lives).
    std::vector<const std::string*> fitting(const std::string& moment, const LineSpeaker& who) const;
    size_t count(const std::string& moment) const;
    std::vector<std::string> moments() const;
    static const std::vector<std::string>& knownMoments();
private:
    struct Cond { enum Kind { MoraleLt, MoraleGt, SkillGe, SkillLt, Faction } kind; double v = 0; std::vector<std::string> factions; };
    struct Line { std::vector<Cond> conds; std::string text; };
    std::map<std::string, std::vector<Line>> lines_;
    static bool fits(const Line& l, const LineSpeaker& who);
};

// Replaces {name} with vars[name]; unknown names are left as they are.
std::string fillLine(const std::string& tmpl, const std::map<std::string, std::string>& vars);

} // namespace sf
