// Author: etonedemid
// What is about to change in a home, written down whole before the first step. Every step can be done again, so that a run that was
// cut off anywhere is finished by the next one, and every step has a way back.
#pragma once
#include "entropy/files.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace home {
using entropy::Result;

enum class Verb : std::uint8_t {
    move,       // A becomes B, where nothing is
    whole,      // the same for one of the four folders: going back, only what was there before goes back
    text,       // A gets the text in now/A; was/A is the file of before
    link,       // A is a new link to B
    aim,        // the link A led to C and leads to B
    drop,       // the link A, which led to B, goes
    gone,       // the empty folder A goes
    folder,     // the folder A is made
    rest,       // the folder A becomes B, if there is something left in it that nobody can take out
    turn,       // the folder A and the link B, which leads to it, change places
};
struct Step {
    Verb verb;
    std::string a, b{}, c{};    // paths inside the home, but for what a link says
};

// A folder in ~/.local/state/entropy/moved, one for each time something had to move.
class Journal {
    std::string home, folder;
    std::vector<Step> list{};
    explicit Journal(std::string person, std::string place) : home(std::move(person)), folder(std::move(place)) {}
    [[nodiscard]] Result<> apply(const Step &step) const;
    [[nodiscard]] std::string at(const std::string &path) const { return home + "/" + path; }
public:
    static std::string place(const std::string &home) { return home + "/.local/state/entropy/moved"; }
    static Result<Journal> begin(const std::string &home, std::string_view what);
    // Those that are there, the oldest first. One without a whole plan did nothing yet, and is not among them.
    static std::vector<Journal> all(const std::string &home);

    [[nodiscard]] const std::string &path() const { return folder; }
    [[nodiscard]] std::string name() const { return std::string(entropy::base_name(folder)); }
    [[nodiscard]] const std::vector<Step> &steps() const { return list; }
    [[nodiscard]] std::string was(const std::string &file) const { return folder + "/was/" + file; }
    [[nodiscard]] std::string now(const std::string &file) const { return folder + "/now/" + file; }
    [[nodiscard]] bool done() const { return entropy::exists(folder + "/done"); }
    [[nodiscard]] bool back() const { return folder.ends_with("-back"); }
    [[nodiscard]] bool undone() const { return entropy::exists(folder + "/undone"); }
    Result<> mark(const std::string &name) const { return entropy::write_file(folder + "/" + name, ""); }

    void add(Step step) { list.push_back(std::move(step)); }
    // The file FILE gets TEXT, or becomes the file ORIGINAL: prepared now, done later. HERE is where it is now, if a step moves it first.
    Result<> prepare(const std::string &file, std::string_view text, const std::string &here = {});
    Result<> prepare_from(const std::string &file, const std::string &original, const std::string &here = {});
    // A list that goes with the plan.
    Result<> note(const std::string &name, std::string_view text) const { return entropy::write_file(folder + "/" + name, text); }
    [[nodiscard]] std::string noted(const std::string &name) const { return entropy::text_of(folder + "/" + name); }
    // From here on the steps will be done, whatever happens.
    Result<> write() const;
    // Does what is still to be done. What failed is told, and the rest goes on.
    [[nodiscard]] std::vector<std::string> carry_out() const;
    // Half files of a run that was cut off.
    void sweep() const;
    // Nothing was written down: it goes.
    void forget() const { (void)entropy::remove_tree(folder); }
};

}
