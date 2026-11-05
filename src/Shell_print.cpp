// Shell_print.cpp -- s010: printing the signatures (req 8's other half).
//
// The run is core::PrintRun; this file is its hands. It does four things:
//   - keeps m_run in step with the open project (run.json) and the plan;
//   - on Print..., queues the range, exports the signatures, and shows the
//     system dialog ONCE, preset exactly as the calibration sheet was;
//   - sends one signature as one job, and when the print system hands it on,
//     STOPS for Scott's Accept or Reprint (ARCHITECTURE: the machine handles
//     mechanical faults, Scott handles judgement);
//   - saves run.json after every transition.
//
// What the GTK callback means, honestly: the job reached the print system,
// not that the sheets are out. That is why the review step exists at all, and
// chunk 3 (the CUPS watch) is where jams get seen.
#include "Shell.hpp"

#include "Log.hpp"
#include "core/Project.hpp"
#include "export/SignatureExport.hpp"
#include "PrintSpool.hpp"
#include "PressEditor.hpp"
#include "core/Profiles.hpp"
#include <gtkmm/stringlist.h>

#include <gtk/gtkunixprint.h>
#include <glibmm/main.h>
#include <glibmm/markup.h>
#include <gtkmm/adjustment.h>
#include <gtkmm/alertdialog.h>
#include <gtkmm/separator.h>

#include <ctime>
#include <filesystem>

namespace quire {
namespace {

std::string stamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
    return buf;
}

std::string two(int n) { return (n < 10 ? "0" : "") + std::to_string(n); }

const char* sides_words(Gtk::PrintDuplex d) {
    switch (d) {
        case Gtk::PrintDuplex::VERTICAL:   return "two-sided, short-edge flip";
        case Gtk::PrintDuplex::HORIZONTAL: return "two-sided, LONG-edge flip";
        case Gtk::PrintDuplex::SIMPLEX:    break;
    }
    return "one-sided";
}

}  // namespace

// ── Keeping the run in step ─────────────────────────────────────────────────
void Shell::sync_run() {  // helper: the run follows the project and the plan
    if (!project_open()) {
        m_run = core::PrintRun{};
        m_run_folder.clear();
        m_run_problem.clear();
        m_run_stale = false;
        fill_run_ui();
        return;
    }
    if (m_run_folder != m_project_folder) {
        m_run_folder = m_project_folder;
        m_run_problem.clear();
        m_run_printer.reset();   // a different book: choose the printer again
        const auto L = core::layout_for(m_project_folder, m_project);
        core::PrintRun r;
        bool found = false;
        std::string err;
        if (!core::load_run(L.run_file, r, found, err)) {
            // Report, don't destroy: the unreadable file is set aside under a
            // name that says so, and the page says where it went.
            const std::string aside = L.run_file + ".unreadable";
            std::error_code ec;
            std::filesystem::rename(L.run_file, aside, ec);
            m_run_problem = "run.json could not be read (" + err + "). It was kept as " +
                            std::filesystem::path(aside).filename().string() +
                            "; this is a fresh run.";
            if (auto lg = log::get(log::Area::Shell)) lg->error("run: {}", err);
            r = core::make_run(m_plan);
        } else if (!found) {
            r = core::make_run(m_plan);
        } else {
            const int n = core::recover(r, stamp());
            if (n > 0) {
                m_run = r;
                save_run_now();
                m_run_status.set_text("The last run stopped with a signature at the printer. "
                                      "It is waiting for your review — check the tray.");
            }
        }
        m_run = r;
    }
    m_run_stale = !m_plan.empty() && !core::matches(m_run, m_plan);
    // A run nothing has happened in is not history -- it was only made against
    // whatever plan was current when the folder opened. Remake it, unsaved.
    if (m_run_stale && m_run.history.empty()) {
        m_run = core::make_run(m_plan);
        m_run_stale = false;
    }
    fill_run_ui();
}

void Shell::save_run_now() {  // helper: persist after a transition
    if (!project_open()) return;
    const auto L = core::layout_for(m_project_folder, m_project);
    std::string err;
    if (!core::save_run(L.run_file, m_run, err)) {
        m_run_status.set_text("Could not save the run: " + err);
        if (auto lg = log::get(log::Area::Shell)) lg->error("run save: {}", err);
    }
}

std::string Shell::run_file_for(int i) const {  // helper: the signature's exported PDF
    const auto L = core::layout_for(m_project_folder, m_project);
    return (std::filesystem::path(L.signatures_dir) /
            core::signature_filename(m_project.basename, i + 1, m_run.signature_count()))
        .string();
}

// ── The page ────────────────────────────────────────────────────────────────
void Shell::fill_run_ui() {  // helper: rows, tally, review panel, sensitivity
    const int n = m_plan.signature_count();
    const bool can = project_open() && !m_book.empty() && !m_run_stale &&
                     imposition_paper() && imposition_press();

    // The range spins follow the plan's length.
    for (auto* s : {&m_run_from, &m_run_to}) {
        auto adj = s->get_adjustment();
        if (adj && static_cast<int>(adj->get_upper()) != std::max(n, 1)) {
            adj->set_upper(std::max(n, 1));
            if (s == &m_run_to) s->set_value(std::max(n, 1));
        }
        s->set_sensitive(can && m_run_active < 0);
    }
    m_run_book.set_sensitive(can && m_run_active < 0);

    const int waiting = core::waiting_on(m_run);
    const bool reviewing = waiting >= 0 && m_run_active < 0 &&
                           m_run.entries[static_cast<size_t>(waiting)].status ==
                               core::RunStatus::AwaitingReview;
    m_run_print.set_sensitive(can && m_run_active < 0 && !reviewing);

    // The review panel: the one thing on this page that is a question.
    m_run_review.set_visible(reviewing && !m_run_stale);
    if (reviewing) {
        const auto& e = m_run.entries[static_cast<size_t>(waiting)];
        std::string t = "<span size='x-large' weight='bold'>Signature " +
                        std::to_string(waiting + 1) + " of " + std::to_string(n) +
                        " is out.</span>";
        if (!e.note.empty())
            t += "\n<span weight='bold'>" + Glib::Markup::escape_text(e.note).raw() + "</span>";
        t += "\nCheck it — registration, toner, nothing creased — then:";
        m_run_review_title.set_markup(t);
    }

    const bool has_queue = core::next_to_print(m_run) >= 0 || m_run.paused;
    m_run_stop.set_visible(!m_run.paused && (m_run_active >= 0 || has_queue || reviewing));
    m_run_continue.set_visible(m_run.paused);
    m_run_continue.set_sensitive(can);
    m_run_restart.set_visible(m_run_stale);

    // Tally line.
    std::string tally;
    if (m_run_stale)
        tally = "<b>This run was made for a different signature plan (" +
                std::to_string(m_run.signature_count()) + " signatures; the book now has " +
                std::to_string(n) + ").</b> Start a new run; the old one is kept beside it.";
    else if (m_run.signature_count() > 0)
        tally = "<b>" + Glib::Markup::escape_text(m_run.summary()).raw() + "</b>" +
                (m_run.paused ? "  ·  stopped" : "");
    if (!m_run_problem.empty())
        tally += "\n" + Glib::Markup::escape_text(m_run_problem).raw();
    m_run_tally.set_markup(tally);

    // Rows: one per signature.
    while (auto* c = m_run_rows.get_first_child()) m_run_rows.remove(*c);
    if (m_run_stale) return;
    for (int i = 0; i < m_run.signature_count() && i < n; ++i) {
        const auto& e = m_run.entries[static_cast<size_t>(i)];
        const auto& sig = m_plan.signatures[static_cast<size_t>(i)];
        const char* glyph = "·";
        const char* cls = "dim-label";
        switch (e.status) {
            case core::RunStatus::Accepted:       glyph = "✓"; cls = "success"; break;
            case core::RunStatus::AwaitingReview: glyph = "?";      cls = "accent";  break;
            case core::RunStatus::Printing:       glyph = "▶"; cls = "accent";  break;
            case core::RunStatus::Failed:         glyph = "!";      cls = "error";   break;
            case core::RunStatus::Reprint:        glyph = "↻"; cls = "warning"; break;
            case core::RunStatus::Pending:        break;
        }
        auto cell = [&](const std::string& markup, int col, bool dim = false) {
            auto* l = Gtk::make_managed<Gtk::Label>();
            l->set_markup(markup);
            l->set_xalign(0.0f);
            if (dim) l->add_css_class("dim-label");
            m_run_rows.attach(*l, col, i);
            return l;
        };
        auto* g = cell(std::string("<b>") + glyph + "</b>", 0);
        g->add_css_class(cls);
        g->set_xalign(0.5f);
        cell("Signature " + two(i + 1), 1);
        cell("pp " + std::to_string(sig.start_page) + "–" + std::to_string(sig.last_page()), 2, true);
        auto* st = cell(std::string(e.status == core::RunStatus::Pending ? "" : "<b>") +
                        core::run_status_name(e.status) +
                        (e.status == core::RunStatus::Pending ? "" : "</b>"), 3);
        if (e.status != core::RunStatus::Pending) st->add_css_class(cls);
        cell(e.attempts > 1 ? "printed " + std::to_string(e.attempts) + "×"
                            : (e.attempts == 1 ? "printed once" : ""), 4, true);
        cell(Glib::Markup::escape_text(e.note).raw(), 5, true);
    }
}

// ── Starting a run ──────────────────────────────────────────────────────────
void Shell::on_run_print() {  // handler: queue the range, export, show the dialog once
    if (!project_open() || m_book.empty() || m_run_stale) return;
    const core::Paper* paper = imposition_paper();
    const core::Press* press = imposition_press();
    if (!paper || !press) return;

    const int n = m_plan.signature_count();
    int a = static_cast<int>(m_run_from.get_value()), b = static_cast<int>(m_run_to.get_value());
    if (a > b) std::swap(a, b);
    a = std::clamp(a, 1, n);
    b = std::clamp(b, 1, n);
    std::vector<int> idx;
    for (int k = a; k <= b; ++k) idx.push_back(k - 1);
    // The whole book resumes: what you accepted stays accepted. A range or one
    // signature named by hand means print THOSE, accepted or not.
    const bool whole = (a == 1 && b == n);
    const int will = core::queue(m_run, idx, !whole, stamp());
    save_run_now();
    if (will == 0) {
        m_run_status.set_text(whole ? "Every signature is accepted — nothing to print."
                                    : "Nothing in that range to print.");
        fill_run_ui();
        return;
    }

    // Export first: the files are what goes to the printer, and they are
    // written fresh so the run prints the book as it stands now -- with the
    // press's current scale and centring.
    const auto L   = core::layout_for(m_project_folder, m_project);
    const auto loc = core::resolve_source(m_project, L.project_file);
    if (!loc.found()) {
        m_run_status.set_text("The manuscript is missing from the project folder; "
                              "there are no pages to print.");
        fill_run_ui();
        return;
    }
    exporter::ExportOptions opt;
    opt.source_pdf = loc.path;
    opt.out_dir    = L.signatures_dir;
    opt.basename   = m_project.basename;
    const auto res = exporter::export_signatures(m_book, opt);
    if (!res.ok) {
        m_run_status.set_text("Could not write the signatures: " + res.error);
        if (auto lg = log::get(log::Area::Shell)) lg->error("run export: {}", res.error);
        fill_run_ui();
        return;
    }
    if (auto lg = log::get(log::Area::Shell))
        lg->info("run: queued {} (sigs {}-{}), exported {}", will, a, b, res.summary());

    m_run_status.set_text(std::to_string(will) + (will == 1 ? " signature" : " signatures") +
                          " ready. Choose the printer.");
    fill_run_ui();
    open_run_dialog();
}

void Shell::open_run_dialog() {  // helper: the preset dialog, for a run
    const core::Paper* paper = imposition_paper();
    const core::Press* press = imposition_press();
    if (!paper || !press) return;

    if (!m_print_settings) m_print_settings = Gtk::PrintSettings::create();
    auto ps = m_print_settings->copy();
    Glib::RefPtr<Gtk::PageSetup> setup;
    const Gtk::PrintDuplex want = preset_print(*paper, *press, ps, setup);

    m_print_dialog = std::make_unique<Gtk::PrintUnixDialog>(*this, "Print signatures");
    m_print_dialog->set_modal(true);
    m_print_dialog->set_hide_on_close(true);
    m_print_dialog->set_settings(ps);
    m_print_dialog->set_page_setup(setup);
    m_print_dialog->signal_response().connect([this, want](int response) {
        m_print_dialog->hide();
        if (response != Gtk::ResponseType::OK) {
            core::pause(m_run, "not sent — the dialog was cancelled");
            save_run_now();
            m_run_status.set_text("Not printed. Continue opens the dialog again.");
            fill_run_ui();
            return;
        }
        m_run_printer  = m_print_dialog->get_selected_printer();
        m_run_settings = m_print_dialog->get_settings();
        m_run_setup    = m_print_dialog->get_page_setup();
        if (!m_run_printer || !m_run_settings) return;
        m_print_settings = m_run_settings;   // the next print opens where this one left off

        const auto got = m_run_settings->get_duplex();
        std::string warn;
        if (got != want) warn += " That is not the flip Quire set — backs may land wrong.";
        if (std::abs(m_run_settings->get_scale() - 100.0) > 1e-6)
            warn += " The dialog scale is not 100%; the press correction is already in the pages.";
        m_run_status.set_text("Printing to " + m_run_printer->get_name() + " — " +
                              sides_words(got) + "." + warn);

        if (const core::Press* p = imposition_press(); p && p->queue != m_run_printer->get_name().raw()) {
            const std::string name = m_run_printer->get_name().raw();
            change_press([&](core::Press& q) { q.queue = name; }, "queue");
        }
        run_next();
    });
    m_print_dialog->show();
}

// ── One signature, one job ──────────────────────────────────────────────────
void Shell::run_next() {  // helper: send the next signature, or stop and say why
    if (m_run_active >= 0) return;
    const int i = core::next_to_print(m_run);
    if (i < 0) {
        if (core::waiting_on(m_run) < 0 && !m_run.paused &&
            m_run.count(core::RunStatus::Accepted) == m_run.signature_count())
            m_run_status.set_text("Every signature is accepted. The book is printed.");
        else if (core::waiting_on(m_run) < 0 && !m_run.paused)
            m_run_status.set_text("The run is done: " + m_run.summary() + ".");
        fill_run_ui();
        return;
    }
    if (!m_run_printer) {   // after a restart: the printer has to be chosen again
        open_run_dialog();
        return;
    }
    // THE PRINTER'S MEMORY (Scott, s010): it holds about one gathering. Send
    // nothing while it is still working, and nothing into a fault.
    {
        const auto st = spool::printer_status(m_run_printer->get_name().raw());
        if (st.found) {
            const auto fault = core::classify_printer(st.reasons, st.state);
            if (fault.blocking) {
                core::pause(m_run, "printer: " + fault.words);
                save_run_now();
                m_run_status.set_text("The printer says: " + fault.words +
                                      ". Nothing was sent. Fix it, then Continue.");
                fill_run_ui();
                return;
            }
            if (st.state == 4) {   // processing: still busy with something
                m_run_status.set_text("Waiting for the printer to finish before sending "
                                      "signature " + std::to_string(i + 1) + "\u2026");
                Glib::signal_timeout().connect_seconds_once(
                    sigc::mem_fun(*this, &Shell::run_next), 3);
                return;
            }
        }
    }
    const std::string pdf = run_file_for(i);
    std::error_code ec;
    if (!std::filesystem::exists(pdf, ec)) {
        core::begin(m_run, i, 0, stamp());
        core::finished(m_run, i, false, "file missing: " +
                       std::filesystem::path(pdf).filename().string(), stamp());
        save_run_now();
        fill_run_ui();
        run_next();
        return;
    }

    // Unique per attempt, so the watch can never find last attempt's job.
    const std::string title = m_project.basename + " \u2014 signature " +
                              std::to_string(i + 1) + " of " +
                              std::to_string(m_run.signature_count()) + " \u00b7 " + stamp();
    m_run_title = title;
    m_run_queue = m_run_printer->get_name().raw();
    m_run_cups_job = 0;
    Glib::RefPtr<Gtk::PrintJob> job;
    try {
        job = Gtk::PrintJob::create(title, m_run_printer, m_run_settings, m_run_setup);
        job->set_source_file(pdf);
    } catch (const Glib::Error& e) {
        core::begin(m_run, i, 0, stamp());
        core::finished(m_run, i, false, std::string("refused: ") + e.what(), stamp());
        core::pause(m_run, "the print system refused a job");
        save_run_now();
        m_run_status.set_text(std::string("The print system refused signature ") +
                              std::to_string(i + 1) + ": " + e.what());
        fill_run_ui();
        return;
    }
    core::begin(m_run, i, 0, stamp());
    save_run_now();   // BEFORE sending: a power cut now must find it "printing"
    m_run_active = i;
    m_run_job = job;
    if (auto lg = log::get(log::Area::Shell))
        lg->info("run: sending signature {} ({}) to '{}'", i + 1, pdf, m_run_printer->get_name().raw());
    // The C API and the job held until done -- gtkmm's send() frees it under
    // GTK (ARCHITECTURE, "Printing goes through the system dialog").
    gtk_print_job_send(job->gobj(), &Shell::run_job_done, this, nullptr);
    m_run_status.set_text("Sending signature " + std::to_string(i + 1) + " of " +
                          std::to_string(m_run.signature_count()) + "…");
    fill_run_ui();
}

void Shell::run_job_done(GtkPrintJob*, void* self, const GError* error) {
    auto* sh = static_cast<Shell*>(self);
    const int i = sh->m_run_active;
    // Released on the next idle, not inside GTK's own bookkeeping for it.
    Glib::signal_idle().connect_once([sh]() { sh->m_run_job.reset(); });
    if (i < 0) return;
    if (error) {
        sh->finish_watch(false, std::string(error->message));
        return;
    }
    // GTK says the job reached the print system -- not that the sheets are out.
    // From here cupsd is asked, every two seconds, until the job is finished
    // AND the printer is idle again (chunk 3).
    if (auto lg = log::get(log::Area::Shell))
        lg->info("run: signature {} handed to the print system; watching", i + 1);
    sh->m_run_t0 = g_get_monotonic_time();
    sh->m_run_status.set_text("Signature " + std::to_string(i + 1) + " is at the printer\u2026");
    sh->m_run_poll = Glib::signal_timeout().connect_seconds(
        sigc::mem_fun(*sh, &Shell::run_poll), 2);
}

bool Shell::run_poll() {  // helper: one look at cupsd while a signature is out
    const int i = m_run_active;
    if (i < 0) return false;
    const auto st = spool::printer_status(m_run_queue);
    if (!st.found) {   // not a CUPS queue (print to file): nothing to watch
        finish_watch(true, "");
        return false;
    }
    const auto fault = core::classify_printer(st.reasons, st.state);
    if (fault.blocking && !m_run.paused) {
        core::pause(m_run, "printer: " + fault.words);
        save_run_now();
        if (auto lg = log::get(log::Area::Shell)) lg->warn("run: printer fault: {}", fault.words);
        fill_run_ui();
    }
    const std::string said = fault.words.empty() ? "" : " The printer says: " + fault.words + ".";

    if (m_run_cups_job == 0) {
        spool::JobState js = spool::JobState::Unknown;
        const int id = spool::find_job(m_run_queue, m_run_title, js);
        if (id > 0) {
            m_run_cups_job = id;
            m_run.entries[static_cast<size_t>(i)].last_job = id;
            save_run_now();
        } else if (g_get_monotonic_time() - m_run_t0 > 30 * G_USEC_PER_SEC) {
            finish_watch(true, "the print system never listed this job -- judge by the paper");
            return false;
        } else {
            return true;
        }
    }
    const spool::JobState js = spool::job_state(m_run_queue, m_run_cups_job);
    const std::string head = "Signature " + std::to_string(i + 1) + ", job " +
                             std::to_string(m_run_cups_job) + ": ";
    switch (js) {
        case spool::JobState::Completed:
            if (st.state == 4) {   // cupsd is done; the machine may not be
                m_run_status.set_text(head + "sent; the printer is still working." + said);
                return true;
            }
            finish_watch(true, "");
            return false;
        case spool::JobState::Canceled:
        case spool::JobState::Aborted:
            finish_watch(false, std::string("job ") + spool::job_state_name(js));
            return false;
        case spool::JobState::Stopped:
        case spool::JobState::Held:
            if (!m_run.paused) {
                core::pause(m_run, std::string("job ") + spool::job_state_name(js));
                save_run_now();
                fill_run_ui();
            }
            m_run_status.set_text(head + spool::job_state_name(js) + "." + said +
                                  " Nothing more is sent.");
            return true;
        default:
            m_run_status.set_text(head + spool::job_state_name(js) + "." + said +
                                  (fault.blocking ? " Clear it at the printer \u2014 the job "
                                                    "carries on when it does. Nothing more is "
                                                    "sent until you press Continue." : ""));
            return true;
    }
}

void Shell::finish_watch(bool ok, const std::string& note) {  // helper: the job is over
    const int i = m_run_active;
    m_run_active   = -1;
    m_run_cups_job = 0;
    if (i < 0) return;
    core::finished(m_run, i, ok, note, stamp());
    save_run_now();
    if (auto lg = log::get(log::Area::Shell)) {
        if (ok) lg->info("run: signature {} done at the printer", i + 1);
        else    lg->error("run: signature {} failed: {}", i + 1, note);
    }
    if (ok)
        m_run_status.set_text("Signature " + std::to_string(i + 1) +
                              " is out. Judge it." +
                              (m_run.paused ? " (The run is stopped; Continue after.)" : ""));
    else
        m_run_status.set_text("Signature " + std::to_string(i + 1) + " did not print: " + note +
                              ". It is marked failed; Print\u2026 queues it again.");
    fill_run_ui();
    sync_navigator_values();
    if (core::waiting_on(m_run) < 0) run_next();   // a failure does not hold the run
}

// ── Scott's calls ───────────────────────────────────────────────────────────
void Shell::on_run_accept() {  // handler: the eye says good
    const int i = core::waiting_on(m_run);
    if (i < 0 || !core::accept(m_run, i, stamp())) return;
    save_run_now();
    m_run_status.set_text("Signature " + std::to_string(i + 1) + " accepted.");
    sync_navigator_values();
    run_next();
}

void Shell::on_run_reprint() {  // handler: the eye says again
    const int i = core::waiting_on(m_run);
    if (i < 0 || !core::reprint(m_run, i, "judged at the bench", stamp())) return;
    save_run_now();
    m_run_status.set_text("Signature " + std::to_string(i + 1) + " goes again.");
    run_next();
}

void Shell::on_run_stop() {  // handler: pause after what is in flight
    core::pause(m_run, "stopped by you");
    save_run_now();
    m_run_status.set_text(m_run_active >= 0
        ? "Stopping after the signature already sent. Nothing more goes to the printer."
        : "Stopped. Nothing more goes to the printer until Continue.");
    fill_run_ui();
}

void Shell::on_run_continue() {  // handler: resume; the dialog again if needed
    core::resume(m_run);
    save_run_now();
    fill_run_ui();
    if (core::waiting_on(m_run) >= 0) return;   // the review panel is the next step
    if (!m_run_printer) { open_run_dialog(); return; }
    run_next();
}

void Shell::on_run_new() {  // handler: a stale run is kept aside, a fresh one starts
    if (!project_open()) return;
    const auto L = core::layout_for(m_project_folder, m_project);
    std::string t = stamp();
    for (char& c : t) if (c == ' ' || c == ':') c = '-';
    std::error_code ec;
    if (std::filesystem::exists(L.run_file, ec))
        std::filesystem::rename(L.run_file, L.folder + "/run-" + t + ".json", ec);
    m_run = core::make_run(m_plan);
    m_run_stale = false;
    save_run_now();
    m_run_status.set_text("A new run for " + std::to_string(m_plan.signature_count()) +
                          " signatures. The old one was kept as run-" + t + ".json.");
    fill_run_ui();
}

// ── s010 3b: collating mark settings ────────────────────────────────────────
core::MarkSettings Shell::live_marks() const {  // helper: the book's marks, handed its trim
    core::MarkSettings m = m_project.marks;
    m.waste_pt = m_project.waste_pt;   // s011: the trim owns the waste
    return m;
}

void Shell::sync_marks_ui() {  // helper: controls + stair note follow the book
    const core::MarkSettings m = live_marks();
    m_marks_syncing = true;
    m_marks_on.set_active(m.enabled);
    m_marks_gray.set_value(std::round(m.gray * 100.0));
    m_marks_kettle.set_value(m.kettle_pt / 72.0);
    m_marks_syncing = false;
    for (auto* w : {static_cast<Gtk::Widget*>(&m_marks_gray),
                    static_cast<Gtk::Widget*>(&m_marks_kettle)})
        w->set_sensitive(m.enabled);

    std::string note;
    if (!m.enabled) {
        note = "Off \u2014 the signatures carry nothing but pages.";
    } else if (m_plan.empty() || m_book.empty()) {
        note = "3/32\" across the fold of sheet 1 front, numbered, stepped down the spine.";
    } else {
        const double ph = m_book.sheets.front().left.height_pt;
        const auto L = core::mark_layout(m_plan.signature_count(), ph, m);
        char b[200];
        if (!L.fits)
            std::snprintf(b, sizeof b, "Does not fit: the kettle stitches leave less than one "
                          "1/4\" step on a %.2f\" page.", ph / 72.0);
        else if (L.cycles == 1)
            std::snprintf(b, sizeof b, "%.2f\" of stair between the kettle stitches \u2014 "
                          "a %.2f\" step for each of %d signatures.",
                          L.usable_pt / 72.0, L.step_pt / 72.0, m_plan.signature_count());
        else
            std::snprintf(b, sizeof b, "%.2f\" of stair \u2014 %d signatures run as %d "
                          "stairs of %d, %.2f\" a step; each stair starts over at the top.",
                          L.usable_pt / 72.0, m_plan.signature_count(), L.cycles,
                          L.per_cycle, L.step_pt / 72.0);
        note = b;
        note += " Save project keeps these for this book.";
    }
    m_marks_note.set_text(note);
}

void Shell::on_marks_changed() {  // handler: a mark setting moved
    if (m_marks_syncing) return;
    core::MarkSettings& m = m_project.marks;
    m.enabled  = m_marks_on.get_active();
    m.gray     = m_marks_gray.get_value() / 100.0;
    m.kettle_pt = m_marks_kettle.get_value() * 72.0;
    rebuild_imposition();   // the preview and the next export follow at once
}

// ── s011: the trim ──────────────────────────────────────────────────────────
void Shell::sync_trim_ui() {  // helper: the waste + the trimmed size
    m_trim_syncing = true;
    m_trim_waste.set_value(m_project.waste_pt / 72.0);
    m_trim_syncing = false;

    std::string note;
    if (m_book.empty()) {
        note = "Nothing prints in the waste \u2014 trimmed or deckle. "
               "The sheet view shows the trim; the printed files do not.";
    } else {
        const auto& sh = m_book.sheets.front();
        core::TrimRect l, r;
        bool ok = false;
        core::trim_rects(sh, m_project.waste_pt, l, r, ok);
        char b[240];
        if (!ok)
            std::snprintf(b, sizeof b, "The waste is wider than half the %.2f\" leaf.",
                          sh.fold_x_pt / 72.0);
        else
            std::snprintf(b, sizeof b, "A %.2f \u00d7 %.2f\" leaf trims to %.3f \u00d7 %.3f\". "
                          "Nothing prints in the waste \u2014 trimmed or deckle. "
                          "The sheet view shows the trim; the printed files do not.",
                          sh.fold_x_pt / 72.0, sh.height_pt / 72.0,
                          l.w_pt / 72.0, l.h_pt / 72.0);
        note = b;
    }
    m_trim_note.set_text(note);
}

void Shell::on_trim_changed() {  // handler: the waste moved
    if (m_trim_syncing) return;
    m_project.waste_pt = m_trim_waste.get_value() * 72.0;
    rebuild_imposition();   // the marks and the view's trim follow at once
}

// ── s010 chunk 4: the printer editor ───────────────────────────────────────
void Shell::on_press_edit() {  // handler: open the printer editor
    if (!m_press_editor) {
        m_press_editor = std::make_unique<PressEditor>(*this);
        m_press_editor->signal_saved().connect(sigc::mem_fun(*this, &Shell::on_press_saved));
    }
    const auto sel = m_press_drop.get_selected();
    m_press_editor->edit(m_presses, sel == GTK_INVALID_LIST_POSITION ? 0 : static_cast<int>(sel));
}

void Shell::on_press_saved(const std::vector<core::Press>& lib, int selected) {
    // DISK FIRST, as the stock editor does.
    if (!core::save_presses(m_presses_file, lib)) {
        if (auto lg = log::get(log::Area::Shell))
            lg->error("press: could not write {}", m_presses_file);
        auto alert = Gtk::AlertDialog::create("The printers were not saved");
        alert->set_detail("Quire could not write " + m_presses_file + ". Nothing was changed.");
        alert->show(*this);
        return;
    }
    m_presses = lib;
    const std::string keep = (selected >= 0 && selected < static_cast<int>(m_presses.size()))
                                 ? m_presses[static_cast<size_t>(selected)].name : std::string();
    reload_press_drop(keep);
    if (auto lg = log::get(log::Area::Shell))
        lg->info("press: saved {} printer(s) to {}", m_presses.size(), m_presses_file);
    rebuild_imposition();   // duplex and sheet size reach the imposition
    sync_sidebar_status();
}

void Shell::reload_press_drop(const std::string& keep_name) {  // helper: repaint from m_presses
    // By NAME, like the stock dropdown: an edit can reorder rows.
    std::vector<Glib::ustring> names;
    guint keep = 0;
    for (std::size_t i = 0; i < m_presses.size(); ++i) {
        names.push_back(m_presses[i].name);
        if (m_presses[i].name == keep_name) keep = static_cast<guint>(i);
    }
    m_syncing = true;
    m_press_drop.set_model(Gtk::StringList::create(names));
    m_press_drop.set_selected(keep);
    m_syncing = false;
}

}  // namespace quire
