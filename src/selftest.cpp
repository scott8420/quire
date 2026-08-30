// quire_selftest -- the headless core harness.
//
// A seed is only trustworthy if its paradigms are EXERCISED, not just described
// (CANON: "a claim in the doc isn't a fact until a consumer exercises it"). This
// runs the GTK-free core with no display, so a future you can trust the pump and
// the mapping before wiring any widget on top:
//   * Recents  -- move-to-front + trim + the JSON round-trip with stale-prune;
//   * TextMap  -- forward(selection) -> inverse(map_range) round-trips byte-exact
//                 across single-line / multi-line / cross-paragraph / UTF-8, and
//                 chrome lines are never landed on.
//
//   cmake --build build --target quire_selftest && ./build/quire_selftest

#include "core/Binding.hpp"
#include "core/Creep.hpp"
#include "core/Imposition.hpp"
#include "core/Paper.hpp"
#include "core/PlanSolver.hpp"
#include "core/Press.hpp"
#include "core/Profiles.hpp"
#include "core/Recents.hpp"
#include "core/Shortcuts.hpp"
#include "core/Signature.hpp"
#include "core/TargetAdvisor.hpp"
#include "core/TextMap.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace core = quire::core;

namespace {
int g_pass = 0, g_fail = 0;

// ── Stock fixtures with EXPLICIT calipers ────────────────────────────────────
// From s006 the shipped table's calipers are 0 (unmeasured), which is the
// honest state for a number nobody has put a rule to. But creep arithmetic has
// to be tested against a KNOWN thickness, so the tests carry their own stock
// rather than reading it out of the seed. A test whose fixture is the shipped
// table is a test that changes meaning the day Scott measures a ream -- and it
// would change silently, which is the worse half.
const core::Paper& fixture_20_50() {
    static const core::Paper p{"fixture 20/50, short grain",
                               core::inches(8.5), core::inches(11.0),
                               core::Grain::Short, core::inches(0.0038),
                               "20/50 lb bond/text"};
    return p;
}
const core::Paper& fixture_28_70() {
    static const core::Paper p{"fixture 28/70, short grain",
                               core::inches(8.5), core::inches(11.0),
                               core::Grain::Short, core::inches(0.0070),
                               "28/70 lb bond/text"};
    return p;
}
void check(const std::string& name, bool ok, const std::string& detail = "") {
    if (ok) { ++g_pass; std::cout << "  PASS  " << name; }
    else    { ++g_fail; std::cout << "  FAIL  " << name; }
    if (!detail.empty()) std::cout << "  (" << detail << ")";
    std::cout << "\n";
}

// The FORWARD mapping, mirroring what a viewer's selection() would do: a
// (al,ac)-(cl,cc) mark -> V byte endpoints -> codepoint range + quote. Returns
// the byte endpoints too, so the round-trip through map_range can be exact.
struct Fwd { int cp_start, cp_end, bstart, bend; std::string quote, V; };
Fwd forward(const std::vector<core::FlatLine>& flat, int al, int ac, int cl, int cc) {
    std::vector<int> off;
    std::string V = core::visible_text(flat, off);
    int bstart = off[static_cast<std::size_t>(al)] +
                 std::min(ac, static_cast<int>(flat[static_cast<std::size_t>(al)].text.size()));
    int bend   = off[static_cast<std::size_t>(cl)] +
                 std::min(cc, static_cast<int>(flat[static_cast<std::size_t>(cl)].text.size()));
    std::string quote = V.substr(static_cast<std::size_t>(bstart),
                                 static_cast<std::size_t>(bend - bstart));
    int cps = core::utf8_length(V.substr(0, static_cast<std::size_t>(bstart)));
    int cpe = cps + core::utf8_length(quote);
    return {cps, cpe, bstart, bend, quote, V};
}

// Assert map_range inverts forward(): endpoints mapped back through byte_off
// reproduce the forward byte endpoints and reconstruct the same quote.
void roundtrip(const std::vector<core::FlatLine>& flat,
               int al, int ac, int cl, int cc, const std::string& what) {
    Fwd f = forward(flat, al, ac, cl, cc);
    std::vector<int> off;
    (void)core::visible_text(flat, off);
    core::LineCol s, e;
    const bool ok = core::map_range(flat, f.cp_start, f.cp_end, s, e);
    check("textmap: " + what + " maps", ok);
    if (!ok) return;
    const int rb0 = off[static_cast<std::size_t>(s.line)] + s.col;
    const int rb1 = off[static_cast<std::size_t>(e.line)] + e.col;
    check("textmap: " + what + " round-trips byte-exact",
          rb0 == f.bstart && rb1 == f.bend,
          std::to_string(rb0) + "," + std::to_string(rb1) +
          " vs " + std::to_string(f.bstart) + "," + std::to_string(f.bend));
    check("textmap: " + what + " reconstructs quote",
          f.V.substr(static_cast<std::size_t>(rb0),
                     static_cast<std::size_t>(rb1 - rb0)) == f.quote);
}
}  // namespace

int main() {
    std::cout << "quire_selftest -- recents pump + textmap mapping\n";

    std::cout << "-----------------------------------------------\n";

    // -- Recents: list ops + JSON round-trip with prune -----------------------
    {
        std::vector<std::string> l;
        core::recents_add(l, "/a");
        core::recents_add(l, "/b");
        core::recents_add(l, "/c");
        check("recents: newest first", l.size() == 3 && l.front() == "/c");
        core::recents_add(l, "/a");
        check("recents: re-add moves to front (no dup)",
              l.size() == 3 && l.front() == "/a");
        core::recents_add(l, "/x/");
        check("recents: trailing slash normalised",
              std::find(l.begin(), l.end(), "/x") != l.end() &&
              std::find(l.begin(), l.end(), "/x/") == l.end());
        std::vector<std::string> cap;
        for (int i = 0; i < 20; ++i)
            core::recents_add(cap, "/p" + std::to_string(i), 8);
        check("recents: trim to max (8)", cap.size() == 8 && cap.front() == "/p19");

        const std::string base =
            (std::filesystem::temp_directory_path() / "quire_selftest_recents").string();
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        const std::string live = base + "/live";
        std::filesystem::create_directories(live, ec);
        const std::string file = base + "/recent.json";

        std::vector<std::string> to_save = {live, base + "/GONE"};
        check("recents: save ok", core::save_recents(file, to_save));
        auto loaded = core::load_recents(file);
        check("recents: load prunes the missing path",
              loaded.size() == 1 && loaded.front() == live);
        check("recents: missing file -> empty",
              core::load_recents(base + "/nope.json").empty());
    }

    // -- TextMap: forward/inverse round-trip ----------------------------------
    {
        // A scene as a viewer flattens it:
        //   0 "The Cellar"     title  (non-prose)
        //   1 ""               gap    (non-prose)
        //   2 "She opened the" prose, para_start   <- para 1, wrap 1
        //   3 "old iron door." prose               <- para 1, wrap 2
        //   4 "Caf\u00e9 dust." prose, para_start  <- para 2 (UTF-8: é)
        std::vector<core::FlatLine> flat = {
            {"The Cellar",     false, false},
            {"",               false, false},
            {"She opened the", true,  true },
            {"old iron door.", true,  false},
            {"Caf\xC3\xA9 dust.", true, true },
        };
        roundtrip(flat, 2, 0, 2, 14, "single line");
        roundtrip(flat, 2, 4, 3, 8,  "multi-line (soft wrap)");
        roundtrip(flat, 2, 0, 4, 10, "cross-paragraph");
        roundtrip(flat, 4, 0, 4, 6,  "UTF-8 span (accented)");

        // Chrome is never landed on: a range covering all prose starts on line 2.
        std::vector<int> off;
        (void)core::visible_text(flat, off);
        core::LineCol s, e;
        core::map_range(flat, 0, 3, s, e);
        check("textmap: start snaps to prose, never chrome", s.line == 2);

        // Degenerate / empty inputs fail cleanly.
        check("textmap: empty range rejected", !core::map_range(flat, 5, 5, s, e));
        std::vector<core::FlatLine> no_prose = {{"Title", false, false}};
        check("textmap: no prose -> false", !core::map_range(no_prose, 0, 3, s, e));
    }
    // -- Shortcuts: the registry paradigm, exercised ---------------------------
    // A seed's claim isn't a fact until a consumer exercises it. The registry's
    // whole promise is that a key and its advertised row can't drift, because
    // both read one list -- so the guard that matters is pure and lives here:
    // no two chords may collide. (App wires from this same list; ShortcutsDialog
    // renders from it.)
    {
        namespace sc = quire::core;

        check("shortcuts: format_accel renders modifiers + key",
              sc::format_accel("<Ctrl><Shift>n") == "Ctrl+Shift+N",
              sc::format_accel("<Ctrl><Shift>n"));
        check("shortcuts: format_accel maps a named key to its glyph",
              sc::format_accel("<Ctrl>question") == "Ctrl+?",
              sc::format_accel("<Ctrl>question"));

        {
            sc::ShortcutSpec derived; derived.accels = {"<Ctrl>question", "<Ctrl>slash"};
            check("shortcuts: display_keys derives + joins accels",
                  derived.display_keys() == "Ctrl+?  /  Ctrl+/",
                  derived.display_keys());
            sc::ShortcutSpec doc; doc.keys = "Click a recent";
            check("shortcuts: display_keys prefers an explicit key string",
                  doc.display_keys() == "Click a recent");
        }

        check("shortcuts: registry is populated",
              !sc::shortcut_registry().empty(),
              std::to_string(sc::shortcut_registry().size()) + " specs");
        check("shortcuts: registry is accel-collision-free",
              sc::find_accel_collisions().empty(),
              sc::find_accel_collisions().empty()
                  ? "clean" : sc::find_accel_collisions().front());

        // Sections authored A-Z + contiguous: the dialog walks linearly and
        // starts a heading on change, so a stray out-of-order row would split a
        // section into two headings.
        {
            std::vector<std::string> secs;
            for (const auto& r : sc::shortcut_registry())
                if (secs.empty() || secs.back() != r.section) secs.push_back(r.section);
            std::vector<std::string> sorted = secs;
            std::sort(sorted.begin(), sorted.end());
            check("shortcuts: sections are contiguous and A-Z ordered", secs == sorted);
        }

        // The doc-only half of the paradigm: a gesture row documents without
        // binding (no accels), but must still show keys.
        {
            bool ok = true, saw_doc_only = false;
            for (const auto& r : sc::shortcut_registry())
                if (r.action.empty()) {
                    saw_doc_only = true;
                    if (!r.accels.empty() || r.keys.empty()) ok = false;
                }
            check("shortcuts: a doc-only row binds nothing but still displays keys",
                  ok && saw_doc_only);
        }
    }



    // -- s002 chunk 1: the data model ----------------------------------------
    // Paper / Press / Binding / Signature. Pure arithmetic and pure data, so
    // every claim the headers make is checked here rather than trusted
    // (CANON: a claim in the doc isn't a fact until a consumer exercises it).
    {
        // Paper: units and the fold that defines the book.
        {
            core::Paper letter{"t", core::inches(8.5), core::inches(11.0),
                               core::Grain::Short, core::inches(0.0038), "20lb"};
            check("paper: letter is 612x792pt",
                  std::abs(letter.width_pt - 612.0) < 1e-9 &&
                  std::abs(letter.height_pt - 792.0) < 1e-9);
            check("paper: short/long edge don't care about field order",
                  std::abs(letter.short_edge_pt() - 612.0) < 1e-9 &&
                  std::abs(letter.long_edge_pt() - 792.0) < 1e-9);

            double lw = 0, lh = 0;
            core::half_fold_leaf(letter, lw, lh);
            check("paper: letter folds to 5.5x8.5",
                  std::abs(lw - core::inches(5.5)) < 1e-9 &&
                  std::abs(lh - core::inches(8.5)) < 1e-9,
                  std::to_string(lw) + "x" + std::to_string(lh));

            // The claim the whole stock choice rests on: short grain + a half
            // fold puts grain parallel to the spine, correct BY CONSTRUCTION.
            check("paper: short grain + half fold is correct by construction",
                  core::check_grain(letter, core::half_fold_axis(letter)) ==
                      core::GrainCheck::Correct);

            core::Paper wrong = letter;
            wrong.grain = core::Grain::Long;
            check("paper: long grain on the same fold is wrong way",
                  core::check_grain(wrong, core::half_fold_axis(wrong)) ==
                      core::GrainCheck::WrongWay);

            // Unknown is a third state, not a guess -- an unmarked ream must
            // not fire a false warning.
            core::Paper unmarked = letter;
            unmarked.grain = core::Grain::Unknown;
            check("paper: unmarked grain reports unknown, never a guess",
                  core::check_grain(unmarked, core::half_fold_axis(unmarked)) ==
                      core::GrainCheck::Unknown);
        }

        // Paper: the stock library.
        {
            check("paper: stock library is populated",
                  !core::paper_stock().empty(),
                  std::to_string(core::paper_stock().size()) + " stocks");
            const core::Paper* p = &fixture_20_50();
            check("paper: find_paper finds Scott's default", p != nullptr);
            check("paper: default stock has a caliper", p && p->has_caliper());
            check("paper: find_paper misses cleanly",
                  core::find_paper("no such ream") == nullptr);

            bool all_portrait = true, all_named = true;
            for (const auto& s : core::paper_stock()) {
                if (s.width_pt > s.height_pt) all_portrait = false;
                if (s.name.empty())           all_named = false;
            }
            check("paper: stock is authored portrait and named", all_portrait && all_named);
        }

        // Press: fit, rotation, and the measured-zero distinction.
        {
            const core::Press* text = core::find_press("Text press");
            check("press: text press exists", text != nullptr);
            check("press: text press is duplex with the 4pt back offset",
                  text && text->duplex && std::abs(text->back_offset.dx_pt - 4.0) < 1e-9);

            // "Never measured" is not "measured, came out zero".
            check("press: seeded offset is still uncalibrated",
                  text && !text->calibrated() && !text->back_offset.is_zero());

            const core::Paper* letter = &fixture_20_50();
            check("press: text press accepts letter", text && letter && text->accepts(*letter));

            const core::Paper* cover = core::find_paper("12x18 65lb cover, short grain");
            check("press: text press refuses 12x18", text && cover && !text->accepts(*cover));

            // Either orientation fits -- a press that takes 12x18 takes 18x12.
            const core::Press* cp = core::find_press("Cover press");
            core::Paper turned{"turned", core::inches(12.0), core::inches(18.0),
                               core::Grain::Short, 0.0, ""};
            check("press: cover press accepts its stock either way round",
                  cp && cp->accepts(turned));
            check("press: cover press rotates counter-clockwise",
                  cp && core::rotation_degrees(cp->sheet_rotation) == -90);
            check("press: find_press misses cleanly",
                  core::find_press("no such press") == nullptr);
        }

        // Binding: the constraint, not a preference.
        {
            using core::BindingMethod;
            check("binding: sewn will not offer 4pp",
                  !core::sig_size_allowed(BindingMethod::Sewn, 4));
            check("binding: perfect will",
                  core::sig_size_allowed(BindingMethod::Perfect, 4));
            check("binding: minimums are 8 and 4",
                  core::min_sig_pages(BindingMethod::Sewn) == 8 &&
                  core::min_sig_pages(BindingMethod::Perfect) == 4);
            check("binding: 10pp is nobody's signature",
                  !core::sig_size_allowed(BindingMethod::Sewn, 10) &&
                  !core::sig_size_allowed(BindingMethod::Perfect, 10));

            // Descending order is load-bearing: the solver prunes on it.
            bool desc = true, mult4 = true;
            for (auto m : {BindingMethod::Sewn, BindingMethod::Perfect}) {
                const auto& a = core::allowed_sig_pages(m);
                for (std::size_t i = 0; i < a.size(); ++i) {
                    if (a[i] % core::kPagesPerSheet != 0) mult4 = false;
                    if (i && a[i - 1] <= a[i])            desc = false;
                }
                if (a.back() != core::min_sig_pages(m)) desc = false;
            }
            check("binding: allowed sizes are descending multiples of 4, "
                  "ending at the minimum", desc && mult4);
        }

        // Signature: one gathering.
        {
            core::Signature s{1, 16};
            check("signature: 16pp is 4 sheets, 8 leaves, pages 1-16",
                  s.sheets() == 4 && s.leaves() == 8 && s.last_page() == 16);
            check("signature: contains is inclusive at both ends",
                  s.contains(1) && s.contains(16) && !s.contains(0) && !s.contains(17));
        }

        // The plan. 232pp at 16 is fourteen 16s and one 8, exactly -- the
        // worked example from ARCHITECTURE, and the reason the plan is a LIST.
        {
            std::vector<int> sizes(14, 16);
            sizes.push_back(8);

            core::SignaturePlan back =
                core::build_plan(sizes, 232, core::ShortSigPlacement::Back);
            check("plan: 232pp = 14x16 + 8, zero padding",
                  back.total_pages() == 232 && back.padding() == 0 &&
                  back.signature_count() == 15,
                  back.summary());
            check("plan: summary reads front-to-back", back.summary() == "14x16 + 8",
                  back.summary());
            check("plan: sheet count is pages/4", back.sheet_count() == 58);
            check("plan: valid under sewn", back.valid(core::BindingMethod::Sewn));

            // Start pages are contiguous with no gap or overlap -- the property
            // valid() exists to defend.
            int expect = 1; bool contiguous = true;
            for (const auto& sg : back.signatures) {
                if (sg.start_page != expect) contiguous = false;
                expect = sg.last_page() + 1;
            }
            check("plan: start pages are contiguous from 1", contiguous && expect == 233);

            // Scott's actual preference: the short gathering goes INSIDE the
            // book, not at the back. Same multiset, different book.
            core::SignaturePlan half =
                core::build_plan(sizes, 232, core::ShortSigPlacement::Halfway);
            check("plan: halfway puts the short sig mid-book",
                  half.summary() == "7x16 + 8 + 7x16", half.summary());
            check("plan: placement changes order, never page count",
                  half.total_pages() == back.total_pages() &&
                  half.signature_count() == back.signature_count());
            check("plan: halfway is still valid", half.valid(core::BindingMethod::Sewn));

            core::SignaturePlan front =
                core::build_plan(sizes, 232, core::ShortSigPlacement::Front);
            check("plan: front puts it first", front.summary() == "8 + 14x16",
                  front.summary());

            // Custom index is clamped, not trusted.
            core::SignaturePlan clamped =
                core::build_plan(sizes, 232, core::ShortSigPlacement::Custom, 999);
            check("plan: an out-of-range custom index clamps to the back",
                  clamped.summary() == "14x16 + 8", clamped.summary());
        }

        // Blanks land at the end of the FINAL signature -- and only there.
        {
            std::vector<int> sizes(14, 16);
            sizes.push_back(8);
            core::SignaturePlan p =
                core::build_plan(sizes, 230, core::ShortSigPlacement::Halfway);
            // Call the mutator FIRST: argument evaluation order is unspecified,
            // so building the detail string in the same call as the out-param
            // write is a coin toss on what gets reported.
            int f = 0, l = 0;
            const bool got = p.padding_range(f, l);
            check("plan: 230pp in a 232pp plan leaves 2 padding pages", p.padding() == 2);
            check("plan: the padding is the last two pages",
                  got && f == 231 && l == 232,
                  std::to_string(f) + "-" + std::to_string(l));
            check("plan: is_padding_page agrees at the boundary",
                  !p.is_padding_page(230) && p.is_padding_page(231) && p.is_padding_page(232));
            check("plan: the padding sits in the last gathering, not the short one",
                  p.signature_index_for(231) == p.signature_count() - 1);
            check("plan: a full plan reports no blank range",
                  !core::build_plan(sizes, 232).padding_range(f, l));
        }

        // valid() is the invariant guard, so prove it REJECTS.
        {
            std::vector<int> sizes(14, 16);
            sizes.push_back(8);
            check("plan: rejects a 4pp gathering under sewn",
                  !core::build_plan({16, 4}, 20).valid(core::BindingMethod::Sewn));
            check("plan: accepts the same under perfect",
                  core::build_plan({16, 4}, 20).valid(core::BindingMethod::Perfect));
            // A wholly blank gathering is never a valid plan. 220pp of content
            // in a 232pp plan is 12 padding pages -- which SWALLOWS a trailing 8pp
            // gathering but fits inside a trailing 16pp one. So the same
            // multiset is valid or not depending on where the short sig sits,
            // which is exactly why the solver's own invariant is the
            // order-independent one (padding < the SMALLEST size present).
            check("plan: rejects padding that swallows a trailing 8pp gathering",
                  !core::build_plan(sizes, 220, core::ShortSigPlacement::Back)
                       .valid(core::BindingMethod::Sewn));
            check("plan: the same padding is fine behind a 16pp gathering",
                  core::build_plan(sizes, 220, core::ShortSigPlacement::Halfway)
                      .valid(core::BindingMethod::Sewn));
            check("plan: rejects an empty plan",
                  !core::build_plan({}, 100).valid(core::BindingMethod::Sewn));
        }
    }

    // -- s002 chunk 2: the plan solver ---------------------------------------
    // The solver PROPOSES; Scott decides. So what's tested is that the
    // shortlist is honest -- every candidate legal, every candidate buildable,
    // the ranking stable and the reasoning reproducible -- not that it picks a
    // particular favourite.
    {
        using core::BindingMethod;

        // ARCHITECTURE's worked example. 232pp is fourteen 16s and one 8,
        // exactly, and that is what should surface at the top.
        {
            auto r = core::solve_plans(232, BindingMethod::Sewn);
            check("solver: 232pp sewn returns a shortlist", !r.empty(),
                  std::to_string(r.size()) + " candidates");
            check("solver: 232pp sewn tops out at 14x16 + 8",
                  !r.empty() && r.front().summary() == "14x16 + 8",
                  r.empty() ? "none" : r.front().summary());
            check("solver: the top pick wastes nothing and sews 15 gatherings",
                  !r.empty() && r.front().padding == 0 &&
                  r.front().signature_count() == 15);
        }

        // The judgement call the solver exists to surface. Under perfect
        // binding 236pp has TWO exact answers; the doc's argument is that one
        // fewer gathering wins. The solver must offer both and rank them that
        // way -- if it only offered the first, there'd be no decision to make.
        {
            auto r = core::solve_plans(236, BindingMethod::Perfect);
            int i_12 = -1, i_84 = -1;
            for (std::size_t i = 0; i < r.size(); ++i) {
                if (r[i].summary() == "14x16 + 12")    i_12 = static_cast<int>(i);
                if (r[i].summary() == "14x16 + 8 + 4") i_84 = static_cast<int>(i);
            }
            check("solver: 236pp perfect offers both exact answers",
                  i_12 >= 0 && i_84 >= 0);
            check("solver: both are exact -- neither wastes a page",
                  i_12 >= 0 && i_84 >= 0 &&
                  r[i_12].padding == 0 && r[i_84].padding == 0);
            check("solver: fewer gatherings wins the tie (15 beats 16)",
                  i_12 >= 0 && i_84 >= 0 && i_12 < i_84 &&
                  r[i_12].signature_count() == 15 &&
                  r[i_84].signature_count() == 16);
        }

        // Binding is a constraint, so it must bind the WHOLE list, not just the
        // top of it.
        {
            auto r = core::solve_plans(236, BindingMethod::Sewn);
            bool clean = true;
            for (const auto& c : r)
                for (int s : c.sizes)
                    if (!core::sig_size_allowed(BindingMethod::Sewn, s)) clean = false;
            check("solver: sewn never offers a 4pp gathering, anywhere in the list",
                  clean && !r.empty());
        }

        // The invariant, checked across a wide sweep rather than one lucky
        // input: no candidate may contain a gathering you could simply delete.
        {
            bool invariant = true, buildable = true, descending = true;
            const core::ShortSigPlacement places[] = {
                core::ShortSigPlacement::Front,   core::ShortSigPlacement::Quarter,
                core::ShortSigPlacement::Halfway, core::ShortSigPlacement::ThreeQuarter,
                core::ShortSigPlacement::Back};

            for (int pages = 1; pages <= 400; ++pages) {
                for (auto m : {BindingMethod::Sewn, BindingMethod::Perfect}) {
                    for (const auto& c : core::solve_plans(pages, m)) {
                        if (c.sizes.empty()) { invariant = false; continue; }
                        if (!std::is_sorted(c.sizes.begin(), c.sizes.end(),
                                            std::greater<int>()))
                            descending = false;
                        if (c.padding >= c.sizes.back())      invariant = false;
                        if (c.total_pages() < pages)         invariant = false;
                        if (c.padding != c.total_pages() - pages) invariant = false;
                        // The payoff of stating the invariant against the
                        // SMALLEST size: the plan stays valid wherever the
                        // binder decides to put the short gathering.
                        for (auto p : places)
                            if (!core::build_plan(c.sizes, pages, p).valid(m))
                                buildable = false;
                    }
                }
            }
            check("solver: candidates are descending", descending);
            check("solver: no candidate hides a deletable gathering "
                  "(1..400pp, both bindings)", invariant);
            check("solver: every candidate builds a valid plan at every "
                  "placement", buildable);
        }

        // A shortlist that reshuffles between runs isn't a shortlist -- the
        // "top pick" has to still be the top pick when the user comes back.
        {
            auto a = core::solve_plans(318, BindingMethod::Perfect);
            auto b = core::solve_plans(318, BindingMethod::Perfect);
            bool same = a.size() == b.size();
            for (std::size_t i = 0; same && i < a.size(); ++i)
                if (a[i].sizes != b[i].sizes || a[i].padding != b[i].padding) same = false;
            check("solver: ranking is deterministic across runs", same && !a.empty());

            bool ordered = true;
            for (std::size_t i = 1; i < a.size(); ++i)
                if (core::better_plan(a[i], a[i - 1])) ordered = false;
            check("solver: the returned list is actually in ranked order", ordered);

            bool irreflexive = true;
            for (const auto& c : a) if (core::better_plan(c, c)) irreflexive = false;
            check("solver: better_plan is irreflexive", irreflexive);
        }

        // Odd page counts. A book that isn't a multiple of four must still get
        // a plan, and the padding has to be counted from the real page count.
        {
            auto r = core::solve_plans(230, BindingMethod::Sewn);
            check("solver: 230pp still plans", !r.empty());
            check("solver: 230pp pads to the next whole sheet, 2 padding pages",
                  !r.empty() && r.front().padding == 2 &&
                  r.front().total_pages() == 232,
                  r.empty() ? "none" : r.front().summary());
        }

        // Degenerate inputs, which is where a solver usually hangs or lies.
        {
            check("solver: zero pages plans nothing",
                  core::solve_plans(0, BindingMethod::Sewn).empty());
            check("solver: a negative page count plans nothing",
                  core::solve_plans(-5, BindingMethod::Sewn).empty());

            auto one = core::solve_plans(1, BindingMethod::Sewn);
            check("solver: a 1-page book becomes the smallest legal gathering",
                  !one.empty() && one.front().summary() == "8" &&
                  one.front().padding == 7,
                  one.empty() ? "none" : one.front().summary());

            core::SolveOptions few;
            few.max_results = 3;
            check("solver: max_results is respected",
                  core::solve_plans(232, BindingMethod::Sewn, few).size() == 3);
        }

        // Candidate arithmetic, including the tie rule that decides which
        // gatherings read as "the odd ones".
        {
            core::PlanCandidate c;
            c.sizes = {16, 16, 16, 8};
            check("candidate: pages, sheets and summary agree",
                  c.total_pages() == 56 && c.sheet_count() == 14 &&
                  c.summary() == "3x16 + 8", c.summary());
            check("candidate: the 8 is the odd one out",
                  c.modal_size() == 16 && c.odd_signatures() == 1 &&
                  c.distinct_sizes() == 2);

            // Even split: the larger size is the norm and the smaller ones are
            // the exceptions, not the other way round.
            core::PlanCandidate tie;
            tie.sizes = {16, 16, 8, 8};
            check("candidate: an even split reads as 16s with odd 8s",
                  tie.modal_size() == 16 && tie.odd_signatures() == 2);
        }

        // The parts budget is what keeps enumeration cheap at any length: every
        // candidate sits within a few gatherings of the all-largest baseline,
        // so a long book is a handful of substitutions, not a partition space.
        {
            core::SolveOptions opt;
            auto r = core::solve_plans(2000, BindingMethod::Perfect);
            const int baseline = (2000 + 15) / 16;
            bool budgeted = !r.empty();
            for (const auto& c : r)
                if (c.signature_count() > baseline + opt.extra_signatures)
                    budgeted = false;
            check("solver: a 2000pp book stays inside the signature budget",
                  budgeted, r.empty() ? "none" : r.front().summary());
        }
    }

    // -- s003: the target advisor ---------------------------------------------
    // The solver run backwards. These tests are anchored on Scott's own book
    // wherever they can be, because the advisor exists to serve a process we
    // MEASURED rather than a shape we guessed at: 208pp, 13x16 exactly, reached
    // by tracking ~90% of the paragraphs.
    {
        using core::BindingMethod;

        // The headline. His finished extent must report as already-clean,
        // already-uniform, and zero pages away -- if the advisor cannot say
        // "you are there" about the one book we have real numbers for, it is
        // answering the wrong question.
        {
            auto t = core::advise_targets(208, BindingMethod::Sewn);
            check("advisor: Scott's 208pp book has a target list", !t.empty());
            check("advisor: 208pp is offered at zero distance",
                  !t.empty() && t.front().pages == 208 && t.front().delta == 0 &&
                      t.front().is_current());
            check("advisor: 208pp reads as 13x16",
                  !t.empty() && t.front().plan.summary() == "13x16",
                  t.empty() ? "none" : t.front().plan.summary());
            check("advisor: 208pp is uniform -- no short gathering",
                  !t.empty() && t.front().uniform);
            check("advisor: a clean target never carries padding",
                  !t.empty() && t.front().plan.padding == 0);
            check("advisor: the current extent describes without a distance clause",
                  !t.empty() && t.front().describe() == "208 -- 13x16",
                  t.empty() ? "none" : t.front().describe());
        }

        // The shape stated in the handoff, verbatim: from 203, 208 needs five
        // more pages and 200 needs three fewer. Both must be present, with the
        // right plans and the right signs.
        {
            auto t = core::advise_targets(203, BindingMethod::Sewn);
            auto at = [&](int pages) -> const core::PageTarget* {
                for (const auto& x : t) if (x.pages == pages) return &x;
                return nullptr;
            };
            const core::PageTarget* p208 = at(208);
            const core::PageTarget* p200 = at(200);
            check("advisor: from 203, 208 is on the list and is 5 pages longer",
                  p208 && p208->delta == 5 && p208->plan.summary() == "13x16",
                  p208 ? p208->describe() : "absent");
            check("advisor: from 203, 200 is on the list and is 3 pages shorter",
                  p200 && p200->delta == -3 && p200->plan.summary() == "12x16 + 8",
                  p200 ? p200->describe() : "absent");
            check("advisor: 200 is mixed, 208 is uniform",
                  p200 && p208 && !p200->uniform && p208->uniform);

            // Nearest-first, and the nearest from 203 is 204 (+1) -- NOT the
            // uniform one. The advisor is not allowed to hide a cheap mixed
            // target behind an expensive tidy one; that trade is Scott's.
            check("advisor: the nearest target from 203 is 204, one page away",
                  !t.empty() && t.front().pages == 204 && t.front().delta == 1,
                  t.empty() ? "none" : t.front().describe());
            bool by_distance = true;
            for (std::size_t i = 1; i < t.size(); ++i)
                if (std::abs(t[i].delta) < std::abs(t[i - 1].delta))
                    by_distance = false;
            check("advisor: the list is ordered by distance, nearest first",
                  by_distance);
        }

        // Every offered target must actually be buildable at that extent with
        // no invented pages -- the advisor's one hard promise. Swept, because a
        // promise checked at one page count is an anecdote.
        {
            bool clean = true, buildable = true;
            std::string bad;
            for (int pages = 1; pages <= 400; ++pages)
                for (BindingMethod m : {BindingMethod::Sewn, BindingMethod::Perfect})
                    for (const auto& t : core::advise_targets(pages, m)) {
                        if (t.plan.padding != 0 || t.plan.total_pages() != t.pages) {
                            clean = false;
                            if (bad.empty()) bad = std::to_string(pages) + "->" +
                                                   std::to_string(t.pages);
                        }
                        if (t.delta != t.pages - pages) clean = false;
                        core::SignaturePlan p =
                            core::build_plan(t.plan.sizes, t.pages);
                        if (!p.valid(m) || p.padding() != 0) buildable = false;
                    }
            check("advisor: every target across 1..400pp lands with zero padding",
                  clean, bad.empty() ? "" : "first bad: " + bad);
            check("advisor: every target builds into a valid, unpadded plan",
                  buildable);
        }

        // The binding constraint reaches through. Perfect binding allows 4pp
        // gatherings, so it can land on extents sewn cannot -- 4pp itself being
        // the clearest case.
        {
            auto sewn    = core::advise_targets(4, BindingMethod::Sewn);
            auto perfect = core::advise_targets(4, BindingMethod::Perfect);
            bool sewn_has_4 = false, perfect_has_4 = false;
            for (const auto& t : sewn)    if (t.pages == 4) sewn_has_4 = true;
            for (const auto& t : perfect) if (t.pages == 4) perfect_has_4 = true;
            check("advisor: sewn cannot land on 4pp -- a folio tears out",
                  !sewn_has_4);
            check("advisor: perfect binding can", perfect_has_4);
        }

        // Radius and direction are real limits, not decoration.
        {
            core::AdviseOptions tight;
            tight.search_radius = 4;
            auto t = core::advise_targets(203, BindingMethod::Sewn, tight);
            bool inside = true;
            for (const auto& x : t) if (std::abs(x.delta) > 4) inside = false;
            check("advisor: the search radius is respected", inside);

            core::AdviseOptions longer_only;
            longer_only.allow_shorter = false;
            auto up = core::advise_targets(203, BindingMethod::Sewn, longer_only);
            bool all_up = !up.empty();
            for (const auto& x : up) if (x.delta < 0) all_up = false;
            check("advisor: allow_shorter=false offers only longer extents",
                  all_up);

            core::AdviseOptions few;
            few.max_results = 2;
            check("advisor: max_results is respected",
                  core::advise_targets(203, BindingMethod::Sewn, few).size() == 2);
        }

        // nearest_uniform_target searches wide on purpose. From 203 the uniform
        // answer is 208, and it must be found even when a shortlist would have
        // truncated before reaching it.
        {
            core::PageTarget u;
            const bool got = core::nearest_uniform_target(203, BindingMethod::Sewn, u);
            check("advisor: the nearest uniform target from 203 is 208", got &&
                  u.pages == 208 && u.uniform && u.plan.summary() == "13x16",
                  got ? u.describe() : "none");

            core::AdviseOptions capped;
            capped.max_results = 1;   // would hide it if the search honoured the cap
            core::PageTarget u2;
            check("advisor: it is found regardless of the shortlist cap",
                  core::nearest_uniform_target(203, BindingMethod::Sewn, u2, capped) &&
                      u2.pages == 208);

            core::PageTarget u3;
            core::AdviseOptions blind;
            blind.search_radius = 1;  // 208 is 5 away; nothing uniform in range
            check("advisor: no uniform extent in range reports honestly, not "
                  "by widening the search",
                  !core::nearest_uniform_target(203, BindingMethod::Sewn, u3, blind));
        }

        // ── The extent verdict: three states, and the middle one is the point ──
        // A boolean "does it fit" folds ShortSignature into the bad answer and
        // tells Scott to go fix a book that is already correct. These tests
        // exist mostly to stop that collapse happening later.
        {
            // Assess FIRST, then check. `check(cond, r.headline())` evaluates
            // its arguments in an unspecified order, so a report filled inside
            // the condition may be printed from before it was filled -- a test
            // that passes while printing the previous case's evidence. The
            // trace channel is the only one this file has; it does not get to
            // lie.
            core::ExtentReport r;
            auto assess = [&](int pages, BindingMethod m) {
                r = core::ExtentReport{};
                return core::assess_extent(pages, m, r);
            };

            bool ok = assess(208, BindingMethod::Sewn);
            check("extent: 208pp is complete -- 13x16, nothing short",
                  ok && r.fit == core::ExtentFit::Complete &&
                      r.padding == 0 && r.short_signatures == 0 &&
                      r.plan.summary() == "13x16",
                  r.headline());

            ok = assess(200, BindingMethod::Sewn);
            check("extent: 200pp is an exact fit WITH a short gathering",
                  ok && r.fit == core::ExtentFit::ShortSignature &&
                      r.padding == 0 && r.short_signatures == 1 &&
                      r.plan.summary() == "12x16 + 8",
                  r.headline());
            check("extent: a short gathering is still exact -- nothing to pad",
                  ok && r.exact());

            ok = assess(203, BindingMethod::Sewn);
            check("extent: 203pp needs padding, and says how much",
                  ok && r.fit == core::ExtentFit::NeedsPadding &&
                      r.padding == 1 && !r.exact(),
                  r.headline());

            ok = assess(201, BindingMethod::Sewn);
            check("extent: 201pp is three pages short of complete",
                  ok && r.fit == core::ExtentFit::NeedsPadding && r.padding == 3,
                  r.headline());

            // Padding wins over uniformity when a plan is both. Saying "it is
            // uniform" about a plan Quire would invent pages for is the wrong
            // headline even when it is true.
            ok = assess(205, BindingMethod::Sewn);
            check("extent: a padded plan reports NeedsPadding even if uniform",
                  ok && r.fit == core::ExtentFit::NeedsPadding &&
                      r.plan.distinct_sizes() == 1,
                  r.headline());

            check("extent: zero pages has no verdict",
                  !core::assess_extent(0, BindingMethod::Sewn, r));
            check("extent: a negative page count has no verdict",
                  !core::assess_extent(-5, BindingMethod::Sewn, r));
        }

        // The verdict and the advisor are two readings of one fact and must
        // never disagree. Swept, because this is the drift that would matter:
        // a document called "complete" on one page and absent from the target
        // list on another would be Quire contradicting itself out loud.
        {
            bool agrees = true;
            std::string bad;
            for (int pages = 1; pages <= 400; ++pages)
                for (BindingMethod m : {BindingMethod::Sewn, BindingMethod::Perfect}) {
                    core::ExtentReport r;
                    if (!core::assess_extent(pages, m, r)) continue;
                    // Exact <=> the advisor offers this very extent at delta 0.
                    bool offered_here = false, offered_uniform = false;
                    for (const auto& t : core::advise_targets(pages, m))
                        if (t.is_current()) {
                            offered_here    = true;
                            offered_uniform = t.uniform;
                        }
                    if (r.exact() != offered_here) {
                        agrees = false;
                        if (bad.empty()) bad = "exactness at " + std::to_string(pages);
                    }
                    // Complete <=> that entry is the uniform one.
                    if (offered_here &&
                        (r.fit == core::ExtentFit::Complete) != offered_uniform) {
                        agrees = false;
                        if (bad.empty()) bad = "uniformity at " + std::to_string(pages);
                    }
                    // The padding number is the solver's, not a second count.
                    core::SignaturePlan p = core::build_plan(r.plan.sizes, pages);
                    if (p.padding() != r.padding) {
                        agrees = false;
                        if (bad.empty()) bad = "padding at " + std::to_string(pages);
                    }
                }
            check("extent: the verdict and the advisor agree across 1..400pp",
                  agrees, bad.empty() ? "" : "first disagreement: " + bad);
        }

        // Degenerate inputs, same discipline as the solver.
        {
            check("advisor: zero pages advises nothing",
                  core::advise_targets(0, BindingMethod::Sewn).empty());
            check("advisor: a negative page count advises nothing",
                  core::advise_targets(-5, BindingMethod::Sewn).empty());
            check("advisor: a radius of zero on an unclean extent finds nothing",
                  core::advise_targets(203, BindingMethod::Sewn,
                                       core::AdviseOptions{0, 8, true}).empty());
            core::PageTarget u;
            check("advisor: an unadvisable extent has no uniform target either",
                  !core::nearest_uniform_target(0, BindingMethod::Sewn, u));
        }

        // The advisor must not re-implement the ranking. If it ever grows its
        // own copy, this is the test that catches the drift: the plan it offers
        // at an extent has to be the plan solve_plans() would have named there.
        {
            bool agrees = true;
            for (int pages : {97, 150, 203, 208, 317, 512})
                for (const auto& t : core::advise_targets(pages, BindingMethod::Sewn)) {
                    auto direct = core::solve_plans(t.pages, BindingMethod::Sewn);
                    if (direct.empty() || direct.front().sizes != t.plan.sizes)
                        agrees = false;
                }
            check("advisor: every offered plan is the solver's own top pick",
                  agrees);
        }
    }

    // -- s002 chunk 3: creep --------------------------------------------------
    // The arithmetic the whole SignaturePlan shape was for: push-out depends on
    // sheet count, so it is per-signature and no single transform expresses it.
    {
        const core::Paper* bond = &fixture_20_50();
        check("creep: 20lb bond stock is available to measure against",
              bond != nullptr && bond->has_caliper());

        // ARCHITECTURE's worked numbers, with the formula corrected to
        // `k x caliper` (Scott confirmed the example over the doc's `/2`).
        // 8 sheets of 0.0038in: the innermost moves ~1.9pt, the doc's "2pt".
        {
            core::Signature s32{1, 32};
            core::CreepReport r = core::creep_for(s32, *bond);
            check("creep: a 32pp gathering is 8 sheets", r.sheets == 8);
            check("creep: 32pp on 20lb bond pushes out ~2pt",
                  r.max_shift_pt > 1.85 && r.max_shift_pt < 1.95,
                  std::to_string(r.max_shift_pt) + "pt");
            check("creep: ~2pt is worth compensating", r.compensate);
        }

        // And the other half of the same claim: at 16pp it is under a point and
        // deliberately NOT compensated -- but the number is still reported, so
        // the decision is visible rather than mysterious.
        {
            core::Signature s16{1, 16};
            core::CreepReport r = core::creep_for(s16, *bond);
            check("creep: 16pp on 20lb bond is under a point",
                  r.max_shift_pt > 0.0 && r.max_shift_pt < 1.0,
                  std::to_string(r.max_shift_pt) + "pt");
            check("creep: under the threshold, so not compensated", !r.compensate);
            check("creep: but the value is still reported, not suppressed",
                  r.measurable && r.max_shift_pt > 0.0);
        }

        // Per-signature, which is the whole point: half the sheets, half the
        // push-out. A uniform book-wide transform cannot say this.
        {
            core::CreepReport big   = core::creep_for(core::Signature{1, 16}, *bond);
            core::CreepReport small = core::creep_for(core::Signature{17, 8}, *bond);
            check("creep: an 8pp gathering has its own, smaller curve",
                  small.max_shift_pt < big.max_shift_pt && small.max_shift_pt > 0.0,
                  std::to_string(small.max_shift_pt) + "pt vs " +
                  std::to_string(big.max_shift_pt) + "pt");
        }

        // The profile the placement engine and the preview will both consume.
        {
            std::vector<double> p = core::creep_profile(core::Signature{1, 16}, *bond);
            check("creep: the profile has one entry per sheet", p.size() == 4);
            check("creep: the outermost sheet does not move",
                  !p.empty() && p.front() == 0.0);
            bool rising = true;
            for (std::size_t i = 1; i < p.size(); ++i)
                if (!(p[i] > p[i - 1])) rising = false;
            check("creep: shift grows monotonically inward", rising);
            check("creep: the last profile entry is the reported maximum",
                  !p.empty() &&
                  std::abs(p.back() -
                           core::creep_for(core::Signature{1, 16}, *bond).max_shift_pt) < 1e-12);
        }

        // A single sheet wraps nothing, so it cannot creep.
        {
            core::CreepReport r = core::creep_for(core::Signature{1, 4}, *bond);
            check("creep: a single-sheet gathering has no push-out",
                  r.sheets == 1 && r.max_shift_pt == 0.0 && !r.compensate);
        }

        // "We haven't measured this ream" is not "this ream doesn't move".
        {
            core::Paper unmeasured{"unmeasured", core::inches(8.5), core::inches(11.0),
                                   core::Grain::Short, 0.0, ""};
            core::CreepReport r = core::creep_for(core::Signature{1, 32}, unmeasured);
            check("creep: an unmeasured stock reports not-measurable, not zero",
                  !r.measurable && !r.compensate);
            check("creep: and its profile is all zeroes rather than a guess",
                  core::creep_profile(core::Signature{1, 32}, unmeasured) ==
                      std::vector<double>(8, 0.0));
        }

        // Thicker stock crosses the line where thin stock doesn't -- the
        // threshold is about the paper, not about the signature size.
        //
        // 70lb text at 16pp lands on 1.512pt against a 1.5pt threshold: it
        // compensates, by twelve thousandths of a point. That is not a comfort
        // margin, and it is recorded here rather than smoothed over, because it
        // says the default threshold is doing real work at exactly the sizes
        // Scott prints. If the default ever moves, this is the test that will
        // notice.
        {
            const core::Paper* text = &fixture_28_70();
            core::Signature s16{1, 16};
            check("creep: 70lb text is thicker than 20lb bond",
                  text && text->caliper_pt > bond->caliper_pt);
            core::CreepReport r16 = core::creep_for(s16, *text);
            check("creep: 70lb text at 16pp sits right on the threshold",
                  text && r16.compensate &&
                  r16.max_shift_pt > 1.5 && r16.max_shift_pt < 1.6,
                  std::to_string(r16.max_shift_pt) + "pt vs 1.5pt threshold");
            check("creep: the same stock at 16pp would be ignored on a looser "
                  "threshold", text && !core::creep_for(s16, *text, 2.0).compensate);
            check("creep: at 32pp it clears the line comfortably",
                  text && core::creep_for(core::Signature{1, 32}, *text).compensate);
        }

        // The threshold is a parameter, not a hardcode.
        {
            core::Signature s16{1, 16};
            check("creep: a stricter threshold changes the verdict, not the value",
                  core::creep_for(s16, *bond, 0.5).compensate &&
                  !core::creep_for(s16, *bond).compensate &&
                  core::creep_for(s16, *bond, 0.5).max_shift_pt ==
                      core::creep_for(s16, *bond).max_shift_pt);
        }
    }


    // ─────────────────────────────────────────────────────────────────────────
    // s004 -- the placement engine. THE MILESTONE'S GATE is that the preview and
    // the exporter read one model, so this section tests the model and not a
    // rendering of it: if these pass, both consumers are correct or neither is.
    //
    // NOTE THE HARNESS SHAPE. Every `check` here computes its evidence into a
    // named local on its own line first. Argument evaluation order is
    // unspecified, and s003 caught a version of this file where the condition
    // filled the struct the evidence string was read from -- every case passed
    // while printing the PREVIOUS case's evidence. All green, all lying.
    // ─────────────────────────────────────────────────────────────────────────
    std::cout << "\n== s004: imposition -- folding arithmetic ==\n";
    {
        // The table a bench check reproduces in thirty seconds: fold four
        // sheets, number the pages, compare. If this is wrong the book is
        // misbound and nothing downstream can save it.
        const int expect[4][4] = {
            // front-left, front-right, back-left, back-right
            {16,  1,  2, 15},
            {14,  3,  4, 13},
            {12,  5,  6, 11},
            {10,  7,  8,  9},
        };
        bool all_ok = true;
        std::string first_bad;
        for (int k = 0; k < 4; ++k) {
            int fl = 0, fr = 0, bl = 0, br = 0;
            const bool okf = core::fold_pages(16, k, core::SheetSide::Front, fl, fr);
            const bool okb = core::fold_pages(16, k, core::SheetSide::Back,  bl, br);
            const bool row = okf && okb && fl == expect[k][0] && fr == expect[k][1] &&
                             bl == expect[k][2] && br == expect[k][3];
            if (!row && first_bad.empty())
                first_bad = "sheet " + std::to_string(k) + ": " +
                            std::to_string(fl) + "|" + std::to_string(fr) + "  " +
                            std::to_string(bl) + "|" + std::to_string(br);
            all_ok = all_ok && row;
        }
        check("fold: a 16pp gathering folds to the hand-checkable table", all_ok,
              first_bad.empty() ? "16|1 2|15 / 14|3 4|13 / 12|5 6|11 / 10|7 8|9"
                                : first_bad);

        int fl = 0, fr = 0;
        const bool outer = core::fold_pages(16, 0, core::SheetSide::Front, fl, fr);
        check("fold: the outermost sheet carries the last page and the first",
              outer && fl == 16 && fr == 1);
        int il = 0, ir = 0;
        const bool inner = core::fold_pages(16, 3, core::SheetSide::Back, il, ir);
        check("fold: the innermost sheet's back is the centre spread",
              inner && il == 8 && ir == 9);

        // A single folio -- the 4pp perfect-binding case, where "nested" has
        // nothing to nest.
        int sl = 0, sr = 0, sbl = 0, sbr = 0;
        const bool folio = core::fold_pages(4, 0, core::SheetSide::Front, sl, sr) &&
                           core::fold_pages(4, 0, core::SheetSide::Back, sbl, sbr);
        check("fold: a 4pp folio is 4|1 front, 2|3 back",
              folio && sl == 4 && sr == 1 && sbl == 2 && sbr == 3);

        check("fold: an out-of-range sheet is refused, not clamped",
              !core::fold_pages(16, 4, core::SheetSide::Front, fl, fr) &&
              !core::fold_pages(16, -1, core::SheetSide::Front, fl, fr));
        check("fold: a gathering that isn't a multiple of 4 is refused",
              !core::fold_pages(14, 0, core::SheetSide::Front, fl, fr));

        // THE INVARIANT THAT MATTERS: every page of the gathering appears
        // exactly once. A folding scheme that drops or doubles a page is a
        // misbound book, and no amount of correct-looking spot checks catches
        // it the way a completeness sweep does.
        bool sweep_ok = true;
        std::string sweep_detail;
        for (int n : {4, 8, 12, 16}) {
            std::vector<int> seen(static_cast<std::size_t>(n) + 1, 0);
            for (int k = 0; k < n / 4; ++k) {
                int a = 0, b = 0, c = 0, d = 0;
                core::fold_pages(n, k, core::SheetSide::Front, a, b);
                core::fold_pages(n, k, core::SheetSide::Back,  c, d);
                for (int pg : {a, b, c, d})
                    if (pg >= 1 && pg <= n) ++seen[static_cast<std::size_t>(pg)];
            }
            for (int pg = 1; pg <= n; ++pg)
                if (seen[static_cast<std::size_t>(pg)] != 1) {
                    sweep_ok = false;
                    if (sweep_detail.empty())
                        sweep_detail = std::to_string(n) + "pp: page " +
                                       std::to_string(pg) + " appears " +
                                       std::to_string(seen[static_cast<std::size_t>(pg)]) +
                                       " time(s)";
                }
        }
        check("fold: every page of a 4/8/12/16pp gathering appears exactly once",
              sweep_ok, sweep_detail.empty() ? "no page dropped or doubled" : sweep_detail);

        // Recto and verso of one leaf are consecutive -- the other half of the
        // same guarantee, stated the way a binder would state it.
        bool leaf_ok = true;
        for (int k = 0; k < 4; ++k) {
            int a = 0, b = 0, c = 0, d = 0;
            core::fold_pages(16, k, core::SheetSide::Front, a, b);
            core::fold_pages(16, k, core::SheetSide::Back,  c, d);
            leaf_ok = leaf_ok && (d == a - 1) && (c == b + 1);
        }
        check("fold: each leaf's recto and verso are consecutive pages", leaf_ok);
    }

    std::cout << "\n== s004: imposition -- Scott's book on Scott's stock ==\n";
    {
        // 208pp, 13x16, sewn, on 8.5x11 short grain folded to 5.5x8.5. Anchored
        // on the real book for the same reason the advisor's tests are: the
        // engine exists to serve a workflow that was measured, not a shape that
        // was guessed.
        const core::Paper* stock = &fixture_28_70();
        core::SignaturePlan plan =
            core::build_plan(std::vector<int>(13, 16), 208);
        core::ImposeOptions opts;
        opts.source_width_pt  = core::inches(5.5);
        opts.source_height_pt = core::inches(8.5);
        opts.apply_creep      = false;   // geometry first; creep gets its own block

        core::Press flat;                // no press effects in the way yet
        flat.duplex    = true;
        flat.back_turn = core::DuplexBack::Aligned;

        check("impose: the anchor plan is 13x16 and valid",
              stock && plan.valid(core::BindingMethod::Sewn) &&
              plan.summary() == "13x16",
              plan.summary());

        core::ImposedBook book = core::impose(plan, *stock, flat, opts);

        const int sides  = book.side_count();
        const int sheets = book.sheet_count();
        check("impose: 208pp is 52 sheets, 104 printed sides",
              sheets == 52 && sides == 104,
              std::to_string(sheets) + " sheets / " + std::to_string(sides) + " sides");

        const double w = book.sheet_width_pt, h = book.sheet_height_pt;
        check("impose: the imposed sheet is landscape 11x8.5",
              std::abs(w - core::inches(11.0)) < 0.001 &&
              std::abs(h - core::inches(8.5)) < 0.001,
              std::to_string(w) + " x " + std::to_string(h) + "pt");

        const core::SheetFit fit = book.fit;
        const double sx = book.slack_x_pt, sy = book.slack_y_pt;
        check("impose: 5.5x8.5 on 8.5x11 fills the sheet EXACTLY -- the middle "
              "state, and it is Scott's normal case",
              fit == core::SheetFit::Exact &&
              std::abs(sx) < 0.001 && std::abs(sy) < 0.001,
              std::string(core::sheet_fit_name(fit)) + ", slack " +
                  std::to_string(sx) + " x " + std::to_string(sy) + "pt");

        // Flat, with no creep and no offset, nothing crosses the fold and
        // nothing has room to spare: the gutter is exactly zero.
        const double gut = book.min_gutter_pt;
        check("impose: flat on an exact sheet, no page reaches past the fold",
              std::abs(gut) < 0.001, std::to_string(gut) + "pt");

        // THE COMPLETENESS SWEEP, at book scale. Every page of the book lands
        // exactly once, on exactly one side of one sheet.
        std::vector<int> seen(209, 0);
        for (const auto& s : book.sheets) {
            if (s.left.page  >= 1 && s.left.page  <= 208) ++seen[static_cast<std::size_t>(s.left.page)];
            if (s.right.page >= 1 && s.right.page <= 208) ++seen[static_cast<std::size_t>(s.right.page)];
        }
        int wrong = 0, first_wrong = 0;
        for (int p = 1; p <= 208; ++p)
            if (seen[static_cast<std::size_t>(p)] != 1) {
                if (!wrong) first_wrong = p;
                ++wrong;
            }
        check("impose: all 208 pages land exactly once across the whole book",
              wrong == 0,
              wrong ? "page " + std::to_string(first_wrong) + " lands " +
                          std::to_string(seen[static_cast<std::size_t>(first_wrong)]) + " time(s)"
                    : "no page dropped or doubled");

        // Sheet 1 of signature 1, front, is the one Scott would look at first --
        // and it carries 16 | 1, NOT 208 | 1. Page 208 is nowhere near page 1 in
        // this book: it is the last page of the THIRTEENTH gathering, and the
        // wrap-the-whole-book pairing every saddle-stitch tool produces is
        // exactly what a sewn book of thirteen quires does not do. That
        // distinction is the plan-is-a-list model earning itself, so it is
        // asserted rather than assumed. (This test was written the wrong way
        // round first and the engine caught it, which is the right direction
        // for that mistake to travel.)
        const core::ImposedSheet& first = book.sheets.front();
        check("impose: the first sheet's front carries 16 | 1 -- the first "
              "gathering's own ends, not the book's",
              first.left.page == 16 && first.right.page == 1 &&
              first.side == core::SheetSide::Front,
              std::to_string(first.left.page) + " | " + std::to_string(first.right.page));
        const core::ImposedSheet& second = book.sheets[1];
        check("impose: its back carries 2 | 15, in print order right after it",
              second.side == core::SheetSide::Back &&
              second.left.page == 2 && second.right.page == 15,
              std::to_string(second.left.page) + " | " + std::to_string(second.right.page));

        // Page 208 lands on the outermost sheet of the LAST gathering, beside
        // page 193 -- the same relationship, one quire along.
        int last_ix = -1; bool last_left = false;
        const bool found208 = book.locate(208, last_ix, last_left);
        const core::ImposedSheet& last_sheet =
            book.sheets[static_cast<std::size_t>(found208 ? last_ix : 0)];
        check("impose: page 208 sits with 193 in the thirteenth gathering, "
              "not with page 1",
              found208 && last_sheet.signature_index == 12 &&
              last_sheet.sheet_index == 0 && last_sheet.left.page == 208 &&
              last_sheet.right.page == 193,
              std::to_string(last_sheet.left.page) + " | " +
                  std::to_string(last_sheet.right.page) + ", gathering " +
                  std::to_string(last_sheet.signature_index + 1));

        // Signature 2 starts at page 17 and its outermost sheet reflects that:
        // the local arithmetic is offset by start_page, not restarted.
        const auto sig2 = book.sides_of_signature(1);
        const bool sig2_ok = sig2.size() == 8 && sig2.front()->left.page == 32 &&
                             sig2.front()->right.page == 17;
        check("impose: gathering 2 is 8 sides and opens 32 | 17", sig2_ok,
              sig2.empty() ? "no sides" : std::to_string(sig2.front()->left.page) +
                  " | " + std::to_string(sig2.front()->right.page));

        // locate() is the question the preview asks when Scott clicks a
        // thumbnail: which sheet is this page on?
        int side_ix = -1; bool is_left = false;
        const bool found = book.locate(15, side_ix, is_left);
        const int landed = found ? (is_left ? book.sheets[static_cast<std::size_t>(side_ix)].left.page
                                            : book.sheets[static_cast<std::size_t>(side_ix)].right.page)
                                 : -1;
        check("impose: locate(15) finds the slot that actually holds page 15",
              found && landed == 15, "side " + std::to_string(side_ix));

        bool locate_all = true;
        for (int p = 1; p <= 208 && locate_all; ++p) {
            int ix = -1; bool L = false;
            if (!book.locate(p, ix, L)) { locate_all = false; break; }
            const core::ImposedSheet& s = book.sheets[static_cast<std::size_t>(ix)];
            locate_all = (L ? s.left.page : s.right.page) == p;
        }
        check("impose: locate round-trips for every page in the book", locate_all);

        // No placement is ever scaled. This is the line that separates Quire
        // from pdfbook2, so it is asserted rather than assumed.
        bool unscaled = true;
        for (const auto& s : book.sheets) {
            const core::Matrix2D ml = s.left.matrix(), mr = s.right.matrix();
            unscaled = unscaled && ml.a == 1.0 && ml.d == 1.0 && ml.b == 0.0 && ml.c == 0.0 &&
                                   mr.a == 1.0 && mr.d == 1.0 && mr.b == 0.0 && mr.c == 0.0 &&
                       s.left.width_pt == opts.source_width_pt &&
                       s.right.height_pt == opts.source_height_pt;
            if (!unscaled) break;
        }
        check("impose: every placement is a pure translation -- nothing scales",
              unscaled);
    }

    std::cout << "\n== s004: imposition -- creep, offset, and the press turn ==\n";
    {
        const core::Paper* stock = &fixture_28_70();
        core::SignaturePlan plan = core::build_plan(std::vector<int>(13, 16), 208);
        core::ImposeOptions opts;
        opts.source_width_pt  = core::inches(5.5);
        opts.source_height_pt = core::inches(8.5);

        core::Press flat;
        flat.duplex    = true;
        flat.back_turn = core::DuplexBack::Aligned;

        core::ImposedBook crept = core::impose(plan, *stock, flat, opts);
        const bool applied = crept.creep_applied;
        const double maxc  = crept.max_creep_pt;
        // 70lb text at 16pp computes to 1.512pt against the 1.5pt default -- the
        // threshold is doing real work at Scott's sizes, so this book compensates.
        check("creep: 70lb text at 16pp is over the threshold, so it is applied",
              applied && maxc > 1.5 && maxc < 1.6,
              std::to_string(maxc) + "pt max shift");

        // Outermost sheet wraps nothing and does not move; innermost moves most.
        const core::ImposedSheet& outer = crept.sheets[0];
        const core::ImposedSheet& inner = crept.sheets[6];   // sig 0, sheet 3, front
        const bool ordering = outer.left.creep_shift_pt == 0.0 &&
                              inner.left.creep_shift_pt > outer.left.creep_shift_pt;
        check("creep: the outermost sheet does not move and the innermost moves most",
              ordering,
              std::to_string(outer.left.creep_shift_pt) + "pt -> " +
                  std::to_string(inner.left.creep_shift_pt) + "pt");

        // BOTH pages slide toward the fold: left moves right, right moves left.
        core::ImposedBook flat_book = crept;
        core::ImposeOptions no_creep = opts;
        no_creep.apply_creep = false;
        flat_book = core::impose(plan, *stock, flat, no_creep);
        const double dl = inner.left.x_pt  - flat_book.sheets[6].left.x_pt;
        const double dr = inner.right.x_pt - flat_book.sheets[6].right.x_pt;
        check("creep: the left page moves toward the fold and so does the right",
              dl > 0.0 && dr < 0.0 && std::abs(dl + dr) < 0.001,
              "left +" + std::to_string(dl) + "pt, right " + std::to_string(dr) + "pt");

        // The consequence on an exactly-filling sheet, reported and not clamped.
        const double gut = crept.min_gutter_pt;
        check("creep: on an exact sheet the compensated boxes cross the fold, "
              "and the engine reports it rather than clamping",
              gut < 0.0 && std::abs(gut + maxc) < 0.001,
              std::to_string(gut) + "pt gutter at the tightest sheet");

        // The back offset is a PAPER-space fact: it moves the back artwork, and
        // leaves the front where it was.
        core::Press offset_press;
        offset_press.duplex      = true;
        offset_press.back_turn   = core::DuplexBack::Aligned;
        offset_press.back_offset = core::DuplexOffset{4.0, 0.0};
        core::ImposedBook off = core::impose(plan, *stock, offset_press, opts);
        const double front_dx = off.sheets[0].left.x_pt - crept.sheets[0].left.x_pt;
        const double back_dx  = off.sheets[1].left.x_pt - crept.sheets[1].left.x_pt;
        check("offset: a 4pt back offset moves the back side right and the front "
              "not at all",
              std::abs(front_dx) < 0.001 && std::abs(back_dx - 4.0) < 0.001,
              "front " + std::to_string(front_dx) + "pt, back " +
                  std::to_string(back_dx) + "pt");

        // The press turn: pre-compensation for a machine that lands its back
        // side the other way up. It is a SEPARATE matrix, not baked into the
        // placements, because the preview draws paper space and the exporter
        // composes press space -- the two frames the header names.
        core::Press turned = offset_press;
        turned.back_turn = core::DuplexBack::Turned;
        core::ImposedBook tb = core::impose(plan, *stock, turned, opts);
        const bool front_plain = !tb.sheets[0].press_matrix.is_identity();
        check("turn: a Turned press pre-rotates every side by half a turn",
              front_plain && tb.sheets[0].pre_rotated && tb.sheets[1].pre_rotated);
        check("turn: an Aligned press pre-rotates nothing",
              off.sheets[0].press_matrix.is_identity() && !off.sheets[0].pre_rotated);
        check("turn: Unknown is treated as Aligned, and is not the same fact",
              core::Press{}.back_turn == core::DuplexBack::Unknown &&
              std::string(core::duplex_back_name(core::DuplexBack::Unknown)) !=
                  std::string(core::duplex_back_name(core::DuplexBack::Aligned)));

        // The turn leaves PAPER space alone -- which is the whole reason the
        // preview may ignore it. Same placement, same numbers, either way.
        const bool paper_same =
            tb.sheets[1].left.x_pt == off.sheets[1].left.x_pt &&
            tb.sheets[1].left.y_pt == off.sheets[1].left.y_pt;
        check("turn: the pre-rotation does not disturb paper space", paper_same);
    }

    std::cout << "\n== s004: imposition -- matrices, padding, and refusals ==\n";
    {
        // The six numbers, and their composition order. `then` reads in the
        // order the transforms happen, which is the order a call site writes.
        core::Matrix2D t = core::Matrix2D::translation(10.0, 20.0);
        core::Matrix2D r = core::Matrix2D::half_turn(100.0, 50.0);
        double x = 0, y = 0;
        t.apply(0.0, 0.0, x, y);
        check("matrix: a translation moves the origin to itself",
              x == 10.0 && y == 20.0);
        r.apply(100.0, 50.0, x, y);
        check("matrix: a half turn fixes its own centre", x == 100.0 && y == 50.0);
        core::Matrix2D composed = t.then(r);
        double cx = 0, cy = 0, sx = 0, sy = 0;
        composed.apply(3.0, 4.0, cx, cy);
        t.apply(3.0, 4.0, sx, sy);
        double rx = 0, ry = 0;
        r.apply(sx, sy, rx, ry);
        check("matrix: then() composes outer-after-inner, not the reverse",
              std::abs(cx - rx) < 1e-9 && std::abs(cy - ry) < 1e-9,
              std::to_string(cx) + "," + std::to_string(cy) + " vs " +
                  std::to_string(rx) + "," + std::to_string(ry));
        check("matrix: a default Matrix2D is the identity",
              core::Matrix2D{}.is_identity() && !t.is_identity());

        // Padding pages occupy slots and are numbered, but are marked so no
        // consumer draws source ink into them (Signature.hpp: the two kinds of
        // blank are not the same thing).
        const core::Paper* stock = &fixture_20_50();
        core::SignaturePlan padded = core::build_plan({16, 16}, 30);
        core::ImposeOptions opts;
        opts.source_width_pt  = core::inches(5.5);
        opts.source_height_pt = core::inches(8.5);
        core::ImposedBook pb = core::impose(padded, *stock, core::Press{}, opts);
        int padding_slots = 0;
        std::vector<int> padded_pages;
        for (const auto& s : pb.sheets) {
            if (s.left.padding)  { ++padding_slots; padded_pages.push_back(s.left.page); }
            if (s.right.padding) { ++padding_slots; padded_pages.push_back(s.right.page); }
        }
        std::sort(padded_pages.begin(), padded_pages.end());
        check("padding: a 30pp text in 2x16 leaves exactly two padding slots, "
              "at the tail of the final gathering",
              padding_slots == 2 && padded_pages.size() == 2 &&
              padded_pages[0] == 31 && padded_pages[1] == 32,
              std::to_string(padding_slots) + " slot(s)");

        // Oversize is REPORTED, never fixed by scaling.
        core::ImposeOptions big = opts;
        big.source_width_pt  = core::inches(9.0);
        big.source_height_pt = core::inches(12.0);
        core::ImposedBook ob = core::impose(padded, *stock, core::Press{}, big);
        const core::SheetFit ofit = ob.fit;
        const double ow = ob.sheets.empty() ? 0.0 : ob.sheets[0].left.width_pt;
        check("oversize: a page too big for its half is reported, and is NOT "
              "shrunk to make the report go away",
              ofit == core::SheetFit::Oversize &&
              std::abs(ow - core::inches(9.0)) < 0.001,
              std::string(core::sheet_fit_name(ofit)) + ", placed at " +
                  std::to_string(ow) + "pt wide");

        // A page smaller than its half is centred in it, with real slack.
        core::ImposeOptions small = opts;
        small.source_width_pt  = core::inches(5.0);
        small.source_height_pt = core::inches(8.0);
        core::ImposedBook sb = core::impose(padded, *stock, core::Press{}, small);
        const core::SheetFit sfit = sb.fit;
        const double lx = sb.sheets.empty() ? -1.0 : sb.sheets[0].left.x_pt;
        check("slack: a smaller page is centred in its half of the sheet",
              sfit == core::SheetFit::Slack &&
              std::abs(lx - core::inches(0.25)) < 0.001,
              std::string(core::sheet_fit_name(sfit)) + ", left edge at " +
                  std::to_string(lx) + "pt");

        // Refusals: no source size, no plan -- an empty book, not a guess.
        core::ImposeOptions none;
        core::ImposedBook nb = core::impose(padded, *stock, core::Press{}, none);
        check("refuse: with no source page size the engine returns nothing "
              "rather than inventing a size", nb.empty());
        core::ImposedBook eb =
            core::impose(core::SignaturePlan{}, *stock, core::Press{}, opts);
        check("refuse: an empty plan imposes to an empty book", eb.empty());

        // A mixed plan -- the case every other tool cannot express. 200pp is
        // 12x16 + 8, and the short gathering's sheets fold on their own count.
        core::SignaturePlan mixed = core::build_plan(
            [] { std::vector<int> v(12, 16); v.push_back(8); return v; }(), 200);
        core::ImposedBook mb = core::impose(mixed, *stock, core::Press{}, opts);
        const int mixed_sides = mb.side_count();
        const auto short_sides = mb.sides_of_signature(
            [&] {
                for (int i = 0; i < mixed.signature_count(); ++i)
                    if (mixed.signatures[static_cast<std::size_t>(i)].pages == 8) return i;
                return -1;
            }());
        const bool short_ok = short_sides.size() == 4 &&
                              short_sides.front()->sheets_in_signature == 2;
        check("mixed: 12x16 + 8 imposes to 100 sides, and the 8pp gathering "
              "folds as two sheets on its own count",
              mixed_sides == 100 && short_ok,
              std::to_string(mixed_sides) + " sides, short gathering has " +
                  std::to_string(short_sides.size()) + " sides");

        std::vector<int> mseen(201, 0);
        for (const auto& s : mb.sheets) {
            if (s.left.page  >= 1 && s.left.page  <= 200) ++mseen[static_cast<std::size_t>(s.left.page)];
            if (s.right.page >= 1 && s.right.page <= 200) ++mseen[static_cast<std::size_t>(s.right.page)];
        }
        bool mixed_complete = true;
        for (int p = 1; p <= 200; ++p)
            if (mseen[static_cast<std::size_t>(p)] != 1) mixed_complete = false;
        check("mixed: every page of a mixed plan still lands exactly once",
              mixed_complete);
    }


    std::cout << "\n== s005: what the imposed sheet VIEW rests on ==\n";
    {
        // These are not tests of the view -- the view has a display and this
        // harness does not. They are tests of the ARITHMETIC IDENTITIES the view
        // is allowed to rely on. The s004 gate says the view computes no
        // placement of its own; the only way that promise survives is if the one
        // thing it DOES compute is pinned somewhere the compiler runs.

        const core::Paper* stock = &fixture_20_50();
        core::SignaturePlan plan = core::build_plan(std::vector<int>(13, 16), 208);

        core::ImposeOptions exact_opts;
        exact_opts.source_width_pt  = core::inches(5.5);
        exact_opts.source_height_pt = core::inches(8.5);
        core::ImposedBook exact = core::impose(plan, *stock, core::Press{}, exact_opts);

        // A page with room around it, so the identity below is exercised with
        // non-zero offsets in BOTH axes rather than only across the sheet.
        core::ImposeOptions slack_opts;
        slack_opts.source_width_pt  = core::inches(5.0);
        slack_opts.source_height_pt = core::inches(7.0);
        core::ImposedBook slack = core::impose(plan, *stock, core::Press{}, slack_opts);

        // ── 1. The ink and the outline come from ONE source ─────────────────
        // The view strokes the trim edge by pushing (0,0) and (w,h) through
        // Placement::matrix(), and it draws the ink by handing that same matrix
        // to Cairo. If matrix() and the reported box could disagree, the outline
        // would land somewhere the ink did not and the screen would be lying
        // about the paper while looking entirely correct.
        bool box_agrees = true;
        for (const auto& b : {exact, slack}) {
            for (const auto& sh : b.sheets) {
                for (const core::Placement* p : {&sh.left, &sh.right}) {
                    const core::Matrix2D m = p->matrix();
                    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    m.apply(0.0, 0.0, x0, y0);
                    m.apply(p->width_pt, p->height_pt, x1, y1);
                    const bool ok = std::abs(x0 - p->x_pt) < 1e-9 &&
                                    std::abs(y0 - p->y_pt) < 1e-9 &&
                                    std::abs((x1 - x0) - p->width_pt)  < 1e-9 &&
                                    std::abs((y1 - y0) - p->height_pt) < 1e-9;
                    if (!ok) box_agrees = false;
                }
            }
        }
        check("view: Placement::matrix() lands the source box exactly where the "
              "Placement says it is -- ink and outline cannot disagree",
              box_agrees);

        // ── 2. The flip cancellation ────────────────────────────────────────
        // Paper space counts y UP from the sheet's lower-left; Cairo counts it
        // DOWN from the top; poppler renders a page from the page's OWN top-left,
        // y down. So the ink travels through three transforms:
        //
        //     flip_page  then  placement  then  flip_sheet
        //
        // and the claim the view is built on is that the two flips ANNIHILATE
        // and the composite is a pure translation. If that ever stops being
        // true, the view's "one flip" rule has quietly become two flips and a
        // correction, which is placement arithmetic on the view side -- the
        // exact failure the milestone gate exists to catch. Cheaper to catch
        // here than on a folded sheet.
        bool cancels = true;
        std::string first_bad;
        for (const auto& b : {exact, slack}) {
            const core::Matrix2D flip_sheet{1.0, 0.0, 0.0, -1.0, 0.0, b.sheet_height_pt};
            for (const auto& sh : b.sheets) {
                for (const core::Placement* p : {&sh.left, &sh.right}) {
                    const core::Matrix2D flip_page{1.0, 0.0, 0.0, -1.0, 0.0, p->height_pt};
                    const core::Matrix2D c =
                        flip_page.then(p->matrix()).then(flip_sheet);
                    const double want_e = p->x_pt;
                    const double want_f = b.sheet_height_pt - p->height_pt - p->y_pt;
                    const bool pure = c.a == 1.0 && c.b == 0.0 &&
                                      c.c == 0.0 && c.d == 1.0;
                    const bool lands = std::abs(c.e - want_e) < 1e-9 &&
                                       std::abs(c.f - want_f) < 1e-9;
                    if (!(pure && lands)) {
                        if (first_bad.empty())
                            first_bad = "page " + std::to_string(p->page);
                        cancels = false;
                    }
                }
            }
        }
        check("view: sheet flip + placement + poppler's page flip composes to a "
              "PURE TRANSLATION -- the two conventions cancel",
              cancels, first_bad.empty() ? "every side" : first_bad);

        // ── 3. The pagination order IS the print order ──────────────────────
        // The view steps by index into `sheets` and calls that "next sheet
        // side". That is only honest if the vector is already in the order a
        // duplex job feeds: signature-major, then sheet, then front before back.
        // Asserted rather than assumed, because the day it stops being true the
        // symptom is a binder folding a gathering in the wrong order.
        bool ordered = true;
        int bad_at = -1;
        for (std::size_t i = 1; i < exact.sheets.size(); ++i) {
            const auto& prev = exact.sheets[i - 1];
            const auto& cur  = exact.sheets[i];
            const bool step_ok =
                (cur.signature_index >  prev.signature_index) ||
                (cur.signature_index == prev.signature_index &&
                 (cur.sheet_index >  prev.sheet_index ||
                  (cur.sheet_index == prev.sheet_index &&
                   prev.side == core::SheetSide::Front &&
                   cur.side  == core::SheetSide::Back)));
            if (!step_ok && bad_at < 0) bad_at = static_cast<int>(i);
            if (!step_ok) ordered = false;
        }
        check("view: sides run signature-major, sheet-minor, front before back "
              "-- stepping the index IS stepping the print run",
              ordered,
              bad_at < 0 ? "104 sides in order"
                         : "breaks at side " + std::to_string(bad_at));

        // ── 4. Where "next signature" lands ─────────────────────────────────
        // The signature buttons walk to the first side carrying the next
        // gathering. That side has to be its sheet 1, front -- landing a binder
        // in the middle of a gathering he just asked to jump to is worse than
        // not moving.
        bool sig_entry_ok = true;
        int checked_sigs = 0;
        for (int si = 0; si < plan.signature_count(); ++si) {
            const auto sides = exact.sides_of_signature(si);
            if (sides.empty()) { sig_entry_ok = false; continue; }
            ++checked_sigs;
            const core::ImposedSheet* first = sides.front();
            if (!(first->sheet_index == 0 && first->side == core::SheetSide::Front))
                sig_entry_ok = false;
        }
        check("view: the first side of every gathering is its sheet 1, front",
              sig_entry_ok, std::to_string(checked_sigs) + " gathering(s)");

        // ── 5. A padding slot is a rectangle, not an absence ────────────────
        // The view draws padding as an empty NUMBERED rectangle, so it has to be
        // handed a real box and a real number. An invented page drawn as a gap
        // reads as a bug; drawn as a numbered outline it reads as a decision.
        core::SignaturePlan padded = core::build_plan({16, 16}, 30);
        core::ImposedBook pb = core::impose(padded, *stock, core::Press{}, exact_opts);
        bool padding_drawable = true;
        int  padding_seen = 0;
        for (const auto& sh : pb.sheets) {
            for (const core::Placement* p : {&sh.left, &sh.right}) {
                if (!p->padding) continue;
                ++padding_seen;
                const bool ok = p->page > padded.content_pages &&
                                p->width_pt  == exact_opts.source_width_pt &&
                                p->height_pt == exact_opts.source_height_pt;
                if (!ok) padding_drawable = false;
            }
        }
        check("view: every padding slot carries a full box and a real page "
              "number -- there is something to draw and something to label",
              padding_drawable && padding_seen == 2,
              std::to_string(padding_seen) + " padding slot(s)");

        // A padding page is navigable too: clicking through to an invented page
        // must find its sheet, not fall off the end.
        int pside = 0;
        bool pleft = false;
        const bool found31 = pb.locate(31, pside, pleft);
        const bool is_pad = found31 &&
                            (pleft ? pb.sheets[static_cast<std::size_t>(pside)].left.padding
                                   : pb.sheets[static_cast<std::size_t>(pside)].right.padding);
        check("view: locate() finds a PADDING page, so an invented slot can be "
              "navigated to like any other",
              found31 && is_pad);

        // ── 6. The fold crossing is not always creep's fault ────────────────
        // Found by running the app headless against the real fixture: with 20lb
        // bond at 16pp, creep computes to 0.82pt and is BELOW the threshold, so
        // nothing is compensated -- and a page box still crosses the fold by
        // 4pt. That is the text press's back registration offset. The whole back
        // side shifts to register against the front, and on a sheet with no
        // slack one page goes that far over the fold while the other gains the
        // same gutter. It is correct behaviour and it is NOT creep, which
        // matters because the two want different answers from a binder.
        core::Press text_press = *core::find_press("Text press");
        core::ImposedBook off = core::impose(plan, *stock, text_press, exact_opts);
        const bool no_creep    = !off.creep_applied;
        const double min_gut   = off.min_gutter_pt;
        double front_min = 1e9, back_min = 1e9;
        for (const auto& sh : off.sheets) {
            const double g = std::min(sh.left.gutter_pt, sh.right.gutter_pt);
            if (sh.side == core::SheetSide::Front) front_min = std::min(front_min, g);
            else                                   back_min  = std::min(back_min,  g);
        }
        const bool fronts_clean = std::abs(front_min) < 0.001;
        const bool backs_cross  = std::abs(back_min + 4.0) < 0.001;
        check("view: on Scott's exact-fill stock the 4pt back offset crosses the "
              "fold with NO creep applied -- fronts sit flush, backs overhang",
              no_creep && fronts_clean && backs_cross &&
                  std::abs(min_gut + 4.0) < 0.001,
              "min gutter " + std::to_string(min_gut) +
                  "pt, fronts " + std::to_string(front_min) + "pt");

        // ── 6. Every side names itself distinctly ───────────────────────────
        // The label is the only thing telling Scott which physical sheet is on
        // screen. Two sides sharing one label is a misfold waiting to happen.
        std::vector<std::string> labels;
        for (const auto& sh : exact.sheets) labels.push_back(sh.label(13));
        std::vector<std::string> sorted_labels = labels;
        std::sort(sorted_labels.begin(), sorted_labels.end());
        const auto dup = std::adjacent_find(sorted_labels.begin(), sorted_labels.end());
        const bool all_distinct = dup == sorted_labels.end();
        check("view: all 104 side labels are distinct",
              all_distinct && labels.size() == 104,
              all_distinct ? std::to_string(labels.size()) + " labels"
                           : "duplicate: " + *dup);
    }

    // ── s006: the calibration verdict and the persistence pump ──────────────
    // The pump's bar is ROUND-TRIP FIDELITY, and the thing most worth pinning
    // is that the states meaning "not known" survive it. A decoder that turns
    // Unknown into a plausible default destroys the three-state discipline the
    // rest of the core is built on, and it would do so silently.
    {
        std::cout << "\n-- s006: calibration state + profile persistence --\n";

        // ── 1. The band and the ceiling ─────────────────────────────────────
        // Scott's two numbers. 1/16" (4.5pt) is what the eye resolves off a
        // printed rule and is the band inside which the app says centred and
        // stops talking. 9pt is the ceiling on what this press actually does,
        // so past it the reading is not an offset to correct -- it is evidence
        // the cartridge is not seated, which is a different fix.
        const bool at_band     = core::classify_registration(true, 4.5)  == core::Registration::Centred;
        const bool over_band   = core::classify_registration(true, 4.6)  == core::Registration::OffWorthReseat;
        const bool at_ceiling  = core::classify_registration(true, 9.0)  == core::Registration::OffWorthReseat;
        const bool over_ceil   = core::classify_registration(true, 9.51) == core::Registration::OutOfRange;
        check("s006: the verdict has four states with Scott's boundaries -- "
              "4.5pt centred, 9pt still correctable, beyond that a seating fault",
              at_band && over_band && at_ceiling && over_ceil);

        // Sign must not decide the verdict: a 6pt shift left is as far off as
        // 6pt right, and classify takes a magnitude.
        const bool neg_same = core::classify_registration(true, -6.0) ==
                              core::classify_registration(true,  6.0);
        check("s006: the verdict reads magnitude, so a leftward shift is not "
              "kinder than a rightward one", neg_same);

        // ── 2. Unchecked dominates the band ─────────────────────────────────
        // The important one. The text press carries a SEEDED 4pt that nobody
        // measured, and 4pt is inside the centred band -- so a classifier that
        // applied the band to an unread number would report the seed as
        // "centred" and retire the very question the calibration sheet exists
        // to ask. Never-checked has to win.
        const auto seeded = core::classify_registration(false, 4.0);
        check("s006: an unmeasured 4pt reads as NEVER CHECKED, not as centred -- "
              "the seeded offset cannot pass for a reading",
              seeded == core::Registration::NeverChecked,
              core::registration_name(seeded));

        // ── 3. Calibration is scoped to the CARTRIDGE, not to a date ────────
        // Scott measures, jogs, tests, and the setting holds until the
        // cartridge is replaced -- third-party units are the loose element and
        // land somewhere else. So expiry is an event that can be named.
        core::Press p;
        p.back_offset = core::DuplexOffset{2.0, 0.0};
        const auto never = p.calibration_state();

        p.calibrated_on = "2026-08-29";
        p.cartridge = p.calibrated_cartridge = "3rd-party 05A, box A";
        const auto current = p.calibration_state();

        p.cartridge = "3rd-party 05A, box B";      // new cartridge fitted
        const auto stale = p.calibration_state();

        check("s006: a calibration is CURRENT while its cartridge is fitted and "
              "STALE the moment one is swapped in",
              never   == core::CalibrationState::NeverMeasured &&
              current == core::CalibrationState::Current &&
              stale   == core::CalibrationState::Stale,
              std::string(core::calibration_state_name(never)) + " / " +
              core::calibration_state_name(current) + " / " +
              core::calibration_state_name(stale));

        // An unrecorded cartridge cannot be matched against, so it must report
        // Stale rather than Current: claiming currency on a match nobody can
        // verify is exactly the lie the field exists to prevent.
        core::Press q;
        q.calibrated_on = "2026-08-29";
        const auto unrecorded = q.calibration_state();
        check("s006: a calibration with no cartridge recorded is STALE, never "
              "current -- an unknown cartridge is not a matching one",
              unrecorded == core::CalibrationState::Stale,
              core::calibration_state_name(unrecorded));

        // ── 4. A stale number must not report centred ───────────────────────
        // 2pt is well inside the band, so this passes only if the staleness is
        // reaching the verdict rather than the magnitude deciding alone.
        core::Press r = p;                          // stale, offset 2pt
        const auto stale_verdict = r.registration();
        r.calibrated_cartridge = r.cartridge;       // re-measured on this one
        const auto fresh_verdict = r.registration();
        check("s006: a 2pt offset reads centred only while its calibration is "
              "current -- a cartridge swap takes it back to never checked",
              stale_verdict == core::Registration::NeverChecked &&
              fresh_verdict == core::Registration::Centred,
              std::string(core::registration_name(stale_verdict)) + " -> " +
              core::registration_name(fresh_verdict));

        // Both seeded profiles ship uncalibrated, and should say so.
        bool all_seeds_unmeasured = true;
        for (const auto& sp : core::press_profiles())
            if (sp.calibration_state() != core::CalibrationState::NeverMeasured)
                all_seeds_unmeasured = false;
        check("s006: every seeded press profile reports NEVER MEASURED -- the "
              "4pt came from the pdfjam workflow, not from a sheet",
              all_seeds_unmeasured,
              std::to_string(core::press_profiles().size()) + " profile(s)");

        // ── 5. Paper round-trip, including the state that means "not known" ─
        const core::Paper* letter = core::find_paper("A4 80gsm, grain unmarked");
        core::Paper back_p;
        const bool paper_decoded = letter && core::decode_paper(core::encode_paper(*letter), back_p);
        const bool paper_same =
            paper_decoded &&
            back_p.name == letter->name &&
            std::abs(back_p.width_pt   - letter->width_pt)   < 1e-9 &&
            std::abs(back_p.height_pt  - letter->height_pt)  < 1e-9 &&
            std::abs(back_p.caliper_pt - letter->caliper_pt) < 1e-9 &&
            back_p.weight == letter->weight &&
            back_p.grain  == core::Grain::Unknown;
        check("s006: a Paper round-trips byte-for-byte AND its Grain::Unknown "
              "survives -- an unmarked ream does not come back long grain",
              paper_same,
              paper_decoded ? core::grain_name(back_p.grain) : "decode failed");

        // An unmeasured caliper is 0, and 0 has to survive as 0: Paper::
        // has_caliper() reads > 0.0, and a decoder that supplied a nominal
        // would make an unmeasured stock creep-compensate against a guess.
        core::Paper unmeasured;
        unmeasured.name = "unmeasured stock";
        unmeasured.width_pt = core::inches(8.5);
        unmeasured.height_pt = core::inches(11.0);
        core::Paper back_u;
        const bool u_ok = core::decode_paper(core::encode_paper(unmeasured), back_u);
        check("s006: a caliper of 0 round-trips as 0 -- unmeasured stock comes "
              "back unmeasured, not filled in with a nominal",
              u_ok && !back_u.has_caliper(),
              u_ok ? std::to_string(back_u.caliper_pt) + "pt" : "decode failed");

        // ── 6. Press round-trip, history and all ────────────────────────────
        core::Press orig;
        orig.name = "Text press";
        orig.max_width_pt = core::inches(8.5);
        orig.max_height_pt = core::inches(14.0);
        orig.duplex = true;
        orig.back_offset = core::DuplexOffset{4.0, -1.5};
        orig.back_turn = core::DuplexBack::Turned;
        orig.sheet_rotation = core::Rotation::CCW90;
        orig.feed = core::FeedOrientation::Landscape;
        orig.calibrated_on = "2026-08-29";
        orig.cartridge = orig.calibrated_cartridge = "box A";
        orig.history.push_back(core::CalibrationRecord{
            core::DuplexOffset{3.0, 0.0}, core::DuplexBack::Aligned,
            "2026-01-04", "box zero", "before the cartridge change"});

        core::Press back_r;
        const bool press_decoded = core::decode_press(core::encode_press(orig), back_r);
        const bool press_same =
            press_decoded &&
            back_r.name == orig.name &&
            back_r.duplex == orig.duplex &&
            std::abs(back_r.back_offset.dx_pt - 4.0) < 1e-9 &&
            std::abs(back_r.back_offset.dy_pt + 1.5) < 1e-9 &&
            back_r.back_turn      == core::DuplexBack::Turned &&
            back_r.sheet_rotation == core::Rotation::CCW90 &&
            back_r.feed           == core::FeedOrientation::Landscape &&
            back_r.cartridge      == "box A" &&
            back_r.calibrated_cartridge == "box A" &&
            back_r.history.size() == 1 &&
            back_r.history[0].cartridge == "box zero" &&
            back_r.calibration_state() == core::CalibrationState::Current;
        check("s006: a Press round-trips with its rotation, feed, cartridge and "
              "superseded readings intact",
              press_same,
              press_decoded ? std::to_string(back_r.history.size()) + " history record(s)"
                            : "decode failed");

        // DuplexBack::Unknown is the field the whole s005 report line hangs on.
        core::Press unknown_turn;
        unknown_turn.name = "never printed a test sheet";
        core::Press back_t;
        const bool t_ok = core::decode_press(core::encode_press(unknown_turn), back_t);
        check("s006: DuplexBack::Unknown survives the round-trip -- a press that "
              "was never checked does not come back aligned",
              t_ok && back_t.back_turn == core::DuplexBack::Unknown,
              t_ok ? core::duplex_back_name(back_t.back_turn) : "decode failed");

        // ── 7. The decoder never guesses ────────────────────────────────────
        // A wire name from a future build, or a corrupt one, must land on the
        // honest state rather than on a plausible default. This is the single
        // place the three-state discipline could be destroyed silently.
        core::Paper junk_p;
        const bool jp = core::decode_paper(
            R"({"name":"x","grain":"diagonal","caliper_pt":1.0})", junk_p);
        core::Press junk_r;
        const bool jr = core::decode_press(
            R"({"name":"y","back_turn":"sideways"})", junk_r);
        check("s006: an unrecognised enum name decodes to the UNKNOWN member, "
              "never to a plausible default",
              jp && jr &&
              junk_p.grain     == core::Grain::Unknown &&
              junk_r.back_turn == core::DuplexBack::Unknown);

        core::Paper unaffected;
        unaffected.name = "left alone";
        const bool rejected = !core::decode_paper("{ not json at all", unaffected);
        check("s006: malformed JSON is rejected and the out-param is left "
              "untouched, so a bad file cannot half-overwrite a good record",
              rejected && unaffected.name == "left alone",
              unaffected.name);

        // ── 8. The libraries on disk ────────────────────────────────────────
        // The seeded tables are now the FIRST-RUN SEED, not the library. An
        // absent file is the ordinary case and must not present as "you own no
        // paper" -- that would be a fresh install looking like a data loss.
        const auto tmp = std::filesystem::temp_directory_path() / "quire_selftest_s006";
        std::error_code ec;
        std::filesystem::remove_all(tmp, ec);
        const std::string paper_file = (tmp / "papers.json").string();
        const std::string press_file = (tmp / "presses.json").string();

        const auto seeded_papers  = core::load_papers(paper_file);
        const auto seeded_presses = core::load_presses(press_file);
        check("s006: with no file on disk both libraries fall back to the seed, "
              "so a first run already knows Scott's stock",
              seeded_papers.size()  == core::paper_stock().size() &&
              seeded_presses.size() == core::press_profiles().size(),
              std::to_string(seeded_papers.size()) + " paper(s), " +
              std::to_string(seeded_presses.size()) + " press(es)");

        std::vector<core::Paper> edited = {unmeasured, *letter};
        const bool wrote_p = core::save_papers(paper_file, edited);
        const auto reread  = core::load_papers(paper_file);
        const bool lib_same = wrote_p && reread.size() == 2 &&
                              reread[0].name == unmeasured.name &&
                              !reread[0].has_caliper() &&
                              reread[1].grain == core::Grain::Unknown;
        check("s006: an edited stock library saves and reloads as itself, and "
              "no longer resembles the seed",
              lib_same,
              std::to_string(reread.size()) + " entry/entries");

        const bool wrote_r = core::save_presses(press_file, {orig});
        const auto reread_r = core::load_presses(press_file);
        const bool press_lib = wrote_r && reread_r.size() == 1 &&
                               reread_r[0].calibration_state() == core::CalibrationState::Current &&
                               reread_r[0].registration() == core::Registration::Centred;
        check("s006: a saved press reloads still calibrated against its own "
              "cartridge, verdict and all",
              press_lib,
              reread_r.empty() ? "none" : core::registration_name(reread_r[0].registration()));

        // A corrupt file falls back to the seed rather than to nothing, for the
        // same reason an absent one does.
        { std::ofstream bad(paper_file); bad << "{ truncated"; }
        const auto salvaged = core::load_papers(paper_file);
        check("s006: an unparseable library file falls back to the seed rather "
              "than presenting as an empty shelf",
              salvaged.size() == core::paper_stock().size(),
              std::to_string(salvaged.size()) + " paper(s)");

        // ── 9. The stock table, rewritten ───────────────────────────────────
        // The fault this replaces: 24lb bond and 60lb text are ONE sheet, and
        // the table carried both as separate entries whose calipers disagreed
        // by 25%. Creep reads caliper, so which name you happened to look up
        // decided the imposition. Every entry now names both scales, and no
        // two entries describe the same physical sheet.
        {
            const auto& stock = core::paper_stock();
            bool no_single_scale_names = true;
            for (const auto& p : stock)
                if (p.weight.find('/') == std::string::npos &&
                    p.weight.find("gsm") == std::string::npos &&
                    p.weight.find("cover") == std::string::npos)
                    no_single_scale_names = false;
            check("s006: no stock entry names one weight scale alone -- the "
                  "bond/text twins that disagreed by 25% are collapsed",
                  no_single_scale_names,
                  std::to_string(stock.size()) + " entry/entries");

            // Scott's ream is in the table under the name on the wrapper, not
            // the one in the catalogue, and its caliper is honestly unmeasured.
            const core::Paper* scotts =
                core::find_paper("Church Paper Ivory 24/60, short grain");
            const bool present  = scotts != nullptr;
            const bool honest   = present && !scotts->has_caliper();
            const bool grain_ok = present &&
                core::check_grain(*scotts, core::half_fold_axis(*scotts)) ==
                core::GrainCheck::Correct;
            check("s006: Scott's ream is in the table, unmeasured, and its grain "
                  "runs parallel to the spine when halved",
                  present && honest && grain_ok,
                  present ? scotts->name : "absent");
        }

        // ── 10. The unit trap ───────────────────────────────────────────────
        // A caliper "point" in the paper trade is a MIL. The vendor spec's
        // "Caliper Thickness Pt. 4" is 0.004", which is 0.288 PDF points -- a
        // factor of 13.9 from the 4 that a points-labelled field would take at
        // face value, and wrong in the direction that thickens every sheet.
        const double trade_four = core::mils(4.0);
        check("s006: a trade caliper of 4 points is 0.288 PDF points, not 4 -- "
              "the two units share a name and differ by 13.9x",
              std::abs(trade_four - 0.288) < 1e-9 &&
              std::abs(trade_four - core::inches(0.004)) < 1e-9,
              std::to_string(trade_four) + "pt");

        // ── 11. Caliper from a ream stack ───────────────────────────────────
        // The measurement Scott will actually take. A 500-sheet ream of the
        // 20/50 at the vendor's 0.004" should stand 2.00 inches; the 24/60 he
        // buys should stand nearer 2.4, and THAT is the number that replaces
        // the 0 in the table.
        const double from_ream = core::caliper_from_ream(core::inches(2.0), 500);
        check("s006: a 2 inch ream of 500 gives back the vendor's 0.004 inch "
              "caliper -- the prediction the bench measurement tests",
              std::abs(from_ream - core::inches(0.004)) < 1e-9,
              std::to_string(from_ream) + "pt/sheet");

        const bool ream_guards =
            core::caliper_from_ream(core::inches(2.0), 0)  == 0.0 &&
            core::caliper_from_ream(core::inches(2.0), -1) == 0.0 &&
            core::caliper_from_ream(-1.0, 500)             == 0.0;
        check("s006: a nonsense stack measurement yields 0 -- unmeasured, not a "
              "negative caliper propagating into creep",
              ream_guards);

        std::filesystem::remove_all(tmp, ec);
    }

    std::cout << "-----------------------------------------------\n";
    std::cout << g_pass << " pass / " << g_fail << " fail\n";
    return g_fail == 0 ? 0 : 1;
}
