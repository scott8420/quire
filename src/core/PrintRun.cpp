#include "core/PrintRun.hpp"

#include "json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

using nlohmann::json;

namespace quire::core {
namespace {

// ── Wire names: the FILE FORMAT, apart from the prose ───────────────────────
const char* wire(RunStatus s) {
    switch (s) {
        case RunStatus::Pending:        return "pending";
        case RunStatus::Printing:       return "printing";
        case RunStatus::AwaitingReview: return "awaiting-review";
        case RunStatus::Accepted:       return "accepted";
        case RunStatus::Reprint:        return "reprint";
        case RunStatus::Failed:         return "failed";
    }
    return "pending";
}
bool from_wire(const std::string& w, RunStatus& out) {
    static const RunStatus all[] = {RunStatus::Pending,  RunStatus::Printing,
                                    RunStatus::AwaitingReview, RunStatus::Accepted,
                                    RunStatus::Reprint,  RunStatus::Failed};
    for (RunStatus s : all)
        if (w == wire(s)) { out = s; return true; }
    return false;
}

void log_event(PrintRun& r, int i, RunStatus from, RunStatus to, int job,
               const std::string& note, const std::string& at) {
    r.history.push_back(RunEvent{at, i, from, to, job, note});
}

// One transition: refuse unless `i` is in one of `from`.
bool move(PrintRun& r, int i, std::initializer_list<RunStatus> from, RunStatus to,
          int job, const std::string& note, const std::string& at) {
    if (!r.valid_index(i)) return false;
    RunEntry& e = r.entries[static_cast<size_t>(i)];
    if (std::find(from.begin(), from.end(), e.status) == from.end()) return false;
    const RunStatus was = e.status;
    e.status = to;
    e.note   = note;
    log_event(r, i, was, to, job, note, at);
    return true;
}

bool in_order(const PrintRun& r, int i) {
    return std::find(r.order.begin(), r.order.end(), i) != r.order.end();
}

}  // namespace

const char* run_status_name(RunStatus s) {
    switch (s) {
        case RunStatus::Pending:        return "pending";
        case RunStatus::Printing:       return "printing";
        case RunStatus::AwaitingReview: return "awaiting review";
        case RunStatus::Accepted:       return "accepted";
        case RunStatus::Reprint:        return "to reprint";
        case RunStatus::Failed:         return "failed";
    }
    return "?";
}

int PrintRun::count(RunStatus s) const {
    return static_cast<int>(std::count_if(entries.begin(), entries.end(),
                                          [s](const RunEntry& e) { return e.status == s; }));
}

std::string PrintRun::summary() const {
    // Most-finished first: what is done, then what needs Scott, then the rest.
    static const RunStatus shown[] = {RunStatus::Accepted, RunStatus::AwaitingReview,
                                      RunStatus::Printing, RunStatus::Failed,
                                      RunStatus::Reprint,  RunStatus::Pending};
    std::string out;
    for (RunStatus s : shown) {
        const int n = count(s);
        if (n == 0) continue;
        if (!out.empty()) out += ", ";
        out += std::to_string(n) + " " + run_status_name(s);
    }
    return out.empty() ? "no signatures" : out;
}

PrintRun make_run(const SignaturePlan& plan) {
    PrintRun r;
    for (const Signature& s : plan.signatures) r.plan_pages.push_back(s.pages);
    r.entries.resize(plan.signatures.size());
    return r;
}

bool matches(const PrintRun& r, const SignaturePlan& plan) {
    if (r.plan_pages.size() != plan.signatures.size()) return false;
    if (r.entries.size() != plan.signatures.size()) return false;
    for (size_t i = 0; i < plan.signatures.size(); ++i)
        if (r.plan_pages[i] != plan.signatures[i].pages) return false;
    return true;
}

int queue(PrintRun& r, const std::vector<int>& indices, bool requeue_accepted,
          const std::string& at) {
    std::vector<int> order;
    for (int i : indices)
        if (r.valid_index(i) && std::find(order.begin(), order.end(), i) == order.end())
            order.push_back(i);

    // Whatever is mid-flight in the OLD order stays in the new one, at the
    // front: a gathering in the tray is not forgotten because Scott asked for a
    // different range while it was there.
    std::vector<int> held;
    for (int i : r.order) {
        const RunStatus s = r.entries[static_cast<size_t>(i)].status;
        if ((s == RunStatus::Printing || s == RunStatus::AwaitingReview) &&
            std::find(order.begin(), order.end(), i) == order.end())
            held.push_back(i);
    }
    order.insert(order.begin(), held.begin(), held.end());
    r.order = order;

    int will_print = 0;
    for (int i : order) {
        RunEntry& e = r.entries[static_cast<size_t>(i)];
        switch (e.status) {
            case RunStatus::Pending:
            case RunStatus::Reprint:
                ++will_print;
                break;
            case RunStatus::Failed:
                move(r, i, {RunStatus::Failed}, RunStatus::Reprint, 0, "queued again", at);
                ++will_print;
                break;
            case RunStatus::Accepted:
                if (requeue_accepted) {
                    move(r, i, {RunStatus::Accepted}, RunStatus::Reprint, 0,
                         "asked for by name", at);
                    ++will_print;
                }
                break;
            case RunStatus::Printing:
            case RunStatus::AwaitingReview:
                break;
        }
    }
    resume(r);
    return will_print;
}

int waiting_on(const PrintRun& r) {
    for (int i : r.order) {
        const RunStatus s = r.entries[static_cast<size_t>(i)].status;
        if (s == RunStatus::Printing || s == RunStatus::AwaitingReview) return i;
    }
    return -1;
}

int next_to_print(const PrintRun& r) {
    if (r.paused || waiting_on(r) >= 0) return -1;
    for (int i : r.order) {
        const RunStatus s = r.entries[static_cast<size_t>(i)].status;
        if (s == RunStatus::Pending || s == RunStatus::Reprint) return i;
    }
    return -1;
}

bool begin(PrintRun& r, int i, int job, const std::string& at) {
    if (!move(r, i, {RunStatus::Pending, RunStatus::Reprint}, RunStatus::Printing, job, "", at))
        return false;
    RunEntry& e = r.entries[static_cast<size_t>(i)];
    ++e.attempts;
    e.last_job = job;
    if (!in_order(r, i)) r.order.push_back(i);
    return true;
}

bool finished(PrintRun& r, int i, bool ok, const std::string& note, const std::string& at) {
    const int job = r.valid_index(i) ? r.entries[static_cast<size_t>(i)].last_job : 0;
    return move(r, i, {RunStatus::Printing},
                ok ? RunStatus::AwaitingReview : RunStatus::Failed, job, note, at);
}

bool accept(PrintRun& r, int i, const std::string& at) {
    return move(r, i, {RunStatus::AwaitingReview}, RunStatus::Accepted, 0, "", at);
}

bool reprint(PrintRun& r, int i, const std::string& note, const std::string& at) {
    if (!move(r, i, {RunStatus::AwaitingReview, RunStatus::Failed, RunStatus::Accepted},
              RunStatus::Reprint, 0, note, at))
        return false;
    if (!in_order(r, i)) r.order.push_back(i);
    return true;
}

void pause(PrintRun& r, const std::string& reason) {
    r.paused       = true;
    r.pause_reason = reason;
}

void resume(PrintRun& r) {
    r.paused = false;
    r.pause_reason.clear();
}

int recover(PrintRun& r, const std::string& at) {
    int n = 0;
    for (int i = 0; i < r.signature_count(); ++i)
        if (move(r, i, {RunStatus::Printing}, RunStatus::AwaitingReview,
                 r.entries[static_cast<size_t>(i)].last_job,
                 "interrupted -- check the tray before accepting", at))
            ++n;
    return n;
}

PrinterFault classify_printer(const std::vector<std::string>& reasons, int printer_state) {
    struct Word { const char* key; const char* words; };
    static const Word kWords[] = {
        {"media-jam", "paper jam"},           {"media-empty", "out of paper"},
        {"media-needed", "out of paper"},     {"input-tray-missing", "paper tray missing"},
        {"door-open", "a door is open"},      {"cover-open", "the cover is open"},
        {"interlock-open", "a cover is open"},{"toner-empty", "out of toner"},
        {"marker-supply-empty", "out of toner"}, {"toner-low", "toner low"},
        {"marker-supply-low", "toner low"},   {"output-area-full", "output tray full"},
        {"paused", "the printer is paused"},  {"shutdown", "the printer is shutting down"},
        {"offline", "the printer is offline"},
    };
    PrinterFault f;
    auto add = [&](const std::string& w) {
        if (w.empty() || f.words.find(w) != std::string::npos) return;
        if (!f.words.empty()) f.words += "; ";
        f.words += w;
    };
    for (std::string r : reasons) {
        if (r.empty() || r == "none") continue;
        bool soft = false;
        for (const char* suf : {"-error", "-warning", "-report"}) {
            const std::string sx(suf);
            if (r.size() > sx.size() && r.compare(r.size() - sx.size(), sx.size(), sx) == 0) {
                soft = (sx != "-error");
                r.resize(r.size() - sx.size());
                break;
            }
        }
        const char* words = nullptr;
        for (const Word& w : kWords) if (r == w.key) words = w.words;
        if (!words) {
            // An unknown hard reason still blocks -- said in CUPS's own words.
            if (soft) continue;
            add(r);
            f.blocking = true;
            continue;
        }
        add(words);
        if (!soft && r != "toner-low" && r != "marker-supply-low") f.blocking = true;
    }
    if (printer_state == 5) { add("the printer queue is stopped"); f.blocking = true; }
    return f;
}

// ── The file ─────────────────────────────────────────────────────────────────
std::string encode_run(const PrintRun& r) {
    json j;
    j["format"]     = 1;
    j["plan_pages"] = r.plan_pages;
    json entries = json::array();
    for (const RunEntry& e : r.entries)
        entries.push_back({{"status", wire(e.status)}, {"attempts", e.attempts},
                           {"last_job", e.last_job}, {"note", e.note}});
    j["entries"]      = entries;
    j["order"]        = r.order;
    j["paused"]       = r.paused;
    j["pause_reason"] = r.pause_reason;
    json hist = json::array();
    for (const RunEvent& ev : r.history)
        hist.push_back({{"at", ev.at}, {"signature", ev.signature_index},
                        {"from", wire(ev.from)}, {"to", wire(ev.to)},
                        {"job", ev.job}, {"note", ev.note}});
    j["history"] = hist;
    return j.dump(2) + "\n";
}

bool decode_run(const std::string& text, PrintRun& out, std::string& error) {
    json j;
    try {
        j = json::parse(text);
    } catch (const std::exception& e) {
        error = std::string("run.json is not JSON: ") + e.what();
        return false;
    }
    auto fail = [&](const std::string& why) { error = "run.json: " + why; return false; };
    if (!j.is_object()) return fail("not an object");
    if (!j.contains("format") || !j["format"].is_number_integer() || j["format"].get<int>() != 1)
        return fail("unknown format version");

    PrintRun r;
    try {
        r.plan_pages = j.at("plan_pages").get<std::vector<int>>();
        for (const json& e : j.at("entries")) {
            RunEntry re;
            if (!from_wire(e.at("status").get<std::string>(), re.status))
                return fail("unknown status '" + e.at("status").get<std::string>() + "'");
            re.attempts = e.value("attempts", 0);
            re.last_job = e.value("last_job", 0);
            re.note     = e.value("note", std::string());
            r.entries.push_back(re);
        }
        if (r.entries.size() != r.plan_pages.size())
            return fail("entries and plan disagree in length");
        for (int i : j.value("order", std::vector<int>{})) {
            if (!r.valid_index(i)) return fail("order names signature " + std::to_string(i + 1) +
                                               " of " + std::to_string(r.signature_count()));
            r.order.push_back(i);
        }
        r.paused       = j.value("paused", false);
        r.pause_reason = j.value("pause_reason", std::string());
        for (const json& h : j.value("history", json::array())) {
            RunEvent ev;
            ev.at              = h.value("at", std::string());
            ev.signature_index = h.value("signature", 0);
            ev.job             = h.value("job", 0);
            ev.note            = h.value("note", std::string());
            if (!from_wire(h.value("from", std::string()), ev.from) ||
                !from_wire(h.value("to", std::string()), ev.to))
                return fail("history names an unknown status");
            r.history.push_back(ev);
        }
    } catch (const std::exception& e) {
        return fail(e.what());
    }
    out = std::move(r);
    return true;
}

bool save_run(const std::string& path, const PrintRun& r, std::string& error) {
    // Written beside, then renamed over: a power cut mid-write -- the very case
    // this file exists for -- must leave the previous run, not half of this one.
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) { error = "cannot write " + tmp; return false; }
        f << encode_run(r);
        f.flush();
        if (!f) { error = "write failed: " + tmp; return false; }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) { error = "cannot replace " + path + ": " + ec.message(); return false; }
    return true;
}

bool load_run(const std::string& path, PrintRun& out, bool& found, std::string& error) {
    found = false;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return true;
    std::ifstream f(path, std::ios::binary);
    if (!f) { error = "cannot read " + path; return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    found = true;
    return decode_run(ss.str(), out, error);
}

}  // namespace quire::core
