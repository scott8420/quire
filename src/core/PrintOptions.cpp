#include "core/PrintOptions.hpp"

#include <cmath>
#include <cstdio>

namespace quire::core {

std::string duplex_sides(const Press& press, const Paper& paper) {
    if (!press.duplex) return "one-sided";
    // The imposed sheet is LANDSCAPE (long edge across), and the fold runs
    // parallel to the short edge for a half fold: flip on the short edge.
    // IPP names the binding edge relative to the requested (landscape)
    // orientation, which is what the GNOME dialog's "short edge" also meant
    // when Scott's test sheet came out heads-top on both sides.
    return half_fold_axis(paper) == FoldAxis::ShortEdge ? "two-sided-short-edge"
                                                        : "two-sided-long-edge";
}

std::string duplex_summary(const Press& press, const Paper& paper) {
    // Inches, to the hundredth, trailing zeros dropped: 8.5, 5.5, 8.27.
    auto in = [](double pt) {
        char t[32];
        std::snprintf(t, sizeof t, "%.2f", pt / kPtPerInch);
        std::string s = t;
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
        return s;
    };
    const double s_pt = paper.short_edge_pt(), l_pt = paper.long_edge_pt();
    const bool short_fold = half_fold_axis(paper) == FoldAxis::ShortEdge;
    // The fold runs parallel to the edge it is named for, and halves the other.
    const double fold_len = short_fold ? s_pt : l_pt;
    const double page_w   = short_fold ? l_pt / 2.0 : s_pt / 2.0;
    const double page_h   = fold_len;

    std::string flip;
    const std::string sides = duplex_sides(press, paper);
    if      (sides == "two-sided-short-edge") flip = "Duplex: short-edge flip";
    else if (sides == "two-sided-long-edge")  flip = "Duplex: long-edge flip";
    else                                      flip = "One-sided";
    return flip + " \u00b7 fold along the " + in(fold_len) + "\" side \u00b7 pages " +
           in(page_w) + " \u00d7 " + in(page_h);
}

std::vector<PrintOption> sheet_print_options(const Press& press, const Paper& paper) {
    // Media: the standard name when the stock IS a standard size -- some
    // drivers refuse or mis-tray a custom size -- and CUPS's custom-size
    // syntax (portrait, short edge first, inches) otherwise.
    const double s_in = paper.short_edge_pt() / kPtPerInch;
    const double l_in = paper.long_edge_pt() / kPtPerInch;
    auto is = [&](double a, double b) {
        return std::abs(s_in - a) < 0.01 && std::abs(l_in - b) < 0.01;
    };
    char media[64];
    if      (is(8.5, 11.0))           std::snprintf(media, sizeof media, "Letter");
    else if (is(8.5, 14.0))           std::snprintf(media, sizeof media, "Legal");
    else if (is(11.0, 17.0))          std::snprintf(media, sizeof media, "Tabloid");
    else if (is(210 / 25.4, 297 / 25.4)) std::snprintf(media, sizeof media, "A4");
    else std::snprintf(media, sizeof media, "Custom.%gx%gin", s_in, l_in);
    return {
        {"sides",                 duplex_sides(press, paper)},
        {"orientation-requested", "4"},          // landscape: the sheet as imposed
        {"media",                 media},
        {"print-scaling",         "none"},       // IPP 2.0
        {"fit-to-page",           "false"},      // older cups-filters
        {"scaling",               "100"},        // older still
    };
}

std::string standard_paper_name(const Paper& paper) {
    const double s_in = paper.short_edge_pt() / kPtPerInch;
    const double l_in = paper.long_edge_pt() / kPtPerInch;
    auto is = [&](double a, double b) {
        return std::abs(s_in - a) < 0.01 && std::abs(l_in - b) < 0.01;
    };
    if (is(8.5, 11.0))                return "na_letter";
    if (is(8.5, 14.0))                return "na_legal";
    if (is(11.0, 17.0))               return "na_ledger";
    if (is(210 / 25.4, 297 / 25.4))   return "iso_a4";
    return {};
}

std::string option_value(const std::vector<PrintOption>& opts, const std::string& name) {
    for (const auto& o : opts)
        if (o.name == name) return o.value;
    return {};
}

}  // namespace quire::core
