#include "core/Signature.hpp"

#include <algorithm>
#include <numeric>

namespace quire::core {

const char* placement_name(ShortSigPlacement p) {
    switch (p) {
        case ShortSigPlacement::Front:        return "Front";
        case ShortSigPlacement::Quarter:      return "Quarter";
        case ShortSigPlacement::Halfway:      return "Halfway";
        case ShortSigPlacement::ThreeQuarter: return "Three-quarter";
        case ShortSigPlacement::Back:         return "Back";
        case ShortSigPlacement::Custom:       break;
    }
    return "Custom";
}

int SignaturePlan::total_pages() const {
    int n = 0;
    for (const auto& s : signatures) n += s.pages;
    return n;
}

int SignaturePlan::padding() const {
    return std::max(0, total_pages() - content_pages);
}

int SignaturePlan::sheet_count() const {
    int n = 0;
    for (const auto& s : signatures) n += s.sheets();
    return n;
}

bool SignaturePlan::padding_range(int& first, int& last) const {
    const int b = padding();
    if (b <= 0 || signatures.empty()) return false;
    last  = signatures.back().last_page();
    first = last - b + 1;
    return true;
}

bool SignaturePlan::is_padding_page(int page) const {
    int f = 0, l = 0;
    if (!padding_range(f, l)) return false;
    return page >= f && page <= l;
}

int SignaturePlan::signature_index_for(int page) const {
    for (std::size_t i = 0; i < signatures.size(); ++i)
        if (signatures[i].contains(page)) return static_cast<int>(i);
    return -1;
}

bool SignaturePlan::valid(BindingMethod m) const {
    if (signatures.empty()) return false;
    if (content_pages <= 0)  return false;

    int expect = 1;
    for (const auto& s : signatures) {
        if (s.start_page != expect)            return false;  // gap or overlap
        if (s.pages <= 0)                      return false;
        if (s.pages % kPagesPerSheet != 0)     return false;
        if (!sig_size_allowed(m, s.pages))     return false;
        expect = s.last_page() + 1;
    }
    // Padding must fit inside the last gathering. If it doesn't, the plan has a
    // signature that carries no text at all, which is a bug in whatever built
    // it -- the solver rejects those by construction (see PlanSolver).
    if (padding() >= signatures.back().pages) return false;
    return true;
}

std::string SignaturePlan::summary() const {
    // Collapse runs of equal sizes IN ORDER, so the string mirrors the book:
    // "14x16 + 12" reads front-to-back, and a mid-placed short sig shows up
    // where it actually sits ("7x16 + 8 + 7x16").
    std::string out;
    std::size_t i = 0;
    while (i < signatures.size()) {
        std::size_t j = i;
        while (j < signatures.size() && signatures[j].pages == signatures[i].pages) ++j;
        const std::size_t run = j - i;
        if (!out.empty()) out += " + ";
        if (run > 1) out += std::to_string(run) + "x";
        out += std::to_string(signatures[i].pages);
        i = j;
    }
    return out;
}

SignaturePlan build_plan(const std::vector<int>& sizes,
                         int                     content_pages,
                         ShortSigPlacement       placement,
                         int                     custom_index) {
    SignaturePlan plan;
    plan.content_pages = content_pages;
    if (sizes.empty()) return plan;

    // Split into full-size and short. "Full" is the largest size present, not
    // the largest the binding allows: a book made entirely of 8s has no short
    // gathering, and calling all of them short would be nonsense.
    const int full_size = *std::max_element(sizes.begin(), sizes.end());

    std::vector<int> full, shorts;
    for (int s : sizes) (s == full_size ? full : shorts).push_back(s);
    // Shorts descending, so a 12 precedes an 8 when a plan has both.
    std::sort(shorts.begin(), shorts.end(), std::greater<int>());

    const int F = static_cast<int>(full.size());
    int at = F;  // insertion point among the full-size signatures
    switch (placement) {
        case ShortSigPlacement::Front:        at = 0;               break;
        case ShortSigPlacement::Quarter:      at = F / 4;           break;
        case ShortSigPlacement::Halfway:      at = F / 2;           break;
        case ShortSigPlacement::ThreeQuarter: at = (3 * F) / 4;     break;
        case ShortSigPlacement::Back:         at = F;               break;
        case ShortSigPlacement::Custom:       at = custom_index;    break;
    }
    at = std::clamp(at, 0, F);

    std::vector<int> ordered;
    ordered.reserve(sizes.size());
    ordered.insert(ordered.end(), full.begin(), full.begin() + at);
    ordered.insert(ordered.end(), shorts.begin(), shorts.end());
    ordered.insert(ordered.end(), full.begin() + at, full.end());

    int page = 1;
    for (int s : ordered) {
        plan.signatures.push_back(Signature{page, s});
        page += s;
    }
    return plan;
}

}  // namespace quire::core
