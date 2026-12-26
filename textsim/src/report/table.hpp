// Table frame: everything a commander's planning-table view draws for one side, in one call.
// The browser sketch, a 2D table and the Unreal table all draw from this, so none of them
// reads raw World state and none can show what the side's crews haven't found.
//
//   TableView table(world, mySide);
//   each frame:  TableFrame f = table.frame(foldKm);     // foldKm = how close (in km) escorts must be
//                                                        // to their unit leader to fold into its marker
//   after each b.tick(): table.addEvents(events);         // feeds the plot log
#pragma once
#include "report.hpp"
#include "sf/world.hpp"
#include <deque>
#include <string>
#include <vector>

namespace sf {

struct TableMarker {
    ViewObject v;                   // v.desig: own callsign ("bb1") or contact designation ("K3"), what orders name                   // identity, contact level, positions (interpolate prevPos -> pos)
    std::string typeCode;           // "BB", "CV", "CLAA"... for ships; craft abbrev for squadrons; "?" until identified
    std::string label;              // own ship: hull designation "BB-1"; contact: "K3" or "K3 · BB"; squadron: callsign
    std::string subLabel;           // own ship: name; contact: class name, "unknown contact" or "last known"
    std::string className;          // "Battleship" once known, else ""
    std::string unitLabel;          // own ships: task unit number and name, "TU 1.1.1 Alpha"
    int unit = -1;                  // own ships: Group id of its task unit
    bool cloaked = false;
    int foldedInto = -1;            // own ship drawn inside this leader's marker (skip drawing it)
    std::vector<std::string> foldedTypes; // on a leader: type codes folded into it, largest first
    bool hasCourse = false; Vec2 courseTo; // own ships under a move order: where they are heading
    World::SensorRanges ranges;     // own ships: current radar, gun, hearing... ranges in km
    double hullFrac = 1, shieldFrac = 1; // own ships, 0..1
    std::string speed;              // own ships: "cruise", "flank"...
    double lengthKm = 0;            // ships of known class: hull length, for silhouettes drawn to scale up close
    double gunKm = 0, gunMaxKm = 0; // identified enemy ships: their class's effective and maximum gun range
    // own ships: what was ordered, and what the captain is actually doing; offOrders when the two differ
    std::string ordered, doing; bool offOrders = false;
    // enemy ships: what our sensors make of their state. statusLevel: 0 nothing yet, 1 rough bands, 2 close look
    // (bands of 10%), 3 exact (testing). hullEst/shieldEst are 0..1 midpoints, -1 unknown; status is the words.
    int statusLevel = 0; double hullEst = -1, shieldEst = -1; std::string status;
    int samsLeft = 0, samsMax = 0;  // own ships with AA missiles (air defence mix): left / full load; samsMax 0 = none
};

// A ship destroyed during the battle, where it died (own losses, and enemy ships this side saw go).
struct TableWreck { int id = -1; Vec2 pos; bool own = false; std::string typeCode, label; double heading = 0, sunkT = 0; };

struct TableShell { Vec2 pos; Vec2 origin; Vec2 aim; bool own = true; bool coast = false; }; // one shell in flight (tracer); coast = from a station's coast battery

struct TableLogLine { double t = 0; int prio = 1; Ev kind = Ev::Note; std::string text; };

struct TableFrame {
    double t = 0;
    std::vector<TableMarker> markers;
    std::vector<TableShell> shells;
    std::vector<Impact> impacts;     // landings during the last step that this side can see
    std::vector<Impact> flak;        // AA fire during the last step that this side can see (p = squadron under fire, side = firing side)
    std::vector<TableShell> missiles; // AA missiles in flight this side can see: pos, origin = launch point, aim = target squadron
    std::vector<TableShell> ciws;     // close-in mounts firing at torpedoes during the last step: origin = ship, pos = torpedo
    const std::deque<TableLogLine>* log = nullptr; // newest first
    std::vector<TableWreck> wrecks;  // newest first
};

class TableView {
public:
    TableView(const World& w, int side);
    TableFrame frame(double foldKm = 0) const;
    // Adds this side's report lines for a step's events. Returns the highest priority added (-1 if none),
    // so the view can drop time compression on notable news.
    int addEvents(const std::vector<Event>& events);
    // Adds a line of your own (a crew's answer to an order, for example) to the plot log.
    void addNote(double t, int prio, const std::string& text);
    std::string hullNumber(int shipId) const; // "BB-1"
    // Rewrites a crew answer's leading speaker from the raw callsign to what the table shows:
    // "bb1: aye." -> "BB-1 Resolute: aye.", "cv1 (Lark): ..." -> "CV-1 Lark: ...", "cv1 air boss: ..." -> "CV-1 Lark air boss: ...".
    std::string speaker(const std::string& line) const;
    const Reporter& reporter() const { return rep_; }
    size_t maxLog = 200;
    uint64_t logSeq() const { return logSeq_; }   // lines ever added (the newest is number logSeq()); for sending only new lines
    bool exactEnemyStatus = false; // testing: show enemy hull and shields exactly once identified
private:
    const World& w_; int side_;
    Reporter rep_;
    std::deque<TableLogLine> log_; uint64_t logSeq_ = 0;
    std::vector<std::pair<int, double>> sunk_; // ship id, time this side learned it was destroyed
    void enemyStatus(TableMarker& m) const;
    void orderedAndDoing(TableMarker& m, const Ship& s) const;
};

} // namespace sf
