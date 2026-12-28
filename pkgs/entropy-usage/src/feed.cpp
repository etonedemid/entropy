// Author: etonedemid
#include "feed.hpp"
#include "hash.hpp"
#include <algorithm>
#include <cerrno>

using namespace entropy;

namespace usage {

Feed::Feed(const Fd &file, std::int64_t at) : pull([&file, at](std::span<char> room) mutable {
    ssize_t n;
    do n = ::pread(file.get(), room.data(), room.size(), at); while (n < 0 && errno == EINTR);
    if (n > 0) at += n;
    return n;
}) {}

bool Feed::more() {
    constexpr std::size_t block = 1U << 20U;
    // The line that is under way moves to the front once, when the buffer has to grow.
    if (from > 0) { buffer.erase(0, from); seen -= from; from = 0; }
    const std::size_t had = buffer.size();
    buffer.resize(had + block);
    const ssize_t n = pull(std::span(buffer).subspan(had));
    if (n < 0) code = errno;
    buffer.resize(had + (n > 0 ? static_cast<std::size_t>(n) : 0));
    ended = n <= 0;
    return !ended;
}

bool Feed::next(Line &line) & {
    line = {};
    for (;;) {
        const std::size_t end = buffer.find('\n', seen);
        if (end != std::string::npos) {
            line = {std::string_view(buffer).substr(from, end + 1 - from), true, dropped > 0, static_cast<std::int64_t>(end + 1 - from) + dropped};
            if (line.too_long) line.text = {};
            from = seen = end + 1;
            dropped = 0;
            return true;
        }
        seen = buffer.size();
        if (seen - from > line_limit || dropped) { dropped += static_cast<std::int64_t>(seen - from); from = seen; }
        if (ended || !more()) break;
    }
    if (from == buffer.size() && !dropped) return false;
    line = {std::string_view(buffer).substr(from), false, dropped > 0, static_cast<std::int64_t>(buffer.size() - from) + dropped};
    from = seen = buffer.size();
    dropped = 0;
    return true;
}

Marks::Marks(std::vector<std::string> marks) : all(std::move(marks)) {
    std::size_t n = 0;
    for (const auto &mark : all) {
        const std::array<char, 2> start{mark.at(0), mark.at(1)};
        if (std::ranges::find(starts, start) == starts.end()) starts.at(n++) = start;
    }
    for (; n < starts.size(); ++n) starts.at(n) = starts.front();
}

bool Marks::in(std::string_view text) const {
    constexpr std::size_t block = 32;
    const auto [a, b, c, d] = starts;
    for (std::size_t i = 0; i < text.size(); i += block) {
        const std::string_view first = text.substr(i, block), second = text.substr(std::min(i + 1, text.size()), block);
        unsigned any = 0;
        if (second.size() == block)
            for (std::size_t k = 0; k < block; ++k)
                any |= (static_cast<unsigned>(first[k] == a[0]) & static_cast<unsigned>(second[k] == a[1])) | (static_cast<unsigned>(first[k] == b[0]) & static_cast<unsigned>(second[k] == b[1]))
                    | (static_cast<unsigned>(first[k] == c[0]) & static_cast<unsigned>(second[k] == c[1])) | (static_cast<unsigned>(first[k] == d[0]) & static_cast<unsigned>(second[k] == d[1]));
        else any = 1;
        if (!any) continue;
        for (std::size_t k = 0; k < first.size(); ++k) {
            const std::string_view here = text.substr(i + k);
            if (std::ranges::any_of(all, [&](const std::string &mark) { return here.starts_with(mark); })) return true;
        }
    }
    return false;
}

std::size_t last_of(std::string_view text, std::string_view mark) {
    constexpr std::size_t block = 32;
    if (text.size() < mark.size()) return std::string_view::npos;
    const char one = mark[0], two = mark[1];
    for (std::size_t end = text.size() - mark.size() + 1; end > 0;) {
        const std::size_t size = std::min(end, block), begin = end - size;
        const std::string_view first = text.substr(begin, block), second = text.substr(begin + 1, block);
        unsigned any = size < block || second.size() < block;
        if (!any) for (std::size_t k = 0; k < block; ++k) any |= static_cast<unsigned>(first[k] == one) & static_cast<unsigned>(second[k] == two);
        if (any) for (std::size_t k = size; k-- > 0;) if (text.substr(begin + k).starts_with(mark)) return begin + k;
        end = begin;
    }
    return std::string_view::npos;
}

std::string piece(const Fd &fd, std::int64_t offset, std::size_t most) {
    std::string out(most, '\0');
    std::size_t have = 0;
    while (have < most) {
        const ssize_t n = ::pread(fd.get(), std::span(out).subspan(have).data(), most - have, offset + static_cast<std::int64_t>(have));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        have += static_cast<std::size_t>(n);
    }
    out.resize(have);
    return out;
}

std::uint64_t ends_of(const Fd &fd, std::int64_t length) {
    constexpr std::int64_t part = 4096;
    const auto size = static_cast<std::size_t>(std::clamp<std::int64_t>(length, 0, part));
    return quick(piece(fd, std::max<std::int64_t>(0, length - part), size), quick(piece(fd, 0, size)));
}

// In the order of Python's rglob(): a folder's own files come up when the folder above it is gone through, its folders from the last
// one on. Of equal things in two files the first or the last counts, so the order does.
std::vector<std::string> files_under(const std::string &root, bool (*wanted)(const Entry &entry), bool *complete) {
    struct Folder { std::string path; std::vector<std::string> inside; };
    std::vector<std::string> out;
    std::vector<Folder> folders;
    std::size_t seen = 0;
    const auto look = [&](std::string path) {
        auto fd = open_folder(path);
        auto all = fd ? entries(*fd, 1'000'000) : Result<std::vector<Entry>>(std::unexpected(std::move(fd.error())));
        if (!all || (seen += all->size()) > 2'000'000) { if (complete) *complete = false; return; }
        Folder folder{std::move(path), {}};
        const std::string front = folder.path + (folder.path.ends_with('/') ? "" : "/");
        for (const auto &entry : *all) {
            if (wanted(entry)) out.push_back(front + entry.name);
            if (entry.type == DT_DIR) folder.inside.push_back(front + entry.name);
        }
        folders.push_back(std::move(folder));
    };
    look(root);
    while (!folders.empty()) {
        const Folder folder = std::move(folders.back());
        folders.pop_back();
        for (const auto &path : folder.inside) look(path);
    }
    return out;
}

Found look_at(std::string path) {
    Found out;
    out.path = std::move(path);
    if (const auto s = status(out.path)) {
        out.size = s->st_size, out.mtime = s->st_mtim.tv_sec * 1'000'000'000 + s->st_mtim.tv_nsec;
        out.device = s->st_dev, out.inode = s->st_ino;
    } else out.there = false;
    return out;
}

std::uint64_t sum_of(const std::vector<Found> &files) {
    std::uint64_t sum = files.size();
    for (const auto &f : files)
        for (const std::uint64_t part : {quick(f.path, sum), static_cast<std::uint64_t>(f.size), static_cast<std::uint64_t>(f.mtime), f.device, f.inode, std::uint64_t{f.there}})
            sum = (sum ^ part) * 0x9e3779b97f4a7c15U ^ sum >> 29;
    return sum;
}

}
