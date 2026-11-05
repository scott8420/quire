#pragma once
#include "core/CollatingMarks.hpp"
#include <string>
#include <vector>

#include "core/Creep.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"
#include "core/Signature.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Imposition -- where every page lands on every sheet. The milestone.
//
// THE GATE (ARCHITECTURE, s004): *preview and export share the math.* This file
// has two consumers -- the on-screen imposed-sheet view now, the PDF exporter at
// s006 -- and if either one computes its own placement the milestone has failed
// even if the screen looks right, because the two will drift and the screen will
// stop being evidence about the paper. So the placement is HERE, it is pure
// arithmetic, and it knows about neither qpdf nor gtkmm. The build graph says so
// too: `quire_core` has neither on its link line.
//
// WHAT A PLACEMENT IS. Six numbers -- a PDF transform matrix. That shape is not
// incidental. qpdf's `getFormXObjectForPage()` wraps a source page as a form
// XObject and places it with exactly such a matrix, and `Cairo::Matrix` takes
// the same six in the same order. One model, two renderers, no translation
// layer between them. The matrix is the seam.
//
// ── THREE FRAMES, NAMED, BECAUSE TWO OF THEM LOOK IDENTICAL ─────────────────
//
//   SOURCE space  -- one PDF page's own box, origin at its lower-left.
//
//   PAPER space   -- the flat imposed sheet as it lies on the bench, origin at
//                    its lower-left, y up. Landscape: two source pages side by
//                    side with the fold down the middle. THIS IS CANONICAL.
//                    It is what the binder folds, what the preview draws, and
//                    what every number in a Placement is expressed in.
//
//   PRESS space   -- paper space plus a pre-compensation for what the machine
//                    does to the back side when it duplexes. See `press_matrix`
//                    below. The exporter composes it; the preview ignores it.
//
// The reason PRESS space costs nothing to reason about is that it ANNIHILATES:
// the half-turn we apply is there precisely to cancel the half-turn the press
// applies, so the ink lands in paper space regardless. That is why the back
// offset and the creep shift are authored in paper space and are NOT re-signed
// for export -- a worry Press.hpp flags ("the kind of thing that silently
// reverses a sign three milestones later") and which this framing retires.
//
// ── NOTHING IS EVER SCALED ───────────────────────────────────────────────────
//
// Every matrix here is a pure translation. A page is an inviolable rectangle
// (PdfDoc.hpp): Scott's manuscript carries 1,520 hand-fitted paragraphs and
// scaling one to make it fit destroys work that cannot be cheaply redone. So
// when the source page does not fit its half of the sheet this file REPORTS
// (`SheetFit::Oversize`) and still lays out what it was asked to lay out. It
// never quietly shrinks to make the report go away. That is the one behaviour
// that separates Quire from `pdfbook2`, which scales to its margin flags.
//
// ── FOLDING, WHICH IS THE ONLY PART SCOTT CAN CHECK BY HAND ──────────────────
//
// `fold_pages()` is exposed on its own, and deliberately, because it is the one
// piece of this file that is falsifiable at the bench in thirty seconds: fold
// four sheets, number the pages, compare. For a 16pp gathering it must say
//
//     sheet 0 (outermost)   front 16 | 1     back  2 | 15
//     sheet 1               front 14 | 3     back  4 | 13
//     sheet 2               front 12 | 5     back  6 | 11
//     sheet 3 (innermost)   front 10 | 7     back  8 | 9
//
// LEFT and RIGHT are as you look at that side of the sheet, having turned it
// over about the FOLD -- the way a reader turns a leaf, not the way a printer
// turns a sheet. The printer's turn is a separate fact and lives on the Press.
//
// ── CREEP MOVES PAGES TOWARD THE FOLD ────────────────────────────────────────
//
// The inner sheets stick out at the fore-edge and lose that much to the trim,
// so their content is moved back toward the spine to arrive with its margin
// intact (core/Creep.hpp for the formula and the correction to ARCHITECTURE's
// version of it). On the flat sheet that means both pages of a sheet slide
// INWARD, toward the fold, by that sheet's shift.
//
// On Scott's stock this is not free: 8.5x11 folded to 5.5x8.5 fills the sheet
// exactly, so there is no slack for the pages to slide into and the page boxes
// cross the fold line. That is not a bug and it is not clamped -- it is the
// true consequence of compensating creep on an exactly-filling sheet, and
// `ImposedBook::min_gutter_pt` reports it as a signed number so it reads as a
// fact rather than as a surprise. Evidence, never suppressed; the same
// discipline as CreepReport reporting a shift it declines to act on.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// ── The six numbers ──────────────────────────────────────────────────────────
// PDF's [a b c d e f], which is also Cairo's (xx, yx, xy, yy, x0, y0), in that
// order: x' = a*x + c*y + e, y' = b*x + d*y + f. Repeated here rather than
// pulled from a library because the core links neither of the libraries that
// define it, and six doubles are not worth a dependency.
struct Matrix2D {
    double a = 1.0, b = 0.0, c = 0.0, d = 1.0, e = 0.0, f = 0.0;

    static Matrix2D translation(double dx, double dy);
    // Rotation by 180 degrees about (cx, cy). The only rotation Quire needs at
    // v1: it is what cancels a press that turns the sheet the other way.
    static Matrix2D half_turn(double cx, double cy);
    // Uniform scale by `s` about (cx, cy). s009: the press's measured scale,
    // applied about the sheet's centre. Commutes with half_turn about the same
    // point -- both are multiples of the identity there -- so the order the two
    // are composed in cannot matter, and a test pins that it does not.
    static Matrix2D scale_about(double s, double cx, double cy);

    bool is_identity() const;

    // `this` first, then `outer`. Reads in the order the transforms happen,
    // which is the order the call sites want to write them in.
    Matrix2D then(const Matrix2D& outer) const;

    void apply(double x, double y, double& out_x, double& out_y) const;
};

enum class SheetSide { Front, Back };
const char* sheet_side_name(SheetSide);

// ── Where one source page lands ──────────────────────────────────────────────
struct Placement {
    // 1-based, in the PADDED book -- the same numbering as Signature::start_page
    // and the same numbering Scott reads off his manuscript. Always a real
    // position even when it is padding, so a caller can label the slot.
    int  page    = 0;
    // Past SignaturePlan::content_pages: a page Quire invented, not a page Scott
    // left empty. There is nothing to draw and nothing to copy, but the slot is
    // still occupied and still numbered (Signature.hpp on the two kinds of blank).
    bool padding = false;

    // Lower-left of the placed page box, PAPER space, points.
    double x_pt = 0.0, y_pt = 0.0;
    double width_pt = 0.0, height_pt = 0.0;

    // Evidence, not input: how far this page was moved toward the fold, and
    // which way it moved. Reported so a preview can say WHY the page is not
    // centred in its half, rather than leaving the offset a mystery.
    double creep_shift_pt = 0.0;

    // Distance from this page's spine edge to the fold. Negative means the box
    // crossed it -- see the header note; on an exactly-filling sheet with creep
    // on, it will.
    double gutter_pt = 0.0;

    // Maps the source page's box onto the sheet. A pure translation, always.
    Matrix2D matrix() const;
};

// ── One side of one sheet ────────────────────────────────────────────────────
struct ImposedSheet {
    int signature_index     = 0;   // 0-based, into SignaturePlan::signatures
    int signature_pages     = 0;
    int sheet_index         = 0;   // k within the gathering, 0 = OUTERMOST
    int sheets_in_signature = 0;
    SheetSide side          = SheetSide::Front;

    // The imposed sheet, landscape: long edge across, fold down the middle.
    double width_pt = 0.0, height_pt = 0.0;
    double fold_x_pt = 0.0;

    Placement left, right;

    // What the EXPORTER composes on top of each placement, and what the preview
    // ignores. Identity, or a half turn when the press lands its back side the
    // other way up (Press::DuplexBack). It cancels the machine, so the ink still
    // arrives in paper space -- which is exactly why the preview may ignore it.
    //
    // IT IS NEVER SET ON A FRONT SIDE. The machine images the front, THEN turns
    // the sheet, THEN images the back; a pre-compensation on the front would
    // have nothing to cancel and would print the front upside down. So this is
    // identity on every front and, on a Turned press, a half turn on every back
    // -- the same asymmetry `back_offset` has, describing the same event.
    //
    // s009: it ALSO carries the press's measured scale (Press::scale), on BOTH
    // sides -- unlike the turn, an undersize press shrinks the front exactly as
    // much as the back. So press_matrix is no longer identity-on-every-front
    // once a scale is recorded; `pre_rotated` stays the turn's own flag and
    // `press_scale` says what the scale term is.
    Matrix2D press_matrix;
    bool     pre_rotated = false;   // the TURN is in press_matrix
    double   press_scale = 1.0;     // true/measured; 1.0 when never measured

    // s010 3b: the collating mark, paper space -- only on sheet 1 front of a
    // signature, and only when marks are on and fit. Under press_matrix in the
    // export like the pages; drawn by the preview because it is ink.
    bool          has_mark = false;
    CollatingMark mark;

    // "Signature 3 of 13 -- sheet 2 of 4, front"
    std::string label(int signature_count) const;
};

// Whether the source page fits its half of the sheet. Three states because the
// middle one is Scott's own: 8.5x11 folded to 5.5x8.5 fills the half EXACTLY,
// and "exact" behaves differently from "roomy" -- it is the case where creep has
// nowhere to go but across the fold. A boolean fits/doesn't would fold his
// normal case into the good answer and lose that.
enum class SheetFit { Exact, Slack, Oversize };
const char* sheet_fit_name(SheetFit);

struct ImposeOptions {
    // The source page box, points. Required: this file never opens a PDF, so
    // the caller measures and passes it (the app asks PdfDoc, the selftest says
    // so directly). Nothing here scales it -- see the header.
    double source_width_pt  = 0.0;
    double source_height_pt = 0.0;

    // Creep is applied when the stock has a caliper AND the computed push-out
    // clears the threshold -- `compensate` from CreepReport, verbatim, so the
    // verdict is made in one place. Off here means "lay out flat", not
    // "pretend the paper has no thickness".
    bool   apply_creep        = true;
    double creep_threshold_pt = kCreepThresholdPt;

    // s010 3b: collating marks on each signature's outer fold (core/CollatingMarks).
    MarkSettings marks;
};

struct ImposedBook {
    // Print order: signature 0 sheet 0 front, sheet 0 back, sheet 1 front, ...
    // Front and back are separate entries rather than one two-sided record,
    // because a duplex job is a stream of sides and the exporter writes them in
    // this order.
    std::vector<ImposedSheet> sheets;

    double sheet_width_pt = 0.0, sheet_height_pt = 0.0;
    double cell_width_pt  = 0.0, cell_height_pt  = 0.0;   // half the sheet
    SheetFit fit = SheetFit::Slack;

    // Slack per cell before creep, points. Negative when Oversize.
    double slack_x_pt = 0.0, slack_y_pt = 0.0;

    // Smallest gutter across every placement -- the closest any page box comes
    // to the fold, signed. Negative means at least one crossed it.
    double min_gutter_pt = 0.0;

    // The largest creep shift applied anywhere, and whether any was.
    double max_creep_pt = 0.0;
    bool   creep_applied = false;

    bool empty() const { return sheets.empty(); }
    int  side_count()  const { return static_cast<int>(sheets.size()); }
    int  sheet_count() const { return side_count() / 2; }

    // Every side carrying at least one page of `signature_index`.
    std::vector<const ImposedSheet*> sides_of_signature(int signature_index) const;

    // Where a given book page lands: index into `sheets`, and which slot.
    // Returns false for a page outside the plan. This is the question the
    // preview asks when Scott clicks a thumbnail and wants the sheet it is on.
    bool locate(int page, int& side_index, bool& is_left) const;
};

// ── The folding arithmetic, on its own so it can be checked by hand ──────────
// Local page numbers, 1..signature_pages, for one side of one sheet. Returns
// false for an out-of-range sheet or a signature that is not a multiple of 4.
bool fold_pages(int signature_pages, int sheet_index, SheetSide,
                int& left_local, int& right_local);

// ── The engine ───────────────────────────────────────────────────────────────
// The plan says which pages gather together; the paper says how big the sheet
// is and how thick; the press says what it does to a back side. Out comes every
// placement in the book.
ImposedBook impose(const SignaturePlan&, const Paper&, const Press&,
                   const ImposeOptions&);

// ── s011: the trim ───────────────────────────────────────────────────────────
// Where the finished page falls on a sheet: each leaf (sheet edge to fold) inset
// by the waste on all four sides -- blade at head, tail and fore-edge, thread at
// the spine. PAPER SPACE, because the blade cuts paper, not the printed image;
// a centring offset moves the ink against this box and the view should show it.
// SCREEN ONLY. The exporter never draws it: a printed trim line spends the slop
// the binder keeps adjustable (CANON), and nothing prints in the waste at all,
// trimmed or deckle (BENCH, 2026-11-04). `ok` false when the waste eats the leaf.
struct TrimRect { double x_pt = 0, y_pt = 0, w_pt = 0, h_pt = 0; };
void trim_rects(const ImposedSheet&, double waste_pt,
                TrimRect& left, TrimRect& right, bool& ok);

}  // namespace quire::core
