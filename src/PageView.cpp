#include "PageView.hpp"
#include "PdfDoc.hpp"
#include "Registry.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace quire {

namespace {
// Breathing room around the sheet, in device pixels. Enough that the border
// reads as an edge rather than as the widget's own frame.
constexpr int kMargin = 16;
}  // namespace

PageView::PageView(const char* name) {
    set_name(name);
    registry::add(name, this);      // carries logic, so it registers itself
    set_hexpand(true);
    set_vexpand(true);
    set_draw_func(sigc::mem_fun(*this, &PageView::on_draw));
}

PageView::~PageView() { registry::remove(this); }

void PageView::set_document(const PdfDoc* doc) {
    m_doc  = doc;
    m_page = 1;
    queue_draw();
}

void PageView::set_page(int page) {
    const int last = (m_doc && m_doc->is_open()) ? m_doc->pages() : 1;
    const int clamped = std::clamp(page, 1, std::max(1, last));
    if (clamped == m_page) return;
    m_page = clamped;
    queue_draw();
}

void PageView::on_draw(const Cairo::RefPtr<Cairo::Context>& cr,
                       int width, int height) {
    if (!m_doc || !m_doc->is_open()) return;   // empty state is the Shell's page

    const int n = m_doc->pages();
    int left = m_page, right = 0;
    if (m_spread) {
        left  = (m_page % 2 == 0) ? m_page : m_page - 1;
        right = left + 1;
        if (right > n) right = 0;
    }

    // Size the spread from whichever page exists; both halves are drawn at that
    // size, because the book is imposed on one page size (PdfDoc sweep) and a
    // blank half is the size of the page it faces.
    const int ref = left >= 1 ? left : right;
    double pw = 0, ph = 0;
    if (!m_doc->page_size(ref, pw, ph) || pw <= 0 || ph <= 0) return;

    const int halves = m_spread ? 2 : 1;
    // Fit, never fill: the whole spread has to be visible or the preview is
    // answering a different question than the one Scott asked it.
    const double avail_w = std::max(1, width  - 2 * kMargin);
    const double avail_h = std::max(1, height - 2 * kMargin);
    const double scale   = std::min(avail_w / (pw * halves), avail_h / ph);
    if (!(scale > 0.0)) return;

    const double draw_w = pw * scale;
    const double draw_h = ph * scale;
    const double x0 = (width  - draw_w * halves) / 2.0;
    const double y  = (height - draw_h) / 2.0;

    auto draw_page = [&](int page, double x) {
        cr->save();
        cr->translate(x, y);
        if (page >= 1) {
            m_doc->render(page, cr, scale);   // fills white paper, then the ink
            // The trim edge. A hairline in mid grey reads against both a light
            // and a dark desktop, which is why it is not the theme foreground.
            cr->set_source_rgba(0.0, 0.0, 0.0, 0.45);
            cr->set_line_width(1.0);
            cr->rectangle(0.5, 0.5, draw_w - 1.0, draw_h - 1.0);
            cr->stroke();
        } else {
            // The inside of the cover: an outline, dashed, never paper.
            const std::vector<double> dash{6.0, 4.0};
            cr->set_dash(dash, 0.0);
            cr->set_source_rgba(0.5, 0.5, 0.5, 0.8);
            cr->set_line_width(1.0);
            cr->rectangle(0.5, 0.5, draw_w - 1.0, draw_h - 1.0);
            cr->stroke();
        }
        cr->restore();
    };

    if (m_spread) {
        draw_page(left, x0);
        draw_page(right, x0 + draw_w);
        // The spine: a faint line where the two pages meet.
        cr->set_source_rgba(0.0, 0.0, 0.0, 0.25);
        cr->set_line_width(1.0);
        cr->move_to(x0 + draw_w + 0.5, y);
        cr->line_to(x0 + draw_w + 0.5, y + draw_h);
        cr->stroke();
    } else {
        draw_page(left, x0);
    }
}

}  // namespace quire
