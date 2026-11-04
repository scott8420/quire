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

}  // namespace quire::spool
