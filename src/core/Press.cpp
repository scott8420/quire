#include "core/Press.hpp"

#include <algorithm>
#include <cmath>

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

}  // namespace quire::core
