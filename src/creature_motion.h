// Render-thread history. A battlefield can be redrawn many times between two distinct poses.
#pragma once
#include "gfx.h"
#include <cmath>

namespace creature {
void reset();
void begin(uint32_t arena, int mode, int world, int filter, float dt); // (mode: a battle's creatures; world: all else that moves; filter: art.cpp's)
void pose(const Spr& s, Inst& sprite, double stamp, double now, GLuint atlas);
void bind();

constexpr int stacks = 42, width = 464, height = 416; // 450 x 400 DEF, outline and sampling margin
inline int slot(const Spr& s)
{
	const uint32_t offset = s.uid - 0x30000;
	return !s.adventure && s.creature_def && offset < stacks * 8 && offset % 8 == 0 ? (int)(offset / 8) : -1;
}

// Position of the cropped picture relative to the feet, in unmirrored DEF coordinates.
inline int left(const Spr& s) { return s.adventure ? s.ox : (int)((s.fx & 128) ? s.ax - s.x - s.w : s.x - s.ax); }
inline int top(const Spr& s) { return s.adventure ? -s.oy - s.h : (int)(s.y - s.oy - s.h - s.ay); }
struct Crop { int x, y, w, h; };
inline Crop bounds(const Spr& a, const Spr& b)
{
	const int x = std::min(left(a), left(b)), y = std::min(top(a), top(b));
	return { x, y, std::max(left(a) + a.w, left(b) + b.w) - x, std::max(top(a) + a.h, top(b) + b.h) - y };
}

struct Track {
	Spr from{}, to{};
	double changed = 0, start = 0, duration = 0;
	int steps = 1, rendered = 0;
	bool seen = false;

	// Return 0 for the previous map pose, 1..steps-1 for an intermediate pose, or steps for the exact game sprite.
	int advance(const Spr& s, int mode, double stamp, double now, double frameTime)
	{
		seen = true;
		const bool same = s.hdStack == to.hdStack && s.creature_def == to.creature_def && s.group == to.group && s.frame_count == to.frame_count
			&& !((s.fx ^ to.fx) & 128) && fabsf(s.ax - to.ax) + fabsf(s.ay - to.ay) < 90;
		const bool newPic = pic_key(s.u, s.v, s.layer) != pic_key(to.u, to.v, to.layer);
		if (!same || s.frame != to.frame || newPic) {
			const double interval = stamp - changed;
			const int gap = std::abs((int)s.frame - to.frame);
			steps = 1;
			if (same && newPic && gap && (gap == 1 || gap == s.frame_count - 1) && interval >= .005 && interval <= .25) {
				from = to;
				// Map loops use the full source interval. Combat keeps its low-latency start.
				start = now;
				duration = s.adventure ? interval : std::min(interval, .120);
				steps = mode == 1 ? 2 : mode == 2 ? 4 : mode == 3 ?
					std::clamp((int)(duration / std::max(frameTime, .001) + .5), 1, 8) : 1;
			}
			changed = stamp;
			rendered = 0;
		}
		to = s;
		if (steps == 1 || now < start || now >= start + duration) return steps;
		// Quantize around each sample instead of advancing the map a subdivision early.
		if (s.adventure) return std::clamp((int)((now - start) * steps / duration + .5), 0, steps);
		// Avoid repeating a step when the display lands exactly on a subdivision.
		return std::min(steps, 1 + (int)((now - start) * steps / duration + 1e-6));
	}
};
}
