#pragma once
#include <string>
#include <vector>

#include "core/Paper.hpp"
#include "core/Press.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/PrintOptions -- what Quire tells CUPS, as plain data (s009 chunk 3c).
//
// Printing goes through the SYSTEM print dialog (Scott, s009 3c), but Quire
// PRESETS it so nobody has to remember the settings that make a duplex
// signature come out right. What to preset is decided here, headless, where a
// test can read it; the Shell translates it into GTK's print settings. No GTK
// and no CUPS header down here. The IPP names are kept as the vocabulary
// because they say exactly what is meant ("two-sided-short-edge"), where GTK's
// own names do not (see Shell::on_cal_print).
//
// THE FLIP EDGE IS DERIVED, NOT STORED. Scott's finding (s009): a landscape
// sheet must flip on the SHORT edge, "because the short side centre is the
// pivot" -- the fold. Flip parallel to the fold and the sheet turns over around
// its own crease, both halves stay heads-up, and the backs stay behind their
// fronts. So the edge comes from `half_fold_axis()`, and a future layout that
// folds the other way gets the other edge without a setting to forget.
//
// NO SCALING, EVER. The page already carries the press's measured scale where
// one is recorded (Press::scale, applied by the exporter); a driver that also
// fits-to-page would apply a second correction nobody measured. And the
// calibration sheet must reach the paper unscaled, or it measures the driver.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

struct PrintOption {
    std::string name;
    std::string value;
};

// The IPP `sides` value for this paper on this press: one-sided for a press
// that cannot duplex; otherwise flip on the edge PARALLEL TO THE FOLD.
std::string duplex_sides(const Press&, const Paper&);

// s012: the same facts, in words, for the Print and Calibrate pages -- the
// flip, the fold, the page it makes. Read-only: nothing here is a setting.
//   "Duplex: short-edge flip · fold along the 8.5" side · pages 5.5 × 8.5"
// A press that cannot duplex says "One-sided" in place of the flip.
std::string duplex_summary(const Press&, const Paper&);

// The whole option list for a job of landscape imposed sheets on `paper`:
// sides, landscape orientation, the media size, and every no-scaling switch
// the CUPS filters honour.
std::vector<PrintOption> sheet_print_options(const Press&, const Paper&);

// The PWG standard name for this stock's size ("na_letter", "na_legal",
// "na_ledger", "iso_a4"), or "" when it has none. The print dialog is preset
// with the standard size when there is one: some drivers refuse or mis-tray a
// custom size.
std::string standard_paper_name(const Paper&);

// The value of option `name`, or "" if absent. For the selftest and the log.
std::string option_value(const std::vector<PrintOption>&, const std::string& name);

}  // namespace quire::core
