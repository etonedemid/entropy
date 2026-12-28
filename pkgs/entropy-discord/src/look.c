// Entropy's look inside Discord's own client, for what a theme cannot reach. Sunbird loads it for us as the client starts
// (its "native library, early"), from the home that /usr/lib/entropy/discord/prepare makes for our session.
//
// Nothing on disk changes. In the memory of the running client it does three things, each by itself, and leaves out what it
// does not find, so that a client we do not know starts as it is:
//   ink    the client's drawing programs are text (WGSL) that it compiles when it starts. We put small functions of ours in
//          front of a few of theirs: square corners, whole pixels, no smoothing, no gradients, broken lines for shadows.
//          Pictures stay as they are. The text itself lies in ink.wgsl beside this library.
//   scene  just before a frame is drawn we look at the list of what is in it: letters and icons that stand on a pale or red
//          box become black, whatever the client thought. After drawing the list is put back as it was.
//   type   the text system answers "how wide is this line" and "draw this letter". For Entropy Mono we answer with the
//          console's own drawings, one size for all words and twice that for big titles.
// Where these places are is looked up once for each build of the client and kept beside the theme, in places-BUILD.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static FILE *out, *out_too;                                                        // the file `status` reads; the terminal when asked
static void say(const char *f, ...) {
  va_list a;
  if (out) { va_start(a, f); fputs("entropy: ", out); vfprintf(out, f, a); fputc('\n', out); va_end(a); fflush(out); }
  if (out_too) { va_start(a, f); fputs("entropy: ", out_too); vfprintf(out_too, f, a); fputc('\n', out_too); va_end(a); fflush(out_too); }
}

// ---- the program in memory

typedef struct { uint8_t *at; size_t n; } Span;
static struct { uintptr_t base; Span ro[4], code, data[4], eh; int ros, datas; char build[48]; } img;

static int look_at(struct dl_phdr_info *in, size_t size, void *unused) {
  (void)size; (void)unused;
  img.base = in->dlpi_addr;
  for (int i = 0; i < in->dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &in->dlpi_phdr[i]; Span s = {(uint8_t *)in->dlpi_addr + p->p_vaddr, p->p_filesz};
    if (p->p_type == PT_LOAD && p->p_flags & PF_X) { if (s.n > img.code.n) img.code = s; }
    else if (p->p_type == PT_LOAD && p->p_flags & PF_W) { if (img.datas < 4) img.data[img.datas++] = s; }
    else if (p->p_type == PT_LOAD) { if (img.ros < 4) img.ro[img.ros++] = s; }
    else if (p->p_type == PT_GNU_EH_FRAME) img.eh = s;
    else if (p->p_type == PT_NOTE) for (uint8_t *n = s.at; n + 12 <= s.at + s.n;) {
      uint32_t a, b, t; memcpy(&a, n, 4); memcpy(&b, n + 4, 4); memcpy(&t, n + 8, 4);
      if (t == NT_GNU_BUILD_ID && a == 4 && !memcmp(n + 12, "GNU", 4) && b <= 20) for (uint32_t k = 0; k < b; k++) sprintf(img.build + 2 * k, "%02x", n[16 + k]);
      n += 12 + ((a + 3) & ~3u) + ((b + 3) & ~3u);
    }
  }
  return 1;                                                                     // the first one is the program itself
}
static bool within(Span s, const void *p, size_t n) { return (uint8_t *)p >= s.at && (uint8_t *)p + n <= s.at + s.n; }
static bool in_code(uintptr_t p) { return within(img.code, (void *)p, 16); }
static bool open_pages(void *p, size_t n, int prot) {
  uintptr_t z = sysconf(_SC_PAGESIZE), a = (uintptr_t)p & ~(z - 1), b = ((uintptr_t)p + n + z - 1) & ~(z - 1);
  return mprotect((void *)a, b - a, prot) == 0;
}

// The start of the function around `p`, from the table the client carries for unwinding.
static uintptr_t function_of(uintptr_t p) {
  const uint8_t *h = img.eh.at; if (!h || img.eh.n < 12 || h[0] != 1 || h[2] != 0x03 || h[3] != 0x3b) return 0;
  uint32_t n; memcpy(&n, h + 8, 4); if (12 + 8ul * n > img.eh.n || !n) return 0;
  size_t a = 0, b = n;
  while (b - a > 1) { size_t m = (a + b) / 2; int32_t v; memcpy(&v, h + 12 + 8 * m, 4); if ((uintptr_t)h + v <= p) a = m; else b = m; }
  int32_t v; memcpy(&v, h + 12 + 8 * a, 4); return (uintptr_t)h + v;
}

// ---- what we know about this build

#define TEXTS 6
#define CALLS 4
static struct { uint32_t inks, calls; uint64_t ink[TEXTS], call[CALLS], table; uint32_t quads, letters, thin; } place;      // offsets from img.base and in the scene; 0: not there
static const char *home;                                                          // $ENTROPY_DISCORD

static bool recall(void) {
  char p[512]; snprintf(p, sizeof p, "%s/places-%s", home, img.build); FILE *f = fopen(p, "r"); if (!f) return false;
  char k[16]; unsigned long long v; int version = 0;
  while (fscanf(f, "%15s %llx", k, &v) == 2) {
    if (!strcmp(k, "version")) version = v;
    else if (!strcmp(k, "ink") && place.inks < TEXTS) place.ink[place.inks++] = v;
    else if (!strcmp(k, "table")) place.table = v;
    else if (!strcmp(k, "call") && place.calls < CALLS) place.call[place.calls++] = v;
    else if (!strcmp(k, "quads")) place.quads = v;
    else if (!strcmp(k, "letters")) place.letters = v;
    else if (!strcmp(k, "thin")) place.thin = v;
  }
  fclose(f); if (version != 2) memset(&place, 0, sizeof place);
  return version == 2;
}
static void remember(void) {
  char p[512], q[520]; snprintf(p, sizeof p, "%s/places-%s", home, img.build); snprintf(q, sizeof q, "%s.%d", p, getpid());
  FILE *f = fopen(q, "w"); if (!f) return;
  fprintf(f, "version 2\n"); for (uint32_t i = 0; i < place.inks; i++) fprintf(f, "ink %llx\n", (unsigned long long)place.ink[i]);
  for (uint32_t i = 0; i < place.calls; i++) fprintf(f, "call %llx\n", (unsigned long long)place.call[i]);
  fprintf(f, "table %llx\nquads %x\nletters %x\nthin %x\n", (unsigned long long)place.table, place.quads, place.letters, place.thin);
  if (fclose(f) == 0) rename(q, p); else unlink(q);
}

static const uint8_t *in_ro(const char *s) {
  for (int i = 0; i < img.ros; i++) { const uint8_t *p = memmem(img.ro[i].at, img.ro[i].n, s, strlen(s)); if (p) return p; }
  return NULL;
}

// The next instruction from `p` on that takes the address `to` (lea reg, [rip + x]) or calls it (call rel32); NULL if none.
static const uint8_t *next_lea(const uint8_t *p, const uint8_t *to) {
  for (const uint8_t *e = img.code.at + img.code.n - 7; p < e && (p = memchr(p, 0x8d, e - p)); p++) {
    if (p == img.code.at || (p[-1] & 0xfb) != 0x48 || (p[1] & 0xc7) != 0x05) continue;
    int32_t d; memcpy(&d, p + 2, 4); if (p + 6 + d == to) return p;
  }
  return NULL;
}
static const uint8_t *next_call(const uint8_t *p, uintptr_t to) {
  for (const uint8_t *e = img.code.at + img.code.n - 7; p < e && (p = memchr(p, 0xe8, e - p)); p++) { int32_t d; memcpy(&d, p + 1, 4); if ((uintptr_t)p + 5 + d == to) return p; }
  return NULL;
}
static uintptr_t *next_word(uintptr_t *from, uintptr_t v) {                        // a word of the data that holds the address v
  for (int i = 0; i < img.datas; i++)
    for (uintptr_t *w = (uintptr_t *)(((uintptr_t)img.data[i].at + 7) & ~7ul); within(img.data[i], w, 16); w++) if (*w == v && w > from) return w;
  return NULL;
}

// The method table of the text system: its letter drawing method says "glyph bounds are empty" when it is asked for nothing.
static uint64_t find_table(void) {
  const uint8_t *s = in_ro("glyph bounds are empty"); if (!s) return 0;
  for (const uint8_t *p = img.code.at; (p = next_lea(p, s)); p++) {
    uintptr_t f = function_of((uintptr_t)p), *w = f ? next_word(NULL, f) : NULL; if (w) return (uintptr_t)w - img.base;
  }
  return 0;
}

// Where the renderer is told to draw a scene, and where the scene keeps its boxes and letters. The renderer complains "scene
// too large: {} paths, {} shadows, ..." through a function that first reads the length of each of these lists in turn.
static void find_scene(void) {
  const uint8_t *s = in_ro("scene too large: "), *a = NULL; if (!s) return;
  for (int back = 0; back < 2 && !a; back++) a = next_lea(img.code.at, s - back);
  uintptr_t f = a ? function_of((uintptr_t)a) : 0; if (!f) return;
  int names = 0, quads = -1, letters = -1, thin = -1;
  for (const uint8_t *t = s + 16; *t && t < s + 260; t++) if (*t == 0xc0) {
    const char *n = (const char *)t + 2; if (!strncmp(n, " quads", 6)) quads = names; else if (!strncmp(n, " monoc", 6)) letters = names; else if (!strncmp(n, " subpi", 6)) thin = names;
    names++;
  }
  uint32_t at[2][16]; int n[2] = {0, 0};
  for (const uint8_t *p = (uint8_t *)f; p < a - 1; p++)                           // mov r64, [rsi or rdx + x]
    if ((p[0] == 0x48 || p[0] == 0x4c) && p[1] == 0x8b && ((p[2] & 0xc7) == 0x82 || (p[2] & 0xc7) == 0x86)) {
      int r = (p[2] & 7) == 6; uint32_t x; memcpy(&x, p + 3, 4); if (n[r] < 16) at[r][n[r]++] = x; p += 6;
    }
  int r = n[0] == names ? 0 : n[1] == names ? 1 : -1; if (r < 0 || quads < 0 || letters < 0) return;
  uintptr_t d = 0;                                                                // the drawing function: whoever calls the complaint
  for (const uint8_t *p = img.code.at; !d && (p = next_call(p, f)); p++) d = function_of((uintptr_t)p);
  for (uintptr_t *w = NULL; !d && (w = next_word(w, f));)                        // or calls it through an address table
    for (const uint8_t *p = img.code.at, *e = p + img.code.n - 7; p < e && (p = memmem(p, e - p, "\xff\x15", 2)); p++) {
      int32_t x; memcpy(&x, p + 2, 4); if (p + 6 + x == (uint8_t *)w) { d = function_of((uintptr_t)p); break; }
    }
  if (!d) return;
  for (const uint8_t *p = img.code.at; place.calls < CALLS && (p = next_call(p, d)); p++) if (function_of((uintptr_t)p) != d) place.call[place.calls++] = (uintptr_t)p - img.base;
  place.quads = at[r][quads] - 16; place.letters = at[r][letters] - 16; place.thin = thin < 0 ? 0 : at[r][thin] - 16;
}
static void learn(void) {
  static const char mark[] = "fn hsla_to_rgba(";
  for (int i = 0; i < img.ros; i++)
    for (uint8_t *p = img.ro[i].at, *e = p + img.ro[i].n; place.inks < TEXTS && (p = memmem(p, e - p, mark, sizeof mark - 1)); p++) place.ink[place.inks++] = (uintptr_t)p - img.base;
  place.table = find_table(); find_scene();
  remember();
}

// ---- ink: our functions in front of theirs

// ink.wgsl holds blocks. "== wrap NAME": their function NAME becomes NAME0 and ours, which follows, may call it.
// "== replace NAME": theirs goes. "== swap": a line to find and, after "--", what stands there instead. "== add": as it is.
// A block with a word after the name ("need") must fit, or this text stays as it was.
typedef struct { char *at; size_t n, room; } Text;
static void put(Text *t, size_t from, size_t to, const char *s, size_t n) {
  size_t m = t->n - (to - from) + n;
  if (m + 1 > t->room) { t->room = m * 2 + 1; t->at = realloc(t->at, t->room); if (!t->at) abort(); }
  memmove(t->at + from + n, t->at + to, t->n - to); memcpy(t->at + from, s, n); t->n = m; t->at[m] = 0;
}
static size_t end_of(const char *s) {                                             // past the brace that closes the first one
  int n = 0;
  for (size_t i = 0; s[i]; i++) {
    if (s[i] == '/' && s[i + 1] == '/') { i += strcspn(s + i, "\n"); if (!s[i]) return 0; }
    else if (s[i] == '{') n++; else if (s[i] == '}' && --n == 0) return i + 1;
  }
  return 0;
}
static char *function(Text *t, const char *name, size_t *n) {
  char k[80]; snprintf(k, sizeof k, "\nfn %s(", name); char *p = strstr(t->at, k); if (!p) { if (strncmp(t->at, k + 1, strlen(k) - 1)) return NULL; p = t->at; } else p++;
  *n = end_of(p); return *n ? p : NULL;
}
// Comments, indents and empty lines away: some builds carry them, others do not, and ours needs their room.
static void press(Text *t) {
  char *o = t->at, *p = t->at; bool fresh = true;
  while (*p) {
    if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; continue; }
    if (p[0] == '/' && p[1] == '*') { char *e = strstr(p + 2, "*/"); p = e ? e + 2 : p + strlen(p); continue; }
    if (fresh && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) { p++; continue; }
    if (*p == '\n') { while (o > t->at && (o[-1] == ' ' || o[-1] == '\t')) o--; fresh = true; } else fresh = false;
    *o++ = *p++;
  }
  *o = 0; t->n = o - t->at;
}

static char *read_file(const char *path, size_t *n) {
  int f = open(path, O_RDONLY | O_CLOEXEC); if (f < 0) return NULL;
  struct stat st; char *b = NULL;
  if (!fstat(f, &st) && st.st_size < 1 << 20 && (b = malloc(st.st_size + 1))) { ssize_t r = read(f, b, st.st_size); if (r < 0) r = 0; b[r] = 0; if (n) *n = r; }
  close(f); return b;
}

// Colors for the shaders: "$name" in ink.wgsl becomes the three numbers of ENTROPY_DISCORD_COLORS' name=rrggbb.
static void color_in(Text *t) {
  const char *c = getenv("ENTROPY_DISCORD_COLORS"); if (!c) c = "";
  for (char *p; (p = strchr(t->at, '$'));) {
    size_t n = strspn(p + 1, "abcdefghijklmnopqrstuvwxyz"); char k[24]; snprintf(k, sizeof k, "%.*s=", (int)(n < 20 ? n : 20), p + 1);
    const char *v = c; unsigned rgb = 0xff6a60;
    while ((v = strstr(v, k)) && v != c && v[-1] != ' ') v++;
    if (v) sscanf(v + strlen(k), "%6x", &rgb);
    char s[48]; int m = snprintf(s, sizeof s, "%.4f,%.4f,%.4f", (rgb >> 16 & 255) / 255., (rgb >> 8 & 255) / 255., (rgb & 255) / 255.);
    put(t, p - t->at, p - t->at + 1 + n, s, m);
  }
}

static bool ink_one(uint8_t *at, size_t max, const char *book) {
  // Our part of their text goes from the color function to the end of the last function we touch.
  char *copy = strndup((char *)at, max); if (!copy) return false;
  Text t = {copy, strlen(copy), strlen(copy) + 1}, add = {calloc(1, 1), 0, 1}; bool ok = true; size_t end = 0;
  static const char *const last[] = {"load_quad", "load_shadow", "load_path_tile", "load_path_paint", "load_underline", "load_mono_sprite", "load_poly_sprite", "discord_fs_quad", "discord_fs_shadow", "fs_path_tile", "discord_fs_mono_sprite", "discord_fs_poly_sprite", "discord_clip_coverage", "background_color", "prepare_background"};
  for (size_t i = 0; i < sizeof last / sizeof *last; i++) { size_t n; char *p = function(&t, last[i], &n); if (!p) { say("ink: no function %s", last[i]); ok = false; } else if (p + n - t.at > (ptrdiff_t)end) end = p + n - t.at; }
  if (!ok) goto done;
  t.at[end] = 0; t.n = end; press(&t);
  for (const char *b = strstr(book, "\n== "); b && ok; ) {
    const char *head = b + 4, *body = strchr(head, '\n') + 1, *next = strstr(body - 1, "\n== "), *stop = next ? next + 1 : body + strlen(body);
    char what[12] = "", name[64] = "", need[12] = ""; sscanf(head, "%11[^ \n]", what); const char *sp = strchr(head, ' '); if (sp && sp < body) sscanf(sp, " %63[^ \n] %11[^ \n]", name, need);
    bool did = true; size_t n;
    if (!strcmp(what, "wrap")) {
      char *p = function(&t, name, &n); did = p;
      if (p) { size_t o = p - t.at + 3 + strlen(name); put(&t, o, o, "0", 1); put(&add, add.n, add.n, body, stop - body); }
    } else if (!strcmp(what, "replace")) {
      char *p = function(&t, name, &n); did = p;
      if (p) { put(&t, p - t.at, p - t.at + n, "", 0); put(&add, add.n, add.n, body, stop - body); }
    } else if (!strcmp(what, "swap")) {
      const char *cut = strstr(body, "\n--\n"); did = cut && cut < stop;
      if (did) { char *k = strndup(body, cut - body), *p = strstr(t.at, k); did = p; if (p) { cut += 4; size_t m = stop - cut; while (m && cut[m - 1] == '\n') m--; put(&t, p - t.at, p - t.at + strlen(k), cut, m); } free(k); }
    } else if (!strcmp(what, "add")) put(&add, add.n, add.n, body, stop - body);
    if (!did) { say("ink: %s %s does not fit", what, name); if (*need || !strcmp(name, "need")) ok = false; }
    b = next;
  }
  if (ok) {
    color_in(&add); press(&add); put(&t, t.n, t.n, "\n", 1); put(&t, t.n, t.n, add.at, add.n);
    ok = t.n <= end; say("ink: %zu of %zu bytes%s", t.n, end, ok ? "" : ", too long");
    if (ok && open_pages(at, end, PROT_READ | PROT_WRITE)) { memcpy(at, t.at, t.n); memset(at + t.n, ' ', end - t.n); at[end - 1] = '\n'; open_pages(at, end, PROT_READ); }
  }
done:
  free(t.at); free(add.at); return ok;
}
static void ink(void) {
  Dl_info me; char p[512]; if (!dladdr(&ink, &me)) return;
  const char *e = strrchr(me.dli_fname, '/'); snprintf(p, sizeof p, "%.*s/ink.wgsl", e ? (int)(e - me.dli_fname) : 1, e ? me.dli_fname : ".");
  char *book = read_file(p, NULL); if (!book) { say("ink: no %s", p); return; }
  for (uint32_t i = 0; i < place.inks; i++) {
    uint8_t *at = (uint8_t *)img.base + place.ink[i], *end = i + 1 < place.inks ? (uint8_t *)img.base + place.ink[i + 1] : at + (160 << 10);
    bool fine = false; for (int k = 0; k < img.ros; k++) if (within(img.ro[k], at, 32)) { fine = !memcmp(at, "fn hsla_to_rgba(", 16); if (end > img.ro[k].at + img.ro[k].n) end = img.ro[k].at + img.ro[k].n; }
    if (fine) ink_one(at, end - at, book);
  }
  free(book);
}

// ---- type: the console's own drawings

// RenderGlyphParams, Bounds<i32> and FontRun as the client hands them over.
typedef struct { uint64_t font; uint32_t glyph; float size, scale; uint8_t sub_x, sub_y, dilation, emoji, subpixel; } Glyph;
typedef struct { int32_t x, y, w, h; } Box;
typedef struct { uint32_t bad; Box box; uint64_t pad; } BoxAnswer;
typedef struct { int32_t w, h; uint64_t room; uint8_t *at; uint64_t n; } Ink;       // room -1: an error instead
typedef struct { uint64_t a, b; } Run;
typedef struct { uint64_t runs[3], n; float size, width, ascent, descent; } Laid;
typedef void *(*BoundsFn)(BoxAnswer *, void *, const Glyph *);
typedef void *(*DrawFn)(Ink *, void *, const Glyph *, const Box *);
typedef void *(*LayFn)(Laid *, void *, const char *, size_t, const Run *, size_t, float);
typedef uint64_t (*CharFn)(void *, uint64_t, uint32_t);
static struct { BoundsFn bounds; DrawFn draw; LayFn lay; CharFn glyph; } was;

typedef struct { int left, top, w, h, pitch; uint8_t *bits; } Cut;                 // FreeType's answer, one bit a pixel
static struct {
  void *lib, *face; pthread_mutex_t lock; int px;
  int (*new_face)(void *, const char *, long, void **), (*sizes)(void *, unsigned, unsigned), (*load)(void *, unsigned, int32_t); unsigned (*index)(void *, unsigned long);
} ft = {.lock = PTHREAD_MUTEX_INITIALIZER};

#include <ft2build.h>
#include FT_FREETYPE_H

static bool cut(uint32_t glyph, int px, Cut *c) {                                  // ft.lock is held
  if (px != ft.px) { if (ft.sizes(ft.face, 0, px)) return false; ft.px = px; }
  if (ft.load(ft.face, glyph, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO)) return false;
  FT_GlyphSlot s = ((FT_Face)ft.face)->glyph; if (s->bitmap.pixel_mode != FT_PIXEL_MODE_MONO) return false;
  *c = (Cut){s->bitmap_left, s->bitmap_top, s->bitmap.width, s->bitmap.rows, s->bitmap.pitch, s->bitmap.buffer}; return true;
}

// Which of the client's fonts is Entropy Mono: the one that numbers these letters as our file does. 0 unknown, 1 yes, 2 no.
static uint8_t known[4096];
static bool ours(void *self, uint64_t font) {
  if (!ft.face || font >= sizeof known) return false;
  if (!known[font]) {
    static const uint32_t probe[] = {'A', 'g', '#', 0x416, 0x2588, 0x2500, 0xe0a0, 0xf015}; bool same = true;
    for (size_t i = 0; same && i < sizeof probe / sizeof *probe; i++) {
      uint64_t g = was.glyph(self, font, probe[i]); pthread_mutex_lock(&ft.lock); unsigned k = ft.index(ft.face, probe[i]); pthread_mutex_unlock(&ft.lock);
      same = k && (uint32_t)g && (uint32_t)(g >> 32) == k;
    }
    known[font] = same ? 1 : 2; say("type: font %llu is %s", (unsigned long long)font, same ? "ours" : "another");
  }
  return known[font] == 1;
}

// One size for words, twice that for big titles, four times for the largest: 16, 32, 64 at the usual zoom.
static float base = 16;
static float step(float s) { return s < 1 ? s : s < base * 1.45f ? base : s < base * 3 ? base * 2 : base * 4; }

static bool sane(const Glyph *g) { return g->size > 0 && g->size < 1000 && g->scale > .2f && g->scale < 9 && g->sub_x < 8 && g->sub_y < 8; }
// The drawing to use, in pixels, and how many times as large: a big title is the same letter with doubled pixels.
static bool drawing(void *self, const Glyph *g, int *px, int *k) {
  if (!sane(g) || g->emoji || !ours(self, g->font)) return false;
  *k = g->size > base * 3 ? 4 : g->size > base * 1.45f ? 2 : 1; *px = lrintf(g->size * g->scale / *k); return *px >= 8 && *px <= 64;
}

static void *bounds(BoxAnswer *a, void *self, const Glyph *g) {
  int px, k; if (drawing(self, g, &px, &k)) {
    Cut c; pthread_mutex_lock(&ft.lock); bool ok = cut(g->glyph, px, &c); pthread_mutex_unlock(&ft.lock);
    if (ok) { a->bad = 0; a->box = (Box){c.left * k, -c.top * k, c.w * k, c.h * k}; return a; }
  }
  Glyph h = *g; if (sane(g)) h.sub_x = h.sub_y = 0;                                // other fonts: at whole positions too
  return was.bounds(a, self, &h);
}
static void *draw(Ink *a, void *self, const Glyph *g, const Box *b) {
  Glyph h = *g; if (sane(g)) h.sub_x = h.sub_y = 0;
  int px, k; if (!drawing(self, g, &px, &k) || b->w <= 0 || b->h <= 0) return was.draw(a, self, &h, b);
  // The answer must be memory of the client's own kind: it draws the letter much larger, and we write ours into that.
  Glyph big = h; big.size = (px * k + 8) * 3 / g->scale; void *r = NULL; size_t each = g->subpixel ? 4 : 1, want = (size_t)b->w * b->h * each;
  for (int go = 0; go < 4; go++, big.size *= 2) { r = was.draw(a, self, &big, b); if (a->room == ~0ull) return was.draw(a, self, &h, b); if (a->room >= want) break; }
  Cut c; pthread_mutex_lock(&ft.lock);
  bool ok = a->room >= want && cut(g->glyph, px, &c) && c.w * k == b->w && c.h * k == b->h;
  if (ok) for (int y = 0; y < b->h; y++) for (int x = 0; x < b->w; x++) memset(a->at + ((size_t)y * b->w + x) * each, c.bits[y / k * c.pitch + (x / k >> 3)] >> (7 - (x / k & 7)) & 1 ? 255 : 0, each);
  pthread_mutex_unlock(&ft.lock);
  if (!ok) return was.draw(a, self, &h, b);
  a->w = b->w; a->h = b->h; a->n = want; return r;
}
static void *lay(Laid *a, void *self, const char *s, size_t n, const Run *runs, size_t k, float size) {
  bool mine = false; uint64_t sum = 0; for (size_t i = 0; i < k; i++) sum += runs[i].a;
  for (size_t i = 0; i < k && !mine; i++) mine = ours(self, sum == n ? runs[i].b : runs[i].a);
  if (!mine) return was.lay(a, self, s, n, runs, k, size);
  float z = step(size); void *r = was.lay(a, self, s, n, runs, k, z);
  if (a->size == z) { a->ascent = z * .75f; a->descent = z * .25f; }               // the drawing's own, whole at 16 and 32
  return r;
}
static uint64_t gray(void) { return 2; }                                             // recommended_rendering_mode: one coverage a pixel
static bool takes_lock(uintptr_t f) { return in_code(f) && memmem((void *)f, 96, "\xf0\x48\x0f\xb1", 4); }      // lock cmpxchg
static void type(void) {
  uintptr_t *w = (uintptr_t *)(img.base + place.table); bool in = false;
  for (int i = 0; i < img.datas; i++) in |= within(img.data[i], w - 2, 32);
  if (!place.table || !in || !takes_lock(w[-1]) || !takes_lock(w[0]) || !takes_lock(w[1]) || !takes_lock(w[-2])) { say("type: the text system is not where we know it"); return; }
  void *l = dlopen("libfreetype.so.6", RTLD_NOW | RTLD_LOCAL); int (*init)(void **) = l ? (int (*)(void **))dlsym(l, "FT_Init_FreeType") : NULL;
  if (!init || init(&ft.lib)) { say("type: no FreeType"); return; }
  ft.new_face = dlsym(l, "FT_New_Face"); ft.sizes = dlsym(l, "FT_Set_Pixel_Sizes"); ft.load = dlsym(l, "FT_Load_Glyph"); ft.index = dlsym(l, "FT_Get_Char_Index");
  const char *f = getenv("ENTROPY_DISCORD_FONT"); if (!f || !*f) f = "/usr/share/fonts/entropy/EntropyMono-Regular.ttf";
  if (!ft.new_face || !ft.sizes || !ft.load || !ft.index || ft.new_face(ft.lib, f, 0, &ft.face)) { ft.face = NULL; say("type: no %s", f); return; }
  was.glyph = (CharFn)w[-2]; was.bounds = (BoundsFn)w[-1]; was.draw = (DrawFn)w[0]; was.lay = (LayFn)w[1];
  if (!open_pages(w - 1, 32, PROT_READ | PROT_WRITE)) { say("type: the table cannot be opened"); return; }
  if (in_code(w[2]) && !memcmp((void *)w[2], "\xb0\x01\xc3", 3)) w[2] = (uintptr_t)gray; else say("type: smoothing stays with the client");
  w[-1] = (uintptr_t)bounds; w[0] = (uintptr_t)draw; w[1] = (uintptr_t)lay; open_pages(w - 1, 32, PROT_READ); say("type: ready");
}

// ---- scene: black letters on light boxes

typedef struct { uint32_t order, dashed; float box[4], mask[4]; uint32_t tag, space; float solid[4], angle, stop[2][5]; uint32_t layer; float edge[4], round[4], wide[4]; } Quad;
typedef struct { uint32_t order, layer; int32_t tile[8]; float box[4], mask[4], color[4], turn[4], move[2]; } Letter;
_Static_assert(sizeof(Quad) == 160 && sizeof(Letter) == 112, "as the drawing programs read them");
typedef struct { size_t room; void *at; size_t n; } List;
typedef struct { uint64_t a, b; } Two;
typedef Two (*SceneFn)(void *, uint8_t *, uint64_t, uint64_t, uint64_t, uint64_t);
static SceneFn draw_scene; static float black[4], red[4], broken[4], ink_of_text[4], pale[4];    // hsl of box and hot, the faint broken line, text and pale

static float light_of(const float *c) {                                            // hsl to lightness, as the eye weighs it
  float h = c[0] * 6, a = c[1] * fminf(c[2], 1 - c[2]), v[3];
  for (int i = 0; i < 3; i++) { float k = fmodf((float[]){0, 8, 4}[i] + h * 2, 12); v[i] = c[2] - a * fmaxf(-1, fminf(fminf(k - 3, 9 - k), 1)); }
  return .30f * v[0] + .59f * v[1] + .11f * v[2];
}
static int order_of(const float *c) { float n = c[3] * 255; return n > 239.5f && n < 254.5f && fabsf(n - roundf(n)) < .02f ? 255 - (int)roundf(n) : 0; }
static int shade(const Quad *q) {                                                  // 0 one sees through it, 1 a dark box, 2 a light one
  const float *c = q->tag == 1 ? q->stop[0] : q->solid; if (q->tag > 1) return 0;
  int k = order_of(c);
  if ((k > 1 && k != 10) || (!k && c[3] < .45f)) return 0;
  return light_of(c) > (k ? .25f : .30f) ? 2 : 1;
}
static bool holds(const Quad *q, float x, float y) {
  return x >= q->box[0] && y >= q->box[1] && x < q->box[0] + q->box[2] && y < q->box[1] + q->box[3] && x >= q->mask[0] && y >= q->mask[1] && x < q->mask[0] + q->mask[2] && y < q->mask[1] + q->mask[3];
}
static List *list(uint8_t *scene, uint32_t at) { List *l = (List *)(scene + at); return at && l->at && l->n <= l->room && l->n < 1 << 17 && !((uintptr_t)l->at & 3) ? l : NULL; }

#ifdef STUDY                                                                       // one frame's list, for tests: touch /tmp/entropy-frame
static void study(uint8_t *s) {
  if (access("/tmp/entropy-frame", F_OK)) return;
  unlink("/tmp/entropy-frame"); FILE *f = fopen("/tmp/entropy-frame.txt", "w"); if (!f) return;
  List *q = list(s, place.quads); if (q) for (size_t i = 0; i < q->n; i++) { Quad *k = (Quad *)q->at + i; fprintf(f, "quad %zu order %u layer %x box %.1f %.1f %.1f %.1f mask %.0f %.0f %.0f %.0f tag %u hsla %.3f %.3f %.3f %.4f border %.3f %.3f %.3f %.4f wide %.1f %.1f %.1f %.1f round %.1f\n", i, k->order, k->layer, k->box[0], k->box[1], k->box[2], k->box[3], k->mask[0], k->mask[1], k->mask[2], k->mask[3], k->tag, k->solid[0], k->solid[1], k->solid[2], k->solid[3], k->edge[0], k->edge[1], k->edge[2], k->edge[3], k->wide[0], k->wide[1], k->wide[2], k->wide[3], k->round[0]); }
  List *l = list(s, place.letters); if (l) for (size_t i = 0; i < l->n; i++) { Letter *g = (Letter *)l->at + i; fprintf(f, "letter %zu order %u layer %x box %.1f %.1f %.1f %.1f mask %.0f %.0f %.0f %.0f hsla %.3f %.3f %.3f %.4f icon %d\n", i, g->order, g->layer, g->box[0], g->box[1], g->box[2], g->box[3], g->mask[0], g->mask[1], g->mask[2], g->mask[3], g->color[0], g->color[1], g->color[2], g->color[3], g->tile[3]); }
  for (uint32_t o = 0; o < 0x900; o += 8) { size_t *w = (size_t *)(s + o); fprintf(f, "word %x %zx\n", o, *w); }
  fclose(f);
}
#endif

typedef struct { float *at, was[4]; } Old;
static _Thread_local Old *old; static _Thread_local size_t olds, old_room;
static bool change(float *at, const float *to) {                                   // four numbers of the list, until it is drawn
  if (olds == old_room) { size_t m = old_room ? old_room * 2 : 256; Old *o = realloc(old, m * sizeof *o); if (!o) return false; old = o; old_room = m; }
  old[olds].at = at; memcpy(old[olds++].was, at, 16); memcpy(at, to, 16); return true;
}
static Two scene(void *self, uint8_t *s, uint64_t c, uint64_t d, uint64_t e, uint64_t f) {
#ifdef STUDY
  study(s);
#endif
  static _Thread_local int light[2048]; List *q = list(s, place.quads); int lights = 0;
  if (q) for (size_t i = 0; i < q->n && lights < 2048; i++) {
    Quad *k = (Quad *)q->at + i;
    if (order_of(k->solid) == 10 && k->tag == 0) {                                 // beside a server: news, or the chosen one
      if (k->box[0] >= 0) change(k->solid, k->box[3] < 4 ? broken : red);           // no, a count on its icon or the line below home
      else if (k->box[3] > k->box[2] * 1.5f) {                                      // the chosen one gets a band as wide as the column
        float wide = roundf(k->box[3] * 1.8f), b[4] = {0, k->box[1], wide, k->box[3]}, m[4] = {0, k->mask[1], wide, k->mask[3]}; change(k->box, b); change(k->mask, m);
      }
    }
    // A writer's red tag. The theme cannot tell it from the unseen holder of the buttons over one's own picture, but a tag is one line high.
    if (k->tag == 0 && order_of(k->solid) == 13) change(k->solid, k->box[3] <= 48 ? red : (float[4]){0});
    // Selected text: Discord lays our text color over it at three tenths. A console turns it round, black on pale.
    if (k->tag == 0 && fabsf(k->solid[3] - .3f * 254 / 255) < .002f && fabsf(k->solid[0] - ink_of_text[0]) < .004f && fabsf(k->solid[1] - ink_of_text[1]) < .01f && fabsf(k->solid[2] - ink_of_text[2]) < .01f) change(k->solid, pale);
    if (shade(k) == 2) light[lights++] = i;
  }
  // The "$" before a section: the channel list cannot tell a category's row from the row of the open channel or of a thread,
  // so the theme marks every such row and only the mark at the column's own edge stays.
  for (int part = 0; part < 2; part++) {
    List *l = list(s, part ? place.thin : place.letters); if (!l) continue;
    for (Letter *g = l->at, *end = g + l->n; g < end; g++) if (order_of(g->color) == 12) {
      float to[4] = {g->color[0], g->color[1], g->color[2], g->box[0] - g->mask[0] < 9 ? 254 / 255.f : 0}; change(g->color, to);
    }
  }
  for (int part = 0; part < 2 && lights; part++) {
    List *l = list(s, part ? place.thin : place.letters); if (!l) continue;
    for (Letter *g = l->at, *end = g + l->n; g < end; g++) {
      if (g->color[3] < .02f) continue;                                             // what a spoiler hides stays hidden
      float x = g->box[0] + g->box[2] / 2, y = g->box[1] + g->box[3] / 2, u = g->turn[0] * x + g->turn[1] * y + g->move[0], v = g->turn[2] * x + g->turn[3] * y + g->move[1];
      int best = -1;
      for (int i = 0; i < lights; i++) { Quad *b = (Quad *)q->at + light[i]; if (b->order <= g->order && !((b->layer ^ g->layer) & 0x7fff) && holds(b, u, v) && (best < 0 || b->order >= ((Quad *)q->at)[best].order)) best = light[i]; }
      if (best < 0) continue;
      Quad *b = (Quad *)q->at + best; bool hidden = false;                        // a dark box between the light one and the letter
      for (size_t i = 0; i < q->n && !hidden; i++) { Quad *k = (Quad *)q->at + i; hidden = k->order <= g->order && (k->order > b->order || (k->order == b->order && (int)i > best)) && !((k->layer ^ g->layer) & 0x7fff) && holds(k, u, v) && shade(k) == 1; }
      if (!hidden) change(g->color, black);
    }
  }
  Two r = draw_scene(self, s, c, d, e, f);
  while (olds) { olds--; memcpy(old[olds].at, old[olds].was, 16); }
  return r;
}
static void hsl(float *to, const char *name, unsigned rgb, int alpha) {
  const char *c = getenv("ENTROPY_DISCORD_COLORS"); if (c && (c = strstr(c, name))) sscanf(c + strlen(name), "%6x", &rgb);
  float r = (rgb >> 16 & 255) / 255.f, g = (rgb >> 8 & 255) / 255.f, b = (rgb & 255) / 255.f, hi = fmaxf(r, fmaxf(g, b)), lo = fminf(r, fminf(g, b)), w = hi - lo;
  to[2] = (hi + lo) / 2; to[1] = w > 0 ? w / (1 - fabsf(2 * to[2] - 1)) : 0; to[0] = w <= 0 ? 0 : (hi == r ? fmodf((g - b) / w + 6, 6) : hi == g ? (b - r) / w + 2 : (r - g) / w + 4) / 6; to[3] = alpha / 255.f;
}
// The one call of the drawing function goes to a small bridge near the program, and from there to us.
static bool scene_in(void) {
  if (!place.calls || !place.quads || !place.letters) { say("scene: not found"); return false; }
  uint8_t *to = NULL, *bridge = MAP_FAILED;
  for (uint32_t i = 0; i < place.calls; i++) {
    uint8_t *p = (uint8_t *)img.base + place.call[i]; int32_t x; if (!within(img.code, p, 5) || *p != 0xe8) { say("scene: no call at %p", (void *)p); return false; }
    memcpy(&x, p + 1, 4); if (to && to != p + 5 + x) return false; to = p + 5 + x;
  }
  if (!in_code((uintptr_t)to)) return false;
  for (uintptr_t at = (img.base & ~0xffffful) - (16ul << 20), i = 0; bridge == MAP_FAILED && i < 64; i++, at -= 16ul << 20) bridge = mmap((void *)at, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (bridge == MAP_FAILED) { say("scene: no room near the program"); return false; }
  memcpy(bridge, "\x48\xb8", 2); void *me = (void *)scene; memcpy(bridge + 2, &me, 8); memcpy(bridge + 10, "\xff\xe0", 2); mprotect(bridge, 4096, PROT_READ | PROT_EXEC);
  hsl(black, "box=", 0x040202, 254); hsl(red, "hot=", 0xe01414, 254); hsl(broken, "faint=", 0x5c1f22, 247);
  hsl(ink_of_text, "text=", 0xff6a60, 254); hsl(pale, "pale=", 0xffe8e0, 254);
  draw_scene = (SceneFn)to; int done = 0;
  for (uint32_t i = 0; i < place.calls; i++) {
    uint8_t *p = (uint8_t *)img.base + place.call[i]; ptrdiff_t far = bridge - (p + 5); int32_t x = far;
    if (far != x || !open_pages(p, 5, PROT_READ | PROT_WRITE | PROT_EXEC)) continue;
    memcpy(p + 1, &x, 4); open_pages(p, 5, PROT_READ | PROT_EXEC); done++;
  }
  say("scene: %d of %u calls, boxes at %x, letters at %x", done, place.calls, place.quads, place.letters);
  return done > 0 && (uint32_t)done == place.calls;
}

// ---- start

static void leave_children_alone(void) {                                           // browsers and helpers get no library of ours
  Dl_info me; const char *l = getenv("LD_PRELOAD"); if (!l || !dladdr(&leave_children_alone, &me)) return;
  char *copy = strdup(l), *keep = calloc(1, strlen(l) + 2), *s = NULL;
  for (char *p = strtok_r(copy, ": ", &s); p; p = strtok_r(NULL, ": ", &s)) if (strcmp(p, me.dli_fname)) { if (*keep) strcat(keep, ":"); strcat(keep, p); }
  if (*keep) setenv("LD_PRELOAD", keep, 1); else unsetenv("LD_PRELOAD");
  free(copy); free(keep);
}
// The theme ends in a part that keeps it readable without our black letters (safe.css). Where they are found that part is cut
// off again, before Sunbird reads the theme, and scene-ok says for which client, so that a change of theme leaves it out.
static void readable(bool black_letters) {
  char path[4096], mark[4096]; struct stat exe;
  snprintf(path, sizeof path, "%s/themes/entropy.theme.css", home); snprintf(mark, sizeof mark, "%s/scene-ok", home);
  if (!black_letters) { unlink(mark); return; }
  size_t n; char *css = read_file(path, &n); if (!css) return;
  char *cut = strstr(css, "/* entropy: until the black letters are there */");
  if (cut && truncate(path, cut - css)) say("theme: cannot write %s", path);
  free(css);
  char self[4096]; ssize_t len = readlink("/proc/self/exe", self, sizeof self - 1); self[len > 0 ? len : 0] = 0;
  FILE *f = len <= 0 || stat("/proc/self/exe", &exe) ? NULL : fopen(mark, "w");
  if (f) { fprintf(f, "%lld-%lld %s\n", (long long)exe.st_size, (long long)exe.st_mtime, self); fclose(f); }
}

// Our folder: the Sunbird home this library lies in (HOME/native/HASH.so), or what a test says.
static const char *find_home(void) {
  static char p[1024]; const char *e = getenv("ENTROPY_DISCORD"); if (e && *e) return e;
  Dl_info me; if (!dladdr(&leave_children_alone, &me) || strlen(me.dli_fname) >= sizeof p) return NULL;
  strcpy(p, me.dli_fname);
  char *file = strrchr(p, '/'); if (!file) return NULL; *file = 0;
  char *dir = strrchr(p, '/'); if (!dir || strcmp(dir, "/native")) return NULL; *dir = 0;
  return p;
}
// ENTROPY_PLAIN_CLIENTS=1: hook nothing and hand Sunbird the person's own folder, which it asks for once more after us.
static bool plain(void) {
  const char *e = getenv("ENTROPY_PLAIN_CLIENTS"); if (!e || !*e || !strcmp(e, "0")) return false;
  const char *d = getenv("LIBDISCORD_DATA_DIR"), *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME"); char p[1024];
  if (d) snprintf(p, sizeof p, "%s/sunbird", d);
  else if (x && *x) snprintf(p, sizeof p, "%s/discord-phoenix/sunbird", x);
  else snprintf(p, sizeof p, "%s/.local/share/discord-phoenix/sunbird", h ? h : "");
  setenv("PHOENIX_HOME", p, 1); return true;
}
__attribute__((constructor)) static void start(void) {
  home = find_home(); leave_children_alone();
  dl_iterate_phdr(look_at, NULL); if (!home || !*img.build || img.code.n < 20 << 20) return;       // a helper, not the client
  if (plain()) return;
  char p[1100]; snprintf(p, sizeof p, "%s/look.log", home); out = fopen(p, "we");
  if (getenv("ENTROPY_DISCORD_SAY")) out_too = stderr;
  if (!getenv("ENTROPY_DISCORD_COLORS")) {
    snprintf(p, sizeof p, "%s/colors", home); size_t n = 0; char *c = read_file(p, &n);
    if (c) { c[strcspn(c, "\n")] = 0; setenv("ENTROPY_DISCORD_COLORS", c, 1); free(c); }
  }
  say("build %s", img.build);
  if (!recall()) { learn(); say("learned: %u texts, table %llx", place.inks, (unsigned long long)place.table); }
  const char *off = getenv("ENTROPY_DISCORD_LEAVE"); if (!off) off = "";           // "ink", "scene" or "type": leave that part out
  if (!strstr(off, "ink")) ink();
  readable(!strstr(off, "scene") && scene_in());
  if (!strstr(off, "type")) type();
}
// What Sunbird calls in a library it starts before the client's own code. All of ours is done by then.
__attribute__((visibility("default"))) int sunbird_native_early(const void *api) { (void)api; return 0; }
