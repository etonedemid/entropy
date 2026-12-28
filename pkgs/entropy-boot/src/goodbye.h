/* The goodbye: the start played backwards. The galaxy whirls in and closes over the desktop, a word stands higher up to
 * the left, and then all of it, the word too, falls into the middle, and the screen is dark.
 *
 * It takes no time of its own: the system closes programs and stops services behind it (entropy-console goodbye). */
#define CLOSE_MS 560.0       /* from the desktop to a galaxy */
#define WIDE     .83         /* the start's hole is wider than the screen for a while: begin where it reaches the corners */
#define WORD_MS  300.0       /* the word forms, left to right, */
#define WORD_AT  320.0       /* while the last of the desktop goes, */
#define STAND_MS 1550.0      /* and can be read until here, counted from the start */
#define FALL_MS  620.0       /* everything falls in */
#define GONE_MS  130.0       /* the last light */
#define LETTER_W 32          /* the words are one line in the log's own letters, twice as high, all of one size */
#define LETTER_H 64
#ifndef WORD_COLOR
#define WORD_COLOR 10        /* the log's bright red */
#endif

struct mote { float r, a, wait; uint8_t level, letter; uint16_t luck; int cx, cy; };
struct word { struct mote *mote; int n, len, x0, y0, z; uint32_t text[64]; uint32_t dots[64][LETTER_H]; float goes[64]; };

/* A letter of the log at twice its height, its slants stepped as finely as the dots allow (EPX). */
static void letter_twice(uint32_t c, uint32_t *out) {
	const unsigned char *g = glyph(c); memset(out, 0, sizeof *out * LETTER_H); if (!g) return;
	#define DOT(x, y) ((x) >= 0 && (x) < CELL_W && (y) >= 0 && (y) < CELL_H && (g[(y) * 2] << 8 | g[(y) * 2 + 1]) >> (15 - (x)) & 1)
	for (int y = 0; y < CELL_H; y++) for (int x = 0; x < CELL_W; x++) {
		int p = DOT(x, y), up = DOT(x, y - 1), right = DOT(x + 1, y), left = DOT(x - 1, y), down = DOT(x, y + 1), q[4] = { p, p, p, p };
		if (left == up && left != down && up != right) q[0] = up;
		if (up == right && up != left && right != down) q[1] = right;
		if (down == left && down != right && left != up) q[2] = left;
		if (right == down && right != up && down != left) q[3] = down;
		for (int i = 0; i < 4; i++) if (q[i]) out[y * 2 + i / 2] |= 0x80000000u >> (x * 2 + i % 2);
	}
	#undef DOT
}
/* The words, and the letters of the galaxy they break into, seen from its middle. */
static void word_plan(struct word *d, const struct whirl *w, int W, int H, const char *text) {
	int cw = 8 * w->unit, ch = 16 * w->unit; float c = cosf(LEAN), sn = sinf(LEAN), near = 1e9f, far = 0;
	d->z = w->unit; d->n = d->len = 0;
	for (const unsigned char *s = (const unsigned char *)text; *s && d->len < 64;) {      /* UTF-8 */
		uint32_t v = *s++; int more = v >= 0xf0 ? 3 : v >= 0xe0 ? 2 : v >= 0xc0 ? 1 : 0; if (more) v &= 63u >> more;
		while (more-- && (*s & 0xc0) == 0x80) v = v << 6 | (*s++ & 63);
		d->text[d->len++] = v;
	}
	d->x0 = (int)(W * .07f / cw) * cw; d->y0 = (int)(H * .13f / ch) * ch; if (d->x0 + d->len * LETTER_W * d->z > W) d->x0 = 0;
	d->mote = malloc(sizeof *d->mote * (size_t)(d->len * 16 + 1)); if (!d->mote) { d->len = 0; return; }
	for (int i = 0; i < d->len; i++) {
		letter_twice(d->text[i], d->dots[i]); d->goes[i] = 1;
		for (int y = 0; y < LETTER_H / 16; y++) for (int x = 0; x < LETTER_W / 8; x++) {
			int lit = 0; for (int r = 0; r < 16; r++) lit += __builtin_popcount(d->dots[i][y * 16 + r] << (x * 8) >> 24);
			if (lit < 6) continue;
			struct mote *m = d->mote + d->n++; m->letter = (uint8_t)i; m->level = lit > 48 ? 6 : lit > 24 ? 5 : 4;
			m->cx = d->x0 / cw + i * LETTER_W / 8 + x; m->cy = d->y0 / ch + y; m->luck = (uint16_t)noise((uint32_t)m->cx, (uint32_t)m->cy + 400);
			float dx = (m->cx + .5f) * cw - w->hx, dy = (m->cy + .5f) * ch - w->hy, u = dx * c + dy * sn, v = (-dx * sn + dy * c) / FLAT;
			m->r = hypotf(u, v); m->a = atan2f(v, u); m->wait = hypotf(dx, dy); if (m->wait < near) near = m->wait; if (m->wait > far) far = m->wait;
		}
	}
	for (int i = 0; i < d->n; i++) {      /* the end nearest the middle goes first, and a letter breaks when its first piece does */
		struct mote *m = d->mote + i; m->wait = .30f * (m->wait - near) / (far - near + 1) + .04f * m->luck / 65535.0f; if (m->wait < d->goes[m->letter]) d->goes[m->letter] = m->wait;
	}
}
/* The words where they stand. Each letter is a random star for a moment before it is itself. */
static void word_draw(const struct word *d, uint32_t *px, int W, int H, float t, float fallen) {
	for (int i = 0; i < d->len; i++) {
		float p = (t - (float)WORD_AT - (float)WORD_MS * i / (d->len > 12 ? d->len : 12)) / 70; if (p <= 0 || fallen > d->goes[i] || d->text[i] == ' ') continue;
		uint32_t star[LETTER_H]; const uint32_t *dots = d->dots[i]; uint32_t color = 0xff000000 | palette[p < .4f ? 4 : p < 1 ? 2 : WORD_COLOR];
		if (p < 1) { letter_twice((uint32_t)"*#@+"[(noise((uint32_t)i, (uint32_t)(p * 3)) >> 3) & 3], star); dots = star; }
		for (int y = 0; y < LETTER_H * d->z; y++) for (int x = 0; x < LETTER_W * d->z; x++) {
			int at_x = d->x0 + i * LETTER_W * d->z + x, at_y = d->y0 + y; if (dots[y / d->z] >> (31 - x / d->z) & 1 && at_x < W && at_y < H) px[at_y * W + at_x] = color;
		}
	}
}

/* t: ms since it began. c: ms since the fall began, below 0 before it. False once it is dark. */
static bool goodbye_draw(struct whirl *w, struct word *d, uint32_t *px, int W, int H, float t, float c) {
	float o = (float)CLOSE_MS - t, g = (float)(GATHER_MS + 20 * TURN_MS) + o; int cw = 8 * w->unit, ch = 16 * w->unit, gw = W / cw + 1, gh = H / ch + 1;
	w->rewind = true;
	if (c < 0) {
		whirl_draw(w, px, W, H, g, o > 0 ? o * (float)(WIDE * OPEN_MS / CLOSE_MS) : -1);
		word_draw(d, px, W, H, t, 0);
		w->cx0 = w->cy0 = 0; w->cx1 = W; w->cy1 = H; return true;
	}
	float all = part(c / (float)FALL_MS), dim = 1 - ease(all), start = turned(g + c, -1), cl = cosf(LEAN), sl = sinf(LEAN);      /* where the arms were when they let go */
	uint32_t bg = 0xff000000 | (uint32_t)((palette[0] >> 16 & 255) * dim) << 16 | (uint32_t)((palette[0] >> 8 & 255) * dim) << 8 | (uint32_t)((palette[0] & 255) * dim);
	for (int i = 0; i < W * H; i++) px[i] = bg;
	if (!grid_clear(gw, gh)) return false;
	for (int i = 0; i < w->n + d->n; i++) {
		bool worded = i >= w->n; const struct star *s = worded ? NULL : w->star + i; const struct mote *m = worded ? d->mote + i - w->n : NULL;
		float luck = (worded ? m->luck : s->luck) / 65535.0f, r0 = worded ? m->r : s->r1, a0 = worded ? m->a : s->a1 + start, from = worded ? m->wait : .10f * luck, to = worded ? .90f + .08f * luck : .84f + .14f * luck;
		for (int ghost = 2; ghost >= 0; ghost--) {
			float p = part((c - ghost * 14.0f) / (float)FALL_MS), q = part((p - from) / (to - from)); if (q >= 1) continue;
			float left = 1 - powf(q, worded ? .9f : 2.3f), r = r0 * left, a = a0 + 2 * PI * (c - ghost * 14.0f) / (float)TURN_MS * (worded ? q : 1) + (worded ? .35f : 1.5f) * -logf(left + .03f) * (q > 0);      /* faster the nearer */
			float u = r * cosf(a), v = r * sinf(a) * FLAT, x = w->hx + u * cl - v * sl, y = w->hy + u * sl + v * cl; int cx = (int)floorf(x / cw), cy = (int)floorf(y / ch);
			if (worded && q <= 0) { if (ghost || all < d->goes[m->letter]) continue; cx = m->cx; cy = m->cy; }      /* its letter still stands */
			if (cx < 0 || cy < 0 || cx >= gw || cy >= gh) continue;
			int level = (worded ? m->level - (q > 0) : s->level) + (int)(3.2f * q * q) - ghost * 2; level = level < 1 ? 1 : level > 6 ? 6 : level;
			put(cy * gw + cx, level, ch, 0, worded && q < .45f ? (ghost ? 4 : WORD_COLOR) : heat[level]);      /* red until the core heats it */
		}
	}
	/* the light where they meet: it swells, and goes out */
	float swell = c < FALL_MS ? ease(part((all - .55f) / .37f)) : 1 - part((c - (float)FALL_MS) / (float)GONE_MS), core = swell * 46 * w->s;
	if (core > 3) for (int cy = 0; cy < gh; cy++) for (int cx = 0; cx < gw; cx++) {
		float dx = (cx + .5f) * cw - w->hx, dy = (cy + .5f) * ch - w->hy, r = hypotf(dx, dy * 1.25f) + 14 * w->s * (noise((uint32_t)cx + (uint32_t)(c / 40), (uint32_t)cy) / 65535.0f - .5f); if (r > core) continue;
		int level = 6 - (int)(4.2f * r / core) - (c > FALL_MS ? (int)(4 * (1 - swell)) : 0); if (level > 0) put(cy * gw + cx, level, ch, 0, heat[level]);
	}
	letters_paint(w, px, W, H, true); word_draw(d, px, W, H, 1e9f, all);
	return c < FALL_MS + GONE_MS;
}
