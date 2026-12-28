// Author: etonedemid
// Programs the menu can add and remove, from one table. What needs more than packages keeps a script of its own.
#include <entropy/files.hpp>
#include <entropy/json.hpp>
#include <entropy/run.hpp>
#include <algorithm>
#include <print>
#include <set>
#include <thread>

using namespace entropy;

namespace {

using List = std::vector<std::string>;
struct Program {
    std::string name, menu, label, from;
    List add, drop, stop, data, open, then, add_run, remove_run, there;
};
constexpr std::size_t columns = 13;

bool russian() {
    for (const char *name : {"LC_ALL", "LC_MESSAGES", "LANG"})
        if (std::string set = environment(name); !set.empty()) return set.starts_with("ru");
    return false;
}
// English, Russian. {} is where the name goes.
std::string say(std::string_view en, std::string_view ru, std::string_view name = {}) {
    std::string text(russian() ? ru : en);
    replace_all(text, "{}", name);
    return text;
}

List list_of(std::string_view cell) {
    List out;
    if (cell == "-") return out;
    for (std::size_t end; !cell.empty(); cell.remove_prefix(std::min(cell.size(), end + 1))) {
        end = std::min(cell.find('|'), cell.size());
        out.emplace_back(cell.substr(0, end));
    }
    return out;
}
// A package name never starts with "-": pacman would read it as an option.
bool package(std::string_view name) {
    return !name.empty() && name.front() != '-' &&
           std::ranges::all_of(name, [](char c) { return is_word(c) || c == '+' || c == '.' || c == '-' || c == '@'; });
}
// Deleted below the home folder and nowhere else, and never the home folder or all of .config and the like.
bool below_home(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.back() == '/') return false;
    for (std::string_view rest = path; !rest.empty();) {
        std::string_view part = rest.substr(0, rest.find('/'));
        rest.remove_prefix(std::min(rest.size(), part.size() + 1));
        if (part.empty() || part == "." || part == "..") return false;
    }
    return path != ".config" && path != ".cache" && path != ".local" && path != ".local/share" && path != ".local/state";
}

Result<std::vector<Program>> read_table(const std::string &path) {
    auto text = read_file(path, 1U << 20U);
    if (!text) return std::unexpected(std::move(text.error()));
    std::vector<Program> out;
    std::set<std::string, std::less<>> names;
    std::size_t number_of_line = 0;
    for (std::string_view line : lines(*text)) {
        ++number_of_line;
        if (line.empty() || line.front() == '#') continue;
        List cell;
        for (std::size_t end;; line.remove_prefix(end + 1)) {
            end = line.find('\t');
            cell.emplace_back(line.substr(0, end));
            if (end == std::string_view::npos) break;
        }
        auto bad = [&](std::string_view why) { return fail(path + " line " + std::to_string(number_of_line) + ": " + std::string(why)); };
        if (cell.size() != columns) return bad("expected 13 columns");
        Program p{cell.at(0), cell.at(1), cell.at(2), cell.at(3), list_of(cell.at(4)), list_of(cell.at(5)), list_of(cell.at(6)),
                  list_of(cell.at(7)), list_of(cell.at(8)), list_of(cell.at(9)), list_of(cell.at(10)), list_of(cell.at(11)), list_of(cell.at(12))};
        if (!package(p.name) || !names.insert(p.name).second) return bad("bad or repeated name");
        if (p.from != "-" && p.from != "pacman" && p.from != "curated" && p.from != "aur") return bad("unknown source");
        if (!std::ranges::all_of(p.add, package) || !std::ranges::all_of(p.drop, package)) return bad("bad package name");
        if (!std::ranges::all_of(p.stop, package) || !std::ranges::all_of(p.data, below_home)) return bad("bad process name or path");
        out.push_back(std::move(p));
    }
    return out;
}

// The program takes over the terminal and may ask there; a person answers, so there is no deadline.
int hand_over(List words) {
    std::vector<char *> argv;
    for (auto &w : words) argv.push_back(w.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    if (int code = ::posix_spawnp(&pid, argv.front(), nullptr, nullptr, argv.data(), ::environ)) {
        std::println(stderr, "{}", failed(code, "cannot start", words.front()).error().text);
        return 127;
    }
    int how = 0;
    while (::waitpid(pid, &how, 0) < 0)
        if (errno != EINTR) return 127;
    return WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
}
List with(List head, const List &tail) {
    head.insert(head.end(), tail.begin(), tail.end());
    return head;
}

Result<std::set<std::string, std::less<>>> installed() {
    auto answer = run({.words = {"pacman", "-Qq"}, .time = std::chrono::seconds(30), .answer = true, .complain = true, .limit = 4U << 20U});
    if (!answer) return std::unexpected(std::move(answer.error()));
    if (answer->code) return fail("pacman cannot list the installed packages");
    std::set<std::string, std::less<>> out;
    for (std::string_view line : lines(answer->text)) out.emplace(line);
    return out;
}
using Packages = std::set<std::string, std::less<>>;
bool there(const Program &p, const Packages &have) {
    auto has = [&](const std::string &name) { return have.contains(name); };
    if (p.there.empty()) {
        const List &all = p.add.empty() ? p.drop : p.add;
        return !all.empty() && std::ranges::all_of(all, has);
    }
    return std::ranges::any_of(p.there, [&](const std::string &test) {
        if (test.starts_with("pkg:")) return has(test.substr(4));
        std::string path = test.substr(test.find(':') + 1);
        return exists(path.starts_with('/') ? path : environment("HOME") + "/" + path);
    });
}

int add(const Program &p) {
    if (!p.add_run.empty()) return hand_over(p.add_run);
    if (p.add.empty()) return std::println(stderr, "{}", say("{} is not offered", "{}: установка не предлагается", p.label)), 1;
    std::println("{}", say("Installing {}...", "Установка: {}...", p.label));
    std::fflush(stdout);
    auto have = installed();
    if (!have) return std::println(stderr, "{}", have.error().text), 1;
    List missing;
    std::ranges::copy_if(p.add, std::back_inserter(missing), [&](const std::string &name) { return !have->contains(name); });
    if (!missing.empty()) {
        int code = 0;
        if (p.from == "curated") code = hand_over(with({"entropy-pkg-add-curated"}, missing));
        else if (p.from == "aur") code = hand_over(with({"entropy-pkg-aur-add"}, missing));
        else {
            List words{"pacman", "-S", "--noconfirm", "--needed", "--"};
            if (::geteuid() != 0) words.insert(words.begin(), "sudo");
            code = hand_over(with(std::move(words), missing));
        }
        if (code) return code;
        have = installed();
        if (!have) return std::println(stderr, "{}", have.error().text), 1;
        for (const auto &name : missing)
            if (!have->contains(name)) return std::println(stderr, "{}", say("Package {} did not install", "Пакет {} не установлен", name)), 1;
    }
    if (!p.then.empty()) {
        std::fflush(stdout);
        // What was just installed (a font) may take a moment to be seen.
        if (!missing.empty()) std::this_thread::sleep_for(std::chrono::seconds(2));
        if (int code = hand_over(p.then)) return code;
    }
    if (!p.open.empty()) {
        auto child = start({.words = with({"setsid", "uwsm-app", "--"}, p.open)});
        if (child) child->leave();
        else std::println(stderr, "{}", child.error().text);
    }
    std::println("{}", say("{} is installed.", "{}: установлено.", p.label));
    return 0;
}

int remove(const Program &p) {
    if (!p.remove_run.empty()) return hand_over(p.remove_run);
    if (p.drop.empty()) return std::println(stderr, "{}", say("{} cannot be removed here", "{}: удаление здесь недоступно", p.label)), 1;
    std::println("{}", say("Removing {}...", "Удаление: {}...", p.label));
    std::fflush(stdout);
    for (const auto &name : p.stop) (void)run({.words = {"pkill", "-x", name}});
    auto have = installed();
    if (!have) return std::println(stderr, "{}", say("No packages were removed.", "Пакеты не удалены.")), 1;
    List gone;
    std::ranges::copy_if(p.drop, std::back_inserter(gone), [&](const std::string &name) { return have->contains(name); });
    if (!gone.empty()) {
        List words{"pacman", "-Rns", "--noconfirm"};
        if (::geteuid() != 0) words.insert(words.begin(), "sudo");
        if (int code = hand_over(with(std::move(words), gone))) return code;
    }
    // Only after the packages are gone: a removal that fails leaves the settings.
    const std::string home = environment("HOME");
    if (!p.data.empty() && !home.starts_with('/')) return std::println(stderr, "HOME is not set"), 1;
    for (const auto &path : p.data) {
        const bool was = exists(home + "/" + path);
        if (auto done = remove_tree(home + "/" + path); !done) return std::println(stderr, "{}", done.error().text), 1;
        if (was) std::println("{}", say("Deleted ~/{}", "Удалено: ~/{}", path));
    }
    std::println("{}", say("{} is removed.", "{}: удалено.", p.label));
    return 0;
}

int usage(int code) {
    std::println(code ? stderr : stdout, "Usage: entropy-programs add NAME | remove NAME | list [--json|--menu] | state [NAME] [--json]");
    return code;
}

int work(const List &words) {
    if (words.empty()) return usage(2);
    const std::string &verb = words.front();
    if (verb == "-h" || verb == "--help") return usage(0);
    std::string option = words.size() > 1 && words.back().starts_with("--") ? words.back() : "";
    std::string name = words.size() > 1 && !words.at(1).starts_with("--") ? words.at(1) : "";
    if (words.size() > (name.empty() ? 1U : 2U) + (option.empty() ? 0U : 1U)) return usage(2);
    std::string path = environment("ENTROPY_PROGRAMS_TABLE");
    auto table = read_table(path.empty() ? "/usr/share/entropy/programs.tsv" : path);
    if (!table) return std::println(stderr, "{}", table.error().text), 1;

    if (verb == "add" || verb == "remove") {
        if (name.empty() || !option.empty()) return usage(2);
        auto p = std::ranges::find(*table, name, &Program::name);
        if (p == table->end()) return std::println(stderr, "{}", say("No program is called {}", "Нет программы с именем {}", name)), 2;
        return verb == "add" ? add(*p) : remove(*p);
    }
    if (verb == "list" && name.empty()) {
        if (option == "--menu") {
            // Rows of the menu and what they run now.
            for (const auto &p : *table) {
                const std::string start = "entropy-launch-floating-terminal-with-presentation 'entropy-programs ";
                if (!p.add.empty() || !p.add_run.empty()) std::println("install.{}\t{}add {}'", p.menu, start, p.name);
                if (!p.drop.empty() || !p.remove_run.empty()) std::println("remove.{}\t{}remove {}'", p.menu, start, p.name);
            }
        } else if (option == "--json") {
            Json out = Json::array();
            for (const auto &p : *table) {
                Json row = Json::object();
                row.set("name", p.name), row.set("label", p.label), row.set("menu", p.menu);
                out.push(std::move(row));
            }
            std::println("{}", out.dump(false, true));
        } else if (option.empty()) {
            // On a terminal in columns, with what is installed; into a pipe as ever.
            const bool person = ::isatty(STDOUT_FILENO) == 1;
            auto have = person ? installed() : Result<Packages>(Packages());
            for (const auto &p : *table) {
                if (!person) std::println("{}\t{}", p.name, p.label);
                else if (have && there(p, *have)) std::println("{:24}{:22}{}", p.name, p.label, say("installed", "установлено"));
                else std::println("{:24}{}", p.name, p.label);
            }
        } else return usage(2);
        return 0;
    }
    if (verb == "state" && (option.empty() || option == "--json")) {
        auto have = installed();
        if (!have) return std::println(stderr, "{}", have.error().text), 1;
        Json out = Json::object();
        bool found = name.empty(), yes = false;
        for (const auto &p : *table) {
            if (!name.empty() && p.name != name) continue;
            found = true;
            yes = there(p, *have);
            if (option == "--json") out.set(p.name, yes);
            else std::println("{}\t{}", p.name, yes ? "installed" : "absent");
        }
        if (!found) return std::println(stderr, "{}", say("No program is called {}", "Нет программы с именем {}", name)), 2;
        if (option == "--json") std::println("{}", out.dump(false, true));
        return name.empty() || yes ? 0 : 1;
    }
    return usage(2);
}

}

int main(int argc, char **argv) {
    try {
        std::span<char *> given(argv, static_cast<std::size_t>(argc));
        // The file in /usr/bin has this program as its interpreter: its path comes before the words.
        const std::ptrdiff_t skip = argc > 1 && std::string_view(argv[1]).ends_with("/entropy-programs") ? 2 : std::min(argc, 1);
        return work(List(given.begin() + skip, given.end()));
    } catch (const std::exception &e) {
        std::println(stderr, "entropy-programs: {}", e.what());
        return 1;
    }
}
