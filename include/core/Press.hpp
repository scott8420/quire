#pragma once
#include <string>
#include <vector>

#include "core/Paper.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Press -- one printer, remembered.
//
// The whole reason the app exists (ARCHITECTURE, "the gap this fills") is that
// the duplex offset is currently FOUND by printing test sheets and eyeballing
// them, and then re-found after every developer change, because nothing writes
// it down. So the offset is not a runtime setting -- it is a PROPERTY OF A
// MACHINE, and this struct is the thing that outlives the session.
//
// `back_offset` is the correction applied to the BACK side only. Scott's
// current text press wants the equivalent of `--trim "4pt 0pt -4pt 0pt"`, i.e.
// a 4pt horizontal shift on the reverse. Signed, in points, in the sheet's own
// coordinate space BEFORE any `sheet_rotation` is applied -- stated here
// because the order of those two operations is the kind of thing that silently
// reverses a sign three milestones later.
//
// `calibrated_on` being empty is meaningful and is not the same as an offset of
// zero: "never measured" and "measured, came out zero" are different facts, and
// only the first should nag. This is the same three-state discipline as
// Grain::Unknown next door.
//
// TWO PRESSES, TWO PROFILES: the text press (8.5x11 duplex) and the cover press
// (12x18, rotates counter-clockwise in landscape). Cover LAYOUT is out of v1,
// but the profile shape has to hold a rotating landscape press now or v1 will
// have hardcoded "portrait duplex" into a dozen call sites (ARCHITECTURE:
// "must not foreclose it").
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// How the press turns the sheet relative to the imposed artwork.
enum class Rotation { None, CW90, CCW90, R180 };
const char* rotation_name(Rotation);
int         rotation_degrees(Rotation);   // 0 / 90 / -90 / 180

// Which way the sheet goes down the paper path. Duplex flip behaviour and the
// meaning of the offset's axes both hang off this.
enum class FeedOrientation { Portrait, Landscape };
const char* feed_name(FeedOrientation);

// What the machine does to the BACK side when it turns the sheet over -- stated
// as WHAT YOU SEE ON THE PAPER, not as a long-edge/short-edge driver setting.
//
// Added at s004, because the imposition has to take a position on this and the
// alternative was taking it silently. Two ways exist to turn a sheet over, and
// they differ by a half turn in the plane; if the press turns it the way the
// imposition did not assume, every back side prints upside down. The fix is to
// pre-rotate the back artwork by half a turn, which cancels the machine.
//
// NAMED BY THE OBSERVATION ON PURPOSE. "Long-edge binding" is ambiguous here --
// its meaning depends on how the sheet feeds AND on how the driver rotated a
// landscape page to fit a portrait path, so reasoning it out from a spec sheet
// is exactly the sort of thing that comes out backwards. Printing one sheet
// settles it in ten seconds, which is what the s005 calibration print is for.
// Until then it is `Unknown` -- a real third state, the same discipline as
// Grain::Unknown and `calibrated_on` being empty next door: "never checked" is
// not "checked, comes out aligned". Consumers treat Unknown as Aligned so the
// preview has something to draw, and SAY SO rather than implying it was measured.
enum class DuplexBack {
    Unknown,   // never printed a test sheet
    Aligned,   // the back lands the same way up as the front: no correction
    Turned,    // the back lands half a turn round: pre-rotate the artwork
};
const char* duplex_back_name(DuplexBack);

// Correction applied to the BACK side of a duplexed sheet, in points, in the
// sheet's pre-rotation space. Positive dx moves the back artwork right.
struct DuplexOffset {
    double dx_pt = 0.0;
    double dy_pt = 0.0;

    bool   is_zero() const;
    double magnitude_pt() const;
};

// ── s006: what the calibration sheet can actually establish ──────────────────
//
// Two numbers, both from Scott's bench, and they bound the instrument:
//
// kCentredBandPt -- one sixteenth of an inch. The finest division a person
// reads off a printed rule at arm's length, and the resolution the process
// works at. Backing a sheet up is a shrug even for pressmen; an offset inside
// this band is CENTRED and the app says so and stops talking, exactly as creep
// under kCreepThresholdPt is not applied. Note that the text press's SEEDED
// 4pt offset is smaller than one tick -- the correction the pdfjam workflow
// carried was never measurable at the resolution the job is done at.
//
// kDriftCeilingPt -- Scott's ceiling on what this press does. The engine warms
// through a run and the registration walks with it, but never this far. So a
// reading beyond it is NOT a large offset to compensate: it is evidence the
// compensation model does not apply, and the cause is mechanical -- a toner
// cartridge that is not seated. Third-party cartridges are the loose element
// and get replaced often. Quietly correcting for that in software would paper
// over a fault whose actual fix is to open the cover and reseat, so the verdict
// says which one it is rather than handing back a number either way.
inline constexpr double kCentredBandPt  = 4.5;   // 1/16 inch
inline constexpr double kDriftCeilingPt = 9.0;   // 1/8 inch

// FOUR states, not three, and the fourth is the one worth having: out of range
// is a different fact from merely off, because it names a different fix.
enum class Registration {
    NeverChecked,     // no sheet has been printed and looked at
    Centred,          // inside the band -- nothing to do, and nothing to say
    OffWorthReseat,   // real, correctable, worth a second sheet after reseating
    OutOfRange,       // past what the press does: the cartridge is the problem
};
const char* registration_name(Registration);
Registration classify_registration(bool checked, double magnitude_pt);

// Whether a stored calibration still applies. The scope of a calibration is
// NOT a date and NOT the press -- it is the CARTRIDGE. Scott measures, jogs,
// tests, and that setting holds until the cartridge is replaced, at which point
// a third-party unit lands somewhere else and the number is stale. Expiry is
// therefore an EVENT that can be named, not an interval that would have to be
// guessed at.
enum class CalibrationState {
    NeverMeasured,   // no sheet has ever been read
    Current,         // measured against the cartridge that is in the press now
    Stale,           // measured, then the cartridge changed -- do not trust it
};
const char* calibration_state_name(CalibrationState);

// One reading, kept whole. Superseded records are not deleted: if the next
// third-party cartridge lands close to the last one, that is worth seeing, and
// it is the only evidence that would ever show it.
struct CalibrationRecord {
    DuplexOffset back_offset;
    DuplexBack   back_turn   = DuplexBack::Unknown;
    std::string  measured_on;   // ISO-8601 date; empty => not a real record
    std::string  cartridge;     // identity of the cartridge it was read against
    std::string  notes;

    bool         measured() const { return !measured_on.empty(); }
    Registration verdict()  const;
};

// ── s009: the press's scale, recorded as a RATIO ─────────────────────────────
//
// Scott's laser prints slightly undersize, uniformly (he measured it: 101.1%
// brings it back). The correction is stored as the two lengths it was read
// from -- the TRUE length of the calibration sheet's diagonal and what a rule
// MEASURED along it, both whole millimetres -- not as a percentage. Scott's
// practice from ten thousand print jobs: work in proportions, because a ratio
// scales to any sheet and a bare number throws the measurement away. The
// percentage is derived for display and nothing else; the exporter uses
// true/measured directly, so no rounded figure ever reaches the math.
//
// TENTHS OF A MILLIMETRE, at most. Whole millimetres was the first call; then
// Scott's first real sheet read 295.5 on the 300 mm line -- a half-millimetre
// reading off a rule is real, and rounding it to 295 or 296 would move the
// correction by 0.17%. One decimal is the finest a rule is read to, so the
// field takes one and the decoder refuses anything finer: a reading claiming
// hundredths is a typo, not a better instrument.
//
// THREE STATES again: zero in either term is "never measured", which is NOT a
// measured 1:1. Consumers treat it as 1:1 so there is something to export, and
// say so rather than implying a reading was taken.
struct ScaleRatio {
    int true_mm     = 0;   // the diagonal as drawn
    double measured_mm = 0.0;   // the diagonal as printed, read off a rule; tenths

    bool   measured() const { return true_mm > 0 && measured_mm > 0.0; }
    // true / measured: > 1 enlarges, which is what an undersize press needs.
    // 1.0 when never measured.
    double factor()   const;
    double percent()  const { return factor() * 100.0; }
    // "300 : 295.5 -- prints at 101.5%" ("300 : 296" for a whole reading),
    // or "never measured".
    std::string describe() const;
};

// The longest whole 10 mm a diagonal can be inside a 10 mm margin on a sheet of
// this size, CAPPED at what one rule reads in one placement -- the calibration
// sheet's reference line. Letter: 300 mm (it would fit 320).
//
// THE CAP IS SCOTT'S RULE, not the sheet's (s009 3c): his rule is 12 in, 305
// mm. A line longer than the rule is measured in two placements, and the error
// at the join is larger than the millimetre of reading error the long line was
// chosen to beat. One placement on 300 mm reads to +/-0.17%; a join costs more.
inline constexpr int kRuleReachMm = 300;
int diagonal_true_mm(double sheet_w_pt, double sheet_h_pt);

struct Press {
    std::string     name;
    double          max_width_pt  = 0.0;   // largest sheet the path takes
    double          max_height_pt = 0.0;
    bool            duplex        = false;
    DuplexOffset    back_offset;
    DuplexBack      back_turn      = DuplexBack::Unknown;   // s004; see above
    Rotation        sheet_rotation = Rotation::None;
    FeedOrientation feed           = FeedOrientation::Portrait;
    std::string     calibrated_on;         // ISO-8601 date; empty => never
    std::string     notes;

    // ── s006 ────────────────────────────────────────────────────────────────
    // What is in the machine RIGHT NOW, and what the reading above was taken
    // against. Empty `cartridge` is a real third state again: an unrecorded
    // cartridge is not a matching one, and a calibration whose cartridge cannot
    // be compared to the installed one has to report Stale rather than Current
    // -- claiming currency on an unverifiable match is the failure this whole
    // field exists to prevent.
    std::string                    cartridge;             // installed now
    std::string                    calibrated_cartridge;  // read against this
    std::vector<CalibrationRecord> history;               // superseded readings

    // ── s009 ────────────────────────────────────────────────────────────────
    // The press's uniform scale, as measured off the calibration diagonal.
    // Applied by the EXPORTER to both sides of every sheet, about the sheet's
    // centre, so the signature PDFs print true at 100%. Never applied to the
    // calibration sheet itself, which measures the press rather than correcting
    // it.
    ScaleRatio scale;

    // s009 3c: the CUPS queue this profile prints on. Empty => the system's
    // default printer. A NAME, not a guess: Quire never picks a queue by
    // matching the profile's name to a printer's.
    std::string queue;

    // s009 (Scott): CENTRING, PER SIDE. His sheet showed the image 1.5 mm left
    // along the 11 in edge on BOTH sides, and humidity moves it from day to
    // day -- so the front gets its own offset beside `back_offset`, in the
    // same convention: paper space, the side seen face-up and reading upright,
    // positive dx toward the RIGHT edge, positive dy toward the TOP. Applied to
    // every front (duplex or not); `back_offset` to every back. Probably also
    // what the pdfjam `--trim "4pt 0pt -4pt 0pt"` was really correcting: it
    // trimmed every page, and 4pt is 1.41 mm.
    DuplexOffset front_offset;

    // Never measured. Distinct from a measured zero -- see the header note.
    bool calibrated() const { return !calibrated_on.empty(); }

    // Whether the stored offset still applies to the cartridge in the machine.
    CalibrationState calibration_state() const;

    // The verdict the report line says. Reads the LIVE offset, and is
    // NeverChecked whenever the calibration is not Current -- a stale number
    // must not report Centred, because that is precisely the lie that a
    // cartridge swap introduces.
    Registration registration() const;

    // Fits the path in EITHER orientation: a press that takes 12x18 takes 18x12,
    // and refusing the second would reject the cover press's own stock.
    bool accepts(const Paper&) const;
};

// s009, Scott's rule: a centring READING is where the spread landed relative
// to the paper's centre, side face-up, mm, left and down negative. The offset
// that cancels it is the opposite move: landed -2 -> 2 mm added on the left,
// 2 mm off the right, artwork moves RIGHT. One function, pinned by a test,
// because this sign went the wrong way once on paper.
DuplexOffset offset_from_landed(double landed_x_mm, double landed_y_mm);
double       landed_from_offset_mm(double offset_pt);   // the inverse, for display

const std::vector<Press>& press_profiles();
const Press*              find_press(const std::string& name);  // nullptr if absent

}  // namespace quire::core
