// AI captains / opponent. Uses only the order API and its own side's contact table
// (plus a general search direction from the scenario), so it plays under the same fog of war.
#pragma once
#include "sf/world.hpp"
#include <map>
#include <set>
#include <string>

namespace sf {

class AIController {
public:
    explicit AIController(int side) : side_(side) {}
    void update(World& w);            // call every step; thinks every few seconds
    // When the player commands a side, every ship (the flagship too) is crewed by AI.
    // The player gives orders; a ship follows its latest order for 10 minutes, then its
    // captain and crew act on their own judgement again. The flagship is only where the
    // player happens to be aboard: the reference point for bearings in reports.
    int flagship = -1;
    void manualOrder(int shipId, double now) { manualUntil_[shipId] = now + 600; }
    void clearManual(int shipId) { manualUntil_.erase(shipId); torpRunDone_.erase(shipId); }
    bool enabled = true;
    int level = 2;   // doctrine version: 1 = first build, 2 = tuned in the arena (default); also an AI difficulty knob
    enum Feature : unsigned { Focus = 1, Nurse = 2, HuntRaids = 4, MassStrike = 8, FullSpread = 16, ShadeStandoff = 32, FinishCarrier = 64 };
    static constexpr unsigned All = 0xffff;
    unsigned features = Focus | HuntRaids | MassStrike | FullSpread | FinishCarrier | ShadeStandoff;   // set from level by setLevel, or one by one for testing
    void setLevel(int l) { level = l; features = l >= 2 ? (Focus | HuntRaids | MassStrike | FullSpread | FinishCarrier | ShadeStandoff) : 0; }   // level 2 = the doctrine changes that tested even or better
    bool has(unsigned f) const { return (features & f) != 0; }
private:
    int side_;
    double nextT_ = 0;
    std::map<int, double> nextThink_;   // per ship: better crews react sooner
    int groupTag_ = 1;
    std::map<int, double> manualUntil_;
    std::map<int, double> lastStrikeT_, shadeRunUntil_, lastPingT_;
    bool isManual(int id, double now) const;
    void runCarrier(World& w, Ship& s);
    void carrierKeepClear(World& w, Ship& s);
    void runAirTask(World& w, Ship& s);
    void selfPreservation(World& w, Ship& s);
    void runGroupMember(World& w, Ship& s, const Group& g);
    Role effectiveRole(World& w, const Ship& s, const Group& g, int target);
    void groupReport(World& w, const Group& g, const std::string& key, const std::string& text);
    std::map<int, bool> torpRunDone_;
    std::map<int, double> adaptedT_;
    std::map<int, std::string> groupLastReport_;
    void runShade(World& w, Ship& s);
    void runEscort(World& w, Ship& s);
    void runTorpShip(World& w, Ship& s);
    void runGunShip(World& w, Ship& s);
    Ship* nearestCapital(World& w, const Ship& s, bool carriersFirst);
    // doctrine level 2
    int focusTarget(World& w, const Ship& s, double maxKm);   // shared target: hurt, valuable, one we can damage
    bool nurseDamaged(World& w, Ship& s);
    void runShade2(World& w, Ship& s);                        // stand off, full spread, slip away
    bool finishCarrier(World& w, Ship& s);                    // torpedo ships go for a carrier whose air group is spent
    std::map<int, double> withdrawUntil_; std::map<int, Vec2> withdrawTo_;                     // badly hurt ships pull out of the fight
    void trackRaids(World& w);                                // guess where enemy strikes come from
    bool haveRaidGuess_ = false; Vec2 raidGuess_; std::set<int> raidSeen_;
    std::map<int, int> initialBombers_;
    int bestTarget(World& w, const Ship& s, double maxKm, bool preferCarriers);
    void attackIfNew(World& w, Ship& s, int target);
};

} // namespace sf
