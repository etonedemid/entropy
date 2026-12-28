// Author: etonedemid
// The talk with the shell: orders come in as lines, news go out as lines. "WORD", or "WORD " and what belongs to it, mostly JSON.
#include "feed.hpp"
#include <csignal>
#include <entropy/text.hpp>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/wait.h>

using namespace entropy;

namespace feed {

Shell::Shell(Loop &l, std::function<void()> when_gone) : loop(l), gone(std::move(when_gone)) {
    there = loop.when(Part::self, STDOUT_FILENO, 0, [this](short) { gone(); });       // nobody reads us any more
}

void Shell::say(std::string_view word, std::string_view rest) {
    if (!there) return;
    queue += word;
    if (!rest.empty()) (queue += ' ') += rest;
    queue += '\n';
    if (queue.size() - sent > (256U << 20U)) return loop.fail(Part::self, "the shell does not listen");
    if (!room) flush();
}

void Shell::flush() {
    for (int round = 0; sent < queue.size() && round < 64; ++round) {
        const std::string_view rest = std::string_view(queue).substr(sent);
        const ssize_t n = ::write(STDOUT_FILENO, rest.data(), rest.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno != EAGAIN) return;       // THERE says so too
        if (n < 0) break;
        sent += static_cast<std::size_t>(n);
    }
    if (sent == queue.size()) { room.reset(), queue.clear(), queue.shrink_to_fit(), sent = 0; }
    else if (!room) room = loop.when(Part::self, STDOUT_FILENO, POLLOUT, [this](short) { flush(); });
}

namespace {

constexpr ms longest_callback(10000);
constexpr std::size_t longest_order = 128U << 20U;

class Service {
    Loop loop;
    Shell shell{loop, [this] { loop.end(0); }};
    std::array<std::unique_ptr<Place>, 5> places;
    std::string in;
    Fd signals;
    Loop::Watch orders, told;

    std::unique_ptr<Place> &at(Part part) { return places.at(static_cast<std::size_t>(part)); }

    void order(std::string_view line) {
        const std::string_view word = line.substr(0, line.find(' '));
        line.remove_prefix(std::min(line.size(), word.size() + 1));
        const auto given = line.empty() ? Json::object() : Json::parse(line);
        if (!given) return shell.say("refused", word);
        using Start = Started (*)(Loop &, Shell &, const Json &);
        constexpr std::array<Start, 5> starts{nullptr, watch_input, watch_plugins, watch_sound, watch_clipboard};
        if (word == "stop") {
            const std::string which = (*given)["place"].str();
            for (std::size_t i = 1; i < places.size(); ++i) if (part_names.at(i) == which) places.at(i).reset();
            return;
        }
        for (std::size_t i = 1; i < places.size(); ++i) {
            if (part_names.at(i) != word) continue;
            places.at(i).reset();
            const auto part = static_cast<Part>(i);
            return loop.as(part, [&] {
                auto made = starts.at(i)(loop, shell, *given);
                if (made) places.at(i) = *std::move(made);
                else ended(part, made.error());
            });
        }
        if (auto &clip = at(Part::clip)) loop.as(Part::clip, [&] { clip->order(word, *given); });
        else shell.say("refused", word);
    }
    void ended(Part part, const Error &why) {
        if (part == Part::self) return loop.end(1);
        at(part).reset();
        shell.say(why.code == for_good ? "lost" : "failed", std::string(name_of(part)) + " " + in_quotes(why.text));
    }
    void hear() {
        std::array<char, 1U << 16U> buffer;
        const ssize_t n = ::read(STDIN_FILENO, buffer.data(), buffer.size());
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
        if (n <= 0) return loop.end(0);     // the shell is gone
        const std::size_t before = in.size();
        in.append(buffer.data(), static_cast<std::size_t>(n));
        std::size_t done = 0;
        for (std::size_t end = in.find('\n', before); end != std::string::npos; end = in.find('\n', done)) {
            order(std::string_view(in).substr(done, end - done));
            done = end + 1;
        }
        in.erase(0, done);
        if (in.empty()) in.shrink_to_fit();
        if (in.size() > longest_order) loop.end(1);
    }
public:
    int run() {
        sigset_t ours;
        ::sigemptyset(&ours);
        for (int s : {SIGTERM, SIGINT, SIGHUP, SIGCHLD}) ::sigaddset(&ours, s);
        ::sigprocmask(SIG_BLOCK, &ours, nullptr);
        signals = Fd(::signalfd(-1, &ours, SFD_CLOEXEC | SFD_NONBLOCK));
        if (!signals) return 1;
        ::prctl(PR_SET_PDEATHSIG, SIGHUP);      // the kernel says so when the shell ends, however it ends
        (void)::fcntl(STDOUT_FILENO, F_SETFL, O_NONBLOCK);
        loop.guard.set_up(longest_callback);
        loop.broke = [this](Part part, const std::string &why) { ended(part, Error{why, 0}); };
        told = loop.when(Part::self, signals.get(), POLLIN, [this](short) {
            signalfd_siginfo one{};
            if (::read(signals.get(), &one, sizeof one) != static_cast<ssize_t>(sizeof one)) return;
            if (one.ssi_signo != SIGCHLD) return loop.end(0);
            while (::waitpid(-1, nullptr, WNOHANG) > 0) {}      // who held the clipboard, and does no more
        });
        orders = loop.when(Part::self, STDIN_FILENO, POLLIN, [this](short) { hear(); });
        shell.say("hello", "1");
        return loop.run();
    }
};

}

int serve() { return Service().run(); }

}
