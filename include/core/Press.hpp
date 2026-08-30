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

const std::vector<Press>& press_profiles();
const Press*              find_press(const std::string& name);  // nullptr if absent

}  // namespace quire::core
