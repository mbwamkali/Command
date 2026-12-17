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
#include <string>
#include <vector>

namespace sf {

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
    static bool loadReplay(const std::string& path, std::string& scenarioPath, uint64_t& seed,
                           std::vector<OrderRecord>& orders, std::string& err, double* endT = nullptr);
    void startReplay(std::vector<OrderRecord> orders); // turns every AI off and plays the log back
    bool replaying() const { return replaying_; }
private:
    bool replaying_ = false;
    std::vector<OrderRecord> script_; size_t next_ = 0;
};

} // namespace sf
