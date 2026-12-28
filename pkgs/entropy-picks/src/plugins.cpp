// The shell's plugins: listing them, adding one from git, removing and cloning.
#include "work.hpp"
#include <entropy/shell.hpp>
#include <pwd.h>

namespace picks {
namespace {

using entropy::is_file;
using entropy::is_folder;
using entropy::is_link;

std::string plugins_folder() { return in_home(".config/entropy/plugins"); }

bool valid_id(std::string_view id) {
    auto plain = [](char c) { return entropy::is_word(c) && c != '_'; };
    return !id.empty() && plain(id.front()) && !id.contains("..") && std::ranges::all_of(id, [](char c) { return entropy::is_word(c) || c == '.' || c == '-'; });
}

bool interactive() { return ::isatty(0) && ::isatty(1); }

std::optional<Json> json_of(const std::string &file) {
    auto text = entropy::read_file(file, 4U << 20U);
    return text ? Json::parse(*text) : std::nullopt;
}
std::string string_at(const Json &object, std::string_view key) {
    const Json &v = object[key];
    return v.type == Json::Null || (v.type == Json::Bool && !v.flag) ? std::string() : v.str();
}

// `find`: the manifests under FOLDER, between LEAST and MOST levels down.
void manifests(const std::string &folder, int depth, int least, int most, bool follow, List &out) {
    for (const auto &entry : entropy::entries(folder)) {
        const std::string path = folder + "/" + entry.name;
        const auto s = entropy::status(path, follow);
        if (!s) continue;
        const bool user = follow;
        if (depth >= least && S_ISREG(s->st_mode) && (entry.name == "manifest.json" || (!user && entry.name.ends_with(".manifest.json")))) out.push_back(path);
        // Hidden folders of the user's are stages and backups.
        if (S_ISDIR(s->st_mode) && depth < most && !(user && depth == 1 && entry.name.starts_with('.')) && out.size() < 10000) manifests(path, depth + 1, least, most, follow, out);
    }
}

Json catalog() {
    List paths, theirs;
    manifests(desktop_folder() + "/shell/plugins", 1, 2, 4, false, paths);
    std::ranges::sort(paths, in_order);
    manifests(plugins_folder(), 1, 2, 2, true, theirs);
    std::ranges::sort(theirs, in_order);
    paths.insert(paths.end(), theirs.begin(), theirs.end());

    std::vector<Json> found;
    for (const auto &path : paths) {
        const auto manifest = json_of(path);
        auto entry = manifest ? catalog_entry(*manifest, path) : std::nullopt;
        // One broken manifest ended jq and with it the whole list: it is left out instead, with a word.
        if (!entry) { note("entropy-plugin-catalog: left out, not a manifest: " + path); continue; }
        if (!(*entry)["id"].text.empty()) found.push_back(std::move(*entry));
    }
    std::ranges::stable_sort(found, {}, [](const Json &e) -> const std::string & { return e["id"].text; });
    Json out = Json::array();
    for (auto &entry : found)
        if (out.items.empty() || out.items.back()["id"].text != entry["id"].text) out.push(std::move(entry));
    return out;
}

// `entropy-shell shell WORDS...`; nothing when the shell does not answer.
std::optional<std::string> shell(List words) {
    words.insert(words.begin(), "shell");
    auto answer = entropy::Shell().call(words, seconds(20));
    if (!answer) { note("entropy-shell: " + answer.error().text); return std::nullopt; }
    return std::move(*answer);
}

// Waits until the shell knows ID.
bool discovered(const std::string &id) {
    for (int attempt = 0; attempt < 40 && !stopped_by; ++attempt) {
        const auto list = Json::parse(said({"entropy-plugin-list", "--json"}).text);
        if (list && std::ranges::any_of(list->items, [&](const Json &p) { return string_at(p, "id") == id; })) return true;
        nap(milliseconds(50));
    }
    return false;
}

struct Failed {
    std::string_view who;
    int operator()(std::string_view why) const {
        note(std::string(who) + ": " + std::string(why));
        return 1;
    }
};

bool confirmed(const std::string &question) {
    return !pass({"gum", "confirm", "--affirmative", phrase("common.yes"), "--negative", phrase("common.no"), question});
}
// gum draws on the terminal and reads keys there; what it picks is what it prints.
std::optional<std::string> chosen(List words, const std::string &list) {
    auto answer = entropy::run({.words = std::move(words), .time = a_day, .input = list, .terminal = true, .answer = true, .complain = true});
    if (!answer || answer->code) return std::nullopt;
    return chomp(answer->text);
}

// `cp -aL`: links are followed, modes and times kept.
entropy::Result<> copy(const std::string &from, const std::string &to, int depth, std::uint64_t &room) {
    const auto s = entropy::status(from);
    if (!s) return entropy::failed(errno, "cannot copy", from);
    if (depth > 32 || stopped_by) return entropy::fail("cannot copy " + from);
    const std::array<timespec, 2> times{s->st_atim, s->st_mtim};
    if (S_ISDIR(s->st_mode)) {
        if (::mkdir(to.c_str(), 0700) && errno != EEXIST) return entropy::failed(errno, "cannot make", to);
        for (const auto &entry : entropy::entries(from))
            if (auto done = copy(from + "/" + entry.name, to + "/" + entry.name, depth + 1, room); !done) return done;
        ::chmod(to.c_str(), s->st_mode & 07777U);
    } else {
        auto in = entropy::open_file(from);
        if (!in) return std::unexpected(std::move(in.error()));
        const auto size = static_cast<std::uint64_t>(std::max<off_t>(s->st_size, 0));
        if (size > room) return entropy::too_large("the plugin is larger than it may be");
        room -= size;
        const entropy::Fd out(entropy::open_raw(AT_FDCWD, to, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600));
        if (!out) return entropy::failed(errno, "cannot create", to);
        if (auto done = entropy::copy_bytes(*in, out, size + (1U << 20U), from); !done) return done;
        ::fchmod(out.get(), s->st_mode & 07777U);
    }
    ::utimensat(AT_FDCWD, to.c_str(), times.data(), 0);
    return {};
}

// FROM becomes TO in every text file below FOLDER that names it, as `rg | sed` did: hidden files and ones with NUL bytes are left.
entropy::Result<> rename_in(const std::string &folder, const std::string &from, const std::string &to, int depth) {
    for (const auto &entry : entropy::entries(folder)) {
        if (entry.name.starts_with('.')) continue;
        const std::string path = folder + "/" + entry.name;
        if (entry.type == DT_DIR && depth < 32)
            if (auto done = rename_in(path, from, to, depth + 1); !done) return done;
        if (entry.type != DT_REG) continue;
        auto text = entropy::read_file(path, 16U << 20U);
        if (!text || text->contains('\0') || !text->contains(from)) continue;
        entropy::replace_all(*text, from, to);
        if (auto done = entropy::write_file(path, *text); !done) return done;
    }
    return {};
}

entropy::Result<> copy_plugin(const std::string &source, const std::string &manifest, const std::string &target) {
    std::uint64_t room = 512U << 20U;
    if (entropy::base_name(manifest) == "manifest.json") return copy(source, target, 0, room);
    if (auto done = copy(manifest, target + "/manifest.json", 0, room); !done) return done;
    const auto read = json_of(manifest);
    if (!read) return entropy::fail("cannot read " + manifest);
    // Entry points first, then what else the manifest asks for; of the same target the first.
    std::vector<std::pair<std::string, std::string>> wanted;
    const Json &entry_points = (*read)["entryPoints"];
    if (entry_points.type != Json::Object && entry_points.type != Json::Array) return {};
    for (const Json &v : entry_points.items) wanted.emplace_back(v.str(), v.str());
    for (const Json &v : (*read)["entropy"]["clonePaths"].items) wanted.emplace_back(string_at(v, "source"), string_at(v, "target"));
    std::ranges::stable_sort(wanted, {}, &std::pair<std::string, std::string>::second);
    const auto twice = std::ranges::unique(wanted, {}, &std::pair<std::string, std::string>::second);
    wanted.erase(twice.begin(), twice.end());
    for (const auto &[from, to] : wanted) {
        if (to.starts_with('/') || to.contains("..")) return entropy::fail("invalid clone target path: " + to);
        const std::string path = source + "/" + from, into = target + "/" + to;
        if (auto made = entropy::make_folders(is_folder(path) ? into : std::string(entropy::folder_of(into))); !made) return made;
        if (auto done = copy(path, into, 0, room); !done) return done;
        if (from != to && !from.empty())
            if (auto done = rename_in(target, from, to, 0); !done) return done;
    }
    return {};
}

std::string user_name() {
    std::string name = environment("USER");
    if (name.empty()) name = said({"id", "-un"}).text;
    return name;
}

}

int plugin_list(Words words) {
    bool json = false;
    for (const auto &word : words) {
        if (word == "--json") json = true;
        else if (word == "-h" || word == "--help") { print_line("Usage: entropy plugin list [--json]"); return 0; }
        else return Failed{"entropy-plugin-list"}("unknown option: " + word);
    }
    const auto plugins = shell({"listPlugins"});
    if (!plugins) return 1;
    if (json) { print(*plugins + "\n"); return 0; }
    const auto read = plugins->empty() ? std::optional<Json>(Json::array()) : Json::parse(*plugins);
    const auto table = read ? plugin_table(*read) : std::nullopt;
    if (!table) { note("entropy-plugin-list: the shell's answer is not a list of plugins"); return 5; }
    print(*table);
    return 0;
}

int plugin_catalog(Words) {
    const Json all = catalog();
    print(pretty(all) + "\n");
    return 0;
}

int plugin_add(Words words) {
    const Failed fail{"entropy-plugin-add"};
    ::setenv("GIT_TERMINAL_PROMPT", "0", 1);
    ::setenv("GIT_SSH_COMMAND", or_else("GIT_SSH_COMMAND", "ssh -oBatchMode=yes").c_str(), 1);
    std::string url, enable;
    bool yes = false;
    for (const auto &word : words) {
        if (word == "--enable") enable = "true";
        else if (word == "--yes" || word == "-y") yes = true;
        else if (word == "-h" || word == "--help") { print_line("Usage: entropy plugin add [git-url] [--enable] [--yes]"); return 0; }
        else if (word.starts_with('-')) return fail("unknown add option: " + word);
        else if (!url.empty()) return fail("unexpected argument: " + word);
        else url = word;
    }
    auto confirm = [&](const std::string &question) { return yes || confirmed(question); };
    if (url.empty()) {
        if (!interactive()) return fail("a git URL is required (e.g. entropy plugin add https://github.com/acme/entropy-weather.git)");
        const auto typed = chosen({"gum", "input", "--prompt", phrase("plugin.gitUrlPrompt")}, "\n");
        if (!typed) return fail("cancelled");
        if (typed->empty()) return fail("a git URL is required");
        url = *typed;
    }
    // Refuses a URL that names a git option or a transport helper, and says why.
    if (pass({"entropy-git-url-check", url})) return 1;
    if (!yes) {
        note("\n⚠️  Plugins run as arbitrary, unsandboxed code inside your long-lived\n  entropy-shell process. Only add repos you trust, and review the code\n"
             "  before you enable it.\n\n      URL: " + url + "\n");
        if (!interactive()) return fail("refusing to continue without confirmation; pass --yes");
        if (!confirm(phrase("plugin.confirmAdd"))) return fail("aborted");
    }
    const std::string folder = plugins_folder(), stage = folder + "/.add.tmp." + std::to_string(::getpid());
    if (auto made = entropy::make_folders(folder); !made) return fail(made.error().text);
    (void)entropy::remove_tree(stage);
    auto drop = [&](const std::string &why) {
        (void)entropy::remove_tree(stage);
        return fail(why);
    };
    if (pass({"git", "clone", "--", url, stage})) return drop("failed to clone " + url);
    if (pass({"entropy-plugin-validate", stage})) return drop("refusing to add: validation failed");
    const auto manifest = json_of(stage + "/manifest.json");
    const std::string id = manifest ? string_at(*manifest, "id") : std::string();
    if (!valid_id(id)) return drop("refusing to add: validation failed");       // it names a folder
    const Said all = said({"entropy-plugin-catalog"});
    const auto known = Json::parse(all.text);
    if (all.code || !known) return drop("could not inspect installed plugin ids");
    for (const Json &plugin : known->items)
        if (string_at(plugin, "id") == id) {
            if (const std::string at = string_at(plugin, "manifestPath"); !at.empty()) return drop("plugin id '" + id + "' is already used by " + at);
            break;
        }
    const std::string target = folder + "/" + id;
    if (entropy::exists(target) || is_link(target)) return drop("plugin '" + id + "' is already installed; update it with: entropy plugin update " + id);
    if (::rename(stage.c_str(), target.c_str())) return drop("cannot rename to " + target);
    print_line("Added " + id + " into " + target);
    if (!shell({"rescanPlugins"})) return 1;

    if (enable.empty()) enable = !yes && interactive() && confirm(phrase("plugin.confirmEnable", {id})) ? "true" : "false";
    if (enable != "true") { print_line("Enable it later with: entropy plugin enable " + id); return 0; }
    List placement{"entropy-plugin-enable", id};
    const Json &kinds = (*manifest)["kinds"];
    auto kind = [&](std::string_view name) { return std::ranges::any_of(kinds.items, [&](const Json &k) { return k.is_string() && k.text == name; }); };
    if (interactive() && !yes && !kind("bar") && kind("bar-widget")) {
        std::string section = string_at((*manifest)["barWidget"], "defaultSection");
        if (section.empty() || section == "center") section = "centerEnd";      // a manifest's center means beside the clock
        const auto picked = chosen({"gum", "choose", "--header=" + phrase("plugin.barSection", {id}), "--selected", section}, "left\ncenterBegin\ncenter\ncenterEnd\ntray\nright\n");
        if (picked && !picked->empty()) placement.insert(placement.end(), {"--section", *picked});
    }
    if (!discovered(id)) return fail("plugin '" + id + "' is not known");
    return pass(placement);
}

int plugin_remove(Words words) {
    const Failed fail{"entropy-plugin-remove"};
    std::string id;
    bool yes = false;
    for (const auto &word : words) {
        if (word == "--yes" || word == "-y") yes = true;
        else if (word == "-h" || word == "--help") { print_line("Usage: entropy plugin remove [id] [--yes]"); return 0; }
        else if (word.starts_with('-')) return fail("unknown remove option: " + word);
        else if (!id.empty()) return fail("unexpected argument: " + word);
        else id = word;
    }
    const std::string folder = plugins_folder();
    if (!is_folder(folder)) return fail("no plugins installed");
    if (id.empty()) {
        if (!interactive()) return fail("a plugin-id is required");
        List there;
        for (const auto &entry : entropy::entries(folder))
            if ((entry.type == DT_DIR || entry.type == DT_LNK) && !entry.name.starts_with('.')) there.push_back(entry.name);
        std::ranges::sort(there, in_order);
        if (there.empty()) return fail("no plugins installed");
        std::string list;
        for (const auto &name : there) list += name + "\n";
        const auto picked = chosen({"gum", "choose", "--header=" + phrase("plugin.removeWhich")}, list);
        if (!picked) return fail("cancelled");
        id = *picked;
        if (id.empty()) return fail("nothing selected");
    }
    if (!valid_id(id)) return fail("invalid plugin id '" + id + "'");
    const std::string target = folder + "/" + id;
    if (!entropy::exists(target) && !is_link(target)) return fail("plugin '" + id + "' is not installed");

    const auto list = shell({"listPlugins"});
    if (!list) return 1;
    std::string enabled, cloned_from;
    if (!list->empty()) {
        const auto read = Json::parse(*list);
        if (!read) return fail("the shell's answer is not a list of plugins");
        for (const Json &plugin : read->items)
            if (string_at(plugin, "id") == id) enabled += (enabled.empty() ? "" : "\n") + plugin["enabled"].str();
    }
    if (is_file(target + "/manifest.json")) {
        const auto manifest = json_of(target + "/manifest.json");
        if (!manifest) return fail("cannot read " + target + "/manifest.json");
        cloned_from = string_at((*manifest)["entropy"], "clonedFrom");
    }
    const bool linked = is_link(target), from_git = !linked && is_folder(target + "/.git");
    if (!yes) {
        if (!interactive()) return fail("refusing to continue without confirmation; pass --yes");
        const std::string question = linked ? phrase("plugin.confirmUnlink", {id, entropy::link_text(target)}) : phrase(from_git ? "plugin.confirmDelete" : "plugin.confirmRemove", {id});
        if (!confirmed(question)) return fail("aborted");
    }
    if (enabled == "true" && !shell({"setPluginEnabled", id, "false"})) return 1;

    if (linked) {
        if (::unlink(target.c_str())) return fail("cannot remove " + target);
        print_line("Unlinked " + id + ".");
    } else if (from_git) {
        if (auto gone = entropy::remove_tree(target); !gone) return fail(gone.error().text);
        print_line("Removed " + id + ".");
    } else {
        const std::time_t now = std::time(nullptr);
        std::tm utc{};
        std::array<char, 32> stamp{};
        ::gmtime_r(&now, &utc);
        const std::size_t length = std::strftime(stamp.data(), stamp.size(), "%Y%m%d%H%M%S", &utc);
        const std::string base = folder + "/." + id + ".bak." + std::string(stamp.data(), length);
        std::string backup = base;
        for (int n = 1; entropy::exists(backup); ++n) backup = base + "-" + std::to_string(n);
        if (::rename(target.c_str(), backup.c_str())) return fail("failed to move " + target + " to backup");
        print_line("Removed " + id + ". Backup at: " + backup);
    }
    if (!shell({"rescanPlugins"})) return 1;
    if (!cloned_from.empty() && enabled == "true") print_line("Restored " + cloned_from + ".");
    else if (enabled == "true") print_line("Plugin was enabled and was unloaded from entropy-shell.");
    return 0;
}

int plugin_clone(Words words) {
    const Failed fail{"entropy-plugin-clone"};
    std::string source;
    bool edit = false;
    std::size_t at = 0;
    if (!words.empty() && !words.front().starts_with("--")) source = words[at++];
    for (; at < words.size(); ++at) {
        if (words[at] == "--edit") edit = true;
        else if (words[at] == "-h" || words[at] == "--help") {
            print("Usage: entropy plugin clone <source-id> [--edit]\n\n"
                  "Copies a built-in plugin into ~/.config/entropy/plugins/<username>.<id>/ so you\n"
                  "can edit it freely. The clone keeps all of the source plugin's files and kinds\n"
                  "and uses \"My <name>\" as its display name, then replaces the built-in with the\n"
                  "clone. The username prefix keeps the id yours, so a shared clone does not\n"
                  "collide with anyone else's. --edit opens the clone in $EDITOR afterwards.\n\n");
            return 0;
        } else return fail("unknown clone option: " + words[at]);
    }
    if (source.empty()) return fail("clone source is required");

    const auto known = Json::parse(said({"entropy-plugin-catalog"}).text);
    std::string source_folder, source_manifest, name;
    if (known)
        for (const Json &plugin : known->items)
            if (plugin["firstParty"].truthy() && string_at(plugin, "id") == source) {
                source_folder = string_at(plugin, "sourceDir");
                source_manifest = string_at(plugin, "manifestPath");
                name = string_at(plugin, "name");
                break;
            }
    if (source_folder.empty()) return fail("unknown built-in plugin: " + source);

    const std::string new_id = user_name() + "." + (source.starts_with("entropy.") ? source.substr(8) : source);
    if (!valid_id(new_id)) return fail("invalid plugin id '" + new_id + "'");
    const std::string folder = plugins_folder(), target = folder + "/" + new_id;
    if (entropy::exists(target) || is_link(target)) return fail(target + " already exists");
    if (auto made = entropy::make_folders(folder); !made) return fail(made.error().text);

    catch_signals();
    std::string stage = folder + "/.clone.XXXXXX";
    if (!::mkdtemp(stage.data())) return fail("cannot make a folder in " + folder);
    // Until it is enabled, whatever was made goes again.
    struct Cleanup {
        std::string stage, target;
        ~Cleanup() {
            for (const auto *path : {&stage, &target})
                if (!path->empty()) (void)entropy::remove_tree(*path);
        }
    } cleanup{stage, {}};      // the target is ours only once our folder has its name

    if (auto done = copy_plugin(source_folder, source_manifest, stage); !done) return fail(done.error().text);
    const std::string manifest_path = stage + "/manifest.json";
    auto manifest = json_of(manifest_path);
    if (!manifest || !manifest->is_object()) return fail("cannot read " + manifest_path);
    manifest->set("id", Json(new_id));
    manifest->set("name", Json("My " + name));
    if (Json *widget = manifest->find("barWidget"); widget && widget->is_object()) widget->set("displayName", Json("My " + name));
    Json about = (*manifest)["entropy"].is_object() ? (*manifest)["entropy"] : Json::object();
    about.set("clonedFrom", Json(source));
    about.erase("clonePaths");
    manifest->set("entropy", std::move(about));
    ::unlink(manifest_path.c_str());
    if (auto done = entropy::create_file(manifest_path, pretty(*manifest) + "\n"); !done) return fail(done.error().text);
    if (stopped_by || ::rename(stage.c_str(), target.c_str())) return fail("cannot rename to " + target);
    cleanup.stage.clear();
    cleanup.target = target;

    if (!shell({"rescanPlugins"})) return 1;
    if (!discovered(new_id)) return fail("cloned plugin '" + new_id + "' was not discovered");
    if (const int code = pass({"entropy-plugin-enable", new_id}, true)) return code;
    cleanup.target.clear();
    (void)pass({"entropy-notification-send", "-g", "\U000f0431", phrase("plugin.editingClone"), phrase("plugin.replacedByClone")});
    print_line("Cloned " + source + " to " + target + " and switched to " + new_id);
    if (!edit) return 0;
    // EDITOR may carry flags.
    const std::string editor = environment("EDITOR");
    List command;
    for (std::string_view word : entropy::words(editor)) command.emplace_back(word);
    if (command.empty()) return fail("EDITOR is not set");
    command.push_back(target);
    return become(command);
}

int menu_plugin(Words words) {
    const std::string verb = words.empty() ? std::string() : words.front();
    if (verb != "enable" && verb != "disable" && verb != "clone" && verb != "remove") {
        note("Usage: entropy-menu-plugin <enable|disable|clone|remove>");
        return 1;
    }
    const std::string key = verb == "enable" ? "Enable" : verb == "disable" ? "Disable" : verb == "clone" ? "Clone" : "Remove";
    const std::string title = phrase("plugin." + verb + "Title"), none = phrase("plugin.noneTo" + key);
    const Said list = said({"entropy-plugin-list", "--json"});
    if (list.code) return list.code;
    const auto plugins = Json::parse(list.text);
    const auto rows = plugins ? plugin_rows(*plugins, verb) : std::nullopt;
    if (!rows) { note("entropy-menu-plugin: the shell's answer is not a list of plugins"); return 5; }
    if (rows->empty()) return pass({"entropy-notification-send", none});
    const Said selection = said({"entropy-menu-select", title}, *rows, false, a_day);
    if (selection.code || selection.text.empty()) return 0;
    std::string id;
    for (std::string_view line : entropy::lines(selection.text)) {
        const auto tab = line.find('\t');
        std::string_view field = line;
        if (tab != line.npos) field = line.substr(tab + 1, line.find('\t', tab + 1) - tab - 1);
        (id += id.empty() ? "" : "\n") += field;
    }
    if (id.empty()) return 1;
    if (!id.contains('.')) id = "entropy." + id;        // the base plugins are listed without their prefix
    if (verb == "clone") return pass({"entropy-launch-floating-terminal-with-presentation", "entropy-plugin-clone " + shell_quoted(id) + " --edit"});
    if (verb == "remove") return pass({"entropy-launch-floating-terminal-with-presentation", "entropy-plugin-remove " + shell_quoted(id)});
    return pass({"entropy-plugin-" + verb, id});
}

}
