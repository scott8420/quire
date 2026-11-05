#pragma once
#include <string>
#include <vector>

#include "core/PrintOptions.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// PrintSpool -- the one translation unit that includes <cups/cups.h>
// (s009 chunk 3c). It lists the printers CUPS knows and submits a PDF with an
// option list decided in core/PrintOptions. It decides nothing itself: the
// sides, the media and the no-scaling switches are core's, where a test can
// read them.
// ─────────────────────────────────────────────────────────────────────────────
namespace quire::spool {

struct Queue {
    std::string name;        // the CUPS destination name -- what gets stored
    std::string info;        // printer-info, for display; may be empty
    bool        is_default = false;
};

// Every destination CUPS reports. Empty if CUPS is not running -- not an error
// to throw across the seam; the caller says "no printers".
std::vector<Queue> list_queues();

// Submits `pdf` to `queue` ("" => the default destination). Returns the job
// id, or 0 with `error` set to CUPS's own message.
int submit(const std::string& queue, const std::string& pdf, const std::string& title,
           const std::vector<core::PrintOption>& options, std::string& error);

// ── s010 chunk 3: watching, not just sending ────────────────────────────────
// Read-only questions to cupsd. Nothing here retries, resubmits or cancels:
// the run decides what to do with the answers (core::classify_printer).
enum class JobState { Unknown, Pending, Held, Processing, Stopped, Canceled, Aborted, Completed };
const char* job_state_name(JobState);
bool job_state_final(JobState);   // canceled, aborted, completed

struct PrinterStatus {
    bool found = false;               // false: not a CUPS queue (e.g. print to file)
    int  state = 0;                   // IPP printer-state: 3 idle, 4 processing, 5 stopped
    std::vector<std::string> reasons; // printer-state-reasons keywords
    std::string message;              // printer-state-message, may be empty
};
PrinterStatus printer_status(const std::string& queue);

// The newest job on `queue` whose title is `title`; 0 if none. `state` set
// when found. Titles carry the signature, attempt and time, so an old job of
// the same signature cannot be mistaken for this one.
int find_job(const std::string& queue, const std::string& title, JobState& state);
JobState job_state(const std::string& queue, int job_id);

}  // namespace quire::spool
