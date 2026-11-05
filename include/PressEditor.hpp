#pragma once
#include <gtkmm/window.h>
#include <sigc++/signal.h>

#include "widgets/Widgets.hpp"
#include "core/Press.hpp"

#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// PressEditor -- the press library's editor (s010 chunk 4).
//
// presses.json had no editor; only the Calibrate page wrote it. This is the
// StockEditor's shape on purpose (one way to edit a library, learned once): a
// list on the left, the selected printer's fields on the right, a working copy
// that leaves the window only on Save, and the problem reported, not fixed.
//
// WHAT IT EDITS: what a printer IS -- name, the largest sheet it takes,
// duplex, the CUPS queue it prints to, the cartridge in it, notes.
// WHAT IT DOES NOT: what the paper SAID -- scale, centring, the back turn.
// Those stay on the Calibrate page, where they are read off a printed sheet;
// here they are shown, read-only, so a duplicate says what it carries over.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class PressEditor : public Gtk::Window {
public:
    explicit PressEditor(Gtk::Window& parent);
    ~PressEditor() override;

    void edit(std::vector<core::Press> library, int selected);

    sigc::signal<void(const std::vector<core::Press>&, int)>& signal_saved() { return m_saved; }

private:
    void rebuild_list();
    void rebuild_queues();
    void load_fields();
    void store_fields();
    void on_select(int index);
    void on_add();
    void on_duplicate();
    void on_delete();
    void on_save();

    std::vector<core::Press> m_work;
    std::vector<std::string> m_queue_names;   // index 0 = "" (system default)
    int  m_cur     = 0;
    bool m_loading = false;

    widgets::ListBox     m_list{"press.list"};
    widgets::Button      m_add{"press.add"}, m_dup{"press.duplicate"}, m_del{"press.delete"};
    widgets::Box         m_fields{"press.fields", Gtk::Orientation::VERTICAL};
    widgets::Entry       m_name{"press.name"};
    widgets::SpinButton  m_max_w{"press.max_width"}, m_max_h{"press.max_height"};
    widgets::CheckButton m_duplex{"press.duplex"};
    widgets::DropDown    m_queue{"press.queue"};
    widgets::Entry       m_cartridge{"press.cartridge"};
    widgets::Entry       m_notes{"press.notes"};
    widgets::Label       m_calib{"press.calibration"};
    widgets::Label       m_problem{"press.problem"};
    widgets::Button      m_cancel{"press.cancel"}, m_save{"press.save"};

    sigc::signal<void(const std::vector<core::Press>&, int)> m_saved;
};

}  // namespace quire
