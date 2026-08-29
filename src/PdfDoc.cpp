#include "PdfDoc.hpp"
#include "Log.hpp"

#include <poppler.h>          // the one place in the project. See PdfDoc.hpp.

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace quire {

namespace {

// poppler takes a URI, not a path. g_filename_to_uri handles the escaping that
// a hand-rolled "file://" + path gets wrong the first time Scott opens
// something from a folder with a space in it.
std::string path_to_uri(const std::string& path, std::string& error) {
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(path, ec);
    const std::string p = ec ? path : abs.string();

    GError* gerr = nullptr;
    char* uri = g_filename_to_uri(p.c_str(), nullptr, &gerr);
    if (!uri) {
        error = gerr ? gerr->message : "cannot form a URI for this path";
        if (gerr) g_error_free(gerr);
        return {};
    }
    std::string out(uri);
    g_free(uri);
    return out;
}

}  // namespace

PdfDoc::~PdfDoc() { close(); }

void PdfDoc::close() {
    if (m_doc) g_object_unref(m_doc);
    m_doc   = nullptr;
    m_pages = 0;
    m_path.clear();
    m_filename.clear();
}

bool PdfDoc::open(const std::string& path, std::string& error) {
    error.clear();

    // Close FIRST. A failed open must not leave the previous document on
    // screen looking like the one that failed to load.
    close();

    const std::string uri = path_to_uri(path, error);
    if (uri.empty()) return false;

    GError* gerr = nullptr;
    PopplerDocument* doc = poppler_document_new_from_file(uri.c_str(), nullptr, &gerr);
    if (!doc) {
        error = gerr ? gerr->message : "poppler could not open this file";
        if (gerr) g_error_free(gerr);
        if (auto lg = log::get(log::Area::Pdf)) lg->warn("open '{}': {}", path, error);
        return false;
    }

    const int n = poppler_document_get_n_pages(doc);
    if (n <= 0) {
        g_object_unref(doc);
        error = "the file opened but reports no pages";
        if (auto lg = log::get(log::Area::Pdf)) lg->warn("open '{}': {}", path, error);
        return false;
    }

    m_doc   = doc;
    m_pages = n;
    m_path  = path;
    m_filename = std::filesystem::path(path).filename().string();

    if (auto lg = log::get(log::Area::Pdf)) {
        double w = 0, h = 0;
        page_size(1, w, h);
        // Both the extent and the trim, because those are the two numbers that
        // decide everything downstream -- the extent picks the signature plan,
        // the trim decides what fits on the sheet.
        lg->info("open '{}': {} page(s), page 1 is {:.1f} x {:.1f} pt",
                 m_filename, m_pages, w, h);
    }
    return true;
}

bool PdfDoc::page_size(int page, double& width_pt, double& height_pt) const {
    width_pt = height_pt = 0.0;
    if (!m_doc || page < 1 || page > m_pages) return false;
    PopplerPage* p = poppler_document_get_page(m_doc, page - 1);   // the one -1
    if (!p) return false;
    poppler_page_get_size(p, &width_pt, &height_pt);
    g_object_unref(p);
    return true;
}

const char* source_sizes_name(PdfDoc::SourceSizes s) {
    switch (s) {
        case PdfDoc::SourceSizes::NoDocument: return "no document";
        case PdfDoc::SourceSizes::Uniform:    return "all pages the same size";
        case PdfDoc::SourceSizes::Mixed:      break;
    }
    return "pages differ in size";
}

PdfDoc::SourceSizes PdfDoc::page_size_sweep(double& width_pt, double& height_pt,
                                            int& first_odd_page) const {
    width_pt = height_pt = 0.0;
    first_odd_page = 0;
    if (!m_doc || m_pages < 1) return SourceSizes::NoDocument;

    // Half a point. Below that the imposition is unchanged -- a page 0.3pt
    // narrower lands 0.15pt off centre, which is a hundredth of the hairline
    // the trim knife leaves -- and PDFs written by different tools routinely
    // disagree in the last decimal about the same nominal box. Above it, the
    // difference is real and Scott should hear about it.
    constexpr double kEpsPt = 0.5;

    if (!page_size(1, width_pt, height_pt)) return SourceSizes::NoDocument;

    for (int p = 2; p <= m_pages; ++p) {
        double w = 0, h = 0;
        if (!page_size(p, w, h)) continue;   // unreadable page is not a size claim
        if (std::abs(w - width_pt) > kEpsPt || std::abs(h - height_pt) > kEpsPt) {
            first_odd_page = p;
            return SourceSizes::Mixed;
        }
    }
    return SourceSizes::Uniform;
}

bool PdfDoc::render(int page, const Cairo::RefPtr<Cairo::Context>& cr,
                    double scale) const {
    if (!m_doc || !cr || page < 1 || page > m_pages) return false;
    if (!(scale > 0.0)) return false;

    PopplerPage* p = poppler_document_get_page(m_doc, page - 1);   // and the other
    if (!p) return false;

    double w = 0, h = 0;
    poppler_page_get_size(p, &w, &h);

    cr->save();
    cr->scale(scale, scale);

    // The paper. Always white, never the theme's background: this is a preview
    // of a physical sheet, and the sheet does not go dark because the desktop
    // did. (The app follows the desktop's light/dark preference everywhere
    // else -- see Appearance.hpp -- and this is the deliberate exception.)
    cr->set_source_rgb(1.0, 1.0, 1.0);
    cr->rectangle(0.0, 0.0, w, h);
    cr->fill();

    poppler_page_render(p, cr->cobj());
    cr->restore();

    g_object_unref(p);
    return true;
}

Cairo::RefPtr<Cairo::ImageSurface> PdfDoc::render_to_surface(
    int page, int target_height_px) const {
    if (!m_doc || page < 1 || page > m_pages || target_height_px <= 0) return {};

    double w = 0, h = 0;
    if (!page_size(page, w, h) || !(h > 0.0) || !(w > 0.0)) return {};

    const double scale = static_cast<double>(target_height_px) / h;
    const int surf_w = std::max(1, static_cast<int>(std::lround(w * scale)));
    const int surf_h = std::max(1, target_height_px);

    auto surface = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32,
                                               surf_w, surf_h);
    auto cr = Cairo::Context::create(surface);
    if (!render(page, cr, scale)) return {};
    surface->flush();
    return surface;
}

}  // namespace quire
