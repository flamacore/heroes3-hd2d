// Observe the game's glyphs without changing its text layout, hit tests or saved backgrounds.
// Only replace ink that survived all subsequent blits, dialog overlays and 3D viewport edits.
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
	int face() const { return h <= 13 ? 0 : h < 17 ? 1 : 2; }
};
struct Delta { int index; uint32_t before, after; };
struct Letter {
	Ink ink;
	int origin;
	std::vector<Delta> pixels;
};
std::mutex lock;
std::list<Letter> cache;
std::unordered_map<int, std::list<Letter>::iterator> positions;
int width, height;
using Draw = void(__thiscall*)(char*, int, char*, int, int, int);
Draw original;
// The game's fonts are bitmaps, Windows needn't have the language of its texts. Five letters in a row above 191 are Russian; no other language here has that.
wchar_t letter(unsigned ch) // 0: not known
{
	static const UINT own = GetACP();
	static UINT page = g_polish ? 1250 : own == CP_UTF8 ? 1252 : own;
	static int run;
	run = ch > 191 ? run + 1 : 0;
	if (run > 4 && page >= 1250 && page <= 1258 && page != 1251) page = 1251;
	wchar_t code = (wchar_t)ch;
	return ch < 128 || MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, (const char*)&ch, 1, &code, 1) == 1 ? code : 0;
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
	int peak = 0;
	uint32_t color = 0;
	for (int j = 0; j < rows; ++j) for (int i = start; i < end; ++i) {
		const int index = (y+j)*w + i;
		const uint32_t a = before[64*j + i-start], b = p[index] & 0xffffff;
		if ((a & 0xffffff) == b) continue;
		entry.pixels.push_back({ index, a, b });
		int light = (b >> 16) + ((b >> 8) & 255) + (b & 255);
		if (light > peak) peak = light, color = b;
	}
	if (peak < 150 || entry.pixels.size() < 2) return;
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

ImFont* faces[3];
std::vector<uint32_t> clean;
std::vector<Ink> visible;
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
	visible.clear();
	if (!cfg.truetype || g_bare || !lettering_ready()) return px;
	std::lock_guard<std::mutex> guard(lock);
	if (width != w || height != h) return px;
	uiW = w, uiH = h;
	// Glyphs can overlap the shadow of the preceding letter. Undo blits in reverse order.
	for (const Letter& l : cache) {
		const Ink& ink = l.ink;
		auto* font = faces[ink.face()];
		if (!font || !font->FindGlyphNoFallback(ink.code)) continue;
		const uint32_t* screen = visible.empty() ? px : clean.data();
		auto matches = [&](int offset) {
			for (auto& d : l.pixels) {
				int i = d.index + offset;
				if (i < 0 || i >= w*h || (screen[i] & 0xffffff) != d.after) return false;
			}
			return true;
		};
		int offset = 0;
		Ink placed = ink;
		if (!matches(0)) {
			for (const auto& m : picture_panels()) {
				if (ink.x < m.x || ink.y < m.y || ink.x+ink.w > m.x+m.w || ink.y+ink.h > m.y+m.h) continue;
				if (!matches(m.dy*w + m.dx)) continue;
				offset = m.dy*w + m.dx;
				placed.x += m.dx, placed.y += m.dy;
				break;
			}
			if (!offset) continue;
		}
		if (visible.empty()) clean.assign(px, px + w*h);
		for (auto& d : l.pixels) clean[d.index + offset] = d.before;
		visible.push_back(placed);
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
				list->AddImage(ImGui::GetIO().Fonts->TexID,
					{pen + g->X0*dx, top + g->Y0*dy}, {pen + g->X1*dx, top + g->Y1*dy},
					{g->U0,g->V0}, {g->U1,g->V1}, pass ? ink.tint : IM_COL32(0,0,0,210));
				pen += g->AdvanceX*dx;
			}
		}
		first = end;
	}
}
