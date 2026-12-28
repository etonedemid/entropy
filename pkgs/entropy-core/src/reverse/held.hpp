// Author: etonedemid
// What each checkpoint of the home alone keeps from being freed, and so which have to go for the space (measure() of entropy/points.py).
#pragma once
#include "marks.hpp"
#include "trees.hpp"

namespace command {

// Bytes FROM..TO of what is stored at DISK, as a file uses them.
struct Range {
    std::uint64_t disk = 0, from = 0, to = 0;
};
// What a checkpoint uses of something stored and the files that changed since do not. It is free without the checkpoint, unless a file
// that did not change has it too: SURE once the disk was asked for that.
struct Loose {
    std::uint64_t disk = 0, bytes = 0;
    std::size_t first = 0, count = 0;       // where in THEN its ranges are
    bool sure = false;
};
std::vector<Loose> loose(std::vector<Range> &then, std::vector<Range> &now);

// Two states of one home, side by side, without a look at any file: what only the older one has.
struct Compared {
    std::uint64_t small = 0;                // files so small that they stand in the lists themselves
    std::vector<Range> had;
    std::vector<Loose> rest;                // the largest first
    std::size_t looked = 0;                 // so many of REST were looked at closely; most of them are SURE then
    [[nodiscard]] std::uint64_t most() const;
    [[nodiscard]] std::uint64_t least() const;
};
// ESTALE when NEWER is not from the same home, or somebody wrote into OLDER.
Got<Compared> compared(const std::string &older, const std::string &newer, const Deadline &deadline);
// Looks at HOW_MANY more of them closely, the largest first: asks the disk who else has them. Leaves the last SPARE bytes of them.
Got<bool> settle(const std::string &newer, Compared &found, std::size_t how_many, std::uint64_t spare, const Deadline &deadline);
// The older way: `btrfs send` asks that of everything. Some hundred times the work, and too much for a file of which a part changed.
std::optional<std::uint64_t> sent(const std::string &older, const std::string &newer, const Deadline &deadline);

// Adds up what `btrfs send --no-data` says a checkpoint has more than the next one, as it comes.
class Stream {
    std::string rest;
    std::uint64_t total = 0;
    bool begun = false, broken = false;
public:
    void take(std::string_view text);
    // Nothing for what is no such stream, or ends in the middle.
    [[nodiscard]] std::optional<std::uint64_t> bytes() const { return begun && !broken && rest.empty() ? std::optional(total) : std::nullopt; }
};

// How much a checkpoint holds: BYTES for certain, MOST at most. Where they differ the exact number costs much more. Whoever deletes by
// the file alone goes by BYTES.
struct Hold {
    unsigned long next = 0;     // the one it was compared with; 0 for the home as it was then
    long bytes = 0, most = 0;
    bool known = true;          // false: never measured
};
using Holds = std::map<unsigned long, Hold>;
// The file that both this and Python read. A number that is not exact names no NEXT there, and so Python measures it itself.
Holds holds_in(const Json &all);
std::string json_text_of(const Holds &holds, long when);

// excess() with other sizes than those in the file.
std::vector<Dropped> excess(const std::vector<Point> &points, const std::function<long(const Point &)> &size);
bool is_for_space(const Dropped &d);

// The sizes, brought up to date as far as the limits need them. Root only.
class Measuring {
    struct Pair {
        const Point *then, *next;       // no next: the home as it is now
        std::optional<Compared> found{};
        bool given_up = false;          // nobody can say more about it in this run
    };
    Holds holds;
    unsigned long latest = 0;           // the last checkpoint, compared with the home in this run
    void note(const Pair &pair);
    bool compare(Pair &pair, const Deadline &deadline);
    bool look(Pair &pair, std::size_t how_many, std::uint64_t spare, const Deadline &deadline);
    void send(Pair &pair, const Deadline &deadline, Say &say);
public:
    Measuring();
    // What the rules drop of POINTS, all of them, newest first. Points into POINTS.
    std::vector<Dropped> excess(const std::vector<Point> &points, Say &say);
    [[nodiscard]] long total(const std::vector<Point> &points) const;
};

}
