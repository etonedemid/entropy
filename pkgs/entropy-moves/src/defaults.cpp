// Author: etonedemid
// The default programs. Which ones are chosen, entropy-keys says (the menu asks each time it opens); choosing one is done here.
#include "moves.hpp"
#include <entropy/text.hpp>

using namespace entropy;

namespace moves {
namespace {

struct Choice {
    std::string_view word, other, binary, value, name, glyph;
};
constexpr auto terminals = std::to_array<Choice>({
    {"alacritty", "", "alacritty", "Alacritty.desktop", "Alacritty", "\ue795"},
    {"foot", "", "foot", "foot.desktop", "Foot", "\ue795"},
    {"ghostty", "", "ghostty", "com.mitchellh.ghostty.desktop", "Ghostty", "\ue795"},
    {"kitty", "", "kitty", "kitty.desktop", "Kitty", "\ue795"},
});
constexpr auto editors = std::to_array<Choice>({
    {"code", "", "code", "code", "VSCode", "\ue8da"},
    {"cursor", "", "cursor", "cursor", "Grok Build", "\uf15c"},
    {"zed", "zeditor", "zeditor", "zed", "Zed", "\uf15c"},
    {"sublime_text", "subl", "subl", "sublime_text", "Sublime Text", "\ue7aa"},
    {"helix", "", "helix", "helix", "Helix", "\uf15c"},
    {"vim", "", "vim", "vim", "Vim", "\ue62b"},
    {"emacs", "", "emacs", "emacs", "Emacs", "\ue632"},
    {"nvim", "", "nvim", "nvim", "Neovim", "\ue6ae"},
});
constexpr auto browsers = std::to_array<Choice>({
    {"chromium", "", "chromium", "chromium.desktop", "Chromium", "\uf268"},
    {"chrome", "", "google-chrome-stable", "google-chrome.desktop", "Chrome", "\U000F02AF"},
    {"brave", "", "brave", "brave-browser.desktop", "Brave", "\U000F059F"},
    {"brave-origin", "", "brave-origin", "brave-origin.desktop", "Brave Origin", "\U000F059F"},
    {"edge", "", "microsoft-edge-stable", "microsoft-edge.desktop", "Edge", "\U000F01E9"},
    {"firefox", "", "firefox", "firefox.desktop", "Firefox", "\U000F0239"},
    {"zen", "", "zen-browser", "zen.desktop", "Zen", "\U000F059F"},
    {"ladybird", "", "ladybird", "org.ladybird.Ladybird.desktop", "Ladybird", "\ue922"},
});

// "--install" in front, then the choice. Without a choice the script answers: it knows how to read them.
struct Wish {
    bool installing = false;
    std::string word;
    bool none = false;
};
Wish wish_of(Words words) {
    Wish wish;
    if (!words.empty() && words.front() == "--install") { wish.installing = true; words = words.subspan(1); }
    if (words.empty()) wish.none = true;
    else wish.word = words.front();
    return wish;
}
const Choice *find(std::span<const Choice> choices, std::string_view word) {
    for (const auto &c : choices)
        if (word == c.word || (!c.other.empty() && word == c.other)) return &c;
    return nullptr;
}
int usage(std::string_view name, std::span<const Choice> choices) {
    std::string words;
    for (const auto &c : choices) (words += words.empty() ? "" : "|") += c.word;
    print_line("Usage: " + std::string(name) + " <" + words + ">");
    return 1;
}
// What is missing is installed in a terminal of its own, which runs this once more with --install.
int in_terminal(std::string_view name, std::string_view word) {
    return become({"entropy-launch-floating-terminal-with-presentation", std::string(name), "--install", std::string(word)});
}
bool missing(std::string_view binary) { return program(std::string(binary)).empty(); }

}

int default_agent(Words words) {
    if (!words.empty()) return become_script("default-agent", words);     // choosing one installs and links things
    const std::string text = text_of(in_home(".config/entropy/defaults/agent"), 4096);
    if (const auto agent = trim(first_line(text)); !agent.empty()) print_line(std::string(agent));
    return 0;
}

int default_dictation(Words words) {
    if (words.size() > 1) { note("Usage: entropy default dictation [backend]"); return 1; }
    std::string backend;
    if (words.empty()) {
        const std::string text = text_of(or_else("XDG_CONFIG_HOME", in_home(".config")) + "/entropy/defaults/dictation", 4096);
        if (text.empty()) { note("No dictation backend configured. Select one in Settings > Default programs."); return 1; }
        backend = trim(first_line(text));
    } else backend = words.front();
    const auto plain = [](char c) { return is_lower(c) || is_digit(c); };
    if (backend.empty() || !plain(backend.front()) || !std::ranges::all_of(backend, [&](char c) { return plain(c) || c == '-'; })) {
        note("Invalid dictation backend: " + backend);
        return 1;
    }
    if (words.empty()) { print_line(backend); return 0; }
    const std::string installer = "entropy-install-dictation-" + backend;
    if (missing(installer)) { note("No installer available for dictation backend: " + backend); return 1; }
    return become({"entropy-launch-floating-terminal-with-presentation", installer});
}

int default_terminal(Words words) {
    const Wish wish = wish_of(words);
    if (wish.none) return become({"/usr/bin/entropy-keys", "default-terminal"});
    const Choice *c = find(terminals, wish.word);
    if (!c) return usage("entropy-default-terminal", terminals);
    if (missing(c->binary)) {
        if (!wish.installing) return in_terminal("entropy-default-terminal", c->word);
        if (pass({"entropy-install-terminal", std::string(c->word)})) return 1;
    }
    if (!put(in_home(".config/xdg-terminals.list"), "# Terminal emulator preference order for xdg-terminal-exec\n# The first found and valid terminal will be used\n" + std::string(c->value) + "\n"))
        return 1;
    return notify(c->glyph, phrase("default.terminalSet", {std::string(c->name)}));
}

int default_editor(Words words) {
    const Wish wish = wish_of(words);
    if (wish.none) return become({"/usr/bin/entropy-keys", "default-editor"});
    const Choice *c = find(editors, wish.word);
    if (!c) {
        print_line("Usage: entropy-default-editor <code|cursor|zed|sublime_text|helix|vim|emacs|nvim>");
        return 1;
    }
    if (missing(c->binary)) {
        // c->value is the script's $selection: what the installer is asked again with.
        if (!wish.installing) return in_terminal("entropy-default-editor", c->value);
        const std::string_view which = c->value;
        const auto add = [&](const std::string &package) {
            print_line("Installing " + std::string(c->name) + "...");
            return pass({"entropy-pkg-add", package});
        };
        const int code = which == "code" ? pass({"entropy-install-editor-vscode"}) : which == "zed" ? pass({"entropy-install-editor-zed"})
            : which == "helix" ? pass({"entropy-install-editor-helix"}) : which == "emacs" ? pass({"entropy-install-editor-emacs"})
            : add(which == "cursor" ? "cursor-bin" : which == "sublime_text" ? "sublime-text-4" : which == "nvim" ? "neovim" : std::string(which));
        if (code) return 1;
    }
    if (!put(state("defaults/editor"), std::string(c->binary) + "\n")) return 1;
    // Other programs open a text file with what mimeapps.list names, so every text type is pointed at this editor.
    (void)pass({"entropy-cmd-editor-mimetypes"});
    return notify(c->glyph, phrase("default.editorSet", {std::string(c->name)}));
}

int default_browser(Words words) {
    const Wish wish = wish_of(words);
    if (wish.none) return become({"/usr/bin/entropy-keys", "default-browser"});
    const Choice *c = find(browsers, wish.word);
    if (!c) return usage("entropy-default-browser", browsers);
    const std::string browser(c->word);
    if (missing(c->binary)) {
        if (!wish.installing) return in_terminal("entropy-default-browser", browser);
        if (pass({"entropy-install-browser", browser})) return 1;
    } else if (browser != "firefox" && browser != "zen" && browser != "ladybird" && pass({"entropy-install-browser-extensions", "--check", browser})) {
        // The extensions reach a browser through copies taken at setup, which go stale. Chrome's needs sudo, so a terminal.
        if (!wish.installing && browser == "chrome") return in_terminal("entropy-default-browser", browser);
        if (wish.installing) print_line("Updating " + std::string(c->name) + " browser extensions...");
        if (pass({"entropy-install-browser-extensions", browser})) return 1;
    }
    // xdg-settings reads back what it set, so it must see only mimeapps.list and not the desktop's own list.
    if (pass({"env", "-u", "BROWSER", "XDG_CURRENT_DESKTOP=", "xdg-settings", "set", "default-web-browser", std::string(c->value)})) return 1;
    return notify(c->glyph, phrase("default.browserSet", {std::string(c->name)}));
}

}
