#include "CalSheetWriter.hpp"

#include <cairomm/context.h>
#include <cairomm/surface.h>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace quire::calsheet {

std::string today_iso() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
    return buf;
}

bool write_pdf(const std::vector<core::CalibrationDrawing>& sides,
               const std::string& path, std::string& error, double press_scale,
               core::DuplexOffset front_shift, core::DuplexOffset back_shift) {
    error.clear();
    if (sides.empty()) {
        error = "nothing to draw: no sides given";
        return false;
    }
    const auto& first = sides.front();
    for (const auto& d : sides) {
        if (std::abs(d.sheet_w_pt - first.sheet_w_pt) > 1e-9 ||
            std::abs(d.sheet_h_pt - first.sheet_h_pt) > 1e-9) {
            error = "the sides are not the same size";
            return false;
        }
    }
    const auto& d = first;
    if (d.empty() || d.sheet_w_pt <= 0.0 || d.sheet_h_pt <= 0.0) {
        // A refusal, not a fault. A spec with no sheet size has nothing to
        // print, and a blank page in the out tray would be the wrong way to
        // say so -- the same reason build_calibration_sheet returns empty
        // rather than a degenerate rectangle of marks.
        error = "nothing to draw: the calibration sheet has no size";
        return false;
    }
    if (path.empty()) {
        error = "no output path";
        return false;
    }

    // Paper space counts y up; Cairo counts it down. One function, applied
    // where a y is emitted -- see the header for why this is not a matrix.
    const auto flip = [&](double y) { return d.sheet_h_pt - y; };

    try {
        auto surface = Cairo::PdfSurface::create(path, d.sheet_w_pt, d.sheet_h_pt);
        auto cr      = Cairo::Context::create(surface);

        for (const auto& page : sides) {
            // s009: a check sheet's correction, about the sheet centre. One
            // transform on the context for the whole page: a uniform scale
            // does not mirror, so the text exemption the flip needed (header)
            // does not apply here, and the y-flip is about the same centre.
            cr->save();
            // The shift is applied AFTER the scale (paper space: scale about the
            // centre, then move), so in Cairo's call order it comes first. y is
            // negated: paper space counts up, Cairo down.
            const auto& sh = page.side == core::SheetSide::Back ? back_shift : front_shift;
            if (!sh.is_zero()) cr->translate(sh.dx_pt, -sh.dy_pt);
            if (press_scale != 1.0) {
                cr->translate(d.sheet_w_pt / 2.0, d.sheet_h_pt / 2.0);
                cr->scale(press_scale, press_scale);
                cr->translate(-d.sheet_w_pt / 2.0, -d.sheet_h_pt / 2.0);
            }
            // No background is painted. The page is white because paper is
            // white, and a filled rectangle would be an image the size of the
            // sheet for a press to lay down for no reason.
            cr->set_source_rgb(0.0, 0.0, 0.0);

            // BUTT caps. On an instrument a tick's drawn length is its length:
            // a round or square cap adds half the line weight at each end,
            // which is small and is exactly the sort of small that a 1/16 inch
            // scale is built to notice.
            cr->set_line_cap(Cairo::Context::LineCap::BUTT);

            for (const auto& g : page.all_segments()) {
                cr->set_line_width(g.weight_pt);
                cr->move_to(g.x0, flip(g.y0));
                cr->line_to(g.x1, flip(g.y1));
                cr->stroke();
            }

            // ── The text block ──────────────────────────────────────────────
            // The core reserved a column and could not measure a string.
            // Measure every line, take the worst ratio, scale the whole block
            // by it: the sizes carry a hierarchy and per-line fitting would
            // flatten it. Per SIDE, because the two sides carry different
            // prose and a factor computed on one could overflow the other.
            cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL,
                                 Cairo::ToyFontFace::Weight::NORMAL);

            const double column =
                page.text_column_right_pt - page.text_column_left_pt;
            double scale = 1.0;
            if (column > 0.0) {
                for (const auto& t : page.text) {
                    // Only lines the core placed IN the column get a vote on
                    // the shrink factor. A gauge caption sits outside it, and
                    // fitting the block to a caption would shrink the prose to
                    // solve a problem the prose does not have.
                    if (!t.in_column) continue;
                    if (t.text.empty() || t.size_pt <= 0.0) continue;
                    cr->set_font_size(t.size_pt);
                    Cairo::TextExtents ext;
                    cr->get_text_extents(t.text, ext);
                    if (ext.x_advance > 0.0)
                        scale = std::min(scale, column / ext.x_advance);
                }
            }

            for (const auto& t : page.text) {
                if (t.text.empty()) continue;
                cr->set_font_size(t.size_pt * scale);
                cr->move_to(t.x, flip(t.y));
                cr->show_text(t.text);
            }

            cr->restore();
            cr->show_page();
        }
        surface->finish();
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    return true;
}

}  // namespace quire::calsheet
