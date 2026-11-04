#include "Shell.hpp"
#include "AboutWindow.hpp"      // complete type for ~unique_ptr<AboutWindow> in ~Shell()
#include "ShortcutsDialog.hpp"  // ditto -- same singleton shape, same dtor requirement
#include "StockEditor.hpp"      // ditto (s009)
#include "core/Profiles.hpp"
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
      m_stack("shell.stack"),
      m_mode_sheet("shell.mode_sheet"),
      m_mode_read("shell.mode_read"),
      m_sheet_tag("imposed.mode_tag"),
      m_read_tag("preview.mode_tag"),
      m_side_scroll("side.scroll"),
      m_side_box("side.box", Gtk::Orientation::VERTICAL),
      m_sec_book("side.book"),
      m_sec_paper("side.paper"),
      m_sec_cal("side.calibration"),
      m_sec_sigs("side.signatures"),
      m_sec_pre("side.preflight"),
      m_sec_print("side.print"),
      m_chip_book("side.book_chip"),
      m_chip_paper("side.paper_chip"),
      m_chip_cal("side.calibration_chip"),
      m_chip_sigs("side.signatures_chip"),
      m_cal_turn_label("side.calibration_turn"),
      m_print_note("side.print_note"),
      m_sig_list("side.signature_list"),
      m_sum_book("side.book_values"),
      m_sum_paper("side.paper_values"),
      m_sum_cal("side.calibration_values"),
      m_sum_pre("side.preflight_values"),
      m_sum_print("side.print_values"),
      m_press_detail("page.press_detail"),
      m_cal_scale_label("page.calibration_scale"),
      m_cal_print("page.calibration_print"),
      m_cal_print_status("page.calibration_print_status"),
      m_turn_upright("page.calibration_turn_upright"),
      m_turn_turned("page.calibration_turn_turned"),
      m_scale_true_label("page.calibration_scale_true"),
      m_scale_spin("page.calibration_scale_spin"),
      m_scale_record("page.calibration_scale_record"),
      m_scale_forget("page.calibration_scale_forget"),
      m_cal_check("page.calibration_check_print"),
      m_check_spin("page.calibration_check_spin"),
      m_check_compare("page.calibration_check_compare"),
      m_check_result("page.calibration_check_result"),
      m_cen_fx("page.centring_front_x"),
      m_cen_fy("page.centring_front_y"),
      m_cen_bx("page.centring_back_x"),
      m_cen_by("page.centring_back_y"),
      m_cen_record("page.centring_record"),
      m_chk_fx("page.check_front_x"),
      m_chk_fy("page.check_front_y"),
      m_chk_bx("page.check_back_x"),
      m_chk_by("page.check_back_y"),
      m_empty_page("shell.empty_page", Gtk::Orientation::VERTICAL),
      m_stock_detail("side.stock_detail"),
      m_stock_measure("side.stock_measure"),
      m_stock_edit("side.stock_edit"),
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
      m_sig_next("imposed.sig_next"),
      m_cal_button("imposed.cal_button"),
      // s007: the project line. Named like every other widget, so it appears
      // in the registry dump and the tree stays complete.
      m_project_label("imposed.project_label") {
    set_name("shell.window");
}

Shell::~Shell() = default;

// The ordered pass Scott's Controller/MainWindow shape names: construct the
// shell, build the pages, bind actions + accelerators, load persisted state,
// paint. Each step is one call into a category file.
void Shell::build_ui() {
    // s009: the stock library is LOADED before any zone reads it -- the stock
    // dropdown is filled from it. Absent or unparseable file -> the seed.
    m_papers_file = papers_file();
    m_papers      = core::load_papers(m_papers_file);
    // s009 chunk 3: the press library likewise. Nothing in the Shell reads
    // core::press_profiles() any more; it is the first-run seed.
    m_presses_file = presses_file();
    m_presses      = core::load_presses(m_presses_file);

    build_shell();        // zone
    build_preview_page(); // zone -- req 1, 2: the first surface with a visual channel
    build_plan_page();    // zone -- the target advisor
    build_imposed_page(); // zone -- req 3: the sheet's view, the other half of s004
    build_pages();        // zone -- the inherited seed pages, after the real ones
    build_empty_page();   // zone -- s009: what the window says with no book open
    build_section_pages();// zone -- s009 3b: the inputs, one page per section
    build_sidebar();      // zone -- s009: LAST; the navigator, values only

    // The recents PATH must exist before bind_actions loads from it. Until s009
    // it was resolved on the line AFTER the load, so every launch loaded from
    // an empty path, started with no recents, and the next open overwrote the
    // file with that one entry -- "the app doesn't remember" (Scott, s009).
    m_recents_file = recents_file();
    bind_actions();       // bindings -- loads the persisted recents

    // Paint both surfaces from what was loaded.
    // m_recents filled by note_recent / load; load happens in bind_actions after
    // the action group exists so a click can route. Paint whatever's there.
    rebuild_recents_menu();
    rebuild_recents_page();
    sync_page_ui();       // the empty state is a state, and it gets painted too
    refresh_targets();
    rebuild_imposition();
    sync_main_view();     // s009: which order is showing follows from the state
    sync_sidebar_status();

    if (auto lg = log::get(log::Area::Shell))
        lg->info("ready -- {} widget(s) registered", 0);  // dump-registry shows the real count
}

}  // namespace quire
