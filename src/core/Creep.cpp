#include "core/Creep.hpp"

#include <algorithm>

namespace quire::core {

double creep_shift_pt(int sheet_index, double caliper_pt) {
    if (sheet_index <= 0 || caliper_pt <= 0.0) return 0.0;
    return static_cast<double>(sheet_index) * caliper_pt;
}

double creep_max_shift_pt(int sheets, double caliper_pt) {
    // The innermost sheet is index sheets-1. A single sheet wraps nothing.
    return creep_shift_pt(sheets - 1, caliper_pt);
}

CreepReport creep_for(const Signature& sig, const Paper& paper, double threshold_pt) {
    CreepReport r;
    r.sheets     = sig.sheets();
    r.caliper_pt = paper.caliper_pt;
    r.measurable = paper.has_caliper();
    if (!r.measurable) return r;   // max_shift stays 0, but compensate stays false
    r.max_shift_pt = creep_max_shift_pt(r.sheets, r.caliper_pt);
    r.compensate   = r.max_shift_pt > threshold_pt;
    return r;
}

std::vector<double> creep_profile(const Signature& sig, const Paper& paper) {
    const int n = std::max(0, sig.sheets());
    std::vector<double> out;
    out.reserve(static_cast<std::size_t>(n));
    for (int k = 0; k < n; ++k)
        out.push_back(creep_shift_pt(k, paper.caliper_pt));
    return out;
}

}  // namespace quire::core
