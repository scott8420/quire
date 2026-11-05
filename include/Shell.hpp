#pragma once
#include "core/Preflight.hpp"
#include "core/PrintRun.hpp"
#include <gtkmm/grid.h>
#include <gtkmm/pagesetup.h>
#include <gtkmm/printer.h>
#include <functional>
#include "widgets/Widgets.hpp"

#include <gtkmm/applicationwindow.h>
#include <gdkmm/enums.h>
#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <gtkmm/printunixdialog.h>
#include <gtkmm/printsettings.h>
#include <gtkmm/printjob.h>

#include "PdfDoc.hpp"
#include "core/Binding.hpp"
#include "core/Imposition.hpp"
#include "core/Paper.hpp"
#include "core/PlanSolver.hpp"
#include "core/TargetAdvisor.hpp"
#include "core/Project.hpp"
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
class StockEditor;
class PressEditor;

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                             // category: glue

    // ── The command line's way in (s008) ─────────────────────────────────────
    // `quire file.pdf` and `quire ~/books/foo` both land here, from
    // App::on_open. PUBLIC and deliberately so: it is the only member the
    // application layer calls, and keeping it to one keeps App thin (CANON:
    // thin bootstrap). It DECIDES which kind of thing the path is rather than
    // taking a flag, because argv carries no flag -- a directory or a
    // `project.quire` is a project, anything else is a manuscript.
    void open_path(const std::string& path);     // category: glue
    // s009 (Scott): a plain launch reopens the last project. Only when nothing
    // is open, only when the most recent entry IS a project folder, and only
    // if it still exists -- a manuscript opened after the project wins, and a
    // moved folder leaves the start page rather than an error.
    void reopen_last_project();                  // category: glue

private:
    // ── zones ──────────────────────────────────────────────────────────────
    void build_shell();                          // category: zone: window + sidebar + stack
    // s009: the process sidebar. One section per step toward paper, in the
    // order a newcomer does them -- the layout program's panels, not a list of
    // utilities. Called LAST among the zones, because it re-parents widgets the
    // page builders configured.
    void build_sidebar();                        // category: zone: the six process sections
    void build_empty_page();                     // category: zone: what the window shows with no book
    void build_pages();                          // category: zone: the pattern pages
    void build_preview_page();                   // category: zone: PDF review + thumbnail strip (req 1, 2)
    void build_plan_page();                      // category: zone: the target advisor
    void build_imposed_page();                   // category: zone: the imposed sheets (req 3)
    Glib::RefPtr<Gio::Menu> build_menu();        // category: zone: hamburger model

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                         // category: bindings: actions + recents group
    void bind_navigation_keys();                 // category: bindings: the bare arrow keys (focus-aware, not accels)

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
    void on_view_mode(bool reading);             // category: handler: the Sheet / Reading toggle
    // s009 chunk 2 -- the live stock library (req 4).
    void on_stock_edit(bool ream_first);         // category: handler: open the stock editor on the selected stock
    void on_stock_saved(const std::vector<core::Paper>& lib, int selected);
                                                 // category: handler: the editor's Save -> disk, dropdown, re-impose
    // Returns true when it consumed the key. Capture phase, so it sees the
    // arrows before the focused widget does -- and yields to anything being
    // typed into. See Shell_bindings.cpp for why this is not an accelerator.
    bool on_navigation_key(guint keyval, guint keycode, Gdk::ModifierType state);
                                                 // category: handler: arrow-key navigation
    void on_cal_sheet();                         // category: handler: write the calibration sheet PDF
    // ── s007: the project (req 7). Five verbs, because a project is a thing
    // you make, open, keep, print and put down -- and each of those is a
    // different act on the folder rather than a mode of one.
    void on_project_new();                       // category: handler: create the folder structure, empty
    // Shared by New and by Save's first-save path; `manuscript` empty makes an
    // empty project. See the comment at its definition for why one flow.
    void name_new_project(const std::string& suggested,
                          const std::string& manuscript);
                                                 // category: handler: name a folder that does not exist yet
    void on_project_open();                      // category: handler: open a project folder
    void on_project_save();                      // category: handler: write the record back
    void on_project_export();                    // category: handler: write the signatures into the folder (req 6)
    void on_project_close();                     // category: handler: put the book down
    void on_dump_registry();                     // category: handler: print the live widget tree
    void on_about();                             // category: handler: open the About window (dialog-lifetime exemplar)
    void on_shortcuts();   // handler: open the keyboard reference (renders from core::shortcut_registry)

    // ── helpers ────────────────────────────────────────────────────────────
    void note_recent(const std::string& path);   // category: helper: push onto the list + persist
    void rebuild_recents_menu();                  // category: helper: repaint the submenu
    void rebuild_recents_page();                  // category: helper: repaint the live list page
    std::string recents_file() const;             // category: helper: the XDG path (UI-side resolution)
    // `remember` false when a PROJECT is opening its own manuscript: the
    // project folder is what goes on the recents list, not the copy inside it.
    void open_pdf(const std::string& path, bool remember = true);
                                                  // category: helper: load + wire every surface to it
    // Factored out of on_project_open at s008, when the command line became a
    // second caller. The chooser's job ends at producing a folder name; what
    // happens to the folder after that is one body, in one place, so the two
    // routes cannot drift into opening projects differently.
    bool open_project_folder(const std::string& folder, bool report);
                                                  // category: helper: adopt a project folder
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
    // s007. `snapshot_project` reads the live UI into a record; `adopt_project`
    // pushes a record back into the UI. They are a PAIR and they are adjacent,
    // for the same reason core/Profiles keeps encode and decode in one file: a
    // field added to one and forgotten in the other is a setting that silently
    // stops surviving a save.
    void snapshot_project(core::Project&) const;  // category: helper: the live UI as a record
    void adopt_project(const core::Project&);     // category: helper: a record back into the UI
    void sync_project_ui();                       // category: helper: title, project line, action sensitivity
    bool project_open() const { return !m_project_folder.empty(); }
    // s009. Which page of the main stack is showing follows from two facts --
    // is a book open, and which order was asked for -- so it is DERIVED in one
    // place rather than set by whichever handler last touched it.
    void sync_main_view();                        // category: helper: empty / reading / sheet
    void sync_sidebar_status();                   // category: helper: each section's state chip
    void sync_signature_list();                   // category: helper: the sidebar list follows the scope
    std::string presses_file() const;             // category: helper: the press library's XDG path
    std::string papers_file() const;              // category: helper: the stock library's XDG path
    void reload_stock_drop(const std::string& keep_name);
                                                  // category: helper: repaint the stock dropdown from m_papers

    // Titlebar: brand logo (start) + hamburger (end).
    widgets::Button     m_logo_button;   // frameless brand mark; opens About
    widgets::MenuButton m_menu_button;

    // Body: process sidebar | main view. s009 replaced the StackSidebar: the
    // stack's pages are no longer peers to choose between, they are two ORDERS
    // of the same paper (plus the empty state), so the header toggle picks
    // between them and the sidebar is the process instead.
    widgets::Box          m_body;      // horizontal
    widgets::Stack        m_stack;

    // ── s009: the header's view toggle ──────────────────────────────────────
    // Sheet order is the paper as it prints (16|1); reading order is the book
    // as it opens (2|3). s005 kept them on separate surfaces because the two
    // number the same paper differently; the toggle keeps that promise by
    // naming the mode on every page it shows (m_*_tag).
    widgets::ToggleButton m_mode_sheet;
    widgets::ToggleButton m_mode_read;
    bool                  m_reading_mode = false;
    widgets::Label        m_sheet_tag;
    widgets::Label        m_read_tag;

    // ── s009: the process sidebar ───────────────────────────────────────────
    widgets::ScrolledWindow m_side_scroll;
    widgets::Box            m_side_box;      // vertical: the sections, in order
    widgets::Expander       m_sec_book, m_sec_paper, m_sec_cal,
                            m_sec_sigs, m_sec_pre, m_sec_print;
    // A section's state, in words, on its header row -- "Done", "Needs a
    // look". Seeing these change is how a newcomer sees the job build up.
    widgets::Label          m_chip_book, m_chip_paper, m_chip_cal, m_chip_sigs;
    widgets::Label          m_cal_turn_label;   // what the press's back turn is, in words
    widgets::Label          m_print_note;       // why Export is grey, when it is
    // The signatures as a LIST. The scope dropdown (m_sig_drop) is still the
    // single source of truth for which gathering is under review -- every
    // helper reads it -- and is no longer shown; this list drives it and
    // follows it. One selection, still.
    widgets::ListBox        m_sig_list;

    // ── s009 chunk 3b: navigator and viewer ─────────────────────────────────
    // Scott: "the viewer has the ultimate say to data." The navigator SHOWS
    // what is set, read-only, under each disclosure -- the way Signatures
    // lists its gatherings -- and every input lives on that section's page in
    // the viewer. Clicking a section's header or its values opens the page.
    // One enum says which page the viewer shows; the spreads are a page too.
    enum class Section { Book, Paper, Calibrate, Preflight, Print, Spreads };
    Section                 m_section = Section::Spreads;
    widgets::Label          m_sum_book, m_sum_paper, m_sum_cal, m_sum_pre, m_sum_print;
    widgets::Label          m_press_detail;     // the chosen press, in words (Paper page)
    widgets::Label          m_cal_scale_label;  // the recorded scale, in words (Calibrate page)
    // s012: flip, fold and page size, read-only, on the two pages that print
    widgets::Label          m_cal_duplex{"page.cal_duplex"};
    widgets::Label          m_print_duplex{"page.print_duplex"};
    Gtk::Box*               m_mode_box = nullptr;   // the header toggle; spreads only

    // ── s009 chunk 3c: the Calibrate page's working half ────────────────────
    // Print the sheet through CUPS, then record what came off the printer.
    // Both recordings write presses.json at once -- a measurement that only
    // lives until the window closes is the failure the library exists to stop.
    widgets::Button     m_cal_print;              // "Print calibration sheet…"
    // The system print dialog, preset by Quire. Held so it outlives the click
    // that opened it; the last settings are kept so a second print opens on
    // the printer and options the first one used.
    std::unique_ptr<Gtk::PrintUnixDialog> m_print_dialog;
    Glib::RefPtr<Gtk::PrintSettings>      m_print_settings;
    // The job in flight. Held until GTK reports back, then released on the
    // next idle -- never inside GTK's own callback. Sent through the C API,
    // NOT Gtk::PrintJob::send(): gtkmm's wrapper (4.10 and 4.22 alike) hands
    // the job to the slot via Glib::wrap() without taking a reference, so the
    // wrapper's RefPtr releases one it never owned and GTK's job is freed under
    // it -- Scott's segfault, s009, right after "finished with status 3".
    Glib::RefPtr<Gtk::PrintJob>           m_print_job;
    static void print_job_done(struct _GtkPrintJob*, void* self, const struct _GError*);
    widgets::Label      m_cal_print_status;       // job id, or CUPS's refusal
    widgets::Button     m_turn_upright, m_turn_turned;
    widgets::Label      m_scale_true_label;       // "The diagonal is 300 mm."
    widgets::SpinButton m_scale_spin;             // measured, whole mm
    widgets::Button     m_scale_record, m_scale_forget;
    void on_cal_print(bool check);                // category: handler: the sheet, via the system dialog
    // s009: the CHECK sheet -- the calibration sheet printed WITH the recorded
    // scale, which should read true. Its reading goes into its own field and is
    // compared, never recorded: recording it would compound the correction.
    widgets::Button     m_cal_check;              // "Print check sheet…"
    widgets::SpinButton m_check_spin;             // what the check sheet read
    widgets::Button     m_check_compare;
    widgets::Label      m_check_result;
    void on_check_compare();                      // category: handler: does the correction hold?
    Gtk::Label* m_exp_scale_a = nullptr;
    Gtk::Label* m_exp_scale_b = nullptr;
    // s009: centring by jogging -- each arrow moves that side's artwork
    // 0.5 mm the way it points, persisted at once; reset zeroes the side.
    Gtk::Label* m_jog_label[2] = {};
    int         m_jog_row[2]   = {};
    void on_jog(int side, double dx_mm, double dy_mm, bool reset = false);
                                                  // category: handler: nudge one side, persisted
    void on_record_turn(bool turned);             // category: handler: what the back side did
    void on_record_scale(bool forget);            // category: handler: the diagonal reading
    // Edit the selected press, write presses.json, re-impose. Disk first: on a
    // failed write nothing in memory changes.
    bool change_press(const std::function<void(core::Press&)>& edit, const char* what);
                                                  // category: helper: one press edit, persisted

    void show_section(Section);                   // category: helper: point the viewer at a page
    void sync_navigator_values();                 // category: helper: the navigator's read-only values
    void build_section_pages();                   // category: zone: one viewer page per section

    widgets::Box            m_empty_page;    // vertical: no book open

    // ── s009 chunk 2: the live stock library (req 4) ────────────────────────
    // THE library from here on. core::paper_stock() is only the first-run seed
    // that core::load_papers falls back to; nothing in the Shell reads it.
    std::vector<core::Paper> m_papers;
    std::string              m_papers_file;
    // s009 chunk 3: the press library, the same way. core::press_profiles()
    // is the first-run seed only.
    std::vector<core::Press> m_presses;
    std::string              m_presses_file;
    widgets::Label           m_stock_detail;   // the chosen stock, in words
    widgets::Button          m_stock_measure;  // "Measure a ream…"
    widgets::Button          m_stock_edit;     // "Edit stocks…"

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
    widgets::Label     m_targets_label;    // the verdict + the table's caption
    Gtk::Grid          m_targets_grid;     // s011: the targets, one row each, headed columns
    widgets::Label     m_targets_tail{"plan.targets_tail"};  // nearest uniform, under the grid
    void fill_targets_grid(const std::vector<core::PageTarget>&);  // category: helper: the table
    bool m_extent_follows_pdf = true;      // false once Scott types his own number
    bool m_syncing = false;                // guards programmatic widget writes from
                                           // reading as user intent

    // ── s011: the plan picker ───────────────────────────────────────────────
    // The solver's shortlist and the short-gathering placement, on the Book
    // page. The choice is not stored beside the plan: it is READ BACK out of
    // the project's explicit plan (core::choice_of) and resolved against the
    // open manuscript (core::resolve_plan) -- one fact, not two.
    widgets::DropDown m_plan_drop{"page.plan_drop"};
    widgets::DropDown m_place_drop{"page.place_drop"};
    widgets::Label    m_plan_note{"page.plan_note"};
    core::PlanChoice  m_plan_choice;
    bool              m_plan_honoured = true;      // false: the recorded sizes no longer fit
    std::vector<core::PlanCandidate>      m_plan_rows;   // m_plan_drop, row for row
    std::vector<core::ShortSigPlacement>  m_place_rows;  // m_place_drop, row for row
    void on_plan_chosen();               // category: handler: a shortlist row picked
    void on_place_chosen();              // category: handler: a placement picked
    void sync_plan_picker();             // category: helper: rows + note follow m_plan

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
    widgets::Label     m_report_label;     // s010: the preflight TALLY ("1 needs a look ...")
    // s010: the findings themselves, one row each, worst first (core/Preflight).
    Gtk::Box                    m_pre_rows{Gtk::Orientation::VERTICAL, 0};
    std::vector<core::Finding>  m_findings;
    void fill_preflight_rows();                  // category: helper: one row per finding
    widgets::Button    m_sheet_prev, m_sheet_next;
    widgets::Button    m_sig_prev,   m_sig_next;
    // s007: the calibration sheet. Sits beside the PRESS dropdown, not beside
    // the navigation, because it is a fact about the machine and not about the
    // book -- and it is the one control on this page that works with no
    // document open.
    widgets::Button    m_cal_button;

    // ── s007: the project (req 7) ───────────────────────────────────────────
    // The FOLDER is the identity, not the record: everything the app does to a
    // project it does to a directory, and holding the path here means no
    // handler has to re-derive where it is. Empty means no project open, which
    // is a real and ordinary state -- Quire opened a PDF long before it could
    // archive one, and it still can.
    std::string   m_project_folder;
    core::Project m_project;
    // Held so their sensitivity can be driven. Four of the five verbs are
    // meaningless with no project open, and a greyed row says that better than
    // an error would.
    Glib::RefPtr<Gio::SimpleAction> m_act_project_save;
    Glib::RefPtr<Gio::SimpleAction> m_act_project_export;
    Glib::RefPtr<Gio::SimpleAction> m_act_project_close;
    Glib::RefPtr<Gio::SimpleAction> m_act_project_new;
    widgets::Label m_project_label;   // the archive's own state, in words

    // The About window: a hide-on-close singleton, built lazily on first open.
    std::unique_ptr<AboutWindow>    m_about;
    std::unique_ptr<ShortcutsDialog> m_shortcuts;
    std::unique_ptr<StockEditor>     m_stock_editor;
    std::unique_ptr<PressEditor>     m_press_editor;   // s010 chunk 4, same shape   // s009: same singleton shape   // shortcut registry's GTK consumer (same lifetime stone)

    // ── s010: the print run (req 8), Shell_print.cpp ─────────────────────────
    // The run is core::PrintRun, saved to the project's run.json on every
    // transition. The page picks a range, the system dialog shows ONCE per run
    // (its printer and settings then go with every signature), and after each
    // signature the run stops for Scott's Accept or Reprint.
    core::PrintRun   m_run;
    std::string      m_run_folder;      // the project m_run was loaded for
    std::string      m_run_problem;     // a run.json that would not read, said once
    bool             m_run_stale  = false;
    int              m_run_active = -1; // the signature whose job is in flight
    Glib::RefPtr<Gtk::Printer>        m_run_printer;
    Glib::RefPtr<Gtk::PrintSettings>  m_run_settings;
    Glib::RefPtr<Gtk::PageSetup>      m_run_setup;
    Glib::RefPtr<Gtk::PrintJob>       m_run_job;   // held until its callback; see m_print_job
    static void run_job_done(struct _GtkPrintJob*, void* self, const struct _GError*);
    // s010 chunk 3: the watch. cupsd is asked every 2 s until the job is final
    // AND the printer idle -- it holds about one gathering (Scott).
    sigc::connection m_run_poll;
    std::string      m_run_title, m_run_queue;
    int              m_run_cups_job = 0;
    gint64           m_run_t0 = 0;
    bool run_poll();                                   // category: helper: one look at cupsd
    void finish_watch(bool ok, const std::string& note); // category: helper: the job is over

    widgets::SpinButton m_run_from{"page.print_from"};
    widgets::SpinButton m_run_to{"page.print_to"};
    widgets::Button     m_run_book{"page.print_whole_book"};
    widgets::Button     m_run_print{"page.print_run"};
    widgets::Box        m_run_review{"page.print_review", Gtk::Orientation::VERTICAL, 6};
    widgets::Label      m_run_review_title{"page.print_review_title"};
    widgets::Button     m_run_accept{"page.print_accept"};
    widgets::Button     m_run_reprint{"page.print_reprint"};
    widgets::Label      m_run_status{"page.print_status"};
    widgets::Label      m_run_tally{"page.print_tally"};
    widgets::Button     m_run_stop{"page.print_stop"};
    widgets::Button     m_run_continue{"page.print_continue"};
    widgets::Button     m_run_restart{"page.print_new_run"};
    Gtk::Grid           m_run_rows;

    // s010 3b: collating marks, per book (m_project.marks), Book page.
    widgets::CheckButton m_marks_on{"page.marks_on"};
    widgets::SpinButton  m_marks_gray{"page.marks_gray"};
    widgets::SpinButton  m_marks_kettle{"page.marks_kettle"};
    widgets::Label       m_marks_note{"page.marks_note"};
    bool                 m_marks_syncing = false;
    void on_marks_changed();             // category: handler: a mark setting moved
    void sync_marks_ui();                // category: helper: controls + stair note follow the book
    core::MarkSettings live_marks() const;  // category: helper: the book's marks, handed its trim

    // s011: the trim, per book (m_project.waste_pt), Book page.
    widgets::SpinButton  m_trim_waste{"page.trim_waste"};
    widgets::Label       m_trim_note{"page.trim_note"};
    bool                 m_trim_syncing = false;
    void on_trim_changed();              // category: handler: the waste moved
    void sync_trim_ui();                 // category: helper: the waste + the trimmed size

    // s010 chunk 4: the press library's editor.
    widgets::Button m_press_edit{"page.press_edit"};
    void on_press_edit();                                            // category: handler: open the printer editor
    void on_press_saved(const std::vector<core::Press>&, int);      // category: handler: editor Save -> disk, dropdown
    void reload_press_drop(const std::string& keep_name);           // category: helper: repaint from m_presses

    void sync_run();                     // category: helper: the run follows the project and plan
    void fill_run_ui();                  // category: helper: rows, tally, review panel, sensitivity
    void save_run_now();                 // category: helper: persist after a transition
    std::string run_file_for(int i) const;  // category: helper: the signature's exported PDF
    void on_run_print();                 // category: handler: queue the range, export, dialog once
    void run_next();                     // category: helper: send the next signature, or stop
    void on_run_accept();                // category: handler: the eye says good
    void on_run_reprint();               // category: handler: the eye says again
    void on_run_stop();                  // category: handler: pause after what is in flight
    void on_run_continue();              // category: handler: resume; dialog again if needed
    void on_run_new();                   // category: handler: archive a stale run, start fresh
    void open_run_dialog();              // category: helper: the preset dialog, for a run

    // s010: the preset, shared by the calibration print and the run. Returns
    // the duplex Quire asked for, so the caller can report a changed flip.
    Gtk::PrintDuplex preset_print(const core::Paper&, const core::Press&,
                                  Glib::RefPtr<Gtk::PrintSettings>& ps,
                                  Glib::RefPtr<Gtk::PageSetup>& setup);
};

}  // namespace quire
