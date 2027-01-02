// DLL entry, log, DirectDraw as far as the game and HD Mod use it (32-bit DirectDraw mode).
#include "gfx.h"
#define DIRECTDRAW_VERSION 0x0700
#include <ddraw.h>
#include <cstdarg>
#include <intrin.h>
#include <algorithm>

std::string g_dir;
bool g_test;
HWND g_hwnd;
std::string g_own;
static FILE* g_log;
static bool(__stdcall* s_era_log)(const char* source, const char* operation, const char* text); // (locks by itself)
static CRITICAL_SECTION g_logcs;
static void take_language();

void logf(const char* fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	if (s_era_log) {
		char when[64], text[1024];
		sprintf_s(when, "%lu ms, thread %lu", GetTickCount() % 10000000, GetCurrentThreadId());
		vsnprintf(text, sizeof text, fmt, a);
		s_era_log("Heroes3D", when, text);
		return;
	}
	if (!g_log) return;
	EnterCriticalSection(&g_logcs);
	fprintf(g_log, "%7lu %5lu ", GetTickCount() % 10000000, GetCurrentThreadId());
	vfprintf(g_log, fmt, a);
	va_end(a);
	fputc('\n', g_log);
	fflush(g_log);
	LeaveCriticalSection(&g_logcs);
}
static std::string guid(REFIID r)
{
	char b[64];
	sprintf_s(b, "%08lx-%04x-%04x", r.Data1, r.Data2, r.Data3);
	return b;
}

static int s_w = GetSystemMetrics(SM_CXSCREEN), s_h = GetSystemMetrics(SM_CYSCREEN), s_bpp = 32;
static HRESULT no(const char* what) { LOGONCE("DirectDraw: %s is not supported", what); return DDERR_UNSUPPORTED; }

struct Surf : IDirectDrawSurface7 {
	LONG refs = 1;
	int w, h, bpp, pitch;
	bool primary;
	DWORD key = 0;
	void* px = nullptr;
	HBITMAP bmp;
	HDC dc;
	Surf(int w, int h, int bpp, bool primary) : w(w), h(h), bpp(bpp), primary(primary)
	{
		struct { BITMAPINFOHEADER h; DWORD m[3]; } bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, (WORD)bpp, BI_BITFIELDS }, { 0xf800, 0x7e0, 0x1f } };
		if (bpp == 32) bi.m[0] = 0xff0000, bi.m[1] = 0xff00, bi.m[2] = 0xff;
		dc = CreateCompatibleDC(nullptr);
		bmp = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &px, nullptr, 0);
		SelectObject(dc, bmp);
		pitch = (w * bpp / 8 + 3) & ~3;
	}
	STDMETHODIMP QueryInterface(REFIID r, void** o) override { logf("surface: QueryInterface %s", guid(r).c_str()); AddRef(); *o = this; return DD_OK; }
	STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
	STDMETHODIMP_(ULONG) Release() override { return refs > 1 ? InterlockedDecrement(&refs) : 0; }
	STDMETHODIMP AddAttachedSurface(LPDIRECTDRAWSURFACE7) override { return no("AddAttachedSurface"); }
	STDMETHODIMP AddOverlayDirtyRect(LPRECT) override { return no("AddOverlayDirtyRect"); }
	STDMETHODIMP Blt(LPRECT d, LPDIRECTDRAWSURFACE7 src, LPRECT s, DWORD f, LPDDBLTFX fx) override
	{
		LOGONCE("Blt %s flags %lx from %p to %ld,%ld %ldx%ld", primary ? "(screen)" : "", f, src, d ? d->left : 0, d ? d->top : 0, d ? d->right - d->left : w, d ? d->bottom - d->top : h);
		RECT D = d ? *d : RECT{ 0, 0, w, h };
		if (f & DDBLT_COLORFILL) { HBRUSH b = CreateSolidBrush(fx ? fx->dwFillColor : 0); FillRect(dc, &D, b); DeleteObject(b); return DD_OK; }
		if (!src) return no("Blt without a source");
		Surf* o = (Surf*)src;
		RECT S = s ? *s : RECT{ 0, 0, o->w, o->h };
		if (D.right - D.left == S.right - S.left && D.bottom - D.top == S.bottom - S.top) BitBlt(dc, D.left, D.top, D.right - D.left, D.bottom - D.top, o->dc, S.left, S.top, SRCCOPY);
		else StretchBlt(dc, D.left, D.top, D.right - D.left, D.bottom - D.top, o->dc, S.left, S.top, S.right - S.left, S.bottom - S.top, SRCCOPY);
		if (primary && o->w < 640) LOGONCE("failed: a piece of %dx%d for the screen, not its picture", o->w, o->h); // (the mouse pointer that HD Mod paints: see h_var)
		else if (primary && o->bpp == 32) {
			static bool begun;
			g_game_w = o->w, g_game_h = o->h;
			if (!begun && g_hwnd) begun = true, take_language(), config_load(), input_init(record_init()), gfx_start(); // (all mods are in place by now)
			record_picture((uint32_t*)o->px, o->w, o->h, o->pitch);
			if (g_test) g_tests->frame((uint32_t*)o->px, o->w, o->h);
		}
		return DD_OK;
	}
	STDMETHODIMP BltBatch(LPDDBLTBATCH, DWORD, DWORD) override { return no("BltBatch"); }
	STDMETHODIMP BltFast(DWORD x, DWORD y, LPDIRECTDRAWSURFACE7 src, LPRECT s, DWORD f) override
	{
		LOGONCE("BltFast %s flags %lx to %lu,%lu", primary ? "(screen)" : "", f, x, y);
		Surf* o = (Surf*)src;
		RECT S = s ? *s : RECT{ 0, 0, o->w, o->h };
		BitBlt(dc, x, y, S.right - S.left, S.bottom - S.top, o->dc, S.left, S.top, SRCCOPY);
		return DD_OK;
	}
	STDMETHODIMP DeleteAttachedSurface(DWORD, LPDIRECTDRAWSURFACE7) override { return no("DeleteAttachedSurface"); }
	STDMETHODIMP EnumAttachedSurfaces(LPVOID, LPDDENUMSURFACESCALLBACK7) override { return DD_OK; }
	STDMETHODIMP EnumOverlayZOrders(DWORD, LPVOID, LPDDENUMSURFACESCALLBACK7) override { return DD_OK; }
	STDMETHODIMP Flip(LPDIRECTDRAWSURFACE7, DWORD) override { LOGONCE("Flip"); return DD_OK; }
	STDMETHODIMP GetAttachedSurface(LPDDSCAPS2, LPDIRECTDRAWSURFACE7* s) override { LOGONCE("GetAttachedSurface"); *s = this; return DD_OK; }
	STDMETHODIMP GetBltStatus(DWORD) override { return DD_OK; }
	STDMETHODIMP GetCaps(LPDDSCAPS2 c) override { c->dwCaps = primary ? DDSCAPS_PRIMARYSURFACE : DDSCAPS_OFFSCREENPLAIN; return DD_OK; }
	STDMETHODIMP GetClipper(LPDIRECTDRAWCLIPPER*) override { return no("GetClipper"); }
	STDMETHODIMP GetColorKey(DWORD, LPDDCOLORKEY) override { return no("GetColorKey"); }
	STDMETHODIMP GetDC(HDC* o) override { LOGONCE("GetDC %s", primary ? "(screen)" : ""); *o = dc; return DD_OK; }
	STDMETHODIMP GetFlipStatus(DWORD) override { return DD_OK; }
	STDMETHODIMP GetOverlayPosition(LPLONG, LPLONG) override { return no("GetOverlayPosition"); }
	STDMETHODIMP GetPalette(LPDIRECTDRAWPALETTE*) override { return no("GetPalette"); }
	STDMETHODIMP GetPixelFormat(LPDDPIXELFORMAT p) override { format(p); return DD_OK; }
	STDMETHODIMP GetSurfaceDesc(LPDDSURFACEDESC2 d) override { fill(d); return DD_OK; }
	STDMETHODIMP Initialize(LPDIRECTDRAW, LPDDSURFACEDESC2) override { return DD_OK; }
	STDMETHODIMP IsLost() override { return DD_OK; }
	STDMETHODIMP Lock(LPRECT r, LPDDSURFACEDESC2 d, DWORD, HANDLE) override
	{
		LOGONCE("Lock %s", primary ? "(screen)" : "");
		fill(d);
		if (r) d->lpSurface = (uint8_t*)px + r->top * pitch + r->left * bpp / 8;
		return DD_OK;
	}
	STDMETHODIMP ReleaseDC(HDC) override { GdiFlush(); return DD_OK; }
	STDMETHODIMP Restore() override { return DD_OK; }
	STDMETHODIMP SetClipper(LPDIRECTDRAWCLIPPER) override { return DD_OK; }
	STDMETHODIMP SetColorKey(DWORD, LPDDCOLORKEY) override { return DD_OK; }
	STDMETHODIMP SetOverlayPosition(LONG, LONG) override { return DD_OK; }
	STDMETHODIMP SetPalette(LPDIRECTDRAWPALETTE) override { return DD_OK; }
	STDMETHODIMP Unlock(LPRECT) override { return DD_OK; }
	STDMETHODIMP UpdateOverlay(LPRECT, LPDIRECTDRAWSURFACE7, LPRECT, DWORD, LPDDOVERLAYFX) override { return no("UpdateOverlay"); }
	STDMETHODIMP UpdateOverlayDisplay(DWORD) override { return DD_OK; }
	STDMETHODIMP UpdateOverlayZOrder(DWORD, LPDIRECTDRAWSURFACE7) override { return DD_OK; }
	STDMETHODIMP GetDDInterface(LPVOID*) override { return no("GetDDInterface"); }
	STDMETHODIMP PageLock(DWORD) override { return DD_OK; }
	STDMETHODIMP PageUnlock(DWORD) override { return DD_OK; }
	STDMETHODIMP SetSurfaceDesc(LPDDSURFACEDESC2, DWORD) override { return no("SetSurfaceDesc"); }
	STDMETHODIMP SetPrivateData(REFGUID, LPVOID, DWORD, DWORD) override { return no("SetPrivateData"); }
	STDMETHODIMP GetPrivateData(REFGUID, LPVOID, LPDWORD) override { return no("GetPrivateData"); }
	STDMETHODIMP FreePrivateData(REFGUID) override { return no("FreePrivateData"); }
	STDMETHODIMP GetUniquenessValue(LPDWORD) override { return no("GetUniquenessValue"); }
	STDMETHODIMP ChangeUniquenessValue() override { return no("ChangeUniquenessValue"); }
	STDMETHODIMP SetPriority(DWORD) override { return DD_OK; }
	STDMETHODIMP GetPriority(LPDWORD) override { return no("GetPriority"); }
	STDMETHODIMP SetLOD(DWORD) override { return DD_OK; }
	STDMETHODIMP GetLOD(LPDWORD) override { return no("GetLOD"); }
	void format(LPDDPIXELFORMAT p)
	{
		p->dwSize = sizeof *p, p->dwFlags = DDPF_RGB, p->dwFourCC = 0, p->dwRGBBitCount = bpp, p->dwRGBAlphaBitMask = 0;
		if (bpp == 32) p->dwRBitMask = 0xff0000, p->dwGBitMask = 0xff00, p->dwBBitMask = 0xff;
		else p->dwRBitMask = 0xf800, p->dwGBitMask = 0x7e0, p->dwBBitMask = 0x1f;
	}
	void fill(LPDDSURFACEDESC2 d)
	{
		if (!d) return;
		const DWORD size = d->dwSize; // both forms begin alike
		d->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_LPSURFACE | DDSD_PIXELFORMAT | DDSD_CAPS;
		d->dwWidth = w, d->dwHeight = h, d->lPitch = pitch, d->lpSurface = px;
		format(&d->ddpfPixelFormat);
		d->ddsCaps.dwCaps = primary ? DDSCAPS_PRIMARYSURFACE : DDSCAPS_OFFSCREENPLAIN;
		d->dwSize = size;
	}
};
static Surf* s_primary;

struct Clip : IDirectDrawClipper {
	STDMETHODIMP QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }
	STDMETHODIMP GetClipList(LPRECT, LPRGNDATA, LPDWORD) override { return no("GetClipList"); }
	STDMETHODIMP GetHWnd(HWND* h) override { *h = g_hwnd; return DD_OK; }
	STDMETHODIMP Initialize(LPDIRECTDRAW, DWORD) override { return DD_OK; }
	STDMETHODIMP IsClipListChanged(BOOL* b) override { *b = FALSE; return DD_OK; }
	STDMETHODIMP SetClipList(LPRGNDATA, DWORD) override { return DD_OK; }
	STDMETHODIMP SetHWnd(DWORD, HWND h) override { logf("clipper: window %p", h); return DD_OK; }
} s_clip;

struct DDraw : IDirectDraw7 {
	STDMETHODIMP QueryInterface(REFIID r, void** o) override { logf("DirectDraw: QueryInterface %s", guid(r).c_str()); *o = this; return DD_OK; }
	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }
	STDMETHODIMP Compact() override { return DD_OK; }
	STDMETHODIMP CreateClipper(DWORD, LPDIRECTDRAWCLIPPER* c, IUnknown*) override { *c = &s_clip; return DD_OK; }
	STDMETHODIMP CreatePalette(DWORD, LPPALETTEENTRY, LPDIRECTDRAWPALETTE*, IUnknown*) override { return no("CreatePalette"); }
	STDMETHODIMP CreateSurface(LPDDSURFACEDESC2 d, LPDIRECTDRAWSURFACE7* s, IUnknown*) override
	{
		const bool prim = (d->dwFlags & DDSD_CAPS) && (d->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE);
		const int w = d->dwFlags & DDSD_WIDTH ? d->dwWidth : s_w, h = d->dwFlags & DDSD_HEIGHT ? d->dwHeight : s_h;
		const int bpp = d->dwFlags & DDSD_PIXELFORMAT ? d->ddpfPixelFormat.dwRGBBitCount : s_bpp;
		logf("surface: %s %dx%d %d bit, caps %lx flags %lx", prim ? "screen" : "plain", w, h, bpp, d->ddsCaps.dwCaps, d->dwFlags);
		Surf* n = new Surf(w, h, bpp, prim);
		if (prim) s_primary = n;
		*s = n;
		return DD_OK;
	}
	STDMETHODIMP DuplicateSurface(LPDIRECTDRAWSURFACE7, LPDIRECTDRAWSURFACE7*) override { return no("DuplicateSurface"); }
	STDMETHODIMP EnumDisplayModes(DWORD, LPDDSURFACEDESC2, LPVOID, LPDDENUMMODESCALLBACK2) override { LOGONCE("EnumDisplayModes"); return DD_OK; }
	STDMETHODIMP EnumSurfaces(DWORD, LPDDSURFACEDESC2, LPVOID, LPDDENUMSURFACESCALLBACK7) override { return DD_OK; }
	STDMETHODIMP FlipToGDISurface() override { return DD_OK; }
	STDMETHODIMP GetCaps(LPDDCAPS a, LPDDCAPS) override { LOGONCE("GetCaps"); if (a) a->dwCaps = DDCAPS_BLT | DDCAPS_BLTSTRETCH | DDCAPS_BLTCOLORFILL; return DD_OK; }
	STDMETHODIMP GetDisplayMode(LPDDSURFACEDESC2 d) override
	{
		Surf t(8, 8, s_bpp, true);
		t.w = s_w, t.h = s_h, t.fill(d);
		d->dwRefreshRate = 60;
		return DD_OK;
	}
	STDMETHODIMP GetFourCCCodes(LPDWORD, LPDWORD) override { return no("GetFourCCCodes"); }
	STDMETHODIMP GetGDISurface(LPDIRECTDRAWSURFACE7*) override { return no("GetGDISurface"); }
	STDMETHODIMP GetMonitorFrequency(LPDWORD f) override { *f = 60; return DD_OK; }
	STDMETHODIMP GetScanLine(LPDWORD l) override { *l = 0; return DD_OK; }
	STDMETHODIMP GetVerticalBlankStatus(LPBOOL b) override { *b = TRUE; return DD_OK; }
	STDMETHODIMP Initialize(GUID*) override { return DD_OK; }
	STDMETHODIMP RestoreDisplayMode() override { LOGONCE("RestoreDisplayMode"); return DD_OK; }
	STDMETHODIMP SetCooperativeLevel(HWND h, DWORD f) override
	{
		logf("window %p, cooperative level %lx", h, f);
		if (h) g_hwnd = h;
		return DD_OK;
	}
	STDMETHODIMP SetDisplayMode(DWORD w, DWORD h, DWORD bpp, DWORD, DWORD) override { logf("mode %lux%lu %lu bit", w, h, bpp); s_w = w, s_h = h, s_bpp = bpp; return DD_OK; }
	STDMETHODIMP WaitForVerticalBlank(DWORD, HANDLE) override { return DD_OK; }
	STDMETHODIMP GetAvailableVidMem(LPDDSCAPS2, LPDWORD a, LPDWORD b) override { if (a) *a = 64 << 20; if (b) *b = 64 << 20; return DD_OK; }
	STDMETHODIMP GetSurfaceFromDC(HDC, LPDIRECTDRAWSURFACE7*) override { return no("GetSurfaceFromDC"); }
	STDMETHODIMP RestoreAllSurfaces() override { return DD_OK; }
	STDMETHODIMP TestCooperativeLevel() override { return DD_OK; }
	STDMETHODIMP GetDeviceIdentifier(LPDDDEVICEIDENTIFIER2, DWORD) override { return no("GetDeviceIdentifier"); }
	STDMETHODIMP StartModeTest(LPSIZE, DWORD, DWORD) override { return no("StartModeTest"); }
	STDMETHODIMP EvaluateMode(DWORD, DWORD*) override { return no("EvaluateMode"); }
} s_dd;

const Tests* g_tests;

extern "C" HRESULT WINAPI DirectDrawCreate(GUID* id, LPDIRECTDRAW* out, IUnknown* outer)
{
	HMODULE m = nullptr;
	char n[MAX_PATH] = "?";
	if (!GetModuleHandleA("_HD3_.dll")) { // the game started without HD Mod: Windows' own, as if we weren't here
		GetSystemDirectoryA(n, MAX_PATH);
		auto real = (decltype(&DirectDrawCreate))GetProcAddress(LoadLibraryA((std::string(n) + "\\ddraw.dll").c_str()), "DirectDrawCreate");
		logf("no HD Mod: DirectDraw is left to Windows");
		return real ? real(id, out, outer) : DDERR_GENERIC;
	}
	GetModuleHandleExA(6, (LPCSTR)_ReturnAddress(), &m), GetModuleFileNameA(m, n, MAX_PATH);
	logf("DirectDrawCreate from %s", n);
	*out = (LPDIRECTDRAW)&s_dd;
	return DD_OK;
}
extern "C" HRESULT WINAPI DirectDrawCreateEx(GUID*, LPVOID* out, REFIID, IUnknown*) { logf("DirectDrawCreateEx"); *out = &s_dd; return DD_OK; }
extern "C" HRESULT WINAPI DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx) { if (cb) cb(nullptr, (LPSTR) "Primary Display Driver", (LPSTR) "display", ctx); return DD_OK; }

// As a mod of ERA we are there before HD Mod reads its settings. It keeps the graphics mode in a variable of patcher_x86.dll
// (baratorch's own library, which ERA uses too): whoever asks for it gets 4, DirectDraw in 32 bits, which is where we take
// over. The player's choice in era.ini stays as it is: mode 4 without us can end the game at its start (it wants the
// full screen at whatever size the game has).
struct PatchVar { virtual int WINAPI size() = 0; virtual int WINAPI unused() = 0; virtual int* WINAPI value() = 0; };
static PatchVar*(WINAPI* o_var)(void*, const char*);
static bool s_plugin; // ours by another name: a mod of ERA
static PatchVar* WINAPI h_var(void* p, const char* name)
{
	PatchVar* v = o_var(p, name);
	if (!v || !name) return v;
	if (s_plugin && !strcmp(name, "HD.Option.ColorMode")) {
		int* m = v->value();
		LOGONCE("HD Mod's graphics mode: %d, now 4", *m);
		*m = 4;
	}
	if (!strcmp(name, "HD.Option.SysCursors")) { // without "System cursors" HD Mod paints the mouse pointer into the screen, piece by piece: under our picture, and not where the mouse is in ours
		int* m = v->value();
		if (!*m) LOGONCE("HD Mod's system cursors: off, now on");
		*m = 1;
	}
	return v;
}
static void*** patcher()
{
	HMODULE m = GetModuleHandleA("patcher_x86.dll");
	auto get = m ? (void***(WINAPI*)())GetProcAddress(m, "_GetPatcherX86@0") : nullptr;
	return get ? get() : nullptr;
}
int* hd_var(const char* name) // HD Mod's own parts tell each other things this way; whoever comes first makes it
{
	void*** p = patcher();
	PatchVar* v = p ? ((PatchVar*(WINAPI*)(void*, const char*))(*p)[13])(p, name) : nullptr;
	if (p && !v) v = ((PatchVar*(WINAPI*)(void*, const char*, int))(*p)[12])(p, name, 0);
	return v ? v->value() : nullptr;
}
static void take_options()
{
	void*** p = patcher();
	DWORD old;
	if (!p || !VirtualProtect(&(*p)[13], 4, PAGE_EXECUTE_READWRITE, &old)) { logf("HD Mod's options: not found. Its graphics mode has to be 4, its system cursors on"); return; }
	(void*&)o_var = (*p)[13], (*p)[13] = h_var; // VarFind
	VirtualProtect(&(*p)[13], 4, old, &old);
}

// What HD Mod's launcher is set to, "#pl.ini". (HotA's own setting doesn't tell: 2 there is any translation, not just the Polish one)
static void take_language()
{
	const int* v = hd_var("HD.Language");
	const char* s = v && *v ? (const char*)*v : "";
	auto is = [s](const char* l) { return !strncmp(s, l, 3); };
	g_polish = is("#pl");
	g_page = g_polish ? 1250 : is("#ru") || is("#ua") ? 1251 : is("#es") || is("#fr") ? 1252 : 0;
	logf("HD Mod's language: %s", s);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID)
{
	if (reason != DLL_PROCESS_ATTACH) return TRUE;
	DisableThreadLibraryCalls(inst);
	if (const HMODULE m = GetModuleHandleA("ddraw.dll"); m && m != inst && FindResourceA(m, "TOWNS", (LPCSTR)RT_RCDATA)) return TRUE; // as a mod of ERA, and any version of ours is in the game folder as well
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, MAX_PATH);
	g_dir = path;
	g_dir.resize(g_dir.find_last_of("\\/") + 1);
	if (const size_t n = g_dir.size(); n > 11 && !_stricmp(g_dir.c_str() + n - 11, "\\_HD3_Data\\")) g_dir.resize(n - 10); // (Complete: HD Mod starts its own copy of the game in there)
	InitializeCriticalSection(&g_logcs);
	char us[MAX_PATH];
	GetModuleFileNameA(inst, us, MAX_PATH);
	const char* f = strrchr(us, '\\');
	s_plugin = f && _stricmp(f + 1, "ddraw.dll");
	g_own = g_dir;
	if (s_plugin) { // what we write goes where ERA wants it
		CreateDirectoryA((g_own += "Runtime\\").c_str(), nullptr);
		CreateDirectoryA((g_own += "Heroes3D\\").c_str(), nullptr);
		MoveFileA((g_dir + "h3hd.ini").c_str(), (g_own + "h3hd.ini").c_str()); // up to 0.1.17 it was in the game's folder (one that is there already stays)
		for (const char* old : { "h3hd.log", "h3rt.log" }) DeleteFileA((g_dir + old).c_str());
		if (const HMODULE m = GetModuleHandleA("era.dll")) (void*&)s_era_log = GetProcAddress(m, "WriteLog");
	}
	if (!s_era_log) g_log = fopen((g_own + "h3hd.log").c_str(), "w");
	g_test = g_tests && getenv("H3HD_TEST");
	logf("h3hd in %s%s", path, g_test ? " (test)" : "");
	if (g_test) g_tests->init();
	if (g_test && getenv("H3HD_ASLEEP")) return TRUE; // the game with only the tests' silence, as if we weren't installed
	take_options();
	full_screen_init();
	return TRUE;
}
