// Author: etonedemid
#include "battery_read.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <entropy/text.hpp>
#include <format>

namespace panels {
namespace {

double finite(const Json &v) { const double n = v.num(); return std::isfinite(n) && std::fabs(n) < 1e12 ? n : 0; }

}

Battery battery_of(const Json &all) {
    Battery out;
    auto g = [&](std::string_view key) -> std::optional<std::string> {
        if (!all.find(key)) return std::nullopt;
        return std::format("{:g}", finite(all[key]));
    };
    out.native_path = all["NativePath"].is_string() ? all["NativePath"].text : std::string();
    out.power_supply = all["PowerSupply"].truthy();
    constexpr std::array<std::string_view, 7> states{"unknown", "charging", "discharging", "empty", "fully-charged", "pending-charge", "pending-discharge"};
    const long state = all["State"].integer();
    out.state = states.at(state >= 0 && state < 7 ? static_cast<std::size_t>(state) : 0);
    out.percentage = g("Percentage");
    out.energy = g("Energy"), out.full = g("EnergyFull"), out.design = g("EnergyFullDesign"), out.rate = g("EnergyRate");
    if (finite(all["Capacity"]) > 0) out.capacity = g("Capacity");
    // Whichever upower would print first: the time to full where there is one.
    const long seconds = all["TimeToFull"].integer() > 0 ? all["TimeToFull"].integer() : all["TimeToEmpty"].integer();
    if (seconds > 0 && seconds < 1L << 40) {
        // upower prints "%.1f minutes" or "%.1f hours", and the script counted with what it read: rounded the same way.
        // (Seconds and days it took for hours too. Those two are counted as what they are.)
        const double s = static_cast<double>(seconds), one = 10;
        if (seconds < 60) out.hours = s / 3600;
        else if (s / 60 < 60) out.hours = std::round(s / 60 * one) / one / 60;
        else if (s / 3600 < 60) out.hours = std::round(s / 3600 * one) / one;
        else out.hours = s / 3600;
    }
    out.supported = all["ChargeThresholdSupported"].truthy();
    out.enabled = all["ChargeThresholdEnabled"].truthy();
    out.has_thresholds = all.find("ChargeThresholdEnabled") != nullptr;
    // upower leaves out a threshold of zero.
    if (all["ChargeStartThreshold"].integer() > 0) out.start = std::to_string(all["ChargeStartThreshold"].integer());
    if (all["ChargeEndThreshold"].integer() > 0) out.end = std::to_string(all["ChargeEndThreshold"].integer());
    return out;
}

std::string health(double full, double design, double capacity) {
    double share = -1;
    if (full > 0 && design > 0) share = full / design * 100;
    else if (capacity > 0) share = capacity;
    if (!(share > 0)) return {};
    return std::to_string(static_cast<int>(std::min(share, 100.0) + 0.5));
}

}
