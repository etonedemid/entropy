// Author: etonedemid
// The keys of Tmux and of Herdr, as a list to search or to print.
#include "moves.hpp"
#include "parse.hpp"
#include <cstdlib>
#include <entropy/text.hpp>
#include <ctime>

using namespace entropy;

namespace moves {
namespace {

struct Wish {
    bool print = false;
    std::string config;
};
Wish wish_of(Words words, std::string config) {
    Wish wish{false, std::move(config)};
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words.subspan(i).front();
        if (word == "--print" || word == "-p") wish.print = true;
        else if (word == "--config") wish.config = ++i < words.size() ? words.subspan(i).front() : std::string();
        else wish.config = word;
    }
    return wish;
}

// The list in the menu, which stays up as long as the person reads it.
int show(std::string records, const std::string &title) {
    while (records.ends_with('\n')) records.pop_back();
    records += '\n';
    const long long height = focused_height(hypr("/monitors").value_or("")).value_or(900);
    auto child = start({.words = {"entropy-menu-select", phrase(title), "--", "--width", "800", "--height", std::to_string(height * 40 / 100)},
                        .input = std::move(records), .complain = true});
    if (!child) { note(child.error().text); return 0; }
    if (!child->wait(Deadline(std::chrono::hours(24)))) child->leave();
    return 0;
}

struct Listed {
    std::string records;
    bool whole = false;     // tmux ended by itself: this may be kept
};
// A server of its own with no keys but the file's, so that the person's sessions are not touched.
std::optional<Listed> ask_tmux(const std::string &config) {
    std::string folder = or_else("TMPDIR", "/tmp") + "/tmp.XXXXXXXXXX";
    if (!::mkdtemp(folder.data())) { note("cannot make a folder for tmux"); return std::nullopt; }
    const std::string socket = folder + "/tmux";
    List words{"tmux", "-S", socket, "-f", "/dev/null", "start-server"};
    for (const char *table : {"prefix", "root", "copy-mode", "copy-mode-vi"}) words.insert(words.end(), {";", "unbind-key", "-a", "-T", table});
    words.insert(words.end(), {";", "source-file", config, ";", "show-options", "-g", "prefix", ";", "show-options", "-g", "prefix2"});
    for (const char *table : {"prefix", "root", "copy-mode-vi"}) words.insert(words.end(), {";", "list-keys", "-aN", "-T", table, "-P", table});
    auto answer = run({.words = std::move(words), .time = seconds(10), .answer = true, .complain = true});
    (void)said({"tmux", "-S", socket, "kill-server"}, seconds(5));       // most often it has ended by itself
    ::unlink(socket.c_str());
    ::rmdir(folder.c_str());
    // tmux ends with a failure when a table it is asked for has no keys, after listing the others: what it listed counts.
    if (!answer) { note(answer.error().text); return std::nullopt; }
    return Listed{tmux_records(answer->text), answer->code < 128};
}

// The records go to INTO, or out when there is none.
void tmux_list(const std::string &config, std::string *into) {
    const std::string text = text_of(config, text_limit);
    const auto give = [&](std::string_view records) {
        if (into) *into += records;
        else print(records);
    };
    const auto uncached = [&] {
        if (const auto listed = ask_tmux(config)) give(listed->records);
    };
    if (!tmux_cacheable(text)) return uncached();
    // The same name as the script's: tmux's version and the file, hashed.
    const auto sum = run({.words = {"sha256sum"}, .input = "v1\n" + said({"tmux", "-V"}).text + "\n" + text, .answer = true});
    if (!sum || sum->code || sum->text.size() < 64) return uncached();
    const std::string folder = or_else("XDG_CACHE_HOME", in_home(".cache")) + "/entropy", name = "tmux-keybindings-" + sum->text.substr(0, 64) + ".records", file = folder + "/" + name;
    if (const std::string kept = text_of(file, text_limit); !kept.empty()) return give(kept);
    if (!make_folders(folder)) return uncached();
    const auto listed = ask_tmux(config);
    if (!listed || listed->records.empty()) return;
    give(listed->records);
    if (!listed->whole) return;
    if (auto done = write_file(file, listed->records); !done) return note(done.error().text);
    // Older ones go, but not one that another run wrote just now.
    for (const auto &entry : entries(folder)) {
        if (entry.name == name || !entry.name.starts_with("tmux-keybindings-") || !entry.name.ends_with(".records")) continue;
        const std::string other = folder + "/" + entry.name;
        if (const auto is = status(other, false); is && S_ISREG(is->st_mode) && std::time(nullptr) - is->st_mtim.tv_sec >= 120) ::unlink(other.c_str());
    }
}

}

int tmux_keys(Words words) {
    Wish wish = wish_of(words, or_else("TMUX_CONF", in_home(".config/tmux/tmux.conf")));
    if (!is_file(wish.config)) {
        const std::string usual = desktop_folder() + "/config/tmux/tmux.conf";
        if (!is_file(usual)) { note("Tmux config not found: " + wish.config); return 1; }
        wish.config = usual;
    }
    if (wish.print) {
        (void)tmux_list(wish.config, nullptr);
        return 0;       // as the script, which says nothing more when there is nothing to list
    }
    std::string records;
    (void)tmux_list(wish.config, &records);
    return show(std::move(records), "keybindings.tmuxTitle");
}

int herdr_keys(Words words) {
    Wish wish = wish_of(words, environment("HERDR_CONFIG_PATH"));
    if (wish.config.empty()) wish.config = or_else("XDG_CONFIG_HOME", in_home(".config")) + "/herdr/config.toml";
    // With no file Herdr runs on its own defaults, so nothing else stands in for it.
    const std::string config = is_file(wish.config) ? text_of(wish.config, text_limit) : std::string();
    const auto defaults = run({.words = {"herdr", "--default-config"}, .time = seconds(10), .answer = true, .complain = true});
    if (!defaults) note(defaults.error().text);
    const std::string records = herdr_records(defaults ? std::string_view(defaults->text) : std::string_view(), config);
    if (wish.print) {
        print(records);
        return 0;       // as the script
    }
    return show(records, "keybindings.herdrTitle");
}

}
