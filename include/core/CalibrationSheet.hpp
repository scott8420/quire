#pragma once
#include <string>
#include <vector>

#include "core/Imposition.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/CalibrationSheet -- the printed instrument, as GEOMETRY.
//
// Designed in full at s006 and built at s007. It is the sheet Scott prints
// before a run, or after a cartridge change, and LOOKS AT: the number it yields
// goes into Press::back_offset by his hand, which is the whole of ARCHITECTURE's
// "report, don't correct" applied to an instrument. Nothing here measures
// anything. It draws a thing that can be measured.
//
// ── WHY THIS IS IN THE CORE AND NOT IN THE RENDERER ──────────────────────────
//
// The route is Cairo to a PDF file, so the obvious shortcut is to open a
// PdfSurface somewhere in the app and draw. That is the s004 mistake wearing
// different clothes. This file emits SEGMENTS AND TEXT ANCHORS in paper space
// and knows nothing that draws; the PDF writer and the on-screen preview both
// consume it. One model, two renderers -- the same gate as core/Imposition, and
// the same enforcement: `quire_core` has no cairomm on its link line, so a
// `#include <cairomm/...>` under core/ fails to compile.
//
// ── PAPER SPACE, y UP ────────────────────────────────────────────────────────
//
// Same frame as core/Imposition: origin at the sheet's lower-left, y increasing
// upward, units PDF points. `Head` is therefore the HIGH-y edge and `Tail` the
// low-y one. A renderer that counts y downward composes one flip, exactly as
// ImposedView already does, and composes it in ONE place.
//
// ── WHAT THE SHEET ACTUALLY IS ───────────────────────────────────────────────
//
// 11 x 8.5 landscape. Two hairlines through true sheet centre -- one down the
// width, one across the height -- a crosshair at the centre, and two short
// rulers set an inch off it: the dx scale below the crosshair, the dy scale to
// its right.
//
// THE SCALES ARE OFFSET FROM THE CROSSHAIR RATHER THAN ON ITS ARMS, and that is
// not a taste call. Two perpendicular rulers sharing one origin tangle: near
// zero the dx ticks and the dy ticks cross each other, and they do it exactly
// where the reading is taken. Putting the ticks on opposite sides does not fix
// it -- any two perpendicular ladders about one point share a quadrant. The
// only fix is distance, and distance is free, because each scale has an axis it
// does not measure and is free to slide along. Sliding the dx scale in y does
// not move its zero; sliding the dy scale in x does not move its zero.
//
// What marks each zero is then the HAIRLINE THAT CROSSES IT: the full-height
// fold passes through the dx scale, the full-width centre line passes through
// the dy scale, and the crease will land on that same hairline. So the zero
// tick and the reference it is read against are the same mark, which is what
// the crosshair-on-the-fold did before and is the property worth keeping.
//
// ── WHY THE SCALES ARE AT THE CENTRE AND NOT AT THE FOUR EDGES ──────────────
//
// The s006 design put a comb on each of the four edges, and the argument for it
// was rotation: a pure offset shifts every comb the same way, while a skew
// shifts head and tail oppositely, so four combs separate two faults that one
// centre ruler cannot. That argument is sound and it does not matter, which
// Scott pointed out at s007: A LASER PRESS HAS NO COCKING OR SKEW ADJUSTMENT.
// A reading that separates skew from offset names a fault with no fix, so the
// separation buys nothing -- and the head and tail combs were spending the
// whole width of the sheet to measure the same number twice.
//
// So four combs become two scales, both at the centre, both read against a
// crease. That also retires the edge problem the old layout carried: a laser
// engine will not image the outermost ~1/6 inch, so combs authored to the trim
// edge printed clipped. Nothing is near an edge now.
//
// THE READING NEEDS NO RULE. Fold across the WIDTH and the crease should land
// on the vertical hairline; where it crosses the dx scale is the number. Fold
// across the HEIGHT for dy. Both readings come off a crease, which is what
// Scott already makes.
//
// ── BOTH SIDES, AND THE BACK IS MIRRORED ─────────────────────────────────────
//
// Scott, s007. The back page is the front's geometry with x -> W - x, so every
// mark lands at the same PHYSICAL point on the sheet as its twin on the front.
// Mirroring is what makes that true: a mark an inch right of centre on the
// front is an inch LEFT of centre when you look at the back of the same sheet.
//
// Note what the mirror does not move. The crosshair, the fold line and the
// centre line all pass through the sheet's centre, and the centre is its own
// mirror -- so the primary target backs up by construction and only the offset
// scales change sides. That is the property worth having: if the two sides
// disagree, the disagreement is the back offset and nothing else.
//
// AND THE READING STILL NEEDS NO LIGHT TABLE. 24/60 ivory is opaque, so the two
// sides never share a field of view. They do share a CREASE: fold once across
// the width, read dx on the front against that crease, turn the sheet over and
// read dx on the back against the same crease. The difference is the back
// offset. One fold, two readings, no rule.
//
// THE BACK ALSO ANSWERS `DuplexBack`. Two ways exist to turn a sheet over and
// they differ by a half turn; if the press turns it the way the imposition did
// not assume, every back side prints upside down. On this sheet that is visible
// without measuring anything: the back's text reads upside down or it does not.
//
// NOTHING ON EITHER SIDE IS PRE-COMPENSATED. The back is NOT shifted by the
// press's stored `back_offset` and NOT pre-rotated by its `back_turn`, because
// this sheet is the instrument those two fields are read FROM. A drawing that
// applied them would be measuring its own correction, and would report centred
// on a press that was merely being compensated for. A selftest pins it: the
// geometry is identical for a press carrying a large stored offset. This isolates where the engine puts the image on the sheet
// from how the back backs up -- different faults, and Scott's workflow is
// front-first: zero the front to dead centre and the back generally follows.
//
// Each side is a separate `CalibrationDrawing`; a non-duplex press gets only
// the front, because a back page for a machine that cannot print one is a sheet
// Scott has to hand-feed to learn nothing.
//
// SCALE. Millimetre ticks (s009, Scott: "use mm"), longer every 5 mm, longest
// at zero -- the rule he measures with reads mm, and the 1/16 in ticks this
// replaced were 1.6 mm apart, too coarse for the 1.5 mm his press actually
// lands off centre. Total ruler length ten millimetres, because Press::kDriftCeilingPt says the
// phenomenon never exceeds 9pt and a 1.5 inch rule would be three times longer
// than the thing it measures. A selftest pins the half-span against that
// ceiling: an instrument that cannot display the largest reading the model
// admits is not an instrument.
//
// LINE WEIGHT is fine, 0.35-0.5pt. The 1.5pt figure from the first design was
// for reading THROUGH the paper on a light table, and that method is out.
//
// ── NO HANDED MARK; THE TEXT IS THE HANDED MARK ──────────────────────────────
//
// `Head`-with-an-arrow and `Front`/`Back` glyphs were designed for the light
// table and are dropped. But Press::back_offset is signed in the sheet's
// pre-rotation space, and "positive dx moves the back artwork right" is
// meaningless until which way is up is fixed -- so the sheet has to say which
// way is up. It says it by being readable: the instruction block is printed in
// one orientation, and one of its lines states the sign convention relative to
// "held so this reads upright". The text does the job the arrow was going to do,
// and does it without a glyph anyone has to interpret.
//
// ── THE SCALE GAUGES, AND THE FAILURE THEY CATCH ────────────────────────────
//
// Every reading on this sheet is a length, so every reading is void if the
// print came out at anything but 100%. A driver set to "shrink to printable
// area" -- which is a common default, and which exists precisely because a
// laser engine cannot image to the edge -- takes about 96%, and NOTHING ELSE ON
// THE SHEET REVEALS IT. The marks stay sharp, the ticks stay evenly spaced, the
// crosshair stays a crosshair, and the sheet reports a registration fault that
// is really a print-dialog setting. That is the worst thing an instrument can
// do: not fail, but lie plausibly.
//
// So the sheet carries two gauges of stated length, one per axis, each with a
// mark at either end and its length printed beside it. Scott lays a rule across
// them. If they measure what they claim, the print is at size and everything
// else on the sheet means what it says. If they do not, nothing else does.
//
// Two rather than one because "fit to page" scales both axes but a rotation or
// a media mismatch need not, and a sheet that is right across and wrong down is
// a state worth being able to name.
//
// ── THE CORE RESERVES THE COLUMN; THE RENDERER FITS THE TEXT ─────────────────
//
// A GTK-free core has no font and cannot measure a string, so it must not
// pretend to wrap one. It reserves a column (`text_column_*`) clear of the fold
// and authors pre-broken lines; the renderer measures and shrinks to fit inside
// it. A selftest pins the column clear of the fold, because text creased down
// the middle is the one layout fault that only shows up after printing.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// The division a tick marks. Named for the DIVISION, not for the length, so a
// change of tick lengths cannot silently change what a tick means.
enum class TickRank { Mm, Five, Zero };   // s009: was Sixteenth / Quarter / Inch
const char* tick_rank_name(TickRank);

// Which axis a comb's ticks measure DISPLACEMENT along.
//
// This enum exists because I got it backwards once (s006 handoff, "I had the
// ruler axes backwards"): I told Scott the dx scales ran down the fore-edges.
// Ticks ADVANCE along the axis being measured and each tick line is DRAWN
// perpendicular to that -- two directions that are easy to confuse in prose and
// impossible to confuse once the axis is a field with a test on it. The edges
// are gone; the confusion the enum guards against is not.
enum class Axis { X, Y };
const char* axis_name(Axis);

// `SheetSide` (Front/Back) comes from core/Imposition, which already means by
// it exactly what this file means: which face of one physical sheet. Declaring
// a second one here would have compiled in isolation and given the project two
// spellings of one fact -- the shortcut-registry lesson, in an enum.

// A drawn line, in paper space. Carries its own weight because the sheet has a
// deliberate three-level hierarchy (hairline fold, fine ticks, marked centre)
// and a renderer that had to infer weight from context would get it wrong.
struct Segment {
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    double weight_pt = 0.0;

    double length_pt() const;
};

// One line of text with its anchor at the LEFT end of its baseline. Single
// lines only, pre-broken by the author -- see the header note on why the core
// does not wrap.
struct TextLine {
    double      x = 0.0, y = 0.0;
    double      size_pt = 8.0;
    std::string text;
    // Whether this line belongs to the reserved column the renderer fits text
    // into. The gauge labels do not: they sit out beside their gauges, and
    // letting one of them drive the shrink factor would shrink the whole
    // instruction block to fit a caption that was never in the column.
    bool        in_column = true;
};

struct Tick {
    TickRank rank      = TickRank::Mm;
    int      index     = 0;      // sixteenths from zero, signed
    double   offset_pt = 0.0;    // index * pitch; the reading this tick names
    Segment  line;
};

// One short ruler set near the crosshair. Zero sits on the sheet's centre along
// the axis it measures, and off to one side along the axis it does not -- see
// the header on why the two scales are not stacked on one origin. There is no
// datum to rule from and no nominal to print: the reading is which tick the
// crease crosses, and the crease is the paper's own centre.
struct Comb {
    Axis              axis = Axis::X;   // what its ticks MEASURE
    double            origin_x_pt = 0.0, origin_y_pt = 0.0;   // the zero tick
    Segment           spine;            // the ruler's own line, marked weight
    std::vector<Tick> ticks;

    const Tick* zero() const;   // nullptr on an empty comb
};

// A printed length of stated size: the span, a mark at each end, and a label.
// The one thing on the sheet that is not measuring the press -- it is measuring
// whether the print is at size, which every other reading depends on.
struct Gauge {
    Axis    axis = Axis::X;
    double  length_pt = 0.0;
    Segment line;          // end mark to end mark, measured between them
    Segment cap0, cap1;    // the end marks, drawn across the span

    // Kept as a method so a gauge cannot claim a length its line does not have.
    bool honest() const;
};

// Everything the sheet is made of. Every parameter is here rather than baked
// into the builder so the selftest can move one and watch the geometry follow.
// ── s009: the scale diagonal ─────────────────────────────────────────────────
//
// Scott's method, from ten thousand print jobs: measure a printer's scale along
// the LONGEST DIAGONAL the sheet allows, as a whole number of millimetres. One
// reading tests both directions, and the longer the line the less a millimetre
// of reading error matters. Its true length is the longest whole 10 mm that
// fits inside a 10 mm margin (`diagonal_true_mm`), capped at what one
// placement of Scott's 12 in rule reads -- 300 mm on Letter -- so the ratio
// true : measured is a division he can check by hand.
//
// It runs upper-left to lower-right on the FRONT ONLY. The other diagonal would
// cross the front's instruction block, and the back's block sits in the
// mirrored quadrant, so the back gets none: the scale is a property of the
// press, and one reading of it is the whole of what is needed.
//
// THE LINE IS BROKEN where it would cross another mark -- round the centre
// target, and at each gauge -- because two lines that touch are a crossing a
// rule cannot be read through. What is MEASURED is the distance between the two
// end ticks, which are always whole; the line between them is only a guide for
// laying the rule.
struct Diagonal {
    int     true_mm = 0;                   // 0 => not drawn (the back)
    double  x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;   // the end points
    Segment cap0, cap1;                    // the end ticks, across the line
    std::vector<Segment> pieces;           // the guide, with its gaps

    bool   present()   const { return true_mm > 0; }
    double length_pt() const;              // end point to end point
};

struct CalibrationSpec {
    // The sheet as it will be PRINTED: landscape, long edge horizontal.
    double sheet_w_pt = 0.0;
    double sheet_h_pt = 0.0;

    double tick_pitch_pt   = mm(1.0);
    int    ticks_each_side = 5;     // 5 mm each way, 10 mm in total

    double len_mm_pt   = 5.0;
    double len_five_pt = 9.0;
    double len_zero_pt = 14.0;

    double hair_pt = 0.35;   // the fold line
    double fine_pt = 0.40;   // the ticks
    double mark_pt = 0.50;   // the crosshair

    // The arms ARE the scales, so their length is the ruler's half span rather
    // than a separate number that could drift away from it. Kept as a method
    // and not a field for exactly that reason.
    double crosshair_arm_pt() const { return ruler_half_span_pt(); }

    // How far each scale sits from the crosshair, along the axis it does NOT
    // measure. Far enough that the longest tick of one cannot reach the other
    // (a selftest holds that), close enough that both are one glance from the
    // target they qualify.
    double scale_offset_pt = inches(1.0);

    // The gauges' stated lengths. Long, because sensitivity is proportional:
    // a 4% shrink is 8 mm over 200 mm and an easy call with a rule, but 0.4 mm
    // over ten millimetres and no call at all. s009: whole millimetres, like
    // every other number on the sheet.
    double gauge_x_pt = mm(200.0);
    double gauge_y_pt = mm(120.0);
    double gauge_cap_pt = 9.0;

    // Stamped on the sheet so a print found on the bench a fortnight later
    // still says what it was a reading of. The cartridge is here and not
    // merely nice-to-have: a calibration is scoped to the cartridge, so a
    // sheet that does not name one records a reading that cannot be filed.
    std::string press_name;
    std::string cartridge;
    std::string printed_on;    // ISO-8601; caller supplies, the core has no clock

    // s009: a CHECK sheet, not a calibration. Non-empty means the writer will
    // print this sheet with the press's recorded scale applied, and this is
    // that ratio in words ("300 : 295.5"). The sheet SAYS so in its title and
    // beside the diagonal, because a check sheet measured as a calibration
    // would compound the correction -- the reading would come back ~100% and
    // "fix" a press that is already fixed.
    std::string check_ratio;
    bool is_check() const { return !check_ratio.empty(); }

    double ruler_half_span_pt() const { return tick_pitch_pt * ticks_each_side; }
    bool   valid() const;      // a sheet with no size draws nothing
};

// The spec for a given stock on a given press. Landscape by construction: the
// long edge goes across, which puts the fold parallel to the short edge -- the
// same fold `half_fold_axis()` describes, so the instrument folds the way the
// book does.
CalibrationSpec calibration_spec_for(const Paper&, const Press&,
                                     const std::string& printed_on);

struct CalibrationDrawing {
    SheetSide side = SheetSide::Front;
    double sheet_w_pt = 0.0, sheet_h_pt = 0.0;

    // The fold, and the sheet's true centre. These are one number by design:
    // the crosshair sits at true sheet centre BECAUSE that is where the crease
    // falls, and a crosshair anywhere else measures something the binder does
    // not care about.
    double  fold_x_pt   = 0.0;
    double  centre_y_pt = 0.0;
    Segment fold;          // full height, hairline -- the fold you actually make
    // Added at s007 alongside the move inward: the dy scale needs a zero that
    // runs the length of the second crease the same way the fold line runs the
    // length of the first. Symmetric, and one more hairline.
    Segment centre_line;   // full width, hairline
    Segment crosshair_h, crosshair_v;   // marked weight; a plain target, no ticks

    std::vector<Comb>     combs;    // exactly two: the X scale, then the Y
    std::vector<Gauge>    gauges;   // exactly two: across, then down
    std::vector<TextLine> text;
    Diagonal              diagonal;   // s009; present on the front only

    // The reserved column the text is authored into, clear of the fold.
    double text_column_left_pt = 0.0, text_column_right_pt = 0.0;

    bool empty() const { return combs.empty(); }

    // Flattened for a renderer that just wants to stroke lines. Order is the
    // two hairlines, the crosshair arms, each comb's ticks, then the gauges.
    std::vector<Segment> all_segments() const;

    const Comb* comb(Axis) const;   // nullptr if absent
};

CalibrationDrawing build_calibration_sheet(const CalibrationSpec&,
                                           SheetSide = SheetSide::Front);

}  // namespace quire::core
