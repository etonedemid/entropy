// Author: etonedemid
#include "lang.hpp"
#include <algorithm>
#include <charconv>

namespace facts::lang {

std::optional<std::string> Word::plain() const {
    std::string out;
    for (const auto &part : parts) {
        if (part.kind != Part::Kind::text || (!part.quoted && part.text.find_first_of("*?[") != std::string::npos)) return std::nullopt;
        out += part.text;
    }
    return out;
}

namespace {

// A condition of the shipped menu is under 1 KiB. Longer, deeper or wider ones are Bash's.
constexpr std::size_t most_text = 8192, most_tokens = 600;
constexpr int most_deep = 16;

struct Token {
    bool op = false;
    std::string text;           // of an operator
    Word word;
};

bool blank(char c) { return c == ' ' || c == '\t'; }
bool ends_word(char c) { return blank(c) || c == ';' || c == '&' || c == '|' || c == '(' || c == ')' || c == '<' || c == '>' || c == '\n'; }

class Reader {
    std::string_view s;
    std::size_t at = 0;
public:
    explicit Reader(std::string_view from) : s(from) {}
    [[nodiscard]] bool over() const { return at >= s.size(); }
    [[nodiscard]] char peek(std::size_t ahead = 0) const { return at + ahead < s.size() ? s[at + ahead] : '\0'; }
    bool take(std::string_view what) {
        if (!s.substr(at).starts_with(what)) return false;
        at += what.size();
        return true;
    }
    void skip() { ++at; }
    void space() { while (blank(peek())) ++at; }

    static void add(Word &word, std::string_view text, bool quoted) {
        if (!word.parts.empty() && word.parts.back().kind == Part::Kind::text && word.parts.back().quoted == quoted) word.parts.back().text += text;
        else word.parts.push_back({Part::Kind::text, std::string(text), quoted, {}});
    }
    bool home(Word &word, bool quoted) {
        if (!take("${HOME}")) {
            if (!take("$HOME")) return false;
            const char next = peek();
            if (next == '_' || (next >= '0' && next <= '9') || (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z')) return false;
        }
        word.parts.push_back({Part::Kind::home, {}, quoted, {}});
        return true;
    }
    // After "$(": the words of one command, up to its ")". COUNTED is set where "| wc -l" followed; without it that is refused.
    bool command(std::vector<Word> &words, bool *counted) {
        for (;;) {
            space();
            if (take(")")) return !words.empty();
            if (counted && !words.empty() && take("|")) {
                space();
                if (!take("wc")) return false;
                space();
                if (!take("-l")) return false;
                space();
                *counted = true;
                return take(")");
            }
            if (over() || ends_word(peek()) || words.size() >= 16) return false;
            Word next;
            if (!word(next, false)) return false;
            words.push_back(std::move(next));
        }
    }
    bool word(Word &out, bool substitutions) {
        const std::size_t start = at;
        while (!over() && !ends_word(peek())) {
            const char c = peek();
            if (c == '\'') {
                const std::size_t end = s.find('\'', at + 1);
                if (end == std::string_view::npos) return false;
                add(out, s.substr(at + 1, end - at - 1), true);
                at = end + 1;
            } else if (c == '"') {
                ++at;
                add(out, "", true);
                for (;;) {
                    if (over()) return false;
                    const char inside = peek();
                    if (inside == '"') { ++at; break; }
                    if (inside == '`') return false;
                    if (inside == '\\') {
                        const char next = peek(1);
                        if (next == '\n' || !next) return false;
                        add(out, next == '"' || next == '\\' || next == '$' || next == '`' ? std::string_view(&s[at + 1], 1) : s.substr(at, 2), true);
                        at += 2;
                    } else if (inside == '$') {
                        if (home(out, true)) continue;
                        if (substitutions && take("$(") && peek() != '(') {
                            Part part{Part::Kind::run, {}, true, {}};
                            if (!command(part.words, nullptr)) return false;
                            out.parts.push_back(std::move(part));
                        } else return false;
                    } else add(out, s.substr(at++, 1), true);
                }
            } else if (c == '$' && peek(1) == '\'') {
                at += 2;
                std::string text;
                for (;;) {
                    if (over()) return false;
                    const char inside = peek();
                    ++at;
                    if (inside == '\'') break;
                    if (inside != '\\') { text += inside; continue; }
                    const char next = peek();
                    ++at;
                    if (next == 'n') text += '\n';
                    else if (next == 't') text += '\t';
                    else if (next == '\\' || next == '\'' || next == '"') text += next;
                    else return false;
                }
                add(out, text, true);
            } else if (c == '$') {
                if (home(out, false)) continue;
                if (!substitutions || !take("$(") || peek() == '(') return false;
                Part part{Part::Kind::run, {}, false, {}};
                if (!command(part.words, nullptr)) return false;
                out.parts.push_back(std::move(part));
            } else if (c == '\\') {
                if (!peek(1) || peek(1) == '\n') return false;
                add(out, s.substr(at + 1, 1), true);
                at += 2;
            } else if (c == '~') {
                // Only "~/..." at the start of a word.
                if (at != start || peek(1) != '/') return false;
                out.parts.push_back({Part::Kind::home, {}, false, {}});
                ++at;
            } else if (c == '`' || c == '{' || c == '}' || (c == '#' && at == start)) {
                // Braces alone are the group's; inside a word they would be expanded.
                return false;
            } else add(out, s.substr(at++, 1), false);
        }
        return at > start;
    }
    std::optional<long long> whole_number() {
        long long value = 0;
        const std::size_t start = at;
        while (peek() >= '0' && peek() <= '9' && at - start < 15) value = value * 10 + (s[at++] - '0');
        if (at == start || (s[start] == '0' && at - start > 1)) return std::nullopt;
        return value;
    }
};

class Parser {
    Reader in;
    std::size_t used = 0;
    int deep = 0;

    bool op(std::string_view what) {
        in.space();
        return in.take(what);
    }
    // The word "what" alone: not the start of a longer one.
    bool keyword(std::string_view what) {
        in.space();
        Reader ahead = in;
        if (!ahead.take(what) || !(ahead.over() || ends_word(ahead.peek()))) return false;
        in = ahead;
        return true;
    }
    static Node two(Node::Kind kind, Node a, Node b) {
        Node node{kind, {}, false, 0, {}, {}};
        node.children.push_back(std::move(a));
        node.children.push_back(std::move(b));
        return node;
    }
    static Node one(Node::Kind kind, Node a) {
        Node node{kind, {}, false, 0, {}, {}};
        node.children.push_back(std::move(a));
        return node;
    }

    // ---- inside [[ ]]
    std::optional<Node> test_one() {
        if (++used > most_tokens) return std::nullopt;
        if (keyword("!")) {
            if (++deep > most_deep) return std::nullopt;
            auto of = test_one();
            --deep;
            if (!of) return std::nullopt;
            return one(Node::Kind::negated, std::move(*of));
        }
        in.space();
        Word left;
        if (!in.word(left, true) || left.plain() == "]]") return std::nullopt;
        const std::string first = left.parts.size() == 1 && !left.parts.front().quoted ? left.parts.front().text : "";
        if (first.size() == 2 && first.front() == '-') {
            if (std::string_view("fdxenz").find(first.back()) == std::string_view::npos) return std::nullopt;
            in.space();
            Word of;
            if (!in.word(of, true) || of.plain() == "]]") return std::nullopt;
            Node node{Node::Kind::unary, first, false, 0, {}, {}};
            node.words.push_back(std::move(of));
            return node;
        }
        const bool same = keyword("==");
        if (same || keyword("!=")) {
            in.space();
            Word right;
            if (!in.word(right, true)) return std::nullopt;
            Node node{same ? Node::Kind::equal : Node::Kind::unequal, {}, false, 0, {}, {}};
            node.words.push_back(std::move(left));
            node.words.push_back(std::move(right));
            return node;
        }
        Node node{Node::Kind::word, {}, false, 0, {}, {}};
        node.words.push_back(std::move(left));
        return node;
    }
    std::optional<Node> test_and() {
        auto left = test_one();
        while (left && op("&&")) {
            auto right = test_one();
            if (!right || ++used > most_tokens) return std::nullopt;
            left = two(Node::Kind::both, std::move(*left), std::move(*right));
        }
        return left;
    }
    std::optional<Node> test_or() {
        auto left = test_and();
        while (left && op("||")) {
            auto right = test_and();
            if (!right || ++used > most_tokens) return std::nullopt;
            left = two(Node::Kind::either, std::move(*left), std::move(*right));
        }
        return left;
    }

    // ---- commands
    bool redirection() {
        return keyword(">/dev/null") || keyword("2>/dev/null");
    }
    std::optional<Node> counted() {
        Node node{Node::Kind::count, {}, false, 0, {}, {}};
        if (!op("$(") || !in.command(node.words, &node.lines)) return std::nullopt;
        for (std::string_view what : {">=", "<=", "==", "!=", ">", "<"})
            if (op(what)) { node.what = what; break; }
        in.space();
        const auto value = in.whole_number();
        if (node.what.empty() || !value || !op("))")) return std::nullopt;
        node.number = *value;
        return node;
    }
    std::optional<Node> command() {
        if (++used > most_tokens) return std::nullopt;
        if (keyword("{")) {
            if (++deep > most_deep) return std::nullopt;
            auto of = list();
            --deep;
            if (!of || !op(";") || !keyword("}")) return std::nullopt;
            return of;
        }
        if (keyword("[[")) {
            auto of = test_or();
            if (!of || !keyword("]]")) return std::nullopt;
            return one(Node::Kind::test, std::move(*of));
        }
        if (op("((")) return counted();
        Node node;
        for (;;) {
            in.space();
            if (redirection()) continue;
            if (in.over() || ends_word(in.peek())) break;
            Word word;
            if (node.words.size() >= 64 || !in.word(word, true)) return std::nullopt;
            node.words.push_back(std::move(word));
        }
        if (node.words.empty()) return std::nullopt;
        // A variable set before the command, and a word of Bash's own grammar, are beyond this.
        constexpr std::string_view grammar = " if then else elif fi case esac for select while until do done in function time coproc { } ! [ [[ ]] ";
        const auto name = node.words.front().plain();
        if (!name || name->find_first_of("= ") != std::string::npos || grammar.contains(" " + *name + " ")) return std::nullopt;
        return node;
    }
    std::optional<Node> pipeline() {
        bool negated = false;
        while (keyword("!")) negated = !negated;
        auto first = command();
        if (!first) return std::nullopt;
        while (redirection()) {}
        in.space();
        if (in.peek() == '|' && in.peek(1) != '|') {
            in.skip();
            auto second = command();
            if (!second) return std::nullopt;
            first = two(Node::Kind::piped, std::move(*first), std::move(*second));
        }
        if (negated) return one(Node::Kind::negated, std::move(*first));
        return first;
    }

public:
    explicit Parser(std::string_view from) : in(from) {}
    std::optional<Node> list() {
        auto left = pipeline();
        while (left) {
            const bool both = op("&&");
            if (!both && !op("||")) break;
            auto right = pipeline();
            if (!right || ++used > most_tokens) return std::nullopt;
            left = two(both ? Node::Kind::both : Node::Kind::either, std::move(*left), std::move(*right));
        }
        return left;
    }
    bool done() {
        in.space();
        return in.over();
    }
};

}

std::optional<Node> parse(std::string_view condition) {
    if (condition.size() > most_text || condition.find('\0') != std::string_view::npos || condition.find('\r') != std::string_view::npos) return std::nullopt;
    Parser parser(condition);
    auto node = parser.list();
    if (!node || !parser.done()) return std::nullopt;
    return node;
}

}
