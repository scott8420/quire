#pragma once
#include <cairomm/context.h>
#include <gtkmm/drawingarea.h>

#include "core/Imposition.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// ImposedView -- one side of one imposed sheet, drawn. Requirement 3.
//
// THE RULE THIS SURFACE EXISTS UNDER. The placement engine already knows every
// answer this view needs. So the view computes NO placement arithmetic of its
// own: it reads `Placement::matrix()` -- the core's six numbers, verbatim --
// and composes it with a single flip, because paper space counts y UP from the
// sheet's lower-left (it is PDF space) and Cairo counts y DOWN from the top.
// Any other placement arithmetic here and s004's gate has failed even if the
// screen looks right, because the screen would have stopped being evidence
// about the paper.
//
// THE FLIP, AND WHY THERE APPEAR TO BE TWO OF THEM. There is one flip of the
// SHEET, applied once to the whole drawing. Inside each page there is a second
// flip -- but it is not ours and it is not placement: poppler renders a page
// with its origin at the page's TOP-left, y down, so getting from the page's
// own PDF box to what poppler expects is a convention conversion, one level
// down, of exactly the kind the sheet flip is. The two cancel, which is worth
// knowing because it means the composite the ink actually travels through is a
// PURE TRANSLATION:
//
//     flip_page  then  placement  then  flip_sheet   ==   translate(dx, H-h-dy)
//
// That identity is pinned by a selftest in core, where it can be checked with
// no display -- if it ever stops holding, this view's single-flip rule broke
// and the test says so before the paper does.
//
// PADDING DRAWS AS A NUMBERED RECTANGLE, NOT AS ABSENCE. A padding slot is a
// page Quire invented; leaving it blank would make an invention look like a
// gap, and a gap looks like a bug. It gets its outline, its number, and the
// word, so it reads as a decision.
//
// THE NUMBERS ON THE SLOTS ARE THE IMPOSITION'S. They are the source pages this
// sheet carries, and they disagree wildly with the thumbnail strip's -- page 2
// of a 16pp gathering prints on the back of the sheet carrying page 15. The
// disagreement is the requirement, not a defect: the strip is the BOOK's view,
// permanently, and this is the SHEET's.
//
// IT OWNS NOTHING. The Shell owns the document and the imposed book, for the
// same reason it owns the current page: two surfaces reading one fact cannot
// drift apart from each other, and three cannot either.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class PdfDoc;

class ImposedView : public Gtk::DrawingArea {
public:
    explicit ImposedView(const char* name = "imposed.view");
    ~ImposedView() override;

    // Both non-owning, both nullable. A null book is the empty state and draws
    // nothing -- the explanation belongs on the Shell's label, not painted into
    // the drawing area, exactly as PageView does it.
    void set_document(const PdfDoc* doc);
    void set_book(const core::ImposedBook* book);

    // Index into ImposedBook::sheets -- a printed SIDE, which is the unit this
    // view paginates in. Clamped.
    void set_side(int side_index);

    // s011: the trim, drawn on screen only (core::trim_rects). 0 draws none.
    void set_trim(double waste_pt);
    int  side() const { return m_side; }

private:
    void on_draw(const Cairo::RefPtr<Cairo::Context>& cr, int width, int height);

    // Draws one slot's ink (or its padding rectangle) through the core's matrix.
    // Called with the CTM already in PAPER SPACE. Returns the device-space
    // anchor for the slot's number chip, computed with `user_to_device` so the
    // flip is applied once and never re-derived.
    void draw_slot(const Cairo::RefPtr<Cairo::Context>& cr,
                   const core::Placement& p, bool is_left,
                   double& chip_x, double& chip_y);

    const PdfDoc*            m_doc  = nullptr;
    const core::ImposedBook* m_book = nullptr;
    int                      m_side = 0;
    double                   m_waste_pt = 0.0;
};

}  // namespace quire
