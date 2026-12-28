// Author: etonedemid
// entropy-updater WORD: what the window, the bar and the timer say to the updater. It hands the word to the service and is gone.
#include "quiet.hpp"
#include "service.hpp"
#include <ranges>

namespace updater {
namespace {

constexpr int taken = 0, unknown = 2, not_now = 3;

int no(std::string_view why) {
    (void)write_all(2, std::string(why) + "\n", "the reason");
    return not_now;
}

bool start_service() {
    auto done = run({.words = {tool("systemctl"), "--user", "--quiet", "start", "entropy-updater.service"}, .time = seconds(10)});
    return done && done->code == 0;
}

// Leaves the word where the service looks, and starts it. One that was just about to go may not have seen it: then once more.
int give(const Places &at, std::string_view order, std::optional<Lock> &alone) {
    if (auto done = write_file(at.order, order); !done) return no(done.error().text);
    const bool started = start_service();
    alone.reset();
    const Deadline deadline(seconds(3));
    for (int wait = 0; !deadline.over(); ++wait) {
        if (!exists(at.order)) return taken;
        if (wait % 25 == 24 && !serves(at)) (void)start_service();
        std::this_thread::sleep_for(milliseconds(10));
    }
    ::unlink(at.order.c_str());
    return no(started ? "the updater does not answer" : "the updater's service does not start");
}

int say(const Places &at, std::string_view word, const std::string &id) {
    if (auto made = at.make(); !made) return no(made.error().text);
    auto lock = Lock::take(at.words, Deadline(seconds(4)));
    if (!lock) return no("the updater is busy with another word");
    std::optional<Lock> alone(*std::move(lock));
    Shown shown = Shown::of(text_of(at.window, 8U << 20U));
    const std::string waiting = text_of(at.order, 1024);
    const bool begins = waiting.starts_with("start") || waiting.starts_with("again");
    if (word == "stop" && begins) return ::unlink(at.order.c_str()), taken;
    const bool serving = serves(at), busy = shown.busy() || begins || goes_on(part_in(at.root));
    if (word == "stop") {
        if (shown.state == "looking" || (shown.busy() && shown.stoppable)) return give(at, "stop", alone);
        return no(busy ? "it cannot be stopped now" : "nothing runs");
    }
    if (busy) {
        if (!serving) (void)start_service();            // it finds what runs, and shows it
        return no("an update is running");
    }
    if (word == "look") return shown.state == "looking" && serving ? taken : give(at, "look", alone);
    if (word == "tick") return !due(shown, now()) || just_begun(at) || game_runs(at) || !network_is_free() ? taken : give(at, "look alone", alone);
    if (word == "start") return shown.state == "ready" && shown.packages.empty() && shown.aur.empty() && !owes() ? no("nothing is new") : give(at, "start", alone);
    if (word == "again") {
        if (!shown.after || std::ranges::none_of(shown.after->trouble, [&](const Trouble &t) { return t.id == id; })) return no("there is nothing of that name to try again");
        if (id == roots_log) return no("only the log says what happened there: " + std::string(root_log));
        return give(at, "again " + id, alone);
    }
    // forget
    if (shown.state == "looking") return taken;
    shown.rest();
    show_owed(shown);
    if (auto done = write_window(at, shown.text()); !done) return no(done.error().text);
    keep(at, shown);
    return taken;
}

int answer(const std::vector<std::string> &given) {
    const std::string word = given.empty() ? "" : given.front();
    const Places at;
    if (word == "again" ? given.size() == 2 && !given.at(1).empty() && given.at(1).size() <= 200 && !given.at(1).contains('\n') : given.size() == 1) {
        for (std::string_view known : {"look", "start", "stop", "again", "forget", "tick"}) if (word == known) return say(at, word, given.back());
        if (word == "serve") return Service().serve();
        if (word == "status") {
            const std::string text = text_of(at.window, 8U << 20U);
            return write_all(1, text.empty() ? Shown().text() : text, "the answer") ? taken : not_now;
        }
    }
    (void)write_all(2, "entropy-updater look | start | stop | again TROUBLE | forget | status\n", "help");
    return unknown;
}

}
}

int main(int count, char **arguments) {
    try {
        std::vector<std::string> given;
        for (const char *argument : std::span(arguments, static_cast<std::size_t>(count)) | std::views::drop(1)) given.emplace_back(argument);
        std::signal(SIGPIPE, SIG_IGN);
        return updater::answer(given);
    } catch (...) {
        (void)entropy::write_all(2, "entropy-updater: out of memory\n", "it");
    }
    return updater::not_now;
}
