// What Entropy changes in the client's drawing programs. look.c reads this file; "== " lines tell it what to do with the
// lines below them. Colors: a color of our theme has the alpha 254/255 and is drawn as it is, without the alpha. A few other
// alphas are orders (see e_code): a switch, a meter, an outline, nothing at all. Every other color is Discord's own or a person's, and
// becomes the red of our palette that is about as light.

== add
const e_box = vec3<f32>($box);
const e_well = vec3<f32>($well);
const e_faint = vec3<f32>($faint);
const e_dim = vec3<f32>($dim);
const e_text = vec3<f32>($text);
const e_pale = vec3<f32>($pale);
const e_hot = vec3<f32>($hot);
fn e_light(c: vec3<f32>) -> f32 { return dot(c, vec3<f32>(0.30, 0.59, 0.11)); }
// 0 not ours, 1 ours, 2 and up: an order. 254 is ours, 253 is order 2, and so on down to 240.
fn e_code(a: f32) -> i32 { let n = a * 255.0; if (n > 254.5 || n < 239.5 || abs(n - round(n)) > 0.02) { return 0; } return 255 - i32(round(n)); }
fn e_near(c: vec3<f32>) -> vec3<f32> {
  let l = e_light(c);
  if (l > 0.72) { return e_pale; }
  if (l > 0.30) { return e_text; }
  if (l > 0.14) { return e_faint; }
  return e_box;
}
fn e_snap(b: Bounds) -> Bounds {
  let a = floor(b.origin + 0.5);
  return Bounds(a, max(floor(b.origin + b.size + 0.5) - a, select(vec2<f32>(0.0), vec2<f32>(1.0), b.size > vec2<f32>(0.0))));
}
fn e_inside(p: vec2<f32>, r: vec4<f32>) -> bool {
  let a = floor(r.xy + 0.5); let b = floor(r.xy + r.zw + 0.5);
  return all(p > a) && all(p < b);
}
fn e_chance(i: f32, seed: f32) -> f32 { return fract(sin(i * 12.9898 + seed * 78.233) * 43758.5453); }
// One pixel of a console letter, 8 by 16.
fn e_letter(g: vec4<u32>, p: vec2<f32>) -> bool {
  if (p.x < 0.0 || p.y < 0.0 || p.x >= 8.0 || p.y >= 16.0) { return false; }
  let y = u32(p.y); return ((g[y >> 2u] >> ((y & 3u) * 8u + u32(p.x))) & 1u) != 0u;
}
const e_open = vec4<u32>(0x0c3c0000u, 0x0c0c0c0cu, 0x3c0c0c0cu, 0u);
const e_close = vec4<u32>(0x303c0000u, 0x30303030u, 0x3c303030u, 0u);
const e_x = vec4<u32>(0u, 0x36636300u, 0x6363361cu, 0u);
const e_hash = vec4<u32>(0x36360000u, 0x36367f36u, 0x3636367fu, 0u);
const e_dash = vec4<u32>(0u, 0x7f000000u, 0u, 0u);

== wrap hsla_to_rgba need
fn hsla_to_rgba(h: Hsla) -> vec4<f32> {
  let c = hsla_to_rgba0(h); let k = e_code(c.a);
  if (k == 4) { return vec4<f32>(0.0); }
  if (k > 0) { return vec4<f32>(c.rgb, 1.0); }
  if (c.a < 0.08) { return vec4<f32>(0.0); }
  if (e_light(c.rgb) < 0.12) { return vec4<f32>(e_box, c.a); }
  if (c.a < 0.45) { return vec4<f32>(0.0); }
  return vec4<f32>(e_near(c.rgb), 1.0);
}

== wrap prepare_background need
fn prepare_background(b: Background) -> PreparedBackground {
  if (b.tag != 1u) {
    var r = prepare_background0(b); let k = e_code(b.solid.a);
    if (b.tag == 0u && k > 1 && k != 4) { r.color0.a = f32(k); }
    return r;
  }
  let p = hsla_to_rgba0(b.colors[0].color); let q = hsla_to_rgba0(b.colors[1].color);
  if (min(p.a, q.a) < 0.5) { return PreparedBackground(vec4<f32>(0.0), vec4<f32>(0.0), 0u); }
  return PreparedBackground(vec4<f32>(e_near((p.rgb + q.rgb) * 0.5), 1.0), vec4<f32>(0.0), 0u);
}

== wrap load_quad need
fn load_quad(i: u32) -> Quad {
  var q = load_quad0(i); q.bounds = e_snap(q.bounds); q.corner_radii = Corners(0.0, 0.0, 0.0, 0.0);
  let k = e_code(q.background.solid.a);
  if (q.background.tag == 0u && (k == 5 || k == 6)) {
    let s = max(1.0, floor(q.bounds.size.y / 14.0 + 0.4)); q.bounds.origin.y = floor(q.bounds.origin.y + q.bounds.size.y * 0.5 - 8.0 * s); q.bounds.size.y = 16.0 * s;
  }
  if (q.background.tag == 0u && k == 8) {
    if (q.bounds.size.x >= q.bounds.size.y) { q.bounds.size.y = max(q.bounds.size.y, 2.0); } else { q.bounds.size.x = max(q.bounds.size.x, 2.0); }
  }
  return q;
}

== replace discord_fs_quad need
fn discord_fs_quad(input: QuadVarying) -> vec4<f32> {
  if ((input.quad_id & SIMPLE_PRIMITIVE_FLAG) != 0u && input.background_color0.a < 1.5) { return blend_color(input.background_color0, 1.0); }
  let q = load_quad(input.quad_id & ~SIMPLE_PRIMITIVE_FLAG);
  discord_clip_fragment(q.background.pad, input.position.xy);
  let at = discord_layer_fragment(q.background.pad, input.position.xy, input.local_position);
  let p = at - q.bounds.origin; let z = q.bounds.size;
  if (any(p < vec2<f32>(0.0)) || any(p > z)) { return vec4<f32>(0.0); }
  if (input.background_color0.a > 1.5) { return blend_color(e_order(i32(input.background_color0.a), input.background_color0.rgb, p, z, input.position.xy), 1.0); }
  var c = background_color(PreparedBackground(input.background_color0, input.background_color1, input.background_tag), q.background, q.bounds, at);
  let b = vec4<f32>(q.border_widths.left, q.border_widths.top, q.border_widths.right, q.border_widths.bottom);
  var w = select(vec4<f32>(0.0), max(floor(b + 0.5), vec4<f32>(1.0)), b > vec4<f32>(0.0)); let broken = e_code(q.border_color.a) == 8;
  if (broken) { w = min(w * 2.0, vec4<f32>(2.0)); if (all(w > vec4<f32>(0.0))) { w.x = 0.0; w.z = 0.0; } }
  let on = vec4<f32>(p, z - p) < w;
  if (any(on)) {
    var a = input.border_color.a; let along = select(p.x, p.y, on.x || on.z);
    if (q.border_style == 1u && fract(along / 12.0) > 0.6) { a = 0.0; }
    if (broken && e_chance(floor(along / 8.0), floor(z.x) + select(0.0, 41.0, on.w)) > 0.36) { a = 0.0; }
    if (a > 0.0) { c = over(c, vec4<f32>(input.border_color.rgb, a)); }
  }
  return blend_color(c, 1.0);
}

== add
// The orders. 2: [ ], 3: [x], 5: the empty part of a meter with its brackets, 6: its full part, 7: a thin outline, 8: a broken
// line, 9: what lies behind goes dark, as the game's pause does it, 10: the mark beside a server (look.c makes a band of it for the chosen one).
fn e_order(k: i32, ink: vec3<f32>, at: vec2<f32>, size: vec2<f32>, screen: vec2<f32>) -> vec4<f32> {
  let none = vec4<f32>(0.0); let p0 = floor(at);
  if (k == 10) { return vec4<f32>(ink, 1.0); }
  if (k == 7) { return select(none, vec4<f32>(e_pale, 1.0), any(p0 < vec2<f32>(1.0)) || any(p0 >= size - 1.0)); }
  if (k == 8) { let along = select(p0.y, p0.x, size.x >= size.y); return select(none, vec4<f32>(ink, 1.0), max(size.x, size.y) > 0.0 && e_chance(floor(along / 8.0), floor(max(size.x, size.y))) <= 0.36); }
  if (k == 9) { return vec4<f32>(ink, 0.82); }
  if (k == 2 || k == 3) {
    let s = max(1.0, floor(size.y / 24.0 + 0.4)); let p = floor((p0 - floor((size - vec2<f32>(24.0, 16.0) * s) * 0.5)) / s);
    let hit = e_letter(e_open, p) || e_letter(e_close, p - vec2<f32>(16.0, 0.0)) || (k == 3 && e_letter(e_x, p - vec2<f32>(8.0, 0.0)));
    return select(none, vec4<f32>(ink, 1.0), hit);
  }
  let s = max(1.0, floor(size.y / 16.0)); let p = floor(p0 / s); let i = floor(p.x / 8.0); let n = floor(size.x / (8.0 * s)); let c = p - vec2<f32>(i * 8.0, 0.0);
  if (k == 5) {
    if (i == 0.0) { return select(none, vec4<f32>(e_text, 1.0), e_letter(e_open, c)); }
    if (i == n - 1.0) { return select(none, vec4<f32>(e_text, 1.0), e_letter(e_close, c)); }
    return select(none, vec4<f32>(ink, 1.0), i < n && e_letter(e_dash, c));
  }
  if (k == 6) {
    if (i == 0.0 || i >= n) { return none; }
    return vec4<f32>(select(e_box, ink, e_letter(e_hash, c)), 1.0);
  }
  return none;
}

== replace discord_fs_shadow need
// No shadows. What floats gets a broken line over its top edge and one under its bottom edge instead.
fn discord_fs_shadow(input: ShadowVarying) -> vec4<f32> {
  let s = load_shadow(input.shadow_id);
  if (s.inset != 0u || s.blur_radius < 7.5) { return vec4<f32>(0.0); }
  discord_clip_fragment(s.pad, input.position.xy);
  let b = e_snap(Bounds(s.shape_bounds.origin - vec2<f32>(0.0, s.blur_radius * 0.5), s.shape_bounds.size));
  let p = floor(discord_layer_fragment(s.pad, input.position.xy, input.local_position)) - b.origin;
  if (p.x < 0.0 || p.x >= b.size.x) { return vec4<f32>(0.0); }
  let top = p.y >= -2.0 && p.y < 0.0; let foot = p.y >= b.size.y && p.y < b.size.y + 2.0;
  if (!top && !foot) { return vec4<f32>(0.0); }
  if (e_chance(floor(p.x / 8.0), select(1.0, 41.0, foot)) > 0.36) { return blend_color(vec4<f32>(e_box, 1.0), 1.0); }
  return blend_color(vec4<f32>(e_faint, 1.0), 1.0);
}

== replace prepare_blurred_rounded_rect
fn prepare_blurred_rounded_rect(size: vec2<f32>, corner_radii: Corners, sigma: f32) -> PreparedBlurredRoundedRect { return PreparedBlurredRoundedRect(); }

== replace blurred_rounded_rect
== replace erf7
== replace quarter_ellipse_sdf
== replace corner_dash_velocity
== replace dash_alpha

== swap need
if (coverage == 0.0) {
--
if (coverage < 0.5) {

== swap need
return blend_color(color, coverage);
--
return blend_color(color, 1.0);

== wrap load_underline
fn load_underline(i: u32) -> Underline { var u = load_underline0(i); u.bounds = e_snap(u.bounds); return u; }

== wrap load_mono_sprite need
fn load_mono_sprite(i: u32) -> MonochromeSprite {
  var s = load_mono_sprite0(i); let r = s.transformation.rotation_scale;
  if (r[0].x == 1.0 && r[1].y == 1.0) { s.bounds.origin = floor(s.bounds.origin + 0.5); }
  return s;
}

== wrap discord_vs_mono_sprite need
fn discord_vs_mono_sprite(v: u32, i: u32) -> MonoSpriteVarying {
  var o = discord_vs_mono_sprite0(v, i); let c = hsla_to_rgba0(load_mono_sprite(i).color); let k = e_code(c.a);
  if (k == 4 || c.a < 0.08) { o.color = vec4<f32>(0.0); }
  else if (k > 0) { o.color = vec4<f32>(c.rgb, 1.0); }
  else if (e_light(c.rgb) < 0.08) { o.color = vec4<f32>(e_box, 1.0); }
  else if (c.a < 0.7) { o.color = vec4<f32>(e_dim, 1.0); }
  else { o.color = vec4<f32>(select(e_text, e_pale, e_light(c.rgb) > 0.72), 1.0); }
  return o;
}

== replace discord_mono_sprite_alpha need
fn discord_mono_sprite_alpha(sample: f32, color: vec3<f32>, icon: u32) -> f32 { return select(0.0, 1.0, sample >= 0.38); }

== replace discord_clip_coverage need
fn discord_clip_coverage(index: u32, frag: vec2<f32>) -> f32 {
  if (index == 0u || !discord_layered) { return 1.0; }
  let p = frag + discord_pass_origin(); let c = scene_clips[min(index, 255u)];
  return select(0.0, 1.0, e_inside(p, c.bounds) && (c.outer_bounds.z <= 0.0 || e_inside(p, c.outer_bounds)));
}
