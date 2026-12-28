// Author: etonedemid
// Brings a folder back to what a checkpoint holds, by a Diff. The rules of Back in entropy/goback.py:
// - a file is made beside its place and moved into it, so a name never holds half a file;
// - what was added goes last, so a full disk stops this before anything is deleted;
// - a file is replaced or deleted only while it is still exactly what the checkpoint made just before holds, so whatever a program writes
//   meanwhile stays and nothing is ever lost. A replaced file changes places with the new one, a deleted one steps aside, and each is
//   looked at once more before it goes;
// - nothing is reached through a link, be it in the folder or above it, and nothing of another subvolume, mount or user is touched.
#pragma once
#include "compare.hpp"
#include "say.hpp"

namespace command {

class Back {
public:
    struct Failure {
        std::string rel, why;
    };
    std::size_t done = 0, removed = 0;
    std::vector<Failure> failed;
    std::vector<std::string> kept, meanwhile;           // what is not ours to touch, and what changed while this ran

    // THEN: the place in the checkpoint; NOW: the same place today; SAVED: in the checkpoint made just before. SEEN hears how far it is.
    Back(std::string then, std::string now, std::string saved, const Diff &what, std::function<void(std::size_t, std::size_t)> seen);
    Or<> run();

private:
    // The folder that holds a place and the name in it: everything is reached from there.
    struct Root {
        std::string path, above, name;
        Fd folder;
        Errno open();
    };
    struct At {
        Fd folder;
        std::string name;
    };
    struct Opened {
        mode_t mode;
        dev_t disk;
        ino_t number;
    };
    using Step = Got<bool>;             // false: it stays as it is
    const Diff &diff;
    std::function<void(std::size_t, std::size_t)> seen;
    Root then, now, saved;
    const uid_t me = ::geteuid();
    const std::set<std::string, std::less<>> mounted;
    unsigned long serial = 0;
    std::map<ino_t, Linked> links;                                          // number then -> one name it has now
    std::set<std::string, std::less<>> folders;                             // whose own time has to be put back
    std::map<std::string, Opened, std::less<>> opened;                      // by full path: closed folders of ours that are open for a moment
    std::set<ino_t> touched;
    bool was_there = false;                                                 // the place in the checkpoint, when this began

    static Got<At> at(const Root &root, const std::string &rel);
    static Got<std::optional<struct stat>> look_at(const Root &root, const std::string &rel);
    [[nodiscard]] std::string path_of(const std::string &rel) const { return rel.empty() ? now.path : joined_path(now.path, rel); }
    [[nodiscard]] std::string folder_of(const std::string &rel) const { const std::string path = path_of(rel); return std::string(above(path)); }

    Or<> all();
    [[nodiscard]] std::string far() const;
    Or<> each(const std::string &rel, Step (Back::*step)(const std::string &));
    bool dress_folders();
    Errno parents(const std::string &from, const std::string &to);
    std::string next_name() { return ".entropy-" + std::to_string(::getpid()) + "-" + std::to_string(++serial); }
    static bool is_blocked(Errno code) { return code == ELOOP || code == ENOTDIR; }
    bool open_up(const Fd &folder, const std::string &path);
    void close_again(const std::string &path);
    void close_again() { while (!opened.empty()) close_again(std::string(opened.rbegin()->first)); }         // from the inside out
    bool spare(const std::string &rel, const struct stat &s, const std::optional<struct stat> &was);
    Step bring(const std::string &rel);
    Step drop(const std::string &rel) { return remove(rel, true); }
    Step remove(const std::string &rel, bool count);
    Step let_go(const std::string &rel, int folder, const std::string &name, const struct stat &s);
    Errno empty(const std::string &rel, dev_t disk, bool count, std::vector<std::string> &inside);
    Errno make(const At &from, int folder, const std::string &name, const struct stat &x) const;
    Errno dress(const std::string &handle, const struct stat &x, const std::string &model) const;
    Step put_in_place(const std::string &rel, const At &place, const std::string &made);
    Step give_back(const std::string &rel, const At &place, const std::string &made, ino_t ours);
    [[nodiscard]] bool stays(const std::string &rel, const struct stat &s, dev_t disk) const {
        return s.st_dev != disk || s.st_ino == 256 || mounted.contains(rel) || (me && s.st_uid != me);
    }
};

}
