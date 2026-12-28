/* The big bang: a new account's first start. The log falls into one point, a key sets it off, and out of what flies apart
 * comes a galaxy that has no shape yet. Every question answered gives it some: the letters of the answer break off, fly
 * over and stay in it as stars. When all is said it whirls and opens onto the desktop, as at every start (whirl.h).
 *
 * It only asks. What the answers mean is up to bang-apply, which gets them as KEY=VALUE while the galaxy gathers speed.
 * It runs inside the cover, so that log, bang, galaxy and desktop are one picture. `entropy-cover bang` does it again. */
#include <stdarg.h>
#include <sys/wait.h>
#include <xkbcommon/xkbcommon.h>

#define DROP_MS   950.0      /* the log falls in */
#define BLOW_MS   2100.0     /* from the key to the first question */
#define FLY_MS    1150.0     /* a letter's way into the galaxy */
#define GROW_MS   1500.0     /* the galaxy takes on what one answer gives it */
#define SPIN_MS   1100.0     /* from its slow turn to the whirl's */
#define DAY_MS    90000.0    /* the slow turn, once around */
#define APPLY_MS  9000.0     /* the desktop opens after this long, whatever bang-apply still does */
#define PANEL     46         /* letters across */
#define LEFT      4
#define ROWS_MAX  64
#define FLIES     640

enum { OFF, LOG, CLOSE, DROP, POINT, BLOW, ASK, LAND };
enum { HEAD, PICK, CHECK, TYPE };
struct row { uint8_t kind, group; bool on; char id[48], text[48]; };
struct step { const char *when, *name, *ask; struct row row[ROWS_MAX]; int n, at, top; };
static struct step steps[] = {
	{ .when = "10^-43 seconds",      .name = "gravity", .ask = "how heavy are your windows?" },
	{ .when = "3 minutes",           .name = "letters", .ask = "what do you write with?" },
	{ .when = "380 000 years",       .name = "light",   .ask = "what color is the first light?" },
	{ .when = "200 million years",   .name = "stars",   .ask = "what will you make here?" },
	{ .when = "10 billion years",    .name = "life",    .ask = "who else is here?" },
	{ .when = "13.8 billion years",  .name = "time",    .ask = "how do you read a clock?" },
	{ .when = "10^100 years",        .name = "the end", .ask = "what are the last words?" },
};
#define STEPS ((int)(sizeof steps / sizeof *steps))

struct fly { float r0, a0, r1, a1; uint32_t ch; double at, back; int step; uint16_t luck; };
static struct {
	int phase, step; double since, at, ticked, shown, painted, typed; float rot, speed, grown;
	bool again, desktop, still, moved; int out; double asked;                /* out: bang-apply has not finished while this is open */
	struct fly fly[FLIES]; int flies; struct screen *main;
	uint32_t from[16], to[16], ours[16]; double tint;
	struct { int x0, x1, y, what; } zone[16]; int zones;
	uint32_t held; double repeat; int px, py;
} bang;
static struct { uint32_t ch; uint8_t fg, bg; bool set; } ui[MAX_ROWS][MAX_COLS];

/* ---- the questions ---- */
static struct row *row_add(int s, int kind, int group, const char *id, const char *text, bool on) {
	struct step *p = steps + s; if (p->n == ROWS_MAX) return NULL;
	struct row *r = p->row + p->n++; r->kind = (uint8_t)kind; r->group = (uint8_t)group; r->on = on;
	snprintf(r->id, sizeof r->id, "%s", id); snprintf(r->text, sizeof r->text, "%s", text); return r;
}
/* One value out of a file of `key = "value"` or `key value` lines. */
static bool value_of(const char *path, const char *key, char *out, size_t cap) {
	FILE *f = fopen(path, "re"); char l[400]; size_t k = strlen(key); bool yes = false; if (!f) return false;
	while (!yes && fgets(l, sizeof l, f)) {
		char *s = l + strspn(l, " \t"); if (strncmp(s, key, k) || !strchr(" \t=", s[k])) continue;
		s += k; s += strspn(s, " \t="); s[strcspn(s, "\r\n")] = 0; if (*s == '"') { s++; s[strcspn(s, "\"")] = 0; }
		snprintf(out, cap, "%s", s); yes = true;
	}
	fclose(f); return yes;
}
static int by_name(const void *a, const void *b) { return strcmp(a, b); }
static int names_in(const char *dir, const char *end, char (*out)[48], int max) {
	DIR *d = opendir(dir); struct dirent *e; int n = 0; size_t k = strlen(end); if (!d) return 0;
	while (n < max && (e = readdir(d))) {
		size_t l = strlen(e->d_name); if (*e->d_name == '.' || l <= k || l - k >= 48 || strcmp(e->d_name + l - k, end)) continue;
		snprintf(out[n++], 48, "%.*s", (int)(l - k), e->d_name);
	}
	closedir(d); qsort(out, (size_t)n, 48, by_name); return n;
}
static const char *home_file(const char *rest) { static char p[4][300]; static int i; char *s = p[i++ & 3]; const char *h = getenv("HOME"); snprintf(s, sizeof *p, "%s/%s", h ? h : "", rest); return s; }
/* What was answered the last time, else what the system starts with. */
static const char *answer(const char *key, const char *start) { static char v[200]; return value_of(home_file(".config/entropy/choices"), key, v, sizeof v) ? v : start; }
static bool among(const char *list, const char *id) {
	size_t k = strlen(id); for (const char *s = list; (s = strstr(s, id)); s += k) if ((s == list || s[-1] == ',') && (!s[k] || s[k] == ',')) return true;
	return false;
}
#define THEMES "/usr/share/entropy/desktop/themes"
#define KITS   "/usr/share/entropy/kits"
static void questions(void) {
	static char name[ROWS_MAX][48]; char now_[200], v[200], path[300]; int n;
	#define NOW(key, start) snprintf(now_, sizeof now_, "%s", answer(key, start))
	#define ONE(s, g, id, text) row_add(s, PICK, g, id, text, !strcmp(now_, id))
	#define ANY(s, g, id, text) row_add(s, CHECK, g, id, text, among(now_, id))
	NOW("windows", "floating");
	ONE(0, 1, "floating", "they float");
	ONE(0, 1, "dwindle", "they fall into tiles");
	ONE(0, 1, "scrolling", "they line up in columns");
	NOW("layouts", "us"); row_add(1, HEAD, 0, "", "keyboards", false);
	static const char *const boards[][2] = { { "us", "english" }, { "ru", "russian" }, { "es", "spanish" }, { "latam", "spanish, latin america" }, { "ua", "ukrainian" }, { "br", "portuguese, brazil" }, { "de", "german" }, { "fr", "french" }, { "it", "italian" }, { "pl", "polish" } };
	for (size_t i = 0; i < sizeof boards / sizeof *boards; i++) ANY(1, 1, boards[i][0], boards[i][1]);
	NOW("switch", "grp:alt_shift_toggle"); row_add(1, HEAD, 0, "", "from one to the next", false);
	ONE(1, 2, "grp:alt_shift_toggle", "alt + shift"); ONE(1, 2, "grp:win_space_toggle", "super + space"); ONE(1, 2, "grp:ctrl_shift_toggle", "ctrl + shift");
	NOW("theme", "entropy"); ONE(2, 1, "entropy", "entropy");
	n = names_in(THEMES, "", name, ROWS_MAX);
	for (int i = 0; i < n; i++) if (strcmp(name[i], "entropy")) { snprintf(path, sizeof path, THEMES "/%s/colors.toml", name[i]); if (value_of(path, "accent", v, sizeof v)) { char t[48]; snprintf(t, sizeof t, "%s", name[i]); for (char *c = t; *c; c++) if (*c == '-') *c = ' '; ONE(2, 1, name[i], t); } }
	NOW("kits", ""); n = names_in(KITS, ".toml", name, 24);
	for (int i = 0; i < n; i++) { char title[48]; snprintf(path, sizeof path, KITS "/%s.toml", name[i]); if (value_of(path, "title", title, sizeof title)) ANY(3, 1, name[i], title); }
	NOW("agent", "claude"); row_add(4, HEAD, 0, "", "an agent to talk to", false);
	ONE(4, 1, "claude", "claude code"); ONE(4, 1, "opencode", "opencode"); ONE(4, 1, "none", "nobody");
	NOW("clients", "steam,discord,telegram"); row_add(4, HEAD, 0, "", "who wears the first light's colors", false);
	ANY(4, 2, "steam", "steam"); ANY(4, 2, "discord", "discord"); ANY(4, 2, "telegram", "telegram");
	NOW("clock", "24"); row_add(5, HEAD, 0, "", "half past five in the afternoon", false);
	ONE(5, 1, "24", "17:30"); ONE(5, 1, "12", "5:30 pm");
	NOW("bar", "bottom"); row_add(5, HEAD, 0, "", "the bar", false);
	ONE(5, 2, "bottom", "at the bottom"); ONE(5, 2, "top", "at the top");
	NOW("goodbye", ""); bool own = *now_;
	row_add(6, PICK, 1, "", "a different one each time", !own);
	struct row *r = row_add(6, TYPE, 1, "own", "", own); if (r && own) snprintf(r->text, sizeof r->text, "%s", now_);
	for (int s = 0; s < STEPS; s++) {      /* the cursor starts on what holds now */
		struct step *p = steps + s; p->at = -1;
		for (int i = 0; i < p->n; i++) if (p->row[i].kind != HEAD && (p->at < 0 || (p->row[i].on && !p->row[p->at].on))) p->at = i;
		if (p->at < 0) p->at = 0;
	}
}
/* The answer in a few words, for the log. */
static void said(int s, char *out, size_t cap) {
	size_t n = 0; *out = 0;
	for (int i = 0; i < steps[s].n; i++) { const struct row *r = steps[s].row + i; if (r->kind != HEAD && r->on && n < cap) n += (size_t)snprintf(out + n, cap - n, "%s%s", n ? ", " : "", r->text); }
	if (!n) snprintf(out, cap, "%s", s == 3 ? "none for now" : "-");
}

/* ---- colors ---- */
static uint32_t blend(uint32_t a, uint32_t b, float t) { uint32_t c = 0; for (int k = 0; k < 24; k += 8) c |= (uint32_t)(mix((float)(a >> k & 255), (float)(b >> k & 255), t) + .5f) << k; return c; }
/* A theme's colors as the sixteen the letters are drawn in: from its background over its accent to its brightest text. */
static void light(const char *theme) {
	char path[300], v[3][32]; memcpy(bang.from, palette, sizeof palette); bang.tint = now(); memcpy(bang.to, bang.ours, sizeof palette);
	if (!strcmp(theme, "entropy")) return;
	snprintf(path, sizeof path, THEMES "/%s/colors.toml", theme);
	static const char *const key[] = { "background", "accent", "foreground" }; uint32_t c[3];
	for (int i = 0; i < 3; i++) { if (!value_of(path, key[i], v[i], sizeof *v) || *v[i] != '#') return; c[i] = (uint32_t)strtoul(v[i] + 1, NULL, 16) & 0xffffff; }
	static const struct { uint8_t i, over; float t; } made[] = { { 4, 0, .36f }, { 8, 0, .5f }, { 5, 0, .7f }, { 12, 0, .62f }, { 6, 0, .75f }, { 7, 0, .88f }, { 2, 0, 1 }, { 10, 0, 1 }, { 13, 1, .15f }, { 1, 1, .3f }, { 14, 1, .3f }, { 3, 1, .4f }, { 11, 1, .5f }, { 15, 1, .5f }, { 9, 1, 1 } };
	bang.to[0] = c[0]; for (size_t i = 0; i < sizeof made / sizeof *made; i++) bang.to[made[i].i] = made[i].over ? blend(c[1], c[2], made[i].t) : blend(c[0], c[1], made[i].t);
}
static const char *theme_on(bool cursor) { struct step *p = steps + 2; if (cursor) return p->row[p->at].id; for (int i = 0; i < p->n; i++) if (p->row[i].on) return p->row[i].id; return "entropy"; }

/* ---- the panel ---- */
static int say(int x, int y, int fg, int bg, const char *fmt, ...) {
	char b[512]; va_list v; va_start(v, fmt); vsnprintf(b, sizeof b, fmt, v); va_end(v);
	for (const unsigned char *s = (const unsigned char *)b; *s && x < MAX_COLS && y >= 0 && y < MAX_ROWS; x++) {
		uint32_t c = *s; int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (more) c &= 63u >> more;
		for (s++; more-- && (*s & 0xc0) == 0x80; s++) c = c << 6 | (*s & 63);
		ui[y][x].ch = c; ui[y][x].fg = (uint8_t)fg; ui[y][x].bg = (uint8_t)bg; ui[y][x].set = true;
	}
	return x;
}
static int letters_in(const char *s) { int n = 0; for (; *s; s++) n += (*s & 0xc0) != 0x80; return n; }
static void bar_of(int x, int y, int w, int bg) { for (int i = 0; i < w && x + i < MAX_COLS && y < MAX_ROWS; i++) { ui[y][x + i].ch = ' '; ui[y][x + i].bg = (uint8_t)bg; ui[y][x + i].set = true; } }
static void zone(int x0, int x1, int y, int what) { if (bang.zones < 16) { bang.zone[bang.zones].x0 = x0; bang.zone[bang.zones].x1 = x1; bang.zone[bang.zones].y = y; bang.zone[bang.zones++].what = what; } }
static int key_cap(int x, int y, const char *key, const char *does, int what) { int e = say(say(x, y, 9, 0, "[%s]", key), y, 13, 0, " %s  ", does); zone(x, e - 2, y, what); return e; }
enum { DO_NEXT = 1, DO_BACK, DO_REST, DO_TICK, DO_CALM, DO_GO };
static int panel_y, list_y, list_n;
static void lay(double t) {
	struct screen *o = bang.main; int z = zoom(o), R = o->h * o->scale / (CELL_H * z), y = 2, x = LEFT; bang.zones = 0; list_n = 0;
	for (int i = 0; i < MAX_ROWS; i++) memset(ui[i], 0, sizeof ui[i]);
	if (bang.phase == POINT) {
		y = (int)(HUB_Y * (float)R) - 1; if (t - bang.since < 500) return;
		say(x, y, 15, 0, "nothing has happened yet."); bool on = bang.still || fmod(t - bang.since, 1060) < 700;
		zone(x, x + 15, y + 2, DO_GO); say(x, y + 2, 9, 0, "> press any key%s", on ? "\u2588" : " "); key_cap(x, y + 4, "m", bang.still ? "calm: no flash, no movement" : "without the flash and the movement", DO_CALM); return;
	}
	if (bang.phase != ASK && bang.phase != LAND) return;
	char v[256]; int last = bang.phase == LAND ? STEPS : bang.step;
	say(x, y++, 7, 0, "[    0.000000] bang");
	for (int s = 0; s < last; s++, y++) {
		said(s, v, sizeof v); int room = PANEL + 10 - 18, e = 0, k = 0; for (; v[e] && k < room; e++) k += (v[e + 1] & 0xc0) != 0x80;
		if (v[e]) { while (e && (v[e] & 0xc0) == 0x80) e--; v[e] = 0; }
		int at = say(x, y, 7, 0, "[  "); at = say(at, y, 2, 0, "OK"); at = say(at, y, 7, 0, "  ] %-8s", steps[s].name); say(at, y, 15, 0, "%s", v);
	}
	if (bang.phase == LAND || t - bang.shown < 0) return;
	panel_y = ++y; const struct step *p = steps + (bang.step < STEPS ? bang.step : STEPS - 1); int foot = R - 4;
	for (int i = 0; i < PANEL; i++) { bar_of(x - 1 + i, y, 1, 0); if (noise((uint32_t)i / 3, 40u + (uint32_t)bang.step) % 5 > 1 && (i % 3 < 2 || noise((uint32_t)i, 7) & 1)) say(x - 1 + i, y, 2, 0, "\u2500"); }
	#define LINE() bar_of(x - 1, ++y, PANEL, 0)
	if (bang.step >= STEPS) {
		LINE(); say(x, y, 0, 2, " until then "); LINE(); LINE(); say(x, y, 15, 0, "a galaxy, a red dwarf, a desk."); LINE(); LINE();
		say(x, y, 0, 9, " > open it "); zone(x, x + 11, y, DO_NEXT); LINE(); LINE(); int k = key_cap(x, y, "enter", "open", DO_NEXT); key_cap(k, y, "esc", "back", DO_BACK); LINE(); return;
	}
	LINE(); say(x, y, 7, 0, "[***   ] %s", p->when); LINE(); LINE(); say(x, y, 0, 2, " %s ", p->ask); LINE();
	int room = foot - y - 2; if (room > p->n) room = p->n; if (room < 3) room = 3;
	struct step *q = steps + bang.step; if (q->at < q->top) q->top = q->at; if (q->at >= q->top + room) q->top = q->at - room + 1;
	if (q->top == 1 && q->row[0].kind == HEAD && q->at < room) q->top = 0;
	if (q->top + room > q->n) q->top = q->n - room;
	if (q->top < 0) q->top = 0;
	list_y = y + 1; list_n = room;
	for (int i = q->top; i < q->top + room && i < q->n; i++) {
		const struct row *r = q->row + i; bool here = i == q->at; int fg = here ? 0 : r->on ? 9 : 15, bg = here ? 9 : 0; LINE();
		if (r->kind == HEAD) { say(x, y, 13, 0, "$ %s", r->text); continue; }
		if (here) bar_of(x, y, PANEL - 2, 9);
		int e = say(x, y, fg, bg, "%s[%c] %s", here ? "> " : "  ", r->on ? 'x' : ' ', r->kind == TYPE ? "only these: " : r->text);
		if (r->kind == TYPE) { e = say(e, y, fg, bg, "%s", r->text); if (here && (bang.still || fmod(t - bang.typed, 1060) < 600)) say(e, y, 0, 9, "_"); }
	}
	int more = q->n - q->top - room; if (more > 0) say(x + PANEL - 11, y, 13, 0, " %d more ", more);
	LINE(); LINE(); int k = x; if (q->row[q->at].kind != TYPE) k = key_cap(k, y, "space", "choose", DO_TICK);
	k = key_cap(k, y, "enter", "next", DO_NEXT); if (bang.step || bang.again) key_cap(k, y, "esc", bang.step ? "back" : "leave", DO_BACK);
	LINE(); key_cap(x, y, "tab", "leave the rest as it is", DO_REST);
	#undef LINE
}
static void panel_paint(struct screen *o, uint32_t *px, int W, int H, double t) {
	int z = zoom(o), w = CELL_W * z, h = CELL_H * z; double age = t - bang.shown; bool torn = !bang.still && bang.phase == ASK && age < 170;
	for (int y = 0; y < MAX_ROWS && y * h < H; y++) {
		int slip = torn && y >= panel_y ? (int)(noise((uint32_t)y, (uint32_t)(t / 45)) % 7) - 3 : 0; slip *= 8 * z;
		for (int x = 0; x < MAX_COLS && x * w < W; x++) {
			if (!ui[y][x].set) continue;
			const unsigned char *g = ui[y][x].ch > ' ' ? glyph(ui[y][x].ch) : NULL; uint32_t fg = 0xff000000 | palette[ui[y][x].fg], bg = 0xff000000 | palette[ui[y][x].bg];
			for (int r = 0; r < h && y * h + r < H; r++) {
				unsigned bits = g ? (unsigned)(g[r / z * 2] << 8 | g[r / z * 2 + 1]) : 0; uint32_t *line = px + (y * h + r) * W;
				for (int b = 0; b < w; b++) { int at = x * w + b + slip; if (at >= 0 && at < W) line[at] = bits >> (15 - b / z) & 1 ? fg : bg; }
			}
		}
	}
}

/* ---- the universe ---- */
/* Which part of the way from the cloud to its place in the galaxy a star has come: the core first, the arms' ends last. */
static float settled(const struct whirl *w, int i) { float order = .82f * (float)i / (float)w->n + .18f * w->star[i].luck / 65535.0f; return ease(part((bang.grown * 1.3f - order) / .3f)); }
static void universe(struct screen *o, uint32_t *px, int W, int H, double t) {
	struct whirl *w = o->whirl; int cw = 8 * w->unit, ch = 16 * w->unit, gw = W / cw + 1, gh = H / ch + 1; float age = (float)(t - bang.at), cl = cosf(LEAN), sl = sinf(LEAN);
	uint32_t bg = 0xff000000 | palette[0]; for (int i = 0; i < W * H; i++) px[i] = bg;
	if (!grid_clear(gw, gh)) return;
	float burst = bang.still ? 1 : 1 - expf(-age / 460), hot = bang.still ? 0 : 5.5f * expf(-age / 620);
	for (int i = 0; i < w->n; i++) {
		const struct star *s = w->star + i; uint32_t a_ = noise((uint32_t)i, 301), b_ = noise((uint32_t)i, 302); float k = settled(w, i), luck = s->luck / 65535.0f;
		float rc = w->far * (.03f + .99f * powf(b_ / 65535.0f, .95f)) * burst, ac = a_ / 65535.0f * 2 * PI, d = remainderf(s->a1 - ac, 2 * PI); if (d > 0) d -= 2 * PI;
		float r = mix(rc, s->r1, k), a = ac + d * k + bang.rot, f = mix(.94f, FLAT, k), c = k >= 1 ? cl : cosf(LEAN * k), n = k >= 1 ? sl : sinf(LEAN * k), u = r * cosf(a), v = r * sinf(a) * f;
		int cx = (int)floorf((w->hx + u * c - v * n) / cw), cy = (int)floorf((w->hy + u * n + v * c) / ch); if (cx < 0 || cy < 0 || cx >= gw || cy >= gh) continue;
				float clump = noise((uint32_t)(ac * 5), (uint32_t)(8 * b_ / 65535)) / 65535.0f, near_ = 1 - part(rc / (w->far * .62f));      /* gas lies in clumps, thicker toward the middle */
		float level = mix(1.2f + 2.4f * near_ * (.35f + luck) + 1.6f * clump * luck + 1.6f * (luck > .94f) + hot * (.5f + .5f * luck), s->level, k) + 1.6f * k * (1 - k) * 4 * (luck > .6f);
		if (!bang.still && noise((uint32_t)i, (uint32_t)(t / 650 + luck * 9)) > 64400) level += 1.4f;
		int l = (int)level; put(cy * gw + cx, l < 1 ? 1 : l > 6 ? 6 : l, ch, 0, heat[l < 1 ? 1 : l > 6 ? 6 : l]);
	}
	if (!bang.still && age < 900) {      /* the front runs out over the screen, white first, and cools behind itself */
		float front = w->far * 1.25f * (1 - expf(-age / 190)), after = expf(-age / 170);
		for (int cy = 0; cy < gh; cy++) for (int cx = 0; cx < gw; cx++) {
			float dx = (cx + .5f) * cw - w->hx, dy = (cy + .5f) * ch - w->hy, r = hypotf(dx, dy), rag = noise((uint32_t)cx, (uint32_t)cy + (uint32_t)(age / 50) * 131) / 65535.0f; r *= .93f + .14f * rag;
			if (r > front) continue;
			int l = (int)(7.4f * after * (.55f + .45f * r / (front + 1)) + (front - r < 70 * w->s ? 2.5f * (1 - age / 900) : 0) + rag * 1.3f - .9f); if (l > 0) put(cy * gw + cx, l > 6 ? 6 : l, ch, 0, heat[l > 6 ? 6 : l]);
		}
	}
	for (int i = 0; o == bang.main && i < bang.flies; i++) {      /* the answers */
		struct fly *y = bang.fly + i; float luck = y->luck / 65535.0f, e0 = (float)((t - y->at) / FLY_MS) - .28f * luck; if (y->back > 0) e0 = part(e0 > 1 ? 1 : e0) - (float)((t - y->back) / (FLY_MS * .45));
		if (y->back > 0 && e0 <= 0) { *y = bang.fly[--bang.flies]; i--; continue; }
		for (int ghost = 2; ghost >= 0; ghost--) {
			float e = part(e0 - ghost * .022f), k = ease(e); if (bang.still) e = k = 1;
			if (ghost && (e <= 0 || e >= 1)) continue;
			float r = mix(y->r0, y->r1, powf(k, 1.25f)), turn = remainderf(y->a1 + bang.rot - y->a0, 2 * PI); if (turn > 0) turn -= 2 * PI;
			float a = y->a0 + turn * k, f = mix(1, FLAT, k), l = LEAN * k, u = r * cosf(a), v = r * sinf(a) * f, sx = w->hx + u * cosf(l) - v * sinf(l), sy = w->hy + u * sinf(l) + v * cosf(l);
			int cx = (int)floorf(sx / cw), cy = (int)floorf(sy / ch); if (cx < 0 || cy < 0 || cx >= gw || cy >= gh) continue;
			if (e <= 0) { small_letter(px, W, H, (int)sx, (int)sy, CELL_H, w->zoom, y->ch, 0xff000000 | palette[9]); continue; }
			int size = (int)mix((float)(CELL_H * w->zoom), (float)ch, part(e * 1.4f)); put(cy * gw + cx, 6 - ghost * 2, size, ghost ? 0 : y->ch, ghost ? 2 : t - y->at < FLY_MS * 2.2 ? 9 : 15);
		}
	}
	letters_paint(w, px, W, H, true);
}
/* Before it: the log on its way into the point, and the point. */
static void before(struct screen *o, uint32_t *px, int W, int H, double t) {
	struct whirl *w = o->whirl; int cw = 8 * w->unit, ch = 16 * w->unit, gw = W / cw + 1, gh = H / ch + 1; float all = bang.phase == DROP ? part((float)((t - bang.since) / DROP_MS)) : 1;
	uint32_t bg = 0xff000000 | palette[0]; for (int i = 0; i < W * H; i++) px[i] = bg;
	if (all < 1 && grid_clear(gw, gh)) {
		for (int i = 0; i < w->n; i++) {
			const struct star *s = w->star + i; float from = .30f * s->start / .34f, luck = s->luck / 65535.0f;
			for (int ghost = 2; ghost >= 0; ghost--) {
				float q = part((all - ghost * .02f - from) / (.93f - from)); if (q >= 1) continue;
				float left = 1 - powf(q, 2.1f), r = s->r0 * left, a = s->a0 - 1.1f * -logf(left + .04f) * (q > 0) * (.7f + .6f * luck), x = w->hx + r * cosf(a), y = w->hy + r * sinf(a);
				if (q <= 0) { if (!ghost) small_letter(px, W, H, (int)lrintf(x), (int)lrintf(y), CELL_H, w->zoom, s->ch, 0xff000000 | palette[s->color]); continue; }
				int cx = (int)floorf(x / cw), cy = (int)floorf(y / ch), l = 4 + (int)(2.6f * q) - ghost * 2; if (cx < 0 || cy < 0 || cx >= gw || cy >= gh) continue;
				l = l < 1 ? 1 : l > 6 ? 6 : l; put(cy * gw + cx, l, (int)mix((float)(CELL_H * w->zoom), (float)ch, part(q * 1.6f)), q < .6f && !ghost ? s->ch : 0, q < .35f && !ghost ? s->color : heat[l]);
			}
		}
		letters_paint(w, px, W, H, true); if (all < .5f) return;
	}
	double p = bang.still ? .3 : fmod(t - bang.since, 1060) / 1060; float beat = bang.phase == DROP ? 1 : (float)(.5 + .5 * cos(p * 2 * PI));      /* it waits, like a caret */
	if (bang.phase == BLOW) { p = (t - bang.since) / 260; beat = p < 1 ? (float)(1 - p) : 0; if (p > .85) return; }
	small_letter(px, W, H, (int)w->hx, (int)w->hy, beat > .5f ? CELL_H : 16, w->zoom, beat > .75f ? '@' : beat > .3f ? '*' : '.', 0xff000000 | palette[beat > .6f ? 9 : beat > .25f ? 15 : 2]);
}
/* False when the opening takes over. */
static bool bang_draw(struct screen *o, uint32_t *px, int W, int H, double t) {
	if (!o->whirl && (o->whirl = calloc(1, sizeof *o->whirl))) whirl_plan(o->whirl, W, H, zoom(o));
	if (!o->whirl) return false;
	if (bang.phase == CLOSE) {      /* the desktop that is there goes in first */
		if (!o->word && (o->word = calloc(1, sizeof *o->word))) word_plan(o->word, o->whirl, W, H, "");
		float at = (float)(t - bang.since), fall = at - (float)CLOSE_MS; goodbye_draw(o->whirl, o->word, px, W, H, at, fall > 0 ? fall : -1); return true;
	}
	if (bang.phase < BLOW || (bang.phase == BLOW && t < bang.at)) before(o, px, W, H, t); else universe(o, px, W, H, t);
	if (o == bang.main) { lay(t); panel_paint(o, px, W, H, t); }
	return true;
}

/* ---- answering ---- */
static void phase(int p) { bang.phase = p; bang.since = now(); }
static void ask(int s, double wait) { bang.step = s; bang.shown = now() + (bang.still ? 0 : wait); bang.typed = now(); light(s < STEPS && s == 2 ? theme_on(true) : theme_on(false)); }
/* The letters on the panel that were the answer, on their way into the galaxy's arms. */
static void let_fly(int s) {
	struct screen *o = bang.main; const struct whirl *w = o->whirl; const struct step *p = steps + s; int z = zoom(o); if (!w) return;
	for (int i = p->top; i < p->top + list_n && i < p->n; i++) {
		if (p->row[i].kind == HEAD || !p->row[i].on) continue;
		int y = list_y + i - p->top; for (int x = LEFT + 6; x < LEFT + PANEL - 2; x++) {
			if (!ui[y][x].set || ui[y][x].ch <= ' ' || bang.flies == FLIES) continue;
			uint32_t luck = noise((uint32_t)(s * 97 + x), (uint32_t)(y * 31 + 5)); struct fly *f = bang.fly + bang.flies++; float dx = ((float)x + .5f) * (float)(CELL_W * z) - w->hx, dy = ((float)y + .5f) * (float)(CELL_H * z) - w->hy;
			*f = (struct fly){ .r0 = hypotf(dx, dy), .a0 = atan2f(dy, dx), .ch = ui[y][x].ch, .at = now(), .step = s, .luck = (uint16_t)noise(luck, 3) };
			for (int k = 0; k < 40; k++) {      /* a place on a bright arm */
				const struct star *q = w->star + (noise(luck, (uint32_t)k + 11) * (uint32_t)w->n >> 16); f->r1 = q->r1; f->a1 = q->a1; if (q->level >= 3 && q->r1 > 90 * w->s && q->r1 < 480 * w->s) break;
			}
		}
	}
}
static void pick(struct step *p, int i) {
	struct row *r = p->row + i; if (r->kind == HEAD) return;
	if (r->kind == CHECK) { r->on = !r->on; if (p == steps + 1 && !r->on) { bool any = false; for (int k = 0; k < p->n; k++) any |= p->row[k].kind == CHECK && p->row[k].on; r->on = !any; } return; }      /* never without a keyboard */
	for (int k = 0; k < p->n; k++) if (p->row[k].group == r->group && p->row[k].kind != CHECK && p->row[k].kind != HEAD) p->row[k].on = k == i;
}
static void apply(void) {
	int pipes[2]; char arg[12][240]; char *argv[14] = { "/usr/lib/entropy/boot/bang-apply" }; int n = 0; if (pipe2(pipes, O_CLOEXEC)) return;
	static const char *const keys[STEPS][3] = { { "", "windows" }, { "", "layouts", "switch" }, { "", "theme" }, { "", "kits" }, { "", "agent", "clients" }, { "", "clock", "bar" }, { "", "goodbye" } };
	for (int s = 0; s < STEPS; s++) for (int g = 1; g < 3 && keys[s][g]; g++) {
		size_t k = (size_t)snprintf(arg[n], sizeof *arg, "%s=", keys[s][g]); bool first = true;
		for (int i = 0; i < steps[s].n; i++) { const struct row *r = steps[s].row + i; if (r->kind == HEAD || r->group != g || !r->on || k >= sizeof *arg) continue; k += (size_t)snprintf(arg[n] + k, sizeof *arg - k, "%s%s", first ? "" : ",", r->kind == TYPE ? r->text : r->id); first = false; }
		argv[n + 1] = arg[n]; n++;
	}
	snprintf(arg[n], sizeof *arg, "motion=%s", bang.still ? "still" : "on"); argv[n + 1] = arg[n]; n++;
	bang.asked = now(); bang.out = pipes[0]; pid_t p = fork();
	if (!p) { dup2(pipes[1], 3); signal(SIGCHLD, SIG_DFL); signal(SIGPIPE, SIG_DFL); setsid(); execv(argv[0], argv); _exit(127); }
	close(pipes[1]); if (p < 0) { close(pipes[0]); bang.out = -1; }
}
static void next(void) {
	if (bang.step >= STEPS) { apply(); phase(LAND); return; }
	if (now() < bang.shown) return;
	let_fly(bang.step); ask(bang.step + 1, 420);
}
static void back(void) {
	if (!bang.step) { if (bang.again) phase(LAND); return; }      /* asked for by hand, one may leave it: nothing is applied */
	for (int i = 0; i < bang.flies; i++) if (bang.fly[i].step >= bang.step - 1 && !bang.fly[i].back) bang.fly[i].back = now();
	ask(bang.step - 1, 260);
}
static void doing(int what) {
	if (bang.phase == POINT) { if (what == DO_CALM) bang.still = !bang.still; else { phase(BLOW); bang.at = bang.since + (bang.still ? 0 : 300); bang.rot = 0; } return; }
	if (bang.phase != ASK) return;
	struct step *p = steps + (bang.step < STEPS ? bang.step : 0);
	if (what == DO_BACK) back(); else if (what == DO_REST) { if (bang.step < STEPS && now() >= bang.shown) { let_fly(bang.step); ask(STEPS, 420); } }
	else if (what == DO_TICK && bang.step < STEPS) pick(p, p->at);
	else if (what == DO_NEXT) {
		if (bang.step < STEPS) {
			struct row *r = p->row + p->at; int g = r->group; if (r->kind == PICK || r->kind == TYPE) pick(p, p->at);
			if (r->kind == TYPE && !r->text[strspn(r->text, " ")]) pick(p, 0);      /* no words after all */
			for (int i = p->at + 1; i < p->n; i++) if (p->row[i].kind != HEAD && p->row[i].group > g) {      /* the next question of this step */
				int to = i; for (int k = i; k < p->n; k++) if (p->row[k].kind != HEAD && p->row[k].group == p->row[i].group && p->row[k].on) { to = k; break; }
				p->at = to; return;
			}
		}
		next();
	}
}
static void move(int by) {
	if (bang.phase != ASK || bang.step >= STEPS) return;
	struct step *p = steps + bang.step; int i = p->at, way = by < 0 ? -1 : 1;
	for (int left = abs(by); left; left--) { int k = i + way; while (k >= 0 && k < p->n && p->row[k].kind == HEAD) k += way; if (k < 0 || k >= p->n) break; i = k; }
	if (i != p->at) { p->at = i; if (bang.step == 2) light(p->row[i].id); }
	bang.typed = now();
}
static void pressed(xkb_keysym_t k, const char *text) {
	struct step *p = steps + (bang.step < STEPS ? bang.step : 0); struct row *r = bang.phase == ASK && bang.step < STEPS ? p->row + p->at : NULL;
	if (bang.phase == POINT) {
		if (k >= XKB_KEY_Shift_L && k <= XKB_KEY_Hyper_R) return;
		doing(k == XKB_KEY_m || k == XKB_KEY_M || k == XKB_KEY_Cyrillic_softsign ? DO_CALM : DO_GO); return;
	}
	if (r && r->kind == TYPE) {
		size_t n = strlen(r->text); unsigned char c = (unsigned char)*text;
		if (k == XKB_KEY_BackSpace) { while (n && (r->text[n - 1] & 0xc0) == 0x80) n--; if (n) r->text[n - 1] = 0; bang.typed = now(); return; }
		if (c >= ' ' && c != 127) { if (letters_in(r->text) < 26 && n + strlen(text) < sizeof r->text) strcat(r->text, text); pick(p, p->at); bang.typed = now(); return; }
	}
	switch (k) {
	case XKB_KEY_Up: case XKB_KEY_KP_Up: case XKB_KEY_k: move(-1); break;
	case XKB_KEY_Down: case XKB_KEY_KP_Down: case XKB_KEY_j: move(1); break;
	case XKB_KEY_Page_Up: move(-8); break;
	case XKB_KEY_Page_Down: move(8); break;
	case XKB_KEY_Home: move(-ROWS_MAX); break;
	case XKB_KEY_End: move(ROWS_MAX); break;
	case XKB_KEY_space: doing(bang.step < STEPS ? DO_TICK : DO_NEXT); break;
	case XKB_KEY_Return: case XKB_KEY_KP_Enter: case XKB_KEY_Right: doing(DO_NEXT); break;
	case XKB_KEY_Escape: case XKB_KEY_Left: case XKB_KEY_BackSpace: doing(DO_BACK); break;
	case XKB_KEY_Tab: doing(DO_REST); break;
	default: break;
	}
}
static void pointed(int x, int y, bool click) {
	if (!bang.main) return;
	int z = zoom(bang.main), cx = x * bang.main->scale / (CELL_W * z), cy = y * bang.main->scale / (CELL_H * z); bool moved = cx != bang.px || cy != bang.py; bang.px = cx; bang.py = cy;
	if (bang.phase == ASK && bang.step < STEPS && cx >= LEFT - 1 && cx < LEFT + PANEL && cy >= list_y && cy < list_y + list_n && now() >= bang.shown) {
		struct step *p = steps + bang.step; int i = p->top + cy - list_y; if (i >= p->n || p->row[i].kind == HEAD || (!moved && !click)) return;
		if (p->at != i) { p->at = i; if (bang.step == 2) light(p->row[i].id); }
		if (click) pick(p, i);
		return;
	}
	if (click) for (int i = 0; i < bang.zones; i++) if (cy == bang.zone[i].y && cx >= bang.zone[i].x0 && cx < bang.zone[i].x1) { doing(bang.zone[i].what); return; }
	if (click && bang.phase == POINT) doing(DO_GO);
}

/* ---- the clock of it ---- */
static void bang_tick(double t) {
	float dt = bang.ticked ? (float)(t - bang.ticked) : 0; bang.ticked = t; if (dt > 100) dt = 100;
	if (bang.tint && palette != bang.to) { float k = part((float)((t - bang.tint) / (bang.still ? 1 : 240))); for (int i = 0; i < 16; i++) palette[i] = blend(bang.from[i], bang.to[i], k); if (k >= 1) bang.tint = 0; }
	if (bang.phase == CLOSE && t - bang.since > CLOSE_MS + FALL_MS + GONE_MS + 250) phase(POINT);
	if (bang.phase == DROP && t - bang.since > DROP_MS) phase(POINT);
	if (bang.phase == POINT) pointer_shows(true);
	if (bang.phase == BLOW && t - bang.since > (bang.still ? 300 : BLOW_MS)) { phase(ASK); ask(0, 0); }
	if (bang.phase == BLOW || bang.phase == ASK || bang.phase == LAND) {
		float want = bang.phase == LAND ? 1.05f : bang.phase == ASK ? (float)bang.step / (float)(STEPS + 1) : 0, by = dt / (float)GROW_MS * (bang.phase == LAND ? 1.2f : .34f);
		bang.grown += bang.still ? want - bang.grown : bang.grown < want ? fminf(by, want - bang.grown) : -fminf(by, bang.grown - want);
		float slow = 2 * PI / (float)DAY_MS, fast = 2 * PI / (float)TURN_MS, k = bang.phase == LAND ? ease(part((float)((t - bang.since) / SPIN_MS))) : 0;
		if (!bang.still) bang.rot -= mix(slow, fast, k) * dt;
	}
	if (bang.held && t > bang.repeat) { bang.repeat = t + 45; pressed(bang.held, ""); }
	if (bang.out >= 0 && bang.asked) { struct pollfd p = { bang.out, POLLIN, 0 }; if (poll(&p, 1, 0) > 0 || t - bang.asked > APPLY_MS) { close(bang.out); bang.out = -1; } }
}
static bool bang_moves(double t) {      /* whether this frame has to come at full speed */
	if (bang.phase != ASK) return bang.phase != POINT;
	if (t - bang.shown < 200 || bang.tint) return true;
	if (fabsf(bang.grown - (float)bang.step / (float)(STEPS + 1)) > .001f) return true;
	for (int i = 0; i < bang.flies; i++) if (bang.fly[i].back || t - bang.fly[i].at < FLY_MS * 1.4) return true;
	return false;
}
/* Everything is said, done and in its place: the whirl takes the galaxy as it stands and opens it. */
static bool bang_over(double t) { return bang.phase == LAND && bang.out < 0 && (bang.desktop || t - bang.since > GIVE_UP_MS) && (bang.still || (bang.grown >= 1 && t - bang.since > SPIN_MS)); }
static double bang_hand_over(double t) {
	for (struct screen *o = screens; o; o = o->next) {
		struct whirl *w = o->whirl; if (!w || o != bang.main || !bang.flies) continue;
		struct star *s = realloc(w->star, sizeof *s * (size_t)(w->n + bang.flies)); if (!s) continue;
		w->star = s; for (int i = 0; i < bang.flies; i++) s[w->n++] = (struct star){ .r0 = bang.fly[i].r1, .a0 = bang.fly[i].a1, .r1 = bang.fly[i].r1, .a1 = bang.fly[i].a1, .ch = bang.fly[i].ch, .color = 9, .level = 6, .luck = bang.fly[i].luck, .keep = 1 };
	}
	bang.phase = OFF; return t - (GATHER_MS + TURN_MS + fmod(-bang.rot, 2 * PI) / (2 * PI) * TURN_MS);      /* since when it would have been whirling */
}
/* A new account that has not had one, on a system that stays: not in the live system, and not after two tries that never got through. */
static bool bang_due(void) {
	char b[4096] = "", v[16] = "0"; int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC); if (fd >= 0) { ssize_t n = read(fd, b, sizeof b - 1); if (n > 0) b[n] = 0; close(fd); }
	if (strstr(b, "entropy.live") || strstr(b, "entropy.nobang") || !getenv("HOME") || !getuid() || access("/usr/lib/entropy/boot/bang-apply", X_OK)) return false;
	if (!access(home_file(".local/state/entropy/born"), F_OK)) return false;
	const char *p = home_file(".local/state/entropy/bang-tries"); FILE *f = fopen(p, "re"); if (f) { (void)!fgets(v, sizeof v, f); fclose(f); }
	if (atoi(v) >= 2) return false;
	mkdir(home_file(".local"), 0755); mkdir(home_file(".local/state"), 0755); mkdir(home_file(".local/state/entropy"), 0755);
	f = fopen(p, "we"); if (f) { fprintf(f, "%d\n", atoi(v) + 1); fclose(f); }
	return true;
}
static void bang_begin(bool again) { bang.again = bang.desktop = again; bang.out = -1; bang.still = reduce_motion; memcpy(bang.ours, palette, sizeof palette); memcpy(bang.to, palette, sizeof palette); questions(); phase(again ? CLOSE : LOG); }
