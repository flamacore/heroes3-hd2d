// Read the local data-only pack built by tools/import_era_hd.py. Only the index and
// one cropped frame stay in memory, even on large maps in the 32-bit process.
#include "gfx.h"
#include "config.h"
#include "era_hd.h"
#include <algorithm>
#include <unordered_map>

namespace {
struct Entry {
	char name[12];
	uint16_t group, frame, width, height, x, y, w, h;
	uint32_t offset;
};
static_assert(sizeof(Entry) == 32);

std::string key(const char* name, int g, int f)
{
	std::string k;
	k.reserve(16);
	for (int i = 0; i < 12 && name[i] && name[i] != '.'; i++) {
		const char c = name[i];
		k += c >= 'A' && c <= 'Z' ? c + 32 : c;
	}
	k += char(g); k += char(g >> 8);
	k += char(f); k += char(f >> 8);
	return k;
}

struct Pack {
	FILE* file = nullptr;
	std::unordered_map<std::string, Entry> index;
	std::vector<uint32_t> pixels;
	~Pack() { if (file) fclose(file); }

	bool load()
	{
		file = fopen((g_dir + "era_hd.pack").c_str(), "rb");
		if (!file || fseek(file, 0, SEEK_END)) return false;
		const long end = ftell(file);
		rewind(file);
		char magic[8];
		uint32_t count;
		if (end < 12 || !fread(magic, 8, 1, file) || memcmp(magic, "ERAHD001", 8)
			|| !fread(&count, 4, 1, file) || !count || count > 50000) return false;
		index.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			Entry e;
			if (!fread(&e, sizeof e, 1, file) || !e.name[0] || !e.w || !e.h ||
				e.width > 1200 || e.height > 1000 || e.x + e.w > e.width || e.y + e.h > e.height ||
				e.offset < 12 + count * sizeof e || uint64_t(e.offset) + 4ull * e.w * e.h > uint64_t(end) ||
				!index.emplace(key(e.name, e.group, e.frame), e).second) return false;
		}
		return true;
	}
};
Pack pack;
bool loaded, failed;
}

bool era_loaded() { return loaded; }
bool era_failed() { return failed; }

void era_init()
{
	if (!cfg.era_hd) return;
	loaded = pack.load();
	failed = !loaded;
	if (loaded) logf("ERA HD: %zu frames indexed", pack.index.size());
	else logf("ERA HD: missing or invalid era_hd.pack, keeping original graphics");
}

void EraFrame::paint(uint32_t* dst, int x, int y, int w, int h, int stride,
	const uint8_t* indices, int indexStride, bool terrain) const
{
	if (!loaded || !name || group < 0 || frame < 0 || group > 65535 || frame > 65535) return;
	auto it = pack.index.find(key(name, group, frame));
	if (it == pack.index.end()) return;
	const auto& e = it->second;
	if (width != e.width || height != e.height) return;
	const int left = std::max<int>(x, e.x), top = std::max<int>(y, e.y);
	const int right = std::min(x + w, e.x + e.w), bottom = std::min(y + h, e.y + e.h);
	if (left >= right || top >= bottom) return;
	auto& src = pack.pixels;
	src.resize(size_t(e.w) * e.h);
	if (fseek(pack.file, e.offset, SEEK_SET) || fread(src.data(), 4, src.size(), pack.file) != src.size()) return;
	const auto owner = [](uint32_t c) { return (c & 0xffffff) == 0xffff; }; // pure yellow there: the owner's colour goes here
	if (tints) {
		float a[4] = {}, b[4] = {}, far_ = 0;
		for (int row = top; row < bottom; row++) for (int col = left; col < right; col++) {
			const uint32_t p = dst[(row - y) * stride + col - x], c = src[(row - e.y) * e.w + col - e.x];
			if ((p >> 24) == 255 && (c >> 24) > 191) for (int k = 0; k < 3; k++) a[k] += p >> 8 * k & 255, a[3] += p >> 8 * k & 255, b[k] += c >> 8 * k & 255, b[3] += c >> 8 * k & 255;
		}
		for (int k = 0; k < 3; k++) far_ = std::max(far_, fabsf(a[k] / std::max(a[3], 1.f) - b[k] / std::max(b[3], 1.f)));
		if (g_test) logf("ERA HD: %.12s %d/%d is %.3f off, light %.2f", name, group, frame, far_, a[3] / std::max(b[3], 1.f));
		if (far_ > .06f) return;
	}
	int used = 0;
	for (int row = top; row < bottom; row++) for (int col = left; col < right; col++) {
		uint32_t& p = dst[(row - y) * stride + col - x];
		const uint32_t c = src[(row - e.y) * e.w + col - e.x];
		// Preserve team colours, transparent edges, HD-2D shadows and water/road masks.
		if ((terrain ? !(p >> 24) : (p >> 24) != 255) || (c >> 24) < 192 || owner(c)) continue;
		if (indices && indices[(row - y) * indexStride + col - x] == 5) continue;
		p = (p & 0xff000000) | (c & 0xffffff);
		++used;
	}
	static bool reported = false;
	if (used && (!reported || (g_test && !frame))) {
		logf("ERA HD: %.12s %d/%d (%d pixels)", name, group, frame, used);
		reported = true;
	}
}

bool EraFrame::readSprite(EraSprite& out) const
{
	if (!loaded || !name) return false;
	auto it = pack.index.find(key(name, group, frame));
	if (it == pack.index.end()) return false;
	const auto& e = it->second;
	if (e.w > 512 || e.h > 512 || e.x + e.w > e.width || e.y + e.h > e.height) return false;
	out.pixels.resize(size_t(e.w)*e.h);
	if (fseek(pack.file, e.offset, SEEK_SET) ||
		fread(out.pixels.data(), 4, out.pixels.size(), pack.file) != out.pixels.size()) return false;
	out.width = e.width;
	out.height = e.height;
	out.x = e.x;
	out.y = e.y;
	out.w = e.w;
	out.h = e.h;
	return true;
}

bool era_has(const char* name, int group, int frame)
{
	return loaded && name && pack.index.count(key(name, group, frame));
}

bool era_complete(const char* name, int group, int count)
{
	for (int i = 0; i < count; ++i)
		if (!era_has(name, group, i)) return false;
	return count > 0;
}
