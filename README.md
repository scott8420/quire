# Quire

Imposition and press-run control for hand bookbinding. gtkmm 4 / C++.

A *quire* is a set of sheets folded together and nested — the unit you sew as
one. Classically four sheets, eight leaves, sixteen pages, which is the common
signature size. The name is what the app makes.

## What it's for

Take a finished PDF and get it onto paper as foldable, sewable signatures, on a
laser printer that doesn't register perfectly and doesn't like large jobs:

- **Impose** the text block into signatures, with per-sheet creep compensation.
- **Plan** the signature sizes so padding blanks land at the back of the book
  and never mid-text, honouring the binding method's minimum sig size.
- **Calibrate** duplex registration once per press, and keep it in a profile.
- **Export** each signature as its own PDF, so a jam costs one gathering and not
  the whole book.
- **Run** the job through CUPS one signature at a time, pausing after each for
  the operator's eye.

The existing tools (`pdfbook2`, `pdfjam`, `psutils`) do the arithmetic. None of
them shows you the imposed sheet before you burn a ream, remembers your press,
or notices that sheet 40 jammed. That gap is the app.

## Status

**s005 — the imposed sheet view (requirement 3).** The other half of s004, and
the first surface that shows you the paper rather than the book. `ImposedView`
draws one side of one sheet: the sheet outline, the fold down the middle, and
both source pages rendered through `PdfDoc` at the placements `core/Imposition`
computed. It reads `Placement::matrix()` and composes it with **one** flip —
paper space counts y up from the sheet's lower-left because it is PDF space, and
Cairo counts y down. No placement arithmetic lives on the view side; that is the
s004 gate, the build graph cannot enforce this half of it, so a selftest pins the
identity the view rests on instead (the sheet flip, the placement, and poppler's
own page-origin flip compose to a pure translation — the two conventions cancel).
Padding slots draw as empty numbered rectangles, because an invented page drawn
as a gap reads as a bug. Navigation is by **signature and sheet side**, never by
page. The report line is honest: the `SheetFit` verdict, the signed
`min_gutter_pt` *with the cause named*, creep computed-vs-applied against the
threshold, and the press's duplex back turn — which says **never measured** in
those words. Alongside it, `PdfDoc::page_size_sweep`: the engine imposes the
whole book on ONE source page size, so a PDF whose pages disagree would be
imposed as though they did not, and now it says so and names the first page that
differs. `quire_selftest`: **203 pass / 0 fail**.

**s004 — the placement engine.** `core/Imposition` computes where
every page lands on every sheet: the folding arithmetic, per-sheet creep toward
the fold, the back-side registration offset, and the press's duplex turn. It
lives in `quire_core`, so it has neither qpdf nor gtkmm on its link line — which
is what makes the milestone's gate structural rather than a matter of review:
**preview and export share the math** because there is one place the math exists.
A placement is six numbers, PDF's `[a b c d e f]`, which is also `Cairo::Matrix`
in the same order, so the on-screen view and the s007 exporter read the identical
model with no translation layer to drift across. Nothing is ever scaled; a page
too big for its half of the sheet is reported, not shrunk. `quire_selftest`:
**195 pass / 0 fail**. Shipped without its view; s005 finished it.

**s003 — poppler preview and target advisor.** Open a PDF and look at it:
a fit-to-window page view, page navigation, and a linear thumbnail strip
labelled with **source** page numbers (requirements 1 and 2). Alongside it, the
**target advisor** — the solver run backwards. The solver asks "the extent is
fixed, how do we gather it"; the advisor asks the question Scott actually asks,
*given where the text falls now, which extents land clean and how far is each
from here?* poppler lives on the app's link line only, and `<poppler.h>` appears
in exactly one translation unit (`src/PdfDoc.cpp`). Alongside both, the **extent verdict**: a document is *complete* (n gatherings
all one size), *short gathering* (sums exactly, one gathering shorter -- a
legitimate book, nothing to pad), or *needs padding* (Quire must invent pages).
Three states, because a boolean folds the middle one into the bad answer.
`quire_selftest`: **154 pass / 0 fail**.

**s002 — core model and solver.** The GTK-free core is in and guarded:
`Paper` (stock, grain, caliper), `Press` (duplex offset, calibration state),
`Binding` (the constraint that decides which signature sizes exist), `Signature`
/ `SignaturePlan` (the plan is a *list*, not a size), the plan solver, and creep.
No GTK and no PDF libraries in any of it — `quire_core` has neither on its link
line, so the seam is enforced by the build graph. `quire_selftest`: **119 pass /
0 fail**. Still no imposition, no preview, no export. See `../docs/ARCHITECTURE.md`
for the design and `../docs/HANDOFF.md` for where the work stands.

**s001 — skeleton.** The Cairn spine, reskinned as Quire: builds, runs, About
window opens from the headerbar logo and the menu, selftest green.

## Build & run

```
./build.sh
./build/quire_selftest     # exercises the GTK-free core, headless
./build/quire
```

Deps (Fedora): `gtkmm4.0-devel spdlog-devel poppler-glib-devel cmake gcc-c++`.
Coming in later sessions: `qpdf-devel cups-devel`.

## Placeholder logo

`resources/icons/scalable/apps/quire-logo-symbolic.svg` is a stand-in. The
filename, the gresource entry and the `set_icon_name("quire-logo-symbolic")`
calls in `Shell_zones.cpp` and `AboutWindow.cpp` are the contract — swap the
file contents and nothing else moves.

## App id

`io.github.scott8420.Quire`, inherited from the spine. It appears in three places
that must move together: `App::App()`, the `add_resource_path` call in
`App::on_activate`, and the `<gresource prefix=...>` in
`resources/quire.gresource.xml`. Change it when the repo has a real home.
