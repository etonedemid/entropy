/* The whirl: the log's letters are pulled into a galaxy of letters, which spins while the desktop loads and then opens
 * from its core: the arms unwind outwards, letters riding on them, and the desktop shows between them.
 *
 * Every letter sits on the text grid and is drawn from the same bitmap font, smaller as it falls in, so all dots on the
 * screen stay one size. The galaxy's place and shape come from the galaxy wallpaper (art/whirl_map.py), so with that
 * wallpaper the letters open onto the very picture they made. */
#include <math.h>

#define GATHER_MS 640.0      /* from the letters' first move to a galaxy */
#define OPEN_MS   660.0      /* from "the desktop is ready" to the bare desktop */
#define TURN_MS   1500.0     /* once around */
#define HUB_X .6083f         /* the wallpaper's galaxy: its middle, its lean, how flat it lies, how its arms wind */
#define HUB_Y .4778f
#define LEAN (-21.0f * PI / 180)
#define FLAT .55f
#define PITCH .46f
#define PI 3.14159265f
#define BAND 72              /* letters of about the same distance keep their order around the middle */

static const uint8_t small_font[] = {
#embed "small.bin"
};
static const uint8_t small_size[] = { 28, 24, 22, 20, 18, 16, 14, 12 };
static const uint8_t galaxy[] = {
#embed "whirl.bin"
};
#define STARS ((int)(sizeof galaxy / 5))

struct star { float r0, a0, r1, a1, start; uint32_t ch; uint8_t color, level; uint16_t luck; uint8_t keep; };      /* keep: it stays the letter it was (bang.h) */
struct whirl { bool rewind; struct star *star; int n; float hx, hy, s, far; int unit, zoom; int x0, y0, x1, y1, cx0, cy0, cx1, cy1; };      /* where the last frame's letters were, and what it changed */

static float mix(float a, float b, float t) { return a + (b - a) * t; }
static float part(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float ease(float t) { return t * t * (3 - 2 * t); }

struct spot { float r, a, x, y; uint32_t ch; uint8_t color, level; };
static int by_r(const void *a, const void *b) { float d = ((const struct spot *)a)->r - ((const struct spot *)b)->r; return (d > 0) - (d < 0); }
static int by_a(const void *a, const void *b) { float d = ((const struct spot *)a)->a - ((const struct spot *)b)->a; return (d > 0) - (d < 0); }

/* Which letter of the log becomes which star: near ones the core, far ones the arms' ends, and within a ring all of them
 * turn the same way by about the same amount, so the page winds up instead of scattering. */
static void whirl_plan(struct whirl *w, int W, int H, int z) {
	w->s = fmaxf(W / 1920.0f, H / 1080.0f); w->hx = W / 2.0f + (HUB_X - .5f) * 1920 * w->s; w->hy = H / 2.0f + (HUB_Y - .5f) * 1080 * w->s;
	w->unit = (int)(w->s + .5f); if (w->unit < 1) w->unit = 1;
	w->zoom = z; w->x0 = w->y0 = 0; w->x1 = W; w->y1 = H;
	int m = 0; struct spot *from = malloc(sizeof *from * MAX_ROWS * MAX_COLS); if (!from) return;
	for (int y = 0; y < used; y++) for (int x = 0; x < cols; x++) if (grid[y][x].ch > ' ') {
		float dx = (x + .5f) * CELL_W * z - w->hx, dy = (y + .5f) * CELL_H * z - w->hy;
		from[m++] = (struct spot){ hypotf(dx, dy), atan2f(dy, dx), 0, 0, grid[y][x].ch, grid[y][x].color, 0 };
	}
	if (!m) for (; m < STARS; m++) {      /* no log to take them from: out of the dark */
		float x = noise((uint32_t)m, 1) / 65535.0f * W - w->hx, y = noise((uint32_t)m, 2) / 65535.0f * H - w->hy;
		from[m] = (struct spot){ hypotf(x, y), atan2f(y, x), 0, 0, '.', 0, 0 };
	}
	int n = m > STARS ? m : STARS; if (n > 9000) n = 9000;
	struct spot *a = malloc(sizeof *a * (size_t)n), *b = malloc(sizeof *b * (size_t)n); w->star = malloc(sizeof *w->star * (size_t)n); if (!a || !b || !w->star) return;
	float c = cosf(LEAN), sn = sinf(LEAN);
	for (int i = 0; i < n; i++) {
		a[i] = from[m >= n ? (int)((long)i * m / n) : i < m ? i : (int)(noise((uint32_t)i, 5) % (uint32_t)m)];
		const uint8_t *g = galaxy + (i < STARS ? i : (int)(noise((uint32_t)i, 9) % (uint32_t)STARS)) * 5;
		float dx = ((g[0] | g[1] << 8) / 65535.0f - HUB_X) * 1920 * w->s, dy = ((g[2] | g[3] << 8) / 65535.0f - HUB_Y) * 1080 * w->s, u = dx * c + dy * sn, v = (-dx * sn + dy * c) / FLAT;
		b[i] = (struct spot){ hypotf(u, v), atan2f(v, u), 0, 0, 0, 0, g[4] };
	}
	free(from); qsort(a, (size_t)n, sizeof *a, by_r); qsort(b, (size_t)n, sizeof *b, by_r);
	for (int at = 0; at < n; at += BAND) {
		int k = n - at < BAND ? n - at : BAND; qsort(a + at, (size_t)k, sizeof *a, by_a); qsort(b + at, (size_t)k, sizeof *b, by_a);
		float want = -PI * mix(3.1f, 1.7f, (float)at / n), best = 1e9f; int shift = 0;      /* how far around, inner ones farther */
		for (int s = -3 * k; s < k; s++) {
			float sum = 0; for (int i = 0; i < k; i++) { int j = i + s, lap = (j + 8 * k) / k - 8; sum += b[at + j - lap * k].a + lap * 2 * PI - a[at + i].a; }
			if (fabsf(sum / k - want) < best) { best = fabsf(sum / k - want); shift = s; }
		}
		for (int i = 0; i < k; i++) {
			int j = i + shift, lap = (j + 8 * k) / k - 8; struct spot *p = a + at + i, *q = b + at + j - lap * k; uint32_t luck = noise((uint32_t)(at + i), 77);
			w->star[at + i] = (struct star){ p->r, p->a, q->r, q->a + lap * 2 * PI, 0, p->ch, p->color, q->level, (uint16_t)luck, 0 };
		}
	}
	float far = 1; for (int i = 0; i < n; i++) if (w->star[i].r0 > far) far = w->star[i].r0;
	for (int i = 0; i < n; i++) w->star[i].start = .34f * (.8f * w->star[i].r0 / far + .2f * w->star[i].luck / 65535.0f);      /* the pull reaches out from the middle */
	w->far = 0;      /* the corner farthest from the middle, in the plane the opening grows in */
	for (int i = 0; i < 4; i++) { float d = hypotf((i & 1 ? W : 0) - w->hx, (i & 2 ? H : 0) - w->hy); if (d > w->far) w->far = d; }
	w->n = n; free(a); free(b);
}

static void small_letter(uint32_t *px, int W, int H, int x, int y, int want, int z, uint32_t ch, uint32_t color) {
	int size = 0, at = 0; const unsigned char *big = want >= 30 ? glyph(ch) : NULL;
	if (ch < 32 || ch > 126) ch = '#';
	if (big) size = CELL_H; else for (size_t i = 0; i < sizeof small_size; i++) { size = small_size[i]; if (size <= want) break; if (i + 1 < sizeof small_size) at += 95 * size * 2; }
	const uint8_t *g = big ? big : small_font + at + (int)(ch - 32) * size * 2; int wide = size / 2;
	x -= wide * z / 2; y -= size * z / 2;
	for (int r = 0; r < size * z; r++) {
		int py = y + r; if (py < 0 || py >= H) continue;
		unsigned bits = (unsigned)(g[r / z * 2] << 8 | g[r / z * 2 + 1]); if (!bits) continue;
		for (int b = 0; b < wide * z; b++) { int at_x = x + b; if (at_x >= 0 && at_x < W && bits >> (15 - b / z) & 1) px[py * W + at_x] = color; }
	}
}

/* The letters of one frame, a letter to a cell: where two meet, the brighter one shows. */
static const char look[] = " .:+*#@"; static const uint8_t heat[] = { 4, 4, 8, 5, 2, 15, 9 };
static struct { uint8_t level, size; char ch; uint8_t color; uint32_t own; } *cell; static int cells;
static bool grid_clear(int gw, int gh) {
	if (gw * gh > cells) { free(cell); cells = gw * gh; cell = malloc(sizeof *cell * (size_t)cells); if (!cell) { cells = 0; return false; } }
	memset(cell, 0, sizeof *cell * (size_t)(gw * gh)); return true;
}
static void put(int at, int level, int size, uint32_t own, uint8_t color) {
	if (cell[at].level > level) return;
	cell[at].level = (uint8_t)level; cell[at].size = (uint8_t)(size > 250 ? 250 : size); cell[at].own = own; cell[at].ch = look[level]; cell[at].color = color;
}
static void letters_paint(struct whirl *w, uint32_t *px, int W, int H, bool all) {
	int cw = 8 * w->unit, ch = 16 * w->unit, gw = W / cw + 1, gh = H / ch + 1;
	int x0 = W, y0 = H, x1 = 0, y1 = 0;
	for (int cy = 0; cy < gh; cy++) for (int cx = 0; cx < gw; cx++) {
		if (!cell[cy * gw + cx].level) continue;
		if (cx * cw < x0) x0 = cx * cw;
		if (cy * ch < y0) y0 = cy * ch;
		if ((cx + 1) * cw > x1) x1 = (cx + 1) * cw;
		if ((cy + 1) * ch > y1) y1 = (cy + 1) * ch;
		uint32_t c = cell[cy * gw + cx].own ? cell[cy * gw + cx].own : (uint32_t)cell[cy * gw + cx].ch;
		int z = w->unit > 1 && cell[cy * gw + cx].size > 32 ? w->unit : 1;
		small_letter(px, W, H, cx * cw + cw / 2, cy * ch + ch / 2, cell[cy * gw + cx].size / z, z, c, 0xff000000 | palette[cell[cy * gw + cx].color]);
	}
	if (all) { x0 = y0 = 0; x1 = W; y1 = H; }
	int was[4] = { w->x0, w->y0, w->x1, w->y1 }; w->x0 = x0; w->y0 = y0; w->x1 = x1; w->y1 = y1;
	w->cx0 = x0 < was[0] ? x0 : was[0]; w->cy0 = y0 < was[1] ? y0 : was[1]; w->cx1 = x1 > was[2] ? x1 : was[2]; w->cy1 = y1 > was[3] ? y1 : was[3];
}

/* How far the arms have turned, 0 being the wallpaper's. In the opening they hurry a little, to lie over the wallpaper's
 * own arms at the moment the hole reaches those. */
static float turned(float g, float o) {
	float speed = -2 * PI / (float)TURN_MS, a = speed * (g - (float)GATHER_MS); if (o <= 0) return a;
	float then = .46f * (float)OPEN_MS, at = a - speed * o, meet = -PI * ceilf((-(at + speed * then) - .3f) / PI);
	return a + (meet - at - speed * then) * ease(part(o / then));
}
static float hole(const struct whirl *w, float o) { return w->far * 1.5f * (.02f + .98f * powf(part(o / (float)OPEN_MS), 1.95f)); }

/* g: ms since the pull began. o: ms since the opening began, below 0 before it. False once nothing is left. */
static bool whirl_draw(struct whirl *w, uint32_t *px, int W, int H, float g, float o) {
	uint32_t bg = 0xff000000 | palette[0]; int cw = 8 * w->unit, ch = 16 * w->unit, gw = W / cw + 1, gh = H / ch + 1;
	if (!grid_clear(gw, gh)) return false;
	float q = part(o / (float)OPEN_MS), spin = turned(g, o), open = o < 0 ? 0 : hole(w, o), flat = mix(FLAT, .89f, ease(q)), lean = LEAN * (1 - .5f * ease(q));      /* it turns to face us */
	float cl = cosf(lean), sl = sinf(lean);

	/* what is behind the letters: black, and the hole the arms leave */
	for (int i = 0; i < W * H; i++) px[i] = bg;
	if (o >= 0) for (int cy = 0; cy < gh; cy++) for (int cx = 0; cx < gw; cx++) {
		float dx = (cx + .5f) * cw - w->hx, dy = (cy + .5f) * ch - w->hy, u = dx * cl + dy * sl, v = (-dx * sl + dy * cl) / flat, r = hypotf(u, v) + 1, rag = noise((uint32_t)cx, (uint32_t)cy) / 65535.0f - .5f;
		if (r > open * 1.46f || (r > open * .54f && r > open * (1 - .34f * cosf(2 * (atan2f(v, u) - spin - logf(r / (40 * w->s)) / PITCH)) + .22f * rag))) continue;
		for (int y = cy * ch; y < (cy + 1) * ch && y < H; y++) for (int x = cx * cw; x < (cx + 1) * cw && x < W; x++) px[y * W + x] = 0;
	}
	for (int i = 0; i < w->n; i++) {
		const struct star *s = w->star + i; float luck = s->luck / 65535.0f;
		for (int ghost = 2; ghost >= 0; ghost--) {      /* a fast letter leaves a short tail */
			float back = ghost * (w->rewind ? -22.0f : 22.0f), t = g - back, e = part((t / (float)GATHER_MS - s->start) / .66f), r, a, k = ease(e);
			if (ghost && (e <= 0 || (e >= 1 && o < 0))) continue;
			if (e < 1) {
				float span = .66f * (float)GATHER_MS, whole = s->a1 + turned(s->start * (float)GATHER_MS + span, -1) - s->a0, slope = -2 * PI * span / (float)TURN_MS;      /* it arrives turning with the rest */
				r = mix(s->r0, s->r1, powf(k, 1.25f)); a = s->a0 + whole * (3 * e * e - 2 * e * e * e) + slope * (e * e * e - e * e);
			} else { r = s->r1; a = s->a1 + (ghost ? turned(t, o - back) : spin); }
			int level = s->level, size = e <= 0 ? CELL_H * w->zoom : (int)mix(CELL_H * w->zoom, ch, part(e * 1.5f)); bool own = s->keep || e < .55f + .4f * luck;
			if (o >= 0) {
				float oo = part((o - back) / (float)OPEN_MS), front = hole(w, o - back) * (.92f + .55f * luck), old = r + 1;
				r = powf(r * r * r * r + front * front * front * front, .25f); a += logf((r + 1) / old) / PITCH;
				if (oo > .55f + .45f * luck) continue;
				float swept = part(front / old - .7f); level += (int)(swept * 2.5f * (1 - oo * 1.6f)); if (level > 6) level = 6; if (level < 1) level = 1;
				if (r > 260 * w->s) size = (int)mix(ch, ch * 1.75f, part((r / w->s - 260) / 700));
			}
			float f = e < 1 ? mix(1, FLAT, k) : flat, l = e < 1 ? LEAN * k : lean, u = r * cosf(a), v = r * sinf(a) * f, x = w->hx + u * cosf(l) - v * sinf(l), y = w->hy + u * sinf(l) + v * cosf(l);
			if (e <= 0) {      /* not yet moving: exactly where the log has it */
				small_letter(px, W, H, (int)lrintf(x), (int)lrintf(y), CELL_H, w->zoom, s->ch, 0xff000000 | palette[s->color]); continue;
			}
			int cx = (int)floorf(x / cw), cy = (int)floorf(y / ch); if (cx < 0 || cy < 0 || cx >= gw || cy >= gh) continue;
			int show = level - ghost * 2; if (show < 1) show = 1;
			put(cy * gw + cx, show, size, own && !ghost ? s->ch : 0, own && !ghost && (s->keep || e < .3f) ? s->color : heat[show]);
		}
	}
	letters_paint(w, px, W, H, g < (float)GATHER_MS + 50 || o >= 0);
	return q < 1;
}
