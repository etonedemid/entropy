// Author: etonedemid
// entropy-hook: the owner's own scripts for a moment, NAME and the ones in NAME.d. They are Bash's to read, and one that fails stops
// none of the others.
#include "keys.hpp"
#include "pass.hpp"

using namespace entropy;

namespace keys {

int hook(Words words) {
    if (words.empty()) { print_line("Usage: entropy-hook [name] [args...]"); return 1; }
    const std::string name = words.front();
    // The name becomes a file name in the folder of hooks: nothing may lead out of it.
    if (name.empty() || name.contains('/') || name == "." || name == "..") { note("Invalid hook name: " + name); return 2; }
    const std::string file = in_home(".config/entropy/hooks/" + name), folder = file + ".d";
    auto call = [&](const std::string &path) {
        if (is_file(path) && pass(with({"bash", path}, words.subspan(1)))) print_line("Hook failed: " + path);
    };
    call(file);
    for (const auto &one : names_in(folder))
        if (!one.ends_with(".sample")) call(folder + "/" + one);
    return 0;
}

}
