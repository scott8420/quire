#include "export/SignatureExport.hpp"

// qpdf 11 warns unless a translation unit declares which era of its smart
// pointer API it wants. 4 = the modern one, no legacy PointerHolder anywhere.
// It must precede the first qpdf include, which is why it sits here and not in
// CMake: a define this local belongs next to the includes it governs.
#define POINTERHOLDER_TRANSITION 4

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>

namespace quire::exporter {
namespace {

namespace fs = std::filesystem;

// ── Numbers, as PDF spells them ──────────────────────────────────────────────
// PDF has no exponent notation, so `1e-05` from the default ostream formatting
// would be a syntax error in a content stream -- a corrupt file from a number
// that was merely small. Fixed notation, then trimmed, is the whole fix.
std::string fmt_num(double v) {
    if (std::fabs(v) < 1e-9) return "0";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.5f", v);
    std::string s(buf);
    const auto dot = s.find('.');
    if (dot != std::string::npos) {
        s.erase(s.find_last_not_of('0') + 1);
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s.empty() || s == "-0") return "0";
    return s;
}

// The six numbers, as a `cm`. This is the seam made literal: what the core
// computed, written to the page, in the core's own order. PDF's [a b c d e f]
// and Cairo's (xx, yx, xy, yy, x0, y0) are the same six in the same order,
// which is why `Matrix2D` is shaped the way it is.
std::string cm_operator(const core::Matrix2D& m) {
    std::string s;
    s += fmt_num(m.a); s += ' ';
    s += fmt_num(m.b); s += ' ';
    s += fmt_num(m.c); s += ' ';
    s += fmt_num(m.d); s += ' ';
    s += fmt_num(m.e); s += ' ';
    s += fmt_num(m.f); s += " cm\n";
    return s;
}

// A form XObject's /BBox need not sit at the origin -- a source page whose
// MediaBox starts at (20, 30) produces a form whose content lives there too.
// Placing it with the raw placement matrix would carry that offset onto the
// sheet, off by however far the typesetter's box happened to start from zero.
// So the box's lower-left is subtracted first: the placement says where the
// PAGE goes, not where the page's coordinate system happens to begin.
void bbox_of(QPDFObjectHandle form, double& llx, double& lly,
             double& width, double& height) {
    llx = lly = 0.0;
    width = height = 0.0;
    // A form XObject is a STREAM, and a stream's keys live in its dictionary.
    // `getKey()` straight off the handle returns null and warns -- which is how
    // this was caught: sixteen warnings on the first real export, and a bbox
    // silently reading (0,0) that happened to be right for this fixture and
    // would not have been for a page whose box starts anywhere else.
    QPDFObjectHandle bbox = form.getDict().getKey("/BBox");
    if (!bbox.isArray() || bbox.getArrayNItems() != 4) return;
    const auto r = bbox.getArrayAsRectangle();
    llx    = std::min(r.llx, r.urx);
    lly    = std::min(r.lly, r.ury);
    width  = std::fabs(r.urx - r.llx);
    height = std::fabs(r.ury - r.lly);
}

bool nearly(double a, double b) { return std::fabs(a - b) < 0.5; }

}  // namespace

std::string ExportResult::summary() const {
    std::ostringstream o;
    o << file_count() << (file_count() == 1 ? " signature, " : " signatures, ")
      << total_sides << (total_sides == 1 ? " side" : " sides");
    if (total_blanks > 0)
        o << ", " << total_blanks << (total_blanks == 1 ? " blank" : " blanks");
    return o.str();
}

ExportResult export_signatures(const core::ImposedBook& book,
                               const ExportOptions& opt) {
    ExportResult res;

    if (book.empty()) {
        res.error = "nothing to export -- the book has no imposed sheets";
        return res;
    }
    if (opt.source_pdf.empty()) {
        res.error = "no source PDF to copy pages from";
        return res;
    }
    if (opt.out_dir.empty()) {
        res.error = "no output folder";
        return res;
    }

    // ── Open the source ──────────────────────────────────────────────────────
    QPDF in;
    try {
        in.processFile(opt.source_pdf.c_str());
    } catch (const std::exception& e) {
        res.error = std::string("cannot read the source PDF: ") + e.what();
        return res;
    }

    QPDFPageDocumentHelper in_pages(in);
    std::vector<QPDFPageObjectHelper> pages = in_pages.getAllPages();
    const int npages = static_cast<int>(pages.size());
    if (npages == 0) {
        res.error = "the source PDF has no pages";
        return res;
    }

    // ── Which sides are we writing ───────────────────────────────────────────
    std::vector<const core::ImposedSheet*> wanted;
    for (const auto& s : book.sheets)
        if (opt.signature_index < 0 || s.signature_index == opt.signature_index)
            wanted.push_back(&s);
    if (wanted.empty()) {
        res.error = "no such signature in this book";
        return res;
    }

    // ── PRE-FLIGHT ───────────────────────────────────────────────────────────
    // Before a single file is opened. A plan that references pages the
    // manuscript does not have is a disagreement, not a blank: emitting the
    // blank would produce a folder that looks like a finished run and is short
    // the text. Refuse, and name the page.
    //
    // The page NAMED is the lowest one missing, not the first one met. Sheets
    // are walked in fold order, so the first out-of-range slot on sheet 0 of a
    // 32pp gathering is page 32 -- true, and useless. "Page 21" is where the
    // manuscript actually stops, which is the number Scott would go looking at.
    {
        int lowest_missing = 0;
        for (const auto* s : wanted) {
            for (const core::Placement* p : {&s->left, &s->right}) {
                if (p->padding) continue;
                if (p->page < 1 || p->page > npages)
                    if (lowest_missing == 0 || p->page < lowest_missing)
                        lowest_missing = p->page;
            }
        }
        if (lowest_missing != 0) {
            res.error = "the plan references page " + std::to_string(lowest_missing)
                      + ", but the source PDF has " + std::to_string(npages)
                      + " pages";
            return res;
        }
    }

    std::error_code ec;
    fs::create_directories(opt.out_dir, ec);
    if (!fs::is_directory(opt.out_dir)) {
        res.error = "cannot create the output folder: " + opt.out_dir;
        return res;
    }

    // ── The source box, measured rather than assumed ─────────────────────────
    // Evidence for the report line. `impose()` was handed a page size by the
    // caller; this is what the file actually carries.
    {
        bool first = true;
        for (auto& ph : pages) {
            const auto r = ph.getTrimBox(false).getArrayAsRectangle();
            const double w = std::fabs(r.urx - r.llx);
            const double h = std::fabs(r.ury - r.lly);
            if (first) {
                res.source_width_pt  = w;
                res.source_height_pt = h;
                first = false;
            } else if (!nearly(w, res.source_width_pt) ||
                       !nearly(h, res.source_height_pt)) {
                res.source_box_varies = true;
            }
        }
    }

    const int sig_count = [&] {
        int hi = 0;
        for (const auto& s : book.sheets) hi = std::max(hi, s.signature_index + 1);
        return hi;
    }();

    // ── Group the sides by gathering, keeping feed order ─────────────────────
    std::vector<int> order;                 // signature indices, first-seen order
    std::map<int, std::vector<const core::ImposedSheet*>> by_sig;
    for (const auto* s : wanted) {
        if (by_sig.find(s->signature_index) == by_sig.end())
            order.push_back(s->signature_index);
        by_sig[s->signature_index].push_back(s);
    }

    for (int sig : order) {
        const auto& sides = by_sig[sig];
        SignatureFile out_file;
        out_file.signature_index  = sig;
        out_file.signature_number = sig + 1;
        out_file.path = (fs::path(opt.out_dir) /
                         core::signature_filename(opt.basename, sig + 1, sig_count)).string();

        if (!opt.overwrite && fs::exists(out_file.path)) {
            res.error = "refusing to overwrite " + out_file.path;
            return res;
        }

        QPDF out;
        out.emptyPDF();

        try {
            for (const auto* s : sides) {
                QPDFObjectHandle xobjects = QPDFObjectHandle::newDictionary();
                std::string content;
                int slot = 0;

                for (const core::Placement* p : {&s->left, &s->right}) {
                    ++slot;
                    if (p->padding) { ++out_file.blanks; continue; }

                    // Wrap the source page. Structural: its own content stream
                    // and its own resources, referenced, never re-rendered.
                    QPDFObjectHandle form =
                        out.copyForeignObject(
                            pages[static_cast<size_t>(p->page - 1)]
                                .getFormXObjectForPage());

                    double llx, lly, fw, fh;
                    bbox_of(form, llx, lly, fw, fh);

                    // Placement, corrected for where the page's own box begins,
                    // then the press pre-rotation on top. `then()` reads in the
                    // order the transforms happen and PDF concatenates the same
                    // way, so this composes to exactly one `cm`.
                    const core::Matrix2D place =
                        core::Matrix2D::translation(p->x_pt - llx, p->y_pt - lly);
                    const core::Matrix2D full = place.then(s->press_matrix);

                    const std::string name = "/Fx" + std::to_string(slot);
                    xobjects.replaceKey(name, form);

                    content += "q\n";
                    content += cm_operator(full);
                    content += name + " Do\nQ\n";
                    ++out_file.placed;
                }

                // s010 3b: the collating mark, over the pages, under the same
                // press matrix -- the one ink that is not a page (ARCHITECTURE).
                if (s->has_mark) {
                    const core::CollatingMark& m = s->mark;
                    content += "q\n";
                    content += cm_operator(s->press_matrix);
                    content += fmt_num(1.0 - m.gray) + " g\n";
                    content += fmt_num(m.x_pt) + " " + fmt_num(m.y_pt) + " " +
                               fmt_num(m.w_pt) + " " + fmt_num(m.h_pt) + " re f\n";
                    content += "1 G " + fmt_num(m.stroke_pt) + " w 1 J 1 j\n";
                    for (const auto& pl : m.strokes) {
                        for (size_t i = 0; i < pl.size(); ++i)
                            content += fmt_num(pl[i].first) + " " + fmt_num(pl[i].second) +
                                       (i == 0 ? " m\n" : " l\n");
                        content += "S\n";
                    }
                    content += "Q\n";
                }

                QPDFObjectHandle resources = QPDFObjectHandle::newDictionary();
                resources.replaceKey("/XObject", xobjects);

                QPDFObjectHandle page = QPDFObjectHandle::newDictionary();
                page.replaceKey("/Type", QPDFObjectHandle::newName("/Page"));
                page.replaceKey("/MediaBox",
                                QPDFObjectHandle::newFromRectangle(
                                    QPDFObjectHandle::Rectangle(
                                        0.0, 0.0, s->width_pt, s->height_pt)));
                page.replaceKey("/Resources", resources);
                page.replaceKey("/Contents",
                                QPDFObjectHandle::newStream(&out, content));

                out.addPage(out.makeIndirectObject(page), false);

                ++out_file.sides;
                if (s->pre_rotated) ++out_file.turned;
            }

            QPDFWriter w(out, out_file.path.c_str());
            w.setStaticID(true);        // byte-identical reruns; a diff means a change
            w.setStreamDataMode(qpdf_s_compress);
            w.write();
        } catch (const std::exception& e) {
            res.error = "failed writing " + out_file.path + ": " + e.what();
            return res;
        }

        res.total_sides  += out_file.sides;
        res.total_placed += out_file.placed;
        res.total_blanks += out_file.blanks;
        res.files.push_back(out_file);
    }

    res.ok = true;
    return res;
}

}  // namespace quire::exporter
