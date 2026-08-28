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
    m_cache.clear();
    m_next = 1;
}

void ThumbStrip::set_document(const PdfDoc* doc) {
    m_doc     = doc;
    m_current = 1;
    rebuild();
}

void ThumbStrip::rebuild() {
    clear_rows();
    if (!m_doc || !m_doc->is_open()) return;

    const int n = m_doc->pages();
    m_cache.resize(static_cast<std::size_t>(n));
    m_buttons.reserve(static_cast<std::size_t>(n));
    m_areas.reserve(static_cast<std::size_t>(n));

    for (int page = 1; page <= n; ++page) {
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
    }

    set_current(1);

    // Fill the cache from idle, one page per turn, so the window paints now and
    // the thumbnails arrive behind it.
    m_next = 1;
    m_idle = Glib::signal_idle().connect(sigc::mem_fun(*this, &ThumbStrip::render_one),
                                         Glib::PRIORITY_DEFAULT_IDLE);
    if (auto lg = log::get(log::Area::Pdf))
        lg->info("thumbnails: {} frame(s) laid out, rendering in the background", n);
}

bool ThumbStrip::render_one() {
    if (!m_doc || !m_doc->is_open()) return false;
    if (m_next > static_cast<int>(m_cache.size())) {
        if (auto lg = log::get(log::Area::Pdf))
            lg->info("thumbnails: all {} rendered", m_cache.size());
        return false;                       // done; the connection retires
    }

    const int page = m_next++;
    m_cache[static_cast<std::size_t>(page - 1)] =
        m_doc->render_to_surface(page, kThumbHeight);
    if (page - 1 < static_cast<int>(m_areas.size()))
        m_areas[static_cast<std::size_t>(page - 1)]->queue_draw();
    return true;                            // more to do
}

void ThumbStrip::set_current(int page) {
    if (m_buttons.empty()) return;
    const int n = static_cast<int>(m_buttons.size());
    m_current = std::clamp(page, 1, n);

    // The frame IS the selection marker. No CSS provider, no theme assumption:
    // one button has a frame and the rest do not, which reads correctly under
    // any theme and under both light and dark.
    for (int i = 0; i < n; ++i)
        m_buttons[static_cast<std::size_t>(i)]->set_has_frame(i == m_current - 1);

    // Scroll it into view. Before first allocation the width is zero and there
    // is nothing sensible to scroll to, so this quietly does nothing -- the
    // strip starts at page 1 anyway, which is where it would have gone.
    auto adj = get_hadjustment();
    if (!adj) return;
    Gtk::Allocation a =
        m_buttons[static_cast<std::size_t>(m_current - 1)]->get_allocation();
    if (a.get_width() <= 0) return;
    const double centre = a.get_x() + a.get_width() / 2.0;
    const double want   = centre - adj->get_page_size() / 2.0;
    adj->set_value(std::clamp(want, adj->get_lower(),
                              std::max(adj->get_lower(),
                                       adj->get_upper() - adj->get_page_size())));
}

}  // namespace quire
