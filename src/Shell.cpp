#include "Shell.hpp"
#include "AboutWindow.hpp"      // complete type for ~unique_ptr<AboutWindow> in ~Shell()
#include "ShortcutsDialog.hpp"  // ditto -- same singleton shape, same dtor requirement
#include "PageView.hpp"
#include "ThumbStrip.hpp"
#include "ImposedView.hpp"
#include "Log.hpp"

// Shell.cpp -- GLUE. The ctor and the ordered build_ui() pass live here; every
// other method body lives in a category file (see the index in Shell.hpp).

namespace quire {

Shell::Shell()
    : m_logo_button("shell.logo_button"),
      m_menu_button("shell.menu_button"),
      m_body("shell.body", Gtk::Orientation::HORIZONTAL),
      m_sidebar("shell.sidebar"),
      m_stack("shell.stack"),
      m_recents_page("shell.recents_page", Gtk::Orientation::VERTICAL),
      m_recents_scroll("shell.recents_scroll"),
      m_recents_list("shell.recents_list"),
      m_preview_page("preview.page", Gtk::Orientation::VERTICAL),
      m_doc_label("preview.doc_label"),
      m_page_label("preview.page_label"),
      m_prev_button("preview.prev_button"),
      m_next_button("preview.next_button"),
      m_plan_page("plan.page", Gtk::Orientation::VERTICAL),
      m_extent_spin("plan.extent_spin"),
      m_binding_drop("plan.binding_drop"),
      m_targets_label("plan.targets_label"),
      m_imposed_page("imposed.page", Gtk::Orientation::VERTICAL),
      m_sig_drop("imposed.sig_drop"),
      m_sig_scope_label("imposed.sig_scope_label"),
      m_stock_drop("imposed.stock_drop"),
      m_press_drop("imposed.press_drop"),
      m_sheet_label("imposed.sheet_label"),
      m_report_label("imposed.report_label"),
      m_sheet_prev("imposed.sheet_prev"),
      m_sheet_next("imposed.sheet_next"),
      m_sig_prev("imposed.sig_prev"),
      m_sig_next("imposed.sig_next") {
    set_name("shell.window");
}

Shell::~Shell() = default;

// The ordered pass Scott's Controller/MainWindow shape names: construct the
// shell, build the pages, bind actions + accelerators, load persisted state,
// paint. Each step is one call into a category file.
void Shell::build_ui() {
    build_shell();        // zone
    build_preview_page(); // zone -- req 1, 2: the first surface with a visual channel
    build_plan_page();    // zone -- the target advisor
    build_imposed_page(); // zone -- req 3: the sheet's view, the other half of s004
    build_pages();        // zone -- the inherited seed pages, after the real ones
    bind_actions();       // bindings

    // Load persisted recents (the UI resolves the XDG path -- the seam -- and
    // hands the core a plain string), then paint both surfaces.
    m_recents_file = recents_file();
    // m_recents filled by note_recent / load; load happens in bind_actions after
    // the action group exists so a click can route. Paint whatever's there.
    rebuild_recents_menu();
    rebuild_recents_page();
    sync_page_ui();       // the empty state is a state, and it gets painted too
    refresh_targets();
    rebuild_imposition();

    if (auto lg = log::get(log::Area::Shell))
        lg->info("ready -- {} widget(s) registered", 0);  // dump-registry shows the real count
}

}  // namespace quire
