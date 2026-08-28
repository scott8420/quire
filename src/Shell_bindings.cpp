#include "Shell.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <giomm/simpleactiongroup.h>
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
        sync_page_ui();
    });
}

}  // namespace quire
