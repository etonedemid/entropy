// Author: etonedemid
// Moving and copying the owner's files. Nothing here ever takes a name that something has, a copy has its name only once it is whole, and
// what goes to another disk is deleted here only when the copy is on that disk for good and the original is still what was copied.
#pragma once
#include <csignal>
#include <ctime>
#include <entropy/error.hpp>
#include <entropy/files.hpp>
#include <entropy/owned.hpp>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace desk {

using entropy::Error;
using entropy::Fd;
using entropy::Result;

// Set by a signal: the work ends at the next step, and half a copy goes away.
extern volatile std::sig_atomic_t stopped;
inline constexpr int was_stopped = -2;      // the code of the error that says so

std::unexpected<Error> why(int code);       // the kernel's reason alone, as a notice under the file's name wants it

// What a thing was when somebody looked at it.
struct Look {
    dev_t disk = 0;
    ino_t number = 0;
    mode_t kind = 0;
    off_t size = 0;
    timespec written{}, changed{};
    bool named_twice = false;       // when its other name goes, it says that it changed
    static Look of(const struct stat &from) { return {from.st_dev, from.st_ino, from.st_mode & S_IFMT, from.st_size, from.st_mtim, from.st_ctim, S_ISREG(from.st_mode) && from.st_nlink > 1}; }
    [[nodiscard]] bool is(const Look &other) const { return disk == other.disk && number == other.number && kind == other.kind; }
    // The very thing, unchanged. Not by its number: a stick's file system gives a file another one whenever it forgot the first.
    [[nodiscard]] bool same(const Look &other) const {
        const auto at = [](const timespec &a, const timespec &b) { return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec; };
        return disk == other.disk && kind == other.kind && size == other.size && at(written, other.written) && (named_twice || at(changed, other.changed));
    }
    // The same after it got its name, which counts as a change of it. This time by its number: rather one of ours too many than one of somebody else's gone.
    [[nodiscard]] bool as_made(const Look &other) const {
        return is(other) && size == other.size && written.tv_sec == other.written.tv_sec && written.tv_nsec == other.written.tv_nsec;
    }
};

// What was copied, so that nothing else is deleted afterwards.
struct Copied {
    std::string name;
    Look was;
    off_t size = 0;                 // of the copy, for a file
    std::vector<Copied> inside{};
};

inline bool is_tree(const struct stat &what) { return S_ISDIR(what.st_mode); }

// A name that nobody has in WHERE: name, name 2, name 3 ... WHOLE: it has no ending, as with a folder.
std::string free_name(const Fd &where, const std::string &name, bool whole);
// FROM/NAME becomes WHERE/TO on the same disk, or EEXIST when somebody has that name: never over it.
Result<> rename_new(const Fd &from, const std::string &name, const Fd &where, const std::string &to, bool folder);
// The same under the first free name, which it returns.
Result<std::string> settle(const Fd &from, const std::string &name, const Fd &where, const std::string &wanted, bool folder);

// The unfinished copy's name in WHERE, as files.py had it.
std::string part_name();
// A copy that is not whole yet, or that nobody gave its name: it goes with this object.
class Part {
    const Fd &where;
    std::string name = part_name();
    bool there = true;
public:
    explicit Part(const Fd &in) : where(in) {}
    Part(const Part &) = delete;
    Part &operator=(const Part &) = delete;
    ~Part();
    [[nodiscard]] const std::string &called() const { return name; }
    Result<std::string> take_name(const std::string &wanted, bool folder);
};
// Halves of copies whose process was killed, when nobody has touched them for so many seconds.
void clear_leftovers(const Fd &where, long untouched = 0);

// FROM/NAME with everything in it, as the part TO/AS. Links stay links; pipes, sockets and devices are refused.
Result<Copied> copy(const Fd &from, const std::string &name, const Fd &to, const std::string &as);
// Until these return, what was written may be in memory only: NAME in WHERE, the names in WHERE, and all that is new on its disk.
Result<> on_disk(const Fd &where, const std::string &name);
Result<> folder_on_disk(const Fd &where);
// The new name of something that is on disk already. On FAT it leads nowhere until the file itself is written once more.
Result<> name_on_disk(const Fd &where, const std::string &name);
// Only there: who pulls a stick out right after a new name was given would find an empty file.
void fasten(const Fd &where, const std::string &name);
Result<> all_on_disk(const Fd &where);
// Is all of the copy still WHERE it was put, under NAME? Somebody may have cleared some of it away before the old one goes.
Result<> arrived(const Fd &where, const std::string &name, const Copied &what);
// Deletes what was copied, if all of it is still as it was and may be deleted; else nothing of it.
Result<> delete_copied(const Fd &from, const Copied &what);

}
