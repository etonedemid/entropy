// Author: etonedemid
// Root's part of an update begins here: pkexec runs this once the password is given (org.entropy.update). It says one thing to
// systemd: start entropy-update@UID. No word, no setting and no file of whoever asked goes along, only which person it was;
// systemd starts the work with surroundings of its own, so limits, descriptors and folders of the caller do not matter either.
#include <entropy/error.hpp>
#include <entropy/text.hpp>
#include <array>
#include <string>
#include <unistd.h>

namespace {

int no(std::string_view why) {
    const std::string line = std::string(why) + "\n";
    return ::write(2, line.data(), line.size()) < 0 ? 4 : 1;
}

int begin(int count) {
    if (count != 1) return no("this takes no words");
    if (::geteuid() != 0 || ::getuid() != 0) return no("pkexec starts this");
    const auto person = entropy::number<unsigned>(entropy::environment("PKEXEC_UID", 10));
    if (!person || *person < 1000 || *person >= 60000) return no("an update is for a person: PKEXEC_UID names none");
    if (::chdir("/")) return no("there is no root folder");
    std::string program = "/usr/bin/systemctl", unit = "entropy-update@" + std::to_string(*person) + ".service";
    std::string a = "systemctl", b = "--system", c = "--no-ask-password", d = "--quiet", e = "start", path = "PATH=/usr/bin", language = "LC_ALL=C.UTF-8";
    const std::array<char *, 7> words{a.data(), b.data(), c.data(), d.data(), e.data(), unit.data(), nullptr};
    const std::array<char *, 3> around{path.data(), language.data(), nullptr};
    ::execve(program.c_str(), words.data(), around.data());
    return no("systemctl does not start");
}

}

int main(int count, char **) {
    try {
        return begin(count);
    } catch (...) {
        return 1;
    }
}
