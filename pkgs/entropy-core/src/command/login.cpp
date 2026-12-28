// Author: etonedemid
// `entropy login`: how it is now. Changing it is Python's.
#include "commands.hpp"
#include "login.hpp"

namespace command {

int tell_login(Screen &screen, bool json) {
    auto text = read_file(variable("ENTROPY_GREETD").value_or("/etc/greetd/config.toml"));
    if (!text && (text.error().code == 0 || text.error().code == EFBIG)) hand_over();
    const Login found = must(login_of(text.value_or(std::string())));
    if (json) {
        Json out = Json::object();
        out.set("mode", found.known ? Json(found.alone ? "auto" : "password") : Json());
        out.set("user", found.known ? Json(found.user) : Json());
        screen.line(dumped(out));
        return screen.show(0);
    }
    if (!found.known) hand_over();
    screen.done("the computer " + (found.alone ? "signs in " + found.user + " by itself" : std::string("asks for the password")) + " when it starts");
    return screen.show(0);
}

}
