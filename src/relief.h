// The ground's relief. The game's tiles are flat pictures: HEIGHT_FS works a height out of them, once for the tiles in sight, and
// RELIEF gives it to GROUND_FS: which point the eye really sees (parallax), its slope, its own shadows and its hollows.
#pragma once

static const char* HEIGHT_FS = R"(#version 460 core
layout(binding = 0) uniform usampler2D u_cell;      // as in COMPOSE_FS
layout(binding = 1) uniform sampler2DArray u_tiles;
layout(binding = 2) uniform sampler2D u_comp;       // what it made of them
uniform ivec4 u_org;
uniform int u_level;
uniform int u_kind; // a battlefield's ground, -1: the map
uniform vec4 u_make; // texels a pixel, how large the bumps are, how strong the ground's own structure is
layout(location = 0) out float o;
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p) { return 0.55 * vnoise(p) + 0.3 * vnoise(p * 2.03 + 17.1) + 0.15 * vnoise(p * 4.1 + 5.3); }
float at_(vec2 t, float lod) // how bright it is there; between the pixels a smooth curve (B-spline)
{
	vec2 sz = vec2(textureSize(u_comp, int(lod)));
	t = t / vec2(textureSize(u_comp, 0)) * sz;
	vec2 i = floor(t - 0.5) + 0.5, f = t - i, w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3, a = (i - 1.0 + w1 / g0) / sz, b = (i + 1.0 + w3 / g1) / sz;
	vec4 c = (textureLod(u_comp, a, lod) * g0.x + textureLod(u_comp, vec2(b.x, a.y), lod) * g1.x) * g0.y + (textureLod(u_comp, vec2(a.x, b.y), lod) * g0.x + textureLod(u_comp, b, lod) * g1.x) * g1.y;
	return dot(c.rgb, vec3(0.3, 0.6, 0.1)) / max(c.a, 0.05);
}
float light(vec2 t, float lod) { lod = clamp(lod, 0.0, 6.0); float l = floor(lod), f = lod - l; return f < 0.01 ? at_(t, l) : mix(at_(t, l), at_(t, min(l + 1.0, 6.0)), f); }
vec3 cells(vec2 p) // the nearest of points strewn over a grid: how far, how much farther the next one is, its number
{
	vec2 i = floor(p), f = p - i;
	vec3 r = vec3(9.0, 9.0, 0.0);
	for (int k = 0; k < 9; k++) {
		vec2 g = vec2(k % 3 - 1, k / 3 - 1), c = i + g, d = g + 0.15 + 0.7 * vec2(hash(c), hash(c + 37.7)) - f;
		float l = length(d);
		if (l < r.x) r = vec3(l, r.x, hash(c + 71.3)); else r.y = min(r.y, l);
	}
	return vec3(r.x, r.y - r.x, r.z);
}
float stones(vec2 p, float size, float many) // half sunk in, some here, none there
{
	vec3 c = cells(p / size + 0.25 * vec2(vnoise(p / size * 2.1), vnoise(p / size * 2.1 + 9.0)));
	float r = 0.22 + 0.26 * fract(c.z * 7.3);
	return c.z < many ? sqrt(max(1.0 - c.x * c.x / (r * r), 0.0)) * (0.5 + 0.5 * r / 0.48) : 0.0;
}
float crust(vec2 p, float size, float gap) // dried and torn: plates, a little askew
{
	vec3 c = cells(p / size + 0.3 * vec2(vnoise(p / size * 1.7), vnoise(p / size * 1.7 + 5.0)));
	return smoothstep(0.0, gap, c.y) * (0.75 + 0.25 * c.z);
}
float own(int kind, vec2 p) // finer than the art: -1 .. 1
{
	if (kind == 0) return 0.95 * stones(p, 13.0, 0.34) + 0.6 * stones(p + 91.0, 6.5, 0.4) + 0.7 * (fbm(p / 5.0) - 0.5); // dirt
	if (kind == 1) { // sand: ripples of the wind, gone here and there
		float w = p.y * 0.62 + p.x * 0.21 + 7.5 * vnoise(p / 37.0) + 1.6 * vnoise(p / 9.0), s = 0.5 + 0.5 * sin(w);
		return (s - 0.5) * 0.75 * smoothstep(0.25, 0.7, vnoise(p / 71.0 + 3.0)) * (0.5 + vnoise(p / 13.0)) + 0.3 * (vnoise(p / 1.7) - 0.5) + 0.7 * (fbm(p / 19.0) - 0.5);
	}
	if (kind == 2) return 1.1 * (vnoise(vec2(p.x * 0.85 + 1.2 * vnoise(p / 6.0), p.y * 0.34)) - 0.5) + 1.0 * (vnoise(p / 6.5) - 0.5); // grass: blades, tufts
	if (kind == 3) return 1.5 * (fbm(p / 24.0) - 0.5) + 0.35 * (vnoise(p / 2.3) - 0.5); // snow: drifts
	if (kind == 4) return 0.9 * (vnoise(vec2(p.x * 0.7, p.y * 0.3)) - 0.5) + 1.2 * (fbm(p / 11.0) - 0.5); // swamp
	if (kind == 5) return 1.1 * stones(p, 15.0, 0.5) + 0.8 * stones(p + 53.0, 7.0, 0.5) + 0.5 * (fbm(p / 6.0) - 0.5); // rough
	if (kind == 6 || kind == 9) { vec3 c = cells(p / 14.0 + 0.4 * vnoise(p / 9.0)); return 0.9 * (c.z - 0.5) * smoothstep(0.0, 0.25, c.y) - 0.5 * (1.0 - smoothstep(0.0, 0.16, c.y)) + 0.6 * (fbm(p / 5.0) - 0.5); } // caves: broken rock
	if (kind == 7) return 1.3 * (crust(p, 17.0, 0.2) - 0.75) + 0.5 * (fbm(p / 5.0) - 0.5); // lava
	if (kind == 10) return 0.9 * (vnoise(vec2(p.x * 0.85, p.y * 0.36)) - 0.5) + 0.9 * stones(p, 19.0, 0.22) + 0.7 * (vnoise(p / 7.0) - 0.5); // highlands
	if (kind == 11) return 1.3 * (crust(p, 21.0, 0.14) - 0.8) + 0.4 * (fbm(p / 6.0) - 0.5); // wasteland
	return 0.0;
}
// how much of the art's fine, middling and broad light and dark is height, how much of its own structure it gets
const vec4 KIND[12] = vec4[](vec4(1.0, 1.2, 0.5, 0.34), vec4(0.6, 1.2, 0.8, 0.30), vec4(1.1, 1.1, 0.4, 0.30), vec4(0.5, 1.0, 0.9, 0.34), vec4(1.0, 1.2, 0.5, 0.26), vec4(1.0, 1.4, 0.5, 0.36),
	vec4(1.0, 1.4, 0.5, 0.30), vec4(1.0, 1.3, 0.5, 0.32), vec4(0.0), vec4(1.0, 1.4, 0.5, 0.18), vec4(0.8, 0.75, 0.45, 0.24), vec4(0.9, 1.2, 0.5, 0.34));
float road(ivec2 p) // (as COMPOSE_FS puts them there)
{
	ivec2 q = p - ivec2(0, 16);
	if (q.y < 0) return 0.0;
	uint c = texelFetch(u_cell, (q >> 5) + ivec2(0, u_level * u_org.w), 0).b;
	if ((c & 0x3fffu) == 0u) return 0.0;
	q &= 31;
	if ((c & 0x4000u) != 0u) q.x = 31 - q.x;
	if ((c & 0x8000u) != 0u) q.y = 31 - q.y;
	return texelFetch(u_tiles, ivec3(q, int(c & 0x3fffu) - 1), 0).a > 0.0 ? 1.0 : 0.0;
}
void main()
{
	vec2 t = gl_FragCoord.xy / u_make.x, w = t + vec2(u_org.xy);
	vec4 much = vec4(0.0);
	float mine = 0.0;
	if (u_kind >= 0) much = KIND[u_kind], mine = own(u_kind, w);
	else {
		vec2 g = w / 32.0 - 0.5, f = fract(g);
		int last = -1;
		float v = 0.0;
		for (int i = 0; i < 4; i++) {
			ivec2 c = clamp(ivec2(floor(g)) + ivec2(i & 1, i >> 1), ivec2(0), u_org.zw - 1);
			int k = min(int(texelFetch(u_cell, c + ivec2(0, u_level * u_org.w), 0).a), 11);
			float s = ((i & 1) != 0 ? f.x : 1.0 - f.x) * (i > 1 ? f.y : 1.0 - f.y);
			if (k != last) v = own(k, w), last = k;
			much += s * KIND[k], mine += s * v * KIND[k].w;
		}
		vec2 r = w - 0.5, e = fract(r);
		ivec2 q = clamp(ivec2(floor(r)), ivec2(0), u_org.zw * 32 - 2);
		mine *= 1.0 - mix(mix(road(q), road(q + ivec2(1, 0)), e.x), mix(road(q + ivec2(0, 1)), road(q + ivec2(1, 1)), e.x), e.y);
	}
	if (u_kind >= 0) mine *= much.w;
	float z = log2(u_make.y), a = light(t, z), b = light(t, z + 2.0), c = light(t, z + 3.6), d = light(t, z + 5.2);
	float x = 1.5 * much.x * (a - b) / (b + 0.12) + 1.9 * much.y * (b - c) / (c + 0.12) + 1.6 * much.z * (c - d) / (d + 0.12);
	x = x / (1.0 + abs(x)) + mine * u_make.z;
	o = 0.5 + 0.5 * x / (1.0 + (x > 0.0 ? 1.9 : 0.35) * abs(x)); // (round on top, narrow and deep between)
}
)";

static const char* RELIEF = R"(
layout(binding = 5) uniform sampler2D u_high; // HEIGHT_FS
uniform vec4 u_rel;  // how deep the eye sees it (px), how strongly the light shapes it, its own shadows, its hollows
uniform vec4 u_relq; // steps down to it, steps toward the sun, texels a pixel, on
uniform vec3 u_sunw;
float calmAt(float wet) { return 1.0 - smoothstep(-12.0, -3.0, wet); } // the bank stays where the water is
float reliefOut(float f) { return clamp((f - 1.0) / 3.0, -0.31, 1.0); } // for LIGHT_FS
float highAt(vec2 p, float lod) { return textureLod(u_high, (p - u_win.xy) * u_win.zw, lod).r; }
vec2 reliefAt(vec2 p, vec2 way, float lod) // the point the eye meets first; way: how far it gets while it goes all the way down. Halfway down is where the flat ground was.
{
	int n = int(clamp(length(way) * u_relq.z * exp2(-lod) * 1.5 + 3.0, 4.0, u_relq.x));
	float s = 1.0 / float(n), z = 1.0, h = 0.0, z0 = 1.0, h0 = 0.0;
	p -= way * 0.5;
	for (int i = 0; i <= n; i++) {
		h = highAt(p + way * (1.0 - z), lod);
		if (h >= z) break;
		z0 = z, h0 = h, z -= s;
	}
	float a = z0 - h0, b = h - z;
	return p + way * (1.0 - mix(z0, z, a + b > 1e-5 ? clamp(a / (a + b), 0.0, 1.0) : 1.0));
}
vec2 seenAt(vec2 p, vec3 V, float lod, float calm) // and that point for one of the flat ground; V: from the eye to there
{
	return u_rel.x > 0.0 && calm > 0.0 ? reliefAt(p, V.xy / max(-V.z, 0.35 * length(V.xy)) * u_rel.x * calm, lod) : p;
}
// what it does to the light there: x toward the sun, y in its hollows; and its slope (depth: for the light, whatever the eye's is)
vec2 reliefLight(vec2 p, float depth, float px, float lod, vec3 n, vec3 sun, out vec2 slope)
{
	float e = max(0.7, px), h = highAt(p, lod), d = depth * u_rel.y;
	slope = vec2(highAt(p + vec2(e, 0), lod) - highAt(p - vec2(e, 0), lod), highAt(p + vec2(0, e), lod) - highAt(p - vec2(0, e), lod)) * d / (2.0 * e);
	vec3 m = normalize(vec3(n.xy / max(n.z, 0.2) - slope, 1.0));
	float f = max(1.0 + (dot(m, sun) / max(dot(n, sun), 0.2) - 1.0) * (0.6 + 0.6 * u_rel.y), 0.0);
	vec2 way = sun.xy / max(sun.z, 0.25) * depth;
	float dark = 0.0, k = 1.0 / u_relq.y;
	if (u_rel.z > 0.0) for (float i = 0.5; i < u_relq.y; i++) {
		float up = i * k * (1.0 - h);
		dark = max(dark, (highAt(p + way * up, lod) - h - up) * (1.0 - 0.5 * i * k));
	}
	float hollow = 0.6 * highAt(p, lod + 2.0 + log2(u_relq.z)) + 0.4 * highAt(p, lod + 3.5 + log2(u_relq.z)) - h;
	return vec2(f * (1.0 - clamp(dark * 5.0 * u_rel.z, 0.0, 0.85)), clamp(1.0 - u_rel.w * hollow * (hollow > 0.0 ? 1.7 : 0.6), 0.15, 1.6));
}
)";
