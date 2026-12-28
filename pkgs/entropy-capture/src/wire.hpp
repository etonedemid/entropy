// Author: etonedemid
// Wayland without its library: messages over one socket. Each begins with the number of the object it is for, what is asked or said, and
// its size; the words behind that are multiples of four bytes. We never use a number twice, so nothing late can reach the wrong object.
#pragma once
#include <bit>
#include <cstdint>
#include <deque>
#include <entropy/socket.hpp>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace capture {

using Object = std::uint32_t;       // 0: none

// A plain value out of bytes, and its bytes.
template <class T> T value_of(std::string_view bytes) {
    std::array<char, sizeof(T)> raw{};
    std::ranges::copy(bytes.substr(0, sizeof(T)), raw.begin());
    return std::bit_cast<T>(raw);
}
template <class T> std::string bytes_of(const T &value) {
    const auto raw = std::bit_cast<std::array<char, sizeof(T)>>(value);
    return {raw.begin(), raw.end()};
}

struct Fixed {
    std::int32_t raw = 0;           // in 256ths
    [[nodiscard]] double value() const { return raw / 256.0; }
};

// Reads the words of an event. After the first that is not there it only gives empty ones, and fine() says so.
class Words {
    std::string_view rest;
    std::deque<entropy::Fd> *files;
    bool good = true;
    std::string_view piece(std::size_t size) {
        const std::size_t padded = (size + 3) / 4 * 4;
        if (!good || size > rest.size() || padded > rest.size()) { good = false; return {}; }
        auto out = rest.substr(0, size);
        rest.remove_prefix(padded);
        return out;
    }
public:
    explicit Words(std::string_view words, std::deque<entropy::Fd> *with = nullptr) : rest(words), files(with) {}
    [[nodiscard]] bool fine() const { return good; }
    std::uint32_t number() { return value_of<std::uint32_t>(piece(4)); }
    std::int32_t whole() { return std::bit_cast<std::int32_t>(number()); }
    Fixed fixed() { return {whole()}; }
    std::string_view bytes() { return piece(number()); }
    // A text, which looks into the message.
    std::string_view text() {
        auto all = bytes();
        if (all.empty() || all.back() != '\0') { good = false; return {}; }
        return all.substr(0, all.size() - 1);
    }
    entropy::Fd file() {
        if (!files || files->empty()) { good = false; return {}; }
        entropy::Fd out = std::move(files->front());
        files->pop_front();
        return out;
    }
};

class Wire {
public:
    using Heard = std::function<void(unsigned what, Words &words)>;

    // The compositor of $WAYLAND_DISPLAY.
    static entropy::Result<Wire> open(const entropy::Deadline &deadline);
    explicit Wire(entropy::Fd to) : socket(std::move(to)) {}

    // A number for a new object. What it says goes to HEARD; it may forget the very object that calls it. The compositor wants to hear
    // of the numbers in their order: whoever makes two asks for the first one first.
    Object make(Heard heard = {});
    void hear(Object from, Heard heard) { objects[from] = std::make_shared<Heard>(std::move(heard)); }
    void forget(Object object) { objects.erase(object); }

    // WORDS are what the request takes: numbers, texts, objects, a descriptor (a copy of it goes out).
    template <class... Each> void ask(Object of, unsigned what, const Each &...words) {
        std::string body;
        (put(body, words), ...);
        send(of, what, body);
    }

    entropy::Result<> flush(const entropy::Deadline &deadline);
    // Takes what has come and hands it out, without waiting.
    entropy::Result<> take();
    // Flushes, waits for something and takes it. False when the deadline came first.
    entropy::Result<bool> turn(const entropy::Deadline &deadline);
    // Everything asked so far has been dealt with, and what was said about it is heard.
    entropy::Result<> round(const entropy::Deadline &deadline);
    [[nodiscard]] int fd() const { return socket.get(); }

    static constexpr std::size_t longest = 0xffff;      // a size has 16 bits
    static constexpr std::size_t most_files = 28;       // in one go, as the library has it
private:
    entropy::Fd socket;
    std::string in, out;
    std::deque<entropy::Fd> came;
    std::vector<entropy::Fd> going;
    std::unordered_map<Object, std::shared_ptr<Heard>> objects;
    Object last = 1;                                    // the display itself
    std::string broken;

    static void put(std::string &body, std::uint32_t value) { body += bytes_of(value); }
    static void put(std::string &body, std::int32_t value) { put(body, std::bit_cast<std::uint32_t>(value)); }
    static void put(std::string &body, Fixed value) { put(body, value.raw); }
    static void put(std::string &body, std::string_view text);
    static void put(std::string &body, const std::string &text) { put(body, std::string_view(text)); }
    static void put(std::string &body, const char *text) { put(body, std::string_view(text)); }
    void put(std::string &body, const entropy::Fd &file);
    void send(Object of, unsigned what, std::string_view body);
    entropy::Result<bool> receive();                    // false: nothing there
    entropy::Result<> hand_out();
};

// The descriptors in the control data of a message; exposed for the fuzzer, which gives it numbers that are none.
std::vector<int> files_in(std::string_view control);

}
