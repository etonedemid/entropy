// Author: etonedemid
// Files that grow while they are read, line by line from where the last read ended. Never more in memory than one line and a block.
#pragma once
#include <array>
#include <cstdint>
#include <entropy/files.hpp>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace usage {

inline constexpr std::size_t line_limit = 64U << 20U;       // a longer line is counted and not looked into

struct Line {
    std::string_view text;                                  // with its end; good until the next one is asked for
    bool whole = false;                                     // it has an end: more of it will not come
    bool too_long = false;                                  // then text is empty
    std::int64_t size = 0;                                  // in the file
};

class Feed {
public:
    using Pull = std::function<ssize_t(std::span<char>)>;   // some more bytes; 0 at the end, -1 and errno after an error
private:
    Pull pull;
    std::string buffer;
    std::size_t from = 0, seen = 0;                         // the line begins at FROM, and has no end before SEEN
    bool ended = false;
    int code = 0;
    std::int64_t dropped = 0;                               // of a line that is too long
    bool more();
public:
    explicit Feed(Pull source) : pull(std::move(source)) {}
    Feed(const entropy::Fd &file, std::int64_t at);         // FILE has to outlive it
    Feed(const entropy::Fd &&file, std::int64_t at) = delete;
    bool next(Line &line) &;                                // false at the end; of one with a name, for LINE looks into it
    [[nodiscard]] int error() const { return code; }
};

// Does one of up to eight marks stand in the text? Looks for the first two letters of each at once.
class Marks {
    std::vector<std::string> all;
    std::array<std::array<char, 2>, 4> starts{};
public:
    explicit Marks(std::vector<std::string> marks);
    [[nodiscard]] bool in(std::string_view text) const;
};

// Where MARK stands last, npos where it does not.
std::size_t last_of(std::string_view text, std::string_view mark);

// Sums the first and the last 4096 bytes before LENGTH: is it still the file whose rest is to be read?
std::uint64_t ends_of(const entropy::Fd &fd, std::int64_t length);
// Up to MOST bytes at OFFSET.
std::string piece(const entropy::Fd &fd, std::int64_t offset, std::size_t most);

// A file as its folder has it.
struct Found {
    std::string path;
    std::int64_t size = 0, mtime = 0;                       // nanoseconds
    std::uint64_t device = 0, inode = 0;
    bool there = true;                                      // false: it could not be looked at
};
// What lies under ROOT, in the order of pathlib's rglob; links to folders are not followed. COMPLETE turns false where a folder
// cannot be read, if it is given.
std::vector<std::string> files_under(const std::string &root, bool (*wanted)(const entropy::Entry &entry), bool *complete = nullptr);
Found look_at(std::string path);
std::uint64_t sum_of(const std::vector<Found> &files);

}
