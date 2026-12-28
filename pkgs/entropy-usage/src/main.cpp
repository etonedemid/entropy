// Author: etonedemid
// Entropy's program for the numbers of the bar's agents widget (docs/usage.md). It answers to its own words and to the names of the
// scripts it took over: each of those is a file that names this program as its interpreter, so the first word is then its path.
#include "usage.hpp"
#include <algorithm>
#include <csignal>
#include <sys/prctl.h>
#include <sys/resource.h>

using namespace entropy;

namespace usage {
namespace {

// A command's name without "entropy-" is ours.
constexpr std::string_view family = "agent-usage-";
constexpr auto agents = std::to_array<std::string_view>({"agy", "claude", "codex", "copilot", "cursor", "deepseek", "devin", "fireworks", "grok", "grokbot", "hermes", "kimchi", "kimi", "local", "minimax", "muse", "ollama", "opencode",
    "openrouter", "qwen", "synthetic", "vibe", "zai"});

constexpr std::string_view help = R"(entropy-usage - what the AI agents of this computer used, and their limits

  entropy-usage agent-usage-update [--force] [--limits-only] [--except AGENT] [AGENT...]
                                      write the records that the bar shows
  entropy-usage agent-usage-AGENT     print one record
  entropy-usage --list                every word there is
)";

int main_of(std::span<char *> arguments) {
    List words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view entropy = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(entropy) && name != "entropy-usage"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    // A link of the person's may call a script by any name: the file that it leads to has ours.
    if (!a_script(called) && !words.empty() && words.front().contains('/') && is_link(words.front()))
        if (std::string to = real_path(words.front()); a_script(base_name(to))) words.front() = std::move(to);
    if (!a_script(called) && !words.empty() && a_script(base_name(words.front()))) {
        called = base_name(words.front());
        words.erase(words.begin());
    }
    if (a_script(called)) called.erase(0, entropy.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        if (!words.empty() && words.front() == "--help") called = "--help";     // a question is never the deed
    }
    if (called == "--help" || called == "-h" || called == "help") { (void)write_all(1, help, "the help"); return 0; }
    if (called == "--list") {
        std::string all;
        for (const auto &agent : agents) (all += family) += std::string(agent) + "\n";
        (void)write_all(1, all + std::string(family) + "update\n", "the list");
        return 0;
    }
    const std::string_view agent = called.starts_with(family) ? std::string_view(called).substr(family.size()) : std::string_view();
    if (agent != "update" && !std::ranges::contains(agents, agent)) { note("entropy-usage: there is no \"" + called + "\"; entropy-usage --list says what there is"); return 2; }
    try {
        return agent == "update" ? update(words) : collector(agent, words);
    } catch (const std::exception &e) {
        note("entropy-usage: " + std::string(e.what()));
        return 1;
    }
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);
    // There are tokens in our memory: a crash must not write them to the disk.
    rlimit core{};
    if (!::getrlimit(RLIMIT_CORE, &core)) { core.rlim_cur = 0; ::setrlimit(RLIMIT_CORE, &core); }
#ifndef __SANITIZE_ADDRESS__
    ::prctl(PR_SET_DUMPABLE, 0);
#endif
    return usage::main_of(std::span(arguments, static_cast<std::size_t>(count)));
}
