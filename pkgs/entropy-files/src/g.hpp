// Author: etonedemid
// GLib's things with an owner each. What GLib hands out goes in here at once.
#pragma once
#include <chrono>
#include <concepts>
#include <cstring>
#include <entropy/error.hpp>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace desk {

struct Let {
    void operator()(GKeyFile *p) const { g_key_file_unref(p); }
    void operator()(GVariant *p) const { g_variant_unref(p); }
    void operator()(GVariantIter *p) const { g_variant_iter_free(p); }
    void operator()(GMainLoop *p) const { g_main_loop_unref(p); }
    void operator()(char *p) const { g_free(p); }
    void operator()(char **p) const { g_strfreev(p); }
    template <class T> void operator()(T *p) const { g_object_unref(p); }
};
template <class T> using Own = std::unique_ptr<T, Let>;
template <class T> Own<T> own(T *p) { return Own<T>(p); }

// The place for a GError, and its words afterwards.
class Problem {
    GError *error = nullptr;
public:
    Problem() = default;
    Problem(const Problem &) = delete;
    Problem &operator=(const Problem &) = delete;
    ~Problem() { g_clear_error(&error); }
    GError **at() { g_clear_error(&error); return &error; }
    [[nodiscard]] std::string text() const { return error && error->message ? error->message : "it did not work"; }
    [[nodiscard]] std::unexpected<entropy::Error> fail() const { return entropy::fail(text()); }
};

// "" where there is none.
inline std::string said(const char *text) { return text ? std::string(text) : std::string(); }
inline std::string said(const Own<char> &text) { return said(text.get()); }

// A file of this computer, without gvfs, which would ask the message bus first.
inline Own<GFile> here(const std::string &path) { return own(g_vfs_get_file_for_path(g_vfs_get_local(), path.c_str())); }

// A list of texts that somebody else owns.
inline std::vector<std::string> texts(const char *const *list) {
    std::vector<std::string> out;
    for (; list && *list; list = std::next(list)) out.emplace_back(*list);
    return out;
}

// Runs GLib's loop until end() or until TIME is over.
class Turn {
    Own<GMainLoop> loop = own(g_main_loop_new(nullptr, FALSE));
public:
    void end() const { g_main_loop_quit(loop.get()); }
    void run(std::chrono::milliseconds time) const {
        const guint late = g_timeout_add(static_cast<guint>(time.count()), [](gpointer to) -> gboolean {
            static_cast<const Turn *>(to)->end();
            return G_SOURCE_CONTINUE;
        }, const_cast<Turn *>(this));
        g_main_loop_run(loop.get());
        g_source_remove(late);
    }
};

}
