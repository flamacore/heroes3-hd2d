// Observe the game's glyphs without changing its text layout, hit tests or saved backgrounds.
// Only replace ink that survived all subsequent blits, dialog overlays and 3D viewport edits,
// also where a window's edge cuts it or the game darkened it.
#include "gfx.h"
#include "imgui.h"
#include <list>
#include <mutex>
#include <unordered_map>

namespace {
struct Ink {
	int x, y, w, h;
	ImU32 tint;
	ImWchar code;
	int piece = 0, pieces = 0; // none: all of it is seen
	int face() const { return h <= 13 ? 0 : h < 17 ? 1 : 2; }
};
struct Delta { int index; uint32_t before, after; };
struct Letter {
	Ink ink;
	int origin, x0, y0, x1, y1; // where its pixels are
	size_t bright; // the brightest of them
	int left, right; // the ground beside that one
	std::vector<Delta> pixels;
};
std::mutex lock;
std::list<Letter> cache;
std::unordered_map<int, std::list<Letter>::iterator> positions;
int width, height;
using Draw = void(__thiscall*)(char*, int, char*, int, int, int);
Draw original;
// The game's fonts are bitmaps, Windows needn't have the language of its texts. Five letters in a row above 191 are Russian; no other language here has that.
// And where Western Europe has a small 1 or 3 above the line, Polish has its most common letters.
wchar_t letter(unsigned ch) // 0: not known
{
	static const UINT own = GetACP();
	static UINT page = g_page ? g_page : own == CP_UTF8 ? 1252 : own;
	static int run;
	run = ch > 191 ? run + 1 : 0;
	if (run > 4 && page >= 1250 && page <= 1258 && page != 1251) page = 1251;
	if (page == 1252 && (ch == 0xb9 || ch == 0xb3)) page = 1250;
	wchar_t code = (wchar_t)ch;
	return ch < 128 || MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, (const char*)&ch, 1, &code, 1) == 1 ? code : 0;
}
int light(uint32_t c) { return (c >> 16 & 255) + (c >> 8 & 255) + (c & 255); }
uint32_t dimmed(uint32_t c, float k)
{
	return k == 1 ? c : (uint32_t)((c >> 16 & 255) * k + .5f) << 16 | (uint32_t)((c >> 8 & 255) * k + .5f) << 8 | (uint32_t)((c & 255) * k + .5f);
}
bool alike(uint32_t c, uint32_t was, float k)
{
	c &= 0xffffff;
	if (k == 1) return c == was;
	for (int s = 0; s < 24; s += 8) if (fabsf((c >> s & 255) - (was >> s & 255) * k) > 3) return false;
	return true;
}
void __fastcall draw(char* font, int, int c, char* dst, int x, int y, int col)
{
	auto paint = [&] { original(font, c, dst, x, y, col); };
	const unsigned ch = (unsigned char)c;
	if (!cfg.truetype || !dst || ch < 33 || ch == 160 || !font) return paint();
	const int w = *(int*)(dst + 36), h = *(int*)(dst + 40);
	auto* p = *(uint32_t**)(dst + 48);
	const int span = *(int*)(font + 64 + ch * 12), rows = (unsigned char)font[33];
	if (!p || w < 640 || w > 8192 || h < 400 || h > 8192 || *(int*)(dst + 44) != 4*w
		|| span < 1 || span > 56 || rows < 6 || rows > 64 || x < 0 || y < 0 || x > w-span || y > h-rows)
		return paint();
	const wchar_t code = letter(ch);
	if (!code) return paint();
	const int start = std::max(x-4, 0), end = std::min(x+span+4, w);
	uint32_t before[64*64];
	for (int j = 0; j < rows; ++j) memcpy(before + 64*j, p + (y+j)*w + start, (end-start)*4);
	paint();
	Letter entry{};
	entry.x0 = w, entry.y0 = h;
	int peak = 0;
	uint32_t color = 0;
	for (int j = 0; j < rows; ++j) for (int i = start; i < end; ++i) {
		const int index = (y+j)*w + i;
		const uint32_t a = before[64*j + i-start], b = p[index] & 0xffffff;
		if ((a & 0xffffff) == b) continue;
		entry.pixels.push_back({ index, a, b });
		const int l = light(b);
		if (l > peak) peak = l, color = b, entry.bright = entry.pixels.size() - 1;
		entry.x0 = std::min(entry.x0, i), entry.x1 = std::max(entry.x1, i + 1), entry.y0 = std::min(entry.y0, y+j), entry.y1 = y+j + 1;
	}
	if (peak < 150 || entry.pixels.size() < 2) return;
	const int top = entry.pixels[entry.bright].index, row = top - top % w;
	auto inked = [&](int x) { return std::any_of(entry.pixels.begin(), entry.pixels.end(), [&](const Delta& d) { return d.index == row + x; }); };
	entry.left = entry.right = top % w;
	while (entry.left > 0 && inked(entry.left)) --entry.left;
	while (entry.right < w-1 && inked(entry.right)) ++entry.right;
	entry.left += row, entry.right += row;
	// Keep the pen origin, line height and advance including both side bearings.
	// The changed pixels describe the blit only. They are not font metrics.
	const int advance = span + *(int*)(font + 60 + ch * 12) + *(int*)(font + 68 + ch * 12);
	if (advance < 1 || advance > 64) return;
	entry.ink = { x, y, advance, rows, IM_COL32(color>>16, (color>>8)&255, color&255, 255), code };
	std::lock_guard<std::mutex> guard(lock);
	if (width != w || height != h) cache.clear(), positions.clear(), width = w, height = h;
	const int origin = entry.origin = y*w + x;
	if (auto old = positions.find(origin); old != positions.end()) cache.erase(old->second);
	cache.push_front(std::move(entry));
	positions[origin] = cache.begin();
	if (cache.size() > 8192) positions.erase(cache.back().origin), cache.pop_back();
}

ImU32 bright(ImU32 c, float k) // (ImGui's order of the colours)
{
	return k == 1 ? c : (c & IM_COL32_A_MASK) | dimmed(c & 0xffffff, k);
}
ImFont* faces[3];
std::vector<uint32_t> clean;
std::vector<Ink> visible;
struct Piece { ImVec4 clip; float k; }; // how bright it is there
std::vector<Piece> pieces;
int uiW, uiH;
bool ready, tried;
}

void lettering_init()
{
	if (at<uint8_t>(0x4b4f00) == 0xe9) hook_over(0x4b4f00, draw, original);
	if (!original) logf("Game font renderer not recognized, retaining bitmap text");
}

void lettering_fonts(ImFont* small, ImFont* regular, ImFont* bold)
{
	faces[0] = small ? small : regular, faces[1] = regular, faces[2] = bold ? bold : regular;
	ready = regular != nullptr, tried = cfg.truetype;
}

bool lettering_visible() { return !visible.empty() || (cfg.truetype && !tried); }
bool lettering_ready() { return ready; }

const uint32_t* lettering_prepare(const uint32_t* px, int w, int h)
{
	visible.clear(), pieces.clear();
	if (!cfg.truetype || g_bare || !lettering_ready()) return px;
	std::lock_guard<std::mutex> guard(lock);
	if (width != w || height != h) return px;
	uiW = w, uiH = h;
	// Glyphs can overlap the shadow of the preceding letter. Undo blits in reverse order.
	for (const Letter& l : cache) {
		const Ink& ink = l.ink;
		auto* font = faces[ink.face()];
		if (!font || !font->FindGlyphNoFallback(ink.code)) continue;
		// Is it there, that far from where it was drawn? The edges of the windows over it and of their shadows divide it into fields.
		// Each is as bright as its brightest pixel tells; in a shadow, which is softer at its rim, every pixel for itself
		auto matches = [&](int dx, int dy) {
			const uint32_t* screen = visible.empty() ? px : clean.data();
			const int x0 = l.x0 + dx, y0 = l.y0 + dy, x1 = l.x1 + dx, y1 = l.y1 + dy, offset = dy*w + dx;
			if (x0 < 0 || y0 < 0 || x1 > w || y1 > h) return false;
			constexpr int SHADOW = 8, MOST = 8;
			int xs[MOST+1] = { x0, x1 }, ys[MOST+1] = { y0, y1 }, nx = 2, ny = 2;
			for (const WindowAt& r : picture_windows()) {
				if (x0 >= r.x+r.w+SHADOW || x1 <= r.x || y0 >= r.y+r.h+SHADOW || y1 <= r.y) continue;
				for (int e : { 0, SHADOW, r.w, r.w+SHADOW }) if (r.x+e > x0 && r.x+e < x1 && nx < MOST) xs[nx++] = r.x+e;
				for (int e : { 0, SHADOW, r.h, r.h+SHADOW }) if (r.y+e > y0 && r.y+e < y1 && ny < MOST) ys[ny++] = r.y+e;
			}
			std::sort(xs, xs+nx), nx = (int)(std::unique(xs, xs+nx) - xs) - 1;
			std::sort(ys, ys+ny), ny = (int)(std::unique(ys, ys+ny) - ys) - 1;
			auto field = [&](int index) {
				int x = index % w + dx, y = index / w + dy, i = 0, j = 0;
				while (x >= xs[i+1]) ++i;
				while (y >= ys[j+1]) ++j;
				return j*nx + i;
			};
			struct { const Delta* top = nullptr; float k = 0, sum = 0; int count = 0; bool seen = true, under = false, shade = false; } f[MOST*MOST];
			const int n = nx*ny;
			for (const WindowAt& r : picture_windows()) for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
				auto in = [&](int s) { return xs[i] >= r.x+s && ys[j] >= r.y+s && xs[i+1] <= r.x+r.w+s && ys[j+1] <= r.y+r.h+s; };
				if (in(0)) f[j*nx + i].under = true;
				else if (in(SHADOW)) f[j*nx + i].shade = true; // (its own window is among them: both can be)
			}
			auto part = [&](const Delta& d) -> auto& { return f[n == 1 ? 0 : field(d.index)]; };
			auto level = [&](const Delta& d, float k, bool shade) { // how bright that pixel is, 0: not this letter's
				const uint32_t now = screen[d.index + offset] & 0xffffff;
				if (const int was = light(d.after); shade) {
					if (was < 60) return light(now) <= was + 9 ? k : 0.f;
					k = now == d.after ? 1.f : light(now) / (float)was;
				}
				return k > .15f && k <= 1 && alike(now, d.after, k) ? k : 0.f;
			};
			if (n == 1) f[0].top = &l.pixels[l.bright];
			else for (auto& d : l.pixels) if (auto& t = part(d).top; !t || light(d.after) > light(t->after)) t = &d;
			float any = 0;
			for (int i = 0; i < n; ++i) if (f[i].top && light(f[i].top->after) >= 150) {
				const uint32_t now = screen[f[i].top->index + offset] & 0xffffff;
				const float k = now == f[i].top->after ? 1.f : light(now) / (float)light(f[i].top->after);
				if (k == 1 || (k > .15f && k < .97f)) f[i].k = k, any = std::max(any, k);
				else if (n == 1) return false;
				else f[i].seen = false;
			}
			if (!any) return false;
			if (any < 1) { // darker than it was written: only if it still stands out from the ground beside it
				const int lit = light(screen[l.pixels[l.bright].index + offset]);
				if (light(screen[l.left + offset]) * 3 > lit * 2 && light(screen[l.right + offset]) * 3 > lit * 2) return false;
			}
			for (int i = 0; i < n; ++i) if (!f[i].k) f[i].k = any; // nothing bright in it
			for (auto& d : l.pixels) if (auto& c = part(d); c.seen) {
				const float k = level(d, c.k, c.shade);
				if (!k && n == 1) return false;
				if (!k) c.seen = false;
				else if (light(d.after) >= 150) c.sum += k, ++c.count;
			}
			bool whole = true, some = false;
			for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
				auto& c = f[j*nx + i];
				if (!c.seen && !c.under) return false; // it isn't there any more
				if (!c.top && c.under) c.seen = false;
				whole &= c.seen && c.k == f[0].k, some |= c.seen && c.top && light(c.top->after) >= 150;
			}
			if (!some) return false;
			if (visible.empty()) clean.assign(px, px + w*h), screen = clean.data();
			for (auto& d : l.pixels) if (auto& c = part(d); c.seen) clean[d.index + offset] = dimmed(d.before, level(d, c.k, c.shade));
			for (int i = 0; i < n; ++i) if (f[i].shade && f[i].count) f[i].k = f[i].sum / f[i].count;
			Ink placed = ink;
			placed.x += dx, placed.y += dy;
			if (!whole) {
				placed.piece = (int)pieces.size();
				for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) if (auto& c = f[j*nx + i]; c.seen)
					pieces.push_back({ { i ? (float)xs[i] : -1e4f, j ? (float)ys[j] : -1e4f, i < nx-1 ? (float)xs[i+1] : 1e5f, j < ny-1 ? (float)ys[j+1] : 1e5f }, c.k });
				placed.pieces = (int)pieces.size() - placed.piece;
			} else placed.tint = bright(ink.tint, f[0].k);
			visible.push_back(placed);
			return true;
		};
		if (!matches(0, 0)) for (const auto& m : picture_panels()) {
			if (ink.x < m.x || ink.y < m.y || ink.x+ink.w > m.x+m.w || ink.y+ink.h > m.y+m.h) continue;
			if (matches(m.dx, m.dy)) break;
		}
	}
	std::sort(visible.begin(), visible.end(), [](const Ink& a, const Ink& b) {
		if (a.y != b.y) return a.y < b.y;
		if (a.h != b.h) return a.h < b.h;
		return a.x < b.x;
	});
	if (g_test && !visible.empty()) LOGONCE("TrueType: %u visible glyphs of %u", visible.size(), cache.size());
	return visible.empty() ? px : clean.data();
}

void lettering_draw(int w, int h)
{
	if (visible.empty()) return;
	const float sx = (float)w/uiW, sy = (float)h/uiH;
	auto* list = ImGui::GetBackgroundDrawList();
	const float shadow = std::max(1.f, roundf(sy * .7f));
	for (size_t first = 0; first < visible.size();) {
		const Ink& start = visible[first];
		auto* font = faces[start.face()];
		// Adjacent letters share one baseline and scale. Preserve word boundaries,
		// line wrapping, and the space between neighbouring controls.
		const float size = start.h * (start.face() == 0 ? 1.12f : start.face() == 1 ? 1.f : .98f);
		const float scale = size / font->FontSize;
		const float base = roundf((start.y + start.h * (start.face() == 2 ? .80f : .76f)) * sy);
		auto gap = [&](size_t i) {
			return visible[i].x - (visible[i-1].x + visible[i-1].w);
		};
		size_t end = first + 1;
		while (end < visible.size() && visible[end].y == start.y && visible[end].h == start.h
			&& gap(end) >= -1 && gap(end) <= (start.h + 1) / 2) ++end;
		const auto& last = visible[end-1];
		const float available = float(last.x + last.w - start.x);
		auto space = [&](size_t i) {
			return i > first && gap(i) >= 2 ? font->GetCharAdvance(' ') : 0.f;
		};
		float width = 0;
		for (size_t i = first; i < end; ++i) width += space(i) + font->GetCharAdvance(visible[i].code);
		const float dx = std::min(scale, available / std::max(width, 1.f)) * sx;
		const float dy = scale * sy;
		const float origin = start.x*sx + (available*sx - width*dx) * .5f;
		// Paint the whole shadow first so closely spaced strokes cannot mask one another.
		for (int pass = 0; pass < 2; ++pass) {
			const float offset = pass ? 0.f : shadow;
			float pen = origin + offset;
			for (size_t i = first; i < end; ++i) {
				const Ink& ink = visible[i];
				const auto* g = font->FindGlyphNoFallback(ink.code);
				if (!g) continue;
				pen += space(i)*dx;
				const float top = base + offset - font->Ascent*dy;
				auto glyph = [&](ImU32 tint) {
					list->AddImage(ImGui::GetIO().Fonts->TexID,
						{pen + g->X0*dx, top + g->Y0*dy}, {pen + g->X1*dx, top + g->Y1*dy},
						{g->U0,g->V0}, {g->U1,g->V1}, pass ? tint : IM_COL32(0,0,0,210));
				};
				if (!ink.pieces) glyph(ink.tint);
				for (int p = ink.piece; p < ink.piece + ink.pieces; ++p) {
					const ImVec4& c = pieces[p].clip;
					list->PushClipRect({c.x*sx, c.y*sy}, {c.z*sx, c.w*sy}, true);
					glyph(bright(ink.tint, pieces[p].k));
					list->PopClipRect();
				}
				pen += g->AdvanceX*dx;
			}
		}
		first = end;
	}
}
