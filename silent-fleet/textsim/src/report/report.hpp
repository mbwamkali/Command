// Report feed wording: turns engine events into the lines crews and pilots say.
// Any view (text console, 2D table, 3D/Unreal) can use it for its message log, subtitles or voice lines.
#pragma once
#include "sf/world.hpp"
#include <string>

namespace sf {

class Reporter {
public:
    Reporter(const World& w, int side) : w_(w), side_(side) {}
    int flagship = -1;                          // bearings and ranges are measured from here
    std::string format(const Event& e) const;   // one feed line, "" if nothing to say
    std::string describe(int obj) const;        // "K3 (battleship)", "A2 (8 bombers)", what this side knows
    std::string where(int fromObj, Vec2 p) const; // "bearing 045, 12 spans" from the flagship
    std::string speaker(int id) const;          // "Resolute (BB)", "vt3 lead", "Fleet ops"
    std::string clock(double t) const;          // "01:23:45"
    Vec2 refPos(int actor) const;
    int side() const { return side_; }
private:
    const World& w_; int side_;
    int firstShip() const;
};

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string lowerStr(std::string s);
std::string spansStr(double km);

} // namespace sf
