// Data-driven class definitions. Every number lives in data/classes.cfg, not in code.
#pragma once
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
    bool present() const { return shells > 0 && damage > 0; }
};

struct ShipClass {
    std::string key, name, abbrev;
    Tier tier = Tier::Cruiser;
    bool carrier = false;
    int cost = 0, crew = 0;
    double flank_kmh = 50, cruise_kmh = 28, quiet_kmh = 15;
    double turn_dps = 1.0, accel_kmhps = 0.2;
    double radius_km = 0.2, signature = 1.0;
    double radar_surface_km = 40, radar_air_km = 100, hearing_km = 3, ping_km = 0;
    double torp_track = 1;   // how well this ship tracks a cold-running torpedo (escort pickets are better)
    double shield = 0, shield_threshold = 0, shield_regen = 0, hull = 100;
    GunSpec gun;
    double aa_rating = 0, aa_range_km = 6, pd_rating = 0;
    std::string torp_type; int torp_tubes = 0, torp_count = 0; double torp_reload_s = 120;
    bool can_cloak = false; double cloak_battery_min = 0;
    int bays = 0; std::vector<std::pair<std::string, int>> hangar; int air_torps = 0;
    double jump_charge_s = 300, repair_s = 180;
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
    double launch_speed_kmh = 20;    // carriers are held to this speed while launching or recovering (0 = no limit)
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
private:
    std::map<std::string, ShipClass> ships_;
    std::map<std::string, CraftClass> crafts_;
    std::map<std::string, TorpClass> torps_;
};

} // namespace sf
