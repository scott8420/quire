#include "Shell.hpp"
#include "CalSheetWriter.hpp"
#include "export/SignatureExport.hpp"
#include "AboutWindow.hpp"
#include "ShortcutsDialog.hpp"
#include "Log.hpp"
#include "Registry.hpp"
#include "ThumbStrip.hpp"
#include "core/Recents.hpp"

#include <gtkmm/alertdialog.h>
#include <gtkmm/filedialog.h>
#include <gtkmm/filefilter.h>
#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <giomm/liststore.h>

#include <algorithm>
#include <filesystem>

// Shell_handlers.cpp -- HANDLERS. Slot bodies: what a user action actually does.
// Each is small and single-concern; orchestration it shares lives in helpers.

namespace quire {

void Shell::on_open_pdf() {  // handler: file chooser -> open it
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open a PDF");

    auto pdfs = Gtk::FileFilter::create();
    pdfs->set_name("PDF documents");
    pdfs->add_mime_type("application/pdf");
    pdfs->add_suffix("pdf");
    auto filters = Gio::ListStore<Gtk::FileFilter>::create();
    filters->append(pdfs);
    dialog->set_filters(filters);
    dialog->set_default_filter(pdfs);

    dialog->open(*this,
        [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
            try {
                auto file = dialog->open_finish(result);
                if (!file) return;
                const std::string path = file->get_path();
                if (!path.empty()) open_pdf(path);
            } catch (const Glib::Error& e) {
                // Dismissal is not a failure and does not get an error banner.
                if (auto lg = log::get(log::Area::Shell))
                    lg->info("open-pdf: dialog dismissed ({})", e.what());
            }
        });
}

void Shell::on_page_step(int delta) {  // handler: relative page move
    // s009: the reading view is a SPREAD, so a step is a spread. Move from the
    // spread's left page; the odd page that results is the one the reader's
    // eye lands on, and page 1 (opposite the inside cover) is where the
    // backwards walk stops.
    const int left = (m_page % 2 == 0) ? m_page : m_page - 1;
    on_page_jump(std::max(1, left + 2 * delta));
}

void Shell::on_view_mode(bool reading) {  // handler: the Sheet / Reading toggle
    if (m_reading_mode == reading) return;
    m_reading_mode = reading;
    sync_main_view();
}

void Shell::on_page_jump(int page) {  // handler: absolute page move
    if (!m_pdf.is_open()) return;
    const int clamped = std::clamp(page, 1, m_pdf.pages());
    if (clamped == m_page) return;
    m_page = clamped;
    sync_page_ui();
}

void Shell::on_recent_open(const std::string& path) {  // handler: open a recent
    if (path.empty()) return;
    // A vanished file self-prunes; a live one opens and is promoted back to the
    // front. (open_pdf calls note_recent on success, so the promotion is not
    // duplicated here -- one path in, one place that records it.)
    if (!std::filesystem::exists(path)) {
        core::recents_remove(m_recents, path);
        core::save_recents(m_recents_file, m_recents);
        rebuild_recents_menu();
        rebuild_recents_page();
        if (auto lg = log::get(log::Area::Recents))
            lg->warn("open '{}': gone -- pruned", path);
        return;
    }
    if (auto lg = log::get(log::Area::Recents)) lg->info("open '{}'", path);
    open_pdf(path);      // which notes it, moving it to the front
}

void Shell::on_recent_clear() {  // handler: empty the recents list
    m_recents.clear();
    core::save_recents(m_recents_file, m_recents);
    rebuild_recents_menu();
    rebuild_recents_page();
}


// ─────────────────────────────────────────────────────────────────────────────
// s007 -- the project (requirement 7). Five verbs on a FOLDER.
//
// The folder is the archive (core/Project.hpp), so every one of these acts on a
// directory rather than on a file, and none of them spells the layout: the
// names inside come from `core::layout_for` and nowhere else.
// ─────────────────────────────────────────────────────────────────────────────

void Shell::on_project_new() {  // handler: create the folder structure, empty
    // s008, Scott's model: NEW MAKES AN EMPTY PROJECT. It needs no manuscript
    // and does not adopt one even when a PDF happens to be open -- "new" names
    // the folder and lays out the structure, and putting a book in it is Save's
    // job (see on_project_save). The two verbs were tangled before this:
    // New was the only thing that could create a folder, so it had to demand a
    // manuscript, which left it greyed on a fresh start and left Save greyed
    // forever behind it.
    name_new_project("Untitled book", std::string());
}

// ── Naming a folder that does not exist yet ──────────────────────────────────
// Shared by New (with no manuscript) and by Save's first-save path (with one),
// because the ONLY difference between them is whether a file gets copied in --
// and that difference is already a parameter of core::create_project. Two
// dialogs spelling the same flow is two places for the folder layout to drift.
//
// A save dialog rather than a folder chooser: what Scott is naming is a folder
// that does not exist, and a folder chooser can only offer ones that do.
void Shell::name_new_project(const std::string& suggested,
                             const std::string& manuscript) {
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title(manuscript.empty() ? "New project folder"
                                         : "Save project as\u2026");
    dialog->set_initial_name(suggested.empty() ? "Untitled book" : suggested);

    dialog->save(*this,
        [this, dialog, manuscript](const Glib::RefPtr<Gio::AsyncResult>& result) {
            std::string folder;
            try {
                auto file = dialog->save_finish(result);
                if (!file) return;
                folder = file->get_path();
            } catch (const Glib::Error& e) {
                if (auto lg = log::get(log::Area::Shell))
                    lg->info("project-new: dialog dismissed ({})", e.what());
                return;
            }
            if (folder.empty()) return;

            core::Project p;
            snapshot_project(p);
            p.created_on  = calsheet::today_iso();
            p.modified_on = p.created_on;
            p.title       = std::filesystem::path(folder).filename().string();

            std::string error;
            if (!core::create_project(folder, p, manuscript, error)) {
                if (auto lg = log::get(log::Area::Shell))
                    lg->error("project-new: {}", error);
                auto alert = Gtk::AlertDialog::create();
                alert->set_message("Could not create the project");
                alert->set_detail(error);
                alert->show(*this);
                return;
            }

            m_project_folder = folder;
            m_project        = p;
            if (auto lg = log::get(log::Area::Shell))
                lg->info("project-new: created {}{}", folder,
                         manuscript.empty() ? " (empty)" : " with manuscript");

            // With a manuscript copied in, the app now reads the COPY, not the
            // file Scott opened. Anything else and the first edit to the
            // original would silently change what the archive appears to hold.
            if (!p.source_pdf.empty()) {
                const auto L = core::layout_for(m_project_folder, m_project);
                open_pdf(L.manuscript);
            }
            sync_project_ui();
        });
}

void Shell::on_project_open() {  // handler: open a project folder
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open a project folder");

    dialog->select_folder(*this,
        [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
            std::string folder;
            try {
                auto file = dialog->select_folder_finish(result);
                if (!file) return;
                folder = file->get_path();
            } catch (const Glib::Error& e) {
                if (auto lg = log::get(log::Area::Shell))
                    lg->info("project-open: dialog dismissed ({})", e.what());
                return;
            }
            if (folder.empty()) return;
            open_project_folder(folder, true);
        });
}

void Shell::on_project_save() {  // handler: write the record back
    // s008, Scott's model. Save has three jobs and they are one verb because
    // from where he is standing they are one act -- "keep what I have":
    //
    //   no project, a PDF open      -> name a folder and create it WITH the
    //                                  manuscript copied in (first save)
    //   a project with no book yet  -> adopt the open PDF into it, then write
    //                                  the record (the New-then-open order)
    //   a project with its book     -> write the record
    //
    // The guard that used to sit here returned silently when there was no
    // project. That was correct while the action could not be reached in this
    // state and became a swallowed keystroke the moment it could.
    if (!project_open()) {
        if (!m_pdf.is_open()) return;   // nothing open to save; the row is greyed
        const std::string stem =
            std::filesystem::path(m_pdf.path()).stem().string();
        name_new_project(stem, m_pdf.path());
        return;
    }

    // The project exists but has never been given a book, and one is open now.
    // Copy it in before the record is written, so `source_pdf` and the file it
    // names land in the same save rather than a record pointing at a manuscript
    // that arrives on the next one.
    if (m_project.source_pdf.empty() && m_pdf.is_open()) {
        std::string adopt_error;
        if (!core::adopt_manuscript(m_project_folder, m_project,
                                    m_pdf.path(), adopt_error)) {
            if (auto lg = log::get(log::Area::Shell))
                lg->error("project-save: {}", adopt_error);
            auto alert = Gtk::AlertDialog::create();
            alert->set_message("Could not put the manuscript in the project");
            alert->set_detail(adopt_error);
            alert->show(*this);
            return;
        }
        if (auto lg = log::get(log::Area::Shell))
            lg->info("project-save: adopted {} into {}",
                     m_project.source_pdf, m_project_folder);
        // Read the COPY from here on, for the same reason a new project does.
        const auto L = core::layout_for(m_project_folder, m_project);
        open_pdf(L.manuscript);
    }

    core::Project p = m_project;   // keep title, created_on, provenance
    snapshot_project(p);
    // `snapshot_project` reads the live UI, which does not know the manuscript
    // filename inside the folder -- that is a fact about the archive and it
    // stays where create_project put it.
    p.source_pdf    = m_project.source_pdf;
    p.source_origin = m_project.source_origin;
    p.title         = m_project.title;
    p.created_on    = m_project.created_on;
    p.modified_on   = calsheet::today_iso();

    const auto L = core::layout_for(m_project_folder, p);
    std::string error;
    if (!core::save_project(L.project_file, p, error)) {
        if (auto lg = log::get(log::Area::Shell))
            lg->error("project-save: {}", error);
        auto alert = Gtk::AlertDialog::create();
        alert->set_message("Could not save the project");
        alert->set_detail(error);
        alert->show(*this);
        return;
    }
    m_project = p;
    if (auto lg = log::get(log::Area::Shell))
        lg->info("project-save: wrote {}", L.project_file);
    sync_project_ui();
}

void Shell::on_project_export() {  // handler: the signatures, into the folder (req 6)
    if (!project_open() || m_book.empty()) return;

    const auto L   = core::layout_for(m_project_folder, m_project);
    const auto loc = core::resolve_source(m_project, L.project_file);
    if (!loc.found()) {
        auto alert = Gtk::AlertDialog::create();
        alert->set_message("The manuscript is missing from this project");
        alert->set_detail("Quire copies the PDF into the project folder so the "
                          "archive is self-contained. Without it there are no "
                          "pages to place.");
        alert->show(*this);
        return;
    }

    exporter::ExportOptions opt;
    opt.source_pdf = loc.path;
    opt.out_dir    = L.signatures_dir;
    opt.basename   = m_project.basename;

    const auto res = exporter::export_signatures(m_book, opt);
    if (!res.ok) {
        if (auto lg = log::get(log::Area::Shell))
            lg->error("project-export: {}", res.error);
        auto alert = Gtk::AlertDialog::create();
        alert->set_message("Could not export the signatures");
        alert->set_detail(res.error);
        alert->show(*this);
        return;
    }
    if (auto lg = log::get(log::Area::Shell))
        lg->info("project-export: {} -> {}", res.summary(), L.signatures_dir);

    // The source box, measured off the file at export time rather than trusted
    // from the sweep. If it disagrees with what was imposed, every placement in
    // the book was computed against a page that is not the page being placed --
    // reported, never corrected.
    if (res.source_box_varies)
        if (auto lg = log::get(log::Area::Shell))
            lg->warn("project-export: the manuscript's pages are not all one size");

    sync_project_ui();
}

void Shell::on_project_close() {  // handler: put the book down
    if (!project_open()) return;
    if (auto lg = log::get(log::Area::Shell))
        lg->info("project-close: {}", m_project_folder);
    m_project_folder.clear();
    m_project = core::Project{};
    // The DOCUMENT stays open, deliberately. A PDF was openable long before
    // Quire could archive one, and the project is an association on top of it
    // rather than the thing that made it readable. Closing the book too would
    // make one verb do two jobs, and Scott would have no way to ask for only
    // the first.
    sync_project_ui();
}

void Shell::on_dump_registry() {  // handler: print the live widget tree
    // The debuggability payoff, on demand. Same call works from a gdb prompt.
    registry::dump();
}

void Shell::on_shortcuts() {  // handler: open the keyboard reference
    // Same lifetime stone as About: build once, re-present. The window's CONTENT
    // is not written here -- it renders by walking core::shortcut_registry(),
    // the same list bind_accelerators() wires from, so the two can't drift.
    if (!m_shortcuts) m_shortcuts = std::make_unique<ShortcutsDialog>();
    m_shortcuts->show(*this);
}

void Shell::on_about() {  // handler: open the About window (dialog-lifetime exemplar)
    // Lazily build once, then re-present. Hide-on-close singleton (CANON:
    // "Lifetime shape is design") -- the X hides it, so one instance lives for
    // the session and its named children never re-register.
    if (!m_about) m_about = std::make_unique<AboutWindow>(*this);
    m_about->present();
}

void Shell::on_sheet_step(int delta) {  // handler: relative printed-SIDE move
    if (m_book.empty()) return;
    int lo = 0, hi = m_book.side_count() - 1;

    // Under a scope, stepping stops at the gathering's ends. Walking silently
    // out of the gathering the dropdown says you are reviewing would be the
    // surface disagreeing with the control above it -- and the buttons going
    // insensitive at the ends is the only way to SEE that the scope is real.
    const int sig = scope_signature();
    if (sig > 0) {
        bool found = false;
        for (int i = 0; i < m_book.side_count(); ++i) {
            if (m_book.sheets[static_cast<std::size_t>(i)].signature_index != sig - 1)
                continue;
            if (!found) { lo = i; found = true; }
            hi = i;
        }
    }

    const int next = std::clamp(m_side + delta, lo, hi);
    if (next == m_side) return;
    m_side = next;
    sync_imposed_ui();
}

// ── The arrow keys ───────────────────────────────────────────────────────────
// Wired in Shell_bindings.cpp, and that file carries the argument for why this
// is a controller rather than an accelerator. This half carries the other
// decision: WHICH surface the arrows move.
//
// They move the surface you are looking at. On the preview page they step the
// PAGE; on the imposed page they step the printed SIDE. One key, two meanings,
// decided by the visible stack child -- because the alternative is worse than
// inconsistent, it is invisible: pressing Left on the imposed page and having
// the preview's page number change behind it is a side effect with no surface
// to show it on. Any other page (the advisor, recents, the registry) declines
// and lets the arrows do whatever that page's widgets do with them.
bool Shell::on_navigation_key(guint keyval, guint /*keycode*/,
                              Gdk::ModifierType state) {
    // Yield to a caret. Capture phase means we see the key before the focused
    // widget, which is only safe because of this line: an Editable with focus
    // is someone typing, and the extent spin's inner Gtk::Text is an Editable.
    if (auto* focused = get_focus())
        if (dynamic_cast<Gtk::Editable*>(focused)) return false;

    // Alt alone is ours (first/last). Anything else modified belongs to someone
    // else -- Ctrl+Home/End are already the accelerators for the same two
    // jumps, and claiming Ctrl+Left here would shadow a text verb we don't own.
    const auto others = Gdk::ModifierType::CONTROL_MASK |
                        Gdk::ModifierType::SHIFT_MASK |
                        Gdk::ModifierType::SUPER_MASK;
    if ((state & others) != Gdk::ModifierType(0)) return false;
    const bool alt = (state & Gdk::ModifierType::ALT_MASK) ==
                     Gdk::ModifierType::ALT_MASK;

    int dir = 0;
    if      (keyval == GDK_KEY_Left)  dir = -1;
    else if (keyval == GDK_KEY_Right) dir = +1;
    else return false;

    const Glib::ustring surface = m_stack.get_visible_child_name();

    if (surface == "preview") {
        if (!m_pdf.is_open()) return false;   // nothing open: not our key
        if (alt) on_page_jump(dir < 0 ? 1 : m_pdf.pages());
        else     on_page_step(dir);
        return true;
    }

    if (surface == "imposed") {
        if (m_book.empty()) return false;
        // Alt+arrow is a step long enough to hit the wall. on_sheet_step clamps
        // to the SCOPE's ends, so under a signature scope this lands on that
        // gathering's first or last side rather than the book's -- which is the
        // same promise the prev/next buttons make when they go insensitive.
        if (alt) on_sheet_step(dir * m_book.side_count());
        else     on_sheet_step(dir);
        return true;
    }

    return false;
}

// ── The calibration sheet ────────────────────────────────────────────────────
// Requirement 5, and the half of s006 that got designed and not built.
//
// It needs no open document, which is the point: the sheet checks the MACHINE,
// and it is printed BEFORE a run. It does need a stock and a press -- the stock
// because the sheet is that sheet's size and the crease is at that sheet's
// centre, the press because the reading has to be filed against the cartridge
// that produced it.
//
// A save dialog rather than a fixed path. Scott chooses where it goes, and the
// place it goes is then the place he knows to look, which is cheaper than any
// message this window could show him afterwards.
void Shell::on_cal_sheet() {  // handler: write the calibration sheet PDF
    const core::Paper* paper = imposition_paper();
    const core::Press* press = imposition_press();
    if (!paper || !press) {
        if (auto lg = log::get(log::Area::Shell))
            lg->warn("cal-sheet: no stock or press selected");
        return;
    }

    const auto spec = core::calibration_spec_for(*paper, *press,
                                                 calsheet::today_iso());

    // Both sides for a duplex press, front alone otherwise. The back is what
    // makes the sheet answer the two questions that matter -- how far the back
    // lands from the front, and whether the machine turns the sheet the way the
    // imposition assumes -- so a press that cannot duplex gets the half of the
    // instrument it can actually use rather than a page to hand-feed.
    std::vector<core::CalibrationDrawing> sides{
        core::build_calibration_sheet(spec, core::SheetSide::Front)};
    if (press->duplex)
        sides.push_back(core::build_calibration_sheet(spec, core::SheetSide::Back));

    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Save the registration check sheet");
    dialog->set_initial_name("quire-registration-" + calsheet::today_iso() + ".pdf");

    auto pdfs = Gtk::FileFilter::create();
    pdfs->set_name("PDF documents");
    pdfs->add_mime_type("application/pdf");
    pdfs->add_suffix("pdf");
    auto filters = Gio::ListStore<Gtk::FileFilter>::create();
    filters->append(pdfs);
    dialog->set_filters(filters);
    dialog->set_default_filter(pdfs);

    dialog->save(*this,
        [this, dialog, sides](const Glib::RefPtr<Gio::AsyncResult>& result) {
            std::string path;
            try {
                auto file = dialog->save_finish(result);
                if (!file) return;
                path = file->get_path();
            } catch (const Glib::Error& e) {
                // Dismissal is not a failure -- same as on_open_pdf.
                if (auto lg = log::get(log::Area::Shell))
                    lg->info("cal-sheet: dialog dismissed ({})", e.what());
                return;
            }
            if (path.empty()) return;

            std::string error;
            if (calsheet::write_pdf(sides, path, error)) {
                if (auto lg = log::get(log::Area::Shell))
                    lg->info("cal-sheet: wrote {} ({} side(s))", path, sides.size());
                return;
            }
            // A write that failed is the one case worth interrupting for: the
            // file Scott is about to go and print is not there.
            if (auto lg = log::get(log::Area::Shell))
                lg->error("cal-sheet: {}", error);
            auto alert = Gtk::AlertDialog::create();
            alert->set_message("Could not write the registration check sheet");
            alert->set_detail(error);
            alert->show(*this);
        });
}

void Shell::on_signature_scope() {  // handler: the scope dropdown changed
    // Restored at s007. A lost newline had folded this guard into the category
    // comment above it, so it was TEXT rather than code -- the file compiled,
    // the selftest could not see it (Shell is out of the harness's reach), and
    // every programmatic write to the scope dropdown re-ran the handler as
    // though Scott had chosen a gathering. Exactly the failure mode the
    // "a green build is the trace channel and nothing more" rule names.
    if (m_syncing) return;          // programmatic write, not user intent

    int first = 0, last = 0;
    if (scope_range(first, last)) {
        if (m_thumb_strip) m_thumb_strip->set_range(first, last);
        // Land on the gathering's first side, so choosing a signature takes you
        // to its sheet 1 front rather than leaving you wherever you were.
        const int sig = scope_signature();
        for (int i = 0; i < m_book.side_count(); ++i) {
            if (m_book.sheets[static_cast<std::size_t>(i)].signature_index == sig - 1) {
                m_side = i;
                break;
            }
        }
    } else {
        if (m_thumb_strip) m_thumb_strip->set_range(0, 0);   // the whole book
    }
    sync_imposed_ui();
    sync_page_ui();
    sync_signature_list();
}

void Shell::on_signature_step(int delta) {  // handler: jump a whole gathering
    // A gathering, not a fixed number of sides: signatures are not all the same
    // size (that is the whole point of the plan being a LIST), so "next
    // signature" is found by walking, not by arithmetic.
    if (m_book.empty()) return;
    const int here = m_book.sheets[static_cast<std::size_t>(m_side)].signature_index;
    const int want = here + (delta >= 0 ? 1 : -1);
    if (want < 0) { m_side = 0; sync_imposed_ui(); return; }

    for (std::size_t i = 0; i < m_book.sheets.size(); ++i) {
        if (m_book.sheets[i].signature_index == want) {
            m_side = static_cast<int>(i);   // the FIRST side of it: sheet 1, front
            sync_imposed_ui();
            return;
        }
    }
    // Past the last gathering (or before the first): land on the near end
    // rather than refusing, so the button never feels dead at a boundary.
    if (delta >= 0) {
        for (std::size_t i = m_book.sheets.size(); i-- > 0;) {
            if (m_book.sheets[i].signature_index == here) {
                m_side = static_cast<int>(i);
                break;
            }
        }
    } else {
        m_side = 0;
    }
    sync_imposed_ui();
}

void Shell::on_imposition_inputs() {  // handler: stock/press changed -> re-impose
    // The page Scott is looking at survives the change; the sheet it is on may
    // not, so the imposition is rebuilt and then re-located onto the page.
    rebuild_imposition();
    sync_sidebar_status();
}

}  // namespace quire
