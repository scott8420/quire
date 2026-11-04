#pragma once
#include <gtkmm/window.h>
#include <sigc++/signal.h>

#include "widgets/Widgets.hpp"
#include "core/Paper.hpp"

#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// StockEditor -- requirement 4's other half (s009): the live stock library,
// edited. The window Scott's ream measurement goes into.
//
// IT EDITS A COPY. `edit()` takes the library by value and nothing reaches the
// Shell until Save, which emits the whole edited list. Cancel and the window's
// X throw the copy away. A half-typed width must never re-impose the book
// under Scott while he is still typing it.
//
// SAVE IS GATED ON core::stock_problem, the same function the selftest pins,
// so "the editor refuses a landscape sheet" is a tested fact and not a hope
// about a dialog nobody can run headless. The reason is shown in the window,
// in words, and the save does not happen.
//
// TWO WAYS TO A THICKNESS, one number stored. A single sheet in inches, or a
// ream: stack height and sheet count, divided by core::caliper_from_ream. The
// ream is the better measurement (it averages error and is compressed like a
// spine), so it is offered beside the single-sheet field rather than hidden.
// Zero means never measured, as everywhere else, and says so.
//
// Lifetime: the AboutWindow shape -- a hide-on-close singleton the Shell owns
// (docs/resources-and-dialog-lifetime.md), so its named children never
// re-register.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class StockEditor : public Gtk::Window {
public:
    explicit StockEditor(Gtk::Window& parent);
    ~StockEditor() override;

    // Open on a copy of `library`, with `selected` chosen. `ream_first` puts
    // the caret in the ream field -- what "Measure a ream…" opens for.
    void edit(std::vector<core::Paper> library, int selected, bool ream_first);

    // The edited library and the index of the stock that was selected.
    sigc::signal<void(const std::vector<core::Paper>&, int)>& signal_saved() {
        return m_saved;
    }

private:
    void rebuild_list();
    void load_fields();        // m_work[m_cur] -> the fields
    void store_fields();       // the fields -> m_work[m_cur]
    void sync_thickness_note();
    void on_select(int index);
    void on_add();
    void on_duplicate();
    void on_delete();
    void on_use_ream();
    void on_save();

    std::vector<core::Paper> m_work;
    int  m_cur     = 0;
    bool m_loading = false;    // guards programmatic field writes

    widgets::ListBox     m_list;
    widgets::Button      m_add, m_dup, m_del;
    widgets::Box         m_fields;
    widgets::Entry       m_name;
    widgets::SpinButton  m_width, m_height;
    widgets::DropDown    m_grain;
    widgets::Entry       m_weight;
    widgets::SpinButton  m_caliper;     // inches, one sheet; 0 = never measured
    widgets::Label       m_caliper_note;
    widgets::SpinButton  m_ream_height; // inches
    widgets::SpinButton  m_ream_count;
    widgets::Button      m_use_ream;
    widgets::Label       m_problem;
    widgets::Button      m_cancel, m_save;

    sigc::signal<void(const std::vector<core::Paper>&, int)> m_saved;
};

}  // namespace quire
