// Author: etonedemid
// entropy-bar: where the bar is, what lies behind it and which widgets it carries.
#include "shellfile.hpp"
#include <thread>

namespace settings {
namespace {

constexpr std::string_view usage = R"(Usage: entropy bar <command> [args...]

  use <id>                             Use a bar option as the active bar
  reset                                Return to the built-in Entropy bar
  defaults                             Restore the default bar and service widgets
  position [top|bottom|left|right]     Bar position; prints the current one
                                       when given none
  background [opaque|glassy|none|cycle]
                                       Bar background: glassy shows what is
                                       behind the bar blurred, cycle steps
                                       none, glassy, opaque; prints the
                                       current one when given none
  put <id> [placement]                 Put a widget on the bar, leaving one
                                       that is already there where it is
  move <id> [placement]                Move a widget within or between sections
  set <id> <key> <value> [--json] [placement]
                                       Set a per-widget option
  get <id> <key>                       Print a per-widget option

Placement:
  --section <section>                  Target section: left, centerBegin,
                                       center, centerEnd, tray, or right;
                                       tray is the tray's drawer
  --index <n>                          Target index
  --before <id>                        Insert before a widget
  --after <id>                         Insert after a widget
  --from-section <section>             Source section
  --from-index <n>                     Source index

The center section is the box in the middle of the bar: its widgets are
centered as one group. centerBegin and centerEnd hang off the box's two edges.

Enable and disable widgets with 'entropy plugin enable' and
'entropy plugin disable'.

'put' places a widget the way 'plugin enable' does, but leaves one that is
already on the bar where it is, and falls back to the widget's usual spot when
--before / --after names a widget the bar does not carry.

Examples:
  entropy bar use local.neon-bar
  entropy bar put entropy.keyboard-layout --after entropy.clock
  entropy bar move entropy.media left
  entropy bar move entropy.weather --section centerBegin --index 0
  entropy bar set entropy.clock format HH:mm
)";

// A complaint that ends the command: its exit code.
struct Stop { int code; };
using Done = std::optional<Stop>;
Stop stop(std::string_view text) { return Stop{fail_as(text)}; }

bool is_section(std::string_view s) { return s == "left" || s == "centerBegin" || s == "center" || s == "centerEnd" || s == "tray" || s == "right"; }
constexpr std::string_view sections_wanted = "section must be left, centerBegin, center, centerEnd, tray, or right";

struct Placement {
    std::string section, index, before, after, from_section, from_index;

    // jq's tonumber: no leading zeros.
    static Json index_of(std::string_view digits) {
        while (digits.size() > 1 && digits.front() == '0') digits.remove_prefix(1);
        Json n(0);
        n.text = digits;
        return n;
    }
    std::string json() const {
        Json out = Json::object();
        if (!section.empty()) out.set("section", section);
        if (!index.empty()) out.set("index", index_of(index));
        if (!before.empty()) out.set("before", before);
        if (!after.empty()) out.set("after", after);
        if (!from_section.empty()) out.set("fromSection", from_section);
        if (!from_index.empty()) out.set("fromIndex", index_of(from_index));
        return out.dump(false, true);
    }
    Done parse(Words words) {
        for (std::size_t i = 0; i < words.size(); i += 2) {
            const std::string &option = words[i], value = i + 1 < words.size() ? words[i + 1] : std::string();
            const bool digits = !value.empty() && std::ranges::all_of(value, is_digit);
            if (option == "--section" || option == "--from-section") {
                if (!is_section(value)) return stop(sections_wanted);
                (option == "--section" ? section : from_section) = value;
            } else if (option == "--index" || option == "--from-index") {
                if (!digits) return stop("index must be a non-negative integer");
                (option == "--index" ? index : from_index) = value;
            } else if (option == "--before" || option == "--after") {
                if (value.empty()) return stop(option + " requires a widget id");
                (option == "--before" ? before : after) = value;
            } else if (option == "-h" || option == "--help") {
                return Stop{put(1, usage) ? 0 : 1};
            } else return stop("unknown option: " + option);
        }
        if (!before.empty() && !after.empty()) return stop("use only one of --before or --after");
        return std::nullopt;
    }
};

Result<Json> catalog() {
    auto got = capture({"entropy-plugin-catalog"}, seconds(30), true, 8U << 20U);
    auto list = Json::parse(got.text);
    if (got.code || !list || list->type != Json::Array) return fail("cannot read the list of plugins");
    return std::move(*list);
}
bool is_bar_option(const std::string &id) {
    auto list = catalog();
    return list && std::ranges::any_of(list->items, [&](const Json &plugin) {
        const Json &kinds = plugin["kinds"];
        return plugin["id"] == Json(id) && plugin["barPath"].type != Json::Null &&
               std::ranges::any_of(kinds.items, [](const Json &k) { return k == Json("bar"); });
    });
}
std::string usual_section(const std::string &id) {
    if (auto list = catalog())
        for (const Json &plugin : list->items)
            if (plugin["id"] == Json(id)) {
                const Json &at = plugin["barWidget"]["defaultSection"];
                // A manifest's center means beside the clock, which is centerEnd.
                return at.is_string() && at.text != "center" && is_section(at.text) ? at.text : "centerEnd";
            }
    return "centerEnd";
}

std::string background_of(const Json &doc) {
    const Json &bar = doc["bar"], &background = bar["background"], &transparent = bar["transparent"];
    if (!nothing(background)) return raw(background);
    return transparent.type == Json::Bool && !transparent.flag ? "opaque" : "none";
}
// What the file says, or why it cannot be read: as jq exits then.
int reading(const std::function<int(const Json &)> &use) {
    auto doc = shell_read(shell_source());
    if (!doc) return fail_as(doc.error().text, 5);
    const Json &bar = (*doc)["bar"];
    if (bar.type != Json::Null && !bar.is_object()) return fail_as("\"bar\" is not a set of names and values", 5);
    return use(*doc);
}
bool sync_glass() {
    return sync_flag("bar-glassy.lua", []() -> std::optional<bool> {
        auto doc = shell_read(shell_source());
        if (!doc) return std::nullopt;
        return background_of(*doc) == "glassy";
    });
}

Result<> set_in_bar(Json &doc, std::string_view key, const std::string &value) {
    auto bar = section(doc, "bar");
    if (!bar) return std::unexpected(std::move(bar.error()));
    (*bar)->set(key, value);
    if (key == "background") (*bar)->erase("transparent");
    return {};
}

int use(Words words) {
    std::string plugin = words.empty() ? std::string() : words[0];
    if (plugin.empty()) return fail_as("bar option id is required");
    if (words.size() != 1) return fail_as("use takes a single bar option id");
    if (plugin == "default" || plugin == "built-in") plugin = "entropy.bar";
    if (!is_bar_option(plugin)) return fail_as(plugin + " is not a known bar option; run 'entropy plugin list'");
    int code = shell_commit([&](Json &doc) -> Result<> {
        if (plugin != "entropy.bar") return set_in_bar(doc, "id", plugin);
        if (Json *bar = doc.find("bar"); bar && bar->is_object()) bar->erase("id");
        return {};
    });
    return code ? code : say("Using " + plugin + " as the active bar");
}

std::string entry_id(const Json &entry) {
    if (!entry.is_object()) return entry.str();
    return nothing(entry["id"]) ? std::string() : entry["id"].str();
}
int defaults(Words words) {
    if (!words.empty()) return fail_as("defaults does not take arguments");
    std::vector<std::pair<std::string, std::string>> widgets;
    for (std::string service : {"dropbox", "tailscale"})
        if (through({"entropy-runs-" + service}, seconds(30)) == 0) widgets.emplace_back("entropy." + service, usual_section("entropy." + service));
    int code = shell_commit([&](Json &doc) -> Result<> {
        auto shipped = shell_read(shell_defaults());
        if (!shipped) return std::unexpected(std::move(shipped.error()));
        Json bar = (*shipped)["bar"];
        for (const auto &[id, where] : widgets) {
            Json *layout = bar.find("layout");
            if (!layout || !layout->is_object()) return fail(shell_defaults() + " has no bar layout");
            for (Json &list : layout->items)
                if (list.type == Json::Array) std::erase_if(list.items, [&](const Json &e) { return entry_id(e) == id; });
            Json *list = layout->find(where);
            if (!list || list->type != Json::Array) list = &layout->set(where, Json::array());
            const std::string_view anchor = where == "left" ? "entropy.workspaces" : where == "centerEnd" ? "entropy.weather" : where == "right" ? "entropy.tray" : "";
            auto found = std::ranges::find_if(list->items, [&](const Json &e) { return entry_id(e) == anchor; });
            found = found == list->items.end() ? list->items.begin() : std::next(found);      // before all others where that one is not there
            Json widget = Json::object();
            widget.set("id", id);
            list->items.insert(found, std::move(widget));
        }
        doc.set("bar", std::move(bar));
        return {};
    });
    if (code) return code;
    if (!sync_glass()) return fail_as("could not change the blur behind the bar");
    return say("Restored the default Entropy bar");
}

int position(Words words) {
    if (words.empty())
        return reading([](const Json &doc) { const Json &at = doc["bar"]["position"]; return say(nothing(at) ? "top" : raw(at)); });
    const std::string &at = words[0];
    if (words.size() != 1) return fail_as("position takes a single value");
    if (at != "top" && at != "bottom" && at != "left" && at != "right") return fail_as("position must be top, bottom, left, or right");
    int code = shell_commit([&](Json &doc) { return set_in_bar(doc, "position", at); });
    return code ? code : say("Bar position set to " + at);
}

int background(Words words) {
    if (words.empty()) return reading([](const Json &doc) { return say(background_of(doc)); });
    std::string to = words[0];
    if (words.size() != 1) return fail_as("background takes a single value");
    if (to != "opaque" && to != "glassy" && to != "none" && to != "cycle") return fail_as("background must be opaque, glassy, none, or cycle");
    auto doc = shell_read(shell_source());
    if (!doc) return fail_as(doc.error().text + "; left as it is");
    const std::string previous = background_of(*doc);
    // Each step changes the bar by one degree: clear, then glassy, then opaque.
    if (to == "cycle") to = previous == "none" ? "glassy" : previous == "glassy" ? "opaque" : "none";
    Json had;       // what the two keys were, for the way back; nothing where there was no bar
    int code = shell_commit([&](Json &d) {
        had = d.find("bar") ? Json::object() : Json();
        for (std::string_view key : {"background", "transparent"})
            if (const Json *value = d["bar"].find(key)) had.set(key, *value);
        return set_in_bar(d, "background", to);
    });
    if (code) return code;
    if (!sync_glass()) {
        code = shell_commit([&](Json &d) -> Result<> {
            Json *bar = d.find("bar");
            if (!bar || (*bar)["background"] != Json(to)) return {};      // somebody chose another one since
            if (!had.find("background")) bar->erase("background");
            for (std::size_t i = 0; i < had.keys.size(); ++i) bar->set(had.keys[i], had.items[i]);
            if (!had.is_object() && bar->keys.empty()) d.erase("bar");
            return {};
        });
        if (code) return code;
        return fail_as("could not change the blur behind the bar");
    }
    return say("Bar background set to " + to);
}

// The older on/off form of the background, kept for scripts and dotfiles.
int transparent(Words words) {
    std::string value = words.empty() ? std::string() : words[0];
    if (value.empty()) return fail_as("transparent is required");
    if (words.size() != 1) return fail_as("transparent takes a single value");
    if (value != "true" && value != "false" && value != "toggle") return fail_as("transparent must be true, false, or toggle");
    if (value == "toggle") {
        auto doc = shell_read(shell_source());
        if (!doc) return fail_as(doc.error().text + "; left as it is");
        value = background_of(*doc) == "none" ? "false" : "true";
    }
    const std::array<std::string, 1> to{value == "true" ? "none" : "opaque"};
    return background(to);
}

std::size_t count_of(const char *name, std::size_t otherwise) { return number<std::size_t>(environment(name)).value_or(otherwise); }

// Asks the shell to place a widget, waiting out one still coming up. Its answer, or nothing when there was no definitive
// one to act on: a shell that cannot be asked must not fail an update.
struct Asked { Done stopped; std::optional<std::string> answer; };
Asked ask_to_put(const std::string &id, const std::string &placement, bool &answered) {
    std::size_t absent = 0, timeouts = 0;
    const std::size_t tries = std::min<std::size_t>(count_of("ENTROPY_SHELL_READY_ATTEMPTS", 50), 10000);
    Fd heard(::memfd_create("shell", MFD_CLOEXEC));
    if (!heard) return {stop("could not put " + id + " on the bar"), {}};
    const std::string into = "/proc/self/fd/" + std::to_string(heard.get());
    for (std::size_t attempt = 0; attempt < tries; ++attempt) {
        if (::ftruncate(heard.get(), 0)) break;
        auto child = start({.words = {"entropy-shell", "shell", "putBarWidget", id, placement}, .terminal = true, .log = into});
        if (!child) return {stop("could not put " + id + " on the bar: " + child.error().text), {}};
        auto code = child->wait(Deadline(seconds(30)));
        ::lseek(heard.get(), 0, SEEK_SET);
        std::string said = read_all(heard, 1U << 16U, "the answer").value_or(std::string());
        while (said.ends_with('\n')) said.pop_back();
        if (code && *code == 0) {
            answered = true;
            if (said != "not ready") return {{}, said};
        } else if (said.contains("not ready")) answered = true;
        else if (!code || said.contains("is not responding")) {
            answered = true;
            if (timeouts == 0) complain("entropy-shell is not responding; asking again");
            if (++timeouts >= count_of("ENTROPY_SHELL_TIMEOUT_ATTEMPTS", 5)) break;
        } else if (said.contains("is not running")) {
            if (answered) break;
            if (++absent >= count_of("ENTROPY_SHELL_ABSENT_ATTEMPTS", 30)) {
                complain("entropy-shell is not running; " + id + " was not put on the bar");
                return {};
            }
        } else return {stop("could not put " + id + " on the bar: " + said), {}};
        std::this_thread::sleep_for(milliseconds(100));
    }
    complain("entropy-shell did not become ready; " + id + " was not put on the bar");
    return {};
}

// ID, then a section by itself or placement options.
Done widget_words(Words words, std::string_view verb, std::string &id, std::string &positional, Placement &at) {
    id = words.empty() ? std::string() : words[0];
    if (id.empty()) return stop(std::string(verb) + " requires a widget id");
    words = words.subspan(1);
    if (!words.empty() && !words[0].starts_with("--")) {
        positional = words[0];
        if (!is_section(positional)) return stop(sections_wanted);
        words = words.subspan(1);
    }
    if (auto done = at.parse(words)) return done;
    if (!positional.empty() && !at.section.empty()) return stop("specify a section positionally or with --section, not both");
    return std::nullopt;
}

int put_widget(Words words) {
    std::string id, positional;
    Placement at;
    if (auto done = widget_words(words, "put", id, positional, at)) return done->code;
    if (!positional.empty()) at.section = positional;
    if (!at.from_section.empty() || !at.from_index.empty()) return fail_as("put does not accept --from-section or --from-index");
    bool answered = false;
    Asked got = ask_to_put(id, at.json(), answered);
    // An update runs migrations before it restarts the shell, so this one can predate the fallback: again without the neighbor.
    if (got.answer && got.answer->starts_with("could not find target widget")) {
        at.before.clear();
        at.after.clear();
        got = ask_to_put(id, at.json(), answered);
    }
    if (got.stopped) return got.stopped->code;
    if (!got.answer) return 0;
    if (*got.answer == "unknown") return fail_as(id + " is not a known widget; run 'entropy plugin list'");
    if (*got.answer != "ok") return fail_as(*got.answer);
    return say(id + " is on the bar");
}

int shell_says(std::vector<std::string> call, const std::string &done) {
    call.insert(call.begin(), {"entropy-shell", "shell"});
    Answer got = capture(std::move(call), seconds(30));
    if (got.code) return got.code;
    return got.text == "ok" ? say(done) : fail_as(got.text);
}

int move(Words words) {
    std::string id, positional;
    Placement at;
    if (auto done = widget_words(words, "move", id, positional, at)) return done->code;
    if (!positional.empty()) {
        if (!at.index.empty()) return fail_as("specify a section positionally or use --index, not both");
        if (!at.before.empty()) return fail_as("specify a section positionally or use --before, not both");
        if (!at.after.empty()) return fail_as("specify a section positionally or use --after, not both");
        at.section = positional;
    }
    return shell_says({"moveBarWidget", id, at.json()}, "Moved " + id);
}

int set(Words words) {
    const std::string id = !words.empty() ? words[0] : "", key = words.size() > 1 ? words[1] : "";
    if (id.empty()) return fail_as("set requires a widget id");
    if (key.empty()) return fail_as("set requires a setting key");
    if (words.size() < 3) return fail_as("set requires a value");
    const std::string &value = words[2];
    words = words.subspan(3);
    const bool as_json = !words.empty() && words[0] == "--json";
    if (as_json) words = words.subspan(1);
    Placement at;
    if (auto done = at.parse(words)) return done->code;
    if (!at.before.empty() || !at.after.empty()) return fail_as("set does not accept --before or --after");
    std::string written = Json(value).dump(false, true);
    if (as_json) {
        auto parsed = Json::parse(value);
        if (!parsed || !json::strict(value)) return fail_as("invalid JSON value: " + value);
        written = parsed->dump(false, true);
    }
    return shell_says({"setBarWidget", id, key, written, at.json()}, "Set " + key + " on " + id);
}

int get(Words words) {
    if (words.empty() || words[0].empty()) return fail_as("get requires a widget id");
    if (words.size() < 2 || words[1].empty()) return fail_as("get requires a setting key");
    if (words.size() != 2) return fail_as("get takes a widget id and a setting key");
    auto doc = shell_read(shell_source());
    if (!doc) return 1;
    for (const Json &list : (*doc)["bar"]["layout"].items)
        for (const Json &entry : list.items) {
            const Json &value = entry["id"] == Json(words[0]) ? entry[words[1]] : Json();
            if (value.type == Json::Null) continue;
            return say(value.is_string() ? value.text : value.dump(false, true));
        }
    return 1;
}

}

int bar(Words words) {
    const std::string command = words.empty() ? std::string() : words[0];
    if (!words.empty()) words = words.subspan(1);
    if (command == "use") return use(words);
    if (command == "reset") {
        if (!words.empty()) return fail_as("reset does not take arguments");
        const std::array<std::string, 1> own{"entropy.bar"};
        return use(own);
    }
    if (command == "defaults") return defaults(words);
    if (command == "position") return position(words);
    if (command == "transparent") return transparent(words);
    if (command == "background") return background(words);
    // Internal: the shell runs this when it loads a bar background, so one set by editing shell.json gets its blur too.
    if (command == "sync-glass") return sync_glass() ? 0 : fail_as("could not change the blur behind the bar");
    if (command == "put") return put_widget(words);
    if (command == "move") return move(words);
    if (command == "set") return set(words);
    if (command == "get") return get(words);
    if (command.empty() || command == "-h" || command == "--help" || command == "help") return put(1, usage) ? 0 : 1;
    return fail_as("unknown command: " + command);
}

}
