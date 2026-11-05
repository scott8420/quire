#pragma once
#include <string>
#include <vector>

#include "core/Signature.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// core/PrintRun -- requirement 8, the run as a state machine (s010 chunk 1).
//
// ARCHITECTURE settled the shape at the start ("The run is a state machine,
// persisted"); this is that paragraph as code. Per signature:
//
//     pending -> printing -> awaiting-review -> accepted
//                    |              |
//                    v              v
//                 failed  ----->  reprint -> printing -> ...
//
// THE SPLIT OF LABOUR. The machine moves a signature from `printing` to
// `awaiting-review` (or `failed`) on what the print system says. Only SCOTT
// moves it on from `awaiting-review`: the print system knows the job left the
// spooler, it does not know whether the registration was right or the toner
// streaked. That is CANON's convergent evidence -- the trace channel and the
// eye -- applied to a gathering. There is no transition from `printing`
// straight to `accepted`, and a test pins that there is not.
//
// ILLEGAL MOVES ARE REFUSED, NOT COERCED. Every verb returns false and changes
// nothing when the signature is not in a state that verb leaves. A UI bug that
// accepts a gathering nobody printed must show up as a refused click in the
// log, not as a green row.
//
// PERSISTED ON EVERY TRANSITION -- by the caller, via encode_run. A power cut at
// signature 9 of 13 must not lose the run. And a run that reopens with a
// signature still `printing` cannot know whether the sheets came out, so
// `recover` moves it to `awaiting-review` rather than `failed`: the paper may
// be in the tray, and the eye decides. Report, don't correct.
//
// THE HISTORY IS THE REPRINT RECORD. Every transition appends an event; the
// file is the log of what went through the press, when, and how often.
//
// No GTK, no CUPS, no clock: the caller passes the time as a string, so the
// selftest can say exactly what it expects.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::core {

enum class RunStatus { Pending, Printing, AwaitingReview, Accepted, Reprint, Failed };

// Prose for the screen ("awaiting review"). The FILE uses its own wire names
// (PrintRun.cpp), kept apart so a reworded label never changes the format.
const char* run_status_name(RunStatus);

struct RunEntry {
    RunStatus   status   = RunStatus::Pending;
    int         attempts = 0;   // times it has gone to the press
    int         last_job = 0;   // the print system's job id, 0 if none
    std::string note;           // the last thing said about it (a refusal, "interrupted")
};

struct RunEvent {
    std::string at;             // caller's timestamp
    int         signature_index = 0;
    RunStatus   from = RunStatus::Pending;
    RunStatus   to   = RunStatus::Pending;
    int         job  = 0;
    std::string note;
};

struct PrintRun {
    // The plan this run was made against: pages per signature. A run whose
    // plan no longer matches the book's is STALE -- its rows describe
    // gatherings that no longer exist -- and `matches` says so rather than
    // letting row 5 quietly mean a different signature.
    std::vector<int> plan_pages;

    std::vector<RunEntry> entries;   // one per signature, index-aligned with the plan

    // The run as last asked for: signature indices, in the order they go to the
    // press. Not every signature need be in it -- one gathering, a range, or the
    // book.
    std::vector<int> order;

    bool        paused = false;
    std::string pause_reason;

    std::vector<RunEvent> history;

    int  signature_count() const { return static_cast<int>(entries.size()); }
    bool valid_index(int i) const { return i >= 0 && i < signature_count(); }

    // "4 accepted, 1 awaiting review, 8 pending" -- only the states present.
    std::string summary() const;
    int count(RunStatus) const;
};

PrintRun make_run(const SignaturePlan&);
bool     matches(const PrintRun&, const SignaturePlan&);

// ── Asking for a run ─────────────────────────────────────────────────────────
// Sets `order` to `indices` (duplicates and out-of-range dropped, order kept)
// and makes each of them printable. A signature already ACCEPTED is left alone
// unless `requeue_accepted` -- resuming the book should not reprint what was
// signed off, but naming signature 5 by itself means reprint signature 5.
// Something mid-flight (printing / awaiting review) is left alone always: it
// has to be finished or judged first. Clears a pause. Returns how many of the
// requested signatures will print.
int queue(PrintRun&, const std::vector<int>& indices, bool requeue_accepted,
          const std::string& at);

// The next signature to send, or -1. -1 when paused, when the order is done,
// or when something in the order is still `printing` or `awaiting-review` --
// the run STOPS AND ASKS after every gathering (ARCHITECTURE), so one waiting
// for the eye holds back everything after it.
int next_to_print(const PrintRun&);

// The signature in the order the run is waiting on (printing or awaiting
// review), or -1.
int waiting_on(const PrintRun&);

// ── Transitions. Each refuses (false, no change) from the wrong state. ──────
bool begin(PrintRun&, int i, int job, const std::string& at);            // pending|reprint -> printing
bool finished(PrintRun&, int i, bool ok, const std::string& note,
              const std::string& at);                                    // printing -> awaiting-review | failed
bool accept(PrintRun&, int i, const std::string& at);                    // awaiting-review -> accepted
bool reprint(PrintRun&, int i, const std::string& note,
             const std::string& at);                                     // awaiting-review|failed|accepted -> reprint

void pause(PrintRun&, const std::string& reason);
void resume(PrintRun&);

// After loading: any signature still `printing` was interrupted. It becomes
// awaiting-review with a note, because the sheets may well be in the tray.
// Returns how many were recovered.
int recover(PrintRun&, const std::string& at);

// ── What the printer says (s010 chunk 3) ────────────────────────────────────
// CUPS `printer-state-reasons` keywords, e.g. "media-jam", "media-empty-error",
// "toner-low-report". A reason with no suffix or an "-error" suffix BLOCKS the
// run: nothing more is sent until Scott says Continue. "-warning" and
// "-report" are said but do not stop anything ("toner low" is not a jam, and
// a wifi printer reports "offline-report" while asleep). A queue whose
// printer-state is 5 (stopped) blocks too.
//
// Scott's printer holds about one gathering in memory (s010): the run never
// sends a second signature while the first is in the machine, and a fault is
// a reason to stop feeding it, not to retry.
struct PrinterFault {
    bool        blocking = false;
    std::string words;           // "paper jam; out of paper" -- "" when none
};
PrinterFault classify_printer(const std::vector<std::string>& reasons, int printer_state);

// ── The file (run.json in the project folder) ───────────────────────────────
// Encode never fails. Decode fails LOUDLY on anything it does not recognise --
// an unknown status read as `pending` would reprint a gathering, and one read as
// `accepted` would skip it. Same discipline as decode_project.
std::string encode_run(const PrintRun&);
bool        decode_run(const std::string& text, PrintRun& out, std::string& error);

bool save_run(const std::string& path, const PrintRun&, std::string& error);
// A missing file is not an error: `found` is false and `out` is untouched.
bool load_run(const std::string& path, PrintRun& out, bool& found, std::string& error);

}  // namespace quire::core
