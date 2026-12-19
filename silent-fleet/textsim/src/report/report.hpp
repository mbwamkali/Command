// Report feed wording: turns engine events into the lines crews and pilots say.
// Any view (text console, 2D table, 3D/Unreal) can use it for its message log, subtitles or voice lines.
#pragma once
#include "lines.hpp"
#include "sf/math.hpp"
#include "sf/world.hpp"
#include <map>
#include <string>
#include <utility>

namespace sf {

// How much a side's crews say. Full: everything, in their own voices (as always). Key: only events of priority 2+.
// Terse: priority 2+ as short factual lines with no crew voice ("BB-1: K3 identified as BB, 045, 12 spans").
enum class Chatter { Full, Key, Terse };
const char* chatterName(Chatter c);
bool chatterFromName(const std::string& n, Chatter& out);

class Reporter {
public:
    Reporter(const World& w, int side) : w_(w), side_(side), rng_(w.seed * 1000003ull + uint64_t(side) * 7919ull + 17ull) {}
    int flagship = -1;                          // bearings and ranges are measured from here
    Chatter chatter = Chatter::Full;
    const LineBank* lines = nullptr;            // captain line banks (data/lines.cfg); null = the built-in wording
    std::string format(const Event& e) const;   // one feed line, "" if nothing to say
    std::string terse(const Event& e) const;    // the Terse wording of one event (no clock), "" if nothing to say
    // A crew line for a moment ("refuse", "adapt", "aye", "contact"...) from the line bank, spoken by ship `speakerId`,
    // with {placeholders} filled from vars. Falls back to `fallback` when no bank line fits. Uses the reporter's own
    // random numbers (seeded from the battle seed and side), never the World's, and doesn't repeat the speaker's last
    // line for that moment when it has another.
    std::string crewLine(const std::string& moment, int speakerId, const std::map<std::string, std::string>& vars, const std::string& fallback) const;
    // A staff note (World::staffNote, "@moment|k=v|#default"): the officer who speaks, and their words from the bank.
    bool staffLine(const Event& e, std::string& who, std::string& msg) const;
    std::string describe(int obj) const;        // "K3 (battleship)", "A2 (8 bombers)", what this side knows
    std::string where(int fromObj, Vec2 p) const; // "bearing 045, 12 spans" from the flagship
    std::string speaker(int id) const;          // "Resolute (BB)", "vt3 lead", "Fleet ops"
    std::string clock(double t) const;          // "01:23:45"
    Vec2 refPos(int actor) const;
    int side() const { return side_; }
private:
    const World& w_; int side_;
    mutable Rng rng_;
    mutable std::map<std::pair<std::string, int>, const std::string*> lastLine_;
    int firstShip() const;
};

// "BB-1": a ship's hull designation, numbered by type within its side in setup order.
std::string hullNumber(const World& w, int shipId);

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string lowerStr(std::string s);
std::string spansStr(double km);

} // namespace sf
