#pragma once
#include <cairomm/context.h>
#include <gtkmm/drawingarea.h>

// ─────────────────────────────────────────────────────────────────────────────
// PageView -- one source page, fit to the widget. Requirement 1.
//
// The first surface in Quire with a VISUAL CHANNEL. Everything before this
// milestone was headless, so a green selftest was the whole of what could be
// said about it; from here on "done" needs Scott's eyes as well, and a clean
// trace plus a "nothing appeared" report is a masking layer, not a conflict
// (RULES: convergent evidence).
//
// IT DRAWS THE SHEET EDGE, deliberately. A page whose content stops short of
// the trim -- which is every page of a 5.5x8.5 book with 0.75in margins --
// would otherwise float in the widget background with no way to see where the
// paper actually ends. The white fill and its hairline border ARE the preview;
// the ink is only half of what Scott is checking.
//
// NON-OWNING. The document belongs to the Shell, because the thumbnail strip
// needs the same one. `set_document(nullptr)` is how it is told the document
// closed, and it must be called before the document dies.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class PdfDoc;

class PageView : public Gtk::DrawingArea {
public:
    explicit PageView(const char* name = "preview.page_view");
    ~PageView() override;

    void set_document(const PdfDoc* doc);   // non-owning; nullptr = closed
    void set_page(int page);                // 1-based, clamped to the document
    int  page() const { return m_page; }
    // s009: draw the SPREAD containing the page -- even on the left, odd on
    // the right -- as the book opens. A side with no page (page 1's left, the
    // last even page's right) is drawn as an outline, because it is the inside
    // of the cover and not a page Quire could show.
    void set_spread(bool on) { m_spread = on; queue_draw(); }

private:
    void on_draw(const Cairo::RefPtr<Cairo::Context>& cr, int width, int height);

    const PdfDoc* m_doc  = nullptr;
    int           m_page = 1;
    bool          m_spread = false;
};

}  // namespace quire
