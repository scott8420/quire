#include "core/Imposition.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace quire::core {
namespace {
// Sheet and page dimensions are authored in inches and compared against each
// other, so an exact == on "does the page fill its half" would be a coin toss.
// Same epsilon and same reasoning as Press::accepts.
constexpr double kEpsPt = 0.001;
}  // namespace

// ── Matrix2D ─────────────────────────────────────────────────────────────────

Matrix2D Matrix2D::translation(double dx, double dy) {
    return Matrix2D{1.0, 0.0, 0.0, 1.0, dx, dy};
}

Matrix2D Matrix2D::half_turn(double cx, double cy) {
    // x' = 2cx - x, y' = 2cy - y.
    return Matrix2D{-1.0, 0.0, 0.0, -1.0, 2.0 * cx, 2.0 * cy};
}

Matrix2D Matrix2D::scale_about(double s, double cx, double cy) {
    // x' = s x + (1 - s) cx: the centre maps to itself.
    return Matrix2D{s, 0.0, 0.0, s, (1.0 - s) * cx, (1.0 - s) * cy};
}

bool Matrix2D::is_identity() const {
    return a == 1.0 && b == 0.0 && c == 0.0 && d == 1.0 && e == 0.0 && f == 0.0;
}

Matrix2D Matrix2D::then(const Matrix2D& n) const {
    const Matrix2D& m = *this;
    return Matrix2D{
        m.a * n.a + m.b * n.c,
        m.a * n.b + m.b * n.d,
        m.c * n.a + m.d * n.c,
        m.c * n.b + m.d * n.d,
        m.e * n.a + m.f * n.c + n.e,
        m.e * n.b + m.f * n.d + n.f,
    };
}

void Matrix2D::apply(double x, double y, double& out_x, double& out_y) const {
    out_x = a * x + c * y + e;
    out_y = b * x + d * y + f;
}

const char* sheet_side_name(SheetSide s) {
    return s == SheetSide::Front ? "front" : "back";
}

const char* sheet_fit_name(SheetFit f) {
    switch (f) {
        case SheetFit::Exact:    return "fills the sheet exactly";
        case SheetFit::Slack:    return "fits with room";
        case SheetFit::Oversize: break;
    }
    return "too big for the sheet";
}

Matrix2D Placement::matrix() const { return Matrix2D::translation(x_pt, y_pt); }

// ── The folding arithmetic ───────────────────────────────────────────────────
//
// Nested folios. Sheet k from the outside carries, of the gathering's N pages,
// the k-th pair in from each end:
//
//     front:  left = N - 2k        right = 1 + 2k
//     back:   left = 2 + 2k        right = N - 1 - 2k
//
// Read the front row as "the last page not yet used, and the first page not yet
// used" -- which is what folding actually does, working inward from both ends of
// the gathering at once. The back row is the versos of those same two leaves,
// swapped left-for-right because turning a leaf over swaps its sides.
//
bool fold_pages(int signature_pages, int sheet_index, SheetSide side,
                int& left_local, int& right_local) {
    if (signature_pages <= 0 || signature_pages % kPagesPerSheet != 0) return false;
    const int sheets = signature_pages / kPagesPerSheet;
    if (sheet_index < 0 || sheet_index >= sheets) return false;

    const int k = sheet_index;
    const int n = signature_pages;
    if (side == SheetSide::Front) {
        left_local  = n - 2 * k;
        right_local = 1 + 2 * k;
    } else {
        left_local  = 2 + 2 * k;
        right_local = n - 1 - 2 * k;
    }
    return true;
}

std::string ImposedSheet::label(int signature_count) const {
    std::string s = "Signature " + std::to_string(signature_index + 1);
    if (signature_count > 0) s += " of " + std::to_string(signature_count);
    s += "  \u2014  sheet " + std::to_string(sheet_index + 1) + " of " +
         std::to_string(sheets_in_signature) + ", " + sheet_side_name(side);
    return s;
}

std::vector<const ImposedSheet*> ImposedBook::sides_of_signature(int index) const {
    std::vector<const ImposedSheet*> out;
    for (const auto& s : sheets)
        if (s.signature_index == index) out.push_back(&s);
    return out;
}

bool ImposedBook::locate(int page, int& side_index, bool& is_left) const {
    for (std::size_t i = 0; i < sheets.size(); ++i) {
        if (sheets[i].left.page == page) {
            side_index = static_cast<int>(i);
            is_left    = true;
            return true;
        }
        if (sheets[i].right.page == page) {
            side_index = static_cast<int>(i);
            is_left    = false;
            return true;
        }
    }
    return false;
}

// ── The engine ───────────────────────────────────────────────────────────────

ImposedBook impose(const SignaturePlan& plan, const Paper& paper,
                   const Press& press, const ImposeOptions& opts) {
    ImposedBook book;

    const double sw = opts.source_width_pt;
    const double sh = opts.source_height_pt;
    if (plan.empty() || sw <= 0.0 || sh <= 0.0) return book;

    // The imposed sheet lies landscape with the fold down the middle: halving a
    // sheet folds across its long dimension, so the fold -- the spine -- runs
    // parallel to the short edge (Paper::half_fold_axis, stated as a function
    // there precisely so this call site asks rather than assumes).
    book.sheet_width_pt  = paper.long_edge_pt();
    book.sheet_height_pt = paper.short_edge_pt();
    book.cell_width_pt   = book.sheet_width_pt / 2.0;
    book.cell_height_pt  = book.sheet_height_pt;

    book.slack_x_pt = book.cell_width_pt  - sw;
    book.slack_y_pt = book.cell_height_pt - sh;

    if (book.slack_x_pt < -kEpsPt || book.slack_y_pt < -kEpsPt)
        book.fit = SheetFit::Oversize;
    else if (book.slack_x_pt <= kEpsPt && book.slack_y_pt <= kEpsPt)
        book.fit = SheetFit::Exact;
    else
        book.fit = SheetFit::Slack;

    const double fold_x = book.cell_width_pt;
    // Centred in its half, vertically centred on the sheet. No margin rule is
    // applied and none exists to apply: margins are per-book input that lives
    // inside the source page, and a page is an inviolable rectangle (s003 close
    // -- the margin question is closed, not deferred).
    const double base_left_x  = (book.cell_width_pt - sw) / 2.0;
    const double base_right_x = fold_x + (book.cell_width_pt - sw) / 2.0;
    const double base_y       = (book.sheet_height_pt - sh) / 2.0;

    // The back side's registration correction, in PAPER space -- which is where
    // Scott measures it, holding the sheet up to the light. It is applied here
    // and not re-signed for export: the press pre-rotation cancels the machine's
    // own turn, so paper space survives to the paper (Imposition.hpp, three frames).
    const double back_dx = press.duplex ? press.back_offset.dx_pt : 0.0;
    const double back_dy = press.duplex ? press.back_offset.dy_pt : 0.0;

    // Unknown is treated as Aligned so there is something to lay out, and the
    // fact that it was never measured stays on the Press for a caller to report.
    //
    // THE TURN IS THE BACK SIDE'S ALONE (corrected at s008). The machine does
    // not turn the sheet before it images the front -- it images the front, then
    // the duplexer turns the sheet, then it images the back. So the front is
    // already in press space and needs no pre-compensation, and giving it one
    // would rotate the front's artwork half a turn with nothing downstream to
    // cancel it: every front side upside down on the paper. The matrix cancels
    // a machine turn that only ever happens once, so it is applied once.
    //
    // This is the same asymmetry `back_offset` already has three lines up, and
    // for the same physical reason -- both fields describe what happens to the
    // sheet between the two exposures. `press_matrix` was applied to both sides
    // through s007; it was invisible because both profiles carried
    // `back_turn == Unknown`, which makes `turn` the identity and the bug
    // indistinguishable from correctness. It surfaces the first time a press is
    // recorded as Turned, which is the first sheet off the calibration print.
    const bool pre_rotate = press.back_turn == DuplexBack::Turned;
    const Matrix2D turn =
        pre_rotate ? Matrix2D::half_turn(book.sheet_width_pt / 2.0,
                                         book.sheet_height_pt / 2.0)
                   : Matrix2D{};

    // s009: the press's measured scale, about the sheet centre, on EVERY side.
    // An unmeasured ratio is 1:1 and leaves the matrix the identity, so a press
    // nobody has measured exports exactly what it exported before.
    const double scale = press.scale.factor();
    const Matrix2D scale_m =
        press.scale.measured()
            ? Matrix2D::scale_about(scale, book.sheet_width_pt / 2.0,
                                    book.sheet_height_pt / 2.0)
            : Matrix2D{};

    book.min_gutter_pt = std::numeric_limits<double>::max();

    const int sig_count = plan.signature_count();
    for (int si = 0; si < sig_count; ++si) {
        const Signature& sig = plan.signatures[static_cast<std::size_t>(si)];
        const int sheets = sig.sheets();

        // Evidence and verdict, both from core/Creep, so the threshold decision
        // is made in exactly one place in the project.
        const CreepReport cr = creep_for(sig, paper, opts.creep_threshold_pt);
        const std::vector<double> profile = creep_profile(sig, paper);
        const bool use_creep = opts.apply_creep && cr.compensate;
        if (use_creep) book.creep_applied = true;

        for (int k = 0; k < sheets; ++k) {
            const double shift =
                use_creep && k < static_cast<int>(profile.size())
                    ? profile[static_cast<std::size_t>(k)]
                    : 0.0;
            if (shift > book.max_creep_pt) book.max_creep_pt = shift;

            for (const SheetSide side : {SheetSide::Front, SheetSide::Back}) {
                ImposedSheet out;
                out.signature_index     = si;
                out.signature_pages     = sig.pages;
                out.sheet_index         = k;
                out.sheets_in_signature = sheets;
                out.side                = side;
                out.width_pt            = book.sheet_width_pt;
                out.height_pt           = book.sheet_height_pt;
                out.fold_x_pt           = fold_x;
                const bool turn_this_side =
                    pre_rotate && side == SheetSide::Back;
                out.press_matrix        = (turn_this_side ? turn : Matrix2D{})
                                              .then(scale_m);
                out.pre_rotated         = turn_this_side;
                out.press_scale         = scale;

                int ll = 0, rl = 0;
                fold_pages(sig.pages, k, side, ll, rl);

                // s009: each side its own centring -- the front's measured
                // shift beside the back's, both in that side's face-up view.
                const double dx = (side == SheetSide::Back) ? back_dx : press.front_offset.dx_pt;
                const double dy = (side == SheetSide::Back) ? back_dy : press.front_offset.dy_pt;

                // Both pages slide TOWARD the fold: the left page's spine edge
                // is on its right, so it moves +x; the right page's is on its
                // left, so it moves -x. (core/Creep.hpp for why toward.)
                out.left.page    = sig.start_page + ll - 1;
                out.left.padding = plan.is_padding_page(out.left.page);
                out.left.x_pt    = base_left_x + shift + dx;
                out.left.y_pt    = base_y + dy;
                out.left.width_pt  = sw;
                out.left.height_pt = sh;
                out.left.creep_shift_pt = shift;
                out.left.gutter_pt = fold_x - (out.left.x_pt + sw);

                out.right.page    = sig.start_page + rl - 1;
                out.right.padding = plan.is_padding_page(out.right.page);
                out.right.x_pt    = base_right_x - shift + dx;
                out.right.y_pt    = base_y + dy;
                out.right.width_pt  = sw;
                out.right.height_pt = sh;
                out.right.creep_shift_pt = shift;
                out.right.gutter_pt = out.right.x_pt - fold_x;

                book.min_gutter_pt =
                    std::min({book.min_gutter_pt, out.left.gutter_pt,
                              out.right.gutter_pt});

                // s010 3b: the collating mark -- sheet 1 front of each
                // signature only, on the IMAGE's fold (it moves with the
                // centring, like the pages), from the page head.
                if (opts.marks.enabled && k == 0 && side == SheetSide::Front) {
                    const double fold_img = (out.left.x_pt + sw + out.right.x_pt) / 2.0;
                    bool ok = false;
                    out.mark = build_mark(si, sig_count, fold_img, out.left.y_pt + sh, sh,
                                          opts.marks, ok);
                    out.has_mark = ok;
                }

                book.sheets.push_back(out);
            }
        }
    }

    if (book.sheets.empty()) book.min_gutter_pt = 0.0;
    return book;
}

void trim_rects(const ImposedSheet& sh, double waste_pt,
                TrimRect& left, TrimRect& right, bool& ok) {
    const double w  = std::max(0.0, waste_pt);
    const double lw = sh.fold_x_pt - 2.0 * w;
    const double rw = (sh.width_pt - sh.fold_x_pt) - 2.0 * w;
    const double h  = sh.height_pt - 2.0 * w;
    ok = lw > 0.0 && rw > 0.0 && h > 0.0;
    left  = TrimRect{w, w, std::max(0.0, lw), std::max(0.0, h)};
    right = TrimRect{sh.fold_x_pt + w, w, std::max(0.0, rw), std::max(0.0, h)};
}

}  // namespace quire::core
