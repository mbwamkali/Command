#include "lines.hpp"
#include "sf/data.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace sf {

namespace {
std::string trim(const std::string& s) { size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r"); return a == std::string::npos ? std::string() : s.substr(a, b - a + 1); }
std::string low(std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
const std::vector<std::string> kPlaceholders = {"reason", "target", "ship", "bearing", "range", "weapon", "count", "class", "real", "a_class", "a_real"};
}

const std::vector<std::string>& LineBank::knownMoments() {
    static const std::vector<std::string> m = {"refuse", "adapt", "aye", "contact", "identified", "ship_lost", "low_ammo", "torp_inbound", "under_attack", "hunch_distract", "hunch_find_main", "hunch_quiet", "hunch_doubt", "hunch_read"};
    return m;
}

bool LineBank::load(const std::string& path, std::string& err) {
    std::string text;
    if (!readTextFile(path, text)) { err = "cannot open " + path; return false; }
    return loadText(text, path, err);
}

bool LineBank::loadText(const std::string& text, const std::string& name, std::string& err) {
    std::istringstream in(text); std::string raw, moment; int ln = 0;
    std::map<std::string, std::vector<Line>> out;
    auto fail = [&](const std::string& m) { err = name + ":" + std::to_string(ln) + ": " + m; return false; };
    while (std::getline(in, raw)) {
        ++ln;
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            moment = low(trim(line.substr(1, line.size() - 2)));
            if (std::find(knownMoments().begin(), knownMoments().end(), moment) == knownMoments().end()) return fail("unknown moment [" + moment + "]");
            continue;
        }
        if (moment.empty()) return fail("a line before any [moment]");
        Line l;
        size_t sep = line.find("::");
        std::string conds = sep == std::string::npos ? std::string() : line.substr(0, sep);
        l.text = trim(sep == std::string::npos ? line : line.substr(sep + 2));
        if (l.text.empty()) return fail("empty line text");
        std::istringstream cs(conds); std::string c;
        while (cs >> c) {
            Cond k; c = low(c);
            auto num = [&](size_t at, double& v) { char* e; v = std::strtod(c.c_str() + at, &e); return *e == 0 && at < c.size(); };
            if (c == "veteran") { k.kind = Cond::SkillGe; k.v = 0.7; }
            else if (c == "green") { k.kind = Cond::SkillLt; k.v = 0.3; }
            else if (c.rfind("morale<", 0) == 0 && num(7, k.v)) k.kind = Cond::MoraleLt;
            else if (c.rfind("morale>", 0) == 0 && num(7, k.v)) k.kind = Cond::MoraleGt;
            else if (c.rfind("skill>=", 0) == 0 && num(7, k.v)) k.kind = Cond::SkillGe;
            else if (c.rfind("skill<", 0) == 0 && num(6, k.v)) k.kind = Cond::SkillLt;
            else if (c.rfind("faction=", 0) == 0) {
                k.kind = Cond::Faction; std::stringstream fs(c.substr(8)); std::string f;
                while (std::getline(fs, f, '|')) if (!f.empty()) k.factions.push_back(f);
                if (k.factions.empty()) return fail("faction= needs a name");
            } else return fail("unknown condition '" + c + "'");
            l.conds.push_back(k);
        }
        for (size_t p = l.text.find('{'); p != std::string::npos; p = l.text.find('{', p + 1)) {
            size_t q = l.text.find('}', p); if (q == std::string::npos) return fail("unclosed {");
            std::string ph = l.text.substr(p + 1, q - p - 1);
            if (std::find(kPlaceholders.begin(), kPlaceholders.end(), ph) == kPlaceholders.end()) return fail("unknown placeholder {" + ph + "}");
        }
        if ((moment == "refuse" || moment == "adapt") && l.text.find("{reason}") == std::string::npos)
            return fail("a " + moment + " line must say why: put {reason} in it");
        out[moment].push_back(l);
    }
    for (auto& [m, v] : out) { auto& dst = lines_[m]; dst.insert(dst.end(), v.begin(), v.end()); }
    return true;
}

bool LineBank::fits(const Line& l, const LineSpeaker& who) {
    for (auto& c : l.conds) {
        switch (c.kind) {
        case Cond::MoraleLt: if (!(who.morale < c.v)) return false; break;
        case Cond::MoraleGt: if (!(who.morale > c.v)) return false; break;
        case Cond::SkillGe: if (!(who.skill >= c.v - 1e-9)) return false; break;
        case Cond::SkillLt: if (!(who.skill < c.v)) return false; break;
        case Cond::Faction: {
            std::string f = low(who.faction); bool any = false;
            for (auto& x : c.factions) if (f.find(x) != std::string::npos) any = true;
            if (!any) return false; break;
        }
        }
    }
    return true;
}

std::vector<const std::string*> LineBank::fitting(const std::string& moment, const LineSpeaker& who) const {
    std::vector<const std::string*> r;
    auto it = lines_.find(moment); if (it == lines_.end()) return r;
    for (auto& l : it->second) if (fits(l, who)) r.push_back(&l.text);
    return r;
}

size_t LineBank::count(const std::string& moment) const { auto it = lines_.find(moment); return it == lines_.end() ? 0 : it->second.size(); }
std::vector<std::string> LineBank::moments() const { std::vector<std::string> v; for (auto& [m, l] : lines_) v.push_back(m); return v; }

std::string fillLine(const std::string& tmpl, const std::map<std::string, std::string>& vars) {
    std::string out; size_t i = 0;
    while (i < tmpl.size()) {
        size_t p = tmpl.find('{', i);
        if (p == std::string::npos) { out += tmpl.substr(i); break; }
        size_t q = tmpl.find('}', p);
        if (q == std::string::npos) { out += tmpl.substr(i); break; }
        out += tmpl.substr(i, p - i);
        auto it = vars.find(tmpl.substr(p + 1, q - p - 1));
        out += it != vars.end() ? it->second : tmpl.substr(p, q - p + 1);
        i = q + 1;
    }
    return out;
}

} // namespace sf
