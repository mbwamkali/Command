// Data-driven class definitions. Every number lives in data/classes.cfg, not in code.
#pragma once
#include "sf/terrain.hpp"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sf {

enum class Tier { Titan, Capital, Cruiser, Destroyer, Light, Auxiliary };
const char* tierName(Tier t);

struct GunSpec {
    double range_km = 0;      // effective range: AI and auto-fire open up inside this
    double max_range_km = 0;  // longest shot the crew will take when ordered
    int shells = 0;           // shells per salvo
    double damage = 0;        // damage per shell
    double reload_s = 30;
    int salvos = 0;           // magazine, in salvos
    double dispersion = 0.006;// 1-sigma scatter, km per km of range
    double shell_kms = 0.7;   // shell speed, km/s
    // turret arcs (Jared 2026-12-24, tuning gun_arcs): share of the battery that bears at relative bearing 0, 10 ...
    // 350 degrees (0 = ahead, 90 = starboard), scaled so the best bearing is 1. Empty: every gun bears everywhere.
    std::vector<double> arcs;
    double bearShare(double relDeg) const;
    bool present() const { return shells > 0 && damage > 0; }
};

struct ShipClass {
    std::string key, name, abbrev;
    Tier tier = Tier::Cruiser;
    bool carrier = false;
    bool station = false; double station_comp_hp = 0;
    int garrison = 0, marines = 0;   // card 8: a station's troops (spread over its sections); marines a ship can land   // fixed station: guns, bays, shield generator and silos are separate targets
    int supply = 0;        // rearm stock carried for others (ammunition ship, station silos); 0 = none
    int cost = 0, crew = 0;
    double flank_kmh = 50, cruise_kmh = 28, quiet_kmh = 15;
    double turn_dps = 1.0, accel_kmhps = 0.2;
    double radius_km = 0.2, signature = 1.0;
    double radar_surface_km = 40, radar_air_km = 100, hearing_km = 3, ping_km = 0;
    double torp_track = 1;   // how well this ship tracks a cold-running torpedo (escort pickets are better)
    double shield = 0, shield_threshold = 0, shield_regen = 0, hull = 100;
    GunSpec gun;
    GunSpec coast; std::vector<double> coast_facings; double coast_arc_deg = 120;   // station coast guns (tuning coast_guns): one battery per facing (degrees from the bow), each its own part
    GunSpec sec;              // secondary battery (follow-up 1): fires on its own at destroyers and smaller
    double sec_aa = 0;        // AA the secondary battery adds
    double shell_spare_t = 0; // spare shell modules carried, in T (follow-up 5)
    double aa_rating = 0, aa_range_km = 6, pd_rating = 0;
    // air defence mix (tuning aa_mix, Jared 2026-12-25): missiles with a magazine, heavy flak, Phalanx-style close-in mounts.
    // A class with none of these keeps the old aa_rating / pd_rating fire when the switch is on.
    int sam_count = 0, sam_launchers = 0; double sam_range_km = 30, sam_pk = 0.5, sam_kmh = 3000, sam_cycle_s = 6;
    int flak_mounts = 0; double flak_range_km = 14, flak_rate = 0.15;      // flak_rate: aa_rating-style kill rate per mount
    int ciws_mounts = 0; double ciws_range_km = 3, ciws_rate = 1.0, ciws_air = 0.3;   // ciws_rate: torpedo hp per second per mount; ciws_air: aa rate per mount
    bool aaMix() const { return sam_launchers > 0 || flak_mounts > 0 || ciws_mounts > 0; }
    std::string torp_type; int torp_tubes = 0, torp_count = 0; double torp_reload_s = 120;
    bool can_cloak = false; double cloak_battery_min = 0;
    // electronic warfare: radar jamming. Enemy radars within jam_km of this ship (stand-in jamming), and enemy radars
    // looking at any ship within jam_cover_km of it (escort jamming), work at jam_factor of their range. Jammed radars
    // get a bearing on the jammer itself (a blip).
    double jam_km = 0, jam_cover_km = 0, jam_factor = 1;
    // anti-radiation missiles: fired at a radar the ship can hear (it sits inside that radar's reach)
    std::string arm_type; int arm_count = 0, arm_salvo = 2; double arm_reload_s = 300;
    int bays = 0; std::vector<std::pair<std::string, int>> hangar; int air_torps = 0;
    double jump_charge_s = 300, repair_s = 180;
    // tentative weapons rules (Jared 2026-12-20, used only when tuning wv2 = 1)
    double torp_armor = 0;    // share of torpedo damage the hull structure soaks (capital torpedo bulkheads / layered hide)
    double jink_g = 0;        // sideways thrust for jinking, in g; 0 = can't jink
    double shell_t = 0;       // physical shield shell, in T (one T = tuning t_raw torpedo damage); 0 = none
    std::string shell_kind;   // "aa" (gun pods on the shell: AA falls with it) or "block" (emitters: own shield halves past half)
    double shell_cover = 0.7; // share of hits that land on the shell face
};

enum class CraftRole { Interceptor, Multirole, Superiority, Scout, Bomber, HeavyBomber };
const char* roleName(CraftRole r);

struct CraftClass {
    std::string key, name, abbrev;
    CraftRole role = CraftRole::Multirole;
    double speed_kmh = 500, boost_kmh = 0, boost_min = 0;
    double hp = 10, air_attack = 1, ship_attack = 0, anti_torp = 0;
    int torps = 0; std::string torp_type; double release_km = 8;
    double sensor_km = 20, endurance_min = 180, signature = 0.1, aa_vuln = 1.0;
    int slot_size = 1;
};

struct TorpClass {
    std::string key, name;
    double speed_kmh = 120, range_km = 40, damage = 300, hp = 3, seeker_km = 8;
    double sprint_kmh = 0, sprint_km = 0;   // launch sprint: runs at sprint_kmh for the first sprint_km, then speed_kmh
    double sprint_heard_km = -1;            // how far the sprint is heard (-1 = tuning.cfg sprint_heard_km)
    double turn_dps = 6;                    // homing turn rate (a fast torpedo needs a tight turn or it overshoots)
    double run_signature = 1;               // after the sprint: how visible it is (1 = as loud as an air-dropped torpedo; lower = runs cold)
    bool seeks_radar = false;               // anti-radiation missile: homes on a radiating radar from launch and wrecks the sensors it hits
    bool sprinting(double travelled_km) const { return sprint_kmh > 0 && travelled_km < sprint_km; }
    // sprints at launch and again for the terminal run once its seeker has the target
    double speedAt(double travelled_km, bool homing = false) const { return sprint_kmh > 0 && (travelled_km < sprint_km || homing) ? sprint_kmh : speed_kmh; }
};

// Everything about crew skill, grades and AI doctrine that we may want to retune, read from
// data/tuning.cfg (optional; these defaults apply when a key or the file is missing).
// Each skill effect is a multiplier 1 + coef * skill_weight * (skill - 0.5), so an average crew (0.5) is never changed.
struct Tuning {
    double skill_weight = 0.75;      // one knob for how much crew skill matters overall (1.0 = the first arena build)
    double gun_scatter = -0.8, gun_reload = -0.3, repair = 1.0;
    double aa_dealt = 0.8, aa_taken = -0.5, air_dealt = 0.8, air_taken = -0.5, bomber_aim = -1.2;
    double sensors = 0.3, reaction = -1.2, reaction_base_s = 5;
    std::vector<std::pair<std::string, double>> grades = {{"green", 0.2}, {"trained", 0.4}, {"regular", 0.5}, {"veteran", 0.7}, {"elite", 0.9}};
    double grade_cost_pct = 10;      // points added per grade above Regular
    int ai_level = 2;                // default AI doctrine for every crew
    double sprint_heard_km = 60;     // a torpedo's loud launch sprint is heard by any ship inside this range (bearing + warning)
    double torp_react_km = 30;       // crews turn away from a closing torpedo they can see inside this range (0 = never)
    double launch_speed_kmh = 20;
    double experienced_at = 0.6;
    // tentative weapons rules (Jared 2026-12-20). wv2 = 0 keeps the old rules and identical results.
    double wv2 = 0, t_raw = 350, regen_quiet_frac = 0.25, regen_stop_kmh = 3, regen_fire_quiet_s = 30;
    double small_part_chance = 0.01, overpen = 0.5, magazine_chance = 0.005, magazine_min_raw = 40;
    double peck_chance = 0.02, peck_hull = 0.1, shell_threshold = 30, jink_skill = 0.3;
    // weapons follow-ups (Jared 2026-12-20 "go"): each a switch, 0 = off (results byte-identical to the rules before them)
    double secondary = 0;                                                    // 1: secondary batteries fire and add AA
    double bay_share = 0;                                                    // 1: a part hit on the bays wrecks one bay on the face that was hit
    double recharge_ai = 0, recharge_low = 0.3, recharge_resume = 0.9, recharge_safe_km = 45, recharge_air_km = 30;   // 1: captains stop to recharge
    double interpose = 0, interpose_km = 12, interpose_catch_km = 0.3;      // 1: shield-wall escorts move into torpedoes aimed at a carrier
    double shell_refit = 0, refit_h_per_halfT = 1, refit_clear_km = 100;    // 1: spare shell modules fitted between fights
    // fleet battles (Jared 2026-12-21, step 2 of the fleet plan; all off by default, open space only unless noted):
    double fleet_search = 0, fleet_search_km = 450, fleet_search_fan_deg = 120;   // 1: carriers advance and split the search into sectors
    double search_waves = 0, search_wave_gap_s = 2700;                            // 1: half the carriers fly a second search wave later along the same sectors
    double strike_coord = 0, strike_cap_light = 8, strike_cap_capital = 24;       // 1: the fleet caps bombers sent at one target (any battle)
    double deck_reserve = 0, deck_reserve_h = 2;                                                      // > 0: share of carriers holding their deck until enemy carriers are found
    double bb_screen = 0, bb_screen_km = 90;                                      // 1: battleships ride with the carriers and engage only what comes near them
    double bomber_runs = 1, bomber_swing_km = 22;                                 // 2: two launchers: fire a pair, loop wide and reload, come back for the second pair
    double bomber_reload_s = 0, bomber_reload_skill_s = 150;                      // > 0: launcher reload time for a 0.5 crew; minus this per 1.0 of skill above 0.5
    double bomber_together = 0, bomber_setup_km = 20, bomber_hold_s = 120;        // 1: a strike's squadrons gather outside the AA and fire together, from two sides
    double bomber_setup_outside = 0, bomber_flak_station = 1, bomber_station_one_pass = 0;                    // mix: gather outside the target's missile reach; 0 = no flak-first on stations
    double bomber_flak_first = 0, bomber_flak_km = 15;                            // 1: the first pass goes for the escorts' point defence, the second for the target
    double escort_flak = 0;                                                       // 1: escort fighters strafe the AA ship while the bombers reload
    double aa_mix = 0;                                                            // 1: ships with missile / flak / close-in mount numbers use them instead of aa_rating and pd_rating
    double bomber_flak_auto_torps = 40;                                           // bomber_flak_first = 2: flak-first only when the strike's first pass has at least this many torpedoes
    double bomber_release_km = 0;                                                 // > 0: two-launcher bombers fire their pairs from this far out (0: the craft class release_km)
    double bomber_turn_away = 0;                                                  // 1: after a pass, bombers turn back out the way they came instead of flying on over the target
    double bomber_breakoff = 0;                                                   // e.g. 0.5: after a pass, a squadron below this share of its planes goes home
    double gun_arcs = 0;                                                          // 1: guns whose turrets can't bear on the target hold fire (class gun_arcs / sec_arcs)
    // coast guns (Jared 2026-12-24, outpost test; plan doc "How stations fight"). 0: no coast guns, stations never turn.
    double coast_guns = 0;
    double coast_turn_dpm = 3;                                                    // how fast a station turns, degrees a minute (0: fixed); a wrecked yard stops it
    double coast_two_sides = 1;                                                   // 1: attackers (not green ones) split the waiting battle line over two bearings
    double station_main_guns = 0;                                                 // > 0: main guns a station has with coast_guns on (0: what its class says)
    double break_off_hull = 0;                                                    // > 0: a gun ship below this share of hull falls back to the carriers (any battle)
    // card 6: repair time grows with how advanced a system is (x the ship's repair_s, or x rebuild_base_h for a station's yard)
    double tech_engines = 1.5, tech_sensors = 3, tech_guns = 2, tech_shieldgen = 4, tech_bays = 2, tech_stores = 1, tech_yard = 1.5;
    double rebuild_base_h = 3;      // station: hours of yard work per step (wrecked -> damaged -> working) for a tech-1 part
    double techOf(int comp) const { const double t[] = {tech_engines, tech_sensors, tech_guns, tech_shieldgen, tech_bays, tech_stores, tech_yard}; return comp >= 0 && comp < 7 ? t[comp] : 1; }
    // card 3: contact reports reach the commander late, and less experienced commanders doubt lone reports
    double report_min_s = 60, report_max_s = 180, report_far_km = 300;   // radio: 1 min close to a command ship, 3 min at 300 km+
    double silence_mult = 6;      // radio silence: reports go by lamp or courier (x6: about 6 to 18 min)
    double doubt_s = 900;         // a commander who isn't experienced acts on a lone report only once it is identified or tracked this long
    double local_km = 60;         // contacts this close to one of our ships are seen by its own crew: no delay, no doubt
    // cards 1, 2, 4, 9: experienced commanders' habits
    double picket_km = 250;       // an experienced base commander posts picket pairs this far out
    double picket_pairs = 3;      // ... and asks HQ for enough ships to make this many pairs (up to 5)
    double picket_cover_km = 0;   // > 0: picket posts no farther out than this (inside the station's air cover); 0 = picket_km
    double picket_jam_recall = 0; // 1: a picket being jammed falls back to the station's cover until the jamming stops
    double vector_km = 160;       // experienced: CAP is vectored onto raids this far from the ship it guards (green: only within 30 km)
    // Commander edge (Jared 2026-12-19). Each scales with the commander's grade: x = (commander skill - 0.5) / 0.2,
    // so regular = 0, veteran = +1, trained = -0.5, green = -1.5. All 0 = off (behaviour unchanged).
    double cmd_lift = 0;          // leadership: crew skill + cmd_lift * x for every ship and squadron on the side
    double cmd_jam_resist = 0;    // steady under jamming: the share of jamming loss removed = cmd_jam_resist * x (negative x: worse)
    double cmd_deck = 0;          // faster deck: bay cycle, bay shield and launch times * (1 - cmd_deck * x)
    double strike_leash_km = 0;   // > 0: an experienced commander's bombers only go at contacts this close (a known carrier excepted)
    double strike_keep_frac = 0;  // experienced: this share of bombers stays aboard when a strike goes out
    // Commander hunches (Jared 2026-12-19): pattern-recognition a commander has from experience. A hidden roll per
    // hunch: chance hunch_skill * x for a commander above regular (x as for cmd_lift); a commander below regular
    // sometimes gets a wrong hunch instead (chance hunch_wrong * -x). Regular commanders get none. 0 = off.
    // Experience matters (Jared 2026-12-20). All 0 = off and identical results.
    double regroup = 0;            // A: an attacker whose blow stalled regroups and strikes again. Veteran: pulls back to a new axis,
                                   //    rearms, then the battle line and every aircraft go in together (up to regroup_tries_vet times);
                                   //    regular: one more push on the same axis after rearming; green: gives up (withdraws)
    double regroup_quiet_h = 8;    //    stalled = no hit on the station for this long, no strike in the air ...
    double regroup_spent_frac = 0.2; //  ... or the air arm is spent (bombers left below this share of the start) and 1 h quiet
    double regroup_tries_vet = 3, regroup_tries_reg = 1;
    double regroup_h_vet = 3, regroup_h_reg = 2;   // time spent pulling back and rearming before the next push
    double regroup_axis_deg = 60;  //    a veteran's next push comes in this far round from the last one
    double vet_dc = 0;             // B: repairs, station rebuilds and shield regrowth x (1 + vet_dc x commander grade step), 0.4..2.5
    double vet_vector = 0;         // B: experienced fighter direction reaches vector_km x (1 + vet_vector) and takes bombers first;
                                   //    a regular commander vectors too, at the base reach
    double vet_cover = 0;          // F1: an experienced defender keeps this many fighters on patrol over its station while the
                                   //    station's guns or bays are wrecked (first-blow autopsy, 2026-12-20)
    double vet_patch_h = 0;        // F2: an experienced defender's yard gets wrecked station guns back to damaged (half strength)
                                   //    in this many hours instead of rebuild_base_h x tech
    double vet_doctrine = 0;       // B: an experienced defender's destroyers hunt radar-killer and jammer ships near the station first
    double vet_doctrine_km = 150;
    double hunch_skill = 0;        // master switch and strength of the roll
    double hunch_wrong = 0.2;      // below regular: chance per -x of a wrong hunch
    double hunch_distract = 1;     // "too small, probably a distraction": 1 = hold the deck home while the visible enemy is small;
                                   // 2 = sharpen: strike a carrier or battleship if one is on the plot, else send scouts after the main force
    double hunch_small_frac = 0.5; //   small = visible enemy points below this share of the expected enemy (our own starting points)
    double hunch_quiet = 1;        // "it's been too quiet": raise alert, double the fighter cover, scout the likely approach
    double hunch_quiet_s = 5400;   //   quiet = no enemy ship seen for this long
    // Crew report errors (Jared 2026-12-19): a contact's class is reported as fact but may be wrong. Chance of a wrong
    // class on a first report = report_err * 2 * (1 - reporting crew skill); half that when seen well (identified).
    // Corrected when a crew sees it within report_fix_km at identified level, or a veteran crew identifies it. 0 = off.
    double report_err = 0;
    double report_fix_km = 30;
    double hunch_doubt = 1;        // commander's gut roll on a new ship report (hunch_skill): a veteran may suspect a wrong report
    double reserve_fighters = 16; // experienced: fighters kept home when a strike goes out
    double hunt_km = 400;
    double hunt_ship_km = 80;     // experienced attacker: its destroyers go after enemy pickets this close
    double skill_hit = 0.3;       // Jared 2026-12-19: skilled crews hit where it hurts: damage x (1 + skill_hit*(skill-0.5))
    double skill_guard = 0.3;     // ...and keep their weak spots covered: damage taken x (1 - skill_guard*(skill-0.5))
    double skill_crit = 1.0;      // part-hit chance x (1 + skill_crit*(attacker skill - target skill))
    double doubt_expert = 0;      // 1 = experienced commanders also wait for confirmation (test switch)         // experienced attacker: hunts enemy light ships this close to the enemy station before the main strike
    double bay_window_s = 900;    // experienced attacker: a raid seen heading home means its carrier will have its bays open within this
    // card 8: garrisons and boarding
    double bombard_kill = 0.05;    // share of a section's garrison killed each time its part is knocked down a step (most shelter)
    double board_rate = 0.002;     // troops killed per minute, per enemy troop fighting in the section
    double defend_mult = 2;        // defenders in their own shelters fight this much better (about 3 to 1 needed)
    double land_km = 5;            // marines land from this close, once the station's guns are wrecked
    // Jared 2026-12-18: a raid wrecks only the part it was aimed at. After a part is wrecked, further hits on the
    // station's parts do nothing for raid_lock_s (that raid is spent); the next part needs another raid.
    double raid_focus = 1, raid_lock_s = 600, raid_parts = 1;   // raid_parts: how many parts one raid can wreck before it is spent
    double bay_lower_s = 20, bay_raise_s = 20;   // carrier bay shield: time to lower before launch/recovery and to raise after (open the whole time)
    double bay_strafe_frac = 0.1;                // share of an aircraft's strafing fire that goes in through an open bay shield (any fighter, no disruptor)
    double bay_comp_chance = 0.004;              // chance per strafing hit through the open bay that the launch bays are damaged a step     // a commander at or above this skill knows the veteran tricks (history lessons, 2026-12-18)    // carriers are held to this speed while launching or recovering (0 = no limit)
    double sk(double coef, double skill) const { return 1 + coef * skill_weight * (skill - 0.5); }
    bool gradeSkill(const std::string& name, double& out) const;
    std::string gradeName(double skill) const;    // nearest grade
    int gradeStep(double skill) const;            // grades above (+) or below (-) Regular
    bool load(const std::string& path, std::vector<std::string>& warnings);
    // Same, from text already in memory (an Unreal view reads files through its own file system). `name` labels warnings.
    bool loadText(const std::string& text, const std::string& name, std::vector<std::string>& warnings);
};

// Reads a whole file into `out`; false if it cannot be opened.
bool readTextFile(const std::string& path, std::string& out);

class ClassDB {
public:
    bool load(const std::string& path, std::string& err);   // also reads tuning.cfg from the same folder
    // Same, from text already in memory; call tuning.loadText separately. `name` labels errors.
    bool loadText(const std::string& text, const std::string& name, std::string& err);
    const ShipClass* ship(const std::string& key) const;
    const CraftClass* craft(const std::string& key) const;
    const TorpClass* torp(const std::string& key) const;
    const std::map<std::string, ShipClass>& ships() const { return ships_; }
    const std::map<std::string, CraftClass>& crafts() const { return crafts_; }
    std::vector<std::string> warnings;
    Tuning tuning;
    TerrainTuning terrain;   // data/terrain.cfg (space terrain, Jared 2026-12-21)
private:
    std::map<std::string, ShipClass> ships_;
    std::map<std::string, CraftClass> crafts_;
    std::map<std::string, TorpClass> torps_;
};

} // namespace sf
