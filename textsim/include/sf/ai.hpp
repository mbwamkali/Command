// AI captains / opponent. Uses only the order API and its own side's contact table
// (plus a general search direction from the scenario), so it plays under the same fog of war.
#pragma once
#include "sf/world.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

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
    // Experience matters (Jared 2026-12-20): counts for the arena
    int waves = 0;    // bomber strike waves launched
    int pushes = 0;   // regroup: renewed pushes (battle line and aircraft together)
    void manualOrder(int shipId, double now) { manualUntil_[shipId] = now + 600; }
    void clearManual(int shipId) { manualUntil_.erase(shipId); torpRunDone_.erase(shipId); }
    bool enabled = true;
    // Operation objectives (Midway-style scenarios): the enemy station to take, and our own station to hold.
    int takeObjective = -1, holdObjective = -1;
    // Attacker plan for the Outpost operation: 0 none (naive), 1 carrier knockout, 2 Shade ambush first,
    // 3 decoy and hammer, 4 suppress the station, then storm. Plans 1-4 keep the battle line with the carriers
    // and out of the station's gun range until its guns are wrecked.
    int plan = 0;          // 6 = draw them out: bait goes forward, the main strike hits the Outpost once its defenders are overextended
    std::set<int> decoy;   // plan 3: ships that go forward as bait
    bool overext_ = false; // plan 6: last judgement of whether the Outpost is overextended
    bool homeGuard = false; // defender doctrine: carriers stay within 100 km of the station they hold, a fighter reserve stays home,
                            // and decks are spent only on carriers and capital ships (won't take the bait)
    double holdRadiusKm = 150;   // defenders don't chase targets further than this from the station they hold
    // The commander running this side (history lessons, Jared 2026-12-18). Experience decides which veteran
    // habits they know (picket screens, radar interception, doubting lone reports, spotting bait, hunting
    // pickets, timing strikes for an open bay shield); temperament decides what they chase and how far.
    enum Temper { Balanced = 0, Aggressive = 1, Cautious = 2 };
    double cmdSkill = 0.5; int temper = Balanced;
    // The commander's plot (speed-up 2026-12-26): contacts in id order in one block of memory, so walking it is cheap.
    // clear() keeps the storage, and emplace() must be called in rising id order.
    class Plot {
        using Entry = std::pair<int, Contact>;
        std::vector<Entry> v_; size_t n_ = 0;
        std::vector<int> ships_, air_;
        size_t lower(int id) const { return size_t(std::lower_bound(v_.begin(), v_.begin() + long(n_), id, [](const Entry& e, int k) { return e.first < k; }) - v_.begin()); }
    public:
        const Entry* begin() const { return v_.data(); }
        const Entry* end() const { return v_.data() + n_; }
        const Entry* find(int id) const { size_t i = lower(id); return i < n_ && v_[i].first == id ? v_.data() + i : end(); }
        Entry* find(int id) { size_t i = lower(id); return i < n_ && v_[i].first == id ? v_.data() + i : v_.data() + n_; }
        size_t count(int id) const { return find(id) != end() ? 1 : 0; }
        void clear() { n_ = 0; }
        void emplace(int id, const Contact& c) { if (n_ < v_.size()) { v_[n_].first = id; v_[n_].second = c; } else v_.emplace_back(id, c); ++n_; }
        // The enemy ships (or aircraft) that aren't gone, in the same order. Kept as positions, so a copied commander is safe.
        struct View {
            const Entry* base; const std::vector<int>& at;
            struct It { const Entry* base; const int* p; const Entry& operator*() const { return base[*p]; } It& operator++() { ++p; return *this; } bool operator!=(const It& o) const { return p != o.p; } };
            It begin() const { return {base, at.data()}; }
            It end() const { return {base, at.data() + at.size()}; }
        };
        View ships() const { return {v_.data(), ships_}; }
        View air() const { return {v_.data(), air_}; }
        void index() {   // call once the plot is filled
            ships_.clear(); air_.clear();
            for (size_t i = 0; i < n_; ++i) if (const Contact& c = v_[i].second; !c.gone) { if (c.kind == ObjKind::Ship) ships_.push_back(int(i)); else if (c.kind == ObjKind::Air) air_.push_back(int(i)); }
        }
    };
    const Plot& plot() const { return plot_; }
    bool radioSilence = false;
    // card 1: what an experienced base commander asks HQ for before the siege (class keys); a green one asks for nothing
    std::vector<std::string> requests(const World& w) const;   // reports go by lamp or courier: much slower (card 3)
    bool experienced(const World& w) const { return cmdSkill >= w.db().tuning.experienced_at - 1e-9; }
    static int temperFromName(const std::string& n) { return n == "aggressive" ? Aggressive : n == "cautious" ? Cautious : Balanced; }
    static const char* temperName(int t) { return t == Aggressive ? "aggressive" : t == Cautious ? "cautious" : "balanced"; }
    int level = 2;   // doctrine version: 1 = first build, 2 = tuned in the arena (default); also an AI difficulty knob
    enum Feature : unsigned { Focus = 1, Nurse = 2, HuntRaids = 4, MassStrike = 8, FullSpread = 16, ShadeStandoff = 32, FinishCarrier = 64 };
    static constexpr unsigned All = 0xffff;
    unsigned features = Focus | HuntRaids | MassStrike | FullSpread | FinishCarrier | ShadeStandoff;   // set from level by setLevel, or one by one for testing
    void setLevel(int l) { level = l; features = l >= 2 ? (Focus | HuntRaids | MassStrike | FullSpread | FinishCarrier | ShadeStandoff) : 0; }   // level 2 = the doctrine changes that tested even or better
    bool has(unsigned f) const { return (features & f) != 0; }
private:
    int side_;
    // card 3: the commander's plot. What this side's sensors know reaches the commander after a report delay, and a
    // commander who isn't experienced doesn't act on a lone, unconfirmed report. Contacts close to one of our ships
    // are seen by its own crew at once. Every decision below reads this plot, not the raw sensor picture.
    Plot plot_; bool plotBuilt_ = false;
    void rebuildPlot(World& w);
    double nextT_ = 0;
    // regroup (tuning regroup): 0 normal, 1 pulling back and rearming, 2 pushing in
    int rgPhase_ = 0, rgTries_ = 0; double rgT_ = 0, rgHold_ = 0, lastWaveT_ = -1e9; int rgBombers0_ = -1; Vec2 rgRally_;
    void regroupCheck(World& w);
    bool regroupShip(World& w, Ship& s);
    bool doctrineHunt(World& w, Ship& s);
    void coverStation(World& w); double coverT_ = -1e9;
    std::map<int, double> nextThink_;   // per ship: better crews react sooner
    int groupTag_ = 1;
    std::map<int, double> manualUntil_;
    std::map<int, double> lastStrikeT_, shadeRunUntil_, lastPingT_;
    bool isManual(int id, double now) const;
    bool outsideHold(World& w, Vec2 p) const;
    bool enemyCarriersKnown(World& w) const;
    bool goRearm(World& w, Ship& s);
    const Ship* enemyStation(World& w) const;
    bool stationGunsUp(World& w) const;
    bool lineReleased(World& w) const;
    bool holdStrikes(World& w, const Ship& s) const;
    bool overextended(World& w) const;   // plan 6: the station's carriers or strike aircraft are far away
    void runArmShip(World& w, Ship& s);
    void runConvoy(World& w, Ship& s);
    bool runMarines(World& w, Ship& s);   // card 8: once the station's guns are wrecked, put the marines aboard
    // card 1: the picket screen
    std::map<int, Vec2> pickets_; bool picketsSet_ = false; std::map<int, double> picketFallBackT_;
    void postPickets(World& w);
    bool runPicket(World& w, Ship& s);
    void vectorFighters(World& w);                       // card 2: radar-guided interception
    int huntTarget(World& w, const Ship& cv);            // card 9: an enemy light ship screening their station
    int bayWindowTarget(World& w) const;                 // card 5: an enemy carrier about to recover a returning raid
    std::map<int, double> huntedT_;
    // fleet battles (tuning fleet_search ... break_off_hull)
    std::map<int, int> committed_;   // strike_coord: bombers in the air against each target, whole fleet
    bool openSpace() const { return takeObjective < 0 && holdObjective < 0; }
    int strikeCap(World& w, int id) const;
    Ship* nearestOwnCarrier(World& w, const Ship& s);
    double temperScale(double aggressive, double cautious) const { return temper == Aggressive ? aggressive : temper == Cautious ? cautious : 1.0; }    // card 7: sail to the station, hand over the cargo, go home and jump out   // anti-radiation missile ship: creep in, kill radars, go home
    bool keepWithCarriers(World& w, Ship& s);
    bool advanceDecoy(World& w, Ship& s);
    int aimFor(World& w, const Ship& st, Comp usual) const;   // coast guns: which part the fleet hits next
    bool assaultGo_ = false; double assaultT_ = -1;            // plan 7: the battle line goes in (once both forces are in place)
    void assaultCheck(World& w);
    bool holdOff(World& w) const { return stationGunsUp(w) && !(plan == 7 && assaultGo_); }   // stay out of the station's reach for now
    int secondProng(World& w, const Ship& s) const;           // coast guns: 1 = this ship belongs to the force that comes in from the other side
    static Comp nextPart(const Ship& st, std::initializer_list<Comp> order);
    bool pursueObjective(World& w, Ship& s);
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
    // speed-up (2026-12-21): this side's capital ships and line cruisers by index (a ship's side and class never change)
    std::vector<size_t> capIdx_, cruIdx_; size_t capShips_ = size_t(-1); const Ship* capData_ = nullptr;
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
    // Commander hunches (hunch_*): rolled on their own dice so the battle's dice are untouched; the AI acts on the
    // result as its own judgement. hunchLog keeps what was felt, for reports and the officers' voices.
    void hunches(World& w);
    bool hunchRoll(World& w, bool right);
    Rng hunchRng_{1}; bool hunchSeeded_ = false;
    std::set<int> hunchSeen_, doubtSeen_;
    std::map<int, double> doubted_;                 // gut roll: reports the commander won't act on until confirmed
    std::map<int, const ShipClass*> guessCls_;      // gut roll: what the commander reads the contact to be instead
    const ShipClass* cl(const Ship* t, int id) const { auto it = plot_.find(id); return it != plot_.end() && it->second.cls ? it->second.cls : t->cls; }   // the believed class               // enemy ship contacts already weighed
    bool distraction_ = false; double distractionUntil_ = -1;
    bool alert_ = false; bool quietRolled_ = false; double lastEnemyT_ = 0;
    double lastHunchScoutT_ = -1e9; int fleetPts_ = -1;   // our own fleet at the start (stations not counted): the size of force we expect
public:
    std::vector<std::pair<double, std::string>> hunchLog;   // (time, the commander's hunch in words)
    int hunchesRight = 0, hunchesWrong = 0;
private:
    void attackIfNew(World& w, Ship& s, int target);
};

} // namespace sf
