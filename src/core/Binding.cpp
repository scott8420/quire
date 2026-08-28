#include "core/Binding.hpp"

#include <algorithm>

namespace quire::core {

const char* binding_name(BindingMethod m) {
    return m == BindingMethod::Sewn ? "Sewn" : "Perfect / adhesive";
}

int min_sig_pages(BindingMethod m) {
    return m == BindingMethod::Sewn ? 8 : 4;
}

const std::vector<int>& allowed_sig_pages(BindingMethod m) {
    static const std::vector<int> kSewn    = {16, 12, 8};
    static const std::vector<int> kPerfect = {16, 12, 8, 4};
    return m == BindingMethod::Sewn ? kSewn : kPerfect;
}

bool sig_size_allowed(BindingMethod m, int pages) {
    const auto& a = allowed_sig_pages(m);
    return std::find(a.begin(), a.end(), pages) != a.end();
}

const std::vector<int>& all_sig_pages() {
    static const std::vector<int> kAll = {16, 12, 8, 4};
    return kAll;
}

}  // namespace quire::core
