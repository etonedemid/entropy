// Author: etonedemid
// `entropy status`, and what `entropy gpu` shares with it.
#pragma once
#include "points.hpp"

namespace command {

struct Finding {
    std::string level, what, fix;       // "bad" or "warn", what is wrong, and what fixes it
};
struct Checked {
    std::string_view name;              // as entropy/doctor.py calls it
    std::vector<Finding> findings;
};
// What needs no password and no patience: QUICK of entropy/doctor.py, in its order.
class Checks {
    Asked failed, prune;
    std::optional<Asked> failed_here;
public:
    Checks();
    std::vector<Checked> each();
    std::vector<Finding> look();
};
// When packages last changed on this computer.
std::optional<long> updated();

int tell_status(Screen &screen, bool json);
int tell_gpu(Screen &screen, bool json);

}
