// The windows that ask for a file. DLSS 5's file (nvngx_dlssnr.dll): NVIDIA offers no download, so nobody may hand it out. The player picks their own copy;
// this looks at what it is and who signed it, asks, and copies it to where the helper finds it.
#pragma once
#include "fetch.h"
#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <softpub.h>
#include <wintrust.h>
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "version.lib")
#define DLSS5_FILE L"nvngx_dlssnr.dll"

static bool is_dlss5(const std::wstring& file) // a 64-bit program file that calls itself DLSSNR (only read, nothing of it runs)
{
	char b[4096] = {};
	FILE* f = _wfopen(file.c_str(), L"rb");
	if (!f) return false;
	const size_t n = fread(b, 1, sizeof b, f);
	fclose(f);
	const uint32_t pe = *(uint32_t*)(b + 60);
	if (n < sizeof b || memcmp(b, "MZ", 2) || pe > sizeof b - 6 || memcmp(b + pe, "PE\0", 4) || *(uint16_t*)(b + pe + 4) != 0x8664) return false;
	const DWORD k = GetFileVersionInfoSizeW(file.c_str(), nullptr);
	std::wstring v(k / 2 + 1, 0);
	return k && GetFileVersionInfoW(file.c_str(), 0, k, &v[0]) && v.find(L"DLSSNR") != v.npos;
}

static const wchar_t* signature(const std::wstring& file, bool& good) // for the player; good: as NVIDIA made it
{
	WINTRUST_FILE_INFO f = { sizeof f, file.c_str() };
	WINTRUST_DATA d = { sizeof d };
	d.dwUIChoice = WTD_UI_NONE, d.fdwRevocationChecks = WTD_REVOKE_NONE, d.dwUnionChoice = WTD_CHOICE_FILE, d.pFile = &f;
	d.dwStateAction = WTD_STATEACTION_VERIFY, d.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL; // (asks nobody on the web)
	GUID how = WINTRUST_ACTION_GENERIC_VERIFY_V2;
	const LONG r = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &how, &d);
	wchar_t who[256] = L"";
	CRYPT_PROVIDER_DATA* p = WTHelperProvDataFromStateData(d.hWVTStateData);
	CRYPT_PROVIDER_SGNR* s = p ? WTHelperGetProvSignerFromChain(p, 0, FALSE, 0) : nullptr;
	if (CRYPT_PROVIDER_CERT* c = s ? WTHelperGetProvCertFromChain(s, 0) : nullptr) CertGetNameStringW(c->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, who, 256);
	d.dwStateAction = WTD_STATEACTION_CLOSE;
	WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &how, &d);
	good = !r && !wcscmp(who, L"NVIDIA Corporation");
	return good ? L"This copy is unchanged: NVIDIA's signature on it is intact."
		: r == TRUST_E_BAD_DIGEST ? L"WARNING: this copy is not as NVIDIA made it. Its signature doesn't match, so somebody changed it. Copies like that are made for cards older than the RTX 50 series, but nobody can tell what else was changed."
		: !r ? L"WARNING: this copy is signed by somebody else, not by NVIDIA."
		: r == TRUST_E_NOSIGNATURE ? L"WARNING: this copy isn't signed. Nobody can tell who made it."
		: L"WARNING: Windows can't confirm NVIDIA's signature on this copy.";
}

static bool put(const std::wstring& from, const std::wstring& to) // whole or not at all, also over one in use (that one leaves with the next start)
{
	const std::wstring t = to + L".new", old = to + L".old";
	DWORD e = 0;
	if (!CopyFileW(from.c_str(), t.c_str(), FALSE)) e = GetLastError();
	else if (!MoveFileExW(t.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		MoveFileExW(to.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
		if (!MoveFileExW(t.c_str(), to.c_str(), 0)) e = GetLastError(), MoveFileExW(old.c_str(), to.c_str(), 0);
		DeleteFileW(old.c_str());
	}
	if (e) DeleteFileW(t.c_str()), SetLastError(e);
	return !e;
}

static bool ask(HWND owner, const wchar_t* what, const wchar_t* more, const wchar_t* yes, bool first, LPCSTR icon) // (no sound: the game is running)
{
	const TASKDIALOG_BUTTON b = { IDYES, yes };
	TASKDIALOGCONFIG c = { sizeof c, owner };
	c.dwFlags = TDF_USE_HICON_MAIN | TDF_ALLOW_DIALOG_CANCELLATION, c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
	c.pszWindowTitle = L"Heroes3D", c.hMainIcon = LoadIconA(nullptr, icon), c.pszMainInstruction = what, c.pszContent = more;
	c.cButtons = 1, c.pButtons = &b, c.nDefaultButton = first ? IDYES : IDCANCEL;
	int pressed = 0;
	return SUCCEEDED(TaskDialogIndirect(&c, &pressed, nullptr, nullptr)) && pressed == IDYES;
}

struct Stage { // for a file window over the game, as long as it lives
	wchar_t here[MAX_PATH] = L"";
	bool com;
	HWND owner;
	Stage()
	{
		SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
		com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
		GetCurrentDirectoryW(MAX_PATH, here);
		POINT m = {};
		GetCursorPos(&m);
		// above the game on its screen; not the game's own window as the owner: that ties the two programs' mouse and keyboard together
		owner = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"STATIC", L"Heroes3D", WS_POPUP, m.x, m.y, 0, 0, nullptr, nullptr, nullptr, nullptr);
		SetForegroundWindow(owner);
	}
	~Stage()
	{
		DestroyWindow(owner);
		SetCurrentDirectoryW(here); // (the file window wanders)
		if (com) CoUninitialize();
	}
};

// The settings to share (share.cpp starts "h3rt.exe import FILE" and "h3rt.exe export FILE NAME"). Import: the picked file's
// name and what's in it go into FILE. Export: FILE goes where the player says. 0: done, 1: the player said no, 2: it can't be read or written
static int pick_settings(bool save, const wchar_t* exchange, const wchar_t* name)
{
	wchar_t file[4096] = L"";
	if (!GetEnvironmentVariableW(L"H3RT_PICK", file, 4096)) { // (set: a test that answers for the player)
		wcsncpy_s(file, name, _TRUNCATE);
		Stage s;
		OPENFILENAMEW o = { sizeof o, s.owner };
		o.lpstrFilter = save ? L"Heroes3D settings (*.txt)\0*.txt\0" : L"Heroes3D settings (*.txt, *.ini)\0*.txt;*.ini\0";
		o.lpstrFile = file, o.nMaxFile = 4096, o.lpstrDefExt = L"txt", o.lpstrTitle = save ? L"Heroes3D: save these settings to share them" : L"Heroes3D: open somebody's settings";
		o.Flags = OFN_EXPLORER | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | (save ? OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST : OFN_FILEMUSTEXIST);
		if (!(save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o))) return CommDlgExtendedError() ? 2 : 1;
	}
	if (save) return put(exchange, file) ? 0 : 2;
	const wchar_t *stem = wcsrchr(file, L'\\') ? wcsrchr(file, L'\\') + 1 : file, *dot = wcsrchr(stem, L'.');
	char n[1024], t[65536]; // (theirs has 2 kB)
	const int k = WideCharToMultiByte(CP_UTF8, 0, stem, dot ? (int)(dot - stem) : -1, n, 1000, nullptr, nullptr);
	FILE *in = nullptr, *out = nullptr;
	if (_wfopen_s(&in, file, L"rb") || _wfopen_s(&out, exchange, L"wb")) { if (in) fclose(in); return 2; }
	const size_t got = fread(t, 1, sizeof t, in);
	const bool ok = !ferror(in) && fwrite(n, 1, k > 0 ? strnlen(n, k) : 0, out) + 1 && fputc('\n', out) != EOF && fwrite(t, 1, got, out) == got;
	fclose(in);
	return !fclose(out) && ok ? 0 : 2;
}

static bool pick_dlss5(const std::wstring& dir, std::string& error) // true: it is there now; false without an error: the player said no
{
	const Stage stage;
	const HWND owner = stage.owner;
	wchar_t file[4096] = L"";
	OPENFILENAMEW o = { sizeof o, owner };
	o.lpstrFilter = L"DLSS 5 (" DLSS5_FILE L")\0" DLSS5_FILE L"\0All DLLs (*.dll)\0*.dll\0";
	o.lpstrFile = file, o.nMaxFile = 4096, o.lpstrTitle = L"Heroes3D: where is your copy of NVIDIA's DLSS 5 file, " DLSS5_FILE L"?";
	o.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
	bool yes = GetOpenFileNameW(&o);
	while (yes && !is_dlss5(file)) {
		yes = ask(owner, L"This isn't NVIDIA's DLSS 5 file", L"It is called " DLSS5_FILE L". The normal DLSS, nvngx_dlss.dll without the \"nr\", is another one.", L"Pick another file", true, IDI_INFORMATION);
		*file = 0;
		if (yes) yes = GetOpenFileNameW(&o);
	}
	if (yes) {
		bool good;
		const std::wstring s = signature(file, good) + std::wstring(L"\n\nDLSS 5 in this game is unofficial, and you use it at your own risk. This file comes neither from the makers of Heroes3D nor from NVIDIA's public downloads.\n\n"
			"It is a program that will run on your computer. Only add it if you trust the place you got it from.");
		yes = ask(owner, L"Add this file and switch DLSS 5 on?", s.c_str(), L"Add it, at my own risk", good, good ? IDI_INFORMATION : IDI_WARNING);
	}
	if (yes && !put(file, dir + L"\\" DLSS5_FILE)) error = "DLSS 5's file can't be copied into the game's folder (Windows error " + std::to_string(GetLastError()) + ")", yes = false;
	return yes;
}
