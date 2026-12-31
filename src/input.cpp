// The mouse and keys: the tile under the mouse from our camera, zoom, the menu, screenshots; the full screen.
#include "gfx.h"
#include <timeapi.h>
#include <ddraw.h>
#include <algorithm>
#include <cmath>

static WNDPROC s_game;

// ---------------------------------------------------------------- the tile under the mouse
// The game takes the tile from the mouse's place in the view: the first tile in sight + x / 32, and keeps that x / 32 (at
// +0xec, +0xf0) for the click to add again. So it gets a place whose tile is ours, and the right numbers afterwards.
typedef int(__thiscall* mouse_t)(char*, int, int);
static mouse_t o_mouse, o_mouse2;
static POINT s_at; // the last mouse message's place, in the game's pixels
static bool tile_at(const std::shared_ptr<const World>& w, int x, int y, int& tx, int& ty) // the tile under this point of the view, in our picture
{
	if (!cfg.on || !g_map_shown || !w || x < w->rx || y < w->ry || x >= w->rx + w->rw || y >= w->ry + w->rh) return false;
	const float u = (x - w->rx + .5f) / w->rw, v = (y - w->ry + .5f) / w->rh;
	float px, py;
	if (!scene_hit(*w, hd_camera(), u, v, px, py) && // a thing: the tile that pixel is on in the game's own picture
	    !camera_pick(hd_camera(), w->map->land[w->z], u, v, px, py)) return false;
	tx = std::clamp((int)floorf(px / 32), -20, w->map->w + 20), ty = std::clamp((int)floorf(py / 32), -20, w->map->h + 20);
	return true;
}
static int pick(mouse_t orig, char* adv, int x, int y)
{
	static bool inside;
	const auto w = scene_latest();
	int tx, ty;
	// The map may lie some pixels off its tiles (a hero walks, ERA's smooth scrolling). Our picture has that in it, but others take it
	// from the mouse's place: HD Mod from the message (not with ERA), ERA's plugin inside the game's function. So neither counts here.
	int &fx = *(int*)(adv + 0xf4), &fy = *(int*)(adv + 0xf8);
	const int ofx = fx, ofy = fy, gx = x, gy = y;
	if (abs(x + fx - s_at.x) < abs(x - s_at.x)) x += fx;
	if (abs(y + fy - s_at.y) < abs(y - s_at.y)) y += fy;
	if (inside || !*(char**)(adv + 0x44) || !tile_at(w, x, y, tx, ty)) return orig(adv, gx, gy);
	uint16_t &ex = *(uint16_t*)(adv + 0xe4), &ey = *(uint16_t*)(adv + 0xe6);
	const uint16_t ox = ex, oy = ey;
	const int X = (int16_t)(ox << 6) >> 6, Y = (int16_t)(oy << 6) >> 6;
	const int dx = tx - X, dy = ty - Y, k = std::clamp(dx, 1, w->rw / 32 - 1), m = std::clamp(dy, 1, w->rh / 32 - 1);
	int &cx = *(int*)(adv + 0xec), &cy = *(int*)(adv + 0xf0);
	const bool same = cx == dx && cy == dy;
	cx = same ? k : -1, cy = same ? m : -1;
	ex = (ox & ~0x3ff) | ((X + dx - k) & 0x3ff), ey = (oy & ~0x3ff) | ((Y + dy - m) & 0x3ff);
	fx = fy = 0;
	inside = true;
	const int r = orig(adv, k * 32 + 16, m * 32 + 16);
	inside = false;
	ex = ox, ey = oy, cx = dx, cy = dy, fx = ofx, fy = ofy;
	return r;
}
static int __fastcall h_mouse(char* adv, int, int x, int y) { return pick(o_mouse, adv, x, y); }   // the player's turn
static int __fastcall h_mouse2(char* adv, int, int x, int y) { return pick(o_mouse2, adv, x, y); } // another's

// Dimension Door, Scuttle Boat and leaving HotA's airship let the player choose a tile: windows with nothing but the map in them, which
// take the mouse's place / 32 themselves (and HD Mod the spell's reach). So they get the tile's place in the game's own flat view.
static bool choosing()
{
	const char* d = at<char*>(0x6992d0), *map = at<char*>(0x6992b8);
	if (!d || !map || !(d = *(char**)(d + 0x54)) || !(map = *(char**)(map + 0x44)) || d == map) return false; // (the uppermost window)
	const char* const* item = *(char***)(d + 0x34);
	const char* view = *(char**)(map + 0x50);
	return item && *(char***)(d + 0x38) == item + 1 && *item && view && !memcmp(*item + 0x18, view + 0x18, 8);
}
static void in_battle(int& x, int& y) // a point of our picture, in the game's pixels: where the game has what's there
{
	const auto f = scene_latest();
	if (!f || f->rw <= 0 || f->rh <= 0) return;
	int a = x * f->rw / g_game_w, b = y * f->rh / g_game_h;
	if (battle_mouse(a, b)) x = (a * g_game_w + f->rw / 2) / f->rw, y = (b * g_game_h + f->rh / 2) / f->rh;
}
// Where the mouse is right now: HD Mod asks in a battle when Shift or Ctrl goes down, for the creature whose reach it shows
static void(__thiscall* o_where)(void*, int*, int*);
static void __fastcall h_where(void* mouse, int, int* x, int* y)
{
	o_where(mouse, x, y);
	if (g_battle_shown) in_battle(*x, *y);
}
static LPARAM chosen(LPARAM l)
{
	int x, y;
	if (!g_map_shown || !choosing() || !tile_at(scene_latest(), (short)LOWORD(l), (short)HIWORD(l), x, y)) return l;
	const uint16_t* v = (uint16_t*)(at<char*>(0x6992b8) + 0xe4); // where the view starts: 10 bits each
	return MAKELPARAM((x - ((int16_t)(v[0] << 6) >> 6)) * 32 + 16, (y - ((int16_t)(v[1] << 6) >> 6)) * 32 + 16);
}

// A right click's window opens at its tile's place in the game's own flat view, 32 pixels a tile. So for that long the view
// starts where the tile lies under the mouse (g_view_shift: our picture stays).
typedef int(__thiscall* info_t)(char*, const char*, int, int);
static info_t o_info;
POINT g_view_shift;
static int __fastcall h_info(char* adv, int, const char* msg, int a, int b)
{
	const auto w = scene_latest();
	uint16_t &ex = *(uint16_t*)(adv + 0xe4), &ey = *(uint16_t*)(adv + 0xe6);
	auto ten = [](uint16_t v) { return (int16_t)(v << 6) >> 6; };
	const int dx = ten(*(uint16_t*)(adv + 0xe8)) - ten(ex), dy = ten(*(uint16_t*)(adv + 0xea)) - ten(ey);
	const int mx = at<uint8_t>(0x40a6b8), my = at<uint8_t>(0x40a6c1); // the middle: the game shows the selected hero for that one, which isn't on the map
	if (!(*(int*)(msg + 0xc) & 0x200) || !cfg.on || !g_map_shown || !w || g_view_shift.x || g_view_shift.y || (dx == mx && dy == my)) return o_info(adv, msg, a, b);
	int x = std::clamp((int)(s_at.x - w->rx) / 32, 0, std::max(w->rw / 32 - 1, 0));
	const int y = std::clamp((int)(s_at.y - w->ry) / 32, 0, std::max(w->rh / 32 - 1, 0));
	if (x == mx && y == my) x++;
	const uint16_t ox = ex, oy = ey;
	ex = (ox & ~0x3ff) | ((ten(ox) + dx - x) & 0x3ff), ey = (oy & ~0x3ff) | ((ten(oy) + dy - y) & 0x3ff);
	g_view_shift = { x - dx, y - dy };
	const int r = o_info(adv, msg, a, b);
	g_view_shift = {};
	ex = ox, ey = oy, *(int*)(adv + 0xec) = dx, *(int*)(adv + 0xf0) = dy;
	return r;
}

// ---------------------------------------------------------------- full screen
// F4, and "Full-screen mode" in HD Mod's launcher: a window without a frame over the whole monitor, the game's picture as
// large as fits. The game's own way is another display mode, which HD Mod refuses for all but the monitor's own sizes and
// which doesn't come back from there. Its switch stays the one that counts: it is kept in its settings, and its menu bar and
// the window's place go by it.
#define FULL at<int>(0x698808)
int g_game_w = 800, g_game_h = 600;
static bool s_known; // the game's functions for it
static UINT s_switch;
static bool s_launcher_full;
static int s_borderless = 2;
constexpr UINT fullCommand = 0x9c49, borderCommand = 0xd320, workCommand = 0xd321;

static void menu_label(HMENU menu, UINT id, const wchar_t* caption)
{
	MENUITEMINFOW info = { sizeof info };
	info.fMask = MIIM_STRING;
	info.dwTypeData = const_cast<wchar_t*>(caption);
	SetMenuItemInfoW(menu, id, FALSE, &info);
}

// HD Mod rebuilds the menu when leaving fullscreen. Find View by its command,
// so the position and system code page of the localised label do not matter.
static void display_menu(HWND window)
{
	HMENU bar = GetMenu(window);
	if (!bar) return;
	for (int i = 0; i < GetMenuItemCount(bar); ++i) {
		HMENU view = GetSubMenu(bar, i);
		if (!view) continue;
		if (g_polish && GetMenuState(view, 40140, MF_BYCOMMAND) != (UINT)-1)
			menu_label(view, 40140, L"&Wyj\u015bcie");
		if (GetMenuState(view, fullCommand, MF_BYCOMMAND) == (UINT)-1) continue;
		if (g_polish) menu_label(view, fullCommand, L"Pe\u0142ny ekran\tF4");
		if (GetMenuState(view, borderCommand, MF_BYCOMMAND) == (UINT)-1)
			AppendMenuW(view, MF_STRING, borderCommand, g_polish ? L"Okno bez ramek" : L"Borderless window");
		if (GetMenuState(view, workCommand, MF_BYCOMMAND) == (UINT)-1)
			AppendMenuW(view, MF_STRING, workCommand, g_polish ? L"Okno bez ramek z paskiem zada\u0144" : L"Borderless window with taskbar");
	}
}
void request_window_mode() // Reconfigure only on the owning thread, outside the menu lock.
{
	if (s_switch) PostMessageA(g_hwnd, s_switch, 0, 0);
}
RECT picture_in(int w, int h) // the game's picture in a window: all of it, or as much as keeps its proportions
{
	const double a = (double)g_game_w / g_game_h, b = (double)w / h;
	const int pw = b > a * 1.01 ? (int)lround(h * a) : w, ph = b < a / 1.01 ? (int)lround(w / a) : h;
	const int x = (w - pw) / 2, y = (h - ph) / 2;
	return { x, y, x + pw, y + ph };
}
static POINT to_game(POINT p) // from the window's pixels to the game's
{
	RECT r;
	if (!GetClientRect(g_hwnd, &r) || r.right < 1 || r.bottom < 1 || (r.right == g_game_w && r.bottom == g_game_h)) return p;
	const RECT q = picture_in(r.right, r.bottom);
	const bool full = FULL;
	auto to = [full](LONG v, LONG a, LONG b, int n) { const int k = (int)floor((v - a + .5) * n / (b - a)); return (LONG)(full ? std::clamp(k, 0, n - 1) : k); }; // (beside a window is beside it)
	return { to(p.x, q.left, q.right, g_game_w), to(p.y, q.top, q.bottom, g_game_h) };
}
// A town with another size for it or its windows: the point of the whole picture under this one of the screen's (game pixels)
static bool town_resized() { return g_town_shown && (cfg.town_size < 1 || cfg.town_ui > 1); }
static POINT in_town(POINT p)
{
	if (!town_resized() || g_menu) return p;
	const float k = std::clamp(cfg.town_size, .4f, 1.f), cx = g_game_w / 2.f, cy = g_game_h / 2.f;
	const int n = g_town_nwin;
	if (n) { // a window is open: only what is in one counts, the topmost first
		const float u = town_win_scale(g_game_w, g_game_h), x = cx + (p.x + .5f - cx) / u, y = cy + (p.y + .5f - cy) / u;
		for (int i = n - 1; i >= 0; i--) if (const TownWin r = g_town_win[i]; x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) return { (LONG)x, (LONG)y };
		return { 0, 0 };
	}
	const int W = std::min(800, g_game_w), H = std::min(226, g_game_h);
	if (g_town_panel) {
		const float u = std::min(std::clamp(cfg.town_ui, 1.f, 2.5f), (float)g_game_w / W), foot = g_game_h * (1 + k) / 2;
		const float x = (p.x + .5f - (g_game_w - W * u) / 2) / u, y = (p.y + .5f - (foot - H * u)) / u;
		if (x >= 0 && x < W && y >= 0 && y < H) return { (LONG)((g_game_w - W) / 2 + x), (LONG)(g_game_h - H + y) };
	}
	auto at = [k](LONG v, int size) { return (LONG)std::clamp((int)floorf((v + .5f - size * (1 - k) / 2) / k), 0, size - 1); };
	return { at(p.x, g_game_w), at(p.y, g_game_h) };
}
// HD Mod makes the window for this way of drawing as one that knows nothing of Windows' display scaling. Windows then takes
// our picture down to 96 dots an inch and enlarges it again: at 150 % a 4K screen showed no more than 2560 x 1440, blurred.
static HWND WINAPI h_window(DWORD ex, LPCSTR c, LPCSTR t, DWORD style, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, void* d)
{
	SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // (as in HD Mod's other ways)
	return CreateWindowExA(ex, c, t, style, x, y, w, h, p, m, i, d);
}
static RECT windowed(LONG style) // the window without full screen: as large as Windows made it before, if it fits
{
	const UINT dpi = std::max(GetDpiForWindow(g_hwnd), 96u);
	RECT f = {};
	AdjustWindowRectExForDpi(&f, style, GetMenu(g_hwnd) != nullptr, 0, dpi);
	MONITORINFO m = { sizeof m };
	float k = dpi / 96.f;
	if (GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &m))
		k = std::min({ k, float(m.rcWork.right - m.rcWork.left - (f.right - f.left)) / g_game_w, float(m.rcWork.bottom - m.rcWork.top - (f.bottom - f.top)) / g_game_h });
	k = std::max(k, 1.f);
	RECT r = { 0, 0, f.right - f.left + lroundf(g_game_w * k), f.bottom - f.top + lroundf(g_game_h * k) };
	OffsetRect(&r, at<int>(0x698800), at<int>(0x698804));
	return r;
}
static void pointer_size() // HD Mod's other ways enlarge the mouse pointer as much as the picture; for this one it goes by Windows' scaling
{
	RECT r;
	static LONG was;
	if (!s_known || !GetClientRect(g_hwnd, &r) || r.right < 1 || r.bottom < 1 || (r = picture_in(r.right, r.bottom), r.right - r.left == was)) return;
	int *w = hd_var("HD.SRez.X"), *h = hd_var("HD.SRez.Y"), *dpi = hd_var("HD.dpi"), *again = hd_var("HD.scx2.reset");
	if (!w || !h || !dpi || !again) return;
	was = r.right - r.left;
	*w = was, *h = r.bottom - r.top, *dpi = 96 << 16 | 96;
	if (*again) ((void(*)())*again)();
}
static void full_screen(bool on)
{
	static LONG style = 0x10ca0000; // the game's window
	if (on && GetWindowLongA(g_hwnd, GWL_STYLE) & WS_CAPTION) style = GetWindowLongA(g_hwnd, GWL_STYLE) & ~(WS_MINIMIZE | WS_MAXIMIZE);
	FULL = on;
	SetWindowLongA(g_hwnd, GWL_STYLE, on ? WS_POPUP | WS_VISIBLE : style);
	SetWindowLongA(g_hwnd, GWL_EXSTYLE, 0);
	((void(__fastcall*)(void*))0x4f8810)(nullptr); // the menu bar
	if (!on) display_menu(g_hwnd);
	MONITORINFO m = { sizeof m };
	RECT r = {};
	if (on && GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &m))
		r = cfg.window_mode == 3 ? m.rcWork : m.rcMonitor;
	else r = windowed(style);
	SetWindowPos(g_hwnd, HWND_NOTOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
	if (!cfg.window_mode) ((void(*)())0x50c370)(); // Only HD Mod's own F4 mode writes its settings.
	CallWindowProcA(s_game, g_hwnd, WM_EXITSIZEMOVE, 0, 0); // (HD Mod holds the mouse in the window, or lets it go)
	GetClientRect(g_hwnd, &r);
	logf("full screen %s: %ldx%ld for %dx%d", on ? "on" : "off", r.right, r.bottom, g_game_w, g_game_h);
}
static BOOL WINAPI h_cursor(POINT* p) // the game takes it as it is
{
	if (!GetCursorPos(p)) return FALSE;
	if (g_hwnd) ScreenToClient(g_hwnd, p), *p = in_town(to_game(*p)), ClientToScreen(g_hwnd, p);
	return TRUE;
}
static BOOL WINAPI h_clip(const RECT* r) // HD Mod means the game's size
{
	RECT c;
	if (r && g_hwnd && GetClientRect(g_hwnd, &c) && c.right > 0 && c.bottom > 0) c = picture_in(c.right, c.bottom), MapWindowPoints(g_hwnd, nullptr, (POINT*)&c, 2), r = &c;
	return ClipCursor(r);
}
static BOOL WINAPI h_modes(LPCSTR dev, DWORD i, DEVMODEA* m) // one more behind the last: the size the game has, whatever it is (it stands in its code, from HD Mod)
{
	if (EnumDisplaySettingsA(dev, i, m)) return TRUE;
	if (!i || i >= ENUM_REGISTRY_SETTINGS || !EnumDisplaySettingsA(dev, i - 1, m)) return FALSE;
	m->dmPelsHeight = at<int>(0x601f8d), m->dmPelsWidth = at<int>(0x601f92);
	return TRUE;
}
static UINT WINAPI h_start(UINT ms) // the game's last call before it reads its settings and HD Mod asks whether the size will do
{
	if (GetModuleHandleA("ZDRAW.dll") && at<uint8_t>(0x601a67) == 32) // WoG's own helper tells the game of a screen with 16 bits and makes its pictures so; HD Mod's have 32 here
		logf("WoG: past ZDRAW.dll %d %d", import_over(nullptr, "GetDeviceCaps", GetDeviceCaps), import_over(nullptr, "DirectDrawCreate", DirectDrawCreate));
	int n = 0;
	for (const char* m : { "_HD3_.dll", "HD_HOTA.dll", "HD_WOG.dll", "HD_SOD.dll" }) n += GetModuleHandleA(m) && import_over(m, "EnumDisplaySettingsA", h_modes); // (HD Mod has a part for each version of the game)
	if (n < 2) logf("full screen: only %d ask", n);
	return timeBeginPeriod(ms);
}
void full_screen_init()
{
	s_known = !IsBadReadPtr((void*)0x601f8c, 10) && at<uint32_t>(0x4f8810) == 0x0875c985 && at<uint8_t>(0x50c370) == 0xe9 && at<uint8_t>(0x601f8c) == 0x68 && at<uint8_t>(0x601f91) == 0x68;
	if (!s_known) { logf("full screen: not the game I know"); return; }
	import_over(nullptr, "timeBeginPeriod", h_start);
	import_over(nullptr, "CreateWindowExA", h_window);
}

// ---------------------------------------------------------------- messages
static void screenshot()
{
	const std::string dir = g_dir + "Screenshots";
	if (!CreateDirectoryA(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
		logf("Cannot create %s", dir.c_str());
		return;
	}
	// The previous PNG may still be queued. Reserve its number until the next run.
	static int next;
	while (next < 10000) {
		char name[32];
		sprintf_s(name, "\\hd%04d.png", next++);
		const std::string path = dir + name;
		if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) {
			gfx_dump(path.c_str(), 0, false);
			return;
		}
	}
	logf("No free screenshot name in %s", dir.c_str());
}
static bool over_map(HWND h, LPARAM l, bool screen)
{
	POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
	if (screen && !g_test) ScreenToClient(h, &p);
	p = to_game(p);
	return g_map_shown && scene_latest() && picture_is_map((float)p.x / g_game_w, (float)p.y / g_game_h);
}
// over our settings the mouse is an arrow; the game's own choice (a horse, a sword, the map's scroll arrows) is kept until they close
typedef void(__thiscall* point_t)(char*, int, int);
static point_t o_point;
static int s_frame, s_pointers; // what the game wants to show
static void __fastcall h_point(char* mouse, int, int frame, int pointers) // (-1: as it is)
{
	if (!g_menu) { o_point(mouse, frame, pointers); return; }
	if (pointers != -1) s_pointers = pointers;
	if (frame >= 0) s_frame = frame;
	o_point(mouse, 0, 0);
}
static void menu_pointer() // on the game's thread: its window's closing button is pressed on another
{
	static bool arrow;
	char* const mouse = at<char*>(0x6992b0);
	if (arrow == g_menu || !o_point || !mouse) return;
	arrow = g_menu;
	if (arrow) s_pointers = *(int*)(mouse + 0x4c), s_frame = *(int*)(mouse + 0x50), o_point(mouse, 0, 0);
	else o_point(mouse, s_frame, s_pointers);
}

static LRESULT CALLBACK message(HWND h, UINT m, WPARAM w, LPARAM l)
{
	menu_pointer();
	if (m == WM_APP + 432 || m == WM_RBUTTONDOWN || m == WM_RBUTTONUP || m == WM_KILLFOCUS) {
		extern void town_tooltip_message(UINT);
		town_tooltip_message(m);
		if (m == WM_APP + 432) return 0;
	}
	if (s_switch && m == s_switch) {
		if (cfg.window_mode >= 2) s_borderless = cfg.window_mode;
		full_screen(cfg.window_mode ? cfg.window_mode >= 2 : s_launcher_full);
		return 0;
	}
	if (s_known && (m == WM_INITMENU || (m == WM_INITMENUPOPUP && !HIWORD(l)))) {
		const LRESULT result = CallWindowProcA(s_game, h, m, w, l);
		display_menu(h); // HotA can replace the menu when entering a battle or loading a map.
		return result;
	}
	if (s_known && m == WM_COMMAND && !l && (LOWORD(w) == borderCommand || LOWORD(w) == workCommand)) {
		s_borderless = cfg.window_mode = LOWORD(w) == workCommand ? 3 : 2;
		config_save();
		full_screen(true);
		return 0;
	}
	if (s_known && ((m == WM_KEYDOWN && w == VK_F4) || (m == WM_COMMAND && LOWORD(w) == fullCommand))) {
		if (m == WM_COMMAND || !(l >> 30 & 1)) {
			if (cfg.window_mode) {
				if (m == WM_COMMAND && !FULL) s_borderless = 2;
				cfg.window_mode = FULL ? 1 : s_borderless;
				config_save();
			} else s_launcher_full = !FULL;
			full_screen(!FULL);
		}
		return 0;
	}
	if (s_known && FULL && (m == WM_DISPLAYCHANGE || (m == WM_SETTINGCHANGE && w == SPI_SETWORKAREA && cfg.window_mode == 3))) full_screen(true);
	if (m == WM_ACTIVATEAPP) gfx_active(w != 0);
	if (m == WM_SIZE) pointer_size();
	const bool mouse = m >= WM_MOUSEFIRST && m <= WM_MOUSELAST;
	if (mouse && m != WM_MOUSEWHEEL) { const POINT p = s_at = to_game({ (short)LOWORD(l), (short)HIWORD(l) }); l = MAKELPARAM(p.x, p.y); } // from here on in the game's pixels
	if (m == WM_KEYDOWN && w == 'O' && GetKeyState(VK_CONTROL) < 0 && !(l >> 30 & 1)) {
		if (GetKeyState(VK_SHIFT) < 0) cfg.on = !cfg.on, config_save(); // (the map changes when the game next draws it)
		else menu_open(!g_menu);
		return 0;
	}
	if (m == WM_KEYDOWN && w == 'F' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0) { if (!(l >> 30 & 1)) cfg.fog_smoke = (cfg.fog_smoke + 1) % 3, config_save(); return 0; }
	if (m == WM_KEYDOWN && w == VK_F11) { if (!(l >> 30 & 1)) screenshot(); return 0; }
	if (g_menu) {
		if (menu_message(m, w, mouse && m != WM_MOUSEWHEEL ? MAKELPARAM((short)LOWORD(l) * g_out_w / g_game_w, (short)HIWORD(l) * g_out_h / g_game_h) : l)) return 0;
	}
	if (mouse && m != WM_MOUSEWHEEL) { const POINT p = in_town({ (short)LOWORD(l), (short)HIWORD(l) }); l = MAKELPARAM(p.x, p.y); }
	if (m == WM_MOUSEMOVE) g_mouse_u = (float)(short)LOWORD(l) / g_game_w, g_mouse_v = (float)(short)HIWORD(l) / g_game_h;
	if (mouse && m != WM_MOUSEWHEEL) l = chosen(l);
	if (g_town_shown && mouse && m != WM_MOUSEWHEEL) {
		const auto f = scene_latest();
		if (f && f->rw > 0 && f->rh > 0) {
			int x = (short)LOWORD(l) * f->rw / g_game_w, y = (short)HIWORD(l) * f->rh / g_game_h;
			if (town_mouse(x, y)) l = MAKELPARAM((x * g_game_w + f->rw / 2) / f->rw, (y * g_game_h + f->rh / 2) / f->rh);
		}
	}
	if (g_battle_shown && mouse) {
		int x = (short)LOWORD(l), y = (short)HIWORD(l);
		const auto f = scene_latest();
		if (f && battle_drag(m, w, x * f->rw / g_game_w, y * f->rh / g_game_h)) return 0;
		if (m != WM_MOUSEWHEEL) in_battle(x, y), l = MAKELPARAM(x, y);
	}
	if (m == WM_MOUSEWHEEL && cfg.on && over_map(h, l, true)) { // over the map: zoom
		cfg.zoom = std::clamp(cfg.zoom * powf(1.12f, (short)HIWORD(w) / 120.f), .6f, 3.f);
		return 0;
	}
	if (m == WM_ERASEBKGND) return 1;
	return CallWindowProcA(s_game, h, m, w, l);
}

// ERA saves power: it lets PeekMessageA sleep every other time. Meant for the game's loop, but the graphics driver's own
// thread waits with that function too: 3 pictures a second instead of 100. So: only the game's thread
static DWORD s_thread;
static void *s_peek_era, *s_peek_back, *s_peek = PeekMessageW;
static __declspec(naked) void peek()
{
	__asm {
		mov eax, fs:[24h]
		cmp eax, s_thread
		jne other
		push s_peek_back
		jmp s_peek_era
	other:
		jmp s_peek
	}
}
void input_init(bool known) // (the game's thread, with its window and the other mods' hooks there)
{
	s_thread = GetCurrentThreadId();
	const uint32_t p = (uint32_t)GetProcAddress(GetModuleHandleA("user32.dll"), "PeekMessageA");
	if (GetModuleHandleA("era.dll") && at<uint8_t>(p) == 0xe8) { // (it calls its own from there)
		uint8_t j[5] = { 0xe9 };
		s_peek_back = (void*)(p + 5), s_peek_era = (void*)(p + 5 + at<int32_t>(p + 1));
		*(int32_t*)(j + 1) = (int32_t)peek - (int32_t)(p + 5), patch(p, j, 5);
	}
	s_game = (WNDPROC)SetWindowLongA(g_hwnd, GWL_WNDPROC, (LONG)message);
	if (s_known) {
		import_over(nullptr, "GetCursorPos", h_cursor), import_over("_HD3_.dll", "GetCursorPos", h_cursor), import_over("_HD3_.dll", "ClipCursor", h_clip);
		s_launcher_full = FULL != 0;
		s_switch = RegisterWindowMessageA("Heroes3HD2D.DisplayMode");
		if (cfg.window_mode >= 2) s_borderless = cfg.window_mode;
		if (FULL || cfg.window_mode) full_screen(cfg.window_mode ? cfg.window_mode >= 2 : s_launcher_full);
		else {
			display_menu(g_hwnd);
			const RECT r = windowed(GetWindowLongA(g_hwnd, GWL_STYLE));
			SetWindowPos(g_hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
		}
	}
	pointer_size();
	if (!known) return;
	if (!hook_over(0x50cea0, h_point, o_point) || !hook_over(0x50d700, h_where, o_where)) logf("the mouse pointer is not the one I know");
	if (!hook_over(0x40e2c0, h_mouse, o_mouse) || !hook_over(0x40de10, h_mouse2, o_mouse2)) logf("the mouse functions are not the ones I know");
	else if (at<uint32_t>(0x40a6b2) != 0xecbe83 || at<uint32_t>(0x40a6bb) != 0xf0be83 || !hook_over(0x40a530, h_info, o_info)) logf("a right click's windows stay where the game puts them");
}
