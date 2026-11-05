#include "core/CollatingMarks.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace quire::core {

MarkLayout mark_layout(int n, double page_h, const MarkSettings& m) {
    MarkLayout L;
    if (n <= 0) return L;
    const double top = m.waste_pt + m.kettle_pt + m.clearance_pt;
    L.usable_pt = page_h - 2.0 * top;
    if (L.usable_pt < m.min_step_pt || m.min_step_pt <= 0.0) return L;
    const int max_per = static_cast<int>(std::floor(L.usable_pt / m.min_step_pt + 1e-9));
    L.cycles    = (n + max_per - 1) / max_per;
    L.per_cycle = (n + L.cycles - 1) / L.cycles;
    L.step_pt   = L.usable_pt / L.per_cycle;
    L.fits      = true;
    return L;
}

std::vector<Polyline> digit_strokes(int d, double x, double y, double w, double h) {
    // Segment ends, y down from the top (paper y is up, so subtract).
    const double xl = x, xr = x + w, yt = y, ym = y - h / 2.0, yb = y - h;
    const Polyline A{{xl, yt}, {xr, yt}}, B{{xr, yt}, {xr, ym}}, C{{xr, ym}, {xr, yb}},
                   D{{xl, yb}, {xr, yb}}, E{{xl, ym}, {xl, yb}}, F{{xl, yt}, {xl, ym}},
                   G{{xl, ym}, {xr, ym}};
    static const char* kSeg[10] = {"ABCDEF", "BC", "ABGED", "ABGCD", "FGBC",
                                   "AFGCD", "AFGEDC", "ABC", "ABCDEFG", "ABCDFG"};
    std::vector<Polyline> out;
    if (d < 0 || d > 9) return out;
    for (const char* s = kSeg[d]; *s; ++s) {
        switch (*s) {
            case 'A': out.push_back(A); break;
            case 'B': out.push_back(B); break;
            case 'C': out.push_back(C); break;
            case 'D': out.push_back(D); break;
            case 'E': out.push_back(E); break;
            case 'F': out.push_back(F); break;
            case 'G': out.push_back(G); break;
        }
    }
    return out;
}

CollatingMark build_mark(int index, int count, double fold_x, double page_top,
                         double page_h, const MarkSettings& m, bool& ok) {
    CollatingMark mk;
    const MarkLayout L = mark_layout(count, page_h, m);
    ok = L.fits && index >= 0 && index < count;
    if (!ok) return mk;
    mk.signature_index = index;
    mk.number = index + 1;
    mk.gray   = std::clamp(m.gray, 0.0, 1.0);
    mk.w_pt   = m.width_pt;
    mk.h_pt   = L.step_pt;
    const double top = page_top - (m.waste_pt + m.kettle_pt + m.clearance_pt) -
                       (index % L.per_cycle) * L.step_pt;
    mk.x_pt = fold_x - m.width_pt / 2.0;
    mk.y_pt = top - L.step_pt;

    // Digits: stacked, centred, sized off the mark's width.
    const std::string digits = std::to_string(mk.number);
    const double dh  = m.width_pt * 0.72;
    const double dw  = m.width_pt * 0.44;
    const double gap = dh * 0.32;
    mk.stroke_pt = m.width_pt * 0.12;
    const int nd = static_cast<int>(digits.size());
    const double total = nd * dh + (nd - 1) * gap;
    double y = top - (L.step_pt - total) / 2.0;
    for (char c : digits) {
        // A seven-segment 1 is its right-hand strokes; centre it on the fold.
        const double x0 = (c == '1') ? fold_x - dw : fold_x - dw / 2.0;
        auto s = digit_strokes(c - '0', x0, y, dw, dh);
        mk.strokes.insert(mk.strokes.end(), s.begin(), s.end());
        y -= dh + gap;
    }
    return mk;
}

}  // namespace quire::core
