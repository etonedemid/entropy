/* Author: etonedemid
 * entropy-units FOLDER FILE: compile every QML and JavaScript file under FOLDER with Qt's own compiler and put the results into
 * FILE, which units.cpp hands to the shell. A pacman hook runs it whenever the shell or Qt changes. */
#define _GNU_SOURCE
#include "units.h"
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define COMPILER "/usr/lib/qt6/qmlcachegen"
extern char **environ;
struct source { char *name; int64_t mtime; uint64_t size; pid_t pid; bool bad; } *all; static size_t count, room, skip;
static int take(const char *p, const struct stat *st, int kind, struct FTW *f) {
	const char *dot = strrchr(p, '.'); (void)f;
	if (kind != FTW_F || !dot || (strcmp(dot, ".qml") && strcmp(dot, ".js") && strcmp(dot, ".mjs"))) return 0;
	if (count == room && !(all = reallocarray(all, room = room ? room * 2 : 256, sizeof *all))) return 1;
	all[count++] = (struct source){ .name = strdup(p + skip), .mtime = st->st_mtime, .size = (uint64_t)st->st_size }; return 0;
}
static int by_name(const void *a, const void *b) { return strcmp(((const struct source *)a)->name, ((const struct source *)b)->name); }
int main(int argc, char **argv) {
	if (argc != 3) { fprintf(stderr, "Usage: entropy-units FOLDER FILE\n"); return 2; }
	char *root = realpath(argv[1], NULL), tmp[] = "/tmp/entropy-units.XXXXXX", part[4096], out[128], in[8192]; if (!root || strlen(root) >= 496) { fprintf(stderr, "entropy-units: no folder %s\n", argv[1]); return 1; }
	skip = strlen(root) + 1; if (nftw(root, take, 32, FTW_PHYS) || !count) { fprintf(stderr, "entropy-units: nothing to compile in %s\n", root); return 1; }
	qsort(all, count, sizeof *all, by_name); if (!mkdtemp(tmp)) { perror("entropy-units"); return 1; }
	long cpus = sysconf(_SC_NPROCESSORS_ONLN), running = 0; size_t next = 0, bad = 0; if (cpus < 1) cpus = 1;
	posix_spawn_file_actions_t quiet; posix_spawn_file_actions_init(&quiet); posix_spawn_file_actions_addopen(&quiet, 1, "/dev/null", O_WRONLY, 0); posix_spawn_file_actions_addopen(&quiet, 2, "/dev/null", O_WRONLY, 0);
	while (next < count || running) {
		if (next < count && running < cpus) {
			struct source *s = &all[next]; char res[4200]; snprintf(in, sizeof in, "%s/%s", root, s->name); snprintf(out, sizeof out, "%s/%zu", tmp, next); snprintf(res, sizeof res, "/%s", s->name); next++;
			char *a[] = { COMPILER, "--bare", "--only-bytecode", "--resource-path", res, "-o", out, in, NULL };
			if (posix_spawn(&s->pid, COMPILER, &quiet, NULL, a, environ)) { s->bad = true; bad++; } else running++;
			continue;
		}
		int st; pid_t p = wait(&st); if (p < 0) break; running--;
		for (size_t i = 0; i < next; i++) if (all[i].pid == p) { if (!WIFEXITED(st) || WEXITSTATUS(st)) { all[i].bad = true; bad++; } break; }
	}
	/* Files the compiler refuses are left out: Qt compiles them at the start, or says what is wrong with them. */
	struct units_head h = { 0 }; memcpy(h.magic, UNITS_MAGIC, sizeof h.magic); strcpy(h.root, root); struct units_entry *e = calloc(count, sizeof *e); size_t cap = 0, n = 0; char *names = NULL;
	for (size_t i = 0; i < count; i++) if (!all[i].bad) { size_t l = strlen(all[i].name); names = realloc(names, cap + l + 1); memcpy(names + cap, all[i].name, l); e[n++] = (struct units_entry){ .mtime = all[i].mtime, .source = all[i].size, .name = (uint32_t)cap, .name_length = (uint32_t)l, .at = i }; cap += l; }
	h.count = (uint32_t)n; h.name_bytes = (uint32_t)cap; uint64_t at = sizeof h + n * sizeof *e + cap; int fd, status = 1;
	snprintf(part, sizeof part, "%s.new", argv[2]); FILE *f = fopen(part, "we"); static const char zero[16];
	if (!f) { fprintf(stderr, "entropy-units: cannot write %s: %s\n", part, strerror(errno)); goto done; }
	fseek(f, (long)at, SEEK_SET);
	for (size_t i = 0; i < n; i++) {
		struct stat st; snprintf(out, sizeof out, "%s/%zu", tmp, (size_t)e[i].at); fd = open(out, O_RDONLY | O_CLOEXEC); if (fd < 0 || fstat(fd, &st) || st.st_size < 64) { fprintf(stderr, "entropy-units: %.*s was not compiled\n", (int)e[i].name_length, names + e[i].name); goto done; }
		size_t pad = (size_t)(-at & 15); fwrite(zero, 1, pad, f); at += pad;
		char *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); if (m == MAP_FAILED) goto done;
		fwrite(m, 1, (size_t)st.st_size, f); munmap(m, (size_t)st.st_size); e[i].at = at; e[i].size = (uint64_t)st.st_size; at += (uint64_t)st.st_size;
	}
	rewind(f); fwrite(&h, sizeof h, 1, f); fwrite(e, sizeof *e, n, f); fwrite(names, 1, cap, f);
	if (fflush(f) || ferror(f) || fsync(fileno(f)) || fchmod(fileno(f), 0644) || rename(part, argv[2])) { fprintf(stderr, "entropy-units: cannot write %s: %s\n", argv[2], strerror(errno)); goto done; }
	printf("%zu files, %.1f MB%s\n", n, (double)at / 1e6, bad ? " (some were left out)" : ""); status = 0;
done:
	for (size_t i = 0; i < count; i++) { snprintf(out, sizeof out, "%s/%zu", tmp, i); unlink(out); }
	rmdir(tmp); if (status) unlink(part); return status;
}
