/* Author: etonedemid
 * Entropy's first stage: the program the kernel starts. It finds the disk the system is on, mounts it and what belongs to it,
 * sets the graphics driver and the reading ahead going, and hands over to systemd, all in a few hundredths of a second.
 *
 * The usual first stage is a small system of its own, with systemd, a device manager and half the drivers in a 30 MB archive.
 * The firmware has to read it, the kernel unpacks it, it starts, looks at every device and is taken down again, and a single
 * slow device holds all of it up. This one knows one case, btrfs named by root=UUID= on NVMe, SATA, USB or virtio, and does
 * only what that takes. entropy-uki builds the usual one for every other case, and for the long-term image.
 *
 * If it cannot go on, it says why and has the firmware start the long-term image next. */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <linux/btrfs.h>
#include <linux/module.h>
#include <linux/netlink.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define NEW "/sysroot"
#define SYSTEMD "/usr/lib/systemd/systemd"
#define AHEAD "/var/lib/entropy/ahead"
#define SPARE "Entropy (long-term kernel)"      /* as entropy-uki names it on the firmware's list */

static char words[8192];      /* the kernel line */
static int console = 1, kmsg = -1;

static double now(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static size_t slurp(const char *path, char *to, size_t cap) {
	int fd = open(path, O_RDONLY | O_CLOEXEC); size_t n = 0; ssize_t k; if (fd < 0) { *to = 0; return 0; }
	while (n < cap - 1 && (k = read(fd, to + n, cap - 1 - n)) > 0) n += (size_t)k;
	close(fd); to[n] = 0; return n;
}
/* A line in the start-up log, in systemd's own shape. */
__attribute__((format(printf, 1, 2))) static void ok(const char *format, ...) {
	char t[512]; va_list a; va_start(a, format); vsnprintf(t, sizeof t, format, a); va_end(a); dprintf(console, "[\033[0;32m  OK  \033[0m] %s.\n", t);
}
/* A line for the journal only, stamped by the kernel's own clock. */
__attribute__((format(printf, 1, 2))) static void note(const char *format, ...) {
	char t[512]; va_list a; va_start(a, format); int n = snprintf(t, sizeof t, "<6>entropy-first: "); vsnprintf(t + n, sizeof t - (size_t)n, format, a); va_end(a);
	if (kmsg >= 0) dprintf(kmsg, "%s\n", t);
}

/* The value of NAME= on the kernel line, the last one if it is there more than once. */
static bool word(const char *name, char *to, size_t cap) {
	size_t n = strlen(name); bool any = false;
	for (const char *p = words; *p;) {
		while (isspace((unsigned char)*p)) p++;
		const char *e = p; bool q = false; while (*e && (q || !isspace((unsigned char)*e))) { if (*e == '"') q = !q; e++; }
		if (!strncmp(p, name, n) && p[n] == '=') { snprintf(to, cap, "%.*s", (int)(e - p - (long)n - 1), p + n + 1); any = true; }
		p = e;
	}
	return any;
}
static bool flag(const char *name) {
	size_t n = strlen(name); for (const char *p = words; (p = strstr(p, name)); p += n) if ((p == words || isspace((unsigned char)p[-1])) && (!p[n] || isspace((unsigned char)p[n]))) return true;
	return false;
}

/* ---- when it goes wrong ---- */

/* Have the firmware start the entry of that name next, once. */
static bool start_next(const char *name) {
	static const char guid[] = "-8be4df61-93ca-11d2-aa0d-00e098032b8c"; bool done = false;
	mkdir("/vars", 0700); if (mount("efivarfs", "/vars", "efivarfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL)) return false;
	DIR *d = opendir("/vars"); struct dirent *e;
	while (d && !done && (e = readdir(d))) {
		unsigned id; char tail[64]; unsigned char v[1024]; char p[300], label[128] = "";
		if (sscanf(e->d_name, "Boot%4x%63s", &id, tail) != 2 || strcmp(tail, guid)) continue;
		snprintf(p, sizeof p, "/vars/%s", e->d_name); int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
		ssize_t n = read(fd, v, sizeof v); close(fd);
		for (ssize_t i = 10, k = 0; i + 1 < n && k < 127 && (v[i] || v[i + 1]); i += 2) label[k++] = v[i + 1] ? '?' : (char)v[i], label[k] = 0;
		if (strcmp(label, name)) continue;
		unsigned char next[6] = { 7, 0, 0, 0, (unsigned char)id, (unsigned char)(id >> 8) }; snprintf(p, sizeof p, "/vars/BootNext%s", guid);
		fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); done = fd >= 0 && write(fd, next, sizeof next) == sizeof next; if (fd >= 0) close(fd);
	}
	if (d) closedir(d);
	umount("/vars"); return done;
}
__attribute__((noreturn, format(printf, 1, 2))) static void fail(const char *format, ...) {
	char t[512]; va_list a; va_start(a, format); vsnprintf(t, sizeof t, format, a); va_end(a); note("%s", t);
	dprintf(console, "\n\033[0;1;31mEntropy cannot start this way: %s.\033[0m\n", t);
	if (start_next(SPARE)) {
		dprintf(console, "Its long-term kernel starts instead, in five seconds.\n"); sleep(5); sync(); reboot(RB_AUTOBOOT);
	}
	dprintf(console, "Ctrl+Alt+Del starts the computer again. The firmware's own list has the other ways to start.\n");
	for (;;) pause();
}
static void crashed(int sig) { signal(sig, SIG_DFL); fail("the first stage stopped with signal %d", sig); }

/* ---- drivers ---- */

/* /first/modules: a device's pattern and the files it needs, in the order they load, one device a line. */
static char table[1 << 16], *loaded[64]; static int n_loaded;
static void load(char *file) {
	for (int i = 0; i < n_loaded; i++) if (!strcmp(loaded[i], file)) return;
	if (n_loaded < 64) loaded[n_loaded++] = file;
	char p[300], name[128], with[1024] = "", w[256]; snprintf(p, sizeof p, "/first/%s", file); int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return;
	/* The kernel line can carry a module's settings, name.setting=value, with - and _ meaning the same. */
	snprintf(name, sizeof name, "%.*s", (int)strcspn(file, "."), file); size_t n = strlen(name);
	for (const char *s = words; *s;) {
		while (isspace((unsigned char)*s)) s++;
		size_t l = strcspn(s, " \t\n"), i = 0; while (i < n && i < l && (s[i] == name[i] || (strchr("-_", s[i]) && strchr("-_", name[i])))) i++;
		if (i == n && s[n] == '.' && l < sizeof w) { snprintf(w, sizeof w, "%s%.*s", *with ? " " : "", (int)(l - n - 1), s + n + 1); strncat(with, w, sizeof with - strlen(with) - 1); }
		s += l;
	}
	if (syscall(SYS_finit_module, fd, with, strstr(file, ".zst") ? MODULE_INIT_COMPRESSED_FILE : 0) && errno != EEXIST) note("%s does not load: %s", file, strerror(errno));
	close(fd);
}
static void driver_for(const char *device) {
	for (char *l = table; *l; l += strlen(l) + 1) {
		char pattern[512], *files = strchr(l, ' '); if (!files) continue;
		snprintf(pattern, sizeof pattern, "%.*s", (int)(files - l), l); if (fnmatch(pattern, device, 0)) continue;
		char *all = strdup(files + 1), *save = NULL; for (char *f = all ? strtok_r(all, " ", &save) : NULL; f; f = strtok_r(NULL, " ", &save)) load(f);
	}
}
static void drivers(const char *bus) {
	char p[600], m[512]; snprintf(p, sizeof p, "/sys/bus/%s/devices", bus); DIR *d = opendir(p); struct dirent *e;
	while (d && (e = readdir(d))) {
		if (*e->d_name == '.') continue;
		snprintf(p, sizeof p, "/sys/bus/%s/devices/%s/modalias", bus, e->d_name); if (slurp(p, m, sizeof m)) { m[strcspn(m, "\n")] = 0; driver_for(m); }
	}
	if (d) closedir(d);
}

/* ---- the disk ---- */
static unsigned char want[16]; static char uuid[64], disk[300]; static uint64_t parts, need; static char *known[256]; static int n_known;

static void look(const char *name) {      /* is this block device a part of our file system? */
	for (int i = 0; i < n_known; i++) if (!strcmp(known[i], name)) return;
	static const char *const never[] = { "loop", "ram", "zram", "sr", "fd", "nbd" };
	for (size_t i = 0; i < sizeof never / sizeof *never; i++) if (!strncmp(name, never[i], strlen(never[i])) && isdigit((unsigned char)name[strlen(never[i])])) return;
	char p[300]; snprintf(p, sizeof p, "/dev/%s", name); int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return;      /* not there yet: the next look finds it */
	unsigned char *super = aligned_alloc(4096, 4096); bool ours = super && pread(fd, super, 4096, 65536) == 4096 && !memcmp(super + 64, "_BHRfS_M", 8) && !memcmp(super + 32, want, 16);
	close(fd); if (n_known < 256) known[n_known++] = strdup(name);
	if (ours) {
		struct btrfs_ioctl_vol_args a = { 0 }; snprintf(a.name, sizeof a.name, "%s", p); int c = open("/dev/btrfs-control", O_RDWR | O_CLOEXEC);
		if (c < 0 || ioctl(c, BTRFS_IOC_SCAN_DEV, &a)) note("%s is not taken: %s", p, strerror(errno));
		if (c >= 0) close(c);
		memcpy(&need, super + 136, 8); parts++; snprintf(disk, sizeof disk, "%s", p); note("%s is part %llu of %llu", p, (unsigned long long)parts, (unsigned long long)need);
	}
	free(super);
}
static bool complete(void) { return parts && parts >= need; }
static void look_around(void) {
	DIR *d = opendir("/sys/class/block"); struct dirent *e; while (d && !complete() && (e = readdir(d))) if (*e->d_name != '.') look(e->d_name);
	if (d) closedir(d);
}
static bool uuid_of(const char *text, unsigned char to[16]) {
	int n = 0; for (; *text && n < 32; text++) { if (*text == '-') continue; if (!isxdigit((unsigned char)*text)) return false; int v = isdigit((unsigned char)*text) ? *text - '0' : tolower((unsigned char)*text) - 'a' + 10; to[n / 2] = (unsigned char)(n & 1 ? to[n / 2] | v : v << 4); n++; }
	return n == 32 && !*text;
}

/* ---- mounting ---- */

/* Take a mount's options apart: what the kernel wants as flags, and what the file system wants to read itself. */
static bool options(const char *all, unsigned long *flags, char *rest, size_t cap) {
	static const struct { const char *word; unsigned long on, off; } known_words[] = { { "defaults", 0, 0 }, { "auto", 0, 0 }, { "nofail", 0, 0 }, { "user", 0, 0 }, { "nouser", 0, 0 },
		{ "ro", MS_RDONLY, 0 }, { "rw", 0, MS_RDONLY }, { "nosuid", MS_NOSUID, 0 }, { "suid", 0, MS_NOSUID }, { "nodev", MS_NODEV, 0 }, { "dev", 0, MS_NODEV }, { "noexec", MS_NOEXEC, 0 }, { "exec", 0, MS_NOEXEC },
		{ "sync", MS_SYNCHRONOUS, 0 }, { "async", 0, MS_SYNCHRONOUS }, { "dirsync", MS_DIRSYNC, 0 }, { "noatime", MS_NOATIME, MS_RELATIME }, { "atime", 0, MS_NOATIME }, { "nodiratime", MS_NODIRATIME, 0 },
		{ "relatime", MS_RELATIME, MS_NOATIME }, { "strictatime", MS_STRICTATIME, MS_NOATIME | MS_RELATIME }, { "lazytime", MS_LAZYTIME, 0 } };
	char *copy = strdup(all), *save = NULL; bool wanted = true; *rest = 0; if (!copy) return false;
	for (char *w = strtok_r(copy, ",", &save); w; w = strtok_r(NULL, ",", &save)) {
		if (!strcmp(w, "noauto") || !strcmp(w, "x-systemd.automount") || !strcmp(w, "_netdev")) { wanted = false; continue; }
		if (!strncmp(w, "x-", 2) || !strncmp(w, "comment=", 8)) continue;
		size_t i = 0, n = sizeof known_words / sizeof *known_words; while (i < n && strcmp(w, known_words[i].word)) i++;
		if (i < n) { *flags = (*flags & ~known_words[i].off) | known_words[i].on; continue; }
		if (*rest) strncat(rest, ",", cap - strlen(rest) - 1);
		strncat(rest, w, cap - strlen(rest) - 1);
	}
	free(copy); return wanted;
}
static void unescape(char *s) {      /* fstab writes a space as \040 */
	char *o = s; for (; *s; s++) if (*s == '\\' && s[1] >= '0' && s[1] <= '3' && isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3])) { *o++ = (char)((s[1] - '0') << 6 | (s[2] - '0') << 3 | (s[3] - '0')); s += 3; } else *o++ = *s;
	*o = 0;
}
/* Whatever else /etc/fstab puts on the same file system: /home, /var/log and so on. Done here, nothing later has to wait for a device to be announced. */
static void the_rest(void) {
	static char t[1 << 15]; slurp("/etc/fstab", t, sizeof t); char *save = NULL;
	for (char *l = strtok_r(t, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
		char what[300], where[300], type[32], how[1024], rest[1024]; unsigned long flags = 0;
		if (sscanf(l, " %299s %299s %31s %1023s", what, where, type, how) != 4 || *what == '#' || strcmp(type, "btrfs") || *where != '/' || !where[1]) continue;
		const char *id = !strncmp(what, "UUID=", 5) ? what + 5 : !strncmp(what, "/dev/disk/by-uuid/", 18) ? what + 18 : ""; if (strcasecmp(id, uuid)) continue;
		unescape(where); if (!options(how, &flags, rest, sizeof rest)) continue;
		mkdir(where, 0755); if (mount(disk, where, "btrfs", flags, rest)) note("%s does not mount: %s", where, strerror(errno)); else ok("Mounted \033[0;1;39m%s\033[0m", where);
	}
}

/* Something that goes on beside the system's start. */
static bool beside(char *const what[]) {
	if (access(what[0], X_OK)) return false;
	pid_t p = fork(); if (p) return p > 0;
	setsid(); int n = open("/dev/null", O_RDWR); if (n >= 0) { dup2(n, 0); dup2(n, 1); dup2(kmsg >= 0 ? kmsg : n, 2); }
	setenv("PATH", "/usr/bin", 1); execv(what[0], what); _exit(127);
}

int main(int argc, char **argv) {
	(void)argc; double began = now(); umask(0);
	mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID | MS_STRICTATIME, "mode=0755");
	mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL); mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
	mount("tmpfs", "/run", "tmpfs", MS_NOSUID | MS_NODEV | MS_STRICTATIME, "mode=0755,size=20%,nr_inodes=800k");
	int c = open("/dev/console", O_RDWR | O_NOCTTY | O_CLOEXEC); if (c >= 0) console = c;
	for (int i = 0; i < 3; i++) if (fcntl(i, F_GETFD) < 0) dup2(console, i);
	kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC); umask(022);
	for (int s = 0; s < 5; s++) signal((int[]){ SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT }[s], crashed);
	slurp("/proc/cmdline", words, sizeof words); note("began");

	char root[300] = "", type[32] = "btrfs", how[1024] = "", rest[1024], init[300] = SYSTEMD; word("root", root, sizeof root); word("rootfstype", type, sizeof type); word("rootflags", how, sizeof how); word("init", init, sizeof init);
	snprintf(uuid, sizeof uuid, "%s", !strncmp(root, "UUID=", 5) ? root + 5 : "");
	if (!uuid_of(uuid, want) || strcmp(type, "btrfs")) fail("the kernel line names no btrfs file system it knows (root=%s)", root);

	/* Listen before looking: a disk that appears in between is announced. */
	int news = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT); struct sockaddr_nl from = { .nl_family = AF_NETLINK, .nl_groups = 1 };
	if (news >= 0 && bind(news, (struct sockaddr *)&from, sizeof from)) { close(news); news = -1; }
	size_t n = slurp("/first/modules", table, sizeof table - 1); for (size_t i = 0; i < n; i++) if (table[i] == '\n') table[i] = 0;
	drivers("pci"); drivers("usb"); look_around();
	bool said = false;
	while (!complete()) {
		double t = now() - began; if (t > 20) fail("the disk with the system does not show up%s", parts ? ", only a part of it does" : "");
		if (t > 3 && !said) { dprintf(console, "         Waiting for the disk with the system...\n"); said = true; }
		struct pollfd p = { news, POLLIN, 0 }; char m[8192]; ssize_t k; poll(&p, news >= 0, 20);
		while (news >= 0 && (k = recv(news, m, sizeof m - 1, 0)) > 0) { m[k] = 0; for (char *s = m; s < m + k; s += strlen(s) + 1) if (!strncmp(s, "MODALIAS=", 9)) driver_for(s + 9); }
		look_around();
	}
	if (news >= 0) close(news);
	ok("Found \033[0;1;39m%s\033[0m", disk);

	unsigned long flags = flag("ro") && !flag("rw") ? MS_RDONLY : 0; options(how, &flags, rest, sizeof rest);
	if (mount(disk, NEW, "btrfs", flags, rest)) fail("%s does not mount (%s): %s", disk, rest, strerror(errno));
	char p[600]; snprintf(p, sizeof p, NEW "%s", init); struct stat st; if (lstat(p, &st)) fail("there is no system on %s (%s): %s is missing", disk, rest, init);
	static const char *const carry[] = { "/dev", "/proc", "/sys", "/run" };
	for (int i = 0; i < 4; i++) { snprintf(p, sizeof p, NEW "%s", carry[i]); mkdir(p, 0755); if (mount(carry[i], p, NULL, MS_MOVE, NULL)) fail("%s does not move over: %s", carry[i], strerror(errno)); }
	if (chdir(NEW) || mount(".", "/", NULL, MS_MOVE, NULL) || chroot(".") || chdir("/")) fail("the system does not take over: %s", strerror(errno));
	ok("Mounted \033[0;1;39m/\033[0m"); the_rest(); note("mounted, %.0f ms after it began", (now() - began) * 1000);

	/* systemd writes its lines itself, and a driver keeps the console to itself while its card starts: the relay takes them meanwhile. */
	if (!beside((char *[]){ "/usr/lib/entropy/boot/entropy-relay", "/usr/lib/entropy/boot/gpu", NULL })) beside((char *[]){ "/usr/lib/entropy/boot/gpu", NULL });
	/* The list of what a start reads. Without one, or after packages changed, this start is watched and the list written anew. */
	struct stat list, packages; bool known_list = !stat(AHEAD, &list); beside((char *[]){ "/usr/lib/entropy/boot/entropy-ahead", AHEAD, NULL });
	if (!known_list || (!stat("/var/lib/pacman/local", &packages) && packages.st_mtime > list.st_mtime)) beside((char *[]){ "/usr/lib/entropy/boot/entropy-ahead", "learn", AHEAD, "120", NULL });
	for (int s = 0; s < 5; s++) signal((int[]){ SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT }[s], SIG_DFL);
	argv[0] = "/sbin/init"; execv(init, argv); fail("%s does not start: %s", init, strerror(errno));
}
