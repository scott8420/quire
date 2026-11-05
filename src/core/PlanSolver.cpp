#include "core/PlanSolver.hpp"

#include <algorithm>
#include <map>

namespace quire::core {
namespace {

// Round up to the next whole sheet. A book is always an integral number of
// sheets, so this is the floor on any plan's page count.
int ceil_to_sheet(int pages) {
    const int r = pages % kPagesPerSheet;
    return r == 0 ? pages : pages + (kPagesPerSheet - r);
}

// Exact-sum multiset enumeration over `sizes` (DESCENDING), capped at
// `parts_left` signatures. Descending order is what makes the cheap bound
// below correct: `sizes[idx + 1]` is the largest denomination still available,
// so `rem > left * sizes[idx + 1]` proves the branch is unfillable and prunes
// it before recursing.
void enumerate(const std::vector<int>&         sizes,
               std::size_t                     idx,
               int                             remaining,
               int                             parts_left,
               std::vector<int>&               cur,
               std::vector<std::vector<int>>&  out) {
    if (remaining == 0) { out.push_back(cur); return; }
    if (idx >= sizes.size() || parts_left == 0) return;

    const int s     = sizes[idx];
    const int max_n = std::min(remaining / s, parts_left);

    for (int n = max_n; n >= 0; --n) {
        const int rem  = remaining - n * s;
        const int left = parts_left - n;
        if (rem > 0) {
            if (idx + 1 >= sizes.size()) continue;          // nothing smaller left
            if (rem > left * sizes[idx + 1]) continue;      // can't reach it
        }
        cur.insert(cur.end(), static_cast<std::size_t>(n), s);
        enumerate(sizes, idx + 1, rem, left, cur, out);
        cur.erase(cur.end() - n, cur.end());
    }
}

}  // namespace

int PlanCandidate::total_pages() const {
    int n = 0;
    for (int s : sizes) n += s;
    return n;
}

int PlanCandidate::sheet_count() const {
    return total_pages() / kPagesPerSheet;
}

int PlanCandidate::distinct_sizes() const {
    std::vector<int> u = sizes;
    std::sort(u.begin(), u.end());
    u.erase(std::unique(u.begin(), u.end()), u.end());
    return static_cast<int>(u.size());
}

int PlanCandidate::modal_size() const {
    if (sizes.empty()) return 0;
    std::map<int, int> freq;
    for (int s : sizes) ++freq[s];
    int best = 0, best_n = -1;
    // Ascending key order, so `>=` lets the LARGER size win a tie -- a book of
    // eight 16s and eight 8s reads as 16s with eight odd ones, not the reverse.
    for (const auto& [size, n] : freq)
        if (n >= best_n) { best_n = n; best = size; }
    return best;
}

int PlanCandidate::odd_signatures() const {
    const int m = modal_size();
    int n = 0;
    for (int s : sizes) if (s != m) ++n;
    return n;
}

std::string PlanCandidate::summary() const {
    std::string out;
    std::size_t i = 0;
    while (i < sizes.size()) {                 // sizes are descending, so equal
        std::size_t j = i;                     // values are already adjacent
        while (j < sizes.size() && sizes[j] == sizes[i]) ++j;
        const std::size_t run = j - i;
        if (!out.empty()) out += " + ";
        if (run > 1) out += std::to_string(run) + "x";
        out += std::to_string(sizes[i]);
        i = j;
    }
    return out;
}

bool better_plan(const PlanCandidate& a, const PlanCandidate& b) {
    if (a.padding != b.padding)                   return a.padding < b.padding;
    if (a.sizes.size() != b.sizes.size())       return a.sizes.size() < b.sizes.size();
    const int ao = a.odd_signatures(), bo = b.odd_signatures();
    if (ao != bo)                               return ao < bo;
    const int ad = a.distinct_sizes(), bd = b.distinct_sizes();
    if (ad != bd)                               return ad < bd;
    // Determinism tail: both are descending, so "lexicographically greater"
    // means "bigger gatherings first".
    return a.sizes > b.sizes;
}

std::vector<PlanCandidate> solve_plans(int content_pages, BindingMethod method,
                                       const SolveOptions& opt) {
    std::vector<PlanCandidate> out;
    if (content_pages <= 0) return out;

    const std::vector<int>& allowed = allowed_sig_pages(method);  // descending
    if (allowed.empty()) return out;
    const int largest  = allowed.front();
    const int smallest = allowed.back();

    // Padding can never reach the smallest allowed gathering -- past that you
    // could delete a signature -- so padding < smallest, and the search only has
    // to reach that far above the rounded-up page count.
    const int padded  = ceil_to_sheet(content_pages);
    const int ceiling = content_pages + smallest - 1;

    for (int total = padded; total <= ceiling; total += kPagesPerSheet) {
        // Signature budget: the all-largest baseline plus a little slack. This
        // is the bound that keeps enumeration cheap at any book length.
        const int baseline  = (total + largest - 1) / largest;
        const int max_parts = baseline + std::max(0, opt.extra_signatures);

        std::vector<std::vector<int>> found;
        std::vector<int>              cur;
        enumerate(allowed, 0, total, max_parts, cur, found);

        const int padding = total - content_pages;
        for (auto& sizes : found) {
            if (sizes.empty()) continue;
            // The no-redundant-signature invariant, in its order-independent
            // form. `sizes` is descending, so the smallest is at the back.
            if (padding >= sizes.back()) continue;
            PlanCandidate c;
            c.sizes  = std::move(sizes);
            c.padding = padding;
            out.push_back(std::move(c));
        }
    }

    std::sort(out.begin(), out.end(), better_plan);
    if (opt.max_results > 0 && out.size() > static_cast<std::size_t>(opt.max_results))
        out.resize(static_cast<std::size_t>(opt.max_results));
    return out;
}


// ── s011: the plan picker ────────────────────────────────────────────────────

bool has_short_block(const std::vector<int>& sizes) {
    if (sizes.size() < 2) return false;
    const auto [lo, hi] = std::minmax_element(sizes.begin(), sizes.end());
    return *lo != *hi;
}

PlanChoice choice_of(const SignaturePlan& plan, bool* exact) {
    PlanChoice c;
    if (exact) *exact = true;
    if (plan.empty()) return c;

    std::vector<int> order;
    for (const auto& s : plan.signatures) order.push_back(s.pages);
    c.sizes = order;
    std::sort(c.sizes.begin(), c.sizes.end(), std::greater<int>());
    if (!has_short_block(order)) return c;   // uniform: placement is moot

    const int full = c.sizes.front();
    int at = 0;                               // full-size gatherings before the first short
    while (at < static_cast<int>(order.size()) && order[static_cast<std::size_t>(at)] == full) ++at;

    // Halfway first: it is the default, and on a short book several names land
    // on the same index -- the one Scott would have meant is the one he left.
    static constexpr ShortSigPlacement kNamed[] = {
        ShortSigPlacement::Halfway, ShortSigPlacement::Front, ShortSigPlacement::Back,
        ShortSigPlacement::Quarter, ShortSigPlacement::ThreeQuarter,
    };
    for (ShortSigPlacement p : kNamed) {
        const SignaturePlan rebuilt = build_plan(c.sizes, plan.content_pages, p);
        bool same = rebuilt.signatures.size() == plan.signatures.size();
        for (std::size_t i = 0; same && i < plan.signatures.size(); ++i)
            same = rebuilt.signatures[i].pages == plan.signatures[i].pages;
        if (same) { c.placement = p; return c; }
    }
    c.placement    = ShortSigPlacement::Custom;
    c.custom_index = at;
    const SignaturePlan rebuilt = build_plan(c.sizes, plan.content_pages,
                                             ShortSigPlacement::Custom, at);
    bool same = rebuilt.signatures.size() == plan.signatures.size();
    for (std::size_t i = 0; same && i < plan.signatures.size(); ++i)
        same = rebuilt.signatures[i].pages == plan.signatures[i].pages;
    if (exact) *exact = same;
    return c;
}

bool fits_extent(const std::vector<int>& sizes, int content_pages, BindingMethod method) {
    if (sizes.empty() || content_pages <= 0) return false;
    int total = 0, smallest = sizes.front();
    for (int s : sizes) {
        if (!sig_size_allowed(method, s)) return false;
        total += s;
        smallest = std::min(smallest, s);
    }
    const int padding = total - content_pages;
    return padding >= 0 && padding < smallest;
}

SignaturePlan resolve_plan(int content_pages, BindingMethod method,
                           const PlanChoice& choice, bool* honoured) {
    if (honoured) *honoured = true;
    std::vector<int> sizes = choice.sizes;
    if (sizes.empty() || !fits_extent(sizes, content_pages, method)) {
        if (!sizes.empty() && honoured) *honoured = false;
        const auto top = solve_plans(content_pages, method);
        if (top.empty()) return SignaturePlan{};
        sizes = top.front().sizes;
    }
    return build_plan(sizes, content_pages, choice.placement, choice.custom_index);
}

}  // namespace quire::core
