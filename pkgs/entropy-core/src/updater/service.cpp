// Author: etonedemid
#include "service.hpp"

namespace updater {
namespace {

const std::string python = "/usr/lib/entropy/entropy-py", helper = "/usr/lib/entropy/entropy-update-start";

std::string finished_run(const Places &at) { const std::string text = text_of(at.finished, 200); return std::string(trim(std::string_view(text))); }

// One byte into root's pipe, which it made for us.
bool tell_root_to_stop(const std::string &pipe) {
    Fd fd(open_raw(AT_FDCWD, pipe, O_WRONLY | O_NONBLOCK | O_NOFOLLOW));
    const auto what = fd ? status(fd.get()) : std::nullopt;
    return what && S_ISFIFO(what->st_mode) && write_all(fd, "x", pipe).has_value();
}
std::string last_words(const std::string &path) {
    const std::string text = text_of(path, 1U << 16U);
    auto said = last_lines(text, false);
    return said.empty() ? std::string() : said.back();
}

}

// ---- the file ------------------------------------------------------------------------------------------------------

void Service::write() {
    constexpr std::array<std::string_view, 5> names{"", "looking", "asking", "root", "person"};
    shown.job = names.at(static_cast<std::size_t>(job));
    std::string text = shown.text();
    if (text == written) return;
    if (auto done = write_window(at, text); !done) complain(done.error());
    else written = std::move(text);
}
void Service::known_packages() {
    const auto gone = [&](const Package &p) {
        if (p.name.contains('/') || p.from.contains('/') || p.to.contains('/')) return true;
        if (installed(p.name, p.to)) return true;
        return !p.from.empty() && !installed(p.name, p.from) && !is_folder("/var/lib/pacman/local/" + p.name + "-" + p.to);      // that one was cut off inside
    };
    std::erase_if(shown.packages, gone);
    std::erase_if(shown.aur, gone);
}
void Service::read_log(const std::string &path) {
    shown.log = path;
    shown.tail.clear();
    auto fd = open_file(path);
    const auto what = fd ? status(fd->get()) : std::nullopt;
    if (!what) return;
    constexpr off_t piece = 16384;
    const off_t start = std::max<off_t>(0, what->st_size - piece);
    if (::lseek(fd->get(), start, SEEK_SET) < 0) return;
    if (auto text = read_all(*fd, 1U << 20U, path)) shown.tail = last_lines(*text, start > 0);
}

// ---- words from the person -------------------------------------------------------------------------------------------

void Service::take_order() {
    if (!exists(at.order)) return;
    auto alone = Lock::take(at.words, Deadline(milliseconds(100)));
    if (!alone) return;                                     // it is being written
    const std::string order = text_of(at.order, 1024);
    follow_order(trim(std::string_view(order)));
    write();                                                // who gave it looks at the file once the order is gone
    ::unlink(at.order.c_str());
}
void Service::follow_order(std::string_view order) {
    const bool idle = job == Job::none;
    if (order == "look" || order == "look alone") { if (idle) begin_look(order != "look"); }
    else if (order == "start") { if (idle || job == Job::looking) begin(); }
    else if (order == "stop") stop();
    else if (order.starts_with("again ") && idle && shown.after) {
        const std::string id(order.substr(6));
        if (std::ranges::none_of(shown.after->trouble, [&](const Trouble &t) { return t.id == id; })) return;
        shown.state = "running", shown.ended = 0;
        begin_rest(id == "finish" ? "" : id, true);
    }
}
void Service::stop() {
    if (job == Job::looking) return child.reset(), shown.rest(), set_job(Job::none);
    if (!shown.busy() || !shown.stoppable) return;
    stop_wanted = true, stop_sent = shown.stoppable = false;
    stops = job == Job::root && shown.run != shown.before ? shown.run : "";
    if (job != Job::asking && shown.state != "asking") return;
    child.reset();                                          // the dialog goes with the program that opened it
    for (long pid : dialogs()) send(pid, SIGKILL);
    set_job(Job::root, seconds(3));                         // if it had its answer just now, root's part is told as soon as it can hear
}

void Service::set_job(Job next, std::optional<seconds> time) {
    job = next;
    until = time ? std::optional(Deadline(*time)) : std::nullopt;
}

// ---- looking ---------------------------------------------------------------------------------------------------------

void Service::begin_look(bool alone) {
    by_itself = alone;
    ::unlink(at.found.c_str());
    auto started = start({.words = {tool("entropy-py", python), "update", "look"}, .environment = {"ENTROPY_WINDOW=1"}, .complain = true});
    shown.clear_end();
    if (!started) { shown.rest(); shown.error = Wrong{started.error().text, "", "look"}; return; }
    shown.state = "looking";
    child.emplace(*std::move(started));
    set_job(Job::looking, seconds(300));
}
void Service::look_on() {
    if (goes_on(part_in(at.person)) || goes_on(roots_part(at))) return shown.rest(), take_up();
    const bool ended = child->wait(Deadline(milliseconds(0))).has_value();
    if (!ended && !until->over()) return;
    child.reset();                                          // one that hangs is stopped here
    auto found = Found::of(text_of(at.found, 8U << 20U));
    ::unlink(at.found.c_str());
    if (found && !found->error) {
        shown.packages = std::move(found->packages), shown.aur = std::move(found->aur), shown.others = std::move(found->others);
        shown.unreached = found->unreached, shown.checked = now();
    }
    shown.rest();
    show_owed(shown);
    if (!by_itself && !shown.error && (!found || found->error))
        shown.error = found ? found->error : Wrong{ended ? "the look for updates broke off" : "the look for updates took too long", "check the network, then try again", "look"};
    keep(at, shown);
    set_job(Job::none);
}

// ---- root's part ------------------------------------------------------------------------------------------------------

void Service::begin() {
    child.reset();
    stop_wanted = stop_sent = false;
    ::unlink(at.person.c_str());
    const bool only_foreign = shown.state == "ready" && shown.packages.empty() && !shown.aur.empty() && !owes();
    auto root = roots_part(at);
    shown.clear_end();
    shown.steps.resize(step_names.size());
    shown.started = now();
    shown.before = root ? root->run : "";
    if (only_foreign) {
        for (std::size_t i = 0; i + 1 < step_names.size(); ++i) shown.steps.at(i).state = "skipped";
        shown.state = "running", shown.run.clear();
        return begin_rest("aur", false);
    }
    shown.state = "asking", shown.stoppable = true;
    ::unlink(at.dialog.c_str());
    auto started = start({.words = {tool("pkexec"), tool("entropy-update-start", helper)}, .log = at.dialog});
    if (!started) return close("failed", Wrong{"the password cannot be asked for: " + started.error().text, "entropy update in a terminal does the same", "look"});
    child.emplace(*std::move(started));
    set_job(Job::asking);
}
void Service::ask_on() {
    if (!child) {                                           // another one of us opened it: how it was answered shows in what follows
        if (dialogs().empty()) set_job(Job::root, seconds(5));
        return;
    }
    auto code = child->wait(Deadline(milliseconds(0)));
    if (!code) return;
    child.reset();
    if (*code == 0) {
        shown.state = "running", shown.step("look").state = "busy";
        return set_job(Job::root, seconds(20));
    }
    const std::string said = last_words(at.dialog);
    if (*code == 126) close("stopped", Wrong{"the password was not given, so nothing changed", "", "look"});
    else if (*code == 127 && (said.contains("agent") || said.contains("authority")))
        close("failed", Wrong{"nothing here can ask for the password, so nothing changed", "entropy update in a terminal does the same", "look"});
    else if (*code == 127) close("failed", Wrong{"the password was not given or not right, so nothing changed", "try again", "look"});
    else close("failed", Wrong{"the update did not start, so nothing changed", said, "look"});
}
void Service::root_on() {
    auto root = roots_part(at), person = part_in(at.person);
    if (!root || root->run == shown.before) {               // not there yet, or unreadable for a moment
        if (goes_on(person)) return set_job(Job::person);
        if (!until) until.emplace(seconds(20));
        if (!until->over()) return;
        if (stop_wanted) close("stopped", Wrong{"stopped. Nothing was upgraded", "", "look"});
        else close("failed", Wrong{"the update did not start, so nothing changed", "journalctl -b -u 'entropy-update@*' says why", "look"});
        return;
    }
    until.reset();
    if (stop_wanted && !stops.empty() && root->run != stops) stop_wanted = false;       // that one is over, and another began meanwhile
    shown.take_root(*root);
    if (root->person != static_cast<long>(::getuid())) shown.stoppable = false;     // somebody else's
    if (stop_wanted) {
        if (root->running() && root->stoppable && !stop_sent) stop_sent = tell_root_to_stop(at.stop);
        shown.stoppable = false;
    }
    // One started in a terminal says little into the log, and what lies there may be the last one's.
    const auto log = status(std::string(root_log));
    if (root->by == "window" || (log && log->st_mtime >= root->started)) read_log(std::string(root_log));
    if (goes_on(root)) { shown.state = "running"; return; }
    if (root->running()) {
        const bool installing = shown.step("install").state == "busy", after_it = shown.step("install").state == "ok";
        const auto busy = std::ranges::find(shown.steps, "busy", &Step::state);
        const std::string where = busy == shown.steps.end() ? "" : std::string(step_names.at(static_cast<std::size_t>(busy - shown.steps.begin())));
        return close("failed", installing ? Wrong{"the update was cut off while it installed. Do not restart yet", "wait a minute, then try again finishes it", "install"}
                               : after_it ? Wrong{"the update was cut off before the start-up images were done. Do not restart yet", "try again builds them", "images"}
                                          : Wrong{"the update was cut off. Nothing was upgraded", "try again", where});
    }
    if (root->state != "done") {
        if (root->error) return close(root->state, root->error);
        shown.rest();                                       // the answer in the terminal was no
        return keep(at, shown), set_job(Job::none);
    }
    shown.checked = std::max(shown.checked, root->started);
    if (goes_on(person) || (person && person->run_of == root->run && person->running())) return set_job(Job::person);
    if (root->person == static_cast<long>(::getuid()) && finished_run(at) != root->run) {
        (void)write_file(at.log, "");
        return begin_rest("", false);
    }
    close_done(root, person);
}

// ---- what follows, as the person ---------------------------------------------------------------------------------------

void Service::begin_rest(const std::string &only, bool again) {
    auto person = part_in(at.person);
    before_person = person ? person->run : "";
    if (again || !only.empty()) (void)write_file(at.log, "");
    std::vector<std::string> words{tool("entropy-py", python), "update", "finish"};
    if (!only.empty()) words.back() = "again", words.push_back(only);
    stop_wanted = stop_sent = shown.stoppable = false;
    auto started = start({.words = std::move(words), .environment = {"ENTROPY_WINDOW=1"}, .log = at.log});
    if (started) started->leave();
    set_job(Job::person, seconds(started ? 20 : 0));
}
void Service::person_on() {
    auto root = roots_part(at), person = part_in(at.person);
    const bool roots_turn = root && root->run != shown.before && goes_on(root);
    if (roots_turn) return set_job(Job::root), root_on();
    if (!person || person->run == before_person) {
        if (!until) until.emplace(seconds(20));
        // No report, but the last thing it does is done: it had no room to tell.
        if (until->over()) close_done(root, person, shown.run.empty() || finished_run(at) != shown.run);
        return;
    }
    until.reset();
    if (person->by == "terminal" && person->run_of.empty()) {       // it waits for the password there, or for root's part
        const bool begun = root && root->run != shown.before;
        if (goes_on(person)) {
            if (!begun) shown.state = "asking", shown.steps.resize(step_names.size()), shown.stoppable = false;
            return;
        }
        if (begun) return set_job(Job::root);
        shown.rest();
        return keep(at, shown), set_job(Job::none);
    }
    if (root && person->run_of == root->run && shown.run != root->run) shown.take_root(*root), shown.stoppable = false;
    shown.take_steps(*person, roots_steps, step_names.size());
    if (person->by == "window") read_log(at.log);
    if (goes_on(person)) {
        if (stop_wanted && person->stoppable && !stop_sent) send(person->pid, SIGINT), stop_sent = true;
        shown.stoppable = person->stoppable && !stop_wanted;
        // Once a second is enough: it reads the names of all processes.
        if (shown.step("aur").state != "busy") shown.state = "running";
        else if (passwords++ % 4 == 0) shown.state = dialogs().empty() ? "running" : "asking";
        return;
    }
    if (person->running()) {                                // cut off. What it does can be done twice
        if (person->tries < 2) return begin_rest(person->only, false);
        return close_done(root, person, true);
    }
    close_done(root, person, person->state != "done");
}

// ---- the end ---------------------------------------------------------------------------------------------------------

void Service::close(std::string state, std::optional<Wrong> why) {
    shown.state = std::move(state), shown.error = std::move(why), shown.ended = now(), shown.stoppable = false;
    if (shown.error)
        for (std::size_t i = 0; i < shown.steps.size(); ++i)
            if (Step &s = shown.steps.at(i); s.state == "busy" || (s.state == "waiting" && shown.error->step == step_names.at(i))) s.state = shown.state == "stopped" ? "skipped" : "failed";
    known_packages();
    child.reset();
    stop_wanted = false;
    set_job(Job::none);
    keep(at, shown);
}
// LOST: what follows did not get to its end, twice.
void Service::close_done(const std::optional<Part> &root, const std::optional<Part> &person, bool lost) {
    After after;
    if (root && !shown.run.empty() && root->run == shown.run && root->after) after = *root->after;
    if (root && !of_this_start(*root)) after.restart.clear(), after.login.clear();      // both have happened
    if (person && person->run_of == shown.run) std::ranges::copy(person->trouble, std::back_inserter(after.trouble));
    if (lost) {
        std::erase_if(after.trouble, [](const Trouble &t) { return t.id == "finish"; });
        after.trouble.push_back({"finish", person && person->error ? person->error->text : "what follows the packages did not finish", "entropy update"});
        if (!shown.run.empty()) (void)write_file(at.finished, shown.run);
        for (Step &s : shown.steps) if (s.state == "busy") s.state = "failed";
    }
    shown.after = std::move(after);
    close("done");
}

// ---- from one to the next ----------------------------------------------------------------------------------------------

void Service::resume() {
    const std::string mine = text_of(at.window, 8U << 20U);
    written = mine;
    shown = Shown::of(mine);
    if (mine.empty()) {                                     // a new login
        auto kept = Json::parse(text_of(at.kept, 8U << 20U));
        if (kept && (*kept)["shown"].is_object()) shown = Shown::of((*kept)["shown"].dump(false, true));
        const bool same = kept && (*kept)["boot"].is_string() && (*kept)["boot"].text == boot();
        if (same && shown.after) shown.after->login.clear();
        // Only what a login does not settle is still worth a word: a restart, and what did not finish.
        const bool open = same && (shown.state == "failed" || (shown.state == "done" && shown.after && !(shown.after->restart.empty() && shown.after->trouble.empty() && shown.after->settings.empty())));
        if (!open) shown.rest(), show_owed(shown);
        // An older system took the place of the one this was about. The next look says what is new in it.
        if (kept && packages_changed() < number_in(*kept, "packages")) {
            const auto root = roots_part(at);
            shown = {}, show_owed(shown);
            if (root && !goes_on(root)) shown.run = root->run;
            keep(at, shown);
        }
    }
    known_packages();
    auto root = roots_part(at), person = part_in(at.person);
    if (shown.job == "looking" || shown.state == "looking") { shown.rest(); return begin_look(true); }
    if (shown.job == "person" && person) { before_person.clear(); return set_job(Job::person); }
    if (shown.busy()) {
        if (shown.job == "asking") shown.stoppable = true;   // the dialog is still open, or was answered meanwhile
        return set_job(shown.job == "asking" ? Job::asking : Job::root, seconds(5));
    }
    take_up();
}
// Started in a terminal, also while we were at something else, or before this login.
void Service::take_up() {
    const auto root = roots_part(at), person = part_in(at.person);
    const bool waits = goes_on(person) && person->by == "terminal" && person->run_of.empty() && !goes_on(root);
    const bool news = root && root->run != shown.run && root->run != shown.before && root->person == static_cast<long>(::getuid()) &&
                      (root->state != "done" || of_this_start(*root) || finished_run(at) != root->run);
    if (!waits && !goes_on(person) && !goes_on(root) && !news) return;
    child.reset();
    shown.clear_end();
    shown.steps.resize(step_names.size());
    shown.before = waits && root ? root->run : "";
    shown.run.clear();
    set_job(waits ? Job::person : Job::root);
}

int Service::serve() {
    if (auto made = at.make(); !made) return complain(made.error()), 1;
    auto alone = Lock::take(at.serving, Deadline(seconds(5)));
    if (!alone) return 0;                                   // another one is at it
    resume();
    for (;;) {
        take_order();
        switch (job) {
        case Job::none: break;
        case Job::looking: look_on(); break;
        case Job::asking: ask_on(); break;
        case Job::root: root_on(); break;
        case Job::person: person_on(); break;
        }
        write();
        if (job == Job::none) {
            // Nobody gives an order while we hold this, and who does after it finds us gone.
            auto quiet = Lock::take(at.words, Deadline(seconds(2)));
            if (!exists(at.order)) take_up();
            if (!exists(at.order) && job == Job::none) return alone->release(), 0;
            continue;
        }
        std::this_thread::sleep_for(turn);
    }
}

}
