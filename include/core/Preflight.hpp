#pragma once
#include <string>
#include <vector>

#include "core/Imposition.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Preflight -- what Quire has noticed, as separate findings (s010).
//
// Scott, on the s009 page: "just a blob of data with no clear understanding of
// emphasis." It was one paragraph in which "fills the sheet exactly" (fine) and
// "every back side prints upside down" (a lost gathering) had the same weight.
//
// So each fact is a FINDING with a level, a short title, a one-line verdict
// (the thing to read), and a detail (the why, for when the verdict surprises).
// The page sorts by level, so what needs Scott comes first.
//
// Three levels, the project's three-state discipline again: a thing that was
// never measured is not a thing that was measured and came out fine.
//
// It lives in core, headless, because the CAUSE attribution is arithmetic and
// was wrong: the s009 page blamed a crossed fold on the back offset after the
// front offset existed, and on Scott's press the crossing is the front's. A
// test pins which side is named.
//
// Plain text, no markup: the Shell escapes and emphasises.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

enum class FindingLevel { Look, Unmeasured, Ok };   // sort order: Look first
const char* finding_level_name(FindingLevel);        // "needs a look" ...

struct Finding {
    FindingLevel level = FindingLevel::Ok;
    std::string  title;     // "Fold"
    std::string  verdict;   // "A page crosses the fold by 3.3 mm"
    std::string  detail;    // why, and whose call it is
};

struct PreflightInput {
    const ImposedBook* book  = nullptr;
    const Paper*       paper = nullptr;
    const Press*       press = nullptr;
    bool mixed_page_sizes = false;
    int  first_odd_page   = 0;
};

// Sorted: Look, then Unmeasured, then Ok; within a level, process order.
std::vector<Finding> preflight(const PreflightInput&);

// "1 needs a look · 2 never measured · 4 fine" -- only the levels present.
std::string preflight_tally(const std::vector<Finding>&);

}  // namespace quire::core
