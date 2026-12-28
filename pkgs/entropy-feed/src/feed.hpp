// Author: etonedemid
// Entropy's eyes and ears for the shell (docs/feed.md): one program that waits for the kernel, the sound server and the clipboard, and
// tells the shell in lines. serve.cpp talks with the shell; each place that listens there has a piece of this program of its own.
#pragma once
#include "loop.hpp"
#include <entropy/files.hpp>
#include <entropy/json.hpp>
#include <span>

namespace feed {

using Words = std::span<const std::string>;

// The other ends of our stdin and stdout.
class Shell {
    Loop &loop;
    std::string queue;
    std::size_t sent = 0;
    Loop::Watch room, there;
    std::function<void()> gone;
    void flush();
public:
    Shell(Loop &l, std::function<void()> when_gone);
    // One line: WORD, and what belongs to it. A shell that hears nothing for so long that this piles up has lost us.
    void say(std::string_view word, std::string_view rest = {});
};

struct Place {
    Place() = default;
    virtual ~Place() = default;
    Place(const Place &) = delete;
    Place &operator=(const Place &) = delete;
    // An order that belongs to this one.
    virtual void order(std::string_view, const Json &) {}
};
using Started = entropy::Result<std::unique_ptr<Place>>;
Started watch_input(Loop &, Shell &, const Json &);
Started watch_plugins(Loop &, Shell &, const Json &);
Started watch_sound(Loop &, Shell &, const Json &);
Started watch_clipboard(Loop &, Shell &, const Json &);

// What starts one of the four again and again without an end: another sound server, no protocol for it.
inline constexpr int for_good = -1;
inline std::unexpected<entropy::Error> never(std::string why) { return std::unexpected(entropy::Error{std::move(why), for_good}); }

inline std::string in_quotes(std::string_view text) {
    std::string out;
    Json::quote(out, text, false);
    return out;
}

// Changes in folders, from the kernel.
class Folders {
public:
    struct Change {
        int folder;
        std::uint32_t what;     // IN_...
        std::string name;
    };
    static entropy::Result<Folders> open();
    // The number that its changes come with. An error is one of errno's in CODE.
    entropy::Result<int> add(const std::string &path, std::uint32_t what);
    void drop(int folder);
    // Everything there is by now. An error is the end of it.
    entropy::Result<std::vector<Change>> read();
    [[nodiscard]] int end() const { return fd.get(); }
private:
    entropy::Fd fd;
};

int serve();
int hold(Words);
int paste_text(Words);
int paste_file(Words);
int open_entry(Words);

}
