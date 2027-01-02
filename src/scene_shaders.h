// The scene's shaders: the ground, the water, the sprites. World: X east, Y south, Z up, the game's pixels.
#pragma once
static const char* SCENE = R"(#version 460 core
uniform vec4 u_eye;    // world position, time
uniform vec4 u_cam;    // sin and cos of the pitch, focal length (px), yaw
uniform vec4 u_view;   // target size, jitter (ndc)
vec3 turn(vec3 d, float a) { float c = cos(a), s = sin(a); return vec3(d.x * c + d.y * s, d.y * c - d.x * s, d.z); }
vec3 toView(vec3 w, vec3 eye, vec3 sc)
{
	vec3 d = turn(w - eye, sc.z);
	return vec3(d.x, -d.y * sc.x + d.z * sc.y, -d.y * sc.y - d.z * sc.x);
}
vec3 toView(vec3 w) { return toView(w, u_eye.xyz, u_cam.xyw); }
vec3 dirView(vec3 d) { d = turn(d, u_cam.w); return vec3(d.x, -d.y * u_cam.x + d.z * u_cam.y, -d.y * u_cam.y - d.z * u_cam.x); }
vec4 clip(vec3 v) { return vec4(v.xy * u_cam.z * 2.0 / u_view.xy + u_view.zw * v.z, 16.0, v.z); }
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p)
{
	float s = 0.0, a = 0.5;
	for (int k = 0; k < 4; k++) s += a * vnoise(p), p = p * 2.03 + vec2(17.1, 5.3), a *= 0.5;
	return s;
}
layout(binding = 0) uniform sampler2D u_hgt;   // a node every 8 px
layout(binding = 6) uniform sampler2D u_shore; // px into the water, a cell every 4 px
layout(binding = 7) uniform sampler2D u_flow;  // which way a river runs there, a cell every 4 px
vec2 flowAt(vec2 p) { return texture(u_flow, p / 4.0 / vec2(textureSize(u_flow, 0))).xy; }
float landHeight(vec2 p) { return texture(u_hgt, (p / 8.0 + 0.5) / vec2(textureSize(u_hgt, 0))).r; }
float shoreAt(vec2 p) // smooth between the cells
{
	vec2 sz = vec2(textureSize(u_shore, 0)), t = p / 4.0, i = floor(t - 0.5) + 0.5, f = t - i;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3;
	vec2 a = (i - 1.0 + w1 / g0) / sz, b = (i + 1.0 + w3 / g1) / sz;
	return (texture(u_shore, a).r * g0.x + texture(u_shore, vec2(b.x, a.y)).r * g1.x) * g0.y + (texture(u_shore, vec2(a.x, b.y)).r * g0.x + texture(u_shore, b).r * g1.x) * g1.y;
}
uniform float u_level;    // its level (from the ground)
uniform vec4 u_win;       // the composed ground: origin, 1 / size
)";

// the game's tiles put together for the ground in sight, a texel per pixel of theirs: land, rivers over it, roads
static const char* COMPOSE_FS = R"(#version 460 core
layout(binding = 0) uniform usampler2D u_cell;     // per tile: land, river, road (picture + 1, mirrored bits), kind; levels one below the other
layout(binding = 1) uniform sampler2DArray u_tiles; // a: what kind of pixel
uniform ivec4 u_org;  // origin (px), the map's size (tiles)
uniform int u_level;
uniform float u_stone; // how bright a cave's solid rock is: the game leaves it black
layout(location = 0) out vec4 o_col;  // times a; a: 1 - water
layout(location = 1) out vec4 o_kind; // lava, mud, ice, a river or road
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p) { return 0.55 * vnoise(p) + 0.3 * vnoise(p * 2.03 + 17.1) + 0.15 * vnoise(p * 4.1 + 5.3); }
float facet(vec2 p) // a broken surface: how high the tilted piece lies that p is on
{
	vec2 i = floor(p), f = p - i;
	float best = 9.0, h = 0.0;
	for (int k = 0; k < 9; k++) {
		vec2 g = vec2(k % 3 - 1, k / 3 - 1), c = i + g, d = g + vec2(hash(c), hash(c + 37.7)) - f;
		if (dot(d, d) >= best) continue;
		float n = hash(c + 71.3), t = 6.2832 * fract(n * 5.7);
		best = dot(d, d), h = 0.6 * n + 0.9 * dot(d, vec2(cos(t), sin(t)));
	}
	return h;
}
float rock(vec2 p, float grit)
{
	vec2 w = p + 16.0 * (vec2(fbm(p / 9.0), fbm(p / 9.0 + 31.0)) - 0.5);
	return 0.9 * facet(w / vec2(44.0, 31.0)) + 0.5 * facet(w / vec2(19.0, 14.0) + 3.1) + 0.25 * facet(w / vec2(8.5, 6.5) + 7.7) + 0.35 * grit * fbm(p / 2.6);
}
vec3 stone(vec2 p, float foot) // the top of it, lit from the upper left like all that's painted; foot: it goes down to a cave's wall there
{
	float h = rock(p, 1.0 - foot), s = rock(p - 1.5, 1.0 - foot) - h, l = 0.45 + 1.1 * s / (1.0 + 1.4 * abs(s)) + 0.16 * (h - 0.4) + 0.3 * (fbm(p / 110.0) - 0.5);
	return min(mix(vec3(0.40, 0.34, 0.29), vec3(0.60, 0.47, 0.35), fbm(p / 37.0 + 5.0)) * max(l, 0.05) * (1.0 - 0.72 * foot) * u_stone, 1.0);
}
vec4 tile(uint c, ivec2 q)
{
	if ((c & 0x3fffu) == 0u) return vec4(0.0);
	if ((c & 0x4000u) != 0u) q.x = 31 - q.x;
	if ((c & 0x8000u) != 0u) q.y = 31 - q.y;
	return texelFetch(u_tiles, ivec3(q, int(c & 0x3fffu) - 1), 0);
}
bool solid(ivec2 p) // (nothing is painted there)
{
	if (p != clamp(p, ivec2(0), u_org.zw * 32 - 1)) return false;
	uvec4 c = texelFetch(u_cell, (p >> 5) + ivec2(0, u_level * u_org.w), 0);
	vec4 t = tile(c.r, p & 31);
	return c.a == 9u && t.r + t.g + t.b < 0.002;
}
void main()
{
	ivec2 p = clamp(ivec2(gl_FragCoord.xy) + u_org.xy, ivec2(0), u_org.zw * 32 - 1);
	uvec4 c = texelFetch(u_cell, (p >> 5) + ivec2(0, u_level * u_org.w), 0);
	vec4 t = tile(c.r, p & 31), r = tile(c.g, p & 31);
	if (u_stone > 0.0 && solid(p)) {
		float foot = 0.0;
		for (int i = 0; i < 24; i++) { float w = 6.0 * float(i / 8 + 1), a = 0.7854 * float(i) + 0.26 * float(i / 8); if (!solid(p + ivec2(round(w * vec2(cos(a), sin(a)))))) foot += 1.0 / 12.0; }
		t.rgb = stone(vec2(p) + 0.5, smoothstep(0.0, 1.0, foot));
	}
	if (r.a > 0.0) t = r;
	float on = r.a;
	ivec2 q = p - ivec2(0, 16); // (roads run half a tile lower)
	if (q.y >= 0) {
		vec4 d = tile(texelFetch(u_cell, (q >> 5) + ivec2(0, u_level * u_org.w), 0).b, q & 31);
		if (d.a > 0.0) t = d, on = 1.0;
	}
	int a = int(t.a * 255.0 + 0.5);
	float dry = a == 64 ? 0.0 : 1.0;
	o_col = vec4(t.rgb * dry, dry);
	o_kind = vec4(a == 96, a == 128, a == 160, on > 0.0);
}
)";

// a battlefield's ground: the game's picture inside, its own ground in random pieces outside, melted into each other
static const char* BATTLE_FS = R"(#version 460 core
layout(binding = 0) uniform sampler2D u_paint;
uniform vec4 u_arena; // the field's place, the kind of ground, bits: 1 a siege, 2 a ship
uniform int u_special;
uniform float u_top; // the row where the ground begins
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_kind; // lava, mud, ice
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float ship_gap(float y) { return 13.0 + 24.0 * smoothstep(0.0, 1.0, (230.0 - y) / 330.0); }
vec3 pieces(vec2 p) // (after Heitz and Neyret: three pieces around each point, by their place in a grid of triangles)
{
	const float R = 150.0;
	vec2 q = p / R, s = vec2(q.x - 0.57735 * q.y, 1.1547 * q.y), i = floor(s), f = s - i;
	vec3 b = f.x + f.y < 1.0 ? vec3(1.0 - f.x - f.y, f.x, f.y) : vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x);
	vec2 v[3];
	if (f.x + f.y < 1.0) v[0] = i, v[1] = i + vec2(1, 0), v[2] = i + vec2(0, 1);
	else v[0] = i + vec2(1, 1), v[1] = i + vec2(1, 0), v[2] = i + vec2(0, 1);
	bool siege = (int(u_arena.w) & 1) != 0;
	vec3 sum = vec3(0.0);
	float all = 0.0;
	for (int k = 0; k < 3; k++) {
		vec2 at = vec2(v[k].x + 0.5 * v[k].y, 0.866 * v[k].y) * R, h = vec2(hash(v[k]), hash(v[k] + 57.3));
		vec2 c = mix(vec2(160.0, 270.0), vec2(siege ? 260.0 : 640.0, 396.0), h), d = p - at;
		if (hash(v[k] + 11.1) > 0.5) d.x = -d.x;
		vec3 t = textureLod(u_paint, clamp((c + d) / vec2(800.0, 556.0), 0.002, 0.998), 0.0).rgb;
		float w = pow(b[k], 5.0) * (0.25 + dot(t, vec3(0.3, 0.6, 0.1)));
		sum += t * w, all += w;
	}
	return sum / max(all, 1e-5);
}
void main()
{
	vec2 p = gl_FragCoord.xy - u_arena.xy;
	int bits = int(u_arena.w), kind = int(u_arena.z);
	float n = vnoise(p / 23.0) * 0.6 + vnoise(p / 9.0) * 0.4;
	vec2 e = min(p - vec2(0.0, u_top + 2.0), vec2(800.0, 556.0) - p);
	bool ship = (bits & 2) != 0, two = (bits & 4) != 0;
	float top = two ? 0.0 : u_top, a = two ? 0.0 : ship ? step(0.0, min(e.x, e.y)) : smoothstep(0.0, 46.0, min(e.x, e.y) - n * 26.0);
	vec3 c = pieces(p);
	if (ship) { // the deck goes on, mirrored
		float h = 554.0 - top, y = abs(mod(p.y - top, 2.0 * h) - h);
		vec2 q = vec2(p.x, top + h - y);
		if (two) { // (the painted railings gone: planks from one clean side)
			vec2 k = p.x < 396.0 ? vec2(792.0 - p.x, 640.0 - p.y) : p;
			q = vec2(510.0 + abs(mod(k.x - 396.0, 580.0) - 290.0), 72.0 + abs(mod(k.y - 72.0, 964.0) - 482.0));
		}
		if (!two) q.x = abs(fract(p.x / 1600.0 + 0.5) * 2.0 - 1.0) * 800.0;
		c = textureLod(u_paint, q / vec2(800.0, 556.0), 0.0).rgb;
	}
	if (a > 0.0) { // (the picture's few colours were made with dots: smoothed, where they aren't edges)
		vec3 m = texelFetch(u_paint, clamp(ivec2(p), ivec2(0, int(top)), ivec2(799, 555)), 0).rgb, sum = vec3(0.0);
		float all = 0.0;
		for (int i = 0; i < 9; i++) {
			vec3 q = texelFetch(u_paint, clamp(ivec2(p) + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0, int(top)), ivec2(799, 555)), 0).rgb, d = q - m;
			float w = exp(-dot(d, d) * 26.0) * (i == 4 ? 1.0 : 0.62);
			sum += q * w, all += w;
		}
		c = mix(c, sum / all, a);
	}
	float l = dot(c, vec3(0.3, 0.6, 0.1));
	float hi = max(c.r, max(c.g, c.b)), sat = (hi - min(c.r, min(c.g, c.b))) / max(hi, 0.01);
	if (!ship && c.g > c.r && c.g > c.b) c = mix(c, vec3(l), 0.55 * smoothstep(0.50, 0.95, sat)) * mix(vec3(1.0), vec3(1.10, 0.90, 0.90), smoothstep(0.6, 0.9, sat)); // (no grass is that green)
	if (kind == 3) c *= 0.80;
	if (u_special == 9) c *= 0.76;
	if (u_special == 7) c *= 0.72;
	if (u_special == 6) c = mix(vec3(0.24, 0.31, 0.10), vec3(0.50, 0.44, 0.28), smoothstep(0.35, 0.7, n + 0.25 * vnoise(p / 61.0))) * (0.8 + 0.4 * vnoise(p / 3.0)); // the banks
	if (kind == 10) c = mix(vec3(l), c, 0.74) * vec3(1.02, 0.94, 0.90);
	if (kind == 11) c = mix(vec3(l), c, 0.80) * 0.94;
	if (ship) {
		c = mix(vec3(l), c, 0.62) * vec3(0.98, 0.95, 0.94);
		if (two ? abs(p.x - 396.0) < ship_gap(p.y) || p.y < -432.0 : abs(p.y - 262.0) > 352.0) c = p.y < -700.0 ? mix(vec3(0.50, 0.43, 0.29), vec3(0.24, 0.30, 0.12), smoothstep(0.35, 0.6, vnoise(p / 60.0))) : vec3(0.05, 0.12, 0.15); // the sea's bed, the island
	}
	o_col = vec4(c, 1.0);
	o_kind = vec4(0.0);
	if (kind == 7) o_kind.r = smoothstep(0.12, 0.45, c.r - max(c.g, c.b)) * 0.45;
	if (u_special == 7) o_kind.r = smoothstep(0.42, 0.72, c.r) * 0.22;
	if (kind == 3) o_kind.b = 0.16;
	if (kind == 4) o_kind.g = 0.35 * smoothstep(0.30, 0.16, dot(c, vec3(0.3, 0.6, 0.1)));
}
)";

// blades of grass around where the ground has them: three a tuft
static const char* GRASS_VS = R"(
uniform vec4 u_grid; // origin, step, how many across
uniform vec4 u_field; // the field's place, how high, how many of them
out vec3 v_col, v_n;
out float v_z;
void main()
{
	vec2 cell = vec2(gl_InstanceID % int(u_grid.w), gl_InstanceID / int(u_grid.w));
	int blade = gl_VertexID / 3, k = gl_VertexID % 3;
	vec2 r = vec2(hash(cell + float(blade) * 7.7), hash(cell.yx + 31.7 + float(blade) * 3.1));
	vec2 p = u_grid.xy + (cell + r) * u_grid.z;
	vec3 c = textureLod(u_comp, (p - u_win.xy) * u_win.zw, 1.0).rgb;
	float lum = dot(c, vec3(0.3, 0.6, 0.1)), patches = smoothstep(0.32, 0.62, fbm(p / 95.0 + 3.0));
	vec2 f = p - u_field.xy, o = max(max(vec2(40.0, 86.0) - f, f - vec2(760.0, 556.0)), 0.0);
	float away = smoothstep(0.0, 90.0, length(o));
	float h = u_field.z * (5.0 + 11.0 * hash(cell + 5.5)) * mix(0.55, 1.35, away) * (0.55 + 0.75 * patches);
	if (hash(cell + 77.0) > u_field.w * mix(0.35, 1.0, patches) || shoreAt(p) > -3.0) h = 0.0;
	float t = u_eye.w, wind = sin(t * 1.7 + p.x * 0.021 + p.y * 0.013) * 0.5 + sin(t * 3.9 + p.x * 0.06) * 0.22 + (r.x - 0.5) * 1.6;
	vec3 right = vec3(cos(u_cam.w), sin(u_cam.w), 0.0);
	vec3 w = vec3(p, landHeight(p) - 0.5);
	if (k == 2) w += vec3(wind * h * 0.45, (r.y - 0.5) * h * 0.5, h); else w += right * (k == 0 ? -1.0 : 1.0) * (0.55 + 0.05 * h);
	if (h <= 0.0) w = vec3(0.0, 0.0, -1e5);
	v_col = c * (k == 2 ? 1.32 + 0.35 * r.y : 0.74) * mix(vec3(1.0), vec3(1.06, 1.04, 0.86), r.x);
	v_n = dirView(normalize(vec3(wind * 0.25, 0.25, 1.0)));
	vec3 v = toView(w);
	v_z = v.z;
	gl_Position = clip(v);
}
)";
static const char* GRASS_FS = R"(
in vec3 v_col, v_n;
in float v_z;
void main()
{
	o_color = o_albedo = vec4(v_col, 1.0), o_normal = vec4(v_n, 1.0), o_emit = vec4(0.0), o_depth = vec4(v_z, 1.0, 0.0, 1.0), o_more = vec4(0.0, 0.0, 0.0, 1.0), o_motion = vec4(0.0);
}
)";

static const char* GROUND_VS = R"(
uniform vec4 u_grid; // origin, step
#ifdef SHADOW
uniform mat4 u_lmat;
#else
out vec3 v_w;
out vec3 v_n;
#endif
void main()
{
	vec2 p = u_grid.xy + vec2(gl_VertexID >> 1, gl_InstanceID + (gl_VertexID & 1)) * u_grid.z;
	float h = landHeight(p);
#ifdef SHADOW
	gl_Position = u_lmat * vec4(p, h, 1.0);
#else
	v_n = vec3(landHeight(p - vec2(8, 0)) - landHeight(p + vec2(8, 0)), landHeight(p - vec2(0, 8)) - landHeight(p + vec2(0, 8)), 16.0);
	v_w = vec3(p, h);
	gl_Position = clip(toView(v_w));
#endif
}
)";

// Enlarges the art: a Lanczos kernel turned and stretched along the edges it finds (AMD's FSR 1, on the art's own pixels
// instead of the screen's), then sharper by u_crisp at the same scale: the last pass's sharpening only reaches single pixels
// of the screen, the art's are two or three of them. ART(ivec2): a pixel, premultiplied;
// or PIC, UP times as large, after a filter of its own (art.cpp).
// Or a plain stretch instead, by FILTER, as HD Mod's list has them: 1 Hermite, 3 linear and sharper, 4 cubic, 5 Lanczos.
static const char* ENLARGE = R"(
#ifndef PIC
#define PIC ART
#define UP 1.0
#endif
#ifndef FILTER
#define FILTER 0
#endif
vec2 g_dx, g_dy; // a pixel of the screen, in the art's
#if FILTER == 0 || FILTER == 2 || FILTER == 6
uniform float u_crisp;
void edge(inout vec2 dir, inout float len, float w, float A, float B, float C, float D, float E)
{
	vec2 d = vec2(D - B, E - A), l = clamp(abs(d) / max(max(abs(vec2(D, E) - C), abs(C - vec2(B, A))), 1e-5), 0.0, 1.0);
	dir += d * w, len += dot(l * l, vec2(w));
}
vec4 enlarge(vec2 t)
{
	vec2 pp = t * UP - 0.5, fp = floor(pp);
	pp -= fp;
	ivec2 i = ivec2(fp);
	const ivec2 O[12] = ivec2[](ivec2(0, -1), ivec2(1, -1), ivec2(-1, 0), ivec2(0, 0), ivec2(1, 0), ivec2(2, 0), ivec2(-1, 1), ivec2(0, 1), ivec2(1, 1), ivec2(2, 1), ivec2(0, 2), ivec2(1, 2));
	vec4 c[12];
	float l[12];
	for (int k = 0; k < 12; k++) c[k] = PIC(i + O[k]), l[k] = dot(c[k], vec4(0.3, 0.6, 0.1, 0.5));
	vec2 dir = vec2(0.0);
	float len = 0.0;
	edge(dir, len, (1.0 - pp.x) * (1.0 - pp.y), l[0], l[2], l[3], l[4], l[7]);
	edge(dir, len, pp.x * (1.0 - pp.y), l[1], l[3], l[4], l[5], l[8]);
	edge(dir, len, (1.0 - pp.x) * pp.y, l[3], l[6], l[7], l[8], l[10]);
	edge(dir, len, pp.x * pp.y, l[4], l[7], l[8], l[9], l[11]);
	float r = dot(dir, dir);
	dir = r < 3e-5 ? vec2(1.0, 0.0) : dir * inversesqrt(r);
	len = len * 0.5, len *= len;
	float stretch = 1.0 / max(abs(dir.x), abs(dir.y)), lob = 0.5 - 0.29 * len, clp = 1.0 / lob;
	vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
	vec4 sum = vec4(0.0), low = vec4(0.0);
	float all = 0.0, lall = 0.0;
	for (int k = 0; k < 12; k++) {
		vec2 o = vec2(O[k]) - pp, v = vec2(dot(o, dir), dot(o, vec2(-dir.y, dir.x))) * len2;
		float d2 = min(dot(v, v), clp), wb = 0.4 * d2 - 1.0, wa = lob * d2 - 1.0, w = (1.5625 * wb * wb - 0.5625) * wa * wa, g = exp(-0.8 * dot(o, o));
		sum += c[k] * w, all += w, low += c[k] * g, lall += g;
	}
	vec4 mn = min(min(c[3], c[4]), min(c[7], c[8])), mx = max(max(c[3], c[4]), max(c[7], c[8]));
	sum = clamp(sum / all, mn, mx);
	vec3 more = (sum.rgb - low.rgb / lall) * u_crisp * smoothstep(0.6, 1.0, low.a / lall); // (not where the picture ends)
	return vec4(clamp(sum.rgb + more, mn.rgb * 0.8, mix(mx.rgb, vec3(sum.a), 0.2)), sum.a);
}
#else
const int REACH = FILTER == 5 ? 3 : FILTER == 4 ? 2 : 1;
float weight(float d) // of a pixel that far away
{
#if FILTER == 5
	d = max(d * 3.14159265, 1e-3);
	return sin(d) * sin(d / 3.0) / (d * d);
#elif FILTER == 4
	return d < 1.0 ? (1.5 * d - 2.5) * d * d + 1.0 : ((2.5 - 0.5 * d) * d - 4.0) * d + 2.0;
#elif FILTER == 1
	d = 1.0 - d;
	return d * d * d * (d * (d * 6.0 - 15.0) + 10.0);
#else
	return 1.0 - d;
#endif
}
vec4 stretched(vec2 t)
{
	vec2 pp = t - 0.5, fp = floor(pp);
	pp -= fp;
	vec4 sum = vec4(0.0);
	float all = 0.0, lo = 1.0, hi = 0.0;
	for (int y = 1 - REACH; y <= REACH; y++) for (int x = 1 - REACH; x <= REACH; x++) {
		vec4 c = ART(ivec2(fp) + ivec2(x, y));
		float w = weight(abs(float(x) - pp.x)) * weight(abs(float(y) - pp.y));
		sum += c * w, all += w;
		if ((x == 0 || x == 1) && (y == 0 || y == 1)) lo = min(lo, c.a), hi = max(hi, c.a);
	}
	sum /= all;
	sum.a = clamp(sum.a, lo, hi); // (no ring around a figure)
	return vec4(clamp(sum.rgb, 0.0, sum.a), sum.a);
}
vec4 enlarge(vec2 t)
{
	vec4 c = stretched(t);
#if FILTER == 3
	vec3 more = 4.0 * c.rgb;
	for (int k = 0; k < 4; k++) {
		vec4 n = stretched(t + (k < 2 ? g_dx : g_dy) * float(k % 2 * 2 - 1));
		more -= n.rgb + (c.a - n.a) * c.rgb / max(c.a, 0.004); // (where the picture ends, its own colour goes on)
	}
	c.rgb = clamp(c.rgb + 0.14 * more, 0.0, c.a);
#endif
	return c;
}
#endif
)";

static const char* GROUND_LIB = R"(
#ifndef ART
layout(binding = 1) uniform sampler2D u_comp;  // COMPOSE_FS
#endif
layout(binding = 2) uniform sampler2D u_ckind;
layout(binding = 3) uniform usampler2D u_cell;
uniform vec4 u_lev;    // the map's size (tiles), level, detail
vec4 cubicComp(vec2 t, vec2 sz) // Catmull-Rom in 9 bilinear looks: enlarged, the art keeps its edges without the squares
{
	vec2 c = floor(t - 0.5) + 0.5, f = t - c;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2, t0 = (c - 1.0) / sz, t3 = (c + 2.0) / sz, t12 = (c + w2 / w12) / sz;
#define C(X, Y) textureLod(u_comp, vec2(X, Y), 0.0)
	vec4 r = (C(t0.x, t0.y) * w0.x + C(t12.x, t0.y) * w12.x + C(t3.x, t0.y) * w3.x) * w0.y + (C(t0.x, t12.y) * w0.x + C(t12.x, t12.y) * w12.x + C(t3.x, t12.y) * w3.x) * w12.y +
	         (C(t0.x, t3.y) * w0.x + C(t12.x, t3.y) * w12.x + C(t3.x, t3.y) * w3.x) * w3.y;
	return clamp(r, 0.0, 1.0);
}
vec3 bedAt(vec2 p) // the sand and stones under the water
{
	float n = fbm(p * 0.06), m = vnoise(p * 0.55);
	return mix(vec3(0.42, 0.34, 0.22), vec3(0.62, 0.52, 0.35), n) * (0.75 + 0.5 * m);
}
// the ground's colour at a point, and how high its picture stands out
vec3 groundAt(vec2 p, vec2 dx, vec2 dy, bool fine, out float bump)
{
	vec2 sz = vec2(textureSize(u_comp, 0)), t = p - u_win.xy;
	float px = max(length(dx), length(dy));
	vec4 c = px < 0.95 ? cubicComp(t, sz) : textureGrad(u_comp, t / sz, dx / sz, dy / sz);
	vec3 col = mix(bedAt(p), c.rgb / max(c.a, 0.02), smoothstep(0.02, 0.6, c.a));
	float g = 0.0, l = dot(col, vec3(0.3, 0.6, 0.1));
#ifdef ART
	g_dx = dx, g_dy = dy;
	if (fine && px < 1.0) c = mix(enlarge(t), c, smoothstep(0.8, 1.0, px)), col = mix(bedAt(p), c.rgb / max(c.a, 0.02), smoothstep(0.02, 0.6, c.a));
#endif
	for (int k = 0; k < 3; k++) { // finer than the art, gone where it would be smaller than a pixel
		float f = 0.5 * pow(2.1, float(k)), fade = clamp(1.6 - f * px * 1.6, 0.0, 1.0);
		g += (vnoise(p * vec2(f, f * 0.8) + float(k) * 13.7) - 0.5) * fade * (0.5 - 0.1 * float(k));
	}
	col *= 1.0 + g * 0.5 * u_lev.w;
	col *= 1.0 + (fbm(p / 340.0 + 9.0) - 0.47) * 0.45 * min(u_lev.w, 1.0);  // no meadow is one colour all over (nor its tiles' pattern to be seen)
	bump = g * 0.5 * u_lev.w + (l - 0.3) * 0.7;
	return col;
}
)";

static const char* GBUF = R"(
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_albedo;
layout(location = 2) out vec4 o_normal;
layout(location = 3) out vec4 o_emit;
layout(location = 4) out vec4 o_depth;  // view z, class, relief or the way past itself
layout(location = 5) out vec4 o_motion;
layout(location = 6) out vec4 o_more;    // relief + 4 x gloss, or the way past itself, or how muddy
)";

static const char* GROUND_FS = R"(
in vec3 v_w;
in vec3 v_n;
uniform vec4 u_rock;
uniform vec4 u_fight; // a battle: the field's place, how strongly the hexes shine; w 1, 2: they wade
layout(binding = 4) uniform sampler2D u_hexes; // 17 x 11: can be reached, under the mouse, marked (below 0: an enemy can go there), the grid
// An area of hexes: its colour over the ground (as bright as that), a bright line around it with a dark one inside, seen on sand and on snow too
void area(vec3 tone, float in_, float end, float best, inout vec3 c, inout vec3 e)
{
	float d = max(best, 0.0);
	c = mix(c, tone * dot(c, vec3(0.45)), in_ * 0.3) * (1.0 - 0.55 * end * exp(-d * d / 30.0));
	e += tone * (end * (0.8 * exp(-d / 1.1) + 0.12 * exp(-d / 6.0)) + in_ * 0.012);
}
void hexes(vec2 p, float px, inout vec3 c, inout vec3 e)
{
	float best = -1e3;
	vec2 cell = vec2(0.0), at_ = vec2(0.0);
	int row = int(floor((p.y - 86.0) / 42.0));
	for (int r = row - 1; r <= row; r++) {
		if (r < 0 || r > 10) continue;
		float left = 14.0 + ((r & 1) == 0 ? 22.0 : 0.0), col = floor((p.x - left) / 44.0);
		if (col < 0.0 || col > 16.0) continue;
		vec2 q = p - vec2(left + col * 44.0 + 22.0, 86.0 + float(r) * 42.0 + 26.0), d = abs(q);
		float i = min(22.0 - d.x, (26.0 - d.y - d.x * 0.4545) * 0.9104);
		if (i > best) best = i, cell = vec2(col, r), at_ = q;
	}
	if (best < -1.5 || (u_fight.w < 1.5 && shoreAt(p + u_fight.xy) > 0.0)) return;
	vec4 s = texelFetch(u_hexes, ivec2(cell), 0);
	float slant = (26.0 - abs(at_.y) - abs(at_.x) * 0.4545) * 0.9104;
	vec2 side = sign(at_ + 1e-4), nb = cell + (22.0 - abs(at_.x) < slant ? vec2(side.x, 0.0) : vec2((int(cell.y) & 1) == 0 ? max(side.x, 0.0) : min(side.x, 0.0), side.y));
	bool there = nb.x >= 0.0 && nb.x < 17.0 && nb.y >= 0.0 && nb.y < 11.0;
	vec4 ns = there ? texelFetch(u_hexes, ivec2(nb), 0) : vec4(0.0);
	float over = s.g * (1.0 - ns.g);
	float inner = cell.x > 0.5 && cell.x < 15.5 ? 1.0 : 0.0;
	float line = (1.0 - smoothstep(0.35, 0.35 + max(px * 1.2, 0.5), best)) * s.a * inner, in_ = smoothstep(0.0, 1.0, best);
	vec3 pale = vec3(0.86, 0.92, 0.66);
	c = mix(c, pale * (0.35 + 0.65 * dot(c, vec3(0.35))) * 1.25, line * 0.34 * u_fight.z);
	float on = in_ * min(u_fight.z, 1.0), foe = max(-s.b, 0.0), own = max(s.b, 0.0);
	area(vec3(1.0, 0.82, 0.38), s.r * on, s.r * (1.0 - ns.r) * on, best, c, e);
	c = mix(c, c * 1.18 + 0.02, s.g * in_), e += vec3(1.0, 0.93, 0.74) * in_ * (over * (0.9 * exp(-max(best, 0.0) / 1.3) + 0.42 * exp(-max(best, 0.0) / 7.0)) + s.g * 0.05);
	area(vec3(1.0, 0.22, 0.12), foe * in_, max(foe - max(-ns.b, 0.0), 0.0) * in_, best, c, e);
	area(vec3(0.3, 0.62, 1.0), own * in_, max(own - max(ns.b, 0.0), 0.0) * in_, best, c, e);
}
void main()
{
	vec2 dx = dFdx(v_w.xy), dy = dFdy(v_w.xy), at_ = v_w.xy, slope = vec2(0.0), shaped = vec2(1.0);
	float b, bs, relief, wet = shoreAt(v_w.xy);
	vec3 n = normalize(v_n);
	bool deep = u_relq.w > 0.0;
	if (deep) {
		float px = max(length(dx), length(dy)), lod = max(log2(px * u_relq.z), 0.0), calm = calmAt(wet);
		at_ = seenAt(at_, v_w - u_eye.xyz, lod, calm);
		if (calm > 0.0) shaped = reliefLight(at_, 8.0 * calm, px, lod, n, u_sunw, slope);
	}
	vec3 c = groundAt(at_, dx, dy, true, b);
	if (deep) relief = reliefOut(shaped.x), c *= shaped.y;
	else {
		groundAt(v_w.xy + normalize(u_sunw.xy + 1e-5) * max(1.0, 0.8 * length(dx)), dx, dy, false, bs); // its height a step toward the sun
		relief = clamp((b - bs) * 0.28, -0.15, 0.15);
	}
	vec4 k = texture(u_ckind, (at_ - u_win.xy) * u_win.zw);
	vec3 e = vec3(0.0);
	float t = u_eye.w, gloss = 0.0;
	if (k.r > 0.02) { // lava: a crust that drifts over the glow
		vec2 q = at_ * 0.05;
		float n = fbm(q + vec2(t * 0.06, t * 0.03) + fbm(q * 1.7 - t * 0.04)), run = 0.0;
		vec2 F = flowAt(at_);
		for (int i = 0; i < 2 && dot(F, F) > 0.01; i++) { // a river of it: down its course
			float f = fract(t * 0.25 + float(i) * 0.5);
			vec2 o = q - F * (f - 0.5) * 1.6 + float(i) * 7.3;
			run += (1.0 - abs(2.0 * f - 1.0)) * fbm(o + fbm(o * 1.7));
		}
		n = mix(n, run, smoothstep(0.1, 0.6, length(F)));
		float hot = smoothstep(0.35, 0.62, n);
		vec3 glow = mix(vec3(0.95, 0.16, 0.02), vec3(1.0, 0.72, 0.22), hot);
		float w = smoothstep(0.1, 0.6, k.r);
		c = mix(c, mix(vec3(0.12, 0.03, 0.02), glow, 0.35 + 0.65 * hot), w);
		e = glow * w * (0.55 + 1.1 * hot) * (0.9 + 0.1 * sin(t * 1.3 + v_w.x * 0.02));
	}
	gloss = max(k.b * 0.8, k.g * 0.6);
	if (u_fight.w > 0.5) hexes(at_ - u_fight.xy, max(length(dx), length(dy)), c, e);
	if (u_fight.w > 0.5) { // the mountains around a battlefield
		float r = fbm(v_w.xy / 46.0), s = fbm(vec2(v_w.x * 0.7 + v_w.y * 0.4, v_w.z * 2.2 + r * 30.0) / 17.0), g = fbm(v_w.xy / 9.0), steep = 1.0 - n.z;
		c = mix(c, u_rock.rgb * (0.30 + 0.75 * s + 0.65 * g), smoothstep(0.05, 0.17, steep + (r - 0.5) * 0.16) * smoothstep(20.0, 90.0, v_w.z));
		c = mix(c, vec3(0.90, 0.94, 1.0) * (0.8 + 0.3 * g), clamp(u_rock.a, 0.0, 1.0) * smoothstep(330.0, 450.0, v_w.z * max(u_rock.a, 1.0) + (r - 0.5) * 240.0) * smoothstep(0.62, 0.30, steep));
	}
	c *= 1.0 - 0.3 * smoothstep(-9.0, -1.0, wet); // the bank is damp
	n = normalize(n - vec3(clamp(slope * 0.7, -1.0, 1.0), 0.0) * n.z);
	o_color = o_albedo = vec4(c, 1.0);
	o_normal = vec4(dirView(n), 1.0);
	o_emit = vec4(e, 0.0);
	o_depth = vec4(toView(v_w).z, 1.0, 0.0, 1.0), o_more = vec4(relief + 4.0 * floor(gloss * 63.0), 0.0, 0.0, 1.0);
	o_motion = vec4(0.0);
}
)";

// sea and rivers: one flat sheet over the water of the art; waves are in its normals
static const char* SEA_VS = R"(
uniform vec4 u_quad;
out vec3 v_w;
void main()
{
	v_w = vec3(mix(u_quad.xy, u_quad.zw, vec2(gl_VertexID & 1, gl_VertexID >> 1)), u_level);
	gl_Position = clip(toView(v_w));
}
)";
static const char* SEA_FS = R"(
in vec3 v_w;
uniform vec4 u_sea;   // waves, foam, clarity, sun
uniform vec2 u_tide;  // 1 / how broad its pattern is, its time
uniform vec3 u_deep, u_shallow, u_sunw;
// What a river carries: streaks along its course that move down it (two sets in turn, each fades out before it is drawn too
// far), 0..1; and their slope
float streak(vec2 p, vec2 F)
{
	float s = 0.0;
	for (int k = -3; k <= 3; k++) s += vnoise((p + F * float(k) * 3.4) * 0.36);
	return smoothstep(0.27, 0.73, s / 7.0);
}
vec3 current(vec2 p, vec2 F, float t)
{
	vec3 r = vec3(0.0);
	for (int k = 0; k < 2; k++) {
		float f = fract(t * 0.5 + vnoise(p * 0.008) + float(k) * 0.5);
		vec2 q = p - F * (f - 0.5) * 40.0 + float(k) * vec2(37.0, 71.0);
		float a = streak(q, F);
		r += (1.0 - abs(2.0 * f - 1.0)) * vec3(a, (streak(q + vec2(1.2, 0.0), F) - a) / 1.2, (streak(q + vec2(0.0, 1.2), F) - a) / 1.2);
	}
	return r;
}
float caustic(vec2 p, float t)
{
	float c = 0.0;
	for (int k = 0; k < 2; k++) {
		vec2 q = p * (k == 0 ? 1.0 : 1.7) + vec2(t * 0.13, -t * 0.09) * (k == 0 ? 1.0 : -1.3);
		float n = fbm(q + fbm(q * 0.7 + t * 0.05) * 1.3);
		c += pow(1.0 - abs(n * 2.0 - 1.0), 6.0);
	}
	return c * 0.5;
}
void main()
{
	vec2 p = v_w.xy, w = p * u_tide.x, dx = dFdx(w), dy = dFdy(w);
	float t = u_tide.y, d = shoreAt(p) + (vnoise(p * 0.21) - 0.5) * 1.6;
	if (d < -1.2) discard;
	vec4 kind = texture(u_ckind, (p - u_win.xy) * u_win.zw);
	if (kind.r > 0.25) discard; // lava
	vec4 near_ = vec4(0.0);
	for (int k = 0; k < 4; k++) near_ = max(near_, texture(u_ckind, (p + 5.0 * vec2(k < 2 ? k * 2 - 1 : 0, k < 2 ? 0 : k * 2 - 5) - u_win.xy) * u_win.zw)); // (its edge is a little wider than what is painted)
	float mud = smoothstep(0.1, 0.5, max(kind.g, near_.g));
	vec3 v = toView(v_w);
	vec2 slope;
	float var;
	vec3 chop;
	fftWaves(w * 1.6, dx * 1.6, dy * 1.6, slope, var, chop);
	float wide = smoothstep(8.0, 60.0, d);  // a river only ripples
	float gust = mix(0.5, 1.3, smoothstep(0.25, 0.75, fbm(w / 420.0 + t * vec2(0.012, 0.006))));
	float rip = smoothstep(-1.0, 9.0, d) * u_sea.x * gust * mix(0.35, 0.95, wide) * (1.0 - 0.6 * mud);
	slope *= rip;
	vec2 F = flowAt(p);
	float run = min(length(F) * 1.3, 1.0) * (1.0 - smoothstep(14.0, 46.0, d)); // a river: not the sea's waves, but its current
	vec3 C = vec3(0.5, 0.0, 0.0);
	if (run > 0.01) C = current(w, F, t), slope = mix(slope, C.yz * 1.5 * smoothstep(-1.0, 5.0, d) * u_sea.x * (1.0 - 0.5 * mud), run);
	vec3 nw = normalize(vec3(-slope, 1.0)), V = -normalize(v);
	float cosv = max(dot(V, dirView(vec3(0, 0, 1))), 0.15), bedd = clamp(d * 0.62, 0.0, 30.0) * mix(1.6, 1.0, wide);
	vec3 bed = bedAt(p + nw.xy * min(d, 16.0) * 1.2) * mix(0.8, 0.55, smoothstep(0.0, 6.0, d));
	bed *= 1.0 + u_sea.w * exp(-bedd / 30.0) * (caustic(w * 0.05, t) * 1.2 - 0.2);
	vec3 T = exp(-vec3(0.16, 0.075, 0.058) / max(u_sea.z, 0.05) * bedd / cosv);
	vec3 deep = mix(u_shallow, u_deep, smoothstep(4.0, 70.0, d));
	vec3 body = bed * T + deep * (1.0 - T);
	body = mix(body, vec3(0.58, 0.42, 0.25) * (0.7 + 0.6 * mix(fbm(w * 0.07 + t * 0.05), C.x, run)), mud);
	body = mix(body, vec3(0.085, 0.215, 0.33) * (0.8 + 0.5 * mix(fbm(w * 0.09 - t * vec2(0.05, 0.08)), C.x, run)), 0.72 * (1.0 - wide) * (1.0 - mud)); // a river, not a wet patch
	body = mix(body, body * (0.72 + 0.56 * C.x) + vec3(0.09, 0.13, 0.15) * (1.0 - 0.6 * mud) * smoothstep(0.66, 0.95, C.x), run); // its streaks
	body *= clamp(1.0 + dot(nw.xy, u_sunw.xy) * 0.75 * u_sea.w, 0.78, 1.45); // the swell: its sunny and its dark sides
	vec3 cj = chop * rip * 1.2 * (1.0 - run);
	float fold = (1.0 - cj.x) * (1.0 - cj.y) - cj.z * cj.z, crest = smoothstep(0.45, 0.05, fold) * 0.6 * wide;
	float pattern = fbm(w * 0.07 + vec2(t * 0.07, t * 0.05)), lace = fbm(w * 0.19 - vec2(t * 0.11, t * 0.08));
	float open_ = smoothstep(14.0, 40.0, shoreAt(p + 26.0 * normalize(vec2(shoreAt(p + vec2(6, 0)) - shoreAt(p - vec2(6, 0)), shoreAt(p + vec2(0, 6)) - shoreAt(p - vec2(0, 6))) + 1e-4)));
	float swash = 3.0 + 2.2 * sin(t * 0.8 + pattern * 7.0), shore = 1.0 - smoothstep(0.0, swash, d);
	float bands = (1.0 - smoothstep(8.0, 34.0, d)) * smoothstep(0.6, 0.95, sin(d * 0.42 + t * 0.9 + pattern * 3.0) * 0.5 + 0.5);
	float cover = clamp(crest * 1.2 + (shore * 0.95 + bands * 0.6) * mix(0.25, 1.0, open_), 0.0, 1.5) * (1.0 - mud);
	float foam = smoothstep(0.45, 0.95, cover * (0.25 + 1.5 * mix(pattern, lace, 0.6))) * u_sea.y;
	float edge = smoothstep(-1.2, 0.8, d);
	o_color = vec4(body, edge);
	o_albedo = vec4(foam, clamp(crest + dot(slope, slope) * 2.0, 0.0, 1.0) * (1.0 - mud), sqrt(clamp(var * rip * rip / 0.25, 0.0, 1.0)), step(0.5, edge));
	o_normal = vec4(dirView(nw), step(0.5, edge));
	o_emit = vec4(0.0);
	o_depth = vec4(v.z, 4.0, 0.0, step(0.5, edge)), o_more = vec4(mud, 0.0, 0.0, step(0.5, edge));
	o_motion = vec4(0.0);
}
)";

// sprites: each a sheet of small squares that follows the thing's depth (record.cpp, make_shape)
static const char* CARD_VS = R"(
struct Inst { vec4 a, b, c, d, e, f, anchor; };
layout(std430, binding = 0) readonly buffer Insts { Inst u_inst[]; };
layout(binding = 9) uniform sampler2DArray u_shape; // SHAPE x SHAPE: front, back, where it touches the ground: px north of the picture's lower edge
uniform int u_base, u_mode;  // 0 what lies on the ground, 1 what stands, 2 its front and 3 its back as casters, 4 contact shadows, 5 seen through a wall, 6 upside down in the water
uniform mat4 u_lmat;
uniform float u_tall;        // a pixel of height, on the screen
uniform float u_nearer;      // battles: before what is this much closer, or it would be cut by the ground
uniform vec4 u_peye, u_pcam; // the camera of the last picture
noperspective out vec2 v_uv; // atlas texels
flat out vec4 v_c, v_rect, v_anchor;
flat out int v_fx;
flat out vec4 v_line;
out vec3 v_view, v_n;
out vec2 v_motion, v_q;
flat out float v_lift;
out float v_h;                // over where it touches the ground (6)
noperspective out vec2 v_pic; // px of the whole picture, from the left, from below
flat out vec3 v_whole;        // its size, its shape
const int N = 12;
// What stands is seen just as it was painted: upright, not bent, as large as the place of its foot makes it, from any
// angle. Its shape only says how far away each point is: the point slides along its own line of sight.
// A: the foot's place, view space; p: on the picture from there (right, up); base: what of up is the ground before it;
// depth: how far behind the place where it touches the ground; back: and once more.
vec3 stand(vec3 A, vec2 p, float base, float depth, float back, vec2 cam)
{
	vec3 N = vec3(0.0, cam.x, cam.y), U = vec3(0.0, cam.y, -cam.x), B = A + vec3(p, 0.0); // north, up
	float H = max(-dot(A, U), 1.0), g = H / max(H - min(p.y, base) * cam.y, H * 0.2); // the eye's height; how far along the ground is
	if (p.y <= base) return B * g + N * back;
	float over = max(atan(H, dot(A, N)) - 1.19, 0.0), high = H - p.y * cam.y; // seen steeply from above, it leans back
	vec3 n = N * cos(over) - U * sin(over);
	float k = (dot((A + vec3(p.x, base, 0.0)) * g, n) + depth * cos(over)) / max(dot(B, n), 1.0);
	if (high > H * 0.2) k = min(k, H / high); // (not under the ground)
	return B * k + N * back;
}
vec3 toWorld(vec3 v) { return u_eye.xyz + turn(vec3(v.x, -v.y * u_cam.x - v.z * u_cam.y, v.y * u_cam.y - v.z * u_cam.x), -u_cam.w); }
vec2 place(vec2 p, vec4 e)
{
	vec2 r = (p - e.xy) * e.z;
	return e.xy + (e.w > 0.5 ? turn(vec3(r, 0.0), -u_cam.w).xy : r);
}
const vec2 Q[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0), vec2(1, 1));
void main()
{
	Inst s = u_inst[u_base + gl_InstanceID];
	// a: the whole picture's left and lower edge on the map; its trimmed part's in it. b: the part's size, the whole's
	// c: atlas place, layer, shape (-1: flat). d: how it moved since the last picture, its bits
	// e: the point it stands on and is enlarged around; 1: it turns to the camera there. f: its outline
	int cell = gl_VertexID / 6, fx = int(s.d.z);
	vec2 q = u_mode == 4 ? Q[gl_VertexID % 6] : (Q[gl_VertexID % 6] + vec2(cell % N, cell / N)) / float(N);
	if ((u_mode == 2 || u_mode == 3) && (fx & 16) != 0) { gl_Position = vec4(0.0, 0.0, -2.0, 1.0); return; } // (a battlefield's painted background throws no shadow)
	bool flip = (fx & 128) != 0;
	v_anchor = s.anchor;
	v_c = s.c, v_rect = vec4(s.c.xy, s.b.xy), v_q = q * 2.0 - 1.0, v_fx = fx, v_line = s.f, v_lift = s.e.w;
	vec2 full = s.a.zw + vec2(q.x, 1.0 - q.y) * s.b.xy; // from the left, from below
	vec2 at_ = vec2(s.a.x + (flip ? s.b.z - full.x : full.x), full.y) - vec2(s.e.x, s.a.y - s.e.y); // from its foot
	vec3 w, ground = vec3(s.e.xy, landHeight(s.e.xy) + max(s.e.w - 1.0, 0.0)), before = vec3(0.0);
	bool up = u_mode != 0 && u_mode != 4 && s.c.w >= 0.0;
	v_n = vec3(0, 0, 1), v_h = 0.0, v_pic = full, v_whole = vec3(s.b.zw, s.c.w);
	if (up) {
		vec2 t = full / s.b.zw, e = vec2(1.0 / 32.0, 0.0), r = at_ * vec2(1.0, u_tall) * s.e.z, side = s.e.w > 0.5 ? vec2(0.0) : vec2(r.x, 0.0);
		vec3 f = texture(u_shape, vec3(t, s.c.w)).rgb * 255.0;
		r.x -= side.x;
		float gx = (texture(u_shape, vec3(t + 2.0 * e, s.c.w)).r - texture(u_shape, vec3(t - 2.0 * e, s.c.w)).r) * 255.0 / (s.b.z / 8.0);
		gx /= 1.0 + 0.7 * abs(gx); // (a porch is a step in it, but the roof above goes straight on)
		float gu = clamp((texture(u_shape, vec3(t + e.yx, s.c.w)).r - texture(u_shape, vec3(t - e.yx, s.c.w)).r) * 255.0 / (s.b.w / 16.0), 0.0, 1.0);
		v_n = normalize(vec3((flip ? -gx : gx) * u_tall, (1.0 - gu) * u_tall, gu + 0.25));
		if (s.e.w > 0.5) v_n = turn(v_n, -u_cam.w);
		if (u_mode == 6) { // each column of it hangs down from where it touches the ground
			bool lies = (fx & 4) != 0, floats = lies || shoreAt(s.e.xy) > 0.0; // (what stands on land hangs in one piece)
			float foot = (f.b - s.a.y + s.e.y) * s.e.z * (lies ? u_cam.x : floats ? u_tall : 0.25 * u_tall);
			v_h = r.y - (f.b - s.a.y + s.e.y) * u_tall * s.e.z, v_uv = s.c.xy + q * s.b.xy;
			gl_Position = clip(toView(ground + vec3(side, 0.0)) + vec3(r.x, foot - v_h - 2.0 * max(ground.z - u_level, 0.0) * u_cam.y, 0.0));
			return;
		}
		v_view = stand(toView(ground + vec3(side, 0.0)), r, (f.b - s.a.y + s.e.y) * u_tall * s.e.z, (f.r - f.b) * s.e.z, u_mode == 3 ? (f.g - f.r) * s.e.z : 0.0, u_cam.xy);
		w = toWorld(v_view), before = toView(ground + vec3(side - s.d.xy, 0.0), u_peye.xyz, u_pcam.xyw) + vec3(r, 0.0);
	} else {
		if (u_mode == 4 && u_nearer == 0.0) { // under what stands, along its lower edge: a frame of 14 px around its lowest part
			vec2 most = vec2(s.b.x, min(s.b.y, 150.0)) + 28.0, p = vec2(q.x, 1.0 - q.y) * most - 14.0;
			v_pic = s.a.zw + p, v_uv = s.c.xy + vec2(p.x, s.b.y - p.y);
			p = vec2(s.a.x + (flip ? s.b.z - v_pic.x : v_pic.x) - s.e.x, v_pic.y - s.a.y + s.e.y) * vec2(1.0, u_tall) * s.e.z;
			gl_Position = clip(toView(ground + (s.e.w > 0.5 ? vec3(0.0) : vec3(p.x, 0.0, 0.0))) + vec3(s.e.w > 0.5 ? p.x : 0.0, p.y, 0.0));
			return;
		}
		if (u_mode == 4) { // battles: where its foot is
			float t = (s.a.z + s.b.x * 0.5) / s.b.z, f = (texture(u_shape, vec3(t, 0.5, s.c.w)).b * 255.0 - s.a.y + s.e.y) * u_tall * s.e.z;
			vec3 mid = vec3((s.a.x + (flip ? 1.0 - t : t) * s.b.z - s.e.x) * s.e.z, 0.0, 0.0), c = toWorld(stand(toView(ground + (s.e.w > 0.5 ? turn(mid, -u_cam.w) : mid)), vec2(0.0, f), f, 0.0, 0.0, u_cam.xy));
			w.xy = c.xy + turn(vec3((q * 2.0 - 1.0) * vec2(s.b.x * 0.5, clamp(s.b.x * 0.22, 6.0, 40.0)) * s.e.z, 0.0), -u_cam.w).xy;
		} else w.xy = place(vec2(at_.x + s.e.x, s.a.y - full.y), s.e);
		w.z = landHeight(w.xy) + (u_mode == 0 ? 0.6 : 0.0);
		v_view = toView(w), before = toView(w - vec3(s.d.xy, 0.0), u_peye.xyz, u_pcam.xyw);
	}
	v_uv = s.c.xy + q * s.b.xy;
	if (u_mode == 2 || u_mode == 3) { gl_Position = u_lmat * vec4(w, 1.0); return; }
	gl_Position = clip(v_view);
	gl_Position.z *= v_view.z / max(v_view.z - u_nearer, 1.0);
	vec3 e = toView(w, u_peye.xyz, u_pcam.xyw), f = before; // its own move on the last picture
	v_motion = (f.xy / max(f.z, 1.0) - e.xy / max(e.z, 1.0)) * u_pcam.z / u_view.xy;
	if (s.d.w > 0.5) v_motion = vec2(8.0); // another picture than before: nothing of it to keep
}
)";
// Negative layers select a temporary creature pose, shared by all raster passes.
static const char* CARD_ART = R"(
layout(binding = 8) uniform sampler2DArray u_atlas;
layout(binding = 11) uniform sampler2DArray u_pose;
flat in vec4 v_c, v_anchor;
flat in vec4 v_rect;
vec4 ART(ivec2 p) {
	// Map atlas entries have only one transparent pixel of padding.
	if (any(lessThan(p, ivec2(v_rect.xy))) || any(greaterThanEqual(p, ivec2(v_rect.xy + v_rect.zw)))) return vec4(0.0);
	if (v_c.z < 0.0) return texelFetch(u_pose, ivec3(p, int(-v_c.z - 1.0)), 0);
	return texelFetch(u_atlas, ivec3(p, int(v_c.z + 0.5)), 0);
}
vec4 atlas(vec2 t) {
	if (any(lessThan(t, v_rect.xy - 0.5)) || any(greaterThan(t, v_rect.xy + v_rect.zw + 0.5))) return vec4(0.0);
	if (v_c.z < 0.0) return textureLod(u_pose, vec3(t / vec2(textureSize(u_pose, 0).xy), -v_c.z - 1.0), 0.0);
	return textureLod(u_atlas, vec3(t / 4096.0, v_c.z), 0.0);
}
#ifdef FILTER
layout(binding = 12) uniform sampler2DArray u_tags;
layout(binding = 13) uniform sampler2DArray u_ptags;
vec4 TAG(ivec2 p) { return v_c.z < 0.0 ? texelFetch(u_ptags, ivec3(p, int(-v_c.z - 1.0)), 0) : texelFetch(u_tags, ivec3(p, int(v_c.z + 0.5)), 0); }
#endif
)";
static const char* CARD_FS = R"(
noperspective in vec2 v_uv;
flat in int v_fx;
flat in vec4 v_line;
in vec3 v_view, v_n;
in vec2 v_motion, v_q;
flat in float v_lift;
in float v_h;
noperspective in vec2 v_pic;
flat in vec3 v_whole;
layout(binding = 2) uniform sampler2D u_ckind;
layout(binding = 9) uniform sampler2DArray u_shape;
uniform int u_mode;
uniform float u_nearer;
uniform vec4 u_cardp; // night, relief, contact strength, glow
// Animated colour remains live. Geometry and lighting sample the same pose as DXR.
vec4 structureAt(vec2 t) {
    if (v_anchor.w < 0.5) return atlas(t);
    vec2 p = t - v_rect.xy;
    if (any(lessThan(p,vec2(-0.5))) || any(greaterThan(p,v_rect.zw+0.5))) return vec4(0.0);
    return textureLod(u_atlas,vec3((v_anchor.xy+p)/4096.0,v_anchor.z),0.0);
}
float solid(vec2 t) { return any(lessThan(t, v_rect.xy)) || any(greaterThan(t, v_rect.xy + v_rect.zw)) ? 0.0 : structureAt(t).a; }
float over(vec2 p) { return p.y - texture(u_shape, vec3(p / v_whole.xy, v_whole.z)).b * 255.0; } // px above where that column of it touches the ground
#ifdef SHADOW
void main() { if (structureAt(v_uv).a < 0.5 || (v_fx & 64) != 0) discard; }
#else
void main()
{
	if (u_mode == 4 && u_nearer == 0.0) { // the dark where a thing meets the ground: its own outline there, blurred
		if ((v_fx & 64) != 0 || over(v_pic) > 44.0) discard; // (nothing to find so far above its edge)
		float dark = 0.0, all = 0.0, an = hash(gl_FragCoord.xy) * 6.2832;
		for (int k = 0; k < 28; k++) {
			float f = (float(k) + 0.5) / 28.0;
			vec2 o = vec2(cos(an + float(k) * 2.4), sin(an + float(k) * 2.4)) * f * 14.0, t = v_uv + vec2(o.x, -o.y), p = v_pic + o;
			float w = (1.0 - f) * (1.0 - f);
			all += w;
			dark += w * solid(t) * (1.0 - smoothstep(8.0, 24.0, over(p)));
		}
		dark = min(1.6 * dark / all, 0.72);
		if (dark < 0.004) discard;
		o_color = o_albedo = vec4(0.0, 0.0, 0.0, dark * u_cardp.z);
		o_normal = o_emit = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	if (u_mode == 4) { // battles: round, under its foot
		float r = dot(v_q, v_q);
		if (r >= 1.0 || (v_fx & 64) != 0) discard;
		o_color = o_albedo = vec4(0.0, 0.0, 0.0, (1.0 - r) * (1.0 - r) * u_cardp.z);
		o_normal = o_emit = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	vec2 t = clamp(v_uv, v_rect.xy - 0.5, v_rect.xy + v_rect.zw + 0.5);
	float mag = max(length(dFdx(v_uv)), length(dFdy(v_uv)));
	g_dx = dFdx(v_uv), g_dy = dFdy(v_uv);
	vec4 c = mag < 1.0 ? mix(enlarge(t), atlas(t), smoothstep(0.8, 1.0, mag)) : atlas(t);
	if (mag > 1.3) { // made smaller: the average of what a pixel covers
		vec2 a = dFdx(v_uv) * 0.25, b = dFdy(v_uv) * 0.25;
		c = 0.25 * (atlas(t + a + b) + atlas(t + a - b) + atlas(t - a + b) + atlas(t - a - b));
	}
	if (u_mode == 6) {
		float a = smoothstep(0.35, 0.65, c.a) * smoothstep(-2.0, 1.0, v_h) * exp(-max(v_h, 0.0) / 75.0);
		if (a < 0.004 || (v_fx & 64) != 0) discard;
		vec3 q = c.rgb / max(c.a, 1e-3);
		float hi = max(q.r, max(q.g, q.b)), lo = min(q.r, min(q.g, q.b)), glow = smoothstep(0.6, 0.85, hi) * smoothstep(0.25, 0.5, hi - lo) * u_cardp.w;
		o_color = vec4(q * (1.0 + 4.0 * ((v_fx & 2) != 0 ? glow : (v_fx & 32) != 0 ? glow * u_cardp.x : 0.0)), a); // (over 1: it shines)
		o_albedo = o_normal = o_emit = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	if (u_mode == 5) {
		if (c.a < 0.5 || (v_fx & 64) != 0 || v_lift > 1.5) discard;
		vec3 q = c.rgb / max(c.a, 1e-3);
		o_color = o_albedo = vec4(q, 0.55), o_emit = vec4(q * 0.12, 0.55), o_normal = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	if ((v_fx & 64) != 0) { // magic, fire, arrows: as see-through as they are painted, and some shine
		if (c.a < 0.004) discard;
		vec3 q = c.rgb / max(c.a, 1e-3);
		float hi = max(q.r, max(q.g, q.b)), lo = min(q.r, min(q.g, q.b));
		o_color = o_albedo = vec4(q, c.a);
		o_emit = vec4((v_fx & 2) != 0 ? q * (0.25 + 1.1 * smoothstep(0.45, 0.85, hi)) * u_cardp.w : vec3(0.0), c.a);
		o_normal = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	float a = clamp((c.a - 0.5) / clamp(mag * 0.8, 0.12, 1.0) + 0.5, 0.0, 1.0); // outlines: a pixel of softness however far the art is enlarged
	if (v_c.z < 0.0) { // Intermediate poses already have filtered coverage from the motion pass, where they move.
		vec4 w = textureGather(u_pose, vec3(t / vec2(textureSize(u_pose, 0).xy), -v_c.z - 1.0), 3);
		if (any(notEqual(w, step(0.5, w)))) a = smoothstep(0.22, 0.78, c.a);
	}
	if (v_line.a > 0.0 && a < 0.996) { // chosen, or under the mouse
		float near_ = 0.0;
		for (int k = 0; k < 12; k++) { float an = float(k) * 0.5235988; near_ = max(near_, atlas(t + vec2(cos(an), sin(an)) * 1.7).a); }
		near_ = smoothstep(0.25, 0.75, near_);
		if (near_ > a) {
			if (near_ < 0.01) discard;
			vec3 q = mix(v_line.rgb, c.rgb / max(c.a, 1e-3), a);
			float nd = step(0.5, near_);
			o_color = vec4(q, near_), o_albedo = vec4(q, nd), o_normal = vec4(dirView(v_n), nd), o_emit = vec4(v_line.rgb * 0.8 * (1.0 - a), near_);
			o_depth = vec4(v_view.z - 0.5, 3.0, 0.0, step(0.5, near_)), o_more = vec4(10.0, 0.0, 0.0, step(0.5, near_)), o_motion = vec4(v_motion, 0.0, step(0.5, near_));
			return;
		}
	}
	vec3 rgb = c.rgb / max(c.a, 1e-3);
	bool flat_ = u_mode == 0;
	if (!flat_ && u_nearer == 0.0 && a > 0.0) { // the map: its lowest edge isn't cut out, it melts into the ground where it is broad, and is darker there
		float near_ = 1.0 - smoothstep(8.0, 24.0, over(v_pic)), rim = 0.0;
		if (near_ > 0.0) {
			for (int k = 1; k <= 6; k++) rim += 1.0 - solid(t + vec2(0.0, float(k) * 1.2));
			rim *= near_ / 6.0;
			float broad = min(solid(t - vec2(7.0, 0.0)), solid(t + vec2(7.0, 0.0))), n = vnoise(v_pic * 0.8) * 0.6 + vnoise(v_pic * 0.27) * 0.4;
			a *= 1.0 - broad * max(smoothstep(n - 0.12, n + 0.12, rim * 0.95 - 0.08), 0.4 * rim);
			rgb *= 1.0 - 0.45 * rim;
		}
	}
	if ((v_fx & 256) != 0) { // the rivers and roads are above it
		vec3 V = turn(vec3(v_view.x, -v_view.y * u_cam.x - v_view.z * u_cam.y, v_view.y * u_cam.y - v_view.z * u_cam.x), -u_cam.w);
		vec2 p = u_eye.xy + V.xy;
		if (u_relq.w > 0.0) p = seenAt(p, V, max(log2(length(fwidth(v_uv)) * 0.7071 * u_relq.z), 0.0), calmAt(shoreAt(p)));
		a *= 1.0 - smoothstep(0.3, 0.7, texture(u_ckind, (p - u_win.xy) * u_win.zw).a);
	}
	if (a < 0.004) discard;
	vec3 n = v_n;
	float relief = 0.0;
	// the picture's own relief: bulging at the outline, brighter is higher
	vec2 g = vec2(0.0);
	for (int k = 0; k < 8; k++) {
		float an = float(k) * 0.7853982;
		vec2 o = vec2(cos(an), sin(an));
		vec4 s = structureAt(t + o * 1.6), s2 = structureAt(t + o * 4.0);
		g += o * ((s.a * 0.35 + s2.a * 0.5) * (flat_ ? 0.0 : 1.0) + dot(s.rgb + rgb * (1.0 - s.a), vec3(0.3, 0.6, 0.1)) * 1.2);
	}
	g *= 0.5 * u_cardp.y;
	if ((v_fx & 128) != 0) g.x = -g.x;
	n = flat_ ? normalize(vec3(-g.x * 0.5, -g.y * 0.5, 1.0)) : normalize(normalize(n) + turn(vec3(-g.x, 0.0, g.y), -u_cam.w) * 0.9);
	vec3 e = vec3(0.0);
	if ((v_fx & 34) != 0) { // fire and magic (= glows() in record.cpp)
		vec3 lamp = v_anchor.w > 0.5 ? structureAt(t).rgb : rgb;
        float hi = max(lamp.r, max(lamp.g, lamp.b)), lo = min(lamp.r, min(lamp.g, lamp.b));
        e = lamp * smoothstep(0.6, 0.85, hi) * smoothstep(0.25, 0.5, hi - lo) * 1.6 * u_cardp.w * ((v_fx & 2) != 0 ? 1.0 : u_cardp.x);
	}
	if ((v_fx & 16) != 0) e = rgb * (u_nearer == 0.0 ? 0.35 : 0.08);
	float more = flat_ ? 0.0 : 10.0;
	if (flat_ && u_relq.w > 0.0 && (v_fx & 16) == 0) { // a meadow, a crack: it has the relief of the ground it lies on
		vec2 p = u_eye.xy + turn(vec3(v_view.x, -v_view.y * u_cam.x - v_view.z * u_cam.y, 0.0), -u_cam.w).xy, slope;
		float px = length(fwidth(v_uv)) * 0.7071, calm = calmAt(shoreAt(p));
		if (calm > 0.0) {
			vec2 s = reliefLight(p, 8.0 * calm, px, max(log2(px * u_relq.z), 0.0) + 1.5, vec3(0.0, 0.0, 1.0), u_sunw, slope); // (softer: what grows fills the cracks)
			rgb *= s.y, more = reliefOut(s.x), n = normalize(n - vec3(clamp(slope * 0.7, -1.0, 1.0), 0.0));
		}
	}
	float d = step(0.5, a);
	o_color = vec4(rgb, a);
	o_albedo = vec4(rgb, d);
	o_normal = vec4(dirView(n), d);
	o_emit = vec4(e, a);
	o_depth = vec4(v_view.z - (flat_ ? 0.0 : 0.5), flat_ ? 1.0 : 3.0, 0.0, d), o_more = vec4(more, 0.0, 0.0, d);
	o_motion = vec4(v_motion, 0.0, d);
}
#endif
)";

// where a point was in the last picture
static const char* REPROJ = R"(
uniform vec2 u_jit;   // this picture's jitter (uv)
uniform vec4 u_cur;   // y history valid, w blend
uniform vec4 u_peye, u_pcam, u_eye2, u_cam2; // last and this camera: position; sin, cos, focal, yaw
uniform sampler2D u_motion; // the things' own moves
vec2 prevUV(vec2 uv, float z, out vec2 own)
{
	own = vec2(0);
	vec3 p = viewPos(uv, z > 0.0 ? z : 20000.0);
	vec3 w = turn(u_eye2.xyz + turn(vec3(p.x, -p.y * u_cam2.x - p.z * u_cam2.y, p.y * u_cam2.y - p.z * u_cam2.x), -u_cam2.w) - u_peye.xyz, u_pcam.w);
	vec3 e = vec3(w.x, -w.y * u_pcam.x + w.z * u_pcam.y, -w.y * u_pcam.y - w.z * u_pcam.x);
	if (e.z <= 1.0) return vec2(-1.0);
	ivec2 msz = textureSize(u_motion, 0);
	own = texelFetch(u_motion, clamp(ivec2((uv + u_jit) * vec2(msz)), ivec2(0), msz - 1), 0).xy;
	return e.xy / e.z * u_pcam.z / u_game.xy + 0.5 + own;
}
vec2 prevUV(vec2 uv, float z) {
	vec2 own;
	return prevUV(uv, z, own);
}
)";
