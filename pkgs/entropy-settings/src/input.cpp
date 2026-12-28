// Author: etonedemid
// entropy-input-method. The key that switches the input language asks the shell from here; the rest stays the script's
// configure.py.
#include "common.hpp"
#include <entropy/shell.hpp>

namespace settings {

int input_method(Words words) {
    if (words.empty() || words[0] != "cycle") {
        std::vector<std::string> call{"/usr/bin/python3", entropy_path() + "/default/input-methods/configure.py"};
        call.insert(call.end(), words.begin(), words.end());
        return become(call);
    }
    const std::string direction = words.size() < 2 || words[1].empty() ? "next" : words[1];
    if (direction != "next" && direction != "back") return complain("Usage: entropy-input-method cycle [back]");
    const auto answer = Shell().call({"shell", "cycleInput", direction});
    return answer && *answer == "ok" ? 0 : complain("The shell's input reader is not running");
}

}
