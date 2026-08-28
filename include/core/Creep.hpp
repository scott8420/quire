#pragma once
#include <vector>

#include "core/Paper.hpp"
#include "core/Signature.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Creep -- how far each sheet's pages must shift toward the spine.
//
// Fold four sheets together and the innermost one sticks out past the outermost
// at the fore-edge, by the thickness of the paper wrapped around it. Trim the
// gathering flush and that push-out is eaten out of the inner spreads' outer
// margins -- so the compensation is to shift each sheet's pages back toward the
// spine by what it will lose.
//
// THE FORMULA: shift = k x caliper for the k-th sheet in, k = 0 at the OUTSIDE.
// The outermost sheet wraps nothing and doesn't move; the innermost is wrapped
// by every sheet outside it and moves furthest. So a signature's maximum shift
// is `(sheets - 1) x caliper`.
//
//   (ARCHITECTURE states this as `k x caliper / 2`, which contradicts its own
//   worked example -- 32pp on 20lb bond, 8 sheets at 0.0038in: the halved form
//   gives 0.96pt where the doc says 2pt. Scott confirmed the example is the
//   survivor and the formula was a loose generalisation. The `/2` belongs only
//   if you split the shift across both pages of a spread instead of moving each
//   page the whole way, which is not what we do.)
//
// WHY IT IS PER-SIGNATURE, and therefore why the plan had to be a LIST of
// signatures before this file could exist: creep depends on sheet count, so an
// 8pp gathering has half the push-out of a 16pp one. A tool that applies one
// transform to every page in the book -- which is every existing tool -- cannot
// express that. This is the arithmetic the whole `SignaturePlan` shape was for.
//
// THRESHOLD, NOT A SWITCH. Below ~1.5pt the compensation is smaller than the
// press's own registration error and modelling it is false precision. But the
// computed value is ALWAYS reported, whether or not it is acted on, so that an
// ignored 0.8pt reads as a decision the app made rather than a mystery
// (ARCHITECTURE). `compensate` is the verdict; `max_shift_pt` is the evidence,
// and the evidence is never suppressed.
//
// CALIPER IS MEASURED DATA, not a constant. A stock with no caliper recorded
// yields `measurable == false` rather than a shift of zero -- "we don't know"
// and "it doesn't move" are different facts, the same three-state discipline as
// Grain::Unknown and Press::calibrated().
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// Below this, push-out is under the press's own registration error and
// compensating for it is false precision.
inline constexpr double kCreepThresholdPt = 1.5;

// Shift toward the spine for the k-th sheet in, k = 0 outermost. Negative k
// clamps to 0 -- there is no sheet outside the outermost.
double creep_shift_pt(int sheet_index, double caliper_pt);

// The innermost sheet's shift: `(sheets - 1) x caliper`. Zero for a single
// sheet, which wraps nothing.
double creep_max_shift_pt(int sheets, double caliper_pt);

struct CreepReport {
    int    sheets       = 0;
    double caliper_pt   = 0.0;
    double max_shift_pt = 0.0;
    bool   measurable   = false;  // false => the stock has no caliper recorded
    bool   compensate   = false;  // measurable AND over the threshold
};

// One gathering on one stock. Reports the number whether or not it acts on it.
CreepReport creep_for(const Signature&, const Paper&,
                      double threshold_pt = kCreepThresholdPt);

// Per-sheet shifts, outermost first, one entry per sheet. This is what the
// placement engine and the preview both consume in s004 -- the same numbers to
// both, which is the seam the whole core exists to hold.
std::vector<double> creep_profile(const Signature&, const Paper&);

}  // namespace quire::core
