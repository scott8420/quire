#pragma once
#include <string>
#include <vector>

#include "core/CalibrationSheet.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// CalSheetWriter -- the calibration sheet, put onto paper.
//
// The second half of the s006 design, and the first thing in Quire that writes
// a PDF. It is DELIBERATELY NOT qpdf: the sheet is drawn geometry, not composed
// source pages, so it needs no page-copying library and the qpdf dependency
// stays where ARCHITECTURE put it -- arriving with the exporter, which is its
// first real consumer. Cairo is already on the app's link line.
//
// This is a RENDERER. It owns no geometry: every number it draws comes out of
// core::CalibrationDrawing, which is why the ruler can be reasoned about
// headless and why a future on-screen preview of the same sheet would draw the
// same marks rather than a lookalike.
//
// ── THE FLIP, AND WHY IT IS NOT A MATRIX HERE ───────────────────────────────
//
// Paper space counts y up from the lower-left; Cairo counts it down from the
// upper-left. ImposedView resolves that with one composed matrix, which is
// right for placing page content. It is WRONG here, because this sheet carries
// text: a mirroring transform mirrors the glyphs with everything else, and the
// instructions would print backwards. So the conversion is a single function,
// `flip()`, applied at the two places a y is emitted. One conversion, still in
// one place, and no transform on the context that text has to be exempted from.
//
// ── THE COLUMN, HONOURED ─────────────────────────────────────────────────────
//
// The core reserves a text column clear of the fold and cannot check that a
// string fits it, having no font (core/CalibrationSheet.hpp). Fitting is this
// file's half of that contract: it measures every line, takes the WORST ratio,
// and scales the whole block by it. One factor for all lines rather than one
// per line, because the sizes carry a hierarchy -- title above body -- and
// per-line fitting would flatten it while claiming to have preserved it.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::calsheet {

// Writes one PDF page per drawing, at the sheet's exact size, in the order
// given -- front then back for a duplex press, front alone for one that cannot
// back a sheet up (a back page for such a machine is a sheet Scott has to
// hand-feed to learn nothing).
//
// Returns false and fills `error` on failure -- including an empty list or an
// empty drawing, which is a refusal rather than a fault: a spec with no sheet
// size has nothing to print, and a blank page in the out tray would be the
// wrong way to say so.
//
// Every side must be the same size. A PDF whose two pages disagree would be a
// duplex job the press has to letterbox, and it could only arise from a bug.
//
// `press_scale` (s009): 1.0 for a calibration sheet, always. A CHECK sheet passes the
// press's recorded true/measured, applied uniformly about the sheet centre --
// the same correction, about the same point, that the exporter applies to the
// signatures, so the check tests what the book will actually get.
//
// `front_shift` / `back_shift` (s009): a check sheet's per-side centring, the
// press's front_offset / back_offset -- again exactly what the exporter applies.
// Zero, always, for a calibration sheet.
bool write_pdf(const std::vector<core::CalibrationDrawing>& sides,
               const std::string& path, std::string& error, double press_scale = 1.0,
               core::DuplexOffset front_shift = {}, core::DuplexOffset back_shift = {});

// Today, ISO-8601, for stamping the sheet. Lives here rather than in core
// because core has no clock by design -- `calibration_spec_for` takes the date
// as an argument for exactly that reason.
std::string today_iso();

}  // namespace quire::calsheet
