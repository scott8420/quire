#include "PressEditor.hpp"
#include "PrintSpool.hpp"

#include <gtkmm/adjustment.h>
#include <gtkmm/grid.h>
#include <gtkmm/label.h>
#include <gtkmm/separator.h>
#include <gtkmm/stringlist.h>

#include <algorithm>
#include <cstdio>

namespace quire {
namespace {

Gtk::Label* field(const char* text) {
    auto* l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(1.0f);
    return l;
}

void spin_inches(Gtk::SpinButton& s) {
    s.set_adjustment(Gtk::Adjustment::create(0.0, 0.0, 60.0, 0.125, 1.0));
    s.set_digits(3);
    s.set_numeric(true);
    s.set_width_chars(8);
}

std::string mm1(double pt) {
    char b[32];
    std::snprintf(b, sizeof b, "%+.1f", pt / core::kPtPerMm);
    return b;
}

}  // namespace

PressEditor::PressEditor(Gtk::Window& parent) {
    set_name("press.window");
    set_title("Printers");
    set_modal(true);
    set_transient_for(parent);
    set_hide_on_close(true);   // singleton, like the stock editor
    set_default_size(760, 440);

    // ── Left: the library ────────────────────────────────────────────────────
    auto* left = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_vexpand(true);
    scroll->set_size_request(240, -1);
    scroll->set_has_frame(true);
    m_list.set_selection_mode(Gtk::SelectionMode::SINGLE);
    m_list.add_css_class("navigation-sidebar");
    m_list.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
        if (m_loading || !row) return;
        on_select(row->get_index());
    });
    scroll->set_child(m_list);

    auto* list_btns = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    m_add.set_label("Add");
    m_dup.set_label("Duplicate");
    m_del.set_label("Delete");
    m_add.set_tooltip_text("A new printer, Letter, duplex, nothing calibrated");
    m_dup.set_tooltip_text("A copy of this printer, calibration included");
    m_add.signal_clicked().connect(sigc::mem_fun(*this, &PressEditor::on_add));
    m_dup.signal_clicked().connect(sigc::mem_fun(*this, &PressEditor::on_duplicate));
    m_del.signal_clicked().connect(sigc::mem_fun(*this, &PressEditor::on_delete));
    list_btns->append(m_add);
    list_btns->append(m_dup);
    list_btns->append(m_del);
    left->append(*scroll);
    left->append(*list_btns);

    // ── Right: the selected printer ──────────────────────────────────────────
    auto* grid = Gtk::make_managed<Gtk::Grid>();
    grid->set_row_spacing(8);
    grid->set_column_spacing(10);

    m_name.set_hexpand(true);
    spin_inches(m_max_w);
    spin_inches(m_max_h);
    auto* size_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    size_row->append(m_max_w);
    size_row->append(*Gtk::make_managed<Gtk::Label>("×"));
    size_row->append(m_max_h);
    size_row->append(*Gtk::make_managed<Gtk::Label>("in, largest sheet"));
    m_duplex.set_label("Prints both sides (duplex)");
    m_cartridge.set_placeholder_text("which cartridge is in it — calibration belongs to it");
    m_notes.set_placeholder_text("anything worth remembering about this machine");

    int r = 0;
    grid->attach(*field("Name"),      0, r); grid->attach(m_name,      1, r++);
    grid->attach(*field("Sheet"),     0, r); grid->attach(*size_row,   1, r++);
    grid->attach(*field(""),          0, r); grid->attach(m_duplex,    1, r++);
    grid->attach(*field("Prints to"), 0, r); grid->attach(m_queue,     1, r++);
    grid->attach(*field("Cartridge"), 0, r); grid->attach(m_cartridge, 1, r++);
    grid->attach(*field("Notes"),     0, r); grid->attach(m_notes,     1, r++);

    auto* sep = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
    sep->set_margin_top(4);
    sep->set_margin_bottom(4);
    grid->attach(*sep, 0, r++, 2, 1);
    m_calib.set_xalign(0.0f);
    m_calib.set_wrap(true);
    m_calib.set_max_width_chars(52);
    m_calib.add_css_class("dim-label");
    grid->attach(*field("Calibration"), 0, r); grid->attach(m_calib, 1, r++);

    m_problem.set_wrap(true);
    m_problem.set_xalign(0.0f);
    m_problem.set_max_width_chars(52);
    m_problem.add_css_class("error");

    m_fields.set_spacing(10);
    m_fields.set_hexpand(true);
    m_fields.append(*grid);
    m_fields.append(m_problem);

    auto changed = [this]() { if (!m_loading) store_fields(); };
    m_name.signal_changed().connect([this, changed]() {
        changed();
        if (m_loading) return;
        if (auto* row = m_list.get_row_at_index(m_cur))
            if (auto* lbl = dynamic_cast<Gtk::Label*>(row->get_child()))
                lbl->set_text(m_name.get_text().empty() ? "(no name)" : m_name.get_text());
    });
    m_max_w.signal_value_changed().connect(changed);
    m_max_h.signal_value_changed().connect(changed);
    m_duplex.signal_toggled().connect(changed);
    m_queue.property_selected().signal_changed().connect(changed);
    m_cartridge.signal_changed().connect(changed);
    m_notes.signal_changed().connect(changed);

    auto* actions = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    actions->set_halign(Gtk::Align::END);
    m_cancel.set_label("Cancel");
    m_save.set_label("Save");
    m_save.add_css_class("suggested-action");
    m_cancel.signal_clicked().connect([this]() { set_visible(false); });
    m_save.signal_clicked().connect(sigc::mem_fun(*this, &PressEditor::on_save));
    actions->append(m_cancel);
    actions->append(m_save);

    auto* body = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 16);
    body->append(*left);
    body->append(m_fields);
    body->set_vexpand(true);
    auto* outer = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 12);
    outer->set_margin(16);
    outer->append(*body);
    outer->append(*actions);
    set_child(*outer);
}

PressEditor::~PressEditor() = default;

void PressEditor::edit(std::vector<core::Press> library, int selected) {
    m_work = std::move(library);
    if (m_work.empty()) m_work = core::press_profiles();   // never edit nothing
    m_cur = std::clamp(selected, 0, static_cast<int>(m_work.size()) - 1);
    m_problem.set_text("");
    rebuild_list();
    load_fields();
    present();
    m_name.grab_focus();
}

void PressEditor::rebuild_list() {
    m_loading = true;
    while (auto* row = m_list.get_row_at_index(0)) m_list.remove(*row);
    for (const auto& p : m_work) {
        auto* lbl = Gtk::make_managed<Gtk::Label>(p.name.empty() ? "(no name)" : p.name);
        lbl->set_xalign(0.0f);
        lbl->set_ellipsize(Pango::EllipsizeMode::END);
        lbl->set_margin(4);
        m_list.append(*lbl);
    }
    if (auto* row = m_list.get_row_at_index(m_cur)) m_list.select_row(*row);
    m_del.set_sensitive(m_work.size() > 1);
    m_loading = false;
}

// The queues CUPS knows, plus this printer's own if CUPS no longer lists it --
// said as missing rather than silently dropped.
void PressEditor::rebuild_queues() {
    const std::string mine = m_work.empty() ? "" : m_work[static_cast<size_t>(m_cur)].queue;
    m_queue_names = {""};
    std::vector<Glib::ustring> labels{"System default printer"};
    for (const auto& q : spool::list_queues()) {
        m_queue_names.push_back(q.name);
        labels.push_back(q.info.empty() ? q.name : q.name + "  —  " + q.info);
    }
    if (!mine.empty() &&
        std::find(m_queue_names.begin(), m_queue_names.end(), mine) == m_queue_names.end()) {
        m_queue_names.push_back(mine);
        labels.push_back(mine + "  (not found now)");
    }
    m_queue.set_model(Gtk::StringList::create(labels));
    const auto it = std::find(m_queue_names.begin(), m_queue_names.end(), mine);
    m_queue.set_selected(static_cast<guint>(it - m_queue_names.begin()));
}

void PressEditor::load_fields() {
    if (m_work.empty()) return;
    const core::Press& p = m_work[static_cast<size_t>(m_cur)];
    m_loading = true;
    m_name.set_text(p.name);
    m_max_w.set_value(p.max_width_pt / core::kPtPerInch);
    m_max_h.set_value(p.max_height_pt / core::kPtPerInch);
    m_duplex.set_active(p.duplex);
    rebuild_queues();
    m_cartridge.set_text(p.cartridge);
    m_notes.set_text(p.notes);
    m_loading = false;

    std::string c = "Scale: " + p.scale.describe() + "\nCentring: ";
    if (p.front_offset.is_zero() && p.back_offset.is_zero())
        c += "none set";
    else
        c += "front " + mm1(p.front_offset.dx_pt) + ", " + mm1(p.front_offset.dy_pt) +
             " mm · back " + mm1(p.back_offset.dx_pt) + ", " + mm1(p.back_offset.dy_pt) + " mm";
    c += std::string("\nBack side: ") + core::duplex_back_name(p.back_turn);
    c += "\nSet on the Calibrate page, from a printed sheet.";
    m_calib.set_text(c);
}

void PressEditor::store_fields() {
    if (m_work.empty()) return;
    core::Press& p = m_work[static_cast<size_t>(m_cur)];
    p.name          = m_name.get_text();
    p.max_width_pt  = core::inches(m_max_w.get_value());
    p.max_height_pt = core::inches(m_max_h.get_value());
    p.duplex        = m_duplex.get_active();
    const auto q = m_queue.get_selected();
    if (q != GTK_INVALID_LIST_POSITION && q < m_queue_names.size()) p.queue = m_queue_names[q];
    p.cartridge     = m_cartridge.get_text();
    p.notes         = m_notes.get_text();
    m_problem.set_text("");
}

void PressEditor::on_select(int index) {
    if (index < 0 || index >= static_cast<int>(m_work.size())) return;
    m_cur = index;
    load_fields();
}

void PressEditor::on_add() {
    core::Press p;
    p.name = "New printer";
    for (int n = 2; std::any_of(m_work.begin(), m_work.end(),
                                [&](const core::Press& q) { return q.name == p.name; }); ++n)
        p.name = "New printer " + std::to_string(n);
    p.max_width_pt  = core::inches(8.5);
    p.max_height_pt = core::inches(14.0);
    p.duplex        = true;
    m_work.push_back(p);
    m_cur = static_cast<int>(m_work.size()) - 1;
    rebuild_list();
    load_fields();
    m_name.grab_focus();
}

void PressEditor::on_duplicate() {
    if (m_work.empty()) return;
    core::Press p = m_work[static_cast<size_t>(m_cur)];
    const std::string base = p.name + " copy";
    p.name = base;
    for (int n = 2; std::any_of(m_work.begin(), m_work.end(),
                                [&](const core::Press& q) { return q.name == p.name; }); ++n)
        p.name = base + " " + std::to_string(n);
    m_work.insert(m_work.begin() + m_cur + 1, p);
    ++m_cur;
    rebuild_list();
    load_fields();
    m_name.grab_focus();
}

void PressEditor::on_delete() {
    if (m_work.size() <= 1) return;
    m_work.erase(m_work.begin() + m_cur);
    m_cur = std::min(m_cur, static_cast<int>(m_work.size()) - 1);
    rebuild_list();
    load_fields();
}

void PressEditor::on_save() {
    store_fields();
    const std::string why = core::press_problem(m_work);
    if (!why.empty()) {
        m_problem.set_text(why);   // reported, not corrected
        return;
    }
    set_visible(false);
    m_saved.emit(m_work, m_cur);
}

}  // namespace quire
