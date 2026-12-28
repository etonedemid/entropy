// Author: etonedemid
// /usr/bin/entropy. It knows every word and answers the quick ones itself: how things are, and which script of the desktop a word
// means, makes checkpoints and goes back to them. What else changes something, takes long or is unusual goes to the Python modules
// with the same words (entropy-py), which can do everything alone. docs/command.md
#include "commands.hpp"

namespace command {
namespace {

extern "C" void stopped(int) {
    constexpr std::string_view text = "\nstopped.\n";
    if (::write(2, text.data(), text.size()) < 0) ::_exit(130);
    ::_exit(130);
}

int answer(Screen &screen) {
    std::string name = given.empty() ? "status" : given.front();
    std::vector<std::string> words(given.begin() + (given.empty() ? 0 : 1), given.end());
    if (name == "--complete") return complete(screen, words);
    if (name.starts_with('-') && name != "-h" && name != "--help") name = "status", words = given;      // entropy --json
    if (name == "help" || name == "-h" || name == "--help") {
        if (words.empty() || words[0] == "help") return help(screen);
        if (!is_command(words[0])) {
            words.emplace_back("--help");
            return desktop(screen, std::move(words));
        }
        name = words[0];
        words = {"--help"};
    }
    if (!is_command(name)) {
        words.insert(words.begin(), name);
        return desktop(screen, std::move(words));
    }
    const Options said = must(options(usage_of(name), words));
    if (said.help) return help_of(screen, usage_of(name));
    const bool json = said.has("json"), alone = said.rest.empty();
    const std::string first = alone ? "" : said.rest.front();
    if (name == "status" && alone) return tell_status(screen, json);
    if (name == "gpu" && (alone || first == "show")) return tell_gpu(screen, json);
    if (name == "boot" && alone) return tell_boot(screen, json);
    if (name == "kit" && (alone || (first == "list" && said.rest.size() == 1))) return tell_kit(screen, json);
    if (name == "doctor" && alone) return tell_doctor(screen, json);
    if (name == "login" && alone) return tell_login(screen, json);
    // Alone in a terminal it is a timeline to pick from.
    if (name == "reverse" && (first == "list" || (alone && (json || !::isatty(0) || !::isatty(1))))) return tell_points(screen, json);
    if (name == "reverse" && !alone) return tell_reverse(said);
    hand_over();
}

}
}

int main(int count, char **arguments) {
    using namespace command;
    try {
        for (const char *argument : std::span(arguments, static_cast<std::size_t>(count)) | std::views::drop(1)) given.emplace_back(argument);
        completing = !given.empty() && given.front() == "--complete";
        for (int fd : {0, 1, 2}) if (::fcntl(fd, F_GETFD) < 0) hand_over();
        if (std::signal(SIGINT, stopped) == SIG_IGN) std::signal(SIGINT, SIG_IGN);
        children_ignored = std::signal(SIGCHLD, SIG_DFL) == SIG_IGN;
        Screen screen;
        return answer(screen);
    } catch (...) {}            // nothing is printed yet
    return completing ? 0 : run_python();
}
