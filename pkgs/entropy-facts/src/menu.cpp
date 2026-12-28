// Author: etonedemid
// `entropy-facts menu`: the menu's conditions, answered from here where that is certain. What needs another program's answer is
// asked once each, side by side. Whatever is not certainly understood goes to one Bash with the menu's own helpers.
#include "facts.hpp"
#include "lang.hpp"
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <fnmatch.h>
#include <map>
#include <set>

using namespace entropy;

namespace facts {
namespace {

enum class Truth { no, yes, unknown, waiting };
using lang::Node;
using lang::Part;
using lang::Word;

// ---- programs, side by side --------------------------------------------------------------------------------------------------

struct Job {
    std::optional<Child> child;
    std::string out;
    int code = 127;
    bool done = false;
    bool strange = false;       // it could not be started, and not because it is not there: Bash has to try
};

class Jobs {
    std::map<List, Job> all;
    std::size_t running = 0;
    static constexpr std::size_t most = 64;     // at once: each takes two descriptors, and the owner may have any number of rows

    void begin(const List &words, Job &job) {
        if (running >= most) return;            // finish() comes back to it
        if (auto started = start({.words = words, .answer = true})) {
            job.child.emplace(std::move(*started));
            ++running;
        } else {
            job.done = true;
            job.strange = started.error().code != ENOENT;
        }
    }
public:
    // Started the first time it is asked for. A program that is not there is done at once, with Bash's 127.
    const Job &of(const List &words) {
        auto [at, fresh] = all.try_emplace(words);
        if (fresh) begin(at->first, at->second);
        return at->second;
    }
    // Until every one has ended. False when the time is over, or one printed more than any of them may.
    bool finish(const Deadline &deadline) {
        for (;;) {
            std::vector<pollfd> ends;
            std::vector<Job *> of_end;
            for (auto &[words, job] : all) {
                if (!job.done && !job.child) begin(words, job);
                if (!job.done && job.child && job.child->out) ends.push_back({job.child->out.get(), POLLIN, 0}), of_end.push_back(&job);
            }
            if (ends.empty()) break;
            const int n = ::poll(ends.data(), ends.size(), deadline.left());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            for (std::size_t i = 0; i < ends.size(); ++i) {
                if (!ends.at(i).revents) continue;
                std::array<char, 1U << 14U> buffer;
                Job &job = *of_end.at(i);
                const ssize_t got = ::read(ends.at(i).fd, buffer.data(), buffer.size());
                if (got < 0 && errno == EINTR) continue;
                if (got > 0) {
                    job.out.append(buffer.data(), static_cast<std::size_t>(got));
                    if (job.out.size() > text_limit) return false;
                    continue;
                }
                auto code = job.child->wait(deadline);
                if (!code) return false;
                job.code = *code;
                job.done = true;
                job.child.reset();
                --running;
            }
        }
        return true;
    }
};

// ---- what may be answered ----------------------------------------------------------------------------------------------------

using Check = Reply (*)(Words);
struct Look {
    std::string_view name;
    Check check;
};
// Ours, answered in this process: they look at files and nothing else, or nearly so.
constexpr auto looks = std::to_array<Look>({
    {"hw-aarch64", hw_aarch64}, {"hw-aarch64-apple", hw_apple}, {"hw-aarch64-gb10", hw_gb10}, {"hw-aarch64-n1x", hw_n1x}, {"hw-aarch64-qualcomm", hw_qualcomm},
    {"hw-amd-gfx6-8", hw_amd_gfx6_8}, {"hw-apple-silicon", hw_apple_silicon}, {"hw-asus-expertbook-b9406", hw_expertbook}, {"hw-asus-rog", hw_rog},
    {"hw-asus-zenbook-ux5406aa", hw_zenbook}, {"hw-dell-xps-haptic-touchpad", hw_haptic_touchpad}, {"hw-dell-xps-oled", hw_xps_oled}, {"hw-elgato-camlink-4k", hw_camlink},
    {"hw-external-monitors", hw_external_monitors}, {"hw-facetimehd", hw_facetimehd}, {"hw-fingerprint", hw_fingerprint}, {"hw-framework16", hw_framework16},
    {"hw-hybrid-gpu", hw_hybrid_gpu}, {"hw-intel", hw_intel}, {"hw-intel-ptl", hw_intel_ptl}, {"hw-intel-sof", hw_intel_sof}, {"hw-laptop", hw_laptop}, {"hw-match", hw_match},
    {"hw-match-device-tree", hw_device_tree}, {"hw-n1x", hw_n1x}, {"hw-nvidia", hw_nvidia}, {"hw-nvidia-display", hw_nvidia_display}, {"hw-nvidia-gsp", hw_nvidia_gsp},
    {"hw-nvidia-without-gsp", hw_nvidia_without_gsp}, {"hw-pci", hw_pci}, {"hw-platform", hw_platform}, {"hw-razer", hw_razer}, {"hw-surface", hw_surface},
    {"hw-touchpad", hw_touchpad}, {"hw-touchscreen", hw_touchscreen}, {"hw-vm", hw_vm}, {"hw-vulkan", hw_vulkan}, {"hw-webcam", hw_webcam}, {"hw-x86", hw_x86},
    {"battery-present", battery_present}, {"region", region}, {"region-cn", region_cn}, {"region-global", region_global},
    {"hibernation-available", hibernation_available}, {"theme-extras", theme_extras}, {"icons-extras", icons_extras},
});

// The forms that only ask, of programs that are started for the answer. `entropy-bar position top` sets it: that one is not here.
bool question(const List &words) {
    const std::string &name = words.front();
    std::string rest;
    for (std::size_t i = 1; i < words.size(); ++i) rest += (i > 1 ? " " : "") + words.at(i);
    auto one_of = [&](std::initializer_list<std::string_view> forms) { return std::ranges::contains(forms, std::string_view(rest)); };
    if (name == "entropy-bar") return one_of({"position", "background"}) || (words.size() == 4 && words.at(1) == "get");
    if (name == "entropy-dock") return one_of({"position", "background", "visibility"});
    if (name.starts_with("entropy-default-")) return rest.empty() && (name.ends_with("-agent") || name.ends_with("-browser") || name.ends_with("-editor") || name.ends_with("-terminal") || name.ends_with("-dictation"));
    if (name == "entropy-dns" || name == "entropy-hyprland-corners" || name == "entropy-hyprland-window-transparency" || name == "entropy-hyprland-workspace-layout-default"
        || name == "entropy-sleep-disabled" || name == "entropy-network-wifi-connected" || name == "entropy-hibernation-encrypted") return rest.empty();
    if (name == "entropy-shell") return rest == "notifications isDnd";
    if (name == "entropy-toggle-nightlight" || name == "entropy-capture-screenrecording") return rest == "--status";
    if (name == "entropy-sudo-docker") return rest == "--configured";
    if (name == "entropy-apply-bluetooth-privacy") return rest == "--check";
    if (name == "dell-xps-touchpad-haptics") return rest == "get";
    if (name == "systemctl") {
        std::size_t units = 0, asked = 0;
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::string &word = words.at(i);
            if (word == "is-enabled") ++asked;
            else if (!word.starts_with('-')) ++units;
            else if (word != "--user" && word != "-q" && word != "--quiet") return false;
        }
        return asked == 1 && units == 1;
    }
    return false;
}

// entropy-idle's minutes for KEY as it reads them with jq: the owner's shell.json, then the system's. Nothing where jq might
// read the files otherwise than this does: then it is asked.
std::optional<std::string> idle_minutes(const std::string &key) {
    const std::string mine = home() + "/.config/entropy/shell.json", theirs = or_else("ENTROPY_PATH", "/usr/share/entropy/desktop") + "/config/entropy/shell.json";
    for (const auto &file : {mine, theirs}) {
        if (!there(file)) continue;
        const auto text = read_file(file, text_limit);
        const auto all = text ? Json::parse(*text) : std::nullopt;
        if (!all || all->type != Json::Object) return std::nullopt;
        const Json *idle = all->find("idle");
        if (!idle || idle->type == Json::Null) continue;
        if (idle->type != Json::Object) return std::nullopt;
        const Json *value = idle->find(key);
        if (!value || value->type == Json::Null) continue;
        const auto seconds_set = value->type == Json::Number && value->text.size() < 10 ? number<long long>(value->text) : std::nullopt;
        if (!seconds_set || *seconds_set < 0) return std::nullopt;
        return *seconds_set ? std::to_string((*seconds_set + 59) / 60) : "never";
    }
    return std::nullopt;
}

// ---- the evaluation ----------------------------------------------------------------------------------------------------------

class Evaluator {
    Jobs &jobs;
    std::map<std::string, bool> owned;
    std::map<List, Reply> looked;
    const std::string house = home();
    const bool plain_house = !house.empty() && house.find_first_of(" \t\n*?[]{}\\") == std::string::npos;

    // Is the NAME that PATH finds the one Entropy brought? Another of that name is the person's, and Bash runs it.
    bool ours(const std::string &name) {
        auto [at, fresh] = owned.try_emplace(name, false);
        if (fresh) {
            const std::string path = where(name);
            if (path == "/usr/bin/" + name || path == "/usr/share/entropy/desktop/bin/" + name) {
                auto file = open_file(path);
                std::array<char, 32> head{};
                const ssize_t got = file ? ::read(file->get(), head.data(), head.size()) : -1;
                at->second = got > 0 && std::string_view(head.data(), static_cast<std::size_t>(got)).starts_with("#!/usr/bin/entropy-");
            }
        }
        return at->second;
    }

    struct Text {
        Truth state = Truth::yes;
        std::string value;
    };
    // A word as one argument, without globs. In [[ ]] a bare $( ) is one too; in a command it would be split.
    Text text(const Word &word, bool test) { return text(std::span(word.parts), test); }
    Text text(std::span<const Part> parts, bool test) {
        Text out;
        for (const auto &part : parts) {
            if (part.kind == Part::Kind::text) {
                if (!test && !part.quoted && part.text.find_first_of("*?[") != std::string::npos) return {Truth::unknown, {}};
                out.value += part.text;
            } else if (part.kind == Part::Kind::home) {
                if (house.empty() || (!part.quoted && !plain_house)) return {Truth::unknown, {}};
                out.value += house;
            } else {
                if (!test && !part.quoted) return {Truth::unknown, {}};
                const Reply reply = output(part.words);
                if (waits) return {Truth::waiting, {}};
                if (failed_to) return {Truth::unknown, {}};
                std::string printed = reply.out;
                std::erase(printed, '\0');
                while (printed.ends_with('\n')) printed.pop_back();
                out.value += printed;
            }
        }
        return out;
    }
    // An argument that may be a glob: the files it names, or itself where there is none.
    bool arguments(const Word &word, List &out) {
        std::string literal, pattern;
        bool wild = false;
        for (const auto &part : word.parts) {
            if (part.kind == Part::Kind::run) {
                const Text one = text(std::span(&part, 1), false);
                if (one.state != Truth::yes) return false;
                literal += one.value;
                pattern += escaped(one.value);
                continue;
            }
            std::string value = part.text;
            if (part.kind == Part::Kind::home) {
                if (house.empty() || (!part.quoted && !plain_house)) return false;
                value = house;
            }
            const bool bare = part.kind == Part::Kind::text && !part.quoted;
            wild = wild || (bare && value.find_first_of("*?[") != std::string::npos);
            literal += value;
            pattern += bare ? value : escaped(value);
        }
        if (wild) {
            // A backslash in a folder's name would have to be looked for as written; no condition has one.
            if (pattern.contains('\\')) return false;
            const auto found = glob(pattern);
            if (!found.empty()) { out.insert(out.end(), found.begin(), found.end()); return true; }
        }
        out.push_back(literal);
        return true;
    }
    static std::string escaped(std::string_view value) {
        std::string out;
        for (char c : value) {
            if (c == '*' || c == '?' || c == '[' || c == ']' || c == '\\') out += '\\';
            out += c;
        }
        return out;
    }

    // What the command in $( ) prints. Sets waits or failed_to where there is nothing to say yet, or at all.
    Reply output(const std::vector<Word> &words) {
        List argv;
        for (const auto &word : words) {
            const Text one = text(word, false);
            if (one.state != Truth::yes) { failed_to = true; return {}; }
            argv.push_back(one.value);
        }
        if (argv.empty()) { failed_to = true; return {}; }
        Reply reply;
        const Truth state = run_words(argv, reply);
        waits = waits || state == Truth::waiting;
        failed_to = failed_to || state == Truth::unknown;
        return reply;
    }

    Truth from(const List &words, Reply &reply) {
        const Job &job = jobs.of(words);
        if (!job.done) return Truth::waiting;
        if (job.strange) return Truth::unknown;
        reply = {job.code, job.out};
        return job.code ? Truth::no : Truth::yes;
    }

    // One command with its arguments as they are.
    Truth run_words(const List &argv, Reply &reply) {
        const std::string &name = argv.front();
        const Words rest = Words(argv).subspan(1);
        const auto say = [&](Reply of) { reply = std::move(of); return reply.code ? Truth::no : Truth::yes; };
        // Entropy's own rows.
        if (name == "entropy-idle" || name == "entropy-capture") {
            if (!systems(name)) return Truth::unknown;
            if (name == "entropy-idle") {
                if (rest.size() != 3 || rest[0] != "is") return Truth::unknown;
                if (rest[1] == "wake") return say(yes(rest[2] == (there(home() + "/.local/state/entropy/open-after-sleep") ? "open" : "locked")));
                const auto set = idle_minutes(rest[1]);
                return set ? say(yes(*set == rest[2])) : from(argv, reply);
            }
            return argv == List{name, "record", "--status", "--state"} ? from(argv, reply) : Truth::unknown;
        }
        if (name.starts_with("entropy-")) {
            const std::string_view word = std::string_view(name).substr(8);
            const bool packages = word == "pkg-present" || word == "pkg-missing", commands = word == "cmd-present" || word == "cmd-missing";
            const bool flags = word == "toggle-enabled" || word == "hyprland-toggle-enabled" || word == "hyprland-animations-off";
            const auto look = std::ranges::find(looks, word, &Look::name);
            if (packages || commands || flags || look != looks.end()) {
                if (!ours(name)) return Truth::unknown;
                // `command -v` takes what starts with a dash for an option.
                if (commands && std::ranges::any_of(rest, [](const std::string &one) { return one.starts_with('-'); })) return Truth::unknown;
                if (packages || commands) {
                    const bool all = std::ranges::all_of(rest, [&](const std::string &one) { return packages ? package_present(one) : has_command(one); });
                    return say(yes(all == word.ends_with("present")));
                }
                if (word == "toggle-enabled") return say(yes(!rest.empty() && is_file(state("toggles/") + rest.front())));
                if (word == "hyprland-toggle-enabled") return say(yes(!rest.empty() && is_file(state("toggles/hypr/") + rest.front() + ".lua")));
                if (word == "hyprland-animations-off") {
                    if (is_file(state("toggles/hypr/no-animations.lua"))) return say(yes(true));
                    const std::string mark = environment("XDG_RUNTIME_DIR") + "/hypr/" + environment("HYPRLAND_INSTANCE_SIGNATURE") + "/entropy-software-rendering";
                    if (!exists(mark) || is_file(state("toggles/animations-without-gpu"))) return say(yes(false));
                    return from(argv, reply);
                }
                if (word == "hw-webcam") {
                    if (const auto seen = webcam_seen()) return say(yes(*seen));
                    Reply listed;       // beside the other readers, for it takes as long
                    const Truth state = from({"entropy-capture-webcam-list"}, listed);
                    if (state == Truth::waiting || state == Truth::unknown) return state;
                    return say(yes(listed.out.find_first_not_of(std::string_view("\0\n", 2)) != std::string::npos));
                }
                // Asked once, however many rows ask.
                auto [at, fresh] = looked.try_emplace(argv);
                if (fresh) at->second = look->check(rest);
                return say(at->second);
            }
            return question(argv) ? from(argv, reply) : Truth::unknown;
        }
        if (name == "systemctl" || name == "dell-xps-touchpad-haptics") return question(argv) ? from(argv, reply) : Truth::unknown;
        // The tools that are answered for here are answered only as the system's own.
        if (name == "compgen") {
            if (rest.size() != 2 || rest[0] != "-G" || rest[1].empty() || rest[1].contains('\\') || rest[1].ends_with('/')) return Truth::unknown;
            const auto found = glob(rest[1]);
            for (const auto &one : found) reply.out += one + "\n";
            reply.code = found.empty() ? 1 : 0;
            return reply.code ? Truth::no : Truth::yes;
        }
        if (name == "flatpak") {
            if (rest.size() != 2 || rest[0] != "info" || rest[1].starts_with('-') || rest[1].contains('/')) return Truth::unknown;
            if (where(name).empty()) return say({127, {}});
            if (!entries(std::string("/etc/flatpak/installations.d")).empty()) return from(argv, reply);
            const std::string user = or_else("FLATPAK_USER_DIR", or_else("XDG_DATA_HOME", house + "/.local/share") + "/flatpak");
            const std::string system = or_else("FLATPAK_SYSTEM_DIR", "/var/lib/flatpak");
            for (const auto &base : {user, system})
                for (const char *kind : {"/app/", "/runtime/"})
                    if (there(base + kind + rest[1])) return from(argv, reply);
            return say(yes(false));
        }
        if ((name == "grep" || name == "findmnt" || name == "getconf") && !systems(name)) return Truth::unknown;
        if (name == "grep") {
            if (rest.size() < 3 || (rest[0] != "-q" && rest[0] != "-qE") || rest[1].starts_with('-')) return Truth::unknown;
            const List files(rest.begin() + 2, rest.end());
            if (std::ranges::any_of(files, [](const std::string &file) { return file.starts_with('-'); })) return Truth::unknown;
            const auto code = grep_here(rest[1], files, rest[0] == "-qE");
            return code ? say({*code, {}}) : Truth::unknown;
        }
        if (name == "findmnt") {
            if (argv != List{"findmnt", "-no", "FSTYPE", "/"}) return Truth::unknown;
            // The last mount on "/" is the one that is seen.
            const std::string mounts = text_of("/proc/self/mountinfo", text_limit);
            std::string kind;
            for (std::string_view one : lines(mounts)) {
                const auto parts = words(one);
                const auto dash = std::ranges::find(parts, std::string_view("-"));
                if (parts.size() > 4 && parts.at(4) == "/" && dash != parts.end() && std::next(dash) != parts.end()) kind = *std::next(dash);
            }
            if (kind.empty()) return Truth::unknown;
            reply = {0, kind + "\n"};
            return Truth::yes;
        }
        if (name == "getconf") {
            if (argv != List{"getconf", "PAGESIZE"}) return Truth::unknown;
            reply = {0, std::to_string(::sysconf(_SC_PAGESIZE)) + "\n"};
            return Truth::yes;
        }
        return Truth::unknown;
    }

    // find -H DIR -mindepth 2 -maxdepth 2 -name NAME -type d 2>/dev/null | grep -q .
    Truth piped(const Node &first, const Node &second) {
        if (first.kind != Node::Kind::command || second.kind != Node::Kind::command || !systems("find") || !systems("grep")) return Truth::unknown;
        List find, grep;
        for (const auto &[node, out] : {std::pair{&first, &find}, std::pair{&second, &grep}})
            for (const auto &word : node->words) {
                const Text one = text(word, false);
                if (one.state != Truth::yes) return Truth::unknown;
                out->push_back(one.value);
            }
        if (grep != List{"grep", "-q", "."} || find.size() != 11 || find[0] != "find" || find[1] != "-H" || find[2].starts_with('-')) return Truth::unknown;
        const List shape{"-mindepth", "2", "-maxdepth", "2", "-name"};
        if (!std::ranges::equal(shape, Words(find).subspan(3, 5)) || find[9] != "-type" || find[10] != "d" || find[8].find_first_of("*?[\\") != std::string::npos) return Truth::unknown;
        const std::string &root = find[2];
        for (const auto &entry : entries(root)) {
            if (entry.type != DT_DIR) continue;
            const auto found = status(root + "/" + entry.name + "/" + find[8], false);
            if (found && S_ISDIR(found->st_mode)) return Truth::yes;
        }
        return Truth::no;
    }

    // Is every [ in PATTERN one of a whole [...]? What is left of a broken one is read in more than one way.
    static bool brackets(std::string_view pattern) {
        for (std::size_t at = 0; (at = pattern.find('[', at)) != std::string_view::npos;) {
            if (++at < pattern.size() && (pattern[at] == '!' || pattern[at] == '^')) ++at;
            const std::size_t end = pattern.find(']', at + 1);
            if (end == std::string_view::npos || pattern.substr(at, end - at).contains('[')) return false;
            at = end + 1;
        }
        return true;
    }

    static Truth truth(bool good) { return good ? Truth::yes : Truth::no; }

    Truth test(const Node &node) {
        if (node.kind == Node::Kind::unary) {
            const Text of = text(node.words.at(0), true);
            if (of.state != Truth::yes) return of.state;
            const auto found = status(of.value);
            if (node.what == "-n") return truth(!of.value.empty());
            if (node.what == "-z") return truth(of.value.empty());
            if (node.what == "-e") return truth(found.has_value());
            if (node.what == "-f") return truth(found && S_ISREG(found->st_mode));
            if (node.what == "-d") return truth(found && S_ISDIR(found->st_mode));
            return truth(found && may(of.value, X_OK));
        }
        if (node.kind == Node::Kind::word) {
            const Text of = text(node.words.at(0), true);
            return of.state != Truth::yes ? of.state : truth(!of.value.empty());
        }
        if (node.kind == Node::Kind::equal || node.kind == Node::Kind::unequal) {
            const Text left = text(node.words.at(0), true);
            if (left.state != Truth::yes) return left.state;
            std::string pattern;
            bool bracket = false, letter = false, quoted = false;
            for (const auto &part : node.words.at(1).parts) {
                quoted = quoted || part.quoted;
                if (part.kind == Part::Kind::text && part.quoted) pattern += escaped(part.text);
                else if (part.kind == Part::Kind::text) {
                    pattern += part.text;
                    bracket = bracket || part.text.contains('[');
                    letter = letter || bracket || part.text.contains('?');
                } else {
                    // Bare, it would be a pattern made of what was found.
                    if (!part.quoted) return Truth::unknown;
                    const Text one = text(std::span(&part, 1), true);
                    if (one.state != Truth::yes) return one.state;
                    pattern += escaped(one.value);
                }
            }
            // [: :] and the like are read by the locale. What is quoted inside [ ] is only itself there: "!" and "-" too. And ? and
            // [ ] stand for one letter, which beyond ASCII is several bytes here.
            if (bracket && (quoted || !brackets(pattern))) return Truth::unknown;
            if (letter && std::ranges::any_of(left.value + pattern, [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) return Truth::unknown;
            const bool same = ::fnmatch(pattern.c_str(), left.value.c_str(), 0) == 0;
            return truth(same == (node.kind == Node::Kind::equal));
        }
        return evaluate(node);     // and, or and not inside [[ ]] go as they do outside
    }

public:
    bool waits = false, failed_to = false;      // of the $( ) at hand

    explicit Evaluator(Jobs &from_jobs) : jobs(from_jobs) {}

    // Starts the reader that a row asks first, whatever comes of it. The readers take longest: they run while the rest is looked at.
    void early(const Node &node) {
        const auto ask_now = [&](const std::vector<Word> &words) {
            List argv;
            for (const auto &word : words) {
                auto plain = word.plain();
                if (!plain) return;
                argv.push_back(std::move(*plain));
            }
            if (!argv.empty() && question(argv)) (void)jobs.of(argv);
        };
        if (!node.children.empty()) return early(node.children.front());
        if (node.kind == Node::Kind::command || node.kind == Node::Kind::count) return ask_now(node.words);
        for (const auto &part : node.words.front().parts)
            if (part.kind == Part::Kind::run) ask_now(part.words);
    }

    Truth evaluate(const Node &node) {
        waits = false;
        failed_to = false;
        switch (node.kind) {
        case Node::Kind::both: case Node::Kind::either: {
            const Truth first = evaluate(node.children.at(0));
            if (first != (node.kind == Node::Kind::both ? Truth::yes : Truth::no)) return first;
            return evaluate(node.children.at(1));
        }
        case Node::Kind::negated: {
            const Truth of = evaluate(node.children.at(0));
            return of == Truth::yes ? Truth::no : of == Truth::no ? Truth::yes : of;
        }
        case Node::Kind::piped: return piped(node.children.at(0), node.children.at(1));
        case Node::Kind::test: return test(node.children.at(0));
        case Node::Kind::unary: case Node::Kind::equal: case Node::Kind::unequal: case Node::Kind::word: return test(node);
        case Node::Kind::count: {
            const Reply reply = output(node.words);
            if (waits) return Truth::waiting;
            if (failed_to) return Truth::unknown;
            long long value = 0;
            if (node.lines) value = std::ranges::count(reply.out, '\n');
            else {
                std::string_view digits = trim(std::string_view(reply.out));
                const auto found = number<long long>(digits);
                if (digits.starts_with('-')) digits.remove_prefix(1);
                if (!found || (digits.starts_with('0') && digits != "0")) return Truth::unknown;    // 010 is 8 there
                value = *found;
            }
            const long long with = node.number;
            const std::string &what = node.what;
            return truth(what == ">" ? value > with : what == "<" ? value < with : what == ">=" ? value >= with : what == "<=" ? value <= with : what == "==" ? value == with : value != with);
        }
        case Node::Kind::command: {
            List argv;
            const auto name = node.words.front().plain();
            if (!name) return Truth::unknown;
            for (const auto &word : node.words) {
                waits = failed_to = false;
                // find's and grep's files may be globs; a command of ours takes its words as they are.
                if (*name == "grep" && argv.size() >= 3) {
                    if (!arguments(word, argv)) return waits ? Truth::waiting : Truth::unknown;
                    continue;
                }
                const Text one = text(word, false);
                if (one.state != Truth::yes) return one.state;
                argv.push_back(one.value);
            }
            Reply reply;
            return run_words(argv, reply);
        }
        }
        return Truth::unknown;
    }
};

// ---- what Bash is left with ----------------------------------------------------------------------------------------------------

std::string in_quotes(std::string_view text) {
    std::string out = "'";
    for (char c : text) c == '\'' ? out += "'\\''" : out += c;
    return out + "'";
}

struct Row {
    std::string id, kind, expression;
    std::optional<Node> parsed;
    std::optional<bool> answer;
    bool bash = false;
};

// As the menu's own script: in up to eight groups side by side, and a group that dies part way fails the whole.
List bash_for(const std::string &helpers, const std::vector<Row> &rows, const std::vector<std::size_t> &which) {
    std::array<std::string, 8> groups;
    for (std::size_t i = 0; i < which.size(); ++i) {
        const Row &row = rows.at(which.at(i));
        const std::string said = "echo " + in_quotes(std::to_string(which.at(i)));
        groups.at(i % groups.size()) += "if { " + row.expression + "; } >/dev/null 2>&1; then " + said + ":1; else " + said + ":0; fi\n";
    }
    std::string script = helpers + "\n__entropy_groups=()\n";
    for (const auto &group : groups)
        if (!group.empty()) script += "{\n" + group + "} &\n__entropy_groups+=($!)\n";
    script += "__entropy_failed=0\nfor __entropy_group in \"${__entropy_groups[@]}\"; do wait \"$__entropy_group\" || __entropy_failed=1; done\n((__entropy_failed == 0))\n";
    return {"bash", "-lc", std::move(script)};
}

constexpr std::size_t most_rows = 20000;

}

int menu(Words words_given) {
    const bool explain = !words_given.empty() && words_given.front() == "--explain";
    auto input = read_all(Fd(::fcntl(0, F_DUPFD_CLOEXEC, 3)), text_limit, "the conditions");
    const auto all = input ? Json::parse(*input) : std::nullopt;
    const Json *helpers = all ? all->find("helpers") : nullptr, *given = all ? all->find("rows") : nullptr;
    if (!helpers || !helpers->is_string() || !given || given->type != Json::Array || given->items.size() > most_rows) {
        note("entropy-facts menu: the input is {\"helpers\": TEXT, \"rows\": [[ID, KIND, CONDITION], ...]}");
        return 2;
    }
    std::vector<Row> rows;
    for (const auto &one : given->items) {
        if (one.type != Json::Array || one.items.size() != 3 || !std::ranges::all_of(one.items, &Json::is_string)) return 2;
        rows.push_back({one.items.at(0).text, one.items.at(1).text, one.items.at(2).text, lang::parse(one.items.at(2).text), {}, false});
    }

    Jobs jobs;
    Evaluator evaluator(jobs);
    const Deadline deadline(seconds(20));
    std::vector<std::size_t> open(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) open.at(i) = i;
    for (const Row &row : rows)
        if (row.parsed) evaluator.early(*row.parsed);
    std::vector<List> shells;
    // Each pass starts what the rows still wait for; a chain of answers takes one more. It ends, for each brings every row further.
    while (!open.empty()) {
        std::vector<std::size_t> later, hard;
        for (const std::size_t i : open) {
            Row &row = rows.at(i);
            const Truth found = row.parsed ? evaluator.evaluate(*row.parsed) : Truth::unknown;
            if (found == Truth::waiting) later.push_back(i);
            else if (found == Truth::unknown) row.bash = true, hard.push_back(i);
            else row.answer = found == Truth::yes;
        }
        if (!hard.empty()) {
            shells.push_back(bash_for(helpers->text, rows, hard));
            (void)jobs.of(shells.back());
        }
        if (!jobs.finish(deadline)) { note("entropy-facts menu: a question was not answered in time"); return 1; }
        open = std::move(later);
    }
    for (const auto &shell : shells) {
        const Job &job = jobs.of(shell);
        if (job.code || job.strange) { note("entropy-facts menu: bash failed"); return 1; }
        for (std::string_view one : lines(job.out)) {
            const std::size_t colon = one.find(':');
            if (colon == std::string_view::npos) continue;
            const auto i = number<std::size_t>(one.substr(0, colon));
            const std::string_view value = one.substr(colon + 1);
            if (i && *i < rows.size() && rows.at(*i).bash && (value == "0" || value == "1")) rows.at(*i).answer = value == "1";
        }
    }
    std::string out;
    for (const Row &row : rows) {
        if (!row.answer || row.id.contains('\n')) continue;
        out += row.id + ":" + row.kind + ":" + (*row.answer ? "1" : "0");
        if (explain) out += std::string(row.bash ? " bash " : " here ") + row.expression;
        out += '\n';
    }
    return write_all(1, out, "the answers") ? 0 : 1;
}

}
