// The installer: one file that finds the game, puts Heroes3D into it, updates it and takes it out again.
//   setup.exe                                  asks what to do
//   setup.exe --install "folder" [--dlss] [--quiet]     setup.exe --remove "folder" [--quiet]
// What it does to the game: three files (they are inside this one, in a cabinet; Complete: ddraw.dll twice), one number in HD Mod's settings (hota.ini, WoG: era.ini, Complete: sod.ini); DLSS on request, from NVIDIA.
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <setupapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../helper/fetch.h"
typedef std::wstring S;

static const wchar_t *NAME = L"Heroes3D", *KEPT = L".before-hd";
static const struct Game { const wchar_t *exe, *plain, *ini, *ini0; } GAMES[] = { // what HD Mod makes of each (its usual name: the player can choose another), and its settings; one folder can hold them all
	{ L"\\h3hota HD.exe", L"\\h3hota.exe", L"\\_HD3_Data\\Settings\\hota.ini", L"\\_HD3_Data\\Settings\\#default#hota.ini" }, // Horn of the Abyss
	{ L"\\h3era HD.exe", L"\\h3era.exe", L"\\_HD3_Data\\Settings\\era.ini", L"\\_HD3_Data\\Settings\\#default#era.ini" }, // Wake of Gods: ERA
	{ L"\\_HD3_Data\\Heroes3.exe", L"\\Heroes3.exe", L"\\_HD3_Data\\Settings\\sod.ini", L"\\_HD3_Data\\Settings\\#default#sod.ini" }, // Complete, Shadow of Death: HD Mod's own copy of the game, only its launcher starts it
};
static const Game* COMPLETE = &GAMES[2];
static const wchar_t *LAUNCHER = L"\\HD_Launcher.exe", *DATA = L"\\_HD3_Data", *DDRAW = L"\\ddraw.dll";
static const wchar_t* OURS[] = { L"ddraw.dll", L"h3rt.exe", L"h3rt_nvngx.dll_forwarder.dll" }; // resources 1 .. 3
static const wchar_t* ERA_MOD = L"https://github.com/flamacore/heroes3-hd2d-era";
static bool s_quiet;

static void tell(const S& t) // for scripts: there is no console, but maybe a pipe
{
	char b[4096];
	DWORD k;
	const int n = WideCharToMultiByte(CP_UTF8, 0, (t + L"\n").c_str(), -1, b, sizeof b, nullptr, nullptr);
	if (n > 1) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n - 1, &k, nullptr);
}
static bool there(const S& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static S trim(S p) { while (p.size() > 3 && (p.back() == '\\' || p.back() == '/')) p.pop_back(); return p; }
static S why() // the last error, in words
{
	const DWORD e = GetLastError();
	wchar_t b[400] = L"";
	FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, b, 400, nullptr);
	return b;
}
static const Game* game_in(const S& d, const Game* g = GAMES) // the first of them there, from g on
{
	for (; g < std::end(GAMES); g++) if ((there(d + g->exe) || (g != COMPLETE && there(d + g->plain) && there(d + LAUNCHER))) && (there(d + g->ini) || (there(d + g->ini0) && (g != COMPLETE || (there(d + LAUNCHER) && !there(d + GAMES[0].plain) && !there(d + GAMES[1].plain)))))) return g; // (HD Mod's copy of Complete is in every folder: beside the others it counts once it was played)
	return nullptr;
}
static bool is_in(const S& d) // ours, not another wrapper's ddraw.dll
{
	if (HMODULE m = LoadLibraryExW((d + DDRAW).c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE)) {
		const bool o = FindResourceW(m, L"TOWNS", RT_RCDATA) != nullptr;
		FreeLibrary(m);
		return o;
	}
	return false;
}

// ---------------------------------------------------------------- where the game is
static S reg(HKEY root, const S& key, const wchar_t* value, REGSAM view)
{
	wchar_t b[1024];
	DWORD n = sizeof b;
	HKEY k;
	if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ | view, &k)) return L"";
	const LSTATUS r = RegGetValueW(k, nullptr, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, b, &n);
	RegCloseKey(k);
	return r ? L"" : b;
}
static void each_value(HKEY root, const wchar_t* key, const std::function<void(const S&)>& f) // its name
{
	HKEY k;
	if (RegOpenKeyExW(root, key, 0, KEY_READ, &k)) return;
	std::vector<wchar_t> b(16400);
	for (DWORD i = 0, n; n = 16383, RegEnumValueW(k, i, b.data(), &n, nullptr, nullptr, nullptr, nullptr) != ERROR_NO_MORE_ITEMS; i++) f(S(b.data(), n));
	RegCloseKey(k);
}
static std::vector<S> find_games()
{
	std::vector<S> o;
	auto add = [&](S d) {
		d = trim(d);
		if (d.size() < 3 || d[1] != ':' || GetDriveTypeW(d.substr(0, 2).append(L"\\").c_str()) != DRIVE_FIXED || !game_in(d)) return; // (a network drive that isn't there takes ages)
		for (const S& q : o) if (!_wcsicmp(q.c_str(), d.c_str())) return;
		o.push_back(d);
	};
	auto inside = [&](const S& d) { // every folder in it
		WIN32_FIND_DATAW f;
		HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &f);
		if (h == INVALID_HANDLE_VALUE) return;
		do if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY && f.cFileName[0] != '.') add(d + L"\\" + f.cFileName); while (FindNextFileW(h, &f));
		FindClose(h);
	};
	wchar_t b[MAX_PATH * 4];
	GetModuleFileNameW(nullptr, b, MAX_PATH * 4);
	S me = b;
	add(me.substr(0, me.rfind('\\')));
	// Windows remembers which programs were started
	auto started = [&](const S& n) {
		for (const wchar_t* e : { L"\\h3hota HD.exe", L"\\h3hota.exe", L"\\HotA_launcher.exe", L"\\h3era HD.exe", L"\\h3era.exe", GAMES[2].exe, L"\\Heroes3.exe", LAUNCHER }) if (const size_t i = StrStrIW(n.c_str(), e) ? StrStrIW(n.c_str(), e) - n.c_str() : S::npos; i != S::npos) add(n.substr(0, i));
	};
	each_value(HKEY_CURRENT_USER, L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache", started);
	each_value(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Compatibility Assistant\\Store", started);
	for (REGSAM v : { KEY_WOW64_32KEY, KEY_WOW64_64KEY }) {
		for (const wchar_t* id : { L"1718139055", L"1207658787" }) add(reg(HKEY_LOCAL_MACHINE, S(L"SOFTWARE\\GOG.com\\Games\\") + id, L"path", v));
		for (const wchar_t* n : { L"Heroes of Might and Magic\u00ae III", L"Heroes of Might and Magic III" }) add(reg(HKEY_LOCAL_MACHINE, S(L"SOFTWARE\\New World Computing\\") + n + L"\\1.0", L"AppPath", v));
		for (HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER }) { // what can be uninstalled
			const S u = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
			HKEY k;
			if (RegOpenKeyExW(root, u.c_str(), 0, KEY_READ | v, &k)) continue;
			wchar_t n[256];
			for (DWORD i = 0; !RegEnumKeyW(k, i, n, 256); i++) add(reg(root, u + L"\\" + n, L"InstallLocation", v));
			RegCloseKey(k);
		}
	}
	if (!o.empty()) return o; // the slower places only when it has to be
	S steam = reg(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", 0);
	if (FILE* f = steam.empty() ? nullptr : _wfopen((steam + L"\\steamapps\\libraryfolders.vdf").c_str(), L"rb")) {
		char l[2048], p[1024];
		while (fgets(l, sizeof l, f)) if (sscanf_s(l, " \"path\" \"%1023[^\"]\"", p, (unsigned)sizeof p) == 1) {
			MultiByteToWideChar(CP_UTF8, 0, p, -1, b, MAX_PATH * 4);
			S d = b;
			for (size_t i; (i = d.find(L"\\\\")) != S::npos;) d.erase(i, 1);
			inside(d + L"\\steamapps\\common");
		}
		fclose(f);
	}
	if (o.empty()) for (wchar_t c = 'A'; c <= 'Z'; c++) if (const S r = S(1, c) + L":"; GetDriveTypeW((r + L"\\").c_str()) == DRIVE_FIXED)
		for (const wchar_t* d : { L"", L"\\Games", L"\\GOG Games", L"\\Program Files (x86)", L"\\Program Files", L"\\Program Files (x86)\\GOG Galaxy\\Games" }) inside(r + d);
	return o;
}
static bool rtx()
{
	DISPLAY_DEVICEW d = { sizeof d };
	for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); i++) if (StrStrIW(d.DeviceString, L"NVIDIA") && StrStrIW(d.DeviceString, L"RTX")) return true;
	return false;
}
static bool running(const S& d) // any program in there but this one, as the game can have any name: Windows lets nobody write to one that is running
{
	bool r = false;
	wchar_t me[MAX_PATH * 4];
	GetModuleFileNameW(nullptr, me, MAX_PATH * 4);
	for (const S& p : { d, d + DATA }) {
		WIN32_FIND_DATAW f;
		HANDLE q = FindFirstFileW((p + L"\\*.exe").c_str(), &f);
		if (q == INVALID_HANDLE_VALUE) continue;
		do {
			if (!_wcsicmp(f.cFileName, wcsrchr(me, '\\') + 1)) continue;
			HANDLE h = CreateFileW((p + L"\\" + f.cFileName).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
			if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
			else r |= GetLastError() == ERROR_SHARING_VIOLATION;
		} while (!r && FindNextFileW(q, &f));
		FindClose(q);
	}
	return r;
}

// ---------------------------------------------------------------- the work: "" or what went wrong
// "<Graphics.v2.Mode> = -1": how HD Mod draws; 4 is DirectDraw in 32 bits, which is where ours takes over
static bool mode_at(const std::string& t, size_t& a, size_t& b) // its value: from a to b
{
	static const std::string K = "<Graphics.v2.Mode>";
	a = t.find(K);
	if (a == std::string::npos) return false;
	a += K.size();
	size_t e = std::min(t.find_first_of("\r\n{", a), t.size());
	const size_t q = t.find('=', a);
	if (q == std::string::npos || q >= e) { b = a; return true; }
	b = q + 1;
	while (b < e && (t[b] == ' ' || t[b] == '\t')) b++;
	while (b < e && (t[b] == '-' || (t[b] >= '0' && t[b] <= '9'))) b++;
	return true;
}
static S get_dlss(const S& d, const S& url)
{
	const S to = d + L"\\" + DLSS.name;
	std::string x;
	if (there(to)) return L""; // whoever put one there chose it
	if (!fetch(url, x)) return s_stop ? L"DLSS was not downloaded." : L"DLSS could not be downloaded from NVIDIA's GitHub page. Everything else is in place; run this again later to add it.";
	if (sha(x) != DLSS.sha) return L"The DLSS file that arrived is not the expected one, so it was thrown away. Everything else is in place.";
	return write(to, x.data(), x.size()) ? S() : L"DLSS could not be saved: " + why();
}
static UINT CALLBACK each_file(void* d, UINT m, UINT_PTR a, UINT_PTR)
{
	if (m != SPFILENOTIFY_FILEINCABINET) return NO_ERROR;
	auto* f = (FILE_IN_CABINET_INFO_W*)a;
	swprintf_s(f->FullTargetName, L"%s\\%s.new", (const wchar_t*)d, f->NameInCabinet);
	return FILEOP_DOIT;
}
static S unpack(const S& d) // the three files, from the cabinet in this one
{
	const S cab = d + L"\\h3hd.cab";
	HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_RCDATA);
	S e = !r ? L"This installer is damaged: download it again." : !write(cab, LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r)) || !SetupIterateCabinetW(cab.c_str(), 0, each_file, (void*)d.c_str()) ? L"The files could not be unpacked: " + why() : S();
	for (const wchar_t* n : OURS) {
		const S to = d + L"\\" + n, t = to + L".new";
		if (e.empty() && !MoveFileExW(t.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) e = S(n) + L" could not be written: " + why();
		DeleteFileW(t.c_str());
	}
	DeleteFileW(cab.c_str());
	return e;
}
// Wine and Proton give every program their own ddraw.dll, ours beside the game or not, unless they are told to. HD Mod's launcher
// then takes ours for an old wrapper and deletes it.
static void wine(bool on)
{
	static const wchar_t *KEY = L"Software\\Wine\\DllOverrides", *V = L"native,builtin";
	if (!GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) return;
	if (on) RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"ddraw", REG_SZ, V, (DWORD)(wcslen(V) + 1) * 2);
	else RegDeleteKeyValueW(HKEY_CURRENT_USER, KEY, L"ddraw");
}
static S install(const S& d)
{
	std::string x;
	struct Set { S ini; std::string t; };
	std::vector<Set> all;
	for (const Game* g = GAMES; (g = game_in(d, g)); g++) { // everything that can go wrong first
		Set q = { d + g->ini };
		size_t a, b;
		if (!there(q.ini) && !CopyFileW((d + g->ini0).c_str(), q.ini.c_str(), TRUE)) return L"HD Mod's settings file is missing. Start the game once with HD_Launcher.exe, then run this again."; // (HD Mod itself does the same at its first start)
		if (!read(q.ini, q.t)) return L"HD Mod's settings cannot be read: " + why();
		if (!mode_at(q.t, a, b)) return L"This HD Mod is too old. Start HD_Launcher.exe, let it update itself, then run this again.";
		q.t.replace(a, b - a, " = 4");
		all.push_back(q);
	}
	std::vector<S> in = { d };
	if (there(d + COMPLETE->ini)) in.push_back(d + DATA); // (a program looks for its dlls beside itself first)
	for (const S& p : in) if (there(p + DDRAW) && !is_in(p) && !MoveFileExW((p + DDRAW).c_str(), (p + DDRAW + KEPT).c_str(), MOVEFILE_REPLACE_EXISTING)) return L"The ddraw.dll of another program could not be put aside: " + why();
	for (const Set& q : all) if (!there(q.ini + KEPT) && !CopyFileW(q.ini.c_str(), (q.ini + KEPT).c_str(), TRUE)) return L"HD Mod's settings could not be backed up: " + why();
	if (const S e = unpack(d); !e.empty()) return e;
	if (in.size() > 1 && (!read(d + DDRAW, x) || !write(in[1] + DDRAW, x.data(), x.size()))) return L"ddraw.dll could not be written: " + why();
	for (const Set& q : all) if (!write(q.ini, q.t.data(), q.t.size())) return L"HD Mod's settings could not be written: " + why();
	wine(true);
	return L"";
}
static S remove(const S& d)
{
	std::string t, was, x;
	for (const S& dd : { d + DDRAW, d + DATA + DDRAW }) {
		if (is_in(dd.substr(0, dd.rfind('\\'))) && !DeleteFileW(dd.c_str())) return L"ddraw.dll could not be removed: " + why();
		if (there(dd + KEPT)) MoveFileW((dd + KEPT).c_str(), dd.c_str());
	}
	wine(false);
	for (const wchar_t* f : { OURS[1], OURS[2], L"h3hd.log", L"h3rt.log", L"h3rt-previous.log", L"h3hd.ini.bak" }) DeleteFileW((d + L"\\" + f).c_str());
	if (game_in(d) != &GAMES[1]) DeleteFileW((d + L"\\h3hd.ini").c_str()); // (WoG: the mod goes on with these settings)
	for (const WebFile& w : { DLSS, FSR[0], FSR[1] }) if (read(d + L"\\" + w.name, x) && sha(x) == w.sha) DeleteFileW((d + L"\\" + w.name).c_str()); // (another one was the player's own doing)
	size_t a, b, p, q;
	for (const Game& g : GAMES) if (const S ini = d + g.ini; read(ini + KEPT, was) && mode_at(was, p, q) && read(ini, t) && mode_at(t, a, b)) { // only the drawing mode goes back: what was set since stays
		t.replace(a, b - a, was, p, q - p);
		if (!write(ini, t.data(), t.size())) return L"HD Mod's settings could not be written: " + why();
		DeleteFileW((ini + KEPT).c_str());
	}
	return L"";
}

// ---------------------------------------------------------------- what is on the screen
static HRESULT CALLBACK on_dialog(HWND w, UINT m, WPARAM a, LPARAM l, LONG_PTR p)
{
	if (m == TDN_HYPERLINK_CLICKED) ShellExecuteW(nullptr, L"open", (const wchar_t*)l, nullptr, nullptr, SW_SHOWNORMAL);
	const auto* on = (const std::function<void(HWND, UINT, WPARAM)>*)p;
	if (on && *on) (*on)(w, m, a);
	return S_OK;
}
struct Ask {
	S title, text, foot, tick;
	std::vector<std::pair<int, S>> links, radios;
	PCWSTR icon = nullptr;
	int radio = 0, close = TDCBF_CLOSE_BUTTON, flags = 0;
	bool ticked = false;
	std::function<void(HWND, UINT, WPARAM)> on;
	int show()
	{
		std::vector<TASKDIALOG_BUTTON> k, r;
		for (auto& e : links) k.push_back({ e.first, e.second.c_str() });
		for (auto& e : radios) r.push_back({ e.first, e.second.c_str() });
		TASKDIALOGCONFIG c = { sizeof c };
		c.hInstance = GetModuleHandleW(nullptr);
		c.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_ALLOW_DIALOG_CANCELLATION | flags | (k.empty() ? 0 : TDF_USE_COMMAND_LINKS) | (ticked ? TDF_VERIFICATION_FLAG_CHECKED : 0);
		c.dwCommonButtons = close, c.pszWindowTitle = NAME, c.pszMainInstruction = title.c_str(), c.pszContent = text.c_str();
		if (icon) c.pszMainIcon = icon; else c.dwFlags |= TDF_USE_HICON_MAIN, c.hMainIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1));
		c.cButtons = (UINT)k.size(), c.pButtons = k.data(), c.cRadioButtons = (UINT)r.size(), c.pRadioButtons = r.data(), c.nDefaultRadioButton = radio;
		c.pszFooter = foot.empty() ? nullptr : foot.c_str(), c.pszVerificationText = tick.empty() ? nullptr : tick.c_str();
		c.pfCallback = on_dialog, c.lpCallbackData = (LONG_PTR)&on, c.cxWidth = 300;
		int o = 0;
		BOOL v = FALSE;
		TaskDialogIndirect(&c, &o, &radio, &v);
		ticked = v != 0;
		return o;
	}
};
static void say(const S& title, const S& text, PCWSTR icon)
{
	if (s_quiet) { tell(title + L" " + text); return; }
	Ask a;
	a.title = title, a.text = text, a.icon = icon;
	a.show();
}
static S choose()
{
	S o;
	IFileOpenDialog* d;
	if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return o;
	d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
	d->SetTitle(L"The folder of Heroes III, the one with HD_Launcher.exe in it");
	IShellItem* i;
	PWSTR p;
	if (SUCCEEDED(d->Show(nullptr)) && SUCCEEDED(d->GetResult(&i))) { if (SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &p))) o = p, CoTaskMemFree(p); i->Release(); }
	d->Release();
	return trim(o);
}
static bool may_write(const S& d)
{
	const S t = d + L"\\h3hd.new";
	HANDLE h = CreateFileW(t.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
	if (h == INVALID_HANDLE_VALUE) return false;
	CloseHandle(h);
	return true;
}
static int work(const S& d, bool in, bool dlss, const S& url, bool raised) // 0: done
{
	const Game* game = game_in(d);
	if (!game) {
		const wchar_t* half = there(d + GAMES[0].plain) ? L"Horn of the Abyss" : there(d + GAMES[1].plain) ? L"Wake of Gods" : there(d + COMPLETE->plain) ? L"The game" : nullptr;
		say(half ? L"HD Mod is missing" : L"That is not the game's folder", half && there(d + LAUNCHER) ? S(half) + L" is there, but HD Mod has not been set up yet. Start HD_Launcher.exe in that folder once, then run this again."
			: there(d + L"\\HOMM3 2.0.exe") ? L"This is Ubisoft's HD Edition. HD Mod, which this needs, doesn't run on it. The Complete edition from GOG works."
			: half ? S(half) + L" is there, but it needs HD Mod as well. That is free: <a href=\"https://sites.google.com/site/heroes3hd/eng/download\">HD Mod's download page</a>.\n\nInstall it into this folder, then run this again."
			: L"It needs Heroes III Complete with <a href=\"https://sites.google.com/site/heroes3hd/eng/download\">HD Mod</a>, which is free: the folder with \"HD_Launcher.exe\" in it. <a href=\"https://h3hota.com/en/download\">Horn of the Abyss</a> and Wake of Gods (the ERA package) work too.", TD_WARNING_ICON);
		return 1;
	}
	if (in && game == &GAMES[1]) { // Wake of Gods: a mod of ERA by now, with updates of its own
		Ask a;
		a.title = L"For Wake of Gods it is a mod now", a.text = L"Get \"Heroes3D\" in the Heroes Launcher: ERA, then Mod Browser. It updates itself there.\n\nWithout the launcher: <a href=\"" + S(ERA_MOD) + L"\">" + ERA_MOD + L"</a>";
		if (s_quiet) { say(a.title, a.text, nullptr); return 1; }
		a.links = { { 100, L"Show me the mod" } };
		if (is_in(d)) a.links.insert(a.links.begin(), { 101, L"Remove the version in the game folder first\nThe game would keep using it instead of the mod." });
		const int k = a.show();
		if (k == 100) ShellExecuteW(nullptr, L"open", ERA_MOD, nullptr, nullptr, SW_SHOWNORMAL);
		return k == 101 ? work(d, false, false, url, raised) : 1;
	}
	while (running(d)) {
		if (s_quiet) { say(L"The game is running.", L"", nullptr); return 1; }
		Ask a;
		a.title = L"Heroes III is running", a.text = L"Close the game, its launcher and its map editor first, then go on.", a.icon = TD_WARNING_ICON, a.close = TDCBF_RETRY_BUTTON | TDCBF_CANCEL_BUTTON;
		if (a.show() != IDRETRY) return 1;
	}
	if (!may_write(d) && !raised && !s_quiet) { // Program Files: again, as administrator
		wchar_t me[MAX_PATH * 4];
		GetModuleFileNameW(nullptr, me, MAX_PATH * 4);
		const S p = S(in ? L"--install \"" : L"--remove \"") + d + L"\" --raised" + (dlss ? L" --dlss" : L"");
		if ((INT_PTR)ShellExecuteW(nullptr, L"runas", me, p.c_str(), nullptr, SW_SHOWNORMAL) > 32) return 0;
	}
	S bad = in ? install(d) : remove(d), note;
	if (bad.empty() && in && dlss) {
		if (s_quiet) note = get_dlss(d, url);
		else { // with a bar; it ends itself
			struct Job { S d, url, note; volatile LONG done = 0; } j;
			j.d = d, j.url = url;
			HANDLE t = CreateThread(nullptr, 0, [](void* p) -> DWORD { Job& q = *(Job*)p; q.note = get_dlss(q.d, q.url); q.done = 1; return 0; }, &j, 0, nullptr);
			Ask a;
			a.title = L"Getting DLSS from NVIDIA", a.text = L"56 MB. The rest is in place already.", a.close = TDCBF_CANCEL_BUTTON, a.flags = TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER;
			a.on = [&](HWND w, UINT m, WPARAM b) {
				if (m == TDN_TIMER && s_part >= 0) SendMessageW(w, TDM_SET_PROGRESS_BAR_POS, s_part, 0);
				if (m == TDN_TIMER && j.done) SendMessageW(w, TDM_CLICK_BUTTON, IDCANCEL, 0);
				if (m == TDN_BUTTON_CLICKED && b == IDCANCEL && !j.done) s_stop = 1;
			};
			a.show();
			WaitForSingleObject(t, INFINITE), CloseHandle(t);
			note = j.note;
		}
	}
	if (!bad.empty()) { say(in ? L"It could not be installed" : L"It could not be removed", bad, TD_ERROR_ICON); return 1; }
	if (s_quiet) { if (!note.empty()) say(L"", note, nullptr); return note.empty() ? 0 : 2; }
	Ask a;
	if (in) {
		a.title = L"Ready. Have fun!", a.text = S(game == COMPLETE ? L"Start the game with HD_Launcher.exe." : L"Start the game the way you always do.").append(L"\n\nCtrl+O  opens the settings\nCtrl+Shift+O  switches between the old and the new picture") + (note.empty() ? L"" : L"\n\n" + note);
		a.foot = L"To take it out again, run this file once more.";
		if (!raised) a.links = { { 100, L"Play now" } };
	} else a.title = L"Removed", a.text = L"The game is as it was before. Your saves were never touched.";
	if (a.show() == 100) ShellExecuteW(nullptr, L"open", (d + (game == COMPLETE || !there(d + game->exe) ? LAUNCHER : game->exe)).c_str(), nullptr, d.c_str(), SW_SHOWNORMAL);
	return 0;
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	int n;
	LPWSTR* v = CommandLineToArgvW(GetCommandLineW(), &n);
	S dir, url = DLSS.url;
	bool in = false, out = false, dlss = false, raised = false;
	for (int i = 1; i < n; i++) {
		const S a = v[i];
		if (a == L"--install" && i + 1 < n) in = true, dir = trim(v[++i]);
		else if (a == L"--remove" && i + 1 < n) out = true, dir = trim(v[++i]);
		else if (a == L"--dlss") { dlss = true; if (i + 1 < n && !wcsncmp(v[i + 1], L"http", 4)) url = v[++i]; } // (whatever comes from there has to be the same file)
		else if (a == L"--raised") raised = true;
		else if (a == L"--quiet") s_quiet = true;
		else if (a == L"--find") { for (const S& g : find_games()) tell(g); return 0; }
		else { s_quiet = true; say(L"What is this?", a, nullptr); return 1; } // never a window for a script that got it wrong
	}
	if (in || out) return work(dir, in, dlss, url, raised);
	std::vector<S> games = find_games();
	int at = 0;
	const bool card = rtx();
	for (bool tick = true;;) {
		Ask a;
		if (games.size() > 6) games.resize(6);
		a.title = games.empty() ? L"Where is Heroes III?" : L"Heroes III with real light, depth and living towns";
		a.text = games.empty() ? L"The game was not found by itself. It needs Heroes III Complete with <a href=\"https://sites.google.com/site/heroes3hd/eng/download\">HD Mod</a>, which is free. <a href=\"https://h3hota.com/en/download\">Horn of the Abyss</a> and Wake of Gods (the ERA package) work too." : games.size() == 1 ? L"Found your game:\n" + games[0] : L"Which one?";
		if (games.size() > 1) for (size_t i = 0; i < games.size(); i++) a.radios.push_back({ 200 + (int)i, games[i] });
		a.radio = 200 + at;
		if (!games.empty()) a.links = { { 100, L"Install\nOr update. Adds a few files to the game folder and changes one HD Mod setting. Your saves stay as they are." }, { 101, L"Remove\nPuts everything back as it was." } };
		a.links.push_back({ 102, games.empty() ? L"Show me the folder\nThe one with \"HD_Launcher.exe\" in it." : L"Another folder ..." });
		if (card && !games.empty()) a.tick = L"Also get DLSS for your RTX card: sharper and faster (56 MB, from NVIDIA's GitHub page, under NVIDIA's licence)", a.ticked = tick;
		a.foot = L"Free and open source: <a href=\"https://github.com/flamacore/heroes3-hd2d\">github.com/flamacore/heroes3-hd2d</a>\nMade by a fan. Not by the HotA Crew, the WoG and ERA teams, HD Mod's author or Ubisoft.";
		a.close = TDCBF_CANCEL_BUTTON;
		a.on = [&](HWND w, UINT m, WPARAM b) {
			if (m == TDN_RADIO_BUTTON_CLICKED) at = (int)b - 200;
			if ((m == TDN_CREATED || m == TDN_RADIO_BUTTON_CLICKED) && at < (int)games.size()) SendMessageW(w, TDM_ENABLE_BUTTON, 101, is_in(games[at]) || there(games[at] + L"\\h3rt.exe"));
		};
		const int k = a.show();
		tick = a.ticked;
		if (k == 100 || k == 101) return work(games[at], k == 100, k == 100 && card && tick, url, false);
		if (k != 102) return 0;
		const S d = choose();
		if (d.empty()) continue;
		if (!game_in(d)) { work(d, true, false, url, true); continue; } // (says what is missing)
		games.insert(games.begin(), d), at = 0;
	}
}
