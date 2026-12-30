// h3hd: a ddraw.dll for Heroes of Might and Magic III with HD Mod (HotA, WoG as the ERA package, or Complete) that draws the adventure map in 3D on the GPU.
// The game keeps running its own code; what it draws is recorded or read from its memory and rendered with OpenGL 4.6.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

void logf(const char* fmt, ...);
#define LOGONCE(...) do { static int n_ = 0; if (n_++ < 3) logf(__VA_ARGS__); } while (0)

extern std::string g_dir;  // the game's folder, with the trailing backslash
extern std::string g_own;  // where our settings and logs go: the same, but as a mod of ERA its Runtime\Heroes3D
extern bool g_test;        // H3HD_TEST: on a desktop nobody sees, no sound, network or mouse; a pipe takes commands (test.cpp)
extern HWND g_hwnd;

// the game's memory (fixed base 0x400000, the layout of Shadow of Death 3.2)
template <class T> inline T& at(uint32_t a) { return *(T*)a; }

// hook.cpp
bool patch(uint32_t addr, const void* bytes, size_t n);
// was: gets the way back in before the switch (HD Mod draws its loading screen from a thread of its own: it can come through at once)
void* hook(uint32_t addr, void* to, int len, void** was = nullptr); // jmp at addr, returns the way back in (its first len bytes, moved)
void* hook_over(uint32_t addr, void* to, void** was);               // the same, also over another mod's jump; null: unknown code
template <class F> F hook_over(uint32_t addr, void* to, F& was) { return (F)hook_over(addr, to, (void**)&was); }
void iat(uint32_t slot, void* to, void** old);  // an import of the game's
bool import_over(const char* mod, const char* name, void* to); // an import by name, of a module (null: the game)

// test.cpp: only in build\test\ddraw.dll, never in the one players get
struct Tests { void (*init)(); void (*frame)(const uint32_t* px, int w, int h); void (*memory)(); }; // frame: a picture is on the screen; memory: before the pictures get theirs
extern const Tests* g_tests; // null: this is the players'
