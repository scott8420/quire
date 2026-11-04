#include "StockEditor.hpp"
#include "Log.hpp"

#include <gtkmm/adjustment.h>
#include <gtkmm/grid.h>
#include <gtkmm/label.h>
#include <gtkmm/separator.h>
#include <gtkmm/stringlist.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace quire {

namespace {

Gtk::Label* field(const char* text) {
    auto* l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(1.0f);
    return l;
}

void spin_inches(Gtk::SpinButton& s, double lo, double hi, double step, int digits) {
    s.set_adjustment(Gtk::Adjustment::create(0.0, lo, hi, step, step * 10));
    s.set_digits(digits);
    s.set_numeric(true);
    s.set_width_chars(8);
}

// Authored in enum order so the dropdown index IS the grain.
const core::Grain kGrains[] = {core::Grain::Short, core::Grain::Long,
                               core::Grain::Unknown};

int grain_index(core::Grain g) {
    for (int i = 0; i < 3; ++i) if (kGrains[i] == g) return i;
    return 2;
}

}  // namespace

StockEditor::StockEditor(Gtk::Window& parent)
    : m_list("stock.list"),
      m_add("stock.add"), m_dup("stock.duplicate"), m_del("stock.delete"),
      m_fields("stock.fields", Gtk::Orientation::VERTICAL),
      m_name("stock.name"),
      m_width("stock.width"), m_height("stock.height"),
      m_grain("stock.grain"),
      m_weight("stock.weight"),
      m_caliper("stock.caliper"),
      m_caliper_note("stock.caliper_note"),
      m_ream_height("stock.ream_height"),
      m_ream_count("stock.ream_count"),
      m_use_ream("stock.use_ream"),
      m_problem("stock.problem"),
      m_cancel("stock.cancel"), m_save("stock.save") {
    set_name("stock.window");
    set_title("Paper stocks");
    set_modal(true);
    set_transient_for(parent);
    set_hide_on_close(true);   // singleton: X hides, never destructs mid-session
    set_default_size(720, 460);

    // ── Left: the library ────────────────────────────────────────────────────
    auto* left = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_vexpand(true);
    scroll->set_size_request(260, -1);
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
    m_add.set_tooltip_text("A new stock, Letter size, nothing measured");
    m_dup.set_tooltip_text("A copy of this stock, to change one thing about it");
    m_add.signal_clicked().connect(sigc::mem_fun(*this, &StockEditor::on_add));
    m_dup.signal_clicked().connect(sigc::mem_fun(*this, &StockEditor::on_duplicate));
    m_del.signal_clicked().connect(sigc::mem_fun(*this, &StockEditor::on_delete));
    list_btns->append(m_add);
    list_btns->append(m_dup);
    list_btns->append(m_del);
    left->append(*scroll);
    left->append(*list_btns);

    // ── Right: the selected stock ────────────────────────────────────────────
    auto* grid = Gtk::make_managed<Gtk::Grid>();
    grid->set_row_spacing(8);
    grid->set_column_spacing(10);

    m_name.set_hexpand(true);
    spin_inches(m_width,  0.0, 60.0, 0.125, 3);
    spin_inches(m_height, 0.0, 60.0, 0.125, 3);
    std::vector<Glib::ustring> grains;
    for (auto g : kGrains) grains.push_back(core::grain_name(g));
    m_grain.set_model(Gtk::StringList::create(grains));
    m_weight.set_placeholder_text("e.g. 24/60 lb bond/text — a label only");

    auto* size_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    size_row->append(m_width);
    size_row->append(*Gtk::make_managed<Gtk::Label>("×"));
    size_row->append(m_height);
    size_row->append(*Gtk::make_managed<Gtk::Label>("in, portrait"));

    int r = 0;
    grid->attach(*field("Name"),   0, r); grid->attach(m_name,    1, r++);
    grid->attach(*field("Size"),   0, r); grid->attach(*size_row, 1, r++);
    grid->attach(*field("Grain"),  0, r); grid->attach(m_grain,   1, r++);
    grid->attach(*field("Weight"), 0, r); grid->attach(m_weight,  1, r++);

    auto* sep = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
    sep->set_margin_top(4);
    sep->set_margin_bottom(4);
    grid->attach(*sep, 0, r++, 2, 1);

    // Thickness: one sheet, or a ream divided down.
    spin_inches(m_caliper, 0.0, 0.1, 0.0001, 4);
    auto* cal_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    cal_row->append(m_caliper);
    cal_row->append(*Gtk::make_managed<Gtk::Label>("in per sheet"));
    m_caliper_note.set_xalign(0.0f);
    m_caliper_note.add_css_class("dim-label");
    grid->attach(*field("Thickness"), 0, r); grid->attach(*cal_row, 1, r++);
    grid->attach(m_caliper_note, 1, r++);

    spin_inches(m_ream_height, 0.0, 12.0, 0.01, 3);
    m_ream_count.set_adjustment(Gtk::Adjustment::create(500.0, 1.0, 5000.0, 1.0, 50.0));
    m_ream_count.set_numeric(true);
    m_ream_count.set_width_chars(6);
    m_use_ream.set_label("Use ream");
    m_use_ream.set_tooltip_text("Divide the stack height by the sheet count");
    m_use_ream.signal_clicked().connect(sigc::mem_fun(*this, &StockEditor::on_use_ream));
    auto* ream_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    ream_row->append(m_ream_height);
    ream_row->append(*Gtk::make_managed<Gtk::Label>("in tall, for"));
    ream_row->append(m_ream_count);
    ream_row->append(*Gtk::make_managed<Gtk::Label>("sheets"));
    ream_row->append(m_use_ream);
    grid->attach(*field("Or a ream"), 0, r); grid->attach(*ream_row, 1, r++);
    auto* ream_hint = Gtk::make_managed<Gtk::Label>(
        "Measure a full ream squared up and pressed flat. The division averages "
        "out the error in any one reading.");
    ream_hint->set_wrap(true);
    ream_hint->set_xalign(0.0f);
    ream_hint->set_max_width_chars(48);
    ream_hint->add_css_class("dim-label");
    grid->attach(*ream_hint, 1, r++);

    m_problem.set_wrap(true);
    m_problem.set_xalign(0.0f);
    m_problem.set_max_width_chars(48);
    m_problem.add_css_class("error");

    m_fields.set_spacing(10);
    m_fields.set_hexpand(true);
    m_fields.append(*grid);
    m_fields.append(m_problem);

    // Any field edit writes straight into the working copy -- nothing leaves
    // the window until Save.
    auto changed = [this]() { if (!m_loading) store_fields(); };
    m_name.signal_changed().connect([this, changed]() {
        changed();
        if (m_loading) return;
        if (auto* row = m_list.get_row_at_index(m_cur))
            if (auto* lbl = dynamic_cast<Gtk::Label*>(row->get_child()))
                lbl->set_text(m_name.get_text().empty() ? "(no name)" : m_name.get_text());
    });
    m_width.signal_value_changed().connect(changed);
    m_height.signal_value_changed().connect(changed);
    m_grain.property_selected().signal_changed().connect(changed);
    m_weight.signal_changed().connect(changed);
    m_caliper.signal_value_changed().connect([this, changed]() {
        changed();
        sync_thickness_note();
    });

    // ── Bottom: the two ways out ─────────────────────────────────────────────
    auto* actions = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    actions->set_halign(Gtk::Align::END);
    m_cancel.set_label("Cancel");
    m_save.set_label("Save");
    m_save.add_css_class("suggested-action");
    m_cancel.signal_clicked().connect([this]() { set_visible(false); });
    m_save.signal_clicked().connect(sigc::mem_fun(*this, &StockEditor::on_save));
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

StockEditor::~StockEditor() = default;

void StockEditor::edit(std::vector<core::Paper> library, int selected, bool ream_first) {
    m_work = std::move(library);
    if (m_work.empty()) m_work = core::paper_stock();   // never edit nothing
    m_cur = std::clamp(selected, 0, static_cast<int>(m_work.size()) - 1);
    m_problem.set_text("");
    m_ream_height.set_value(0.0);
    rebuild_list();
    load_fields();
    present();
    if (ream_first) m_ream_height.grab_focus();
    else            m_name.grab_focus();
}

void StockEditor::rebuild_list() {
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
    m_del.set_sensitive(m_work.size() > 1);   // the library is never empty
    m_loading = false;
}

void StockEditor::load_fields() {
    if (m_work.empty()) return;
    const core::Paper& p = m_work[static_cast<std::size_t>(m_cur)];
    m_loading = true;
    m_name.set_text(p.name);
    m_width.set_value(p.width_pt / core::kPtPerInch);
    m_height.set_value(p.height_pt / core::kPtPerInch);
    m_grain.set_selected(static_cast<guint>(grain_index(p.grain)));
    m_weight.set_text(p.weight);
    m_caliper.set_value(p.caliper_pt / core::kPtPerInch);
    m_loading = false;
    sync_thickness_note();
}

void StockEditor::store_fields() {
    if (m_work.empty()) return;
    core::Paper& p = m_work[static_cast<std::size_t>(m_cur)];
    p.name      = m_name.get_text();
    p.width_pt  = core::inches(m_width.get_value());
    p.height_pt = core::inches(m_height.get_value());
    const auto g = m_grain.get_selected();
    p.grain     = g < 3 ? kGrains[g] : core::Grain::Unknown;
    p.weight    = m_weight.get_text();
    p.caliper_pt = core::inches(m_caliper.get_value());
    m_problem.set_text("");
}

void StockEditor::sync_thickness_note() {
    const double in = m_caliper.get_value();
    if (!(in > 0.0)) {
        m_caliper_note.set_text("Never measured — creep cannot be worked out.");
        return;
    }
    // A caliper "point" in the paper trade is a mil (0.001 in), not a PDF
    // point -- say both, because the two share a name (core/Paper.hpp).
    char buf[160];
    std::snprintf(buf, sizeof buf,
                  "%.1f mil  ·  %.3f PDF pt  ·  a 500-sheet ream stands %.2f in",
                  in * 1000.0, in * core::kPtPerInch, in * 500.0);
    m_caliper_note.set_text(buf);
}

void StockEditor::on_select(int index) {
    if (index < 0 || index >= static_cast<int>(m_work.size())) return;
    m_cur = index;
    m_ream_height.set_value(0.0);
    load_fields();
}

void StockEditor::on_add() {
    core::Paper p;
    p.name      = "New stock";
    for (int n = 2; std::any_of(m_work.begin(), m_work.end(),
                                [&](const core::Paper& q) { return q.name == p.name; }); ++n)
        p.name = "New stock " + std::to_string(n);
    p.width_pt  = core::inches(8.5);
    p.height_pt = core::inches(11.0);
    p.grain     = core::Grain::Unknown;   // an unlabelled ream, honestly
    m_work.push_back(p);
    m_cur = static_cast<int>(m_work.size()) - 1;
    rebuild_list();
    load_fields();
    m_name.grab_focus();
}

void StockEditor::on_duplicate() {
    if (m_work.empty()) return;
    core::Paper p = m_work[static_cast<std::size_t>(m_cur)];
    const std::string base = p.name + " copy";
    p.name = base;
    for (int n = 2; std::any_of(m_work.begin(), m_work.end(),
                                [&](const core::Paper& q) { return q.name == p.name; }); ++n)
        p.name = base + " " + std::to_string(n);
    m_work.insert(m_work.begin() + m_cur + 1, p);
    ++m_cur;
    rebuild_list();
    load_fields();
    m_name.grab_focus();
}

void StockEditor::on_delete() {
    if (m_work.size() <= 1) return;
    m_work.erase(m_work.begin() + m_cur);
    m_cur = std::min(m_cur, static_cast<int>(m_work.size()) - 1);
    rebuild_list();
    load_fields();
}

void StockEditor::on_use_ream() {
    const double stack_in = m_ream_height.get_value();
    const int    sheets   = static_cast<int>(m_ream_count.get_value());
    const double cal_pt   = core::caliper_from_ream(core::inches(stack_in), sheets);
    if (!(cal_pt > 0.0)) {
        m_problem.set_text("Enter the stack height in inches and how many sheets it is.");
        return;
    }
    m_caliper.set_value(cal_pt / core::kPtPerInch);   // stores via the signal
    if (auto lg = log::get(log::Area::Shell))
        lg->info("stock: ream {:.3f} in / {} sheets -> {:.5f} in per sheet",
                 stack_in, sheets, cal_pt / core::kPtPerInch);
}

void StockEditor::on_save() {
    store_fields();
    const std::string why = core::stock_problem(m_work);
    if (!why.empty()) {
        m_problem.set_text(why);   // reported, not corrected
        return;
    }
    set_visible(false);
    m_saved.emit(m_work, m_cur);
}

}  // namespace quire
