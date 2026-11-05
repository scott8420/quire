#include "core/Project.hpp"

#include "core/Profiles.hpp"
#include "json.hpp"

#include <filesystem>
#include <fstream>
#include <cstdio>
#include <sstream>

namespace fs = std::filesystem;
using nlohmann::json;

namespace quire::core {
namespace {

// ── Enum <-> wire name ───────────────────────────────────────────────────────
// Same discipline as core/Profiles: these are a FILE FORMAT, kept apart from
// the display strings in Binding.cpp, which are prose and free to be reworded.
const char* wire(BindingMethod b) {
    return b == BindingMethod::Perfect ? "perfect" : "sewn";
}

// Returns false rather than guessing. There is no `Unknown` binding to fall to,
// and the method decides which signature sizes exist at all -- a future build's
// third method loading silently as sewn would attach a constraint table to a
// book it does not describe. See Project.hpp.
bool binding_from_wire(const std::string& s, BindingMethod& out) {
    if (s == "sewn")    { out = BindingMethod::Sewn;    return true; }
    if (s == "perfect") { out = BindingMethod::Perfect; return true; }
    return false;
}

double num(const json& j, const char* k, double d = 0.0) {
    auto it = j.find(k);
    return (it != j.end() && it->is_number()) ? it->get<double>() : d;
}
int intg(const json& j, const char* k, int d = 0) {
    auto it = j.find(k);
    return (it != j.end() && it->is_number_integer()) ? it->get<int>() : d;
}
bool boolean(const json& j, const char* k, bool d = false) {
    auto it = j.find(k);
    return (it != j.end() && it->is_boolean()) ? it->get<bool>() : d;
}
std::string str(const json& j, const char* k, const char* d = "") {
    auto it = j.find(k);
    return (it != j.end() && it->is_string()) ? it->get<std::string>()
                                              : std::string(d);
}

// Paper and Press go through the SINGLE-RECORD ENCODERS rather than being
// re-serialised here. That is what they were exposed for at s006, and the
// round-trip through a string is the price of having exactly one description of
// a Paper in the project instead of two that can drift. The parse re-inflates
// it as a nested object, so the file reads as a file rather than as JSON with
// JSON quoted inside it.
json paper_node(const Paper& p) { return json::parse(encode_paper(p)); }
json press_node(const Press& p) { return json::parse(encode_press(p)); }

}  // namespace

const char* source_state_name(SourceState s) {
    switch (s) {
        case SourceState::Found:     return "found";
        case SourceState::Relocated: return "found beside the project";
        case SourceState::Unset:     return "none recorded yet";
        case SourceState::Missing:   break;
    }
    return "missing";
}

const char* extent_check_name(ExtentCheck c) {
    switch (c) {
        case ExtentCheck::Matches: return "matches";
        case ExtentCheck::Differs: return "differs";
        case ExtentCheck::Unknown: break;
    }
    return "unknown";
}

ExtentCheck check_extent(const Project& p, int actual_pages) {
    // 0 on either side is "nobody recorded this", NOT "the manuscript is
    // empty". A project written before the extent was stored must not report
    // that Scott's book shrank to nothing.
    if (p.source_pages <= 0 || actual_pages <= 0) return ExtentCheck::Unknown;
    return p.source_pages == actual_pages ? ExtentCheck::Matches
                                          : ExtentCheck::Differs;
}

SourceLocation resolve_source(const Project& p, const std::string& project_file) {
    SourceLocation loc;
    // Unset, not Missing: an empty project has not lost anything (Project.hpp).
    if (p.source_pdf.empty()) { loc.state = SourceState::Unset; return loc; }
    loc.state = SourceState::Missing;

    std::error_code ec;
    const fs::path recorded(p.source_pdf);
    const fs::path folder = fs::path(project_file).parent_path();

    // 1. Exactly where the record says -- and for a RELATIVE path, that means
    //    relative to the project, never to wherever the app happened to be
    //    launched from. Checking the working directory first was a real bug
    //    here: a stray `bright-hours-v3.pdf` in Scott's home folder would have
    //    been opened in place of the copy inside the archive, and the audit
    //    would have reported the archive intact while reading somebody else's
    //    pages. It also made the ordinary case report as `Relocated`, which is
    //    how it was caught -- the state name was wrong before the behaviour
    //    was known to be.
    const fs::path at_record =
        recorded.is_absolute() || folder.empty() ? recorded : folder / recorded;
    if (fs::is_regular_file(at_record, ec)) {
        loc.state = SourceState::Found;
        loc.path  = at_record.string();
        return loc;
    }
    // 2. Not there, but a file of that NAME is beside the project. Reported as
    //    Relocated rather than Found, because it is not provably the same file
    //    and the difference is worth a line.
    if (!folder.empty()) {
        const fs::path beside = folder / recorded.filename();
        if (fs::is_regular_file(beside, ec)) {
            loc.state = SourceState::Relocated;
            loc.path  = beside.string();
            return loc;
        }
    }
    return loc;
}

std::vector<std::string> Project::problems() const {
    std::vector<std::string> out;

    if (source_pdf.empty())
        out.push_back("no manuscript recorded");

    if (plan.empty()) {
        out.push_back("no signature plan");
    } else {
        // The gatherings must tile the book from page 1 with no gap and no
        // overlap. A plan that does not is not a rounding error -- it is pages
        // that would print twice or not at all.
        int expect = 1;
        bool contiguous = true;
        for (const auto& s : plan.signatures) {
            if (s.start_page != expect) { contiguous = false; break; }
            expect += s.pages;
        }
        if (!contiguous)
            out.push_back("the gatherings do not tile the book from page 1");

        if (!plan.valid(binding))
            out.push_back(std::string("the plan holds a gathering too small for ")
                          + binding_name(binding) + " binding");

        if (plan.content_pages > plan.total_pages())
            out.push_back("the plan is shorter than the text it is meant to hold");
    }

    if (paper.width_pt <= 0.0 || paper.height_pt <= 0.0)
        out.push_back("the stock has no size recorded");

    if (paper.width_pt > 0.0 && !press.accepts(paper))
        out.push_back("the press cannot take this stock");

    if (source_width_pt <= 0.0 || source_height_pt <= 0.0)
        out.push_back("the page size of the manuscript was never recorded");

    return out;
}

std::string Project::summary() const {
    std::ostringstream o;
    o << plan.content_pages << "pp";
    if (!plan.empty()) o << ", " << plan.summary();
    o << ", " << binding_name(binding);
    if (!paper.name.empty()) o << " -- " << paper.name;
    return o.str();
}

std::string encode_project(const Project& p) {
    json sigs = json::array();
    for (const auto& s : p.plan.signatures)
        sigs.push_back(json{{"start_page", s.start_page}, {"pages", s.pages}});

    const json j{
        {"format",             kProjectFormat},
        {"title",              p.title},
        {"notes",              p.notes},
        {"created_on",         p.created_on},
        {"modified_on",        p.modified_on},

        {"source_pdf",         p.source_pdf},
        {"source_origin",      p.source_origin},
        {"source_pages",       p.source_pages},
        {"source_width_pt",    p.source_width_pt},
        {"source_height_pt",   p.source_height_pt},

        {"binding",            wire(p.binding)},
        {"content_pages",      p.plan.content_pages},
        {"signatures",         sigs},

        {"paper",              paper_node(p.paper)},
        {"press",              press_node(p.press)},

        {"apply_creep",        p.apply_creep},
        {"creep_threshold_pt", p.creep_threshold_pt},

        {"basename",           p.basename},

        // s010 3b: the collating marks, per book.
        // s011: the trim, per book. Waste left `marks` here.
        {"trim", {{"waste_pt", p.waste_pt}}},
        {"marks", {{"enabled", p.marks.enabled},
                   {"kettle_pt", p.marks.kettle_pt}, {"clearance_pt", p.marks.clearance_pt},
                   {"width_pt", p.marks.width_pt}, {"min_step_pt", p.marks.min_step_pt},
                   {"gray", p.marks.gray}}},
    };
    return j.dump(2);
}

bool decode_project(const std::string& text, Project& out, std::string& error) {
    error.clear();

    json j;
    try {
        j = json::parse(text);
    } catch (const std::exception& e) {
        error = std::string("not a readable project file: ") + e.what();
        return false;
    }
    if (!j.is_object()) {
        error = "not a project file -- the top level is not an object";
        return false;
    }

    // A file with no format stamp is not a Quire project. Guessing that it is
    // one written before stamps existed would be guessing about a format that
    // never shipped.
    auto fit = j.find("format");
    if (fit == j.end() || !fit->is_number_integer()) {
        error = "not a project file -- no format version";
        return false;
    }
    const int format = fit->get<int>();
    if (format > kProjectFormat) {
        error = "this project was written by a newer Quire (format "
              + std::to_string(format) + "; this build reads "
              + std::to_string(kProjectFormat) + ")";
        return false;
    }
    if (format < 1) {
        error = "unreadable format version " + std::to_string(format);
        return false;
    }

    Project p;
    p.title            = str(j, "title");
    p.notes            = str(j, "notes");
    p.created_on       = str(j, "created_on");
    p.modified_on      = str(j, "modified_on");

    p.source_pdf       = str(j, "source_pdf");
    p.source_origin    = str(j, "source_origin");
    p.source_pages     = intg(j, "source_pages");
    p.source_width_pt  = num(j, "source_width_pt");
    p.source_height_pt = num(j, "source_height_pt");

    const std::string b = str(j, "binding");
    if (!binding_from_wire(b, p.binding)) {
        error = "unknown binding method \"" + b + "\"";
        return false;
    }

    p.plan.content_pages = intg(j, "content_pages");
    auto sit = j.find("signatures");
    if (sit == j.end() || !sit->is_array()) {
        error = "the project has no signature list";
        return false;
    }
    for (const auto& e : *sit) {
        if (!e.is_object()) continue;
        Signature s;
        s.start_page = intg(e, "start_page", 0);
        s.pages      = intg(e, "pages", 0);
        // A gathering with no extent is not a short gathering, it is a corrupt
        // record, and silently dropping it would shorten the book by exactly
        // the pages nobody would then go looking for.
        if (s.start_page < 1 || s.pages <= 0) {
            error = "the project holds a gathering with no extent";
            return false;
        }
        p.plan.signatures.push_back(s);
    }

    auto pit = j.find("paper");
    if (pit == j.end() || !pit->is_object() ||
        !decode_paper(pit->dump(), p.paper)) {
        error = "the project's stock record is missing or unreadable";
        return false;
    }
    auto rit = j.find("press");
    if (rit == j.end() || !rit->is_object() ||
        !decode_press(rit->dump(), p.press)) {
        error = "the project's press record is missing or unreadable";
        return false;
    }

    p.apply_creep        = boolean(j, "apply_creep", true);
    // A threshold of 0 on the wire would mean "compensate every measurable
    // push-out", which is a real setting; a MISSING one means the file predates
    // the field, and the shipped default is the honest answer for that.
    const auto tit = j.find("creep_threshold_pt");
    p.creep_threshold_pt = (tit != j.end() && tit->is_number())
                               ? tit->get<double>()
                               : kCreepThresholdPt;

    p.basename = str(j, "basename");

    // s010 3b: absent in older files -> the shipped defaults (Scott's bench).
    if (auto mit = j.find("marks"); mit != j.end() && mit->is_object()) {
        const MarkSettings d;
        p.marks.enabled      = boolean(*mit, "enabled", d.enabled);
        p.marks.waste_pt     = num(*mit, "waste_pt", d.waste_pt);
        p.marks.kettle_pt    = num(*mit, "kettle_pt", d.kettle_pt);
        p.marks.clearance_pt = num(*mit, "clearance_pt", d.clearance_pt);
        p.marks.width_pt     = num(*mit, "width_pt", d.width_pt);
        p.marks.min_step_pt  = num(*mit, "min_step_pt", d.min_step_pt);
        p.marks.gray         = num(*mit, "gray", d.gray);
    }
    // s011: the trim. An s010 file carries waste only under `marks`.
    if (auto tit = j.find("trim"); tit != j.end() && tit->is_object())
        p.waste_pt = num(*tit, "waste_pt", p.marks.waste_pt);
    else
        p.waste_pt = p.marks.waste_pt;
    p.marks.waste_pt = p.waste_pt;

    out = p;
    return true;
}

bool save_project(const std::string& file, const Project& p, std::string& error) {
    error.clear();
    try {
        const auto dir = fs::path(file).parent_path();
        if (!dir.empty()) fs::create_directories(dir);
    } catch (const std::exception& e) {
        error = std::string("cannot create the project folder: ") + e.what();
        return false;
    }
    std::ofstream f(file);
    if (!f) {
        error = "cannot write " + file;
        return false;
    }
    f << encode_project(p) << "\n";
    if (!f) {
        error = "failed writing " + file;
        return false;
    }
    return true;
}

bool load_project(const std::string& file, Project& out, std::string& error) {
    error.clear();
    std::ifstream f(file);
    if (!f) {
        // Distinct from a parse failure on purpose. "There is no file" and
        // "the file is not a project" send Scott to different places.
        error = "cannot open " + file;
        return false;
    }
    std::ostringstream buf;
    buf << f.rdbuf();
    return decode_project(buf.str(), out, error);
}


// ── The layout, spelled once ─────────────────────────────────────────────────
ProjectLayout layout_for(const std::string& folder, const Project& p) {
    ProjectLayout L;
    const fs::path root(folder);
    L.folder         = root.string();
    L.project_file   = (root / kProjectFileName).string();
    L.signatures_dir = (root / kSignaturesFolder).string();
    L.run_file       = (root / "run.json").string();
    // `source_pdf` is a filename by construction, but a project hand-edited to
    // hold a path must not be able to point the manuscript outside the folder.
    // Taking the filename is not a correction of Scott's data -- it is the
    // layout refusing to be talked out of being self-contained.
    if (!p.source_pdf.empty())
        L.manuscript = (root / fs::path(p.source_pdf).filename()).string();
    return L;
}

std::string signature_filename(const std::string& basename,
                               int signature_number, int signature_count) {
    int width = 2;
    for (int n = signature_count; n >= 100; n /= 10) ++width;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%0*d", width, signature_number);
    return basename + "-sig" + buf + ".pdf";
}

bool adopt_manuscript(const std::string& folder, Project& p,
                      const std::string& source_pdf_path, std::string& error) {
    error.clear();
    if (folder.empty())         { error = "no project folder given";   return false; }
    if (source_pdf_path.empty()){ error = "no manuscript to copy in";  return false; }

    std::error_code ec;
    const fs::path src(source_pdf_path);
    if (!fs::is_regular_file(src, ec)) {
        error = "no such manuscript: " + source_pdf_path;
        return false;
    }

    const fs::path root(folder);
    if (!fs::create_directories(root, ec) && !fs::is_directory(root, ec)) {
        error = "cannot create the project folder: " + folder;
        return false;
    }
    ec.clear();

    const fs::path dest = root / src.filename();
    // Copying the manuscript is the whole point of the folder, so a failure
    // here is a failure to adopt it -- not a project with a note attached. Half
    // an archive is worse than none, because it looks finished.
    if (!fs::equivalent(src, dest, ec)) {
        ec.clear();
        fs::copy_file(src, dest, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "cannot copy the manuscript into the project: " + ec.message();
            return false;
        }
    }
    ec.clear();

    p.source_pdf    = dest.filename().string();
    p.source_origin = fs::absolute(src, ec).string();
    if (ec) p.source_origin = source_pdf_path;
    if (p.basename.empty()) p.basename = dest.stem().string();
    return true;
}

bool create_project(const std::string& folder, Project& p,
                    const std::string& source_pdf_path, std::string& error) {
    error.clear();
    if (folder.empty()) { error = "no project folder given"; return false; }

    std::error_code ec;
    const fs::path root(folder);
    // Adopting a folder that already holds a project is how one book's
    // signatures end up in another book's archive. Refuse and say which.
    if (fs::exists(root / kProjectFileName, ec)) {
        error = "that folder already holds a project";
        return false;
    }
    if (!fs::create_directories(root, ec) && !fs::is_directory(root, ec)) {
        error = "cannot create the project folder: " + folder;
        return false;
    }

    // An EMPTY project is a legitimate outcome (Project.hpp): Scott names a
    // folder now and puts the book in later, and Save Project is what puts it
    // in. So the manuscript is copied only when there is one, and the record is
    // written either way.
    if (!source_pdf_path.empty() &&
        !adopt_manuscript(folder, p, source_pdf_path, error))
        return false;
    ec.clear();

    if (!fs::create_directories(root / kSignaturesFolder, ec) &&
        !fs::is_directory(root / kSignaturesFolder, ec)) {
        error = "cannot create the signatures folder";
        return false;
    }

    return save_project((root / kProjectFileName).string(), p, error);
}

bool open_project(const std::string& folder, Project& out, std::string& error) {
    return load_project((fs::path(folder) / kProjectFileName).string(), out, error);
}

std::string ProjectAudit::line() const {
    std::ostringstream o;
    if (!folder_exists)            return "the project folder is not there";
    if (!project_file_exists)      return "no project record in that folder";
    if (manuscript == SourceState::Unset)
        return "no manuscript yet -- open a PDF and save to put one in";
    if (manuscript == SourceState::Missing)
        return "the manuscript is missing -- this archive cannot rebuild the book";
    if (manuscript == SourceState::Relocated)
        o << "manuscript recovered by name; ";
    if (signatures_expected == 0) { o << "no gatherings planned"; return o.str(); }
    o << signatures_present << " of " << signatures_expected
      << (signatures_expected == 1 ? " signature" : " signatures") << " printed";
    return o.str();
}

ProjectAudit audit_project(const std::string& folder, const Project& p) {
    ProjectAudit a;
    std::error_code ec;
    const ProjectLayout L = layout_for(folder, p);

    a.folder_exists       = fs::is_directory(L.folder, ec);
    a.project_file_exists = fs::is_regular_file(L.project_file, ec);

    const SourceLocation loc = resolve_source(p, L.project_file);
    a.manuscript      = loc.state;
    a.manuscript_path = loc.path;

    a.signatures_expected = p.plan.signature_count();
    for (int i = 1; i <= a.signatures_expected; ++i) {
        const fs::path f = fs::path(L.signatures_dir) /
                           signature_filename(p.basename, i, a.signatures_expected);
        if (fs::is_regular_file(f, ec)) ++a.signatures_present;
        else                            a.signatures_missing.push_back(i);
    }
    return a;
}

}  // namespace quire::core
