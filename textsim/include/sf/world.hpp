// The battle simulation core. No input/output here: the frontend (text console now,
// a renderer or Unreal later) issues orders through World's order API, calls step(),
// and reads world state plus the structured event stream.
#pragma once
#include "sf/data.hpp"
#include "sf/math.hpp"
#include <array>
#include <deque>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace sf {
struct SensorGrid;

enum class SpeedSet { Stop, Quiet, Cruise, Flank };
enum class FireMode { Free, Return, Hold };
enum class AmmoPick { Auto, AP, HE };
enum class DmgType { Beam, HE, AP, Torp };
enum class Comp { Engines, Sensors, Guns, ShieldGen, Bays, Stores, Yard, Count };   // Stores = a station's supply silos; Yard = a station's repair yard
enum class CompState { Ok, Damaged, Destroyed };
enum class Status { Active, Sunk, Jumped, Landed, Lost };
const char* compName(Comp c);
const char* speedName(SpeedSet s);

struct ShipOrder {
    enum Kind { None, Move, Follow, Attack, Retreat } kind = None;
    Vec2 dest;
    int target = -1;      // object id: leader (Follow) or enemy (Attack)
    double param = 3;     // follow distance km
};

struct LaunchReq {
    std::string craft; int count = 0;
    int mission = 0; int target = -1; Vec2 point; int guard = -1;
    double readyAt = 0; int groupTag = 0;
};

// One coast battery of a station (tuning coast_guns): its own part, with its own damage, magazine and arc.
struct CoastBattery {
    double facing = 0;   // middle of its arc, degrees from the station's bow
    double readyT = 0; int rounds = 0;
    CompState state = CompState::Ok; double dmg = 0, hitT = 0, rebuild = 0;
};

struct Ship {
    int id = -1, side = 0;
    const ShipClass* cls = nullptr;
    std::string callsign, name;
    Status status = Status::Active;
    double skill = 0.5;
    double morale = 1.0;          // falls when an admiral goes around this captain, or under heavy losses
    int unit = -1;                // task unit (Group id) this ship belongs to
    int role = 0;                 // Role (see below) set by the player inside a unit; 0 = captain's choice
    int roleTarget = -1;          // for Cover: the ship to protect
    // carrier tasking: the job the admiral gave this carrier (the carrier picks what to launch)
    int airTask = 0; int airTaskTarget = -1; Vec2 airTaskPoint; double airTaskSetT = -1e9;
    Vec2 pos; double heading = 0, speed = 0; // km/h
    Vec2 prevPos; double prevHeading = 0;   // state one step ago, so a view can interpolate between steps
    SpeedSet speedSet = SpeedSet::Cruise;
    double wantHeading = 0; bool steering = false;
    ShipOrder order; bool evade = false; double evadeTimer = 0; double evadeOffset = 0;
    double dodgeHeading = 0, dodgeUntil = -1;   // crew's turn to throw off a heard torpedo spread
    int crewAct = 0;   // what the crew did on its own last step, for the table only (never read by the rules): 0 nothing, 1 turned away from a torpedo track, 2 dodged a heard spread
    FireMode fire = FireMode::Free; AmmoPick ammo = AmmoPick::Auto;
    double shield = 0, hull = 0, lastHitT = -1e9;
    double shellLeft = 0; bool emittersLost = false;
    double shellSpare = 0;                    // spare shell modules aboard (raw points, follow-up 5)
    int secLeft = 0; double secReadyT = 0;    // secondary battery magazine and reload (follow-up 1)
    std::array<int, 2> baysLost{};            // bays wrecked on each face (follow-up 2)
    bool recharging = false; double interposeUntil = -1e9;   // follow-ups 3 and 4   // tentative: physical shield shell (raw torpedo-equivalent points left)
    std::array<CompState, size_t(Comp::Count)> comp{};
    std::array<double, size_t(Comp::Count)> compDmg{};   // stations: damage taken by each part
    double supplyLeft = 0, lastRebuildT = 0; bool rearming = false;
    double lastPartWreckT = -1e9; int raidPart = -1; int raidWrecks = 0;   // stations: a raid wrecks only its target (Jared 2026-12-18)
    int aimPart = -1;   // stations: the part the attacker's strikes are aimed at (-1 = any)
    // coast guns (empty unless tuning coast_guns = 1). In aimPart, raidPart and part events, Comp::Count + i means battery i.
    std::vector<CoastBattery> coast; bool turning = false; int coastShots = 0, coastHits = 0; double turnedDeg = 0;
    CompState& partState(int i) { return i < int(Comp::Count) ? comp[size_t(i)] : coast[size_t(i) - size_t(Comp::Count)].state; }
    double& partDmg(int i) { return i < int(Comp::Count) ? compDmg[size_t(i)] : coast[size_t(i) - size_t(Comp::Count)].dmg; }
    double& partHitT(int i) { return i < int(Comp::Count) ? compHitT[size_t(i)] : coast[size_t(i) - size_t(Comp::Count)].hitT; }
    double& partRebuild(int i) { return i < int(Comp::Count) ? rebuildProgress[size_t(i)] : coast[size_t(i) - size_t(Comp::Count)].rebuild; }
    bool coastWorking(size_t i) const { return i < coast.size() && coast[i].state != CompState::Destroyed && heldBy[size_t(Comp::Guns)] == side; }   // the gun crews' section covers the batteries too
    double repairProgress = 0; int lastRepairIdx = -1;
    std::array<double, size_t(Comp::Count)> compHitT{};       // when each part last got worse (green crews repair in that order)
    std::array<double, size_t(Comp::Count)> rebuildProgress{}; // stations: hours of yard work done on each part
    int salvosLeft = 0; double gunReadyT = 0; int gunTarget = -1;
    int torpsLeft = 0; double torpReadyT = 0;
    int samsLeft = 0; double samNext = 0;   // air defence mix: missiles left, next launch
    int armsLeft = 0; double armReadyT = 0; bool jamming = true;   // anti-radiation missiles; jammer switched on (if fitted)
    bool cloaked = false; double battery_s = 0;
    double lastFiredT = -1e9, lastLaunchT = -1e9, pingReadyT = 0, pingLoudUntil = -1e9;
    double underFireReportT = -1e9;
    std::map<std::string, int> hangar; int airTorps = 0;
    std::deque<LaunchReq> launchQ; double baysOpenUntil = -1e9;
    double bayLowerDoneT = -1e9;
    // card 7 (Jared 2026-12-18): supply convoys. A convoy ship sails to its station, hands over stores and replacement
    // fighters, then goes home and jumps out. Escorts carry no cargo.
    // card 8 (Jared 2026-12-18): marines aboard; a station's garrison and boarders per section (its parts), and who holds each
    int marinesLeft = 0;
    std::array<double, size_t(Comp::Count)> garrison{}, boarders{}; std::array<int, size_t(Comp::Count)> heldBy{}; int boarderSide = -1;
    bool captured() const { if (!cls->station) return false; for (Comp c : {Comp::Guns, Comp::Bays, Comp::ShieldGen, Comp::Stores, Comp::Yard}) if (heldBy[size_t(c)] == side) return false; return true; }
    int convoyTo = -1; std::string cargoCraft; int cargoFighters = 0; bool delivered = false; Vec2 convoyHome;   // bay shield: lowering finishes at this time (launch and recovery wait for it)
    bool jumping = false; double jumpDoneT = 0;
    bool engagedReported = false; int lastEngagedTarget = -1;
    std::string intent;   // the commander's note on why this ship has its current order (World::noteIntent); never read by the rules
    bool alive() const { return status == Status::Active; }
    double maxSpeed() const;
    // unit vector of the heading (speed-up 2026-12-26): worked out again only when the heading changes
    mutable double headingVFor = -1e9; mutable Vec2 headingV_;
    const Vec2& headingV() const { if (headingVFor != heading) { headingVFor = heading; headingV_ = headingVec(heading); } return headingV_; }
};

enum class Mission { CAP, Strike, Escort, Scout, Return };
const char* missionName(Mission m);

struct Squadron {
    int id = -1, side = 0;
    const CraftClass* cls = nullptr;
    std::string callsign;
    Status status = Status::Active;
    int count = 0, launched = 0; double dmgPool = 0;
    int home = -1;
    Vec2 pos; double heading = 0;
    Vec2 prevPos; double prevHeading = 0;
    Mission mission = Mission::CAP;
    int guard = -1;       // CAP: ship guarded; Escort: squadron escorted
    int target = -1;      // Strike: enemy object id
    Vec2 point;           // Scout / Strike fallback point
    int torpsEach = 0;
    int runsLeft = 1;     // bomber passes still to make (tuning bomber_runs): two launchers, fire a pair, reload, fire again
    bool swinging = false; // between passes: looping wide outside the AA (toward point) while the launchers reload
    double reloadUntil = -1;   // launchers loaded again at this time
    bool holding = false, setupDone = false; double holdUntil = -1;   // bomber_together: waiting at the set-up point for the rest of the strike
    int mainTarget = -1;  // bomber_flak_first: the strike's real target while the first pass goes for its escorts' point defence
    double launchedT = 0, enduranceLeft_s = 0, boostLeft_s = 0;
    int engagedWith = -1; bool arrivedReported = false, bingoReported = false;
    double searchUntil = -1;
    int groupTag = 0;
    int vectorTo = -1;    // CAP: enemy air contact the fighter controller vectored us onto by radar (card 2)
    double skill = 0.5;   // pilots: taken from the carrier's air group at launch
    bool alive() const { return status == Status::Active; }
};

struct Torpedo {
    int id = -1, side = 0, launcher = -1, target = -1;
    const TorpClass* cls = nullptr;
    Vec2 pos; double heading = 0, rangeLeft = 0, hp = 0;
    Vec2 prevPos;
    bool alive = true; bool homing = false;
};

struct ShellImpact { Vec2 p; };
// An anti-air missile in flight (tuning aa_mix): it chases one squadron and kills one craft on a hit.
struct AAMissile { int side = 0, firer = -1, target = -1; Vec2 pos, prevPos, from; double t0 = 0; bool alive = true; };   // from = launch point (views draw the trail)
struct GunStreak { Vec2 from, to; int side = 0, firer = -1; };   // a close-in mount firing at a torpedo (views only)

struct Salvo {
    int side = 0, firer = -1, target = -1;
    double fireT = 0, impactT = 0, damage = 0; DmgType type = DmgType::AP;
    Vec2 origin;                       // where the shells left the gun (for tracers: see World::shellPos)
    std::vector<Vec2> points;
    bool coast = false;                // fired by a station's coast battery
};

enum class ContactLevel { None = 0, Blip = 1, Contact = 2, Identified = 3 };
enum class ObjKind { Ship, Air, Torp };

struct Contact {
    int obj = -1; ObjKind kind = ObjKind::Ship;
    std::string desig;
    ContactLevel level = ContactLevel::None, best = ContactLevel::None;
    double firstSeen = 0, lastSeen = -1e9;
    Vec2 estPos, estVel;
    bool lost = false, gone = false; // gone: confirmed destroyed/jumped/landed
    // What this side believes the ship is, from its crews' reports (report_err): may be wrong until a close look or a
    // better crew corrects it. With report errors off it is always the true class. AI decisions read this.
    const ShipClass* cls = nullptr;
};

struct SideState {
    std::string name; bool ai = false;
    std::map<int, Contact> contacts;
    int nextDesig = 1, nextAirDesig = 1;
    Vec2 searchDir{0, 1};
    double pingRevealUntil = -1e9; Vec2 pingPos; double pingRadius = 0;
    int startPoints = 0;
    bool retreating = false;
    double lastTorpWarnT = -1e9;
    int reportsWrong = 0, reportsFixed = 0;   // crew report errors on this side (report_err): wrong classes reported, and corrected
    double cmdSkill = 0.5;   // the side's commander (set with the AI's commander); decides repair triage
    std::string cmdName;     // the commander's name, for reports and replays ("" = unnamed); flavour only
    std::string cmdTemper;   // "aggressive", "balanced", "cautious" ("" = not set); the AI reads its own copy
};

enum class Ev {
    NewContact, NewForce, ContactIdentified, ContactLost, ContactReacquired, ContactDestroyed,
    Engaging, UnderFire, SalvoResult, ShieldsDown, ShieldsRestored, Component, Repaired,
    ShipLost, ShipHeavyDamage, TorpsLaunched, TorpsInbound, TorpHit, TorpsShotDown,
    SquadronLaunched, SquadronOnTarget, StrikeReleased, AirCombat, SquadronDestroyed,
    SquadronLanded, AirKills, Bingo, TargetNotFound, PingSent, EnemyPing, CloakOn, CloakOff, BatteryLow,
    JumpCharging, JumpedOut, JumpSignature, Reinforcement, AmmoLow, AmmoOut, OrderAck, BattleOver, Note, GroupReport, CrewReply, Override
};

// Event kinds by name ("new_contact", "ship_lost", "torpedo_inbound"...), for scenario files, stop lists and tools.
const char* evName(Ev k);
bool evFromName(const std::string& name, Ev& out);
std::vector<std::string> evNames();

struct Event {
    double t = 0;
    int side = -1;      // which side's crews report this (-1 = everyone)
    int prio = 1;       // 0 chatter, 1 info, 2 notable, 3 critical
    Ev kind = Ev::Note;
    int actor = -1;     // own-side object reporting
    int subject = -1;   // usually an enemy object (show by contact designation)
    int count = 0; double value = 0; Vec2 pos; std::string text;
};

// What one side is allowed to see: its own units exactly, enemies only as its contacts.
// A view should draw from this, so it can never show a ship the crews haven't found.
struct ViewObject {
    int id = -1; ObjKind kind = ObjKind::Ship; int side = 0; bool own = false;
    ContactLevel level = ContactLevel::Identified; bool lost = false;
    std::string desig;        // enemy designation (K3, A2) or own callsign
    std::string classKey;     // data class key, empty until identified
    int sizeTier = -1;        // Tier as int once at least a contact (size known), else -1
    Vec2 pos, prevPos; double heading = 0, prevHeading = 0;
    double errorKm = 0;       // position uncertainty (blips)
    int count = 1;            // craft in a squadron
};

// Where a shell or torpedo landed this step (for splashes, sparks, explosions).
struct Impact { Vec2 p; int side = 0; int ship = -1; DmgType type = DmgType::AP; };

// ---- command organization: task force > task group > task unit (built automatically, player can edit)
enum class GroupLevel { Force, Group, Unit };
enum class Role { Auto = 0, Cover, TorpedoRun, Gunfire, Screen, Spotter, Reserve, HoldStill };
const char* roleLabel(Role r);
enum class AirTask { None = 0, Cover, Strike, Scout, Recall };

struct GroupOrder {
    enum Kind { None, Move, Attack, Hold, Retreat, Screen } kind = None;
    Vec2 dest; int target = -1; double issuedT = 0;
};

struct Group {
    int id = -1, side = 0; GroupLevel level = GroupLevel::Unit; int parent = -1;
    std::string name;            // Alpha, Beta... assigned automatically
    std::string number;          // 1, 1.2, 1.2.1 like the Navy's TF 58.1.2
    std::vector<int> ships;      // units only: member ship ids
    int leader = -1;             // units: leading ship; groups: flagship of the group
    GroupOrder order;
    bool playerEdited = false;   // automatic organization leaves it alone
    int airDefence = -1, stealthHunt = -1, strike = -1; // duty holders (task groups)
    bool alive = true;
    std::string intent;          // the commander's note on the current joint order (World::noteIntent); flavour only
};

enum class Verdict { Aye, Adapted, Refused };
struct CrewAnswer { Verdict verdict = Verdict::Aye; std::string reason; };

// Orders as data: what the order API records, and what a replay or a network peer would send.
enum class OrderKind { Move, Heading, Speed, Stop, Follow, Attack, Retreat, Fire, Ammo, Evade, Ping, Cloak, Torps, Launch, Recall, Jump,
                       GroupForm, GroupAdd, GroupRemove, GroupLeader, GroupDisband, SetRole, GroupOrd, AirTaskOrd, Override, Arms, Vector, Land };
struct OrderRecord {
    double t = 0; OrderKind kind = OrderKind::Stop;
    int unit = -1, target = -1, guard = -1, n = 0, m = 0, tag = 0;
    Vec2 p; double v = 0; std::string str;
    std::string intent;   // why the order was given, in the commander's words (World::noteIntent); saved in replays
};

struct Reinforcement { double t; int side; std::string cls, callsign, name; Vec2 pos; double heading; double skill; bool done = false;
    int convoyTo = -1; std::string cargoCraft; int cargoFighters = 0; };   // card 7: a convoy ship bound for this station

struct BattleResult { bool over = false; int winner = -1; std::string reason; };

class World {
public:
    explicit World(const ClassDB& db) : db_(db) {}
    // setup
    std::string scenarioName, scenarioBrief;
    uint64_t seed = 1; double timeLimit_s = 6 * 3600;
    std::vector<SideState> sides;
    std::vector<Reinforcement> reinforcements;
    int addShip(int side, const std::string& cls, const std::string& callsign, const std::string& name,
                Vec2 pos, double heading, double skill, std::string& err);
    void start();

    // simulation
    static constexpr double DT = 1.0;
    void step();
    double time() const { return t_; }
    const BattleResult& result() const { return result_; }
    // A fingerprint of the whole battle state (time, every ship, squadron and torpedo, exact to the bit). Two runs that
    // print the same digest are in the same state: for checking that a battle over the sim service, a replay or
    // another machine came out the same (2026-12-22).
    uint64_t stateDigest() const;
    void pushEvent(Event e) { emit(std::move(e)); }   // for crews/AI reporting in their own voice
    std::vector<Event> drainEvents() { std::vector<Event> e; e.swap(events_); return e; }

    // state access
    std::vector<Ship> ships; std::vector<Squadron> squads; std::vector<Torpedo> torps; std::vector<Salvo> salvos; std::vector<AAMissile> sams;
    // inline (speed-up 2026-12-21): the AI looks ships up by id millions of times a battle
    Ship* ship(int id) { int i = shipIdx_.find(ships, id); return i < 0 ? nullptr : &ships[size_t(i)]; }
    const Ship* ship(int id) const { int i = shipIdx_.find(ships, id); return i < 0 ? nullptr : &ships[size_t(i)]; }
    Squadron* squad(int id); const Squadron* squad(int id) const;
    // positions in `squads` of squadrons still flying, in vector order. Finished squadrons stay in `squads`
    // (reports and contacts refer to them) and never fly again, so hot loops can walk this short list instead.
    std::vector<int> liveSquads() const { return liveSquadsRef(); }
    const std::vector<int>& liveSquadsRef() const;   // no copy: don't call either again while walking it
    Ship* shipByCallsign(const std::string& cs);
    Squadron* squadByCallsign(const std::string& cs);
    bool objPos(int id, Vec2& p) const;
    bool coastBears(const Ship& st, size_t i, Vec2 p, double extraKm = 0) const;   // coast battery i works, and p is in its arc and reach
    bool coastCovers(const Ship& st, Vec2 p, double extraKm = 0) const { for (size_t i = 0; i < st.coast.size(); ++i) if (coastBears(st, i, p, extraKm)) return true; return false; }
    int baysWorking(const Ship& s) const;   // launch bays still in service (bay_share: per face that was hit)
    bool objAlive(int id) const;
    Vec2 objVel(int id) const;
    const Contact* contact(int side, int obj) const;
    int contactByDesig(int side, const std::string& d) const;
    int sidePoints(int side, bool aliveOnly) const;
    int shipCost(const Ship& s) const;   // class cost plus the crew-grade premium
    const ClassDB& db() const { return db_; }

    // orders (return "" on success, else a reason). Orders only reference enemies your side knows about.
    std::string orderMove(int ship, Vec2 dest);
    std::string orderHeading(int ship, double deg);
    std::string orderSpeed(int ship, SpeedSet s);
    std::string orderStop(int ship);
    std::string orderFollow(int ship, int leader, double distKm);
    std::string orderAttack(int ship, int enemyObj);
    std::string orderRetreat(int ship);
    std::string orderFire(int ship, FireMode m);
    std::string orderAmmo(int ship, AmmoPick a);
    std::string orderEvade(int ship, bool on);
    std::string orderPing(int ship);
    std::string orderCloak(int ship, bool on);
    std::string orderTorps(int ship, int enemyObj, int n);
    std::string orderLaunch(int carrier, const std::string& craft, int count, Mission m, int target, Vec2 point, int guard, int groupTag = 0);
    std::string orderRecall(int squad);
    std::string orderJump(int ship);
    std::string orderArms(int ship, int enemyShip);       // anti-radiation missiles at a radar this ship can hear
    std::string orderVector(int squad, int enemyAir);
    std::string orderLand(int ship, int station);         // card 8: put this ship's marines aboard an enemy station whose guns are wrecked      // radar-guided interception: send a CAP squadron out to meet a raid (-1 = back to its ship)
    void launchArms(Ship& s, int targetObj, int n = 0);
    bool hearsRadar(const Ship& s, const Ship& emitter) const;
    double cmdX(int side) const;                    // commander grade step from regular: green -1.5, regular 0, veteran +1
    double crewSkill(int side, double skill) const; // crew skill with the commander's leadership lift (cmd_lift)
    double dcMul(int side) const;                   // vet_dc: damage control / rebuild / shield regrowth speed by commander grade
    double deckMul(int side) const;                 // carrier deck timing multiplier (cmd_deck)
    double jamFactor(const Ship& sensor, const Ship* target) const;   // 1 = unjammed
    // command organization
    std::vector<Group> groups;
    void organize(int side);                         // build force/groups/units automatically
    Group* group(int id); const Group* group(int id) const;
    Group* groupByName(int side, const std::string& nameOrNumber);
    std::string contents(int groupId) const;
    std::vector<int> membersOf(int groupId) const;   // living ships in a unit, or in every unit under a group         // "1 frigate, 2 destroyers"
    std::string groupForm(int side, const std::vector<int>& shipIds);
    std::string groupAdd(int groupId, int ship);
    std::string groupRemove(int ship);
    std::string groupLeader(int groupId, int ship);
    std::string groupDisband(int groupId);
    std::string setRole(int ship, Role r, int coverShip = -1);
    std::string orderGroup(int groupId, GroupOrder o);
    // carriers take jobs, not loadouts
    std::string orderAirTask(int carrier, AirTask task, int target, Vec2 point);
    // admiral reaches past the carrier to one wing: may be ignored, costs morale
    std::string orderOverride(int squad, AirTask task, int target, bool& obeyed);
    // how a crew answers an order before it is carried out
    CrewAnswer assess(int ship, OrderKind k, int target) const;

    std::string apply(const OrderRecord& r);   // issue an order given as data (replay, network, UI)
    std::vector<OrderRecord> orderLog;          // every successful order, in issue order
    // Commander's intent: a note on why an order was given ("draw their fighters north"). Call it right after the order:
    // it attaches to the orders logged since `since` (an orderLog size taken before the order), or by default to the
    // last order logged at the current time, and shows on the ship(s) or group as their current intent until their
    // next order. Returns "" or why nothing was noted. Flavour only: the rules never read it.
    std::string noteIntent(const std::string& text, size_t since = size_t(-1));
    const Rng& rng() const { return rng_; }
    // The commander's staff speaks up (hunches, doubts). text = "@moment|key=value|...|#default words"; views render it
    // from the line bank (or the default words). Flavour only.
    void staffNote(int side, const std::string& text) { ev(side, 2, Ev::Note, -1, -1, 0, 0, text); }   // read-only: tests check that views never draw from the battle's dice

    // helpers for views
    struct SensorRanges { double radarSurface_km = 0, radarAir_km = 0, hearing_km = 0, ping_km = 0, gun_km = 0, gunMax_km = 0, aa_km = 0, pd_km = 0, torp_km = 0; };
    SensorRanges sensorRanges(const Ship& s) const;     // current effective ranges, damage included
    Vec2 shellPos(const Salvo& sv, int shell, double t) const; // where a shell in flight is at time t
    std::vector<ViewObject> view(int side) const;       // fog-of-war filtered picture for one side
    std::vector<Impact> impacts;                        // landings during the last step (all sides)
    std::vector<Impact> aaFire;                         // AA fire during the last step: p = squadron under fire, side = firing side, ship = squadron id (views only)
    std::vector<GunStreak> ciwsFire;                    // close-in mounts firing at torpedoes during the last step (views only)

    // space terrain (Jared 2026-12-21): zones, lanes and glare. Views may draw it (it is the same for every side).
    Terrain terrain;
    void addLane(int station, double bearing, double width_km = 5);   // a cleared exit lane out of the asteroid field the station sits in
    bool knowsLane(int side, const Lane& l) const;   // the owner always; the enemy once it has identified the station
    double safeSpeed(const Ship& s) const;            // asteroid fields: no hazard at or below this

private:
    std::string impl_orderMove(int ship, Vec2 dest);
    std::string impl_orderHeading(int ship, double deg);
    std::string impl_orderSpeed(int ship, SpeedSet s);
    std::string impl_orderStop(int ship);
    std::string impl_orderFollow(int ship, int leader, double distKm);
    std::string impl_orderAttack(int ship, int enemyObj);
    std::string impl_orderRetreat(int ship);
    std::string impl_orderFire(int ship, FireMode m);
    std::string impl_orderAmmo(int ship, AmmoPick a);
    std::string impl_orderEvade(int ship, bool on);
    std::string impl_orderPing(int ship);
    std::string impl_orderCloak(int ship, bool on);
    std::string impl_orderTorps(int ship, int enemyObj, int n);
    std::string impl_orderLaunch(int carrier, const std::string& craft, int count, Mission m, int target, Vec2 point, int guard, int groupTag);
    std::string impl_orderRecall(int squad);
    std::string impl_orderJump(int ship);
    const ClassDB& db_;
    double t_ = 0; int nextId_ = 1; Rng rng_{1};
    Rng reportRng_{1}; bool reportSeeded_ = false;   // crew report errors roll on their own dice
    void believe(int side, const Ship& e, ContactLevel level, double crewSk, double nearKm);
    std::vector<Event> events_;
    BattleResult result_;
    int nextSquadNum_[8] = {0};

    // id -> position lookups for ships, squadrons and groups. Those vectors only ever grow (ids are
    // unique), so the index catches up lazily; a stale or mismatched entry falls back to a full scan,
    // so a lookup always answers exactly what the old linear search did.
    struct IdIndex {
        std::vector<int> at; size_t seen = 0;
        template <class V> int find(const V& v, int id) {
            if (v.size() < seen) { at.clear(); seen = 0; }
            for (; seen < v.size(); ++seen) {
                int k = v[seen].id; if (k < 0) continue;
                if (size_t(k) >= at.size()) at.resize(size_t(k) + 1, -1);
                if (at[size_t(k)] < 0) at[size_t(k)] = int(seen);   // first match wins, as in a linear scan
            }
            if (id >= 0 && size_t(id) < at.size()) { int i = at[size_t(id)]; if (i >= 0 && size_t(i) < v.size() && v[size_t(i)].id == id) return i; }
            for (size_t i = 0; i < v.size(); ++i) if (v[i].id == id) return int(i);   // safety net (never taken in normal play)
            return -1;
        }
    };
    mutable IdIndex shipIdx_, squadIdx_, groupIdx_;
    mutable std::vector<int> liveSq_; mutable size_t liveSqSeen_ = 0;
    // A side's contact table as a flat list in the map's own (id) order. Walking a std::map costs a library
    // call per entry; the hot loops (gun targets, torpedo dodging, screening) walk it every ship every step.
    // Rebuilt whenever an entry is added or removed (map nodes don't move, so the pointers stay good).
    struct FlatContacts { std::vector<std::pair<int, Contact*>> v; const void* of = nullptr; size_t n = size_t(-1); uint64_t ver = ~0ull; };
    std::vector<FlatContacts> flat_, flatShips_, flatTorps_, flatAir_; uint64_t contactsVer_ = 0;
    struct FollowCentre { Vec2 at, c; int n; };
    std::map<std::pair<int, int>, FollowCentre> followCentre_;   // doShipMovement: threat centre per (side, leader) this step
    template <class Keep> const std::vector<std::pair<int, Contact*>>& flatList(std::vector<FlatContacts>& lists, int side, Keep keep);
    const std::vector<std::pair<int, Contact*>>& contactList(int side);
    const std::vector<std::pair<int, Contact*>>& shipContactList(int side);   // the same, ship contacts only (same order)
    const std::vector<std::pair<int, Contact*>>& airContactList(int side);    // the same, aircraft contacts only (same order)
    const std::vector<std::pair<int, Contact*>>& torpContactList(int side);   // the same, torpedo contacts only (same order)

    void emit(Event e) { e.t = t_; events_.push_back(std::move(e)); }
    void logOrder(const OrderRecord& r);   // append to orderLog; a new order clears the old intent on its ship or group
    void ev(int side, int prio, Ev k, int actor, int subject = -1, int count = 0, double value = 0, std::string text = {}) {
        Event e; e.side = side; e.prio = prio; e.kind = k; e.actor = actor; e.subject = subject; e.count = count; e.value = value; e.text = std::move(text);
        emit(std::move(e));
    }
    // step phases
    void doReinforcements();
    void doShipMovement();
    void doSquadronMovement();
    void doLaunches();
    void doSensors();
    void doGunnery();
    void doSalvoImpacts();
    void doTorpedoes();
    void doAirCombat();
    void doAA();
    void doAAMix(Ship& s, const std::vector<int>& live, SensorGrid& grid, std::vector<int>& near);
    void doMissiles();
    void doShieldsAndRepair();
    void doSupply();
    void doShellRefit();
    void doSecondaries();
    void doCoastGuns();
    void faceThreats();
    void hitBays(Ship& s, int srcObj);
    void doJumps();
    void maintainGroups();
    std::vector<int> groupSig_, groupSigNow_;   // maintainGroups: ships and groups as the last full pass found them (speed-up 2026-12-26)
    int nextGroupName_[8] = {0};
    std::string nextName(int side);
    int newGroup(int side, GroupLevel lv, int parent, const std::string& number);
    void checkVictory();
    // helpers
    void applyDamage(Ship& s, double raw, DmgType type, int sourceSide, int sourceObj, bool fromAir = false);
    bool baysDown(Ship& s);
    void stationRepairs(Ship& x);
    // space terrain
    void doTerrain();
    void spawnDebris(const Ship& s);
    void noteZone(const Ship& s, const Zone& z);
    double hardening(const Ship& s, const Zone& z) const;
    bool scrambleOrder(const OrderRecord& r);   // radiation: true = the order was delayed or garbled, not carried out now
    void deliverOrders();
    Vec2 steerAround(const Ship& s, Vec2 dest) const;   // a waypoint that keeps a move order clear of hazards and in known lanes
    struct DelayedOrder { double t = 0; OrderRecord r; };
    std::map<std::pair<int, int>, DelayedOrder> delayed_;
    bool delivering_ = false;
    std::set<std::pair<int, int>> zoneNoted_;
    std::vector<int> wrecks_;   // ships sunk this step; their debris fields appear at the end of the step
    Rng terrRng_{1};            // terrain's own dice (rock strikes), so the battle's dice run as before
    void doBoarding();   // bay shield is down and ready for launch or recovery; starts lowering it if it is up
    void destroyShip(Ship& s, int killerSide);
    void loseCraft(Squadron& q, int n, int killerSide);
    double noiseFactor(const Ship& s) const;
    double sigFactor(const Ship& s) const;
    void see(int side, int obj, ObjKind kind, ContactLevel lvl, Vec2 pos, Vec2 vel, std::vector<int>& fresh);
    int pickGunTarget(Ship& s);
    std::vector<std::vector<std::pair<int, const Contact*>>> gunCands_; bool gunCandsOn_ = false;   // doGunnery's per-side shortlist (speed-up)
    bool fireSalvo(Ship& s, int targetObj, const Contact& c, bool secondary = false, CoastBattery* coast = nullptr); // false: no turret bears (tuning gun_arcs), held fire
    void launchTorps(Ship& s, int targetObj, int n);
    void spawnTorp(int side, int launcher, const TorpClass* tc, Vec2 pos, double heading, int target);
    void landSquadron(Squadron& q, Ship& carrier);
    Ship* nearestFriendlyCarrier(int side, Vec2 p);
    std::string checkOwn(int shipId, Ship*& s);
    bool knows(int side, int obj) const;
    double gunAimError(const Ship& s, const Contact& c, double rangeKm, double dispersion = -1) const;
};

inline double World::cmdX(int side) const { return side < 0 || side >= int(sides.size()) ? 0 : std::clamp((sides[side].cmdSkill - 0.5) / 0.2, -1.5, 1.5); }
inline double World::crewSkill(int side, double skill) const { return db_.tuning.cmd_lift == 0 ? skill : std::clamp(skill + db_.tuning.cmd_lift * cmdX(side), 0.0, 1.0); }
} // namespace sf
