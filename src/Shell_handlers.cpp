#include "Shell.hpp"
#include "AboutWindow.hpp"
#include "ShortcutsDialog.hpp"
#include "Log.hpp"
#include "Registry.hpp"
#include "ThumbStrip.hpp"
#include "core/Recents.hpp"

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
    on_page_jump(m_page + delta);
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

void Shell::on_signature_scope() {  // handler: the scope dropdown changed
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
}

}  // namespace quire
