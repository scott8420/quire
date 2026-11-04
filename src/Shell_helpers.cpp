#include "Shell.hpp"
#include "PageView.hpp"
#include "ThumbStrip.hpp"
#include "ImposedView.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"
#include <gtkmm/stringlist.h>
#include "core/TargetAdvisor.hpp"
#include "core/Creep.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"

#include <gtkmm/label.h>
#include <gtkmm/alertdialog.h>
#include <giomm/menuitem.h>
#include <glibmm/markup.h>
#include <glibmm/miscutils.h>
#include <glibmm/variant.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

// Shell_helpers.cpp -- HELPERS. Reusable orchestration called from zones,
// bindings, and handlers: the recents seam (path resolution, persist, and the
// two-surface repaint).

namespace quire {

std::string Shell::recents_file() const {  // helper: XDG path (UI-side resolution)
    // The UI resolves the XDG dir (Glib here) and hands the core a plain path --
    // the core stays GTK-free (docs/two-layer-seam.md).
    return (std::filesystem::path(Glib::get_user_data_dir()) / "quire" / "recent.json")
        .string();
}

std::string Shell::presses_file() const {  // helper: the press library's XDG path
    // s009 chunk 3: beside papers.json, for the same reason -- these are
    // measurements of Scott's machines, and they belong with his settings.
    return (std::filesystem::path(Glib::get_user_config_dir()) / "quire" / "presses.json")
        .string();
}

std::string Shell::papers_file() const {  // helper: the stock library's XDG path
    // CONFIG, not data: the library is settings Scott chose and measured, and
    // it is what a backup of ~/.config should carry. Same seam as recents --
    // the UI resolves, the core takes a plain path.
    return (std::filesystem::path(Glib::get_user_config_dir()) / "quire" / "papers.json")
        .string();
}

void Shell::reload_stock_drop(const std::string& keep_name) {  // helper: repaint from m_papers
    // Re-select BY NAME, for the reason the scope list restores by signature
    // number: an edit can add, remove or reorder rows, and restoring row 2 of
    // a different list would silently change the paper the book is on.
    std::vector<Glib::ustring> names;
    guint keep = 0;
    for (std::size_t i = 0; i < m_papers.size(); ++i) {
        names.push_back(m_papers[i].name);
        if (m_papers[i].name == keep_name) keep = static_cast<guint>(i);
    }
    m_syncing = true;
    m_stock_drop.set_model(Gtk::StringList::create(names));
    m_stock_drop.set_selected(keep);
    m_syncing = false;
}

void Shell::note_recent(const std::string& path) {  // helper: push + persist + repaint
    if (path.empty()) return;
    core::recents_add(m_recents, path);
    core::save_recents(m_recents_file, m_recents);
    rebuild_recents_menu();
    rebuild_recents_page();
}

void Shell::rebuild_recents_menu() {  // helper: repaint the submenu
    if (!m_recents_menu) return;
    m_recents_menu->remove_all();

    // Display name = folder basename; identical basenames get their parent dir
    // appended so they're distinguishable (Curvz's disambiguation).
    std::vector<std::string> names(m_recents.size());
    for (std::size_t i = 0; i < m_recents.size(); ++i)
        names[i] = std::filesystem::path(m_recents[i]).filename().string();
    for (std::size_t i = 0; i < names.size(); ++i)
        for (std::size_t j = i + 1; j < names.size(); ++j)
            if (names[i] == names[j]) {
                const std::string pi =
                    std::filesystem::path(m_recents[i]).parent_path().filename().string();
                const std::string pj =
                    std::filesystem::path(m_recents[j]).parent_path().filename().string();
                if (!pi.empty()) names[i] += "  (" + pi + ")";
                if (!pj.empty()) names[j] += "  (" + pj + ")";
            }

    for (std::size_t i = 0; i < m_recents.size(); ++i) {
        auto item = Gio::MenuItem::create(names[i], "");
        item->set_action_and_target(
            "recents.open", Glib::Variant<Glib::ustring>::create(m_recents[i]));
        m_recents_menu->append_item(item);
    }

    auto clear_section = Gio::Menu::create();
    clear_section->append("Clear recent", "recents.clear");
    m_recents_menu->append_section("", clear_section);
    if (m_recents_clear) m_recents_clear->set_enabled(!m_recents.empty());
}

void Shell::rebuild_recents_page() {  // helper: repaint the live list page
    // Clear existing rows.
    while (auto* row = m_recents_list.get_row_at_index(0))
        m_recents_list.remove(*row);

    // s009: the list sits on the empty page, so with nothing remembered it
    // says nothing at all rather than announcing an absence to a first run.
    m_recents_page.set_visible(!m_recents.empty());
    for (const auto& p : m_recents) {
        // A row is a BUTTON on the same parameterised action the menu uses,
        // so the two surfaces stay one mechanism (CANON: two surfaces, one
        // mechanism). The filename is the label; the full path is the tooltip.
        auto* btn = Gtk::make_managed<Gtk::Button>();
        // A project is a folder; say so, because it opens differently.
        std::error_code dec;
        const bool is_project = std::filesystem::is_directory(p, dec);
        auto* lbl = Gtk::make_managed<Gtk::Label>(
            Glib::path_get_basename(p) + (is_project ? "  \u2014 project" : ""));
        lbl->set_xalign(0.0f);
        lbl->set_ellipsize(Pango::EllipsizeMode::MIDDLE);
        btn->set_child(*lbl);
        btn->set_has_frame(false);
        btn->set_tooltip_text(p);
        btn->set_action_name("recents.open");
        btn->set_action_target_value(Glib::Variant<Glib::ustring>::create(p));
        m_recents_list.append(*btn);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// s003 -- the preview seam. THE SHELL OWNS THE DOCUMENT AND THE PAGE NUMBER.
// Both the page view and the thumbnail strip read them; neither holds its own
// copy and neither writes the other's. The strip reports a click, the Shell
// decides, and then ONE function puts every surface into the same state. The
// alternative -- each view tracking the current page for itself -- is a bug
// whose symptom is that both views are right and they disagree.
// ─────────────────────────────────────────────────────────────────────────────

void Shell::open_pdf(const std::string& path, bool remember) {  // helper: load + wire every surface
    if (path.empty()) return;
    // s009 3b: opening a book shows the book. Whatever page the viewer was on,
    // the spreads are what the newcomer opened the file to see.
    m_section = Section::Spreads;

    std::string error;
    if (!m_pdf.open(path, error)) {
        // A failed open leaves NO document (PdfDoc closes before it tries), so
        // the surfaces are told there is nothing rather than left showing the
        // previous book under the new filename.
        if (m_page_view)   m_page_view->set_document(nullptr);
        if (m_thumb_strip) m_thumb_strip->set_document(nullptr);
        m_page = 1;
        m_doc_label.set_markup(
            "<b>Could not open</b> " + Glib::Markup::escape_text(path) + " \u2014 " +
            Glib::Markup::escape_text(error));
        m_page_label.set_text("");
        m_prev_button.set_sensitive(false);
        m_next_button.set_sensitive(false);
        refresh_targets();
        rebuild_imposition();   // there is nothing to impose, and that is a state
        return;
    }

    m_page = 1;
    if (m_page_view)   m_page_view->set_document(&m_pdf);
    if (m_thumb_strip) m_thumb_strip->set_document(&m_pdf);

    if (remember) note_recent(path);   // the recents list carries the app's real data
    sync_page_ui();

    // The extent the advisor is asked about follows the open document until
    // Scott types a number of his own -- he is usually asking about a count he
    // can see in LibreOffice, which Quire has no way to know.
    if (m_extent_follows_pdf) {
        m_syncing = true;
        m_extent_spin.set_value(m_pdf.pages());
        m_syncing = false;
    }
    refresh_targets();
    rebuild_imposition();
}

void Shell::sync_page_ui() {  // helper: label, nav sensitivity, strip highlight
    const bool open = m_pdf.is_open();
    const int  n    = open ? m_pdf.pages() : 0;

    if (!open) {
        m_doc_label.set_markup("<i>No manuscript open.</i>");
        m_page_label.set_text("");
        m_prev_button.set_sensitive(false);
        m_next_button.set_sensitive(false);
        sync_main_view();
        sync_sidebar_status();
        return;
    }

    // Filename, extent, and THE VERDICT together. The verdict belongs on the
    // first line of the app and not two clicks away: "does this gather into
    // whole signatures, and if not which kind of not" is the first thing to
    // know about a document, and it is the question the rest of Quire answers
    // consequences of.
    std::string head = "<b>" + Glib::Markup::escape_text(m_pdf.filename()) +
                       "</b>  \u2014  " + std::to_string(n) +
                       (n == 1 ? " page" : " pages");
    core::ExtentReport r;
    if (core::assess_extent(n, plan_binding(), r))
        head += "  \u00b7  " + Glib::Markup::escape_text(r.plan.summary()) +
                ", " + Glib::Markup::escape_text(core::extent_fit_name(r.fit));
    m_doc_label.set_markup(head);
    // BOTH NUMBERINGS, ALWAYS. A page has two numbers -- where it sits in the
    // book and where it sits in its gathering -- and they disagree wildly. Show
    // one alone and it can be mistaken for the other; show both and neither
    // can. The gathering denominator is the gathering's FULL size even when its
    // tail is padding, because shrinking it would make the padding invisible at
    // exactly the moment it is worth seeing.
    // s009: the reading view shows a SPREAD, so the label names both pages it
    // shows. Even on the left, odd on the right; page 1 faces the inside front
    // cover and the last even page faces the inside back cover.
    const int left  = (m_page % 2 == 0) ? m_page : m_page - 1;
    const int right = left + 1;
    std::string pos;
    if (left >= 1 && right <= n)
        pos = "Pages " + std::to_string(left) + "\u2013" + std::to_string(right);
    else
        pos = "Page " + std::to_string(left >= 1 ? left : right);
    pos += " of " + std::to_string(n);
    const int sig = m_plan.signature_index_for(m_page);
    if (sig >= 0) {
        const auto& g = m_plan.signatures[static_cast<std::size_t>(sig)];
        pos += "  \u00b7  imposition " + std::to_string(m_page - g.start_page + 1) +
               " of " + std::to_string(g.pages) +
               "  (signature " + std::to_string(sig + 1) + ")";
    }
    m_page_label.set_text(pos);
    m_prev_button.set_sensitive(left > 0);
    m_next_button.set_sensitive(right < n);

    if (m_page_view)   m_page_view->set_page(m_page);
    if (m_thumb_strip) m_thumb_strip->set_current(m_page);

    // The imposed view follows the page, ONE WAY. Picking a page is picking a
    // sheet -- that is what ImposedBook::locate is for -- but stepping sheets
    // does not move the book's page, because a sheet carries two pages and
    // choosing one of them for Scott would be the surface making a decision it
    // has no basis for.
    int side = 0;
    bool is_left = false;
    if (!m_book.empty() && m_book.locate(m_page, side, is_left) && side != m_side) {
        m_side = side;
        sync_imposed_ui();
    }
    sync_main_view();
    sync_sidebar_status();
}

// ── s009: the main view and the sidebar's states ─────────────────────────────

void Shell::show_section(Section s) {  // helper: point the viewer at a page
    m_section = s;
    sync_main_view();
}

void Shell::sync_main_view() {  // helper: a section page, or empty / reading / sheet
    // DERIVED, never set. s009 3b: a section page when one is chosen; otherwise
    // the spreads -- and no book means the empty page whatever the toggle says,
    // the toggle remembered so opening a book lands on the order asked for.
    const char* want = nullptr;
    switch (m_section) {
        case Section::Book:      want = "sec.book";  break;
        case Section::Paper:     want = "sec.paper"; break;
        case Section::Calibrate: want = "sec.cal";   break;
        case Section::Preflight: want = "sec.pre";   break;
        case Section::Print:     want = "sec.print"; break;
        case Section::Spreads:
            want = !m_pdf.is_open() ? "empty" : m_reading_mode ? "preview" : "imposed";
            break;
    }
    if (m_stack.get_visible_child_name() != want) m_stack.set_visible_child(want);
    // The Sheet / Reading toggle is a choice between the two SPREAD views, so it
    // is shown only when it can change what is on screen.
    if (m_mode_box)
        m_mode_box->set_visible(m_section == Section::Spreads && m_pdf.is_open());
}

namespace {
void set_chip(Gtk::Label& chip, const char* text, const char* css) {
    for (const char* c : {"success", "warning", "dim-label", "accent"})
        chip.remove_css_class(c);
    chip.set_text(text);
    if (css) chip.add_css_class(css);
}
}  // namespace

void Shell::sync_sidebar_status() {  // helper: each section's state chip
    // Each chip says the state in WORDS -- colour only reinforces it -- and
    // says the thing that is true, including "never measured", for the same
    // reason the report line does.
    if (!m_pdf.is_open())
        set_chip(m_chip_book, "Start here", "accent");
    else if (m_plan.empty())
        set_chip(m_chip_book, "Won\u2019t gather", "warning");
    else
        set_chip(m_chip_book, "Done", "success");

    const core::Paper* paper = imposition_paper();
    if (paper) {
        // The chosen stock in words, under the dropdown, so the number that
        // matters -- thickness -- is visible without opening the editor.
        char size[64];
        std::snprintf(size, sizeof size, "%g \u00d7 %g in",
                      paper->width_pt / core::kPtPerInch, paper->height_pt / core::kPtPerInch);
        std::string d = Glib::Markup::escape_text(size).raw() + " \u00b7 " +
                        Glib::Markup::escape_text(core::grain_name(paper->grain)).raw();
        if (!paper->weight.empty())
            d += " \u00b7 " + Glib::Markup::escape_text(paper->weight).raw();
        if (paper->has_caliper()) {
            char t[64];
            std::snprintf(t, sizeof t, "%.4f in", paper->caliper_pt / core::kPtPerInch);
            d += "\nThickness " + std::string(t) + " per sheet";
        } else {
            d += "\nThickness <b>never measured</b>";
        }
        m_stock_detail.set_markup(d);
    } else {
        m_stock_detail.set_text("");
    }
    if (!paper)
        set_chip(m_chip_paper, "Choose", "warning");
    else if (!paper->has_caliper())
        set_chip(m_chip_paper, "Needs a look", "warning");
    else
        set_chip(m_chip_paper, "Done", "success");

    const core::Press* press = imposition_press();
    const bool turn_known = press && press->back_turn != core::DuplexBack::Unknown;
    set_chip(m_chip_cal, turn_known ? "Done" : "Not measured",
             turn_known ? "success" : "warning");
    if (!press)
        m_cal_turn_label.set_markup("<i>Choose a printer first.</i>");
    else
        m_cal_turn_label.set_markup(
            "Back turn for <b>" + Glib::Markup::escape_text(press->name) + "</b>: " +
            (turn_known ? Glib::Markup::escape_text(core::duplex_back_name(press->back_turn)).raw()
                        : std::string("<b>never measured</b>")));

    const int sigs = m_plan.signature_count();
    set_chip(m_chip_sigs, sigs > 0 ? std::to_string(sigs).c_str() : "\u2014", "dim-label");

    sync_navigator_values();
}

// s009 3b: the navigator's read-only values, and the two press lines the
// viewer pages carry. Each line is what IS set, in words; "never measured"
// where nothing was.
void Shell::sync_navigator_values() {  // helper: the navigator's values
    auto esc = [](const std::string& s) { return Glib::Markup::escape_text(s).raw(); };
    auto small = [](const std::string& s) { return "<small>" + s + "</small>"; };
    const char* dot = " \u00b7 ";

    // Book
    {
        std::string v;
        if (!m_pdf.is_open()) {
            v = "<i>No manuscript open</i>";
        } else {
            v = esc(m_pdf.filename()) + dot +
                std::to_string(m_pdf.pages()) + " pp";
            if (!m_plan.empty())
                v += "\n" + std::to_string(m_plan.signature_count()) + " signatures";
            else
                v += "\nDoes not gather";
        }
        v += "\n" + (m_project_folder.empty()
                         ? std::string("Not saved as a project")
                         : "Project " + esc(Glib::path_get_basename(m_project_folder)));
        m_sum_book.set_markup(small(v));
    }

    const core::Paper* paper = imposition_paper();
    const core::Press* press = imposition_press();

    // Paper & Press
    {
        std::string v = paper ? esc(paper->name) : std::string("<i>No stock chosen</i>");
        if (paper)
            v += paper->has_caliper()
                     ? [&] { char t[48]; std::snprintf(t, sizeof t, "\n%.4f in per sheet",
                                                       paper->caliper_pt / core::kPtPerInch);
                             return std::string(t); }()
                     : std::string("\nThickness never measured");
        v += "\n" + (press ? esc(press->name) : std::string("<i>No printer chosen</i>"));
        m_sum_paper.set_markup(small(v));
    }

    // Calibrate, and the two press lines on the viewer pages.
    {
        std::string turn = "never measured", scale = "never measured";
        if (press) {
            if (!press->duplex) turn = "not a duplex printer";
            else if (press->back_turn != core::DuplexBack::Unknown)
                turn = core::duplex_back_name(press->back_turn);
            scale = press->scale.describe();
        }
        std::string centring = "never measured";
        if (press && press->calibrated()) {
            auto side = [](const core::DuplexOffset& o) {
                char t[64];
                std::snprintf(t, sizeof t, "%+.1f, %+.1f mm",
                              o.dx_pt / core::kPtPerMm, o.dy_pt / core::kPtPerMm);
                return std::string(t);
            };
            // As MOVED (right and up positive), the arrows' convention.
            centring = "front " + side(press->front_offset);
            if (press->duplex) centring += " \u00b7 back " + side(press->back_offset);
        }
        m_sum_cal.set_markup(small("Back side: " + esc(turn) + "\nScale: " + esc(scale) +
                                   "\nCentring: " + esc(centring)));

        if (press) {
            m_press_detail.set_markup(
                std::string(press->duplex ? "Duplex" : "Single-sided") + dot +
                "back side " + esc(turn) + dot + "scale " + esc(scale));
            m_cal_scale_label.set_markup(
                press->scale.measured()
                    ? "<b>" + esc(scale) + "</b>. The export enlarges every side "
                      "by that much about the sheet centre, so print the "
                      "signatures at 100%."
                    : std::string("<b>Never measured.</b> Signatures export at 1:1 "
                                  "until the diagonal on the calibration sheet is "
                                  "measured and entered."));
        } else {
            m_press_detail.set_text("");
            m_cal_scale_label.set_markup("<i>Choose a printer first.</i>");
        }

        // s009 3c: the line to measure, for THIS stock, and the spin follows
        // the recorded reading -- but never while Scott is typing in it.
        const int true_mm = paper ? core::diagonal_true_mm(paper->long_edge_pt(),
                                                           paper->short_edge_pt())
                                  : 0;
        // EXPECTED values, from the stock. The sheet prints landscape, so the
        // vertical centre line sits half the LONG edge in from the left edge
        // and the horizontal one half the SHORT edge down from the top.
        // Rounded to the tenth ONCE, here, so the label, the spins and the
        // handlers all mean the same number (half of 8.5 in is 107.95 mm;
        // printf and std::round disagreed about it).
        auto to_tenth = [](double v) { return std::round(v * 10.0) / 10.0; };
        const double exp_x = paper ? to_tenth(paper->long_edge_pt()  / 2.0 / core::kPtPerMm) : 0.0;
        const double exp_y = paper ? to_tenth(paper->short_edge_pt() / 2.0 / core::kPtPerMm) : 0.0;
        {
            char t[32];
            const std::string diag = true_mm > 0 ? std::to_string(true_mm) + ".0" : "\u2014";
            if (m_exp_scale_a) m_exp_scale_a->set_text(diag);
            if (m_exp_scale_b) m_exp_scale_b->set_text(diag);
            // Centring is read off the centre scale: on a centred sheet the
            // crease crosses it at zero.
            (void)t;
            for (auto* l : m_exp_x) if (l) l->set_text("0.0");
            for (auto* l : m_exp_y) if (l) l->set_text("0.0");
        }
        // The centring, in the arrows' own words: how far each side's image
        // has been MOVED, and which way.
        auto moved = [](const core::DuplexOffset& o) {
            const double x = o.dx_pt / core::kPtPerMm, y = o.dy_pt / core::kPtPerMm;
            if (std::abs(x) < 0.05 && std::abs(y) < 0.05) return std::string("set: none");
            char t[96];
            std::string s;
            if (std::abs(x) >= 0.05) {
                std::snprintf(t, sizeof t, "%.1f mm %s", std::abs(x), x > 0 ? "right" : "left");
                s += t;
            }
            if (std::abs(y) >= 0.05) {
                std::snprintf(t, sizeof t, "%s%.1f mm %s", s.empty() ? "" : ", ",
                              std::abs(y), y > 0 ? "up" : "down");
                s += t;
            }
            return "set: " + s;
        };
        if (press) {
            if (m_jog_label[0]) m_jog_label[0]->set_text(moved(press->front_offset));
            if (m_jog_label[1]) m_jog_label[1]->set_text(press->duplex ? moved(press->back_offset)
                                                                       : "one-sided printer");
        }
        m_scale_true_label.set_markup(
            press && press->calibrated()
                ? "Last set " + Glib::Markup::escape_text(press->calibrated_on).raw() +
                      ". The export moves each side by exactly this."
                : std::string("Not set yet \u2014 signatures export unshifted."));
        // A ratio recorded against a DIFFERENT line (an earlier sheet, another
        // stock) is still a ratio, and still what the export uses -- but say
        // so, because the page is about to ask for a reading off this line.
        if (press && press->scale.measured() && true_mm > 0 &&
            press->scale.true_mm != true_mm) {
            m_cal_scale_label.set_markup(
                "<b>" + Glib::Markup::escape_text(press->scale.describe()).raw() +
                "</b>, recorded against a <b>" + std::to_string(press->scale.true_mm) +
                " mm</b> line on an earlier sheet. The export still uses it. This "
                "sheet's line is " + std::to_string(true_mm) + " mm \u2014 record a "
                "reading off it to replace the old one.");
        }
        if (!m_scale_spin.has_focus() && true_mm > 0) {
            const bool same_line = press && press->scale.measured() &&
                                   press->scale.true_mm == true_mm;
            m_scale_spin.set_value(same_line ? press->scale.measured_mm : true_mm);
        }
        if (!m_check_spin.has_focus() && true_mm > 0 &&
            std::abs(m_check_spin.get_value() - true_mm) > 50.0)
            m_check_spin.set_value(true_mm);   // a different stock's line; start near it
        // Centring spins: filled from the press only when the press's values
        // change, so a half-typed set of four is never overwritten mid-entry.
        if (press) {
            char key[160];
            std::snprintf(key, sizeof key, "%s|%.4f|%.4f|%.4f|%.4f", press->name.c_str(),
                          press->front_offset.dx_pt, press->front_offset.dy_pt,
                          press->back_offset.dx_pt, press->back_offset.dy_pt);
            if (m_cen_shown_for != key) {
                m_cen_shown_for = key;
                // The reading is where the spread LANDED; the stored offset is
                // the opposite move. Show the reading.
                auto r = [](double pt) {
                    return std::round(core::landed_from_offset_mm(pt) * 10.0) / 10.0;
                };
                m_cen_fx.set_value(r(press->front_offset.dx_pt));
                m_cen_fy.set_value(r(press->front_offset.dy_pt));
                m_cen_bx.set_value(r(press->back_offset.dx_pt));
                m_cen_by.set_value(r(press->back_offset.dy_pt));
            }
            // The corrected sheet's centring actuals start at expected: zero.
            (void)exp_x; (void)exp_y;
        }
        for (auto* s : {&m_cen_bx, &m_cen_by, &m_chk_bx, &m_chk_by})
            s->set_sensitive(press && press->duplex);
        m_cen_record.set_sensitive(press != nullptr);
        const bool can_record = press && true_mm > 0;
        m_scale_record.set_sensitive(can_record);
        m_scale_forget.set_sensitive(press && press->scale.measured());
        m_turn_upright.set_sensitive(press && press->duplex);
        m_turn_turned.set_sensitive(press && press->duplex);
        m_cal_print.set_sensitive(press && paper);
        m_cal_check.set_sensitive(press && paper && press->scale.measured());
        m_check_compare.set_sensitive(press && press->scale.measured());
    }

    // Preflight: the verdict in one line, the whole report on its page.
    {
        std::string v;
        if (m_book.empty()) {
            v = "<i>Nothing on sheets yet</i>";
        } else {
            char g[64];
            std::snprintf(g, sizeof g, "closest to fold %.2f pt", m_book.min_gutter_pt);
            v = esc(core::sheet_fit_name(m_book.fit)) + "\n" + g;
            v += m_book.creep_applied ? "\ncreep applied" : "\ncreep not applied";
        }
        m_sum_pre.set_markup(small(v));
    }

    // Print: what Export would do now, or why it can't.
    m_sum_print.set_markup(small(esc(m_print_note.get_text())));
}

void Shell::sync_signature_list() {  // helper: the sidebar list follows the scope
    m_syncing = true;
    const int sel = scope_signature();   // 0 = whole book = row 0
    if (auto* row = m_sig_list.get_row_at_index(sel)) m_sig_list.select_row(*row);
    else m_sig_list.unselect_all();
    m_syncing = false;
}

void Shell::refresh_targets() {  // helper: re-run the advisor and repaint it
    const int extent = static_cast<int>(m_extent_spin.get_value());
    const core::BindingMethod method = plan_binding();

    if (extent <= 0) {
        m_targets_label.set_markup(
            "<i>Open a PDF, or type an extent, to see which page counts land "
            "on a signature boundary.</i>");
        return;
    }

    // THE VERDICT FIRST, then where it could go. Scott's rule: check whether
    // the extent makes a whole number of gatherings, and if not, say which kind
    // of not it is -- a legitimate short gathering, or pages Quire would have
    // to invent. Only the second is a problem, and the target list below is the
    // answer to the second and not to the first.
    std::string verdict;
    core::ExtentReport report;
    if (core::assess_extent(extent, method, report)) {
        const char* colour = report.fit == core::ExtentFit::NeedsPadding
                                 ? "#b8860b"    // readable on light and dark
                                 : "#3a7d44";
        verdict = "<span foreground=\"" + std::string(colour) + "\"><b>" +
                  Glib::Markup::escape_text(core::extent_fit_name(report.fit)) +
                  "</b></span>  \u2014  " +
                  Glib::Markup::escape_text(report.describe()) + "\n\n";
        if (auto lg = log::get(log::Area::Plan))
            lg->info("extent: {}", report.describe());
    }

    const std::vector<core::PageTarget> targets =
        core::advise_targets(extent, method);

    if (targets.empty()) {
        m_targets_label.set_markup(
            verdict + "Nothing within a signature of here gathers cleanly under " +
            Glib::Markup::escape_text(core::binding_name(method)) + " binding.");
        return;
    }

    std::string out = verdict;
    if (report.exact())
        out += "Other extents that also gather exactly:\n";
    else
        out += "Extents that would gather exactly, and what each would cost:\n";
    for (const core::PageTarget& t : targets) {
        // The row Scott reads: extent, plan, distance. The uniform ones are
        // marked and not promoted -- a +1 mixed target still sorts above a +13
        // uniform one, because how much retracking an afternoon is worth is his
        // call and not the app's (core/TargetAdvisor.hpp).
        out += "<tt>";
        if (t.is_current())    out += "  \u2022 ";
        else if (t.delta > 0)  out += "  +" + std::to_string(t.delta) + " ";
        else                   out += "  " + std::to_string(t.delta) + " ";
        out += "</tt>";

        out += "<b>" + std::to_string(t.pages) + "</b>  ";
        out += Glib::Markup::escape_text(t.plan.summary());
        if (t.uniform) out += "  <i>(uniform)</i>";
        if (t.is_current()) out += "  \u2014 you are here";
        out += "\n";
    }

    core::PageTarget uniform;
    if (core::nearest_uniform_target(extent, method, uniform) &&
        !uniform.is_current()) {
        out += "\nNearest uniform gathering: <b>" +
               std::to_string(uniform.pages) + "</b> (" +
               Glib::Markup::escape_text(uniform.plan.summary()) + "), " +
               std::to_string(std::abs(uniform.delta)) +
               (std::abs(uniform.delta) == 1 ? " page " : " pages ") +
               (uniform.delta > 0 ? "longer." : "shorter.");
    }

    m_targets_label.set_markup(out);

    if (auto lg = log::get(log::Area::Plan))
        lg->info("advisor: {}pp {} -> {} target(s), nearest {}", extent,
                 core::binding_name(method), targets.size(),
                 targets.front().describe());
}

core::BindingMethod Shell::plan_binding() const {  // helper: the dropdown, decoded
    // Authored in enum order in build_plan_page(), so the index IS the method.
    // One decode, called by both consumers -- the preview's status line and the
    // advisor page -- so the two can never disagree about which binding they
    // are reporting.
    return m_binding_drop.get_selected() == 0 ? core::BindingMethod::Sewn
                                              : core::BindingMethod::Perfect;
}

// ─────────────────────────────────────────────────────────────────────────────
// s005 -- the imposition, and the surface that shows it.
// ─────────────────────────────────────────────────────────────────────────────

namespace {
// Two decimals of a point. A point is 1/72 in; the second decimal is a third of
// a micron of paper and is there so a number that is nearly the threshold reads
// as nearly the threshold rather than rounding to it. (70lb text at 16pp is
// 1.512pt against a 1.50pt line -- twelve thousandths over, and the report has
// to be able to SHOW that rather than print "1.5 vs 1.5".)
std::string pt(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
}
std::string inches_of(double v_pt) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v_pt / 72.0);
    return buf;
}
}  // namespace

const core::Paper* Shell::imposition_paper() const {  // helper: decode the stock dropdown
    const auto& stock = m_papers;   // s009: the live library
    const std::size_t i = m_stock_drop.get_selected();
    return i < stock.size() ? &stock[i] : nullptr;
}

const core::Press* Shell::imposition_press() const {  // helper: decode the press dropdown
    const auto& presses = m_presses;   // s009 chunk 3: the live library
    const std::size_t i = m_press_drop.get_selected();
    return i < presses.size() ? &presses[i] : nullptr;
}


// ─────────────────────────────────────────────────────────────────────────────
// s007 -- the project, in and out of the live UI (requirement 7).
//
// `snapshot_project` and `adopt_project` are a PAIR and they are adjacent, for
// the same reason core/Profiles keeps encode and decode in one file: a field
// added to one and forgotten in the other is a setting that silently stops
// surviving a save, and nothing fails to prove it.
// ─────────────────────────────────────────────────────────────────────────────

void Shell::snapshot_project(core::Project& p) const {  // helper: the live UI as a record
    p.plan    = m_plan;
    p.binding = plan_binding();

    // EMBEDDED, not referenced (core/Project.hpp). A copy of the stock and the
    // press as they stand, so this book stays described by what it was printed
    // on even after the tables are edited.
    if (const core::Paper* paper = imposition_paper()) p.paper = *paper;
    if (const core::Press* press = imposition_press()) p.press = *press;

    p.source_pages = m_pdf.is_open() ? m_pdf.pages() : 0;
    // The size the imposition was computed against -- taken from the SWEEP the
    // imposed view already ran, not measured again here, so the record and the
    // sheets on screen cannot disagree about the page.
    if (!m_book.empty()) {
        p.source_width_pt  = m_book.sheets.front().left.width_pt;
        p.source_height_pt = m_book.sheets.front().left.height_pt;
    }

    p.apply_creep        = true;
    p.creep_threshold_pt = core::kCreepThresholdPt;
}

void Shell::adopt_project(const core::Project& p) {  // helper: a record back into the UI
    // The binding decides which gathering sizes exist, so it decides the plan,
    // so it decides the imposition -- setting it re-runs all three through the
    // handler already wired to the dropdown. m_syncing is NOT set here: this is
    // a real change to what the app is showing and every surface should follow
    // it, which is exactly what the handler is for.
    m_binding_drop.set_selected(
        p.binding == core::BindingMethod::Perfect ? 1 : 0);

    // Stock and press are restored BY NAME against the live tables, because the
    // dropdowns can only offer what is in them. When the archived stock is no
    // longer in the table the dropdown is left alone and the project label says
    // so -- report, don't correct. The project keeps its own embedded copy
    // either way, so what the book WAS printed on is never lost to a table edit.
    const auto& stock = m_papers;   // s009: the live library
    for (std::size_t i = 0; i < stock.size(); ++i)
        if (stock[i].name == p.paper.name) { m_stock_drop.set_selected(i); break; }

    const auto& presses = m_presses;   // s009 chunk 3: the live library
    for (std::size_t i = 0; i < presses.size(); ++i)
        if (presses[i].name == p.press.name) { m_press_drop.set_selected(i); break; }
}

bool Shell::open_project_folder(const std::string& folder, bool report) {
    // helper: adopt a project folder
    //
    // Factored out of on_project_open at s008, when the command line became a
    // second caller. `report` is the one thing the two routes differ on: the
    // chooser can put an AlertDialog in front of a window Scott is already
    // looking at, while argv arrives before there is anywhere sensible to put
    // one and the log is the honest channel. So the DECISION is a parameter and
    // the BODY is shared -- the alternative was two copies that drift into
    // opening projects differently, which is the failure this whole file's
    // snapshot/adopt pairing exists to avoid.
    core::Project p;
    std::string error;
    if (!core::open_project(folder, p, error)) {
        if (auto lg = log::get(log::Area::Shell))
            lg->error("project-open: {}", error);
        if (report) {
            auto alert = Gtk::AlertDialog::create();
            alert->set_message("Not a Quire project folder");
            alert->set_detail(error);
            alert->show(*this);
        }
        return false;
    }

    m_project_folder = folder;
    m_project        = p;

    // The manuscript comes from the FOLDER. `resolve_source` may report it
    // recovered by name rather than found; that is a line in the project label,
    // not a reason to refuse to open the book.
    const auto L   = core::layout_for(folder, p);
    const auto loc = core::resolve_source(p, L.project_file);
    if (loc.found()) open_pdf(loc.path, false);

    // s009: the FOLDER is remembered, so reopening a recent project opens the
    // project -- its record, its stock and press -- and not a bare manuscript.
    note_recent(folder);

    adopt_project(p);
    sync_project_ui();
    return true;
}

// ── The command line's way in (s008) ─────────────────────────────────────────
// One path, and this decides what kind of thing it is, because argv carries no
// flag to tell it. Three cases and they are ordered by how sure each is:
//
//   a DIRECTORY            -> a project folder. Nothing else Quire opens is a
//                             directory, so this is unambiguous.
//   a file named           -> the project record itself. Scott may well tab-
//   `project.quire`           complete to the file rather than stop at the
//                             folder; taking its PARENT is a kindness that
//                             costs one line and cannot be wrong, because that
//                             filename means nothing else.
//   anything else          -> a manuscript, handed to open_pdf.
//
// The last case does NOT check the extension. poppler is the thing that knows
// whether a file is a PDF, it already reports failure through open_pdf, and a
// second opinion here would be a rule that says no to a valid file with the
// wrong suffix. Report, don't correct -- the same principle the calibration
// sheet is built on, applied to argv.
void Shell::reopen_last_project() {  // glue: a plain launch resumes the last project
    if (m_pdf.is_open() || !m_project_folder.empty()) return;   // something is open
    if (m_recents.empty()) return;
    const std::string& last = m_recents.front();
    std::error_code ec;
    if (!std::filesystem::is_directory(last, ec)) return;   // last was a PDF, or gone
    if (auto lg = log::get(log::Area::Shell))
        lg->info("launch: reopening the last project {}", last);
    open_path(last);
}

void Shell::open_path(const std::string& path) {  // glue: argv -> the right verb
    if (path.empty()) return;

    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        open_project_folder(path, false);
        return;
    }

    if (std::filesystem::path(path).filename().string()
            == core::kProjectFileName) {
        const std::string folder =
            std::filesystem::path(path).parent_path().string();
        open_project_folder(folder.empty() ? "." : folder, false);
        return;
    }

    open_pdf(path);
}

void Shell::sync_project_ui() {  // helper: title, project line, action sensitivity
    const bool open = project_open();

    // s008, Scott's model. NEW IS ALWAYS AVAILABLE: naming an empty folder
    // needs nothing open, and it was greyed on `m_pdf.is_open()` only because
    // New used to be the one verb that could create a project and therefore
    // had to demand a manuscript to copy. That is Save's job now.
    //
    // SAVE follows either half -- a project to write into, or a book to keep.
    // It was gated on `open` alone, which made it a row that NEVER enabled on
    // any path a first run could take: the only thing that set a project folder
    // was New, so until New had been used the verb named Save was dead and the
    // live row above it was named for starting something rather than keeping
    // it. "A greyed row states its precondition" only works when the
    // precondition is reachable and visible; that one stated a precondition
    // whose only remedy was a differently-named row, which reads as the feature
    // being absent.
    //
    // Close and Export still need a project, and Export still needs a book on
    // sheets -- those preconditions ARE reachable, and greying says so.
    if (m_act_project_new)    m_act_project_new->set_enabled(true);
    if (m_act_project_save)   m_act_project_save->set_enabled(open || m_pdf.is_open());
    if (m_act_project_close)  m_act_project_close->set_enabled(open);
    if (m_act_project_export) m_act_project_export->set_enabled(open && !m_book.empty());

    // s009: when Export is grey, the Print section says why, in the terms of
    // the step that ungreys it -- a greyed control must state a reachable
    // precondition (ARCHITECTURE).
    if (!m_pdf.is_open() && !open)
        m_print_note.set_text("Open a manuscript first (step 1).");
    else if (!open)
        m_print_note.set_text("Export writes into a project folder. Save project "
                              "makes one and copies the manuscript in.");
    else if (m_book.empty())
        m_print_note.set_text("Nothing is on sheets yet \u2014 the manuscript has "
                              "to gather into signatures first (step 1).");
    else
        m_print_note.set_text("Writes each signature as its own PDF into the "
                              "project\u2019s signatures/ folder.");
    sync_navigator_values();   // s009 3b: the Book and Print values follow the project

    if (!open) {
        set_title("Quire");
        m_project_label.set_markup(
            "<i>No project.</i> <b>New project</b> names a folder and lays out "
            "the structure \u2014 you can do that with nothing open. With a PDF "
            "open, <b>Save project</b> makes the folder and copies the "
            "manuscript into it in one step.");
        return;
    }

    set_title("Quire \u2014 " + m_project.title);

    const auto audit = core::audit_project(m_project_folder, m_project);

    std::string line = "<b>" + Glib::Markup::escape_text(m_project.title) +
                       "</b> \u2014 " + Glib::Markup::escape_text(audit.line());

    // The archive's own verdict, said plainly. `rebuildable` is the one that
    // matters two years from now: it means this folder alone can produce the
    // book again.
    line += audit.rebuildable()
                ? "\nThis folder can rebuild the book on its own."
                : "\n<b>This folder cannot rebuild the book.</b>";

    // Soft issues, reported and not fixed (core::Project::problems).
    for (const auto& issue : m_project.problems())
        line += "\n\u2014 " + Glib::Markup::escape_text(issue);

    // The archived plan against the one the app has derived from the open
    // document. A difference is a real fact -- the manuscript has grown, or the
    // binding was changed since -- and it is Scott's to resolve, not Quire's.
    if (!m_plan.empty() && !m_project.plan.empty() &&
        m_plan.summary() != m_project.plan.summary())
        line += "\n\u2014 the archived plan is " +
                Glib::Markup::escape_text(m_project.plan.summary()) +
                "; this document plans as " +
                Glib::Markup::escape_text(m_plan.summary());

    m_project_label.set_markup(line);
}

void Shell::rebuild_imposition() {  // helper: run core::impose and hand it to the view
    m_book = core::ImposedBook{};
    m_plan = core::SignaturePlan{};
    m_side = 0;
    m_source_sizes   = PdfDoc::SourceSizes::NoDocument;
    m_first_odd_page = 0;
    if (m_imposed_view) m_imposed_view->set_book(nullptr);

    if (!m_pdf.is_open()) { sync_imposed_ui(); return; }

    // THE SWEEP. `core::impose` takes ONE source page size for the whole book,
    // so a document whose pages disagree would be imposed as though they did
    // not -- and the first anyone would know is a misbound gathering. The view
    // has to ask for a size anyway; this is that ask, made honestly. The
    // imposition still runs on page 1's size, because refusing to draw would
    // tell Scott less than drawing and saying so.
    double sw = 0, sh = 0;
    m_source_sizes = m_pdf.page_size_sweep(sw, sh, m_first_odd_page);
    if (m_source_sizes == PdfDoc::SourceSizes::NoDocument || sw <= 0.0 || sh <= 0.0) {
        sync_imposed_ui();
        return;
    }

    // The plan comes from the SAME advisor call the preview's document line
    // uses, so the signature size Scott reads on one page is the signature size
    // the other page imposes. One fact, three surfaces.
    core::ExtentReport r;
    if (!core::assess_extent(m_pdf.pages(), plan_binding(), r)) {
        sync_imposed_ui();
        return;
    }
    const core::SignaturePlan plan = core::build_plan(r.plan.sizes, m_pdf.pages());
    m_plan = plan;              // kept: the scope dropdown labels itself from it

    const core::Paper* paper = imposition_paper();
    const core::Press* press = imposition_press();
    if (!paper || !press) { sync_imposed_ui(); return; }

    core::ImposeOptions opts;
    opts.source_width_pt  = sw;
    opts.source_height_pt = sh;
    m_book = core::impose(plan, *paper, *press, opts);

    if (m_imposed_view) {
        m_imposed_view->set_document(&m_pdf);
        m_imposed_view->set_book(&m_book);
    }

    // Land on the sheet carrying the page Scott is looking at. This is the
    // question ImposedBook::locate exists to answer, and it is the moment the
    // two numbering schemes become legible: go to page 2 in the strip, come
    // here, and it is the BACK of the sheet carrying page 15.
    int side = 0;
    bool is_left = false;
    if (m_book.locate(m_page, side, is_left)) m_side = side;

    rebuild_signature_list();

    if (auto lg = log::get(log::Area::Shell))
        lg->info("impose: {} -> {} sides, fit={}, min gutter {}pt, creep {}",
                 plan.summary(), m_book.side_count(),
                 core::sheet_fit_name(m_book.fit), pt(m_book.min_gutter_pt),
                 m_book.creep_applied ? "applied" : "not applied");

    sync_imposed_ui();
}

int Shell::scope_signature() const {  // helper: decode the scope dropdown
    // Entry 0 is ALWAYS the whole book, so scoping is never a mode Scott has to
    // find his way out of. Anything else is a 1-based signature number.
    const auto sel = m_sig_drop.get_selected();
    if (sel == GTK_INVALID_LIST_POSITION || sel == 0) return 0;
    const int sig = static_cast<int>(sel);
    return sig <= m_plan.signature_count() ? sig : 0;
}

bool Shell::scope_range(int& first, int& last) const {  // helper: the scoped span
    const int sig = scope_signature();
    if (sig <= 0) return false;
    const auto& g = m_plan.signatures[static_cast<std::size_t>(sig - 1)];
    first = g.start_page;
    // Clamp to what the DOCUMENT has. A final gathering runs past the last real
    // page when Quire padded it, and the strip can only show pages that exist
    // -- the invented slots are drawn in the imposed view, where they are drawn
    // as absence on purpose. Asking the strip for them would be asking for
    // thumbnails of pages nobody wrote.
    const int have = m_pdf.is_open() ? m_pdf.pages() : 0;
    last = std::min(g.last_page(), have);
    return last >= first;
}

void Shell::rebuild_signature_list() {  // helper: repaint the scope dropdown
    // Remember the selection by SIGNATURE NUMBER, not by row index: a re-plan
    // (different binding, different extent) can change how many rows there are,
    // and restoring row 7 of a shorter list would silently scope somewhere else.
    const int was = scope_signature();

    std::vector<Glib::ustring> rows;
    rows.push_back("All pages");
    for (int i = 0; i < m_plan.signature_count(); ++i) {
        const auto& g = m_plan.signatures[static_cast<std::size_t>(i)];
        std::string row = "Signature " + std::to_string(i + 1) + "  \u2014  pages " +
                          std::to_string(g.start_page) + "\u2013" +
                          std::to_string(g.last_page());
        // Name the padding on the row that carries it. A gathering whose tail
        // Quire invented is worth knowing about from the LIST, not on arrival.
        const int have = m_pdf.is_open() ? m_pdf.pages() : 0;
        if (have > 0 && g.last_page() > have)
            row += "  (" + std::to_string(g.last_page() - have) + " padding)";
        rows.push_back(row);
    }

    m_syncing = true;
    m_sig_drop.set_model(Gtk::StringList::create(rows));
    const int restore = (was >= 1 && was <= m_plan.signature_count()) ? was : 0;
    m_sig_drop.set_selected(static_cast<guint>(restore));
    m_syncing = false;

    m_sig_drop.set_sensitive(m_plan.signature_count() > 0);

    // s009: the same rows, as the Signatures section's list. Built from the
    // same vector so the two cannot disagree about what row N is.
    m_syncing = true;
    while (auto* r = m_sig_list.get_row_at_index(0)) m_sig_list.remove(*r);
    if (m_plan.signature_count() > 0) {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto* lbl = Gtk::make_managed<Gtk::Label>(
                i == 0 ? Glib::ustring("Whole book") : rows[i]);
            lbl->set_xalign(0.0f);
            lbl->set_ellipsize(Pango::EllipsizeMode::END);
            lbl->set_margin(4);
            m_sig_list.append(*lbl);
        }
    }
    m_syncing = false;
    sync_signature_list();
    sync_sidebar_status();
}

void Shell::sync_imposed_ui() {  // helper: sheet label, nav sensitivity, the report line
    // s007: the project line lives on this page and its export verb depends on
    // there being a book, so it follows the imposition rather than being
    // repainted by each handler that might have changed it.
    sync_project_ui();
    const bool have = !m_book.empty();

    m_sheet_prev.set_sensitive(have && m_side > 0);
    m_sheet_next.set_sensitive(have && m_side < m_book.side_count() - 1);
    m_sig_prev.set_sensitive(have);
    m_sig_next.set_sensitive(have);

    if (!have) {
        m_sheet_label.set_markup("<i>Nothing imposed.</i>");
        m_report_label.set_markup(
            m_pdf.is_open()
                ? "<i>This document does not gather into signatures under the "
                  "current binding, so there is nothing to lay on a sheet.</i>"
                : "<i>Open a PDF to see it imposed. This page shows one side of "
                  "one sheet as it will print \u2014 the fold down the middle, and "
                  "each slot labelled with the source page it carries.</i>");
        if (m_imposed_view) m_imposed_view->set_side(0);
        return;
    }

    m_side = std::clamp(m_side, 0, m_book.side_count() - 1);
    const core::ImposedSheet& sheet = m_book.sheets[static_cast<std::size_t>(m_side)];

    // Signature count is taken off the LAST side rather than held separately --
    // one fact, read where it lives.
    const int sig_count = m_book.sheets.back().signature_index + 1;
    m_sheet_label.set_markup(
        "<b>" + Glib::Markup::escape_text(sheet.label(sig_count)) + "</b>" +
        "   \u00b7   side " + std::to_string(m_side + 1) + " of " +
        std::to_string(m_book.side_count()));

    if (m_imposed_view) m_imposed_view->set_side(m_side);

    const core::Paper* paper = imposition_paper();
    const core::Press* press = imposition_press();

    // ── The report line, and it is honest ───────────────────────────────────
    // Every fact here is one the paper will make Scott care about. Nothing is
    // suppressed for reading nicely, and the thing that has never been measured
    // says so in those words.
    std::string out;

    // 1. The source pages, and whether asking for ONE size was even legitimate.
    const double src_w = sheet.left.width_pt, src_h = sheet.left.height_pt;
    out += "Source pages " + pt(src_w) + " \u00d7 " + pt(src_h) + " pt (" +
           inches_of(src_w) + " \u00d7 " + inches_of(src_h) + " in)";
    if (m_source_sizes == PdfDoc::SourceSizes::Mixed) {
        out += " \u2014 <b>but the pages are not all the same size.</b> Page " +
               std::to_string(m_first_odd_page) +
               " is the first that disagrees. The whole book is imposed on page "
               "1's size, which is a misbind waiting to happen: check the "
               "document before this goes on paper.";
    } else {
        out += " \u2014 all pages the same size.";
    }
    out += "\n";

    // 2. The sheet, the stock, and the fit verdict -- three states, and the
    //    middle one is Scott's normal case.
    out += "Sheet " + pt(sheet.width_pt) + " \u00d7 " + pt(sheet.height_pt) +
           " pt on " +
           Glib::Markup::escape_text(paper ? paper->name : "unknown stock") +
           " \u2014 <b>" +
           Glib::Markup::escape_text(core::sheet_fit_name(m_book.fit)) +
           "</b>";
    if (m_book.fit == core::SheetFit::Slack)
        out += " (" + pt(m_book.slack_x_pt) + " pt across, " +
               pt(m_book.slack_y_pt) + " pt up, per page).";
    else
        out += ".";
    out += "\n";

    // 3. Creep -- the value ALWAYS, and the verdict separately, so a shift that
    //    was computed and declined reads as a decision and not as a mystery.
    out += "Creep: ";
    if (!paper || !paper->has_caliper()) {
        out += "<b>not measurable</b> \u2014 this stock has no caliper recorded, "
               "so no push-out was computed.";
    } else {
        // The evidence for THIS gathering, from core/Creep -- the same call the
        // engine made, so the number on screen is the number that placed the
        // pages.
        core::Signature here;
        here.pages      = sheet.signature_pages;
        here.start_page = 1;
        const core::CreepReport cr = core::creep_for(here, *paper);
        out += "computed " + pt(cr.max_shift_pt) + " pt across " +
               std::to_string(sheet.sheets_in_signature) + " sheets, threshold " +
               pt(core::kCreepThresholdPt) + " pt \u2014 <b>" +
               (m_book.creep_applied ? "applied" : "not applied") + "</b>";
        if (m_book.creep_applied)
            out += ", largest shift on this book " + pt(m_book.max_creep_pt) + " pt.";
        else
            out += ".";
    }
    out += "\n";

    // 4. The gutter, signed. Negative means a page box crossed the fold, which
    //    on an exactly-filling sheet with creep on it WILL. Reported, never
    //    clamped -- and still open as a binder's call.
    out += "Closest approach to the fold: <b>" + pt(m_book.min_gutter_pt) +
           " pt</b>";
    if (m_book.min_gutter_pt < 0.0) {
        // NAME THE CAUSE. Two different things push a page box over the fold on
        // an exactly-filling sheet, and they are not the same decision: creep is
        // a compensation Quire chose to apply, the back offset is a registration
        // correction Scott measured off the press. Reporting the number without
        // saying which one moved it invites the wrong fix.
        const bool by_offset = press && press->duplex && !press->back_offset.is_zero();
        out += " \u2014 negative: at least one page box crosses the fold";
        if (m_book.creep_applied && by_offset)
            out += ", from creep compensation and the back registration offset "
                   "together.";
        else if (m_book.creep_applied)
            out += ". On an exactly-filling sheet that is what compensating creep "
                   "costs.";
        else if (by_offset)
            out += " \u2014 <b>and it is the back offset, not creep.</b> The whole "
                   "back side shifts " + pt(press->back_offset.dx_pt) +
                   " pt to register against the front, so on a sheet with no slack "
                   "one page moves that far over the fold and the other gains the "
                   "same gutter.";
        else
            out += ".";
        out += " Whether to accept it is yours, not the engine's.";
    } else {
        out += ".";
    }
    out += "\n";

    // 5. The duplex turn. Last, because it is the one that costs a whole
    //    gathering when it is wrong, and because Unknown is a real third state
    //    that must not be reported as though it had been checked.
    if (press) {
        out += Glib::Markup::escape_text(press->name) + ": ";
        if (!press->duplex) {
            out += "<b>not a duplex press</b> \u2014 back sides carry no "
                   "registration offset here.";
        } else {
            out += "front offset " + pt(press->front_offset.dx_pt) + ", " +
                   pt(press->front_offset.dy_pt) + " pt; back offset " +
                   pt(press->back_offset.dx_pt) + ", " +
                   pt(press->back_offset.dy_pt) + " pt; duplex back turn is <b>" +
                   Glib::Markup::escape_text(core::duplex_back_name(press->back_turn)) +
                   "</b>";
            if (press->back_turn == core::DuplexBack::Unknown)
                out += " \u2014 <b>never measured.</b> Laid out as aligned so there "
                       "is something to draw. If the press turns the sheet the "
                       "other way, every back side prints upside down.";
            else
                out += ".";
        }

        // 6. s009: the scale the export applies. Reported in the ratio's own
        //    terms, and an unmeasured press says it is exporting 1:1 because
        //    nobody measured it -- not that it measured true.
        out += "\nScale: ";
        if (press->scale.measured())
            out += "<b>" + Glib::Markup::escape_text(press->scale.describe()) +
                   "</b> \u2014 the export enlarges every side by that much about "
                   "the sheet centre, so print it at 100%.";
        else
            out += "<b>never measured</b> \u2014 exported 1:1. Print the "
                   "calibration sheet and measure its diagonal.";
    }

    m_report_label.set_markup(out);
}

}  // namespace quire
