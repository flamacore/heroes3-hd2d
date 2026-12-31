// The player's saved settings: text files in "Heroes3D settings" beside h3hd.ini, and the ways in and out to share them.
// Their names are UTF-8 here. The file windows are h3rt.exe's (helper/pick.h): Windows' own need more room than a 32-bit game has.
#include "h3hd.h"
#include "config.h"
#include "gfx.h"
#include "rt.h"
#include <algorithm>

static std::wstring wide(const std::string& s, UINT from = CP_UTF8)
{
	std::wstring w(MultiByteToWideChar(from, 0, s.data(), (int)s.size(), nullptr, 0), 0);
	MultiByteToWideChar(from, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
	return w;
}
static std::string narrow(const std::wstring& w, UINT to = CP_UTF8)
{
	std::string s(WideCharToMultiByte(to, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
	WideCharToMultiByte(to, 0, w.data(), (int)w.size(), &s[0], (int)s.size(), nullptr, nullptr);
	return s;
}
static std::wstring folder() { return wide(g_own, CP_ACP) + L"Heroes3D settings\\"; }
static std::wstring path_of(const std::string& name) { return folder() + wide(name) + L".txt"; }

std::string share_name(const std::string& typed) // what Windows takes as a file's name; "": nothing left
{
	std::wstring w = wide(typed).substr(0, 60);
	for (wchar_t& c : w) if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) c = L'_';
	while (!w.empty() && (w.back() == L' ' || w.back() == L'.')) w.pop_back();
	w.erase(0, w.find_first_not_of(L' ') == w.npos ? w.size() : w.find_first_not_of(L' '));
	std::wstring stem = w.substr(0, w.find(L'.'));
	for (wchar_t& c : stem) c = towupper(c);
	for (const wchar_t* dev : { L"CON", L"PRN", L"AUX", L"NUL", L"COM", L"LPT" })
		if (stem == dev || (stem.size() == 4 && dev[0] != L'N' && !stem.compare(0, 3, dev) && iswdigit(stem[3]))) w = L"_" + w; // (names of devices)
	return narrow(w);
}
std::vector<std::string> share_list()
{
	std::vector<std::string> all;
	WIN32_FIND_DATAW d;
	const HANDLE h = FindFirstFileW((folder() + L"*.txt").c_str(), &d);
	if (h == INVALID_HANDLE_VALUE) return all;
	do if (const size_t n = wcslen(d.cFileName); !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && n > 4 && !_wcsicmp(d.cFileName + n - 4, L".txt")) all.push_back(narrow({ d.cFileName, n - 4 }));
	while (FindNextFileW(h, &d));
	FindClose(h);
	std::sort(all.begin(), all.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
	return all;
}
static bool write(const std::wstring& to, const std::string& text) // whole or not at all
{
	const std::wstring t = to + L".new";
	FILE* f = _wfopen(t.c_str(), L"wb");
	if (!f) return false;
	const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
	if (!fclose(f) && ok && MoveFileExW(t.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
	DeleteFileW(t.c_str());
	return false;
}
static std::string read(const std::wstring& from)
{
	std::string s(65536 + 1024, 0);
	FILE* f = _wfopen(from.c_str(), L"rb");
	s.resize(f ? fread(&s[0], 1, s.size(), f) : 0);
	if (f) fclose(f);
	return s;
}
static bool keep(const std::string& name, const std::string& text)
{
	CreateDirectoryW(folder().c_str(), nullptr);
	if (write(path_of(name), text)) return true;
	logf("settings: %s can't be saved (Windows error %lu)", name.c_str(), GetLastError());
	return false;
}
bool share_save(const std::string& name) { return keep(name, config_text(true)); }
int share_load(const std::string& name) { return config_read(read(path_of(name)), true); }
bool share_delete(const std::string& name) { return DeleteFileW(path_of(name).c_str()) != 0; }

// ---------------------------------------------------------------- the file windows
static HANDLE s_proc;
static bool s_out;
static std::wstring exchange() { return wide(g_own, CP_ACP) + L"h3hd.exchange"; }
bool share_window() { return s_proc != nullptr; }
bool share_ask(bool out, const std::string& name) // starts it; false: it can't
{
	if (s_proc || !write(exchange(), out ? config_text(false) : "")) return false;
	const std::string exe = real_path(g_dir + "h3rt.exe"), file = real_path(narrow(exchange(), CP_ACP));
	std::string cmd = "h3rt.exe " + std::string(out ? "export" : "import") + " \"" + file + "\"";
	if (out) cmd += " \"" + share_name(narrow(wide(name), CP_ACP)) + "\""; // (letters Windows can't pass on became ?)
	STARTUPINFOA si = { sizeof si };
	PROCESS_INFORMATION pi = {};
	if (!CreateProcessA(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, g_dir.c_str(), &si, &pi)) {
		logf("settings: no file window (Windows error %lu)", GetLastError());
		DeleteFileW(exchange().c_str());
		return false;
	}
	static HANDLE job; // the window goes when the game does
	if (!job) {
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION how = {};
		how.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(job = CreateJobObjectA(nullptr, nullptr), JobObjectExtendedLimitInformation, &how, sizeof how);
	}
	AssignProcessToJobObject(job, pi.hProcess);
	AllowSetForegroundWindow(pi.dwProcessId);
	CloseHandle(pi.hThread);
	s_proc = pi.hProcess, s_out = out;
	return true;
}
int share_answer(std::string& name, bool& out) // each frame. -9: nothing new; -2: it went wrong; else out: 1, in: config_read's answer, and it is among the saved ones as name
{
	DWORD code = 2;
	if (!s_proc || WaitForSingleObject(s_proc, 0) != WAIT_OBJECT_0) return -9;
	GetExitCodeProcess(s_proc, &code), CloseHandle(s_proc), s_proc = nullptr;
	const std::string t = read(exchange());
	DeleteFileW(exchange().c_str());
	out = s_out;
	if (code) return code == 1 ? -9 : -2; // (1: the player said no)
	if (out) return 1;
	const size_t line = std::min(t.find('\n'), t.size());
	const std::string text = t.substr(std::min(line + 1, t.size()));
	const int n = config_read(text, false);
	if (n <= 0) return n;
	const std::string first = share_name(t.substr(0, line)).empty() ? "Imported" : share_name(t.substr(0, line));
	name = first;
	const std::string look = config_text(false); // (without what was for their computer)
	for (int i = 2; GetFileAttributesW(path_of(name).c_str()) != INVALID_FILE_ATTRIBUTES && read(path_of(name)) != look; i++) name = first + " " + std::to_string(i); // (another one of that name stays)
	keep(name, look);
	return n;
}
