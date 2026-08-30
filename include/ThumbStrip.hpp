#pragma once
#include <cairomm/context.h>
#include <cairomm/surface.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/scrolledwindow.h>

#include "widgets/Widgets.hpp"

#include <sigc++/sigc++.h>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// ThumbStrip -- the linear thumbnail view, with SOURCE page numbers.
// Requirement 2.
//
// "Source" is the whole point of the requirement and the reason the label is
// not decoration. Once imposition lands (s004) every page will have two
// numbers: where it is in Scott's manuscript, and where it falls on a printed
// sheet. Those numbers disagree wildly -- page 2 of a 16pp gathering prints on
// the back of the sheet carrying page 15 -- and a strip that showed the
// imposed number would be answering the sheet's question while looking like
// it answered the book's. This strip is the BOOK's view, permanently. The
// imposed view is a different surface (req 3), not a toggle on this one.
//
// RENDERING IS PROGRESSIVE, and that is a deliberate structural choice rather
// than an optimisation. Scott's book is 208 pages; rendering 208 thumbnails
// before the window paints is a visibly frozen app, and a preview that makes
// you wait to see page 1 has failed at its one job. So the strip lays out
// immediately with empty frames and fills them from an idle handler, one page
// per turn, cache-backed. The frames carry their page number from the start,
// so the strip is READABLE before it is rendered.
//
// The cost of the simple approach is honest and bounded: every thumbnail is
// rendered once and kept, so a 400pp book holds 400 small surfaces (a few MB)
// rather than virtualising the list. If a book ever arrives where that hurts,
// the fix is a Gtk::ListView with a factory, and the surface cache here is
// already the shape that would want.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class PdfDoc;

class ThumbStrip : public Gtk::ScrolledWindow {
public:
    explicit ThumbStrip(const char* name = "preview.thumb_strip");
    ~ThumbStrip() override;

    void set_document(const PdfDoc* doc);   // non-owning; nullptr = closed
    void set_current(int page);             // 1-based; highlights and scrolls to it

    // s006: narrow the strip to one gathering. [first, last] inclusive, 1-based
    // SOURCE page numbers; (0, 0) is the whole book and is the default.
    //
    // The strip stays the BOOK's view -- the header note above still holds. A
    // filtered strip is not the sheet's view wearing the book's clothes: the
    // numbers on the frames are still source numbers and the order is still
    // reading order, which is what you check text against. The sheet's pairing
    // (page 2 backing page 15) stays next door in the imposed view, where the
    // fold is drawn to explain it.
    void set_range(int first, int last);

    // Emitted when a thumbnail is clicked. The Shell owns "what page are we
    // on"; the strip only reports the request, so the page number has exactly
    // one owner and the strip and the page view cannot disagree about it.
    sigc::signal<void(int)>& signal_page_chosen() { return m_page_chosen; }

private:
    void rebuild();
    void clear_rows();
    bool render_one();                      // idle step: fill the next cold cache slot

    const PdfDoc* m_doc     = nullptr;
    int           m_current = 1;
    int           m_next    = 1;            // next page the idle handler will render

    // The visible span, 1-based inclusive. 0/0 means the whole document. Kept
    // as source page numbers rather than as indices so that every other member
    // here can go on meaning what it meant -- m_cache is still indexed by
    // page-1 across the WHOLE book, so scoping and unscoping costs no re-render.
    int m_first = 0, m_last = 0;
    int first_page() const;                 // resolved against the document
    int last_page()  const;

    widgets::Box m_row;                     // horizontal; one column per page

    std::vector<int>                                 m_pages;     // index -> source page
    std::vector<Gtk::Button*>                        m_buttons;   // managed
    std::vector<Gtk::DrawingArea*>                   m_areas;     // managed
    std::vector<Cairo::RefPtr<Cairo::ImageSurface>>  m_cache;     // index = page-1

    sigc::connection        m_idle;
    sigc::signal<void(int)> m_page_chosen;
};

}  // namespace quire
