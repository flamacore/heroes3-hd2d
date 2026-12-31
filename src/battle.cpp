// Battles in 3D. The game's own drawing of a battle runs as always, but what it puts on the screen inside the battlefield
// is caught where the sprites are drawn: each becomes a thing that stands on the field (as pictures of the map do, record.cpp),
// the field gets the key colour, and the interface around it moves to the edges of the window. Around the field: our own land
// from the picture's own ground, with the game's trees and mountains on it.
// The battle's coordinates: its picture's pixels, 800 x 556, the ground seen from straight above. h3hota.exe as in record.cpp.
#include "scene.h"
#include "config.h"
#include "era_hd.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

#define CM at<char*>(0x699420)
static const char* castle(const char* cm) { return *(int*)(cm + 0x132f4) > 0 ? *(char**)(cm + 0x53c8) : nullptr; } // the town whose walls stand here; one without a fort is fought for on open ground
#define WM at<char*>(0x6992d0)
#define SCREEN at<char*>(at<uint32_t>(0x6992d0) + 0x40)

bool g_battle_shown;
static bool s_ok;              // all hooks are in place
static int s_x0, s_y0;         // the field on the game's screen
static bool s_on;              // inside the game's drawing of the whole field
static bool s_dirty;
static bool s_gone;           // the battle is over: the game has freed the field's pictures, but its window is still open and the pointers stay
static std::vector<Spr> s_rec, s_after, s_rays; // of the last whole drawing; drawn over it since (missiles, spells); pixels from who knows where
static std::vector<Label> s_labels;
static std::shared_ptr<MapData> s_arena;
enum { K_FLAT, K_STAND, K_THING, K_SOFT };
constexpr int OX = 1392, OY = 1500; // the field's place in our land of 112 x 80 tiles

static char* dialog() { char* c = CM; return c ? *(char**)(c + 0x132fc) : nullptr; }
bool battle_ready() { return s_ok; }
bool battle_on()
{
	if (!s_ok || !cfg.on || !g_atlas_layers || !cfg.battle || !WM) return false;
	const char* d = dialog();
	if (d) for (const char* p = *(char**)(WM + 0x50); p; p = *(char**)(p + 8)) if (p == d) return true;
	return false;
}
static bool on_top() { return *(char**)(WM + 0x54) == dialog(); }
typedef void(__thiscall* window_t)(char*, int, int, int);
static window_t o_window;
static int s_window; // inside a window that draws itself (one that opens does it before it's on the game's list)
static void __fastcall h_window(char* d, int, int show, int from, int to)
{
	const int other = d != dialog();
	s_window += other;
	o_window(d, show, from, to);
	s_window -= other;
}
static bool ours() { return battle_on() && !s_window && (s_on || on_top()); } // what is drawn now belongs on the field
static bool to_field(const void* buf, int x, int y, int w, int h) { return buf == *(void**)(SCREEN + 0x30) && x < s_x0 + PAINT_W && x + w > s_x0 && y < s_y0 + PAINT_H && y + h > s_y0; }

// ---------------------------------------------------------------- pictures and how deep they are
struct Pic { Img i; int x, y, below, shape, gen; }; // its place in the canvas it was cut from; what the whole picture has under it
static std::unordered_map<uint64_t, Pic> s_pics;

static int depth_of(const std::vector<uint8_t>& m, int w, int h, int below, int foot, int kind) // m: solid pixels from the top; foot: over the lower edge
{
	Shape s;
	const int H = h + below;
	s.w = w, s.h = H, s.foot = (uint16_t)std::max(foot, 0);
	const float cw = w / (float)SHAPE, ch = H / (float)SHAPE;
	auto solid = [&](int x, int u) { return u >= below && u < H && m[(size_t)(H - 1 - u) * w + x]; };
	auto put = [&](int i, int j, float front, float back, float from) {
		uint8_t* d = s.d[j * SHAPE + i];
		d[0] = (uint8_t)std::clamp(front + .5f, 0.f, 255.f), d[1] = (uint8_t)std::clamp(back + .5f, 0.f, 255.f), d[2] = (uint8_t)std::clamp(from + .5f, 0.f, 255.f);
	};
	if (kind == K_FLAT || kind == K_SOFT) {
		for (int j = 0; j < SHAPE; j++) for (int i = 0; i < SHAPE; i++) {
			const float u = (j + .5f) * ch, f = kind == K_FLAT ? u : std::min(u, (float)foot);
			put(i, j, f, f, kind == K_FLAT ? u : (float)foot);
		}
	} else if (kind == K_STAND) { // a body: thicker the farther from its outline
		static float d[SHAPE + 2][SHAPE + 2], t[SHAPE][SHAPE];
		for (auto& r : d) for (float& v : r) v = 0;
		for (int j = 0; j < SHAPE; j++) for (int i = 0; i < SHAPE; i++) {
			const int x = std::min(int((i + .5f) * cw), w - 1), u = std::min(int((j + .5f) * ch), H - 1);
			d[j + 1][i + 1] = solid(x, u) ? 1e6f : 0;
		}
		const float dg = sqrtf(cw * cw + ch * ch);
		for (int j = 1; j <= SHAPE; j++) for (int i = 1; i <= SHAPE; i++) d[j][i] = std::min({ d[j][i], d[j][i - 1] + cw, d[j - 1][i] + ch, d[j - 1][i - 1] + dg, d[j - 1][i + 1] + dg });
		for (int j = SHAPE; j > 0; j--) for (int i = SHAPE; i > 0; i--) d[j][i] = std::min({ d[j][i], d[j][i + 1] + cw, d[j + 1][i] + ch, d[j + 1][i + 1] + dg, d[j + 1][i - 1] + dg });
		const float R = std::clamp(std::min(w, h) * .3f, 8.f, 26.f), most = R * .62f;
		for (int j = 0; j < SHAPE; j++) for (int i = 0; i < SHAPE; i++) { const float q = 1 - std::min(d[j + 1][i + 1] / R, 1.f); t[j][i] = most * sqrtf(1 - q * q); }
		for (int j = 0; j < SHAPE; j++) for (int i = 0; i < SHAPE; i++) {
			float sum = 0, n = 0;
			for (int b = std::max(j - 1, 0); b <= std::min(j + 1, SHAPE - 1); b++) for (int a = std::max(i - 1, 0); a <= std::min(i + 1, SHAPE - 1); a++) sum += t[b][a], n++;
			const float u = (j + .5f) * ch, k = sum / n * std::clamp((u - foot) / 12, 0.f, 1.f);
			if (u < foot) put(i, j, u, u, (float)foot);
			else put(i, j, foot - k, foot + k, (float)foot);
		}
	} else { // what the game paints with its foot along its lower outline: rocks, stumps, walls
		float base[SHAPE], b[SHAPE];
		bool any[SHAPE];
		int lowest = H;
		for (int i = 0; i < SHAPE; i++) {
			const int x0 = i * w / SHAPE, x1 = std::max(x0 + 1, (i + 1) * w / SHAPE);
			int low = H;
			for (int x = x0; x < x1; x++) for (int u = below; u < low; u++) if (solid(x, u)) low = u;
			any[i] = low < H, base[i] = (float)low, lowest = std::min(lowest, low);
		}
		const float deep = std::clamp(h * .38f, 6.f, 44.f), most = lowest + std::max(h * .4f, 12.f);
		for (int i = 0; i < SHAPE; i++) if (any[i] && base[i] > most) any[i] = false; // hangs over
		for (int i = 0; i < SHAPE; i++) {
			int l = i, r = i;
			while (l >= 0 && !any[l]) l--;
			while (r < SHAPE && !any[r]) r++;
			b[i] = l < 0 && r >= SHAPE ? (float)lowest : l < 0 ? base[r] : r >= SHAPE ? base[l] : l == r ? base[i] : base[l] + (base[r] - base[l]) * (i - l) / (r - l);
		}
		for (int i = 0; i < SHAPE; i++) base[i] = (b[std::max(i - 1, 0)] + 2 * b[i] + b[std::min(i + 1, SHAPE - 1)]) / 4;
		for (int j = 0; j < SHAPE; j++) for (int i = 0; i < SHAPE; i++) {
			const float u = (j + .5f) * ch, lean = deep * .5f, up = std::clamp((u - base[i]) / std::max(H - base[i], 1.f), 0.f, 1.f);
			const float f = u < base[i] ? u : base[i] + lean * up;
			put(i, j, f, u < base[i] ? u : base[i] + deep - (deep - lean) * up, base[i]);
		}
	}
	return shape_add(s);
}

// What draw puts into w x h pixels, cut from a canvas at cx, cy: over black and over white, which tells how solid it is.
// It is drawn anew each time and found again by its look: the game changes palettes for its effects. foot: the canvas row that touches the ground
template <class F> static const Pic* picture(int cx, int cy, int w, int h, int kind, int foot, F draw, EraFrame art = {})
{
	if (w < 1 || h < 1 || w > 1200 || h > 1000) return nullptr;
	static std::vector<uint32_t> b, o, out;
	static std::vector<uint8_t> solid;
	b.assign((size_t)w * h, 0);
	draw(b.data(), w, h);
	uint64_t k = ((uint64_t)w << 40 | (uint64_t)h << 20 | (uint64_t)kind << 60) + (uint32_t)(foot * 4096 + cy) * 7919ull + cx;
	for (size_t i = 0; i < b.size(); i += 2) k = (k ^ b[i] ^ (uint64_t)(i + 1 < b.size() ? b[i + 1] : 0) << 32) * 0x9e3779b97f4a7c15ull, k ^= k >> 29;
	if (auto it = s_pics.find(k); it != s_pics.end() && it->second.gen == g_atlas_gen && (it->second.shape < 0 || shape_live(it->second.shape))) return it->second.i.w ? &it->second : nullptr;
	o.assign((size_t)w * h, 0xffffff);
	draw(o.data(), w, h);
	int x0 = w, y0 = h, x1 = -1, y1 = -1;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			uint32_t& p = b[(size_t)y * w + x];
			const int a = 255 - std::clamp((int)(o[(size_t)y * w + x] >> 8 & 255) - (int)(p >> 8 & 255), 0, 255);
			if (kind == K_SOFT ? a < 8 : a < 150) { p = 0; continue; } // (a shadow is half see-through; ours are real)
			auto c = [&](int s) { return kind == K_SOFT ? (p >> s & 255) : std::min<uint32_t>((p >> s & 255) * 255 / a, 255); };
			p = c(16) | c(8) << 8 | c(0) << 16 | (uint32_t)(kind == K_SOFT ? a : 255) << 24;
			x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
		}
	art.paint(b.data(), cx, cy, w, h, w);
	Pic p = { {}, 0, 0, 0, -1, g_atlas_gen };
	if (x1 >= 0) {
		const int P = 3, W = x1 - x0 + 1 + 2 * P, H = y1 - y0 + 1 + 2 * P; // (room for an outline)
		out.assign((size_t)W * H, 0), solid.assign((size_t)W * H, 0);
		for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) if (const uint32_t c = b[(size_t)y * w + x]) out[(size_t)(y - y0 + P) * W + x - x0 + P] = c, solid[(size_t)(y - y0 + P) * W + x - x0 + P] = c >> 24 > 127;
		p.i = atlas_add(out.data(), W, H), p.gen = g_atlas_gen, p.x = cx + x0 - P, p.y = cy + y0 - P;
		const int bottom = kind == K_STAND || kind == K_SOFT ? std::max(p.y + H, foot + 28) : p.y + H;
		p.below = bottom - (p.y + H);
		p.shape = depth_of(solid, W, H, p.below, bottom - foot, kind);
	}
	Pic& q = s_pics[k] = p;
	return q.i.w ? &q : nullptr;
}

// ---------------------------------------------------------------- what the game draws
static char* s_stack;          // it draws this creature
static int s_sx, s_sy;         // there
static bool s_heroes;          // the heroes are done: what lies flat came before them
static struct { int x0, y0, x1, y1; } s_shot; // a missile's way, from foot to foot
static bool s_missile;
static int s_spell = -1;       // the row a spell stands on

static Spr sprite(const Pic* p, int left, int top, int canvas_w, bool mirror, int foot, float ax, int fx, uint32_t uid, int type, uint32_t line, bool turn) // left, top: where the canvas is on the field
{
	Spr s = {};
	s.x = OX + left + (mirror ? canvas_w - p->x - p->i.w : p->x), s.y = OY + top + p->y + p->i.h + p->below;
	s.u = p->i.u, s.v = p->i.v, s.w = p->i.w, s.h = p->i.h, s.layer = p->i.layer, s.ox = 0, s.oy = (int16_t)p->below;
	s.fx = (uint8_t)(fx | (mirror ? 128 : 0)), s.shape = (uint16_t)shape_slot(p->shape), s.type = (uint16_t)type, s.uid = uid;
	s.ex = p->i.ex, s.ey = p->i.ey + p->below, s.emit = p->i.emit, s.glow = p->i.glow;
	s.ax = ax > -1e8f ? OX + ax : s.x + s.w / 2.f, s.ay = (float)(OY + top + foot), s.scale = 1, s.line = line, s.turn = turn;
	return s;
}
template <class... A> static void add(const Pic* p, A... a) { if (p) (s_on ? s_rec : s_after).push_back(sprite(p, a...)), s_dirty = true; }

struct FrameHead { void* vt; char name[12]; uint32_t _[3]; int32_t bytes, _1, packing, W, H, w, h, x, y; };
struct DefHead { void* vt; char name[12]; uint32_t _[3]; struct { int32_t n, room; FrameHead** f; }** group; void *pal16, *pal24; int32_t groups; int32_t* have; int32_t w, h; };
typedef void(__thiscall* def_t)(DefHead*, int, int, int, int, int, int, void*, int, int, int, int, int, int, int);
static def_t o_def[3]; // 0: 47b610 missiles; 1: 47b680 creatures, obstacles, heroes; 2: 47ba90 spells
static const char* obstacle(const DefHead* d) // what the game knows of the obstacles on this field
{
	const char *p = *(char**)(CM + 0x13d5c), *e = *(char**)(CM + 0x13d60);
	if (p && p < e && e - p < 0x18 * 200) for (; p < e; p += 0x18) if (*(void**)p == d) return *(char**)(p + 4);
	return nullptr;
}
static bool flat_obstacle(const DefHead* d) { const char* o = obstacle(d); return o ? o[7] & 1 : s_on && !s_heroes; }
static int feet(DefHead* d) // the canvas row its feet stand on: the lowest it has while it just stands, if that's about where the ground is
{
	static std::unordered_map<std::string, int> known;
	const auto it = known.find(std::string(d->name, strnlen(d->name, 12)));
	if (it != known.end()) return it->second;
	int r = 263;
	const int g = d->groups > 2 && d->have[2] ? 2 : 0;
	if (d->groups > g && d->have[g] && d->group[g]->n > 0) {
		const FrameHead* q = d->group[g]->f[0];
		if (q->x >= 0 && q->y >= 0 && q->w > 0 && q->h > 0 && q->x + q->w <= d->w && q->y + q->h <= d->h) {
			std::vector<uint32_t> b((size_t)q->w * q->h), o(b.size(), 0xffffff);
			for (auto* p : { &b, &o }) o_def[1](d, g, 0, q->x, q->y, q->w, q->h, p->data(), 0, 0, q->w, q->h, q->w * 4, 0, 0);
			int y = q->h - 1, n = 0;
			for (; y >= 0 && n < 3; y--) { n = 0; for (int x = 0; x < q->w; x++) n += (int)(o[(size_t)y * q->w + x] >> 8 & 255) - (int)(b[(size_t)y * q->w + x] >> 8 & 255) < 100; }
			if (const int low = q->y + y; low > 263 - 24 && low < 263 + 20) r = low;
		}
	}
	return known[std::string(d->name, strnlen(d->name, 12))] = r;
}
static void label_of(const char* st, float x, float y) // the number at a creature, where the game has it: in the free hex before it
{
	const uint32_t f = *(uint32_t*)(st + 0x84);
	const int state = *(int*)(st + 0x3c), hex = *(int*)(st + 0x38), dir = *(int*)(st + 0x44) ? 1 : -1, wide = f & 1;
	if (f >> 21 & 1 || f >> 6 & 1 || st[0x30] || (state != 1 && state != 2) || (uint32_t)hex >= 187 || *(int*)(st + 0x4c) <= 0) return;
	const int next = hex + dir * (1 + wide);
	const char* h = CM + 0x1c4 + std::clamp(next, 0, 186) * 0x70;
	const bool room = next % 17 != 0 && next % 17 != 16 && h[0x18] < 0 && !(h[0x10] & 2);
	const float dx = (float)((wide ? 44 : 0) + (room ? 36 + *(int*)(st + 0x14c) : 2));
	Label l = { x + dir * dx, y + 1, 0, *(int*)(st + 0x50), 0x9a2f5a };
	if (l.n == -1) l.n = *(int*)(st + 0x4c);
	l.hp = std::clamp(1 - *(int*)(st + 0x58) / (float)std::max(*(int*)(st + 0xc0), 1), 0.f, 1.f);
	if (*(int*)(st + 0x194)) { // under spells: good ones green, bad ones red, both yellow
		int good = 0, all = 0;
		const int* kind = at<int*>(0x687fa8);
		for (int i = 0; i < 0x51; i++) if (*(int*)(st + 0x198 + i * 4)) good += kind[i * 0x22], all += abs(kind[i * 0x22]);
		const float q = all ? good / (float)all : 0;
		l.col = q > .3f ? 0x2c8a2c : q < -.3f ? 0x2c2cb0 : 0x209098;
	}
	s_labels.push_back(l);
}
static void draw_def(int which, DefHead* d, int g, int f, int sx, int sy, int w, int h, void* buf, int x, int y, int W, int H, int pitch, int mirror, int last)
{
	const def_t orig = o_def[which];
	const int gx = x, gy = y;
	if (which == 2 && battle_on() && buf == *(void**)(SCREEN + 0x30)) x += s_x0, y += s_y0; // (these come from the field's corner: HD Mod moves them inside)
	const bool portrait = which == 1 && d->w == 450 && !s_on && !s_stack; // (in a window that opens)
	if (!to_field(buf, x, y, w, h) || !ours() || portrait) { orig(d, g, f, sx, sy, w, h, buf, gx, gy, W, H, pitch, mirror, last); return; }
	if (g < 0 || g >= d->groups || !d->have[g] || f < 0 || f >= d->group[g]->n) return;
	mirror &= 255;
	const FrameHead* q = d->group[g]->f[f];
	int fx = q->x, fy = q->y, fw = q->w, fh = q->h; // the part of the canvas it has
	if (fx < 0 || fy < 0 || fw < 1 || fh < 1 || fx + fw > d->w || fy + fh > d->h) fx = fy = 0, fw = d->w, fh = d->h;
	const int left = x - sx - s_x0, top = y - sy - s_y0;
	const bool creature = d->w == 450 && d->h == 400, hero = d->w == 150 && d->h == 175, banner = !_strnicmp(d->name, "cmflag", 6);
	const bool body = which == 1 || (which == 0 && obstacle(d)); // (HotA draws the obstacles like creatures, the game itself like missiles)
	int kind = body ? K_THING : K_SOFT, foot = d->h, bits = 0, type = 0;
	float ax = -1e9f;
	uint32_t uid = 0, line = 0;
	if (creature && body) {
		foot = feet(d), kind = K_STAND, ax = left + (mirror ? 450.f - 196 : 196.f);
		if (s_stack) {
			const int i = (int)(s_stack - (CM + 0x54cc)) / 0x548;
			uid = 0x30000 + i * 8;
			if (*(int*)(s_stack + 0x4c) <= 0 && g == 5 && f == d->group[g]->n - 1) kind = K_FLAT, bits = FX_FLAT; // a body on the ground
			if (last) line = *(char**)(CM + 0x132c8) == s_stack ? 0xff40e8ff : 0xffffe080;
		} else uid = 0x31000 + left * 8; // someone in a tower
	} else if (body && (hero || banner)) {
		foot = 127 - top, kind = K_STAND, ax = left < 300 ? 32.f : 768.f, uid = (left < 300 ? 0x32000 : 0x32010) + banner, type = hero ? 1 : 0, s_heroes = true;
	} else if (body) {
		uid = 0x36000 + (uint32_t)(left * 7919 + top * 31) % 0x9000;
		if (flat_obstacle(d)) kind = K_FLAT, bits = FX_FLAT;
	}
	else if (!body) {
		bits = FX_SOFT | FX_GLOW;
		if (s_stack) foot = s_sy - 4 - top, ax = (float)s_sx, uid = 0x33000 + (int)(s_stack - (CM + 0x54cc)) / 0x548 * 8;
		else if (s_missile) {
			const float cx = left + d->w / 2.f, k = s_shot.x1 == s_shot.x0 ? 1 : std::clamp((cx - s_shot.x0) / (s_shot.x1 - s_shot.x0), 0.f, 1.f);
			foot = (int)(s_shot.y0 + (s_shot.y1 - s_shot.y0) * k) - top, uid = 0x34000, bits = FX_SOFT;
		} else foot = (s_spell >= 0 ? s_spell : std::min(top + d->h - 10, PAINT_H)) - top;
	}
	static std::unordered_map<std::string, int> seen;
	if (g_test && !seen[std::string(d->name, 12) + (char)('0' + which)]++) logf("battle: %.12s %d %d (%dx%d) at %d,%d%s: by %d, kind %d, last %x, %d,%d in %dx%d %d, %p from %p", d->name, g, f, d->w, d->h, left, top, mirror ? " mirrored" : "", which, kind, last, x, y, W, H, pitch, buf, *(void**)(SCREEN + 0x30));
	const Pic* p = picture(fx, fy, fw, fh, kind, foot, [&](uint32_t* o, int ow, int oh) {
		const uint32_t under = *o;
		(which == 2 ? o_def[0] : orig)(d, g, f, fx, fy, fw, fh, o, 0, 0, ow, oh, ow * 4, 0, which == 1 ? 0 : which == 2 ? 1 : last); // (HD Mod's spells draw nowhere but on the screen)
		if (which == 2 && last & 255) for (int i = 0; i < ow * oh; i++) o[i] = (o[i] >> 1 & 0x7f7f7f) + (under >> 1 & 0x7f7f7f);
	}, {d->name, g, f, d->w, d->h, creature});
	if (p && (kind == K_THING || kind == K_FLAT) && !creature) foot = p->y + p->i.h - 3 - (kind == K_THING ? 9 : 0);
	if (p && (creature || kind == K_THING) && p->i.emit > p->i.w * p->i.h * .10f) bits |= FX_GLOW; // made of fire
	if (s_on && s_stack && creature && which == 1) label_of(s_stack, ax, (float)(top + foot));
	const bool shooter = creature && which == 1 && !s_stack;
	add(p, left, top, d->w, mirror != 0, foot, ax, bits, uid, type, line, kind == K_STAND || kind == K_SOFT || (kind == K_THING && p && p->i.w < 140));
	if (p && uid && d->group[g]->n > 1 && !(bits & FX_FLAT)) {
		Spr& s = (s_on ? s_rec : s_after).back();
		s.creature_def = (uint32_t)(uintptr_t)d;
		s.group = (uint16_t)g, s.frame = (uint16_t)f, s.frame_count = (uint16_t)d->group[g]->n;
	}
	if (shooter && p) { // up on it
		static const float TOWER[3][3] = { { 600, 108, 118 }, { 806, 330, 176 }, { 640, 566, 118 } };
		Spr& s = (s_on ? s_rec : s_after).back();
		const float *t = TOWER[top + foot < 120 ? 0 : top + foot > 420 ? 2 : 1], dx = OX + t[0] - s.ax, dy = OY + t[1] - s.ay;
		s.x += dx, s.ax += dx, s.y += dy, s.ay += dy, s.turn = 1 + t[2];
	}
}
static void __fastcall h_def0(DefHead* d, int, int a, int b, int c, int e, int f, int g, void* h, int i, int j, int k, int l, int m, int n, int o) { draw_def(0, d, a, b, c, e, f, g, h, i, j, k, l, m, n, o); }
static void __fastcall h_def1(DefHead* d, int, int a, int b, int c, int e, int f, int g, void* h, int i, int j, int k, int l, int m, int n, int o) { draw_def(1, d, a, b, c, e, f, g, h, i, j, k, l, m, n, o); }
static void __fastcall h_def2(DefHead* d, int, int a, int b, int c, int e, int f, int g, void* h, int i, int j, int k, int l, int m, int n, int o) { draw_def(2, d, a, b, c, e, f, g, h, i, j, k, l, m, n, o); }

struct Moved { int x, y, w, h, X, Y; std::vector<uint32_t> px, sign, was, mid; double t = 0; }; // a part of the interface: where the game has it, where we show it, its last picture; how to tell that it is still there; and pictures from a moment ago: a window is drawn before it is in the list
static std::vector<Moved> s_moved; // the first: the bar below the field

typedef void(__thiscall* pcx_t)(char*, int, int, int, int, void*, int, int, int, int, int, int);
static pcx_t o_pcx8, o_pcx16;
static bool readable(const char* a, const char* e)
{
	MEMORY_BASIC_INFORMATION m;
	return VirtualQuery(a, &m, sizeof(m)) && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && e <= (char*)m.BaseAddress + m.RegionSize;
}
// Some plugins draw a picture wider than it is: a dialog's marble, 640 from 256 pixels. Its lines run on into the next ones, which looks right, but the last ones run past
// its end, and the game crashes if no memory follows (ERA: Knightmare Kingdoms' Skirmish, at the start of a game). Then those go on at its top.
static void pcx8(char* p, int sx, int sy, int w, int h, void* buf, int x, int y, int W, int H, int pitch, int key)
{
	const int ph = *(int*)(p + 0x28), scan = *(int*)(p + 0x2c), size = scan * ph;
	const char* px = *(char**)(p + 0x30);
	int n = h; // lines as they are
	if (w > 0 && h > 0 && sx >= 0 && sy >= 0 && scan > 0 && ph > 0 && (sy + h - 1) * scan + sx + w > size && !readable(px + size - 1, px + (sy + h - 1) * scan + sx + w))
		n = size < sx + w ? 0 : std::clamp((size - sx - w) / scan + 1 - sy, 0, h);
	o_pcx8(p, sx, sy, w, n, buf, x, y, W, H, pitch, key);
	for (int j = n; j < h; j++)
		for (int i = 0, m; i < w; i += m) {
			const int at = (sy + j) * scan + sx + i;
			m = std::min(w - i, scan - at % scan);
			o_pcx8(p, at % scan, at / scan % ph, m, 1, buf, x + i, y + j, W, H, pitch, key);
		}
}
// The panels of HD Mod and of ERA's plugins beside the field: heroes, spells, the turns to come. Some are drawn in pieces, one below the other, and a frame around them
static void panel(int x, int y, int w, int h, const void* buf, int W, int H, int pitch, bool gone = false) // gone: what was under one comes back
{
	if (buf != *(void**)(SCREEN + 0x30) || w < 50 || w > 100 || h < 60 || !battle_on() || (x + w > s_x0 && x < s_x0 + PAINT_W) || x < 0 || y < 0 || x + w > W || y + h > H) return;
	if (gone) {
		for (size_t i = 1; i < s_moved.size();) {
			Moved& m = s_moved[i];
			const int end = m.y + m.h;
			if (x > m.x || x + w < m.x + m.w || y >= end || y + h < end) i++;
			else if (y > m.y) m.h = y - m.y, m.px.resize((size_t)m.w * m.h), i++; // (a creature's, right below its hero's)
			else s_moved.erase(s_moved.begin() + i);
		}
		return;
	}
	std::vector<uint32_t> sign;
	for (int i = 0; i < w; i += 5) sign.push_back(((uint32_t*)((char*)buf + (y + 1) * pitch))[x + i] & 0xffffff);
	Moved p = { x, y, w, h, 0, 0 };
	for (size_t i = 0; i < s_moved.size();) {
		Moved& m = s_moved[i];
		if (x >= m.x && y >= m.y && x + w <= m.x + m.w && y + h <= m.y + m.h) { // a part of one we have
			if (y == m.y && w == m.w) m.sign = sign;
			return;
		}
		if ((m.x == p.x && m.w == p.w && m.y <= p.y + p.h && p.y <= m.y + m.h) || (m.x >= p.x && m.y >= p.y && m.x + m.w <= p.x + p.w && m.y + m.h <= p.y + p.h)) {
			const int end = std::max(p.y + p.h, m.y + m.h);
			if (m.y < p.y) p.y = m.y, sign = m.sign;
			p.h = end - p.y, s_moved.erase(s_moved.begin() + i), i = 0;
		} else i++;
	}
	p.sign = sign, p.px.assign((size_t)p.w * p.h, 0), s_moved.push_back(p);
}
static void __fastcall h_pcx8(char* p, int, int sx, int sy, int w, int h, void* buf, int x, int y, int W, int H, int pitch, int key)
{
	if (to_field(buf, x, y, w, h) && ours() && s_on) { // pieces of a town: ours stands there (nature.cpp)
		if (castle(CM)) return;
		const Pic* q = picture(0, 0, w, h, K_THING, h, [&](uint32_t* o, int ow, int oh) { o_pcx8(p, sx, sy, w, h, o, 0, 0, ow, oh, ow * 4, key); });
		if (q) add(q, x - s_x0, y - s_y0, w, false, q->y + q->i.h - 3 - 12, -1e9f, 0, 0, 2, 0, false);
		return;
	}
	pcx8(p, sx, sy, w, h, buf, x, y, W, H, pitch, key);
	panel(x, y, w, h, buf, W, H, pitch);
}
static void __fastcall h_pcx16(char* p, int, int sx, int sy, int w, int h, void* buf, int x, int y, int W, int H, int pitch, int key)
{
	if (tag_blit(p, sx, sy, w, h, buf, x, y)) return;
	if (w < 1 || h < 1 || !to_field(buf, x, y, w, h) || !ours()) { o_pcx16(p, sx, sy, w, h, buf, x, y, W, H, pitch, key), panel(x, y, w, h, buf, W, H, pitch, !p[4]); return; } // (panels have names)
	// the field itself, or what was under something that moves on
	for (int j = std::max(y, s_y0); j < std::min({ y + h, s_y0 + PAINT_H, H }); j++) {
		uint32_t* r = (uint32_t*)((char*)buf + j * pitch);
		std::fill(r + std::max(x, s_x0), r + std::max(std::min({ x + w, s_x0 + PAINT_W, W }), std::max(x, s_x0)), KEY);
	}
	if (!s_on) s_after.clear(), s_dirty = true;
}

typedef int(__thiscall* own_t)(char*, char*, int, int);
static own_t o_label;
static int __fastcall h_label(char* cm, int, char* pcx, int x, int y) // the number at a creature; also a whole piece of a town
{
	const int w = *(int*)(pcx + 0x24), h = *(int*)(pcx + 0x28);
	if (!s_stack || !ours() || w > 48 || h > 20) return o_label(cm, pcx, x, y);
	return 0; // (then it writes no number; ours: label_of)
}
typedef void(__thiscall* stack_t_)(char*, int, int, int);
static stack_t_ o_stack;
static void __fastcall h_stack(char* st, int, int x, int y, int p)
{
	char* was = s_stack;
	s_stack = st, s_sx = x, s_sy = y;
	o_stack(st, x, y, p);
	s_stack = was;
}
typedef void(__thiscall* shoot_t)(char*, char*);
static shoot_t o_shoot;
static void __fastcall h_shoot(char* st, int, char* to)
{
	auto foot = [](const char* s, int& x, int& y) { const char* h = CM + 0x1c4 + *(int*)(s + 0x38) * 0x70; x = *(short*)h, y = *(short*)(h + 2) - 4; };
	if (battle_on() && to && *(uint32_t*)(st + 0x38) < 187 && *(uint32_t*)(to + 0x38) < 187) foot(st, s_shot.x0, s_shot.y0), foot(to, s_shot.x1, s_shot.y1), s_missile = true;
	o_shoot(st, to);
	s_missile = false;
}
typedef void(__thiscall* spell_t)(char*, int, int, int, int);
static spell_t o_spell;
static void __fastcall h_spell(char* cm, int, int what, int hex, int ms, int more)
{
	if ((uint32_t)hex < 187) s_spell = *(short*)(cm + 0x1c4 + hex * 0x70 + 2);
	o_spell(cm, what, hex, ms, more);
	s_spell = -1;
}

static int(__thiscall* o_over)(char*);
static int __fastcall h_over(char* cm) { s_gone = true; return o_over(cm); }
typedef void(__thiscall* redraw_t)(char*, int, int, int, int, int, int);
static redraw_t o_redraw;

// The reach of the creature under the mouse (Shift, Ctrl or HD Mod's HighlightOnHover): HD Mod asks the game for it while it
// paints the field, once as it is and once as if nobody stood in the way, shades the game's picture with it and puts everything
// back. So we listen where the game has found it, at the end of 0x493350's loop.
static uint8_t s_reach[187]; // 8 can be reached, 16 if nobody stood in the way, 32 by the other side's creature
static bool s_shading;
static int s_asked;
static void __cdecl reach_of(const char* st)
{
	const char* cm = CM;
	const int side = *(int*)(cm + 0x132b8), n = *(int*)(cm + 0x132bc);
	if (!s_shading || st == cm + 0x54cc + (side * 21 + n) * 0x548) return; // (whose turn it is: cm + 0x4c)
	const uint8_t bit = (s_asked++ ? 16 : 8) | (*(int*)(st + 0xf4) != side ? 32 : 0);
	for (int i = 0; i < 187; i++) if (cm[0x107 + i]) s_reach[i] |= bit;
}
static __declspec(naked) void h_reach()
{
	__asm {
		cmp eax, 0bbh
		jl more
		pushad
		push esi
		call reach_of
		add esp, 4
		popad
		cmp eax, 0bbh
	more:
		push 493491h
		ret
	}
}
typedef int(__thiscall* shade_t)(char*, int, int);
static shade_t o_shade;
static int __fastcall h_shade(char* cm, int, int all, int again)
{
	memset(s_reach, 0, sizeof s_reach), s_asked = 0, s_shading = true;
	const int r = o_shade(cm, all, again);
	s_shading = false;
	return r;
}
static void origin() { const char* d = dialog(); s_x0 = *(int*)(d + 0x18), s_y0 = *(int*)(d + 0x1c); }
static void __fastcall h_redraw(char* cm, int, int show, int measure, int changed, int ms, int ground, int wait)
{
	s_gone = false;
	if (!battle_on()) { o_redraw(cm, show, measure, changed, ms, ground, wait); return; }
	origin();
	int* clip = &at<int>(0x694f68);
	const int was[4] = { clip[0], clip[1], clip[2], clip[3] };
	clip[0] = clip[1] = 0, clip[2] = PAINT_W - 1, clip[3] = PAINT_H - 1;
	s_rec.clear(), s_after.clear(), s_labels.clear(), s_heroes = false;
	s_on = s_dirty = true;
	int& part = *(int*)(cm + 0x13d30);
	const int p = part;
	part = 0;
	o_redraw(cm, show, 0, 0, ms, 1, wait); // all of it, each time
	part = p;
	s_on = false;
	std::copy(was, was + 4, clip);
}

// ---------------------------------------------------------------- the battlefield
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

struct Kit { // a battlefield's surroundings, by T_..
	const char *tall, *low; // what grows there: Oak, Pine, Dead, Willow, pAlm, Bush, Rock, Spike, Cactus, crYstal
	int many;               // tall ones
	float hills, sky[2][3], rock[4]; uint32_t leaf[3];
};
static const Kit KITS[12] = {
	{ "OPOPO", "BBROB", 260, 1, { { .32f, .48f, .68f }, { .70f, .74f, .74f } }, { .44f, .38f, .33f, .6f }, { 0x5c7a2c, 0xa8702c, 0x7d8434 } },
	{ "AAC", "CRRCA", 60, .8f, { { .38f, .56f, .78f }, { .90f, .82f, .66f } }, { .72f, .52f, .34f, 0 }, { 0x6d8c3c, 0x7f9440, 0x5c7a34 } },
	{ "OOOPP", "BBBRO", 280, 1, { { .28f, .48f, .74f }, { .72f, .80f, .84f } }, { .42f, .42f, .40f, .8f }, { 0x4e7f2a, 0x6b9434, 0x3f6d2c } },
	{ "PPPPD", "PRRBP", 260, 1.2f, { { .44f, .60f, .84f }, { .84f, .89f, .95f } }, { .46f, .48f, .54f, 1.6f }, { 0x35583c, 0x2f5040, 0x3f6242 } },
	{ "WWDWO", "BBDRB", 170, .35f, { { .30f, .38f, .38f }, { .50f, .56f, .47f } }, { .30f, .32f, .26f, 0 }, { 0x4d6a30, 0x5f7434, 0x3f5a30 } },
	{ "ODODR", "BRRBR", 130, 1, { { .36f, .50f, .70f }, { .80f, .75f, .62f } }, { .55f, .43f, .31f, 0 }, { 0x7d8434, 0x8c7c30, 0x66752c } },
	{ "SSSR", "RSRYR", 170, 1.4f, { { .06f, .04f, .03f }, { .25f, .165f, .115f } }, { .40f, .26f, .175f, 0 }, { 0x4aa8ff, 0x9a60ff, 0x40e0c0 } },
	{ "DDRS", "RRDRR", 130, 1.2f, { { .15f, .08f, .08f }, { .46f, .21f, .12f } }, { .17f, .13f, .13f, 0 }, { 0x403030, 0x403030, 0x403030 } },
	{ "R", "R", 0, 0, { { .26f, .46f, .74f }, { .72f, .81f, .88f } }, { .42f, .42f, .40f, 0 }, { 0x4e7f2a, 0x6b9434, 0x3f6d2c } },
	{ "OOP", "BBR", 200, 1, { { .28f, .48f, .74f }, { .72f, .80f, .84f } }, { .42f, .42f, .40f, .8f }, { 0x4e7f2a, 0x6b9434, 0x3f6d2c } },
	{ "PPOPO", "BRRBP", 240, 1.4f, { { .28f, .48f, .74f }, { .72f, .80f, .84f } }, { .45f, .44f, .43f, 1.2f }, { 0x44702c, 0x5b8432, 0x3a6034 } },
	{ "DDR", "RRCDR", 90, .9f, { { .42f, .48f, .58f }, { .82f, .68f, .52f } }, { .58f, .40f, .27f, 0 }, { 0x7d7434, 0x8c7c30, 0x66652c } },
};
static const Kit COVE = { "AWAO", "BBRB", 190, .5f, { { .40f, .42f, .52f }, { .98f, .70f, .44f } }, { .42f, .38f, .32f, 0 }, { 0x5d7a30, 0x74842c, 0x4a6a2c } }; // the pirates' own shore
static const Kit CURSED = { "DDDS", "RRSR", 170, 1.1f, { { .16f, .15f, .20f }, { .42f, .39f, .42f } }, { .33f, .30f, .32f, 0 }, { 0x4a4438, 0x54483a, 0x3e3a34 } };
static const Kit CLOUDS = { "R", "R", 0, .8f, { { .30f, .50f, .82f }, { .84f, .90f, .97f } }, { .84f, .88f, .96f, 0 }, { 0, 0, 0 } };
static const Kit BARE = { "R", "R", 0, 0, {}, { .42f, .42f, .40f, 0 }, {} }; // a mod's
static const Kit& kit_of(const MapData& m) { return !m.back.empty() ? BARE : m.siege == 10 ? COVE : m.special == 9 && !m.siege ? CLOUDS : m.siege ? KITS[std::clamp(m.ground, 0, 11)] : m.special == 2 || m.special == 4 ? CURSED : m.special == 7 ? KITS[T_LAVA] : m.special == 8 ? KITS[T_ROUGH] : KITS[std::clamp(m.ground, 0, 11)]; }
static uint32_t s_seed;
static void make_plants(MapData& m)
{
	const Kit& k = kit_of(m);
	int n = 0;
	auto rnd = [&] { return hash((int)(s_seed & 0xffff), ++n * 31 + 7); };
	auto put = [&](const char* set, float x, float y, float size) {
		const char c = set[std::min((int)(rnd() * strlen(set)), (int)strlen(set) - 1)];
		static const struct { char c; int first, n; float wide, high, size; } K[] = { { 'O', M_OAK, 3, 84, 300, .95f }, { 'P', M_PINE, 3, 58, 360, .92f }, { 'D', M_DEAD, 2, 60, 250, .85f }, { 'W', M_WILLOW, 2, 84, 280, .95f }, { 'A', M_PALM, 2, 70, 280, .8f },
			{ 'B', M_BUSH, 2, 36, 40, 1.1f }, { 'R', M_ROCK, 3, 46, 40, .8f }, { 'S', M_SPIKE, 2, 60, 210, 1.1f }, { 'C', M_CACTUS, 1, 30, 150, .8f }, { 'Y', M_CRYSTAL, 1, 24, 78, .9f } };
		const auto* q = K;
		while (q->c != c) q++;
		size *= q->size * (.75f + .5f * rnd());
		if (c == 'R' && set == k.tall) size *= 2.4f;
		if (c == 'S' && set == k.low) size *= .4f;
		const float wide = q->wide * size, high = q->high * size;
		if (x + wide > -26 && x - wide < PAINT_W + 26 && y > 30 - high * .1f) return;                            // the field, and what's before it
		if (y > 210 - high && x > -60 - (y - 210 + high) * .8f && x < PAINT_W + 60 + (y - 210 + high) * .8f) return; // would stand in the view
		if (m.siege && x + wide > 470 && y > 60) return;                                                        // the town
		for (const Plant& o : m.plants) { const float dx = o.x - m.ox - x, dy = (o.y - m.oy - y) * 1.3f, d = wide * .55f + (o.kind < M_BUSH && o.kind != M_ROCK ? 40 : 18) * o.size; if (dx * dx + dy * dy < d * d) return; }
		const float z = land_height(m.land[0], m.ox + x, m.oy + y);
		if (z > 300 || (m.land[0].shore[((size_t)(m.oy + y) / 4) * m.land[0].sw + (size_t)(m.ox + x) / 4] > -4)) return;
		uint32_t col = k.leaf[std::min((int)(rnd() * 3), 2)];
		Plant p = { m.ox + x, m.oy + y, z - 1, rnd() * 6.28f, 0, 0, 0, size, q->first + std::min((int)(rnd() * q->n), q->n - 1) };
		const float l = c == 'P' ? .62f : 1.05f, a = .85f + .3f * rnd();
		p.r = (col >> 16 & 255) / 255.f * l * a, p.g = (col >> 8 & 255) / 255.f * l * (.92f + .16f * rnd()), p.b = (col & 255) / 255.f * l * a;
		if (c == 'R' || c == 'S') p.r = k.rock[0] * a, p.g = k.rock[1] * a, p.b = k.rock[2] * a;
		if (c == 'C') p.r = .33f * a, p.g = .47f * a, p.b = .20f * a;
		m.plants.push_back(p);
	};
	if (m.ground != T_WATER && m.special != 9 && m.back.empty()) {
		for (int i = 0; i < 70; i++) put(k.tall, -330 + 1460 * rnd(), -40 - 150 * rnd(), 1.f);  // the edge of the wood
		for (int i = 0; i < 60; i++) put(k.tall, rnd() > .5f ? -90 - 260 * rnd() : PAINT_W + 90 + 260 * rnd(), -60 + 420 * rnd(), .9f);
		for (int i = 0, t = 0; i < k.many * 3 && t < k.many; i++) { const float x = -1300 + 3400 * rnd(), y = -60 - 1000 * rnd(); if (noise(x / 210 + 40, y / 190 + 20) > .40f) put(k.tall, x, y, 1.1f), t++; }
		for (int i = 0; i < 130; i++) put(k.low, -480 + 1760 * rnd(), 34 - 220 * rnd() * rnd(), 1);
		for (int i = 0; i < 110; i++) put(k.low, rnd() > .5f ? -36 - 420 * rnd() : PAINT_W + 36 + 420 * rnd(), -60 + 700 * rnd(), .9f);
	}
	// what burns at night
	static const float LAND[][2] = { { -34, 46 }, { 190, 34 }, { 400, 28 }, { 610, 34 }, { 834, 46 }, { -62, 300 }, { 862, 300 }, { -84, 545 }, { 884, 545 }, { 215, 655 }, { 585, 655 } };
	static const float TOWN[][2] = { { -34, 46 }, { 190, 34 }, { 400, 28 }, { -62, 300 }, { -84, 545 }, { 215, 655 }, { 476, 276 }, { 476, 370 }, { 716, 236 }, { 716, 452 }, { 900, 250 } };
	static const float SHIP1[][3] = { { -140, -88, 38 }, { 260, -88, 38 }, { 600, -88, 38 }, { 980, -88, 38 }, { 150, 0, 96 }, { 690, 0, 96 }, { -70, 612, 19 }, { 200, 612, 19 }, { 600, 612, 19 }, { 870, 612, 19 }, { -232, 330, 90 }, { 1052, 330, 90 } };
	static const float SHIP2[][3] = { { 296, -170, 117 }, { 496, -170, 117 }, { 120, -54, 100 }, { 690, -54, 100 }, { 380, 330, 19 }, { 412, 330, 19 }, { 376, 545, 19 }, { 416, 545, 19 }, { -60, 330, 40 }, { 860, 330, 40 }, { -60, 60, 30 }, { 860, 60, 30 } };
	auto lamp = [&](float x, float y, float z, int kind) { m.plants.push_back({ m.ox + x, m.oy + y, z, kind == M_LAMP ? 0 : rnd() * 6.28f, .13f, .12f, .12f, 1, kind }); };
	if (m.deck == 1) for (auto& t : SHIP1) lamp(t[0], t[1], t[2], M_LAMP);
	else if (m.deck) for (auto& t : SHIP2) lamp(t[0], t[1], t[2], M_LAMP);
	else for (auto& t : m.siege ? TOWN : LAND) {
		const float y = m.back.empty() ? t[1] : std::max(t[1], 62.f); // (out of a mod's painted wall, at 24: seen from the side, that covers what stands close to it)
		lamp(t[0], y, land_height(m.land[0], m.ox + t[0], m.oy + y) - 1, M_TORCH);
	}
	logf("battlefield: ground %d, special %d, siege %d, deck %d, %u things around", m.ground, m.special, m.siege, m.deck, (unsigned)m.plants.size());
}
static float island(float x, float y) { const float a = (x - 760) / 330, b = (y + 1010) / 95, c = (x + 420) / 190, d = (y + 1060) / 70; return expf(-a * a - b * b) + .7f * expf(-c * c - d * d); } // on the horizon
static float aboard(int ships, float x, float y) // how far from the hull; below 0: on it
{
	if (ships == 1) { const float t = std::max({ (x - 1000) / 420, (-x - 420) / 420, 0.f }), w = 350 - 330 * std::min(t * t, 1.f); return std::max(fabsf(y - SHIP_Y) - w, std::max(x - 1420, -x - 640)); }
	const float l = ship_gap(-1, y) - x, r = x - ship_gap(1, y);
	return std::max(-std::max(l, r), std::max(-430 - y, y - 1000));
}
static void check_arena()
{
	const char* cm = CM;
	const char *all = *(char**)(cm + 0x53b0), *in = *(char**)(cm + 0x53ac); // the game's own picture of the field, and the part under the hexes without them
	if (!all || !in || s_gone) return;
	const int W = *(int*)(all + 0x24), H = *(int*)(all + 0x28), P = *(int*)(all + 0x2c), w = *(int*)(in + 0x24), h = *(int*)(in + 0x28), p = *(int*)(in + 0x2c);
	const char *a = *(char**)(all + 0x30), *b = *(char**)(in + 0x30);
	if (W < PAINT_W || H < PAINT_H || P < W * 4 || p < w * 4 || !a || !b) { LOGONCE("the battle's picture isn't as I know it"); return; }
	const int ix = 58 - (w - 683) / 2, iy = 86;
	auto px = [&](int x, int y) { return x >= ix && y >= iy && x < ix + w && y < iy + h ? ((uint32_t*)(b + (y - iy) * p))[x - ix] : ((uint32_t*)(a + y * P))[x]; };
	uint64_t k = *(int*)(cm + 0x5394) + 97;
	for (int i = 0; i < PAINT_W * PAINT_H; i += 1009) k = (k ^ (px(i % PAINT_W, i / PAINT_W) & 0xffffff)) * 1099511628211ull;
	static uint64_t was;
	static const char* dlg;
	if (dlg != dialog()) dlg = dialog(), s_seed = GetTickCount(), was = 0, g_bcam = { -.55f, -.22f, .62f, 0, 0 }, g_bcam_to = { 0, 0, 1, 0, 0 }, s_moved.clear();
	if (k == was && s_arena) return;
	was = k;
	auto m = std::make_shared<MapData>();
	static uint32_t id = 0x80000000;
	m->id = ++id, m->w = 112, m->h = 80, m->ox = OX, m->oy = OY;
	m->cell.resize((size_t)m->w * m->h * 4);
	m->ground = *(int*)(cm + 0x5394), m->special = *(int*)(cm + 0x53c0), m->siege = castle(cm) ? 1 + castle(cm)[4] : 0, m->deck = m->ground == T_WATER;
	if (m->deck) { // (two ships have water between them)
		int blue = 0;
		for (int y = 100; y < 160; y += 5) { const uint32_t c = px(395, y); blue += (int)(c & 255) > (int)(c >> 16 & 255) + 20; }
		if (blue > 6) m->deck = 2;
	}
	m->paint.resize(PAINT_W * PAINT_H);
	const char* name = *(char**)(cm + 0x13464); // (the game's own are all CmBk.., HotA's and the towns' stay as they are)
	if (cfg.mod_fields && !m->siege && !m->deck && name && readable(name, name + 5) && (_strnicmp(name, "CmBk", 4) || (g_test && getenv("H3HD_FIELD"))) && !GetModuleHandleA("HotA.dll")) { // (H3HD_FIELD: tests take the game's own for one)
		static float part[136][16][3]; // where its ground begins: rows and those above them differ most, in most parts of their width, and rather low
		memset(part, 0, sizeof part);
		for (int y = 54; y < 136; y++) for (int x = 0; x < PAINT_W; x++) for (int i = 0; i < 3; i++) part[y][x / 50][i] += (px(x, y) >> (8 * i) & 255) / 50.f;
		float most = 0;
		for (int y = 62; y < 128; y++) {
			float d[16] = {};
			for (int k = 0; k < 16; k++) for (int i = 0; i < 3; i++) { float a = 0; for (int j = 0; j < 8; j++) a += part[y + j][k][i] - part[y - 1 - j][k][i]; d[k] += fabsf(a); }
			std::sort(d, d + 16);
			const float v = (d[4] + d[5] + d[6] + d[7] + d[8] + d[9] + d[10] + d[11]) * (1 + std::min(y - 56, 48) / 32.f);
			if (v > most) most = v, m->top = y;
		}
		constexpr int UP = 330; // more sky, or ceiling: its highest row goes on and melts into one colour
		m->back.resize((size_t)PAINT_W * (UP + m->top));
		for (int y = 0; y < m->top; y++) for (int x = 0; x < PAINT_W; x++) m->back[(size_t)(UP + y) * PAINT_W + x] = px(x, y) & 0xffffff;
		for (int y = UP - 1; y >= 0; y--) for (int x = 0; x < PAINT_W; x++) {
			const uint32_t* u = &m->back[(size_t)(y + 1) * PAINT_W];
			const int d = 2 + (UP - y) / 3, a = std::max(x - d, 0), b = std::min(x + d, PAINT_W - 1);
			uint32_t c = 0;
			for (int s = 0; s < 24; s += 8) c |= (((u[a] >> s & 255) + (u[b] >> s & 255) + 2 * (u[x] >> s & 255) + 2) / 4) << s;
			m->back[(size_t)y * PAINT_W + x] = c;
		}
		m->special = -1;
		logf("a mod's battlefield: %.12s, its ground from row %d", name, m->top);
	}
	const Kit& kit = kit_of(*m);
	memcpy(m->sky, kit.sky, sizeof m->sky), memcpy(m->rock, kit.rock, sizeof m->rock);
	if (!m->back.empty()) for (int i = 0; i < 6; i++) m->sky[i / 3][i % 3] = (m->back[PAINT_W / 2] >> (16 - 8 * (i % 3)) & 255) / 255.f;
	float sum[3] = {};
	for (int y = 0; y < PAINT_H; y++)
		for (int x = 0; x < PAINT_W; x++) {
			const uint32_t c = px(x, y);
			m->paint[(size_t)y * PAINT_W + x] = (c >> 16 & 255) | (c & 0xff00) | (c & 255) << 16 | 0xff000000u;
			if (y > 130) for (int i = 0; i < 3; i++) sum[i] += c >> (16 - 8 * i) & 255;
		}
	m->avg = 0xff000000;
	for (int i = 0; i < 3; i++) m->avg |= (uint32_t)std::min(sum[i] / ((PAINT_H - 131) * PAINT_W), 255.f) << (8 * i);
	if (m->deck) m->avg = 0xff5c4426; // (what the rays see between the waves)
	// the land: level where they fight, hills around
	Land& l = m->land[0];
	l.w = m->w * 4 + 1, l.h = m->h * 4 + 1, l.z.resize((size_t)l.w * l.h), l.sw = m->w * 8, l.sh = m->h * 8, l.shore.assign((size_t)l.sw * l.sh, -100.f);
	const float amp = kit.hills;
	auto ridge = [](float x, float y) { float s = 0, a = .55f; for (int k = 0; k < 4; k++, x = x * 2.03f + 11, y = y * 2.03f + 7, a *= .5f) { const float n = 1 - fabsf(2 * noise(x, y) - 1); s += a * n * n; } return s; };
	auto out = [&](float x, float y) { const float dx = std::max({ -x, x - PAINT_W, 0.f }), dy = std::max({ 40 - y, y - PAINT_H, 0.f }); return sqrtf(dx * dx + dy * dy); };
	for (int j = 0; j < l.h; j++) for (int i = 0; i < l.w; i++) {
		const float x = i * 8.f - m->ox, y = j * 8.f - m->oy, d = out(x, y), south = 1 - .85f * smooth(PAINT_H - 200, PAINT_H + 100, y);
		const float n = noise(i / 38.f + 5, j / 30.f) * .65f + noise(i / 14.f, j / 14.f + 9) * .35f;
		const float far_ = std::max(smooth(0, 1, (-y - 430) / 760), .75f * south * smooth(0, 1, (std::max(-x, x - PAINT_W) - 520) / 640));
		float z = amp * south * smooth(30, 420, d) * n * 95 + amp * far_ * (70 + 640 * ridge(x / 520 + 3, y / 520 + 8));
		if (m->siege) z *= 1 - smooth(440, 520, x) * smooth(-20, 60, y);
		if (m->deck) z = aboard(m->deck, x, y) < -3 ? 0.f : std::max(-130.f, -130 + island(x, y) * (150 + 260 * ridge(x / 240 + 3, y / 240 + 8)));
		l.z[(size_t)j * l.w + i] = z;
	}
	if (m->deck || m->special == 6 || (m->ground == T_SWAMP && m->special < 0 && m->back.empty())) for (int j = 0; j < l.sh; j++) for (int i = 0; i < l.sw; i++) {
		const float x = i * 4.f + 2 - m->ox, y = j * 4.f + 2 - m->oy, d = out(x, y), n = noise(i / 23.f + 3, j / 15.f) * .7f + noise(i / 7.f, j / 6.f) * .3f;
		l.shore[(size_t)j * l.sw + i] = m->deck ? std::min(aboard(m->deck, x, y) * 1.2f, 60 - 150 * island(x, y)) : m->special == 6 ? 34 - d * .16f + (n - .5f) * 36 : d < 20 ? -20.f : (n - .60f) * 90;
	}
	if (!m->deck) for (int j = 0; j < l.h; j++) for (int i = 0; i < l.w; i++) // beds for the water
		if (const float w = l.shore[(size_t)std::min(j * 2, l.sh - 1) * l.sw + std::min(i * 2, l.sw - 1)]; w > -4) { float& z = l.z[(size_t)j * l.w + i]; z = std::min(z, -w * .9f - 3); }
	if (m->siege && cm[0x53a8]) { // the moat: a ditch along its hexes, with a way through at the gate; the castle's holds water
		auto deep = [](float x, float y) {
			static const float P[8][2] = { { 556, 86 }, { 520, 154 }, { 454, 280 }, { 452, 322 }, { 454, 364 }, { 520, 490 }, { 542, 532 }, { 580, 606 } };
			float d = 1e9f;
			for (int i = 0; i < 7; i++) {
				const float ax = P[i][0], ay = P[i][1], bx = P[i + 1][0] - ax, by = P[i + 1][1] - ay, t = std::clamp(((x - ax) * bx + (y - ay) * by) / (bx * bx + by * by), 0.f, 1.f);
				d = std::min(d, hypotf(x - ax - bx * t, y - ay - by * t));
			}
			return std::max(d, 34 - fabsf(y - 322) * 1.5f);
		};
		const bool wet = m->siege == 1;
		for (int j = 0; j < l.h; j++) for (int i = 0; i < l.w; i++) l.z[(size_t)j * l.w + i] -= (wet ? 24.f : 12.f) * (1 - smooth(9, 27, deep(i * 8.f - m->ox, j * 8.f - m->oy)));
		if (wet) for (int j = 0; j < l.sh; j++) for (int i = 0; i < l.sw; i++) l.shore[(size_t)j * l.sw + i] = std::max(l.shore[(size_t)j * l.sw + i], (17 - deep(i * 4.f + 2 - m->ox, j * 4.f + 2 - m->oy)) * 1.6f);
	}
	make_plants(*m);
	s_arena = m;
}

static void publish()
{
	s_dirty = false;
	check_arena();
	if (!s_arena) return;
	const MapData& m = *s_arena;
	auto w = std::make_shared<World>();
	w->no = scene_no(), w->t = now(), w->map = s_arena;
	w->rw = *(int*)(SCREEN + 0x24), w->rh = *(int*)(SCREEN + 0x28), w->cx = m.ox + PAINT_W / 2.f, w->cy = m.oy + 330.f, w->wn = m.w, w->wm = m.h;
	w->fog.assign((size_t)m.w * m.h, 0);
	w->day = *(uint16_t*)(at<char*>(0x699538) + 0x1f63e);
	static std::vector<Spr> now_, more;
	now_ = s_rec, more.clear();
	std::unordered_map<uint32_t, size_t> at_;
	for (size_t i = 0; i < now_.size(); i++) if (now_[i].uid) at_[now_[i].uid] = i;
	for (const Spr& s : s_after) { // the game draws some things again without drawing all: the newer counts
		auto it = s.uid ? at_.find(s.uid) : at_.end();
		if (it != at_.end() && !(s.fx & FX_SOFT)) now_[it->second] = s; else more.push_back(s);
	}
	for (int flat = 1; flat >= 0; flat--) {
		for (auto* l : { &now_, &more, &s_rays }) for (const Spr& s : *l) if (((s.fx & FX_FLAT) != 0) == (flat != 0)) w->spr.push_back(s);
		if (flat) w->flats = (int)w->spr.size();
		if (flat && !m.back.empty()) for (int i = -2; i <= 2; i++) { // a mod's painting behind the field, mirrored on to both sides, where it melts into its sky
			constexpr float S = 2, W = PAINT_W * S - 2;
			const int h = (int)m.back.size() / PAINT_W;
			const uint32_t sky = m.back[PAINT_W / 2];
			const Pic* p = picture(0, 0, PAINT_W, h, K_SOFT, h, [&](uint32_t* o, int, int) {
				std::copy(m.back.begin(), m.back.end(), o);
				if (abs(i) == 2) for (int k = 0; k < PAINT_W * h; k++) {
					const int x = k % PAINT_W, t = (i < 0 ? PAINT_W - x : x) * 256 / PAINT_W;
					o[k] = (((o[k] & 0xff00ff) * (256 - t) + (sky & 0xff00ff) * t) >> 8 & 0xff00ff) | (((o[k] & 0xff00) * (256 - t) + (sky & 0xff00) * t) >> 8 & 0xff00);
				}
			});
			if (!p) break;
			Spr s = sprite(p, (int)(i * W), 24 - h, PAINT_W, i & 1, h, i * W + PAINT_W / 2, FX_PATH, 0x35000 + (i + 3) * 8, 0, 0, false);
			s.scale = S, s.emit = 0;
			w->spr.push_back(s);
		}
	}
	w->stands = (int)w->spr.size() - w->flats;
	auto b = std::make_shared<Battle>();
	const char* cm = CM;
	b->grid = at<int>(0x69880c) != 0;
	const bool marks = cm[0x13d76] != 0;
	for (int i = 0; i < 187; i++) b->hex[i] = (cm[0x4c + i] == 3 ? 1 : 0) | (marks && cm[0x1c4 + i * 0x70 + 0x10] & 2 ? 4 : 0) | s_reach[i];
	for (const int *p = at<int*>(0x696a0c), *e = at<int*>(0x696a10); p && p < e && e - p <= 187; p++) if ((uint32_t)*p < 187) b->hex[*p] |= 2;
	b->labels = s_labels;
	for (Label& l : b->labels) l.x += m.ox, l.y += m.oy;
	static const uint32_t FLAG[9] = { 0xd02020, 0x2050d8, 0xb89060, 0x20a030, 0xe88020, 0x9030b0, 0x20a0a8, 0xe080a0, 0x909090 };
	if (const char* t = castle(cm)) {
		b->siege.town = t[4], b->siege.gate = *(int*)(cm + 0x53a4), b->siege.flag = FLAG[std::min<uint8_t>(t[1], 8)];
		for (int i = 0; i < 18; i++) b->siege.part[i] = (uint8_t)std::clamp(*(int*)(cm + 0x13fa8 + i * 4), 0, 2);
	}
	if (m.deck) {
		const char* h = *(char**)(cm + 0x53cc);
		b->siege.ship = m.deck, b->siege.flag = FLAG[std::min<uint8_t>(h ? h[0x22] : 8, 8)];
	}
	w->battle = b;
	scene_publish(w);
}

// ---------------------------------------------------------------- the interface
static bool keyed(uint32_t c) { return !(c & 0xff00) && (c & 255) == (c >> 16 & 255) && (c & 255) > 0; }
void battle_picture(std::vector<uint32_t>& px, int w, int h)
{
	origin();
	struct R { int x, y, w, h; };
	std::vector<R> over; // dialogs above the battle
	bool above = false;
	for (const char* p = *(char**)(WM + 0x50); p; p = *(char**)(p + 8)) {
		if (above) over.push_back({ *(int*)(p + 0x18), *(int*)(p + 0x1c), *(int*)(p + 0x20), *(int*)(p + 0x24) });
		if (p == dialog()) above = true;
	}
	auto covered = [&](int x, int y) { for (const R& r : over) if (x >= r.x - 9 && y >= r.y - 9 && x < r.x + r.w + 9 && y < r.y + r.h + 9) return true; return false; };
	// what is on the field and wasn't recorded: rays of light, mostly. It stands up as a picture of its own
	const bool had = !s_rays.empty();
	s_rays.clear();
	int x0 = PAINT_W, y0 = PAINT_H, x1 = -1, y1 = -1, count = 0;
	for (int y = 0; y < PAINT_H && s_y0 + y < h; y++) {
		const uint32_t* r = &px[(size_t)(s_y0 + y) * w + s_x0];
		for (int x = 0; x < PAINT_W && s_x0 + x < w; x++)
			if (!keyed(r[x] & 0xffffff) && (over.empty() || !covered(s_x0 + x, s_y0 + y))) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y), count++;
	}
	if (count > 2000 && count * 10 > (x1 - x0 + 1) * (y1 - y0 + 1) * 9) over.push_back({ s_x0 + x0, s_y0 + y0, x1 - x0 + 1, y1 - y0 + 1 }); // a window that opens or closes
	else if (count && over.empty() && !s_rec.empty() && count < PAINT_W * PAINT_H / 2) {
		LOGONCE("on the field and not recorded: %d pixels in %d,%d %dx%d", count, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
		const int foot = std::min(y1 + 12, PAINT_H);
		const Pic* p = picture(x0, y0, x1 - x0 + 1, y1 - y0 + 1, K_SOFT, foot, [&](uint32_t* o, int ow, int oh) {
			for (int y = 0; y < oh; y++) for (int x = 0; x < ow; x++) if (const uint32_t c = px[(size_t)(s_y0 + y0 + y) * w + s_x0 + x0 + x] & 0xffffff; !keyed(c)) o[(size_t)y * ow + x] = c;
		});
		const bool on = s_on;
		s_on = false;
		const size_t n = s_after.size();
		add(p, 0, 0, PAINT_W, false, foot, -1e9f, FX_SOFT | FX_GLOW, 0x35000, 0, 0, true);
		if (s_after.size() > n) s_rays.push_back(s_after.back()), s_after.pop_back();
		s_on = on;
	}
	if (s_dirty || had || !s_rays.empty()) publish();

	// the bar goes to the bottom of the window, the panels into its upper corners, side by side as they were
	const Moved bar = { s_x0 - 3, s_y0 + PAINT_H, PAINT_W + 6, 87, 0, 0 };
	if (s_moved.empty() || s_moved[0].x != bar.x || s_moved[0].y != bar.y) s_moved.assign(1, bar), s_moved[0].px.assign((size_t)bar.w * bar.h, 0);
	std::vector<uint32_t> o((size_t)w * h, KEY);
	if (const uint32_t c = px[(size_t)std::min(s_y0 + 2, h - 1) * w + std::min(s_x0 + 2, w - 1)] & 0xffffff; keyed(c) && !covered(s_x0 + 2, s_y0 + 2)) std::fill(o.begin(), o.end(), c); // (dimmed under a dialog)
	const bool room = s_x0 > 60 || h > 640;
	const uint32_t none = o[0], dim = (none & 255) + 1;
	static int s_frame = 87;
	int left = w, right = 0, top[2] = { h, h };
	for (size_t i = 1; i < s_moved.size(); i++) { const Moved& m = s_moved[i]; left = std::min(left, m.x), right = std::max(right, m.x + m.w); int& t = top[m.x > s_x0]; t = std::min(t, m.y); }
	for (size_t i = 0; i < s_moved.size();) {
		Moved& m = s_moved[i];
		if (i && !covered(m.x + 1, m.y + 1)) {
			size_t k = 0, same = 0;
			for (; k < m.sign.size(); k++) same += (px[(size_t)(m.y + 1) * w + m.x + k * 5] & 0xffffff) == m.sign[k];
			if (same * 10 < k * 9) { s_moved.erase(s_moved.begin() + i); continue; } // taken away
		}
		if (!i) m.X = room ? (w - m.w) / 2 : m.x, m.Y = room ? h - m.h : m.y;
		else m.X = m.x < s_x0 ? 6 + m.x - left : w - 6 - right + m.x, m.Y = 6 + m.y - top[m.x > s_x0];
		if (!i && over.empty()) for (int y = std::min(m.h, h - m.y); --y > 40;) { // the frame's lower line, one bright colour. Below it are its shadow and, in a small window, the map's own bar
			const uint32_t* line = &px[(size_t)(m.y + y) * w + m.x];
			int same = 0;
			for (int x = 10; x < 790; x += 5) same += line[x] == line[400];
			if (same > 140 && (line[400] & 0xff00) > 0x6400) { s_frame = y + 1; break; }
		}
		record_panel(m.x, m.y, m.w, i ? m.h : std::min(m.h, s_frame + 1), m.X, m.Y);
		for (int y = 0; y < m.h; y++) for (int x = 0; x < m.w; x++) {
			const int sx = m.x + x, sy = m.y + y;
			uint32_t& c = m.px[(size_t)y * m.w + x];
			if (sx >= 0 && sy >= 0 && sx < w && sy < h) {
				if (over.empty() || !covered(sx, sy)) c = px[(size_t)sy * w + sx];
				else if (m.was.size() == m.px.size()) { const uint32_t q = m.was[(size_t)y * m.w + x], k = dim; c = ((q & 255) * k >> 8) | ((q >> 8 & 255) * k >> 8) << 8 | ((q >> 16 & 255) * k >> 8) << 16; }
			}
			if (!i && y > s_frame && !keyed(c & 0xffffff)) c = none;
			if (m.X + x >= 0 && m.Y + y >= 0 && m.X + x < w && m.Y + y < h) o[(size_t)(m.Y + y) * w + m.X + x] = c;
		}
		if (over.empty() && now() - m.t > .2) m.was.swap(m.mid), m.mid = m.px, m.t = now();
		i++;
	}
	for (const R& r : over)
		for (int y = std::max(r.y - 9, 0); y < std::min(r.y + r.h + 9, h); y++) for (int x = std::max(r.x - 9, 0); x < std::min(r.x + r.w + 9, w); x++) {
			const uint32_t c = px[(size_t)y * w + x] & 0xffffff;
			if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) o[(size_t)y * w + x] = c;
			else if (uint32_t& q = o[(size_t)y * w + x]; keyed(c) && keyed(q & 0xffffff)) q = c; // its shadow
		}
	px.swap(o);
}

static void hex_middle(int n, float& x, float& y) { x = OX + n % 17 * 44 + (n / 17 & 1 ? 0 : 22) + 36.f, y = OY + n / 17 * 42 + 112.f; }
// The heroes at the edge can be clicked. And with battle_aim a creature's body means the creature: our low camera hides three rows of
// hexes behind it, the ground seen beside it doesn't. Left, right, top and bottom of the body are those of its hex: the side to attack from.
static bool body_hit(const World& w, const Camera& c, float u, float v, float& x, float& y)
{
	float best = 1e9f;
	const float gx = x, gy = y;
	for (const Spr& s : w.spr) {
		const char* st = s.uid >= 0x30000 && s.uid < 0x30000 + 42 * 8 && !(s.fx & FX_FLAT) ? CM + 0x54cc + (s.uid - 0x30000) / 8 * 0x548 : nullptr;
		if (s.type != 1 && (!cfg.battle_aim || !st || *(int*)(st + 0x4c) <= 0 || *(uint32_t*)(st + 0x38) >= 187 || st == *(char**)(CM + 0x132c8))) continue; // (not the one whose turn it is: it would hide where it can go)
		float side, up, t;
		if (!camera_on_thing(c, s.ax, s.ay, 0, u, v, side, up, t)) continue;
		const float px = s.ax + side - s.x, py = s.y - (s.ay - up) - s.oy; // in the picture, from its lower left
		if (px < 0 || py < 0 || px >= s.w || py >= s.h || t > best) continue;
		if (st) {
			const int hex = *(int*)(st + 0x38), more = *(uint32_t*)(st + 0x84) & 1 ? *(int*)(st + 0x44) ? 1 : -1 : 0;
			float ax, bx, hy;
			hex_middle(hex, ax, hy), bx = ax + more * 44;
			if (fabsf(gy - hy) < 21 && gx > std::min(ax, bx) - 22 && gx < std::max(ax, bx) + 22) { best = t, x = gx, y = gy; continue; } // on its hex anyway
			const float X = s.ax + side;
			if (X < std::min(ax, bx) - 26 || X > std::max(ax, bx) + 26 || !(atlas_solid(s, (int)px, (int)py) || atlas_solid(s, (int)px - 4, (int)py) || atlas_solid(s, (int)px + 4, (int)py) || atlas_solid(s, (int)px, (int)py - 4) || atlas_solid(s, (int)px, (int)py + 4))) continue; // (a wing, a spear: the hex behind)
			const float m = fabsf(X - ax) <= fabsf(X - bx) ? ax : bx, dx = std::clamp(X - m, -19.f, 19.f), top = 23 - .5f * fabsf(dx);
			best = t, x = m + dx, y = hy + std::clamp(24 - 48 * std::clamp(up / (s.h * .9f), 0.f, 1.f), -top, top);
			continue;
		}
		best = t, x = s.ax + side, y = s.ay - up;
	}
	return best < 1e9f;
}
bool battle_mouse(int& x, int& y)
{
	if (!g_battle_shown || !battle_on() || !on_top()) return false;
	for (const Moved& m : s_moved) if (x >= m.X && y >= m.Y && x < m.X + m.w && y < m.Y + m.h) { x += m.x - m.X, y += m.y - m.Y; return true; }
	const auto w = scene_latest();
	if (!w || !w->battle || !w->rw || !w->rh) return false;
	const float u = (x + .5f) / w->rw, v = (y + .5f) / w->rh;
	float px = w->cx, py = w->map->oy + 2.f;
	const Camera c = battle_camera(*w);
	camera_pick(c, w->map->land[0], u, v, px, py), body_hit(*w, c, u, v, px, py);
	x = s_x0 + std::clamp((int)floorf(px) - w->map->ox, 0, PAINT_W - 1), y = s_y0 + std::clamp((int)floorf(py) - w->map->oy, 0, PAINT_H - 1);
	return true;
}
bool battle_drag(UINT m, WPARAM w, int x, int y)
{
	static bool held, moved;
	static int lx, ly;
	static DWORD last;
	if (!g_battle_shown) { held = false; return false; }
	switch (m) {
	case WM_MOUSEWHEEL: g_bcam_to.zoom = std::clamp(g_bcam_to.zoom * powf(1.12f, (short)HIWORD(w) / 120.f), .5f, 3.f); return true;
	case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
		if (GetTickCount() - last < 400 && !moved) g_bcam_to = { 0, 0, 1, 0, 0 };
		held = true, moved = false, lx = x, ly = y, last = GetTickCount();
		return true;
	case WM_MBUTTONUP: held = false; return true;
	case WM_MOUSEMOVE:
		if (!held) return false;
		if (!(w & MK_MBUTTON)) { held = false; return false; }
		if (abs(x - lx) + abs(y - ly) > 2) moved = true;
		g_bcam_to.yaw = std::clamp(g_bcam_to.yaw - (x - lx) * .0035f, -.85f, .85f), g_bcam_to.pitch = std::clamp(g_bcam_to.pitch + (y - ly) * .0025f, -.42f, .7f);
		lx = x, ly = y;
		return true;
	}
	return false;
}

void battle_init()
{
	bool ok = true;
	auto over = [&](uint32_t a, void* to, auto& was) { if (!hook_over(a, to, was)) logf("battles: %x is not as I know it", a), ok = false; };
	over(0x47b610, h_def0, o_def[0]), over(0x47b680, h_def1, o_def[1]), over(0x47ba90, h_def2, o_def[2]);
	over(0x44f940, h_pcx8, o_pcx8), over(0x44df80, h_pcx16, o_pcx16);
	over(0x495460, h_label, o_label), over(0x43de60, h_stack, o_stack);
	over(0x43efe0, h_shoot, o_shoot), over(0x496590, h_spell, o_spell), over(0x493fc0, h_redraw, o_redraw);
	over(0x5ff5e0, h_window, o_window), over(0x462e40, h_over, o_over);
	s_ok = ok;
	if (at<uint32_t>(0x49348c) != 0xbb3d || at<uint32_t>(0x493490) != 0x6d8c0f00 || at<uint8_t>(0x4939d3) != 0xe8) { logf("battles: how far an enemy can go isn't shown"); return; } // (the rest is)
	o_shade = (shade_t)(0x4939d8 + at<int32_t>(0x4939d4)); // HD Mod's is there, around the game's
	const int32_t rel = (int32_t)h_shade - 0x4939d8;
	patch(0x4939d4, &rel, 4), hook(0x49348c, h_reach, 5);
}
