#include "ThumbStrip.hpp"
#include "PdfDoc.hpp"
#include "Log.hpp"
#include "Registry.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/adjustment.h>
#include <gtkmm/label.h>
#include <glibmm/main.h>

#include <algorithm>
#include <cmath>

namespace quire {

namespace {
constexpr int kThumbHeight = 104;   // device px; ~68px wide for a 5.5x8.5 page
constexpr int kSpacing     = 8;
}  // namespace

ThumbStrip::ThumbStrip(const char* name)
    : m_row(widgets::unregistered, "preview.thumb_row",
            Gtk::Orientation::HORIZONTAL, kSpacing) {
    set_name(name);
    registry::add(name, this);

    m_row.set_margin(8);
    set_child(m_row);
    set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::NEVER);
    set_size_request(-1, kThumbHeight + 52);   // thumb + number label + margins
}

ThumbStrip::~ThumbStrip() {
    m_idle.disconnect();
    registry::remove(this);
}

void ThumbStrip::clear_rows() {
    m_idle.disconnect();
    for (Gtk::Button* b : m_buttons) m_row.remove(*b);   // managed: removal frees
    m_buttons.clear();
    m_areas.clear();
    m_pages.clear();
    m_cache.clear();
    m_next = 1;
}

void ThumbStrip::set_document(const PdfDoc* doc) {
    m_doc     = doc;
    m_current = 1;
    // A new document invalidates a scope taken against the old one: signature 7
    // of the last book is not signature 7 of this one, and silently carrying
    // the span across would show a stranger's pages under a stale label.
    m_first = m_last = 0;
    rebuild();
}

int ThumbStrip::first_page() const {
    if (!m_doc || !m_doc->is_open()) return 1;
    return m_first >= 1 ? std::min(m_first, m_doc->pages()) : 1;
}

int ThumbStrip::last_page() const {
    if (!m_doc || !m_doc->is_open()) return 0;
    const int n = m_doc->pages();
    return (m_last >= 1) ? std::clamp(m_last, first_page(), n) : n;
}

void ThumbStrip::set_range(int first, int last) {
    if (first == m_first && last == m_last) return;   // no needless rebuild
    m_first = first;
    m_last  = last;
    rebuild();
}

void ThumbStrip::rebuild() {
    clear_rows();
    if (!m_doc || !m_doc->is_open()) return;

    const int n     = m_doc->pages();
    const int lo    = first_page();
    const int hi    = last_page();
    const int shown = std::max(0, hi - lo + 1);

    // The cache stays indexed by page-1 across the WHOLE book even when the
    // strip is scoped, so narrowing to a gathering and widening back again
    // costs no re-render -- the surfaces already made are still the right ones.
    m_cache.resize(static_cast<std::size_t>(n));
    m_buttons.reserve(static_cast<std::size_t>(shown));
    m_areas.reserve(static_cast<std::size_t>(shown));
    m_pages.reserve(static_cast<std::size_t>(shown));

    for (int page = lo; page <= hi; ++page) {
        // Per-row widgets are named for the Inspector but NOT registered:
        // hundreds of rebuilt-on-open row internals would turn the live address
        // book into a dumping ground, which is exactly what the unregistered
        // tag exists for (widgets/Named.hpp).
        const std::string tag = "preview.thumb." + std::to_string(page);

        auto* cell = Gtk::make_managed<widgets::Box>(
            widgets::unregistered, tag + ".cell", Gtk::Orientation::VERTICAL, 4);

        auto* area = Gtk::make_managed<widgets::DrawingArea>(
            widgets::unregistered, tag + ".area");
        double pw = 0, ph = 0;
        m_doc->page_size(page, pw, ph);
        const int tw = (ph > 0 && pw > 0)
                           ? std::max(1, static_cast<int>(std::lround(
                                             kThumbHeight * pw / ph)))
                           : kThumbHeight * 3 / 4;
        area->set_size_request(tw, kThumbHeight);
        area->set_draw_func([this, page](const Cairo::RefPtr<Cairo::Context>& cr,
                                         int w, int h) {
            const auto& surf = m_cache[static_cast<std::size_t>(page - 1)];
            if (!surf) {
                // Not rendered yet. Draw the sheet, not nothing: the strip
                // should read as "208 pages, filling in" and never as "empty".
                cr->set_source_rgb(1.0, 1.0, 1.0);
                cr->rectangle(0, 0, w, h);
                cr->fill();
            } else {
                cr->set_source(surf, 0, 0);
                cr->paint();
            }
            cr->set_source_rgba(0.0, 0.0, 0.0, 0.45);
            cr->set_line_width(1.0);
            cr->rectangle(0.5, 0.5, w - 1.0, h - 1.0);
            cr->stroke();
        });

        // The source page number. This is the requirement, not a caption.
        auto* num = Gtk::make_managed<widgets::Label>(
            widgets::unregistered, tag + ".number", std::to_string(page));
        num->add_css_class("caption");

        cell->append(*area);
        cell->append(*num);

        auto* button = Gtk::make_managed<widgets::Button>(
            widgets::unregistered, tag + ".button");
        button->set_child(*cell);
        button->set_has_frame(false);
        button->set_tooltip_text("Go to page " + std::to_string(page));
        button->signal_clicked().connect(
            [this, page]() { m_page_chosen.emit(page); });

        m_row.append(*button);
        m_buttons.push_back(button);
        m_areas.push_back(area);
        m_pages.push_back(page);          // button index -> SOURCE page number
    }

    set_current(lo);

    // Fill the cache from idle, one page per turn, so the window paints now and
    // the thumbnails arrive behind it.
    m_next = lo;
    m_idle = Glib::signal_idle().connect(sigc::mem_fun(*this, &ThumbStrip::render_one),
                                         Glib::PRIORITY_DEFAULT_IDLE);
    if (auto lg = log::get(log::Area::Pdf))
        lg->info("thumbnails: {} frame(s) laid out (pages {}-{} of {}), "
                 "rendering in the background", shown, lo, hi, n);
}

bool ThumbStrip::render_one() {
    if (!m_doc || !m_doc->is_open()) return false;
    if (m_next > last_page()) {
        if (auto lg = log::get(log::Area::Pdf))
            lg->info("thumbnails: all {} shown frame(s) rendered", m_areas.size());
        return false;                       // done; the connection retires
    }

    const int page = m_next++;
    // Already rendered under a previous scope? Then there is nothing to do but
    // repaint -- this is the whole reason the cache is book-indexed.
    auto& slot = m_cache[static_cast<std::size_t>(page - 1)];
    if (!slot) slot = m_doc->render_to_surface(page, kThumbHeight);

    const int i = page - first_page();      // position in the SHOWN strip
    if (i >= 0 && i < static_cast<int>(m_areas.size()))
        m_areas[static_cast<std::size_t>(i)]->queue_draw();
    return true;                            // more to do
}

void ThumbStrip::set_current(int page) {
    if (m_buttons.empty()) return;
    const int n = static_cast<int>(m_buttons.size());
    m_current = std::clamp(page, first_page(), last_page());

    // Page number -> position in the shown strip. Under a scope these differ,
    // and conflating them is how a filtered strip highlights the wrong frame.
    int sel = -1;
    for (int i = 0; i < n; ++i)
        if (m_pages[static_cast<std::size_t>(i)] == m_current) { sel = i; break; }

    // The frame IS the selection marker. No CSS provider, no theme assumption:
    // one button has a frame and the rest do not, which reads correctly under
    // any theme and under both light and dark.
    for (int i = 0; i < n; ++i)
        m_buttons[static_cast<std::size_t>(i)]->set_has_frame(i == sel);
    if (sel < 0) return;                    // current page is outside the scope

    // Scroll it into view. Before first allocation the width is zero and there
    // is nothing sensible to scroll to, so this quietly does nothing -- the
    // strip starts at page 1 anyway, which is where it would have gone.
    auto adj = get_hadjustment();
    if (!adj) return;
    Gtk::Allocation a =
        m_buttons[static_cast<std::size_t>(sel)]->get_allocation();
    if (a.get_width() <= 0) return;
    const double centre = a.get_x() + a.get_width() / 2.0;
    const double want   = centre - adj->get_page_size() / 2.0;
    adj->set_value(std::clamp(want, adj->get_lower(),
                              std::max(adj->get_lower(),
                                       adj->get_upper() - adj->get_page_size())));
}

}  // namespace quire
