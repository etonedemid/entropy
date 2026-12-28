// What is read from outside and made into something else, without touching anything: tests/safe.d/picks.cpp throws rubbish at it.
#pragma once
#include <entropy/json.hpp>
#include <entropy/text.hpp>

namespace picks {

// JSON as jq prints it: two spaces, one value a line. SORTED puts the keys in order (jq -S).
std::string pretty(const Json &value, bool sorted = false);

// One entry of the plugin catalog, or nothing where jq would have stopped the whole list at this manifest.
std::optional<Json> catalog_entry(const Json &manifest, const std::string &path);

// The lines of entropy-plugin-list's table.
std::optional<std::string> plugin_table(const Json &plugins);
// The rows of the plugin menu for VERB.
std::optional<std::string> plugin_rows(const Json &plugins, std::string_view verb);

// TEXT quoted for a shell, as bash's printf %q does.
std::string shell_quoted(std::string_view text);

// Does this Exec= line start something in a terminal with -e?
bool terminal_exec(std::string_view line);

// entropy-cmd-editor-mimetypes' two passes over the mimeapps lists.
struct Mime {
    std::vector<std::string> types;                                 // what the handler declares
    std::vector<std::pair<std::string, std::string>> aliases;       // alias, canonical
    std::string handler;
    bool unless_chosen = false;
};
std::string mime_types_of(std::string_view desktop);                // the MimeType= lines, one type a line
std::string mime_list(const Mime &mime, std::string_view older, std::string_view list);
std::string mime_cleared(const Mime &mime, std::string_view desktop_list);

}
