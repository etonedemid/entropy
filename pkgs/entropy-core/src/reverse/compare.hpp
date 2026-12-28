// Author: etonedemid
// Compares a folder with the same folder in a snapshot. An unchanged file keeps its number and its change time in a snapshot, and no
// program can set the change time, so comparing those two finds every change to content, owner, mode and attributes without reading
// anything. The same rules as compare() in entropy/goback.py, in the same order, by several threads.
#pragma once
#include "places.hpp"
#include <functional>

namespace command {

// A name of a file, and what the file was when it was looked at.
struct Linked {
    std::string rel;
    struct stat file;
};
// The same file, and nobody wrote to it since. Its change time does not count: a new name or one that goes sets that.
inline bool same_file(const struct stat &a, const struct stat &b) { return a.st_ino == b.st_ino && a.st_size == b.st_size && same_time(a.st_mtim, b.st_mtim); }

// Names are relative to the folder; "" is the folder itself.
struct Diff {
    std::vector<std::string> changed, deleted, added;   // deleted: gone since the checkpoint, so it comes back
    std::vector<std::string> kept;                      // nested subvolumes and mounts: not in any checkpoint, never touched
    std::vector<std::string> foreign;                   // belongs to someone else, or cannot be read
    std::map<ino_t, Linked> links;                      // files of several names, by their number then, that are as they were: a name
                                                        // that comes back is one more of the same file
    bool complete = true;
    [[nodiscard]] std::size_t size() const { return changed.size() + deleted.size() + added.size(); }
};

struct Wrong {
    enum What { failed, not_there, disappeared } what;
    Errno code = 0;
};

struct Compare {
    std::string then{}, now{};                          // a folder or file in a snapshot, and the same place today
    std::optional<std::chrono::milliseconds> time{};    // what was found until then
    // A THEN that does not exist means that NOW did not either, so all of it was added: how bringing something back is undone.
    bool absent = false;
    std::function<void(std::size_t)> seen{};            // told how many names so far, now and then, and 0 at the end
    unsigned threads = 0;                               // 0: as many as help
};
std::expected<Diff, Wrong> compare(const Compare &what);

}
