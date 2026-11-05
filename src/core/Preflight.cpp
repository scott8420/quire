#include "core/Preflight.hpp"

#include "core/Creep.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace quire::core {
namespace {

std::string fmt(const char* f, double v) {
    char b[48];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
std::string mm_of(double pt) { return fmt("%.1f", pt / kPtPerMm); }
std::string in_of(double pt) { return fmt("%.2f", pt / 72.0); }
// Signed, the way the Calibrate page shows centring: "+3.3".
std::string signed_mm(double pt) { return fmt("%+.1f", pt / kPtPerMm); }

// Which way an offset moves the image across the sheet, in words.
std::string across(double dx_pt) {
    return mm_of(std::abs(dx_pt)) + (dx_pt >= 0 ? " mm right" : " mm left");
}

}  // namespace

const char* finding_level_name(FindingLevel l) {
    switch (l) {
        case FindingLevel::Look:       return "needs a look";
        case FindingLevel::Unmeasured: return "never measured";
        case FindingLevel::Ok:         return "fine";
    }
    return "";
}

std::vector<Finding> preflight(const PreflightInput& in) {
    std::vector<Finding> out;
    if (!in.book || in.book->empty()) return out;
    const ImposedBook& book = *in.book;
    const ImposedSheet& s0 = book.sheets.front();
    const Paper* paper = in.paper;
    const Press* press = in.press;

    // 1. Pages
    {
        Finding f;
        f.title = "Pages";
        const std::string size = in_of(s0.left.width_pt) + " × " +
                                 in_of(s0.left.height_pt) + " in";
        if (in.mixed_page_sizes) {
            f.level   = FindingLevel::Look;
            f.verdict = "Not all one size — page " + std::to_string(in.first_odd_page) +
                        " is the first that differs";
            f.detail  = "The whole book is imposed at page 1's size (" + size +
                        "). Check the document before this goes on paper.";
        } else {
            f.verdict = size + ", every page";
        }
        out.push_back(f);
    }

    // 2. Fit
    {
        Finding f;
        f.title = "Fit";
        const std::string stock = paper ? paper->name : std::string("unknown stock");
        switch (book.fit) {
            case SheetFit::Exact:
                f.verdict = "Fills the sheet exactly";
                f.detail  = "No slack on " + stock + ": anything that moves a page "
                            "(creep, centring) moves it toward or across the fold.";
                break;
            case SheetFit::Slack:
                f.verdict = "Fits, with " + mm_of(book.slack_x_pt) + " mm across and " +
                            mm_of(book.slack_y_pt) + " mm up to spare per page";
                f.detail  = "On " + stock + ".";
                break;
            case SheetFit::Oversize:
                f.level   = FindingLevel::Look;
                f.verdict = "Pages are larger than half the sheet";
                f.detail  = "Placed at true size and overhanging " + stock +
                            " — Quire never scales a page to fit.";
                break;
        }
        out.push_back(f);
    }

    // 3. Creep
    {
        Finding f;
        f.title = "Creep";
        if (!paper || !paper->has_caliper()) {
            f.level   = FindingLevel::Unmeasured;
            f.verdict = "Not computed — no thickness for this stock";
            f.detail  = "Measure the ream and enter the caliper in Paper & Press (step 2).";
        } else {
            Signature here;
            here.pages = s0.signature_pages;
            const CreepReport cr = creep_for(here, *paper);
            if (book.creep_applied) {
                f.verdict = "Applied — largest shift " + mm_of(book.max_creep_pt) + " mm";
                f.detail  = "Computed " + mm_of(cr.max_shift_pt) + " mm across " +
                            std::to_string(s0.sheets_in_signature) + " sheets; over the " +
                            mm_of(kCreepThresholdPt) + " mm threshold.";
            } else {
                f.verdict = "Not needed — " + mm_of(cr.max_shift_pt) + " mm";
                f.detail  = "Under the " + mm_of(kCreepThresholdPt) +
                            " mm threshold, so pages are laid flat.";
            }
        }
        out.push_back(f);
    }

    // 4. Fold -- and NAME THE CAUSE.
    {
        Finding f;
        f.title = "Fold";
        const double g = book.min_gutter_pt;
        if (g >= 0.0) {
            f.verdict = "Every page clears the fold — closest " + mm_of(g) + " mm";
        } else {
            f.level   = FindingLevel::Look;
            f.verdict = "A page crosses the fold by " + mm_of(-g) + " mm";
            // Which correction is it? Compare the crossing with each side's
            // across-the-sheet centring; the one that matches is the cause.
            const double front_dx = press ? press->front_offset.dx_pt : 0.0;
            const double back_dx  = (press && press->duplex) ? press->back_offset.dx_pt : 0.0;
            const double tol = 0.05;   // pt
            const bool by_front = std::abs(front_dx) > tol && std::abs(-g - std::abs(front_dx)) < tol;
            const bool by_back  = std::abs(back_dx)  > tol && std::abs(-g - std::abs(back_dx))  < tol;
            std::string why;
            if (book.creep_applied && (by_front || by_back))
                why = "Creep and centring together.";
            else if (book.creep_applied)
                why = "Creep: on a sheet with no slack, the push-out has nowhere to go but over the fold.";
            else if (by_front || by_back) {
                const bool front = by_front && (!by_back || std::abs(front_dx) >= std::abs(back_dx));
                why = std::string("Centring, not creep: the ") + (front ? "front" : "back") +
                      " prints " + across(front ? front_dx : back_dx) +
                      ", so one page moves that far over the fold and its partner gains "
                      "the same gutter. That is the correction you set from the paper.";
            } else
                why = "Not explained by creep or centring — check the page size.";
            f.detail = why + " Whether to accept it is yours.";
        }
        out.push_back(f);
    }

    if (press) {
        // 5. Back side (the duplex turn) -- the one that costs a whole gathering.
        {
            Finding f;
            f.title = "Back side";
            if (!press->duplex) {
                f.verdict = "One-sided press — no back to turn";
            } else if (press->back_turn == DuplexBack::Unknown) {
                f.level   = FindingLevel::Unmeasured;
                f.verdict = "Never recorded — laid out heads-up";
                f.detail  = "If the press turns the sheet the other way, every back side "
                            "prints upside down. Record it on Calibrate (step 3).";
            } else {
                f.verdict = press->back_turn == DuplexBack::Turned
                                ? "Turned — backs are pre-rotated"
                                : "Heads-up on both sides";
            }
            out.push_back(f);
        }
        // 6. Scale
        {
            Finding f;
            f.title = "Scale";
            if (press->scale.measured()) {
                f.verdict = press->scale.describe();
                f.detail  = "Every side is enlarged by that much about the sheet centre. "
                            "Print at 100%.";
            } else {
                f.level   = FindingLevel::Unmeasured;
                f.verdict = "Exported 1:1 — the printer's scale is unknown";
                f.detail  = "Print the calibration sheet and measure its diagonal (step 3).";
            }
            out.push_back(f);
        }
        // 7. Centring
        {
            Finding f;
            f.title = "Centring";
            const bool none = press->front_offset.is_zero() &&
                              (!press->duplex || press->back_offset.is_zero());
            if (none) {
                f.verdict = "None set";
                f.detail  = "Pages print where the sheet's centre is. Jog them on "
                            "Calibrate (step 3) if the paper says otherwise.";
            } else {
                f.verdict = "front " + signed_mm(press->front_offset.dx_pt) + ", " +
                            signed_mm(press->front_offset.dy_pt) + " mm";
                if (press->duplex)
                    f.verdict += "  ·  back " + signed_mm(press->back_offset.dx_pt) + ", " +
                                 signed_mm(press->back_offset.dy_pt) + " mm";
                f.detail = "Right and up are positive, as you jogged them.";
            }
            out.push_back(f);
        }
    }

    std::stable_sort(out.begin(), out.end(), [](const Finding& a, const Finding& b) {
        return static_cast<int>(a.level) < static_cast<int>(b.level);
    });
    return out;
}

std::string preflight_tally(const std::vector<Finding>& fs) {
    std::string out;
    for (FindingLevel l : {FindingLevel::Look, FindingLevel::Unmeasured, FindingLevel::Ok}) {
        const auto n = std::count_if(fs.begin(), fs.end(),
                                     [l](const Finding& f) { return f.level == l; });
        if (n == 0) continue;
        if (!out.empty()) out += " · ";
        if (l == FindingLevel::Look)
            out += std::to_string(n) + (n == 1 ? " needs a look" : " need a look");
        else
            out += std::to_string(n) + " " + finding_level_name(l);
    }
    return out;
}

}  // namespace quire::core
