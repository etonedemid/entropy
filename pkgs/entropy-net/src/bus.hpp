// Author: etonedemid
// The system bus through sd-bus, in one place: calls with whole values, signals, and one object of our own for BlueZ's questions.
#pragma once
#include <entropy/error.hpp>
#include "value.hpp"
#include <chrono>
#include <functional>
#include <memory>
#include <systemd/sd-bus.h>

namespace entropy::net {

using Ms = std::chrono::milliseconds;

struct Signal {
    std::string path, interface, member;
    std::vector<Value> args;
};

class Bus {
    struct Close { void operator()(sd_bus *b) const { ::sd_bus_flush_close_unref(b); } };
    std::unique_ptr<sd_bus, Close> bus;
public:
    static Result<Bus> system();
    // The answer's values. An error's text is its D-Bus name, a space and its message.
    Result<std::vector<Value>> call(const std::string &service, const std::string &path, const std::string &interface, const std::string &member,
                                    const std::vector<Value> &args = {}, Ms time = Ms(25000));
    Result<Value> get(const std::string &service, const std::string &path, const std::string &interface, const std::string &name, Ms time = Ms(5000));
    // All properties of an interface, as a{sv}.
    Result<Value> all(const std::string &service, const std::string &path, const std::string &interface, Ms time = Ms(5000));
    Result<> set(const std::string &service, const std::string &path, const std::string &interface, const std::string &name, Value value);

    // Signals that RULE matches are kept until next() hands them out.
    Result<> watch(const std::string &rule);
    // The next signal, or nothing when none came within TIME.
    std::optional<Signal> next(Ms time);

    // A call during which others call us: ANSWER says for each method of our object at OURS whether it is agreed to.
    Result<std::vector<Value>> call_serving(const std::string &service, const std::string &path, const std::string &interface, const std::string &member,
                                            Ms time, const std::function<bool()> &stop);
    using Answer = std::function<bool(std::string_view member, const std::vector<Value> &args)>;
    Result<> serve(const std::string &ours, Answer answer);
private:
    struct Own;
    std::shared_ptr<Own> own;
};

// The message of an error from call(), without the D-Bus name.
inline std::string message_of(const Error &error) {
    const std::size_t space = error.text.find(' ');
    return space == std::string::npos ? error.text : error.text.substr(space + 1);
}

}
