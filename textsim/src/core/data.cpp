#include "sf/data.hpp"
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace sf {

const char* tierName(Tier t) {
    switch (t) {
    case Tier::Titan: return "titan"; case Tier::Capital: return "capital";
    case Tier::Cruiser: return "cruiser"; case Tier::Destroyer: return "destroyer";
    case Tier::Light: return "light"; case Tier::Auxiliary: return "auxiliary";
    }
    return "?";
}
const char* roleName(CraftRole r) {
    switch (r) {
    case CraftRole::Interceptor: return "interceptor"; case CraftRole::Multirole: return "multirole";
    case CraftRole::Superiority: return "superiority"; case CraftRole::Scout: return "scout";
    case CraftRole::Bomber: return "bomber"; case CraftRole::HeavyBomber: return "heavy bomber";
    }
    return "?";
}

namespace {
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
using KV = std::map<std::string, std::string>;
struct Reader {
    KV kv; std::string sect; std::vector<std::string>* warn;
    std::map<std::string, bool> used;
    bool has(const char* k) { return kv.count(k); }
    double num(const char* k, double def) {
        auto it = kv.find(k); if (it == kv.end()) return def; used[k] = true;
        return std::atof(it->second.c_str());
    }
    int inum(const char* k, int def) { return int(num(k, def)); }
    std::string str(const char* k, const std::string& def) {
        auto it = kv.find(k); if (it == kv.end()) return def; used[k] = true; return it->second;
    }
    void finish() {
        for (auto& p : kv) if (!used.count(p.first)) warn->push_back(sect + ": unknown key '" + p.first + "'");
    }
};
Tier parseTier(const std::string& s) {
    if (s == "titan") return Tier::Titan; if (s == "capital") return Tier::Capital;
    if (s == "destroyer") return Tier::Destroyer; if (s == "light") return Tier::Light;
    if (s == "auxiliary") return Tier::Auxiliary; return Tier::Cruiser;
}
CraftRole parseRole(const std::string& s) {
    if (s == "interceptor") return CraftRole::Interceptor; if (s == "superiority") return CraftRole::Superiority;
    if (s == "scout") return CraftRole::Scout; if (s == "bomber") return CraftRole::Bomber;
    if (s == "heavy_bomber") return CraftRole::HeavyBomber; return CraftRole::Multirole;
}
} // namespace

bool Tuning::gradeSkill(const std::string& name, double& out) const {
    std::string n; for (char c : name) n += char(std::tolower((unsigned char)c));
    for (auto& [g, v] : grades) if (g == n) { out = v; return true; }
    return false;
}
std::string Tuning::gradeName(double skill) const {
    std::string best; double bd = 1e9;
    for (auto& [g, v] : grades) if (std::abs(v - skill) < bd) { bd = std::abs(v - skill); best = g; }
    return best;
}
int Tuning::gradeStep(double skill) const {
    int reg = 0, me = 0; double bd = 1e9;
    for (size_t i = 0; i < grades.size(); ++i) { if (grades[i].first == "regular") reg = int(i); if (std::abs(grades[i].second - skill) < bd) { bd = std::abs(grades[i].second - skill); me = int(i); } }
    return me - reg;
}
bool readTextFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary); if (!in) return false;
    std::ostringstream ss; ss << in.rdbuf(); out = ss.str(); return true;
}
bool Tuning::load(const std::string& path, std::vector<std::string>& warnings) {
    std::string text; if (!readTextFile(path, text)) return false;
    return loadText(text, path, warnings);
}
bool Tuning::loadText(const std::string& text, const std::string& path, std::vector<std::string>& warnings) {
    std::istringstream in(text);
    std::map<std::string, double*> keys = {{"skill_weight", &skill_weight}, {"gun_scatter", &gun_scatter}, {"gun_reload", &gun_reload}, {"repair", &repair},
        {"aa_dealt", &aa_dealt}, {"aa_taken", &aa_taken}, {"air_dealt", &air_dealt}, {"air_taken", &air_taken}, {"bomber_aim", &bomber_aim},
        {"sensors", &sensors}, {"coast_guns", &coast_guns}, {"coast_turn_dpm", &coast_turn_dpm}, {"coast_two_sides", &coast_two_sides}, {"station_main_guns", &station_main_guns}, {"reaction", &reaction}, {"reaction_base_s", &reaction_base_s}, {"grade_cost_pct", &grade_cost_pct}, {"launch_speed_kmh", &launch_speed_kmh}, {"torp_react_km", &torp_react_km}, {"sprint_heard_km", &sprint_heard_km}, {"experienced_at", &experienced_at}, {"bay_lower_s", &bay_lower_s}, {"raid_focus", &raid_focus}, {"raid_lock_s", &raid_lock_s}, {"raid_parts", &raid_parts}, {"bombard_kill", &bombard_kill}, {"board_rate", &board_rate}, {"defend_mult", &defend_mult}, {"land_km", &land_km}, {"picket_km", &picket_km}, {"picket_pairs", &picket_pairs}, {"picket_cover_km", &picket_cover_km}, {"picket_jam_recall", &picket_jam_recall}, {"cmd_lift", &cmd_lift}, {"cmd_jam_resist", &cmd_jam_resist}, {"cmd_deck", &cmd_deck}, {"strike_leash_km", &strike_leash_km}, {"strike_keep_frac", &strike_keep_frac}, {"hunch_skill", &hunch_skill}, {"hunch_wrong", &hunch_wrong}, {"hunch_distract", &hunch_distract}, {"hunch_small_frac", &hunch_small_frac}, {"hunch_quiet", &hunch_quiet}, {"hunch_quiet_s", &hunch_quiet_s}, {"report_err", &report_err}, {"report_fix_km", &report_fix_km}, {"hunch_doubt", &hunch_doubt}, {"vector_km", &vector_km}, {"reserve_fighters", &reserve_fighters}, {"hunt_km", &hunt_km}, {"hunt_ship_km", &hunt_ship_km}, {"doubt_expert", &doubt_expert}, {"skill_hit", &skill_hit}, {"skill_guard", &skill_guard}, {"skill_crit", &skill_crit}, {"bay_window_s", &bay_window_s}, {"report_min_s", &report_min_s}, {"report_max_s", &report_max_s}, {"report_far_km", &report_far_km}, {"silence_mult", &silence_mult}, {"doubt_s", &doubt_s}, {"local_km", &local_km}, {"tech_engines", &tech_engines}, {"tech_sensors", &tech_sensors}, {"tech_guns", &tech_guns}, {"tech_shieldgen", &tech_shieldgen}, {"tech_bays", &tech_bays}, {"tech_stores", &tech_stores}, {"tech_yard", &tech_yard}, {"rebuild_base_h", &rebuild_base_h}, {"bay_raise_s", &bay_raise_s}, {"bay_strafe_frac", &bay_strafe_frac}, {"bay_comp_chance", &bay_comp_chance}, {"wv2", &wv2}, {"t_raw", &t_raw}, {"regen_quiet_frac", &regen_quiet_frac}, {"regen_stop_kmh", &regen_stop_kmh}, {"regen_fire_quiet_s", &regen_fire_quiet_s}, {"small_part_chance", &small_part_chance}, {"overpen", &overpen}, {"magazine_chance", &magazine_chance}, {"magazine_min_raw", &magazine_min_raw}, {"peck_chance", &peck_chance}, {"peck_hull", &peck_hull}, {"shell_threshold", &shell_threshold}, {"jink_skill", &jink_skill}, {"regroup", &regroup}, {"regroup_quiet_h", &regroup_quiet_h}, {"regroup_spent_frac", &regroup_spent_frac}, {"regroup_tries_vet", &regroup_tries_vet}, {"regroup_tries_reg", &regroup_tries_reg}, {"regroup_h_vet", &regroup_h_vet}, {"regroup_h_reg", &regroup_h_reg}, {"regroup_axis_deg", &regroup_axis_deg}, {"vet_dc", &vet_dc}, {"vet_vector", &vet_vector}, {"vet_doctrine", &vet_doctrine}, {"vet_cover", &vet_cover}, {"vet_patch_h", &vet_patch_h}, {"vet_doctrine_km", &vet_doctrine_km}, {"secondary", &secondary}, {"bay_share", &bay_share}, {"recharge_ai", &recharge_ai}, {"recharge_low", &recharge_low}, {"recharge_resume", &recharge_resume}, {"recharge_safe_km", &recharge_safe_km}, {"recharge_air_km", &recharge_air_km}, {"interpose", &interpose}, {"interpose_km", &interpose_km}, {"interpose_catch_km", &interpose_catch_km}, {"shell_refit", &shell_refit}, {"refit_h_per_halfT", &refit_h_per_halfT}, {"refit_clear_km", &refit_clear_km}, {"fleet_search", &fleet_search}, {"fleet_search_km", &fleet_search_km}, {"fleet_search_fan_deg", &fleet_search_fan_deg}, {"search_waves", &search_waves}, {"search_wave_gap_s", &search_wave_gap_s}, {"strike_coord", &strike_coord}, {"strike_cap_light", &strike_cap_light}, {"strike_cap_capital", &strike_cap_capital}, {"deck_reserve", &deck_reserve}, {"deck_reserve_h", &deck_reserve_h}, {"bb_screen", &bb_screen}, {"bb_screen_km", &bb_screen_km}, {"break_off_hull", &break_off_hull}, {"gun_arcs", &gun_arcs}, {"bomber_runs", &bomber_runs}, {"bomber_swing_km", &bomber_swing_km}, {"bomber_reload_s", &bomber_reload_s}, {"bomber_reload_skill_s", &bomber_reload_skill_s}, {"bomber_together", &bomber_together}, {"bomber_setup_km", &bomber_setup_km}, {"bomber_hold_s", &bomber_hold_s}, {"bomber_flak_first", &bomber_flak_first}, {"bomber_flak_km", &bomber_flak_km}, {"escort_flak", &escort_flak}, {"bomber_breakoff", &bomber_breakoff}, {"bomber_turn_away", &bomber_turn_away}, {"bomber_release_km", &bomber_release_km}, {"aa_mix", &aa_mix}, {"bomber_flak_auto_torps", &bomber_flak_auto_torps}, {"bomber_setup_outside", &bomber_setup_outside}, {"bomber_flak_station", &bomber_flak_station}, {"bomber_station_one_pass", &bomber_station_one_pass}};
    std::string line; bool gradesReset = false;
    while (std::getline(in, line)) {
        auto h = line.find('#'); if (h != std::string::npos) line = line.substr(0, h);
        line = trim(line); if (line.empty() || line.front() == '[') continue;
        auto eq = line.find('='); if (eq == std::string::npos) { warnings.push_back(path + ": bad line: " + line); continue; }
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (k.rfind("grade.", 0) == 0) { if (!gradesReset) { grades.clear(); gradesReset = true; } grades.push_back({k.substr(6), std::atof(v.c_str())}); continue; }
        if (k == "ai_level") { ai_level = std::atoi(v.c_str()); continue; }
        auto it = keys.find(k); if (it == keys.end()) { warnings.push_back(path + ": unknown key " + k); continue; }
        *it->second = std::atof(v.c_str());
    }
    return true;
}

bool ClassDB::load(const std::string& path, std::string& err) {
    std::string text; if (!readTextFile(path, text)) { err = "cannot open " + path; return false; }
    if (!loadText(text, path, err)) return false;
    // tuning.cfg sits next to classes.cfg; without it the defaults in data.hpp apply
    auto slash = path.find_last_of('/');
    tuning.load((slash == std::string::npos ? std::string(".") : path.substr(0, slash)) + "/tuning.cfg", warnings);
    terrain.load((slash == std::string::npos ? std::string(".") : path.substr(0, slash)) + "/terrain.cfg", warnings);   // optional, like tuning.cfg
    return true;
}
bool ClassDB::loadText(const std::string& text, const std::string& path, std::string& err) {
    std::istringstream in(text);
    std::vector<std::pair<std::string, KV>> sections;
    std::string line; int ln = 0;
    while (std::getline(in, line)) {
        ++ln;
        auto h = line.find('#'); if (h != std::string::npos) line = line.substr(0, h);
        line = trim(line); if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') { sections.push_back({trim(line.substr(1, line.size() - 2)), {}}); continue; }
        auto eq = line.find('=');
        if (eq == std::string::npos || sections.empty()) { err = path + ":" + std::to_string(ln) + ": bad line"; return false; }
        sections.back().second[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    for (auto& [name, kv] : sections) {
        auto dot = name.find('.');
        std::string kind = name.substr(0, dot), key = dot == std::string::npos ? "" : name.substr(dot + 1);
        Reader r{kv, name, &warnings, {}};
        if (kind == "ship") {
            ShipClass c; c.key = key;
            c.name = r.str("name", key); c.abbrev = r.str("abbrev", "??");
            c.tier = parseTier(r.str("tier", "cruiser")); c.carrier = r.inum("carrier", 0) != 0;
            c.station = r.inum("station", 0) != 0; c.station_comp_hp = r.num("station_comp_hp", 1500); c.supply = r.inum("supply", 0);
            c.garrison = r.inum("garrison", 0);
            c.cost = r.inum("cost", 0); c.crew = r.inum("crew", 0);
            c.marines = r.inum("marines", c.station ? 0 : c.tier <= Tier::Capital ? 40 : c.tier == Tier::Cruiser ? 20 : 0);   // big ships carry a small detachment
            c.flank_kmh = r.num("flank_kmh", 50); c.cruise_kmh = r.num("cruise_kmh", c.flank_kmh / 2);
            c.quiet_kmh = r.num("quiet_kmh", c.flank_kmh / 4);
            c.turn_dps = r.num("turn_dps", 1); c.accel_kmhps = r.num("accel_kmhps", 0.2);
            c.radius_km = r.num("radius_km", 0.2); c.signature = r.num("signature", 1);
            c.radar_surface_km = r.num("radar_surface_km", 40); c.radar_air_km = r.num("radar_air_km", 100); c.torp_track = r.num("torp_track", 1);
            c.hearing_km = r.num("hearing_km", 3); c.ping_km = r.num("ping_km", 0);
            c.shield = r.num("shield", 0); c.shield_threshold = r.num("shield_threshold", 0);
            c.shield_regen = r.num("shield_regen", 0); c.hull = r.num("hull", 100);
            c.gun.range_km = r.num("gun_range_km", 0); c.gun.max_range_km = r.num("gun_max_range_km", c.gun.range_km * 1.3);
            c.gun.shells = r.inum("gun_shells", 0); c.gun.damage = r.num("gun_damage", 0);
            c.gun.reload_s = r.num("gun_reload_s", 30); c.gun.salvos = r.inum("gun_salvos", 0);
            c.gun.dispersion = r.num("gun_dispersion", 0.006); c.gun.shell_kms = r.num("shell_kms", 0.7);
            auto arcs = [&](const char* k, std::vector<double>& out) {
                std::istringstream a(r.str(k, "")); double v; while (a >> v) out.push_back(v);
                if (!out.empty() && out.size() != 36) { warnings.push_back(key + ": " + k + " needs 36 values"); out.clear(); }
                double top = 0; for (double x : out) top = std::max(top, x);
                if (top > 0) for (double& x : out) x /= top; else out.clear();
            };
            arcs("gun_arcs", c.gun.arcs);
            c.aa_rating = r.num("aa_rating", 0); c.aa_range_km = r.num("aa_range_km", 6); c.pd_rating = r.num("pd_rating", 0);
            c.sam_count = r.inum("sam_count", 0); c.sam_launchers = r.inum("sam_launchers", 0); c.sam_range_km = r.num("sam_range_km", 30); c.sam_pk = r.num("sam_pk", 0.5);
            c.sam_kmh = r.num("sam_kmh", 3000); c.sam_cycle_s = r.num("sam_cycle_s", 6);
            c.flak_mounts = r.inum("flak_mounts", 0); c.flak_range_km = r.num("flak_range_km", 14); c.flak_rate = r.num("flak_rate", 0.15);
            c.ciws_mounts = r.inum("ciws_mounts", 0); c.ciws_range_km = r.num("ciws_range_km", 3); c.ciws_rate = r.num("ciws_rate", 1.0); c.ciws_air = r.num("ciws_air", 0.3);
            c.torp_type = r.str("torp_type", ""); c.torp_tubes = r.inum("torp_tubes", 0);
            c.torp_count = r.inum("torp_count", 0); c.torp_reload_s = r.num("torp_reload_s", 120);
            c.can_cloak = r.inum("can_cloak", 0) != 0; c.cloak_battery_min = r.num("cloak_battery_min", 0);
            c.jam_km = r.num("jam_km", 0); c.jam_cover_km = r.num("jam_cover_km", 0); c.jam_factor = r.num("jam_factor", 1);
            c.arm_type = r.str("arm_type", ""); c.arm_count = r.inum("arm_count", 0); c.arm_salvo = r.inum("arm_salvo", 2); c.arm_reload_s = r.num("arm_reload_s", 300);
            c.bays = r.inum("bays", 0); c.air_torps = r.inum("air_torps", 0);
            std::string hg = r.str("hangar", "");
            std::stringstream ss(hg); std::string item;
            while (std::getline(ss, item, ',')) {
                item = trim(item); auto colon = item.find(':'); if (colon == std::string::npos) continue;
                c.hangar.push_back({trim(item.substr(0, colon)), std::atoi(item.substr(colon + 1).c_str())});
            }
            c.jump_charge_s = r.num("jump_charge_s", 300); c.repair_s = r.num("repair_s", 180);
            c.torp_armor = r.num("torp_armor", 0); c.jink_g = r.num("jink_g", 0); c.shell_t = r.num("shell_t", 0); c.shell_kind = r.str("shell_kind", ""); c.shell_cover = r.num("shell_cover", 0.7);
            c.sec.range_km = r.num("sec_range_km", 0); c.sec.max_range_km = c.sec.range_km; c.sec.shells = r.inum("sec_shells", 0); c.sec.damage = r.num("sec_damage", 0);
            c.sec.reload_s = r.num("sec_reload_s", 12); c.sec.salvos = r.inum("sec_salvos", 300); c.sec.dispersion = r.num("sec_dispersion", 0.007); c.sec.shell_kms = r.num("sec_shell_kms", 0.8);
            arcs("sec_arcs", c.sec.arcs);
            c.coast.range_km = c.coast.max_range_km = r.num("coast_range_km", 0); c.coast.shells = r.inum("coast_shells", 0); c.coast.damage = r.num("coast_damage", 0);
            c.coast.reload_s = r.num("coast_reload_s", 120); c.coast.salvos = r.inum("coast_salvos", 40); c.coast.dispersion = r.num("coast_dispersion", 0.005); c.coast.shell_kms = r.num("coast_shell_kms", 0.7);
            c.coast_arc_deg = r.num("coast_arc_deg", 120); { std::istringstream a(r.str("coast_facings", "")); double v; while (a >> v) c.coast_facings.push_back(v); }
            c.sec_aa = r.num("sec_aa", 0); c.shell_spare_t = r.num("shell_spare_t", 0);
            r.finish(); ships_[key] = c;
        } else if (kind == "craft") {
            CraftClass c; c.key = key;
            c.name = r.str("name", key); c.abbrev = r.str("abbrev", "??"); c.role = parseRole(r.str("role", "multirole"));
            c.speed_kmh = r.num("speed_kmh", 500); c.boost_kmh = r.num("boost_kmh", 0); c.boost_min = r.num("boost_min", 0);
            c.hp = r.num("hp", 10); c.air_attack = r.num("air_attack", 1); c.ship_attack = r.num("ship_attack", 0);
            c.anti_torp = r.num("anti_torp", 0); c.torps = r.inum("torps", 0); c.torp_type = r.str("torp_type", "");
            c.release_km = r.num("release_km", 8); c.sensor_km = r.num("sensor_km", 20);
            c.endurance_min = r.num("endurance_min", 180); c.signature = r.num("signature", 0.1);
            c.aa_vuln = r.num("aa_vuln", 1); c.slot_size = r.inum("slot_size", 1);
            r.finish(); crafts_[key] = c;
        } else if (kind == "torp") {
            TorpClass t; t.key = key; t.name = r.str("name", key);
            t.speed_kmh = r.num("speed_kmh", 120); t.range_km = r.num("range_km", 40); t.damage = r.num("damage", 300);
            t.hp = r.num("hp", 3); t.seeker_km = r.num("seeker_km", 8);
            t.sprint_kmh = r.num("sprint_kmh", 0); t.sprint_km = r.num("sprint_km", 0); t.run_signature = r.num("run_signature", 1); t.turn_dps = r.num("turn_dps", 6); t.sprint_heard_km = r.num("sprint_heard_km", -1);
            t.seeks_radar = r.inum("seeks_radar", 0) != 0;
            r.finish(); torps_[key] = t;
        } else {
            warnings.push_back("unknown section [" + name + "]");
        }
    }
    for (auto& [k, s] : ships_) {
        if (!s.torp_type.empty() && !torps_.count(s.torp_type)) warnings.push_back("ship." + k + ": unknown torp_type " + s.torp_type);
        if (!s.arm_type.empty() && !torps_.count(s.arm_type)) warnings.push_back("ship." + k + ": unknown arm_type " + s.arm_type);
        for (auto& h : s.hangar) if (!crafts_.count(h.first)) warnings.push_back("ship." + k + ": unknown craft " + h.first);
    }
    for (auto& [k, c] : crafts_)
        if (!c.torp_type.empty() && !torps_.count(c.torp_type)) warnings.push_back("craft." + k + ": unknown torp_type " + c.torp_type);
    return true;
}

const ShipClass* ClassDB::ship(const std::string& k) const { auto it = ships_.find(k); return it == ships_.end() ? nullptr : &it->second; }
const CraftClass* ClassDB::craft(const std::string& k) const { auto it = crafts_.find(k); return it == crafts_.end() ? nullptr : &it->second; }
const TorpClass* ClassDB::torp(const std::string& k) const { auto it = torps_.find(k); return it == torps_.end() ? nullptr : &it->second; }

} // namespace sf

double sf::GunSpec::bearShare(double relDeg) const {
    if (arcs.size() != 36) return 1;
    double a = std::fmod(relDeg, 360.0); if (a < 0) a += 360;
    int i = int(a / 10) % 36; double f = a / 10 - std::floor(a / 10);
    return arcs[size_t(i)] * (1 - f) + arcs[size_t((i + 1) % 36)] * f;
}
