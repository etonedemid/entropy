/* The start-up cover: the console's red log, carried on into the desktop.
 *
 * It starts with the person's session, waits for the compositor, and puts the very same characters the
 * console showed back on screen, then keeps adding real journal lines while the desktop loads underneath.
 * Once the log has stood for a moment the letters are pulled into a spinning galaxy (whirl.h), and when the shell says
 * "reveal", the galaxy opens and the desktop is there. So the whirl fills the time the desktop needs anyway.
 * A few hundred kilobytes and no toolkit, so it is up within a frame or two of the compositor.
 *
 * The shell and it speak a small protocol: a line "reveal" on $XDG_RUNTIME_DIR/hypr/INSTANCE/startup-cover.sock, and the
 * connection closing says the reveal is over.
 *
 *   entropy-cover                                 the start-up cover
 *   entropy-cover bang                            the big bang once more (bang.h); a new account gets it at its first start
 *   entropy-cover goodbye [--restart]             the galaxy whirls in over the desktop and stays (goodbye.h)
 *   entropy-cover goodbye dark [--restart]        lets it fall into the dark, showing it first if need be, and returns then
 *   entropy-cover goodbye back                    the computer stays on after all: the desktop again */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include "cursor-shape.h"
#include "layer-shell.h"
#include "shortcuts.h"
#include "log.h"

#define CELL_W 16
#define CELL_H 32
#define DARK_FRAMES 7         /* Hyprland shows a new monitor's first five frames at twice the size: they stay black */
#define READ_MS 350          /* the log stands this long before the letters go */
#define GIVE_UP_MS 10000     /* the desktop shows after this long whatever the shell says */
#define MAX_COLS 512
#define MAX_ROWS 256

static const unsigned char font[] = {
#embed "font.bin"
};
#define GLYPH 68             /* code point (4), 32 rows of 2 bytes */

struct cell { uint32_t ch; uint8_t color; };
static struct cell grid[MAX_ROWS][MAX_COLS];
static int cols, rows, used;                   /* used: lines filled from the top */
static uint32_t palette[16] = { 0x040202, 0xff4848, 0xe01414, 0xff7a3c, 0x7a1a1c, 0xa02028, 0xb03032, 0xc42a2a,
                                0x6e2224, 0xffe8e0, 0xff3030, 0xffb060, 0x9a2a2c, 0xd04048, 0xe05050, 0xff6a60 };
static double captured;                        /* wall clock of the captured console, 0 without one */

struct whirl; struct word;
struct buffer { struct wl_buffer *wl; uint32_t *px; bool busy; };
struct screen {
	struct screen *next; struct wl_output *output; uint32_t name; int told, scale;      /* the scale the monitor has, and the one the pictures were made for */
	struct wl_surface *surface; struct zwlr_layer_surface_v1 *layer; struct wl_callback *frame;
	int w, h; struct buffer buf[2]; uint8_t *mem; size_t size; bool ready, dirty, open, last, gone, alone; int dark; struct whirl *whirl; struct word *word;
};
static struct screen *screens;
static bool leaving, is_dark; static double left_at, fall_at, back_at; static char words[160] = "Goodbye.";      /* the goodbye */
static struct wl_compositor *compositor; static struct wl_shm *shm; static struct zwlr_layer_shell_v1 *shell; static struct wp_cursor_shape_manager_v1 *shapes;
static struct wl_seat *seat; static struct wl_pointer *pointer; static struct zwp_keyboard_shortcuts_inhibit_manager_v1 *shortcuts;
static double shown_at, pull_at, reveal_at; static bool done, reduce_motion;      /* the first picture, the letters going, the galaxy opening */
static char instance[256];                    /* the compositor's folder below XDG_RUNTIME_DIR/hypr */

/* A path, or false when it does not fit: half a path is another file. */
__attribute__((format(printf, 3, 4))) static bool path_at(char *out, size_t cap, const char *form, ...) {
	va_list a; va_start(a, form); int n = vsnprintf(out, cap, form, a); va_end(a);
	if (n >= 0 && (size_t)n < cap) return true;
	*out = 0; return false;
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }

static const unsigned char *glyph(uint32_t c) {
	size_t lo = 0, hi = sizeof font / GLYPH;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2; uint32_t v; memcpy(&v, font + mid * GLYPH, 4);
		if (v == c) return font + mid * GLYPH + 4;
		if (v < c) lo = mid + 1; else hi = mid;
	}
	return NULL;
}

/* ---- the text ---- */
static void load_console(void) {
	static uint8_t a[4 + MAX_ROWS * MAX_COLS * 2]; static uint32_t u[MAX_ROWS * MAX_COLS]; double at = log_captured();
	int fd = at > 0 ? open(CONSOLE, O_RDONLY | O_CLOEXEC) : -1; if (fd < 0) return;
	size_t want = 0; ssize_t n = read(fd, a, 4);
	if (n == 4 && a[0] && a[1]) want = (size_t)a[0] * a[1];
	if (!want || read(fd, a + 4, want * 2) != (ssize_t)(want * 2)) { close(fd); return; }
	bool uni = read(fd, u, want * 4) == (ssize_t)(want * 4); close(fd);
	captured = at; rows = a[0]; cols = a[1];
	for (int y = 0; y < rows; y++) for (int x = 0; x < cols; x++) {
		int i = y * cols + x; grid[y][x].ch = uni ? u[i] : a[4 + i * 2]; grid[y][x].color = a[4 + i * 2 + 1] & 15;
		if (grid[y][x].ch > ' ') used = y + 1;
	}
	for (int k = 0; k < 3; k++) {
		char path[64], buf[256] = ""; snprintf(path, sizeof path, "/sys/module/vt/parameters/default_%s", (const char *[]){ "red", "grn", "blu" }[k]);
		int p = open(path, O_RDONLY | O_CLOEXEC); if (p < 0) return;
		if (read(p, buf, sizeof buf - 1) > 0) { char *q = buf; for (int i = 0; i < 16; i++) { uint32_t v = (uint32_t)strtol(q, &q, 10) & 255; if (*q == ',') q++;
			palette[i] = (palette[i] & ~(0xffu << (16 - 8 * k))) | v << (16 - 8 * k); } }
		close(p);
	}
}
static void add_line(const char *s) {
	static const uint8_t shade[5] = { 7, 7, 2, 15, 9 }; uint8_t color = 7;      /* bytes 1-4 in the text pick these */
	if (!rows) return;
	if (used == rows) { memmove(grid[0], grid[1], sizeof grid[0] * (size_t)(rows - 1)); used--; }
	struct cell *line = grid[used++]; memset(line, 0, sizeof grid[0]);
	for (int x = 0; x < cols && *s; x++) {
		unsigned char c = (unsigned char)*s; uint32_t v = c; int more = 0;
		if (c >= 1 && c <= 4) { color = shade[c]; s++; x--; continue; }
		if (c >= 0xf0) { v = c & 7; more = 3; } else if (c >= 0xe0) { v = c & 15; more = 2; } else if (c >= 0xc0) { v = c & 31; more = 1; }
		for (s++; more-- && (*s & 0xc0) == 0x80; s++) v = v << 6 | (*s & 63);
		line[x].ch = v < ' ' ? ' ' : v; line[x].color = color;
	}
	for (struct screen *o = screens; o; o = o->next) o->dirty = true;
}

/* ---- drawing ---- */
static uint32_t noise(uint32_t x, uint32_t y) { uint32_t h = x * 374761393u + y * 668265263u; h = (h ^ h >> 13) * 1274126177u; return (h ^ h >> 16) & 0xffff; }

static struct buffer *next_buffer(struct screen *o) { for (int i = 0; i < 2; i++) if (!o->buf[i].busy) return &o->buf[i]; return NULL; }

static int zoom(struct screen *o) { int c = cols ? cols : 1, r = rows ? rows : 1, a = o->w * o->scale / (c * CELL_W), b = o->h * o->scale / (r * CELL_H); a = a < b ? a : b; return a > 1 ? a : 1; }
static void draw_text(struct screen *o, uint32_t *px) {
	int W = o->w * o->scale, H = o->h * o->scale; uint32_t bg = 0xff000000 | palette[0];
	for (int i = 0; i < W * H; i++) px[i] = bg;
	int z = zoom(o);
	for (int y = 0; y < used; y++) for (int x = 0; x < cols; x++) {
		if (grid[y][x].ch <= ' ') continue;
		const unsigned char *g = glyph(grid[y][x].ch); if (!g) continue;
		uint32_t c = 0xff000000 | palette[grid[y][x].color];
		for (int r = 0; r < CELL_H * z; r++) {
			int py = y * CELL_H * z + r; if (py >= H) break;
			unsigned bits = (unsigned)(g[(r / z) * 2] << 8 | g[(r / z) * 2 + 1]); if (!bits) continue;
			for (int b = 0; b < CELL_W * z; b++) { int pxx = x * CELL_W * z + b; if (pxx < W && bits >> (15 - b / z) & 1) px[py * W + pxx] = c; }
		}
	}
}
#include "whirl.h"
#include "goodbye.h"
static void pointer_shows(bool yes);
#include "bang.h"
static void release(void *d, struct wl_buffer *b) { (void)b; ((struct buffer *)d)->busy = false; }
static const struct wl_buffer_listener buffer_listener = { release };
static void frame_done(void *d, struct wl_callback *cb, uint32_t t);
static const struct wl_callback_listener frame_listener = { frame_done };

static void paint_goodbye(struct screen *o) {
	double t = now(); struct buffer *b = o->gone ? NULL : next_buffer(o); int W = o->w * o->scale, H = o->h * o->scale; if (!b) return;
	if (!o->whirl && (o->whirl = calloc(1, sizeof *o->whirl)) && (o->word = calloc(1, sizeof *o->word))) { whirl_plan(o->whirl, W, H, 1); word_plan(o->word, o->whirl, W, H, words); t = now(); }
	if (!o->whirl || !o->word) exit(1);
	if (left_at <= 0) left_at = t;
	double at = t - left_at; if (back_at > 0) { double from = back_at - left_at; at = (from < CLOSE_MS ? from : CLOSE_MS) - (t - back_at); }
	bool falls = fall_at > 0 && t >= fall_at && back_at <= 0;
	if (reduce_motion && !falls) at = back_at > 0 ? -1 : STAND_MS;
	if (back_at > 0 && at <= 0) { memset(b->px, 0, (size_t)W * (size_t)H * 4); done = true; }
	else if (o->last || (falls && reduce_motion) || !goodbye_draw(o->whirl, o->word, b->px, W, H, (float)at, falls ? (float)(t - fall_at) : -1)) { for (int i = 0; i < W * H; i++) b->px[i] = 0xff000000; o->last = true; }
	wl_surface_attach(o->surface, b->wl, 0, 0); wl_surface_damage_buffer(o->surface, 0, 0, INT32_MAX, INT32_MAX);
	o->frame = wl_surface_frame(o->surface); wl_callback_add_listener(o->frame, &frame_listener, o); b->busy = true; wl_surface_commit(o->surface);
}
static void paint_bang(struct screen *o) {
	double t = now(); static double last; if (o == bang.main) { if (!bang_moves(t) && t - last < 33) return; last = t; }      /* waiting, thirty pictures a second do */
	struct buffer *b = next_buffer(o); int W = o->w * o->scale, H = o->h * o->scale; if (!b) return;
	if (!bang_draw(o, b->px, W, H, t)) exit(1);
	wl_surface_attach(o->surface, b->wl, 0, 0); wl_surface_damage_buffer(o->surface, 0, 0, INT32_MAX, INT32_MAX);
	o->frame = wl_surface_frame(o->surface); wl_callback_add_listener(o->frame, &frame_listener, o); b->busy = true; wl_surface_commit(o->surface);
}
static void paint(struct screen *o) {
	if (!o->ready || o->frame) return;
	if (leaving) { paint_goodbye(o); return; }
	if (bang.phase > LOG) { paint_bang(o); return; }
	double t = now(); bool going = pull_at > 0 && t >= pull_at, over = reveal_at > 0 && reduce_motion;
	if (!going && !over && !o->dirty) return;
	struct buffer *b = next_buffer(o); if (!b) return;
	int W = o->w * o->scale, H = o->h * o->scale; int x = 0, y = 0, w = INT32_MAX, h = INT32_MAX;
	if (over) memset(b->px, 0, (size_t)W * (size_t)H * 4);
	else if (going) {
		if (!o->whirl && (o->whirl = calloc(1, sizeof *o->whirl))) whirl_plan(o->whirl, W, H, zoom(o));
		if (!o->whirl || !whirl_draw(o->whirl, b->px, W, H, (float)(t - pull_at), reveal_at > 0 ? (float)(t - reveal_at) : -1)) over = true;
		else { x = o->whirl->cx0; y = o->whirl->cy0; w = o->whirl->cx1 - x; h = o->whirl->cy1 - y; }
		if (over) memset(b->px, 0, (size_t)W * (size_t)H * 4);
	} else if (o->dark < DARK_FRAMES) { for (int i = 0; i < W * H; i++) b->px[i] = 0xff000000 | palette[0]; o->dark++; }
	else { draw_text(o, b->px); o->dirty = false; if (shown_at <= 0) shown_at = t; }
	if (reveal_at > 0 && t >= reveal_at) wl_surface_set_opaque_region(o->surface, NULL);
	if (reveal_at > 0 && t - reveal_at > OPEN_MS * .55 && !o->open) {      /* the desktop shows: clicks are for it */
		struct wl_region *none = wl_compositor_create_region(compositor); wl_surface_set_input_region(o->surface, none); wl_region_destroy(none); o->open = true;
	}
	wl_surface_attach(o->surface, b->wl, 0, 0); if (w > 0 && h > 0) wl_surface_damage_buffer(o->surface, x, y, w, h);
	o->frame = wl_surface_frame(o->surface); wl_callback_add_listener(o->frame, &frame_listener, o);
	b->busy = true; wl_surface_commit(o->surface);
	if (over) done = true;
}
/* The desktop said it is there, so this start did not fail. */
static void arrived(void) { int fd = open("/var/lib/entropy/boot/tries", O_WRONLY | O_TRUNC | O_CLOEXEC); if (fd >= 0) close(fd); }
/* The letters go, once the log has stood for a moment. */
static void pull(void) { if (pull_at > 0 || reduce_motion || bang.phase) return; double t = now(), read = (shown_at > 0 ? shown_at : t) + READ_MS; pull_at = t > read ? t : read; }
static int socket_at(const char *name, bool ours_) {      /* a socket in the compositor's folder: ours to listen on, or somebody's to talk to */
	struct sockaddr_un a = { .sun_family = AF_UNIX }; if (!*instance || !path_at(a.sun_path, sizeof a.sun_path, "%s/%s", instance, name)) return -1;
	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | (ours_ ? SOCK_NONBLOCK : 0), 0); if (s < 0) return -1;
	if (ours_) unlink(a.sun_path);
	if (ours_ ? bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4) : connect(s, (struct sockaddr *)&a, sizeof a)) { close(s); return -1; }
	return s;
}
static bool compositor_says(const char *ask, const char *want) {
	char answer[256] = ""; int s = socket_at(".socket.sock", false); if (s < 0) return false;
	struct pollfd w = { s, POLLIN, 0 }; if (write(s, ask, strlen(ask)) > 0 && poll(&w, 1, 200) > 0) { ssize_t n = read(s, answer, sizeof answer - 1); if (n > 0) answer[n] = 0; }
	close(s); return want && strstr(answer, want);
}
static void pointer_shows(bool yes) { compositor_says(yes ? "/eval hl.config({ cursor = { invisible = false } })" : "/eval hl.config({ cursor = { invisible = true } })", NULL); }
/* The galaxy opens as soon as it is one: now the pointer may show, which 10-desktop.lua has hidden since the compositor started. */
static void reveal(void) {
	pull(); double t = now(), whole = pull_at + GATHER_MS * .94; int fd; reveal_at = reduce_motion || t > whole ? t : whole; char p[300];
	if (!*instance || !path_at(p, sizeof p, "%s/arrived", instance)) return;
	fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) close(fd);
	pointer_shows(true);
}
static void frame_done(void *d, struct wl_callback *cb, uint32_t t) {
	(void)t; struct screen *o = d; wl_callback_destroy(cb); o->frame = NULL;
	if (o->last) { o->gone = is_dark = true; for (struct screen *k = screens; k; k = k->next) if (k->ready && !k->gone) is_dark = false; }      /* the black is on the screen now */
	paint(o);
}

/* ---- Wayland ---- */
static void unmake(struct screen *o) {
	for (int i = 0; i < 2; i++) { if (o->buf[i].wl) wl_buffer_destroy(o->buf[i].wl); o->buf[i] = (struct buffer){ 0 }; }
	if (o->mem) munmap(o->mem, o->size);
	o->mem = NULL; o->size = 0;
	/* Whirl and words were laid out for the old size. */
	if (o->whirl) free(o->whirl->star);
	if (o->word) free(o->word->mote);
	free(o->whirl); free(o->word); o->whirl = NULL; o->word = NULL;
}
/* Two pictures of W by H points in the monitor's scale. Everything that draws goes by o->w, o->h and o->scale: they change here only. */
static void make(struct screen *o, uint32_t w, uint32_t h) {
	const uint32_t most = 1 << 15; uint32_t by = (uint32_t)o->told; if (w > most || h > most || by > 16) exit(1);
	size_t size = (size_t)w * by * h * by * 4; if (size > INT32_MAX / 2) exit(1);      /* the protocol counts in int32_t */
	unmake(o); o->w = (int)w; o->h = (int)h; o->scale = o->told; int32_t W = o->w * o->scale, H = o->h * o->scale;
	wl_surface_set_buffer_scale(o->surface, o->scale);
	int fd = memfd_create("entropy-cover", MFD_CLOEXEC); if (fd < 0 || ftruncate(fd, (off_t)(size * 2))) exit(1);
	uint8_t *mem = mmap(NULL, size * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (mem == MAP_FAILED) exit(1);
	o->mem = mem; o->size = size * 2;
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)(size * 2)); close(fd);
	for (int i = 0; i < 2; i++) {
		o->buf[i].wl = wl_shm_pool_create_buffer(pool, (int32_t)(size * (size_t)i), W, H, W * 4, WL_SHM_FORMAT_ARGB8888);
		o->buf[i].px = (uint32_t *)(mem + size * (size_t)i); o->buf[i].busy = false; wl_buffer_add_listener(o->buf[i].wl, &buffer_listener, &o->buf[i]);
	}
	wl_shm_pool_destroy(pool);
}
static void configure(void *d, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h) {
	struct screen *o = d; zwlr_layer_surface_v1_ack_configure(l, serial);
	if (!w || !h || (o->ready && (int)w == o->w && (int)h == o->h && o->told == o->scale)) return;
	make(o, w, h);
	if (!rows) { cols = o->w * o->scale / CELL_W; rows = o->h * o->scale / CELL_H; if (cols > MAX_COLS) cols = MAX_COLS; if (rows > MAX_ROWS) rows = MAX_ROWS; }
	struct wl_region *all = wl_compositor_create_region(compositor); wl_region_add(all, 0, 0, (int32_t)w, (int32_t)h);
	if (!leaving && !bang.again) wl_surface_set_opaque_region(o->surface, all);
	/* Nor does the Super key open the start menu over it. */
	if ((leaving || bang.phase) && shortcuts && seat && !o->alone) { zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(shortcuts, o->surface, seat); o->alone = true; }
	wl_region_destroy(all); o->ready = o->dirty = true; paint(o);
}
static void closed(void *d, struct zwlr_layer_surface_v1 *l) { (void)l; ((struct screen *)d)->ready = false; }
static const struct zwlr_layer_surface_v1_listener layer_listener = { configure, closed };

static void show(struct screen *o) {
	if (o->surface || !compositor || !shell || !shm) return;
	o->surface = wl_compositor_create_surface(compositor);
	o->layer = zwlr_layer_shell_v1_get_layer_surface(shell, o->surface, o->output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, leaving ? "entropy-shutdown" : "entropy-background");
	if (leaving || bang.phase) zwlr_layer_surface_v1_set_keyboard_interactivity(o->layer, 1);      /* no key reaches a program any more */
	zwlr_layer_surface_v1_set_anchor(o->layer, 15); zwlr_layer_surface_v1_set_exclusive_zone(o->layer, -1);
	zwlr_layer_surface_v1_add_listener(o->layer, &layer_listener, o); wl_surface_commit(o->surface);
}
static void o_geometry(void *d, struct wl_output *o, int32_t a, int32_t b, int32_t c, int32_t e, int32_t f, const char *g, const char *h, int32_t i) { (void)d;(void)o;(void)a;(void)b;(void)c;(void)e;(void)f;(void)g;(void)h;(void)i; }
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r) { (void)d;(void)o;(void)f;(void)w;(void)h;(void)r; }
/* A monitor can get another scale while the cover is up, by hyprctl reload for one: at the same size in points no configure follows. */
static void o_done(void *d, struct wl_output *out) {
	(void)out; struct screen *o = d; show(o);
	if (o->ready && !o->gone && o->told != o->scale) { make(o, (uint32_t)o->w, (uint32_t)o->h); o->dirty = true; paint(o); }
}
static void o_scale(void *d, struct wl_output *o, int32_t s) { (void)o; ((struct screen *)d)->told = s > 0 ? s : 1; }
static void o_name(void *d, struct wl_output *o, const char *n) { (void)d;(void)o;(void)n; }
static const struct wl_output_listener output_listener = { o_geometry, o_mode, o_done, o_scale, o_name, o_name };

/* No pointer over the cover, as there was none over the console; only the big bang can use one. */
static int point_x, point_y; static struct wl_surface *under;
static bool at_main(void) { return bang.phase && bang.main && under == bang.main->surface; }
static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *f, wl_fixed_t x, wl_fixed_t y) {
	(void)d; under = f; point_x = wl_fixed_to_int(x); point_y = wl_fixed_to_int(y); if (!bang.phase || !shapes) { wl_pointer_set_cursor(p, serial, NULL, 0, 0); return; }
	struct wp_cursor_shape_device_v1 *v = wp_cursor_shape_manager_v1_get_pointer(shapes, p); wp_cursor_shape_device_v1_set_shape(v, serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT); wp_cursor_shape_device_v1_destroy(v);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f) { (void)d;(void)p;(void)s;(void)f; under = NULL; }
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) { (void)d;(void)p;(void)t; point_x = wl_fixed_to_int(x); point_y = wl_fixed_to_int(y); if (at_main()) pointed(point_x, point_y, false); }
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) { (void)d;(void)p;(void)s;(void)t; if (st && b == 0x110 && at_main()) pointed(point_x, point_y, true); }
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d;(void)p;(void)t; static double turned_; if (a || !at_main()) return; turned_ += wl_fixed_to_double(v); while (fabs(turned_) >= 10) { move(turned_ < 0 ? -1 : 1); turned_ -= turned_ < 0 ? -10 : 10; } }
static const struct wl_pointer_listener pointer_listener = { .enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis };
static struct xkb_context *xkb; static struct xkb_keymap *keymap; static struct xkb_state *keys; static struct wl_keyboard *keyboard;
static void k_map(void *d, struct wl_keyboard *k, uint32_t format, int32_t fd, uint32_t size) {
	(void)d;(void)k; char *m = format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 ? mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED; close(fd); if (m == MAP_FAILED) return;
	if (!xkb) xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (keys) { xkb_state_unref(keys); keys = NULL; }
	if (keymap) xkb_keymap_unref(keymap);
	keymap = xkb ? xkb_keymap_new_from_buffer(xkb, m, strnlen(m, size), XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL; if (keymap) keys = xkb_state_new(keymap);
	munmap(m, size);
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f, struct wl_array *a) { (void)d;(void)k;(void)s;(void)f;(void)a; }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f) { (void)d;(void)k;(void)s;(void)f; bang.held = 0; }
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st) {
	(void)d;(void)k;(void)s;(void)t; if (!keys) return;
	xkb_keysym_t y = xkb_state_key_get_one_sym(keys, key + 8); char text[16] = ""; if (st != WL_KEYBOARD_KEY_STATE_PRESSED) { bang.held = 0; return; }
	if (xkb_state_mod_name_is_active(keys, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) <= 0 && xkb_state_mod_name_is_active(keys, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) <= 0) xkb_state_key_get_utf8(keys, key + 8, text, sizeof text);
	bool again = y == XKB_KEY_Up || y == XKB_KEY_Down || y == XKB_KEY_BackSpace; bang.held = again && bang.phase == ASK ? y : 0; bang.repeat = now() + 380; pressed(y, text);
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t down, uint32_t latched, uint32_t locked, uint32_t group) { (void)d;(void)k;(void)s; if (keys) xkb_state_update_mask(keys, down, latched, locked, 0, 0, group); }
static void k_rate(void *d, struct wl_keyboard *k, int32_t r, int32_t w) { (void)d;(void)k;(void)r;(void)w; }
static const struct wl_keyboard_listener keyboard_listener = { k_map, k_enter, k_leave, k_key, k_mods, k_rate };
static void s_caps(void *d, struct wl_seat *s, uint32_t caps) {
	(void)d; if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer) { pointer = wl_seat_get_pointer(s); wl_pointer_add_listener(pointer, &pointer_listener, NULL); }
	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard && bang.phase) { keyboard = wl_seat_get_keyboard(s); wl_keyboard_add_listener(keyboard, &keyboard_listener, NULL); }
}
static const struct wl_seat_listener seat_listener = { .capabilities = s_caps };

static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v) {
	(void)d;
	if (!strcmp(i, wl_compositor_interface.name)) compositor = wl_registry_bind(r, name, &wl_compositor_interface, v < 4 ? v : 4);
	else if (!strcmp(i, wl_shm_interface.name)) shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(i, zwlr_layer_shell_v1_interface.name)) shell = wl_registry_bind(r, name, &zwlr_layer_shell_v1_interface, 1);
	else if (!strcmp(i, zwp_keyboard_shortcuts_inhibit_manager_v1_interface.name)) shortcuts = wl_registry_bind(r, name, &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, 1);
	else if (!strcmp(i, wp_cursor_shape_manager_v1_interface.name)) shapes = wl_registry_bind(r, name, &wp_cursor_shape_manager_v1_interface, 1);
	else if (!strcmp(i, wl_seat_interface.name)) { seat = wl_registry_bind(r, name, &wl_seat_interface, 1); wl_seat_add_listener(seat, &seat_listener, NULL); }
	else if (!strcmp(i, wl_output_interface.name)) {
		struct screen *o = calloc(1, sizeof *o); if (!o) exit(1);
		o->name = name; o->told = o->scale = 1; o->output = wl_registry_bind(r, name, &wl_output_interface, v < 4 ? v : 4); o->next = screens; screens = o;
		wl_output_add_listener(o->output, &output_listener, o);
	}
}
static void global_remove(void *d, struct wl_registry *r, uint32_t name) { (void)d;(void)r; for (struct screen *o = screens; o; o = o->next) if (o->name == name) o->ready = false; }
static const struct wl_registry_listener registry_listener = { global, global_remove };

/* The questions stand on the largest screen; the others only show the galaxy. */
static void bang_main(void) { if (bang.main && bang.main->ready) return; bang.main = NULL; for (struct screen *o = screens; o; o = o->next) if (o->ready && (!bang.main || o->w * o->h > bang.main->w * bang.main->h)) bang.main = o; }
/* ---- the outside ---- */
/* It reads the log meanwhile, so the first picture already ends where the console's did. */
static struct wl_display *wait_for_compositor(const char *run, int *log) {
	int in = inotify_init1(IN_CLOEXEC | IN_NONBLOCK); inotify_add_watch(in, run, IN_CREATE); double t0 = now();
	while (now() - t0 < 30000) {
		for (int i = 0; i < 10; i++) { char n[32]; snprintf(n, sizeof n, "wayland-%d", i); struct wl_display *d = wl_display_connect(n); if (d) { close(in); return d; } }
		struct pollfd p[2] = { { in, POLLIN, 0 }, { *log, POLLIN, 0 } }; poll(p, 2, 250);
		if (*log >= 0 && p[1].revents && !log_read(*log, add_line)) { close(*log); *log = -1; }
		if (p[0].revents) { char junk[4096]; while (read(in, junk, sizeof junk) > 0) {} usleep(4000); }
	}
	return NULL;
}
/* The newest compositor instance's folder. */
static bool find_instance(const char *run) {
	char dir[128]; DIR *d = path_at(dir, sizeof dir, "%s/hypr", run) ? opendir(dir) : NULL; if (!d) return false;
	struct dirent *e; char best[120] = ""; time_t when = 0;
	while ((e = readdir(d))) { char p[512]; struct stat st; if (e->d_name[0] != '.' && strlen(e->d_name) < sizeof best && path_at(p, sizeof p, "%s/%s", dir, e->d_name) && !stat(p, &st) && S_ISDIR(st.st_mode) && st.st_mtime >= when) { when = st.st_mtime; snprintf(best, sizeof best, "%s", e->d_name); } }
	closedir(d); if (!*best) return false;
	return path_at(instance, sizeof instance, "%s/%s", dir, best);
}
static int listen_for_shell(const char *run) { return find_instance(run) ? socket_at("startup-cover.sock", true) : -1; }
static bool ours(void) {
	/* If an upgrade brought back a cover of the shell's own, leave the screen to that one. */
	char buf[2048] = ""; int fd = open("/usr/share/entropy/desktop/shell/startup-cover.qml", O_RDONLY | O_CLOEXEC); if (fd < 0) return true;
	ssize_t n = read(fd, buf, sizeof buf - 1); close(fd); return n <= 0 || strstr(buf, "entropy-cover") != NULL;
}
/* ---- the goodbye ---- */
/* One line of goodbye.txt, never the last one again. For a restart, one of those meant for it. */
static void pick_words(bool restart) {
	const char *home = getenv("HOME"), *state = getenv("XDG_STATE_HOME"); char path[PATH_MAX], folder[PATH_MAX], last[160] = "", l[160]; FILE *f = NULL; static char all[64][160]; int n = 0; unsigned luck = (unsigned)now();
	if (home && path_at(path, sizeof path, "%s/.config/entropy/goodbye.txt", home)) f = fopen(path, "re");
	if (!f) f = fopen("/usr/share/entropy/goodbye.txt", "re");
	for (int pass = 0; f && pass < 2 && !n; pass++, rewind(f)) while (n < 64 && fgets(l, sizeof l, f)) {      /* a list without lines for a restart: any of them */
		l[strcspn(l, "\r\n")] = 0; bool r = !strncmp(l, "restart:", 8); char *s = r ? l + 8 : l; while (*s == ' ') s++;
		if (*s && *s != '#' && r == (restart && !pass)) snprintf(all[n++], sizeof *all, "%s", s);
	}
	if (f) fclose(f);
	if (!n) return;
	bool known = state && *state ? path_at(folder, sizeof folder, "%s/entropy", state) : home && path_at(folder, sizeof folder, "%s/.local/state/entropy", home);
	if (known) mkdir(folder, 0755);
	known = known && path_at(path, sizeof path, "%s/goodbye", folder); f = known ? fopen(path, "re") : NULL; if (f) { if (fgets(last, sizeof last, f)) last[strcspn(last, "\n")] = 0; fclose(f); }
	(void)!getrandom(&luck, sizeof luck, 0); int i = (int)(luck % (unsigned)n); if (n > 1 && !strcmp(all[i], last)) i = (i + 1 + (int)(luck / 7 % (unsigned)(n - 1))) % n;
	snprintf(words, sizeof words, "%s", all[i]); f = known ? fopen(path, "we") : NULL; if (f) { fprintf(f, "%s\n", words); fclose(f); }
}
/* entropy-system asks for the goodbye without saying what comes after it. */
static bool restarting(void) {
	DIR *d = opendir("/proc"); struct dirent *e; bool yes = false; if (!d) return false;
	while (!yes && (e = readdir(d))) {
		char p[300], b[400]; if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
		snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name); int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
		ssize_t n = read(fd, b, sizeof b - 1); close(fd); if (n <= 0) continue;
		b[n] = 0; for (ssize_t i = 0; i < n; i++) if (!b[i]) b[i] = ' ';
		char *s = strstr(b, "entropy-system "); yes = s && (!strncmp(s + 15, "reboot", 6) || !strncmp(s + 15, "firmware", 8));
	}
	closedir(d); return yes;
}
static int goodbye(int argc, char **argv, const char *run) {
	bool fall = false, back = false, restart = false; int told = -1, pipes[2] = { -1, -1 }, guests[4] = { -1, -1, -1, -1 };
	for (int i = 0; i < argc; i++) { if (!strcmp(argv[i], "dark")) fall = true; else if (!strcmp(argv[i], "back")) back = true; else if (!strcmp(argv[i], "--restart")) restart = true; }
	if (!find_instance(run)) return 1;
	int s = socket_at("goodbye.sock", false);
	if (s >= 0) {      /* it is up already: pass it on, and for the dark wait until it is there */
		struct pollfd p = { s, POLLIN, 0 }; char junk[8]; const char *say = fall ? "dark" : back ? "back" : "show";
		if (write(s, say, 4) != 4) return 1;
		return fall && (poll(&p, 1, 6000) <= 0 || read(s, junk, sizeof junk) <= 0);
	}
	if (back) return 0;
	if (fall) {      /* the caller goes on when it is dark, and the dark stays until the compositor is gone */
		if (pipe2(pipes, O_CLOEXEC)) return 1;
		pid_t p = fork(); if (p < 0) return 1;
		if (p) { struct pollfd w = { pipes[0], POLLIN, 0 }; char c; close(pipes[1]); return poll(&w, 1, 6000) <= 0 || read(pipes[0], &c, 1) != 1; }
		close(pipes[0]); told = pipes[1]; setsid();
	}
	signal(SIGTERM, SIG_IGN); signal(SIGHUP, SIG_IGN); signal(SIGINT, SIG_IGN);
	int in = socket_at("goodbye.sock", true); leaving = true; reduce_motion = compositor_says("/getoption animations:enabled", "int: 0") || compositor_says("/getoption animations:enabled", "bool: false"); pick_words(restart || restarting());
	struct wl_display *dpy = wl_display_connect(NULL); for (int i = 0; !dpy && i < 10; i++) { char n[32]; snprintf(n, sizeof n, "wayland-%d", i); dpy = wl_display_connect(n); }
	if (!dpy) return 1;
	struct wl_registry *reg = wl_display_get_registry(dpy); wl_registry_add_listener(reg, &registry_listener, NULL);
	wl_display_roundtrip(dpy); wl_display_roundtrip(dpy); if (!shell || !screens) return 1;
	pointer_shows(false); double t0 = now(); char path[300]; bool named = path_at(path, sizeof path, "%s/goodbye.sock", instance);
	while (!done) {
		double t = now(); if (fall && fall_at <= 0 && left_at > 0) fall_at = t > left_at + STAND_MS ? t : left_at + STAND_MS;
		if (!fall && back_at <= 0 && t - t0 > 15000) back_at = t;      /* nobody turned it off */
		if (is_dark) { if (told >= 0) { (void)!write(told, "d", 1); close(told); told = -1; } for (int i = 0; i < 4; i++) if (guests[i] >= 0) { (void)!write(guests[i], "dark", 4); close(guests[i]); guests[i] = -1; } if (t - fall_at > 40000) break; }
		for (struct screen *o = screens; o; o = o->next) paint(o);
		while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
		wl_display_flush(dpy);
		struct pollfd p[2] = { { wl_display_get_fd(dpy), POLLIN, 0 }, { in, POLLIN, 0 } };
		if (poll(p, 2, is_dark ? 250 : 8) < 0 && errno != EINTR) { wl_display_cancel_read(dpy); break; }
		if (p[0].revents & (POLLERR | POLLHUP)) { wl_display_cancel_read(dpy); break; }
		if (p[0].revents & POLLIN) wl_display_read_events(dpy); else wl_display_cancel_read(dpy);
		if (wl_display_dispatch_pending(dpy) < 0) break;
		if (in >= 0 && p[1].revents & POLLIN) {
			int g = accept4(in, NULL, NULL, SOCK_CLOEXEC); char b[16] = ""; struct pollfd w = { g, POLLIN, 0 }; if (g < 0) continue;
			if (poll(&w, 1, 100) > 0) (void)!read(g, b, sizeof b - 1);
			if (!strncmp(b, "dark", 4)) { fall = true; back_at = 0; for (int i = 0; i < 4; i++) if (guests[i] < 0) { guests[i] = g; g = -1; break; } }
			else if (!strncmp(b, "back", 4) && !fall && back_at <= 0) back_at = now();
			if (g >= 0) close(g);
		}
	}
	if (named) unlink(path);
	if (back_at > 0) pointer_shows(true);
	wl_display_flush(dpy); wl_display_roundtrip(dpy); return 0;
}
int main(int argc, char **argv) {
	const char *run = getenv("XDG_RUNTIME_DIR"); if (!run) return 0;
	if (argc > 1 && !strcmp(argv[1], "goodbye")) { signal(SIGPIPE, SIG_IGN); return goodbye(argc - 2, argv + 2, run); }
	bool again = argc > 1 && !strcmp(argv[1], "bang"); if (!again && !ours()) return 0;
	signal(SIGPIPE, SIG_IGN); signal(SIGCHLD, SIG_IGN); if (!again) load_console();
	reduce_motion = getenv("ENTROPY_REDUCE_MOTION") || !strcmp(answer("motion", "on"), "still") || !access(home_file(".local/state/entropy/toggles/hypr/no-animations.lua"), F_OK); if (again || bang_due()) bang_begin(again);
	pid_t child = again ? -1 : 0; int log = rows ? log_open(captured, rows, &child) : -1;
	struct wl_display *dpy = wait_for_compositor(run, &log); if (!dpy) return 0;
	struct wl_registry *reg = wl_display_get_registry(dpy); wl_registry_add_listener(reg, &registry_listener, NULL);
	wl_display_roundtrip(dpy); wl_display_roundtrip(dpy); if (!shell || !screens) return 0;
	double t0 = now(); int door = again ? find_instance(run), -1 : listen_for_shell(run), guest = -1;
	while (!done) {
		if (bang.phase) {
			double t = now(); bang_main(); bang_tick(t);
			if (bang.phase == LOG && shown_at > 0 && t > shown_at + READ_MS && (guest >= 0 || t - t0 > GIVE_UP_MS)) { phase(DROP); if (log >= 0) { close(log); log = -1; } if (child > 0) kill(child, SIGTERM); child = -1; }
			if (bang_over(t)) { pull_at = bang_hand_over(t); reduce_motion = bang.still; reveal(); }
		}
		if (shown_at > 0) pull();      /* the galaxy turns while the shell loads, not after it */
		if (!child && rows) log = log_open(captured, rows, &child);
		if (log >= 0 && pull_at > 0 && now() >= pull_at) { close(log); log = -1; if (child > 0) kill(child, SIGTERM); child = -1; }
		if (door < 0 && !again) door = listen_for_shell(run);
		if (!bang.phase && reveal_at <= 0 && now() - t0 > GIVE_UP_MS) reveal();
		for (struct screen *o = screens; o; o = o->next) paint(o);
		while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
		wl_display_flush(dpy);
		struct pollfd p[4] = { { wl_display_get_fd(dpy), POLLIN, 0 }, { door, POLLIN, 0 }, { guest, POLLIN, 0 }, { log, POLLIN, 0 } };
		if (poll(p, 4, pull_at > 0 || bang.phase > LOG ? 8 : 100) < 0 && errno != EINTR) { wl_display_cancel_read(dpy); break; }
		if (p[0].revents & (POLLERR | POLLHUP)) { wl_display_cancel_read(dpy); break; }
		if (p[0].revents & POLLIN) wl_display_read_events(dpy); else wl_display_cancel_read(dpy);
		if (wl_display_dispatch_pending(dpy) < 0) break;
		if (p[1].revents & POLLIN) { int g = accept4(door, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK); if (g >= 0) { if (guest >= 0) close(guest); guest = g; } }
		if (guest >= 0 && p[2].revents) { char b[128]; ssize_t n = read(guest, b, sizeof b - 1); if (n > 0) { b[n] = 0; if (strstr(b, "reveal") && bang.phase) { bang.desktop = true; arrived(); } else if (strstr(b, "reveal") && reveal_at <= 0) { reveal(); arrived(); } } else if (n == 0) { close(guest); guest = -1; } }
		if (log >= 0 && p[3].revents && !log_read(log, add_line)) { close(log); log = -1; }
	}
	if (child > 0) kill(child, SIGTERM);
	wl_display_flush(dpy); wl_display_roundtrip(dpy); return 0;
}
