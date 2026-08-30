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
        rebuild_imposition();   // there is nothing to impose, and that is a state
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
    rebuild_imposition();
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
    // BOTH NUMBERINGS, ALWAYS. A page has two numbers -- where it sits in the
    // book and where it sits in its gathering -- and they disagree wildly. Show
    // one alone and it can be mistaken for the other; show both and neither
    // can. The gathering denominator is the gathering's FULL size even when its
    // tail is padding, because shrinking it would make the padding invisible at
    // exactly the moment it is worth seeing.
    std::string pos = "Page " + std::to_string(m_page) + " of " + std::to_string(n);
    const int sig = m_plan.signature_index_for(m_page);
    if (sig >= 0) {
        const auto& g = m_plan.signatures[static_cast<std::size_t>(sig)];
        pos += "  \u00b7  imposition " + std::to_string(m_page - g.start_page + 1) +
               " of " + std::to_string(g.pages) +
               "  (signature " + std::to_string(sig + 1) + ")";
    }
    m_page_label.set_text(pos);
    m_prev_button.set_sensitive(m_page > 1);
    m_next_button.set_sensitive(m_page < n);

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
    const auto& stock = core::paper_stock();
    const std::size_t i = m_stock_drop.get_selected();
    return i < stock.size() ? &stock[i] : nullptr;
}

const core::Press* Shell::imposition_press() const {  // helper: decode the press dropdown
    const auto& presses = core::press_profiles();
    const std::size_t i = m_press_drop.get_selected();
    return i < presses.size() ? &presses[i] : nullptr;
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
}

void Shell::sync_imposed_ui() {  // helper: sheet label, nav sensitivity, the report line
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
            out += "back offset " + pt(press->back_offset.dx_pt) + ", " +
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
    }

    m_report_label.set_markup(out);
}

}  // namespace quire
