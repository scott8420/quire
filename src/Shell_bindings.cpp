#include "Shell.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <gdk/gdkkeysyms.h>
#include <giomm/simpleactiongroup.h>
#include <gtkmm/editable.h>
#include <gtkmm/eventcontrollerkey.h>
#include <glibmm/variant.h>

#include <filesystem>

// Shell_bindings.cpp -- BINDINGS. What's wired to what: the win.* actions, the
// parameterised recents action group, and (where a keystroke must survive focus)
// accelerators. No slot bodies here -- those are handlers; this file only wires.

namespace quire {

void Shell::bind_actions() {  // bindings: actions + recents group
    // Plain win.* actions -> handler bodies (Shell_handlers.cpp).
    add_action("open-pdf",      sigc::mem_fun(*this, &Shell::on_open_pdf));
    add_action("dump-registry", sigc::mem_fun(*this, &Shell::on_dump_registry));

    // Page navigation. Four actions rather than one parameterised verb, because
    // these are what an accelerator binds to and an accel target has to be
    // nameable without an argument (core/Shortcuts.hpp wires from the name).
    add_action("page-prev",  [this]() { on_page_step(-1); });
    add_action("page-next",  [this]() { on_page_step(+1); });
    add_action("page-first", [this]() { on_page_jump(1); });
    add_action("page-last",  [this]() {
        if (m_pdf.is_open()) on_page_jump(m_pdf.pages());
    });
    // Imposed-sheet navigation. Four named actions for the same reason the page
    // ones are four: an accelerator target has to be nameable without an
    // argument, and core/Shortcuts wires from the name.
    add_action("sheet-prev", [this]() { on_sheet_step(-1); });
    add_action("sheet-next", [this]() { on_sheet_step(+1); });
    add_action("sig-prev",   [this]() { on_signature_step(-1); });
    add_action("sig-next",   [this]() { on_signature_step(+1); });

    add_action("cal-sheet",     sigc::mem_fun(*this, &Shell::on_cal_sheet));

    // s007 -- the project verbs (req 7). New is held as well as the other
    // three: it needs an open PDF, because a project folder exists to CONTAIN a
    // manuscript and there is nothing to copy in without one. A greyed row
    // states that precondition; an error dialog would only announce it after
    // Scott had already gone looking for a folder.
    m_act_project_new    = add_action("project-new",
                               sigc::mem_fun(*this, &Shell::on_project_new));
    add_action("project-open",   sigc::mem_fun(*this, &Shell::on_project_open));
    m_act_project_save   = add_action("project-save",
                               sigc::mem_fun(*this, &Shell::on_project_save));
    m_act_project_export = add_action("project-export",
                               sigc::mem_fun(*this, &Shell::on_project_export));
    m_act_project_close  = add_action("project-close",
                               sigc::mem_fun(*this, &Shell::on_project_close));
    add_action("about",         sigc::mem_fun(*this, &Shell::on_about));
    add_action("shortcuts",     sigc::mem_fun(*this, &Shell::on_shortcuts));
    add_action("quit",          [this]() { close(); });

    // Recents: a "recents" action group with a PARAMETERISED open verb --
    // recents.open(<path>) carries each entry's path as its target, so one
    // action serves every menu row (CANON/Curvz: the proven parameterised-action
    // shape). clear is held so rebuild_recents_menu can grey it when empty.
    auto group = Gio::SimpleActionGroup::create();
    group->add_action_with_parameter(
        "open", Glib::Variant<Glib::ustring>::variant_type(),
        [this](const Glib::VariantBase& param) {
            const std::string p =
                Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(param).get();
            on_recent_open(p);
        });
    m_recents_clear = Gio::SimpleAction::create("clear");
    m_recents_clear->signal_activate().connect(
        [this](const Glib::VariantBase&) { on_recent_clear(); });
    group->add_action(m_recents_clear);
    insert_action_group("recents", group);

    // Now that the group exists, load the persisted list (prunes stale files).
    m_recents = core::load_recents(m_recents_file);

    // ── The advisor's two inputs ────────────────────────────────────────────
    // Typing an extent is a deliberate act and detaches it from the open
    // document; the guard is what tells a user edit apart from open_pdf()
    // seeding the field, which fires the same signal.
    m_extent_spin.signal_value_changed().connect([this]() {
        if (m_syncing) return;
        m_extent_follows_pdf = false;
        refresh_targets();
    });
    // The binding changes the VERDICT as well as the target list -- 4pp
    // gatherings exist under perfect binding and not under sewn -- so the
    // preview's status line is repainted too.
    m_binding_drop.property_selected().signal_changed().connect([this]() {
        refresh_targets();
        // The binding decides which signature sizes exist, so it decides the
        // plan, so it decides the imposition. Three surfaces, one input.
        rebuild_imposition();
        sync_page_ui();   // s011: after, so the document line names the resolved plan
    });

    // ── The imposition's two inputs ─────────────────────────────────────────
    // Stock changes the caliper, which changes creep, which moves every page on
    // the sheet; press changes the back offset and the duplex turn. Either one
    // re-imposes the whole book -- which is cheap (it is arithmetic over a few
    // hundred sides) and is the only way the report line stays true.
    m_stock_drop.property_selected().signal_changed().connect(
        sigc::mem_fun(*this, &Shell::on_imposition_inputs));
    m_press_drop.property_selected().signal_changed().connect(
        sigc::mem_fun(*this, &Shell::on_imposition_inputs));

    // s006: the scope. Governs BOTH surfaces from one control -- the strip
    // narrows to the gathering's pages, the imposed view narrows to its sides.
    // One selection, two views, no way for them to drift, which is the same
    // reason the Shell owns the page number rather than either view.
    m_sig_drop.property_selected().signal_changed().connect(
        sigc::mem_fun(*this, &Shell::on_signature_scope));

    // s009: the view toggle. Only the button becoming ACTIVE acts -- a group
    // emits toggled on both members, and acting on the one turning off as well
    // would run the switch twice.
    m_mode_sheet.signal_toggled().connect([this]() {
        if (m_mode_sheet.get_active()) on_view_mode(false);
    });
    m_mode_read.signal_toggled().connect([this]() {
        if (m_mode_read.get_active()) on_view_mode(true);
    });

    bind_navigation_keys();
}

// ─────────────────────────────────────────────────────────────────────────────
// The bare arrow keys -- a CONTROLLER, deliberately, and not an accelerator.
//
// The registry's Preview section already carried the argument against binding
// these as accels, and the argument is still right: an accel fires REGARDLESS
// OF FOCUS, so `Left` on win.page-prev would take the left arrow away from the
// extent field the moment Scott tried to move a caret inside a number he was
// typing. That is a dead key with no visible cause, which is the worst kind.
//
// What was wrong was the conclusion, not the reasoning. "Not an accelerator"
// does not mean "not available" -- it means the key has to be handled somewhere
// that can SEE the focus, and a controller can. So:
//
//   CAPTURE phase, so the arrows reach us before the focused widget. Bubble
//   would have been the lazy choice and it fails the case that matters: the
//   thumbnail strip is a row of focusable buttons, and one click puts focus on
//   a button that eats arrows for focus movement. Scott clicks a thumbnail and
//   then presses Left; under bubble, nothing pages.
//
//   AND YIELD TO ANYTHING EDITABLE. Seeing the key first is only safe if we
//   hand it back when a caret wants it. `Gtk::Editable` is the one test that
//   catches every case -- the extent spin's inner Gtk::Text is an Editable, so
//   typing an extent keeps its arrows without this file naming that widget.
//
// The registry documents these as DOC-ONLY rows (accels listed, action empty):
// they are real keys a reader needs, and they are not in the accel table. That
// is exactly the case the doc-only row was built for.
// ─────────────────────────────────────────────────────────────────────────────
void Shell::bind_navigation_keys() {  // bindings: the bare arrow keys
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect(
        sigc::mem_fun(*this, &Shell::on_navigation_key), false);
    add_controller(keys);
}

}  // namespace quire
