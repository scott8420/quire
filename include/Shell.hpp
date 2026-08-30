#pragma once
#include "widgets/Widgets.hpp"

#include <gtkmm/applicationwindow.h>
#include <giomm/menu.h>
#include <giomm/simpleaction.h>

#include "PdfDoc.hpp"
#include "core/Binding.hpp"
#include "core/Imposition.hpp"
#include "core/Signature.hpp"

#include <memory>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// Shell -- the app window, AND the split-class exemplar.
//
// This class is split across multiple TUs by CATEGORY OF CODE, not by feature
// (CANON: "vocabulary first, file layout second" + "the header is the index").
// The split costs ~nothing while the parts are small; retrofitting it after a
// class grows to thousands of lines is a multi-session migration, so the
// structure is installed on day one. The header below IS the index -- every
// method carries a trailing `// category: ...` tag naming the file its body
// lives in. Read the tag, open that file.
//
// Vocabulary
// ----------
//   Zones    -- construction of named regions: the window frame, header,
//               sidebar+stack, the pattern pages, the menu model.
//               File: src/Shell_zones.cpp
//   Bindings -- what's wired to what: Gio actions, the recents action group,
//               accelerators.  File: src/Shell_bindings.cpp
//   Handlers -- slot bodies (on_*): what a user action actually does.
//               File: src/Shell_handlers.cpp
//   Helpers  -- reusable sync/orchestration called from zones/bindings/handlers.
//               File: src/Shell_helpers.cpp
//   Glue     -- what stays in Shell.cpp: the ctor + build_ui() (the ordered
//               construct -> name/register -> bind pass).
//
// Finding things
// --------------
//   "Where is the window built?"        -> Shell_zones.cpp    (build_shell)
//   "Where are actions registered?"     -> Shell_bindings.cpp (bind_actions)
//   "What does 'Dump registry' do?"     -> Shell_handlers.cpp (on_dump_registry)
//   "Where does the recents list sync?" -> Shell_helpers.cpp  (note_recent / rebuild_*)
//   "Where is the PDF opened?"          -> Shell_helpers.cpp  (open_pdf)
//   "Where do the page number and the
//    thumbnail highlight stay in step?" -> Shell_helpers.cpp  (sync_page_ui)
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class AboutWindow;
class ShortcutsDialog;
class PageView;
class ThumbStrip;
class ImposedView;

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                             // category: glue

private:
    // ── zones ──────────────────────────────────────────────────────────────
    void build_shell();                          // category: zone: window + sidebar + stack
    void build_pages();                          // category: zone: the pattern pages
    void build_preview_page();                   // category: zone: PDF review + thumbnail strip (req 1, 2)
    void build_plan_page();                      // category: zone: the target advisor
    void build_imposed_page();                   // category: zone: the imposed sheets (req 3)
    Glib::RefPtr<Gio::Menu> build_menu();        // category: zone: hamburger model

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                         // category: bindings: actions + recents group

    // ── handlers ───────────────────────────────────────────────────────────
    void on_open_pdf();                          // category: handler: file chooser -> open it
    void on_recent_open(const std::string& p);   // category: handler: open a recent (parameterised)
    void on_page_step(int delta);                // category: handler: relative page move
    void on_page_jump(int page);                 // category: handler: absolute page move
    void on_recent_clear();                      // category: handler: empty the recents list
    void on_sheet_step(int delta);               // category: handler: relative printed-SIDE move
    void on_signature_step(int delta);           // category: handler: jump a whole gathering
    void on_signature_scope();                   // category: handler: the scope dropdown changed
    void on_imposition_inputs();                 // category: handler: stock/press changed -> re-impose
    void on_dump_registry();                     // category: handler: print the live widget tree
    void on_about();                             // category: handler: open the About window (dialog-lifetime exemplar)
    void on_shortcuts();   // handler: open the keyboard reference (renders from core::shortcut_registry)

    // ── helpers ────────────────────────────────────────────────────────────
    void note_recent(const std::string& path);   // category: helper: push onto the list + persist
    void rebuild_recents_menu();                  // category: helper: repaint the submenu
    void rebuild_recents_page();                  // category: helper: repaint the live list page
    std::string recents_file() const;             // category: helper: the XDG path (UI-side resolution)
    void open_pdf(const std::string& path);       // category: helper: load + wire every surface to it
    void sync_page_ui();                          // category: helper: page label, nav sensitivity, strip highlight
    void refresh_targets();                       // category: helper: re-run the advisor and repaint it
    core::BindingMethod plan_binding() const;     // category: helper: decode the binding dropdown
    void rebuild_imposition();                    // category: helper: run core::impose and hand it to the view
    void sync_imposed_ui();                       // category: helper: sheet label, nav sensitivity, the report line
    void rebuild_signature_list();                // category: helper: repaint the scope dropdown from the plan
    int  scope_signature() const;                 // category: helper: decode the scope dropdown; 0 = whole book
    bool scope_range(int& first, int& last) const;// category: helper: the scoped page span; false = whole book
    const core::Paper* imposition_paper() const;  // category: helper: decode the stock dropdown
    const core::Press* imposition_press() const;  // category: helper: decode the press dropdown

    // Titlebar: brand logo (start) + hamburger (end).
    widgets::Button     m_logo_button;   // frameless brand mark; opens About
    widgets::MenuButton m_menu_button;

    // Body: sidebar | stack (each pattern is a stack page).
    widgets::Box          m_body;      // horizontal
    widgets::StackSidebar m_sidebar;
    widgets::Stack        m_stack;

    // The recents "live page": a label + a scrolling list rebuilt on change.
    widgets::Box            m_recents_page;   // vertical
    widgets::ScrolledWindow m_recents_scroll;
    widgets::ListBox        m_recents_list;

    // Recents state (core data; UI holds it + resolves the path -- the seam).
    std::vector<std::string>        m_recents;
    std::string                     m_recents_file;
    Glib::RefPtr<Gio::Menu>         m_recents_menu;   // live submenu, rebuilt in place
    Glib::RefPtr<Gio::SimpleAction> m_recents_clear;  // held to toggle enabled state

    // ── s003: the preview (req 1, 2) ────────────────────────────────────────
    // The Shell owns the document because BOTH surfaces read it, and it owns
    // the current page number for the same reason -- one fact, two views, so
    // they cannot drift apart (the shortcut-registry lesson, again).
    PdfDoc      m_pdf;
    int         m_page = 1;
    PageView*   m_page_view   = nullptr;   // managed by the page it sits in
    ThumbStrip* m_thumb_strip = nullptr;   // ditto

    widgets::Box    m_preview_page;        // vertical
    widgets::Label  m_doc_label;           // filename + extent, or the empty state
    widgets::Label  m_page_label;          // "Page 7 of 208"
    widgets::Button m_prev_button;
    widgets::Button m_next_button;

    // ── s003: the target advisor ────────────────────────────────────────────
    widgets::Box       m_plan_page;        // vertical
    widgets::SpinButton m_extent_spin;     // the extent being asked about
    widgets::DropDown  m_binding_drop;
    widgets::Label     m_targets_label;    // the advice, rendered
    bool m_extent_follows_pdf = true;      // false once Scott types his own number
    bool m_syncing = false;                // guards programmatic widget writes from
                                           // reading as user intent

    // ── s005: the imposed sheets (req 3, the other half of s004) ────────────
    // The Shell owns the imposed book for the same reason it owns the page
    // number: more than one surface reads it, and facts with two owners drift.
    // The view is handed a POINTER to this, so re-imposing repaints rather than
    // reallocating a model the view is holding.
    core::ImposedBook m_book;
    int          m_side = 0;               // index into m_book.sheets -- a printed SIDE

    // s006: the plan is kept rather than discarded after imposing, because the
    // SCOPE dropdown labels itself from it -- "Signature 7 -- pages 97-112" is
    // a fact about the gathering, and the gathering lives here. One plan, three
    // readers (the imposition, the scope list, the page label).
    core::SignaturePlan m_plan;

    // The sweep's verdict, held so the report line can say it. Three states:
    // "never asked" is not "one size" and is not "several" (PdfDoc.hpp).
    PdfDoc::SourceSizes m_source_sizes  = PdfDoc::SourceSizes::NoDocument;
    int                 m_first_odd_page = 0;   // 0 unless Mixed
    ImposedView* m_imposed_view = nullptr; // managed by the page it sits in

    widgets::Box       m_imposed_page;     // vertical
    // s006: the scope. Sits ABOVE the nav buttons because it sets what they
    // move within: pick a gathering and prev/next step inside it and stop at
    // its ends, which is how you can tell the scope is real. Entry 0 is always
    // the whole book, so scoping is never a mode you have to find a way out of.
    widgets::DropDown  m_sig_drop;
    widgets::Label     m_sig_scope_label;

    widgets::DropDown  m_stock_drop;       // seeded stock; the EDITOR is s006
    widgets::DropDown  m_press_drop;       // seeded profiles; ditto
    widgets::Label     m_sheet_label;      // "Signature 3 of 13 -- sheet 2 of 4, front"
    widgets::Label     m_report_label;     // the honest line: fit, gutter, creep, back turn
    widgets::Button    m_sheet_prev, m_sheet_next;
    widgets::Button    m_sig_prev,   m_sig_next;

    // The About window: a hide-on-close singleton, built lazily on first open.
    std::unique_ptr<AboutWindow>    m_about;
    std::unique_ptr<ShortcutsDialog> m_shortcuts;   // shortcut registry's GTK consumer (same lifetime stone)
};

}  // namespace quire
