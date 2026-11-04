#include "core/CalibrationSheet.hpp"

#include <cmath>
#include <cstdio>

namespace quire::core {

const char* tick_rank_name(TickRank r) {
    switch (r) {
        case TickRank::Sixteenth: return "sixteenth";
        case TickRank::Quarter:   return "quarter";
        case TickRank::Inch:      return "inch";
    }
    return "sixteenth";
}

const char* axis_name(Axis a) { return a == Axis::X ? "x" : "y"; }


bool Gauge::honest() const {
    return std::abs(line.length_pt() - length_pt) < 1e-9;
}

double Segment::length_pt() const {
    return std::hypot(x1 - x0, y1 - y0);
}

const Tick* Comb::zero() const {
    for (const auto& t : ticks)
        if (t.index == 0) return &t;
    return nullptr;
}

bool CalibrationSpec::valid() const {
    return sheet_w_pt > 0.0 && sheet_h_pt > 0.0 &&
           tick_pitch_pt > 0.0 && ticks_each_side > 0;
}

CalibrationSpec calibration_spec_for(const Paper& paper, const Press& press,
                                     const std::string& printed_on) {
    CalibrationSpec s;
    // LANDSCAPE BY CONSTRUCTION. The long edge goes across, which puts the fold
    // parallel to the short edge -- the fold `half_fold_axis()` describes. The
    // instrument has to fold the way the book folds or the crease it is read
    // against is not the crease the book has.
    s.sheet_w_pt = paper.long_edge_pt();
    s.sheet_h_pt = paper.short_edge_pt();
    s.press_name = press.name;
    s.cartridge  = press.cartridge;
    s.printed_on = printed_on;
    return s;
}

namespace {

TickRank rank_for(int index, int per_quarter) {
    if (index == 0) return TickRank::Inch;
    if (per_quarter > 0 && index % per_quarter == 0) return TickRank::Quarter;
    return TickRank::Sixteenth;
}

double length_for(TickRank r, const CalibrationSpec& s) {
    switch (r) {
        case TickRank::Inch:      return s.len_inch_pt;
        case TickRank::Quarter:   return s.len_quarter_pt;
        case TickRank::Sixteenth: return s.len_sixteenth_pt;
    }
    return s.len_sixteenth_pt;
}

// One short ruler, set near the crosshair. (ox,oy) is its ZERO: on the sheet's
// centre along the axis it measures, offset along the axis it does not.
//
// Ticks ADVANCE along the measured axis and are DRAWN across it -- up from the
// dx scale's spine, right from the dy scale's -- so a reading is taken from a
// tick's root on the spine rather than from the middle of a straddling mark.
Comb build_comb(Axis axis, const CalibrationSpec& s, double ox, double oy) {
    Comb c;
    c.axis        = axis;
    c.origin_x_pt = ox;
    c.origin_y_pt = oy;

    const double half = s.ruler_half_span_pt();
    c.spine = (axis == Axis::X)
        ? Segment{ox - half, oy, ox + half, oy, s.mark_pt}
        : Segment{ox, oy - half, ox, oy + half, s.mark_pt};

    // A quarter inch is four sixteenths only because the pitch says so. Derive
    // it rather than writing 4, so changing the pitch cannot leave the ranks
    // describing divisions the ticks no longer fall on.
    const int per_quarter =
        static_cast<int>(std::lround(inches(0.25) / s.tick_pitch_pt));

    for (int i = -s.ticks_each_side; i <= s.ticks_each_side; ++i) {
        Tick t;
        t.rank      = rank_for(i, per_quarter);
        t.index     = i;
        t.offset_pt = i * s.tick_pitch_pt;

        const double len = length_for(t.rank, s);
        if (axis == Axis::X) {
            const double x = ox + t.offset_pt;
            t.line = {x, oy, x, oy + len, s.fine_pt};
        } else {
            const double y = oy + t.offset_pt;
            t.line = {ox, y, ox + len, y, s.fine_pt};
        }
        c.ticks.push_back(t);
    }
    return c;
}

std::string fmt_inches(double pt) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", pt / kPtPerInch);
    return buf;
}

}  // namespace

std::vector<Segment> CalibrationDrawing::all_segments() const {
    std::vector<Segment> out;
    if (empty()) return out;
    out.push_back(fold);
    out.push_back(centre_line);
    out.push_back(crosshair_h);
    out.push_back(crosshair_v);
    for (const auto& c : combs) {
        out.push_back(c.spine);
        for (const auto& t : c.ticks) out.push_back(t.line);
    }
    for (const auto& g : gauges) {
        out.push_back(g.line);
        out.push_back(g.cap0);
        out.push_back(g.cap1);
    }
    return out;
}

const Comb* CalibrationDrawing::comb(Axis a) const {
    for (const auto& c : combs)
        if (c.axis == a) return &c;
    return nullptr;
}

namespace {
// x -> W - x, applied to a whole segment. Both endpoints, so a tick that grew
// rightward on the front grows leftward on the back without anything having to
// know which way it pointed.
void mirror(Segment& g, double w) {
    g.x0 = w - g.x0;
    g.x1 = w - g.x1;
}

// A gauge of stated length, with a mark across each end. Measured BETWEEN the
// end marks, so the caps are drawn across the span rather than beyond it and
// a rule laid on the sheet reads the number the label claims.
Gauge build_gauge(Axis axis, const CalibrationSpec& s, double cx, double cy) {
    Gauge g;
    g.axis      = axis;
    g.length_pt = (axis == Axis::X) ? s.gauge_x_pt : s.gauge_y_pt;

    const double half = g.length_pt / 2.0;
    const double cap  = s.gauge_cap_pt / 2.0;
    if (axis == Axis::X) {
        g.line = {cx - half, cy, cx + half, cy, s.fine_pt};
        g.cap0 = {cx - half, cy - cap, cx - half, cy + cap, s.mark_pt};
        g.cap1 = {cx + half, cy - cap, cx + half, cy + cap, s.mark_pt};
    } else {
        g.line = {cx, cy - half, cx, cy + half, s.fine_pt};
        g.cap0 = {cx - cap, cy - half, cx + cap, cy - half, s.mark_pt};
        g.cap1 = {cx - cap, cy + half, cx + cap, cy + half, s.mark_pt};
    }
    return g;
}
}  // namespace

CalibrationDrawing build_calibration_sheet(const CalibrationSpec& s,
                                           SheetSide side) {
    CalibrationDrawing d;
    d.side = side;
    if (!s.valid()) return d;   // a sheet with no size draws nothing

    d.sheet_w_pt = s.sheet_w_pt;
    d.sheet_h_pt = s.sheet_h_pt;
    d.fold_x_pt   = s.sheet_w_pt / 2.0;
    d.centre_y_pt = s.sheet_h_pt / 2.0;

    // The two hairlines through true centre. The vertical one is the fold Scott
    // actually makes; the horizontal one is the second crease, made only for
    // this test, and it is the zero the dy scale is read against. Each is drawn
    // full length so the crease can be compared to it along its whole run: a
    // constant gap is offset, and a crossing would be skew -- which this press
    // cannot correct, which is why nothing here tries to quantify it.
    d.fold        = {d.fold_x_pt, 0.0, d.fold_x_pt, s.sheet_h_pt, s.hair_pt};
    d.centre_line = {0.0, d.centre_y_pt, s.sheet_w_pt, d.centre_y_pt, s.hair_pt};

    // The crosshair, at true sheet centre. A plain target: it carries no ticks,
    // because the two scales that do are set off it (see the header on why
    // perpendicular rulers cannot share an origin). Marked weight over the
    // hairlines so the centre POINT stays locatable where two full-length lines
    // cross. Its arms are still the scale's half span, so the target and the
    // rulers are visibly the same size.
    const double arm = s.crosshair_arm_pt();
    d.crosshair_h = {d.fold_x_pt - arm, d.centre_y_pt,
                     d.fold_x_pt + arm, d.centre_y_pt, s.mark_pt};
    d.crosshair_v = {d.fold_x_pt, d.centre_y_pt - arm,
                     d.fold_x_pt, d.centre_y_pt + arm, s.mark_pt};

    // Two scales, not four combs. Scott, s007: a laser press has no cocking or
    // skew adjustment, so separating skew from offset names a fault with no fix
    // -- and the head and tail combs were spending the width of the sheet to
    // measure the same number twice.
    //
    // Each sits one offset away from the crosshair ALONG THE AXIS IT DOES NOT
    // MEASURE, so neither zero moves: the dx scale slides down, the dy scale
    // slides right. The hairline that crosses each one marks its zero, and that
    // hairline is what the crease lands on.
    d.combs.push_back(build_comb(Axis::X, s,
                                 d.fold_x_pt, d.centre_y_pt - s.scale_offset_pt));
    d.combs.push_back(build_comb(Axis::Y, s,
                                 d.fold_x_pt + s.scale_offset_pt, d.centre_y_pt));

    // ── The gauges ──────────────────────────────────────────────────────────
    // Placed clear of everything that carries a reading, and clear of the text
    // column on both sides: the across gauge sits above the centre line, the
    // down gauge out in the half the instructions do not occupy.
    // Three inches up, not two: at two the down gauge's span crossed the across
    // gauge's line, and a rule laid along one would have run over the other at
    // the intersection. Two rulers that touch are one ruler you cannot read.
    d.gauges.push_back(build_gauge(Axis::X, s,
                                   d.fold_x_pt, d.centre_y_pt + inches(3.0)));
    d.gauges.push_back(build_gauge(Axis::Y, s,
                                   d.fold_x_pt + inches(3.0), d.centre_y_pt));

    // ── The mirror ──────────────────────────────────────────────────────────
    // The back is the front seen from the other side of the paper, so every x
    // becomes W - x and every mark lands on the same PHYSICAL point as its twin.
    // The fold, the centre line and the crosshair all pass through the sheet's
    // centre, and the centre is its own mirror -- so the target backs up by
    // construction and only the offset scales change sides. If the two sides
    // then disagree, the disagreement is the back offset and nothing else.
    if (side == SheetSide::Back) {
        mirror(d.fold, s.sheet_w_pt);
        mirror(d.centre_line, s.sheet_w_pt);
        mirror(d.crosshair_h, s.sheet_w_pt);
        mirror(d.crosshair_v, s.sheet_w_pt);
        for (auto& c : d.combs) {
            c.origin_x_pt = s.sheet_w_pt - c.origin_x_pt;
            mirror(c.spine, s.sheet_w_pt);
            for (auto& t : c.ticks) mirror(t.line, s.sheet_w_pt);
        }
        for (auto& g : d.gauges) {
            mirror(g.line, s.sheet_w_pt);
            mirror(g.cap0, s.sheet_w_pt);
            mirror(g.cap1, s.sheet_w_pt);
        }
    }

    // ── The text column ─────────────────────────────────────────────────────
    // Reserved clear of the fold, in the lower-left quadrant, well outside every
    // comb's band. The core cannot measure a string (no font down here), so it
    // reserves the column and authors pre-broken lines; the renderer fits.
    // Mirrored in x like everything else, so the block backs up -- but the
    // PROSE is authored for the side rather than reflected, because mirrored
    // text is unreadable and an instruction that says "right" on a side where
    // the thing is on the left is worse than no instruction.
    // The front block is [0.75in, fold - 0.75in]; mirrored that is
    // [fold + 0.75in, W - 0.75in], which is the same column seen from the other
    // side of the paper and is still clear of the fold.
    const double left  = (side == SheetSide::Front) ? inches(0.75)
                                                    : d.fold_x_pt + inches(0.75);
    const double right = (side == SheetSide::Front) ? d.fold_x_pt - inches(0.75)
                                                    : s.sheet_w_pt - inches(0.75);
    d.text_column_left_pt  = left;
    d.text_column_right_pt = right;

    const double lead = 10.5;
    double y = inches(0.75);   // set below, once the side's line count is known

    const std::string press = s.press_name.empty() ? "press not named" : s.press_name;
    // An unrecorded cartridge says so ON THE SHEET. A calibration is scoped to
    // the cartridge, so a reading that cannot name one cannot be filed against
    // anything -- and a blank where the name should be would read as an
    // oversight rather than as the fact it is.
    const std::string cart  = s.cartridge.empty()  ? "cartridge not recorded" : s.cartridge;
    const std::string when  = s.printed_on.empty() ? "date not recorded"      : s.printed_on;

    const std::string span = fmt_inches(s.ruler_half_span_pt());

    const std::vector<std::string> front_lines = {
        "Print into a WARM engine -- a cold machine records a state the",
        "book will not be printed in.",
        "",
        "CHECK THE TWO GAUGES WITH A RULE FIRST. If they do not",
        "measure what they say, the print was scaled and nothing",
        "else on this sheet is a reading.",
        "",
        "Fold in half across the WIDTH: the crease should land on the",
        "vertical line. Where it crosses the scale below the crosshair",
        "is dx.",
        "",
        "Fold in half across the HEIGHT for dy, against the scale to",
        "the right of the crosshair.",
        "",
        "Ticks are 1/16 in and the long tick is zero; the scale runs",
        span + " in each way. Both scales are at the centre because this",
        "press has no cocking adjustment -- skew is worth neither",
        "measuring nor separating from offset.",
        "",
        "Held so this reads upright, a positive dx moves the back",
        "artwork toward the RIGHT edge.",
    };

    const std::vector<std::string> back_lines = {
        "Check the two gauges with a rule first, as on the front.",
        "",
        "BACK. Mirrored, so every mark sits behind its twin on the",
        "front and the crosshair backs up exactly. Only the scales",
        "change sides: dy is LEFT of the crosshair here.",
        "",
        "IF THIS SIDE READS UPSIDE DOWN the press turns the sheet the",
        "other way round. That is a fact about the machine worth",
        "recording on its own, and it costs a whole gathering when it",
        "is wrong.",
        "",
        "Fold in half across the WIDTH and read dx on BOTH sides",
        "against the same crease. The difference is the back offset.",
        "The paper is opaque; the crease is what the two sides share.",
        "",
        "Nothing here is pre-compensated. This sheet measures the",
        "press -- it does not correct it, and a drawing that applied",
        "the stored offset would be measuring its own correction.",
    };

    const std::vector<std::string>& lines =
        (side == SheetSide::Front) ? front_lines : back_lines;

    // The block grows upward from a fixed bottom margin, so a side with fewer
    // lines does not float: both blocks sit on the same baseline and the two
    // titles land at different heights only if the two sides differ in length.
    y = inches(0.75) + (static_cast<int>(lines.size()) - 1) * lead;

    d.text.push_back({left, y + 30.0, 11.0,
                      std::string("QUIRE - REGISTRATION CHECK - ") +
                      (side == SheetSide::Front ? "FRONT" : "BACK")});
    d.text.push_back({left, y + 16.0, 7.5, press + "  |  " + cart + "  |  " + when});
    for (const auto& l : lines) {
        if (!l.empty()) d.text.push_back({left, y, 8.0, l, true});
        y -= lead;
    }

    // ── The gauge labels ────────────────────────────────────────────────────
    // Marked `in_column = false`: they sit out beside their gauges, and letting
    // one of them drive the renderer's shrink factor would shrink the whole
    // instruction block to fit a caption that was never in the column.
    //
    // Each says what it is FOR, not just how long it is. "8.000 in" alone would
    // be read as decoration; the sentence is what makes a wrong measurement
    // mean something.
    for (const auto& g : d.gauges) {
        const std::string len = fmt_inches(g.length_pt) + " in";
        const double lx = std::min(g.line.x0, g.line.x1);
        const double ly = std::min(g.line.y0, g.line.y1);
        // SHORT. These sit outside the fitted column, so nothing shrinks them
        // to fit and a long caption simply runs where it likes -- the first
        // version of this ran clean through the fold, which is the one layout
        // fault the column was reserved to prevent. What a wrong reading MEANS
        // belongs in the instruction block, where it is measured and fitted.
        if (g.axis == Axis::X)
            d.text.push_back({lx, ly + 7.0, 7.0, len + " across", false});
        else
            d.text.push_back({std::max(g.line.x0, g.line.x1) + 7.0, ly + 7.0, 7.0,
                              len + " down", false});
    }

    return d;
}

}  // namespace quire::core
