#include "core/Profiles.hpp"

#include "json.hpp"

#include <filesystem>
#include <cmath>
#include <fstream>

namespace fs = std::filesystem;
using nlohmann::json;

namespace quire::core {
namespace {

// ── Enum <-> wire name ───────────────────────────────────────────────────────
// The wire names are NOT the display strings from Paper.cpp / Press.cpp. Those
// are prose ("grain unknown", "half a turn round") and are free to be reworded
// for the report line; these are a file format and must not move. Keeping them
// separate is the point -- a display string that doubles as a key is a rename
// away from orphaning every saved profile.

const char* wire(Grain g) {
    switch (g) {
        case Grain::Short: return "short";
        case Grain::Long:  return "long";
        case Grain::Unknown: break;
    }
    return "unknown";
}
Grain grain_from_wire(const std::string& s) {
    if (s == "short") return Grain::Short;
    if (s == "long")  return Grain::Long;
    return Grain::Unknown;          // anything unrecognised -> the honest state
}

const char* wire(Rotation r) {
    switch (r) {
        case Rotation::None:  return "none";
        case Rotation::CW90:  return "cw90";
        case Rotation::CCW90: return "ccw90";
        case Rotation::R180:  break;
    }
    return "r180";
}
Rotation rotation_from_wire(const std::string& s) {
    if (s == "cw90")  return Rotation::CW90;
    if (s == "ccw90") return Rotation::CCW90;
    if (s == "r180")  return Rotation::R180;
    return Rotation::None;
}

const char* wire(FeedOrientation f) {
    return f == FeedOrientation::Landscape ? "landscape" : "portrait";
}
FeedOrientation feed_from_wire(const std::string& s) {
    return s == "landscape" ? FeedOrientation::Landscape : FeedOrientation::Portrait;
}

const char* wire(DuplexBack b) {
    switch (b) {
        case DuplexBack::Aligned: return "aligned";
        case DuplexBack::Turned:  return "turned";
        case DuplexBack::Unknown: break;
    }
    return "unknown";
}
DuplexBack back_from_wire(const std::string& s) {
    if (s == "aligned") return DuplexBack::Aligned;
    if (s == "turned")  return DuplexBack::Turned;
    return DuplexBack::Unknown;     // never guess which way the press turns
}

// ── Field readers that tolerate absence ──────────────────────────────────────
// A key that is missing or of the wrong type yields the fallback rather than
// throwing. Absence is ordinary here: a file written by an older build will not
// carry the s006 cartridge fields, and it must still load.
double  num(const json& j, const char* k, double d = 0.0) {
    auto it = j.find(k);
    return (it != j.end() && it->is_number()) ? it->get<double>() : d;
}
bool    boolean(const json& j, const char* k, bool d = false) {
    auto it = j.find(k);
    return (it != j.end() && it->is_boolean()) ? it->get<bool>() : d;
}
std::string str(const json& j, const char* k, const char* d = "") {
    auto it = j.find(k);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string(d);
}

json paper_to_json(const Paper& p) {
    return json{
        {"name",       p.name},
        {"width_pt",   p.width_pt},
        {"height_pt",  p.height_pt},
        {"grain",      wire(p.grain)},
        {"caliper_pt", p.caliper_pt},
        {"weight",     p.weight},
    };
}

Paper paper_from_json(const json& j) {
    Paper p;
    p.name       = str(j, "name");
    p.width_pt   = num(j, "width_pt");
    p.height_pt  = num(j, "height_pt");
    p.grain      = grain_from_wire(str(j, "grain", "unknown"));
    // A caliper is either measured or it is not. A negative number on the wire
    // is not a thinner sheet, it is a corrupt field, and 0 is the state that
    // already means "unmeasured" everywhere else -- Paper::has_caliper reads
    // > 0.0 and creep checks rather than assumes.
    const double c = num(j, "caliper_pt");
    p.caliper_pt = c > 0.0 ? c : 0.0;
    p.weight     = str(j, "weight");
    return p;
}

json record_to_json(const CalibrationRecord& r) {
    return json{
        {"dx_pt",       r.back_offset.dx_pt},
        {"dy_pt",       r.back_offset.dy_pt},
        {"back_turn",   wire(r.back_turn)},
        {"measured_on", r.measured_on},
        {"cartridge",   r.cartridge},
        {"notes",       r.notes},
    };
}

CalibrationRecord record_from_json(const json& j) {
    CalibrationRecord r;
    r.back_offset.dx_pt = num(j, "dx_pt");
    r.back_offset.dy_pt = num(j, "dy_pt");
    r.back_turn         = back_from_wire(str(j, "back_turn", "unknown"));
    r.measured_on       = str(j, "measured_on");
    r.cartridge         = str(j, "cartridge");
    r.notes             = str(j, "notes");
    return r;
}

json press_to_json(const Press& p) {
    json hist = json::array();
    for (const auto& r : p.history) hist.push_back(record_to_json(r));
    return json{
        {"name",                 p.name},
        {"max_width_pt",         p.max_width_pt},
        {"max_height_pt",        p.max_height_pt},
        {"duplex",               p.duplex},
        {"dx_pt",                p.back_offset.dx_pt},
        {"dy_pt",                p.back_offset.dy_pt},
        {"back_turn",            wire(p.back_turn)},
        {"sheet_rotation",       wire(p.sheet_rotation)},
        {"feed",                 wire(p.feed)},
        {"calibrated_on",        p.calibrated_on},
        {"cartridge",            p.cartridge},
        {"calibrated_cartridge", p.calibrated_cartridge},
        {"notes",                p.notes},
        {"history",              hist},
        // s009: the scale as the two lengths it was read from, never as a
        // percentage. 0 / 0 is "never measured" and round-trips as such.
        {"scale_true_mm",        p.scale.true_mm},
        {"scale_measured_mm",    p.scale.measured_mm},
        {"cups_queue",           p.queue},   // s009 3c; "" = system default
        {"front_dx_pt",          p.front_offset.dx_pt},   // s009: centring, per side
        {"front_dy_pt",          p.front_offset.dy_pt},
    };
}

Press press_from_json(const json& j) {
    Press p;
    p.name                 = str(j, "name");
    p.max_width_pt         = num(j, "max_width_pt");
    p.max_height_pt        = num(j, "max_height_pt");
    p.duplex               = boolean(j, "duplex");
    p.back_offset.dx_pt    = num(j, "dx_pt");
    p.back_offset.dy_pt    = num(j, "dy_pt");
    p.back_turn            = back_from_wire(str(j, "back_turn", "unknown"));
    p.sheet_rotation       = rotation_from_wire(str(j, "sheet_rotation", "none"));
    p.feed                 = feed_from_wire(str(j, "feed", "portrait"));
    p.calibrated_on        = str(j, "calibrated_on");
    p.cartridge            = str(j, "cartridge");
    p.calibrated_cartridge = str(j, "calibrated_cartridge");
    p.notes                = str(j, "notes");
    // s009. Absent in every file written before it, which reads as never
    // measured -- the right answer for a press nobody has measured. The true
    // length is whole (it is drawn in whole 10 mm); the reading is to a tenth
    // at most. Anything else is a corrupt field, not a reading.
    {
        const double t = num(j, "scale_true_mm");
        const double m = num(j, "scale_measured_mm");
        const bool whole_t = t == std::floor(t);
        const bool tenths  = std::abs(m * 10.0 - std::round(m * 10.0)) < 1e-6;
        if (t > 0.0 && m > 0.0 && whole_t && tenths) {
            p.scale.true_mm     = static_cast<int>(t);
            p.scale.measured_mm = std::round(m * 10.0) / 10.0;
        }
    }
    p.queue = str(j, "cups_queue");
    p.front_offset.dx_pt = num(j, "front_dx_pt");   // absent before s009: no shift
    p.front_offset.dy_pt = num(j, "front_dy_pt");
    auto it = j.find("history");
    if (it != j.end() && it->is_array())
        for (const auto& e : *it)
            if (e.is_object()) p.history.push_back(record_from_json(e));
    return p;
}

// One loader for both libraries: open, parse, read the array under `key`,
// fall back to the seed on any failure. Written once so the two cannot drift
// in their handling of a missing file, which is the ordinary case.
template <typename T, typename FromJson>
std::vector<T> load_list(const std::string& file, const char* key,
                         const std::vector<T>& seed, FromJson from_json) {
    std::ifstream f(file);
    if (!f) return seed;                       // first run -- not an error
    try {
        json j;
        f >> j;
        auto it = j.find(key);
        if (it == j.end() || !it->is_array()) return seed;
        std::vector<T> out;
        for (const auto& e : *it)
            if (e.is_object()) out.push_back(from_json(e));
        // An empty list on disk would present as "you own no paper", which is
        // never what an empty file means. The seed is the better answer.
        return out.empty() ? seed : out;
    } catch (const std::exception&) {
        return seed;                           // unparseable -> seed, never throw
    }
}

template <typename T, typename ToJson>
bool save_list(const std::string& file, const char* key,
               const std::vector<T>& list, ToJson to_json) {
    try {
        const auto dir = fs::path(file).parent_path();
        if (!dir.empty()) fs::create_directories(dir);
    } catch (const std::exception&) {
        return false;
    }
    json arr = json::array();
    for (const auto& e : list) arr.push_back(to_json(e));
    json j;
    j[key] = arr;
    std::ofstream f(file);
    if (!f) return false;
    f << j.dump(2) << "\n";
    return static_cast<bool>(f);
}

}  // namespace

std::string encode_paper(const Paper& p) { return paper_to_json(p).dump(2); }
std::string encode_press(const Press& p) { return press_to_json(p).dump(2); }

bool decode_paper(const std::string& s, Paper& out) {
    try {
        const json j = json::parse(s);
        if (!j.is_object()) return false;
        out = paper_from_json(j);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool decode_press(const std::string& s, Press& out) {
    try {
        const json j = json::parse(s);
        if (!j.is_object()) return false;
        out = press_from_json(j);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<Paper> load_papers(const std::string& file) {
    return load_list<Paper>(file, "papers", paper_stock(), paper_from_json);
}

std::vector<Press> load_presses(const std::string& file) {
    return load_list<Press>(file, "presses", press_profiles(), press_from_json);
}

bool save_papers(const std::string& file, const std::vector<Paper>& list) {
    return save_list(file, "papers", list, paper_to_json);
}

bool save_presses(const std::string& file, const std::vector<Press>& list) {
    return save_list(file, "presses", list, press_to_json);
}

}  // namespace quire::core
