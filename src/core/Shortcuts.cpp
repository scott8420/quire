#include "core/Shortcuts.hpp"

#include <algorithm>
#include <cctype>
#include <map>

namespace quire::core {

// ─────────────────────────────────────────────────────────────────────────────
// Accel formatting
// ─────────────────────────────────────────────────────────────────────────────
namespace {

std::string lower(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) o += char(std::tolower((unsigned char)c));
    return o;
}

// GTK key name -> display glyph. Single alpha keys uppercase; named keys map to a
// glyph where one reads better, otherwise the name is prettified.
std::string map_key(const std::string& key) {
    if (key.empty()) return "";
    static const std::map<std::string, std::string> named = {
        {"comma", ","},     {"period", "."},     {"question", "?"},
        {"slash", "/"},     {"minus", "\u2212"}, {"plus", "+"},
        {"equal", "="},     {"space", "Space"},
        {"Return", "Enter"},{"Escape", "Esc"},
        {"Left", "\u2190"}, {"Right", "\u2192"}, {"Up", "\u2191"}, {"Down", "\u2193"},
        {"Delete", "Del"},  {"BackSpace", "Backspace"},
        {"Page_Up", "Page Up"}, {"Page_Down", "Page Down"},
        {"KP_Add", "Keypad +"}, {"KP_Subtract", "Keypad \u2212"}, {"KP_0", "Keypad 0"},
    };
    auto it = named.find(key);
    if (it != named.end()) return it->second;
    if (key.size() == 1) {
        std::string s = key;
        s[0] = char(std::toupper((unsigned char)s[0]));
        return s;
    }
    std::string s = key;
    for (char& c : s)
        if (c == '_') c = ' ';
    return s;
}

// Split an accel into its modifier flags + bare key name. Shared by
// format_accel and any future consumer so they can't disagree.
struct Parsed { bool ctrl = false, alt = false, shift = false, super = false; std::string key; };

Parsed parse_accel(const std::string& accel) {
    Parsed p;
    std::size_t i = 0;
    while (i < accel.size()) {
        if (accel[i] == '<') {
            std::size_t j = accel.find('>', i);
            if (j == std::string::npos) break;
            const std::string ml = lower(accel.substr(i + 1, j - i - 1));
            if (ml == "ctrl" || ml == "control" || ml == "primary") p.ctrl = true;
            else if (ml == "alt" || ml == "mod1")                   p.alt = true;
            else if (ml == "shift")                                 p.shift = true;
            else if (ml == "super" || ml == "meta" || ml == "mod4") p.super = true;
            i = j + 1;
        } else {
            p.key = accel.substr(i);
            break;
        }
    }
    return p;
}

}  // namespace

std::string format_accel(const std::string& accel) {
    const Parsed p = parse_accel(accel);
    const std::string k = map_key(p.key);
    std::string out;
    auto add = [&](const std::string& s) {
        if (!out.empty()) out += "+";
        out += s;
    };
    if (p.ctrl)  add("Ctrl");
    if (p.alt)   add("Alt");
    if (p.shift) add("Shift");
    if (p.super) add("Super");
    if (!k.empty()) add(k);
    return out;
}

std::string ShortcutSpec::display_keys() const {
    if (!keys.empty()) return keys;
    std::string out;
    for (const auto& a : accels) {
        if (!out.empty()) out += "  /  ";
        out += format_accel(a);
    }
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// The registry  (authored section [A-Z] -> row)
// ─────────────────────────────────────────────────────────────────────────────
const std::vector<ShortcutSpec>& shortcut_registry() {
    // Fields: {section, action, accels, keys, description}
    // action non-empty => wired via set_accels_for_action. keys empty => derived.
    // Deliberately small -- a seed proves the SHAPE, not a product's key set. It
    // carries one doc-only row so that half of the paradigm is exercised too.
    static const std::vector<ShortcutSpec> kReg = {
        // ── Diagnostics ───────────────────────────────────────────────────────
        {"Diagnostics", "win.dump-registry", {"<Ctrl>d"}, "",
         "Dump the widget registry to the log"},

        // ── General ───────────────────────────────────────────────────────────
        {"General", "win.open-pdf",      {"<Ctrl>o"}, "", "Open a PDF"},
        {"General", "win.shortcuts",     {"<Ctrl>question", "<Ctrl>slash"}, "",
         "Keyboard shortcuts (this window)"},
        {"General", "win.about",         {"F1"}, "", "About Quire"},
        {"General", "win.quit",          {"<Ctrl>q"}, "", "Quit"},

        // ── Imposed sheets ────────────────────────────────────────────────────
        // Alt+Page, not the bare arrows and not bare brackets: the extent field
        // is a text entry, and a bare accel fires regardless of focus and would
        // eat the keystroke while Scott is typing a number into it. Same
        // reasoning as the Preview rows below, one modifier further out.
        {"Imposed sheets", "win.sheet-prev", {"<Alt>Page_Up"},   "",
         "Previous sheet side"},
        {"Imposed sheets", "win.sheet-next", {"<Alt>Page_Down"}, "",
         "Next sheet side"},
        {"Imposed sheets", "win.sig-prev",   {"<Ctrl><Alt>Page_Up"},   "",
         "Previous signature"},
        {"Imposed sheets", "win.sig-next",   {"<Ctrl><Alt>Page_Down"}, "",
         "Next signature"},
        // s007, Scott's ask. DOC-ONLY: handled by the Shell's capture-phase key
        // controller, not by the accel table, so that they yield to a caret and
        // so that one chord can mean the SIDE here and the PAGE on the preview
        // page. An accel could do neither -- it fires regardless of focus and
        // regardless of surface. The `accels` vector stays EMPTY because in this
        // registry a non-empty accels means WIRED (a selftest has held that
        // since s001); the display goes through format_accel anyway, so there is
        // still exactly one place that turns a chord into glyphs.
        {"Imposed sheets", "", {}, format_accel("Left"),       "Previous sheet side"},
        {"Imposed sheets", "", {}, format_accel("Right"),      "Next sheet side"},
        {"Imposed sheets", "", {}, format_accel("<Alt>Left"),  "First side (of the scope)"},
        {"Imposed sheets", "", {}, format_accel("<Alt>Right"), "Last side (of the scope)"},

        // ── Mouse ─────────────────────────────────────────────────────────────
        // Doc-only: a gesture is not a GAction, but the reader still needs it.
        {"Mouse", "", {}, "Click a recent", "Open that PDF"},
        {"Mouse", "", {}, "Click a thumbnail", "Go to that page"},

        // ── Press ─────────────────────────────────────────────────────────────
        // s007. The registration check is a fact about the MACHINE, so it gets
        // its own section rather than living under the sheets it will be used
        // to print. It needs no document open.
        {"Press", "win.cal-sheet", {"<Ctrl>t"}, "",
         "Save a registration check sheet"},

        // ── Preview ───────────────────────────────────────────────────────────
        // Page_Up/Page_Down rather than the arrows: the arrows belong to
        // whatever has focus, and the thumbnail strip is a scroller full of
        // focusable buttons. An accel fires regardless of focus, so binding one
        // to Left would take the arrow keys away from the strip.
        {"Preview", "win.page-prev",  {"Page_Up"},     "", "Previous spread"},
        {"Preview", "win.page-next",  {"Page_Down"},   "", "Next spread"},
        {"Preview", "win.page-first", {"<Ctrl>Home"},  "", "First page"},
        {"Preview", "win.page-last",  {"<Ctrl>End"},   "", "Last page"},
        // s007. The paragraph above explains why the arrows were left unbound;
        // it argued correctly and then concluded wrongly. "Not an accelerator"
        // is not "not available": a controller that can see the focus hands the
        // key back to a text field and still pages everywhere else. So these are
        // doc-only rows -- real keys, absent from the accel table. Ctrl+Home/End
        // stay, because they keep working while a caret owns the arrows.
        {"Preview", "", {}, format_accel("Left"),       "Previous page"},
        {"Preview", "", {}, format_accel("Right"),      "Next page"},
        {"Preview", "", {}, format_accel("<Alt>Left"),  "First page"},
        {"Preview", "", {}, format_accel("<Alt>Right"), "Last page"},

        // ── Project ───────────────────────────────────────────────────────────
        // s008, and this is a gap rather than an addition: requirement 7 landed
        // five verbs in the hamburger menu at s007 and registered NONE of them
        // here. The registry is the only list, so absent from it meant absent
        // twice over -- no accelerator, and no row in the window Scott would
        // open to find out whether one existed. Reaching for Ctrl+S and then
        // reading the reference are the two ways of asking "can I save this",
        // and both answered no.
        //
        // Ctrl+Shift+O for the project, because Ctrl+O is already the
        // manuscript and the shift is the conventional "the bigger thing that
        // contains it". Ctrl+Shift+N follows it for symmetry. Ctrl+E exports
        // and Ctrl+W closes the PROJECT, not the window -- Quire has one window
        // and no tabs, so the usual meaning of Ctrl+W is free and closing the
        // book is the nearest thing to it.
        {"Project", "win.project-new",    {"<Ctrl><Shift>n"}, "",
         "New project folder for the open manuscript"},
        {"Project", "win.project-open",   {"<Ctrl><Shift>o"}, "",
         "Open a project folder"},
        {"Project", "win.project-save",   {"<Ctrl>s"}, "",
         "Save the project record"},
        {"Project", "win.project-export", {"<Ctrl>e"}, "",
         "Export the signatures into the project folder"},
        {"Project", "win.project-close",  {"<Ctrl>w"}, "",
         "Close the project (the window stays)"},

    };
    return kReg;
}

// ─────────────────────────────────────────────────────────────────────────────
// Collision detection
// ─────────────────────────────────────────────────────────────────────────────
std::vector<std::string> find_accel_collisions() {
    std::map<std::string, std::pair<int, bool>> seen;  // accel -> {count, any_action}
    for (const auto& s : shortcut_registry())
        for (const auto& a : s.accels) {
            auto& e = seen[a];
            e.first += 1;
            if (!s.action.empty()) e.second = true;
        }
    std::vector<std::string> out;
    for (const auto& [accel, e] : seen)
        if (e.first >= 2 && e.second) out.push_back(accel);  // std::map keeps it sorted+unique
    return out;
}

}  // namespace quire::core
