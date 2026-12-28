// Author: etonedemid
#pragma once
#include "journal.hpp"
#include "rewrite.hpp"
#include "entropy/owned.hpp"
#include <optional>

namespace home {

using entropy::Deadline;

struct Said {
    std::string point{};        // the checkpoint from before
    std::vector<std::string> moved{}, changed{}, renamed{}, aside{}, left{}, bad{}, dropped{};
    [[nodiscard]] bool nothing() const { return moved.empty() && changed.empty() && renamed.empty() && aside.empty() && dropped.empty(); }
    [[nodiscard]] std::string text(bool dry) const;
    // For the run that finishes what this one may be cut off in: it goes with the plan, and TAKE adds what is not here yet.
    [[nodiscard]] std::string note() const;
    void take(std::string_view note);
};

// Is there something to do at all? A few looks, for every sign-in.
[[nodiscard]] bool wanted(const std::string &home, const std::string &root);
// Both parts of the move. DRY only looks. POINT is the checkpoint that was made for it.
[[nodiscard]] Result<Said> forward(const std::string &home, const std::string &root, bool dry, std::string point = {});
// And back, for a system that knows the old names only.
[[nodiscard]] Result<Said> backward(const std::string &home, const std::string &root, bool dry);
// The report is written: what the plans say is known.
void told(const std::string &home);

// Commands that files name which nothing here opens for writing: PATH and the command, and whether it says /usr/bin before it.
struct Caller { std::string file, command; bool by_path = false; };
[[nodiscard]] std::vector<Caller> callers(const std::string &home, const std::string &root, const Deadline &deadline);
// Each of these commands goes on under its old name, for this account.
[[nodiscard]] Result<> keep_commands(const std::string &home, const std::vector<Caller> &list);

}
