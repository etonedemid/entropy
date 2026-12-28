// Author: etonedemid
// The history of the clipboard on the disk, as far as this program has a hand in it: the shell alone writes the list, the pictures beside
// it are ours. Private to the owner: folders 0700, files 0600.
#pragma once
#include "sha256.hpp"
#include <cstdint>
#include <entropy/files.hpp>
#include <entropy/json.hpp>
#include <set>

namespace feed {

inline constexpr std::size_t most_text = 16U << 20U;
inline constexpr std::uint64_t most_picture = 128U << 20U;

// What is made while this lives is the owner's alone.
class Private {
    mode_t before = ::umask(077);
public:
    Private() = default;
    ~Private() { ::umask(before); }
    Private(const Private &) = delete;
    Private &operator=(const Private &) = delete;
};

// Of what is offered, the text and the picture worth keeping; "" where there is none.
struct Wanted { std::string text{}, picture{}; };
Wanted wanted(const std::vector<std::string> &kinds);

// The pictures that the history names. Nothing when it is no list of entries: then nobody may tidy up by it.
std::optional<std::set<std::string>> pictures_in(std::string_view history);

// "Wednesday 14:05", in the language the owner chose for the desktop.
std::string captured_at();

// A picture while it comes in. It has no name before it is whole.
class Picture {
    std::string folder, kind, path;
    entropy::Fd fd;
    Sha256 sum;
    std::uint64_t size = 0;
    Picture() = default;
public:
    static entropy::Result<Picture> begin(const std::string &folder, const std::string &kind);
    Picture(Picture &&from) noexcept;
    Picture &operator=(Picture &&) = delete;
    Picture(const Picture &) = delete;
    Picture &operator=(const Picture &) = delete;
    ~Picture() { if (!path.empty()) ::unlink(path.c_str()); }
    entropy::Result<> add(std::string_view bytes);
    [[nodiscard]] bool empty() const { return !size; }
    // Gives it its name. The entry for the history.
    entropy::Result<std::string> keep();
};

// The list is there, a plain file and private; and the pictures that nobody knows any more are gone.
entropy::Result<> prepare(const std::string &history, const std::string &pictures);
// Deletes PATH if it is still the file that the history meant: the same picture may have been copied again since.
void forget(const std::string &pictures, const Json &list);

}
