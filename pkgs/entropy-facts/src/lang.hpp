// Author: etonedemid
// The small part of Bash that the menu's conditions are written in: and, or, not, { groups; }, [[ ]], $(...), one pipe and the
// quotes. Whatever is beyond it parses to nothing, and Bash gets the condition as it is. Nothing here runs or looks at anything.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace facts::lang {

struct Part;
struct Word {
    std::vector<Part> parts;
    // The word as written, when nothing in it has to be worked out: what names and options are compared with.
    [[nodiscard]] std::optional<std::string> plain() const;
};
struct Part {
    enum class Kind { text, home, run };
    Kind kind = Kind::text;
    std::string text;           // of text
    bool quoted = false;        // no glob, no pattern, no splitting
    std::vector<Word> words;    // of run: the command inside $( )
};

struct Node {
    enum class Kind {
        both, either, negated, piped,   // of commands and inside [[ ]]
        command,                        // words
        test,                           // [[ ]]: one child, the condition
        unary,                          // -f -d -x -e -n -z: what, words = the one operand
        equal, unequal,                 // words = both sides
        word,                           // [[ word ]]
        count,                          // (( $(command) what number )): words = the command, lines = "| wc -l"
    };
    Kind kind = Kind::command;
    std::string what;                   // the operator of unary and count
    bool lines = false;
    long long number = 0;
    std::vector<Word> words;
    std::vector<Node> children;
};

std::optional<Node> parse(std::string_view condition);

}
