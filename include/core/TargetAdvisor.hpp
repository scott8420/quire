#pragma once
#include <string>
#include <vector>

#include "core/Binding.hpp"
#include "core/PlanSolver.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/TargetAdvisor -- the solver, run backwards.
//
// WHY THIS EXISTS. `solve_plans()` assumes the page count is FIXED and the
// gathering is the variable: here are 203 pages, how shall we gather them.
// Scott's actual process is the exact reverse. He copyfits by hand in
// LibreOffice -- seven body styles identical but for `fo:letter-spacing` in
// 0.1pt steps, ~90% of paragraphs carrying a deliberate adjustment, orphan and
// widow control switched OFF because he is driving the line breaks himself --
// and he tracks the text until the extent LANDS on a signature boundary. His
// own book is 208pp, which is 13x16 exactly: zero padding, thirteen uniform
// gatherings, no short signature. That is not luck, it is the output of the
// process, and the predominance of POSITIVE tracking says the book was being
// lengthened to reach it.
//
// So for Scott the page count is the variable and the gathering is the target,
// and the solver's top-ranked criterion -- least padding -- is scoring a
// problem he has already solved upstream. This module asks his question
// instead: GIVEN WHERE THE TEXT CURRENTLY FALLS, WHICH EXTENTS LAND CLEAN, AND
// HOW FAR IS EACH FROM HERE?
//
//     you're at 203; 208 is 13x16 and needs 5 more pages;
//                    200 is 12x16 + 8 and needs 3 fewer.
//
// ONE POLICY, TWO CONSUMERS. The advisor does not re-rank plans. For each
// candidate extent it calls `solve_plans()` and takes the top answer, so
// "the best plan at 204pp" means exactly what it means everywhere else in
// Quire. A second copy of the ranking here would drift from `better_plan()`
// the first time a tier changed -- the same lesson as the shortcut registry
// (one fact, declared once, read by everyone).
//
// WHAT COUNTS AS "CLEAN". Only extents that need ZERO padding are offered.
// That is the entire premise: Scott is moving text precisely so that Quire
// never has to invent a page, so an extent that still needs one is not a target
// he would aim at. It is a filter, not a ranking tier -- which is why nothing
// in here re-implements the padding comparison.
//
// This filter alone would be nearly vacuous (under sewn, every multiple of 4
// from 8 up is some combination of 16/12/8), so the value is not "which extents
// are reachable" -- it is WHICH ARE WORTH REACHING. Hence `uniform`: an extent
// whose best plan uses a single signature size is the gold case, thirteen
// identical gatherings and nothing thin in the middle of the book. The advisor
// flags it and does not rank on it, because a UI that buries a +1 mixed plan
// under a +13 uniform one is deciding for Scott how much retracking his
// afternoon is worth. That is his call, and it is exactly the kind of call
// ARCHITECTURE says the solver has no business making.
//
// ORDERING is by DISTANCE, nearest first. Distance is the one axis Scott cannot
// argue with -- it is measured in paragraphs he has to re-track -- and it is
// the axis the plan summary cannot show him. Ties (a +4 and a -4 both in range)
// break to the better plan, then to the longer extent, so a shortlist never
// reshuffles between runs.
//
// GTK-free and PDF-free like the rest of core: the page count arrives as an
// int, wherever the UI got it from.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

struct PageTarget {
    int  pages = 0;              // the extent to aim the copyfitting at
    int  delta = 0;              // pages - current; + means lengthen, - shorten
    bool uniform = false;        // best plan uses a single signature size
    PlanCandidate plan;          // that plan; `plan.padding` is always 0

    bool is_current() const { return delta == 0; }

    // "208 -- 13x16, 5 pages longer". The trailing clause is empty for the
    // current extent, which reads as "208 -- 13x16" and is the answer Scott
    // most wants to see: you are already there.
    std::string describe() const;
};

struct AdviseOptions {
    // How far either side of the current extent to look, in pages. One
    // signature is the honest default: past sixteen pages of retracking the
    // answer stops being copyfitting and starts being rewriting.
    int search_radius = 16;

    // A shortlist, for the same reason the solver caps its own. 0 means
    // uncapped -- used by `nearest_uniform_target`, which has to see the whole
    // range or it would report "none" for a target sitting below the cut.
    int max_results = 8;

    // Scott lengthens more often than he shortens -- adding space is additive
    // and cannot cost him a line, and his 208pp book got there on positive
    // tracking. Set false to hide shorter extents entirely; the default keeps
    // them, because "you are 3 pages over" is sometimes the cheaper fix.
    bool allow_shorter = true;
};

// Nearest-first. Includes the current extent itself, with delta 0, whenever it
// already lands clean -- that IS the answer when it is true, and a list that
// silently omitted it would read as "no good targets nearby".
// Empty when `current_pages <= 0`.
std::vector<PageTarget> advise_targets(int current_pages, BindingMethod,
                                       const AdviseOptions& = AdviseOptions{});

// The nearest extent whose best plan is a single repeated size -- Scott's 13x16
// case. Returns false when none sits inside the radius. Separate from the list
// because it is a different question ("where is the clean one?") and because a
// UI wants to point at it without re-deriving the predicate.
bool nearest_uniform_target(int current_pages, BindingMethod, PageTarget& out,
                            const AdviseOptions& = AdviseOptions{});

// ─────────────────────────────────────────────────────────────────────────────
// THE EXTENT VERDICT -- what this document IS, before asking where it could go.
//
// Scott's rule, at s003 close: check whether the extent makes a whole number of
// gatherings, and if it doesn't, say WHICH KIND of not-whole it is. There are
// three answers, not two, and collapsing them loses the one that matters:
//
//   Complete       n gatherings, all the same size, nothing invented.
//                  208 = 13x16. Scott's normal case, because he tracks the text
//                  until it lands here.
//
//   ShortSignature Sums exactly, but one gathering is short of the rest.
//                  200 = 12x16 + 8. NOT a defect and NOT something to fix: a
//                  short gathering is a legitimate book, and Scott places it
//                  inside the text block rather than at the back. Nothing is
//                  padded and nothing is wasted.
//
//   NeedsPadding   No combination sums exactly, so Quire must invent pages at
//                  the tail of the final gathering. 203pp: one page short.
//
// A boolean "does it fit" would fold the middle case into the bad one and tell
// Scott to go fix a book that is already correct. That is the same three-state
// discipline as `Grain::Unknown`, `Press::calibrated()` and
// `CreepReport::measurable`: the middle state is the one a two-state answer
// destroys, and it is destroyed silently.
//
// NAMING. Scott's word for the first case was "perfect", and this enum does not
// use it: `BindingMethod::Perfect` already means adhesive binding, and one word
// meaning two things in the same sentence ("a perfect plan under perfect
// binding") is how a vocabulary starts lying. `Complete` says the same thing
// and collides with nothing.
// ─────────────────────────────────────────────────────────────────────────────
enum class ExtentFit { Complete, ShortSignature, NeedsPadding };

const char* extent_fit_name(ExtentFit);

struct ExtentReport {
    int           pages = 0;
    ExtentFit     fit   = ExtentFit::NeedsPadding;
    PlanCandidate plan;                 // the solver's top pick at this extent
    int padding          = 0;           // pages Quire would invent; 0 unless NeedsPadding
    int short_signatures = 0;           // gatherings off the modal size; 0 when Complete

    bool exact() const { return fit != ExtentFit::NeedsPadding; }

    // One line for a status bar: "208 pages -- 13x16, complete".
    std::string headline() const;
    // The full sentence, including what Quire would do about it.
    std::string describe() const;
};

// The verdict for `pages`. False (and `out` untouched) when `pages <= 0`.
// Deliberately calls `solve_plans()` rather than `advise_targets()`: the
// advisor filters padded extents OUT, and the padded case is precisely the one
// this function exists to name.
bool assess_extent(int pages, BindingMethod, ExtentReport& out);

}  // namespace quire::core
