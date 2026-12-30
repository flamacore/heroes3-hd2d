// A function is hooked while another thread keeps calling it (HD Mod draws the pointer from a thread of its own): the hook must
// already know the way back when the first call comes through.
#include "../src/h3hd.h"
#include <atomic>
#include <cstdio>
#include <thread>

typedef void (*func_t)();
static func_t volatile s_was;
static std::atomic<int> s_calls, s_through, s_lost;
static void target() { s_calls++; }
static void hooked() { s_through++; if (func_t f = s_was) f(); else s_lost++; }
void logf(const char*, ...) {}

int main()
{
	uint8_t* p = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE) + 3; // (another mod's jump; its address in one piece)
	p[0] = 0xe9;
	auto jump = [&](void* to) { *(volatile int32_t*)(p + 1) = (int32_t)to - int32_t(p + 5); };
	jump(target);
	std::atomic<bool> stop = false;
	std::thread t([&] { while (!stop) ((func_t)p)(); });
	auto wait = [](std::atomic<int>& n) { for (int was = n; n < was + 2;) std::this_thread::yield(); };
	for (int i = 0; i < 3000; i++) {
		jump(target), wait(s_calls), s_was = nullptr;
		hook_over((uint32_t)p, hooked, s_was);
		wait(s_through);
	}
	stop = true, t.join();
	printf(s_lost ? "FAILED: %d calls came through before the way back was known\n" : "hooks OK\n", (int)s_lost);
	return s_lost != 0;
}
