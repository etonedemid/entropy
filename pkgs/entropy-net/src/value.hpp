// Author: etonedemid
// A value of D-Bus, whole: it keeps its signature, so that what was read can be changed and sent back as it was.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace entropy::net {

struct Value {
    std::string type;               // the signature of this one value: "s", "a{sv}", "(ii)", "v"
    std::int64_t number = 0;        // b y n q i u x t
    double real = 0;                // d
    std::string text;               // s o g, and the bytes of "ay"
    std::vector<Value> items;       // an array's elements, a structure's or entry's fields, a variant's one

    static Value of(std::string type, std::string text = {}) { return {std::move(type), 0, 0, std::move(text), {}}; }
    static Value string(std::string text) { return of("s", std::move(text)); }
    static Value path(std::string text) { return of("o", std::move(text)); }
    static Value bytes(std::string raw) { return of("ay", std::move(raw)); }
    static Value boolean(bool b) { return {"b", b, 0, {}, {}}; }
    static Value int32(std::int32_t n) { return {"i", n, 0, {}, {}}; }
    static Value uint32(std::uint32_t n) { return {"u", n, 0, {}, {}}; }
    static Value array(const std::string &element, std::vector<Value> items = {}) { return {"a" + element, 0, 0, {}, std::move(items)}; }
    static Value strings(const std::vector<std::string> &texts) {
        Value list = array("s");
        for (const std::string &t : texts) list.items.push_back(string(t));
        return list;
    }
    static Value variant(Value inside) {
        Value v = of("v");
        v.items.push_back(std::move(inside));
        return v;
    }
    static Value entry(const std::string &key, Value value) { return {"{s" + value.type + "}", 0, 0, {}, {string(key), std::move(value)}}; }

    // The value inside variants, or the value itself.
    [[nodiscard]] const Value &in() const { return type == "v" && items.size() == 1 ? items.front().in() : *this; }
    [[nodiscard]] bool truth() const { return in().number != 0; }
    [[nodiscard]] std::int64_t num() const { return in().number; }
    [[nodiscard]] const std::string &str() const { return in().text; }

    // In a dictionary with string keys: the value of KEY without its variant, or nullptr.
    [[nodiscard]] const Value *find(std::string_view key) const {
        const Value &self = in();
        for (const Value &e : self.items)
            if (e.items.size() == 2 && e.items.front().text == key) return &e.items.back().in();
        return nullptr;
    }
    [[nodiscard]] Value *find(std::string_view key) {
        const Value *found = std::as_const(*this).find(key);
        return const_cast<Value *>(found);
    }
    // Absent keys read as empty.
    [[nodiscard]] const Value &operator[](std::string_view key) const {
        static const Value none;
        const Value *found = find(key);
        return found ? *found : none;
    }
    // Sets KEY of this a{sv} or a{sa{sv}}; in the former the value is wrapped in a variant.
    Value &set(const std::string &key, Value value) {
        if (type == "a{sv}") value = variant(std::move(value));
        for (Value &e : items)
            if (e.items.size() == 2 && e.items.front().text == key) return e.items.back() = std::move(value);
        items.push_back(entry(key, std::move(value)));
        return items.back().items.back();
    }
    void erase(std::string_view key) {
        std::erase_if(items, [&](const Value &e) { return e.items.size() == 2 && e.items.front().text == key; });
    }
};

}
