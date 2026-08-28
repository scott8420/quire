#include "Shell.hpp"
#include "PageView.hpp"
#include "ThumbStrip.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"
#include "core/TargetAdvisor.hpp"

#include <gtkmm/label.h>
#include <giomm/menuitem.h>
#include <glibmm/markup.h>
#include <glibmm/miscutils.h>
#include <glibmm/variant.h>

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

    if (m_recents.empty()) {
        auto* empty = Gtk::make_managed<Gtk::Label>("(nothing remembered yet)");
        empty->set_xalign(0.0f);
        empty->set_margin(12);
        m_recents_list.append(*empty);
        return;
    }
    for (const auto& p : m_recents) {
        auto* lbl = Gtk::make_managed<Gtk::Label>(p);
        lbl->set_xalign(0.0f);
        lbl->set_margin(8);
        lbl->set_selectable(true);
        m_recents_list.append(*lbl);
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

void Shell::open_pdf(const std::string& path) {  // helper: load + wire every surface
    if (path.empty()) return;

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
        return;
    }

    m_page = 1;
    if (m_page_view)   m_page_view->set_document(&m_pdf);
    if (m_thumb_strip) m_thumb_strip->set_document(&m_pdf);

    note_recent(path);   // the recents list now carries the app's real data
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
}

void Shell::sync_page_ui() {  // helper: label, nav sensitivity, strip highlight
    const bool open = m_pdf.is_open();
    const int  n    = open ? m_pdf.pages() : 0;

    if (!open) {
        m_doc_label.set_markup("<i>No document open.</i>");
        m_page_label.set_text("");
        m_prev_button.set_sensitive(false);
        m_next_button.set_sensitive(false);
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
    m_page_label.set_text("Page " + std::to_string(m_page) + " of " +
                          std::to_string(n));
    m_prev_button.set_sensitive(m_page > 1);
    m_next_button.set_sensitive(m_page < n);

    if (m_page_view)   m_page_view->set_page(m_page);
    if (m_thumb_strip) m_thumb_strip->set_current(m_page);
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

}  // namespace quire
