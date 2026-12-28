// Author: etonedemid
// The old names inside a person's own files, line by line: only where the form is known, and only for what this system has under
// the new name. The other direction gives them back for a system of before.
#pragma once
#include "entropy/files.hpp"
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace home {

// What the system that starts has. ROOT is "" there, and a folder in a test.
class World {
    std::string root, home;
    bool back;
    mutable std::map<std::string, bool, std::less<>> known{};
    [[nodiscard]] bool any(std::string_view name, std::initializer_list<std::string_view> folders) const;
public:
    World(std::string system, std::string person, bool backward) : root(std::move(system)), home(std::move(person)), back(backward) {}
    [[nodiscard]] bool backward() const { return back; }
    [[nodiscard]] bool has(const std::string &path) const;
    [[nodiscard]] bool command(std::string_view name) const { return any(name, {"/usr/bin/"}); }
    // `entropy theme set`: the first word after the name.
    [[nodiscard]] bool word(std::string_view name) const;
    // A command, unit, launcher or icon. NAME has no ending there, or one.
    [[nodiscard]] bool thing(std::string_view name) const;
};

enum class Kind {
    text,       // a line that begins with # is a comment
    lua,
    json,
    theme,      // `theme = "omarchy"` there names the theme that follows the desktop's
    editor,     // VS Code's settings
    extension,  // the folder that brings VS Code the theme: it is ours from end to end
    plugin,     // a manifest: "omarchy": {
    menu,       // a person's own rows in the menu of before: "setup.mine": {
};

struct Left {
    std::size_t line;
    std::string word;
};
struct Rewritten {
    std::string text;
    std::size_t lines = 0;          // that many changed
    std::vector<Left> left{};       // and these names stayed, outside of comments
};
[[nodiscard]] Rewritten rewrite(std::string_view text, Kind kind, const World &world);

// A name of the kind omarchy-launch-editor.desktop, and a path into one of the old folders. "" where there is no new one.
[[nodiscard]] std::string new_name(std::string_view name, const World &world);
[[nodiscard]] std::string new_path(std::string_view path, const World &world);

// Entries of the four folders that both names had before: what is ours stays when a home goes back.
[[nodiscard]] bool ours(std::string_view folder, std::string_view entry);
[[nodiscard]] bool theirs(std::string_view folder, std::string_view entry);

// A file and what became of it have the same number of lines: what each line of the second was before.
using Pairs = std::map<std::string, std::string, std::less<>>;
[[nodiscard]] Pairs pairs(std::string_view was, std::string_view now);

}
