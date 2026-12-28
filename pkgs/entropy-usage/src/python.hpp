// Author: etonedemid
// Values the way the Python collectors see them, whose records and caches this program shares: numbers, texts, times. Outside data
// goes through here first.
#pragma once
#include <cstdint>
#include <entropy/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace usage {

// -- texts
std::string_view strip(std::string_view text);              // Python's whitespace, Unicode's too
std::string_view strip_left(std::string_view text);
std::string clean(std::string_view bytes);                  // bytes.decode("utf-8", errors="replace")
std::string str(const Json &value);                         // str(value) of a value that came from JSON
std::string float_text(double value);                       // repr(value)
std::string slashes(std::string_view path);                 // str(Path(path))
std::string expanded(std::string_view path);                // os.path.expanduser
std::string with_variables(std::string_view path);          // os.path.expandvars
std::string resolved(const std::string &path);              // Path(path).resolve()
std::string last_part(std::string_view model);              // model.rstrip("/").split("/")[-1]
bool space_free_digits(std::string_view text, std::size_t most);

// -- numbers
std::optional<double> float_of(std::string_view text);      // float(text)
std::int64_t rounded(double value);                         // what number() keeps: from 0 to below 10**15, else 0
std::int64_t number(const Json &value);
std::int64_t token_count(const Json &value);
Json real(double value);                                    // a float to write
Json normal(const Json &value);                             // read and written again: numbers as Python spells them, NaN is 0

// -- times. A day is 20261225; none when it is no day, today's when the line has no time.
using Day = std::int32_t;
inline constexpr Day no_day = 0, on_scan = -1;
struct Time {
    int year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0, micro = 0;
    bool zoned = false;
    int offset = 0, offset_micro = 0;                       // seconds east of UTC
};
std::optional<Time> from_iso(std::string_view text);        // datetime.fromisoformat
std::string iso(const Time &time);                          // .isoformat()
std::int64_t seconds_of(const Time &time);                  // since 1970; a time without a zone is local
std::optional<std::string> iso_utc(double seconds);         // datetime.fromtimestamp(seconds, utc).isoformat()
std::string iso_now(std::int64_t later = 0);                // seconds from now
std::int64_t now_ms();
Day today();
Day days_before(Day day, int days);
Day day_at(std::int64_t seconds);                           // local; no_day outside the years 2000 to 2100
Day local_day(const Json *value);                           // nullptr or null: on_scan
std::string date(Day day);                                  // "2026-12-25"
inline constexpr std::int64_t no_moment = INT64_MIN;
std::int64_t moment(const Json *value);                     // microseconds since 1970
const std::string &zone();                                  // what the local days depend on

// -- JSON of one line, of which only some keys are wanted. The rest is checked and dropped.
struct Want {
    std::string_view key;                                   // "*": every one
    std::span<const Want> inside{};                         // of the object or the objects in the array there; none: all of it
    std::size_t most = std::string::npos;                   // bytes kept of a text
};
std::optional<Json> pick(std::string_view text, std::span<const Want> wanted);
bool given(const Json &value);                              // truthy, where an object had keys that were dropped too
const Json &either(const Json &a, const Json &b);           // a or b

std::string sorted_dump(const Json &value);                 // json.dumps(sort_keys=True), both compact and in ASCII
std::string dump(const Json &value);

}
