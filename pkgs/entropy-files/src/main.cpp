// Author: etonedemid
// entropy-files (docs/files.md): what the desktop's icons do with files, and the small helpers of Entropy's panels. It answers to its own
// words and to the names of the scripts it took over: each of those is a file that names this program as its interpreter, so the first
// word is then the path of that file.
#include "desk.hpp"
#include <algorithm>
#include <array>
#include <clocale>

using namespace entropy;

namespace desk {
namespace {

struct Name {
    std::string_view word;
    int (*run)(Words);
    std::size_t least;              // words it needs
    std::string_view script{};      // whose place it took, where that is not entropy-WORD
};
constexpr auto names = std::to_array<Name>({
    {"list", list, 0}, {"open", open, 0}, {"apps", apps, 1}, {"with", open_with, 1}, {"rename", rename, 2}, {"folder", make_folder, 1}, {"take", take, 2},
    {"copy", copy_out, 0}, {"paste", paste, 1}, {"trash", trash, 0}, {"allow", allow, 1},
    {"focus", focus, 1, "focus.py"}, {"facts", facts, 0, "facts.sh"}, {"tray-context-menu", tray_menu, 0}, {"menu-emoji-insert", insert_emoji, 0},
});
constexpr std::string_view family = "entropy-", helper = "files.py";

constexpr std::string_view help = R"(entropy-files - what the desktop's icons do with files, and small helpers of the panels

  list                          the desktop folder and what is in it, as JSON
  open PATH...                  a launcher starts its program, anything else opens in its own
  apps PATH                     the programs that open such a file, as JSON
  with APP PATH...              open in this one
  rename PATH NAME              prints the new file name, as these all do, in a JSON list
  folder NAME                   a new folder
  take move|copy|link DIR       brings what stdin says, a JSON list of addresses (file://...)
  copy PATH...                  on the clipboard, as files
  paste DIR                     from there; what was cut in a file manager moves
  trash PATH...                 to the trash, from where it can come back
  allow PATH                    let a launcher start its program

  focus PID [PROJECT]           the window that a process runs in
  facts                         what the About window shows
  tray-context-menu ID          a tray item's own menu, at the pointer
  menu-emoji-insert EMOJI       types it into the window in front

Nothing here overwrites a file. A PATH that starts with file:// is one whose name is not UTF-8.
)";

int usage(bool asked) { (void)write_all(asked ? STDOUT_FILENO : STDERR_FILENO, help, "the help"); return asked ? 0 : 2; }

int main_of(std::span<char *> arguments) {
    std::vector<std::string> given;
    for (const char *argument : arguments) given.emplace_back(argument);
    if (given.empty()) return usage(false);
    Words words(given);
    words = words.subspan(1);
    const auto find = [](std::string_view word) { return std::ranges::find(names, word, &Name::word); };
    auto at = names.end();
    // As the interpreter of a script, whose path comes first; a link of the owner's may call it by any name.
    if (!words.empty() && words.front().contains('/')) {
        const auto script = [&](const std::string &path) {
            const std::string_view file = base_name(path);
            at = file.starts_with(family) ? find(file.substr(family.size())) : std::ranges::find_if(names, [&](const Name &n) { return !n.script.empty() && n.script == file; });
            return at != names.end() || file == helper;
        };
        if (!script(words.front()) && !(is_link(words.front()) && script(real(words.front())))) return usage(false);
        words = words.subspan(1);
    } else if (const std::string_view called = base_name(given.front()); called.starts_with(family)) at = find(called.substr(family.size()));
    if (at == names.end()) {
        if (words.empty()) return usage(false);
        const std::string &word = words.front();
        if (word == "--help" || word == "-h" || word == "help") return usage(true);
        if (word == "--list") {
            for (const Name &name : names) print(std::string(name.word) + "\n");
            return 0;
        }
        at = find(word);
        if (at == names.end()) return usage(false);
        words = words.subspan(1);
        if (!words.empty() && words.front() == "--help") return usage(true);     // a question is never the deed
    }
    return words.size() < at->least ? usage(false) : at->run(words);
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our words with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)Fd(open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    // Which letters there are; the order of names and the words of errors stay as they are everywhere.
    std::setlocale(LC_CTYPE, "");
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);
    try {
        return desk::main_of(std::span(arguments, static_cast<std::size_t>(count)));
    } catch (const std::exception &e) {
        (void)write_all(STDERR_FILENO, "entropy-files: " + std::string(e.what()) + "\n", "it");
        return 1;
    }
}
