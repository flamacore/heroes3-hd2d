// The game's side of the map: instead of its painter, everything in sight is read from the game's own tables (the same ones
// the painter used, function by function) and handed to the renderer. Its picture gets a key colour there, so that what the
// game puts over the map later, dialogs and texts, still shows.
// Addresses: h3hota.exe (HotA 1.8), h3era.exe (WoG) and HD Mod's own Heroes3.exe (Complete), all the code of Shadow of Death 3.2 with changes; HD Mod's own hooks stay in place.
#include "scene.h"
#include "config.h"
#include "era_hd.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <mutex>
#include <queue>
#include <unordered_map>

#pragma pack(push, 1)
struct Obj { uint32_t setup; uint8_t x, y, z, _; uint16_t type; uint8_t anim, _2; };
struct Type { uint32_t _0; const char* name; uint32_t _1[2]; int8_t w, h, _2[2]; uint32_t draw[2], pass[2], shadow[2], visit[2], _3; int32_t type, sub; uint8_t flat, _4[3]; };
struct Tile { int32_t setup; int8_t land, lspr, river, rspr, road, dspr; int16_t _0; uint8_t mirror, flags; uint32_t _1; uint16_t* a; uint16_t* b; uint32_t _2; uint16_t what; uint8_t _3[6]; };
struct Def;
struct DefFrame { void* vt; char name[12]; uint32_t _[3]; int32_t bytes, _1, packing, W, H, w, h, x, y, pitch; const uint8_t* px; };
struct DefGroup { int32_t n, room; DefFrame** f; };
struct Def { void* vt; char name[12]; uint32_t _[3]; DefGroup** group; uint8_t *pal16, *pal24; int32_t groups; int32_t* have; int32_t w, h; };
#pragma pack(pop)
static_assert(sizeof(Obj) == 12 && sizeof(Type) == 0x44 && sizeof(Tile) == 0x26 && sizeof(DefFrame) == 0x48 && offsetof(Def, w) == 0x30, "the game's structures");
constexpr uint32_t DEF_VT = 0x63d6b0;

#define ADV at<char*>(0x6992b8)
#define MAINP at<char*>(0x699538)
#define PLAYER at<char*>(0x69ccfc)
#define SCREEN at<char*>(at<uint32_t>(0x6992d0) + 0x40)

double test_clock(double real);
double now()
{
	LARGE_INTEGER q, hz;
	QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
	const double t = double(q.QuadPart) / hz.QuadPart;
	return g_test ? test_clock(t) : t;
}

// ---------------------------------------------------------------- what goes to the renderer
static std::mutex s_mx;
static std::shared_ptr<World> s_world;
static std::vector<uint32_t> s_pic;
static std::vector<PanelMove> s_moves, s_nextMoves;
void record_panel(int x, int y, int w, int h, int dstX, int dstY)
{
	if (dstX != x || dstY != y) s_nextMoves.push_back({ x, y, w, h, dstX-x, dstY-y });
}
const std::vector<PanelMove>& picture_panels() { return s_moves; }
static std::vector<WindowAt> s_windows;
const std::vector<WindowAt>& picture_windows() { return s_windows; }
static int s_pw, s_ph;
static uint32_t s_pno;
static bool s_pmap, s_reset;
static double s_hold; // since when the atlas starts over: what is shown still has its old places, so its new pictures wait for the next scene
static std::vector<SprUpload> s_up;
static std::vector<std::pair<int, Shape>> s_newshapes;
bool g_map_shown;

std::shared_ptr<World> scene_latest() { std::lock_guard<std::mutex> l(s_mx); return s_world; }
bool scene_picture(uint32_t& no, int& w, int& h, bool& map, void (*take)(const uint32_t*, int, int))
{
	std::lock_guard<std::mutex> l(s_mx);
	if (no == s_pno) return false;
	no = s_pno, w = s_pw, h = s_ph, map = s_pmap;
	take(s_pic.data(), w, h);
	return true;
}
void scene_uploads(std::vector<SprUpload>& out, std::vector<std::pair<int, Shape>>& shapes, bool& reset)
{
	std::lock_guard<std::mutex> l(s_mx);
	if (reset = false; s_hold && now() - s_hold < 1) return;
	out.swap(s_up), shapes.swap(s_newshapes), reset = s_reset;
	s_up.clear(), s_newshapes.clear(), s_reset = false;
}

// ---------------------------------------------------------------- sprites
static bool is_def(const Def* d) { return (uint32_t)d > 0x10000 && !IsBadReadPtr(d, sizeof *d) && (uint32_t)d->vt == DEF_VT; }
static int frames(const Def* d, int g = 0) { return d && g < d->groups && d->have[g] ? d->group[g]->n : 0; }

static bool decode(const DefFrame* f, std::vector<uint8_t>& o) // w * h palette indices
{
	const int w = f->w, h = f->h;
	const uint8_t *d = f->px, *end = d + f->bytes;
	if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || !d || IsBadReadPtr(d, f->bytes)) return false;
	o.assign((size_t)w * h, 0);
	for (int y = 0; y < h; y++) {
		uint8_t* q = &o[(size_t)y * w];
		if (f->packing == 0) { if (d + (y + 1) * w <= end) memcpy(q, d + y * w, w); continue; }
		const int runs = f->packing == 3 ? w / 32 : 1, len = f->packing == 3 ? 32 : w;
		for (int r = 0; r < runs; r++) {
			const uint8_t* p = d + (f->packing == 1 ? ((uint32_t*)d)[y] : ((uint16_t*)d)[y * runs + r]);
			for (int x = 0; x < len;) {
				if (p + 1 >= end + 1 || p < d) break;
				int c, n;
				if (f->packing == 1) c = p[0], n = p[1] + 1, p += 2;
				else c = *p >> 5, n = (*p & 31) + 1, p++;
				const bool raw = c == (f->packing == 1 ? 255 : 7);
				if (raw && p + n > end) break;
				const int k = std::min(n, len - x);
				if (raw) memcpy(q + r * 32 + x, p, k), p += n;
				else memset(q + r * 32 + x, c, k);
				x += n;
			}
		}
	}
	return true;
}
constexpr uint32_t FRAME_VT = 0x63d6bc;
// HotA keeps the frames of its own terrains (Highlands, Wasteland) and some of its creatures in a form of its own: the game
// draws such a picture for us, over black and over white, which tells what is solid.
static bool own_kind(const DefFrame* f) { return *(uint32_t*)&f->vt != FRAME_VT; }
static bool pixels(const Def* d, int g, int f, std::vector<uint8_t>& px, std::vector<uint32_t>* col = nullptr) // palette indices; or 255 with the colours apart
{
	const DefFrame* q = d->group[g]->f[f];
	if (IsBadReadPtr(q, sizeof *q)) return false;
	if (col) col->clear();
	if (!own_kind(q)) return decode(q, px);
	const int W = d->w, H = d->h;
	if (g || W < 1 || H < 1 || W > 1024 || H > 1024 || q->x < 0 || q->y < 0 || q->w < 1 || q->h < 1 || q->x + q->w > W || q->y + q->h > H) return false; // (the game draws nothing but group 0 on the map this way)
	std::vector<uint32_t> b((size_t)W * H, 0), w((size_t)W * H, 0xffffff);
	for (auto* o : { &b, &w }) ((void(__thiscall*)(const Def*, int, int, int, int, int, uint32_t*, int, int, int, int, int, int))0x47b6e0)(d, f, 0, 0, W, H, o->data(), 0, 0, W, H, W * 4, 0);
	px.assign((size_t)q->w * q->h, 0);
	if (col) col->assign(px.size(), 0);
	for (int y = 0; y < q->h; y++)
		for (int x = 0; x < q->w; x++) {
			const uint32_t m = b[(size_t)(q->y + y) * W + q->x + x], n = w[(size_t)(q->y + y) * W + q->x + x];
			const float a = 1 - ((int)(n >> 8 & 255) - (int)(m >> 8 & 255)) / 255.f;
			if (a < .6f) continue; // (a shadow is half see-through)
			auto c = [&](int s) { return (uint32_t)std::min((m >> s & 255) / a, 255.f); };
			px[(size_t)y * q->w + x] = 255;
			if (col) (*col)[(size_t)y * q->w + x] = c(16) | c(8) << 8 | c(0) << 16 | 0xff000000u;
		}
	return true;
}
static bool drawn_tile(const Def* d, int spr, uint32_t* out)
{
	static uint32_t buf[64 * 64];
	constexpr uint32_t NONE = 0x5a010203;
	for (uint32_t& p : buf) p = NONE;
	((void(__thiscall*)(const Def*, int, int, int, int, int, uint32_t*, int, int, int, int, int, int, int))0x47b870)(d, spr, 0, 0, 32, 32, buf, 0, 0, 64, 64, 256, 0, 0);
	for (int y = 0; y < 64; y++)
		for (int x = 0; x < 64; x++) if ((buf[y * 64 + x] != NONE) != (x < 32 && y < 32)) { LOGONCE("%.12s %d can't be drawn (%d,%d)", d->name, spr, x, y); return false; }
	for (int i = 0; i < 1024; i++) {
		const uint32_t c = buf[i / 32 * 64 + i % 32];
		out[i] = (c >> 16 & 255) | (c & 0xff00) | (c & 255) << 16;
	}
	return true;
}
static uint32_t colour(const Def* d, int i) { const uint8_t* p = d->pal24 + 0x1c + i * 3; return p[0] | p[1] << 8 | p[2] << 16 | 0xff000000u; }
static bool bright(const Def* d, int i) { const uint8_t* p = d->pal24 + 0x1c + i * 3; return std::max({ p[0], p[1], p[2] }) > 63; }

static std::unordered_map<uint64_t, Img> s_img;
static std::unordered_map<uint32_t, std::vector<bool>> s_masks; // (pic_key) their solid pixels, from the top: for the mouse
static Shape s_shape[MAX_SHAPES];
static int s_sx, s_sy, s_sh, s_sl;
int g_atlas_gen;
std::atomic<int> g_atlas_layers{ ATLAS_LAYERS };
static bool try_place(int w, int h, Img& m)
{
	if (s_sx + w > ATLAS) s_sx = 0, s_sy += s_sh, s_sh = 0;
	if (s_sy + h > ATLAS) s_sx = s_sy = s_sh = 0, s_sl++;
	static const int few = g_test && getenv("H3HD_ATLAS") ? atoi(getenv("H3HD_ATLAS")) : ATLAS * ATLAS_LAYERS; // (test: it fills up soon)
	const int rows = std::min(few, ATLAS * g_atlas_layers);
	if (s_sl * ATLAS + s_sy + h > rows) return false;
	m.u = s_sx, m.v = s_sy, m.layer = s_sl;
	s_sx += w, s_sh = std::max(s_sh, h);
	return true;
}
static void place(int w, int h, Img& m)
{
	if (try_place(w, h, m)) return;
	logf("sprite atlas full (%u pictures): starting over", (unsigned)s_masks.size());
	s_img.clear(), s_masks.clear(), s_sx = s_sy = s_sh = s_sl = 0, g_atlas_gen++;
	{ std::lock_guard<std::mutex> l(s_mx); s_up.clear(), s_reset = true, s_hold = now(); }
	try_place(w, h, m);
}
static uint64_t name_key(const Def* d)
{
	uint64_t k = 14695981039346656037ull;
	for (int i = 0; i < 12 && d->name[i]; i++) k = (k ^ (uint8_t)d->name[i]) * 1099511628211ull;
	return k;
}
// fire and magic: bright and strongly coloured (the shader has the same rule)
static bool glows(uint32_t c)
{
	const int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255, hi = std::max({ r, g, b }), lo = std::min({ r, g, b });
	return hi > 170 && hi - lo > 90 && !(r > 150 && g < 60 && b < 60);
}
static bool glowing(const Type& t) // fires, portals, wells, lava, and the creatures made of them
{
	switch (t.type) {
	case 12: case 43: case 44: case 45: case 48: case 49: case 60: case 127: case 128: case 157: case 158: return true;
	case 54: return t.sub == 52 || t.sub == 53 || t.sub == 114 || t.sub == 129 || t.sub == 130 || t.sub == 131;
	}
	return false;
}
static bool lamps(int type) { return type == 98 || type == 17 || type == 20 || type == 53 || type == 95 || type == 87 || type == 88 || type == 89 || type == 90 || type == 100 || type == 47; } // someone lives there: lit windows after dark
// Low ground-level props/decals that some map templates leave with flat == 0; force them flat so they never clip in front of heroes.
// What lies flat is drawn after the rivers and roads; but WoG draws all of it before them, and HotA the special grounds (cursed
// ground, magic plains, its sands and ices, clover fields ..).
static bool under_roads(const Type& t)
{
	if (!t.flat) return false;
	if (*(int*)0x40f45b + 0x40f45f == 0x4123d0) return true; // (the painter's first call after the ground)
	return GetModuleHandleA("HotA.dll") && (t.type == 21 || t.type == 46 || t.type == 141 || (t.type >= 222 && t.type <= 231));
}
static bool is_ground_decal(const Type& t)
{
	if (t.visit[0] || t.visit[1]) return false;
	switch (t.type) {
	case 118: case 169: // crater
	case 121: case 172: // frozen lake
	case 124: case 175: // hole
	case 132: case 183: // moss
	case 149: case 193: // sand pit
	case 154: case 198: // tar pit
		return true;
	}
	return false;
}
// HoMM3 8x6 footprint mask bit at offset (dx, dy) from bottom-right anchor (o.x, o.y)
static bool mask_bit(const uint32_t m[2], int dx, int dy)
{
	if (dx < 0 || dx >= 8 || dy < 0 || dy >= 6) return false;
	const int bit = 47 - dy * 8 - dx;
	return (m[bit >> 5] >> (bit & 31) & 1) != 0;
}
static uint32_t foamed(uint32_t c)
{
	const int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255;
	return b > 60 && b > r * 5 / 4 && b >= g ? 0xffd8d0b8 : c;
}
static uint32_t river(uint32_t c) // the purple of mouths and lakes: as our rivers are
{
	const int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255, l = r + g + b;
	return b > r * 5 / 4 && b > g * 5 / 4 ? 0xff000000 | std::min(l * 112 / 380, 255) << 16 | std::min(l * 86 / 380, 255) << 8 | l * 50 / 380 : c;
}
// The game's sea is dark. A mod's may be bright blue (The Succession Wars), and so is the water it paints around what floats there:
// in our sea that is a blue plate, so it stays away.
static bool s_bluesea;
static constexpr bool seablue(uint32_t c) { return (c >> 16 & 255) >= 100 && (c >> 16 & 255) >= (c & 255) * 2 && (c >> 16 & 255) * 2 >= (c >> 8 & 255) * 3; }
static_assert(seablue(0xffb44000) && seablue(0xffff4949) && !seablue(0xff532f13) && !seablue(0xff674727) && !seablue(0xffcfab8b)); // that mod's sea; the game's
static bool afloat(int type) { return type == 11 || type == 13 || type == 29 || type == 52 || type == 59 || type == 82 || type == 85 || type == 86 || type == 92 || type == 147 || type == 161; } // buoy, mapmaker, flotsam, mermaids, bottle, chest, wreck, survivor, sirens, rocks, reefs
static const uint32_t FLAG[9] = { 0xff0000ff, 0xffff5231, 0xff52739c, 0xff299442, 0xff0084ff, 0xffa5298c, 0xffa59c08, 0xff8c7bc6, 0xff848484 }; // ABGR; the last: nobody's

// flag: whose colour the flag pixels get, -2: they are nothing; -3: and the water painted around it is foam (rocks in the sea); -4: and its water is a river's; -5: and its water is left out
static int vent_of(const Def* d) // 1 + which of VENTS; 0: no volcano, or with the smoke it was painted with
{
	if (cfg.volcano <= 0) return 0;
	static std::unordered_map<uint64_t, int> known;
	const auto [it, fresh] = known.try_emplace(name_key(d), 0);
	if (fresh) for (const Vent& v : VENTS) if (!_strnicmp(d->name, v.name, 12)) it->second = 1 + int(&v - VENTS);
	return it->second;
}
static int idle_frames(const Def* d, int native)
{
	if (!era_loaded() || native < 2 || native > 512) return native;
	static std::unordered_map<uint64_t, int> counts;
	auto [it, first] = counts.try_emplace(name_key(d) ^ (uint64_t(native) << 48), native);
	if (first && era_complete(d->name, 0, native)) {
		while (it->second < 512 && era_has(d->name, 0, it->second)) ++it->second;
	}
	return it->second;
}

static const Img* image(const Def* d, int g, int f, int flag, bool mapStack = false, int loopCount = 0)
{
	const int vent = vent_of(d);
	const uint64_t k = name_key(d) * 31 + ((uint64_t)mapStack << 41 | (uint64_t)(vent != 0) << 40 | (uint64_t)g << 24 | (uint64_t)f << 8 | (uint8_t)(flag + 4));
	if (auto it = s_img.find(k); it != s_img.end()) return &it->second;
	if (mapStack && era_loaded()) {
		static std::unordered_map<uint64_t, bool> s_quality;
		auto [it, first] = s_quality.try_emplace(k - (uint64_t(f) << 8), 0);
		if (first) it->second = era_complete(d->name, g, loopCount ? loopCount : frames(d, g));
		const int quality = it->second;
		EraSprite hd;
		EraFrame art{d->name, g, f, 0, 0};
		if (quality && art.readSprite(hd)) {
			Img m;
			m.hdStack = true;
			m.w = hd.w;
			m.h = hd.h;
			// Center the replacement canvas horizontally and keep its bottom on the tile.
			m.ox = hd.x + (int(d->w) - hd.width) / 2;
			m.oy = hd.height - hd.y - hd.h;
			place(m.w + 2, m.h + 2, m);
			SprUpload up{m.u, m.v, uint16_t(m.w+2), uint16_t(m.h+2), m.layer,
				std::vector<uint32_t>((m.w+2)*(m.h+2))};
			++m.u; ++m.v;
			auto& mask = s_masks[pic_key(m.u, m.v, m.layer)];
			mask.assign(hd.pixels.size(), false);
			for (int y = 0; y < hd.h; ++y) for (int x = 0; x < hd.w; ++x) {
				const int at = y*hd.w + x;
				const uint32_t c = hd.pixels[at];
				// Ignore baked shadows, including resampled black specks.
				if ((c >> 24) < 160 || (!(c & 0xffffff) && (c >> 24) < 224)) continue;
				mask[at] = true;
				up.px[(y+1)*up.w + x+1] = c | 0xff000000u;
			}
			std::lock_guard<std::mutex> l(s_mx);
			s_up.push_back(std::move(up));
			return &(s_img[k] = m);
		}
	}
	if (mapStack) f %= frames(d, g); // never index a native DEF with an extended HD frame
	const DefFrame* q = d->group[g]->f[f];
	Img m;
	std::vector<uint8_t> px;
	std::vector<uint32_t> col;
	if (!pixels(d, g, f, px, &col)) { LOGONCE("sprite %.12s %d %d can't be read", d->name, g, f); return &(s_img[k] = m); }
	if (vent) for (int y = 0; y < q->h && q->y + y < VENTS[vent - 1].cut; y++) std::fill_n(px.begin() + (size_t)y * q->w, q->w, (uint8_t)0);
	int foot = 0; // the lowest row with the water, so what's left stands in ours, not above it
	if (flag == -5) {
		size_t all = 0, sea = 0;
		for (size_t i = 0; i < px.size(); i++) if (px[i] > 7) all++, sea += seablue(colour(d, px[i])), foot = int(i / q->w);
		if (sea * 8 > all * 7) flag = -4; // (a reef that is but a shade in the water)
	}
	auto solid = [&](uint8_t p) { // 0..7: nothing, shadows (ours are real) and the flag by their bright colours; many pictures have dark colours of their own there
		if (flag == -5 && seablue(colour(d, p))) return false;
		if (p > 7) return true;
		return p && (!bright(d, p) || (p == 5 && flag >= -1));
	};
	std::vector<size_t> lone; // single pixels around a picture: what was left of its shadow's edge
	for (int y = 0; y < q->h; y++)
		for (int x = 0; x < q->w; x++) {
			if (!solid(px[(size_t)y * q->w + x])) continue;
			int n = 0;
			for (int b = std::max(y - 1, 0); b <= std::min(y + 1, q->h - 1); b++) for (int a = std::max(x - 1, 0); a <= std::min(x + 1, q->w - 1); a++) n += solid(px[(size_t)b * q->w + a]);
			if (n < 2) lone.push_back((size_t)y * q->w + x);
		}
	for (size_t i : lone) px[i] = 0;
	int x0 = q->w, y0 = q->h, x1 = -1, y1 = -1;
	for (int y = 0; y < q->h; y++)
		for (int x = 0; x < q->w; x++)
			if (solid(px[(size_t)y * q->w + x])) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
	if (x1 < 0) return &(s_img[k] = m);
	m.w = x1 - x0 + 1, m.h = y1 - y0 + 1, m.ox = q->x + x0, m.oy = q->H - (q->y + std::max(y1, foot) + 1);
	place(m.w + 2, m.h + 2, m);
	SprUpload up{ m.u, m.v, uint16_t(m.w + 2), uint16_t(m.h + 2), m.layer, std::vector<uint32_t>((size_t)(m.w + 2) * (m.h + 2)) };
	m.u++, m.v++;
	uint32_t sum[3] = {};
	auto& mask = s_masks[pic_key(m.u, m.v, m.layer)];
	mask.assign((size_t)m.w * m.h, false);
	for (int y = 0; y < m.h; y++)
		for (int x = 0; x < m.w; x++) {
			const uint8_t p = px[(size_t)(y0 + y) * q->w + x0 + x];
			if (!solid(p)) continue;
			const uint32_t c = !col.empty() ? col[(size_t)(y0 + y) * q->w + x0 + x] : p == 5 && flag >= -1 && bright(d, p) ? FLAG[flag < 0 || flag > 7 ? 8 : flag] : flag == -3 ? foamed(colour(d, p)) : flag == -4 ? river(colour(d, p)) : colour(d, p);
			up.px[(size_t)(y + 1) * up.w + x + 1] = c, mask[(size_t)y * m.w + x] = true;
			if (p != 5 && glows(c)) m.ex += m.ox + x, m.ey += m.oy + m.h - 1 - y, m.emit++, sum[0] += c & 255, sum[1] += c >> 8 & 255, sum[2] += c >> 16 & 255;
		}
	if (!mapStack) EraFrame{d->name, g, f, q->W, q->H}.paint(up.px.data() + up.w + 1,
		m.ox, q->y + y0, m.w, m.h, up.w, flag >= -1 ? px.data() + y0 * q->w + x0 : nullptr, q->w);
	if (m.emit) {
		m.ex /= m.emit, m.ey /= m.emit;
		for (int k = 0; k < 3; k++) m.glow |= (uint32_t)(sum[k] / m.emit) << (8 * k);
	}
	std::lock_guard<std::mutex> l(s_mx);
	s_up.push_back(std::move(up));
	return &(s_img[k] = m);
}

bool atlas_solid(const Spr& s, int x, int y)
{
	if (s.fx & 128) x = s.w - 1 - x;
	if (x < 0 || y < 0 || x >= s.w || y >= s.h) return false;
	const auto m = s_masks.find(pic_key(s.u, s.v, s.layer));
	return m != s_masks.end() && m->second.size() == (size_t)s.w * s.h && m->second[(size_t)(s.h - 1 - y) * s.w + x];
}
Img atlas_add(const uint32_t* px, int w, int h)
{
	Img m;
	m.w = w, m.h = h;
	place(w + 2, h + 2, m);
	SprUpload up{ m.u, m.v, uint16_t(w + 2), uint16_t(h + 2), m.layer, std::vector<uint32_t>((size_t)(w + 2) * (h + 2)) };
	m.u++, m.v++;
	auto& mask = s_masks[pic_key(m.u, m.v, m.layer)];
	mask.assign((size_t)w * h, false);
	uint32_t sum[3] = {};
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			const uint32_t c = px[(size_t)y * w + x];
			up.px[(size_t)(y + 1) * up.w + x + 1] = c, mask[(size_t)y * w + x] = c >> 24 > 127;
			if (c >> 24 > 60 && glows(c)) m.ex += x, m.ey += h - 1 - y, m.emit++, sum[0] += c & 255, sum[1] += c >> 8 & 255, sum[2] += c >> 16 & 255;
		}
	if (m.emit) {
		m.ex /= m.emit, m.ey /= m.emit;
		for (int k = 0; k < 3; k++) m.glow |= (uint32_t)(sum[k] / m.emit) << (8 * k);
	}
	std::lock_guard<std::mutex> l(s_mx);
	s_up.push_back(std::move(up));
	return m;
}

// ---------------------------------------------------------------- how deep a picture is
// The game's masks tell which tiles a thing stands on; the picture shows its front, and its top above that. So a pixel's
// place is known but for how it is shared between depth and height: from the front edge on the ground it leans back, to
// the middle of the blocked tiles at the top. Its back, which the picture can't show, goes down behind that: for shadows.
struct Column { float base, mid, back, top; bool any, stands; };
template <class F> static void make_shape(Shape& s, int W, int H, bool flat, const int* lo, const int* hi, F solid) // lo, hi: blocked rows per column of tiles, from below; hi < lo: none
{
	s.w = W, s.h = H;
	Column c[SHAPE] = {};
	for (int i = 0; i < SHAPE; i++) {
		const int x0 = i * W / SHAPE, x1 = std::max(x0 + 1, (i + 1) * W / SHAPE);
		int low = H, top = -1;
		for (int x = x0; x < x1; x++)
			for (int u = 0; u < H; u++) if (solid(x, u)) low = std::min(low, u), top = std::max(top, u);
		const int t = std::min((x0 + x1) / 64, W / 32 - 1);
		if (!(c[i].any = top >= 0)) continue;
		c[i].top = top + 1.f;
		if (hi[t] < lo[t]) continue;
		const float d0 = lo[t] * 32.f, d1 = (hi[t] + 1) * 32.f;
		if (low >= d1) continue;
		c[i].stands = true;
		c[i].base = std::clamp((float)low, d0, d1 - 8);
		c[i].back = d1 - c[i].base;
		c[i].mid = std::min(c[i].back / 2, (c[i].top - c[i].base) * .45f);
	}
	int stands = 0;
	for (const Column& q : c) stands += q.stands;
	for (int i = 0; i < SHAPE; i++) { // what hangs over or has no block at all
		if (!c[i].any || c[i].stands) continue;
		if (!stands) { int low = 0; for (; low < H && !solid(std::min(i * W / SHAPE, W - 1), low);) low++; c[i].base = (float)std::min(low, (int)c[i].top), c[i].mid = 4, c[i].back = 12; continue; }
		int a = i, b = i;
		while (a >= 0 && !c[a].stands) a--;
		while (b < SHAPE && !c[b].stands) b++;
		const Column &p = c[a >= 0 ? a : b], &q = c[b < SHAPE ? b : a];
		const float t = a >= 0 && b < SHAPE ? float(i - a) / (b - a) : 0;
		c[i].base = p.base + (q.base - p.base) * t, c[i].mid = p.mid + (q.mid - p.mid) * t, c[i].back = p.back + (q.back - p.back) * t;
	}
	Column e[SHAPE];
	for (int i = 0; i < SHAPE; i++) { // no steps between neighbours
		float sum[3] = {}, n = 0;
		for (int k = std::max(i - 2, 0); k <= std::min(i + 2, SHAPE - 1); k++) if (c[k].any) sum[0] += c[k].base, sum[1] += c[k].mid, sum[2] += c[k].back, n++;
		e[i] = c[i];
		if (n) e[i].base = sum[0] / n, e[i].mid = sum[1] / n, e[i].back = sum[2] / n;
		else e[i].base = (float)H;
	}
	float wall[SHAPE] = {}; // the front without its porches and steps: those are low, the roof above goes straight on
	for (int i = 0; i < SHAPE; i++) {
		float n = 0;
		const int r = std::min({ 7, i, SHAPE - 1 - i }); // (as much on both sides: what runs slantwise keeps its line)
		for (int k = i - r; k <= i + r; k++) if (c[k].any) wall[i] += e[k].base, n++;
		wall[i] = n ? wall[i] / n : e[i].base;
	}
	float foot = 1e9f;
	for (int i = 0; i < SHAPE; i++) if (c[i].any && (c[i].stands || !stands)) foot = std::min(foot, e[i].base);
	s.foot = (uint16_t)(foot < 1e9f ? foot + .5f : 0);
	for (int j = 0; j < SHAPE; j++)
		for (int i = 0; i < SHAPE; i++) {
			const float u = (j + .5f) * H / SHAPE;
			const Column& q = e[i];
			float a = u, b = u;
			if (!flat && u > q.base) {
				const float t = std::min((u - q.base) / std::max(q.top - q.base, 1.f), 1.f);
				a = std::min(q.base + (wall[i] - q.base) * std::min((u - q.base) / 48, 1.f) + q.mid * t, u);
				b = std::max(q.base + q.back - (q.back - q.mid) * t, a);
			}
			const float v[3] = { a, b, q.base };
			for (int k = 0; k < 3; k++) s.d[j * SHAPE + i][k] = (uint8_t)std::clamp(v[k] + .5f, 0.f, 255.f);
		}
}
static std::unordered_map<uint64_t, int> s_shapes;
static int s_shape_n;
int shape_add(const Shape& s)
{
	const int n = s_shape_n++;
	std::lock_guard<std::mutex> l(s_mx);
	s_newshapes.push_back({ shape_slot(n), s_shape[shape_slot(n)] = s });
	return n;
}
bool shape_live(int n) { return n >= s_shape_n - MAX_SHAPES + 64; } // (the oldest make room)
static int shape_for(const Def* d, int g, const Type* t) // t null: a hero or boat, on the middle tile of its lowest row
{
	const bool flat = t && (t->flat || is_ground_decal(*t));
	uint64_t k = name_key(d) * 31 + g;
	if (t) k ^= ((uint64_t)t->pass[0] << 7 ^ (uint64_t)t->pass[1] << 29) * 0x9e3779b97f4a7c15ull ^ (uint64_t)flat;
	if (auto it = s_shapes.find(k); it != s_shapes.end() && shape_live(it->second)) return shape_slot(it->second);
	int lo[8], hi[8];
	const int tw = std::clamp(d->w / 32, 1, 8), th = std::clamp(d->h / 32, 1, 6);
	for (int c = 0; c < 8; c++) {
		lo[c] = 0, hi[c] = -1;
		if (!t) { if (c == tw / 2) hi[c] = 0; continue; }
		bool first = true;
		for (int r = 0; r < th && c < tw; r++) {
			const int bit = 47 - r * 8 - (tw - 1 - c);
			if (!(t->pass[bit >> 5] >> (bit & 31) & 1) || (t->visit[bit >> 5] >> (bit & 31) & 1)) { if (first) lo[c] = r, first = false; hi[c] = r; }
		}
	}
	std::vector<uint8_t> all((size_t)d->w * d->h), px;
	for (int f = 0; f < std::min(frames(d, g), 8); f++) {
		const DefFrame* q = d->group[g]->f[f];
		if (!pixels(d, g, f, px)) continue;
		for (int y = 0; y < q->h; y++)
			for (int x = 0; x < q->w; x++)
				if (px[(size_t)y * q->w + x] > 7) if (const int X = q->x + x, Y = q->y + y; X >= 0 && Y >= 0 && X < d->w && Y < d->h) all[(size_t)Y * d->w + X] = 1;
	}
	Shape s;
	make_shape(s, d->w, d->h, flat, lo, hi, [&](int x, int u) { return all[(size_t)(d->h - 1 - u) * d->w + x] != 0; });
	return shape_slot(s_shapes[k] = shape_add(s));
}
uint32_t scene_no() { static uint32_t no; return ++no; }

// ---------------------------------------------------------------- the ground
static std::shared_ptr<MapData> s_map;
static uint64_t s_map_hash;
static int s_terrain = 0x504, s_heroes = 0x534, s_boats = 0x3bc, s_foam = 0x3d8, s_boatflags = 0x3f4; // sprite tables in the map manager; HotA's (find_tables)

static void find_tables(const char* adv) // where this version keeps them: by the names of their first sprites
{
	auto look = [&](const char* name, int& at_) {
		for (int o = 0x40; o < 0x900; o += 4) {
			const Def* d = *(Def**)(adv + o);
			if (is_def(d) && !_strnicmp(d->name, name, 12)) { at_ = o; return; }
		}
		logf("no table with %s", name), at_ = 0;
	};
	look("dirttl.def", s_terrain), GetModuleHandleA("HotA.dll") ? look("ah00_.def", s_heroes) : void(s_heroes = 0), look("ab01_.def", s_boats), look("abm01_.def", s_foam), look("abf01l.def", s_boatflags);
	int sea[3] = {};
	if (const Def* d = s_terrain ? *(Def**)(adv + s_terrain + T_WATER * 4) : nullptr; is_def(d)) for (int i = 229; i <= 240; i++) for (int k = 0; k < 3; k++) sea[k] += colour(d, i) >> 8 * k & 255;
	s_bluesea = seablue(sea[0] / 12 | sea[1] / 12 << 8 | sea[2] / 12 << 16);
	logf("sprite tables: ground %x, heroes %x, boats %x %x %x; sea %d %d %d", s_terrain, s_heroes, s_boats, s_foam, s_boatflags, sea[0] / 12, sea[1] / 12, sea[2] / 12);
}

// HotA's airships: boats of kind 100 and up, whose sprites it keeps in a place of its own. So by their names, as the map's are
// (the game has them loaded; asked once, and then they stay).
constexpr int AIR = 100;
static const Def* named(const char* name)
{
	static std::unordered_map<std::string, const Def*> known;
	const auto it = known.find(name);
	if (it != known.end()) return it->second;
	const Def* d = ((const Def*(__fastcall*)(const char*))0x55c9c0)(name);
	if (!is_def(d) || _strnicmp(d->name, name, 12)) logf("no sprite %s", name), d = nullptr; // (it gives another one then)
	return known[name] = d;
}
static const Def* ship_of(const char* adv, int kind)
{
	if (kind < AIR) return s_boats ? *(Def**)(adv + s_boats + kind * 4) : nullptr;
	char n[16];
	sprintf_s(n, "AAir%02d.def", kind - AIR);
	return named(n);
}
static const Def* ship_flag(const char* adv, int kind, int owner)
{
	if (kind < AIR) return s_boatflags ? *(Def**)(adv + s_boatflags + (kind * 8 + owner) * 4) : nullptr;
	char n[16];
	sprintf_s(n, "AAirF%02d%c.def", kind - AIR, "LGRDBPWK"[owner & 7]); // (as the ships' flags are: abf01l, abf01g ..)
	return named(n);
}
// Its pictures: 0..9 it rises by 64 pixels, 10..34 it flies, 35..44 it comes down, 46..51 low over the ground, for a single tile.
// t: how long it's under way, first and left: the way's length and what's left of it, in pixels.
static int air_frame(double t, float first, float left)
{
	const int n = (int)(t / .036);
	if (first <= 32) return 46 + n % 6;
	const int down = (int)((64 - left) / 6.4f);
	return n < 10 && n < 10 - down ? n : down > 0 ? 35 + std::min(down, 9) : 10 + n % 25;
}
static int air_height(int frame, bool moving) // of its flag, which is a sprite of its own: this much lower than in flight
{
	if (!moving) return 64;
	static const uint8_t UP[10] = { 58, 52, 46, 40, 34, 28, 22, 16, 10, 5 };
	return frame < 10 ? UP[frame] : frame < 35 ? 0 : frame < 45 ? UP[44 - frame] : 61;
}

// Without HotA, a hero's picture goes by the class alone, and plugins put more classes in just there: so the game's own lines
// look it up, at 0x410180 (esi: the hero, edi: the map manager), and we come back where it has it (eax)
static void* s_ask;
static __declspec(naked) void asked()
{
	__asm {
		cmp s_ask, 0
		jne ours
		mov ecx, [eax + 28h]
		test ecx, ecx
		push 41018fh
		ret
	ours:
		mov esp, s_ask
		mov s_ask, 0
		pop ebp
		pop ebx
		pop edi
		pop esi
		ret
	}
}
static __declspec(naked) const Def* __cdecl ask_body(const char* adv, const char* hero)
{
	__asm {
		push esi
		push edi
		push ebx
		push ebp
		mov edi, [esp + 20]
		mov esi, [esp + 24]
		mov s_ask, esp
		push 410180h
		ret
	}
}
static bool can_ask()
{
	static const bool ok = at<uint16_t>(0x410180) == 0x4e8b && at<uint32_t>(0x41018a) == 0x8528488b && at<uint8_t>(0x41018e) == 0xc9 && hook(0x41018a, asked, 5);
	return ok;
}

// A plugin with more kinds of ground keeps their sprites elsewhere, or under other names (ERA: JS - New Terrains). So the game's own
// painter paints that tile (0x412860, by whoever calls it now), and we take the sprite where it would draw it (0x47b870)
typedef void(__thiscall* tile_t)(const Def*, int, int, int, int, int, void*, int, int, int, int, int, int, int);
static tile_t o_tile;
static const Def* s_tile;
static int s_tile_no = -1;
static void __fastcall h_tile(const Def* d, int, int f, int sx, int sy, int w, int h, void* buf, int x, int y, int W, int H, int pitch, int mirror, int flip)
{
	if (s_tile_no != -2) { o_tile(d, f, sx, sy, w, h, buf, x, y, W, H, pitch, mirror, flip); return; }
	s_tile = d, s_tile_no = f;
}
static const Def* ask_tile(const char* adv, int x, int y, int z, int& f)
{
	static const bool ok = at<uint8_t>(0x40f404) == 0xe8 && at<uint32_t>(0x40f3fb) == 0x03575051 && hook_over(0x47b870, h_tile, o_tile);
	if (!ok) { LOGONCE("the ground can't be asked for"); return nullptr; }
	s_tile = nullptr, s_tile_no = -2;
	((void(__thiscall*)(const char*, int, int, int, int, int))(0x40f409 + at<int>(0x40f405)))(adv, x, y, z, 5, 5);
	f = s_tile_no, s_tile_no = -1;
	return s_tile;
}

// A river's mouth is a thing on the map, not a tile. As a part of the ground its water, mud or lava is the river's. What's liquid
// in it is what changes from picture to picture. Empty: not one I know, drawn as any thing.
static const std::vector<uint32_t>& mouth(const Def* d)
{
	static std::unordered_map<uint64_t, std::vector<uint32_t>> known;
	const auto [it, first] = known.try_emplace(name_key(d));
	std::vector<uint32_t>& m = it->second;
	if (!first || frames(d) < 2 || d->w < 32 || d->h < 32 || d->w % 32 || d->h % 32) return m;
	const auto is = [&](const char* s) { return !_strnicmp(d->name, s, 3); };
	const uint32_t liquid = is("clr") || is("ice") ? LIQ_WATER : is("mud") ? LIQ_MUD : is("lav") ? LIQ_LAVA : 0;
	std::vector<uint8_t> px;
	for (int n = 0; liquid && n < frames(d); n++) {
		const DefFrame* f = d->group[0]->f[n];
		if (!decode(f, px)) { m.clear(); break; }
		if (!n) m.assign((size_t)d->w * d->h, 0);
		for (int y = std::max(0, -f->y); y < f->h && f->y + y < d->h; y++)
			for (int x = std::max(0, -f->x); x < f->w && f->x + x < d->w; x++) {
				const int p = px[(size_t)y * f->w + x];
				uint32_t& to = m[(size_t)(f->y + y) * d->w + f->x + x];
				const uint32_t c = colour(d, p) & 0xffffff;
				if (!n && p > 7) to = c | (uint32_t)LIQ_NONE << 24;
				else if (n && to && c != (to & 0xffffff)) to = (to & 0xffffff) | liquid << 24;
			}
	}
	if (!m.empty()) EraFrame{d->name, 0, 0, d->w, d->h}.paint(m.data(), 0, 0, d->w, d->h, d->w, nullptr, 0, true);
	return m;
}
static void put_mouths(MapData& d, const std::vector<const Obj*>& mouths, const Def* const* defs)
{
	std::map<std::tuple<uint64_t, int, int>, uint16_t> have;
	for (const Obj* o : mouths) {
		const Def* q = defs[o->type];
		if (!is_def(q) || mouth(q).empty()) continue;
		const std::vector<uint32_t>& art = mouth(q);
		const int w = q->w / 32, h = q->h / 32; // (its lower right tile is the object's)
		for (int i = 0; i < w * h; i++) {
			const int x = o->x - w + 1 + i % w, y = o->y - h + 1 + i / w;
			if (x < 0 || y < 0 || x >= d.w || y >= d.h || (o->z & 15) >= d.levels) continue;
			uint16_t& c = d.cell[((size_t)((o->z & 15) * d.h + y) * d.w + x) * 4 + 1];
			const auto [it, first] = have.try_emplace({ name_key(q), i, c }, c);
			if (first) {
				uint32_t t[1024];
				bool any = false;
				for (int k = 0; k < 1024; k++) {
					const int X = k & 31, Y = k >> 5;
					t[k] = art[(size_t)(i / w * 32 + Y) * q->w + i % w * 32 + X];
					if (t[k]) any = true;
					else if (c) t[k] = d.px[((size_t)(c & 0x3fff) - 1) * 1024 + (c & 0x8000 ? 31 - Y : Y) * 32 + (c & 0x4000 ? 31 - X : X)]; // the river it lies on
				}
				if (any) d.px.insert(d.px.end(), t, t + 1024), it->second = (uint16_t)++d.n;
			}
			c = it->second;
		}
	}
}

static void check_map(const char* adv)
{
	const char* m = *(char**)(adv + 0x5c);
	const int size = *(int*)(m + 0xd4), levels = *(uint8_t*)(m + 0xd8) ? 2 : 1;
	const Tile* t = *(Tile**)(m + 0xd0);
	uint64_t k = size * 2 + levels;
	for (int i = 0, n = size * size * levels; i < n; i++) k = (k ^ *(uint64_t*)&t[i].land ^ (uint64_t)t[i].mirror << 56) * 1099511628211ull;
	const Obj* objs = *(Obj**)(m + 0x14);
	const Type* types = *(Type**)(m + 4);
	std::vector<const Obj*> mouths;
	for (size_t i = 0, n = *(Obj**)(m + 0x18) - objs; i < n; i++)
		if (types[objs[i].type].type == 143) mouths.push_back(&objs[i]), k = (k ^ *(uint32_t*)&objs[i].x ^ (uint64_t)objs[i].type << 32) * 1099511628211ull;
	if (s_map && k == s_map_hash) return;
	s_map_hash = k;
	find_tables(adv);
	auto d = std::make_shared<MapData>();
	static uint32_t id;
	d->id = ++id, d->w = d->h = size, d->levels = levels;
	d->cell.resize((size_t)size * size * levels * 4);
	// kind: 0 land, 1..4 rivers, 5.. roads
	std::unordered_map<uint32_t, uint16_t> have;
	auto tile = [&](int kind, int sub, int spr, int mirror, int i) -> uint16_t {
		const uint32_t key = kind << 16 | sub << 8 | spr;
		auto it = have.find(key);
		if (it == have.end()) {
			const int o = kind == 0 ? s_terrain + sub * 4 : kind == 1 ? 0x88 + sub * 4 : 0x9c + sub * 4;
			const Def* def = kind || s_terrain ? *(Def**)(adv + o) : ask_tile(adv, i % size, i / size % size, i / size / size, spr);
			std::vector<uint8_t> px;
			uint16_t at_ = 0;
			if (is_def(def) && spr >= 0 && spr < frames(def) && decode(def->group[0]->f[spr], px)) {
				const DefFrame* f = def->group[0]->f[spr];
				at_ = (uint16_t)++d->n;
				d->px.resize((size_t)d->n * 1024);
				uint32_t* out = &d->px[(size_t)(d->n - 1) * 1024];
				if (!own_kind(f) || kind || !drawn_tile(def, spr, out)) for (int y = 0; y < f->h; y++)
					for (int x = 0; x < f->w; x++) {
						const int p = px[(size_t)y * f->w + x], X = f->x + x, Y = f->y + y;
						if ((kind && p < 8) || X < 0 || Y < 0 || X > 31 || Y > 31) continue;
						int a = LIQ_NONE; // the ranges the palette animation turns, and the sea's main colour (228)
						if (kind == 0 && sub == T_WATER && ((p >= 228 && p <= 240) || (p >= 242 && p <= 254))) a = LIQ_WATER;
						if (kind == 0 && sub == T_LAVA && p >= 246 && p <= 254) a = LIQ_LAVA;
						if (kind == 1 && sub == 1 && p >= 183 && p <= 200) a = LIQ_WATER;
						if (kind == 1 && sub == 2) a = LIQ_ICE;
						if (kind == 1 && sub == 3 && ((p >= 183 && p <= 188) || (p >= 228 && p <= 245))) a = LIQ_MUD;
						if (kind == 1 && sub == 4 && p >= 240 && p <= 248) a = LIQ_LAVA;
						out[Y * 32 + X] = (colour(def, p) & 0xffffff) | (uint32_t)a << 24;
					}
				EraFrame{def->name, 0, spr, f->W, f->H}.paint(out, 0, 0, 32, 32, 32, nullptr, 0, true);
			}
			it = have.emplace(key, at_).first;
		}
		return it->second ? it->second | (mirror & 3) << 14 : 0;
	};
	for (int i = 0, n = size * size * levels; i < n; i++) {
		uint16_t* c = &d->cell[(size_t)i * 4];
		c[0] = tile(0, t[i].land, t[i].lspr, t[i].mirror, i);
		c[1] = t[i].river > 0 ? tile(1, t[i].river, t[i].rspr, t[i].mirror >> 2, i) : 0;
		c[2] = t[i].road > 0 ? tile(2, t[i].road, t[i].dspr, t[i].mirror >> 4, i) : 0;
		c[3] = t[i].land;
	}
	put_mouths(*d, mouths, *(const Def***)(m + 0x24));
	const double t0 = now();
	for (int l = 0; l < levels; l++) make_land(*d, l);
	logf("map %u: %d x %d, %d levels, %d ground tiles, surface made in %.0f ms", d->id, size, size, levels, d->n, (now() - t0) * 1000);
	s_map = d;
}

// ---------------------------------------------------------------- everything in sight
struct Key { int flat, y, late, x; uint32_t i; }; // flat: 2 below the rivers and roads, 1 above them, 0 it stands
static bool operator<(const Key& a, const Key& b)
{
	if (a.flat != b.flat) return a.flat > b.flat;
	if (a.y != b.y) return a.y < b.y;
	if (a.late != b.late) return a.late < b.late;
	return a.x != b.x ? a.x < b.x : a.i < b.i;
}
// By rows, but where things share a tile as the game paints them: it goes by where each column of them touches the ground,
// so a row of trees can stand before the mountain whose foot is on the same row. (Where two are entwined: as on most tiles.)
// In our view a picture reaches further north than its tiles, over things the game never compares it with: those stay in the
// order of their rows, unless that breaks one of the game's own.
static void painted_order(std::vector<Key>& o, std::vector<uint32_t>& over, const std::vector<Spr>& l, float reach) // over: lower one | upper one << 16; reach: px of the ground a px of height hides
{
	std::sort(o.begin(), o.end()), std::sort(over.begin(), over.end());
	const int n = (int)o.size();
	struct Rule { int a, b; bool ours, gone; }; // a before b
	std::vector<Rule> rules;
	std::vector<int> rank(n), waits(n);
	std::vector<char> done(n);
	for (int r = 0; r < n; r++) rank[o[r].i] = r;
	for (auto q = over.begin(), e = q; q != over.end(); q = e) {
		e = std::upper_bound(q, over.end(), *q);
		const auto back = std::equal_range(over.begin(), over.end(), *q >> 16 | *q << 16);
		const int a = rank[*q & 0xffff], b = rank[*q >> 16], more = int(e - q) - int(back.second - back.first);
		if (more > 0 || (!more && a < b)) rules.push_back({ a, b });
	}
	for (int b = 0; b < n; b++) {
		const Spr& s = l[o[b].i];
		if (o[b].flat || o[b].i >= 0x10000) continue;
		const float top = s.y - (s.oy + s.h) * reach, x0 = s.x + s.ox, x1 = x0 + s.w;
		for (int a = b - 1; a >= 0 && !o[a].flat && l[o[a].i].y > top; a--) {
			const Spr& q = l[o[a].i];
			if (q.x + q.ox >= x1 || q.x + q.ox + q.w <= x0 || q.y - q.oy * reach <= top || o[a].i >= 0x10000) continue;
			if (!std::binary_search(over.begin(), over.end(), o[a].i | o[b].i << 16) && !std::binary_search(over.begin(), over.end(), o[b].i | o[a].i << 16)) rules.push_back({ a, b, true });
		}
	}
	std::vector<std::vector<int>> after(n), before(n);
	for (int i = 0; i < (int)rules.size(); i++) after[rules[i].a].push_back(i), before[rules[i].b].push_back(i), waits[rules[i].b]++;
	std::priority_queue<int, std::vector<int>, std::greater<int>> free_;
	auto drop = [&](Rule& q) { if (!q.gone) { q.gone = true; if (!--waits[q.b]) free_.push(q.b); } };
	for (int r = 0; r < n; r++) if (!waits[r]) free_.push(r);
	std::vector<Key> out;
	out.reserve(n);
	for (int first = 0; (int)out.size() < n;) {
		if (!free_.empty()) {
			const int r = free_.top();
			free_.pop(), done[r] = 1, out.push_back(o[r]);
			for (int i : after[r]) drop(rules[i]);
			continue;
		}
		// Nothing is free: a ring of them. Back from the first one left until one comes again; then one rule in that ring goes: ours, the
		// one between the farthest two, or else the game's that is most against the rows.
		while (done[first]) first++;
		std::vector<int> way, was(n, -1);
		int r = first;
		while (was[r] < 0) {
			was[r] = (int)way.size();
			for (int i : before[r]) if (!rules[i].gone) { way.push_back(i); break; }
			r = rules[way.back()].a;
		}
		int worst = way[was[r]];
		auto cost = [&](const Rule& q) { return q.ours ? 1 << 20 | (q.b - q.a) : q.a - q.b; };
		for (size_t k = was[r]; k < way.size(); k++) if (cost(rules[way[k]]) > cost(rules[worst])) worst = way[k];
		drop(rules[worst]);
	}
	o.swap(out);
}

static int s_stride; // the walking hero's picture
static struct { double since; int x, y; float first = -1, left; } s_way; // when it left, where to, the way's length and what's left of it (pixels)
constexpr int AIR_LOW = 64; // (an airship's flag, landed: this far down)
static std::shared_ptr<World> gather(const char* adv, int X, int Y, int Z)
{
	auto w = std::make_shared<World>();
	const uint32_t no = scene_no();
	w->no = no, w->t = now(), w->map = s_map, w->z = Z;
	const MapData& map = *s_map;
	const short* r = (short*)(*(char**)(*(char**)(adv + 0x44) + 0x50) + 0x18); // the map's rectangle in the interface
	w->rx = r[0], w->ry = r[1], w->rw = r[2], w->rh = r[3];
	const int fx = *(int*)(adv + 0xf4), fy = *(int*)(adv + 0xf8); // scrolled by this much inside a tile
	w->cx = X * 32.f - fx + w->rx + w->rw / 2.f, w->cy = Y * 32.f - fy + w->rh / 2.f;
	w->day = *(uint16_t*)(MAINP + 0x1f63e);
	const float ground = land_height(map.land[Z], w->cx, w->cy);
	Camera cam = camera_for(w->cx, w->cy, ground, w->rw, w->rh);
	{
		const float vx = w->cx, vy = w->cy, room = std::clamp(cfg.edge_room, 0.f, 1.f);
		static struct { uint32_t map = 0; int z = 0; float x, y, hx, hy; } home; // where the game last put a hero in the middle
		static float was[2];
		const bool jump = fabsf(vx - was[0]) > 96 || fabsf(vy - was[1]) > 96 || home.map != map.id || home.z != Z; // chosen, or its turn; else it walks
		was[0] = vx, was[1] = vy;
		if (const int id = *(int*)(PLAYER + 4); id != -1 && (jump || *(int*)(adv + 0x1fc) >= 5)) {
			const short* h = (short*)(MAINP + *(uint32_t*)0x4317ee + id * 0x492);
			const float hx = h[0] * 32.f - fx + 16, hy = h[1] * 32.f - fy + 16;
			if (h[2] == Z && fabsf(vx - hx) < 48 && fabsf(vy - hy) < 48) home = { map.id, Z, vx, vy, hx, hy };
		}
		Camera at = cam;
		camera_edges(cam, map.w, map.h, room);
		if (cfg.hero_center && home.map == map.id && home.z == Z) {
			at.tx = home.x, at.ty = home.y, camera_edges(at, map.w, map.h, room);
			cam.tx = camera_held(vx, cam.tx, home.x, at.tx, home.hx), cam.ty = camera_held(vy, cam.ty, home.y, at.ty, home.hy);
		}
		w->cx = cam.tx, w->cy = cam.ty;
	}
	int x0, y0, x1, y1;
	camera_window(cam, x0, y0, x1, y1);
	x0 = std::max(x0, 0), y0 = std::max(y0, 0), x1 = std::min(x1, map.w), y1 = std::min(y1, map.h);
	w->wx = x0, w->wy = y0, w->wn = std::max(x1 - x0, 0), w->wm = std::max(y1 - y0, 0);

	const char* m = *(char**)(adv + 0x5c);
	const Type* types = *(Type**)(m + 4);
	const Obj* objs = *(Obj**)(m + 0x14);
	Def* const* defs = *(Def***)(m + 0x24);
	const uint32_t nobj = (*(uint32_t*)(m + 0x18) - *(uint32_t*)(m + 0x14)) / sizeof(Obj);
	const Tile* tiles = *(Tile**)(m + 0xd0) + (size_t)Z * map.w * map.h;
	const uint16_t* fog = at<uint16_t*>(0x698a48) + (size_t)Z * map.w * map.h;
	const uint8_t eye = at<uint8_t>(0x69cd08);
	const uint32_t counter = *(uint32_t*)(adv + 0x100);
	const char* heroes = MAINP + *(uint32_t*)0x4317ee;
	static int bearer = -1; // the hero with the torch: whom the player at the screen chose last, also while a window is open or others move
	if (const int id = *(int*)(PLAYER + 4); id != -1 && eye & 1 << *(uint8_t*)(heroes + id * 0x492 + 0x22)) bearer = id;

	w->fog.resize((size_t)map.w * map.h);
	for (size_t i = 0; i < w->fog.size(); i++) w->fog[i] = (uint8_t)fog[i] & eye ? 0 : 255;

	std::vector<Spr> list;
	std::vector<Key> order;
	auto put = [&](const Def* d, int g, int f, int flag, const Type* t, float x, float y, int fxs, int type, uint32_t uid, Key k, const Def* body = nullptr, int idleCount = 0) {
		if (!is_def(d) || !frames(d, g)) return;
		const bool unit = type == 54 || (type == 0x22 && !(uid & 3));
		const int count = idleCount ? idleCount : frames(d, g);
		const Img* i = image(d, g, f % count, flag, unit, count);
		if (!i->w) return;
		bool known = false; // (nothing of it explored: not there, not even its shadow)
		for (int ty = (int)floorf((y - i->oy - i->h) / 32); ty <= (int)floorf((y - i->oy - 1) / 32) && !known; ty++)
			for (int tx = (int)floorf((x + i->ox) / 32); tx <= (int)floorf((x + i->ox + i->w - 1) / 32) && !known; tx++)
				known = tx >= 0 && ty >= 0 && tx < map.w && ty < map.h && !w->fog[(size_t)ty * map.w + tx];
		if (!known) return;
		Spr s = { x, y, i->u, i->v, i->w, i->h, i->ox, i->oy, i->layer, (uint8_t)fxs, (uint16_t)shape_for(is_def(body) && frames(body, g) ? body : d, g, t), (uint16_t)type, uid, i->ex, i->ey, i->emit, i->glow, x + d->w / 2.f };
		s.ay = y - s_shape[t ? s.shape : shape_for(is_def(body) ? body : d, 0, nullptr)].foot, s.vent = (uint8_t)vent_of(d);
		s.hdStack = i->hdStack;
		// Both windmill variants share an eight-frame quarter turn.
        const bool mill = type == 112 || !_strnicmp(d->name,"avmwnd",6) || !_strnicmp(d->name,"avmwms",6);
        if (count > 1 && (type == 53 || (type >= 88 && type <= 90))) {
            // Loading frame zero can grow the image cache. Use the copied sprite fields.
            const Img* ref = image(d,g,0,flag);
            if (ref->w == s.w && ref->h == s.h && ref->ox == s.ox && ref->oy == s.oy) {
                s.baseU = ref->u; s.baseV = ref->v; s.baseLayer = ref->layer + 1;
            }
            // Emission is in DEF canvas coordinates and does not depend on crop size.
            if (ref->w && ref->h) {
                s.ex = ref->ex; s.ey = ref->ey; s.emit = ref->emit; s.glow = ref->glow;
            }
        }
        s.windmill = mill && count == 8 && d->w == 160 && d->h == 96;
        if ((!mill || s.windmill) && uid && count > 1 && f >= 0) {
			s.creature_def = (uint32_t)(uintptr_t)d;
			s.group = (uint16_t)g, s.frame = (uint16_t)(f % count), s.frame_count = (uint16_t)count;
			s.adventure = true;
		}
		k.i = (uint32_t)list.size();
		list.push_back(s), order.push_back(k);
	};
	// a hero, and what it sits on; its feet: the tile's lower edge. (x, y: map pixels of the tile)
	struct HeroOrder { int x, y; uint32_t from, to; };
	std::vector<Spr> marks; // on the ground: the way's arrows and the like
	bool aloft = false; // the player's airship is under way
	auto mark = [&](const Def* d, int f, float x, float y) {
		if (!is_def(d) || f >= frames(d)) return;
		const Img* i = image(d, 0, f, -2);
		if (i->w) marks.push_back({ x, y + 32, i->u, i->v, i->w, i->h, i->ox, i->oy, i->layer, FX_FLAT | FX_PATH, 0xffff, 0, 0, 0, 0, 0, 0 });
	};
	std::vector<HeroOrder> placed_heroes;
	auto hero = [&](int id, float x, float y, int face, int walk, bool active) {
		const char* h = heroes + id * 0x492;
		const int owner = *(uint8_t*)(h + 0x22), cls = *(int*)(h + 0x30);
		if (owner > 7) return;
		static const uint8_t GROUP[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
		const bool mirror = face > 4;
		const int g = GROUP[face & 7] + (walk >= 0 ? 5 : 0), f = walk >= 0 ? walk : 0;
		const int hx = (int)lroundf(x / 32.f), hy = (int)lroundf(y / 32.f);
		const Key k = { 0, hy, 2, hx, 0 };
		const int fxs = FX_HERO | (id == bearer && eye & 1 << owner ? FX_ACTIVE : 0);
		const uint32_t uid = 0x10000 + id * 4;
		const size_t from = list.size();
		if (*(uint32_t*)(h + 0x105) & 0x40000) {
			const char* q = *(char**)(MAINP + *(uint32_t*)0x4106e1); // (the number as the map's own painter has it: HD Mod's part for Complete covers the one at 4ce5c5)
			const char* e = *(char**)(MAINP + *(uint32_t*)0x4106e1 + 4);
			for (; q < e; q += 0x28)
				if (q[0x18] && *(int*)(q + 0x20) == id && q[0x24]) break;
			const int kind = q < e ? q[0x1a] : 0;
			const Def* ship = ship_of(adv, kind);
			if (kind >= AIR) {
				const int af = walk >= 0 ? air_frame(now() - s_way.since, s_way.first, s_way.left) : 0, low = air_height(af, walk >= 0);
				if (active && low < 61 && at<int>(0x6987c4)) mark(named("AAirMark.def"), std::clamp((AIR_LOW - low) / 6, 0, 10), x, y); // where it is, on the ground
				put(ship, g, af, owner, nullptr, x - 32, y + 32, fxs, 8, uid, k);
				if (active && walk >= 0) aloft = true;
				const size_t had = list.size();
				put(ship_flag(adv, kind, owner), g, counter, owner, nullptr, x - 32, y + 32, fxs, 8, uid + 1, k, ship);
				if (list.size() > had) list.back().oy += int16_t(AIR_LOW - low); // (it rises with the ship, over the same ground)
			} else {
				if (s_foam && walk >= 0) put(*(Def**)(adv + s_foam + kind * 4), g, counter + f, -2, nullptr, x - 32, y + 32, fxs | FX_FLAT, 8, uid + 2, { 0, k.y, 1, k.x, 0 }, ship);
				put(ship_flag(adv, kind, owner), g, counter + f, owner, nullptr, x - 32, y + 32, fxs, 8, uid + 1, k, ship);
				put(ship, g, is_def(ship) && frames(ship, g) > 34 && walk >= 0 ? 10 + f % 25 : f, owner, nullptr, x - 32, y + 32, fxs, 8, uid, k);
			}
		} else {
			const int sex = *(int*)(at<char*>(0x67dce8) + id * 0x5c) & 1;
			const Def* body = s_heroes ? *(Def**)(adv + s_heroes + (cls * 2 + sex) * 4) : can_ask() ? ask_body(adv, h) : nullptr;
			put(*(Def**)(adv + 0x16c + owner * 4), g, counter + f, owner, nullptr, x - 32, y + 32, fxs, 0x22, uid + 1, k, body);
			put(body, g, f, owner, nullptr, x - 32, y + 32, fxs, 0x22, uid, k);
		}
		if (mirror) for (size_t i = from; i < list.size(); i++) list[i].fx |= 128;
		if (list.size() > from) placed_heroes.push_back({ hx, hy, (uint32_t)from, (uint32_t)list.size() });
	};
	static std::vector<uint32_t> seen, slot, over; // over: this one, and what the game paints over it (<< 16)
	seen.resize(nobj), slot.resize(nobj), over.clear();
	for (int y = y0; y < y1; y++)
		for (int x = x0; x < x1; x++) {
			const Tile& t = tiles[(size_t)y * map.w + x];
			uint32_t under[3] = { ~0u, ~0u, ~0u };
			for (const uint16_t* q = t.a; q && q < t.b; q += 2) {
				const uint32_t i = *q;
				if (i >= nobj) continue;
				auto after = [&] { if (const uint32_t n = slot[i]; n != ~0u && n < 0x10000) { uint32_t& u = under[order[n].flat]; if (u != ~0u && u != n) over.push_back(u | n << 16); u = n; } };
				if (seen[i] == no) { after(); continue; }
				seen[i] = no, slot[i] = ~0u;
				const Obj& o = objs[i];
				const Type& ty = types[o.type];
				const Def* d = defs[o.type];
				if (!is_def(d) || (ty.type == 143 && !mouth(d).empty())) continue; // (that's in the ground)
				const bool sea = tiles[(size_t)std::min<int>(o.y, map.h - 1) * map.w + std::min<int>(o.x, map.w - 1)].land == T_WATER; // (its place, the lower right corner, may be beyond the map's edge)
				int flag = sea && s_bluesea && afloat(ty.type) ? -5 : sea && (ty.type == 147 || ty.type == 161) ? -3 : ty.type == 143 || ty.type == 126 || (ty.type >= 109 && ty.type <= 111) ? -4 : -2; // (mouth, lake, water wheel, watering hole, whirlpool)
				switch (ty.type) {
				case 0x11: case 0x14: case 0x21: case 0x2a: case 0x35: case 0x4d: case 0x57: case 0x62: {
					int ex = -1, ey = -1;
					((void(__thiscall*)(const Obj*, int*, int*))0x4ff280)(&o, &ex, &ey);
					flag = ex >= 0 && ey >= 0 && ex < map.w && ey < map.h ? ((int(__fastcall*)(const Tile*))0x40fc80)(&tiles[(size_t)ey * map.w + ex]) : -1;
				}
				}
				const int native = std::max(frames(d), 1);
				// (the artwork may have more poses than the game's own sprite)
				const bool action = i == *(uint32_t*)(adv + 0x218);
				const int n = ty.type == 54 && !action ? idle_frames(d, native) : native;
				const int f = action ? *(int*)(adv + 0x220) + *(int*)(adv + 0x21c) * 2 : (int)((o.anim + counter) % n);
				const size_t from = list.size();
				const bool flat = ty.flat != 0 || is_ground_decal(ty);
				put(d, 0, f, flag, &ty, (o.x + 1 - ty.w) * 32.f, (o.y + 1) * 32.f, (flat ? FX_FLAT : 0) | (glowing(ty) ? FX_GLOW : 0) | (lamps(ty.type) ? FX_LAMP : 0), ty.type, 0x20000 + i, { under_roads(ty) ? 2 : flat ? 1 : 0, o.y, ty.visit[0] || ty.visit[1] ? 1 : 0, o.x, 0 }, nullptr, n);
				if (list.size() > from) slot[i] = (uint32_t)from, list[from].under = under_roads(ty);
				after();
			}
			if ((t.what == 0x22 || t.what == 8) && t.flags & 0x10 && t.setup != -1) {
				if (t.what == 0x22) hero(t.setup, x * 32.f, y * 32.f, *(uint8_t*)(heroes + t.setup * 0x492 + 0x47), -1, false);
				else {
					const char* b = *(char**)(MAINP + *(uint32_t*)0x4106e1) + t.setup * 0x28;
					static const uint8_t GROUP[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
					const int face = b[0x1b] & 7;
					put(ship_of(adv, b[0x1a]), GROUP[face], 0, -1, nullptr, x * 32.f - 32, y * 32.f + 32, face > 4 ? 128 : 0, 8, 0, { 0, y, 2, x, 0 });
				}
			}
		}
	const int id = *(int*)(PLAYER + 4);
	if (adv[0x1ec] && id != -1 && at<int>(0x698a10) && !at<int>(0x698448)) { // the selected one: the game keeps it in the middle of the view, which is another tile for every size; its place says the same
		w->hero = true;
		w->hx = *(short*)(heroes + id * 0x492) * 32.f - fx, w->hy = *(short*)(heroes + id * 0x492 + 2) * 32.f - fy;
		const int g = *(int*)(adv + 0x1fc);
		if (g < 5) s_way.first = -1;
		else {
			const char* h = heroes + id * 0x492;
			if (s_way.first < 0) { // it sets off: to the end of the way, or as far as it gets today (arrows over 25: tomorrow)
				s_way.x = *(int*)(h + 0x35), s_way.y = *(int*)(h + 0x39), s_way.since = now();
				const uint16_t* path = *(uint16_t**)(adv + 0x48) + (size_t)Z * map.w * map.h;
				auto when = [&](int x, int y) { const int p = x >= 0 && y >= 0 && x < map.w && y < map.h ? path[y * map.w + x] : 0; return p > 1000 ? 0 : (p + 24) / 25; };
				for (int y = 0; y < map.h; y++) for (int x = 0; x < map.w; x++) if (when(x, y) == 1)
					for (int k = 0; k < 9; k++) if (when(x + k % 3 - 1, y + k / 3 - 1) > 1) s_way.x = x, s_way.y = y;
			}
			s_way.left = s_way.x < 0 ? 1e6f : std::max(fabsf(w->hx - s_way.x * 32), fabsf(w->hy - s_way.y * 32));
			s_way.first = std::max(s_way.first, s_way.left);
		}
		hero(id, w->hx, w->hy, *(uint8_t*)(heroes + id * 0x492 + 0x47), g >= 5 ? s_stride : -1, true);
	}
	// Include heroes in the topological sort so walkable/visitable ground objects on the hero's tile
	// always draw behind the hero, while foreground trees/mountains standing south of the hero still occlude them.
	for (const HeroOrder& ho : placed_heroes) {
		if (ho.x < x0 || ho.x >= x1 || ho.y < y0 || ho.y >= y1) continue;
		const Tile& t = tiles[(size_t)ho.y * map.w + ho.x];
		for (const uint16_t* q = t.a; q && q < t.b; q += 2) {
			const uint32_t i = *q;
			if (i >= nobj || seen[i] != no) continue;
			const uint32_t n = slot[i];
			if (n == ~0u || n >= 0x10000 || order[n].flat) continue;
			const Obj& o = objs[i];
			const Type& ty = types[o.type];
			const int dx = (int)o.x - ho.x, dy = (int)o.y - ho.y;
			const bool visit_here = mask_bit(ty.visit, dx, dy);
			const bool pass_here = mask_bit(ty.pass, dx, dy);
			bool stands_south = false;
			const int tw = std::clamp((int)ty.w, 1, 8);
			for (int r = 0; r < dy && r < 6 && !stands_south; r++)
				for (int c = 0; c < tw; c++)
					if (!mask_bit(ty.pass, c, r) || mask_bit(ty.visit, c, r)) { stands_south = true; break; }
			if (!visit_here && !(pass_here && !stands_south)) continue;
			if (order[n].y > ho.y) order[n].y = ho.y;
			for (uint32_t hs = ho.from; hs < ho.to && hs < 0x10000; hs++)
				if (!order[hs].flat && hs != n) over.push_back(n | hs << 16);
		}
	}
	painted_order(order, over, list, std::max(thing_height() / sinf(cam.pitch), 1.f));
	w->spr.reserve(list.size() + 64);
	for (const Key& k : order) w->spr.push_back(list[k.i]), (k.flat ? w->flats : w->stands)++;
	if (*(int*)(adv + 0x4c)) {
		const uint16_t* path = *(uint16_t**)(adv + 0x48) + (size_t)Z * map.w * map.h;
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++)
				if (const int p = path[(size_t)y * map.w + x]; p && !(aloft && p <= 25 && s_way.x >= 0 && std::max(abs(x - s_way.x), abs(y - s_way.y)) * 32 > s_way.left - 16)) p > 1000 ? mark(named("alnd.def"), p - 1001, x * 32.f, y * 32.f) : mark(*(Def**)(adv + 0xb0), p - 1, x * 32.f, y * 32.f); // (over 1000: where one may get off an airship; what it has flown over stays in there)
	}
	w->spr.insert(w->spr.end(), marks.begin(), marks.end());
	return w;
}

bool scene_hit(const World& w, const Camera& c, float u, float v, float& x, float& y)
{
	const Land& l = w.map->land[w.z];
	for (size_t i = w.spr.size(); i-- > (size_t)w.flats;) { // the nearest first
		const Spr& s = w.spr[i];
		if (s.fx & (FX_FLAT | FX_PATH) || s.shape >= MAX_SHAPES) continue;
		const Shape& q = s_shape[s.shape];
		float px, up, far_;
		if (!camera_on_thing(c, s.ax, s.ay, land_height(l, s.ax, s.ay), u, v, px, up, far_)) continue;
		px += s.ax - s.x, up += s.y - s.ay;
		const int X = (int)floorf(s.fx & 128 ? q.w - px : px) - s.ox, U = (int)floorf(up) - s.oy;
		if (X < 0 || U < 0 || X >= s.w || U >= s.h) continue;
		const auto m = s_masks.find(pic_key(s.u, s.v, s.layer));
		if (m == s_masks.end() || m->second.size() != (size_t)s.w * s.h || !m->second[(size_t)(s.h - 1 - U) * s.w + X]) continue;
		x = s.x + px, y = s.y - up;
		const int tx = (int)floorf(x / 32), ty = (int)floorf(y / 32);
		return tx >= 0 && ty >= 0 && tx < w.map->w && ty < w.map->h && !w.fog[(size_t)ty * w.map->w + tx];
	}
	return false;
}

// ---------------------------------------------------------------- in place of the game's painter
typedef void(__thiscall* draw_t)(char*, int, int, int, int, int);
static draw_t o_draw;
static void tick() { ((void(*)())0x4edb20)(); } // the game's timers, the palettes'
static bool ready(const char* adv)
{
	return adv && *(char**)(adv + 0x44) && *(char**)(adv + 0x5c) && MAINP && PLAYER && at<void*>(0x698a48) && *(void**)(*(char**)(adv + 0x5c) + 0xd0);
}
// The names over things while Alt is held (ERA's Game Enhancement Mod): the mod hangs on the painter's calls for each tile, which
// are not made any more. So the painter runs once, for the mod to see to its key, but with calls that pass it by (it names each
// thing once). Then every tile that has something is painted in the middle of the picture, where the map's key colour goes
// later, and what the mod copies there is that tile's label.
struct Blit { int x, y, w, h; std::vector<uint32_t> px; };
static std::vector<Blit>* s_blits;
bool tag_blit(const char* pic, int sx, int sy, int w, int h, const void* to, int x, int y) // (from battle.cpp's hook) true: kept, not drawn
{
	if (!s_blits || to != *(void**)(SCREEN + 0x30)) return false;
	w = std::min(w, *(int*)(pic + 0x24) - sx), h = std::min(h, *(int*)(pic + 0x28) - sy);
	if (sx < 0 || sy < 0 || w <= 0 || h <= 0 || *(int*)(pic + 0x2c) < (sx + w) * 4) return true;
	Blit b = { x, y, w, h };
	b.px.resize((size_t)w * h);
	for (int i = 0; i < h; i++) memcpy(&b.px[(size_t)i * w], *(char**)(pic + 0x30) + (sy + i) * *(int*)(pic + 0x2c) + sx * 4, w * 4);
	s_blits->push_back(std::move(b));
	return true;
}
static std::shared_ptr<const Tags> tags(char* adv, int X, int Y, const World& w)
{
	static const int key = GetPrivateProfileIntA("ControlSettings", "KeyCode", VK_MENU, ".\\Runtime\\gem_AdventureMapHints.ini");
	if (GetAsyncKeyState(key) >= 0) return nullptr;
	typedef void(__thiscall* tile_t)(char*, int, int, int, int, int);
	static const uint32_t CALLS[2][2] = { { 0x40f5d7, 0x410b60 }, { 0x40f6a5, 0x412180 } }; // the things of a tile, the clouds over it
	tile_t over = nullptr;
	uint8_t was[2][6];
	for (int i = 0; i < 2; i++) {
		const uint32_t a = CALLS[i][0], to = at<uint8_t>(a) == 0xe8 ? a + 5 + at<int32_t>(a + 1) : at<uint16_t>(a) == 0x15ff ? at<uint32_t>(at<uint32_t>(a + 2)) : CALLS[i][1];
		if (to != CALLS[i][1]) over = (tile_t)to;
		memcpy(was[i], (void*)a, 6);
	}
	if (!over) return nullptr;
	static std::shared_ptr<const Tags> last; // (they stay on their things while the view moves: a new look four times a second is enough)
	static double since;
	static uint32_t id;
	static int z;
	const double t0 = now();
	if (id == w.map->id && z == w.z && t0 - since < .25 && t0 >= since) return last;
	id = w.map->id, z = w.z, since = t0;
	for (int i = 0; i < 2; i++) {
		uint8_t call[6] = { 0xe8, 0, 0, 0, 0, 0x90 };
		*(int32_t*)(call + 1) = int32_t(CALLS[i][1] - CALLS[i][0] - 5);
		if (was[i][0] == 0xe8 || was[i][0] == 0xff) patch(CALLS[i][0], call, was[i][0] == 0xff ? 6 : 5);
	}
	o_draw(adv, X, Y, w.z, 1, 0);
	for (int i = 0; i < 2; i++) patch(CALLS[i][0], was[i], 6);
	const char* m = *(char**)(adv + 0x5c);
	const Tile* tiles = *(Tile**)(m + 0xd0) + (size_t)w.z * w.map->w * w.map->h;
	const int mx = w.rw / 64, my = w.rh / 64, fx = mx * 32 + *(int*)(adv + 0xf4), fy = my * 32 + *(int*)(adv + 0xf8);
	auto out = std::make_shared<Tags>();
	std::vector<Blit> got;
	s_blits = &got;
	for (int x = w.wx + w.wn; x-- > w.wx;) // (from the east: the mod shifts a label where one from further west was)
		for (int y = w.wy; y < w.wy + w.wm; y++) {
			const Tile& t = tiles[(size_t)y * w.map->w + x];
			if (w.fog[(size_t)y * w.map->w + x] || (t.a == t.b && !(t.flags & 0x10))) continue;
			got.clear();
			over(adv, x, y, w.z, mx, my);
			for (Blit& b : got) {
				Tag g = { x * 32.f + b.x - fx + b.w / 2.f, y * 32.f + b.y - fy + b.h / 2.f, x * 32 + 16.f, y * 32 + 28.f, 0 };
				float best = 1e9f;
				for (const uint16_t* q = t.a; q && q < t.b; q += 2) // which of the things here it is: the one it's in the middle of
					for (const Spr& s : w.spr) if (s.uid == 0x20000u + *q) {
						const Type& ty = (*(Type**)(m + 4))[(*(Obj**)(m + 0x14))[*q].type];
						const float d = hypotf(s.x + s.ox + s.w / 2.f - g.x, s.y - s.oy - s.h / 2.f - g.y);
						if ((ty.visit[0] || ty.visit[1]) && d < best) best = d, g.ax = s.fx & FX_FLAT ? g.x : s.ax, g.ay = s.fx & FX_FLAT ? g.y : s.ay;
						break;
					}
				size_t i = 0;
				for (; i < out->pic.size(); i++) if (const TagPic& p = out->pic[i]; p.w == b.w && p.h == b.h) {
					int r = 0;
					while (r < b.h && !memcmp(&out->px[(size_t)(p.y + r) * TAGS_W], &b.px[(size_t)r * b.w], b.w * 4)) r++;
					if (r == b.h) break;
				}
				if (i == out->pic.size()) {
					b.w = std::min(b.w, TAGS_W), out->pic.push_back({ out->h, b.w, b.h });
					out->px.resize((size_t)(out->h + b.h) * TAGS_W);
					for (int r = 0; r < b.h; r++) memcpy(&out->px[(size_t)(out->h + r) * TAGS_W], &b.px[b.px.size() / b.h * r], b.w * 4);
					out->h += b.h;
				}
				g.pic = (int)i, out->at.push_back(g);
			}
		}
	s_blits = nullptr;
	if (g_test) logf("%d labels, %d pictures, %.1f ms", (int)out->at.size(), (int)out->pic.size(), (now() - t0) * 1000);
	return last = out->at.empty() ? nullptr : out;
}
// The walking hero's next picture, and the hooves on another ground. The game counts them in the painter that ours replaces (at +0x200),
// and HD Mod and ERA's plugin count back there for their steps in between: so by the clock, and that number stays theirs.
static void stride(const char* adv)
{
	static double last;
	const double t = now();
	if (!adv[0x390]) s_stride = 0;
	if (!adv[0x390] || t - last < .036) return;
	last = t;
	int &sound = at<int>(0x696930), &next = at<int>(0x696934);
	if (++s_stride & 7 || !next) return;
	((void(__thiscall*)(void*, int))0x59a180)(at<void*>(0x699414), sound);
	sound = ((int(__thiscall*)(void*, int))0x59a510)(at<void*>(0x699414), next), next = 0;
}
static void __fastcall h_draw(char* adv, int, int X, int Y, int Z, int forced, int panel)
{
	static bool ours; // drew the last one: the original only repaints what it thinks has changed, so all of it then
	if (!cfg.on || !g_atlas_layers || at<int>(0x698a44) || at<int>(0x699588) || !ready(adv)) { // (the puzzle map: a flat picture)
		if (ours) o_draw(adv, X + 1, Y + 1, Z, 1, panel), forced = 1;
		ours = false;
		o_draw(adv, X, Y, Z, forced, panel);
		return;
	}
	tick();
	if (!(forced & 255) && !at<int>(0x698a10)) { if (!at<int>(0x69959c)) return; }
	if (at<int>(0x69959c)) {
		const char* p = ((char*(__fastcall*)(void*))0x553ba0)(at<void*>(0x69d858));
		if (p && p[4] && !at<uint8_t>(0x696a54)) return;
	}
	ours = true;
	*(int*)(adv + 0x208) = 0;
	if (*(int*)(PLAYER + 4) == -1) adv[0x1ec] = 0;
	const double t0 = now();
	check_map(adv);
	X += g_view_shift.x, Y += g_view_shift.y;
	stride(adv);
	const int gen = g_atlas_gen;
	auto w = gather(adv, X, Y, Z);
	if (gen != g_atlas_gen) w = gather(adv, X, Y, Z); // (the atlas started over halfway: what came first has lost its places)
	w->tags = tags(adv, X, Y, *w);
	const char* s = SCREEN;
	const int sw = *(int*)(s + 0x24), sh = *(int*)(s + 0x28), pitch = *(int*)(s + 0x2c);
	char* px = *(char**)(s + 0x30);
	for (int y = std::max(w->ry, 0); y < std::min(w->ry + w->rh, sh); y++) {
		uint32_t* p = (uint32_t*)(px + y * pitch);
		std::fill(p + std::max(w->rx, 0), p + std::min(w->rx + w->rw, sw), KEY);
	}
	((void(__fastcall*)(char*))0x40f250)(adv); // the corners of the map's frame
	scene_publish(w);
	if (g_test) { static double sum; static int n; if (sum += now() - t0, ++n == 100) logf("100 drawings of the map: %.2f ms each", sum * 10), sum = n = 0; }
	tick();
	char* dlg = *(char**)(adv + 0x44);
	((void(__thiscall*)(int, void*, int, int))0x554100)(0x69d800, *(void**)(dlg + 0x54), 1, 0x14); // the messages
	((void(__thiscall*)(char*, int))0x403f20)(dlg, 0);
	if (panel & 255) ((void(__thiscall*)(char*, int, int, int))0x415d40)(adv, 0, 1, 1);
}

void scene_publish(std::shared_ptr<World> w) { std::lock_guard<std::mutex> l(s_mx); s_world = std::move(w), s_hold = 0; }
// A town popup may be blitted before it joins the dialog stack. Coalesce
// blits during opening and composite the latest on the next message turn.
// A tavern animation can produce several blits before the hero card arrives.
static struct {
	bool armed, pending, replay;
	DWORD started;
	int w, h;
	std::vector<uint32_t> pixels;
} tooltip;
void town_tooltip_message(UINT msg)
{
	if (msg == WM_RBUTTONDOWN) {
		tooltip.armed = g_town_shown;
		tooltip.started = GetTickCount();
	} else if (msg == WM_APP + 432) {
		if (!tooltip.pending) return;
		tooltip.pending = false;
		if (g_town_shown && town_on() && !battle_on()) {
			tooltip.replay = true;
			record_picture(tooltip.pixels.data(), tooltip.w, tooltip.h, tooltip.w * 4);
			tooltip.replay = false;
		}
	} else tooltip.armed = tooltip.pending = false;
}
void record_picture(const uint32_t* px, int w, int h, int pitch)
{
	if (tooltip.armed && !tooltip.replay) {
		if (GetTickCount() - tooltip.started < 300 && town_on() && !battle_on()) {
			tooltip.pixels.resize(size_t(w) * h);
			for (int y = 0; y < h; ++y)
				memcpy(tooltip.pixels.data() + size_t(y) * w, (const char*)px + y * pitch, w * 4);
			tooltip.w = w;
			tooltip.h = h;
			if (tooltip.pending) return;
			if (PostMessageA(g_hwnd, WM_APP + 432, 0, 0)) {
				tooltip.pending = true;
				return;
			}
		}
		tooltip.armed = tooltip.pending = false;
	}
	std::vector<WindowAt> windows;
	if (const char* wm = at<char*>(0x6992d0)) for (const char* d = *(char**)(wm + 0x50); d; d = *(char**)(d + 8)) windows.push_back({ *(int*)(d + 0x18), *(int*)(d + 0x1c), *(int*)(d + 0x20), *(int*)(d + 0x24) });
	bool map = false;
	static std::shared_ptr<World> before; // the battle
	if (!town_on()) town_left();
	if (const bool fight = battle_on(); fight || town_on()) {
		static std::vector<uint32_t> p;
		p.resize((size_t)w * h);
		for (int y = 0; y < h; y++) memcpy(&p[(size_t)y * w], (const char*)px + y * pitch, w * 4);
		if (auto l = scene_latest(); l && !l->battle && !l->town) before = l;
		s_nextMoves.clear();
		fight ? battle_picture(p, w, h) : town_picture(p, w, h);
		std::lock_guard<std::mutex> l(s_mx);
		s_moves.swap(s_nextMoves), s_windows.swap(windows);
		const bool shown = s_world && (fight ? !!s_world->battle : !!s_world->town);
		if (s_pw != w || s_ph != h || s_pmap != shown || s_pic != p) s_pic.swap(p), s_pno++; // (often nothing changed)
		s_pw = w, s_ph = h, s_pmap = shown, g_battle_shown = fight && shown, g_town_shown = !fight && shown;
		g_map_shown = false;
		return;
	}
	if (g_battle_shown || g_town_shown) { g_battle_shown = g_town_shown = false; if (before) scene_publish(before); }
	{
		std::lock_guard<std::mutex> l(s_mx);
		s_moves.clear(), s_windows.swap(windows);
		s_pic.resize((size_t)w * h);
		for (int y = 0; y < h; y++) memcpy(&s_pic[(size_t)y * w], (const char*)px + y * pitch, w * 4);
		if (s_world) {
			const World& o = *s_world;
			for (int y = o.ry + 4; y < std::min(o.ry + o.rh, h) && !map; y += 9)
				for (int x = o.rx + 4; x < std::min(o.rx + o.rw, w); x += 7) if (const uint32_t c = s_pic[(size_t)y * w + x] & 0xffffff; !(c & 0xff00) && (c & 255) == c >> 16 && (c & 255) > 48) { map = true; break; } // (dimmed behind a town)
		}
		s_pw = w, s_ph = h, s_pmap = map, s_pno++;
	}
	g_map_shown = map;
}

bool picture_is_map(float x, float y) // nothing of the interface there
{
	std::lock_guard<std::mutex> l(s_mx);
	const int X = (int)(x * s_pw), Y = (int)(y * s_ph);
	return X >= 0 && Y >= 0 && X < s_pw && Y < s_ph && s_pmap && (s_pic[(size_t)Y * s_pw + X] & 0xffffff) == KEY;
}

// The functions of the game's that are called here begin as they did in HotA 1.8.1, ERA's WoG and HD Mod's Complete, or with another mod's jump or call
static bool known()
{
	static const uint32_t F[][2] = { { 0x403f20, 0x56ec8b55 }, { 0x40de10, 0x83ec8b55 }, { 0x40e2c0, 0x83ec8b55 }, { 0x40f250, 0x8bf18b56 }, { 0x40f350, 0x83ec8b55 }, { 0x40fc80, 0x8b1e518b }, { 0x415d40, 0x56ec8b55 },
		{ 0x47b610, 0x8bec8b55 }, { 0x47b6e0, 0x8bec8b55 }, { 0x47b870, 0x8bec8b55 }, { 0x4edb20, 0x6995c8a1 }, { 0x4ff280, 0x83ec8b55 }, { 0x553ba0, 0x00f0818b }, { 0x554100, 0x51ec8b55 } };
	bool ok = !getenv("H3HD_STRANGER"); // (a test: a game I don't know)
	for (auto& f : F) if (IsBadReadPtr((void*)f[0], 4) || (at<uint32_t>(f[0]) != f[1] && (at<uint8_t>(f[0]) & 0xfe) != 0xe8)) logf("%x is not as I know it: %08x", f[0], IsBadReadPtr((void*)f[0], 4) ? 0 : at<uint32_t>(f[0])), ok = false;
	return ok;
}
void lettering_init();
bool record_init()
{
	era_init();
	if (!known() || !hook_over(0x40f350, h_draw, o_draw)) { logf("this isn't the game I know (HD Mod with HotA 1.8.1, WoG with ERA or Complete): its own picture stays"); return false; } // (over HD Mod's painter)
	logf("map painter: %p, was %p", h_draw, o_draw);
	lettering_init();
	battle_init();
	return true;
}
