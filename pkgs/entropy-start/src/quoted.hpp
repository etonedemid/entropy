// Author: etonedemid
// Words that a program quoted for a shell, as Python's shlex.join does it.
#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace start {

inline std::vector<std::string> unquoted(std::string_view line) {
    std::vector<std::string> out;
    std::string word;
    char quote = 0;
    bool any = false;
    for (const char c : line) {
        if (quote ? c == quote : c == '\'' || c == '"') quote = quote ? '\0' : c, any = true;
        else if (!quote && c == ' ') { if (any) out.push_back(std::exchange(word, {})); any = false; }
        else word += c, any = true;
    }
    if (any) out.push_back(std::move(word));
    return out;
}

}
