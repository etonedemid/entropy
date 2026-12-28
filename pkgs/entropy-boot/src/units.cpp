// Author: etonedemid
// Loaded into quickshell by entropy-launch-shell: answers Qt's question "is there a compiled form of this file?" from the file
// that entropy-units made. Quickshell gives its files addresses of its own (qs:), and for those Qt keeps no compiled forms.
// Whatever is wrong with that file, the shell has to start: then Qt compiles its files itself, as it would without this.
#include "units.h"
#include <QtCore/qurl.h>
#include <QtQml/qqmlprivate.h>
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <fcntl.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
constexpr std::string_view qt_magic = "qv4cdata";      // how every compiled form begins, whatever the Qt
constexpr uint64_t least = 128, most = 256u << 20;     // bytes: of one unit (Qt reads that much before it doubts one), and of the file

// A file, mapped for reading as long as this lives.
class Mapping {
	void *at = MAP_FAILED; size_t size = 0;
public:
	explicit Mapping(const char *path) {
		const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd < 0) return;
		struct stat st; if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && uint64_t(st.st_size) <= most) size = size_t(st.st_size);
		if (size) at = mmap(nullptr, size, PROT_READ, MAP_PRIVATE | MAP_POPULATE, fd, 0);
		close(fd);
	}
	Mapping(Mapping &&o) noexcept : at(std::exchange(o.at, MAP_FAILED)), size(o.size) {}
	Mapping &operator=(Mapping &&) = delete;
	~Mapping() { if (at != MAP_FAILED) munmap(at, size); }
	std::span<const std::byte> bytes() const { return at == MAP_FAILED ? std::span<const std::byte>{} : std::span{static_cast<const std::byte *>(at), size}; }
};

// COUNT things of type T that begin AT bytes into ALL, or nothing when they do not lie in there whole.
template <typename T> std::optional<std::span<const T>> part(std::span<const std::byte> all, uint64_t at, uint64_t count) {
	if (at > all.size() || at % alignof(T) || count > (all.size() - at) / sizeof(T)) return std::nullopt;
	return std::span{reinterpret_cast<const T *>(all.subspan(size_t(at)).data()), size_t(count)};
}

class Units {
	Mapping file; std::string_view root, names; std::span<const units_entry> entries; std::vector<QQmlPrivate::CachedQmlUnit> units;
	explicit Units(Mapping f) : file(std::move(f)) {}
	std::string_view name_of(const units_entry &e) const { return names.substr(e.name, e.name_length); }
	bool read() {
		const auto all = file.bytes(); const auto heads = part<units_head>(all, 0, 1); if (!heads) return false;
		const units_head &head = heads->front(); const std::string_view magic{head.magic, sizeof head.magic}, folder{head.root, sizeof head.root}; const size_t end = folder.find('\0');
		if (magic != UNITS_MAGIC || end == folder.npos) return false;
		const auto listed = part<units_entry>(all, sizeof head, head.count); if (!listed) return false;
		const auto letters = part<char>(all, sizeof head + listed->size_bytes(), head.name_bytes); if (!letters) return false;
		root = folder.substr(0, end); entries = *listed; names = {letters->data(), letters->size()}; units.reserve(entries.size());
		for (const units_entry &e : entries) {
			const auto unit = part<char>(all, e.at, e.size);
			if (!unit || unit->size() < least || e.at % 16 || !std::string_view{unit->data(), unit->size()}.starts_with(qt_magic)) return false;
			if (uint64_t(e.name) + e.name_length > names.size()) return false;
			units.push_back({reinterpret_cast<const QV4::CompiledData::Unit *>(unit->data()), nullptr, nullptr});      // Qt keeps its form to itself
		}
		return true;
	}
public:
	static std::optional<Units> open(const char *path) {
		Units u{Mapping{path}}; if (!u.read()) return std::nullopt;
		return u;
	}
	const QQmlPrivate::CachedQmlUnit *find(const QUrl &url) const {
		const QString scheme = url.scheme();
		if (scheme != QLatin1StringView("qs") && scheme != QLatin1StringView("file")) return nullptr;
		const std::string path = url.path().toStdString(); std::string_view name = path;
		if (name.starts_with("@/qs/")) name.remove_prefix(5);
		else if (name.starts_with(root) && name.substr(root.size()).starts_with('/')) name.remove_prefix(root.size() + 1);
		else return nullptr;
		const auto it = std::ranges::lower_bound(entries, name, {}, [this](const units_entry &e) { return name_of(e); });
		if (it == entries.end() || name_of(*it) != name) return nullptr;
		struct stat st; const std::string source = std::string(root) + "/" + std::string(name);
		if (stat(source.c_str(), &st) || st.st_mtime != it->mtime || uint64_t(st.st_size) != it->source) return nullptr;      // changed since: Qt compiles it itself
		return &units.at(size_t(it - entries.begin()));
	}
};
const Units *ours;      // never freed: Qt keeps pointers into it, and may follow one while the program ends

// Qt calls this, and knows nothing of exceptions.
const QQmlPrivate::CachedQmlUnit *lookup(const QUrl &url) noexcept {
	try { return ours ? ours->find(url) : nullptr; } catch (const std::exception &) { return nullptr; }
}

[[gnu::constructor]] void begin() noexcept {
	try {
		const char *path = getenv("ENTROPY_UNITS"); const std::string from = path ? path : "";
		unsetenv("ENTROPY_UNITS"); unsetenv("LD_PRELOAD");      // this is for the shell alone, not for the programs it starts
		if (from.empty()) return;
		if (auto found = Units::open(from.c_str())) ours = std::make_unique<Units>(std::move(*found)).release(); else return;
		QQmlPrivate::RegisterQmlUnitCacheHook hook{0, &lookup};
		QQmlPrivate::qmlregister(QQmlPrivate::QmlUnitCacheHookRegistration, &hook);
	} catch (const std::exception &) { ours = nullptr; }
}
}
