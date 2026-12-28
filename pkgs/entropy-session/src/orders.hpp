// Author: etonedemid
// What is said to a helper, over the socket or on standard input: one order a line.
#pragma once
#include <string>
#include <string_view>
#include <utility>

namespace entropy::session {

// Whole lines out of what comes in pieces. A line that is longer than any order is no order, and is dropped.
template <class F> void take_lines(std::string &rest, std::string_view more, F each) {
    constexpr std::size_t longest = 256;
    for (std::size_t end; (end = more.find('\n')) != std::string_view::npos; more.remove_prefix(end + 1)) {
        rest += more.substr(0, end);
        std::string line = std::exchange(rest, {});
        if (line.size() <= longest) each(line);
    }
    if (rest.size() <= longest) rest += more.substr(0, longest + 1);
}

}
