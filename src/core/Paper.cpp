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
    //
    // s006 REWRITE. This table was wrong in a way that mattered, and the fault
    // is worth recording because the shape of it recurs.
    //
    // BOND AND TEXT ARE TWO SCALES FOR ONE SHEET. 20lb bond IS 50lb text; 24lb
    // bond IS 60lb text; 28lb bond IS 70lb text. The table listed both halves
    // of two of those pairs AS SEPARATE STOCKS, with calipers that disagreed by
    // 25% -- `Letter 24lb bond` at 0.0048" beside `Letter 60lb text` at 0.0060"
    // for the same ream. Creep reads caliper, so which name you happened to
    // look up decided the imposition. Scott buys the sheet the pairs describe;
    // his wrapper says `24/60-lb.`, and the slash IS the identity.
    //
    // So an entry now carries BOTH scales in `weight`, and there is one entry
    // per physical sheet. A stock that cannot be found under either name is a
    // better failure than one found twice with two answers.
    //
    // NAMED THE WAY THE WRAPPER IS NAMED, not the way the catalogue is. The
    // vendor's page lists this ream as `11 x 8.5` (trade convention: grain runs
    // along the last dimension); the label on the ream in Scott's shop says
    // `8.5x11 ... Bookbinding Short Grain`. He reads the label, so the table
    // reads like the label. Note that neither ordering is self-describing --
    // only the words "short grain" disambiguate -- which is the argument for
    // Grain being an explicit field rather than inferred from which number
    // comes first.
    //
    // CALIPERS ARE UNMEASURED AND SAY SO. Every number in the old table was a
    // trade nominal. `caliper_pt = 0` is the honest state and it is load-
    // bearing: Paper::has_caliper() reads > 0.0, and creep checks rather than
    // assumes, so an unmeasured stock images without creep compensation rather
    // than compensating against a guess. The measurement is a ream stack
    // height (see caliper_from_ream below), not a single sheet.
    static const std::vector<Paper> kStock = {
        // Scott's stock. Short grain, 8.5x11, folded to 5.5x8.5 and trimmed to
        // 5.375x8.25 -- grain parallel to the spine by construction, which is
        // the whole reason for buying it rather than a ream from an office
        // supplier. Church Paper item S11-20-01C.
        {"Church Paper Ivory 24/60, short grain", inches(8.5), inches(11.0),
         Grain::Short, 0.0, "24/60 lb bond/text"},
        // The same line in the lighter weight, which is the variant the
        // vendor's spec sheet describes (75 gsm, 4 pt caliper -- and note that
        // a caliper "point" in the paper trade is a MIL, one thousandth of an
        // inch, which is 0.288 PDF points and not 4. The two units share a name
        // and differ by a factor of 13.9; see kPtPerMil in the header.)
        {"Church Paper Ivory 20/50, short grain", inches(8.5), inches(11.0),
         Grain::Short, inches(0.004), "20/50 lb bond/text"},
        {"Letter 28/70, short grain",             inches(8.5), inches(11.0),
         Grain::Short, 0.0, "28/70 lb bond/text"},
        // The trap worth having in the table: same sheet, wrong grain. It is
        // what a ream from an office supplier actually is, and check_grain has
        // to have something to fail on.
        {"Letter 20/50, long grain",              inches(8.5), inches(11.0),
         Grain::Long,  0.0, "20/50 lb bond/text"},
        // A4 costs nothing to support -- the spec is just numbers -- but
        // nothing is designed around it (ARCHITECTURE). Grain unmarked, which
        // is what an unlabelled ream honestly is.
        {"A4 80gsm, grain unmarked",              mm(210.0),   mm(297.0),
         Grain::Unknown, 0.0, "80 gsm"},
        // Cover press stock. Listed, not yet used: cover layout is out of v1,
        // and the model must not foreclose it.
        {"12x18 65lb cover, short grain",         inches(12.0), inches(18.0),
         Grain::Short, 0.0, "65lb cover"},
    };
    return kStock;
}

double caliper_from_ream(double stack_pt, int sheets) {
    // A ream height divided by its count, not a single sheet measured with a
    // micrometer. Two reasons, both Scott's: the division averages out the
    // error in any one reading, and a compressed stack is mechanically closer
    // to what paper is at a spine fold than a single relaxed sheet is.
    //
    // Nonsense in, unmeasured out -- 0 is the state that already means "not
    // known", so a bad measurement lands there rather than propagating a
    // negative caliper into creep.
    if (sheets <= 0 || stack_pt <= 0.0) return 0.0;
    return stack_pt / static_cast<double>(sheets);
}

std::string stock_problem(const std::vector<Paper>& lib) {
    if (lib.empty()) return "The library needs at least one stock.";
    for (std::size_t i = 0; i < lib.size(); ++i) {
        const Paper& p = lib[i];
        const std::string who = p.name.empty()
            ? "Stock " + std::to_string(i + 1) : "\u201c" + p.name + "\u201d";
        if (p.name.empty())
            return who + " has no name.";
        for (std::size_t j = 0; j < i; ++j)
            if (lib[j].name == p.name)
                return "Two stocks are named " + who + " \u2014 names choose a "
                       "stock, so each must be different.";
        if (!(p.width_pt > 0.0) || !(p.height_pt > 0.0))
            return who + " needs a width and a height.";
        if (p.width_pt > p.height_pt)
            return who + " is entered landscape. Enter it portrait, as bought "
                   "\u2014 the narrower edge is the width.";
        if (p.caliper_pt < 0.0)
            return who + " has a negative thickness.";
    }
    return {};
}

const Paper* find_paper(const std::string& name) {
    for (const auto& p : paper_stock())
        if (p.name == name) return &p;
    return nullptr;
}

}  // namespace quire::core
