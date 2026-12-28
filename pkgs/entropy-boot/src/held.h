/* A key held or tapped during the start.
 *
 * A USB keyboard only speaks of changes, so a key that went down before the kernel had its driver may never become an
 * event. `entropy-console keys` runs from the first moment of the start and asks every keyboard which keys are down
 * right now, with the keyboard's own description of its answer. Some keyboards refuse to say. For them it also counts
 * taps, as people do who know the key for the firmware's settings. It leaves a note for `hold`. A key counts once it has
 * been down for a third of a second, or at its third tap, so one stray press opens nothing. */
#include <linux/hidraw.h>

#define NOTED "/run/entropy/held"        /* a key was held */
#define MAYBE "/run/entropy/maybe"       /* a key was seen, too short to tell yet; `hold` waits a moment then */
#define ASKED "/run/entropy/asked"       /* `hold` has looked; nobody needs to watch any more */
#define WATCH_S 15

static bool opens_menu(unsigned usage) { return usage == 0x2c || usage == 0x29 || usage == 0xe1 || usage == 0xe5; }      /* Space, Esc, both Shifts */

struct keys_field { uint8_t id; uint16_t at, bits, n; unsigned first; bool list; int low; };      /* where a report has its keys */
struct keyboard { struct keys_field f[24]; int n; uint16_t bytes[256]; };

/* The parts of a HID description that say where the keys are. False for a device without any of ours. */
static bool hid_read(const uint8_t *d, size_t size, struct keyboard *k) {
	struct { unsigned page, bits, count, id; int low, high; } g = { 0 }, kept[4]; int depth = 0; unsigned usage[64], first = 0, last = 0; int nu = 0; bool any = false;
	static uint32_t at[256]; memset(at, 0, sizeof at); memset(k, 0, sizeof *k);
	for (size_t i = 0; i < size;) {
		unsigned b = d[i++], len = (b & 3) == 3 ? 4 : b & 3; uint32_t v = 0; if (b == 0xfe) { i += i < size ? (size_t)d[i] + 2 : 1; continue; }
		if (i + len > size) break;
		for (unsigned x = 0; x < len; x++) v |= (uint32_t)d[i + x] << (8 * x);
		int s = len == 1 ? (int8_t)v : len == 2 ? (int16_t)v : (int)v; i += len;
		switch (b & 0xfc) {
		case 0x04: g.page = v; break;            case 0x14: g.low = s; break;     case 0x24: g.high = s; break;
		case 0x74: g.bits = v; break;            case 0x84: g.id = v & 255; break; case 0x94: g.count = v; break;
		case 0xa4: if (depth < 4) kept[depth++] = g; break;
		case 0xb4: if (depth) g = kept[--depth]; break;
		case 0x08: if (nu < 64) usage[nu++] = v; break;
		case 0x18: first = v; break;             case 0x28: last = v; break;
		case 0x80:
			if ((g.page == 7 || last >> 16 == 7 || (nu && usage[0] >> 16 == 7)) && !(v & 1) && g.bits && g.bits <= 32 && g.count && k->n < 24 && (last || nu)) {
				bool list = !(v & 2), row = true; for (int x = 1; x < nu; x++) row &= usage[x] == usage[0] + (unsigned)x;
				if (!list && !row) { at[g.id] += g.bits * g.count; nu = 0; first = last = 0; break; }      /* keys in no order: too rare to follow */
				struct keys_field f = { (uint8_t)g.id, (uint16_t)at[g.id], (uint16_t)g.bits, (uint16_t)g.count, (nu ? usage[0] : first) & 0xffff, list, g.low };
				k->f[k->n++] = f; any = true;
			}
			at[g.id] += g.bits * g.count; nu = 0; first = last = 0; break;
		case 0x90: case 0xa0: case 0xb0: case 0xc0: nu = 0; first = last = 0; break;
		}
	}
	for (int i = 0; i < 256; i++) k->bytes[i] = (uint16_t)((at[i] + 7) / 8);
	return any;
}
static unsigned bits_at(const uint8_t *r, size_t len, unsigned at, unsigned n) {
	unsigned v = 0; for (unsigned i = 0; i < n; i++) { unsigned b = at + i; if (b / 8 < len && r[b / 8] >> (b % 8) & 1) v |= 1u << i; } return v;
}
/* Whether a report (without its number) has one of our keys down. */
static bool hid_down(const struct keyboard *k, unsigned id, const uint8_t *r, size_t len) {
	for (int i = 0; i < k->n; i++) {
		const struct keys_field *f = &k->f[i]; if (f->id != id) continue;
		for (unsigned x = 0; x < f->n; x++) {
			unsigned v = bits_at(r, len, f->at + x * f->bits, f->bits);
			if (f->list ? v && opens_menu(f->first + v - (unsigned)f->low) : v && opens_menu(f->first + x)) return true;
		}
	}
	return false;
}
/* Asks the device: 1 a key of ours is down, 0 none, -1 it does not answer. */
static int hid_ask(int fd, const struct keyboard *k) {
	bool asked[256] = { 0 }, down = false;
	for (int i = 0; i < k->n; i++) {
		unsigned id = k->f[i].id; if (asked[id]) continue;
		uint8_t r[1 + 255] = { (uint8_t)id }; size_t want = 1u + k->bytes[id]; if (want > sizeof r) want = sizeof r;
		asked[id] = true; int n = ioctl(fd, HIDIOCGINPUT(want), r); if (n < 2) return -1;
		down |= hid_down(k, id, r + 1, (size_t)n - 1);
	}
	return down;
}
static bool hid_open(int fd, struct keyboard *k) {
	static struct hidraw_report_descriptor d; int size = 0;
	if (ioctl(fd, HIDIOCGRDESCSIZE, &size) < 0 || size <= 0 || size > HID_MAX_DESCRIPTOR_SIZE) return false;
	d.size = (uint32_t)size; return ioctl(fd, HIDIOCGRDESC, &d) >= 0 && hid_read(d.value, (size_t)size, k);
}
static void note_key(const char *path) { mkdir("/run/entropy", 0755); int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (fd >= 0) close(fd); }

/* As key_held, forty times a second: every keyboard is opened once and stays open, for `hold` too, which then closes it at once.
 * A number that another device has by now, a keyboard that came back for one, is a file of its own. */
static bool key_seen(void) {
	static struct { int fd; ino_t file; } kept[256]; bool held = false; DIR *d = opendir("/dev/input"); struct dirent *e;
	while (d && (e = readdir(d))) {
		unsigned n; if (sscanf(e->d_name, "event%u", &n) != 1 || n >= 256 || kept[n].file == e->d_ino) continue;
		if (kept[n].fd > 0) close(kept[n].fd);
		kept[n].fd = 0; if (!has_ours(e->d_name)) { kept[n].file = e->d_ino; continue; }
		int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd > 0) kept[n].fd = fd, kept[n].file = e->d_ino;
	}
	if (d) closedir(d);
	for (int n = 0; n < 256; n++) if (kept[n].fd > 0) { int down = down_on(kept[n].fd); if (down < 0) { close(kept[n].fd); kept[n].fd = 0; } held |= down > 0; }
	return held;
}

static int keys_watch(void) {
	bool met[64] = { 0 }; int seen = 0, taps = 0;
	for (int i = 0; i < WATCH_S * 40 && access(ASKED, F_OK) && access(NOTED, F_OK); i++) {
		for (int h = 0; h < 64; h++) {      /* one process a keyboard: one that never answers holds up nobody */
			char p[32]; snprintf(p, sizeof p, "/dev/hidraw%d", h); if (met[h] || access(p, F_OK)) continue;
			met[h] = true; if (fork()) continue;
			struct keyboard k; int fd = open(p, O_RDWR | O_CLOEXEC), down = 0, n = 0; if (fd < 0 || !hid_open(fd, &k)) _exit(0);
			for (int t = 0; t < WATCH_S * 10 && access(ASKED, F_OK) && (down = hid_ask(fd, &k)) >= 0; t++) { n = down ? n + 1 : 0; if (n == 1) note_key(MAYBE); if (n == 4) { note_key(NOTED); break; } usleep(100000); }
			_exit(0);
		}
		seen = key_seen() ? seen + 1 : 0; if (seen == 1) { taps++; note_key(MAYBE); }
		if (seen == 14 || taps == 3) note_key(NOTED);
		while (waitpid(-1, NULL, WNOHANG) > 0) ;
		usleep(25000);
	}
	return 0;
}
