#include "core/TargetAdvisor.hpp"

#include <algorithm>
#include <cstdlib>

namespace quire::core {

std::string PageTarget::describe() const {
    std::string out = std::to_string(pages) + " -- " + plan.summary();
    if (delta > 0)
        out += ", " + std::to_string(delta) +
               (delta == 1 ? " page longer" : " pages longer");
    else if (delta < 0)
        out += ", " + std::to_string(-delta) +
               (delta == -1 ? " page shorter" : " pages shorter");
    return out;
}

namespace {

// Does `extent` gather with nothing left over, and if so what is the best way?
// The whole of the advisor's opinion about plans is this call -- solve_plans()
// ranks padding first, so if any zero-padding plan exists at all it is the
// front of the list, and the front of the list is the plan Quire would have
// recommended anyway.
bool clean_plan_at(int extent, BindingMethod method, PlanCandidate& out) {
    if (extent <= 0) return false;
    const std::vector<PlanCandidate> r = solve_plans(extent, method);
    if (r.empty() || r.front().padding != 0) return false;
    out = r.front();
    return true;
}

}  // namespace

std::vector<PageTarget> advise_targets(int current_pages, BindingMethod method,
                                       const AdviseOptions& opt) {
    std::vector<PageTarget> found;
    if (current_pages <= 0) return found;

    const int radius = std::max(0, opt.search_radius);
    const int lo = opt.allow_shorter ? current_pages - radius : current_pages;

    for (int extent = lo; extent <= current_pages + radius; ++extent) {
        // Every signature size is a multiple of four, so every reachable extent
        // is too. Testing the other three in four would be arithmetic theatre.
        if (extent <= 0 || extent % kPagesPerSheet != 0) continue;
        PlanCandidate plan;
        if (!clean_plan_at(extent, method, plan)) continue;
        PageTarget t;
        t.pages   = extent;
        t.delta   = extent - current_pages;
        t.uniform = plan.distinct_sizes() == 1;
        t.plan    = plan;
        found.push_back(std::move(t));
    }

    // Nearest first. Distance is the cost Scott pays in retracked paragraphs;
    // the plan quality is visible in every row, so it does not need to be the
    // sort key as well. Ties break to the better plan, then to the longer
    // extent -- deterministic, and lengthening is the direction his own book
    // went.
    std::stable_sort(found.begin(), found.end(),
                     [](const PageTarget& a, const PageTarget& b) {
                         const int da = std::abs(a.delta), db = std::abs(b.delta);
                         if (da != db) return da < db;
                         if (a.plan.sizes != b.plan.sizes)
                             return better_plan(a.plan, b.plan);
                         return a.delta > b.delta;
                     });

    if (opt.max_results > 0 && static_cast<int>(found.size()) > opt.max_results)
        found.resize(static_cast<std::size_t>(opt.max_results));
    return found;
}

bool nearest_uniform_target(int current_pages, BindingMethod method,
                            PageTarget& out, const AdviseOptions& opt) {
    // Deliberately re-runs the search with the cap lifted rather than filtering
    // whatever advise_targets() happened to return: the uniform extent is often
    // the furthest one in range (13x16 is 16 pages from 12x16+12), so a
    // shortlist truncated at eight would report "none" while one sits four rows
    // below the cut. Two questions, two searches.
    AdviseOptions wide = opt;
    wide.max_results = 0;                       // no cap
    for (const PageTarget& t : advise_targets(current_pages, method, wide))
        if (t.uniform) { out = t; return true; }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// The extent verdict
// ─────────────────────────────────────────────────────────────────────────────

const char* extent_fit_name(ExtentFit f) {
    switch (f) {
        case ExtentFit::Complete:       return "complete";
        case ExtentFit::ShortSignature: return "short gathering";
        case ExtentFit::NeedsPadding:   return "needs padding";
    }
    return "?";
}

bool assess_extent(int pages, BindingMethod method, ExtentReport& out) {
    if (pages <= 0) return false;
    const std::vector<PlanCandidate> r = solve_plans(pages, method);
    if (r.empty()) return false;

    const PlanCandidate& best = r.front();
    out.pages   = pages;
    out.plan    = best;
    out.padding = best.padding;
    out.short_signatures = best.odd_signatures();

    // The order matters. Padding is checked first because a padded plan can
    // also be non-uniform, and "we would invent pages" is the more urgent of
    // the two things to say about it.
    if (best.padding > 0)               out.fit = ExtentFit::NeedsPadding;
    // Uniformity is the SAME predicate PageTarget::uniform uses. One
    // definition of "all the gatherings match", not two that could drift.
    else if (best.distinct_sizes() == 1) out.fit = ExtentFit::Complete;
    else                                 out.fit = ExtentFit::ShortSignature;
    return true;
}

std::string ExtentReport::headline() const {
    return std::to_string(pages) + (pages == 1 ? " page -- " : " pages -- ") +
           plan.summary() + ", " + extent_fit_name(fit);
}

std::string ExtentReport::describe() const {
    const std::string n = std::to_string(plan.signature_count());
    switch (fit) {
        case ExtentFit::Complete:
            return headline() + ". " + n +
                   " gatherings, all the same size. Nothing short, nothing to pad.";
        case ExtentFit::ShortSignature:
            return headline() + ". " + n + " gatherings, " +
                   std::to_string(short_signatures) +
                   (short_signatures == 1 ? " of them short" : " of them short") +
                   " -- an exact fit, so there is nothing to pad. Where the "
                   "short gathering goes is yours to place.";
        case ExtentFit::NeedsPadding:
            return headline() + ". The final gathering is " +
                   std::to_string(padding) +
                   (padding == 1 ? " page" : " pages") +
                   " short of complete; Quire would add that many blanks at the "
                   "back of the book.";
    }
    return headline();
}

}  // namespace quire::core
