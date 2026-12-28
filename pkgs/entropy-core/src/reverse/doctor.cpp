// Author: etonedemid
// `entropy doctor`: every check of entropy/doctor.py. The quick ones are those of `entropy status` (command/checks.cpp).
#include "../command/commands.hpp"
#include "sha256.hpp"
#include <linux/magic.h>
#include <set>
#include <sys/vfs.h>

namespace command {
namespace {

using Found = std::vector<Finding>;

// shutil.which. An empty part of PATH is the folder we are in, which is Python's to look at.
bool have(std::string_view name) {
    const std::string path = variable("PATH").value_or("");
    if (path.empty() || path.starts_with(':') || path.ends_with(':') || path.contains("::")) hand_over();
    return !program(tool(name)).empty();
}
std::string first_words(std::vector<std::string> names) {
    const bool more = names.size() > 4;
    if (more) names.resize(4);
    return joined(names, ", ") + (more ? " and more" : "");
}

// The start-up images, which only root may look at. Asked first: nothing here takes longer.
class Images {
    const bool root = ::geteuid() == 0;
    std::optional<Asked> asked;
public:
    Images() {
        if (!have("entropy-uki")) return;
        std::vector<std::string> words;
        if (!root) words = {tool("sudo"), "-n"};
        for (const std::string &word : {tool("entropy-uki"), std::string("status"), std::string("--json")}) words.push_back(word);
        asked.emplace(std::move(words), std::chrono::seconds(60));
    }
    void look(Found &out) {
        if (!asked) return;
        const auto answer = asked->heard();
        const auto found = json_of(answer.value_or(Answer{}).text);
        if (!found) {
            // Whether sudo wants a password is only worth a question of its own when there is no answer.
            if (root || !Asked({tool("sudo"), "-n", "true"}).hear().code) {
                if (answer) hand_over();
                out.push_back({"bad", "entropy-uki does not say how the start-up images are: " + (root ? tool("entropy-uki") : std::string("sudo")) + " did not finish within 60 s", "sudo entropy-uki status"});
                return;
            }
            out.push_back({"skip", "the start-up images were not looked at: that needs the password", "sudo entropy doctor"});
            return;
        }
        if (!found->is_object()) hand_over();
        const std::string build = "sudo entropy-uki build";
        if (!(*found)["mounted"].truthy()) {
            const std::string where = found->find("esp") ? said((*found)["esp"]) : "/efi";
            out.push_back({"bad", where + " is not mounted, so updates cannot place start-up images", "sudo mount " + where});
            return;
        }
        const Json &images = (*found)["images"];
        if (found->find("images") && images.type != Json::Array) hand_over();
        std::set<std::string> names;
        for (const Json &i : images.items) {
            for (auto key : {"signed", "current", "kernel", "entry"}) if (!i.is_object() || !i.find(key)) hand_over();
            if (!i["name"].is_string() || !names.insert(said(i["name"])).second) hand_over();
        }
        if (!names.contains("entropyos")) out.push_back({"bad", "the start-up image of Entropy is missing: the computer would not start into it", build});
        if (!names.contains("entropyos-rewind")) out.push_back({"warn", "the start-up image of Rewind is missing: a system that does not start could not be taken back", build});
        for (const Json &i : images.items) {
            const std::string name = i["name"].text;
            if (!i["signed"].truthy() && (*found)["secure_boot"].truthy()) out.push_back({"bad", name + ".efi is not signed and Secure Boot is on, so the computer would refuse it", build + "   signs it"});
            else if (!i["current"].truthy()) out.push_back({name == "entropyos" ? "bad" : "warn", name + ".efi holds kernel " + said(i["kernel"]) + ", which is not installed any more", build});
            else if (!i["entry"].truthy()) out.push_back({"warn", "the firmware's list has no entry for " + name + ".efi", "sudo entropy-uki register"});
        }
    }
};

class Firewall {
    bool there = have("ufw"), on = false;
    std::optional<Asked> asked;
public:
    Firewall() {
        if (!there) return;
        const auto text = read_file("/etc/ufw/ufw.conf", 1U << 20U);
        if (!text && (text.error().code == 0 || text.error().code == EFBIG)) hand_over();       // no plain file, or a large one
        const auto found = must(settings_of(text.value_or(std::string())));
        const auto enabled = found.find("ENABLED");
        if (enabled != found.end() && !is_ascii(enabled->second)) hand_over();
        on = enabled != found.end() && lower(enabled->second) == "yes";
        if (on) asked.emplace(std::vector<std::string>{tool("systemctl"), "is-active", "ufw"});
    }
    void look(Found &out) {
        if (!there) out.push_back({"warn", "there is no firewall", "sudo pacman -S ufw && sudo systemctl enable --now ufw && sudo ufw enable"});
        else if (!on) out.push_back({"bad", "the firewall is off", "sudo ufw enable"});
        else if (const Answer said = asked->hear(); trim(said.text) != "active") out.push_back({"bad", "the firewall is set up and did not start", "sudo systemctl enable --now ufw"});
    }
};

// What systemd-oomd ended within a day. It goes by swap, so that is seldom the program that took the memory.
class Memory {
    Asked asked{{tool("journalctl"), "-q", "--no-pager", "--since", "-1day", "-o", "json", "--output-fields=USER_UNIT,UNIT", "MESSAGE_ID=d989611b15e44c9dbf31e3c81256e4ed"}};

    // app-Hyprland-google\x2dchrome-5ab4d154.scope is google-chrome.
    static std::string program_of(std::string_view unit) {
        const std::size_t dot = unit.rfind('.');
        const std::string_view stem = unit.substr(0, dot == unit.npos ? 0 : dot);
        if (stem.starts_with("agent-")) return "an agent";
        if (!stem.starts_with("app-")) return std::string(stem);
        std::size_t dash = stem.rfind('-');
        std::string_view last = stem.substr(dash + 1);
        const auto hex = [](char c) { return is_digit(c) || (c >= 'a' && c <= 'f'); };
        if (dash > 3 && !last.empty() && (std::ranges::all_of(last, is_digit) || (last.size() == 8 && std::ranges::all_of(last, hex)))) {
            const std::string_view before = stem.substr(0, dash);
            dash = before.rfind('-');
            last = before.substr(dash + 1);
        }
        last = last.substr(0, last.find('@'));
        std::string name;
        while (!last.empty()) {
            if (last.starts_with("\\x") && last.size() > 3 && hex(last.at(2)) && hex(last.at(3))) {
                unsigned char byte = 0;
                const std::string_view two = last.substr(2, 2);
                std::from_chars(std::to_address(two.begin()), std::to_address(two.end()), byte, 16);
                name += static_cast<char>(byte);
                last.remove_prefix(4);
            } else {
                name += last.front();
                last.remove_prefix(1);
            }
        }
        if (!is_text(name)) hand_over();
        return name.empty() ? std::string(stem) : name;
    }
public:
    void look(Found &out) {
        const Answer answer = asked.hear();
        if (!is_plain(answer.text)) hand_over();
        std::vector<std::string> ended;
        for (std::string_view line : lines(answer.text)) {
            const auto entry = json_of(std::string(line));
            if (!entry || !entry->is_object()) hand_over();
            const Json &unit = (*entry)[(*entry)["USER_UNIT"].truthy() ? "USER_UNIT" : "UNIT"];
            if (!unit.is_string() || unit.text.ends_with(".slice")) continue;       // a slice is only told that one of its units was meant
            const std::string &at = (*entry)["__REALTIME_TIMESTAMP"].text;
            long microseconds = 0;
            if (at.empty() || !std::ranges::all_of(at, is_digit) || std::from_chars(std::to_address(at.begin()), std::to_address(at.end()), microseconds).ec != std::errc()) hand_over();
            ended.push_back(program_of(unit.text) + " (" + when(microseconds / 1000000) + ")");
        }
        std::ranges::reverse(ended);
        if (!ended.empty()) out.push_back({"warn", "memory was short, and systemd-oomd ended " + first_words(std::move(ended)), "journalctl -u systemd-oomd --since -1day   says how full memory and swap were"});
    }
};

class Desktop {
    std::optional<Asked> asked;
public:
    Desktop() {
        if (!variable("HYPRLAND_INSTANCE_SIGNATURE").value_or("").empty() && have("hyprctl")) asked.emplace(std::vector<std::string>{tool("hyprctl"), "configerrors"}, std::chrono::seconds(5));
    }
    void look(Found &out) {
        const std::string home = variable("HOME").value_or(""), move = "/usr/lib/entropy/entropy-move-home";
        const auto stays = [&](std::string_view folder) { const auto is = status(home + std::string(folder), false); return is && S_ISDIR(is->st_mode); };
        if (!home.empty() && (stays("/.config/omarchy") || stays("/.local/state/omarchy")) && !exists("/etc/tmpfiles.d/entropy-bridge.conf"))
            out.push_back({"warn", "settings in your home still have their names from before", move + "   moves them; " + move + " --report   says what did not go"});
        if (!asked) return;
        const auto answer = asked->heard();
        if (!answer || answer->code) return;
        if (!is_plain(answer->text)) hand_over();
        for (std::string_view line : lines(answer->text)) {
            line = trim(line);
            if (line.empty()) continue;
            if (lower(line) != "no errors" && lower(line) != "ok")
                out.push_back({"bad", "Hyprland found a mistake in its settings: " + must(cut(line, 200)), "hyprctl configerrors   shows all of them; Hyprland --verify-config checks before a reload"});
            return;
        }
    }
};

class Disk {
    std::optional<Asked> asked;
public:
    Disk() {
        if (::geteuid() != 0) return;
        if (stand_in("stat")) hand_over();
        struct statfs s{};
        if (!::statfs("/", &s) && s.f_type == BTRFS_SUPER_MAGIC) asked.emplace(std::vector<std::string>{tool("btrfs"), "device", "stats", "/"});
    }
    void look(Found &out) {
        if (!asked) return;
        const Answer answer = asked->hear();
        if (!is_plain(answer.text)) hand_over();
        std::string bad;
        for (std::string_view line : lines(answer.text)) {
            if (line.empty() || line.ends_with(" 0")) continue;
            std::vector<std::string> parts;
            for (auto word : words(line)) parts.emplace_back(word);
            bad += (bad.empty() ? "" : "; ") + joined(parts, " ");
        }
        if (!bad.empty()) out.push_back({"bad", "the disk returned wrong data: " + bad, "sudo btrfs scrub start /   finds what is damaged; copy what matters to another disk"});
    }
};

// -- packaged files that the overlay hook left as they are because they are newer than ours, by the same rules as the hook
constexpr std::string_view overlay = "/usr/share/entropy/overlay";

enum class Theirs { same, known, new_ };        // known: also when there is none, or it cannot be read
Theirs compared(const std::string &ours, const std::string &theirs, const std::set<std::string, std::less<>> &made_for) {
    const auto x = status(ours), y = status(theirs);
    if (!x || !y) return Theirs::known;
    if (!S_ISREG(x->st_mode) || !S_ISREG(y->st_mode)) {
        if (S_ISDIR(y->st_mode)) return Theirs::known;
        hand_over();
    }
    std::vector<char> one(1UZ << 16U), other(1UZ << 16U);
    // 0 at the end; fewer than asked for only there.
    auto fill = [](const Fd &from, std::vector<char> &into) -> std::optional<std::string_view> {
        std::size_t have = 0;
        while (have < into.size()) {
            const ssize_t got = ::read(from.get(), std::span(into).subspan(have).data(), into.size() - have);
            if (got < 0 && errno == EINTR) continue;
            if (got < 0) return std::nullopt;
            if (!got) break;
            have += static_cast<std::size_t>(got);
        }
        return std::string_view(into.data(), have);
    };
    if (x->st_size == y->st_size) {
        const auto a = open_file(ours), b = open_file(theirs);
        if (!a || !b) return Theirs::known;
        for (;;) {
            const auto m = fill(*a, one), n = fill(*b, other);
            if (!m || !n) return Theirs::known;
            if (*m != *n) break;
            if (m->empty()) return Theirs::same;
        }
    }
    const auto file = open_file(theirs);
    if (!file) return Theirs::known;
    Sha256 sum;
    for (;;) {
        const auto part = fill(*file, other);
        if (!part) return Theirs::known;
        if (part->empty()) break;
        sum.add(*part);
    }
    return made_for.contains(sum.hex() + "  " + theirs) ? Theirs::known : Theirs::new_;
}

struct Restyled {
    std::set<std::string, std::less<>> made_for;                        // what the hook put there itself counts as known
    std::set<std::string> kept, late;

    void read(const std::string &path) {
        const std::string text = text_of(path);
        if (!is_plain(text)) hand_over();
        for (std::string_view line : lines(text)) {
            if (line.find("  /") != line.npos) made_for.emplace(trim(line));
        }
    }
    void walk(const Fd &folder, const std::string &path, int depth) {
        const auto inside = entries(folder);
        if (!inside || depth > 40) hand_over();
        for (const auto &[name, type] : *inside) {
            const std::string at = path + "/" + name;
            if (!is_plain(name)) hand_over();
            if (type == DT_DIR) {
                if (const auto below = open_folder(name, folder.get(), false)) walk(*below, at, depth + 1);
            } else if (type != DT_LNK || !is_folder(at)) {
                const std::string theirs = at.substr(overlay.size());
                const Theirs how = compared(at, theirs, made_for);
                if (how != Theirs::same) (how == Theirs::known ? late : kept).insert(theirs);
            }
        }
    }
};

void look(Found &out) {
    Restyled all;
    const std::string laid = text_of("/var/lib/entropy/overlay.laid"), sums = "/usr/share/entropy/overlay.sums.d";
    if (!is_plain(laid)) hand_over();
    for (std::string_view line : lines(laid)) all.made_for.emplace(line);
    std::vector<std::string> names;
    for (const Entry &e : entries(sums)) names.push_back(e.name);
    std::ranges::sort(names);
    for (const std::string &name : names) all.read(sums + "/" + name);
    if (const auto top = open_folder(std::string(overlay))) all.walk(*top, std::string(overlay), 0);
    const std::vector<std::string> kept(all.kept.begin(), all.kept.end()), late(all.late.begin(), all.late.end());
    if (!kept.empty())
        out.push_back({"warn", "the desktop changed something that Entropy restyles, so " + count_of(kept.size(), "file is", "files are") + " not restyled: " + first_words(kept),
                       "entropy update   brings a restyled one when there is one; until then only the look differs"});
    if (!late.empty()) out.push_back({"warn", count_of(late.size(), "restyled file is", "restyled files are") + " not in place: " + first_words(late), "sudo /usr/lib/entropy/overlay"});
}

}

int tell_doctor(Screen &screen, bool json) {
    Images images;                      // each has its question out before the first answer is waited for
    Memory memory;
    Checks checks;
    Firewall firewall;
    Desktop desktop;
    Disk disk;
    std::map<std::string_view, Found> found;
    look(found["Look"]);
    for (auto &[name, findings] : checks.each()) found[name] = std::move(findings);
    memory.look(found["Memory"]);
    firewall.look(found["Firewall"]);
    desktop.look(found["Desktop"]);
    disk.look(found["Disk"]);
    images.look(found["Start-up"]);
    constexpr std::array<std::string_view, 13> names{"Services", "Memory", "Space", "Kernel and driver", "Packages", "Settings files", "Restart", "Start-up", "Firewall", "Checkpoints", "Look", "Desktop", "Disk"};
    std::size_t wrong = 0;
    for (const auto &[name, findings] : found) wrong += static_cast<std::size_t>(std::ranges::count_if(findings, [](const Finding &f) { return f.level != "skip"; }));
    if (json) {
        Json out = Json::object();
        out.set("ok", !wrong);
        Json &all = out.set("checks", Json::array());
        for (std::string_view name : names) {
            Json one = Json::object(), list = Json::array();
            for (const auto &[level, what, fix] : found[name]) {
                Json said = Json::object();
                said.set("level", level);
                said.set("what", what);
                said.set("fix", fix);
                list.push(std::move(said));
            }
            one.set("name", std::string(name));
            one.set("findings", std::move(list));
            all.push(std::move(one));
        }
        screen.line(dumped(out));
        return screen.show(wrong ? 1 : 0);
    }
    screen.head("entropy doctor");
    // What is fine goes by first, so what is not stands at the end, where the eye stops.
    for (std::string_view name : names) if (found[name].empty()) screen.done(lower(name));
    for (std::string_view name : names)
        for (const auto &[level, what, fix] : found[name]) {
            screen.log(level == "bad" ? screen.pale("[FAILED]") : level == "warn" ? screen.pale("[ WARN ]") : screen.dim("[ SKIP ]"), lower(name) + ": " + clean(what));
            if (!fix.empty()) screen.note(fix);
        }
    screen.line();
    screen.line(wrong ? screen.pale(count_of(wrong, "thing needs", "things need") + " attention") : "all fine");
    return screen.show(wrong ? 1 : 0);
}

}
