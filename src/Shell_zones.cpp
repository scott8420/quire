#include "Shell.hpp"
#include "Log.hpp"

#include <gtkmm/adjustment.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/stringlist.h>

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
    set_title("Quire -- gtkmm paradigm seed");
    set_default_size(760, 520);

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
    set_titlebar(*header);

    // StackSidebar drives the Stack: adding a page with a title makes a sidebar
    // row automatically. That IS the Stack/StackSidebar paradigm -- no manual
    // row wiring.
    m_sidebar.set_stack(m_stack);
    m_sidebar.set_size_request(160, -1);
    m_stack.set_hexpand(true);
    m_stack.set_vexpand(true);

    m_body.append(m_sidebar);
    m_body.append(m_stack);
    set_child(m_body);
}

void Shell::build_preview_page() {  // zone: PDF review + thumbnail strip (req 1, 2)
    // Requirements 1 and 2 on one page, because they are one act: you look at a
    // page, and you find the next page to look at. Splitting them across two
    // stack pages would make navigating the book a navigation problem.
    auto* bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    bar->set_margin(12);

    auto* open_btn = Gtk::make_managed<Gtk::Button>("Open PDF\u2026");
    open_btn->set_action_name("win.open-pdf");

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

    bar->append(*open_btn);
    bar->append(m_doc_label);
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
    m_stack.add(m_preview_page, "preview", "Preview");
}

void Shell::build_plan_page() {  // zone: the target advisor
    m_plan_page.set_margin(12);
    m_plan_page.set_spacing(12);

    auto* intro = Gtk::make_managed<Gtk::Label>();
    intro->set_wrap(true);
    intro->set_xalign(0.0f);
    intro->set_markup(
        "<b>Signature targets</b> \u2014 the solver, run backwards.\n\n"
        "The plan solver asks \u201cthe extent is fixed, how do we gather it?\u201d "
        "This asks the question you actually ask: <i>given where the text falls "
        "now, which extents land clean, and how far is each from here?</i> Only "
        "extents needing no padding are listed \u2014 the ones you could track "
        "the text onto.");
    m_plan_page.append(*intro);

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
    m_targets_label.set_vexpand(true);
    m_plan_page.append(m_targets_label);

    m_stack.add(m_plan_page, "plan", "Signature targets");
}

void Shell::build_imposed_page() {  // zone: the imposed sheets (req 3)
    // Requirement 3, and the half of s004 that did not land. This is the
    // SHEET's view. The thumbnail strip is the BOOK's view and stays that way
    // permanently -- this is a different surface, not a toggle on that one,
    // because the two number the same paper differently and a control that
    // swapped between them would make the disagreement look like a bug.
    auto* bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    bar->set_margin(12);

    // Stock and press are the imposition's two remembered inputs. These are
    // SELECTORS over the seeded profiles, not the editor -- paper/press editing
    // and the calibration print are s006. They are here because the alternative
    // is a hidden constant, and the report line below has to be able to say
    // which paper it is reporting about.
    auto* stock_lbl = Gtk::make_managed<Gtk::Label>("Stock:");
    std::vector<Glib::ustring> stock_names;
    for (const auto& p : core::paper_stock()) stock_names.push_back(p.name);
    m_stock_drop.set_model(Gtk::StringList::create(stock_names));
    m_stock_drop.set_selected(0);

    auto* press_lbl = Gtk::make_managed<Gtk::Label>("Press:");
    std::vector<Glib::ustring> press_names;
    for (const auto& p : core::press_profiles()) press_names.push_back(p.name);
    m_press_drop.set_model(Gtk::StringList::create(press_names));
    m_press_drop.set_selected(0);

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

    auto* scope_row = Gtk::make_managed<widgets::Box>(
        "imposed.scope_row", Gtk::Orientation::HORIZONTAL, 8);
    scope_row->set_margin_start(8);
    scope_row->set_margin_end(8);
    scope_row->set_margin_top(6);
    scope_row->append(m_sig_scope_label);
    scope_row->append(m_sig_drop);

    bar->append(*stock_lbl);
    bar->append(m_stock_drop);
    bar->append(*press_lbl);
    bar->append(m_press_drop);
    bar->append(m_sheet_label);
    bar->append(m_sig_prev);
    bar->append(m_sheet_prev);
    bar->append(m_sheet_next);
    bar->append(m_sig_next);

    m_imposed_page.append(*scope_row);

    m_imposed_view = Gtk::make_managed<ImposedView>();

    // The report line. It is at the bottom and it is always visible, because
    // every fact on it is one the paper will make Scott care about: whether the
    // page fits its half, how close a box comes to the fold, whether creep was
    // applied, and -- the one that costs a whole gathering when it is wrong --
    // that the press's back turn has never been measured.
    m_report_label.set_wrap(true);
    m_report_label.set_xalign(0.0f);
    m_report_label.set_margin(12);

    m_imposed_page.append(*bar);
    m_imposed_page.append(*m_imposed_view);
    m_imposed_page.append(m_report_label);
    m_stack.add(m_imposed_page, "imposed", "Imposed sheets");
}

void Shell::build_pages() {  // zone: the pattern pages
    // Page 1 -- Recents: a live list + explanation. The menu's Open-recent
    // submenu and this list are the same data, two surfaces (CANON: two
    // surfaces, one mechanism).
    auto intro = Gtk::make_managed<Gtk::Label>();
    intro->set_wrap(true);
    intro->set_xalign(0.0f);
    intro->set_margin(12);
    intro->set_markup(
        "<b>Recent files</b> -- actions + a JSON pump, composed.\n\n"
        "Every PDF opened lands here and under \"Open recent\", persists to a "
        "JSON file in the XDG data dir, and prunes entries whose file has since "
        "vanished. Click one to open it.\n\n"
        "The list is core data; the UI resolves the path and drives the menu. "
        "See docs/two-layer-seam.md and core/Recents.hpp.\n\n"
        "(s003: this held remembered FOLDERS as a seed exemplar. The paradigm "
        "is unchanged -- parameterised action, JSON pump, stale-prune -- it just "
        "carries the app's real data now, which makes it a better exemplar and "
        "not a worse one.)");
    m_recents_page.append(*intro);

    m_recents_list.set_selection_mode(Gtk::SelectionMode::NONE);
    m_recents_scroll.set_child(m_recents_list);
    m_recents_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_recents_scroll.set_vexpand(true);
    m_recents_page.append(m_recents_scroll);
    m_stack.add(m_recents_page, "recents", "Recent files");

    // Page 2 -- Registry: the debuggability payoff. The button dumps the live
    // name->widget tree to the log (also callable from gdb as registry::dump()).
    auto reg = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 12);
    reg->set_margin(12);
    auto reg_intro = Gtk::make_managed<Gtk::Label>();
    reg_intro->set_wrap(true);
    reg_intro->set_xalign(0.0f);
    reg_intro->set_markup(
        "<b>Registry</b> -- the live address book Named&lt;W&gt; fills.\n\n"
        "Every widget here was named at construction and registered by "
        "Named&lt;W&gt;. \"Dump\" prints the live tree -- the same call is your "
        "friend in gdb when a backtrace frame is otherwise a bare pointer. See "
        "docs/widget-naming.md for why this is the LIGHT half of naming.");
    auto dump_btn = Gtk::make_managed<Gtk::Button>("Dump registry to the log");
    dump_btn->set_halign(Gtk::Align::START);
    dump_btn->set_action_name("win.dump-registry");
    reg->append(*reg_intro);
    reg->append(*dump_btn);
    m_stack.add(*reg, "registry", "Registry");
}

Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone: hamburger model
    auto menu = Gio::Menu::create();

    auto file = Gio::Menu::create();
    file->append("Open PDF\u2026", "win.open-pdf");
    m_recents_menu = Gio::Menu::create();
    file->append_submenu("Open recent", m_recents_menu);
    menu->append_section(file);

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
