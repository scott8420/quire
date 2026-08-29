#pragma once
#include <cairomm/context.h>
#include <cairomm/surface.h>

#include <string>

// poppler's own typedef, repeated rather than included. THE POINT: this header
// is included by widgets, and nothing that includes it should acquire poppler's
// namespace. `#include <poppler.h>` appears in exactly one translation unit in
// this project -- src/PdfDoc.cpp -- and the discipline is the same one the core
// uses against gtkmm, one level down: a boundary you can grep for.
extern "C" {
typedef struct _PopplerDocument PopplerDocument;
}

// ─────────────────────────────────────────────────────────────────────────────
// PdfDoc -- an open source PDF, and the only thing in Quire that knows poppler.
//
// WHERE THIS LIVES AND WHY. Not in `quire_core`. The core is PDF-library-free
// the same way it is GTK-free -- by build graph, not by intention: poppler is
// on the app target's link line only, so a stray `#include <poppler.h>` under
// `src/core/` fails to compile rather than passing review (CMakeLists,
// docs/two-layer-seam.md). What a book IS does not depend on what rendered it.
//
// PAGE NUMBERS ARE 1-BASED HERE, always, because they are 1-based everywhere
// else in Quire: `Signature::start_page`, `SignaturePlan`, the thumbnail
// labels, and the numbers Scott reads off his own manuscript. Poppler counts
// from zero. That conversion happens in this file and nowhere else -- one
// subtraction, in one place, so no caller ever has to hold in their head which
// convention they are currently in. An off-by-one in an imposition tool is a
// misbound book, so the conversion gets a fence rather than a comment.
//
// NOT AN OWNER OF POLICY. It opens, reports a size, and renders. It does not
// cache, scale-to-fit, decide a thumbnail size, or know what a signature is.
// Those are the callers' jobs (PageView, ThumbStrip), which is what lets the
// same three methods serve a full-page view and a 96px strip without either
// one arguing with the other.
//
// NEVER REFLOW. Nothing here scales, re-margins, or re-fits page content, and
// nothing added here ever should. Scott's manuscript carries 1,520 hand-fitted
// paragraphs -- seven body styles differing only in letter-spacing, orphan and
// widow control switched off -- and a page is an inviolable rectangle because
// reflowing one destroys work that cannot be cheaply redone. `render()` scales
// the RENDERING, which is a viewport concern; it never touches the page.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire {

class PdfDoc {
public:
    PdfDoc() = default;
    ~PdfDoc();

    // Non-copyable: it owns a GObject reference. Callers hold it by pointer.
    PdfDoc(const PdfDoc&)            = delete;
    PdfDoc& operator=(const PdfDoc&) = delete;

    // Opens `path`, replacing whatever was open. On failure the document is
    // left CLOSED (not half-open) and `error` carries poppler's message --
    // there is no state in between, so a caller can't paint a corpse.
    bool open(const std::string& path, std::string& error);
    void close();

    bool is_open() const { return m_doc != nullptr; }
    int  pages()   const { return m_pages; }

    const std::string& path()     const { return m_path; }
    const std::string& filename() const { return m_filename; }

    // Page size in POINTS -- the same unit core::Paper works in, so a caller
    // can compare a source page against a sheet without a conversion.
    bool page_size(int page, double& width_pt, double& height_pt) const;

    // ── Do all the pages agree about their size? ─────────────────────────────
    //
    // THE HAZARD THIS EXISTS FOR. `core::impose` takes ONE source page size and
    // lays the whole book out on it -- it has to, because it never opens a PDF.
    // Hand it a document whose pages differ and it will impose them as though
    // they did not, silently, and the first anyone would know is a folded
    // gathering with a page sitting wrong on the sheet. The imposed view has to
    // ask for a size anyway; asking for it honestly costs a loop.
    //
    // Three states, because "nothing open" is not "one size" and neither is
    // "several" -- the same discipline as Grain::Unknown and DuplexBack::Unknown.
    // A boolean here would file "no document" under "mixed" or under "uniform",
    // and both are lies.
    enum class SourceSizes { NoDocument, Uniform, Mixed };

    // On Uniform: width/height carry the size every page shares.
    // On Mixed:   width/height carry PAGE 1's size -- the size impose() would
    //             have used -- and `first_odd_page` is the first page that
    //             disagrees with it, so a caller can NAME the offender rather
    //             than just reporting that one exists.
    // On NoDocument: all three out-params are zeroed.
    SourceSizes page_size_sweep(double& width_pt, double& height_pt,
                                int& first_odd_page) const;

    // Render `page` into `cr` at `scale`, with the page's top-left at the
    // current origin. Paints white paper first: a PDF page has no background
    // of its own, so without this a light page on a dark desktop renders as
    // dark paper with dark ink and reads as an empty document.
    bool render(int page, const Cairo::RefPtr<Cairo::Context>& cr,
                double scale) const;

    // The same render, sized to `target_height_px` and handed back as a
    // surface the caller can keep. Returns null on failure.
    Cairo::RefPtr<Cairo::ImageSurface> render_to_surface(
        int page, int target_height_px) const;

private:
    PopplerDocument* m_doc   = nullptr;
    int              m_pages = 0;
    std::string      m_path;
    std::string      m_filename;
};

const char* source_sizes_name(PdfDoc::SourceSizes);

}  // namespace quire
