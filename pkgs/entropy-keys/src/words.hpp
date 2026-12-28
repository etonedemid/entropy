// Author: etonedemid
// The words of the scripts in the person's language, as default/i18n has them.
#pragma once
#include "json.hpp"
#include <span>

namespace keys {

// Which form of a plural entry a language takes for COUNT: the rules of default/i18n/plural.jq, which the shell has too.
std::string_view plural(std::string_view language, std::int64_t count);
// "%1" and so on in TEXT become ARGUMENTS. One that holds such a mark itself is not filled in again.
std::string filled(std::string text, std::span<const std::string> arguments);

// "13.1" is "13,1" in Danish.
bool is_plain_number(std::string_view text);
struct Digits {
    std::string point = ".", zero = "0";
    [[nodiscard]] std::string write(std::string_view number) const;
};

// The entry of a catalog, or nothing. COUNT picks one of a plural entry's forms.
std::optional<std::string> entry(const Json &catalog, std::string_view language, std::string_view key, std::optional<std::int64_t> count);

}
