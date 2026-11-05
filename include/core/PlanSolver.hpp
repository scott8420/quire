#pragma once
#include <string>
#include <vector>

#include "core/Binding.hpp"
#include "core/Signature.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/PlanSolver -- enumerate the ways a page count can be gathered, rank them,
// and hand over a shortlist.
//
// THE SOLVER PROPOSES; SCOTT DECIDES (ARCHITECTURE). Minimum-padding alone picks
// wrong. Under perfect binding, 236pp gathers as `14x16 + 8 + 4` -- sixteen
// gatherings -- or as `14x16 + 12` -- fifteen. BOTH are exact; neither wastes a
// sheet. The entire difference is one more gathering to fold, sew and round,
// and that is a judgement about labour and spine thickness, not arithmetic. So
// the solver's whole job is to rank honestly and get out of the way.
//
// A candidate is a MULTISET, deliberately not an ordered plan. Order is where
// the short gathering goes, and that is the binder's call
// (`build_plan` in Signature.hpp). Scoring an ordering would be scoring a
// decision the solver isn't making.
//
// RANKING, each tier a tiebreak on the one above:
//   1. least padding         -- wasted paper, and a padding page Quire invented
//                               at the back is a visible defect;
//   2. fewest signatures     -- every gathering is a sewing operation;
//   3. fewest odd signatures -- one thin gathering in a book of 16s is normal;
//                               three scattered ones is a lumpy text block;
//   4. fewest distinct sizes -- uniformity, for the same reason;
//   5. sizes lexicographically greater -- pure determinism, so the shortlist
//                               never reshuffles between runs and the top pick
//                               stays the top pick.
//
// THE NO-REDUNDANT-SIGNATURE INVARIANT: every candidate satisfies
// `padding < the smallest size in the multiset`. Violate it and you could delete
// an entire gathering and still hold the text -- a plan containing a wholly
// blank signature. It is stated against the SMALLEST size, not the last one,
// because the solver doesn't choose the order: a plan safe with the short sig
// mid-book can be invalid with it at the back (220pp of content in a 232pp plan
// is 12 padding pages -- fine behind a 16, fatal behind an 8). The order-independent
// form is the only one the solver is entitled to assert.
//
// That invariant is also what bounds the search, together with the signature
// budget in SolveOptions. The two together are why enumeration stays cheap even
// for a thousand-page book: the parts cap forces every candidate to sit within
// a few gatherings of the all-largest baseline, so the space is a handful of
// substitutions rather than a partition function.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

struct PlanCandidate {
    std::vector<int> sizes;      // descending
    int              padding = 0;

    int total_pages()     const;
    int signature_count() const { return static_cast<int>(sizes.size()); }
    int sheet_count()     const;
    int distinct_sizes()  const;
    int modal_size()      const;  // most frequent; ties resolve to the larger
    int odd_signatures()  const;  // how many are not the modal size

    // "14x16 + 12". Collapses by SIZE, where SignaturePlan::summary collapses
    // by POSITION -- an unordered candidate has no book order to report yet.
    std::string summary() const;
};

struct SolveOptions {
    // A shortlist, not a catalogue: past about eight, the list stops being a
    // decision and starts being a search problem of its own.
    int max_results = 8;

    // Allow at most this many gatherings beyond the all-largest baseline
    // (`ceil(pages / largest allowed)`). Without it, "59 x 4pp" is a legal plan
    // and the ranking drowns in answers nobody would ever pick.
    int extra_signatures = 3;
};

// Ranked best-first. Empty when `content_pages <= 0`.
std::vector<PlanCandidate> solve_plans(int content_pages, BindingMethod,
                                       const SolveOptions& = SolveOptions{});

// Strict weak ordering implementing the ranking above. Exposed so a UI that
// re-sorts a stored shortlist uses THIS comparator rather than a second copy of
// the policy that drifts from it -- the SHORTCUT-REGISTRY lesson (one fact, two
// consumers, declared once) applied to scoring.
bool better_plan(const PlanCandidate& a, const PlanCandidate& b);

// ─────────────────────────────────────────────────────────────────────────────
// s011 -- the plan picker. THE SOLVER PROPOSES; THE BINDER DECIDES, and now the
// decision has somewhere to live.
//
// A choice is the two halves the header comment above keeps apart: WHICH
// multiset (the solver's question) and WHERE the short block goes (the
// binder's). It is not stored as a field of its own. The project already stores
// the plan explicitly -- start page and extent per gathering, "the plan is what
// was folded" (core/Project.hpp) -- so the choice is READ BACK out of that plan
// with `choice_of` rather than written beside it, and there is one fact, not
// two that can disagree.
//
// `resolve_plan` is the only road from a choice to a SignaturePlan, so the
// preview, the imposition, the print run and the saved record all get the same
// gatherings. When the choice no longer fits the manuscript (the PDF grew, the
// binding changed) it falls back to the solver's top pick AT THE SAME
// PLACEMENT and says so through `honoured` -- report, don't correct: the
// caller tells the binder his recorded plan no longer holds the text.
// ─────────────────────────────────────────────────────────────────────────────
struct PlanChoice {
    std::vector<int>  sizes;                 // empty = the solver's top pick
    ShortSigPlacement placement    = ShortSigPlacement::Halfway;
    int               custom_index = -1;     // only for Custom
};

// The choice an ordered plan embodies. Sizes descending; placement is the named
// one that rebuilds the same order (Halfway preferred on a tie, being the
// default), else Custom with the insertion index. A plan whose short gatherings
// are not one contiguous block has no choice that rebuilds it: `exact` is set
// false and the placement is where the first short one sits.
PlanChoice choice_of(const SignaturePlan&, bool* exact = nullptr);

// Does this multiset legally gather `content_pages` under the method? Every
// size allowed, the text held, and padding below the smallest gathering (the
// no-redundant-signature invariant, order-independent form).
bool fits_extent(const std::vector<int>& sizes, int content_pages, BindingMethod);

// The plan Quire imposes. `honoured` is false when the choice named sizes that
// no longer fit and the top pick stood in.
SignaturePlan resolve_plan(int content_pages, BindingMethod, const PlanChoice&,
                           bool* honoured = nullptr);

// Does the plan have a short block to place at all? (Some size differs from
// the largest, and there is at least one full-size gathering to place it among.)
bool has_short_block(const std::vector<int>& sizes);

}  // namespace quire::core
