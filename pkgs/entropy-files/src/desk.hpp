// Author: etonedemid
// What the parts of entropy-files share (docs/files.md): the words it answers to, and how it speaks of what went wrong.
#pragma once
#include "copy.hpp"
#include <entropy/json.hpp>
#include <optional>
#include <span>

namespace desk {

using Words = std::span<const std::string>;

// The words of files.py, each with its exit code.
int list(Words);
int apps(Words);
int open(Words);
int open_with(Words);
int rename(Words);
int make_folder(Words);
int take(Words);
int copy_out(Words);
int paste(Words);
int trash(Words);
int allow(Words);
// The other helpers.
int focus(Words);
int facts(Words);
int tray_menu(Words);
int insert_emoji(Words);

// The words between the blanks of what was typed: where each begins and ends.
std::vector<std::pair<std::size_t, std::size_t>> pieces(std::string_view text);
// What was typed, as a file's name.
Result<std::string> proper(const std::string &typed);
// "/a/b/../c/" is "/a/c", without asking the disk, as an address means it.
std::string plain(const std::string &path);

// A name as text: old archives bring names that are not UTF-8.
std::string shown(std::string_view name);
// What the desktop calls a file. Two names that are not UTF-8 may look the same, and must not be the same.
std::string key(const std::string &name);
// A path the way the desktop gives it back to us: as it is, or as an address where it is no UTF-8.
std::string spoken(const std::string &path);
// And back.
Result<std::string> local(const std::string &path);

struct Trouble {
    std::string name;       // of the file, or "" where it is about all of it
    std::string text;
};
using Troubles = std::vector<Trouble>;
// In a notice and on standard error. Returns the exit code: 1 when there is something to tell.
int tell(const Troubles &bad);
int tell(const Error &error);
void print(std::string_view text);
void print_names(const std::vector<std::string> &names);

// The desktop folder, or "" where the person switched it off: it is the home folder itself then.
std::string desktop();
std::string home();
// Where a path ends once every link in it is followed; the path itself where that cannot be said.
std::string real(const std::string &path);

// PATH's folder, open, and its name in there.
struct Placed {
    Fd folder;
    std::string name;
};
Result<Placed> placed(const std::string &path);

}
