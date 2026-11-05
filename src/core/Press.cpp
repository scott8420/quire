#include "core/Press.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace quire::core {
namespace {
// Sheet dimensions are authored in inches and compared against measured stock,
// so an exact == would be a coin toss. One thousandth of a point is far below
// any real paper tolerance and far above any float noise.
constexpr double kFitEpsPt = 0.001;
}  // namespace

const char* rotation_name(Rotation r) {
    switch (r) {
        case Rotation::None:  return "none";
        case Rotation::CW90:  return "90 clockwise";
        case Rotation::CCW90: return "90 counter-clockwise";
        case Rotation::R180:  break;
    }
    return "180";
}

int rotation_degrees(Rotation r) {
    switch (r) {
        case Rotation::None:  return 0;
        case Rotation::CW90:  return 90;
        case Rotation::CCW90: return -90;
        case Rotation::R180:  break;
    }
    return 180;
}

const char* feed_name(FeedOrientation f) {
    return f == FeedOrientation::Portrait ? "portrait" : "landscape";
}

const char* duplex_back_name(DuplexBack b) {
    switch (b) {
        case DuplexBack::Unknown: return "not yet checked";
        case DuplexBack::Aligned: return "aligned";
        case DuplexBack::Turned:  break;
    }
    return "half a turn round";
}

bool   DuplexOffset::is_zero() const { return dx_pt == 0.0 && dy_pt == 0.0; }
double DuplexOffset::magnitude_pt() const { return std::hypot(dx_pt, dy_pt); }

const char* registration_name(Registration r) {
    switch (r) {
        case Registration::NeverChecked:   return "never checked";
        case Registration::Centred:        return "centred";
        case Registration::OffWorthReseat: return "off -- worth reseating the cartridge";
        case Registration::OutOfRange:     break;
    }
    return "out of range -- the cartridge is the problem, not the offset";
}

Registration classify_registration(bool checked, double magnitude_pt) {
    // Unchecked dominates. A magnitude that was never read off a sheet is not
    // a small one, and the band must not be applied to a number nobody looked
    // at -- that would report the SEEDED 4pt as "centred" and retire the very
    // question the calibration sheet exists to ask.
    if (!checked) return Registration::NeverChecked;
    const double m = std::abs(magnitude_pt);
    // Boundaries are inclusive-below: exactly one tick reads as centred,
    // because the tick is what the eye resolves and a value sitting on it is
    // indistinguishable from one just inside it.
    if (m <= kCentredBandPt)  return Registration::Centred;
    if (m <= kDriftCeilingPt) return Registration::OffWorthReseat;
    return Registration::OutOfRange;
}

const char* calibration_state_name(CalibrationState s) {
    switch (s) {
        case CalibrationState::NeverMeasured: return "never measured";
        case CalibrationState::Current:       return "current";
        case CalibrationState::Stale:         break;
    }
    return "stale -- the cartridge changed since";
}

Registration CalibrationRecord::verdict() const {
    return classify_registration(measured(), back_offset.magnitude_pt());
}

CalibrationState Press::calibration_state() const {
    if (!calibrated()) return CalibrationState::NeverMeasured;
    // Either side unrecorded means the match cannot be established. Stale, not
    // Current: see the field comment. An unknown cartridge is not a matching
    // one.
    if (cartridge.empty() || calibrated_cartridge.empty())
        return CalibrationState::Stale;
    return cartridge == calibrated_cartridge ? CalibrationState::Current
                                             : CalibrationState::Stale;
}

Registration Press::registration() const {
    return classify_registration(calibration_state() == CalibrationState::Current,
                                 back_offset.magnitude_pt());
}

double ScaleRatio::factor() const {
    return measured() ? static_cast<double>(true_mm) / measured_mm : 1.0;
}

std::string ScaleRatio::describe() const {
    if (!measured()) return "never measured";
    char buf[96];
    // One decimal, and none when the reading was whole: "296", not "296.0".
    char m[32];
    std::snprintf(m, sizeof m, "%.1f", measured_mm);
    std::string ms = m;
    if (ms.size() > 2 && ms.compare(ms.size() - 2, 2, ".0") == 0) ms.resize(ms.size() - 2);
    std::snprintf(buf, sizeof buf, "%d : %s \u2014 prints at %.1f%%",
                  true_mm, ms.c_str(), percent());
    return buf;
}

int diagonal_true_mm(double sheet_w_pt, double sheet_h_pt) {
    const double margin = mm(10.0);
    const double w = sheet_w_pt - 2.0 * margin, h = sheet_h_pt - 2.0 * margin;
    if (w <= 0.0 || h <= 0.0) return 0;
    // Round DOWN to a whole 10 mm: a line that does not fit is not a line, and
    // a round number is one Scott can check the division against by hand.
    const double d_mm = std::hypot(w, h) / kPtPerMm;
    const int fits = static_cast<int>(std::floor(d_mm / 10.0 + 1e-9)) * 10;
    return std::min(fits, kRuleReachMm);   // one placement of the rule
}

bool Press::accepts(const Paper& p) const {
    const double w = p.width_pt, h = p.height_pt;
    const double W = max_width_pt + kFitEpsPt, H = max_height_pt + kFitEpsPt;
    return (w <= W && h <= H) || (h <= W && w <= H);
}

const std::vector<Press>& press_profiles() {
    static const std::vector<Press> kProfiles = {
        // The text press. The 4pt is Scott's measured number, carried over from
        // the pdfjam `--trim "4pt 0pt -4pt 0pt"` workflow this app replaces --
        // seeded, not calibrated, hence the empty date: the app should still ask
        // to see a test sheet before trusting it.
        {"Text press", inches(8.5), inches(14.0), /*duplex=*/true,
         DuplexOffset{4.0, 0.0}, DuplexBack::Unknown, Rotation::None,
         FeedOrientation::Portrait,
         /*calibrated_on=*/"",
         "Seeded from the pdfjam workflow's 4pt trim. Not yet verified here."},
        // The cover press. Out of v1's feature set, in v1's data model, so that
        // nothing downstream gets to assume portrait duplex.
        {"Cover press", inches(12.0), inches(18.0), /*duplex=*/false,
         DuplexOffset{}, DuplexBack::Unknown, Rotation::CCW90,
         FeedOrientation::Landscape,
         /*calibrated_on=*/"",
         "Cover layout is out of v1; the profile exists so the model doesn't "
         "foreclose it."},
    };
    return kProfiles;
}

const Press* find_press(const std::string& name) {
    for (const auto& p : press_profiles())
        if (p.name == name) return &p;
    return nullptr;
}

std::string press_problem(const std::vector<Press>& lib) {
    if (lib.empty()) return "The library needs at least one printer.";
    for (std::size_t i = 0; i < lib.size(); ++i) {
        const Press& p = lib[i];
        const std::string who = p.name.empty()
            ? "Printer " + std::to_string(i + 1) : "\u201c" + p.name + "\u201d";
        if (p.name.empty()) return who + " has no name.";
        for (std::size_t j = 0; j < i; ++j)
            if (lib[j].name == p.name)
                return "Two printers are named " + who + " \u2014 names choose a "
                       "printer, so each must be different.";
        if (!(p.max_width_pt > 0.0) || !(p.max_height_pt > 0.0))
            return who + " needs the largest sheet it takes.";
    }
    return {};
}

}  // namespace quire::core
