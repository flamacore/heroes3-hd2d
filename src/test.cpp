// The test harness (H3HD_TEST=name): the game runs on a desktop of its own, which nobody sees (tools/h3.py); no sound, no
// network, the mouse left alone. It takes commands on the pipe \\.\pipe\h3hd_<name>: one line each, one line back.
#include "gfx.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>

static HANDLE s_shot_done;
static std::string s_shot, s_gl;
static std::mutex s_mx;
static volatile LONG s_frames;
static DWORD s_main;
static bool s_down[256];
static int s_fw = 1, s_fh = 1;        // the game's resolution
static POINT s_mouse = { 400, 300 };

static void test_frame(const uint32_t* px, int w, int h)
{
	InterlockedIncrement(&s_frames);
	s_fw = w, s_fh = h;
	std::lock_guard<std::mutex> l(s_mx);
	if (s_shot.empty()) return;
	if (FILE* o = fopen(s_shot.c_str(), "wb")) {
		int32_t hd[2] = { w, h };
		fwrite(hd, 4, 2, o), fwrite(px, 4, (size_t)w * h, o), fclose(o);
	}
	s_shot.clear();
	SetEvent(s_shot_done);
}

static int s_dpi = -9; // how Windows sees the game's thread when it asks for the mouse
static POINT window_mouse() // s_mouse is in the game's pixels, the window may be larger
{
	RECT r;
	GetClientRect(g_hwnd, &r);
	r = picture_in(r.right, r.bottom);
	return { r.left + (s_mouse.x * 2 + 1) * (r.right - r.left) / (s_fw * 2), r.top + (s_mouse.y * 2 + 1) * (r.bottom - r.top) / (s_fh * 2) };
}
static void post(UINT m, WPARAM w) { const POINT p = window_mouse(); PostMessageA(g_hwnd, m, w, MAKELPARAM(p.x, p.y)); }
// trace N: the next N calls of the game's drawing functions in the log, with who called and what
static const uint32_t TRACED[] = { 0x47b610, 0x47b680, 0x47b6e0, 0x47b730, 0x47b780, 0x47b7d0, 0x47b820, 0x47b870, 0x47b910, 0x47b9a0, 0x47b9f0, 0x47ba40, 0x47ba90,
	0x44fa80, 0x44f940, 0x44df80, 0x44e610, 0x44e370, 0x44e450, 0x44e0c0, 0x4b51f0, 0x603190, 0x493fc0, 0x43de60, 0x4947a0, 0x495590, 0x494c10, 0x494d30, 0x494f30, 0x495080, 0x494e30, 0x495460, 0x495330, 0x5a5f30, 0x5aa800, 0x5aeaa0 };
static volatile LONG s_trace;
static void __cdecl traced(int i, const uint32_t* r) // r: edi esi ebp esp ebx edx ecx eax, return, arguments
{
	if (InterlockedDecrement(&s_trace) < 0) { s_trace = 0; return; }
	const uint32_t c = r[6], *a = r + 9;
	char n[16] = "";
	if (!IsBadReadPtr((void*)c, 0x40) && (at<uint32_t>(c) == 0x63d6b0 || at<uint32_t>(c) == 0x63b9c8 || at<uint32_t>(c) == 0x63ba14)) memcpy(n, (char*)c + 4, 12);
	char b[400];
	int k = sprintf(b, "T %x from %x this %x %s:", TRACED[i], r[8], c, n);
	for (int j = 0; j < 14; j++) k += sprintf(b + k, (int)a[j] > -4000 && (int)a[j] < 4000 ? " %d" : " %x", a[j]);
	logf("%s", b);
}
static void trace_init()
{
	uint8_t* q = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
	for (int i = 0; i < (int)std::size(TRACED); i++, q += 32) { // pushad; push esp; push i; call traced; add esp, 8; popad; jmp the way back
		const uint8_t c[] = { 0x60, 0x54, 0x6a, (uint8_t)i, 0xe8, 0, 0, 0, 0, 0x83, 0xc4, 8, 0x61, 0xe9, 0, 0, 0, 0 };
		memcpy(q, c, sizeof c);
		void* was;
		if (!hook_over(TRACED[i], q, &was)) { logf("trace: %x is not as I know it", TRACED[i]); continue; }
		*(int32_t*)(q + 5) = (int32_t)traced - (int32_t)(q + 9), *(int32_t*)(q + 14) = (int32_t)was - (int32_t)(q + 18);
	}
}
// battle X Y Z TOWN type count, ... / type count, ...: the active hero's fight there; on the game's thread
static char s_battle[512];
static int s_ground[2] = { -1, -1 }; // ground LAND SPECIAL: the next battles are fought there
static void battle()
{
	int x, y, z, town, used = 0, army[2][14];
	if (sscanf(s_battle, "%d %d %d %d%n", &x, &y, &z, &town, &used) < 4) return;
	for (auto& a : army) for (int i = 0; i < 14; i++) a[i] = i < 7 ? -1 : 0;
	const char* p = s_battle + used;
	for (int side = 0, i = 0, t, n, k; *p;) {
		if (sscanf(p, " %d %d%n", &t, &n, &k) == 2) { if (i < 7) army[side][i] = t, army[side][7 + i] = n; i++, p += k; }
		else { if (*p == '/') side = 1, i = 0; p++; }
	}
	char* h = at<char*>(0x699538) + at<uint32_t>(0x4317ee) + *(int*)(at<char*>(0x69ccfc) + 4) * 0x492;
	memcpy(h + 0x91, army[0], 56);
	char* t = town < 0 ? nullptr : *(char**)(at<char*>(0x699538) + 0x21614) + town * 0x168;
	char* h2 = nullptr;
	if (s_ground[1] == -2 || !GetModuleHandleA("HotA.dll")) h2 = h + 0x492, memcpy(h2 + 0x91, army[1], 56); // the next hero (WoG's scripts want one, and HD Mod settles a fight without one by itself)
	if (s_ground[1] == -2) { // two ships: both come aboard
		for (char* q : { h, h2 }) *(uint32_t*)(q + 0x105) |= 0x40000;
	}
	const int r = ((int(__thiscall*)(void*, uint32_t, void*, void*, int, void*, void*, void*, int, int, int))(GetModuleHandleA("era.dll") ? 0x75add9 : 0x4ad160))( // (WoG's own notes whose heroes they are, for their commanders)
		at<void*>(0x6992b8), x | y << 16 | z << 26, h, h + 0x91, t ? t[1] : -1, t, h2, h2 ? h2 + 0x91 : (void*)army[1], -1, 1, 0);
	logf("the battle is over: %d", r);
}
static int(__thiscall* o_adv)(void*, void*);
static int __fastcall h_adv(void* adv, int, void* m) // the map's own message handler: where the game starts its battles
{
	if (*s_battle) battle(), *s_battle = 0;
	return o_adv(adv, m);
}

static void __fastcall h_ground(char* cm)
{
	((void(__fastcall*)(void*))0x463f90)(cm);
	if (s_ground[0] >= 0) memcpy((void*)0x66ff4c, s_ground[1] == -2 ? "CmBkBoat" : "CmBkDeck", 8);
	if (s_ground[0] >= 0) *(int*)(cm + 0x5394) = s_ground[0], *(int*)(cm + 0x53c0) = std::max(s_ground[1], -1), cm[0x53c6] = s_ground[0] == 8;
}

static int s_cast[3] = { -1 }; // cast SPELL HEX [0: the hero whose turn it is, 1: the creature] casts it there
static int(__thiscall* o_cm)(void*, void*);
static int __fastcall h_cm(void* cm, int, void* m)
{
	if (s_cast[0] >= 0) {
		const int id = s_cast[0];
		s_cast[0] = -1;
		if (char* h = *(char**)((char*)cm + 0x53cc)) *(int16_t*)(h + 0x18) = 999;
		((void(__thiscall*)(void*, int, int, int, int, int, int))0x5a0140)(cm, id, s_cast[1], s_cast[2], -1, 3, 20);
	}
	return o_cm(cm, m);
}

static std::string callers(const uint32_t* sp) // what looks like a return address, by module
{
	std::string s;
	for (int i = 0, k = 0; i < 1500 && k < 40 && !IsBadReadPtr(sp + i, 4); i++)
		if (HMODULE q = nullptr; sp[i] > 0x401000 && GetModuleHandleExA(6, (LPCSTR)sp[i], &q) && q && !IsBadReadPtr((void*)(sp[i] - 6), 6) && (*(uint8_t*)(sp[i] - 5) == 0xe8 || *(uint16_t*)(sp[i] - 6) == 0x15ff || *(uint8_t*)(sp[i] - 2) == 0xff || *(uint8_t*)(sp[i] - 3) == 0xff)) {
			char b[64], f[MAX_PATH];
			GetModuleFileNameA(q, f, MAX_PATH);
			sprintf_s(b, "%.12s+%x ", strrchr(f, '\\') + 1, sp[i] - (uint32_t)q), s += b, k++;
		}
	return s;
}
static bool s_away; // switched to another program
static std::string command(char* line)
{
	char op[32] = "", a[512] = "", b[512] = "", c[512] = "", out[512];
	sscanf(line, "%31s %511s %511s %511s", op, a, b, c);
	const std::string o = op;
	if (o == "click" || o == "rclick" || o == "rdown" || o == "rup" || o == "move" || o == "down" || o == "up") {
		static int held;
		const bool r = o[0] == 'r';
		if (*a) s_mouse = { atoi(a), atoi(b) };
		post(WM_MOUSEMOVE, held);
		if (o == "move") return "ok";
		Sleep(60);
		if (o != "up" && o != "rup") held = r ? MK_RBUTTON : MK_LBUTTON, post(r ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, held);
		if (o == "down" || o == "rdown") return "ok";
		Sleep(80);
		held = 0, post(r ? WM_RBUTTONUP : WM_LBUTTONUP, 0);
		return "ok";
	}
	if (o == "tab") { // Alt+Tab to another program and, with 0, back; b: minimized, as an exclusive full screen is
		const bool go = atoi(a) != 0, mini = atoi(b) != 0;
		if (go) PostMessageA(g_hwnd, WM_SYSKEYDOWN, VK_MENU, 0x20380001), Sleep(40);
		s_away = go, s_down[VK_MENU] = false;
		if (mini) ShowWindowAsync(g_hwnd, go ? SW_SHOWMINNOACTIVE : SW_RESTORE), Sleep(100);
		PostMessageA(g_hwnd, WM_ACTIVATE, go ? WA_INACTIVE : WA_ACTIVE, 0), PostMessageA(g_hwnd, WM_ACTIVATEAPP, !go, 0), PostMessageA(g_hwnd, go ? WM_KILLFOCUS : WM_SETFOCUS, 0, 0);
		return "ok";
	}
	if (o == "mdrag") { // from the mouse's place by a, b with the middle button
		s_down[VK_MBUTTON] = true, post(WM_MBUTTONDOWN, MK_MBUTTON), Sleep(80);
		for (int i = 1, x = s_mouse.x, y = s_mouse.y; i <= 10; i++, Sleep(30)) s_mouse = { x + atoi(a) * i / 10, y + atoi(b) * i / 10 }, post(WM_MOUSEMOVE, MK_MBUTTON);
		s_down[VK_MBUTTON] = false, post(WM_MBUTTONUP, 0);
		return "ok";
	}
	if (o == "hold") { s_down[strtol(a, 0, 0) & 255] = atoi(b) != 0; return "ok"; }
	if (o == "key") {
		const int v = strtol(a, 0, 0), vk = v & 255; // + 0x100: with Ctrl, 0x200: with Shift
		s_down[VK_CONTROL] = v >> 8 & 1, s_down[VK_SHIFT] = v >> 9 & 1;
		const LPARAM l = 1 | MapVirtualKeyA(vk, 0) << 16;
		s_down[vk & 255] = true;
		PostMessageA(g_hwnd, WM_KEYDOWN, vk, l);
		Sleep(*b ? atoi(b) : 60);
		s_down[vk & 255] = s_down[VK_CONTROL] = s_down[VK_SHIFT] = false;
		PostMessageA(g_hwnd, WM_KEYUP, vk, l | 0xc0000000);
		return "ok";
	}
	if (o == "shot") {
		ResetEvent(s_shot_done);
		{ std::lock_guard<std::mutex> l(s_mx); s_shot = a; }
		InvalidateRect(g_hwnd, nullptr, FALSE);
		return WaitForSingleObject(s_shot_done, 5000) == WAIT_OBJECT_0 ? "ok" : "no frame";
	}
	if (o == "hd") { gfx_dump(a, atoi(b)); return hd_stats(); } // what the player sees: hd file [1: and the layers under it]
	if (o == "set") {
		if (!config_set(a, (float)atof(b))) return "no such setting";
		if (!strcmp(a, "window_mode")) request_window_mode();
		return "ok";
	}
	if (o == "bare") { g_bare = atoi(a); return "ok"; }
	if (o == "rec") { gfx_record(a, atoi(b), (float)atof(c)); return "ok"; }
	if (o == "clock") return std::to_string(test_skip(atof(a)));
	if (o == "recording") return std::to_string(gfx_recording());
	if (o == "reveal") { // the whole map explored
		uint16_t* f = at<uint16_t*>(0x698a48);
		const char* v = at<char*>(0x6992b8);
		if (!f || !v) return "no map";
		const char* m = *(char**)(v + 0x5c);
		const int n = *(int*)(m + 0xd4);
		for (int i = 0; i < n * n * (m[0xd8] ? 2 : 1); i++) f[i] |= 0xff;
		return "ok";
	}
	if (o == "check") return land_check() && camera_check() && town_check() ? "ok" : "FAILED";
	if (o == "wheel") { const POINT p = window_mouse(); PostMessageA(g_hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, (short)(atoi(a) * 120)), MAKELPARAM(p.x, p.y)); return "ok"; }
	if (o == "mouse") { // the tile the game sees under it
		const char* v = at<char*>(0x6992b8);
		if (!v) return "no map";
		sprintf(out, "tile %d,%d", ((int16_t)(*(uint16_t*)(v + 0xe4) << 6) >> 6) + *(int*)(v + 0xec), ((int16_t)(*(uint16_t*)(v + 0xe6) << 6) >> 6) + *(int*)(v + 0xf0));
		return out;
	}
	if (o == "flood") { // flood N: another thread logs N lines, as the renderer's does, while the game goes on
		CloseHandle(CreateThread(nullptr, 0, [](void* n) -> DWORD { for (int i = 0; i < (int)n; i++) logf("flood %d", i); logf("flood done"); return 0; }, (void*)(intptr_t)atoi(a), 0, nullptr));
		return "ok";
	}
	if (o == "mem") { // the game's address space, MB: free, the largest piece
		MEMORYSTATUSEX g = { sizeof g };
		MEMORY_BASIC_INFORMATION b;
		size_t most = 0;
		for (char* q = nullptr; VirtualQuery(q, &b, sizeof b) && q + b.RegionSize > q; q += b.RegionSize) if (b.State == MEM_FREE) most = std::max(most, (size_t)b.RegionSize);
		GlobalMemoryStatusEx(&g);
		sprintf(out, "of %u: %u free, %u in one piece", (unsigned)(g.ullTotalVirtual >> 20), (unsigned)(g.ullAvailVirtual >> 20), (unsigned)(most >> 20));
		return out;
	}
	if (o == "poll") { int x = -1, y = -1; const auto was = SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(g_hwnd)); ((void(__thiscall*)(void*, int*, int*))0x50d700)(at<void*>(0x6992b0), &x, &y); SetThreadDpiAwarenessContext(was); sprintf(out, "%d %d", x, y); return out; } // the mouse as the game asks Windows for it
	if (o == "spot") { // where a tile is on screen, in the game's pixels
		const auto w = scene_latest();
		if (!w) return "no map";
		const Camera c = hd_camera();
		const float s = sinf(c.pitch), k = cosf(c.pitch), th = tanf(c.fov / 2), x = atoi(a) * 32 + 16.f, y = atoi(b) * 32 + 16.f;
		const float dx = x - c.tx, dy = y - c.ty - c.dist * k, dz = land_height(w->map->land[w->z], x, y) - c.tz - c.dist * s, d = -k * dy - s * dz;
		const int PX = (int)(w->rx + (dx / d / th / c.aspect + 1) / 2 * w->rw), PY = (int)(w->ry + (1 - (k * dz - s * dy) / d / th) / 2 * w->rh);
		const float U = (PX - w->rx + .5f) / w->rw, V = (PY - w->ry + .5f) / w->rh;
		float hx, hy;
		const bool thing = scene_hit(*w, c, U, V, hx, hy);
		bool edge = false; // of something, within 2 px: the mouse may be a pixel off
		for (int i = 0; i < 4; i++) {
			float ex, ey;
			const bool e = scene_hit(*w, c, U + (i & 1 ? 2.f : -2.f) / w->rw, V + (i & 2 ? 2.f : -2.f) / w->rh, ex, ey);
			edge |= e != thing || (e && (floorf(ex / 32) != floorf(hx / 32) || floorf(ey / 32) != floorf(hy / 32)));
		}
		sprintf(out, "%d %d %d %d %d %d", PX, PY, thing, thing ? (int)floorf(hx / 32) : atoi(a), thing ? (int)floorf(hy / 32) : atoi(b), edge); // and what is there: a thing? its tile
		return out;
	}
	if (o == "dialog") { // one over the map?
		const char *v = at<char*>(0x6992b8), *w = at<char*>(0x6992d0);
		if (!v || !w) return "no map";
		sprintf(out, "%s %s %p %p %p", *(void**)(w + 0x54) == *(void**)(v + 0x44) ? "none" : "open", g_map_shown ? "map" : "other", *(void**)(w + 0x50), *(void**)(w + 0x54), *(void**)(v + 0x44));
		return out;
	}
	if (o == "menu") { menu_open(!g_menu); return "ok"; }
	if (o == "def") { sprintf(out, "%p", ((void*(__fastcall*)(const char*))0x55c9c0)(a)); return out; } // loads a sprite
	if (o == "defdump") { // defdump NAME FILE [GROUP]: its first group, or that one, drawn by the game: width, height, frames; every frame on black, on yellow
		char* d = ((char*(__fastcall*)(const char*))0x55c9c0)(a);
		const int g = atoi(c);
		FILE* f = d && g < *(int*)(d + 0x28) && (*(int**)(d + 0x2c))[g] ? fopen(b, "wb") : nullptr;
		if (!f) return "no";
		const int w = *(int*)(d + 0x30), h = *(int*)(d + 0x34), n = *(int*)(*(char***)(d + 0x1c))[g], head[3] = { w, h, n };
		fwrite(head, 4, 3, f);
		std::vector<uint32_t> px((size_t)w * h);
		for (int k = 0; k < n; k++) for (uint32_t under : { 0u, 0xffff00u }) {
			std::fill(px.begin(), px.end(), under);
			((void(__thiscall*)(void*, int, int, int, int, int, int, void*, int, int, int, int, int, int, int))0x47b610)(d, g, k, 0, 0, w, h, px.data(), 0, 0, w, h, w * 4, 0, 1);
			fwrite(px.data(), 4, px.size(), f);
		}
		fclose(f);
		return std::to_string(n);
	}
	if (o == "stats") return hd_stats();
	if (o == "frames") { sprintf(out, "%ld", s_frames); return out; }
	if (o == "msg") { return std::to_string(SendMessageA(g_hwnd, strtoul(a, 0, 0), strtoul(b, 0, 0), strtoul(c, 0, 0))); }
	if (o == "win") {
		RECT r, k;
		GetWindowRect(g_hwnd, &r), GetClientRect(g_hwnd, &k);
		sprintf_s(out, "%p at %ld,%ld to %ld,%ld client %ldx%ld picture %d,%d %dx%d style %lx menu %d full %d", g_hwnd, r.left, r.top, r.right, r.bottom, k.right, k.bottom, g_out_x, g_out_y, g_out_w, g_out_h, GetWindowLongA(g_hwnd, GWL_STYLE), GetMenu(g_hwnd) != nullptr, at<int>(0x698808));
		return out;
	}
	if (o == "mods") {
		std::string s;
		for (const char* m : { "HotA.dll", "_HD3_.dll", "HD_HOTA.dll", "HW_HOTA.dll", "HD_SOD.dll", "HW_SOD.dll", "HD_WOG.dll", "HD_VGL2.dll", "patcher_x86.dll", "h3alloc.dll", "HD_MCR.dll", "HD_ES.dll", "era.dll", "vfs.dll" }) sprintf(out, "%s %p ", m, GetModuleHandleA(m)), s += out;
		return s;
	}
	if (o == "u32") {
		const uint32_t* p = (const uint32_t*)strtoul(a, 0, 16);
		std::string s;
		for (int i = 0, n = *b ? atoi(b) : 1; i < n; i++) {
			if (IsBadReadPtr(p + i, 4)) { s += "bad "; break; }
			sprintf(out, "%08x ", p[i]), s += out;
		}
		return s;
	}
	if (o == "str") { const char* p = (const char*)strtoul(a, 0, 16); return IsBadReadPtr(p, 64) ? "bad" : std::string(p, strnlen(p, 64)); }
	if (o == "poke") { *(uint32_t*)strtoul(a, 0, 16) = strtoul(b, 0, 0); return "ok"; }
	if (o == "dump") { // dump addr bytes file
		const char* p = (const char*)strtoul(a, 0, 16);
		const size_t n = strtoul(b, 0, 0);
		FILE* f = fopen(c, "wb");
		if (!f) return "no file";
		static const char zero[4096] = {};
		size_t bad = 0;
		for (size_t i = 0, k; i < n; i += k) k = std::min(n - i, 4096 - ((size_t)(p + i) & 4095)), IsBadReadPtr(p + i, k) ? (bad++, fwrite(zero, 1, k, f)) : fwrite(p + i, 1, k, f);
		fclose(f);
		return "ok, unreadable pages: " + std::to_string(bad);
	}
	if (o == "townspots") return town_spots();
	if (o == "towndump") { // towndump FILE: the open town's picture and all its buildings', for work/towns.py
		const char* tm = at<char*>(0x69954c);
		FILE* f = tm && *(char**)(tm + 0x3c) ? fopen(a, "wb") : nullptr;
		if (!f) return "no town";
		auto i4 = [&](int v) { fwrite(&v, 4, 1, f); };
		const char* q = *(char**)(*(char**)(tm + 0x3c) + 0x30);
		const int W = *(int*)(q + 0x24), H = *(int*)(q + 0x28), P = *(int*)(q + 0x2c), n = *(int*)(tm + 0x10c);
		i4((*(char**)(tm + 0x38))[4]), i4(W), i4(H), i4(n);
		for (int y = 0; y < H; y++) fwrite(*(char**)(q + 0x30) + y * P, 4, W, f);
		for (int i = 0; i < n; i++) {
			const int* b = *(int**)(tm + 0x5c + i * 4);
			char* d = (char*)b[8];
			for (int k = 0; k < 8; k++) i4(b[k]);
			const int w = *(int*)(d + 0x30), h = *(int*)(d + 0x34), groups = *(int*)(d + 0x28), fr = groups > 0 && **(int**)(d + 0x2c) ? *(int*)**(char***)(d + 0x1c) : 0;
			i4(w), i4(h), i4(fr), fwrite(d + 4, 1, 12, f);
			std::vector<uint32_t> px((size_t)w * h);
			for (int k = 0; k < fr; k++) for (uint32_t under : { 0u, 0xffffffu }) {
				std::fill(px.begin(), px.end(), under);
				((void(__thiscall*)(void*, int, int, int, int, int, int, void*, int, int, int, int, int, int, int))0x47b610)(d, 0, k, 0, 0, w, h, px.data(), 0, 0, w, h, w * 4, 0, 1);
				fwrite(px.data(), 4, px.size(), f);
			}
		}
		fclose(f);
		return std::to_string(n);
	}
	if (o == "battle") {
		if (!o_adv) { const uint32_t vt = at<uint32_t>(at<uint32_t>(0x6992b8)); o_adv = (decltype(o_adv))at<uint32_t>(vt + 8); void* h = (void*)h_adv; patch(vt + 8, &h, 4); }
		strcpy_s(s_battle, line + 7);
		return "ok";
	}
	if (o == "late") { // the screen is shown once more when a battle's pictures are gone, but its window isn't
		static void(__fastcall* const show)(void*, int, void*) = [](void* wm, int, void* d) { logf("late: shown with the battle's pictures gone"), ((void(__thiscall*)(void*, int, int, int, int))0x603190)(wm, 0, 0, 800, 600), ((void(__thiscall*)(void*, void*))0x602a60)(wm, d); };
		if (at<uint8_t>(0x462efd) != 0xe8) return "no call";
		const uint32_t rel = (uint32_t)show - 0x462f02;
		patch(0x462efe, &rel, 4);
		return "ok";
	}
	if (o == "ground") {
		const bool had = s_ground[0] >= 0;
		s_ground[0] = atoi(a), s_ground[1] = *b ? atoi(b) : -1;
		if (had) return "ok";
		for (uint32_t p = 0x4635d0; p < 0x463f90; p++) if (at<uint8_t>(p) == 0xe8 && p + 5 + at<uint32_t>(p + 1) == 0x463f90) { const uint32_t rel = (uint32_t)&h_ground - (p + 5); patch(p + 1, &rel, 4); return "ok"; }
		return "no call";
	}
	if (o == "cam") { g_bcam_to.yaw = (float)atof(a), g_bcam_to.pitch = (float)atof(b), g_bcam_to.zoom = (float)atof(c); return "ok"; }
	if (o == "hex") { // the mouse to the middle of that hex
		const auto w = scene_latest();
		if (!w || !w->battle) return "no battle";
		const int n = atoi(a), row = n / 17;
		const float x = w->map->ox + n % 17 * 44 + (row & 1 ? 0 : 22) + 36.f, y = w->map->oy + row * 42 + 112.f;
		float u, v, far_;
		if (!camera_project(battle_camera(*w), x, y, land_height(w->map->land[0], x, y), u, v, far_)) return "behind";
		sprintf(line, "move %d %d", (int)(u * w->rw), (int)(v * w->rh));
		command(line);
		sprintf(out, "%d %d", (int)(u * w->rw), (int)(v * w->rh));
		return out;
	}
	if (o == "body") { // the mouse to that creature's middle: its hex, where that is
		const auto w = scene_latest();
		if (!w || !w->battle) return "no battle";
		for (const Spr& s : w->spr) if (s.uid == 0x30000u + atoi(a) * 8 && !(s.fx & FX_FLAT)) {
			float u, v, far_;
			int X = s.w / 2; // the nearest solid spot of its middle
			for (int i = 0; i < s.w && !atlas_solid(s, X, (int)(s.h * .45f)); i++) X += i & 1 ? i + 1 : -i - 1;
			float r0, u0;
			if (!camera_on_thing(battle_camera(*w), s.ax, s.ay, 0, 0, 0, r0, u0, far_)) return "behind"; // (the view's corner, seen from its foot)
			const Camera c = battle_camera(*w);
			const float t = tanf(c.fov / 2) * far_ * 2;
			u = (s.x + X - s.ax - r0) / (t * c.aspect), v = (u0 - (s.h * .45f + s.oy - (s.y - s.ay))) * thing_height() / t;
			sprintf(line, "move %d %d", (int)(u * w->rw), (int)(v * w->rh));
			command(line);
			sprintf(out, "%d %d %d", (int)(u * w->rw), (int)(v * w->rh), (int)(s.x + X - s.ax)); // and how far beside its foot that is
			return out;
		}
		return "none";
	}
	if (o == "cast") {
		if (!o_cm) { const uint32_t vt = at<uint32_t>(at<uint32_t>(0x699420)); o_cm = (decltype(o_cm))at<uint32_t>(vt + 8); void* h = (void*)h_cm; patch(vt + 8, &h, 4); }
		s_cast[1] = atoi(b), s_cast[2] = *c ? atoi(c) : 1, s_cast[0] = atoi(a);
		return "ok";
	}
	if (o == "trace") { static bool on; if (!on) on = true, trace_init(); s_trace = atoi(a); return "ok"; }
	if (o == "where") {
		HANDLE t = OpenThread(THREAD_ALL_ACCESS, FALSE, s_main);
		CONTEXT cx = {};
		cx.ContextFlags = CONTEXT_FULL;
		SuspendThread(t), GetThreadContext(t, &cx);
		sprintf(out, "eip %lx: ", cx.Eip);
		std::vector<uint32_t> st(1500); // (copied: asking for modules while it holds the loader's lock would hang)
		for (size_t i = 0; i < st.size() && !IsBadReadPtr((uint32_t*)cx.Esp + i, 4); i++) st[i] = ((uint32_t*)cx.Esp)[i];
		ResumeThread(t), CloseHandle(t);
		return out + callers(st.data());
	}
	if (o == "gl") {
		{ std::lock_guard<std::mutex> l(s_mx); s_gl = a; }
		if (WaitForSingleObject(s_shot_done, 4000)) return "no frame";
		return "ok";
	}
	if (o == "size") { // size W H: the window's inside, in the screen's own pixels
		const auto was = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
		RECT w, c;
		GetWindowRect(g_hwnd, &w), GetClientRect(g_hwnd, &c);
		SetWindowPos(g_hwnd, nullptr, 0, 0, atoi(a) + (w.right - w.left) - c.right, atoi(b) + (w.bottom - w.top) - c.bottom, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
		GetClientRect(g_hwnd, &c), SetThreadDpiAwarenessContext(was);
		sprintf(out, "%ldx%ld aware %d", c.right, c.bottom, GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(g_hwnd)));
		return out;
	}
	if (o == "dpi") { // how Windows sees the process, the game's thread and its window: 0 unaware (enlarged by Windows), 1 the main screen's, 2 each screen's
		int v = -1;
		((HRESULT(WINAPI*)(HANDLE, int*))GetProcAddress(LoadLibraryA("shcore"), "GetProcessDpiAwareness"))(nullptr, &v);
		sprintf(out, "process %d, thread %d, window %d", v, s_dpi, GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(g_hwnd)));
		return out;
	}
	if (o == "quit") TerminateProcess(GetCurrentProcess(), 0);
	return "what?";
}
static DWORD WINAPI pipe_thread(void*)
{
	const std::string name = std::string("\\\\.\\pipe\\h3hd_") + getenv("H3HD_TEST");
	for (;;) {
		HANDLE p = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
		if (p == INVALID_HANDLE_VALUE) return 0;
		if (!ConnectNamedPipe(p, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) { CloseHandle(p); continue; }
		std::string line;
		char ch;
		DWORD n;
		while (ReadFile(p, &ch, 1, &n, nullptr) && n) {
			if (ch != '\n') { line += ch; continue; }
			const std::string r = command(&line[0]) + "\n";
			line.clear();
			WriteFile(p, r.data(), (DWORD)r.size(), &n, nullptr);
		}
		DisconnectNamedPipe(p), CloseHandle(p);
	}
}

// what a test must not do to the user's session: replaced for every module, at the function itself
static void replace(const char* mod, const char* name, void* to)
{
	void* f = (void*)GetProcAddress(LoadLibraryA(mod), name);
	if (!f) { logf("test: no %s in %s", name, mod); return; }
	uint8_t j[5] = { 0xe9 };
	*(int32_t*)(j + 1) = (int32_t)to - ((int32_t)f + 5);
	patch((uint32_t)f, j, 5);
}
static BOOL WINAPI t_true1(const void*) { return TRUE; }
static BOOL WINAPI t_setpos(int, int) { return TRUE; }
static BOOL WINAPI t_getpos(POINT* p) { if (g_hwnd && GetCurrentThreadId() == GetWindowThreadProcessId(g_hwnd, nullptr)) s_dpi = GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext()); *p = s_mouse; if (g_hwnd) *p = window_mouse(), ClientToScreen(g_hwnd, p); return TRUE; }
static HWND WINAPI t_fore() { return s_away ? GetDesktopWindow() : g_hwnd; }
static SHORT WINAPI t_key(int vk) { return s_down[vk & 255] ? (SHORT)0x8001 : 0; }
static int WINAPI t_box(HWND, LPCSTR t, LPCSTR c, UINT type) { logf("MESSAGE BOX: %s: %s", c ? c : "", t ? t : ""); return (type & 15) >= MB_YESNOCANCEL && (type & 15) <= MB_YESNO ? IDNO : IDOK; }
static int WINAPI t_boxw(HWND, LPCWSTR t, LPCWSTR c, UINT type) { logf("MESSAGE BOX: %ls: %ls", c ? c : L"", t ? t : L""); return (type & 15) >= MB_YESNOCANCEL && (type & 15) <= MB_YESNO ? IDNO : IDOK; }
static HINSTANCE WINAPI t_shell(HWND, LPCSTR, LPCSTR f, LPCSTR, LPCSTR, INT) { logf("not opened: %s", f ? f : ""); return (HINSTANCE)33; }
static BOOL(WINAPI* o_process)(LPCSTR, LPSTR, void*, void*, BOOL, DWORD, void*, LPCSTR, void*, void*);
static BOOL WINAPI t_process(LPCSTR a, LPSTR c, void* s, void* t, BOOL i, DWORD f, void* e, LPCSTR d, void* si, void* pi)
{
	if (a && strstr(a, "h3rt.exe")) return o_process(a, c, s, t, i, f, e, d, si, pi); // (ours: draws, opens no window)
	logf("not started: %s %s", a ? a : "", c ? c : "");
	return FALSE;
}
static UINT WINAPI t_wave(void*, UINT, void*, DWORD, DWORD, DWORD) { return 6; /* MMSYSERR_NODRIVER */ }
static UINT WINAPI t_none() { return 0; }
static HRESULT WINAPI t_dsound(void*, void**, void*) { return 0x88780078; }
// all of Windows' sound goes through MMDeviceEnumerator and AudioSes.dll
static HRESULT(WINAPI* o_cocreate)(REFCLSID, void*, DWORD, REFIID, void**);
static HRESULT WINAPI t_cocreate(REFCLSID c, void* o, DWORD x, REFIID i, void** p)
{
	if (c.Data1 == 0xbcde0395) { LOGONCE("sound: refused"); *p = nullptr; return 0x80040154; }
	return o_cocreate(c, o, x, i, p);
}
static DWORD WINAPI silence(void*) // should any way be left: no test at all rather than a loud one
{
	for (;; Sleep(20))
		if (GetModuleHandleA("AudioSes.dll")) logf("SOUND got through: the test ends"), TerminateProcess(GetCurrentProcess(), 4);
}
static int WINAPI t_sock3(UINT, const void*, int) { logf("network: refused"); return -1; }
static int WINAPI t_sock2(UINT, int) { return -1; }
static LONG WINAPI t_regset(HKEY, LPCSTR, DWORD, DWORD, const BYTE*, DWORD) { return 0; }

// H3HD_ASLEEP: the game as it is without us. "gl FILE": the frame HD Mod's own OpenGL renderer shows next (width, height, RGB from below)
static BOOL WINAPI t_swap(HDC dc)
{
	if (const HWND w = WindowFromDC(dc)) g_hwnd = GetAncestor(w, GA_ROOT);
	InterlockedIncrement(&s_frames);
	std::lock_guard<std::mutex> l(s_mx);
	if (!s_gl.empty()) {
		int32_t v[4] = {}, h[4] = {};
		glGetIntegerv(GL_VIEWPORT, v);
		h[0] = v[0] * 2 + v[2], h[1] = v[1] * 2 + v[3], h[2] = v[2], h[3] = v[3]; // (the picture is in the middle)
		std::vector<uint8_t> px((size_t)h[0] * h[1] * 3);
		glPixelStorei(GL_PACK_ALIGNMENT, 1), glReadBuffer(GL_BACK);
		glReadPixels(0, 0, h[0], h[1], GL_RGB, GL_UNSIGNED_BYTE, px.data());
		if (FILE* o = fopen(s_gl.c_str(), "wb")) fwrite(h, 4, 4, o), fwrite(px.data(), 1, px.size(), o), fclose(o);
		s_gl.clear();
		SetEvent(s_shot_done);
	}
	static const auto swap = (BOOL(WINAPI*)(HDC))GetProcAddress(LoadLibraryA("opengl32"), "wglSwapBuffers"); // (gdi32's own only passes it on)
	return swap(dc);
}
static LONG WINAPI t_mode(const void*, DWORD) { logf("display mode: refused"); return DISP_CHANGE_SUCCESSFUL; }
static LONG WINAPI t_mode5(const void*, void*, HWND, DWORD, void*) { logf("display mode: refused"); return DISP_CHANGE_SUCCESSFUL; }

static HICON(WINAPI* o_icon)(PICONINFO);
static HICON WINAPI t_icon(PICONINFO i)
{
	BITMAP m = {};
	GetObjectA(i->hbmColor ? i->hbmColor : i->hbmMask, sizeof m, &m);
	BITMAPINFO b = { { sizeof(BITMAPINFOHEADER), m.bmWidth, -m.bmHeight, 1, 32 } };
	std::vector<uint32_t> px((size_t)m.bmWidth * m.bmHeight);
	const HDC dc = GetDC(nullptr);
	GetDIBits(dc, i->hbmColor ? i->hbmColor : i->hbmMask, 0, m.bmHeight, px.data(), &b, DIB_RGB_COLORS), ReleaseDC(nullptr, dc);
	int x0 = 999, y0 = 999, x1 = 0, y1 = 0;
	for (int y = 0; y < m.bmHeight; y++) for (int x = 0; x < m.bmWidth; x++) if (px[(size_t)y * m.bmWidth + x] >> 24) x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
	static int n;
	if (n++ < 60) logf("cursor: %ldx%ld, what is seen of it %d,%d to %d,%d, points at %lu,%lu", m.bmWidth, m.bmHeight, x0, y0, x1, y1, i->xHotspot, i->yHotspot);
	return o_icon(i);
}
static HCURSOR WINAPI t_cursor(HINSTANCE, int x, int y, int w, int h, const void*, const void*) { logf("CreateCursor %d,%d %dx%d", x, y, w, h); return nullptr; }

static LONG WINAPI on_crash(EXCEPTION_POINTERS* e)
{
	HMODULE m = nullptr;
	char n[MAX_PATH] = "?";
	GetModuleHandleExA(6, (LPCSTR)e->ExceptionRecord->ExceptionAddress, &m), GetModuleFileNameA(m, n, MAX_PATH);
	logf("CRASH %08lx at %p in %s + %x (%p)", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, n, (uint32_t)e->ExceptionRecord->ExceptionAddress - (uint32_t)m, (void*)(e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0));
	logf("stack: %s", callers((const uint32_t*)e->ContextRecord->Esp).c_str());
	TerminateProcess(GetCurrentProcess(), 3);
	return EXCEPTION_EXECUTE_HANDLER;
}
static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI t_filter(LPTOP_LEVEL_EXCEPTION_FILTER) { return nullptr; }

static void test_init()
{
	s_main = GetCurrentThreadId();
	s_shot_done = CreateEventA(nullptr, FALSE, FALSE, nullptr);
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	SetUnhandledExceptionFilter(on_crash);
	replace("kernelbase", "SetUnhandledExceptionFilter", t_filter);
	replace("user32", "ClipCursor", t_true1);
	replace("user32", "SetCursorPos", t_setpos);
	replace("user32", "GetCursorPos", t_getpos);
	replace("user32", "GetForegroundWindow", t_fore);
	replace("user32", "GetAsyncKeyState", t_key);
	replace("user32", "GetKeyState", t_key);
	replace("user32", "MessageBoxA", t_box);
	replace("user32", "MessageBoxW", t_boxw);
	replace("shell32", "ShellExecuteA", t_shell);
	const uint32_t cp = (uint32_t)GetProcAddress(GetModuleHandleA("kernelbase"), "CreateProcessA");
	if (at<uint32_t>(cp) == 0x8b55ff8b && at<uint8_t>(cp + 4) == 0xec) (void*&)o_process = hook(cp, t_process, 5);
	else replace("kernelbase", "CreateProcessA", t_process);
	const uint32_t cc = (uint32_t)GetProcAddress(LoadLibraryA("combase"), "CoCreateInstance");
	if (cc && at<uint32_t>(cc) == 0x8b55ff8b && at<uint8_t>(cc + 4) == 0xec) (void*&)o_cocreate = hook(cc, t_cocreate, 5);
	else logf("CoCreateInstance looks different: no test"), TerminateProcess(GetCurrentProcess(), 5);
	CloseHandle(CreateThread(nullptr, 0, silence, nullptr, 0, nullptr));
	replace("winmm", "timeGetTime", test_ms);
	replace("winmm", "waveOutOpen", t_wave);
	replace("winmm", "waveOutGetNumDevs", t_none);
	replace("winmm", "midiOutGetNumDevs", t_none);
	replace("winmm", "mixerGetNumDevs", t_none);
	replace("dsound", "DirectSoundCreate", t_dsound);
	replace("dsound", "DirectSoundCreate8", t_dsound);
	replace("ws2_32", "connect", t_sock3);
	replace("ws2_32", "bind", t_sock3);
	replace("ws2_32", "listen", t_sock2);
	replace("advapi32", "RegSetValueExA", t_regset);
	for (const char* n : { "ChangeDisplaySettingsA", "ChangeDisplaySettingsW" }) replace("user32", n, t_mode); // (it would be the user's screen too)
	for (const char* n : { "ChangeDisplaySettingsExA", "ChangeDisplaySettingsExW" }) replace("user32", n, t_mode5);
	if (getenv("H3HD_CURSORS")) {
		(void*&)o_icon = hook((uint32_t)GetProcAddress(GetModuleHandleA("user32"), "CreateIconIndirect"), t_icon, 5);
		replace("user32", "CreateCursor", t_cursor);
	}
	if (const char* e = getenv("H3HD_ASLEEP")) {
		if (sscanf(e, "%dx%d", &g_game_w, &g_game_h) == 2) s_fw = g_game_w, s_fh = g_game_h;
		replace("gdi32", "SwapBuffers", t_swap);
	}
	CloseHandle(CreateThread(nullptr, 0, pipe_thread, nullptr, 0, nullptr));
}
static void test_memory() // H3HD_PIECES=MB: no free piece of the address space is larger, as with many mods
{
	const char* e = getenv("H3HD_PIECES");
	if (!e) return;
	MEMORY_BASIC_INFORMATION b;
	const size_t most = (size_t)atoi(e) << 20;
	for (char* q = nullptr; VirtualQuery(q, &b, sizeof b) && q + b.RegionSize > q; q += b.RegionSize)
		if (b.State == MEM_FREE) for (size_t o = most; o < b.RegionSize; o += most) VirtualAlloc((void*)(((size_t)b.BaseAddress + o) & ~0xffffu), 0x10000, MEM_RESERVE, PAGE_NOACCESS);
}
static const Tests s_tests = { test_init, test_frame, test_memory };
static const bool s_here = (g_tests = &s_tests) != nullptr;
