#pragma once
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/CollatingMarks -- the stair on the gathered spine (s010 chunk 3b).
//
// Scott's design (BENCH.md, 2026-11-03/04). A sewn book's fold is never ground
// off, so the mark lives on the OUTSIDE of each signature's fold: sheet 1
// front, the 16|1 side, straddling the fold. A rectangle 3/32" across with the
// signature number REVERSED OUT of it, digits stacked for 10 and up. Each
// signature's mark sits one step lower than the last, so the gathered spine
// shows one stair; a gap, a repeat or a break is a missing, doubled or
// misordered signature, seen at a glance.
//
// THE STAIR RUNS BETWEEN THE KETTLE STITCHES. Measured from the TRIM, not the
// sheet: page head - waste (1/8") = trim; + kettle stitch (1/2") + clearance
// (1/8") = where the first mark begins. Same at the tail. On Scott's 8.5" page
// that leaves 7.0".
//
// TOO MANY SIGNATURES -> THE STAIR STARTS OVER. A mark shorter than
// `min_step` cannot hold two stacked digits, so the signatures are split into
// as few cycles as keep every step at least that long, spread evenly so every
// cycle runs the full height (40 signatures in 7" at 1/4" min -> 2 x 20).
//
// THE ONE EXCEPTION TO "THE EXPORT CARRIES NOTHING BUT PAGES" (ARCHITECTURE).
// It is ink the binder asked for, it hides in the throat, and the preview
// draws it too, because it is on the paper.
//
// Gray, not black, by default (Scott: "they can also be gray to mask them
// better"); the printer's own halftone is fine at that size.
//
// The digits are STROKES, not a font: the exporter writes them as PDF paths
// and the view draws them with Cairo from the same polylines, so nothing
// needs a font resource and the screen and the paper cannot disagree.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

struct MarkSettings {
    bool   enabled      = true;
    double waste_pt     = 9.0;     // 1/8" all round (Scott). s011: HANDED IN from
                                   // Project::waste_pt (the trim); not stored here.
    double kettle_pt    = 36.0;    // kettle stitch, from the trim: 1/2"
    double clearance_pt = 9.0;     // past the kettle stitch: 1/8"
    double width_pt     = 6.75;    // across the fold: 3/32"
    double min_step_pt  = 18.0;    // shortest mark before the stair restarts: 1/4"
    double gray         = 0.60;    // ink coverage, 0..1 (1 = black)
};

struct MarkLayout {
    double usable_pt = 0.0;   // between the kettle-stitch clearances
    double step_pt   = 0.0;   // mark length = step
    int    per_cycle = 0;
    int    cycles    = 0;
    bool   fits      = false; // false: not even one min step fits
};
MarkLayout mark_layout(int signature_count, double page_height_pt, const MarkSettings&);

using Polyline = std::vector<std::pair<double, double>>;

// One mark, in PAPER space (points, y up), ready to fill and stroke.
struct CollatingMark {
    int    signature_index = 0;
    int    number          = 0;     // 1-based, what is reversed out
    double x_pt = 0.0, y_pt = 0.0;  // lower-left of the rectangle
    double w_pt = 0.0, h_pt = 0.0;
    double gray = 0.6;
    std::vector<Polyline> strokes;  // the digits, to stroke in paper white
    double stroke_pt = 0.0;
};

// The mark for signature `index` of `count`, centred on `fold_x_pt` (the
// IMAGE's fold, which moves with centring), hanging from the page head at
// `page_top_pt`. `ok` false when the layout does not fit.
CollatingMark build_mark(int index, int count, double fold_x_pt, double page_top_pt,
                         double page_height_pt, const MarkSettings&, bool& ok);

// Seven-segment strokes for digit `d` in a w x h box whose TOP-left is
// (x, y_top), paper space. Exposed for the selftest.
std::vector<Polyline> digit_strokes(int d, double x, double y_top, double w, double h);

}  // namespace quire::core
