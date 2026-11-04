#include "Shell.hpp"
#include "Log.hpp"

#include <gtkmm/adjustment.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/stringlist.h>
#include <glibmm/markup.h>
#include <gtkmm/paned.h>
#include <gtkmm/separator.h>
#include <gtkmm/expander.h>

#include "PageView.hpp"
#include "ThumbStrip.hpp"
#include "ImposedView.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"
#include "core/Binding.hpp"

// Shell_zones.cpp -- ZONES. Construction of the named regions: the window frame
// and header, the sidebar+stack body, the pattern pages, and the menu model.

namespace quire {

void Shell::build_shell() {  // zone: window + sidebar + stack
    set_title("Quire");
    set_default_size(1200, 800);

    auto header = Gtk::make_managed<Gtk::HeaderBar>();

    // Brand logo at the start: a frameless button whose icon is a symbolic
    // resource resolved from the compiled-in bundle (App registers it), so this
    // one button exercises the resource pipeline. Click opens the About window
    // (the dialog-lifetime exemplar).
    m_logo_button.set_icon_name("quire-logo-symbolic");
    m_logo_button.set_has_frame(false);
    m_logo_button.set_tooltip_text("About Quire");
    m_logo_button.set_action_name("win.about");
    header->pack_start(m_logo_button);

    m_menu_button.set_icon_name("open-menu-symbolic");
    m_menu_button.set_menu_model(build_menu());
    header->pack_end(m_menu_button);

    // s009: the view toggle, centred where a document app keeps its view
    // switch. Two grouped toggles in a "linked" box read as one control with
    // two states, which is what it is.
    m_mode_sheet.set_label("Sheet order");
    m_mode_sheet.set_tooltip_text("The paper as it prints: each side of each sheet");
    m_mode_read.set_label("Reading order");
    m_mode_read.set_tooltip_text("The book as it opens: facing pages");
    m_mode_read.set_group(m_mode_sheet);
    m_mode_sheet.set_active(true);
    auto* toggle = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 0);
    toggle->add_css_class("linked");
    toggle->append(m_mode_sheet);
    toggle->append(m_mode_read);
    header->set_title_widget(*toggle);
    set_titlebar(*header);

    m_stack.set_hexpand(true);
    m_stack.set_vexpand(true);
    m_stack.set_transition_type(Gtk::StackTransitionType::CROSSFADE);

    // Sidebar | main view, in a Paned so the sidebar can be widened when a
    // stock name is long. The sidebar itself is filled by build_sidebar().
    m_side_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_side_scroll.set_child(m_side_box);
    m_side_scroll.set_size_request(300, -1);
    m_side_box.add_css_class("view");   // a panel ground, distinct from the paper's

    auto* paned = Gtk::make_managed<Gtk::Paned>(Gtk::Orientation::HORIZONTAL);
    paned->set_start_child(m_side_scroll);
    paned->set_end_child(m_stack);
    paned->set_resize_start_child(false);
    paned->set_shrink_start_child(false);
    paned->set_position(340);

    m_body.append(*paned);
    paned->set_hexpand(true);
    set_child(m_body);
}

void Shell::build_preview_page() {  // zone: PDF review + thumbnail strip (req 1, 2)
    // Requirements 1 and 2 on one page, because they are one act: you look at a
    // page, and you find the next page to look at. Splitting them across two
    // stack pages would make navigating the book a navigation problem.
    auto* bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    bar->set_margin(12);

    m_prev_button.set_icon_name("go-previous-symbolic");
    m_prev_button.set_tooltip_text("Previous page");
    m_prev_button.set_action_name("win.page-prev");
    m_next_button.set_icon_name("go-next-symbolic");
    m_next_button.set_tooltip_text("Next page");
    m_next_button.set_action_name("win.page-next");

    m_page_label.set_width_chars(16);

    // The document line carries the EXTENT next to the filename, because the
    // extent is the number the whole rest of the app turns on -- it picks the
    // signature plan, and it is the number Scott's copyfitting is aimed at.
    m_doc_label.set_xalign(0.0f);
    m_doc_label.set_hexpand(true);
    m_doc_label.set_ellipsize(Pango::EllipsizeMode::MIDDLE);

    // s009: the document line moved to the Book section. The bar keeps the
    // MODE, named in words, so a toggled view can never be mistaken for the
    // other numbering (the reason s005 kept these as separate surfaces).
    m_read_tag.set_markup("<b>Reading order</b> \u00b7 as the book opens");
    m_read_tag.set_xalign(0.0f);
    m_read_tag.set_hexpand(true);
    bar->append(m_read_tag);
    bar->append(m_prev_button);
    bar->append(m_page_label);
    bar->append(m_next_button);

    m_page_view   = Gtk::make_managed<PageView>();
    m_thumb_strip = Gtk::make_managed<ThumbStrip>();

    // The strip requests a page; the Shell decides and tells both surfaces.
    // The strip never sets the page itself -- if it did, the page view and the
    // strip would each hold an opinion about "the current page" and the bug
    // would be that they were both right.
    m_thumb_strip->signal_page_chosen().connect(
        sigc::mem_fun(*this, &Shell::on_page_jump));

    m_preview_page.append(*bar);
    m_preview_page.append(*m_page_view);
    m_preview_page.append(*m_thumb_strip);
    m_page_view->set_spread(true);   // s009: reading order shows facing pages
    m_stack.add(m_preview_page, "preview", "Reading order");
}

void Shell::build_plan_page() {  // zone: the target advisor
    // s009: no longer a stack page. Its controls sit in the Book section,
    // because the extent and the binding ARE the book's setup -- the layout
    // program's New Document -- and the advice folds away under them.
    m_plan_page.set_spacing(8);

    auto* controls = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);

    auto* extent_lbl = Gtk::make_managed<Gtk::Label>("Extent:");
    // Adjustment, not a bare entry: an extent is a positive integer and the
    // widget should say so. It seeds itself from the open PDF and stops
    // following it the moment Scott types his own number -- he is usually
    // asking about a count he can see in LibreOffice, not one Quire has.
    m_extent_spin.set_adjustment(Gtk::Adjustment::create(0.0, 0.0, 20000.0, 1.0, 16.0));
    m_extent_spin.set_numeric(true);
    m_extent_spin.set_width_chars(6);

    auto* binding_lbl = Gtk::make_managed<Gtk::Label>("Binding:");
    // Authored in the same order as the enum, so the index IS the method and
    // there is no lookup table to fall out of step with core::BindingMethod.
    const std::vector<Glib::ustring> method_names = {
        core::binding_name(core::BindingMethod::Sewn),
        core::binding_name(core::BindingMethod::Perfect),
    };
    m_binding_drop.set_model(Gtk::StringList::create(method_names));
    m_binding_drop.set_selected(0);

    controls->append(*extent_lbl);
    controls->append(m_extent_spin);
    controls->append(*binding_lbl);
    controls->append(m_binding_drop);
    m_plan_page.append(*controls);

    m_targets_label.set_wrap(true);
    m_targets_label.set_xalign(0.0f);
    m_targets_label.set_yalign(0.0f);
    m_targets_label.set_max_width_chars(40);
    auto* advice = Gtk::make_managed<Gtk::Expander>("Extents that gather clean");
    advice->set_child(m_targets_label);
    m_plan_page.append(*advice);
}

void Shell::build_imposed_page() {  // zone: the imposed sheets (req 3)
    // Requirement 3, and the half of s004 that did not land. This is the
    // SHEET's view. s005 kept it a separate surface from the book's view
    // because the two number the same paper differently; s009 puts them under
    // one header toggle at Scott's call, and keeps the promise by naming the
    // mode in words on this page's own bar (m_sheet_tag).
    auto* bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    bar->set_margin(12);

    // Stock and press are the imposition's two remembered inputs. These are
    // SELECTORS over the seeded profiles, not the editor -- paper/press editing
    // and the calibration print are s006. They are here because the alternative
    // is a hidden constant, and the report line below has to be able to say
    // which paper it is reporting about.
    // s009: both now live in the Paper & Press section of the sidebar.
    std::vector<Glib::ustring> stock_names;
    for (const auto& p : core::paper_stock()) stock_names.push_back(p.name);
    m_stock_drop.set_model(Gtk::StringList::create(stock_names));
    m_stock_drop.set_selected(0);

    std::vector<Glib::ustring> press_names;
    for (const auto& p : core::press_profiles()) press_names.push_back(p.name);
    m_press_drop.set_model(Gtk::StringList::create(press_names));
    m_press_drop.set_selected(0);

    // s007: the calibration sheet, next to the press it is a reading of. It is
    // enabled with no document open, deliberately -- the sheet is a check on
    // the MACHINE, and needing a manuscript loaded to print one would make the
    // instrument depend on the thing it is supposed to be checked before.
    {   // s009: labelled, not icon-only -- the bare icon was not findable.
        auto* cal_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        cal_box->append(*Gtk::make_managed<Gtk::Image>(Glib::ustring("document-print-symbolic")));
        cal_box->append(*Gtk::make_managed<Gtk::Label>("Save calibration sheet\u2026"));
        m_cal_button.set_child(*cal_box);
    }
    m_cal_button.set_tooltip_text("Save a registration check sheet\u2026");
    m_cal_button.set_action_name("win.cal-sheet");

    // Navigation is by SIGNATURE and by SHEET SIDE. Not by page: a page is not
    // a thing this surface shows one of, and offering page navigation here
    // would invite the two numbering schemes to be confused for each other.
    m_sig_prev.set_icon_name("go-first-symbolic");
    m_sig_prev.set_tooltip_text("Previous signature");
    m_sig_prev.set_action_name("win.sig-prev");
    m_sheet_prev.set_icon_name("go-previous-symbolic");
    m_sheet_prev.set_tooltip_text("Previous sheet side");
    m_sheet_prev.set_action_name("win.sheet-prev");
    m_sheet_next.set_icon_name("go-next-symbolic");
    m_sheet_next.set_tooltip_text("Next sheet side");
    m_sheet_next.set_action_name("win.sheet-next");
    m_sig_next.set_icon_name("go-last-symbolic");
    m_sig_next.set_tooltip_text("Next signature");
    m_sig_next.set_action_name("win.sig-next");

    m_sheet_label.set_xalign(0.0f);
    m_sheet_label.set_hexpand(true);
    m_sheet_label.set_ellipsize(Pango::EllipsizeMode::MIDDLE);

    // s006: THE SCOPE, above the movement. The dropdown says which gathering is
    // under review; the buttons below move within it. Reading order matches the
    // control relationship, and the prev/next pair going insensitive at the
    // gathering's ends is how Scott can see the scope is real rather than
    // decorative.
    m_sig_scope_label.set_text("Reviewing:");
    m_sig_drop.set_model(Gtk::StringList::create(
        std::vector<Glib::ustring>{"All pages"}));
    m_sig_drop.set_selected(0);
    m_sig_drop.set_sensitive(false);          // nothing planned yet
    m_sig_drop.set_hexpand(false);

    // s009: the dropdown is no longer SHOWN -- the Signatures section's list
    // drives it -- but it stays the one record of the scope, so every helper
    // that reads it is unchanged. It is parented nowhere on purpose.

    m_sheet_tag.set_markup("<b>Sheet order</b> \u00b7 as it prints");
    m_sheet_tag.set_xalign(0.0f);
    bar->append(m_sheet_tag);
    bar->append(m_sheet_label);
    bar->append(m_sig_prev);
    bar->append(m_sheet_prev);
    bar->append(m_sheet_next);
    bar->append(m_sig_next);

    m_imposed_view = Gtk::make_managed<ImposedView>();

    // The report line. It is at the bottom and it is always visible, because
    // every fact on it is one the paper will make Scott care about: whether the
    // page fits its half, how close a box comes to the fold, whether creep was
    // applied, and -- the one that costs a whole gathering when it is wrong --
    // that the press's back turn has never been measured.
    // s009: it lives in the Preflight section now, where "what the app has
    // noticed" is a place you go to rather than a line you scroll past.
    m_report_label.set_wrap(true);
    m_report_label.set_xalign(0.0f);
    m_report_label.set_max_width_chars(40);

    m_imposed_page.append(*bar);
    m_imposed_page.append(*m_imposed_view);
    // s007: the archive's own line, under the sheet's. Here rather than on the
    // preview page because exporting is a SHEET act -- this is where Scott is
    // standing when he asks for the signatures -- and because the report line
    // above it already established this as where the app says what is true.
    // s009: in the Book section -- the project IS the book's container.
    m_project_label.set_xalign(0.0f);
    m_project_label.set_wrap(true);
    m_project_label.set_max_width_chars(40);
    m_stack.add(m_imposed_page, "imposed", "Sheet order");
}

void Shell::build_pages() {  // zone: the pattern pages
    // s009: the seed's Recents and Registry pages are no longer stack pages --
    // the stack holds the two orders of the paper and the empty state, and
    // nothing else. The recents LIST survives on the empty page (where you
    // are when you want it); Dump registry stays under the menu's diagnostics.
    m_recents_page.set_spacing(6);
    auto* heading = Gtk::make_managed<Gtk::Label>();
    heading->set_markup("<b>Recent</b>");
    heading->set_xalign(0.0f);
    m_recents_page.append(*heading);

    m_recents_list.set_selection_mode(Gtk::SelectionMode::NONE);
    m_recents_list.add_css_class("boxed-list");
    m_recents_scroll.set_child(m_recents_list);
    m_recents_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_recents_scroll.set_max_content_height(260);
    m_recents_scroll.set_propagate_natural_height(true);
    m_recents_page.append(m_recents_scroll);
}

void Shell::build_empty_page() {  // zone: what the window shows with no book
    // The first thing a newcomer sees. It says what the app is for and offers
    // the two ways in -- a manuscript or a project -- and nothing else, because
    // every other control in the window needs one of those first. (The
    // calibration sheet is the exception, and it is in the sidebar, live.)
    m_empty_page.set_valign(Gtk::Align::CENTER);
    m_empty_page.set_halign(Gtk::Align::CENTER);
    m_empty_page.set_spacing(16);
    m_empty_page.set_size_request(420, -1);

    auto* logo = Gtk::make_managed<Gtk::Image>(Glib::ustring("quire-logo-symbolic"));
    logo->set_pixel_size(96);
    logo->add_css_class("dim-label");

    auto* title = Gtk::make_managed<Gtk::Label>();
    title->set_markup("<span size='x-large' weight='bold'>Open a manuscript</span>");

    auto* body = Gtk::make_managed<Gtk::Label>(
        "Quire turns a finished PDF into signatures you can print, fold and sew. "
        "Work down the steps on the left: the book, the paper and printer, a "
        "calibration sheet, then the signatures themselves.");
    body->set_wrap(true);
    body->set_justify(Gtk::Justification::CENTER);
    body->set_max_width_chars(48);

    auto* buttons = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    buttons->set_halign(Gtk::Align::CENTER);
    auto* open_pdf = Gtk::make_managed<Gtk::Button>("Open PDF…");
    open_pdf->set_action_name("win.open-pdf");
    open_pdf->add_css_class("suggested-action");
    auto* open_proj = Gtk::make_managed<Gtk::Button>("Open project…");
    open_proj->set_action_name("win.project-open");
    buttons->append(*open_pdf);
    buttons->append(*open_proj);

    m_empty_page.append(*logo);
    m_empty_page.append(*title);
    m_empty_page.append(*body);
    m_empty_page.append(*buttons);
    m_empty_page.append(m_recents_page);
    m_stack.add(m_empty_page, "empty", "Start");
}

namespace {
// One section's header row: step number, title, and its state chip. The chip
// is the section's state in words, so seeing the job build up is a matter of
// reading down the sidebar rather than opening each section.
Gtk::Widget* section_header(int step, const char* title, Gtk::Label* chip) {
    auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    auto* num = Gtk::make_managed<Gtk::Label>(std::to_string(step));
    num->add_css_class("dim-label");
    num->set_width_chars(2);
    auto* name = Gtk::make_managed<Gtk::Label>();
    name->set_markup("<b>" + Glib::Markup::escape_text(title) + "</b>");
    name->set_xalign(0.0f);
    name->set_hexpand(true);
    row->append(*num);
    row->append(*name);
    if (chip) row->append(*chip);
    return row;
}

Gtk::Box* section_body() {
    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 8);
    box->set_margin_start(28);
    box->set_margin_end(4);
    box->set_margin_top(6);
    box->set_margin_bottom(10);
    return box;
}

Gtk::Label* field_label(const char* text) {
    auto* l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(0.0f);
    l->add_css_class("dim-label");
    return l;
}
}  // namespace

void Shell::build_sidebar() {  // zone: the six process sections
    // s009 -- the layout-program model. Each section is one step toward paper,
    // in the order a newcomer takes them, and each says its own state. The
    // widgets inside were built by the page zones above; this zone only
    // decides where they stand.
    m_side_box.set_margin(10);
    m_side_box.set_spacing(4);

    auto add = [this](widgets::Expander& sec, int step, const char* title,
                      Gtk::Label* chip, Gtk::Widget& body, bool open) {
        sec.set_label_widget(*section_header(step, title, chip));
        sec.set_child(body);
        sec.set_expanded(open);
        sec.set_margin_top(4);
        m_side_box.append(sec);
        auto* sep = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
        m_side_box.append(*sep);
    };

    // 1 -- Book: the manuscript, the binding, and the plan it gathers into.
    {
        auto* b = section_body();
        auto* open_pdf = Gtk::make_managed<Gtk::Button>("Open PDF…");
        open_pdf->set_action_name("win.open-pdf");
        open_pdf->set_halign(Gtk::Align::START);
        m_doc_label.set_wrap(true);
        m_doc_label.set_ellipsize(Pango::EllipsizeMode::NONE);
        m_doc_label.set_max_width_chars(40);
        m_doc_label.set_hexpand(false);
        b->append(*open_pdf);
        b->append(m_doc_label);
        b->append(m_plan_page);
        b->append(m_project_label);
        add(m_sec_book, 1, "Book", &m_chip_book, *b, true);
    }

    // 2 -- Paper & Press: what it prints on, and on what.
    {
        auto* b = section_body();
        m_stock_drop.set_hexpand(true);
        m_press_drop.set_hexpand(true);
        b->append(*field_label("Paper stock"));
        b->append(m_stock_drop);
        b->append(*field_label("Printer"));
        b->append(m_press_drop);
        add(m_sec_paper, 2, "Paper & Press", &m_chip_paper, *b, true);
    }

    // 3 -- Calibrate: one sheet, once per printer. Works with no book open.
    {
        auto* b = section_body();
        auto* intro = Gtk::make_managed<Gtk::Label>(
            "One duplex sheet shows how your printer turns the paper between "
            "sides. Save it, print it at 100% on both sides, and check the back.");
        intro->set_wrap(true);
        intro->set_xalign(0.0f);
        intro->set_max_width_chars(40);
        m_cal_button.set_halign(Gtk::Align::START);
        m_cal_turn_label.set_wrap(true);
        m_cal_turn_label.set_xalign(0.0f);
        m_cal_turn_label.set_max_width_chars(40);
        b->append(*intro);
        b->append(m_cal_button);
        b->append(m_cal_turn_label);
        add(m_sec_cal, 3, "Calibrate the printer", &m_chip_cal, *b, false);
    }

    // 4 -- Signatures: the gatherings, as a list. Row 0 is the whole book.
    {
        auto* b = section_body();
        m_sig_list.set_selection_mode(Gtk::SelectionMode::SINGLE);
        m_sig_list.add_css_class("navigation-sidebar");
        m_sig_list.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
            if (m_syncing || !row) return;
            m_sig_drop.set_selected(static_cast<guint>(row->get_index()));
        });
        b->append(m_sig_list);
        add(m_sec_sigs, 4, "Signatures", &m_chip_sigs, *b, true);
    }

    // 5 -- Preflight: what the app has noticed about the side in view.
    {
        auto* b = section_body();
        b->append(m_report_label);
        add(m_sec_pre, 5, "Preflight", nullptr, *b, false);
    }

    // 6 -- Print: today, signatures as PDFs into the project folder.
    {
        auto* b = section_body();
        auto* save = Gtk::make_managed<Gtk::Button>("Save project");
        save->set_action_name("win.project-save");
        save->set_halign(Gtk::Align::START);
        auto* exp = Gtk::make_managed<Gtk::Button>("Export signatures…");
        exp->set_action_name("win.project-export");
        exp->set_halign(Gtk::Align::START);
        m_print_note.set_wrap(true);
        m_print_note.set_xalign(0.0f);
        m_print_note.set_max_width_chars(40);
        m_print_note.add_css_class("dim-label");
        b->append(*save);
        b->append(*exp);
        b->append(m_print_note);
        add(m_sec_print, 6, "Print", nullptr, *b, false);
    }
}

Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone: hamburger model
    auto menu = Gio::Menu::create();

    auto file = Gio::Menu::create();
    file->append("Open PDF\u2026", "win.open-pdf");
    m_recents_menu = Gio::Menu::create();
    file->append_submenu("Open recent", m_recents_menu);
    menu->append_section(file);

    // s007 -- requirement 7. Its own section, above diagnostics, because these
    // are the verbs that act on the ARCHIVE rather than on the document. New
    // and Open are always live; the other three grey out with no project open,
    // which says "there is nothing to save" more plainly than an error would.
    auto project = Gio::Menu::create();
    project->append("New project\u2026",      "win.project-new");
    project->append("Open project\u2026",     "win.project-open");
    project->append("Save project",           "win.project-save");
    project->append("Export signatures\u2026","win.project-export");
    project->append("Close project",          "win.project-close");
    menu->append_section(project);

    // s009: the calibration sheet was reachable only from an unlabelled icon
    // on the Imposed sheets page (and Ctrl+T). Scott could not find it. It
    // needs no document, so it belongs where it can be found with none open.
    auto press = Gio::Menu::create();
    press->append("Calibration sheet\u2026", "win.cal-sheet");
    menu->append_section(press);

    auto diag = Gio::Menu::create();
    diag->append("Dump registry", "win.dump-registry");
    menu->append_section(diag);

    auto app = Gio::Menu::create();
    app->append("About Quire", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

}  // namespace quire
