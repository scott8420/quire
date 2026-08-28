#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Binding -- the binding method, and the signature sizes it permits.
//
// This is a CONSTRAINT, not a preference toggle (ARCHITECTURE). A 4pp signature
// is a single folio: the sewing stations sit in a fold with almost no paper
// between the holes and the head and tail, and it tears out. So "sewn" is not a
// style the user picked -- it is the REASON the solver will not offer a 4pp
// plan, and a user who wants that plan changes the binding, not a checkbox.
//
// Putting it in its own header rather than folding it into Signature keeps the
// dependency arrow honest: the solver reads the constraint, the constraint
// knows nothing about plans. Adding a method (saddle-stitch, coptic) is one
// table entry and no solver change.
//
// Sizes are in PAGES, always a multiple of 4, because one sheet folded once
// yields two leaves and four pages. Lists are authored DESCENDING; the solver's
// enumeration relies on that order for its pruning, and a caller that renders a
// picker gets largest-first for free.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

enum class BindingMethod { Sewn, Perfect };

const char* binding_name(BindingMethod);

// Smallest signature the method can hold together. Sewn: 8pp. Perfect: 4pp --
// adhesive doesn't care how thin the fold is because nothing pierces it.
int min_sig_pages(BindingMethod);

// Descending. Sewn: {16, 12, 8}. Perfect: {16, 12, 8, 4}.
const std::vector<int>& allowed_sig_pages(BindingMethod);

bool sig_size_allowed(BindingMethod, int pages);

// Every allowed size across every method -- the union, descending. Used for
// validating a plan that arrived from disk before its method is known.
const std::vector<int>& all_sig_pages();

}  // namespace quire::core
