#include "PrintSpool.hpp"

#include <cups/cups.h>

namespace quire::spool {

std::vector<Queue> list_queues() {
    std::vector<Queue> out;
    cups_dest_t* dests = nullptr;
    const int n = cupsGetDests2(CUPS_HTTP_DEFAULT, &dests);
    for (int i = 0; i < n; ++i) {
        const cups_dest_t& d = dests[i];
        if (d.instance) continue;   // instances are option presets, not printers
        Queue q;
        q.name       = d.name ? d.name : "";
        const char* info = cupsGetOption("printer-info", d.num_options, d.options);
        q.info       = info ? info : "";
        q.is_default = d.is_default != 0;
        if (!q.name.empty()) out.push_back(q);
    }
    cupsFreeDests(n, dests);
    return out;
}

int submit(const std::string& queue, const std::string& pdf, const std::string& title,
           const std::vector<core::PrintOption>& options, std::string& error) {
    std::string dest = queue;
    if (dest.empty()) {
        if (const char* d = cupsGetDefault2(CUPS_HTTP_DEFAULT)) dest = d;
    }
    if (dest.empty()) {
        error = "CUPS reports no default printer, and none was chosen.";
        return 0;
    }
    int num = 0;
    cups_option_t* opts = nullptr;
    for (const auto& o : options)
        num = cupsAddOption(o.name.c_str(), o.value.c_str(), num, &opts);
    const int job = cupsPrintFile2(CUPS_HTTP_DEFAULT, dest.c_str(), pdf.c_str(),
                                   title.c_str(), num, opts);
    cupsFreeOptions(num, opts);
    if (job <= 0) {
        const char* e = cupsLastErrorString();
        error = std::string("CUPS refused the job on ") + dest + ": " + (e ? e : "unknown error");
        return 0;
    }
    return job;
}

}  // namespace quire::spool
