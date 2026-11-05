#include "PrintSpool.hpp"

#include <cups/cups.h>

#include <cstdlib>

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

namespace {
JobState from_ipp(ipp_jstate_t s) {
    switch (s) {
        case IPP_JSTATE_PENDING:    return JobState::Pending;
        case IPP_JSTATE_HELD:       return JobState::Held;
        case IPP_JSTATE_PROCESSING: return JobState::Processing;
        case IPP_JSTATE_STOPPED:    return JobState::Stopped;
        case IPP_JSTATE_CANCELED:   return JobState::Canceled;
        case IPP_JSTATE_ABORTED:    return JobState::Aborted;
        case IPP_JSTATE_COMPLETED:  return JobState::Completed;
    }
    return JobState::Unknown;
}
std::vector<std::string> split_commas(const char* v) {
    std::vector<std::string> out;
    if (!v) return out;
    std::string cur;
    for (const char* p = v; ; ++p) {
        if (*p == ',' || *p == '\0') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
            if (*p == '\0') break;
        } else if (*p != ' ') {
            cur += *p;
        }
    }
    return out;
}
}  // namespace

const char* job_state_name(JobState s) {
    switch (s) {
        case JobState::Pending:    return "waiting in the queue";
        case JobState::Held:       return "held";
        case JobState::Processing: return "printing";
        case JobState::Stopped:    return "stopped";
        case JobState::Canceled:   return "cancelled";
        case JobState::Aborted:    return "aborted";
        case JobState::Completed:  return "completed";
        case JobState::Unknown:    break;
    }
    return "unknown";
}

bool job_state_final(JobState s) {
    return s == JobState::Canceled || s == JobState::Aborted || s == JobState::Completed;
}

PrinterStatus printer_status(const std::string& queue) {
    PrinterStatus st;
    if (queue.empty()) return st;
    cups_dest_t* d = cupsGetNamedDest(CUPS_HTTP_DEFAULT, queue.c_str(), nullptr);
    if (!d) return st;
    st.found = true;
    if (const char* v = cupsGetOption("printer-state", d->num_options, d->options))
        st.state = std::atoi(v);
    st.reasons = split_commas(cupsGetOption("printer-state-reasons", d->num_options, d->options));
    if (const char* m = cupsGetOption("printer-state-message", d->num_options, d->options))
        st.message = m;
    cupsFreeDests(1, d);
    return st;
}

int find_job(const std::string& queue, const std::string& title, JobState& state) {
    cups_job_t* jobs = nullptr;
    const int n = cupsGetJobs2(CUPS_HTTP_DEFAULT, &jobs, queue.c_str(), 0, CUPS_WHICHJOBS_ALL);
    int best = 0;
    for (int i = 0; i < n; ++i) {
        if (jobs[i].title && title == jobs[i].title && jobs[i].id > best) {
            best  = jobs[i].id;
            state = from_ipp(jobs[i].state);
        }
    }
    cupsFreeJobs(n, jobs);
    return best;
}

JobState job_state(const std::string& queue, int job_id) {
    cups_job_t* jobs = nullptr;
    const int n = cupsGetJobs2(CUPS_HTTP_DEFAULT, &jobs, queue.c_str(), 0, CUPS_WHICHJOBS_ALL);
    JobState s = JobState::Unknown;
    for (int i = 0; i < n; ++i)
        if (jobs[i].id == job_id) s = from_ipp(jobs[i].state);
    cupsFreeJobs(n, jobs);
    return s;
}

}  // namespace quire::spool
