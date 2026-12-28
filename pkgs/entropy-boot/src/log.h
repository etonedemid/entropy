/* The start-up log after the console was captured: the same lines systemd and the kernel would have put on it,
 * read from the journal and dressed the same way. Shared by the console (console.c) and the cover (cover.c), so the
 * two show the same picture. In a dressed line the bytes 1 to 4 switch the color: 1 plain, 2 OK, 3 bright, 4 failed. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CONSOLE "/run/entropy/console.raw"
#define CONSOLE_FRESH 60           /* seconds: an older picture is from another day, not from this start */

/* When the console was captured, or 0 when there is no picture or it is an old one. */
static double log_captured(void) {
	struct stat st; struct timespec t; if (stat(CONSOLE, &st) || clock_gettime(CLOCK_REALTIME, &t)) return 0;
	double at = (double)st.st_mtim.tv_sec + (double)st.st_mtim.tv_nsec / 1e9;
	return (double)t.tv_sec - at > CONSOLE_FRESH ? 0 : at;
}
/* The journal from then on, or its last lines, as a pipe to read from. */
static int log_open(double since, int rows, pid_t *pid) {
	int p[2]; char from[48]; if (pipe2(p, O_CLOEXEC)) return -1;
	if (since > 0) snprintf(from, sizeof from, "--since=@%.6f", since); else snprintf(from, sizeof from, "--lines=%d", rows > 1 ? rows - 1 : 32);
	if (!(*pid = fork())) {
		prctl(PR_SET_PDEATHSIG, SIGTERM); dup2(p[1], 1); int null = open("/dev/null", O_RDWR); if (null >= 0) { dup2(null, 0); dup2(null, 2); }
		execlp("journalctl", "journalctl", "--boot", "--follow", "--no-hostname", "--output=short-monotonic", from, since > 0 ? "--lines=400" : "--quiet",
			"SYSLOG_IDENTIFIER=systemd", "+", "_TRANSPORT=kernel", "PRIORITY=0", "PRIORITY=1", "PRIORITY=2", "PRIORITY=3", "PRIORITY=4", "PRIORITY=5", (char *)NULL);
		_exit(127);
	}
	close(p[1]); fcntl(p[0], F_SETFL, O_NONBLOCK); return p[0];
}
static bool log_dress(const char *s, char *out, size_t cap) {
	static const char *const good[] = { "Started ", "Reached target ", "Listening on ", "Finished ", "Mounted ", "Created slice ", "Activated swap ", "Set up automount ", "Found device ", "Stopped ", "Stopped target ", "Unmounted ", "Closed ", "Removed slice " };
	static const char *const plain[] = { "Starting ", "Stopping ", "Mounting ", "Unmounting ", "Activating swap " };
	const char *m = strstr(s, "systemd["), *t = m ? strstr(m, "]: ") : NULL; size_t n;
	if (!t || t - m > 20) { if (!strstr(s, "] kernel: ")) return false; snprintf(out, cap, "\x01%s", s); return true; }
	t += 3;
	if (!strncmp(t, "Failed to start ", 16)) { snprintf(out, cap, "\x01[\x04" "FAILED\x01] Failed to start \x03%s", t + 16); return true; }
	for (size_t i = sizeof good / sizeof *good; i--;) if (!strncmp(t, good[i], n = strlen(good[i]))) { snprintf(out, cap, "\x01[  \x02OK\x01  ] %.*s\x03%s", (int)n, t, t + n); return true; }
	for (size_t i = 0; i < sizeof plain / sizeof *plain; i++) if (!strncmp(t, plain[i], n = strlen(plain[i]))) { snprintf(out, cap, "\x01         %.*s\x03%s", (int)n, t, t + n); return true; }
	return false;
}
/* Reads what has arrived and hands on whole, dressed lines. False once the journal is gone. */
static bool log_read(int fd, void (*line)(const char *)) {
	static char part[8192]; static size_t have; char out[2048];
	ssize_t n = read(fd, part + have, sizeof part - 1 - have);
	if (n <= 0) return n < 0 && (errno == EAGAIN || errno == EINTR);
	have += (size_t)n; part[have] = 0; char *s = part, *e;
	while ((e = strchr(s, '\n'))) { *e = 0; if (log_dress(s, out, sizeof out)) line(out); s = e + 1; }
	have = strlen(s); memmove(part, s, have + 1); if (have > sizeof part - 1024) have = 0;
	return true;
}
