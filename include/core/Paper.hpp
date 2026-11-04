#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Paper -- the stock model: a sheet as bought, its grain, its thickness.
//
// UNITS: everything in the core is PDF points (1/72"), because that is the unit
// qpdf's transform matrices and poppler's page boxes both already speak. Doing
// the conversion once, at the point of authorship, means no consumer ever has
// to ask what a number is in. `inches()` / `mm()` exist so the stock table can
// be READ in the units it was measured in without the file being a wall of
// 612.0s.
//
// GRAIN is modelled because it is a correctness property, not a preference.
// Paper folds cleanly along the grain and cracks across it, and a book whose
// grain runs across the spine fights its own boards forever. Scott buys 8.5x11
// SHORT grain and folds to 5.5x8.5, which puts grain parallel to the spine by
// construction -- so the app's job is to CHECK, and then to stay quiet when the
// answer is "correct" (ARCHITECTURE: the app stays quiet when it's right).
// `Grain::Unknown` is a real third state: a ream with no marking is not a ream
// with long grain, and pretending otherwise would fire a false warning.
//
// CALIPER (thickness of ONE sheet) lives here rather than in the imposition
// code because it is a property of the stock, and it is the sole input to creep
// (core/Creep.hpp). A stock entry without a caliper can still be imposed; it
// just can't be creep-compensated, which is why the field is allowed to be 0
// and consumers check rather than assume.
//
// The model is deliberately silent about the COVER press's 12x18 stock beyond
// listing it: cover layout is out of v1, but ARCHITECTURE requires that Paper
// not foreclose it, so nothing here assumes a sheet is letter-sized or that a
// sheet is folded exactly once.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

inline constexpr double kPtPerInch = 72.0;
inline constexpr double kPtPerMm   = 72.0 / 25.4;

// A UNIT TRAP WORTH NAMING. In the paper trade a caliper "point" is a MIL --
// one thousandth of an inch -- and Scott's ream is spec'd at "Caliper Thickness
// Pt. 4". In this app a point is 1/72". The two units share a name and differ
// by a factor of 13.9, so a caliper field that takes "points" and is fed what
// is printed on the wrapper is wrong by an order of magnitude and wrong in the
// direction that silently thickens every sheet. Anything reading a trade
// caliper converts through here; nothing types caliper_pt directly.
inline constexpr double kPtPerMil = 72.0 / 1000.0;

constexpr double inches(double v) { return v * kPtPerInch; }
constexpr double mm(double v)     { return v * kPtPerMm; }
constexpr double mils(double v)   { return v * kPtPerMil; }

// Which sheet edge the paper's grain runs PARALLEL to. "Short grain" is the
// trade term for stock whose fibres run parallel to the short edge.
enum class Grain { Short, Long, Unknown };
const char* grain_name(Grain);

// Which sheet edge the FOLD LINE runs parallel to. For a book, the fold line is
// the spine, so this is also "which edge the spine is parallel to".
enum class FoldAxis { ShortEdge, LongEdge };
const char* fold_axis_name(FoldAxis);

struct Paper {
    std::string name;              // "Letter 20lb bond, short grain"
    double      width_pt  = 0.0;   // as bought, portrait: width <= height
    double      height_pt = 0.0;
    Grain       grain     = Grain::Unknown;
    double      caliper_pt = 0.0;  // thickness of ONE sheet; 0 => unmeasured
    std::string weight;            // "20lb bond" -- informational, not arithmetic

    double short_edge_pt() const;
    double long_edge_pt()  const;
    bool   has_caliper()   const { return caliper_pt > 0.0; }
};

// Halving a sheet folds ACROSS its long dimension, so the resulting fold line
// -- the spine -- runs parallel to the SHORT edge. Stated as a function rather
// than a constant because a future cover/quarto layout folds differently, and
// the call sites should already be asking rather than assuming.
FoldAxis half_fold_axis(const Paper&);

// Leaf dimensions after one half fold. Out-params rather than a pair so the
// call site names them.
void half_fold_leaf(const Paper&, double& leaf_w_pt, double& leaf_h_pt);

// Grain must run PARALLEL to the spine. Unknown grain yields Unknown, never a
// guess -- see the header note.
enum class GrainCheck { Correct, WrongWay, Unknown };
const char* grain_check_name(GrainCheck);
GrainCheck  check_grain(const Paper&, FoldAxis spine);

// Caliper from a REAM STACK HEIGHT rather than from one sheet: the division
// averages out single-sheet error, and a compressed stack is mechanically
// closer to what paper is at a spine fold. Records the method in source, which
// is the point -- a bare number in the table says nothing about how it was got.
// Nonsense in (zero or negative count, zero or negative height) yields 0.0,
// which is the state that already means "unmeasured" everywhere else.
double caliper_from_ream(double stack_pt, int sheets = 500);

// The stock library. A table, not a form field (ARCHITECTURE): the numbers that
// matter are measured once and then chosen by name. From s006 this table is the
// FIRST-RUN SEED rather than the library itself -- core/Profiles loads whatever
// Scott has saved and falls back to here. Calipers are 0 (unmeasured) except
// where a vendor figure exists, because every number that was here before was a
// trade nominal wearing the authority of a measurement.
const std::vector<Paper>& paper_stock();
const Paper*              find_paper(const std::string& name);  // nullptr if absent

// s009 -- the stock editor's gate, in the core so the selftest can pin it.
// Returns what is wrong with a library BEFORE it is saved, in words a person
// can act on; empty means nothing is. It REPORTS and never corrects: a sheet
// entered landscape is refused with the reason, not silently turned, because
// a swapped width and height is a different sheet and only Scott knows which
// he meant. An empty library is refused too -- it would present as "you own
// no paper", and load_papers would hand back the seed on the next run, so a
// delete-everything would quietly undo itself.
std::string stock_problem(const std::vector<Paper>& library);

}  // namespace quire::core
