// Author: etonedemid
// btrfs's own lists of what is on the disk, as its search interface gives them to root. Only lists are read, never a file, and of
// those only the parts that changed since a moment, when that is what is asked for.
#pragma once
#include "places.hpp"
#include <bit>
#include <concepts>
#include <functional>
#include <linux/btrfs.h>
#include <linux/btrfs_tree.h>

namespace command {

using Bytes = std::span<const std::byte>;
// A number on the disk; 0 where there are too few bytes for it.
template <std::unsigned_integral T> T whole(Bytes from, std::size_t at) {
    std::array<std::byte, sizeof(T)> raw{};
    if (at <= from.size() && from.size() - at >= raw.size()) for (std::size_t i = 0; i < raw.size(); ++i) raw.at(i) = from[at + i];
    return std::bit_cast<T>(raw);
}

struct Key {
    std::uint64_t object = 0;
    std::uint8_t type = 0;
    std::uint64_t offset = 0;
    auto operator<=>(const Key &) const = default;
    // The next possible one. Behind the last there is none.
    [[nodiscard]] std::optional<Key> after() const {
        if (offset != UINT64_MAX) return Key{object, type, offset + 1};
        if (type != UINT8_MAX) return Key{object, static_cast<std::uint8_t>(type + 1), 0};
        if (object != UINT64_MAX) return Key{object + 1, 0, 0};
        return std::nullopt;
    }
};
// DATA looks into the answer it came in. WRITTEN: when the block it stands in was.
struct Item {
    Key key;
    std::uint64_t written = 0;
    Bytes data;
};

// COUNT items as the kernel lays them out: 32 bytes about each, then its own. False when it does not hold them.
inline bool items_in(Bytes answer, std::size_t count, std::vector<Item> &out) {
    constexpr std::size_t head = sizeof(btrfs_ioctl_search_header);
    out.clear();
    for (; count; --count) {
        if (answer.size() < head) return false;
        const auto type = whole<std::uint32_t>(answer, 24), size = whole<std::uint32_t>(answer, 28);
        if (type > UINT8_MAX || answer.size() - head < size) return false;
        out.push_back({{whole<std::uint64_t>(answer, 8), static_cast<std::uint8_t>(type), whole<std::uint64_t>(answer, 16)}, whole<std::uint64_t>(answer, 0), answer.subspan(head, size)});
        if (out.size() > 1 && out[out.size() - 2].key >= out.back().key) return false;
        answer = answer.subspan(head + size);
    }
    return true;
}

// -- what is in an item
struct Inode {
    std::uint64_t made = 0, touched = 0, size = 0;      // the first two count the disk's transactions
    std::uint32_t mode = 0;
};
inline std::optional<Inode> inode_in(Bytes item) {
    if (item.size() < sizeof(btrfs_inode_item)) return std::nullopt;
    return Inode{whole<std::uint64_t>(item, 0), whole<std::uint64_t>(item, 8), whole<std::uint64_t>(item, 16), whole<std::uint32_t>(item, 52)};
}
// A name in a folder: the number of what it leads to. Nothing for a subvolume, which is in no checkpoint.
struct Member {
    std::uint64_t object = 0;
    bool folder = false;
};
inline std::optional<Member> member_in(Bytes item) {
    if (item.size() < sizeof(btrfs_dir_item) || whole<std::uint8_t>(item, 8) != BTRFS_INODE_ITEM_KEY) return std::nullopt;
    return Member{whole<std::uint64_t>(item, 0), whole<std::uint8_t>(item, 29) == BTRFS_FT_DIR};
}
// A piece of a file: LENGTH bytes of it are those from byte FROM on of what is stored at DISK. DISK 0: a hole.
struct Piece {
    std::uint8_t type = 0;
    std::uint64_t disk = 0, from = 0, length = 0;
};
inline std::optional<Piece> piece_in(Bytes item) {
    constexpr std::size_t head = 21;
    if (item.size() < head) return std::nullopt;
    const auto type = whole<std::uint8_t>(item, 20);
    if (type == BTRFS_FILE_EXTENT_INLINE) return Piece{type, 0, 0, whole<std::uint64_t>(item, 8)};
    if (type > BTRFS_FILE_EXTENT_PREALLOC || item.size() < sizeof(btrfs_file_extent_item)) return std::nullopt;
    const Piece out{type, whole<std::uint64_t>(item, 21), whole<std::uint64_t>(item, 37), whole<std::uint64_t>(item, 45)};
    if (out.from > 1ULL << 60U || out.length > 1ULL << 60U) return std::nullopt;        // no sum of these two goes over
    return out;
}

// -- the calls
// What the kernel tells everybody about the subvolume that FOLDER is the top of.
inline Got<btrfs_ioctl_get_subvol_info_args> about(const Fd &folder) {
    btrfs_ioctl_get_subvol_info_args out{};
    if (::ioctl(folder.get(), BTRFS_IOC_GET_SUBVOL_INFO, &out)) return std::unexpected(errno);
    return out;
}

// Reads one tree in the order of its keys, from any place on. Items last until the next call.
class Reader {
    struct Question {
        btrfs_ioctl_search_key key{};
        std::uint64_t size = 0;
    };
    static constexpr std::size_t head = sizeof(Question) / sizeof(std::uint64_t);
    int folder;
    std::uint64_t tree, since;
    const Deadline &deadline;
    std::vector<std::uint64_t> room;
    std::vector<Item> items;
    Key asked;                                          // nothing stands between this and the first of ITEMS
    std::size_t at = 0;
    static constexpr std::size_t little = 512;
    std::size_t portion = little;                       // how much of ROOM the kernel may fill: more while one read follows the other

    Got<const Item *> read(const Key &from) {
        const bool follows = !items.empty() && from > items.back().key && from.object - items.back().key.object < 64;
        portion = std::min(follows || since ? portion * 4 : little, room.size() - head);
        items.clear();
        at = 0;
        asked = from;
        for (;;) {
            if (deadline.over()) return std::unexpected(ETIMEDOUT);
            Question ask;
            ask.key.tree_id = tree;
            ask.key.min_objectid = from.object, ask.key.min_type = from.type, ask.key.min_offset = from.offset;
            ask.key.max_objectid = ask.key.max_offset = ask.key.max_transid = UINT64_MAX;
            ask.key.max_type = UINT8_MAX;
            ask.key.min_transid = since;
            ask.key.nr_items = UINT32_MAX;
            ask.size = portion * sizeof(std::uint64_t);
            std::ranges::copy(std::bit_cast<std::array<std::uint64_t, head>>(ask), room.begin());
            if (!::ioctl(folder, BTRFS_IOC_TREE_SEARCH_V2, room.data())) break;
            if (errno == EINTR) continue;
            if (errno != EOVERFLOW || room.size() > 1U << 17U) return std::unexpected(errno);
            portion = portion * 2;                      // one item alone is larger
            room.resize(std::max(room.size(), head + portion));
        }
        std::array<std::uint64_t, head> said{};
        std::ranges::copy(std::span(room).first(head), said.begin());
        if (!items_in(std::as_bytes(std::span(room).subspan(head)), std::bit_cast<Question>(said).key.nr_items, items)) return std::unexpected(EUCLEAN);
        return items.empty() ? nullptr : &items.front();
    }
public:
    // SINCE: only what stands in blocks written then or later.
    Reader(const Fd &on, std::uint64_t which, const Deadline &until, std::size_t bytes = 1U << 15U, std::uint64_t from = 0)
        : folder(on.get()), tree(which), since(from), deadline(until), room(head + bytes / sizeof(std::uint64_t)) {}
    // The first item at KEY or behind it; none at the end. What the last call brought is looked through first.
    Got<const Item *> seek(const Key &key) {
        if (items.empty() || key < asked || key > items.back().key) return read(key);
        at = static_cast<std::size_t>(std::ranges::lower_bound(items, key, {}, &Item::key) - items.begin());
        return &items.at(at);
    }
    Got<const Item *> next() {
        if (items.empty()) return nullptr;
        if (++at < items.size()) return &items.at(at);
        const auto key = items.back().key.after();
        return key ? read(*key) : nullptr;
    }
    // Every item from one key to another. SEEN says false to stop.
    Got<bool> each(const Key &from, const Key &to, const std::function<bool(const Item &)> &seen) {
        for (auto item = seek(from);; item = next()) {
            if (!item) return std::unexpected(item.error());
            if (!*item || (*item)->key > to) return true;
            if (!seen(**item)) return false;
        }
    }
};

}
