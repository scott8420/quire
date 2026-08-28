#pragma once
#include <string>
#include <vector>

#include "core/Binding.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Signature -- a gathering, and the ordered list of them that is a book.
//
// THE PLAN IS A LIST, NOT A SIZE (ARCHITECTURE). Every other tool asks for
// `--signature=16` and applies it uniformly; a book rarely divides evenly, so
// uniform sizing forces padding that a mixed plan wouldn't. 232pp is fourteen
// 16s and one 8, exactly, and no amount of tuning a single number gets there.
// Uniform sizing is the DEGENERATE CASE of this model, not the model.
//
// Two consequences fall out for free, which is how you know the shape is right:
//   * creep is per-signature, because an 8pp gathering has half the sheets of a
//     16pp one and therefore its own push-out curve (core/Creep.hpp);
//   * a short signature can be placed INSIDE the book rather than at the back,
//     because the list is ordered independently of how it was scored.
//
// WHO DECIDES WHAT. The solver (core/PlanSolver.hpp) chooses the multiset of
// sizes; it does NOT choose their order. Order is a bookbinder's judgement --
// Scott puts the short gathering at the halfway or quarter point so the book
// opens evenly -- so `build_plan` takes the placement as an argument and has no
// default opinion beyond Halfway.
//
// TWO KINDS OF BLANK PAGE, AND THEY ARE NOT THE SAME THING. Getting this wrong
// is how an imposition tool eats somebody's book, so the vocabulary is exact:
//
//   * a CONTENT BLANK is Scott's -- the empty verso before a chapter opening,
//     because he starts chapters on the recto. It sits mid-book, it is a page
//     of the source PDF like any other, and Quire's duty is to impose it
//     exactly where it is. Never move it, drop it, or reorder around it.
//
//   * a PADDING BLANK is Quire's -- invented at the tail of the FINAL
//     signature, only when the count doesn't resolve and Scott hasn't already
//     padded it himself. A padding page at the back of the book is free; one
//     falling mid-text is a defect.
//
// This file only knows about the second kind, which is why `content_pages` sits
// beside the signatures: everything past that count is Quire's invention, and
// every consumer (preview, exporter) needs to know which pages those are so it
// leaves them empty rather than shifting text into them. Scott's content blanks
// are simply pages BELOW that count and are invisible here, correctly.
//
// (Renamed at s003. These were `blanks()` / `blank_range()` / `is_blank_page()`,
// which read as "is this page empty?" and answered "did Quire invent this
// page?" -- so asked about a chapter-opening verso they returned false, which
// was right behaviour under a name that promised otherwise. Same rename applied
// to `PlanCandidate::blanks` for one vocabulary rather than two.)
//
// Page numbers are 1-based and are positions in the PADDED book, which is the
// same as the source PDF's numbering for every page up to `content_pages`.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// One sheet folded once gives two leaves and four pages. Every size in this
// file is a multiple of it.
inline constexpr int kPagesPerSheet = 4;

struct Signature {
    int start_page = 1;    // 1-based, first page of this gathering
    int pages      = 16;

    int sheets()    const { return pages / kPagesPerSheet; }
    int leaves()    const { return pages / 2; }
    int last_page() const { return start_page + pages - 1; }
    bool contains(int page) const {
        return page >= start_page && page <= last_page();
    }
};

struct SignaturePlan {
    std::vector<Signature> signatures;
    int content_pages = 0;   // real pages; anything past this is padding

    bool empty()         const { return signatures.empty(); }
    int  total_pages()   const;
    int  padding()        const;   // total_pages() - content_pages, floored at 0
    int  sheet_count()   const;
    int  signature_count() const { return static_cast<int>(signatures.size()); }

    // The padding run at the tail of the final signature, [first, last]
    // inclusive. False (and untouched out-params) when there is no padding.
    bool padding_range(int& first, int& last) const;
    bool is_padding_page(int page) const;

    // Index of the signature holding `page`, or -1. Linear -- a book is tens of
    // gatherings, not thousands, and a binary search here would be a lie about
    // where the cost is.
    int signature_index_for(int page) const;

    // Contiguous from page 1, no gaps or overlaps, every size legal for the
    // method, and padding smaller than the final gathering (a wholly blank
    // signature is never a valid plan).
    bool valid(BindingMethod) const;

    // "14x16 + 12" -- sizes in the order they appear, runs collapsed.
    std::string summary() const;
};

// Where the short gathering(s) go. Fractions are of the run of FULL-SIZE
// signatures, so "Halfway" means halfway through the book by gathering count,
// not by page.
enum class ShortSigPlacement { Front, Quarter, Halfway, ThreeQuarter, Back, Custom };
const char* placement_name(ShortSigPlacement);

// Turn a multiset of sizes into an ordered plan with start pages assigned.
// `sizes` need not be sorted; the short gatherings are the ones not of the
// largest size present, and they move as one contiguous block so a book never
// ends up with two thin spots. `custom_index` is the insertion point among the
// full-size signatures, clamped; ignored unless placement is Custom.
SignaturePlan build_plan(const std::vector<int>& sizes,
                         int                     content_pages,
                         ShortSigPlacement       placement    = ShortSigPlacement::Halfway,
                         int                     custom_index = -1);

}  // namespace quire::core
