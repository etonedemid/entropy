// Author: etonedemid
// The desktop's templates: {{ key }}, {{ key_strip }}, {{ key_rgb }}, mixes and gradients.
#pragma once
#include "colors.hpp"
#include <entropy/error.hpp>
#include <unordered_map>

namespace theme {

class Templates {
    Table colors;
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    std::unordered_map<std::string, std::string, Hash, std::equal_to<>> values;      // "{{ key }}" and what stands for it

    [[nodiscard]] std::optional<std::string> made(std::string_view token) const;     // a mix or a gradient
public:
    explicit Templates(Table colors);
    // TEXT with everything between braces that means something exchanged. The rest stays as it is.
    [[nodiscard]] std::string render(std::string_view text) const;
};

// shell.NAME.toml in a theme takes the place of [NAME] in its shell.toml.
std::string with_section(std::string_view shell_toml, std::string_view name, std::string_view section);
// The lines that ask for blur behind terminals while windows are glassy, in FOLDER's files, or out of them again.
entropy::Result<> set_glass(const std::string &folder);
// The same for the GTK programs of this person.
entropy::Result<> set_gtk_glass();

// Writes every file FOLDER's theme does not ship itself, from the palette in its colors.toml. An error: one is missing or half done.
entropy::Result<> render_theme(const std::string &folder, const Palette &palette);

}
