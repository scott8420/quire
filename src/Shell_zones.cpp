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
#include <gtkmm/grid.h>
#include <gtkmm/image.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/button.h>

#include "PageView.hpp"
#include "ThumbStrip.hpp"
#include "ImposedView.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"
#include "core/Binding.hpp"

// Shell_zones.cpp -- ZONES. Construction of the named regions: the window frame
// and header, the sidebar+stack body, the pattern pages, and the menu model.

namespace quire {

namespace {
// An ICON BY NAME from the theme (or the app's gresource). NOT
// Gtk::Image(std::string): that constructor loads a FILE of that name, so
// every icon built that way drew a broken-image placeholder -- the empty
// page's logo, the calibration button's printer, and the centring arrows
// (Scott, s009: "there is no arrows in the buttons").
Gtk::Image* themed_icon(const char* name) {
    auto* img = Gtk::make_managed<Gtk::Image>();
    img->set_from_icon_name(name);
    return img;
}
}  // namespace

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
    m_mode_box = toggle;   // s009 3b: shown only while the viewer shows spreads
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
    // s011: the targets are a table now -- headed columns, at Scott's ask --
    // with the verdict above it and the nearest-uniform line below.
    m_targets_grid.set_column_spacing(18);
    m_targets_grid.set_row_spacing(2);
    m_targets_grid.set_margin_start(12);
    m_targets_grid.set_margin_top(6);
    m_targets_tail.set_wrap(true);
    m_targets_tail.set_xalign(0.0f);
    m_targets_tail.set_margin_top(8);
    auto* advice_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
    advice_box->append(m_targets_label);
    advice_box->append(m_targets_grid);
    advice_box->append(m_targets_tail);
    auto* advice = Gtk::make_managed<Gtk::Expander>("Extents that gather clean");
    advice->set_child(*advice_box);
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
    for (const auto& p : m_papers) stock_names.push_back(p.name);   // s009: the live library
    m_stock_drop.set_model(Gtk::StringList::create(stock_names));
    m_stock_drop.set_selected(0);

    std::vector<Glib::ustring> press_names;
    for (const auto& p : m_presses) press_names.push_back(p.name);   // s009 chunk 3: the live library
    m_press_drop.set_model(Gtk::StringList::create(press_names));
    m_press_drop.set_selected(0);

    // s007: the calibration sheet, next to the press it is a reading of. It is
    // enabled with no document open, deliberately -- the sheet is a check on
    // the MACHINE, and needing a manuscript loaded to print one would make the
    // instrument depend on the thing it is supposed to be checked before.
    {   // s009: labelled, not icon-only -- the bare icon was not findable.
        auto* cal_box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        cal_box->append(*themed_icon("document-print-symbolic"));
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

    // s010 (Scott): the dropdown is SHOWN again, in the viewer -- "a way to
    // dropdown to choose which sig to review". s009 had hidden it behind the
    // sidebar list; both now drive the same one record of the scope.
    m_sig_scope_label.add_css_class("dim-label");

    m_sheet_tag.set_markup("<b>Sheet order</b> \u00b7 as it prints");
    // s010: hidden -- the header's Sheet order / Reading order toggle already
    // says which view this is, and the bar needs the room for the dropdown.
    m_sheet_tag.set_visible(false);
    m_sheet_tag.set_xalign(0.0f);
    bar->append(m_sig_scope_label);
    bar->append(m_sig_drop);
    m_sig_drop.set_margin_end(12);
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

    auto* logo = themed_icon("quire-logo-symbolic");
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

}  // namespace

// ── s009 chunk 3b: the viewer's section pages ───────────────────────────────
//
// Every input the sidebar used to hold, moved to a page of its own. A page is a
// titled column in a scroller, so a long stock note or the full preflight report
// never pushes anything off the window.
namespace {
Gtk::Box* section_page(Gtk::Stack& stack, const char* name, int step,
                       const char* title, const char* intro) {
    auto* col = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 12);
    col->set_margin(32);
    col->set_size_request(520, -1);
    col->set_halign(Gtk::Align::CENTER);

    auto* head = Gtk::make_managed<Gtk::Label>();
    head->set_markup("<span size='x-large'><b>" + std::to_string(step) + "  " +
                     Glib::Markup::escape_text(title).raw() + "</b></span>");
    head->set_xalign(0.0f);
    col->append(*head);
    if (intro && *intro) {
        auto* l = Gtk::make_managed<Gtk::Label>(intro);
        l->set_wrap(true);
        l->set_xalign(0.0f);
        l->set_max_width_chars(64);
        l->add_css_class("dim-label");
        col->append(*l);
    }

    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_child(*col);
    stack.add(*scroll, name);
    return col;
}

Gtk::Label* page_field(const char* text) {
    auto* l = Gtk::make_managed<Gtk::Label>();
    l->set_markup("<b>" + Glib::Markup::escape_text(text).raw() + "</b>");
    l->set_xalign(0.0f);
    l->set_margin_top(8);
    return l;
}

void prose(Gtk::Label& l) {
    l.set_wrap(true);
    l.set_xalign(0.0f);
    l.set_max_width_chars(64);
    l.set_ellipsize(Pango::EllipsizeMode::NONE);
    l.set_hexpand(false);
}

Gtk::Button* verb(const char* label, const char* action) {
    auto* b = Gtk::make_managed<Gtk::Button>(label);
    b->set_action_name(action);
    return b;
}
}  // namespace

void Shell::build_section_pages() {  // zone: one viewer page per section
    // 1 -- Book
    {
        auto* p = section_page(m_stack, "sec.book", 1, "Book",
            "The manuscript, how it is bound, and the signatures it gathers into.");
        auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        row->append(*verb("Open PDF…", "win.open-pdf"));
        row->append(*verb("Open project…", "win.project-open"));
        row->append(*verb("Save project", "win.project-save"));
        p->append(*row);
        p->append(*page_field("Manuscript"));
        prose(m_doc_label);
        p->append(m_doc_label);
        p->append(*page_field("Extent and binding"));
        p->append(m_plan_page);
        // s011: the plan picker -- the solver proposes, the binder decides.
        p->append(*page_field("Signature plan"));
        {
            auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
            m_plan_drop.set_hexpand(true);
            row->append(*Gtk::make_managed<Gtk::Label>("Gather as"));
            row->append(m_plan_drop);
            row->append(*Gtk::make_managed<Gtk::Label>("Short signature"));
            row->append(m_place_drop);
            p->append(*row);
            prose(m_plan_note);
            m_plan_note.add_css_class("dim-label");
            p->append(m_plan_note);
            m_plan_drop.property_selected().signal_changed().connect(
                [this]() { on_plan_chosen(); });
            m_place_drop.property_selected().signal_changed().connect(
                [this]() { on_place_chosen(); });
        }
        // s011: the trim. Nothing prints in the waste; the view shows it.
        p->append(*page_field("Trim"));
        {
            auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
            m_trim_waste.set_adjustment(Gtk::Adjustment::create(0.125, 0.0, 0.5, 0.0625, 0.25));
            m_trim_waste.set_digits(4);
            m_trim_waste.set_numeric(true);
            m_trim_waste.set_width_chars(5);
            row->append(*Gtk::make_managed<Gtk::Label>("Waste"));
            row->append(m_trim_waste);
            auto* u = Gtk::make_managed<Gtk::Label>("in on every edge");
            u->add_css_class("dim-label");
            row->append(*u);
            p->append(*row);
            prose(m_trim_note);
            m_trim_note.add_css_class("dim-label");
            p->append(m_trim_note);
            m_trim_waste.signal_value_changed().connect([this]() { on_trim_changed(); });
        }
        // s010 3b: the collating marks -- Scott's bench numbers as defaults.
        p->append(*page_field("Collating marks"));
        {
            auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
            m_marks_on.set_label("Print the stair on each signature's spine fold");
            row->append(m_marks_on);
            p->append(*row);
            auto* row2 = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
            auto num = [&](widgets::SpinButton& sb, double lo, double hi, double step, int digits,
                           const char* label, const char* unit) {
                sb.set_adjustment(Gtk::Adjustment::create(lo, lo, hi, step, step * 4));
                sb.set_digits(digits);
                sb.set_numeric(true);
                sb.set_width_chars(5);
                row2->append(*Gtk::make_managed<Gtk::Label>(label));
                row2->append(sb);
                auto* u = Gtk::make_managed<Gtk::Label>(unit);
                u->add_css_class("dim-label");
                u->set_margin_end(10);
                row2->append(*u);
            };
            num(m_marks_gray,   10, 100, 5,     0, "Tone", "%");
            num(m_marks_kettle, 0, 1.5, 0.0625, 4, "Kettle stitch", "in from trim");
            p->append(*row2);
            prose(m_marks_note);
            m_marks_note.add_css_class("dim-label");
            p->append(m_marks_note);
            m_marks_on.signal_toggled().connect([this]() { on_marks_changed(); });
            for (auto* sb : {&m_marks_gray, &m_marks_kettle})
                sb->signal_value_changed().connect([this]() { on_marks_changed(); });
        }
        p->append(*page_field("Project"));
        prose(m_project_label);
        p->append(m_project_label);
    }

    // 2 -- Paper & Press
    {
        auto* p = section_page(m_stack, "sec.paper", 2, "Paper & Press",
            "What the book prints on, and the printer it prints with.");
        p->append(*page_field("Paper stock"));
        m_stock_drop.set_hexpand(true);
        p->append(m_stock_drop);
        prose(m_stock_detail);
        p->append(m_stock_detail);
        auto* stock_btns = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        m_stock_measure.set_label("Measure a ream…");
        m_stock_measure.set_tooltip_text("Enter a ream's stack height to set this stock's thickness");
        m_stock_measure.signal_clicked().connect([this]() { on_stock_edit(true); });
        m_stock_edit.set_label("Edit stocks…");
        m_stock_edit.set_tooltip_text("Add, change or remove paper stocks");
        m_stock_edit.signal_clicked().connect([this]() { on_stock_edit(false); });
        stock_btns->append(m_stock_measure);
        stock_btns->append(m_stock_edit);
        p->append(*stock_btns);
        p->append(*page_field("Printer"));
        m_press_drop.set_hexpand(true);
        p->append(m_press_drop);
        prose(m_press_detail);
        p->append(m_press_detail);
        // s010 chunk 4: presses.json gets an editor, as papers.json did.
        m_press_edit.set_label("Edit printers\u2026");
        m_press_edit.set_tooltip_text("Add, change or remove printers -- name, sheet size, "
                                      "duplex, queue, cartridge");
        m_press_edit.set_halign(Gtk::Align::START);
        m_press_edit.signal_clicked().connect([this]() { on_press_edit(); });
        p->append(m_press_edit);
    }

    // 3 -- Calibrate. s009, Scott's layout: two sheets, each with its print
    // button beside its own fields, and every reading as EXPECTED against
    // ACTUAL. The uncorrected sheet measures the printer and records; the
    // corrected sheet carries those corrections and only compares.
    {
        auto* p = section_page(m_stack, "sec.cal", 3, "Calibrate the printer",
            "Once per printer and cartridge, and again when the weather turns. "
            "Print the uncorrected sheet and record what it measures; then print "
            "the corrected sheet and check that it measures true.");

        auto sub = [](const char* t) {
            auto* l = Gtk::make_managed<Gtk::Label>();
            l->set_markup(std::string("<span size='large'><b>") + t + "</b></span>");
            l->set_xalign(0.0f);
            l->set_margin_top(16);
            return l;
        };
        auto note = [](const char* t) {
            auto* l = Gtk::make_managed<Gtk::Label>(t);
            prose(*l);
            l->add_css_class("dim-label");
            return l;
        };
        auto lab = [](const char* t) {
            auto* l = Gtk::make_managed<Gtk::Label>(t);
            l->set_xalign(0.0f);
            return l;
        };
        auto spin = [](widgets::SpinButton& s, double v, double lo = 0.0) {
            s.set_adjustment(Gtk::Adjustment::create(v, lo, 2000.0, 0.5, 1.0));
            s.set_digits(1);             // a rule reads to half a millimetre
            s.set_numeric(true);
            s.set_width_chars(6);
        };
        auto expected = [](Gtk::Label*& slot) {
            slot = Gtk::make_managed<Gtk::Label>();
            slot->set_xalign(1.0f);
            return slot;
        };
        // One expected/actual table: rows of (what, expected, actual spin).
        auto table = [&](std::initializer_list<std::tuple<const char*, Gtk::Label**,
                                                          widgets::SpinButton*>> rows) {
            auto* g = Gtk::make_managed<Gtk::Grid>();
            g->set_row_spacing(6);
            g->set_column_spacing(12);
            auto* h1 = lab("Expected"); h1->add_css_class("dim-label"); h1->set_xalign(1.0f);
            auto* h2 = lab("Actual");   h2->add_css_class("dim-label");
            g->attach(*h1, 1, 0);
            g->attach(*h2, 2, 0);
            int r = 1;
            for (const auto& [what, exp, act] : rows) {
                g->attach(*lab(what), 0, r);
                g->attach(*expected(*exp), 1, r);
                g->attach(*act, 2, r);
                g->attach(*lab("mm"), 3, r);
                ++r;
            }
            return g;
        };

        // ── A. The uncorrected sheet: measures the printer ──────────────────
        p->append(*sub("A  Uncorrected sheet — measures the printer"));
        prose(m_cal_duplex);
        p->append(m_cal_duplex);
        auto* prow = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        m_cal_print.set_label("Print calibration sheet…");
        m_cal_print.add_css_class("suggested-action");
        m_cal_print.set_tooltip_text("Opens the system print dialog, already set to "
                                     "both sides, short-edge flip, landscape, 100%");
        m_cal_print.signal_clicked().connect([this]() { on_cal_print(false); });
        prow->append(m_cal_print);
        m_cal_button.set_tooltip_text("Save the uncorrected sheet as a PDF instead");
        prow->append(m_cal_button);
        p->append(*prow);
        prose(m_cal_print_status);
        m_cal_print_status.add_css_class("dim-label");
        p->append(m_cal_print_status);

        p->append(*page_field("Back side"));
        prose(m_cal_turn_label);
        p->append(m_cal_turn_label);
        auto* trow = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        m_turn_upright.set_label("Both sides heads-up");
        m_turn_upright.signal_clicked().connect([this]() { on_record_turn(false); });
        m_turn_turned.set_label("Back is upside down");
        m_turn_turned.set_tooltip_text("Quire will turn every back side half round to cancel it");
        m_turn_turned.signal_clicked().connect([this]() { on_record_turn(true); });
        trow->append(m_turn_upright);
        trow->append(m_turn_turned);
        p->append(*trow);

        p->append(*page_field("Scale"));
        p->append(*note("The long diagonal on the front, end tick to end tick."));
        spin(m_scale_spin, 300.0);
        p->append(*table({{"Diagonal", &m_exp_scale_a, &m_scale_spin}}));
        auto* srow = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        m_scale_record.set_label("Record scale");
        m_scale_record.signal_clicked().connect([this]() { on_record_scale(false); });
        m_scale_forget.set_label("Forget");
        m_scale_forget.set_tooltip_text("Back to never measured: export at 1:1");
        m_scale_forget.signal_clicked().connect([this]() { on_record_scale(true); });
        srow->append(m_scale_record);
        srow->append(m_scale_forget);
        p->append(*srow);
        prose(m_cal_scale_label);
        p->append(m_cal_scale_label);

        // Centring by JOGGING (Scott, s009): the way a pressman nudges the
        // rollers -- look at the sheet, move the image toward where it belongs,
        // print, look again. Each arrow moves THAT side's artwork half a
        // millimetre in the arrow's direction, saved at once. No sign to
        // reason about: the arrow is the direction you want it to go.
        p->append(*page_field("Centring"));
        p->append(*note("Fold the sheet through the paper's centre and look at the "
                        "millimetre scale at the crosshair. Move each side's image "
                        "toward the crease, a tenth of a millimetre a click, then print the "
                        "corrected sheet and look again."));
        {
            auto* g = Gtk::make_managed<Gtk::Grid>();
            g->set_row_spacing(6);
            g->set_column_spacing(6);
            // Scott: the buttons SAY the move -- "move image left" -- in words
            // beside the arrow, not a report of where it went.
            auto arrow = [this](const char* icon, const char* tip, int side,
                                double dx, double dy) {
                auto* b = Gtk::make_managed<Gtk::Button>();
                auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 4);
                box->append(*themed_icon(icon));
                box->append(*Gtk::make_managed<Gtk::Label>(tip));
                b->set_child(*box);
                b->set_tooltip_text("Move this side's image 0.1 mm");
                b->signal_clicked().connect([this, side, dx, dy]() { on_jog(side, dx, dy); });
                return b;
            };
            const char* names[2] = {"Front: move image", "Back: move image"};
            for (int side = 0; side < 2; ++side) {
                g->attach(*lab(names[side]), 0, side);
                g->attach(*arrow("go-previous-symbolic", "Left",  side, -0.1, 0.0), 1, side);
                g->attach(*arrow("go-next-symbolic",     "Right", side,  0.1, 0.0), 2, side);
                g->attach(*arrow("go-up-symbolic",       "Up",    side, 0.0,  0.1), 3, side);
                g->attach(*arrow("go-down-symbolic",     "Down",  side, 0.0, -0.1), 4, side);
                auto* reset = Gtk::make_managed<Gtk::Button>("Centre");
                reset->set_tooltip_text("Back to no shift on this side");
                reset->signal_clicked().connect([this, side]() { on_jog(side, 0.0, 0.0, true); });
                g->attach(*reset, 5, side);
                m_jog_label[side] = Gtk::make_managed<Gtk::Label>();
                m_jog_label[side]->set_xalign(0.0f);
                m_jog_label[side]->set_margin_start(8);
                g->attach(*m_jog_label[side], 6, side);
                m_jog_row[side] = side;
            }
            p->append(*g);
        }
        prose(m_scale_true_label);   // the centring, in words
        p->append(m_scale_true_label);

        // ── B. The corrected sheet: checks the corrections ──────────────────
        p->append(*sub("B  Corrected sheet — checks the corrections"));
        p->append(*note("The same sheet with the recorded scale and centring applied, "
                        "marked CORRECTED. The diagonal should read true and each side "
                        "should sit centred on the crease. If one does not, jog it "
                        "above and print again. Nothing here is recorded."));
        m_cal_check.set_label("Print corrected sheet…");
        m_cal_check.set_halign(Gtk::Align::START);
        m_cal_check.signal_clicked().connect([this]() { on_cal_print(true); });
        p->append(m_cal_check);
        spin(m_check_spin, 300.0);
        p->append(*table({{"Diagonal", &m_exp_scale_b, &m_check_spin}}));
        m_check_compare.set_label("Compare");
        m_check_compare.set_halign(Gtk::Align::START);
        m_check_compare.signal_clicked().connect(sigc::mem_fun(*this, &Shell::on_check_compare));
        p->append(m_check_compare);
        prose(m_check_result);
        p->append(m_check_result);
    }

    // 5 -- Preflight
    {
        auto* p = section_page(m_stack, "sec.pre", 5, "Preflight",
            "What Quire has noticed about the book on these sheets. It reports; "
            "the calls are yours.");
        prose(m_report_label);
        m_report_label.set_selectable(true);
        m_report_label.set_margin_bottom(6);
        p->append(m_report_label);
        m_pre_rows.set_size_request(480, -1);
        p->append(m_pre_rows);
    }

    // 6 -- Print (s010: the run)
    {
        auto* p = section_page(m_stack, "sec.print", 6, "Print",
            "Pick the signatures. Quire sends each as its own job, preset like the "
            "calibration sheet, and stops after each one for you to check.");

        prose(m_print_duplex);
        p->append(m_print_duplex);

        auto* pick = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        pick->append(*Gtk::make_managed<Gtk::Label>("Signatures"));
        for (auto* s : {&m_run_from, &m_run_to}) {
            s->set_adjustment(Gtk::Adjustment::create(1, 1, 1, 1, 1));
            s->set_digits(0);
            s->set_numeric(true);
            s->set_width_chars(3);
        }
        pick->append(m_run_from);
        pick->append(*Gtk::make_managed<Gtk::Label>("to"));
        pick->append(m_run_to);
        m_run_book.set_label("Whole book");
        m_run_book.signal_clicked().connect([this]() {
            m_run_from.set_value(1);
            m_run_to.set_value(m_run_to.get_adjustment()->get_upper());
        });
        pick->append(m_run_book);
        m_run_print.set_label("Print\u2026");
        m_run_print.add_css_class("suggested-action");
        m_run_print.set_margin_start(12);
        m_run_print.signal_clicked().connect([this]() { on_run_print(); });
        pick->append(m_run_print);
        p->append(*pick);

        // The question, when there is one.
        m_run_review.set_margin_top(10);
        m_run_review.set_margin_bottom(4);
        m_run_review_title.set_xalign(0.0f);
        m_run_review_title.set_wrap(true);
        m_run_review.append(m_run_review_title);
        auto* judge = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        m_run_accept.set_label("Accept \u2014 next signature");
        m_run_accept.add_css_class("suggested-action");
        m_run_accept.signal_clicked().connect([this]() { on_run_accept(); });
        m_run_reprint.set_label("Reprint it");
        m_run_reprint.add_css_class("destructive-action");
        m_run_reprint.signal_clicked().connect([this]() { on_run_reprint(); });
        judge->append(m_run_accept);
        judge->append(m_run_reprint);
        m_run_review.append(*judge);
        m_run_review.set_visible(false);
        p->append(m_run_review);

        prose(m_run_status);
        m_run_status.set_margin_top(6);
        p->append(m_run_status);

        auto* bar = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        bar->set_margin_top(10);
        prose(m_run_tally);
        m_run_tally.set_hexpand(true);
        bar->append(m_run_tally);
        m_run_stop.set_label("Stop");
        m_run_stop.signal_clicked().connect([this]() { on_run_stop(); });
        m_run_continue.set_label("Continue");
        m_run_continue.signal_clicked().connect([this]() { on_run_continue(); });
        m_run_restart.set_label("Start a new run");
        m_run_restart.signal_clicked().connect([this]() { on_run_new(); });
        bar->append(m_run_stop);
        bar->append(m_run_continue);
        bar->append(m_run_restart);
        p->append(*bar);

        m_run_rows.set_column_spacing(16);
        m_run_rows.set_row_spacing(4);
        m_run_rows.set_margin_top(6);
        p->append(m_run_rows);

        // Files only, for a print shop or another machine.
        auto* sep = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
        sep->set_margin_top(16);
        sep->set_margin_bottom(8);
        p->append(*sep);
        auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        row->append(*verb("Save project", "win.project-save"));
        row->append(*verb("Export signatures only\u2026", "win.project-export"));
        p->append(*row);
        prose(m_print_note);
        m_print_note.add_css_class("dim-label");
        p->append(m_print_note);
    }
}

void Shell::build_sidebar() {  // zone: the navigator -- values, not inputs
    // s009 3b. Each disclosure shows what is SET, read-only. The header and the
    // values both open the section's page; the page is where anything changes.
    m_side_box.set_margin(10);
    m_side_box.set_spacing(4);

    auto add = [this](widgets::Expander& sec, int step, const char* title,
                      Gtk::Label* chip, Gtk::Widget& body, Section target) {
        auto* header = section_header(step, title, chip);
        sec.set_label_widget(*header);
        sec.set_child(body);
        sec.set_expanded(true);
        // OPENING a disclosure opens its page; closing one leaves the viewer
        // where it is. (A click on the header that also opened the page would
        // have collapsed the very section it was showing.) The values below
        // open the page at any time.
        sec.property_expanded().signal_changed().connect([this, &sec, target]() {
            if (sec.get_expanded()) show_section(target);
        });
        sec.set_margin_top(4);
        m_side_box.append(sec);
        m_side_box.append(*Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL));
    };

    // A section's values: a flat button holding a label, so the whole block is
    // one click target and reads as text, not as a control to fill in.
    auto values = [this](widgets::Label& l, Section target) -> Gtk::Widget& {
        l.set_wrap(true);
        l.set_xalign(0.0f);
        l.set_max_width_chars(36);
        auto* b = Gtk::make_managed<Gtk::Button>();
        b->set_has_frame(false);
        b->set_child(l);
        b->set_margin_start(20);
        b->set_tooltip_text("Open this section in the viewer");
        b->signal_clicked().connect([this, target]() { show_section(target); });
        return *b;
    };

    add(m_sec_book,  1, "Book",                  &m_chip_book,  values(m_sum_book,  Section::Book),      Section::Book);
    add(m_sec_paper, 2, "Paper & Press",         &m_chip_paper, values(m_sum_paper, Section::Paper),     Section::Paper);
    add(m_sec_cal,   3, "Calibrate the printer", &m_chip_cal,   values(m_sum_cal,   Section::Calibrate), Section::Calibrate);

    // 4 -- Signatures: the list IS the navigation. Choosing a row shows the
    // spreads; ACTIVATED rather than selected, so re-clicking the gathering
    // already selected still brings the spreads back from a section page.
    {
        auto* b = section_body();
        m_sig_list.set_selection_mode(Gtk::SelectionMode::SINGLE);
        m_sig_list.add_css_class("navigation-sidebar");
        m_sig_list.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
            if (m_syncing || !row) return;
            m_sig_drop.set_selected(static_cast<guint>(row->get_index()));
        });
        m_sig_list.signal_row_activated().connect([this](Gtk::ListBoxRow*) {
            show_section(Section::Spreads);
        });
        b->append(m_sig_list);
        add(m_sec_sigs, 4, "Signatures", &m_chip_sigs, *b, Section::Spreads);
    }

    add(m_sec_pre,   5, "Preflight", nullptr, values(m_sum_pre,   Section::Preflight), Section::Preflight);
    add(m_sec_print, 6, "Print",     nullptr, values(m_sum_print, Section::Print),     Section::Print);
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
