// Author: etonedemid
// What snapper says has changed between two checkpoints.
#pragma once
#include <entropy/text.hpp>

namespace command {

struct Differences {
    std::vector<std::string> changed, deleted, added;
    bool complete = true;
};

// Lines of snapper's status: "+..... /home/user/file". A name with a line break in it goes on in the next line.
inline Differences listed(std::string_view text) {
    Differences out;
    std::vector<std::string> *last = nullptr;
    constexpr std::string_view letters = "pugxa";
    while (!text.empty()) {
        const std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(text.size(), line.size() + 1));
        bool entry = line.size() > 7 && std::string_view("-+ct.").contains(line[0]) && line[6] == ' ' && line[7] == '/';
        for (std::size_t i = 0; entry && i < letters.size(); ++i) entry = line[i + 1] == letters[i] || line[i + 1] == '.';
        if (entry) (last = line[0] == '-' ? &out.deleted : line[0] == '+' ? &out.added : &out.changed)->emplace_back(line.substr(7));
        else if (last) (last->back() += '\n') += line;
    }
    return out;
}

}
