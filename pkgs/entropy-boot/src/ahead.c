/* Author: etonedemid
 * What the start reads, read ahead of it. A desktop opens thousands of files one after the other, each waiting for the disk;
 * asked for all at once, the same disk delivers them in a fraction of the time.
 *
 *   entropy-ahead learn LIST [SECONDS]    from now on remember every file that is opened, and which parts of it were read;
 *                                         write the list when the desktop has been up for a moment
 *   entropy-ahead LIST                    ask for everything on the list, most urgent first, and return
 *
 * A line of the list: FIRST:LAST[,FIRST:LAST...] PATH, in pages. A file that changed is simply read a little wrong. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fanotify.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <time.h>
#include <unistd.h>

#define PAGE 4096L
#define MOST 40000          /* files */
#define THREADS 32          /* opening waits for the disk too, so many hands */
#define GAP 24              /* pages: a smaller hole is read along */
#define GIANT (256L << 20)  /* bytes: larger than any program or library of a desktop */

static double now(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

/* ---- learning ---- */
struct seen { dev_t dev; ino_t ino; char *path; };
static struct seen *seen; static int n_seen; static int *slot; enum { SLOTS = 1 << 17 };
static bool skipped(const char *p) {
	static const char *const no[] = { "/proc/", "/sys/", "/dev/", "/run/", "/tmp/", "/var/log/", "/var/tmp/", "/var/lib/entropy/ahead", "/var/lib/systemd/", "/boot/", "/efi/", "/var/cache/pacman/pkg/" };
	for (size_t i = 0; i < sizeof no / sizeof *no; i++) if (!strncmp(p, no[i], strlen(no[i]))) return true;
	return *p != '/' || strchr(p, '\n') || strstr(p, " (deleted)");
}
static void remember(int fd) {
	struct stat st; if (fstat(fd, &st) || !S_ISREG(st.st_mode) || !st.st_size || st.st_nlink == 0 || n_seen >= MOST) return;
	uint32_t h = (uint32_t)((st.st_ino * 2654435761u) ^ (st.st_dev * 40503u)) & (SLOTS - 1);
	for (; slot[h] >= 0; h = (h + 1) & (SLOTS - 1)) if (seen[slot[h]].ino == st.st_ino && seen[slot[h]].dev == st.st_dev) return;
	char l[64], p[4096]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); ssize_t n = readlink(l, p, sizeof p - 1); if (n <= 0) return;
	p[n] = 0; slot[h] = n_seen; seen[n_seen++] = (struct seen){ st.st_dev, st.st_ino, skipped(p) ? NULL : strdup(p) };
}
/* The parts of a file that are in memory now. */
static long parts(int fd, off_t size, FILE *out, const char *path) {
	long pages = (size + PAGE - 1) / PAGE, total = 0; if (size > (off_t)1 << 30) return 0;
	void *m = mmap(NULL, (size_t)size, PROT_READ, MAP_SHARED, fd, 0); if (m == MAP_FAILED) return 0;
	unsigned char *in = malloc((size_t)pages); long from = -1, last = -1; bool any = false;
	if (in && !mincore(m, (size_t)size, in)) for (long i = 0; i <= pages; i++) {
		if (i < pages && in[i] & 1) { if (from < 0) from = i; last = i; continue; }
		if (from >= 0 && (i == pages || i - last > GAP)) { fprintf(out, "%s%ld:%ld", any ? "," : "", from, last); any = true; total += last - from + 1; from = -1; }
	}
	free(in); munmap(m, (size_t)size); if (any) fprintf(out, " %s\n", path);
	return total;
}
static bool arrived(void) { glob_t g; bool yes = !glob("/run/user/*/hypr/*/arrived", GLOB_NOSORT, NULL, &g); globfree(&g); return yes; }
/* btrfs reads megabytes around every byte that is asked for; while learning, only what is really wanted should end up in memory. */
static void read_around(const char *kb) {
	static char was[8][32]; glob_t g; if (glob("/sys/class/bdi/btrfs-*/read_ahead_kb", 0, NULL, &g)) return;
	for (size_t i = 0; i < g.gl_pathc && i < 8; i++) {
		int fd = open(g.gl_pathv[i], O_RDWR | O_CLOEXEC); if (fd < 0) continue;
		const char *to = kb ? read(fd, was[i], sizeof *was - 1) > 0 ? kb : NULL : *was[i] ? was[i] : NULL;
		if (to && pwrite(fd, to, strlen(to), 0) < 0) perror(g.gl_pathv[i]);
		close(fd);
	}
	globfree(&g);
}
static int learn(const char *list, double most) {
	seen = calloc(MOST, sizeof *seen); slot = malloc(SLOTS * sizeof *slot); if (!seen || !slot) return 1;
	memset(slot, 0xff, SLOTS * sizeof *slot);
	int fan = fanotify_init(FAN_CLASS_NOTIF | FAN_CLOEXEC | FAN_NONBLOCK | FAN_UNLIMITED_QUEUE, O_RDONLY | O_LARGEFILE | O_NOATIME | O_CLOEXEC);
	if (fan < 0 || fanotify_mark(fan, FAN_MARK_ADD | FAN_MARK_FILESYSTEM, FAN_OPEN, AT_FDCWD, "/")) { perror("entropy-ahead: fanotify"); return 1; }
	read_around("64"); setpriority(PRIO_PROCESS, 0, -5); double t0 = now(), there = 0; static char buf[1 << 18] __attribute__((aligned(8))); pid_t me = getpid();
	for (;;) {
		double t = now(); if (!there && arrived()) there = t;
		if (t - t0 > most || (there && t - there > 6)) break;
		struct pollfd p = { fan, POLLIN, 0 }; if (poll(&p, 1, 250) <= 0) continue;
		ssize_t n = read(fan, buf, sizeof buf);
		for (struct fanotify_event_metadata *e = (void *)buf; n > 0 && FAN_EVENT_OK(e, n); e = FAN_EVENT_NEXT(e, n)) if (e->fd >= 0) { if (e->pid != me) remember(e->fd); close(e->fd); }
	}
	close(fan); read_around(NULL); setpriority(PRIO_PROCESS, 0, 10); if (!there) return 0;      /* no desktop came: nothing worth remembering */
	char tmp[4200]; snprintf(tmp, sizeof tmp, "%s.new", list); FILE *f = fopen(tmp, "we"); if (!f) { perror(tmp); return 1; }
	long total = 0; int files = 0;
	/* In the order they were opened, but the giants last: a service that loads a model must not hold up a desktop's worth of small files. */
	for (int giants = 0; giants < 2; giants++) for (int i = 0; i < n_seen; i++) {
		if (!seen[i].path) continue;
		int fd = open(seen[i].path, O_RDONLY | O_NOATIME | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK); struct stat st; if (fd < 0) continue;
		if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size && (st.st_size > GIANT) == giants) { long k = parts(fd, st.st_size, f, seen[i].path); total += k; files += k > 0; }
		close(fd);
	}
	if (fflush(f) || fsync(fileno(f)) || fclose(f) || rename(tmp, list)) { perror(list); return 1; }
	printf("%d files, %ld MiB, of %d opened in %.1f s\n", files, total * PAGE >> 20, n_seen, now() - t0); return 0;
}

/* ---- asking ---- */
static char **line; static int lines; static atomic_int next; static atomic_long left;
static void *hand(void *none) {
	(void)none; int i;
	while ((i = atomic_fetch_add(&next, 1)) < lines) {
		char *p = strchr(line[i], ' '); if (!p) continue;
		*p++ = 0; int fd = open(p, O_RDONLY | O_NOATIME | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY); if (fd < 0) continue;
		for (char *r = line[i]; *r;) {
			long a = strtol(r, &r, 10), b = a; if (*r == ':') b = strtol(r + 1, &r, 10);
			if (atomic_fetch_sub(&left, b - a + 1) <= 0) { atomic_store(&next, lines); break; }
			for (; a <= b; a += 512) readahead(fd, a * PAGE, (size_t)((b - a + 1 < 512 ? b - a + 1 : 512) * PAGE));
			if (*r == ',') r++; else break;
		}
		close(fd);
	}
	return NULL;
}
static int ahead(const char *list) {
	int fd = open(list, O_RDONLY | O_CLOEXEC); struct stat st; if (fd < 0 || fstat(fd, &st) || !st.st_size || st.st_size > 32 << 20) return 0;
	char *all = malloc((size_t)st.st_size + 1); ssize_t n = all ? read(fd, all, (size_t)st.st_size) : 0; close(fd); if (n <= 0) return 0;
	all[n] = 0; line = malloc(sizeof *line * MOST); if (!line) return 0;
	for (char *p = all, *e; lines < MOST && (e = strchr(p, '\n')); p = e + 1) { *e = 0; line[lines++] = p; }
	struct sysinfo s; long most = 1 << 18; if (!sysinfo(&s)) most = (long)((s.freeram + s.bufferram) / PAGE * s.mem_unit / 2);      /* never more than half of what is free */
	atomic_store(&left, most); double t0 = now(); pthread_t t[THREADS]; int k = 0; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 64 << 10);
	while (k < THREADS && !pthread_create(&t[k], &a, hand, NULL)) k++;
	if (!k) hand(NULL);
	for (int i = 0; i < k; i++) pthread_join(t[i], NULL);
	printf("%d files asked for in %.0f ms\n", lines, (now() - t0) * 1000); return 0;
}
int main(int argc, char **argv) {
	signal(SIGPIPE, SIG_IGN);
	if (argc > 2 && !strcmp(argv[1], "learn")) return learn(argv[2], argc > 3 ? atof(argv[3]) : 60);
	if (argc == 2) return ahead(argv[1]);
	fprintf(stderr, "usage: entropy-ahead learn LIST [SECONDS] | LIST\n"); return 2;
}
