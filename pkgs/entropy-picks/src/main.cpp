// Entropy's program for the pickers and small helpers behind the menu (docs/picks.md). It answers to its own words and to the names
// of the scripts it took over: each of those is a file that names this program as its interpreter, so the first word is then its path.
#include "picks.hpp"
#include <entropy/text.hpp>
#include <fcntl.h>

using namespace entropy;

namespace picks {
namespace {

// A command's name without "entropy-" is ours.
struct Name {
    std::string_view word;
    int (*run)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"menu-select", menu_select}, {"menu-images", menu_images}, {"menu-share", menu_share}, {"menu-plugin", menu_plugin},
    {"menu-timezone", menu_timezone}, {"menu-region-formats", menu_region_formats}, {"menu-file", menu_file}, {"file-select", file_select}, {"drive-select", drive_select},
    {"notification-wait", notification_wait},
    {"plugin-list", plugin_list}, {"plugin-catalog", plugin_catalog}, {"plugin-add", plugin_add}, {"plugin-remove", plugin_remove}, {"plugin-clone", plugin_clone},
    {"launch-versions", launch_versions}, {"remove-launcher-entry", remove_launcher_entry}, {"launch-or-focus-webapp", focus_webapp}, {"launch-about", launch_about},
    {"transcode", transcode}, {"cmd-editor-mimetypes", editor_mimetypes},
    {"theme-available", theme_available}, {"theme-bg-cache", theme_bg_cache}, {"theme-bg-generate", theme_bg_generate},
});

constexpr std::string_view help = R"(entropy-picks - the pickers and small helpers behind the menu

  entropy-picks WORD [WORDS...]       the same as entropy-WORD
  entropy-picks --list                every word there is
  entropy-picks icon-index            the icon files of the app lists, for the shell
)";

int main_of(std::span<char *> arguments) {
    List words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-picks"; };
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
    if (a_script(called)) called.erase(0, family.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        if (!words.empty() && words.front() == "--help") called = "--help";     // a question is never the deed
    }
    if (called == "--help" || called == "-h" || called == "help") { print(help); return 0; }
    if (called == "--list") {
        for (const auto &name : names) print_line(std::string(name.word));
        return 0;
    }
    const auto at = std::ranges::find(names, called, &Name::word);
    // icon-index is the shell's own word, not a script's.
    if (at == names.end() && called != "icon-index") { note("entropy-picks: there is no \"" + called + "\"; entropy-picks --list says what there is"); return 2; }
    try {
        return at == names.end() ? icon_index(words) : at->run(words);
    } catch (const std::exception &e) {
        note("entropy-picks: " + std::string(e.what()));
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
    const int code = picks::main_of(std::span(arguments, static_cast<std::size_t>(count)));
    // Whoever cleaned up after a signal now dies of it, as the script would have.
    if (const int which = picks::stopped_by) {
        std::signal(which, SIG_DFL);
        ::raise(which);
    }
    return picks::heard ? code : 1;
}
