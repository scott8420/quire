#pragma once
#include <string>
#include <vector>

#include "core/Binding.hpp"
#include "core/CollatingMarks.hpp"
#include "core/Creep.hpp"
#include "core/Paper.hpp"
#include "core/Press.hpp"
#include "core/Signature.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Project -- requirement 7. The book, archived.
//
// ARCHITECTURE's third complaint about the pdfbook2 workflow was that it does
// not REMEMBER: no record of which offset went with which press, or what
// settings produced a book two years ago. This file is the answer to that
// sentence and to nothing else.
//
// ── THE UNIT OF ARCHIVE IS A FOLDER, NOT A FILE ─────────────────────────────
//
// Scott's, at s007. A lone project file that POINTS at a manuscript is an
// archive of a book only for as long as nothing else moves, and everything
// else moves: the PDF gets renamed, the folder gets reorganised, the machine
// gets replaced. Two years is exactly long enough for the pointer to rot, and
// two years is the interval the requirement was written for.
//
// So a project is a directory that CONTAINS what it describes:
//
//     The Bright Hours/
//         project.quire            the record -- plan, stock, press, settings
//         manuscript.pdf           a COPY of the source, under its own name
//         signatures/
//             bright-sig01.pdf     what was printed
//             bright-sig02.pdf
//             ...
//
// Copied, not linked. The copy costs a few megabytes and buys the property
// that matters: the folder can be moved to another disk, another machine or a
// backup and still rebuild the book with nothing outside it. `source_origin`
// records where it came from, as provenance -- it is never resolved against,
// because the whole point is not to depend on it.
//
// `layout_for()` is the ONE place that knows these names. The exporter writes
// into a folder it is handed, the loader reads a file it is handed, and the UI
// offers a folder to open -- none of them spells the layout itself, because
// three spellings is two chances for a project to be written somewhere it is
// not looked for.
//
// The signature PDFs are OUTPUT, not input. Their absence means "not printed
// yet", which is a different fact from a missing manuscript, and
// `audit_project` keeps the two apart rather than reporting one number for
// "incomplete".
//
// ── EVERYTHING IS EMBEDDED, NOTHING IS REFERENCED ───────────────────────────
//
// The Paper and the Press are stored WHOLE, not by name. That was decided at
// s006 and it is why `encode_paper` / `encode_press` are exposed as
// single-record functions: a book archived against a stock entry that is later
// edited must still record the stock it was printed on. A project that said
// "Church Ivory 24/60" and looked it up would quietly re-describe a two-year-old
// book the day Scott finally measures that ream and the caliper stops being 0.
//
// The same argument settles the plan. The gathering list is stored EXPLICITLY
// -- start page and extent for each signature -- and not as the recipe that
// generated it. `build_plan({16,16,12}, 208, Halfway)` is an intention; the
// plan is what was folded. Re-deriving on load would let a solver change
// silently rewrite the past.
//
// ── WHAT IS NOT HERE, AND WHY ────────────────────────────────────────────────
//
// The ImposedBook is absent, deliberately. It is DERIVED -- plan plus paper
// plus press plus options is exactly the argument list of `impose()`, so
// storing the placements too would be storing the same fact twice with a way
// for the copies to disagree. Reproducing them is one call.
//
// The page count of the source PDF cannot be verified here, and that is the
// seam working rather than an omission: core links no PDF library, by build
// graph (CMakeLists). So `resolve_source` answers WHERE the manuscript is,
// using nothing but the filesystem, and `check_extent` answers whether it is
// still the length it was -- given a count the caller obtained from poppler or
// qpdf. Core asks the question; something with a PDF library answers it.
//
// Copying the manuscript needs no PDF library either -- it is bytes -- which is
// why `create_project` can live here and stay headless-testable.
//
// ── A CORRUPT PROJECT IS NOT A FIRST RUN ─────────────────────────────────────
//
// `core/Profiles` falls back to the seeded tables when its file is missing or
// unparseable, because an empty shelf would present as data loss on a fresh
// install. This file does the OPPOSITE and the difference is not an
// inconsistency: there is no sensible seed for "the book Scott was working on".
// A project that will not parse is data loss, and it says so rather than
// handing back a plausible empty book that could then be saved over the real
// one.
//
// Likewise an unrecognised binding method REFUSES rather than defaulting.
// There is no `Unknown` member to fall to, and a future build's Coptic binding
// silently loading as sewn would attach a constraint table to a book it does
// not describe. Everything else that has an `Unknown` state uses it.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// Bumped only when an OLD build could misread a NEW file. Adding a key that
// older builds may ignore is not a format change; changing what an existing key
// means is.
inline constexpr int kProjectFormat = 1;

struct Project {
    // ── Identity ─────────────────────────────────────────────────────────────
    std::string title;
    std::string notes;
    // ISO-8601, supplied by the caller. Core has no clock, for the same reason
    // `calibration_spec_for` takes its date as an argument: a model that reads
    // the wall clock cannot be tested against a fixed one.
    std::string created_on;
    std::string modified_on;

    // ── The manuscript ───────────────────────────────────────────────────────
    // The FILENAME of the copy inside the project folder, not a path to
    // somewhere else. Relative by construction: that is what makes the folder
    // movable, and a folder that is not movable is not an archive.
    std::string source_pdf;
    // Where the copy came from. PROVENANCE ONLY -- never resolved against,
    // never fallen back to. The moment the app reads this to find the pages,
    // the folder has stopped being self-contained and the pointer is free to
    // rot again. It is here so Scott can see which file on which machine this
    // book was made from, and for nothing else.
    std::string source_origin;
    // The extent AS RECORDED. Evidence for `check_extent`, never a constraint:
    // if the manuscript has since grown, that is a fact worth telling Scott,
    // not a reason to refuse to open the project.
    int    source_pages     = 0;
    double source_width_pt  = 0.0;
    double source_height_pt = 0.0;

    // ── How it was gathered ──────────────────────────────────────────────────
    SignaturePlan plan;
    BindingMethod binding = BindingMethod::Sewn;

    // ── What it was printed on, kept whole ───────────────────────────────────
    Paper paper;
    Press press;

    // ── How it was imposed -- the rest of impose()'s arguments ───────────────
    bool   apply_creep        = true;
    double creep_threshold_pt = kCreepThresholdPt;
    MarkSettings marks;               // s010 3b: collating marks (kettle, tone)

    // ── s011: the trim ───────────────────────────────────────────────────────
    // The waste on every edge of every leaf: blade at head, tail and fore-edge,
    // thread at the spine -- or a deckle edge left as it is. NOTHING PRINTS
    // THERE (Scott, BENCH 2026-11-04). This is the book's one waste. It lived in
    // `marks` at s010, because the marks were its first reader; the marks are
    // now HANDED it at impose time (MarkSettings::waste_pt), and older files
    // that carry only `marks.waste_pt` are read into here.
    double waste_pt = 9.0;            // 1/8" (Scott)

    // ── What the printed files are called ────────────────────────────────────
    // The stem only -- `bright` becomes `signatures/bright-sig01.pdf`. Where
    // they go is not a setting: it is the layout, and the layout is fixed so
    // that a project written by one build is looked for in the same place by
    // the next.
    std::string basename;

    // Soft issues: things worth SAYING about a project that nonetheless loaded.
    // Not errors -- a plan whose gatherings do not tile the book is a real
    // project in a state Scott may be mid-way through fixing, and refusing to
    // open it would strand the very file he wants to look at. Report, don't
    // correct: the list is for a report line, and nothing here acts on it.
    std::vector<std::string> problems() const;

    // "208pp, 13x16, sewn -- Church Ivory 24/60"
    std::string summary() const;
};

// ── Where the manuscript actually is ─────────────────────────────────────────
// THREE states, because the middle one is the whole point of storing a relative
// path: a project folder that has been moved or copied still knows its own
// book, and saying so is different from saying it was found where it was left.
enum class SourceState {
    // s008, and it is the same three-state discipline Paper::caliper and
    // Press::back_turn already carry: a project that has NOT BEEN GIVEN a
    // manuscript is not a project whose manuscript has gone astray. Scott's
    // New Project makes an empty folder on purpose, and reporting that as
    // "the manuscript is missing -- this archive cannot rebuild the book"
    // would greet a correctly-created project with a fault in bold.
    //
    // First member so a default-constructed SourceLocation says "none
    // recorded" rather than "lost", which is the honest default when nothing
    // has been asked yet.
    Unset,       // the record names no manuscript; nothing is wrong
    Missing,     // named in the record, and not on disk anywhere we look
    Relocated,   // found beside the project file, not where the path says
    Found,       // exactly where the record says
};
const char* source_state_name(SourceState);

struct SourceLocation {
    SourceState state = SourceState::Unset;
    std::string path;          // where it actually is; empty unless located
    // NAMED FOR WHAT CALLERS ASK: "is there a file I can open". Spelled out
    // rather than `!= Missing`, which was correct while Missing was the only
    // way to fail and silently became "an empty project has a manuscript" the
    // moment Unset existed.
    bool found() const {
        return state == SourceState::Found || state == SourceState::Relocated;
    }
};

// Filesystem only -- no PDF library is linked here and none is needed to answer
// "is there a file there". `project_file` is the path the project was loaded
// from; a relative `source_pdf` is resolved against its folder.
SourceLocation resolve_source(const Project&, const std::string& project_file);

// ── Whether it is still the length it was ────────────────────────────────────
// Three states again, and `Unknown` is load-bearing: a project saved before the
// extent was recorded has 0 there, and 0 must not read as "the manuscript is
// now empty". The caller supplies `actual_pages` because counting them needs a
// PDF library and this file has none.
enum class ExtentCheck { Unknown, Matches, Differs };
const char* extent_check_name(ExtentCheck);
ExtentCheck check_extent(const Project&, int actual_pages);

// ── The layout of a project folder, in one place ─────────────────────────────
// The record's name is FIXED, not derived from the book's title. Opening a
// project is then "point at a folder", with nothing to disambiguate if a
// second .quire file ever ends up beside the first. The folder's own name
// carries the title.
inline constexpr const char* kProjectFileName  = "project.quire";
inline constexpr const char* kSignaturesFolder = "signatures";
// Kept for the file chooser's filter and for a suggested folder name.
inline constexpr const char* kProjectExtension = ".quire";

struct ProjectLayout {
    std::string folder;
    std::string project_file;    // folder/project.quire
    std::string manuscript;      // folder/<source_pdf>
    std::string signatures_dir;  // folder/signatures
    std::string run_file;        // folder/run.json -- the print run (s010, core/PrintRun)
};
ProjectLayout layout_for(const std::string& folder, const Project&);

// `book` + signature 7 of 13 -> "book-sig07.pdf". Width follows the count, so a
// 13-signature book sorts correctly in a file manager and a 100-signature one
// still would.
//
// It lives in CORE rather than beside the exporter because two things need it
// and they must not disagree: the exporter writes these names, and the audit
// below looks for them. One list, two consumers -- the same paradigm as the
// shortcut registry, for the same reason.
std::string signature_filename(const std::string& basename,
                               int signature_number, int signature_count);

// ── Making one ───────────────────────────────────────────────────────────────
// Creates the folder, COPIES the manuscript into it under its own name, fills
// in `source_pdf` and `source_origin`, and writes the record. The project is
// modified in place because two of its fields are outcomes of the copy rather
// than inputs to it.
//
// Refuses if the folder already holds a project, rather than merging into it:
// silently adopting an existing folder is how one book's signatures end up in
// another book's archive.
// `source_pdf_path` MAY BE EMPTY (s008), and that is Scott's New Project: name
// a folder, get the structure, put the book in later. The record is written
// with `source_pdf` empty, which `resolve_source` reports as `Unset` -- a
// project waiting for its manuscript, not a broken one.
bool create_project(const std::string& folder, Project&,
                    const std::string& source_pdf_path, std::string& error);

// Put a manuscript into a project folder that has none yet, or replace the one
// it has. Copies the file in, fills `source_pdf` / `source_origin` / `basename`,
// and leaves WRITING THE RECORD to the caller -- because the caller is about to
// save the rest of the settings in the same act and two writes would be one
// too many. Split out of create_project at s008, when Save Project gained the
// job of adopting a manuscript into an empty project: the copy is the step that
// makes the folder self-contained, so it exists once and both paths call it.
bool adopt_manuscript(const std::string& folder, Project&,
                      const std::string& source_pdf_path, std::string& error);

// Reads `folder/project.quire`. The counterpart to create_project, so callers
// never spell the layout themselves.
bool open_project(const std::string& folder, Project& out, std::string& error);

// ── What is actually in the folder ───────────────────────────────────────────
// Report, don't correct: nothing here repairs anything, and the two kinds of
// absence are kept apart. A missing manuscript means the archive cannot rebuild
// the book. Missing signature PDFs mean it has not been printed yet -- an
// ordinary state for a project Scott is still planning, and not a fault.
struct ProjectAudit {
    bool folder_exists       = false;
    bool project_file_exists = false;

    SourceState manuscript = SourceState::Missing;
    std::string manuscript_path;

    int              signatures_expected = 0;
    int              signatures_present  = 0;
    std::vector<int> signatures_missing;   // 1-based gathering numbers

    // Rebuildable from this folder alone. Deliberately does NOT require the
    // signature PDFs: those are output, and the record plus the pages is the
    // whole input to impose().
    bool rebuildable() const {
        return folder_exists && project_file_exists &&
               (manuscript == SourceState::Found ||
                manuscript == SourceState::Relocated);
    }
    bool printed() const {
        return signatures_expected > 0 &&
               signatures_present == signatures_expected;
    }
    // "complete -- 13 of 13 signatures printed"
    std::string line() const;
};

ProjectAudit audit_project(const std::string& folder, const Project&);
// `encode_project` never fails. `decode_project` fails LOUDLY -- see the header
// note on why this pump does not fall back the way `core/Profiles` does.
std::string encode_project(const Project&);
bool decode_project(const std::string& json, Project& out, std::string& error);

// The record alone, by explicit path. `create_project` / `open_project` are
// what callers normally want; these are underneath them, and are what the
// selftest can exercise without a folder.
bool save_project(const std::string& file, const Project&, std::string& error);
bool load_project(const std::string& file, Project& out, std::string& error);

}  // namespace quire::core
