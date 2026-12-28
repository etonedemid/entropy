// Another galaxy than the first one lies where `lies` says: place, lean, how flat we see it. heart: size, squash, gain, and
// what the dust hides of it; seen from the edge, the far dust is behind it.
#ifdef SPIRAL
#define MORE float turn; vec4 lies; vec4 heart;
#define NEAR (dot(u, u) < 430.0 * 430.0 || dot(a, a) < 260.0 * 260.0)
#define AT lies.xy
#define LEAN lies.z
#define FLAT lies.w
#define SIZE heart.x
#define SQUASH heart.y
#define GAIN heart.z
#define VEIL heart.w * (FLAT > 0.3 ? 1.0 : clamp(a.y / 2.0 + 0.5, 0.0, 1.0))
#else
#define MORE float turn;
#define NEAR (dot(u, u) < 430.0 * 430.0)
#define AT vec2(584.0, 258.0)
#define LEAN radians(-21.0)
#define FLAT 0.55
#define SIZE 25.0
#define SQUASH 0.68
#define GAIN 1.9
#define VEIL 0.55
#endif
