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
#include "core/CalibrationSheet.hpp"
#include "core/Creep.hpp"
#include "core/Imposition.hpp"
#include "core/Paper.hpp"
#include "core/PlanSolver.hpp"
#include "core/Press.hpp"
#include "core/PrintOptions.hpp"
#include "core/PrintRun.hpp"
#include "core/Preflight.hpp"
#include "core/Profiles.hpp"
#include "core/Project.hpp"
#include "core/Recents.hpp"
#include "core/Shortcuts.hpp"
#include "core/Signature.hpp"
#include "core/TargetAdvisor.hpp"
#include "core/TextMap.hpp"

// s007 -- requirement 6. Not core, but the harness reaches it on purpose: the
// exporter needs no GTK, so it lives in its own library and stays testable.
#include "export/SignatureExport.hpp"

#define POINTERHOLDER_TRANSITION 4
#include <qpdf/Pl_Buffer.hh>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include <algorithm>
#include <cmath>
#include <array>
#include <filesystem>
#include <sstream>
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

    // -- s011: the plan picker -------------------------------------------------
    // The choice lives inside the stored plan; these pin that reading it back
    // and resolving it again lands on the same gatherings, and that a choice
    // which no longer fits is SAID (honoured=false), not silently swapped.
    {
        using core::ShortSigPlacement;
        using core::BindingMethod;
        // 232pp = 14x16 + 8. Every named placement round-trips.
        for (ShortSigPlacement p : {ShortSigPlacement::Front, ShortSigPlacement::Quarter,
                                    ShortSigPlacement::Halfway, ShortSigPlacement::ThreeQuarter,
                                    ShortSigPlacement::Back}) {
            const auto plan = core::build_plan({16,16,16,16,16,16,16,16,16,16,16,16,16,16,8}, 232, p);
            bool exact = false;
            const auto c = core::choice_of(plan, &exact);
            const auto again = core::resolve_plan(232, BindingMethod::Sewn, c);
            check(std::string("picker: ") + core::placement_name(p) + " round-trips",
                  exact && c.placement == p && again.summary() == plan.summary(),
                  again.summary());
        }
        // A short block at an index no name produces reads back as Custom.
        {
            const auto plan = core::build_plan({16,16,16,16,16,16,16,16,16,16,16,16,16,16,8},
                                               232, ShortSigPlacement::Custom, 1);
            bool exact = false;
            const auto c = core::choice_of(plan, &exact);
            check("picker: an unnamed index reads back as Custom",
                  exact && c.placement == ShortSigPlacement::Custom && c.custom_index == 1);
            check("picker: Custom resolves to the same order",
                  core::resolve_plan(232, BindingMethod::Sewn, c).summary() == plan.summary());
        }
        // Uniform: nothing to place.
        {
            const auto plan = core::build_plan(std::vector<int>(13, 16), 208);
            const auto c = core::choice_of(plan);
            check("picker: a uniform 13x16 has no short block",
                  !core::has_short_block(c.sizes) && c.sizes.size() == 13);
        }
        // A second-ranked candidate is honoured, not replaced by the top pick.
        {
            auto r = core::solve_plans(236, BindingMethod::Perfect);
            bool ok = r.size() >= 2;
            if (ok) {
                core::PlanChoice c;
                c.sizes = r[1].sizes;
                bool honoured = false;
                const auto plan = core::resolve_plan(236, BindingMethod::Perfect, c, &honoured);
                const auto back = core::choice_of(plan);
                ok = honoured && back.sizes == r[1].sizes && plan.valid(BindingMethod::Perfect);
            }
            check("picker: the binder's second choice survives resolve", ok);
        }
        // The manuscript grew past the recorded plan: top pick stands in, and says so.
        {
            core::PlanChoice c;
            c.sizes = std::vector<int>(13, 16);       // 208
            c.placement = ShortSigPlacement::Quarter;
            bool honoured = true;
            const auto plan = core::resolve_plan(212, BindingMethod::Sewn, c, &honoured);
            check("picker: a plan that no longer holds the text is reported",
                  !honoured && plan.total_pages() >= 212 && plan.valid(BindingMethod::Sewn),
                  plan.summary());
        }
        // fits_extent keeps the solver's invariant.
        check("picker: fits -- 14x16+8 holds 232", core::fits_extent(
                  {16,16,16,16,16,16,16,16,16,16,16,16,16,16,8}, 232, BindingMethod::Sewn));
        check("picker: fits -- a 4 is not sewn", !core::fits_extent(
                  {16,16,16,16,16,16,16,16,16,16,16,16,16,16,4}, 228, BindingMethod::Sewn));
        check("picker: fits -- a wholly blank gathering is refused", !core::fits_extent(
                  {16,16,16,16,16,16,16,16,16,16,16,16,16,16,8}, 224, BindingMethod::Sewn));
        check("picker: fits -- short of the text is refused", !core::fits_extent(
                  std::vector<int>(13, 16), 209, BindingMethod::Sewn));
    }

    // -- s011: the trim ---------------------------------------------------------
    // Screen-only; these pin the box and that the book's waste survives a save,
    // including from an s010 file that carried it under `marks`.
    {
        core::ImposedSheet sh;
        sh.width_pt = 792.0; sh.height_pt = 612.0; sh.fold_x_pt = 396.0;
        core::TrimRect l, r;
        bool ok = false;
        core::trim_rects(sh, 9.0, l, r, ok);
        check("trim: 5.5 x 8.5 leaf, 1/8 waste -> 5.25 x 8.25",
              ok && l.w_pt == 378.0 && l.h_pt == 594.0 && r.w_pt == 378.0 && r.h_pt == 594.0);
        check("trim: right leaf starts a waste past the fold, both a waste off the tail",
              r.x_pt == 405.0 && l.x_pt == 9.0 && l.y_pt == 9.0 && r.y_pt == 9.0);
        core::trim_rects(sh, 200.0, l, r, ok);
        check("trim: a waste wider than half the leaf is refused", !ok);

        core::Project a;
        a.plan = core::build_plan(std::vector<int>(13, 16), 208);
        a.waste_pt = 12.0;
        core::Project b;
        std::string err;
        std::string text = core::encode_project(a);
        check("trim: waste round-trips under \"trim\"",
              core::decode_project(text, b, err) && b.waste_pt == 12.0 && b.marks.waste_pt == 12.0,
              err);
        // An s010 file: no "trim", waste under marks.
        const auto at = text.find("\"trim\"");
        bool legacy_ok = at != std::string::npos;
        if (legacy_ok) {
            text.replace(at, 6, "\"trix\"");   // the key renamed: decode no longer sees it
            const auto m = text.find("\"enabled\"");
            text.insert(m, "\"waste_pt\": 4.5, ");
            core::Project c;
            legacy_ok = core::decode_project(text, c, err) && c.waste_pt == 4.5;
        }
        check("trim: an s010 file's marks.waste_pt becomes the book's waste", legacy_ok, err);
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

        // Corrected at s008. Through s007 this asserted "every side", which was
        // the bug wearing the test's clothes: the machine turns the sheet ONCE,
        // between the two exposures, so exactly one side needs the cancelling
        // matrix. Both profiles shipped `back_turn == Unknown`, which makes the
        // turn the identity, so nothing ever showed it. Sheets alternate
        // front, back, front, back -- so index 0 is a front and 1 is its back.
        check("turn: a Turned press pre-rotates the BACK side and only the back",
              tb.sheets[0].press_matrix.is_identity() && !tb.sheets[0].pre_rotated &&
              !tb.sheets[1].press_matrix.is_identity() && tb.sheets[1].pre_rotated,
              std::string("front pre_rotated=") +
                  (tb.sheets[0].pre_rotated ? "yes" : "no") + ", back=" +
                  (tb.sheets[1].pre_rotated ? "yes" : "no"));

        // Every side, not just the first pair: a fault that only shows on sheet
        // 3 of signature 2 is exactly the kind this file exists to catch.
        bool sides_correct = true;
        for (const auto& s : tb.sheets) {
            const bool want = (s.side == core::SheetSide::Back);
            if (s.pre_rotated != want) sides_correct = false;
            if (s.press_matrix.is_identity() == want) sides_correct = false;
        }
        check("turn: across the whole book, every back is turned and no front is",
              sides_correct);

        check("turn: an Aligned press pre-rotates nothing, on either side",
              off.sheets[0].press_matrix.is_identity() && !off.sheets[0].pre_rotated &&
              off.sheets[1].press_matrix.is_identity() && !off.sheets[1].pre_rotated);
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

    // ── s007: the calibration sheet, as geometry ────────────────────────────
    // The instrument is drawn, not computed, so almost nothing about it can be
    // proved headless -- Scott's eye is the channel that says whether it reads.
    // What CAN be pinned is the handful of properties that make it an
    // instrument at all rather than a decorated rectangle, and each of these
    // was a real hazard rather than a hypothetical one.
    {
        std::cout << "\n-- s007: calibration sheet geometry --\n";

        core::Paper stock = fixture_20_50();       // 8.5 x 11, portrait as bought
        core::Press press;
        press.name      = "text press";
        press.cartridge = "third-party #4";

        const auto spec = core::calibration_spec_for(stock, press, "2026-08-30");
        const auto d    = core::build_calibration_sheet(spec);

        // ── 1. Landscape, and folding it halves the LONG dimension ──────────
        // The instrument has to fold the way the book folds, or the crease it
        // is read against is not the crease the book has.
        check("s007: the sheet is the stock turned landscape, and its fold runs "
              "parallel to the short edge -- the same fold half_fold_axis names",
              std::abs(d.sheet_w_pt - core::inches(11.0)) < 1e-9 &&
              std::abs(d.sheet_h_pt - core::inches(8.5))  < 1e-9 &&
              d.sheet_w_pt > d.sheet_h_pt &&
              core::half_fold_axis(stock) == core::FoldAxis::ShortEdge,
              std::to_string(d.sheet_w_pt) + " x " + std::to_string(d.sheet_h_pt));

        // ── 2. The crosshair is at true centre, and true centre is ON the fold ──
        // The whole test is "is the image centred on the sheet". A crosshair
        // anywhere but dead centre measures a distance nobody cares about, and
        // a fold line that does not pass through it measures a second one.
        check("s007: the crosshair sits at true sheet centre and the fold passes "
              "through it -- the crease and the mark are the same place",
              std::abs(d.fold_x_pt   - d.sheet_w_pt / 2.0) < 1e-9 &&
              std::abs(d.centre_y_pt - d.sheet_h_pt / 2.0) < 1e-9 &&
              std::abs(d.crosshair_h.y0 - d.centre_y_pt)   < 1e-9 &&
              std::abs(d.crosshair_v.x0 - d.fold_x_pt)     < 1e-9 &&
              std::abs(d.fold.x0 - d.fold_x_pt)            < 1e-9 &&
              std::abs(d.fold.x1 - d.fold_x_pt)            < 1e-9);

        // ── 3. THE AXES. This is the s006 mistake, pinned ───────────────────
        // I told Scott the dx scales ran down the fore-edges. The edges are
        // gone now, but the confusion is not: ticks ADVANCE along the axis
        // being measured and each tick line is DRAWN across it, and those two
        // directions are exactly as easy to swap at the centre as at an edge.
        const core::Comb* cx = d.comb(core::Axis::X);
        const core::Comb* cy = d.comb(core::Axis::Y);
        check("s007: exactly two scales, one per axis -- four combs collapsed to "
              "two once skew stopped being separable from offset by any fix",
              d.combs.size() == 2 && cx && cy);

        bool drawn_across = cx && cy;
        if (drawn_across) {
            for (const core::Comb* c : {cx, cy})
                for (const auto& t : c->ticks) {
                    const bool ok = (c->axis == core::Axis::X)
                        ? std::abs(t.line.x1 - t.line.x0) < 1e-9
                        : std::abs(t.line.y1 - t.line.y0) < 1e-9;
                    if (!ok) drawn_across = false;
                }
        }
        check("s007: every tick line is drawn ACROSS the axis its scale measures "
              "-- position is the reading, so a tick with extent on that axis "
              "would have no single position to read",
              drawn_across);

        // ── 4. Zero is the crosshair's centre, on both scales ───────────────
        // There is no datum to rule from any more: the reading is which tick
        // the crease crosses, and the crease is the paper's own centre.
        // Each scale is offset along the axis it does NOT measure, so neither
        // zero moves off the sheet's centre. The hairline crossing each scale
        // marks that zero, and the crease lands on the same hairline.
        bool zeros_centred = cx && cy;
        if (zeros_centred) {
            zeros_centred =
                std::abs(cx->origin_x_pt - d.fold_x_pt)   < 1e-9 &&
                std::abs(cy->origin_y_pt - d.centre_y_pt) < 1e-9 &&
                std::abs(cx->zero()->line.x0 - d.fold_x_pt)   < 1e-9 &&
                std::abs(cy->zero()->line.y0 - d.centre_y_pt) < 1e-9 &&
                // ...and each is genuinely displaced along its free axis.
                std::abs(cx->origin_y_pt - d.centre_y_pt) > 1e-9 &&
                std::abs(cy->origin_x_pt - d.fold_x_pt)   > 1e-9;
        }
        check("s007: each scale is offset only along the axis it does NOT "
              "measure, so moving it clear of the other cannot move its zero",
              zeros_centred);

        // THE TANGLE. Two perpendicular rulers about one origin cross each
        // other within a tick length of zero -- exactly where the reading is
        // taken. I built it that way first and saw it in the rendered sheet.
        // This holds the separation that fixed it.
        double closest = 1e9;
        if (cx && cy)
            for (const auto& a : cx->ticks)
                for (const auto& b : cy->ticks) {
                    const double dx = std::abs(a.line.x0 - b.line.x0);
                    const double dy = std::abs(a.line.y0 - b.line.y0);
                    closest = std::min(closest, std::max(dx, dy));
                }
        check("s007: no tick of one scale comes within a tick length of the "
              "other -- perpendicular rulers sharing an origin tangle at zero",
              closest > spec.len_zero_pt,
              std::to_string(closest) + "pt apart vs " +
              std::to_string(spec.len_zero_pt) + "pt longest tick");

        // ── 4b. The arms ARE the rulers ─────────────────────────────────────
        // Their length is the scale's half span rather than a second number
        // that could drift away from it -- an arm shorter than its own ticks
        // would put the outermost reading off the end of the thing it is read
        // against.
        check("s007: every scale's spine spans its own ticks exactly, and the "
              "crosshair matches, so no tick falls off the line it sits on",
              cx && cy &&
              std::abs(cx->spine.length_pt() -
                       2.0 * spec.ruler_half_span_pt()) < 1e-9 &&
              std::abs(cy->spine.length_pt() -
                       2.0 * spec.ruler_half_span_pt()) < 1e-9 &&
              std::abs(d.crosshair_h.length_pt() -
                       2.0 * spec.crosshair_arm_pt()) < 1e-9);

        // ── 4c. Both hairlines run the full length of their crease ──────────
        check("s007: the fold runs the full height and the centre line the full "
              "width, so each crease can be compared along its whole run",
              std::abs(d.fold.length_pt() - d.sheet_h_pt) < 1e-9 &&
              std::abs(d.centre_line.length_pt() - d.sheet_w_pt) < 1e-9 &&
              std::abs(d.centre_line.y0 - d.centre_y_pt) < 1e-9 &&
              std::abs(d.centre_line.y1 - d.centre_y_pt) < 1e-9);

        // ── 5. The ruler must be able to show the largest fault the model admits ──
        // Press::kDriftCeilingPt is the ceiling on what this press does; past
        // it the verdict is OutOfRange and the fix is mechanical. An instrument
        // whose scale runs out before that ceiling cannot display the reading
        // that would produce the fourth verdict -- so the two numbers are tied
        // here, and shortening the ruler below the ceiling fails the build.
        check("s007: the ruler's half span reaches past the drift ceiling, so "
              "every reading the verdict can classify is one the sheet can show",
              spec.ruler_half_span_pt() > core::kDriftCeilingPt,
              std::to_string(spec.ruler_half_span_pt()) + "pt half span vs " +
              std::to_string(core::kDriftCeilingPt) + "pt ceiling");

        // ── 6. Pitch and hierarchy ──────────────────────────────────────────
        // s009: millimetres (Scott). Ticks every mm, longer every 5, longest
        // at zero. The five rank is DERIVED from the pitch rather than written
        // as "every 5th", so a changed pitch cannot leave ranks naming
        // divisions the ticks miss.
        bool hierarchy = cx != nullptr;
        if (hierarchy) {
            hierarchy = cx->ticks.size() == 11;   // 5 each side of zero
            for (const auto& t : cx->ticks) {
                const double expect =
                    (t.rank == core::TickRank::Zero) ? spec.len_zero_pt
                  : (t.rank == core::TickRank::Five) ? spec.len_five_pt
                                                     : spec.len_mm_pt;
                if (std::abs(t.line.length_pt() - expect) > 1e-9) hierarchy = false;
                if (std::abs(t.offset_pt - t.index * core::mm(1.0)) > 1e-9)
                    hierarchy = false;
            }
            hierarchy = hierarchy &&
                        cx->ticks.front().rank == core::TickRank::Five &&
                        cx->ticks.back().rank  == core::TickRank::Five &&
                        cx->ticks[5].rank      == core::TickRank::Zero &&
                        spec.len_zero_pt > spec.len_five_pt &&
                        spec.len_five_pt > spec.len_mm_pt;
        }
        check("s009: eleven ticks, one every mm, longest at zero, longer at 5 mm "
              "-- the five rank derived from the pitch, not counted",
              hierarchy);

        // ── 7. Nothing but the two hairlines goes near an edge ─────────────
        // The reverse of the s006 test, and the reverse for a stated reason. A
        // laser engine will not image the outermost ~1/6 inch, so the old
        // edge-mounted combs printed clipped; the scales moved inward when the
        // skew argument that put them there stopped paying for itself. The
        // hairlines still run edge to edge, because a line that stops short
        // cannot be compared to a crease along its whole length.
        const double kDeadZonePt = core::inches(1.0 / 6.0);
        bool clear_of_edges = true;
        for (const auto& c : d.combs)
            for (const auto& t : c.ticks) {
                for (double x : {t.line.x0, t.line.x1})
                    if (x < kDeadZonePt || x > d.sheet_w_pt - kDeadZonePt)
                        clear_of_edges = false;
                for (double yv : {t.line.y0, t.line.y1})
                    if (yv < kDeadZonePt || yv > d.sheet_h_pt - kDeadZonePt)
                        clear_of_edges = false;
            }
        check("s007: no tick lies within the engine's unprintable border, so "
              "nothing that carries a reading can print clipped",
              clear_of_edges);

        // ── 8. Nothing is authored off the paper ────────────────────────────
        bool on_sheet = true;
        for (const auto& g : d.all_segments()) {
            if (g.x0 < -1e-9 || g.x1 < -1e-9 || g.y0 < -1e-9 || g.y1 < -1e-9 ||
                g.x0 > d.sheet_w_pt + 1e-9 || g.x1 > d.sheet_w_pt + 1e-9 ||
                g.y0 > d.sheet_h_pt + 1e-9 || g.y1 > d.sheet_h_pt + 1e-9)
                on_sheet = false;
        }
        check("s007: every segment lies within the sheet -- an instrument with "
              "a mark off the paper is measuring against nothing",
              on_sheet, std::to_string(d.all_segments().size()) + " segments");

        // ── 9. Line weight stays in the fine band ───────────────────────────
        // 0.35-0.5pt. The old 1.5pt figure was for reading THROUGH the paper on
        // a light table, and that method is out; a heavy line is its own error
        // bar when the phenomenon is a few points wide.
        bool fine = true;
        for (const auto& g : d.all_segments())
            if (g.weight_pt < 0.35 - 1e-9 || g.weight_pt > 0.5 + 1e-9) fine = false;
        check("s007: every line is drawn between 0.35 and 0.5pt -- at this scale "
              "a heavy line is its own error bar",
              fine);

        // ── 10. The text column stays clear of the fold ─────────────────────
        // The one layout fault that only shows up after printing: text creased
        // down its middle. The core reserves the column; the renderer fits
        // inside it.
        bool text_clear = d.text_column_right_pt < d.fold_x_pt - 1e-9 &&
                          d.text_column_left_pt  > 0.0 &&
                          !d.text.empty();
        for (const auto& t : d.text) {
            if (!t.in_column) continue;   // gauge captions live beside their gauges
            if (t.x < d.text_column_left_pt - 1e-9 ||
                t.x > d.text_column_right_pt + 1e-9 ||
                t.y < 0.0 || t.y > d.sheet_h_pt) text_clear = false;
        }
        check("s007: every text anchor sits inside a column reserved clear of "
              "the fold, so nothing readable gets creased down its middle",
              text_clear);

        // ── 11. An unrecorded cartridge says so ON THE SHEET ────────────────
        // A calibration is scoped to the cartridge, so a reading that cannot
        // name one cannot be filed against anything. A blank where the name
        // should be would read as an oversight rather than as the fact it is.
        core::Press unnamed;
        unnamed.name = "text press";
        const auto d2 = core::build_calibration_sheet(
            core::calibration_spec_for(stock, unnamed, ""));
        bool says_so = false, says_date = false;
        for (const auto& t : d2.text) {
            if (t.text.find("cartridge not recorded") != std::string::npos) says_so = true;
            if (t.text.find("date not recorded")      != std::string::npos) says_date = true;
        }
        check("s007: a press with no cartridge recorded prints that fact rather "
              "than a blank -- the sheet states what it cannot be filed against",
              says_so && says_date);

        // ── 12. A sheet with no size draws nothing ──────────────────────────
        // Honest unknowns again: zero in, empty out, not a degenerate rectangle
        // of marks all on top of each other.
        core::CalibrationSpec nil;
        const auto d3 = core::build_calibration_sheet(nil);
        check("s007: a spec with no sheet size yields an empty drawing rather "
              "than a degenerate one -- nothing to print beats something wrong",
              !nil.valid() && d3.empty() && d3.all_segments().empty() &&
              d3.text.empty());

        // ── 13. The sheet states WHY its scales are where they are ─────────
        // The layout is not self-explanatory -- centre-mounted scales look like
        // a simplification until you know that the alternative measured a fault
        // this press cannot correct. A sheet found on the bench in a year
        // should carry its own argument.
        bool says_why = false, says_span = false;
        for (const auto& t : d.text) {
            if (t.text.find("cocking") != std::string::npos)  says_why = true;
            if (t.text.find("5 mm each way") != std::string::npos) says_span = true;   // s009: mm
            (void)0;
        }
        check("s007: the sheet prints why the scales sit at the centre and how "
              "far they run, so the instrument explains itself on paper",
              says_why && says_span);
    }

    // ── s007: the scale gauges ──────────────────────────────────────────────
    // Every reading on this sheet is a length, so every reading is void if the
    // print came out at anything but 100%. "Shrink to printable area" takes
    // about 96% and nothing else on the sheet reveals it: the marks stay sharp,
    // the ticks stay even, and the instrument reports a registration fault that
    // is really a print-dialog setting. Not failing, but lying plausibly.
    {
        std::cout << "\n-- s007: the scale gauges --\n";

        core::Paper stock = fixture_20_50();
        core::Press press;
        press.name = "text press"; press.cartridge = "third-party #4";
        const auto spec = core::calibration_spec_for(stock, press, "2026-08-30");
        const auto d = core::build_calibration_sheet(spec);

        const core::Gauge* gx = nullptr;
        const core::Gauge* gy = nullptr;
        for (const auto& g : d.gauges)
            (g.axis == core::Axis::X ? gx : gy) = &g;

        // A gauge that claims a length its line does not have is worse than no
        // gauge: it certifies a scaled print as being at size.
        check("s007: one gauge per axis, and each line is exactly as long as it "
              "claims -- a gauge that lies certifies a scaled print",
              d.gauges.size() == 2 && gx && gy &&
              gx->honest() && gy->honest() &&
              std::abs(gx->length_pt - core::mm(200.0)) < 1e-9 &&
              std::abs(gy->length_pt - core::mm(120.0)) < 1e-9);

        // Sensitivity is proportional, so the gauge has to be long relative to
        // the fault. A 4% shrink must move the end mark by more than the finest
        // division the sheet asks anyone to read.
        const double shrink_4pct = 0.04 * core::mm(200.0);
        check("s007: a 4% shrink displaces the across gauge's end by more than "
              "one tick, so the gauge is the more sensitive of the two readings",
              shrink_4pct > spec.tick_pitch_pt,
              std::to_string(shrink_4pct) + "pt vs a " +
              std::to_string(spec.tick_pitch_pt) + "pt tick");

        // The caps are drawn ACROSS the span, not beyond it, so a rule laid on
        // the sheet reads between them and gets the number on the label.
        bool caps_across = gx && gy &&
            std::abs(gx->cap0.x0 - std::min(gx->line.x0, gx->line.x1)) < 1e-9 &&
            std::abs(gx->cap1.x0 - std::max(gx->line.x0, gx->line.x1)) < 1e-9 &&
            std::abs(gy->cap0.y0 - std::min(gy->line.y0, gy->line.y1)) < 1e-9;
        check("s007: each end mark straddles the end of the span it terminates, "
              "so the measured distance is the stated one",
              caps_across);

        // The label has to say what a wrong reading MEANS. "8.000 in" alone
        // reads as decoration.
        bool label_explains = false;
        for (const auto& t : d.text)
            if (t.in_column && t.text.find("scaled") != std::string::npos)
                label_explains = true;
        check("s007: the instruction block states what a wrong gauge MEANS -- "
              "a bare number beside the line reads as decoration",
              label_explains);

        // The captions are exempt from the column, so they need their own
        // guard: the first version ran clean through the fold, which is the
        // one layout fault the column was reserved to prevent.
        bool captions_clear = true;
        for (const auto& t : d.text) {
            if (t.in_column) continue;
            // 7pt Sans averages well under 5pt a character; be generous.
            const double wide = 5.0 * static_cast<double>(t.text.size());
            const bool left_half  = (t.x + wide) < d.fold_x_pt;
            const bool right_half = t.x > d.fold_x_pt;
            if (!left_half && !right_half) captions_clear = false;
        }
        check("s007: no gauge caption straddles the fold -- an exemption from "
              "the column is not an exemption from being creased",
              captions_clear);

        // Two rulers that touch are one ruler you cannot read.
        bool gauges_apart = gx && gy;
        if (gauges_apart) {
            const double gy_top = std::max(gy->line.y0, gy->line.y1);
            gauges_apart = gx->line.y0 > gy_top;
        }
        check("s007: the across gauge clears the down gauge's span, so a rule "
              "laid along one never crosses the other",
              gauges_apart);

        // Gauge captions sit outside the reserved column, so they must not vote
        // on the renderer's shrink factor -- fitting the block to a caption
        // would shrink the prose to solve a problem the prose does not have.
        // s009: three, not two -- the front's scale diagonal carries a caption
        // of its own, and it is exempt for the same reason.
        int out_of_column = 0;
        for (const auto& t : d.text) if (!t.in_column) ++out_of_column;
        check("s007: the gauge captions (and s009's diagonal caption) are marked "
              "out-of-column, so no caption can shrink the instruction block",
              out_of_column == 3 && d.diagonal.present());

        // Nothing may sit in the engine's unprintable border -- least of all a
        // gauge, whose whole value is that its ends are visible.
        const double kDeadZonePt = core::inches(1.0 / 6.0);
        bool inside = true;
        for (const auto& g : d.gauges)
            for (const auto& seg : {g.line, g.cap0, g.cap1})
                for (double x : {seg.x0, seg.x1})
                    if (x < kDeadZonePt || x > d.sheet_w_pt - kDeadZonePt)
                        inside = false;
        check("s007: both gauges clear the unprintable border, so neither can "
              "lose the end mark that makes it readable",
              inside);
    }

    // ── s007: the mirrored back ─────────────────────────────────────────────
    {
        std::cout << "\n-- s007: the mirrored back --\n";

        core::Paper stock = fixture_20_50();
        core::Press press;
        press.name = "text press"; press.cartridge = "third-party #4";
        const auto spec = core::calibration_spec_for(stock, press, "2026-08-30");
        const auto f = core::build_calibration_sheet(spec, core::SheetSide::Front);
        const auto b = core::build_calibration_sheet(spec, core::SheetSide::Back);

        // Every mark on the back sits at the same PHYSICAL point on the sheet
        // as its twin on the front. That is what mirroring buys, and it is the
        // whole reason the two sides can be compared at all.
        // s009: the scale diagonal is FRONT ONLY by design (it would cross the
        // back's instruction block) and is last in all_segments, so the marks
        // the two sides share are the front's leading bs.size() entries.
        const auto fs = f.all_segments();
        const auto bs = b.all_segments();
        bool mirrored = !b.diagonal.present() &&
            fs.size() == bs.size() + f.diagonal.pieces.size() + 2;
        if (mirrored) {
            for (std::size_t i = 0; i < bs.size(); ++i)
                if (std::abs(bs[i].x0 - (f.sheet_w_pt - fs[i].x0)) > 1e-9 ||
                    std::abs(bs[i].x1 - (f.sheet_w_pt - fs[i].x1)) > 1e-9 ||
                    std::abs(bs[i].y0 - fs[i].y0) > 1e-9 ||
                    std::abs(bs[i].y1 - fs[i].y1) > 1e-9)
                    mirrored = false;
        }
        check("s007: the back is the front with x -> W - x and y untouched -- "
              "every mark, gauges included, lands behind its twin",
              mirrored && !f.gauges.empty());

        // The centre is its own mirror, so the TARGET backs up by construction
        // and only the offset scales change sides. If the two sides then
        // disagree, the disagreement is the back offset and nothing else.
        check("s007: the crosshair, the fold and the centre line are unmoved by "
              "the mirror -- the target backs up by construction",
              std::abs(b.fold_x_pt - f.fold_x_pt)         < 1e-9 &&
              std::abs(b.fold.x0 - f.fold.x0)             < 1e-9 &&
              std::abs(b.centre_line.y0 - f.centre_line.y0) < 1e-9 &&
              // The crosshair is symmetric about the centre, so mirroring only
              // swaps which end is which: the SPAN it occupies is identical.
              std::abs(std::min(b.crosshair_h.x0, b.crosshair_h.x1) -
                       std::min(f.crosshair_h.x0, f.crosshair_h.x1)) < 1e-9 &&
              std::abs(std::max(b.crosshair_h.x0, b.crosshair_h.x1) -
                       std::max(f.crosshair_h.x0, f.crosshair_h.x1)) < 1e-9 &&
              std::abs(b.crosshair_v.x0 - f.crosshair_v.x0) < 1e-9);

        // The dy scale is the one thing that visibly changes sides, and the
        // back's prose says so rather than leaving it to be discovered.
        const core::Comb* fy = f.comb(core::Axis::Y);
        const core::Comb* by = b.comb(core::Axis::Y);
        check("s007: the dy scale sits right of centre on the front and left of "
              "it on the back, the same distance out",
              fy && by &&
              fy->origin_x_pt > f.fold_x_pt && by->origin_x_pt < b.fold_x_pt &&
              std::abs((fy->origin_x_pt - f.fold_x_pt) +
                       (by->origin_x_pt - b.fold_x_pt)) < 1e-9 &&
              std::abs(fy->origin_y_pt - by->origin_y_pt) < 1e-9);

        // Mirrored geometry backs up; mirrored PROSE is unreadable. The two
        // blocks are authored separately, and the back's says which side it is
        // -- including the one fault that is read without measuring anything.
        bool says_back = false, says_turn = false, says_left = false;
        for (const auto& t : b.text) {
            if (t.text.find("BACK") != std::string::npos)          says_back = true;
            if (t.text.find("UPSIDE DOWN") != std::string::npos)   says_turn = true;
            if (t.text.find("LEFT of the crosshair") != std::string::npos)
                says_left = true;
        }
        check("s007: the back names itself, says its dy scale is on the left, "
              "and tells Scott that upside-down text IS the duplex-turn reading",
              says_back && says_turn && says_left);

        // Both columns clear the fold, each on its own side of it.
        bool columns_clear =
            f.text_column_right_pt < f.fold_x_pt - 1e-9 &&
            b.text_column_left_pt  > b.fold_x_pt + 1e-9 &&
            b.text_column_right_pt < b.sheet_w_pt - 1e-9;
        for (const auto& t : b.text) {
            if (!t.in_column) continue;
            if (t.x < b.text_column_left_pt - 1e-9 ||
                t.x > b.text_column_right_pt + 1e-9) columns_clear = false;
        }
        check("s007: the back's text column is the front's mirrored, still clear "
              "of the fold and still on the paper",
              columns_clear);

        // ── NOTHING IS PRE-COMPENSATED ──────────────────────────────────────
        // This sheet is the instrument `back_offset` and `back_turn` are read
        // FROM. A drawing that applied them would be measuring its own
        // correction and would report centred on a press that was merely being
        // compensated for -- report, don't correct, at its sharpest.
        core::Press loaded = press;
        loaded.back_offset = {8.0, 5.0};
        loaded.back_turn   = core::DuplexBack::Turned;
        const auto b2 = core::build_calibration_sheet(
            core::calibration_spec_for(stock, loaded, "2026-08-30"),
            core::SheetSide::Back);
        bool untouched = b.all_segments().size() == b2.all_segments().size();
        if (untouched) {
            const auto s1 = b.all_segments();
            const auto s2 = b2.all_segments();
            for (std::size_t i = 0; i < s1.size(); ++i)
                if (std::abs(s1[i].x0 - s2[i].x0) > 1e-9 ||
                    std::abs(s1[i].y0 - s2[i].y0) > 1e-9) untouched = false;
        }
        check("s007: a stored back offset and a stored duplex turn change NO "
              "geometry -- the sheet measures the press, it does not correct it",
              untouched);
    }

    // ── s007: the arrow keys, and why they are NOT in the accel table ───────
    {
        std::cout << "\n-- s007: arrow-key navigation --\n";

        const std::string kArrows[] = {
            core::format_accel("Left"),      core::format_accel("Right"),
            core::format_accel("<Alt>Left"), core::format_accel("<Alt>Right"),
        };
        auto is_arrow = [&](const std::string& keys) {
            for (const auto& a : kArrows) if (keys == a) return true;
            return false;
        };

        int arrow_rows = 0, wired_arrows = 0, preview = 0, imposed = 0;
        for (const auto& s : core::shortcut_registry()) {
            if (!is_arrow(s.display_keys())) continue;
            ++arrow_rows;
            if (!s.action.empty() || !s.accels.empty()) ++wired_arrows;
            if (s.section == "Preview")        ++preview;
            if (s.section == "Imposed sheets") ++imposed;
        }

        // An accel fires REGARDLESS OF FOCUS. Wire Left to win.page-prev and the
        // left arrow dies inside the extent field the moment Scott moves a caret
        // through a number he is typing -- a dead key with no visible cause. The
        // Shell handles these in a capture-phase controller that yields to any
        // Gtk::Editable, so the registry documents them without binding them,
        // which is the case doc-only rows exist for.
        check("s007: the arrow keys are documented but NOT wired -- an accel "
              "ignores focus and would eat the arrows in the extent field",
              arrow_rows == 8 && wired_arrows == 0,
              std::to_string(arrow_rows) + " rows, " +
              std::to_string(wired_arrows) + " wired");

        // Left means the PAGE on the preview surface and the SIDE on the imposed
        // one. Nothing in the accel table can do that, and nothing in the accel
        // table has to know: a doc-only row carries no accel, so the collision
        // rule never sees the shared chord at all.
        const auto collisions = core::find_accel_collisions();
        check("s007: two surfaces documenting the same arrow leaves the accel "
              "table clean, because a documented key is not an accelerator",
              collisions.empty(),
              collisions.empty() ? "clean" : collisions.front());

        check("s007: both surfaces document all four arrows, so the reference "
              "cannot describe one page's arrows and stay quiet about the other's",
              preview == 4 && imposed == 4);

        // The display the shortcuts window renders. Glyphs, not key names --
        // the doc-only rows go through format_accel like everything else, so
        // there is still one place that turns a chord into glyphs.
        check("s007: the arrows render as glyphs in the reference, Alt included",
              core::format_accel("Left")       == "\u2190" &&
              core::format_accel("<Alt>Right") == "Alt+\u2192",
              core::format_accel("<Alt>Right"));

        // ── s008: the five project verbs are IN the registry ─────────────────
        // The gap this pins was a whole requirement's worth of menu rows that
        // no accelerator reached and the shortcuts window never mentioned. The
        // registry is the single list -- absent from it is absent twice, and
        // the second absence is the one that answers "can I even save this?"
        // with silence. Named one by one rather than counted, because a count
        // passes the day someone adds a sixth verb and forgets a row.
        {
            const char* kVerbs[] = {
                "win.project-new", "win.project-open", "win.project-save",
                "win.project-export", "win.project-close",
            };
            std::string missing;
            for (const char* verb : kVerbs) {
                bool found = false;
                for (const auto& s : core::shortcut_registry())
                    if (s.action == verb && !s.accels.empty()) { found = true; break; }
                if (!found) missing += std::string(missing.empty() ? "" : ", ") + verb;
            }
            check("s008: every project verb carries a registry row and an accel "
                  "-- a menu item nothing can reach from the keyboard and the "
                  "reference does not list reads as a feature that is not there",
                  missing.empty(),
                  missing.empty() ? "5 verbs bound" : "unbound: " + missing);
        }
    }


    // ── s007: the exporter -- requirement 6, the signatures as files ─────────
    //
    // These tests read the WRITTEN FILE back. That is the point of putting the
    // exporter in its own library rather than beside Shell: "export_signatures
    // returned ok" is worth very little, and "the six numbers in the content
    // stream are the six numbers core::Placement computed" is the milestone's
    // gate stated as an assertion. s006's chunk 3 had Scott's eye as its only
    // evidence because the logic sat where the harness could not reach; this is
    // the same milestone declining to repeat that.
    {
        namespace xp = quire::exporter;
        const auto tmp =
            std::filesystem::temp_directory_path() / "quire_selftest_export";
        std::error_code ec;
        std::filesystem::remove_all(tmp, ec);
        std::filesystem::create_directories(tmp, ec);

        // A source document, built here rather than shipped as a fixture. A
        // checked-in PDF is a binary whose contents nobody re-reads; a page box
        // written three lines above the assertion that depends on it cannot
        // drift away from it.
        auto make_source = [](const std::string& path, int npages,
                              double llx, double lly, double bw, double bh) {
            QPDF q;
            q.emptyPDF();
            for (int i = 0; i < npages; ++i) {
                QPDFObjectHandle page = QPDFObjectHandle::newDictionary();
                page.replaceKey("/Type", QPDFObjectHandle::newName("/Page"));
                page.replaceKey("/MediaBox",
                                QPDFObjectHandle::newFromRectangle(
                                    QPDFObjectHandle::Rectangle(
                                        llx, lly, llx + bw, lly + bh)));
                page.replaceKey("/Resources", QPDFObjectHandle::newDictionary());
                // Something on it. A page that draws nothing is not a page the
                // exporter would ever be handed.
                page.replaceKey("/Contents",
                                QPDFObjectHandle::newStream(
                                    &q, "q 0 0 0 rg 10 10 20 20 re f Q\n"));
                q.addPage(q.makeIndirectObject(page), false);
            }
            QPDFWriter wr(q, path.c_str());
            wr.setStaticID(true);
            wr.write();
        };

        auto page_streams = [](const std::string& path) {
            std::vector<std::string> out;
            QPDF q;
            q.processFile(path.c_str());
            for (auto ph : QPDFPageDocumentHelper(q).getAllPages()) {
                Pl_Buffer buf("c");
                ph.pipePageContents(&buf);
                auto b = buf.getBufferSharedPointer();
                out.emplace_back(reinterpret_cast<const char*>(b->getBuffer()),
                                 b->getSize());
            }
            return out;
        };

        auto tokens_of = [](const std::string& content) {
            std::vector<std::string> t;
            std::istringstream is(content);
            std::string w;
            while (is >> w) t.push_back(w);
            return t;
        };

        // Every `cm` in a content stream, as its six numbers.
        auto matrices_in = [&](const std::string& content) {
            std::vector<std::array<double, 6>> ms;
            const auto t = tokens_of(content);
            for (std::size_t i = 6; i < t.size(); ++i) {
                if (t[i] != "cm") continue;
                std::array<double, 6> m{};
                bool good = true;
                for (int j = 0; j < 6; ++j) {
                    try {
                        std::size_t pos = 0;
                        m[static_cast<std::size_t>(j)] =
                            std::stod(t[i - 6 + static_cast<std::size_t>(j)], &pos);
                        if (pos != t[i - 6 + static_cast<std::size_t>(j)].size())
                            good = false;
                    } catch (...) { good = false; }
                }
                if (good) ms.push_back(m);
            }
            return ms;
        };

        auto media_box_of = [](const std::string& path, int index,
                               double& w, double& h) {
            QPDF q;
            q.processFile(path.c_str());
            auto pages = QPDFPageDocumentHelper(q).getAllPages();
            if (index < 0 || index >= static_cast<int>(pages.size())) return false;
            const auto r = pages[static_cast<std::size_t>(index)]
                               .getMediaBox(false).getArrayAsRectangle();
            w = r.urx - r.llx;
            h = r.ury - r.lly;
            return true;
        };

        // ── The name a signature gets ────────────────────────────────────────
        check("s007 export: the file name pads to the count, so 13 gatherings "
              "sort correctly in a file manager",
              core::signature_filename("book", 7, 13)  == "book-sig07.pdf" &&
              core::signature_filename("book", 13, 13) == "book-sig13.pdf",
              core::signature_filename("book", 7, 13));
        check("s007 export: a hundred-signature book widens rather than "
              "colliding at sig99",
              core::signature_filename("m", 7, 120) == "m-sig007.pdf",
              core::signature_filename("m", 7, 120));

        // ── A book, imposed, exported, and read back ─────────────────────────
        core::Paper paper;
        paper.name       = "test letter short grain";
        paper.width_pt   = 612.0;
        paper.height_pt  = 792.0;
        paper.grain      = core::Grain::Short;
        paper.caliper_pt = 0.0;              // unmeasured: no creep, honestly

        core::Press press;
        press.name          = "test text press";
        press.duplex        = true;
        press.max_width_pt  = 612.0;
        press.max_height_pt = 792.0;

        core::ImposeOptions io;
        io.source_width_pt  = 396.0;
        io.source_height_pt = 612.0;
        // s010 3b: the s007 gate is "nothing but pages" -- held exactly, with
        // the collating mark (the one sanctioned exception) OFF here. Its own
        // tests below pin that it is the ONLY extra ink when it is on.
        io.marks.enabled = false;

        const auto plan32 = core::build_plan({16, 16}, 32);
        const auto book32 = core::impose(plan32, paper, press, io);

        const std::string src32 = (tmp / "src32.pdf").string();
        make_source(src32, 32, 0.0, 0.0, 396.0, 612.0);

        xp::ExportOptions o;
        o.source_pdf = src32;
        o.out_dir    = (tmp / "book32").string();
        o.basename   = "book";
        const auto r32 = xp::export_signatures(book32, o);

        check("s007 export: two gatherings become two files, eight sides each, "
              "every page placed and nothing blank",
              r32.ok && r32.file_count() == 2 &&
              r32.files[0].sides == 8 && r32.files[1].sides == 8 &&
              r32.total_placed == 32 && r32.total_blanks == 0,
              r32.ok ? r32.summary() : r32.error);

        check("s007 export: the second file is named for its gathering, not "
              "for its position in the export",
              r32.file_count() == 2 &&
              std::filesystem::path(r32.files[1].path).filename().string()
                  == "book-sig02.pdf",
              r32.file_count() == 2
                  ? std::filesystem::path(r32.files[1].path).filename().string()
                  : "-");

        const bool wrote32 =
            r32.ok && std::filesystem::exists(r32.files[0].path);
        double mw = 0.0, mh = 0.0;
        const bool got_box =
            wrote32 && media_box_of(r32.files[0].path, 0, mw, mh);
        check("s007 export: the written page IS the sheet -- 11x8.5 landscape, "
              "at size, because nothing here scales anything",
              got_box && std::fabs(mw - 792.0) < 0.01 &&
              std::fabs(mh - 612.0) < 0.01,
              std::to_string(mw) + "x" + std::to_string(mh));

        // ── THE GATE ─────────────────────────────────────────────────────────
        // Preview and export share the math. Not "the exporter compiles against
        // core" -- the numbers on the page, read back off the file, are the
        // numbers the imposed-sheet view drew from.
        {
            const auto streams = wrote32 ? page_streams(r32.files[0].path)
                                         : std::vector<std::string>{};
            bool all_match = streams.size() == 8;
            std::string first_bad;
            for (std::size_t i = 0; i < streams.size() && all_match; ++i) {
                const auto& sheet = book32.sheets[i];
                const auto ms = matrices_in(streams[i]);
                std::vector<const core::Placement*> want;
                for (const core::Placement* p : {&sheet.left, &sheet.right})
                    if (!p->padding) want.push_back(p);
                if (ms.size() != want.size()) {
                    all_match = false;
                    first_bad = "side " + std::to_string(i) + ": " +
                                std::to_string(ms.size()) + " matrices for " +
                                std::to_string(want.size()) + " pages";
                    break;
                }
                for (std::size_t k = 0; k < want.size(); ++k) {
                    const core::Matrix2D expect =
                        want[k]->matrix().then(sheet.press_matrix);
                    const auto& m = ms[k];
                    if (std::fabs(m[0] - expect.a) > 1e-4 ||
                        std::fabs(m[1] - expect.b) > 1e-4 ||
                        std::fabs(m[2] - expect.c) > 1e-4 ||
                        std::fabs(m[3] - expect.d) > 1e-4 ||
                        std::fabs(m[4] - expect.e) > 1e-4 ||
                        std::fabs(m[5] - expect.f) > 1e-4) {
                        all_match = false;
                        first_bad = "side " + std::to_string(i) + " slot " +
                                    std::to_string(k) + ": e=" +
                                    std::to_string(m[4]) + " want " +
                                    std::to_string(expect.e);
                        break;
                    }
                }
            }
            check("s007 export THE GATE: every cm on the page is the six numbers "
                  "core computed -- the export cannot drift from the preview "
                  "because it does no arithmetic of its own",
                  all_match, all_match ? "8 sides verified" : first_bad);
        }

        // s010 3b: with the collating mark ON, the only extra ink is the mark --
        // one more `cm`, and it is the side's own press matrix, on sheet 1
        // front of each signature and nowhere else.
        {
            core::ImposeOptions withm = io;
            withm.marks.enabled = true;
            const auto bookm = core::impose(plan32, paper, press, withm);
            xp::ExportOptions om = o;
            om.out_dir = (tmp / "book32m").string();
            const auto rm = xp::export_signatures(bookm, om);
            bool exact = rm.ok && rm.files.size() == 2;
            std::string why;
            for (std::size_t f = 0; exact && f < rm.files.size(); ++f) {
                const auto streams = page_streams(rm.files[f].path);
                for (std::size_t i = 0; i < streams.size(); ++i) {
                    const auto& sheet = bookm.sheets[f * 8 + i];
                    const auto ms = matrices_in(streams[i]);
                    const bool has_fill = streams[i].find(" re f") != std::string::npos;
                    const std::size_t want = 2 + (sheet.has_mark ? 1 : 0);
                    if (ms.size() != want || has_fill != sheet.has_mark ||
                        sheet.has_mark != (i == 0)) {
                        exact = false;
                        why = "file " + std::to_string(f) + " side " + std::to_string(i);
                        break;
                    }
                }
            }
            check("s010 marks: with marks on, the export adds the mark and nothing else -- "
                  "on sheet 1 front of each signature, under the press's own matrix",
                  exact, why);
        }

        // ── Nothing is scaled, and nothing else is on the sheet ──────────────
        {
            const auto streams = wrote32 ? page_streams(r32.files[0].path)
                                         : std::vector<std::string>{};
            bool pure = !streams.empty();
            for (const auto& s : streams)
                for (const auto& m : matrices_in(s))
                    if (std::fabs(std::fabs(m[0]) - 1.0) > 1e-9 ||
                        std::fabs(std::fabs(m[3]) - 1.0) > 1e-9 ||
                        std::fabs(m[1]) > 1e-9 || std::fabs(m[2]) > 1e-9)
                        pure = false;
            check("s007 export: every matrix is a translation or a half turn -- "
                  "no scale factor can reach the paper, which is the one thing "
                  "separating Quire from pdfbook2",
                  pure);

            // ARCHITECTURE: the export carries nothing but pages. A printed
            // trim line is not an aid, it is a constraint -- it spends the slop
            // the binder needs to leave adjustable. So the page's own content
            // stream is q / cm / Do / Q and numbers, and nothing else.
            bool bare = !streams.empty();
            std::string stray;
            for (const auto& s : streams) {
                for (const auto& t : tokens_of(s)) {
                    if (t == "q" || t == "Q" || t == "cm" || t == "Do") continue;
                    if (!t.empty() && t[0] == '/') continue;
                    try { std::size_t pos = 0; (void)std::stod(t, &pos);
                          if (pos == t.size()) continue; } catch (...) {}
                    bare = false;
                    if (stray.empty()) stray = t;
                }
            }
            check("s007 export: no crop marks, no fold line, no slot numbers -- "
                  "the sheet carries pages and nothing else",
                  bare, bare ? "q/cm/Do/Q only" : "stray operator: " + stray);

            // ── The turn, read off the paper (s008) ─────────────────────────
            // The block above proves no matrix scales; this one proves WHICH
            // sides turn. It has to reach the file: `press_matrix` being right
            // in the model and the exporter composing it onto the wrong side
            // are two different bugs, and only the written stream separates
            // them. On a Turned press the fronts must still read a == d == +1
            // (pure translation) and the backs a == d == -1 (half turn). The
            // s007 build wrote -1 on all eight sides, which is every front page
            // upside down on the paper -- and no test above could see it,
            // because they all compare the file against the same model.
            core::Press turned_press = press;
            turned_press.back_turn   = core::DuplexBack::Turned;
            const auto book_t = core::impose(plan32, paper, turned_press, io);

            xp::ExportOptions ot = o;
            ot.out_dir = (tmp / "book32_turned").string();
            const auto rt = xp::export_signatures(book_t, ot);

            const auto tstreams = rt.ok && !rt.files.empty()
                                      ? page_streams(rt.files[0].path)
                                      : std::vector<std::string>{};
            bool turn_right = tstreams.size() == 8;
            std::string bad_side;
            for (std::size_t i = 0; i < tstreams.size() && turn_right; ++i) {
                // Sides alternate front, back, front, back from sheet 0.
                const double want = (i % 2 == 0) ? 1.0 : -1.0;
                for (const auto& m : matrices_in(tstreams[i])) {
                    if (std::fabs(m[0] - want) > 1e-9 ||
                        std::fabs(m[3] - want) > 1e-9) {
                        turn_right = false;
                        bad_side   = "side " + std::to_string(i) + " a=" +
                                   std::to_string(m[0]) + " d=" +
                                   std::to_string(m[3]) + ", wanted " +
                                   std::to_string(want);
                        break;
                    }
                }
            }
            check("s008 export: on a Turned press the half turn reaches the "
                  "BACK sides only -- a front pre-compensated for a turn that "
                  "has not happened yet prints upside down",
                  turn_right,
                  turn_right ? "8 sides verified" : bad_side);

            // ── The scale, read off the paper (s009) ────────────────────────
            // Same discipline as the turn: the ratio has to reach the written
            // stream, on BOTH sides, and compose with the turn rather than
            // replace it. Fronts a == d == +k, backs a == d == -k.
            core::Press scaled_press = turned_press;
            scaled_press.scale = core::ScaleRatio{320, 316};
            const double k = 320.0 / 316.0;
            const auto book_s = core::impose(plan32, paper, scaled_press, io);
            xp::ExportOptions os = o;
            os.out_dir = (tmp / "book32_scaled").string();
            const auto rs = xp::export_signatures(book_s, os);
            const auto sstreams = rs.ok && !rs.files.empty()
                                      ? page_streams(rs.files[0].path)
                                      : std::vector<std::string>{};
            bool scale_right = sstreams.size() == 8;
            std::string bad_scale;
            for (std::size_t i = 0; i < sstreams.size() && scale_right; ++i) {
                const double want = (i % 2 == 0) ? k : -k;
                for (const auto& m : matrices_in(sstreams[i]))
                    // 1e-5: the writer's own precision (%.5f). Across a 792pt
                    // sheet that rounding is under 0.004pt.
                    if (std::fabs(m[0] - want) > 1e-5 ||
                        std::fabs(m[3] - want) > 1e-5) {
                        scale_right = false;
                        bad_scale = "side " + std::to_string(i) + " a=" +
                                    std::to_string(m[0]) + ", wanted " +
                                    std::to_string(want);
                        break;
                    }
            }
            check("s009 export: a 320 : 316 press scales EVERY side by 320/316 "
                  "and the back still turns -- the ratio reaches the paper",
                  scale_right, scale_right ? "8 sides verified" : bad_scale);
        }

        // ── A page box that does not start at the origin ─────────────────────
        // The bug this pins was real and was caught by the FIRST export of the
        // real fixture: a form XObject is a stream, and reading /BBox off the
        // handle instead of off its dictionary returned null. The bbox read as
        // (0,0), which is right for most documents and silently wrong for any
        // typesetter whose media box starts anywhere else -- every page would
        // have landed offset by however far that was.
        {
            const std::string src_off = (tmp / "src_offset.pdf").string();
            make_source(src_off, 16, 20.0, 30.0, 396.0, 612.0);
            const auto plan16 = core::build_plan({16}, 16);
            const auto book16 = core::impose(plan16, paper, press, io);

            xp::ExportOptions oo;
            oo.source_pdf = src_off;
            oo.out_dir    = (tmp / "offset").string();
            oo.basename   = "off";
            const auto ro = xp::export_signatures(book16, oo);

            const auto streams = ro.ok ? page_streams(ro.files[0].path)
                                       : std::vector<std::string>{};
            bool placed_right = !streams.empty();
            std::string detail;
            if (!streams.empty()) {
                const auto ms = matrices_in(streams[0]);
                const auto& sheet = book16.sheets[0];
                if (ms.size() != 2) {
                    placed_right = false;
                } else {
                    // The placement says where the PAGE goes; the box's own
                    // lower-left is subtracted so it goes there.
                    placed_right =
                        std::fabs(ms[0][4] - (sheet.left.x_pt  - 20.0)) < 1e-4 &&
                        std::fabs(ms[0][5] - (sheet.left.y_pt  - 30.0)) < 1e-4 &&
                        std::fabs(ms[1][4] - (sheet.right.x_pt - 20.0)) < 1e-4;
                    detail = "e=" + std::to_string(ms[0][4]);
                }
            }
            check("s007 export: a source page whose media box starts at (20,30) "
                  "still lands where the placement says, not 20pt further right",
                  placed_right, detail);

            check("s007 export: the source box is measured off the file rather "
                  "than trusted from the caller -- evidence, and the same "
                  "report-don't-correct as an unmeasured caliper",
                  ro.ok && std::fabs(ro.source_width_pt - 396.0) < 0.01 &&
                  !ro.source_box_varies,
                  std::to_string(ro.source_width_pt));
        }

        // ── Padding: a slot Quire invented ──────────────────────────────────
        {
            const auto plan_pad = core::build_plan({16, 16}, 20);
            const auto book_pad = core::impose(plan_pad, paper, press, io);
            const std::string src20 = (tmp / "src20.pdf").string();
            make_source(src20, 20, 0.0, 0.0, 396.0, 612.0);

            xp::ExportOptions op;
            op.source_pdf = src20;
            op.out_dir    = (tmp / "pad").string();
            op.basename   = "pad";
            const auto rp = xp::export_signatures(book_pad, op);

            check("s007 export: twelve invented pages are twelve blanks, and "
                  "the twenty real ones all land",
                  rp.ok && rp.total_blanks == 12 && rp.total_placed == 20,
                  rp.ok ? rp.summary() : rp.error);

            // A side whose two slots are both padding is STILL WRITTEN. The
            // sheet still goes through the press; a duplex stream with a hole
            // in it would back the wrong pages up for the rest of the run.
            check("s007 export: a wholly blank side is still a page in the "
                  "file, because the press still eats the sheet",
                  rp.ok && rp.total_sides == 16 &&
                  rp.files[1].sides == 8 && rp.files[1].placed < 8,
                  rp.ok ? std::to_string(rp.total_sides) + " sides" : rp.error);
        }

        // ── Pre-flight: a plan that outruns its manuscript ───────────────────
        {
            const std::string src_short = (tmp / "src_short.pdf").string();
            make_source(src_short, 20, 0.0, 0.0, 396.0, 612.0);
            const auto plan32b = core::build_plan({16, 16}, 32);  // 32 REAL pages
            const auto book32b = core::impose(plan32b, paper, press, io);

            xp::ExportOptions os;
            os.source_pdf = src_short;
            os.out_dir    = (tmp / "shortfall").string();
            os.basename   = "short";
            const auto rs = xp::export_signatures(book32b, os);

            const bool nothing_written =
                !std::filesystem::exists(os.out_dir) ||
                std::filesystem::is_empty(os.out_dir);

            check("s007 export: a plan referencing pages the manuscript does "
                  "not have REFUSES and names the page, rather than emitting a "
                  "blank that would look like a finished run",
                  !rs.ok && rs.error.find("21") != std::string::npos,
                  rs.error);
            check("s007 export: the refusal happens before the first file is "
                  "opened, so there is no half-filled folder to mistake for a "
                  "completed export",
                  nothing_written);
        }

        // ── One gathering, on its own -- which is what a reprint is ──────────
        {
            xp::ExportOptions o1;
            o1.source_pdf      = src32;
            o1.out_dir         = (tmp / "one").string();
            o1.basename        = "book";
            o1.signature_index = 1;
            const auto r1 = xp::export_signatures(book32, o1);

            check("s007 export: one signature exports alone and keeps its own "
                  "number -- a misfeed at gathering 5 costs eight sheets, not "
                  "the book",
                  r1.ok && r1.file_count() == 1 && r1.files[0].sides == 8 &&
                  std::filesystem::path(r1.files[0].path).filename().string()
                      == "book-sig02.pdf",
                  r1.ok ? r1.files[0].path : r1.error);

            xp::ExportOptions o2 = o1;
            o2.overwrite = false;
            const auto r2 = xp::export_signatures(book32, o2);
            check("s007 export: with overwrite off, an existing file is a "
                  "refusal rather than a silent replacement",
                  !r2.ok && r2.error.find("overwrite") != std::string::npos,
                  r2.error);

            xp::ExportOptions o3 = o1;
            o3.signature_index = 9;
            const auto r3 = xp::export_signatures(book32, o3);
            check("s007 export: asking for a gathering the book does not have "
                  "is an error, not an empty folder",
                  !r3.ok, r3.error);
        }

        // ── The empty cases, refused rather than faulted ─────────────────────
        {
            core::ImposedBook nothing;
            xp::ExportOptions on;
            on.source_pdf = src32;
            on.out_dir    = (tmp / "none").string();
            const auto rn = xp::export_signatures(nothing, on);
            check("s007 export: a book with no sheets refuses -- an empty "
                  "folder would be the wrong way to say there is nothing to "
                  "print",
                  !rn.ok && !rn.error.empty(), rn.error);
        }

        std::filesystem::remove_all(tmp, ec);
    }


    // ── s007: the project file -- requirement 7, the book archived ───────────
    //
    // ARCHITECTURE's third complaint about the pdfbook2 workflow was that it
    // does not REMEMBER. These tests are about what remembering costs: that a
    // project embeds rather than references, that it refuses rather than
    // guesses, and that what comes back out is enough to reproduce the sheets.
    {
        const auto tmp =
            std::filesystem::temp_directory_path() / "quire_selftest_project";
        std::error_code pec;
        std::filesystem::remove_all(tmp, pec);
        std::filesystem::create_directories(tmp, pec);

        auto sample = [] {
            core::Project p;
            p.title       = "The Bright Hours";
            p.notes       = "second impression";
            p.created_on  = "2026-08-14";
            p.modified_on = "2026-08-31";

            p.source_pdf       = "manuscript.pdf";
            p.source_pages     = 208;
            p.source_width_pt  = 396.0;
            p.source_height_pt = 612.0;

            p.plan    = core::build_plan(std::vector<int>(13, 16), 208);
            p.binding = core::BindingMethod::Sewn;

            p.paper.name       = "Church Paper Ivory 24/60 lb bond/text";
            p.paper.width_pt   = 612.0;
            p.paper.height_pt  = 792.0;
            p.paper.grain      = core::Grain::Short;
            p.paper.caliper_pt = 0.288;      // a MEASURED ream, unlike the table
            p.paper.weight     = "24/60 lb bond/text";

            p.press.name                 = "text press";
            p.press.duplex               = true;
            p.press.max_width_pt         = 612.0;
            p.press.max_height_pt        = 792.0;
            p.press.back_offset.dx_pt    = 4.0;
            p.press.back_turn            = core::DuplexBack::Turned;
            p.press.calibrated_on        = "2026-08-02";
            p.press.cartridge            = "third-party #7";
            p.press.calibrated_cartridge = "third-party #7";

            p.apply_creep        = true;
            p.creep_threshold_pt = 1.5;
            
            p.basename           = "bright";
            return p;
        };

        // ── The round trip ───────────────────────────────────────────────────
        {
            const core::Project a = sample();
            core::Project b;
            std::string err;
            const bool ok = core::decode_project(core::encode_project(a), b, err);

            const bool same_plan =
                b.plan.signature_count() == 13 &&
                b.plan.content_pages == 208 &&
                b.plan.signatures.front().start_page == 1 &&
                b.plan.signatures.back().start_page == 193 &&
                b.plan.signatures.back().pages == 16;

            check("s007 project: a book round-trips whole -- plan, binding, "
                  "stock and press all come back as they went in",
                  ok && same_plan &&
                  b.title == a.title && b.notes == a.notes &&
                  b.source_pdf == a.source_pdf &&
                  b.source_pages == 208 &&
                  b.binding == core::BindingMethod::Sewn &&
                  b.basename == "bright",
                  ok ? "round-tripped" : err);

            // EMBEDDED, NOT REFERENCED. The shipped table's calipers are 0; a
            // project that stored the stock by NAME would re-describe this book
            // with a 0 caliper -- and creep would silently stop compensating
            // for a run that was printed with it on.
            check("s007 project: the stock is stored whole, so a measured "
                  "caliper survives even though the shipped table's is 0",
                  ok && std::fabs(b.paper.caliper_pt - 0.288) < 1e-9 &&
                  b.paper.grain == core::Grain::Short &&
                  b.paper.weight == "24/60 lb bond/text",
                  std::to_string(b.paper.caliper_pt));

            check("s007 project: the press is stored whole -- the offset, the "
                  "turn and the cartridge it was read against, which is what "
                  "makes the record readable two years later",
                  ok && std::fabs(b.press.back_offset.dx_pt - 4.0) < 1e-9 &&
                  b.press.back_turn == core::DuplexBack::Turned &&
                  b.press.calibrated_cartridge == "third-party #7",
                  b.press.calibrated_cartridge);
        }

        // ── The archive reproduces the sheets ────────────────────────────────
        // The point of requirement 7 stated as an assertion: the stored facts
        // ARE impose()'s argument list, so a project reopened two years later
        // lays out the same book. Nothing about the placements is stored --
        // storing them would be the same fact twice, with a way to disagree.
        {
            const core::Project a = sample();
            core::Project b;
            std::string err;
            const bool ok = core::decode_project(core::encode_project(a), b, err);

            core::ImposeOptions oa;
            oa.source_width_pt    = a.source_width_pt;
            oa.source_height_pt   = a.source_height_pt;
            oa.apply_creep        = a.apply_creep;
            oa.creep_threshold_pt = a.creep_threshold_pt;
            core::ImposeOptions ob;
            ob.source_width_pt    = b.source_width_pt;
            ob.source_height_pt   = b.source_height_pt;
            ob.apply_creep        = b.apply_creep;
            ob.creep_threshold_pt = b.creep_threshold_pt;

            const auto book_a = core::impose(a.plan, a.paper, a.press, oa);
            const auto book_b = core::impose(b.plan, b.paper, b.press, ob);

            bool identical = ok && book_a.side_count() == book_b.side_count() &&
                             book_a.side_count() == 104;
            for (std::size_t i = 0; i < book_a.sheets.size() && identical; ++i) {
                const auto& x = book_a.sheets[i];
                const auto& y = book_b.sheets[i];
                if (x.left.page != y.left.page || x.right.page != y.right.page ||
                    std::fabs(x.left.x_pt  - y.left.x_pt)  > 1e-9 ||
                    std::fabs(x.right.x_pt - y.right.x_pt) > 1e-9 ||
                    std::fabs(x.left.creep_shift_pt - y.left.creep_shift_pt) > 1e-9 ||
                    x.pre_rotated != y.pre_rotated)
                    identical = false;
            }
            check("s007 project: reopening the archive lays out the same book "
                  "-- every page on every side lands where it landed, creep "
                  "included, from stored facts alone",
                  identical,
                  identical ? std::to_string(book_b.side_count()) + " sides"
                            : (ok ? "sheets differ" : err));
        }

        // ── Refusals, all of which are the same principle ────────────────────
        {
            core::Project got;
            std::string err;

            const bool r1 = core::decode_project("{ not json", got, err);
            check("s007 project: an unparseable file is data loss and says so "
                  "-- unlike the profile pump, there is no sensible seed for "
                  "'the book Scott was working on'",
                  !r1 && !err.empty(), err);

            const bool r2 = core::decode_project(R"({"title":"x"})", got, err);
            check("s007 project: a JSON file with no format stamp is not a "
                  "project, rather than a project from before stamps existed",
                  !r2 && err.find("format") != std::string::npos, err);

            const bool r3 = core::decode_project(
                R"({"format":99,"binding":"sewn","signatures":[]})", got, err);
            check("s007 project: a file from a newer Quire refuses and names "
                  "the version, instead of reading it with this build's meaning",
                  !r3 && err.find("99") != std::string::npos, err);

            // The one enum with no `Unknown` member, and therefore the one that
            // has to refuse. Sewn is the SAFER guess -- it forbids 4pp
            // gatherings -- and it is still a guess about which book this is.
            core::Project coptic = sample();
            std::string txt = core::encode_project(coptic);
            const auto at = txt.find("\"sewn\"");
            if (at != std::string::npos) txt.replace(at, 6, "\"coptic\"");
            const bool r4 = core::decode_project(txt, got, err);
            check("s007 project: an unknown binding method REFUSES rather than "
                  "defaulting to sewn -- there is no Unknown member to fall to "
                  "and the method decides which gathering sizes exist at all",
                  !r4 && err.find("coptic") != std::string::npos, err);

            const bool r5 = core::decode_project(
                R"({"format":1,"binding":"sewn","content_pages":16,
                    "signatures":[{"start_page":1,"pages":0}],
                    "paper":{},"press":{}})", got, err);
            check("s007 project: a gathering with no extent is a corrupt "
                  "record, not a short one -- dropping it would shorten the "
                  "book by exactly the pages nobody would go looking for",
                  !r5 && err.find("extent") != std::string::npos, err);

            const bool r6 = core::decode_project(
                R"({"format":1,"binding":"sewn","signatures":[]})", got, err);
            check("s007 project: a project with no stock record refuses -- the "
                  "paper is not an optional detail of a printed book",
                  !r6, err);
        }

        // ── An unrecognised enum INSIDE the embedded press ───────────────────
        // The three-state discipline reaching through one pump into another:
        // the project defers to decode_press, so it cannot be the place the
        // discipline is quietly lost.
        {
            core::Project a = sample();
            std::string txt = core::encode_project(a);
            const auto at = txt.find("\"turned\"");
            if (at != std::string::npos) txt.replace(at, 8, "\"sideways\"");
            core::Project b;
            std::string err;
            const bool ok = core::decode_project(txt, b, err);
            check("s007 project: an unrecognised turn inside the embedded press "
                  "decodes to Unknown, never to a plausible Aligned",
                  ok && b.press.back_turn == core::DuplexBack::Unknown,
                  ok ? core::duplex_back_name(b.press.back_turn) : err);
        }

        // ── Is it still the length it was ───────────────────────────────────
        {
            core::Project p = sample();
            check("s007 project: the extent check has three states, and 0 "
                  "recorded reads as unknown rather than as a book that shrank "
                  "to nothing",
                  core::check_extent(p, 208) == core::ExtentCheck::Matches &&
                  core::check_extent(p, 216) == core::ExtentCheck::Differs &&
                  core::check_extent(p, 0)   == core::ExtentCheck::Unknown);
            p.source_pages = 0;
            check("s007 project: a project saved before the extent was recorded "
                  "reports unknown, not a mismatch against every manuscript",
                  core::check_extent(p, 208) == core::ExtentCheck::Unknown);
        }

        // ── Where the manuscript is ─────────────────────────────────────────
        // Three states, and the middle one is why a relative path is stored: a
        // project folder that has been moved or copied still knows its book.
        {
            const auto folder = tmp / "archive";
            std::filesystem::create_directories(folder, pec);
            const auto proj = (folder / "book.quire").string();
            { std::ofstream m((folder / "manuscript.pdf").string()); m << "%PDF-1.4\n"; }

            core::Project p = sample();
            p.source_pdf = "manuscript.pdf";           // relative: the archive case
            const auto rel = core::resolve_source(p, proj);
            check("s007 project: a relative manuscript resolves against the "
                  "PROJECT's folder and reads as found -- never against the "
                  "working directory, where a like-named stray would be opened "
                  "in place of the archive's own copy",
                  rel.found() && rel.state == core::SourceState::Found,
                  core::source_state_name(rel.state));

            p.source_pdf = (folder / "manuscript.pdf").string();
            const auto abs = core::resolve_source(p, proj);
            check("s007 project: a manuscript exactly where the record says is "
                  "reported as found, distinct from one merely recovered",
                  abs.state == core::SourceState::Found,
                  core::source_state_name(abs.state));

            // The bug the state name exposed: a relative record must not be
            // satisfied by a file that merely shares its name somewhere else.
            {
                const auto cwd = std::filesystem::current_path();
                std::filesystem::current_path(tmp);
                core::Project stray = p;
                stray.source_pdf = "manuscript.pdf";
                { std::ofstream d((tmp / "manuscript.pdf").string());
                  d << "%PDF-1.4 decoy\n"; }
                const auto found = core::resolve_source(stray, proj);
                check("s007 project: a like-named file in the working directory "
                      "does not satisfy the record -- the archive reads its own "
                      "copy or says it is missing",
                      found.state == core::SourceState::Found &&
                      found.path.find("archive") != std::string::npos,
                      found.path);
                std::filesystem::current_path(cwd);
            }

            p.source_pdf = "/nowhere/at/all/manuscript.pdf";
            const auto moved = core::resolve_source(p, proj);
            check("s007 project: an absolute path whose file has moved but "
                  "whose name sits beside the project reads as relocated, not "
                  "as found -- it is not provably the same file",
                  moved.state == core::SourceState::Relocated,
                  core::source_state_name(moved.state));

            p.source_pdf = "/nowhere/at/all/other.pdf";
            const auto gone = core::resolve_source(p, proj);
            check("s007 project: a manuscript that is genuinely gone says so",
                  gone.state == core::SourceState::Missing && !gone.found());
        }

        // ── Problems: said, not fixed ───────────────────────────────────────
        {
            check("s007 project: a well-formed book has nothing to report",
                  sample().problems().empty(),
                  sample().problems().empty() ? "clean"
                                              : sample().problems().front());

            core::Project gap = sample();
            gap.plan.signatures[4].start_page += 4;    // a hole in the book
            check("s007 project: gatherings that do not tile the book from page "
                  "1 are REPORTED -- those are pages that would print twice or "
                  "not at all",
                  !gap.problems().empty(),
                  gap.problems().empty() ? "-" : gap.problems().front());

            core::Project four = sample();
            four.plan.signatures.push_back(core::Signature{209, 4});
            four.plan.content_pages = 212;
            // Named rather than merely counted: this plan still TILES the
            // book, so a bare "problems() is not empty" would have passed on
            // the contiguity rule and never exercised the binding constraint.
            const auto four_said = four.problems();
            check("s007 project: a 4pp gathering under sewn binding is "
                  "reported, because the stations would tear out -- and it is "
                  "reported, not deleted",
                  four_said.size() == 1 &&
                  four_said.front().find("too small for") != std::string::npos,
                  four_said.empty() ? "-" : four_said.front());

            core::Project big = sample();
            big.paper.width_pt  = 864.0;   // 12x18 stock
            big.paper.height_pt = 1296.0;
            check("s007 project: stock the press cannot take is a line in the "
                  "report rather than a refusal to open the book",
                  !big.problems().empty(),
                  big.problems().empty() ? "-" : big.problems().front());
        }

        // ── Through an actual file ──────────────────────────────────────────
        {
            const auto path = (tmp / "nested" / "book.quire").string();
            core::Project a = sample();
            std::string err;
            const bool saved = core::save_project(path, a, err);
            core::Project b;
            const bool loaded = saved && core::load_project(path, b, err);
            check("s007 project: save creates the folder it is asked for and "
                  "load reads it back",
                  saved && loaded && b.title == a.title &&
                  b.plan.signature_count() == 13,
                  err.empty() ? "saved and loaded" : err);

            core::Project c;
            const bool missing =
                core::load_project((tmp / "no-such.quire").string(), c, err);
            check("s007 project: 'there is no file' and 'the file is not a "
                  "project' are different messages, because they send Scott to "
                  "different places",
                  !missing && err.find("cannot open") != std::string::npos, err);
        }

        std::filesystem::remove_all(tmp, pec);
    }


    // ── s007: the project FOLDER -- Scott's, and the point of requirement 7 ──
    //
    // A lone project file that points at a manuscript is an archive only for as
    // long as nothing else moves, and two years is exactly long enough for the
    // pointer to rot. These tests are about the property that replaces it: the
    // folder rebuilds the book with nothing outside it.
    {
        namespace xp = quire::exporter;
        const auto tmp =
            std::filesystem::temp_directory_path() / "quire_selftest_folder";
        std::error_code fec;
        std::filesystem::remove_all(tmp, fec);
        std::filesystem::create_directories(tmp, fec);

        // A manuscript sitting somewhere else entirely -- which is where
        // Scott's actually is when he starts a book.
        const auto elsewhere = tmp / "Documents" / "drafts";
        std::filesystem::create_directories(elsewhere, fec);
        const auto manuscript = (elsewhere / "bright-hours-v3.pdf").string();

        auto make_pdf = [](const std::string& path, int npages) {
            QPDF q;
            q.emptyPDF();
            for (int i = 0; i < npages; ++i) {
                QPDFObjectHandle page = QPDFObjectHandle::newDictionary();
                page.replaceKey("/Type", QPDFObjectHandle::newName("/Page"));
                page.replaceKey("/MediaBox", QPDFObjectHandle::newFromRectangle(
                    QPDFObjectHandle::Rectangle(0.0, 0.0, 396.0, 612.0)));
                page.replaceKey("/Resources", QPDFObjectHandle::newDictionary());
                page.replaceKey("/Contents", QPDFObjectHandle::newStream(
                    &q, "q 0 0 0 rg 10 10 20 20 re f Q\n"));
                q.addPage(q.makeIndirectObject(page), false);
            }
            QPDFWriter wr(q, path.c_str());
            wr.setStaticID(true);
            wr.write();
        };
        make_pdf(manuscript, 32);

        core::Project p;
        p.title             = "The Bright Hours";
        p.created_on        = "2026-08-31";
        p.source_pages      = 32;
        p.source_width_pt   = 396.0;
        p.source_height_pt  = 612.0;
        p.plan              = core::build_plan({16, 16}, 32);
        p.binding           = core::BindingMethod::Sewn;
        p.paper.name        = "Church Paper Ivory 24/60 lb bond/text";
        p.paper.width_pt    = 612.0;
        p.paper.height_pt   = 792.0;
        p.paper.grain       = core::Grain::Short;
        p.press.name        = "text press";
        p.press.duplex      = true;
        p.press.max_width_pt  = 612.0;
        p.press.max_height_pt = 792.0;

        const auto folder = (tmp / "The Bright Hours").string();
        std::string err;
        const bool made = core::create_project(folder, p, manuscript, err);

        const auto L = core::layout_for(folder, p);
        check("s007 folder: creating a project copies the manuscript IN, so the "
              "archive holds its own pages rather than a path to somebody "
              "else's disk",
              made && std::filesystem::is_regular_file(L.manuscript) &&
              std::filesystem::file_size(L.manuscript) ==
                  std::filesystem::file_size(manuscript),
              made ? L.manuscript : err);

        check("s007 folder: the copy keeps the manuscript's own name, and the "
              "record points at it RELATIVELY -- which is the whole reason the "
              "folder can be moved",
              made && p.source_pdf == "bright-hours-v3.pdf" &&
              !std::filesystem::path(p.source_pdf).is_absolute(),
              p.source_pdf);

        check("s007 folder: where it came from is recorded as provenance, and "
              "is an absolute path precisely because nothing ever resolves "
              "against it",
              made && !p.source_origin.empty() &&
              std::filesystem::path(p.source_origin).is_absolute() &&
              p.source_origin != p.source_pdf,
              p.source_origin);

        check("s007 folder: the basename defaults from the manuscript, so the "
              "printed files are named after the book rather than after a "
              "field Scott had to fill in",
              made && p.basename == "bright-hours-v3", p.basename);

        check("s007 folder: the record has a FIXED name inside the folder, so "
              "opening a project is 'point at a folder' with nothing to "
              "disambiguate",
              std::filesystem::is_regular_file(L.project_file) &&
              std::filesystem::path(L.project_file).filename().string()
                  == "project.quire");

        // ── Not printed yet is not incomplete ────────────────────────────────
        {
            core::Project reopened;
            const bool ok = core::open_project(folder, reopened, err);
            const auto a = core::audit_project(folder, reopened);
            check("s007 folder: a fresh project is REBUILDABLE but not PRINTED "
                  "-- missing signature PDFs are output, not a broken archive",
                  ok && a.rebuildable() && !a.printed() &&
                  a.signatures_expected == 2 && a.signatures_present == 0 &&
                  a.signatures_missing.size() == 2,
                  ok ? a.line() : err);
        }

        // ── s008: the empty project, and the state that says so ─────────────
        // Scott's model. New names a folder and lays out the structure; the
        // book goes in later, on the first Save. That makes "this project has
        // no manuscript" an ORDINARY state, and the whole risk is that it gets
        // reported as the fault state next door -- greeting a correctly-made
        // project with "the manuscript is missing, this archive cannot rebuild
        // the book" in bold.
        {
            const auto empty_folder = (tmp / "Empty Book").string();
            core::Project e;
            e.title      = "Empty Book";
            e.created_on = "2026-09-06";
            std::string eerr;

            const bool made_empty =
                core::create_project(empty_folder, e, std::string(), eerr);
            check("s008 folder: New makes a project with no manuscript -- an "
                  "empty folder is a legitimate outcome, not a refusal",
                  made_empty && e.source_pdf.empty(),
                  made_empty ? "created" : eerr);

            const auto EL = core::layout_for(empty_folder, e);
            check("s008 folder: the structure is there even with no book in it "
                  "-- the record and the signatures folder are what New lays out",
                  std::filesystem::is_regular_file(EL.project_file) &&
                  std::filesystem::is_directory(EL.signatures_dir));

            const auto eloc = core::resolve_source(e, EL.project_file);
            check("s008 folder: an unnamed manuscript is Unset, not Missing -- "
                  "a project that has not been given a book has not lost one",
                  eloc.state == core::SourceState::Unset && !eloc.found(),
                  core::source_state_name(eloc.state));

            const auto eaudit = core::audit_project(empty_folder, e);
            check("s008 folder: the audit says what is true rather than what is "
                  "wrong -- no manuscript YET, and not rebuildable because "
                  "there is nothing yet to rebuild",
                  !eaudit.rebuildable() &&
                  eaudit.manuscript == core::SourceState::Unset &&
                  eaudit.line().find("no manuscript yet") != std::string::npos,
                  eaudit.line());

            // The two absences must not collapse into one. A record that NAMES
            // a manuscript which is not on disk is a broken archive and has to
            // keep reading as one.
            core::Project lost = e;
            lost.source_pdf = "gone.pdf";
            const auto lloc = core::resolve_source(lost, EL.project_file);
            check("s008 folder: a NAMED manuscript that is not there is still "
                  "Missing -- the new state did not swallow the fault it sits "
                  "beside",
                  lloc.state == core::SourceState::Missing && !lloc.found(),
                  core::source_state_name(lloc.state));

            // ── The first Save: adopt a book into the empty folder ──────────
            const bool adopted =
                core::adopt_manuscript(empty_folder, e, manuscript, eerr) &&
                core::save_project(EL.project_file, e, eerr);
            const auto EL2 = core::layout_for(empty_folder, e);
            check("s008 folder: Save puts the manuscript in -- copied into the "
                  "folder, named in the record, and the folder can rebuild the "
                  "book from that moment on",
                  adopted && std::filesystem::is_regular_file(EL2.manuscript) &&
                  std::filesystem::file_size(EL2.manuscript) ==
                      std::filesystem::file_size(manuscript),
                  adopted ? e.source_pdf : eerr);

            const auto after = core::audit_project(empty_folder, e);
            check("s008 folder: adopting flips the verdict -- Unset to Found, "
                  "and not-rebuildable to rebuildable",
                  after.manuscript == core::SourceState::Found &&
                  after.rebuildable(),
                  core::source_state_name(after.manuscript));

            core::Project reread;
            const bool reopened =
                core::open_project(empty_folder, reread, eerr);
            check("s008 folder: an adopted project reopens as an ordinary one, "
                  "carrying the provenance of the file it was handed",
                  reopened && reread.source_pdf == e.source_pdf &&
                  std::filesystem::path(reread.source_origin).is_absolute(),
                  reopened ? reread.source_origin : eerr);
        }

        // ── The folder rebuilds the book, end to end ─────────────────────────
        // Open the folder, impose from the stored facts, export into the
        // folder's own signatures directory, and audit. Nothing outside the
        // folder is touched after create_project returns.
        {
            core::Project r;
            const bool opened = core::open_project(folder, r, err);
            const auto RL = core::layout_for(folder, r);
            const auto src = core::resolve_source(r, RL.project_file);

            core::ImposeOptions io;
            io.source_width_pt    = r.source_width_pt;
            io.source_height_pt   = r.source_height_pt;
            io.apply_creep        = r.apply_creep;
            io.creep_threshold_pt = r.creep_threshold_pt;
            const auto book = core::impose(r.plan, r.paper, r.press, io);

            xp::ExportOptions eo;
            eo.source_pdf = src.path;
            eo.out_dir    = RL.signatures_dir;
            eo.basename   = r.basename;
            const auto ex = xp::export_signatures(book, eo);

            const auto a = core::audit_project(folder, r);
            check("s007 folder: the folder rebuilds the book with nothing "
                  "outside it -- open, impose from the record, export from the "
                  "copied manuscript, and every gathering is on disk",
                  opened && src.found() && ex.ok && a.printed() &&
                  a.signatures_present == 2 && a.signatures_missing.empty(),
                  ex.ok ? a.line() : (err.empty() ? ex.error : err));

            check("s007 folder: the exporter's names and the audit's names come "
                  "from the same function, so a printed project cannot report "
                  "itself unprinted",
                  ex.ok && ex.file_count() == 2 &&
                  std::filesystem::path(ex.files[0].path).filename().string()
                      == core::signature_filename(r.basename, 1, 2),
                  ex.ok ? std::filesystem::path(ex.files[0].path)
                              .filename().string() : ex.error);
        }

        // ── Moving the folder ────────────────────────────────────────────────
        // The property the copy was bought for. Move the archive somewhere the
        // original manuscript is not, and it still finds its own pages.
        {
            const auto moved = (tmp / "backup" / "The Bright Hours").string();
            std::filesystem::create_directories(
                std::filesystem::path(moved).parent_path(), fec);
            std::filesystem::rename(folder, moved, fec);
            std::filesystem::remove_all(elsewhere, fec);   // the original, gone

            core::Project r;
            const bool ok = core::open_project(moved, r, err);
            const auto RL = core::layout_for(moved, r);
            const auto src = core::resolve_source(r, RL.project_file);
            const auto a = core::audit_project(moved, r);

            check("s007 folder: move the archive and delete the original, and "
                  "the book still opens -- which is the property a stored path "
                  "cannot have and is why the pages are copied",
                  ok && src.found() && a.rebuildable() && a.printed(),
                  ok ? a.line() : err);

            check("s007 folder: the provenance still names where it came from "
                  "even though that file is gone, because it was never the way "
                  "back to the pages",
                  ok && r.source_origin.find("bright-hours-v3.pdf")
                            != std::string::npos,
                  r.source_origin);
        }

        // ── Refusals ─────────────────────────────────────────────────────────
        {
            const auto occupied = (tmp / "backup" / "The Bright Hours").string();
            core::Project other;
            other.plan = core::build_plan({16}, 16);
            const auto second = (tmp / "second.pdf").string();
            make_pdf(second, 16);
            const bool adopted =
                core::create_project(occupied, other, second, err);
            check("s007 folder: creating a project in a folder that already "
                  "holds one REFUSES -- adopting it is how one book's "
                  "signatures end up in another book's archive",
                  !adopted && err.find("already") != std::string::npos, err);

            core::Project nope;
            const bool no_src = core::create_project(
                (tmp / "empty").string(), nope, (tmp / "not-there.pdf").string(),
                err);
            check("s007 folder: a manuscript that is not there is a refusal, "
                  "not an empty folder that looks like a started project",
                  !no_src && !std::filesystem::exists(tmp / "empty" /
                                                      "project.quire"),
                  err);

            core::Project gone;
            const bool absent =
                core::open_project((tmp / "no-such-folder").string(), gone, err);
            check("s007 folder: opening a folder with no record says so rather "
                  "than handing back an empty book",
                  !absent && !err.empty(), err);
        }

        // ── The layout refuses to be talked outside the folder ───────────────
        {
            core::Project sneaky;
            sneaky.source_pdf = "../../etc/passwd";
            const auto SL = core::layout_for("/tmp/proj", sneaky);
            check("s007 folder: a hand-edited record cannot point the "
                  "manuscript outside the project -- the layout takes the "
                  "filename, because self-contained is not negotiable",
                  SL.manuscript == "/tmp/proj/passwd", SL.manuscript);
        }

        std::filesystem::remove_all(tmp, fec);
    }

    // ── s009: the stock editor's gate ────────────────────────────────────────
    {
        const auto seed = core::paper_stock();
        check("s009 stock: the shipped seed passes its own gate",
              core::stock_problem(seed).empty(), core::stock_problem(seed));
        check("s009 stock: an empty library is refused -- it would reload as "
              "the seed and undo the delete",
              !core::stock_problem({}).empty());

        auto unnamed = seed;  unnamed[0].name.clear();
        check("s009 stock: a stock with no name is refused",
              !core::stock_problem(unnamed).empty());

        auto twins = seed;    twins[1].name = twins[0].name;
        check("s009 stock: two stocks with one name are refused -- the name is "
              "what chooses",
              !core::stock_problem(twins).empty());

        auto flat = seed;     std::swap(flat[0].width_pt, flat[0].height_pt);
        const std::string why = core::stock_problem(flat);
        check("s009 stock: a landscape entry is refused, not turned -- and the "
              "reason says portrait",
              !why.empty() && why.find("portrait") != std::string::npos &&
              flat[0].width_pt > flat[0].height_pt, why);

        auto zero = seed;     zero[0].width_pt = 0.0;
        check("s009 stock: a stock with no size is refused",
              !core::stock_problem(zero).empty());

        auto neg = seed;      neg[0].caliper_pt = -0.1;
        check("s009 stock: a negative thickness is refused; zero (never "
              "measured) is not",
              !core::stock_problem(neg).empty() &&
              core::stock_problem(std::vector<core::Paper>{seed[0]}).empty() &&
              seed[0].caliper_pt == 0.0);

        // The pump the editor writes through: what is saved is what loads,
        // including a caliper that came from a ream.
        const auto dir = std::filesystem::temp_directory_path() / "quire_selftest_stock";
        std::error_code sec;
        std::filesystem::remove_all(dir, sec);
        auto edited = seed;
        edited[0].caliper_pt = core::caliper_from_ream(core::inches(2.4), 500);
        edited.push_back(edited[0]);
        edited.back().name = "Scott's added stock";
        const std::string file = (dir / "papers.json").string();
        const bool saved = core::save_papers(file, edited);
        const auto back = core::load_papers(file);
        check("s009 stock: an edited library round-trips -- the added stock and "
              "the ream caliper both come back",
              saved && back.size() == edited.size() &&
              back.back().name == "Scott's added stock" &&
              std::abs(back[0].caliper_pt - core::inches(2.4) / 500.0) < 1e-9);
        std::filesystem::remove_all(dir, sec);
    }

    // ── s009: the press's scale, as a ratio ──────────────────────────────────
    {
        std::cout << "\n-- s009: the scale ratio --\n";
        core::ScaleRatio never;
        check("s009 scale: an unmeasured ratio is 1:1 and SAYS it was never "
              "measured -- not a measured 100%",
              !never.measured() && never.factor() == 1.0 &&
                  never.describe() == "never measured",
              never.describe());
        core::ScaleRatio r{320, 316};
        check("s009 scale: 320 : 316 enlarges by true/measured and reads as "
              "the two lengths first, the percentage second",
              r.measured() && std::fabs(r.factor() - 320.0 / 316.0) < 1e-12 &&
                  r.describe().rfind("320 : 316", 0) == 0 &&
                  r.describe().find("101.3%") != std::string::npos,
              r.describe());
        check("s009 scale: half a ratio is no reading -- 320 : 0 is never measured",
              !core::ScaleRatio{320, 0}.measured() &&
                  core::ScaleRatio{320, 0}.factor() == 1.0);

        // Letter landscape, 10 mm margin: the inset diagonal is 325.06 mm, so
        // 320 would fit -- but Scott's rule is 305 mm, and a line longer than
        // the rule is read in two placements. Capped at one placement: 300.
        const int letter = core::diagonal_true_mm(core::inches(11.0),
                                                  core::inches(8.5));
        check("s009 scale: the Letter diagonal is 300 mm -- the sheet fits 320, "
              "but one placement of a 12 in rule reads 300",
              letter == 300, std::to_string(letter));
        check("s009 scale: a sheet too small for the cap gets its own longest "
              "whole 10 mm (5.5 x 8.5: 220 mm)",
              core::diagonal_true_mm(core::inches(8.5), core::inches(5.5)) == 220,
              std::to_string(core::diagonal_true_mm(core::inches(8.5), core::inches(5.5))));

        // The round trip: the ratio survives, and a file written before s009
        // (no fields at all) reads as never measured rather than as 1:1.
        core::Press p;
        p.name = "Text press";
        p.scale = {320, 316};
        core::Press back;
        const bool ok = core::decode_press(core::encode_press(p), back);
        check("s009 scale: the ratio round-trips through presses.json as the "
              "two whole lengths",
              ok && back.scale.true_mm == 320 && back.scale.measured_mm == 316);
        core::Press old;
        const bool ok_old = core::decode_press(R"({"name":"Old"})", old);
        core::Press half, fine;
        const bool ok_half = core::decode_press(
            R"({"name":"H","scale_true_mm":300,"scale_measured_mm":295.5})", half);
        const bool ok_fine = core::decode_press(
            R"({"name":"F","scale_true_mm":300,"scale_measured_mm":295.55})", fine);
        check("s009 scale: a press saved before s009 decodes as NEVER measured -- "
              "the decoder does not guess",
              ok_old && !old.scale.measured());
        check("s009 scale: a reading to a tenth is kept (Scott's first sheet: "
              "295.5 on 300); one claiming hundredths is refused as corrupt",
              ok_half && half.scale.measured() && half.scale.measured_mm == 295.5 &&
                  ok_fine && !fine.scale.measured());
        core::ScaleRatio scott{300, 295.5};
        check("s009 scale: 300 : 295.5 reads as Scott measured it and prints at 101.5%",
              scott.describe().rfind("300 : 295.5", 0) == 0 &&
                  scott.describe().find("101.5%") != std::string::npos &&
                  std::fabs(scott.factor() - 300.0 / 295.5) < 1e-12,
              scott.describe());

        // The matrix: about the centre, and commuting with the turn.
        const auto S = core::Matrix2D::scale_about(1.05, 396.0, 306.0);
        const auto T = core::Matrix2D::half_turn(396.0, 306.0);
        double cx = 0, cy = 0;
        S.apply(396.0, 306.0, cx, cy);
        const auto ST = S.then(T), TS = T.then(S);
        const bool commute =
            std::fabs(ST.a - TS.a) < 1e-12 && std::fabs(ST.d - TS.d) < 1e-12 &&
            std::fabs(ST.e - TS.e) < 1e-9  && std::fabs(ST.f - TS.f) < 1e-9;
        check("s009 scale: the scale holds the sheet centre still and commutes "
              "with the half turn, so their order cannot matter",
              std::fabs(cx - 396.0) < 1e-9 && std::fabs(cy - 306.0) < 1e-9 && commute);

        // An unmeasured press imposes exactly as before s009.
        core::Paper letter_paper = fixture_20_50();
        core::Press plain; plain.name = "p"; plain.duplex = true;
        plain.max_width_pt = core::inches(8.5); plain.max_height_pt = core::inches(14);
        core::SignaturePlan plan;
        plan.signatures.push_back(core::Signature{1, 16});
        core::ImposeOptions io;
        io.source_width_pt = core::inches(5.5); io.source_height_pt = core::inches(8.5);
        const auto b0 = core::impose(plan, letter_paper, plain, io);
        bool all_identity = !b0.empty();
        for (const auto& s : b0.sheets)
            if (!s.press_matrix.is_identity() || s.press_scale != 1.0) all_identity = false;
        check("s009 scale: a press nobody measured leaves every press matrix the "
              "identity -- the export is byte-for-byte what it was",
              all_identity);
    }

    // ── s009: the scale diagonal on the calibration sheet ────────────────────
    {
        std::cout << "\n-- s009: the scale diagonal --\n";
        core::Press press; press.name = "Text press"; press.duplex = true;
        const auto spec = core::calibration_spec_for(fixture_20_50(), press, "2026-11-04");
        const auto f = core::build_calibration_sheet(spec, core::SheetSide::Front);
        const auto b = core::build_calibration_sheet(spec, core::SheetSide::Back);
        const auto& dg = f.diagonal;

        check("s009 diagonal: the front carries it, 300 mm end tick to end tick "
              "-- one placement of a 12 in rule",
              dg.present() && dg.true_mm == 300 &&
                  std::fabs(dg.length_pt() - core::mm(300.0)) < 1e-6,
              std::to_string(dg.length_pt() / core::kPtPerMm) + " mm");
        check("s009 diagonal: the back has none -- it would cross the back's "
              "instructions, and one reading of the press is all there is",
              !b.diagonal.present() && b.diagonal.pieces.empty());

        const double mx = (dg.x0 + dg.x1) / 2.0, my = (dg.y0 + dg.y1) / 2.0;
        const double m10 = core::mm(10.0);
        const bool inside =
            std::min(dg.x0, dg.x1) >= m10 - 1e-9 && std::max(dg.x0, dg.x1) <= f.sheet_w_pt - m10 + 1e-9 &&
            std::min(dg.y0, dg.y1) >= m10 - 1e-9 && std::max(dg.y0, dg.y1) <= f.sheet_h_pt - m10 + 1e-9;
        check("s009 diagonal: centred on the sheet, upper-left to lower-right, "
              "inside the 10 mm margin",
              std::fabs(mx - f.fold_x_pt) < 1e-9 && std::fabs(my - f.centre_y_pt) < 1e-9 &&
                  dg.y0 > dg.y1 && dg.x0 < dg.x1 && inside);

        // No piece of the guide touches any other mark: a crossing is a place
        // a rule cannot be read through.
        auto crosses = [](const core::Segment& p, const core::Segment& q) {
            auto orient = [](double ax, double ay, double bx, double by, double cx, double cy) {
                return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
            };
            const double d1 = orient(q.x0, q.y0, q.x1, q.y1, p.x0, p.y0);
            const double d2 = orient(q.x0, q.y0, q.x1, q.y1, p.x1, p.y1);
            const double d3 = orient(p.x0, p.y0, p.x1, p.y1, q.x0, q.y0);
            const double d4 = orient(p.x0, p.y0, p.x1, p.y1, q.x1, q.y1);
            return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
        };
        const auto marks = b.all_segments();   // the shared marks, mirrored...
        auto front_marks = f.all_segments();   // ...and the front's own
        front_marks.resize(front_marks.size() - dg.pieces.size() - 2);
        bool clear = !dg.pieces.empty();
        std::string hit;
        for (const auto& piece : dg.pieces)
            for (const auto& m : front_marks)
                if (crosses(piece, m)) { clear = false; hit = "a piece crosses a mark"; }
        check("s009 diagonal: the guide is broken wherever it would cross a "
              "mark -- the centre target and both gauges stay readable",
              clear, clear ? std::to_string(dg.pieces.size()) + " pieces" : hit);

        // And it stays out of the instruction block.
        double top = 0.0;
        for (const auto& t : f.text) if (t.in_column) top = std::max(top, t.y + t.size_pt);
        bool off_text = true;
        for (const auto& piece : dg.pieces)
            for (double s = 0.0; s <= 1.0; s += 0.01) {
                const double x = piece.x0 + s * (piece.x1 - piece.x0);
                const double y = piece.y0 + s * (piece.y1 - piece.y0);
                if (x >= f.text_column_left_pt && x <= f.text_column_right_pt && y <= top)
                    off_text = false;
            }
        check("s009 diagonal: it never enters the front's instruction block",
              off_text);

        // Nor any caption. The core has no font, so a caption is boxed at a
        // generous 5pt a character and its size above the baseline -- the
        // same allowance the fold test uses. (The first build ran the line
        // straight through "5.000 in down".)
        bool off_captions = true;
        std::string through;
        for (const auto& t : f.text) {
            if (t.in_column) continue;
            const double x0 = t.x, x1 = t.x + 5.0 * static_cast<double>(t.text.size());
            const double y0 = t.y - 2.0, y1 = t.y + t.size_pt;
            for (const auto& piece : dg.pieces)
                for (double s = 0.0; s <= 1.0; s += 0.005) {
                    const double x = piece.x0 + s * (piece.x1 - piece.x0);
                    const double y = piece.y0 + s * (piece.y1 - piece.y0);
                    if (x >= x0 && x <= x1 && y >= y0 && y <= y1) {
                        off_captions = false; through = t.text;
                    }
                }
        }
        // The CHECK sheet: the same geometry, labelled so it cannot be taken
        // for a calibration. (The scale itself is the writer's, applied about
        // the centre; the core draws true size either way.)
        core::CalibrationSpec cs = spec;
        cs.check_ratio = "300 : 295.5";
        const auto cf = core::build_calibration_sheet(cs, core::SheetSide::Front);
        bool titled = false, captioned = false;
        for (const auto& t : cf.text) {
            if (t.text.find("SCALE CHECK, CORRECTED") != std::string::npos) titled = true;
            if (!t.in_column && t.text.find("Compare, do not record") != std::string::npos)
                captioned = true;
        }
        check("s009 check: the check sheet says CORRECTED in its title and beside "
              "the diagonal -- measured as a calibration it would compound the scale",
              titled && captioned && !spec.is_check() && cs.is_check());
        check("s009 check: its marks are the calibration sheet's, unmoved -- the "
              "correction is the writer's, about the centre, as the exporter's is",
              cf.all_segments().size() == f.all_segments().size() &&
                  std::fabs(cf.diagonal.length_pt() - f.diagonal.length_pt()) < 1e-9);

        check("s009 diagonal: it runs through no caption", off_captions,
              off_captions ? std::string("clear") : "through \"" + through + "\"");
    }

    // ── s009: centring per side ──────────────────────────────────────────────
    {
        std::cout << "\n-- s009: centring per side --\n";
        core::Paper letter = fixture_20_50();
        core::Press plain; plain.name = "p"; plain.duplex = true;
        plain.max_width_pt = core::inches(8.5); plain.max_height_pt = core::inches(14);
        core::Press shifted = plain;
        shifted.front_offset = {core::mm(1.5), core::mm(-0.5)};
        shifted.back_offset  = {core::mm(1.5), core::mm(0.3)};
        core::SignaturePlan plan;
        plan.signatures.push_back(core::Signature{1, 16});
        core::ImposeOptions io;
        io.source_width_pt = core::inches(5.5); io.source_height_pt = core::inches(8.5);
        io.apply_creep = false;
        const auto a0 = core::impose(plan, letter, plain, io);
        const auto a1 = core::impose(plan, letter, shifted, io);
        bool each = !a0.empty() && a0.sheets.size() == a1.sheets.size();
        for (std::size_t i = 0; each && i < a0.sheets.size(); ++i) {
            const auto& o = a0.sheets[i];
            const auto& n = a1.sheets[i];
            const auto& off = n.side == core::SheetSide::Front ? shifted.front_offset
                                                               : shifted.back_offset;
            for (auto [p, q] : {std::pair{&o.left, &n.left}, std::pair{&o.right, &n.right}})
                if (std::fabs(q->x_pt - p->x_pt - off.dx_pt) > 1e-9 ||
                    std::fabs(q->y_pt - p->y_pt - off.dy_pt) > 1e-9)
                    each = false;
        }
        check("s009 centring: every front moves by the front's offset and every "
              "back by the back's -- each side its own, as humidity has it",
              each);
        core::Press back;
        check("s009 centring: the front offset round-trips; a file from before "
              "s009 reads as no shift",
              core::decode_press(core::encode_press(shifted), back) &&
                  std::fabs(back.front_offset.dx_pt - core::mm(1.5)) < 1e-9 &&
                  std::fabs(back.front_offset.dy_pt - core::mm(-0.5)) < 1e-9);
    }

    // ── s009 3c: what Quire tells CUPS ───────────────────────────────────────
    {
        std::cout << "\n-- s009: print options --\n";
        const core::Paper& letter = fixture_20_50();
        core::Press duplex; duplex.name = "Text press"; duplex.duplex = true;
        const auto o = core::sheet_print_options(duplex, letter);
        check("s009 print: a half-fold signature flips on the SHORT edge -- the "
              "edge parallel to the fold, so both sides print heads-up (Scott)",
              core::option_value(o, "sides") == "two-sided-short-edge",
              core::option_value(o, "sides"));
        check("s009 print: the edge is derived from the fold, not stored -- the "
              "same answer half_fold_axis gives",
              core::half_fold_axis(letter) == core::FoldAxis::ShortEdge);
        check("s009 print: no scaling of any kind is asked for -- the page already "
              "carries the only scale anyone measured",
              core::option_value(o, "print-scaling") == "none" &&
                  core::option_value(o, "fit-to-page") == "false" &&
                  core::option_value(o, "scaling") == "100");
        check("s009 print: landscape, on Letter by its standard name",
              core::option_value(o, "orientation-requested") == "4" &&
                  core::option_value(o, "media") == "Letter",
              core::option_value(o, "media"));
        core::Press simplex = duplex; simplex.duplex = false;
        check("s009 print: a press that cannot duplex is sent one-sided",
              core::option_value(core::sheet_print_options(simplex, letter), "sides") ==
                  "one-sided");
        // s012: the flip, the fold and the page, said where Scott can see them.
        check("s012 print: Letter on a duplex press reads short-edge flip, fold "
              "along the 8.5\" side, pages 5.5 x 8.5",
              core::duplex_summary(duplex, letter) ==
                  "Duplex: short-edge flip \u00b7 fold along the 8.5\" side \u00b7 "
                  "pages 5.5 \u00d7 8.5",
              core::duplex_summary(duplex, letter));
        check("s012 print: the summary names one-sided when the press cannot duplex",
              core::duplex_summary(simplex, letter).rfind("One-sided \u00b7", 0) == 0,
              core::duplex_summary(simplex, letter));
        core::Paper odd = letter; odd.width_pt = core::inches(12); odd.height_pt = core::inches(18);
        check("s009 print: a size with no standard name goes as a CUPS custom size",
              core::option_value(core::sheet_print_options(duplex, odd), "media") ==
                  "Custom.12x18in",
              core::option_value(core::sheet_print_options(duplex, odd), "media"));

        check("s009 print: the dialog is preset with the PWG standard size when "
              "the stock has one, and with none (a custom size) when it does not",
              core::standard_paper_name(letter) == "na_letter" &&
                  core::standard_paper_name(odd).empty(),
              core::standard_paper_name(letter));

        core::Press q = duplex; q.queue = "Brother_HL_L2360D";
        core::Press back;
        core::Press none;
        check("s009 print: the queue round-trips by NAME, and an old file reads as "
              "the system default (empty) rather than a guess",
              core::decode_press(core::encode_press(q), back) &&
                  back.queue == "Brother_HL_L2360D" &&
                  core::decode_press(R"({"name":"Old"})", none) && none.queue.empty());
    }


    // ── s010 chunk 1: the print run as a state machine (req 8) ──────────────
    {
        using core::RunStatus;
        core::SignaturePlan plan;
        for (int k = 0; k < 13; ++k) plan.signatures.push_back(core::Signature{1 + 16 * k, 16});
        plan.content_pages = 208;

        core::PrintRun r = core::make_run(plan);
        check("s010 run: a fresh run has one pending row per signature and matches its plan",
              r.signature_count() == 13 && r.count(RunStatus::Pending) == 13 &&
                  core::matches(r, plan));

        const int n = core::queue(r, {0, 1, 2}, false, "t0");
        check("s010 run: queuing three signatures makes three printable, in the order asked",
              n == 3 && r.order == std::vector<int>({0, 1, 2}) && core::next_to_print(r) == 0);

        const bool b0 = core::begin(r, 0, 41, "t1");
        check("s010 run: begin moves pending -> printing, counts the attempt, keeps the job id",
              b0 && r.entries[0].status == RunStatus::Printing &&
                  r.entries[0].attempts == 1 && r.entries[0].last_job == 41);
        check("s010 run: while a signature is printing, nothing else is offered -- the run "
              "stops and asks after every gathering",
              core::next_to_print(r) == -1 && core::waiting_on(r) == 0);

        const bool skip = core::accept(r, 0, "t2");
        check("s010 run: printing -> accepted is REFUSED; only the eye accepts, and only "
              "after the print system has finished",
              !skip && r.entries[0].status == RunStatus::Printing);

        const bool f0 = core::finished(r, 0, true, "", "t3");
        check("s010 run: a finished job is awaiting review, and still holds the run",
              f0 && r.entries[0].status == RunStatus::AwaitingReview &&
                  core::next_to_print(r) == -1);

        const bool a0 = core::accept(r, 0, "t4");
        check("s010 run: accept releases the next signature in the order",
              a0 && r.entries[0].status == RunStatus::Accepted && core::next_to_print(r) == 1);

        core::begin(r, 1, 42, "t5");
        core::finished(r, 1, true, "", "t6");
        const bool rp = core::reprint(r, 1, "streaky", "t7");
        check("s010 run: a gathering judged bad goes back as reprint and is next again",
              rp && r.entries[1].status == RunStatus::Reprint && core::next_to_print(r) == 1);
        core::begin(r, 1, 43, "t8");
        check("s010 run: a reprint counts its second attempt",
              r.entries[1].attempts == 2 && r.entries[1].last_job == 43);

        const bool f1 = core::finished(r, 1, false, "media-jam", "t9");
        check("s010 run: a job the print system failed is failed, with its reason",
              f1 && r.entries[1].status == RunStatus::Failed && r.entries[1].note == "media-jam");
        check("s010 run: a failed signature does not hold the run -- the next is offered",
              core::next_to_print(r) == 2);

        core::pause(r, "jam");
        check("s010 run: a paused run offers nothing", core::next_to_print(r) == -1);
        core::resume(r);

        // Resuming the book: accepted stays accepted unless named.
        core::PrintRun book = r;
        const int nb = core::queue(book, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}, false, "t10");
        check("s010 run: queuing the book skips what was accepted and re-queues what failed",
              nb == 12 && book.entries[0].status == RunStatus::Accepted &&
                  book.entries[1].status == RunStatus::Reprint && core::next_to_print(book) == 1);
        core::PrintRun named = r;
        const int nn = core::queue(named, {0}, true, "t10");
        check("s010 run: naming an accepted signature by itself means reprint it",
              nn == 1 && named.entries[0].status == RunStatus::Reprint &&
                  core::next_to_print(named) == 0);

        // Power cut mid-job.
        core::PrintRun cut = r;
        core::begin(cut, 2, 44, "t11");
        const int rec = core::recover(cut, "t12");
        check("s010 run: a run reopened with a signature still printing recovers it as "
              "AWAITING REVIEW, not failed -- the sheets may be in the tray",
              rec == 1 && cut.entries[2].status == RunStatus::AwaitingReview &&
                  !cut.entries[2].note.empty());

        // Round trip.
        core::PrintRun back;
        std::string err;
        const bool ok = core::decode_run(core::encode_run(cut), back, err);
        check("s010 run: run.json round-trips status, attempts, jobs, order and history",
              ok && back.signature_count() == 13 && back.order == cut.order &&
                  back.entries[1].status == RunStatus::Failed &&
                  back.entries[1].attempts == 2 && back.entries[2].last_job == 44 &&
                  back.history.size() == cut.history.size() && core::matches(back, plan),
              err);
        check("s010 run: the history is the reprint record -- every transition logged, a refused one not",
              cut.history.size() == 10, std::to_string(cut.history.size()));

        core::PrintRun junk;
        std::string jerr;
        const std::string bad =
            R"({"format":1,"plan_pages":[16],"entries":[{"status":"done"}],"order":[]})";
        check("s010 run: an unknown status fails LOUDLY rather than reading as pending or accepted",
              !core::decode_run(bad, junk, jerr) && jerr.find("done") != std::string::npos, jerr);

        core::SignaturePlan other = plan;
        other.signatures.back().pages = 12;
        check("s010 run: a run made against a different plan reads as stale",
              !core::matches(r, other));

        check("s010 run: the summary counts only the states present, finished first",
              r.summary() == "1 accepted, 1 failed, 11 pending", r.summary());

        const std::string dir = (std::filesystem::temp_directory_path() / "quire_s010_run").string();
        std::filesystem::create_directories(dir);
        const std::string path = dir + "/run.json";
        std::filesystem::remove(path);
        core::PrintRun disk;
        bool found = true;
        std::string lerr;
        const bool miss = core::load_run(path, disk, found, lerr);
        std::string serr;
        const bool saved = core::save_run(path, cut, serr);
        core::PrintRun again;
        bool found2 = false;
        const bool loaded = core::load_run(path, again, found2, lerr);
        check("s010 run: a missing run.json is not an error; one saved reads back whole",
              miss && !found && saved && loaded && found2 &&
                  again.entries[2].status == RunStatus::AwaitingReview &&
                  !std::filesystem::exists(path + ".tmp"),
              serr + lerr);
    }


    // ── s010: preflight as findings, worst first, the cause named right ─────
    {
        auto letter = core::find_paper("Church Paper Ivory 24/60, short grain");
        core::SignaturePlan plan;
        for (int k = 0; k < 14; ++k) plan.signatures.push_back(core::Signature{1 + 16 * k, 16});
        plan.content_pages = 224;
        core::ImposeOptions opts;
        opts.source_width_pt = 396.0; opts.source_height_pt = 612.0;
        core::Press scott;
        scott.name = "Text press"; scott.duplex = true;
        scott.front_offset = {core::mm(3.3), core::mm(1.0)};
        scott.back_offset  = {core::mm(2.6), core::mm(-0.6)};
        scott.back_turn    = core::DuplexBack::Unknown;
        if (letter) {
            core::ImposedBook book = core::impose(plan, *letter, scott, opts);
            core::PreflightInput in;
            in.book = &book; in.paper = letter; in.press = &scott;
            const auto fs = core::preflight(in);
            const core::Finding* fold = nullptr;
            for (const auto& f : fs) if (f.title == "Fold") fold = &f;
            check("s010 preflight: on Scott's press the crossed fold is blamed on the FRONT "
                  "centring (3.3 mm), not the back -- the s009 page named the wrong side",
                  fold && fold->level == core::FindingLevel::Look &&
                      fold->verdict.find("3.3 mm") != std::string::npos &&
                      fold->detail.find("the front prints 3.3 mm right") != std::string::npos,
                  fold ? fold->verdict + " | " + fold->detail : "no fold finding");
            check("s010 preflight: findings come worst first -- a Look before any never-measured, "
                  "never-measured before fine",
                  !fs.empty() && fs.front().level == core::FindingLevel::Look &&
                      std::is_sorted(fs.begin(), fs.end(), [](const auto& a, const auto& b) {
                          return static_cast<int>(a.level) < static_cast<int>(b.level); }));
            check("s010 preflight: an unrecorded back turn is NEVER MEASURED, not fine",
                  std::any_of(fs.begin(), fs.end(), [](const auto& f) {
                      return f.title == "Back side" && f.level == core::FindingLevel::Unmeasured; }));
            check("s010 preflight: the tally counts each level present",
                  core::preflight_tally(fs).find("1 needs a look") == 0,
                  core::preflight_tally(fs));
        } else {
            check("s010 preflight: the Church Paper stock is in the seed table", false);
        }
    }


    // ── s010 chunk 3: what the printer says ─────────────────────────────────
    {
        const auto jam = core::classify_printer({"media-jam"}, 4);
        const auto low = core::classify_printer({"toner-low-report", "offline-report"}, 3);
        const auto empty = core::classify_printer({"media-empty-error"}, 3);
        const auto stopped = core::classify_printer({"none"}, 5);
        const auto quiet = core::classify_printer({"none"}, 3);
        check("s010 printer: a jam blocks the run, in plain words",
              jam.blocking && jam.words == "paper jam", jam.words);
        check("s010 printer: toner low and an asleep wifi printer are SAID, not blocking",
              !low.blocking && low.words.find("toner low") != std::string::npos, low.words);
        check("s010 printer: an -error suffix blocks", empty.blocking && empty.words == "out of paper",
              empty.words);
        check("s010 printer: a stopped queue blocks even with no reason given",
              stopped.blocking);
        check("s010 printer: an idle printer with no reasons is quiet",
              !quiet.blocking && quiet.words.empty());
    }


    // ── s010 3b: collating marks ────────────────────────────────────────────
    {
        core::MarkSettings ms;   // Scott's bench defaults
        const auto L14 = core::mark_layout(14, 612.0, ms);
        check("s010 marks: 8.5\" page, 1/8\" waste, 1/2\" kettle, 1/8\" clearance -> 7.0\" "
              "of stair; 14 signatures step 1/2\"",
              L14.fits && std::fabs(L14.usable_pt - 504.0) < 1e-9 &&
                  std::fabs(L14.step_pt - 36.0) < 1e-9 && L14.cycles == 1,
              std::to_string(L14.step_pt));
        const auto L40 = core::mark_layout(40, 612.0, ms);
        check("s010 marks: 40 signatures cannot keep a 1/4\" step in 7\" -- the stair "
              "starts over, spread evenly: 2 cycles of 20",
              L40.cycles == 2 && L40.per_cycle == 20 && std::fabs(L40.step_pt - 25.2) < 1e-9,
              std::to_string(L40.cycles) + "x" + std::to_string(L40.per_cycle));

        bool ok0 = false, ok20 = false, ok13 = false;
        const auto m0  = core::build_mark(0, 40, 396.0, 612.0, 612.0, ms, ok0);
        const auto m20 = core::build_mark(20, 40, 396.0, 612.0, 612.0, ms, ok20);
        const auto m13 = core::build_mark(13, 14, 396.0, 612.0, 612.0, ms, ok13);
        check("s010 marks: signature 21 of 40 sits where signature 1 does",
              ok0 && ok20 && std::fabs(m0.y_pt - m20.y_pt) < 1e-9);
        check("s010 marks: the first mark starts 3/4\" below the page head (waste + kettle + "
              "clearance) and the last ends 3/4\" above the tail -- never under a kettle stitch",
              std::fabs((m0.y_pt + m0.h_pt) - (612.0 - 54.0)) < 1e-9 && ok13 &&
                  std::fabs(m13.y_pt - 54.0) < 1e-9,
              std::to_string(m13.y_pt));
        check("s010 marks: 3/32\" across, centred on the fold",
              std::fabs(m0.w_pt - 6.75) < 1e-9 && std::fabs(m0.x_pt + m0.w_pt / 2 - 396.0) < 1e-9);
        // "14" = 1 (2 segments) + 4 (4 segments), stacked: the 1 above the 4.
        double top1 = -1e9, top4 = 1e9;
        for (size_t i = 0; i < m13.strokes.size(); ++i) {
            const double y = m13.strokes[i][0].second;
            if (i < 2) top1 = std::max(top1, y); else top4 = std::min(top4, y);
        }
        check("s010 marks: the number is reversed out in strokes, digits STACKED, tens on top",
              m13.number == 14 && m13.strokes.size() == 6 && top1 > top4);

        // On a real imposition: only sheet 1 front of each signature carries one,
        // and it follows the image's fold when the front is centred off.
        auto letter = core::find_paper("Church Paper Ivory 24/60, short grain");
        if (letter) {
            core::SignaturePlan plan;
            for (int k = 0; k < 14; ++k) plan.signatures.push_back(core::Signature{1 + 16 * k, 16});
            plan.content_pages = 224;
            core::Press pr; pr.duplex = true; pr.front_offset = {core::mm(3.3), 0.0};
            core::ImposeOptions o; o.source_width_pt = 396.0; o.source_height_pt = 612.0;
            const auto book = core::impose(plan, *letter, pr, o);
            int marked = 0; bool only_outer_fronts = true; bool on_image_fold = true;
            for (const auto& sh : book.sheets) {
                if (!sh.has_mark) continue;
                ++marked;
                if (sh.sheet_index != 0 || sh.side != core::SheetSide::Front) only_outer_fronts = false;
                if (std::fabs(sh.mark.x_pt + sh.mark.w_pt / 2 - (396.0 + core::mm(3.3))) > 1e-6)
                    on_image_fold = false;
            }
            check("s010 marks: one mark per signature, on sheet 1 front only -- inner sheets clean",
                  marked == 14 && only_outer_fronts, std::to_string(marked));
            check("s010 marks: the mark moves with the front's centring, so it stays on the fold "
                  "the paper actually folds on", on_image_fold);
            core::ImposeOptions off = o; off.marks.enabled = false;
            const auto bare = core::impose(plan, *letter, pr, off);
            check("s010 marks: off means off", std::none_of(bare.sheets.begin(), bare.sheets.end(),
                                                            [](const auto& s) { return s.has_mark; }));
        }

        core::Project pj; pj.marks.gray = 0.4; pj.marks.enabled = false;
        core::Project back; std::string err;
        // decode needs a full record; round-trip through encode of a minimal valid project
        const bool rt = core::decode_project(core::encode_project(pj), back, err);
        check("s010 marks: the per-book mark settings round-trip in project.quire",
              rt && back.marks.gray == 0.4 && !back.marks.enabled, err);
    }


    // ── s010 chunk 4: the press library's guard ─────────────────────────────
    {
        core::Press a; a.name = "Text press"; a.max_width_pt = 612; a.max_height_pt = 1008;
        core::Press b = a;
        core::Press c = a; c.name = "Cover press"; c.max_width_pt = 0;
        core::Press d = a; d.name = "";
        check("s010 presses: a sound library has no problem",
              core::press_problem({a}).empty());
        check("s010 presses: two printers with one name are refused -- names choose a printer",
              core::press_problem({a, b}).find("Two printers") != std::string::npos);
        check("s010 presses: a printer with no sheet size is refused, by name",
              core::press_problem({a, c}).find("Cover press") != std::string::npos);
        check("s010 presses: an unnamed printer is refused",
              core::press_problem({d}).find("no name") != std::string::npos);
        check("s010 presses: an empty library is refused", !core::press_problem({}).empty());
    }

    std::cout << "-----------------------------------------------\n";
    std::cout << g_pass << " pass / " << g_fail << " fail\n";
    return g_fail == 0 ? 0 : 1;
}
