#pragma once
#include <string>
#include <vector>

#include "core/Imposition.hpp"
#include "core/Project.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// export/SignatureExport -- requirement 6. The signatures, as files.
//
// THE MILESTONE'S OTHER GATE, and the one the whole s004 argument was for:
// *preview and export share the math.* Nothing in this file computes a
// placement. Every number it writes into a PDF content stream comes out of a
// `core::Placement` that the imposed-sheet view already drew from. If a page
// lands wrong on paper, it landed wrong on the screen first -- which is the
// only arrangement in which the screen is EVIDENCE about the paper rather than
// a second opinion about it.
//
// ── WHERE QPDF ARRIVES, AND WHY IT IS NOT IN CORE ───────────────────────────
//
// ARCHITECTURE parked qpdf here on purpose: the placement engine is qpdf-free
// by design, the preview renders through poppler at core-computed placements,
// and the exporter is the first real consumer. It arrives with this file and
// goes no further. `quire_core` still has neither qpdf nor gtkmm on its link
// line, so a stray `#include <qpdf/...>` under `src/core/` fails to compile --
// the seam is the build graph, not a reviewer's memory.
//
// This lives in its own library rather than on the app target, which is a
// decision worth naming. The exporter needs NO GTK -- only qpdf and the core --
// so putting it beside `Shell` would have cost it the headless harness for
// nothing, and s006's chunk 3 already showed what that costs: logic the
// selftest cannot reach has Scott's eye as its only evidence. Requirement 6 is
// arithmetic landing on paper; it deserves the trace channel too.
//
// ── PAGES ARE COPIED, NEVER RE-RENDERED ─────────────────────────────────────
//
// `getFormXObjectForPage()` wraps a source page as a form XObject: the page's
// own content stream and resources, structurally referenced, placed on a new
// sheet under a transform. No rasterising, no font substitution, no quality
// loss, and a 208-page manuscript's 1,520 hand-fitted paragraphs arrive as the
// bytes that left the typesetter.
//
// The transform is written as ONE `cm` operator carrying the six numbers of
// `Placement::matrix()` composed with `ImposedSheet::press_matrix`, in that
// order. Six numbers in the core, six numbers on the page, no translation layer
// between them where a sign could invert.
//
// ── NOTHING IS SCALED. NO FURNITURE. ────────────────────────────────────────
//
// qpdf offers `placeFormXObject()`, which fits a page into a rectangle. It is
// exactly the wrong function and it is not used: fitting is scaling, and
// scaling is the one thing Quire will not do (core/Imposition.hpp). An oversize
// page is REPORTED by the engine and then placed at its true size, overhanging.
//
// And the sheet carries nothing but pages -- no crop marks, no fold line, no
// slot numbers (ARCHITECTURE, "the export carries nothing but pages"). Every
// piece of furniture in the imposed view exists for the screen and stops there.
// A printed trim line spends the slop the binder needs to leave adjustable.
//
// ── ONE FILE PER SIGNATURE ──────────────────────────────────────────────────
//
// `book-sig01.pdf`, `book-sig02.pdf`, ... because the press RIP chokes on large
// jobs, a jam in signature 5 should cost eight sheets and not the book, and a
// single gathering must be reprintable after a misfeed without slicing a
// 400-page file by hand. The sides go in FEED order -- sheet 0 front, sheet 0
// back, sheet 1 front -- which is the order `ImposedBook::sheets` already holds
// them in, because that vector was built for this.
//
// A side both of whose slots are padding is still written, as a blank page. The
// sheet still goes through the press; a duplex stream with a hole in it would
// back the wrong pages up against each other for the rest of the gathering.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::exporter {

struct ExportOptions {
    std::string source_pdf;          // the manuscript, as opened
    std::string out_dir;             // folder; created if absent
    std::string basename = "book";   // -> book-sig01.pdf

    // -1 exports the whole book. A single index exports one gathering, which is
    // what a reprint after a misfeed is, and what the imposed page's signature
    // scope already selects.
    int signature_index = -1;

    // Refuse rather than clobber. Off by default: a reprint is the normal case
    // and having to delete the old file first would be friction in the middle
    // of a run.
    bool overwrite = true;
};

// One written file, and what went into it. Counts rather than a boolean,
// because "16 sides, 30 pages placed, 2 blanks" is checkable against the
// gathering and "ok" is not.
struct SignatureFile {
    int         signature_index  = 0;   // 0-based, into SignaturePlan
    int         signature_number = 0;   // 1-based, as printed on the label
    std::string path;
    int         sides   = 0;            // PDF pages written = sheet sides
    int         placed  = 0;            // source pages copied in
    int         blanks  = 0;            // padding slots left empty
    int         turned  = 0;            // sides carrying a press pre-rotation
};

struct ExportResult {
    bool        ok = false;
    std::string error;                  // set iff !ok
    std::vector<SignatureFile> files;

    int total_sides  = 0;
    int total_placed = 0;
    int total_blanks = 0;

    // EVIDENCE, not input. The source box the pages actually carry, measured
    // off the file at export time. The engine was handed a size by the caller
    // (`ImposeOptions::source_width_pt`); if the document disagrees, every
    // placement in the book was computed against a page that is not the page
    // being placed. Reported, never corrected -- the fix is upstream, and a
    // silent re-fit here would be scaling under another name.
    double source_width_pt  = 0.0;
    double source_height_pt = 0.0;
    bool   source_box_varies = false;   // pages disagree among THEMSELVES

    int  file_count() const { return static_cast<int>(files.size()); }
    // "13 signatures, 208 sides, 4 blanks"
    std::string summary() const;
};

// The whole of requirement 6.
//
// PRE-FLIGHT, then write. Every referenced page is checked against the source
// document's extent BEFORE the first file is opened, so a plan that outruns its
// manuscript refuses with a message instead of leaving a half-filled folder
// that looks like a finished run. A non-padding slot naming a page the document
// does not have is not a blank to emit -- it is a disagreement between the plan
// and the file, and emitting a blank would hide it.
ExportResult export_signatures(const core::ImposedBook&, const ExportOptions&);

// The file names come from `core::signature_filename` and are NOT spelled here.
// Two things need them -- this file writes them, `core::audit_project` looks
// for them -- and a name written in two places is a project whose own audit
// reports it unprinted. One list, two consumers.

}  // namespace quire::exporter
