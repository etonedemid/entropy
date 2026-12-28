// Author: etonedemid
// What `upower -i` printed of a battery, worked out from the daemon's properties.
#pragma once
#include <entropy/json.hpp>
#include <optional>
#include <string>

namespace panels {

struct Battery {
    std::string native_path, state;
    std::optional<std::string> percentage, energy, full, design, capacity, rate, start, end;
    std::optional<double> hours;        // as the script made them of "time to ..."
    bool supported = false, enabled = false, has_thresholds = false, power_supply = false;
};
Battery battery_of(const Json &properties);
// Full against design capacity in percent, 1 to 100; "" when there is nothing to tell it from.
std::string health(double full, double design, double capacity);

}
