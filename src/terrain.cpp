// The land's surface, which the game doesn't have: gentle hills by the kind of ground, river beds and sea floors under the
// art's own water pixels, cave walls raised over the floor.
#include "scene.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include <tuple>

static float hash(int x, int y)
{
	uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
	n = (n ^ n >> 13) * 1274126177u;
	return ((n ^ n >> 16) & 0xffff) / 65535.f;
}
static float noise(float x, float y)
{
	const float fx = floorf(x), fy = floorf(y);
	const int i = (int)fx, j = (int)fy;
	float u = x - fx, v = y - fy;
	u = u * u * (3 - 2 * u), v = v * v * (3 - 2 * v);
	const float a = hash(i, j), b = hash(i + 1, j), c = hash(i, j + 1), d = hash(i + 1, j + 1);
	return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
}
static float smooth(float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.f, 1.f); return x * x * (3 - 2 * x); }

// squared distances to the zeros of f, along rows then columns (Felzenszwalb and Huttenlocher)
static void distances(std::vector<float>& f, int w, int h)
{
	const int n = std::max(w, h);
	std::vector<float> g(n), z(n + 1);
	std::vector<int> v(n);
	auto line = [&](float* p, int step, int len) {
		int k = 0;
		for (int i = 0; i < len; i++) g[i] = p[i * step];
		v[0] = 0, z[0] = -1e20f, z[1] = 1e20f;
		for (int q = 1; q < len; q++) {
			float s;
			while ((s = ((g[q] + (float)q * q) - (g[v[k]] + (float)v[k] * v[k])) / (2.f * (q - v[k]))) <= z[k]) k--;
			v[++k] = q, z[k] = s, z[k + 1] = 1e20f;
		}
		k = 0;
		for (int q = 0; q < len; q++) {
			while (z[k + 1] < q) k++;
			p[q * step] = (float)(q - v[k]) * (q - v[k]) + g[v[k]];
		}
	};
	for (int y = 0; y < h; y++) line(&f[(size_t)y * w], 1, w);
	for (int x = 0; x < w; x++) line(&f[x], w, h);
}
static void blur(std::vector<float>& f, int w, int h, int r)
{
	std::vector<float> t(f.size());
	for (int pass = 0; pass < 2; pass++) {
		const int n = pass ? h : w, m = pass ? w : h, s = pass ? w : 1, o = pass ? 1 : w;
		for (int j = 0; j < m; j++) {
			const float* a = &f[(size_t)j * o];
			float sum = 0;
			for (int k = -r; k <= r; k++) sum += a[std::clamp(k, 0, n - 1) * s];
			for (int i = 0; i < n; i++) {
				t[(size_t)j * o + i * s] = sum / (2 * r + 1);
				sum += a[std::min(i + r + 1, n - 1) * s] - a[std::max(i - r, 0) * s];
			}
		}
		f.swap(t);
	}
}

// Which way the rivers run: each along its bed to where its delta is in the sea, or else to that of its ends which is nearest to it
// (maps have them in pieces, few reach it); without a sea, to the southernmost.
// moves: the cells (4 px) with something that flows
static void make_flow(const MapData& m, int level, Land& l, const std::vector<char>& moves)
{
	const uint16_t* c = &m.cell[(size_t)level * m.w * m.h * 4];
	auto river = [&](int x, int y) { return x >= 0 && y >= 0 && x < m.w && y < m.h && c[(y * m.w + x) * 4 + 1]; };
	static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { 1, 0, -1, 0 };
	std::vector<char> seen((size_t)m.w * m.h);
	std::vector<float> sea(seen.size()), left((size_t)l.sw * l.sh, 1e9f); // tiles to it, squared; the way that is left from there, in cells
	for (size_t i = 0; i < sea.size(); i++) sea[i] = c[i * 4 + 3] == T_WATER ? 0 : 1e12f;
	distances(sea, m.w, m.h);
	std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> q;
	struct End { int t, dx, dy, links; }; // of that tile; it runs out of it that way
	std::vector<End> all;
	for (int t0 = 0; t0 < m.w * m.h; t0++) {
		if (seen[t0] || !c[t0 * 4 + 1]) continue;
		all.assign(1, { t0, 0, 1, 0 }), seen[t0] = 1;
		for (size_t i = 0; i < all.size(); i++)
			for (int k = 0; k < 4; k++) {
				const int x = all[i].t % m.w + DX[k], y = all[i].t / m.w + DY[k], n = y * m.w + x;
				if (!river(x, y)) continue;
				all[i].links++, all[i].dx = -DX[k], all[i].dy = -DY[k];
				if (!seen[n]) seen[n] = 1, all.push_back({ n, 0, 1, 0 });
			}
		for (End& e : all) if (!sea[e.t]) { // a delta lies in the sea and has no end: out of it to where there is only water
			int dx = 0, dy = 0;
			for (int k = 0; k < 9; k++) if (const int x = e.t % m.w + k % 3 - 1, y = e.t / m.w + k / 3 - 1; x >= 0 && y >= 0 && x < m.w && y < m.h && !river(x, y) && !sea[y * m.w + x]) dx += k % 3 - 1, dy += k / 3 - 1;
			if (dx || dy) e.links = 0, e.dx = abs(dx) > abs(dy) ? dx : 0, e.dy = abs(dx) > abs(dy) ? 0 : dy;
		}
		auto rank = [&](const End& e) { return std::tuple(e.links > 1, sea[e.t], -e.t); };
		const End& s = *std::min_element(all.begin(), all.end(), [&](const End& a, const End& b) { return rank(a) < rank(b); });
		for (const End& e : all) if (&e == &s || (e.links < 2 && sea[e.t] <= 9)) // (it can have more than one mouth)
			for (int k = 0; k < 64; k++) {
				const int x = k % 8, y = k / 8, i = (e.t / m.w * 8 + y) * l.sw + e.t % m.w * 8 + x;
				if (moves[i]) left[i] = e.dx > 0 ? 7.f - x : e.dx < 0 ? x : e.dy > 0 ? 7.f - y : y, q.push({ left[i], i });
			}
	}
	while (!q.empty()) {
		const auto [d, i] = q.top();
		q.pop();
		if (d > left[i]) continue;
		const int x = i % l.sw, y = i / l.sw;
		for (int k = 0; k < 9; k++) {
			const int u = x + k % 3 - 1, v = y + k / 3 - 1, n = v * l.sw + u;
			if (k == 4 || u < 0 || v < 0 || u >= l.sw || v >= l.sh || !river(u / 8, v / 8)) continue;
			const float to = d + (k & 1 ? 1.f : 1.414f) * (moves[n] ? 1 : 5); // (a gap in what is painted doesn't end it)
			if (to < left[n]) left[n] = to, q.push({ to, n });
		}
	}
	auto around = [&](int i, int r, auto f) { const int x = i % l.sw, y = i / l.sw; for (int v = std::max(y - r, 0); v <= std::min(y + r, l.sh - 1); v++) for (int u = std::max(x - r, 0); u <= std::min(x + r, l.sw - 1); u++) f(v * l.sw + u, (float)(u - x), (float)(v - y)); };
	struct V { float x, y; };
	std::vector<V> way(left.size());
	std::vector<int> cells, rim;
	for (int i = 0; i < (int)left.size(); i++) if (moves[i] && left[i] < 1e8f) {
		V g = {};
		around(i, 3, [&](int n, float u, float v) { if (moves[n] && left[n] < 1e8f && n != i) { const float s = std::clamp(left[i] - left[n], -6.f, 6.f) / (u * u + v * v); g.x += u * s, g.y += v * s; } });
		const float s = sqrtf(g.x * g.x + g.y * g.y);
		if (s > 1e-3f) way[i] = { g.x / s, g.y / s }, cells.push_back(i);
	}
	if (cells.empty()) return;
	// smooth, also over its banks; and at its mouth it fades out into the sea
	std::vector<V> out(way.size());
	std::fill(seen.begin(), seen.end(), 0), seen.resize(left.size());
	for (int i : cells) around(i, 3, [&](int n, float, float) {
		if (seen[n]++) return;
		V s = {};
		float w = 0;
		around(n, 3, [&](int k, float u, float v) { if (way[k].x || way[k].y) { const float a = 1 / (1 + u * u + v * v); s.x += way[k].x * a, s.y += way[k].y * a, w += a; } });
		const float len = sqrtf(s.x * s.x + s.y * s.y) / w, f = std::min(1 / std::max(len, 1e-3f), 1.5f) / w;
		out[n] = { s.x * f, s.y * f }, rim.push_back(n);
	});
	for (int ring = 0; ring < 12; ring++) {
		std::vector<int> next;
		for (int i : rim) around(i, 1, [&](int n, float, float) { if (!seen[n] && l.shore[n] > 0) seen[n] = 1, next.push_back(n); });
		std::vector<V> v;
		for (int i : next) {
			V s = {};
			int w = 0;
			around(i, 1, [&](int n, float, float) { if (out[n].x || out[n].y) s.x += out[n].x, s.y += out[n].y, w++; });
			v.push_back({ s.x * .87f / std::max(w, 1), s.y * .87f / std::max(w, 1) });
		}
		for (size_t k = 0; k < next.size(); k++) out[next[k]] = v[k];
		rim.swap(next);
	}
	l.flow.resize(out.size() * 2);
	for (size_t i = 0; i < out.size(); i++) l.flow[i * 2] = (int8_t)lroundf(out[i].x * 127), l.flow[i * 2 + 1] = (int8_t)lroundf(out[i].y * 127);
}

void make_land(MapData& m, int level)
{
	Land& l = m.land[level];
	l.sw = m.w * 8, l.sh = m.h * 8;
	std::vector<float> wet((size_t)l.sw * l.sh), rock(wet.size()), stream(wet.size(), -9.f); // the share of a cell's 4 x 4 pixels
	auto pixel = [&](uint16_t c, int x, int y) { return m.px[(size_t)((c & 0x3fff) - 1) * 1024 + (c & 0x8000 ? 31 - y : y) * 32 + (c & 0x4000 ? 31 - x : x)]; };
	auto road = [&](int x, int y) { // over a river it is a ford (it runs half a tile lower than its tile)
		if ((y -= 16) < 0) return false;
		const uint16_t c = m.cell[(((size_t)level * m.h + y / 32) * m.w + x / 32) * 4 + 2];
		return c && pixel(c, x & 31, y & 31) >> 24;
	};
	auto liquid = [](uint32_t p) { const int a = p >> 24; return a == LIQ_WATER || a == LIQ_MUD; }; // (lava is a glowing ground: with a bed, there is water beside it)
	for (int ty = 0; ty < m.h; ty++)
		for (int tx = 0; tx < m.w; tx++) {
			const uint16_t* c = &m.cell[(((size_t)level * m.h + ty) * m.w + tx) * 4];
			const bool sea = c[3] == T_WATER, stone = c[3] == T_ROCK;
			if (!sea && !stone && !c[1]) continue;
			for (int y = 0; y < 32; y++)
				for (int x = 0; x < 32; x++) {
					float& w = wet[(size_t)(ty * 8 + y / 4) * l.sw + tx * 8 + x / 4];
					if (c[1] && liquid(pixel(c[1], x, y)) && !road(tx * 32 + x, ty * 32 + y)) w += 1 / 16.f;
					else if (c[0] && sea && liquid(pixel(c[0], x, y))) w += 1 / 16.f;
					if (stone && c[0] && !(pixel(c[0], x, y) & 0xffffff)) rock[(size_t)(ty * 8 + y / 4) * l.sw + tx * 8 + x / 4] += 1 / 16.f;
				}
		}
	std::vector<float> in(wet.size()), out(wet.size());
	for (size_t i = 0; i < wet.size(); i++) in[i] = wet[i] >= .5f ? 1e12f : 0, out[i] = wet[i] >= .5f ? 0 : 1e12f;
	distances(in, l.sw, l.sh), distances(out, l.sw, l.sh);
	l.shore.resize(wet.size());
	for (size_t i = 0; i < wet.size(); i++) l.shore[i] = std::clamp(4 * (sqrtf(std::min(in[i], 1e6f)) - sqrtf(std::min(out[i], 1e6f)) + (wet[i] >= .5f ? -.5f : .5f)), -200.f, 200.f);
	blur(l.shore, l.sw, l.sh, 1);
	// A stream is hardly wider than a cell: what those steps leave of it is a dark line. So its pixels are looked at.
	auto drowned = [&](int x, int y) {
		if (x < 0 || y < 0 || x >= m.w * 32 || y >= m.h * 32) return false;
		const uint16_t* c = &m.cell[(((size_t)level * m.h + y / 32) * m.w + x / 32) * 4];
		return (c[1] && liquid(pixel(c[1], x & 31, y & 31)) && !road(x, y)) || (c[0] && c[3] == T_WATER && liquid(pixel(c[0], x & 31, y & 31)));
	};
	for (int i = 0; i < l.sw * l.sh; i++) {
		const int x = i % l.sw, y = i / l.sw;
		if (!m.cell[(((size_t)level * m.h + y / 8) * m.w + x / 8) * 4 + 1]) continue;
		float near_[2] = { 49, 49 }; // the nearest dry and the nearest wet pixel, squared
		for (int v = -6; v < 6; v++) for (int u = -6; u < 6; u++) { float& n = near_[drowned(x * 4 + 2 + u, y * 4 + 2 + v)]; n = std::min(n, (u + .5f) * (u + .5f) + (v + .5f) * (v + .5f)); }
		stream[i] = (near_[1] < near_[0] ? sqrtf(near_[0]) : 1 - sqrtf(near_[1])) * 1.6f + .8f; // (steeper: the narrowest arms are full of water too)
		l.shore[i] = std::max(l.shore[i], stream[i]);
	}
	std::vector<char> moves(wet.size());
	bool any = false;
	for (int i = 0; i < l.sw * l.sh; i++) {
		const uint16_t r = m.cell[(((size_t)level * m.h + i / l.sw / 8) * m.w + i % l.sw / 8) * 4 + 1];
		if (!r) continue;
		int n = 0;
		for (int k = 0; k < 16; k++) { const int a = pixel(r, i % l.sw % 8 * 4 + k % 4, i / l.sw % 8 * 4 + k / 4) >> 24; n += a == LIQ_WATER || a == LIQ_MUD || a == LIQ_LAVA; }
		moves[i] = n > 2, any |= n > 2;
	}
	if (any) make_flow(m, level, l, moves);
	blur(rock, l.sw, l.sh, 2), blur(rock, l.sw, l.sh, 1);
	// how hilly each kind of ground is
	static const float AMP[12] = { 9, 12, 9, 12, 4, 15, 8, 11, 0, 0, 24, 15 };
	std::vector<float> amp((size_t)m.w * m.h);
	for (size_t i = 0; i < amp.size(); i++) amp[i] = AMP[std::min<int>(m.cell[(i + (size_t)level * m.w * m.h) * 4 + 3], 11)];
	blur(amp, m.w, m.h, 1);
	l.w = m.w * 4 + 1, l.h = m.h * 4 + 1;
	l.z.resize((size_t)l.w * l.h);
	for (int j = 0; j < l.h; j++)
		for (int i = 0; i < l.w; i++) {
			const int sx = std::min(i * 2, l.sw - 1), sy = std::min(j * 2, l.sh - 1);
			const float d = l.shore[(size_t)sy * l.sw + sx], x = i * 8.f, y = j * 8.f;
			const float a = amp[(size_t)std::min(j / 4, m.h - 1) * m.w + std::min(i / 4, m.w - 1)];
			const float n = (noise(x / 230 + 7 * level, y / 230) - .5f) * 1.5f + (noise(x / 95, y / 95 + 31) - .5f) * .7f + (noise(x / 41 + 11, y / 41) - .5f) * .3f;
			float z = d < 0 ? a * n * smooth(6, 100, -d) - 4 * smooth(-9, 0, d) : -4 - std::min(d * .6f, 24.f);
			for (int k = 0; k < 25; k++) if (stream[(size_t)std::clamp(sy + k / 5 - 2, 0, l.sh - 1) * l.sw + std::clamp(sx + k % 5 - 2, 0, l.sw - 1)] > 0) z = std::min(z, -4.8f); // (its bed, or the ground between these points covers it)
			z += 44 * smooth(.25f, .95f, rock[(size_t)sy * l.sw + sx]);
			l.z[(size_t)j * l.w + i] = z;
		}
}

float land_height(const Land& l, float x, float y)
{
	if (l.z.empty()) return 0;
	x = std::clamp(x / 8, 0.f, l.w - 1.001f), y = std::clamp(y / 8, 0.f, l.h - 1.001f);
	const int i = (int)x, j = (int)y;
	const float u = x - i, v = y - j, *p = &l.z[(size_t)j * l.w + i];
	return (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[l.w] * (1 - u) + p[l.w + 1] * u) * v;
}

bool land_check() // (tests) a pond 4 tiles wide in a meadow: deep inside, even at its shore, dry outside
{
	MapData m;
	m.w = m.h = 12, m.n = 2, m.px.resize(2048, 0xff207020), m.cell.resize(144 * 4);
	std::fill(m.px.begin() + 1024, m.px.end(), LIQ_WATER << 24 | 0x803010u);
	for (int i = 0; i < 144; i++) { const bool w = i % 12 >= 4 && i % 12 < 8 && i / 12 >= 4 && i / 12 < 8; m.cell[i * 4] = w ? 2 : 1, m.cell[i * 4 + 3] = w ? T_WATER : T_GRASS; }
	make_land(m, 0);
	const Land& l = m.land[0];
	auto s = [&](int x, int y) { return l.shore[(size_t)(y / 4) * l.sw + x / 4]; };
	for (int i = 0; i < 1024; i++) m.px[1024 + i] = i % 32 >= 13 && i % 32 < 17 ? LIQ_WATER << 24 | 0x803010u : 0;
	for (int i = 0; i < 144; i++) m.cell[i * 4] = 1, m.cell[i * 4 + 1] = i % 12 == 5 ? 2 : 0, m.cell[i * 4 + 3] = T_GRASS;
	MapData brook = m;
	make_land(brook, 0);
	const Land& r = brook.land[0];
	for (int y = 40; y < 340; y += 7) if (std::max(r.shore[(size_t)(y / 4) * r.sw + 43], r.shore[(size_t)(y / 4) * r.sw + 44]) < 1 || land_height(r, 175, (float)y) > -4.5f || r.shore[(size_t)(y / 4) * r.sw + 46] > -1) return false;
	if (r.flow[(200 / 4 * r.sw + 43) * 2 + 1] < 100) return false; // (no sea: it runs south)
	for (int x = 0; x < 12; x++) brook.cell[x * 4 + 1] = 0, brook.cell[x * 4 + 3] = T_WATER; // now there is one in the north
	brook.land[0] = {}, make_land(brook, 0);
	for (int y = 40; y < 370; y += 7) if (r.flow[((size_t)(y / 4) * r.sw + 43) * 2 + 1] > -100) return false;
	for (int i = 4; i < 7; i++) brook.cell[(12 + i) * 4 + 3] = T_WATER, brook.cell[(12 + i) * 4 + 1] = brook.cell[(24 + i) * 4 + 1] = 2; // a delta there: it has no loose end, the brook has one in the south
	brook.land[0] = {}, make_land(brook, 0);
	if (r.flow[((size_t)(300 / 4) * r.sw + 43) * 2 + 1] > -100) return false;
	for (int i = 1024; i < 2048; i++) m.px.push_back(0xff808080); // a road across it: a ford, and it still runs south below that
	brook = m, brook.n = 3, brook.cell[(5 * 12 + 5) * 4 + 2] = 3, make_land(brook, 0);
	if (r.shore[(size_t)(190 / 4) * r.sw + 43] > -1 || std::max(r.shore[(size_t)(164 / 4) * r.sw + 43], r.shore[(size_t)(164 / 4) * r.sw + 44]) < 1 || r.flow[((size_t)(100 / 4) * r.sw + 43) * 2 + 1] < 100) return false;
	return fabsf(s(192, 192) - 64) < 5 && fabsf(s(128, 192)) < 5 && fabsf(s(32, 192) + 96) < 6 && land_height(l, 192, 192) < -20 && land_height(l, 30, 30) > -12;
}
