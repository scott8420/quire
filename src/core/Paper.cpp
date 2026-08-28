#include "core/Paper.hpp"

#include <algorithm>

namespace quire::core {

const char* grain_name(Grain g) {
    switch (g) {
        case Grain::Short:   return "short grain";
        case Grain::Long:    return "long grain";
        case Grain::Unknown: break;
    }
    return "grain unknown";
}

const char* fold_axis_name(FoldAxis a) {
    return a == FoldAxis::ShortEdge ? "parallel to short edge"
                                    : "parallel to long edge";
}

const char* grain_check_name(GrainCheck c) {
    switch (c) {
        case GrainCheck::Correct:  return "correct";
        case GrainCheck::WrongWay: return "wrong way";
        case GrainCheck::Unknown:  break;
    }
    return "unknown";
}

double Paper::short_edge_pt() const { return std::min(width_pt, height_pt); }
double Paper::long_edge_pt()  const { return std::max(width_pt, height_pt); }

FoldAxis half_fold_axis(const Paper&) {
    // Halving folds across the long dimension; the fold line is therefore
    // parallel to the short edge. Independent of the sheet's own proportions,
    // so the Paper argument is unused today -- kept so the call sites don't
    // change when a quarto fold arrives.
    return FoldAxis::ShortEdge;
}

void half_fold_leaf(const Paper& p, double& leaf_w_pt, double& leaf_h_pt) {
    // The long dimension halves; the short dimension survives. Result is
    // reported portrait (width <= height), which is how a leaf is read.
    const double halved = p.long_edge_pt() / 2.0;
    const double kept   = p.short_edge_pt();
    leaf_w_pt = std::min(halved, kept);
    leaf_h_pt = std::max(halved, kept);
}

GrainCheck check_grain(const Paper& p, FoldAxis spine) {
    if (p.grain == Grain::Unknown) return GrainCheck::Unknown;
    const bool parallel = (p.grain == Grain::Short && spine == FoldAxis::ShortEdge) ||
                          (p.grain == Grain::Long  && spine == FoldAxis::LongEdge);
    return parallel ? GrainCheck::Correct : GrainCheck::WrongWay;
}

const std::vector<Paper>& paper_stock() {
    // Function-local static: constructed on first use, so there is no static
    // initialisation order question with any other translation unit
    // (CANON: lazy and class-local).
    static const std::vector<Paper> kStock = {
        // Scott's default. Short grain, folded to 5.5x8.5 -- grain parallel to
        // the spine by construction, which is the whole reason for buying it.
        {"Letter 20lb bond, short grain",  inches(8.5), inches(11.0),
         Grain::Short, inches(0.0038), "20lb bond"},
        {"Letter 24lb bond, short grain",  inches(8.5), inches(11.0),
         Grain::Short, inches(0.0048), "24lb bond"},
        {"Letter 28lb bond, short grain",  inches(8.5), inches(11.0),
         Grain::Short, inches(0.0055), "28lb bond"},
        {"Letter 60lb text, short grain",  inches(8.5), inches(11.0),
         Grain::Short, inches(0.0060), "60lb text"},
        {"Letter 70lb text, short grain",  inches(8.5), inches(11.0),
         Grain::Short, inches(0.0070), "70lb text"},
        // The trap worth having in the table: same sheet, wrong grain. It is
        // what a ream from an office supplier actually is, and check_grain has
        // to have something to fail on.
        {"Letter 20lb bond, long grain",   inches(8.5), inches(11.0),
         Grain::Long,  inches(0.0038), "20lb bond"},
        // A4 costs nothing to support -- the spec is just numbers -- but
        // nothing is designed around it (ARCHITECTURE).
        {"A4 80gsm, grain unmarked",       mm(210.0),   mm(297.0),
         Grain::Unknown, mm(0.104), "80 gsm"},
        // Cover press stock. Listed, not yet used: cover layout is out of v1,
        // and the model must not foreclose it.
        {"12x18 65lb cover, short grain",  inches(12.0), inches(18.0),
         Grain::Short, inches(0.0095), "65lb cover"},
    };
    return kStock;
}

const Paper* find_paper(const std::string& name) {
    for (const auto& p : paper_stock())
        if (p.name == name) return &p;
    return nullptr;
}

}  // namespace quire::core
