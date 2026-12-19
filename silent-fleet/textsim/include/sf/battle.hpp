// Battle: the one object a frontend (text console, 2D table, Unreal) drives.
// It owns the AI crews for every side and the replay player, and advances the world one step at a time.
//
//   Battle b(world, playerSide);
//   loop: b.world.apply(order) / b.world.orderMove(...)   <- orders from the player's UI
//         auto events = b.tick();                           <- one simulated second
//         draw from b.world state (interpolate prevPos -> pos), show events for your side
#pragma once
#include "sf/ai.hpp"
#include "sf/world.hpp"
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace sf {

// What a replay file says about each side's commander (header lines "commander <side> <grade> <temperament> <name>").
struct ReplayCommander { int side = -1; std::string grade, temper, name; };
struct ReplayInfo { std::vector<ReplayCommander> commanders; };

class Battle {
public:
    Battle(World& w, int playerSide);
    World& world;
    int playerSide;
    std::vector<std::unique_ptr<AIController>> ais;   // one per side; the player's side = its crews
    AIController& crews() { return *ais[playerSide]; }

    // One simulated second: crews and AI think, any replayed orders due now are issued, the world steps.
    // Returns every event of the step for all sides; filter by Event::side for one side's view.
    std::vector<Event> tick();

    // Replays. A replay is the scenario, the seed and the order log; the sim is deterministic,
    // so re-issuing the orders at the same times rebuilds the same battle (AI orders are in the log too).
    bool saveReplay(const std::string& path, const std::string& scenarioPath, std::string& err) const;
    // Intents ("intent <order index> <text>" lines) come back on the orders; commanders into `info` if given.
    static bool loadReplay(const std::string& path, std::string& scenarioPath, uint64_t& seed,
                           std::vector<OrderRecord>& orders, std::string& err, double* endT = nullptr, ReplayInfo* info = nullptr);
    void startReplay(std::vector<OrderRecord> orders); // turns every AI off and plays the log back
    bool replaying() const { return replaying_; }

    // Pause on chosen events. Each side lists the event kinds that should stop the clock (a view's live mode, a
    // tool's run loop). tick() marks the first matching event of the step for that side (or for everyone, side -1).
    // Read-only for the rules: nothing in the battle changes when a stop fires.
    void setStopOn(int side, std::set<Ev> kinds);
    // Same by name (evName), plus "strike_inbound" (a new air contact). Unknown names: false and err.
    bool setStopOnNames(int side, const std::vector<std::string>& names, std::string& err);
    const std::set<Ev>& stopOn(int side) const;
    bool stopped() const { return stopped_; }          // the last tick() hit a stop event
    const Event& stopEvent() const { return stopEv_; }
    int stopSide() const { return stopSide_; }          // which side's list it matched
    std::string stopName() const;                       // "ship_lost", "strike_inbound"...
private:
    std::vector<std::set<Ev>> stopOn_; std::vector<char> stopRaid_;
    bool stopped_ = false; Event stopEv_; int stopSide_ = -1; bool stopWasRaid_ = false;
    void checkStops(const std::vector<Event>& events);
    bool replaying_ = false;
    std::vector<OrderRecord> script_; size_t next_ = 0;
};

} // namespace sf
