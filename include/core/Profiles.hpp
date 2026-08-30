#pragma once
#include <string>
#include <vector>

#include "core/Paper.hpp"
#include "core/Press.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/Profiles -- JSON persistence for the stock library and the press
// profiles. The pump the s005 handoff said s006 would need.
//
// SAME SHAPE AS core/Recents, deliberately: encode and decode live adjacent IN
// ONE FILE so a write cannot skew from its read, and the CALLER resolves the
// on-disk path and hands it in, so the core never learns what XDG is
// (docs/two-layer-seam.md). Round-trip fidelity is the bar -- what you save is
// what you load, including the states that mean "not known".
//
// WHY THE SEEDED TABLES STOP BEING THE LIBRARY. Until s006, `paper_stock()` and
// `press_profiles()` WERE the data: function-local statics returning const
// vectors, chosen by name, never written. Requirement 4 makes them editable,
// which changes what they are -- they become the SEED for a first run, and the
// live library is whatever is on disk. `load_papers` / `load_presses` fall back
// to the seed when the file is absent, so a first run has Scott's stock in it
// without a setup step, and every run after that reads what he saved.
//
// ENUMS ROUND-TRIP AS NAMES, NOT ORDINALS. A saved `2` would silently become a
// different grain the first time an enumerator is inserted; a saved "unknown"
// cannot. The decode is TOLERANT IN ONE DIRECTION ONLY: an unrecognised name
// decodes to the Unknown / never-measured member rather than to a plausible
// default, because the whole three-state discipline in Paper and Press exists
// so that "not known" survives contact with the rest of the program, and a
// decoder that guesses is the one place it would be destroyed.
//
// A MISSING FILE IS NOT AN ERROR and never throws across the seam -- first run
// is the common case. An unparseable file falls back to the seed rather than to
// nothing, because an empty stock list would present as "you own no paper".
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

// ── Single-record encode / decode (headless-testable, no file involved) ──────
// Strings are JSON objects. Exposed because the round-trip is what the selftest
// pins, and because the project file (s007) will embed a Paper and a Press
// rather than referencing them by name -- a book archived with a stock entry
// that was later edited must still record the stock it was PRINTED on.
std::string encode_paper(const Paper&);
std::string encode_press(const Press&);

// Decode returns false and leaves the out-param untouched on malformed input.
bool decode_paper(const std::string& json, Paper& out);
bool decode_press(const std::string& json, Press& out);

// ── The libraries on disk ────────────────────────────────────────────────────
// load_*: absent or unparseable file -> the seeded table (never empty).
std::vector<Paper> load_papers(const std::string& file);
std::vector<Press> load_presses(const std::string& file);

bool save_papers(const std::string& file, const std::vector<Paper>&);
bool save_presses(const std::string& file, const std::vector<Press>&);

}  // namespace quire::core
