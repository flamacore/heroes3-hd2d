// The perspective camera: looks north and down at the middle of the game's own view, from the distance at which things
// there keep their size on screen.
#include "scene.h"
#include "config.h"
#include <algorithm>
#include <cmath>

float g_zoom = 1;

BattleCam g_bcam = { 0, 0, 1, 0, 0 }, g_bcam_to = { 0, 0, 1, 0, 0 };
Camera battle_camera(const World& w) // so that the field fills the view between the panels and the bar
{
	Camera c;
	c.pitch = std::clamp(cfg.battle_pitch / 57.29578f + (w.battle && w.battle->siege.town >= 0 ? .13f : 0.f) + g_bcam.pitch, .17f, 1.4f);
	c.fov = std::clamp(cfg.battle_fov, 5.f, 70.f) / 57.29578f;
	c.aspect = (float)w.rw / w.rh;
	c.tx = w.cx + g_bcam.x, c.ty = w.cy + g_bcam.y, c.tz = 0;
	c.dist = std::max(478 / (tanf(c.fov / 2) * c.aspect), 268 * sinf(c.pitch) / tanf(c.fov / 2) + 120) / (g_bcam.zoom * std::clamp(cfg.battle_zoom, .3f, 4.f));
	c.yaw = g_bcam.yaw;
	return c;
}
bool camera_project(const Camera& c, float x, float y, float z, float& u, float& v, float& far_)
{
	const float s = sinf(c.pitch), k = cosf(c.pitch), a = cosf(c.yaw), b = sinf(c.yaw), dx = x - c.tx, dy = y - c.ty, X = dx * a + dy * b, Y = -dx * b + dy * a - c.dist * k, Z = z - c.tz - c.dist * s;
	far_ = -Y * k - Z * s;
	if (far_ < 1) return false;
	const float t = tanf(c.fov / 2) * far_;
	u = .5f + X / (t * c.aspect) / 2, v = .5f - (-Y * s + Z * k) / t / 2;
	return true;
}

Camera camera_for(float cx, float cy, float ground, int rw, int rh)
{
	Camera c;
	c.yaw = 0;
	c.pitch = std::clamp(cfg.pitch, 25.f, 80.f) / 57.29578f;
	c.fov = std::clamp(cfg.fov, 5.f, 70.f) / 57.29578f;
	c.aspect = (float)rw / rh;
	c.tx = cx, c.ty = cy, c.tz = ground;
	c.dist = rh / 2.f / tanf(c.fov / 2) / g_zoom;
	return c;
}

// Near the map's edge the view stops short of the game's, so that it isn't half clouds: it goes at half the game's speed
// there, and never stands still while the game scrolls, unless all of the map is in view: then as near to mid as it can.
static float edge(float v, float g1, float c0, float c1, float mid)
{
	if (c0 > c1) c0 = c1 = std::clamp(mid, c1, c0);
	c0 = std::clamp(c0, 0.f, g1), c1 = std::clamp(c1, 0.f, g1);
	const float e0 = c0, e1 = g1 - c1;
	if (2 * (e0 + e1) >= g1) return c0 + (c1 - c0) * std::clamp(v / g1, 0.f, 1.f);
	return v < 2 * e0 ? std::max(e0 + v / 2, e0) : v > g1 - 2 * e1 ? std::min(g1 - e1 - (g1 - v) / 2, g1 - e1) : v;
}
void camera_edges(Camera& c, int w, int h, float room)
{
	const float vx = c.tx, vy = c.ty;
	const float t = tanf(c.fov / 2), k = cosf(c.pitch), eye = c.dist * sinf(c.pitch), back = c.dist * k, x = c.dist * t * c.aspect, W = w * 32.f, H = h * 32.f;
	const float s = back - eye / tanf(std::min(c.pitch + c.fov / 2, 3.f)); // the ground in view south of the middle
	// The northern edge may come down to 0.7 of the way from the middle of the screen to its top, or lower at a low angle (the
	// ground in view has no end there), but at a steep one not more than 420 px of nothing are in view
	const float up = std::min(.7f * t, .5f * tanf(c.pitch));
	float n = up / (sinf(c.pitch) - up * k) * c.dist;
	if (c.pitch - c.fov / 2 > .001f) n = std::min(n, eye / tanf(c.pitch - c.fov / 2) - back - 420);
	const float side = std::min(x - 160, x * (1 - s * k / c.dist) - 32); // (the corners at the bottom, where less is in view, too)
	const float m = c.dist - H * k;
	c.tx = edge(c.tx, W, side, W - side, W / 2);
	c.ty = edge(c.ty, H, n, H + 110 - s, (sqrtf(m * m + 2 * k * H * c.dist) - m) / (2 * k)); // (its two edges as far from the middle on the screen)
	c.tx += (vx - c.tx) * room, c.ty += (vy - c.ty) * room;
}
// The hero is in the middle of the screen, also where the view stops short of it. v: the middle of the game's view, ours: what
// camera_edges makes of it; home, ours_home: both when the game last had the hero in its middle. From there on the way goes
// back to camera_edges', over three times the distance between them: never a jump, and never against the game's.
float camera_held(float v, float ours, float home, float ours_home, float hero)
{
	const float o = hero - ours_home;
	return ours + o * std::max(0.f, 1 - fabsf(v - home) / std::max(3 * fabsf(o), 1.f));
}

bool camera_check() // the view follows the game's without a jump or a stop, and ends where it should
{
	for (float c0 : { -100.f, 200.f, 900.f, 3000.f }) for (float c1 : { 1100.f, 2500.f, 5000.f }) {
		float last = edge(0, 4000, c0, c1, 2000);
		if (c0 <= c1 && fabsf(last - std::max(c0, 0.f)) > 1) return false;
		for (int v = 1; v <= 4000; v++) {
			const float x = edge((float)v, 4000, c0, c1, 2000);
			if (x < last - .01f || x > last + 1.01f) return false;
			last = x;
		}
		if (c0 <= c1 && fabsf(last - std::min(c1, 4000.f)) > 1) return false;
	}
	for (int size : { 36, 72, 144, 252 }) for (float fov : { 20.f, 40.f, 57.f, 60.f }) for (float zoom : { .6f, 1.f, 3.f }) for (float at : { .05f, .5f, .95f }) {
		float x = 0, y = 0; // nor when its angle changes: at most 32 px in a tenth of a degree
		for (int p = 250; p <= 800; p++) {
			Camera c = {};
			c.pitch = p / 572.9578f, c.fov = fov / 57.29578f, c.aspect = 1.7f, c.dist = 500 / tanf(c.fov / 2) / zoom, c.tx = c.ty = size * 32 * at;
			camera_edges(c, size, size, 0);
			if (p > 250 && (fabsf(c.tx - x) > 32 || fabsf(c.ty - y) > 32)) return false;
			x = c.tx, y = c.ty;
		}
	}
	for (int size : { 36, 72, 252 }) for (float zoom : { .6f, 1.f, 3.f }) for (float room : { .4f, .6f, 1.f }) for (float at : { 0.f, .1f, .5f, 1.f }) { // the hero in the middle, and the way from there
		const float W = size * 32.f, home = W * at;
		auto ours = [&](float v) { Camera c = {}; c.pitch = .85f, c.fov = .7f, c.aspect = 1.7f, c.dist = 500 / tanf(.35f) / zoom, c.tx = c.ty = v, camera_edges(c, size, size, room); return c; };
		const Camera h = ours(home);
		if (fabsf(camera_held(home, h.tx, home, h.tx, home) - home) > .1f) return false;
		float x = -1e9f, y = -1e9f;
		for (float v = 0; v <= W; v += 4) {
			const Camera c = ours(v);
			const float x1 = camera_held(v, c.tx, home, h.tx, home), y1 = camera_held(v, c.ty, home, h.ty, home);
			if (x1 < x - .01f || y1 < y - .01f || (v > 0 && (x1 > x + 7 || y1 > y + 7))) return false;
			x = x1, y = y1;
		}
	}
	return true;
}

void camera_window(const Camera& c, int& x0, int& y0, int& x1, int& y1)
{
	const float h = c.dist * sinf(c.pitch) + 40, back = c.dist * cosf(c.pitch); // + 40: the lowest ground
	const float top = std::max(c.pitch - c.fov / 2, 4 / 57.29578f), bot = c.pitch + c.fov / 2;
	const float far_ = std::min(h / tanf(top), 5000.f), near_ = h / tanf(std::min(bot, 1.55f));
	const float half = sqrtf(h * h + far_ * far_) * cosf(c.pitch - top) * tanf(c.fov / 2) * c.aspect, eye = c.ty + back;
	x0 = (int)floorf((c.tx - half) / 32) - 2, x1 = (int)ceilf((c.tx + half) / 32) + 2;
	y0 = (int)floorf((eye - far_) / 32) - 2, y1 = (int)ceilf((eye - near_) / 32) + 9; // (tall things below the view)
}

float thing_height() { return g_battle_shown ? cfg.battle_tall : cfg.tall; }
// What stands is seen as it was painted: upright, as large as the place of its foot makes it, from any angle (= CARD_VS)
bool camera_on_thing(const Camera& c, float x, float y, float z, float u, float v, float& right, float& up, float& far_)
{
	float fu, fv;
	if (!camera_project(c, x, y, z, fu, fv, far_)) return false;
	const float t = tanf(c.fov / 2) * far_ * 2;
	right = (u - fu) * t * c.aspect, up = (fv - v) * t / thing_height();
	return true;
}

void camera_ray(const Camera& c, float u, float v, float e[3], float d[3])
{
	const float s = sinf(c.pitch), k = cosf(c.pitch), ty = tanf(c.fov / 2), vx = (u * 2 - 1) * ty * c.aspect, vy = (1 - v * 2) * ty;
	const float a = cosf(c.yaw), b = sinf(c.yaw), n = -vy * s - k;
	d[0] = vx * a - n * b, d[1] = vx * b + n * a, d[2] = vy * k - s;
	e[0] = c.tx - c.dist * k * b, e[1] = c.ty + c.dist * k * a, e[2] = c.tz + c.dist * s;
}
bool camera_pick(const Camera& c, const Land& l, float u, float v, float& x, float& y)
{
	float e[3], d[3];
	camera_ray(c, u, v, e, d);
	if (d[2] > -1e-3f) return false;
	float t = (e[2] - c.tz) / -d[2];
	for (int i = 0; i < 6; i++) t = (e[2] - land_height(l, e[0] + d[0] * t, e[1] + d[1] * t)) / -d[2]; // (the hills are gentle)
	x = e[0] + d[0] * t, y = e[1] + d[1] * t;
	return true;
}
