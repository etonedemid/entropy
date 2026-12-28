// Author: etonedemid
// Making and deleting checkpoints through snapper, whose ALLOW_GROUPS lets the wheel group do both without a password, and clearing
// up what is over the limits (entropy/points.py).
#pragma once
#include "../command/points.hpp"
#include "names.hpp"
#include "say.hpp"
#include <functional>

namespace command {

inline std::string_view config_of(std::string_view scope) { return scope == "home" ? "home" : "root"; }    // snapper's name for it
// Where SCOPE's checkpoints are. Only for one that snapper knows.
std::string folder_of(const std::string &scope);
// The folder in which P's files are.
std::string root_of(const Point &p);

struct Wish {
    std::string scope, reason, kind = "manual";
    std::optional<std::string> path{};
    bool pinned = false;
};
Or<Point> make_point(const Wish &wish);
// Gone already is fine.
Or<> delete_point(const Point &p);

// One going back, clean-up or deletion at a time, for the person and for root alike: a lock on the folders that hold the checkpoints,
// so that none goes away under a running one. The Python modules take the same.
class Alone {
    std::vector<Fd> held;
public:
    static Or<Alone> take(const std::vector<std::string> &scopes);
};

class Measuring;
// Applies the limits, and says which went. With SPACE it measures first what each holds; the sizes in the file count without.
Or<std::vector<Point>> prune_points(bool dry, const std::function<void(const Point &, const std::string &)> &tell, Measuring *space = nullptr, Say *say = nullptr);
// Root's, after that: an older system that stepped aside and is no longer in use goes too. Python does it, when there is one, and says
// itself what went wrong. Its exit status.
int tidy_system(Say &say);
// After a new checkpoint. That one stands whatever happens here.
void tidy_up(Say &say);
// Reads all that the two above will read: what a file among it needs Python for is known before the first change.
void rehearse();

// A folder in which every link is followed, also where it does not exist any more. Nothing when it is not plain where that leads.
std::optional<std::string> resolved(const std::string &path);
// The scope whose snapshots hold PATH, "" when none does: another disk, or a nested subvolume.
std::string scope_of(const std::string &path);
std::string short_name(const std::string &path);

}
