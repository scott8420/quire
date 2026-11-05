#include "ImposedView.hpp"
#include "PdfDoc.hpp"
#include "Registry.hpp"

#include <cairomm/matrix.h>
#include <pangomm/fontdescription.h>
#include <pangomm/layout.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace quire {

namespace {
// Breathing room around the sheet, device px. Same reasoning and same number as
// PageView: enough that the sheet edge reads as an edge and not as the widget's
// own frame.
constexpr int kMargin = 20;

// How far in from the page box's fore-edge bottom corner the number chip is
// anchored, in POINTS of paper space. The fore edge and not the spine, so the
// chip never sits over the gutter -- which on Scott's stock is the part of the
// sheet worth looking at, because that is where a crept page crosses the fold.
constexpr double kChipInsetPt = 9.0;
}  // namespace

ImposedView::ImposedView(const char* name) {
    set_name(name);
    registry::add(name, this);     // carries logic, so it registers itself
    set_hexpand(true);
    set_vexpand(true);
    set_draw_func(sigc::mem_fun(*this, &ImposedView::on_draw));
}

ImposedView::~ImposedView() { registry::remove(this); }

void ImposedView::set_document(const PdfDoc* doc) {
    m_doc = doc;
    queue_draw();
}

void ImposedView::set_book(const core::ImposedBook* book) {
    m_book = book;
    m_side = 0;
    queue_draw();
}

void ImposedView::set_trim(double waste_pt) {
    m_waste_pt = waste_pt;
    queue_draw();
}

void ImposedView::set_side(int side_index) {
    const int last = (m_book && !m_book->empty()) ? m_book->side_count() - 1 : 0;
    const int clamped = std::clamp(side_index, 0, std::max(0, last));
    if (clamped == m_side) return;
    m_side = clamped;
    queue_draw();
}

void ImposedView::draw_slot(const Cairo::RefPtr<Cairo::Context>& cr,
                            const core::Placement& p, bool is_left,
                            double& chip_x, double& chip_y) {
    // EVERY number below comes out of the core's matrix. The view reads it; it
    // does not recompute it, and it does not adjust it.
    const core::Matrix2D m = p.matrix();

    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    m.apply(0.0, 0.0, x0, y0);
    m.apply(p.width_pt, p.height_pt, x1, y1);

    const double ax = is_left ? kChipInsetPt : p.width_pt - kChipInsetPt;
    m.apply(ax, kChipInsetPt, chip_x, chip_y);
    cr->user_to_device(chip_x, chip_y);   // the flip, applied -- never re-derived

    // One device pixel, expressed in whatever user units the CTM currently is.
    double hair = 1.0, hair_y = 1.0;
    cr->device_to_user_distance(hair, hair_y);
    hair = std::abs(hair);

    // A slot with no ink behind it: either a page Quire invented, or a page the
    // open document does not have. Same thing to DRAW -- an empty numbered
    // rectangle -- because absence is what makes an invention look like a bug.
    const bool blank = p.padding || !m_doc || !m_doc->is_open() ||
                       p.page < 1 || p.page > m_doc->pages();

    if (blank) {
        cr->save();
        cr->set_source_rgba(0.0, 0.0, 0.0, 0.055);
        cr->rectangle(x0, y0, x1 - x0, y1 - y0);
        cr->fill();
        cr->set_source_rgba(0.0, 0.0, 0.0, 0.40);
        cr->set_line_width(hair);
        cr->set_dash(std::vector<double>{5.0, 4.0}, 0.0);
        cr->rectangle(x0, y0, x1 - x0, y1 - y0);
        cr->stroke();
        cr->restore();
        return;
    }

    cr->save();
    // The core's six numbers, handed to Cairo in the order Cairo takes them --
    // which is the order PDF takes them, which is why a Placement is six
    // numbers and not a struct of named offsets.
    cr->transform(Cairo::Matrix(m.a, m.b, m.c, m.d, m.e, m.f));
    // Now in the source page's own PDF box, y up from its lower-left. poppler
    // renders from the page's TOP-left with y down, so this converts the one to
    // the other: the same convention flip as the sheet's, one level down, and
    // it cancels against it (ImposedView.hpp).
    cr->translate(0.0, p.height_pt);
    cr->scale(1.0, -1.0);
    m_doc->render(p.page, cr, 1.0);   // fills white paper, then the ink
    cr->restore();

    // The trim edge, stroked from the same matrix that placed the ink. If the
    // outline and the ink ever disagreed it would be because the view had
    // started computing something, which is the failure this milestone is
    // guarding against -- so they are drawn from one source.
    cr->save();
    cr->set_source_rgba(0.0, 0.0, 0.0, 0.45);
    cr->set_line_width(hair);
    cr->rectangle(x0, y0, x1 - x0, y1 - y0);
    cr->stroke();
    cr->restore();
}

void ImposedView::on_draw(const Cairo::RefPtr<Cairo::Context>& cr,
                          int width, int height) {
    if (!m_book || m_book->empty()) return;   // empty state is the Shell's label

    const int idx = std::clamp(m_side, 0, m_book->side_count() - 1);
    const core::ImposedSheet& sh = m_book->sheets[static_cast<std::size_t>(idx)];
    if (!(sh.width_pt > 0.0) || !(sh.height_pt > 0.0)) return;

    // Fit, never fill -- the whole sheet has to be visible or this view is
    // answering a different question than the one Scott asked it.
    const double avail_w = std::max(1, width  - 2 * kMargin);
    const double avail_h = std::max(1, height - 2 * kMargin);
    const double scale   = std::min(avail_w / sh.width_pt, avail_h / sh.height_pt);
    if (!(scale > 0.0)) return;

    const double draw_w = sh.width_pt  * scale;
    const double draw_h = sh.height_pt * scale;
    const double ox = (width  - draw_w) / 2.0;
    const double oy = (height - draw_h) / 2.0;

    double chip_lx = 0, chip_ly = 0, chip_rx = 0, chip_ry = 0;
    double fold_x = 0, fold_y = 0;

    cr->save();
    cr->translate(ox, oy);
    cr->scale(scale, scale);
    // ── THE FLIP ────────────────────────────────────────────────────────────
    // Paper space counts y UP from the sheet's lower-left, because paper space
    // is PDF space. Cairo counts y down from the top. This is the ONE transform
    // this view computes for itself; everything below it is in paper space,
    // points, and comes from the core.
    cr->translate(0.0, sh.height_pt);
    cr->scale(1.0, -1.0);

    double hair = 1.0, hair_y = 1.0;
    cr->device_to_user_distance(hair, hair_y);
    hair = std::abs(hair);

    // The sheet. Always white, never the theme background -- this is a preview
    // of a physical sheet, and the sheet does not go dark because the desktop
    // did. (Same deliberate exception as PdfDoc::render.)
    cr->set_source_rgb(1.0, 1.0, 1.0);
    cr->rectangle(0.0, 0.0, sh.width_pt, sh.height_pt);
    cr->fill();

    draw_slot(cr, sh.left,  /*is_left=*/true,  chip_lx, chip_ly);
    draw_slot(cr, sh.right, /*is_left=*/false, chip_rx, chip_ry);

    // s010 3b: the collating mark. Ink, not furniture -- it goes on the paper,
    // so the preview draws it, from the same rectangle and strokes.
    if (sh.has_mark) {
        const auto& m = sh.mark;
        cr->save();
        const double v = 1.0 - m.gray;
        cr->set_source_rgb(v, v, v);
        cr->rectangle(m.x_pt, m.y_pt, m.w_pt, m.h_pt);
        cr->fill();
        cr->set_source_rgb(1.0, 1.0, 1.0);
        cr->set_line_width(m.stroke_pt);
        cr->set_line_cap(Cairo::Context::LineCap::ROUND);
        cr->set_line_join(Cairo::Context::LineJoin::ROUND);
        for (const auto& pl : m.strokes) {
            for (size_t i = 0; i < pl.size(); ++i)
                (i == 0 ? cr->move_to(pl[i].first, pl[i].second)
                        : cr->line_to(pl[i].first, pl[i].second));
            cr->stroke();
        }
        cr->restore();
    }

    // The sheet edge.
    cr->set_source_rgba(0.0, 0.0, 0.0, 0.70);
    cr->set_line_width(hair);
    cr->rectangle(hair / 2.0, hair / 2.0,
                  sh.width_pt - hair, sh.height_pt - hair);
    cr->stroke();

    // s011: the trim. Screen furniture, NOT ink: the exporter never sees it
    // (nothing prints in the waste, and a printed trim line spends the binder's
    // slop). The waste is veiled, the trimmed page outlined, so ink that runs
    // into the waste shows as ink under the veil.
    if (m_waste_pt > 0.0) {
        core::TrimRect l, r;
        bool ok = false;
        core::trim_rects(sh, m_waste_pt, l, r, ok);
        if (ok) {
            cr->save();
            cr->set_fill_rule(Cairo::Context::FillRule::EVEN_ODD);
            cr->rectangle(0.0, 0.0, sh.width_pt, sh.height_pt);
            cr->rectangle(l.x_pt, l.y_pt, l.w_pt, l.h_pt);
            cr->rectangle(r.x_pt, r.y_pt, r.w_pt, r.h_pt);
            cr->set_source_rgba(0.25, 0.40, 0.65, 0.10);
            cr->fill();
            cr->set_source_rgba(0.25, 0.40, 0.65, 0.80);
            cr->set_line_width(hair);
            cr->set_dash(std::vector<double>{3.0, 3.0}, 0.0);
            cr->rectangle(l.x_pt, l.y_pt, l.w_pt, l.h_pt);
            cr->rectangle(r.x_pt, r.y_pt, r.w_pt, r.h_pt);
            cr->stroke();
            cr->restore();
        }
    }

    // The fold. Drawn LAST so it sits over the page boxes: when creep crosses
    // it on an exactly-filling sheet, the box outline crossing this line is the
    // whole evidence, and burying the line under the ink would hide it.
    cr->set_source_rgba(0.80, 0.20, 0.15, 0.85);
    cr->set_line_width(hair * 1.5);
    cr->set_dash(std::vector<double>{7.0, 5.0}, 0.0);
    cr->move_to(sh.fold_x_pt, 0.0);
    cr->line_to(sh.fold_x_pt, sh.height_pt);
    cr->stroke();
    cr->unset_dash();

    fold_x = sh.fold_x_pt;
    fold_y = sh.height_pt;
    cr->user_to_device(fold_x, fold_y);

    cr->restore();

    // ── Device space from here: text does not want the flip ─────────────────
    auto chip = [&](double dx, double dy, bool align_right,
                    const std::string& text, bool invented) {
        auto layout = create_pango_layout(text);
        Pango::FontDescription fd;
        fd.set_family("Sans");
        fd.set_weight(Pango::Weight::BOLD);
        fd.set_size(12 * PANGO_SCALE);
        layout->set_font_description(fd);

        int tw = 0, th = 0;
        layout->get_pixel_size(tw, th);
        const double pad = 5.0;
        const double bw  = tw + 2 * pad;
        const double bh  = th + 2 * pad;
        const double bx  = align_right ? dx - bw : dx;
        const double by  = dy - bh;      // dy is the slot's BOTTOM, device y down

        cr->rectangle(bx, by, bw, bh);
        cr->set_source_rgba(1.0, 1.0, 1.0, 0.86);
        cr->fill_preserve();
        cr->set_source_rgba(0.0, 0.0, 0.0, invented ? 0.30 : 0.45);
        cr->set_line_width(1.0);
        cr->stroke();

        cr->set_source_rgba(0.0, 0.0, 0.0, invented ? 0.55 : 0.85);
        cr->move_to(bx + pad, by + pad);
        layout->show_in_cairo_context(cr);
    };

    // The IMPOSITION's page numbers -- the source pages this side carries. They
    // disagree with the thumbnail strip's and that is the point of drawing them.
    auto slot_text = [](const core::Placement& p) {
        std::string t = std::to_string(p.page);
        if (p.padding) t += "  \u00b7  padding";
        return t;
    };
    chip(chip_lx, chip_ly, /*align_right=*/false, slot_text(sh.left),  sh.left.padding);
    chip(chip_rx, chip_ry, /*align_right=*/true,  slot_text(sh.right), sh.right.padding);

    // "fold", at the head of the fold line, so the dashed line is named rather
    // than left to be inferred.
    {
        auto layout = create_pango_layout("fold");
        Pango::FontDescription fd;
        fd.set_family("Sans");
        fd.set_size(9 * PANGO_SCALE);
        layout->set_font_description(fd);
        int tw = 0, th = 0;
        layout->get_pixel_size(tw, th);
        cr->set_source_rgba(0.80, 0.20, 0.15, 0.95);
        cr->move_to(fold_x - tw / 2.0, fold_y - th - 4.0);
        layout->show_in_cairo_context(cr);
    }
}

}  // namespace quire
