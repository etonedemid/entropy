/* entropy-console: what Entropy does on the text console, before and underneath the desktop.
 *
 *   capture        keep what the start-up log shows, and hold it on screen while the login daemon starts
 *   follow         in the session: carry the log on until the desktop takes the screen (src/cover.c goes on from there)
 *   goodbye        when the computer goes off: the galaxy whirls in, says goodbye and falls into the dark (goodbye.h)
 *   loud           give the console its log back, for shutting down; it stays dark after a goodbye
 *   keys           from the first moment on: notice a key held since before the start (held.h)
 *   hold           count this start, and open the menu if a key is held or the desktop failed to come up twice
 *   menu           go on, an earlier checkpoint, another system, firmware settings, a terminal, off
 *   greet USER     the password prompt, for greetd
 *   text           the terminal it runs on shows text again, and an empty one
 *   rewind         in the rewind start-up image: pick a checkpoint and start it with its own kernel
 *
 * Plain C and the console's own letters: nothing to load, so nothing to wait for. */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/btrfs.h>
#include <linux/input.h>
#include <linux/kexec.h>
#include <linux/reboot.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include "log.h"
#include "mark.h"

#define TRIES "/var/lib/entropy/boot/tries"
#ifndef USERS
#define USERS "/run/user"
#endif
#define BUG_OUT(...) do { fprintf(stderr, "entropy-console: " __VA_ARGS__); fputc('\n', stderr); } while (0)

static size_t slurp(const char *path, void *buf, size_t cap) {
	int fd = open(path, O_RDONLY | O_CLOEXEC); size_t n = 0; ssize_t r;
	if (fd < 0) return 0;
	while (n < cap && (r = read(fd, (char *)buf + n, cap - n)) > 0) n += (size_t)r;
	close(fd); return n;
}
static char *text_file(const char *path, char *buf, size_t cap) { size_t n = slurp(path, buf, cap - 1); buf[n] = 0; return buf; }
static int run(char *const argv[]) {
	pid_t p = fork(); int st = 0;
	if (!p) { execvp(argv[0], argv); _exit(127); }
	return p < 0 || waitpid(p, &st, 0) < 0 ? -1 : WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
/* Adds to the text in OUT. False when it does not fit, and then nothing is added: half a word means something else. */
__attribute__((format(printf, 3, 4))) static bool add(char *out, size_t cap, const char *form, ...) {
	size_t have = strnlen(out, cap); if (have >= cap) return false;
	va_list a; va_start(a, form); int n = vsnprintf(out + have, cap - have, form, a); va_end(a);
	if (n >= 0 && (size_t)n < cap - have) return true;
	out[have] = 0; return false;
}
/* The number a text begins with, or -1 when it begins with none or with a larger one than MOST. */
static long number(const char *s, long most) {
	if (!isdigit((unsigned char)*s)) return -1;
	errno = 0; long v = strtol(s, NULL, 10); return errno || v > most ? -1 : v;
}
static long millis(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
/* What a program says, without a shell in between: at most cap - 1 bytes, for at most MS milliseconds. Whoever takes longer or says
 * more is stopped, and what it said until then counts. */
static char *answer_of(char *const argv[], char *out, size_t cap, int ms) {
	int p[2]; size_t n = 0; long end = millis() + ms, left; *out = 0; if (pipe2(p, O_CLOEXEC)) return out;
	pid_t child = fork(); if (child < 0) { close(p[0]); close(p[1]); return out; }
	if (!child) { int null = open("/dev/null", O_WRONLY | O_CLOEXEC); if (null >= 0) dup2(null, 2); dup2(p[1], 1); execvp(argv[0], argv); _exit(127); }
	close(p[1]);
	while (n + 1 < cap && (left = end - millis()) > 0) {
		struct pollfd w = { p[0], POLLIN, 0 }; int is = poll(&w, 1, (int)left); if (is < 0 && errno == EINTR) continue;
		ssize_t r = is > 0 ? read(p[0], out + n, cap - 1 - n) : 0; if (r <= 0) break;
		n += (size_t)r;
	}
	out[n] = 0; close(p[0]);
	while (!waitpid(child, NULL, WNOHANG)) { if (millis() >= end) { kill(child, SIGKILL); waitpid(child, NULL, 0); break; } usleep(2000); }
	return out;
}
/* A file that belongs to a person, read by root: only a plain one of their own. A link would show them what they may not read,
 * and a pipe would hold this up for good. */
static bool file_of(uid_t who, const char *path, char *buf, size_t cap, time_t *when) {
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC); struct stat st; ssize_t n = -1; *buf = 0; if (fd < 0) return false;
	if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == who) n = read(fd, buf, cap - 1);
	close(fd); if (n < 0) return false;
	buf[n] = 0; *when = st.st_mtime; return true;
}

/* ---- the console ---- */
static struct termios before; static bool raw_mode; static int tty_in = 0, rows = 33, cols = 120;

static void console_restore(void) { if (raw_mode) { tcsetattr(tty_in, TCSANOW, &before); raw_mode = false; } printf("\033[0m\033[?25h"); fflush(stdout); }
/* The graphics driver comes up while a list is already on the screen, and the console is another size from then on. */
static bool resized(void) {
	struct winsize w; if (ioctl(tty_in, TIOCGWINSZ, &w) || !w.ws_row || (w.ws_row == rows && w.ws_col == cols)) return false;
	rows = w.ws_row; cols = w.ws_col; return true;
}
static bool console_open(const char *path) {
	if (path) { int fd = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC); if (fd < 0) return false; tty_in = fd; dup2(fd, 1); }
	struct winsize w; if (!ioctl(tty_in, TIOCGWINSZ, &w) && w.ws_row) { rows = w.ws_row; cols = w.ws_col; }
	if (tcgetattr(tty_in, &before)) return false;
	struct termios t = before; t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | IEXTEN); t.c_iflag &= ~(tcflag_t)(IXON); t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0;
	if (tcsetattr(tty_in, TCSAFLUSH, &t)) return false;
	raw_mode = true; atexit(console_restore); setvbuf(stdout, NULL, _IOFBF, 1 << 16); return true;
}
enum { K_NONE = -1, K_UP = 1000, K_DOWN, K_HOME, K_END, K_PGUP, K_PGDN, K_ESC, K_ENTER, K_BACK, K_CLEAR };
static int byte_within(int ms) { struct pollfd p = { tty_in, POLLIN, 0 }; unsigned char c; if (poll(&p, 1, ms) <= 0) return -1; return read(tty_in, &c, 1) == 1 ? c : -2; }
static bool let_go; static bool key_held(void);
static int key(int ms) {
	if (let_go) { for (int i = 0; i < 250 && key_held(); i++) usleep(20000); tcflush(tty_in, TCIFLUSH); let_go = false; }
	int c = byte_within(ms); if (c == -2) exit(1);
	switch (c) {
	case -1: return K_NONE; case '\r': case '\n': return K_ENTER; case 8: case 127: return K_BACK; case 21: case 23: return K_CLEAR;
	case 27:
		c = byte_within(25); if (c != '[' && c != 'O') return K_ESC;
		switch ((c = byte_within(25))) { case 'A': return K_UP; case 'B': return K_DOWN; case 'H': return K_HOME; case 'F': return K_END; }
		if (isdigit(c)) { int n = c - '0'; while (isdigit(c = byte_within(25))) n = n < 100 ? n * 10 + c - '0' : n; return n == 5 ? K_PGUP : n == 6 ? K_PGDN : n == 1 ? K_HOME : n == 4 ? K_END : K_NONE; }
		return K_NONE;
	}
	return c;
}
static bool byte_waits(void) { struct pollfd p = { tty_in, POLLIN, 0 }; return poll(&p, 1, 0) > 0; }

/* The quiet the prompt needs: systemd's status lines and the kernel's messages stop landing on it. */
static void hush(bool on) { kill(1, SIGRTMIN + (on ? 21 : 20)); klogctl(on ? 6 : 7, NULL, 0); }

/* ---- the screen: a dump of bytes, a black scrap in front of it, the mark, a red title, rows ----
 * The console has 16 colors, and its blink bit stands for a bright background, which gives the pale box. */
#define TEXT "\033[0;1;37m"
#define PALE "\033[0;1;31m"
#define DIM "\033[0;35m"
#define FAINT "\033[0;1;30m"
#define HOT "\033[0;30;42m"
#define LIT "\033[0;5;30;41m"
static int sx, sy, sw, sh, tx, tw;             /* the scrap, and the column and width of its text */

static void at(int y, int x) { printf("\033[%d;%dH", y + 1, x + 1); }
/* At most `width` letters of s, then spaces up to it. A name that does not fit ends in dots. */
static void fit(const char *s, int width) {
	int n = 0, all = 0; for (const char *p = s; *p; p++) if ((*p & 0xc0) != 0x80) all++;
	int room = all > width ? width - 3 : width; if (room < 0) room = 0;
	for (; *s; s++) { if ((*s & 0xc0) != 0x80 && n++ == room) break; putchar((unsigned char)*s < 32 || *s == 127 ? ' ' : *s); }
	if (all > width) for (int i = 0; i < 3 && i < width; i++) putchar('.');
	for (; all < width; all++) putchar(' ');
}
static void dashes(int width, uint32_t seed) {
	fputs(FAINT, stdout);
	while (width > 0) {
		seed = seed * 1103515245u + 12345u; int on = 1 + (int)(seed >> 16) % 4, off = (seed >> 24) % 3 == 0;
		for (; on && width; on--, width--) fputs("\u2500", stdout);
		for (; off && width; off--, width--) putchar(' ');
	}
}
static void keys(const char *const *k) { for (; *k; k += 2) printf(DIM "[" TEXT "%s" DIM "] %s   ", k[0], k[1]); }
/* This program's own bytes, spreading from the middle until they fill the screen around the scrap. */
extern const unsigned char _start[], etext[];      /* where this program's code begins and ends, from the linker */
static void dump(void) {
	const unsigned char *b = _start; size_t n = (size_t)(etext - _start);
	for (int step = 0; step < 14; step++) {
		uint32_t h = 9; bool hurry = byte_waits();
		for (int y = 0; y < rows; y++) for (int x = 0; x + 2 < cols; x += 3) {
			h = h * 1103515245u + 12345u; uint32_t luck = h >> 16; int dx = abs(x - cols / 2), dy = abs(y - rows / 2) * 2;
			int ring = (dx > dy ? dx * 2 + dy : dy * 2 + dx) * 11 / (cols + rows) + (int)(luck % 4);
			if (ring > 13) ring = 13;
			if (ring != step || (y >= sy - 1 && y < sy + sh + 1 && x + 2 >= sx - 1 && x < sx + sw + 1)) continue;
			at(y, x); printf("%s%02x", luck % 97 < 3 ? PALE : luck % 13 == 0 ? "\033[0;32m" : luck % 3 ? "\033[0;34m" : FAINT, b[((size_t)y * 48 + (size_t)x / 3) % n]);
		}
		fflush(stdout); if (!hurry) usleep(16000);
	}
}
/* Clears the screen and draws everything that stays: `lines` rows of the scrap are left for the caller, from row sy + 6. */
static void screen(const char *title, const char *line, const char *note, int lines) {
	bool roomy = rows >= 28 && cols >= 100; sw = cols - 8 < 104 ? cols - 8 : 104; if (sw < 40) sw = cols;
	sh = lines + 9; if (roomy && sh < MARK_H + 2) sh = MARK_H + 2; if (sh > rows - 2) sh = rows - 2;
	sx = (cols - sw) / 2; sy = (rows - sh) / 2; tx = sx + (roomy ? MARK_W + 5 : 3); tw = sx + sw - 3 - tx;
	printf("\033[0m\033[?25l\033[2J"); dump(); fputs("\033[0m", stdout);
	for (int y = sy; y < sy + sh; y++) { at(y, sx); for (int x = 0; x < sw; x++) putchar(' '); }
	at(sy, sx); dashes(sw, 11); at(sy + sh - 1, sx); dashes(sw, 29);
	if (roomy) for (int i = 0; i < MARK_H; i++) { at(sy + 1 + i, sx + 2); fputs(mark[i], stdout); }
	at(sy + 1, tx); printf(HOT " %s ", title);
	at(sy + 3, tx); fputs(PALE, stdout); fit(line, tw);
	if (note) { at(sy + 4, tx); fputs(DIM, stdout); fit(note, tw); }
	fflush(stdout);
}
static void say(const char *state, const char *s) {        /* one line of log at the foot, where the keys were */
	at(sy + sh - 2, tx); bool bad = !strcmp(state, "FAILED"), ok = !strcmp(state, "  OK  ");
	printf("\033[0m[%s%s\033[0m] %s", bad ? PALE : ok ? "\033[0;32m" : TEXT, state, bad ? PALE : TEXT); fit(s, tw - 9); fflush(stdout);
}

struct item { char text[96], note[96]; int what; char arg[256]; };
/* Returns the chosen line, or -1 for Escape or when nothing was pressed for `wait` seconds (0 waits for good). */
static int choose(const char *title, const char *line, const char *note, const char *back, struct item *it, int n, int wait) {
	int now_ = 0, top = 0, page = 0, wide = 0, w = 0; time_t end = time(NULL) + wait;
	for (int i = 0; i < n; i++) { int l = 0; for (const char *p = it[i].text; *p; p++) if ((*p & 0xc0) != 0x80) l++; if (l > wide) wide = l; }
	for (;;) {
		if (resized() || !page) { int most = rows - 13; page = n < most ? n : most > 3 ? most : 3; screen(title, line, note, page); w = wide > tw - 4 ? tw - 4 : wide; }
		if (now_ < top) top = now_;
		if (now_ >= top + page) top = now_ - page + 1;
		for (int i = top; i < top + page; i++) {
			at(sy + 6 + i - top, tx);
			printf("%s%c ", i == now_ ? LIT : TEXT, i == now_ ? '>' : ' '); fit(it[i].text, w); fputs(i == now_ ? "   " : DIM "   ", stdout); fit(it[i].note, tw - w - 5);
		}
		at(sy + sh - 2, tx); if (n > page) printf(DIM "%d of %d   ", now_ + 1, n);
		keys((const char *const[]){ "up/down", "choose", "enter", "go", "esc", back, NULL });
		if (wait) printf(DIM "%2lds", (long)(end - time(NULL)));
		fputs("\033[0m\033[K", stdout); at(sy + sh - 2, sx + sw - 1); fflush(stdout);
		int k = key(300);
		if (k == K_NONE) { if (wait && time(NULL) >= end) return -1; continue; }
		wait = 0;
		if (k == K_UP || k == 'k') now_ = now_ ? now_ - 1 : n - 1; else if (k == K_DOWN || k == 'j') now_ = now_ + 1 < n ? now_ + 1 : 0;
		else if (k == K_HOME) now_ = 0; else if (k == K_END) now_ = n - 1; else if (k == K_PGUP) now_ = now_ > page ? now_ - page : 0; else if (k == K_PGDN) now_ = now_ + page < n ? now_ + page : n - 1;
		else if (k == K_ENTER) { at(sy + sh - 2, tx); fit("", tw); return now_; } else if (k == K_ESC) return -1;
	}
}

/* ---- capture ---- */
static int capture(void) {
	static uint8_t a[4 + 512 * 256 * 2], b[sizeof a]; static uint32_t u[512 * 256]; size_t n = 0, cells = 0, letters = 0;
	/* Two looks, colors and letters. When a line comes in between they are a row apart: again, then. */
	for (int i = 0; i < 20; i++) {
		n = slurp("/dev/vcsa1", a, sizeof a); cells = (size_t)a[0] * a[1]; if (cells > sizeof u / sizeof *u) return 0;
		letters = slurp("/dev/vcsu1", u, cells * 4); if (slurp("/dev/vcsa1", b, sizeof b) == n && !memcmp(a, b, n)) break;
	}
	if (n < 4 || !cells || n < 4 + cells * 2) return 0;
	mkdir("/run/entropy", 0755); chmod("/run/entropy", 0755);
	int fd = open("/run/entropy/console.new", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); if (fd < 0) return 0;
	bool ok = write(fd, a, 4 + cells * 2) == (ssize_t)(4 + cells * 2);
	if (letters == cells * 4) {
		/* When the console changes its size the kernel loses the letters of some rows here, and keeps their shapes in the other. */
		for (size_t i = 0; i < cells; i++) if (u[i] <= ' ' && a[4 + i * 2] > ' ' && a[4 + i * 2] < 127) u[i] = a[4 + i * 2];
		ok &= write(fd, u, cells * 4) == (ssize_t)(cells * 4);
	}
	fchmod(fd, 0644); close(fd);
	if (!ok || rename("/run/entropy/console.new", CONSOLE)) return 0;
	/* The login daemon wipes the console. In graphics mode the screen keeps showing what it had, until follow or greet
	 * writes the text back and switches over. From here on the log comes from the journal, not from two sides at once. */
	int tty = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC); if (tty >= 0) { ioctl(tty, KDSETMODE, KD_GRAPHICS); close(tty); }
	hush(true); return 0;
}
/* ---- the goodbye ---- */
#define DARK "/run/entropy/dark"
#define DARK_TTY "/dev/tty63"
#define DARK_VT 63
/* What the machine is going into: 0 nothing, 1 off, 2 a restart. */
static int going(void) {
	char all[4096], *next = all; int what = 0;
	answer_of((char *[]){ "systemctl", "show", "-p", "Id", "-p", "Job", "poweroff.target", "halt.target", "reboot.target", "kexec.target", NULL }, all, sizeof all, 3000);
	bool off = false, on = false, again = false;      /* properties come in the order systemd likes: a blank line ends a unit */
	for (;;) {
		char *l = strsep(&next, "\n"); bool more = l != NULL;
		if (!more || !*l) { if (on && (off || again)) what = again ? 2 : 1; off = on = again = false; if (!more) break; continue; }
		if (!strncmp(l, "Id=poweroff", 11) || !strncmp(l, "Id=halt", 7)) off = true; else if (!strncmp(l, "Id=", 3)) again = true; else if (!strncmp(l, "Job=", 4)) on = atoi(l + 4) > 0;
	}
	return what;
}
/* Who has a desktop up, and where its compositor listens. */
static uid_t desktop(char *run, size_t cap, char *display, size_t dcap) {
	uid_t who = 0; time_t newest = 0; DIR *d = opendir(USERS); struct dirent *u, *e; if (!d) return 0;
	while ((u = readdir(d))) {
		char dir[300], p[700], b[128]; time_t when; long id = number(u->d_name, INT32_MAX); if (id < 1) continue;
		snprintf(dir, sizeof dir, USERS "/%.40s/hypr", u->d_name); DIR *h = opendir(dir); if (!h) continue;
		while ((e = readdir(h))) {
			snprintf(p, sizeof p, "%s/%s/hyprland.lock", dir, e->d_name); if (e->d_name[0] == '.' || !file_of((uid_t)id, p, b, sizeof b, &when) || when < newest) continue;
			char *line = strchr(b, '\n'); long process = number(b, INT32_MAX); if (!line || process < 2 || kill((pid_t)process, 0)) continue;      /* its process, then its display */
			line++; line[strcspn(line, "\n")] = 0; newest = when; who = (uid_t)id; snprintf(run, cap, USERS "/%.40s", u->d_name); snprintf(display, dcap, "%s", line);
		}
		closedir(h);
	}
	closedir(d); return who;
}
/* The screen stays black from here to the end: another console in graphics mode, where nothing draws. The log goes there
 * all the same, and shows if the machine is still up after a few seconds, with what it is waiting for. */
/* The computer should be off by now. Say what it waits for. Services get the time their own settings give them; a minute after
 * the last of them nothing is left to save, and it ends here. */
static void stuck(int tty, bool restart) {
	char last[1024] = "", now_[1024]; static char jobs[1 << 16];
	for (int idle = 0;;) {
		*now_ = 0; char *next = answer_of((char *[]){ "systemctl", "--no-legend", "--no-pager", "list-jobs", NULL }, jobs, sizeof jobs, 2000);
		for (char *l; (l = strsep(&next, "\n"));) { char unit[256], kind[32], state[32]; if (sscanf(l, "%*s %255s %31s %31s", unit, kind, state) == 3 && !strcmp(state, "running") && !strcmp(kind, "stop")) add(now_, sizeof now_, "%s%s", *now_ ? ", " : "", unit); }
		idle = *now_ ? 0 : idle + 2;
		if (!*now_) {      /* systemd is past its units: name the programs that are left */
			DIR *d = opendir("/proc"); struct dirent *e; int me = getpid();
			while (d && (e = readdir(d))) {
				int id = atoi(e->d_name); if (id < 2 || id == me) continue;
				char p[64], c[256]; snprintf(p, sizeof p, "/proc/%d/cmdline", id); if (!*text_file(p, c, sizeof c)) continue;
				snprintf(p, sizeof p, "/proc/%d/comm", id); text_file(p, c, sizeof c); c[strcspn(c, "\n")] = 0;
				if (*c != '(' && strlen(now_) + strlen(c) + 3 < 400) add(now_, sizeof now_, "%s%s", *now_ ? ", " : "", c);
			}
			if (d) closedir(d);
		}
		if (idle && strcmp(now_, last)) dprintf(tty, "\r\033[K[\033[0;1;31m***   \033[0m] Still going down%s%s\n", *now_ ? ", waiting for " : "", now_);
		snprintf(last, sizeof last, "%s", now_);
		if (idle >= 60) {
			dprintf(tty, "\r\033[K[\033[0;1;31m  ***\033[0m ] This takes too long. Everything is saved, so it ends here.\n"); sync(); sleep(1);
			int q = open("/proc/sysrq-trigger", O_WRONLY | O_CLOEXEC); if (q >= 0 && write(q, "u", 1) == 1) sleep(2);      /* every disk read-only, so nothing is caught half written */
			reboot(restart ? RB_AUTOBOOT : RB_POWER_OFF);
		}
		sleep(2);
	}
}
static void darkness(char *name, bool restart) {
	int tty = open(DARK_TTY, O_RDWR | O_NOCTTY | O_CLOEXEC), fd; if (tty < 0) return;
	if (write(tty, "\033[0m\033[2J\033[3J\033[H\033[?25l", 21) != 21) BUG_OUT("cannot clear " DARK_TTY);
	ioctl(tty, KDSETMODE, KD_GRAPHICS);
	for (int i = 0; i < 4; i++) {      /* the picture the kernel falls back to when the compositor lets go is the start-up log's */
		static const char zero[1 << 16]; char p[20]; snprintf(p, sizeof p, "/dev/fb%d", i); fd = open(p, O_WRONLY | O_CLOEXEC); if (fd < 0) continue;
		while (write(fd, zero, sizeof zero) > 0) {}
		close(fd);
	}
	mkdir("/run/entropy", 0755); fd = open(DARK, O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (fd >= 0) close(fd);
	pid_t p = fork();
	if (!p) { alarm(1); signal(SIGALRM, SIG_DFL); ioctl(tty, VT_ACTIVATE, DARK_VT); ioctl(tty, VT_WAITACTIVE, DARK_VT); _exit(0); }
	if (p > 0) waitpid(p, NULL, 0);
	hush(false);
	if (fork()) return;
	setsid(); signal(SIGTERM, SIG_IGN); *name = '@';      /* systemd's last sweep passes over names that begin so */
	sleep(6); ioctl(tty, KDSETMODE, KD_TEXT); stuck(tty, restart);
}
static int goodbye(char *name) {
	int what = going(); char run_[80], display[64], from[100], show[100]; if (!what) return 0;
	uid_t who = desktop(run_, sizeof run_, display, sizeof display); struct passwd *pw = who ? getpwuid(who) : NULL;
	if (pw) {
		pid_t p = fork();
		if (!p) {
			if (initgroups(pw->pw_name, pw->pw_gid) || setresgid(pw->pw_gid, pw->pw_gid, pw->pw_gid) || setresuid(who, who, who)) _exit(1);
			snprintf(from, sizeof from, "XDG_RUNTIME_DIR=%s", run_); snprintf(show, sizeof show, "WAYLAND_DISPLAY=%s", display); char home[300]; snprintf(home, sizeof home, "HOME=%s", pw->pw_dir);
			char *env[] = { from, show, home, "PATH=/usr/bin", NULL };
			/* The person's own services would only be asked to stop once the screen is dark. Ask them now. */
			if (!fork()) { execve("/usr/lib/entropy/boot/stop-early", (char *[]){ "stop-early", NULL }, env); _exit(1); }
			execve("/usr/lib/entropy/boot/entropy-cover", (char *[]){ "entropy-cover", "goodbye", "dark", what == 2 ? "--restart" : NULL, NULL }, env); _exit(1);
		}
		if (p > 0) waitpid(p, NULL, 0);
	}
	darkness(name, what == 2); return 0;
}
static int loud(void) {
	if (!access(DARK, F_OK)) return 0;
	int tty = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (tty >= 0) { ioctl(tty, KDSETMODE, KD_TEXT); if (write(tty, "\033[0m\033[2J\033[H", 11) != 11) BUG_OUT("cannot clear the console"); close(tty); }
	hush(false); return 0;
}
static void put_utf8(uint32_t c) {
	if (c < 32 || c == 127 || c > 0x10ffff) putchar(' '); else if (c < 0x80) putchar((int)c);
	else if (c < 0x800) { putchar((int)(0xc0 | c >> 6)); putchar((int)(0x80 | (c & 63))); }
	else if (c < 0x10000) { putchar((int)(0xe0 | c >> 12)); putchar((int)(0x80 | (c >> 6 & 63))); putchar((int)(0x80 | (c & 63))); }
	else { putchar((int)(0xf0 | c >> 18)); putchar((int)(0x80 | (c >> 12 & 63))); putchar((int)(0x80 | (c >> 6 & 63))); putchar((int)(0x80 | (c & 63))); }
}
/* Writes the captured log back, at most `room` of its last lines, and lets the console show text again. */
static bool log_again(int room) {
	static uint8_t a[4 + 512 * 256 * 2 + 512 * 256 * 4]; static const int ansi[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
	size_t n = log_captured() > 0 ? slurp(CONSOLE, a, sizeof a) : 0, cells = n > 4 ? (size_t)a[0] * a[1] : 0; bool uni = cells && n == 4 + cells * 6, any = cells && n >= 4 + cells * 2;
	printf("\033[0m\033[?25l\033[2J\033[H");
	if (any) {
		uint8_t *at = a + 4; const uint8_t *u = a + 4 + cells * 2; int w = a[1], used = 0;
		for (int y = 0; y < a[0]; y++) for (int x = 0; x < w; x++) if (at[(y * w + x) * 2] > ' ') used = y + 1;
		for (int y = used > room ? used - room : 0; y < used; y++) {
			int end = 0, color = -1; for (int x = 0; x < w; x++) if (at[(y * w + x) * 2] > ' ') end = x + 1;
			for (int x = 0; x < end; x++) { int i = y * w + x, c = at[i * 2 + 1] & 15; if (c != color) { printf("\033[0;%s3%dm", c & 8 ? "1;" : "", ansi[c & 7]); color = c; } uint32_t ch = at[i * 2]; if (uni) memcpy(&ch, u + (size_t)i * 4, 4); put_utf8(ch); }
			fputs("\033[0m\r\n", stdout);
		}
	}
	fflush(stdout); ioctl(1, KDSETMODE, KD_TEXT); return any;
}
static void console_line(const char *s) {
	static const char *const sgr[5] = { "", "\033[0m", "\033[0;32m", "\033[0;1;39m", "\033[0;1;31m" }; int n = 0;
	for (; *s && n < cols; s++) { if (*s >= 1 && *s <= 4) fputs(sgr[(int)*s], stdout); else { putchar((unsigned char)*s < 32 ? ' ' : *s); if ((*s & 0xc0) != 0x80) n++; } }
	fputs("\033[0m\r\n", stdout); fflush(stdout);
}
static int follow(void) {
	pid_t child = 0; int mode = KD_TEXT; struct winsize w; time_t end = time(NULL) + 20;
	if (!isatty(1)) return 0;
	setvbuf(stdout, NULL, _IOFBF, 1 << 16); if (!ioctl(1, TIOCGWINSZ, &w) && w.ws_row) { rows = w.ws_row; cols = w.ws_col; }
	double since = log_captured(); log_again(rows - 1);
	int fd = log_open(since, rows, &child); if (fd < 0) return 0;
	/* The compositor turns the console to graphics when it takes the screen, and then this is done. */
	while (time(NULL) < end) { struct pollfd p = { fd, POLLIN, 0 }; if (poll(&p, 1, 40) > 0 && !log_read(fd, console_line)) break; if (!ioctl(1, KDGETMODE, &mode) && mode == KD_GRAPHICS) break; }
	if (child > 0) { kill(child, SIGTERM); waitpid(child, NULL, 0); }
	return 0;
}

/* ---- the menu ---- */
/* Whether a device has one of the four keys. Only those are opened: to close a device that nobody else has open takes the kernel
 * 4 to 17 ms, and a computer has thirty of them. */
static bool has_ours(const char *event) {
	char p[300], t[1024]; snprintf(p, sizeof p, "/sys/class/input/%s/device/capabilities/key", event); if (!*text_file(p, t, sizeof t)) return true;
	const char *low = strrchr(t, ' '); return strtoull(low ? low + 1 : t, NULL, 16) & (1ull << KEY_SPACE | 1ull << KEY_ESC | 1ull << KEY_LEFTSHIFT | 1ull << KEY_RIGHTSHIFT);
}
/* 1 one of them is down, 0 none, -1 the device is gone. */
static int down_on(int fd) {
	unsigned char down[KEY_MAX / 8 + 1] = { 0 }; if (ioctl(fd, EVIOCGKEY(sizeof down), down) < 0) return -1;
	for (size_t i = 0; i < 4; i++) { int k = (const int[]){ KEY_SPACE, KEY_ESC, KEY_LEFTSHIFT, KEY_RIGHTSHIFT }[i]; if (down[k / 8] >> (k % 8) & 1) return 1; }
	return 0;
}
static bool key_held(void) {
	bool held = false; DIR *d = opendir("/dev/input"); struct dirent *e; if (!d) return false;
	while ((e = readdir(d))) {
		if (strncmp(e->d_name, "event", 5) || !has_ours(e->d_name)) continue;
		int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd < 0) continue;
		held |= down_on(fd) > 0; close(fd);
	}
	closedir(d); return held;
}
#include "held.h"
static int menu(const char *note, int wait) {
	static struct item it[32]; int n = 0; static char all[1 << 16]; char current[8] = ""; bool rewind_entry = false;
	#define ADD(w, t, nt) (it[n].what = w, snprintf(it[n].text, sizeof it[n].text, "%.95s", t), snprintf(it[n].note, sizeof it[n].note, "%.95s", nt), n++)
	ADD('g', "go on to the desktop", "");
	char *next = answer_of((char *[]){ "efibootmgr", NULL }, all, sizeof all, 10000);
	for (char *l; n < 24 && (l = strsep(&next, "\n"));) {
		char id[8], name[96]; if (sscanf(l, "BootCurrent: %7s", current) == 1) continue;
		if (sscanf(l, "Boot%4[0-9A-Fa-f]* %95[^\t\n]", id, name) != 2 || !strcasecmp(id, current)) continue;
		static const char *const own[] = { "BootManagerMenuApp", "EFI Firmware Setup", "EFI Internal Shell", "UEFI Misc Device" }; bool skip = false;      /* the firmware's own parts */
		for (size_t i = 0; i < sizeof own / sizeof *own; i++) skip |= !strncmp(name, own[i], strlen(own[i]));
		if (skip) continue;
		bool rw = !strncmp(name, "Entropy", 7) && strstr(name, "Rewind"); if (rw) rewind_entry = true;
		char t[120]; snprintf(t, sizeof t, rw ? "go back to an earlier checkpoint" : "start %s", name);
		ADD('b', t, rw ? "your files stay as they are" : ""); snprintf(it[n - 1].arg, sizeof it[0].arg, "%s", id);
	}
	if (rewind_entry) for (int i = 2; i < n; i++) if (strstr(it[i].text, "checkpoint")) { struct item x = it[i]; memmove(it + 2, it + 1, sizeof *it * (size_t)(i - 1)); it[1] = x; break; }
	ADD('f', "firmware settings", "bios setup"); ADD('t', "plain terminal", "log in without the desktop"); ADD('r', "restart", ""); ADD('o', "turn off", "");
	int c = choose("entropy", "what next?", note, "desktop", it, n, wait);
	switch (c < 0 ? 'g' : it[c].what) {
	case 'b': if (run((char *[]){ "efibootmgr", "-q", "-n", it[c].arg, NULL })) { say("FAILED", "the firmware refused, going on to the desktop"); sleep(2); break; } say("  OK  ", "restarting"); run((char *[]){ "systemctl", "--no-block", "reboot", NULL }); pause(); break;
	case 'f': say("  OK  ", "restarting into the firmware's settings"); run((char *[]){ "systemctl", "--no-block", "reboot", "--firmware-setup", NULL }); pause(); break;
	case 'r': run((char *[]){ "systemctl", "--no-block", "reboot", NULL }); pause(); break;
	case 'o': run((char *[]){ "systemctl", "--no-block", "poweroff", NULL }); pause(); break;
	case 't': printf("\033[0m\033[2J\033[H"); fflush(stdout); console_restore(); run((char *[]){ "agetty", "--noclear", "--noreset", "-", "linux", NULL }); break;
	}
	printf("\033[0m\033[2J\033[H"); fflush(stdout); return 0;
}
static int hold(void) {
	struct stat st; int fd, failed = 0;
	mkdir("/var/lib/entropy", 0755); mkdir("/var/lib/entropy/boot", 0755);
	if (!stat(TRIES, &st)) failed = st.st_size < 100 ? (int)st.st_size : 100;
	/* One byte a start; the desktop's cover, which runs as the person, empties it on arrival. */
	if ((fd = open(TRIES, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666)) >= 0) { fchmod(fd, 0666); if (failed < 100 && write(fd, "x", 1) != 1) BUG_OUT("cannot count this start"); close(fd); }
	if (!access(MAYBE, F_OK)) for (int i = 0; i < 40 && access(NOTED, F_OK); i++) usleep(25000);
	bool held = !access(NOTED, F_OK) || key_held(); mkdir("/run/entropy", 0755); if ((fd = open(ASKED, O_WRONLY | O_CREAT | O_CLOEXEC, 0644)) >= 0) close(fd);
	unlink(NOTED); unlink(MAYBE); if (!held && failed < 2) return 0;
	if (!console_open("/dev/tty1")) return 0;
	hush(true); let_go = true;      /* a held Escape would close the menu at once */
	menu(held ? "a key was pressed at the start" : "the desktop did not come up the last two times", held ? 0 : 60);
	if (truncate(TRIES, 0)) BUG_OUT("cannot reset the count of starts");
	hush(false); return 0;
}

/* ---- the login prompt ---- */
static int door = -1;
static bool ask(const char *json, char *reply, size_t cap) {
	uint32_t n = (uint32_t)strlen(json); size_t got = 0;
	if (write(door, &n, 4) != 4 || write(door, json, n) != (ssize_t)n || recv(door, &n, 4, MSG_WAITALL) != 4 || n >= cap) return false;
	while (got < n) { ssize_t r = read(door, reply + got, n - got); if (r <= 0) return false; got += (size_t)r; }
	reply[got] = 0; return true;
}
static void json_string(const char *s, char *out, size_t cap) {
	size_t n = 0; out[n++] = '"';
	for (; *s && n + 8 < cap; s++) { if (*s == '"' || *s == '\\') { out[n++] = '\\'; out[n++] = *s; } else if ((unsigned char)*s < 32) { snprintf(out + n, cap - n, "\\u%04x", *s); n += 6; } else out[n++] = *s; }
	out[n++] = '"'; out[n] = 0;
}
static bool is(const char *reply, const char *type) { char w[64]; snprintf(w, sizeof w, "\"type\":\"%s\"", type); return strstr(reply, w) != NULL; }
/* The greeter's own session may turn the computer off, as long as nobody else is logged in. */
static void leave(void) {
	struct item it[] = { { .text = "back to the password", .what = 0 }, { .text = "restart", .what = 'r' }, { .text = "turn off", .what = 'o' } };
	int c = choose("entropy", "what next?", NULL, "back", it, 3, 0); if (c < 1) return;
	if (!run((char *[]){ "systemctl", "--no-block", "--no-ask-password", it[c].what == 'r' ? "reboot" : "poweroff", NULL })) { say("  OK  ", it[c].what == 'r' ? "restarting" : "turning off"); pause(); }
	say("FAILED", "someone else is logged in, or a program holds it"); sleep(3);
}
static int greet(const char *user) {
	const char *sock = getenv("GREETD_SOCK"); struct sockaddr_un a = { .sun_family = AF_UNIX }; char pass[512], q[1100], msg[1300], reply[4096], host[65] = "";
	if (!user || !*user) { struct passwd *p; while ((p = getpwent())) if (p->pw_uid >= 1000 && p->pw_uid < 60000 && !strstr(p->pw_shell, "nologin") && !strstr(p->pw_shell, "false")) { user = strdup(p->pw_name); break; } }
	if (!user || !sock || strlen(sock) >= sizeof a.sun_path) { BUG_OUT("nobody to log in, or not started by greetd"); sleep(5); return 1; }
	snprintf(a.sun_path, sizeof a.sun_path, "%s", sock); door = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (door < 0 || connect(door, (struct sockaddr *)&a, sizeof a) || !console_open(NULL)) { sleep(2); return 1; }
	int fd = open(TRIES, O_WRONLY | O_TRUNC | O_CLOEXEC); if (fd >= 0) close(fd);
	gethostname(host, sizeof host - 1);
	/* The log stays above; the prompt keeps the last lines for itself. */
	log_again(rows - 8);
	for (int wrong = 0;;) {
		time_t now = time(NULL); char when[64]; strftime(when, sizeof when, "%A %d %B, %H:%M", localtime(&now)); for (char *c = when; *c; c++) *c = (char)tolower(*c);
		at(rows - 7, 0); printf("\033[0m\033[J"); dashes(cols, 5);
		at(rows - 6, 0); printf(HOT " entropy " TEXT "  %s   " DIM "%s", host, when);
		at(rows - 4, 1); if (wrong) printf("\033[0m[" PALE "FAILED\033[0m] " PALE "wrong password" DIM ", %d %s", wrong, wrong == 1 ? "try" : "tries"); else printf(PALE "%s", user);
		at(rows - 1, 1); keys((const char *const[]){ "enter", "log in", "esc", "clear", "tab", "restart, turn off", NULL });
		at(rows - 3, 1); printf(TEXT "password > " PALE); fflush(stdout);
		size_t n = 0; int k; char caps = 0, was = 0; bool caret = false, off = false;    /* it blinks in step with the half seconds key() waits */
		while ((k = key(500)) != K_ENTER && !(off = k == '\t')) {
			if (!ioctl(tty_in, KDGKBLED, &caps)) caps &= K_CAPSLOCK;
			if (caps != was) { printf("\0337"); at(rows - 2, 1); printf("%s", caps ? PALE "caps lock is on" : "\033[K"); printf("\0338"); was = caps; }
			if (k == K_BACK) { if (n) { do n--; while (n && (pass[n] & 0xc0) == 0x80); printf("\b \b"); } }
			else if (k == K_CLEAR || k == K_ESC) { for (size_t i = 0; i < n; i++) if ((pass[i] & 0xc0) != 0x80) printf("\b \b"); n = 0; }
			else if (k >= 32 && k < 256 && n + 1 < sizeof pass) { pass[n++] = (char)k; if ((k & 0xc0) != 0x80) putchar('*'); }
			caret = k != K_NONE || !caret; printf("%s", caret ? "\u2588\b" : " \b"); fflush(stdout);
		}
		if (off) { explicit_bzero(pass, sizeof pass); leave(); log_again(rows - 8); continue; }
		printf(" \b"); at(rows - 4, 0); printf("\033[2K"); at(rows - 4, 1); printf("\033[0m[" TEXT "***   \033[0m] " TEXT "checking"); fflush(stdout);
		pass[n] = 0;
		json_string(user, q, sizeof q); snprintf(msg, sizeof msg, "{\"type\":\"create_session\",\"username\":%s}", q);
		bool answered = false, ok = ask(msg, reply, sizeof reply);
		while (ok && is(reply, "auth_message")) {
			if (strstr(reply, "\"auth_message_type\":\"secret\"") || strstr(reply, "\"auth_message_type\":\"visible\"")) {
				if (answered) { ok = false; break; }                /* anything after the password has no answer here */
				answered = true; json_string(pass, q, sizeof q); snprintf(msg, sizeof msg, "{\"type\":\"post_auth_message_response\",\"response\":%s}", q);
			} else snprintf(msg, sizeof msg, "{\"type\":\"post_auth_message_response\"}");
			ok = ask(msg, reply, sizeof reply);
		}
		explicit_bzero(pass, sizeof pass); explicit_bzero(q, sizeof q); explicit_bzero(msg, sizeof msg);
		if (ok && is(reply, "success") && ask("{\"type\":\"start_session\",\"cmd\":[\"/usr/share/entropy/desktop/default/splash/login-session\"],\"env\":[]}", reply, sizeof reply) && is(reply, "success")) {
			at(rows - 7, 0); printf("\033[J\033[0m[  \033[0;32mOK\033[0m  ] welcome back, " TEXT "%s\033[0m\r\n", user); fflush(stdout); return 0;
		}
		if (!ask("{\"type\":\"cancel_session\"}", reply, sizeof reply)) return 1;
		wrong++;
	}
}

/* ---- rewind, inside its own start-up image ---- */
#define POOL "/run/entropy-pool"
static bool word(const char *line, const char *name, char *out, size_t cap) {       /* name=value on the kernel line, the last one wins */
	size_t l = strlen(name); bool got = false;
	for (const char *p = line; (p = strstr(p, name)); p += l) if ((p == line || p[-1] == ' ') && p[l] == '=') { size_t n = strcspn(p + l + 1, " \n"); if (n < cap) { memcpy(out, p + l + 1, n); out[n] = 0; got = true; } }
	return got;
}
static bool tag(const char *xml, const char *name, char *out, size_t cap) {
	char open_[40], close_[40]; snprintf(open_, sizeof open_, "<%s>", name); snprintf(close_, sizeof close_, "</%s>", name); *out = 0;
	const char *a = strstr(xml, open_), *b = a ? strstr(a, close_) : NULL; if (!b) return false;
	a += strlen(open_); size_t n = 0;
	while (a < b && n + 1 < cap) { static const char *const e[][2] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" } }; bool hit = false;
		for (size_t i = 0; i < 5 && !hit; i++) if (!strncmp(a, e[i][0], strlen(e[i][0]))) { out[n++] = *e[i][1]; a += strlen(e[i][0]); hit = true; }
		if (!hit) out[n++] = *a++; }
	out[n] = 0; return true;
}
static int newest_first(const void *a, const void *b) { return atoi(((const struct item *)b)->arg) - atoi(((const struct item *)a)->arg); }
/* A checkpoint starts with the kernel it was made with: entropy-uki keeps each kernel's start-up image in the system itself. */
static bool kernel_of(const char *root, char *kernel, char *initrd, size_t cap) {
	char p[700]; snprintf(p, sizeof p, "%s/var/lib/entropy/boot", root); DIR *d = opendir(p); struct dirent *e; bool ok = false; if (!d) return false;
	while ((e = readdir(d)) && !ok) {
		char *dot = strstr(e->d_name, ".initrd"); if (!dot || dot[7] || strstr(e->d_name, "-lts")) continue;
		snprintf(initrd, cap, "%s/%s", p, e->d_name); snprintf(kernel, cap, "%s/usr/lib/modules/%.*s/vmlinuz", root, (int)(dot - e->d_name), e->d_name);
		ok = !access(kernel, R_OK);
	}
	closedir(d); return ok;
}
static int back_to_firmware(const char *why) {
	if (!sh) screen("rewind", "that did not work", "your system and your files are as they were", 0);
	say("FAILED", why); at(sy + sh - 3, tx); keys((const char *const[]){ "any key", "restart", NULL }); fflush(stdout); key(-1); sync(); umount2(POOL, MNT_DETACH); reboot(RB_AUTOBOOT); return 1;
}
static int rewind_(void) {
	char line[4096], root[256], flags[512] = "", sub[256] = "", dev[300], path[900], xml[8192], when[64], what[160], kernel[1024], initrd[1024], host[700]; static struct item it[512]; int n = 0;
	console_open("/dev/tty1"); hush(true); text_file("/proc/cmdline", line, sizeof line);
	if (!word(line, "root", root, sizeof root)) return back_to_firmware("the kernel line names no root disk");
	word(line, "rootflags", flags, sizeof flags);
	char *s = strstr(flags, "subvol="); if (s) { snprintf(sub, sizeof sub, "%.*s", (int)strcspn(s + 7, ","), s + 7); } char *base = sub; while (*base == '/') base++;
	if (!strncmp(root, "UUID=", 5)) snprintf(dev, sizeof dev, "/dev/disk/by-uuid/%s", root + 5); else snprintf(dev, sizeof dev, "%s", root);
	mkdir("/run", 0755); mkdir(POOL, 0700);
	if (mount(dev, POOL, "btrfs", 0, "subvolid=5")) { snprintf(path, sizeof path, "the disk did not open: %s", strerror(errno)); return back_to_firmware(path); }
	/* Snapper keeps them inside the system's own subvolume, or in one beside it. */
	snprintf(host, sizeof host, "%s/%s/.snapshots", POOL, base); DIR *d = opendir(host); struct dirent *e; bool any = false;
	if (d) { while ((e = readdir(d))) if (isdigit(e->d_name[0])) any = true; closedir(d); }
	if (!any) snprintf(host, sizeof host, "%s/%s-snapshots", POOL, base);
	d = opendir(host);
	while (d && (e = readdir(d)) && n < 512) {
		if (!isdigit(e->d_name[0])) continue;
		snprintf(path, sizeof path, "%s/%.20s/info.xml", host, e->d_name); if (!*text_file(path, xml, sizeof xml)) continue;
		snprintf(path, sizeof path, "%s/%.20s/snapshot", host, e->d_name); if (!kernel_of(path, kernel, initrd, sizeof kernel)) continue;
		struct tm t = { 0 }; tag(xml, "date", when, sizeof when); tag(xml, "description", what, sizeof what);
		if (strptime(when, "%Y-%m-%d %H:%M:%S", &t)) { char zone[64]; time_t u = timegm(&t); snprintf(path, sizeof path, "%s/%s/etc/localtime", POOL, base);
			ssize_t z = readlink(path, zone, sizeof zone - 1); char tz[900]; if (z > 0) { zone[z] = 0; char *p = strstr(zone, "zoneinfo/"); if (p) { snprintf(tz, sizeof tz, ":%s/%s/usr/share/zoneinfo/%s", POOL, base, p + 9); setenv("TZ", tz, 1); tzset(); } }
			strftime(when, sizeof when, "%a %d %b %H:%M", localtime(&u)); }
		snprintf(it[n].text, sizeof it[n].text, "%s", when); snprintf(it[n].note, sizeof it[n].note, "%.95s", what); snprintf(it[n].arg, sizeof it[n].arg, "%.20s", e->d_name); n++;
	}
	if (d) closedir(d);
	if (!n) return back_to_firmware("there is no checkpoint that can start by itself yet");
	qsort(it, (size_t)n, sizeof *it, newest_first);
	int c = choose("rewind", "which day?", "the system as it was; your files stay as they are now", "restart", it, n, 0); if (c < 0) { sync(); umount2(POOL, MNT_DETACH); reboot(RB_AUTOBOOT); }
	say("***   ", "going back");
	/* A writable copy to run in, so the checkpoint itself stays as it was. */
	char copy[300]; snprintf(copy, sizeof copy, "%s-rewind", base); snprintf(path, sizeof path, "%s/%s", POOL, copy);
	char dir[sizeof path], name[300]; snprintf(dir, sizeof dir, "%s", path); char *slash = strrchr(dir, '/'); snprintf(name, sizeof name, "%s", slash + 1); *slash = 0;
	int at = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (at >= 0 && !access(path, F_OK)) { struct btrfs_ioctl_vol_args v = { 0 }; snprintf(v.name, sizeof v.name, "%s", name); if (ioctl(at, BTRFS_IOC_SNAP_DESTROY, &v)) { snprintf(path, sizeof path, "the last rewind is still in the way (%s): %s", copy, strerror(errno)); return back_to_firmware(path); } }
	snprintf(path, sizeof path, "%s/%s/snapshot", host, it[c].arg); int from = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	struct btrfs_ioctl_vol_args_v2 v2 = { .fd = from }; snprintf(v2.name, sizeof v2.name, "%s", name);
	if (from < 0 || at < 0 || ioctl(at, BTRFS_IOC_SNAP_CREATE_V2, &v2)) { snprintf(path, sizeof path, "copying the checkpoint failed: %s", strerror(errno)); return back_to_firmware(path); }
	snprintf(path, sizeof path, "%s/%s", POOL, copy); if (!kernel_of(path, kernel, initrd, sizeof kernel)) return back_to_firmware("the copy of that checkpoint has no kernel");
	/* A system from before Entropy had its own names gets the homes back in those (docs/omarchy.md). */
	char old[1000]; snprintf(old, sizeof old, "%s/usr/share/omarchy/shell/shell.qml", path);
	if (!access(old, F_OK) && !access("/usr/bin/entropy-move-home", X_OK) && run((char *[]){ "/usr/bin/entropy-move-home", "--into", path, NULL })) say("FAILED", "the settings in the homes keep their new names");
	/* The same kernel line, with the copy as the root. */
	char next[4096] = "", *save = NULL; bool whole = true;
	for (char *w = strtok_r(line, " \n", &save); w; w = strtok_r(NULL, " \n", &save)) if (strncmp(w, "rootflags=", 10) && strncmp(w, "entropy.rewind", 14) && strncmp(w, "initrd=", 7)) whole &= add(next, sizeof next, "%s ", w);
	/* Without its last part the kernel would start another root than the one asked for. */
	if (!whole || !add(next, sizeof next, "rootflags=subvol=/%s entropy.rewind=%s", copy, it[c].arg)) return back_to_firmware("the kernel line is too long");
	int k = open(kernel, O_RDONLY | O_CLOEXEC), i = open(initrd, O_RDONLY | O_CLOEXEC);
	if (k < 0 || i < 0 || syscall(SYS_kexec_file_load, k, i, strlen(next) + 1, next, 0ul)) { snprintf(path, sizeof path, "that checkpoint's kernel did not load: %s", strerror(errno)); return back_to_firmware(path); }
	printf("\033[0m\033[2J\033[H"); fflush(stdout); close(k); close(i); close(from); close(at); sync(); umount2(POOL, 0); reboot(RB_KEXEC);
	return back_to_firmware("the kernel refused to start the checkpoint");
}

/* ---- monitors ---- */
/* One line for every monitor in use: its name, the mode it runs in now, and the one the console would take by itself.
 * entropy-uki makes the console start in the desktop's mode, because a monitor goes black for a second to change it. */
static int monitors(void) {
	DIR *d = opendir("/sys/class/drm"); struct dirent *e; if (!d) return 1;
	while ((e = readdir(d))) {
		char path[400], id[32], name[64]; unsigned card; struct drm_mode_modeinfo one; struct drm_mode_get_encoder enc = { 0 }; struct drm_mode_crtc crtc = { 0 };
		if (sscanf(e->d_name, "card%u-%63s", &card, name) != 2) continue;
		snprintf(path, sizeof path, "/sys/class/drm/%s/connector_id", e->d_name); if (!*text_file(path, id, sizeof id)) continue;
		snprintf(path, sizeof path, "/dev/dri/card%u", card); int fd = open(path, O_RDWR | O_CLOEXEC); if (fd < 0) continue;
		/* Room for one mode, not none: none would make the driver ask the monitor again. */
		struct drm_mode_get_connector c = { .connector_id = (uint32_t)atoi(id), .count_modes = 1, .modes_ptr = (uintptr_t)&one };
		if (!ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) && c.connection == 1 && c.count_modes && c.encoder_id) {
			struct drm_mode_modeinfo *m = calloc(c.count_modes, sizeof *m), *own = m; uint32_t n = c.count_modes;
			struct drm_mode_get_connector all = { .connector_id = c.connector_id, .count_modes = n, .modes_ptr = (uintptr_t)m };
			enc.encoder_id = c.encoder_id;
			if (m && !ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &all) && !ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) && enc.crtc_id) {
				for (uint32_t i = n; i--;) if (m[i].type & DRM_MODE_TYPE_PREFERRED) own = &m[i];
				crtc.crtc_id = enc.crtc_id;
				if (!ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) && crtc.mode_valid && !(crtc.mode.flags & DRM_MODE_FLAG_INTERLACE))
					printf("%s %ux%u %u %ux%u %u\n", name, crtc.mode.hdisplay, crtc.mode.vdisplay, crtc.mode.vrefresh, own->hdisplay, own->vdisplay, own->vrefresh);
			}
			free(m);
		}
		close(fd);
	}
	closedir(d); return 0;
}

int main(int argc, char **argv) {
	const char *c = argc > 1 ? argv[1] : "";
	if (!strcmp(c, "capture")) return capture();
	if (!strcmp(c, "follow")) return follow();
	if (!strcmp(c, "loud")) return loud();
	if (!strcmp(c, "text")) { ioctl(1, KDSETMODE, KD_TEXT); fputs("\033[0m\033[H\033[2J", stdout); return 0; }
	if (!strcmp(c, "goodbye")) return goodbye(argv[0]);
	if (!strcmp(c, "hold")) return hold();
	if (!strcmp(c, "keys")) return keys_watch();
	if (!strcmp(c, "menu")) return console_open(NULL) ? menu(NULL, 0) : 1;
	if (!strcmp(c, "greet")) return greet(argc > 2 ? argv[2] : NULL);
	if (!strcmp(c, "rewind")) return rewind_();
	if (!strcmp(c, "monitors")) return monitors();
	fprintf(stderr, "usage: entropy-console capture | follow | goodbye | loud | text | keys | hold | menu | greet USER | rewind | monitors\n"); return 2;
}
