// A letter of the game's is found and taken off the picture where it is seen: whole, darkened, cut by a window, in a window's shadow.
// Where something else is by now, nothing is.
#include "../src/lettering.cpp"
#include <cstdio>

Config cfg;
bool g_bare, g_test;
int g_page = 1252;
void logf(const char*, ...) {}
void* hook_over(uint32_t, void*, void**) { return nullptr; }
static std::vector<PanelMove> s_panels;
static std::vector<WindowAt> s_windows;
const std::vector<PanelMove>& picture_panels() { return s_panels; }
const std::vector<WindowAt>& picture_windows() { return s_windows; }

constexpr int W = 800, H = 600, X = 300, Y = 200;
static std::vector<uint32_t> page(W * H);
static uint32_t ground(int i) { return 0x302010 + i % 7 * 0x010101; }
static void __fastcall ink(char*, int, int, char* dst, int x, int y, int) // an E, 8 x 10
{
	for (int j = 0; j < 10; j++) for (int i = 0; i < 8; i++) if (i < 2 || j % 4 < 2) (*(uint32_t**)(dst + 48))[(y + j) * W + x + i] = 0xf7efd7;
}
static uint32_t dark(uint32_t c, int by) { return (c >> by) & 0x01010101u * (0xffu >> by); }
int main()
{
	ImGui::CreateContext();
	ImFont* f = ImGui::GetIO().Fonts->AddFontDefault();
	ImGui::GetIO().Fonts->Build();
	cfg.truetype = 1;
	lettering_fonts(f, f, f);
	original = (Draw)(void*)ink;
	std::vector<char> font(64 + 12 * 256), dst(64);
	font[33] = 10, *(int*)&font[64 + 'E' * 12] = 8;
	*(int*)&dst[36] = W, *(int*)&dst[40] = H, *(int*)&dst[44] = 4 * W, *(uint32_t**)&dst[48] = page.data();
	int bad = 0;
	auto see = [&](const char* what, int n, int parts, float k, auto change, std::vector<WindowAt> windows = {}) {
		for (int i = 0; i < W * H; i++) page[i] = ground(i);
		draw(font.data(), 0, 'E', dst.data(), X, Y, 0);
		s_windows = { { 100, 100, 600, 400 } }; // its own
		s_windows.insert(s_windows.end(), windows.begin(), windows.end());
		for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) change(x, y, page[y * W + x]);
		const std::vector<uint32_t> was = page;
		const uint32_t* out = lettering_prepare(page.data(), W, H);
		int left = 0; // of its colour, bright or dark
		if (n) for (int y = Y; y < Y + 10; y++) for (int x = X; x < X + 8; x++) left += light(out[y * W + x]) > 1.6f * light(ground(y * W + x)) * (k ? k : 1) + 12 && light(out[y * W + x]) < 650;
		const bool ok = (int)visible.size() == n && (!n || (visible[0].pieces == parts && (!k || fabsf((visible[0].tint & 255) - 247 * k) < 3))) && !left && page == was;
		if (!ok) printf("%s: %d letters, %d parts, brightness %.2f, %d pixels left\n", what, (int)visible.size(), n && visible.size() ? visible[0].pieces : 0, visible.size() ? (visible[0].tint & 255) / 247.f : 0, left), bad++;
	};
	auto window = [&](int x0, int y0) { return [=](int x, int y, uint32_t& c) { // one of 200 x 100 with the game's shadow: a quarter as bright, half at its rim
		if (x >= x0 && y >= y0 && x < x0 + 200 && y < y0 + 100) c = 0xffffff;
		else if (x >= x0 + 8 && y >= y0 + 8 && x < x0 + 208 && y < y0 + 108) c = dark(c, x == x0 + 207 || y == y0 + 107 ? 1 : 2);
	}; };
	see("whole", 1, 0, 1, [](int, int, uint32_t&) {});
	see("darkened", 1, 0, .5f, [](int, int, uint32_t& c) { c = dark(c, 1); });
	see("gone", 0, 0, 0, [](int x, int y, uint32_t& c) { c = ground(y * W + x); });
	see("one colour there", 0, 0, 0, [](int, int, uint32_t& c) { c = 0x7f7a6e; });
	see("another letter there", 0, 0, 0, [](int x, int y, uint32_t& c) { c = x < X + 6 ? ground(y * W + x) : 0xf7efd7; });
	see("cut from below", 1, 1, 0, window(X - 50, Y + 5), { { X - 50, Y + 5, 200, 100 } });
	see("cut from the left, the rest in the shadow", 1, 1, 0, window(X + 3 - 200, Y - 50), { { X + 3 - 200, Y - 50, 200, 100 } });
	see("half in the shadow", 1, 2, 0, window(X - 4 - 200, Y - 50), { { X - 4 - 200, Y - 50, 200, 100 } });
	see("covered", 0, 0, 0, window(X - 50, Y - 50), { { X - 50, Y - 50, 200, 100 } });
	// The language of the texts: Spanish, until there are letters that only Polish has, or a whole Russian word
	auto reads = [&](const char* what, const char* text, const wchar_t* as) {
		std::wstring got;
		for (const char* c = text; *c; c++) got += letter((unsigned char)*c);
		if (got != as) printf("%s: not read\n", what), bad++;
	};
	reads("Spanish", "\xbf" "Espa\xf1" "a\xa1", L"\u00bfEspa\u00f1a\u00a1");
	reads("Polish", "\xb3\xb9" "ka \xbf\xf1", L"\u0142\u0105ka \u017c\u0144");
	reads("Russian", " \xc3\xe5\xf0\xee\xe8", L" \u0102\u013a\u0111\u00ee\u0438");
	puts(bad ? "lettering FAILED" : "lettering OK");
	return bad != 0;
}
