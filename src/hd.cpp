// The adventure map in 3D: the ground from the game's tiles over our own hills and river beds, water and lava, the game's
// sprites as relief (what lies on the ground as decals) in the game's drawing order; then the lighting (passes.h) over
// the result: sun with a shadow map, ambient occlusion, point lights, haze, the clouds over what isn't explored, bloom,
// shafts, depth of field, and TAA or DLSS; ray tracing by the helper (rt_bridge.cpp).
#include "gfx.h"
#include "scene_shaders.h"
#include "relief.h"
#include "creature_motion.h"
#include "passes.h"
#include "rt.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <unordered_map>
#include <map>

struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static V3 norm(V3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? a * (1 / l) : V3{ 0, 0, 1 }; }

// ---------------------------------------------------------------- state
static GLuint p_compose, p_height, p_ground, p_gshadow, p_sea, p_card, p_cshadow, p_ao, p_blur, p_light, p_shaft, p_down, p_up, p_tone, p_taa, p_sharp,
	p_battle, p_grass, p_guide, p_fxg, p_focus, p_dof, p_dofmix, p_smoke, p_fogs;
static GLuint s_vao, s_inst, s_inst_wet, s_shadow_sampler, s_nodepth_fbo;
static size_t s_inst_size;
static GLuint t_hgt[2], t_shore[2], t_flow[2], t_cell, t_tiles, t_paint, t_hexes, t_fog, t_noise, t_vol, t_atlas, t_shape;
static uint32_t s_map;
static int s_mapw, s_maph, s_level = -1;
static Target t_scene, t_mirror, t_shadow, t_ao, t_ao2, t_fogs, t_smoke, t_blur, t_hdr, t_shaft, t_ldr, t_hist[2], t_out, t_guide, t_fx, t_dlss, t_focus[2], t_dofh, t_dof, t_bloom[6];
static struct { GLuint fbo, tex[2], tags; int w, h, x, y, filter; uint32_t key; GLuint high_fbo, high; int up, want; float bumps, own; bool raised; float stone; } s_comp; // the game's tiles in sight put together; the filter's texels (art.cpp)
static GLuint t_tags;                              // ... and the atlas'
static std::unordered_map<uint32_t, int> s_tagged; // by atlas place: the filter that has seen the picture
static int s_hist, s_focus, s_fno;
static bool s_hist_valid, s_focus_valid, s_prev_valid, s_shadow_ok;
static GLuint p_nr;
static Target t_nr[2];
static Camera s_cam;
struct Eye { V3 e; float s, c, f, y, ys, yc; }; // position, pitch, focal length in px, yaw
static Eye s_eye, s_prev;
static float s_shadow_far;
static float s_lview[16], s_lworld[16];
static std::vector<int> s_match;                   // sprites of the newest drawing: the same one in the one before (-1)
static uint32_t s_match_no;
struct Drawn { float x, y; uint32_t pic; };
static std::unordered_map<uint32_t, Drawn> s_drawn; // where a thing was in the last picture, and which of its own it showed
static char s_stats[1500];
const char *TOWN_SCENE = SCENE, *TOWN_GBUF = GBUF, *TOWN_ENLARGE = ENLARGE;
static const char* s_aa = "none";
static GLuint s_traced[3];
struct Light { V3 p; float r; V3 c; };
static std::vector<Light> s_lights;
static std::vector<Shape> s_shapes(MAX_SHAPES);
static std::vector<float> s_fog, s_fog_to;         // eased: the clouds draw back
static bool s_fog_moves;
static float s_day = -1;

static GLuint program(const char* name, const std::string& fs) { return gl_program(name, { { GL_VERTEX_SHADER, FS_VS }, { GL_FRAGMENT_SHADER, std::string(COMMON) + fs } }); }
static void target(Target& t, int w, int h, std::initializer_list<GLenum> f, GLenum depth = 0)
{
	if (!t.n && !t.depth_fmt) { for (GLenum x : f) t.fmt[t.n++] = x; t.depth_fmt = depth; }
	t.resize(std::max(w, 1), std::max(h, 1));
}
static void bind_target(Target& t) { glBindFramebuffer(GL_FRAMEBUFFER, t.fbo); glViewport(0, 0, t.w, t.h); }
static void fs_pass() { glBindVertexArray(s_vao); glDrawArrays(GL_TRIANGLES, 0, 3); }
static void clear_target(Target& t, float v) { float c[4] = { v, v, v, v }; for (int i = 0; i < t.n; i++) glClearNamedFramebufferfv(t.fbo, GL_COLOR, i, c); }

static GLuint map_texture(GLenum fmt, int w, int h, GLenum filter, int levels = 1, GLenum wrap = GL_CLAMP_TO_EDGE)
{
	const GLuint t = gl_texture(GL_TEXTURE_2D, fmt, w, h, 1, levels);
	glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : filter), glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
	glTextureParameteri(t, GL_TEXTURE_WRAP_S, wrap), glTextureParameteri(t, GL_TEXTURE_WRAP_T, wrap);
	return t;
}
static GLuint map_array(GLenum fmt, int w, int h, int n, GLenum filter)
{
	const GLuint t = gl_texture(GL_TEXTURE_2D_ARRAY, fmt, w, h, n);
	glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, filter), glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
	glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}
static void make_noise() // 256 x 256, tileable: 5 octaves of value noise, two of them
{
	std::vector<uint8_t> o(256 * 256 * 2);
	for (int k = 0; k < 2; k++) {
		auto h = [k](int x, int y, int n) { uint32_t a = (x % n) * 374761393u + (y % n) * 668265263u + n * 2246822519u + k * 97531u; a = (a ^ a >> 13) * 1274126177u; return ((a ^ a >> 16) & 0xffff) / 65535.f; };
		for (int y = 0; y < 256; y++)
			for (int x = 0; x < 256; x++) {
				float s = 0, amp = .5f;
				for (int n = 6; n <= 96; n *= 2, amp *= .5f) {
					const float fx = x * n / 256.f, fy = y * n / 256.f;
					const int a = (int)fx, b = (int)fy;
					float u = fx - a, v = fy - b;
					u = u * u * (3 - 2 * u), v = v * v * (3 - 2 * v);
					s += amp * ((h(a, b, n) * (1 - u) + h(a + 1, b, n) * u) * (1 - v) + (h(a, b + 1, n) * (1 - u) + h(a + 1, b + 1, n) * u) * v);
				}
				o[(y * 256 + x) * 2 + k] = (uint8_t)std::clamp((s - .484f) * 1.7f * 255 + 127.5f, 0.f, 255.f);
			}
	}
	t_noise = map_texture(GL_RG8, 256, 256, GL_LINEAR, 1, GL_REPEAT);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTextureSubImage2D(t_noise, 0, 0, 0, 256, 256, GL_RG, GL_UNSIGNED_BYTE, o.data());
}

static void make_volume() // 64^3, tileable: billows (cells of 1/4, 1/8, 1/16), and finer ones
{
	const int N = 64;
	std::vector<uint8_t> o((size_t)N * N * N * 2);
	auto cells = [](float x, float y, float z, int n) { // 1 at the cells' points, 0 far from them
		x *= n, y *= n, z *= n;
		const int i = (int)x, j = (int)y, k = (int)z;
		float best = 9;
		for (int c = 0; c < 27; c++) {
			const int a = i + c % 3 - 1, b = j + c / 3 % 3 - 1, d = k + c / 9 - 1;
			uint32_t h = ((a + n) % n) * 374761393u + ((b + n) % n) * 668265263u + ((d + n) % n) * 2246822519u + n * 97531u;
			h = (h ^ h >> 13) * 1274126177u, h ^= h >> 16;
			const float u = a + (h & 1023) / 1023.f - x, v = b + (h >> 10 & 1023) / 1023.f - y, w = d + (h >> 20 & 1023) / 1023.f - z;
			best = std::min(best, u * u + v * v + w * w);
		}
		return std::max(1 - sqrtf(best), 0.f);
	};
	auto slab = [&](int z0, int z1) {
		for (int z = z0; z < z1; z++) for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
			const float a = (x + .5f) / N, b = (y + .5f) / N, c = (z + .5f) / N;
			const float f8 = cells(a, b, c, 8), f16 = cells(a, b, c, 16), v[2] = { cells(a, b, c, 4) * .62f + f8 * .26f + f16 * .12f, f8 * .55f + f16 * .45f };
			for (int k = 0; k < 2; k++) o[(((size_t)z * N + y) * N + x) * 2 + k] = (uint8_t)std::clamp((v[k] - .12f) * 1.5f * 255, 0.f, 255.f);
		}
	};
	std::vector<std::thread> th;
	for (int i = 0; i < 8; i++) th.emplace_back(slab, i * N / 8, (i + 1) * N / 8);
	for (auto& t : th) t.join();
	glCreateTextures(GL_TEXTURE_3D, 1, &t_vol);
	glTextureStorage3D(t_vol, 1, GL_RG8, N, N, N);
	for (GLenum e : { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R }) glTextureParameteri(t_vol, e, GL_REPEAT);
	glTextureParameteri(t_vol, GL_TEXTURE_MIN_FILTER, GL_LINEAR), glTextureParameteri(t_vol, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTextureSubImage3D(t_vol, 0, 0, 0, 0, N, N, N, GL_RG, GL_UNSIGNED_BYTE, o.data());
}

static void art_programs(int filter) // what draws the art, with that filter in it (unused, it would cost frames)
{
	static GLuint ground[7], card[7];
	if (!ground[filter]) {
		const std::string sc = SCENE, def = filter ? "#define FILTER " + std::to_string(filter) + "\n" : "", big = art_tagged(filter) ? ART_FILTER : "";
		ground[filter] = gl_program("ground", { { GL_VERTEX_SHADER, sc + GROUND_VS }, { GL_FRAGMENT_SHADER, sc + "layout(binding = 1) uniform sampler2D u_comp;\n#define ART(p) texelFetch(u_comp, clamp(p, ivec2(0), textureSize(u_comp, 0) - 1), 0)\nlayout(binding = 12) uniform sampler2D u_tags;\n#define TAG(p) texelFetch(u_tags, clamp(p, ivec2(0), textureSize(u_tags, 0) - 1), 0)\n" + def + big + ENLARGE + GROUND_LIB + RELIEF + GBUF + GROUND_FS } });
		card[filter] = gl_program("sprites", { { GL_VERTEX_SHADER, sc + CARD_VS }, { GL_FRAGMENT_SHADER, sc + RELIEF + GBUF + def + CARD_ART + big + ENLARGE + CARD_FS } });
	}
	p_ground = ground[filter], p_card = card[filter];
}

void hd_init()
{
	const std::string sc = SCENE, sh = std::string("#version 460 core\n#define SHADOW\n") + (SCENE + 18);
	p_compose = gl_program("ground tiles", { { GL_VERTEX_SHADER, FS_VS }, { GL_FRAGMENT_SHADER, COMPOSE_FS } });
	p_height = gl_program("ground relief", { { GL_VERTEX_SHADER, FS_VS }, { GL_FRAGMENT_SHADER, HEIGHT_FS } });
	p_battle = gl_program("battlefield", { { GL_VERTEX_SHADER, FS_VS }, { GL_FRAGMENT_SHADER, BATTLE_FS } });
	p_grass = gl_program("grass", { { GL_VERTEX_SHADER, sc + GROUND_LIB + GRASS_VS }, { GL_FRAGMENT_SHADER, sc + GBUF + GRASS_FS } });
	for (int f = g_test && getenv("H3HD_SHADERS") ? 6 : 0; f >= 0; f--) { // (tools/smoke.py: every one there is)
		art_programs(f);
		if (g_test && getenv("H3HD_SHADERS")) town_shaders(f);
	}
	p_gshadow = gl_program("ground shadow", { { GL_VERTEX_SHADER, sh + GROUND_VS }, { GL_FRAGMENT_SHADER, "#version 460 core\nvoid main() {}\n" } });
	p_sea = gl_program("sea", { { GL_VERTEX_SHADER, sc + SEA_VS }, { GL_FRAGMENT_SHADER, sc + GROUND_LIB + FFT_WAVES_GLSL + GBUF + SEA_FS } });
	p_cshadow = gl_program("sprite shadows", { { GL_VERTEX_SHADER, sc + CARD_VS }, { GL_FRAGMENT_SHADER, sh + CARD_ART + ENLARGE + CARD_FS } });
	p_ao = program("ao", AO_FS), p_blur = program("blur", BLUR_FS), p_light = program("light", LIGHT_FS), p_shaft = program("shafts", SHAFT_FS);
	p_down = program("bloom down", DOWN_FS), p_up = program("bloom up", UP_FS), p_tone = program("tone", TONE_FS), p_sharp = program("sharpen", SHARP_FS);
	p_taa = program("taa", std::string(REPROJ) + TAA_FS), p_guide = program("guides", std::string(REPROJ) + GUIDE_FS), p_fxg = program("trace inputs", FXG_FS);
	p_nr = program("neural stability", std::string(REPROJ) + NR_FS);
	p_focus = program("focus", FOCUS_FS), p_dof = program("depth of field", DOF_FS), p_dofmix = program("depth of field mix", DOFMIX_FS), p_smoke = program("smoke", SMOKE_FS), p_fogs = program("fog of war", FOG_FS);
	glCreateVertexArrays(1, &s_vao);
	glCreateBuffers(1, &s_inst), glCreateBuffers(1, &s_inst_wet);
	glCreateSamplers(1, &s_shadow_sampler);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR), glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE), glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	for (int n = ATLAS_LAYERS; n >= 0; n--) { // (no room for all of it: it starts over more often; for none: the map and the battles stay flat)
		g_atlas_layers = n;
		if (!n || gl_has(t_atlas = map_array(GL_RGBA8, ATLAS, ATLAS, n, GL_LINEAR))) break;
		glDeleteTextures(1, &t_atlas);
	}
	if (g_atlas_layers < ATLAS_LAYERS) logf("room for %d of %d layers of pictures", (int)g_atlas_layers, ATLAS_LAYERS);
	t_shape = map_array(GL_RGB8, SHAPE, SHAPE, MAX_SHAPES, GL_LINEAR);
	t_hexes = map_texture(GL_RGBA32F, 17, 11, GL_NEAREST);
	make_noise(), make_volume();
	glCreateFramebuffers(1, &s_nodepth_fbo), glCreateFramebuffers(1, &s_comp.fbo);
}

// ---------------------------------------------------------------- the scene for the ray tracer
struct Pic { uint32_t mask[H3RT_MASK_W * H3RT_MASK_H / 32], thumb[H3RT_THUMB_W * H3RT_THUMB_H], used, slot; }; // a sprite, small, and its outline
static std::unordered_map<uint32_t, Pic> s_pics; // by atlas place
static std::vector<uint32_t> s_tile_col;
static V3 turn(V3 d) { return { d.x * s_eye.yc + d.y * s_eye.ys, d.y * s_eye.yc - d.x * s_eye.ys, d.z }; } // as the camera; back
static V3 unturn(V3 d) { return { d.x * s_eye.yc - d.y * s_eye.ys, d.y * s_eye.yc + d.x * s_eye.ys, d.z }; }
static V3 dir_view(V3 d) { d = turn(d); return { d.x, -d.y * s_eye.s + d.z * s_eye.c, -d.y * s_eye.c - d.z * s_eye.s }; }
static V3 to_view(V3 w) { return dir_view(w - s_eye.e); }
static void add_pic(const SprUpload& up) // (has a border of 1)
{
	const int w = up.w - 2, h = up.h - 2;
	if (w <= 0 || h <= 0) return;
	Pic p = {};
	auto box = [&](int gx, int gy, int nx, int ny, float out[4]) { // the average of a cell of an nx * ny grid, row 0 at the bottom
		const int x0 = gx * w / nx, x1 = std::max(x0 + 1, (gx + 1) * w / nx), y0 = (ny - 1 - gy) * h / ny, y1 = std::max(y0 + 1, (ny - gy) * h / ny);
		float c[3] = {}, a = 0;
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++) {
				const uint32_t q = up.px[(size_t)(y + 1) * up.w + x + 1];
				if (q >> 24 < 200) continue;
				c[0] += q & 255, c[1] += q >> 8 & 255, c[2] += q >> 16 & 255, a++;
			}
		for (int k = 0; k < 3; k++) out[k] = a ? c[k] / a : 0;
		out[3] = a / ((x1 - x0) * (y1 - y0));
	};
	float c[4];
	for (int y = 0; y < H3RT_MASK_H; y++)
		for (int x = 0; x < H3RT_MASK_W; x++)
			if (box(x, y, H3RT_MASK_W, H3RT_MASK_H, c), c[3] > .4f) p.mask[y * (H3RT_MASK_W / 32) + x / 32] |= 1u << (x & 31);
	for (int y = 0; y < H3RT_THUMB_H; y++)
		for (int x = 0; x < H3RT_THUMB_W; x++)
			box(x, y, H3RT_THUMB_W, H3RT_THUMB_H, c), p.thumb[y * H3RT_THUMB_W + x] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)(c[3] * 255) << 24;
	s_pics[pic_key(up.u + 1, up.v + 1, up.layer)] = p;
}
static V3 from_view(V3 v) { return s_eye.e + unturn({ v.x, -v.y * s_eye.s - v.z * s_eye.c, v.y * s_eye.c - v.z * s_eye.s }); }
static V3 card_point(const Land& l, const Inst& s, float x, float up, int back) // view space; = CARD_VS; x, up: in the whole picture
{
	const Shape& q = s_shapes[(int)s.c[3]];
	const float u = x / s.b[2], v = up / s.b[3], front = shape_at(q, u, v, 0), at_ = shape_at(q, u, v, 2), k = s.e[2], T = thing_height();
	const float px = (s.a[0] + ((int)s.d[2] & 128 ? s.b[2] - x : x) - s.e[0]) * k, foot = s.a[1] - s.e[1], py = (up - foot) * T * k, base = (at_ - foot) * T * k, depth = (front - at_) * k;
	const bool turns = s.e[3] > .5f;
	V3 A = to_view(V3{ s.e[0] + (turns ? 0 : px), s.e[1], land_height(l, s.e[0], s.e[1]) + std::max(s.e[3] - 1, 0.f) });
	if (turns) A.x += px;
	const V3 N = { 0, s_eye.s, s_eye.c }, U = { 0, s_eye.c, -s_eye.s }; // = stand()
	const float H = std::max(-dot(A, U), 1.f), g = H / std::max(H - std::min(py, base) * s_eye.c, H * .2f);
	V3 P = A + V3{ 0, py, 0 };
	if (py <= base) P = P * g;
	else {
		const float over = std::max(atan2f(H, dot(A, N)) - 1.19f, 0.f), high = H - py * s_eye.c;
		const V3 n = N * cosf(over) - U * sinf(over);
		float m = (dot((A + V3{ 0, base, 0 }) * g, n) + depth * cosf(over)) / std::max(dot(P, n), 1.f);
		if (high > H * .2f) m = std::min(m, H / high);
		P = P * m;
	}
	return back ? P + N * ((shape_at(q, u, v, 1) - front) * k) : P;
}
// the ground's triangles, and the front and back of what stands; view space
static void build_rt_scene(const World& f, const std::vector<Inst>& in, H3rtTrace& t)
{
	H3rtGeometry& g = rt_geometry();
	const Land& l = f.map->land[f.z];
	uint32_t n = 0;
	auto put = [&](const V3& a, const V3& b, const V3& c, uint32_t col, uint32_t info) {
		float* p = &g.pos[(size_t)n * 9];
		p[0] = a.x, p[1] = a.y, p[2] = a.z, p[3] = b.x, p[4] = b.y, p[5] = b.z, p[6] = c.x, p[7] = c.y, p[8] = c.z;
		g.color[n] = col, g.info[n++] = info;
	};
	const int per = f.battle ? 1 : 2, W = f.wn * per + 1, H = f.wm * per + 1; // points a tile: every 16 px; a battle, wider, 32
	static std::vector<V3> v;
	v.resize((size_t)W * H);
	for (int j = 0; j < H; j++)
		for (int i = 0; i < W; i++) { const float x = f.wx * 32.f + i * 32 / per, y = f.wy * 32.f + j * 32 / per; v[(size_t)j * W + i] = to_view({ x, y, land_height(l, x, y) }); }
	for (int j = 0; j + 1 < H; j++)
		for (int i = 0; i + 1 < W && n + 2 <= H3RT_MAX_TRIS / 2; i++) {
			const uint16_t* c = &f.map->cell[((size_t)(f.z * f.map->h + f.wy + j / per) * f.map->w + f.wx + i / per) * 4];
			const uint32_t col = s_tile_col[c[0] & 0x3fff];
			const V3* q = &v[(size_t)j * W + i];
			put(q[0], q[1], q[W + 1], col, 0), put(q[0], q[W + 1], q[W], col, 0);
		}
	t.world_tris = n;
	static uint32_t frame;
	frame++;
	uint32_t pics = 0;
	for (int i = f.flats; i < f.flats + f.stands; i++) {
		const Inst& s = in[i];
		if (f.spr[i].fx & (FX_SOFT | FX_PATH)) continue;
		const auto& art = f.spr[i];
        const auto it = s_pics.find(art.baseLayer ? pic_key(art.baseU,art.baseV,art.baseLayer-1) : pic_key(art.u,art.v,art.layer));
		if (it == s_pics.end()) continue;
		Pic& p = it->second;
		if (p.used != frame) {
			if (pics == H3RT_MAX_PICS) continue;
			p.used = frame, p.slot = pics++;
			memcpy(g.mask[p.slot], p.mask, sizeof p.mask), memcpy(g.thumb[p.slot], p.thumb, sizeof p.thumb);
		}
		const int nx = std::clamp((int)(s.b[0] / 24 + .5f), 1, 6), ny = std::clamp((int)(s.b[1] / 20 + .5f), 1, 8);
		if (n + nx * ny * 4 > H3RT_MAX_TRIS) break;
		V3 q[9 * 7];
		for (int back = 0; back < 2; back++) {
			for (int y = 0; y <= ny; y++)
				for (int x = 0; x <= nx; x++) q[y * (nx + 1) + x] = card_point(l, s, s.a[2] + s.b[0] * x / nx, s.a[3] + s.b[1] * y / ny, back);
			for (int y = 0; y < ny; y++)
				for (int x = 0; x < nx; x++) {
					const V3* k = &q[y * (nx + 1) + x];
					const uint32_t cell = x | y << 8 | nx << 16 | ny << 24, id = H3RT_CARD | p.slot;
					put(k[0], k[1], k[nx + 2], cell, id), put(k[0], k[nx + 2], k[nx + 1], cell, id | H3RT_HALF);
				}
		}
	}
	t.card_tris = n - t.world_tris, t.pics = pics;
}

static uint32_t town_key(size_t i) { return pic_key((int)i + 1, 1, 60); } // (no such place in the atlas)
static void build_rt_town(const World& f, H3rtTrace& t)
{
	H3rtGeometry& g = rt_geometry();
	const Town& o = *f.town;
	const TownView v = town_view(f.rw, f.rh);
	uint32_t n = 0;
	auto put = [&](const V3& a, const V3& b, const V3& c, uint32_t col, uint32_t info) {
		const float q[9] = { a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z };
		memcpy(&g.pos[(size_t)n * 9], q, sizeof q), g.color[n] = col, g.info[n++] = info;
	};
	auto at_ = [&](float x, float y, float d) { float p[3]; town_spot(v, x, y, d, p); return to_view({ p[0], p[1], p[2] }); };
	constexpr int C = 16, W = TOWN_MW / C, H = 34; // (down to a little below the view)
	static std::vector<V3> q((size_t)(W + 1) * (H + 1));
	static std::vector<float> d(q.size());
	for (int y = 0; y <= H; y++) for (int x = 0; x <= W; x++) d[(size_t)y * (W + 1) + x] = town_depth(*o.land, x * C, y * C), q[(size_t)y * (W + 1) + x] = at_((float)x * C - TOWN_X0, (float)y * C - TOWN_Y0, d[(size_t)y * (W + 1) + x]);
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		const size_t i = (size_t)y * (W + 1) + x;
		if (o.land->deep[((size_t)(y * C + C / 2) * TOWN_MW + x * C + C / 2) * 4 + 1] > 32768) continue;
		const float lo = std::min({ d[i], d[i + 1], d[i + W + 1], d[i + W + 2] }), hi = std::max({ d[i], d[i + 1], d[i + W + 1], d[i + W + 2] });
		if (hi > lo * 1.25f) continue;
		const uint32_t c = town_colour(x, y);
		put(q[i], q[i + 1], q[i + W + 2], c, 0), put(q[i], q[i + W + 2], q[i + W + 1], c, 0);
	}
	t.world_tris = n;
	uint32_t pics = 0;
	static std::vector<const TownPic*> have;
	have.resize(o.parts.size());
	for (size_t i = 0; i < o.parts.size(); i++) {
		const TownPart& p = o.parts[i];
		if (p.soft == 2) continue;
		if (have[i] != p.pic.get() || !s_pics.count(town_key(i))) {
			SprUpload up{ (uint16_t)i, 0, uint16_t(p.w + 2), uint16_t(p.h + 2), 60, std::vector<uint32_t>((size_t)(p.w + 2) * (p.h + 2)) };
			for (int y = 0; y < p.h; y++) memcpy(&up.px[(size_t)(y + 1) * up.w + 1], &p.pic->px[(size_t)y * p.w], p.w * 4);
			add_pic(up), have[i] = p.pic.get();
		}
		const Pic& c = s_pics[town_key(i)];
		const uint32_t slot = pics++;
		memcpy(g.mask[slot], c.mask, sizeof c.mask), memcpy(g.thumb[slot], c.thumb, sizeof c.thumb);
		const int nx = std::clamp(p.w / 14, 1, 40), ny = std::clamp(p.h / 14, 1, 40);
		if (n + nx * ny * 4 > H3RT_MAX_TRIS) break;
		static std::vector<V3> k;
		k.resize((size_t)(nx + 1) * (ny + 1));
		for (int back = 0; back < 2; back++) {
			for (int y = 0; y <= ny; y++) for (int x = 0; x <= nx; x++) { // (rows from below)
				const float X = (float)p.w * x / nx, Y = p.h - (float)p.h * y / ny;
				const uint16_t* z = &(*p.deep)[((size_t)std::clamp((int)Y, 0, p.h - 1) * p.w + std::clamp((int)X, 0, p.w - 1)) * 4];
				k[(size_t)y * (nx + 1) + x] = at_(p.x + X, p.y + Y, town_depth(z[0]) + back * z[2] / 65535.f * 128 / 858);
			}
			for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {
				const V3* a = &k[(size_t)y * (nx + 1) + x];
				const uint32_t cell = x | y << 8 | nx << 16 | ny << 24, id = H3RT_CARD | slot;
				put(a[0], a[1], a[nx + 2], cell, id), put(a[0], a[nx + 2], a[nx + 1], cell, id | H3RT_HALF);
			}
		}
	}
	t.card_tris = n - t.world_tris, t.pics = pics;
}

// ---------------------------------------------------------------- a new drawing of the game's: its map, pictures, who is who
static void blur_fog(const std::vector<float>& f, int w, int h, std::vector<float>& o) // spread over about 4 tiles; 1 outside
{
	const int R = 3;
	o = f;
	std::vector<float> l(std::max(w, h) + 2 * R + 1, 1.f);
	auto line = [&](float* p, int n, int step) {
		for (int i = 0; i < n; i++) l[R + i] = p[i * step];
		std::fill(l.begin() + R + n, l.begin() + n + 2 * R + 1, 1.f);
		float s = 0;
		for (int i = 0; i < 2 * R; i++) s += l[i];
		for (int i = 0; i < n; i++) s += l[i + 2 * R], p[i * step] = s / (2 * R + 1), s -= l[i];
	};
	for (int pass = 0; pass < 2; pass++) {
		for (int y = 0; y < h; y++) line(&o[(size_t)y * w], w, 1);
		for (int x = 0; x < w; x++) line(&o[x], h, w);
	}
}
static void upload_fog(float dt, bool border)
{
	static bool s_border;
	if (border != s_border) s_border = border, s_fog_moves = true;
	if (!s_fog_moves) return;
	const float one[4] = { 1, 1, 1, 1 };
	glTextureParameterfv(t_fog, GL_TEXTURE_BORDER_COLOR, one);
	for (GLenum side : { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T }) glTextureParameteri(t_fog, side, border ? GL_CLAMP_TO_EDGE : GL_CLAMP_TO_BORDER); // unexplored outside; with a border there is nothing to explore
	const float k = 1 - expf(-dt * 5);
	float most = 0;
	for (size_t i = 0; i < s_fog.size(); i++) { const float d = s_fog_to[i] - s_fog[i]; s_fog[i] += d * k, most = std::max(most, fabsf(d)); }
	if (most < .004f) s_fog = s_fog_to, s_fog_moves = false;
	static std::vector<float> wide;
	blur_fog(s_fog, s_mapw, s_maph, wide);
	std::vector<uint8_t> px(s_fog.size() * 2);
	for (size_t i = 0; i < s_fog.size(); i++) px[i * 2] = (uint8_t)(s_fog[i] * 255 + .5f), px[i * 2 + 1] = (uint8_t)(std::clamp(wide[i], 0.f, 1.f) * 255 + .5f);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTextureSubImage2D(t_fog, 0, 0, 0, s_mapw, s_maph, GL_RG, GL_UNSIGNED_BYTE, px.data());
	target(t_fogs, (s_mapw + 4) * 4, (s_maph + 4) * 4, { GL_RG16F });
	bind_target(t_fogs), glUseProgram(p_fogs), glBindTextureUnit(0, t_fog), glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND);
	fs_pass();
}

void hd_upload(const World& f)
{
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	std::vector<SprUpload> up;
	std::vector<std::pair<int, Shape>> sh;
	bool reset;
	scene_uploads(up, sh, reset);
	if (reset || f.town) creature::reset();
	if (reset) s_pics.clear(), s_tagged.clear();
	for (auto& u : up) add_pic(u), glTextureSubImage3D(t_atlas, 0, u.u, u.v, u.layer, u.w, u.h, 1, GL_RGBA, GL_UNSIGNED_BYTE, u.px.data()); // (alpha is 0 or 1: premultiplied as they are)
	for (auto& s : sh) s_shapes[s.first] = s.second, glTextureSubImage3D(t_shape, 0, 0, 0, s.first, SHAPE, SHAPE, 1, GL_RGB, GL_UNSIGNED_BYTE, s.second.d);
	if (f.town) town_upload(f, now());
	const MapData& m = *f.map;
	bool fresh = false;
	if (m.id != s_map) {
		s_map = m.id, s_mapw = m.w, s_maph = m.h, fresh = true;
		glDeleteTextures(2, t_hgt), glDeleteTextures(2, t_shore), glDeleteTextures(2, t_flow), glDeleteTextures(1, &t_cell), glDeleteTextures(1, &t_tiles), glDeleteTextures(1, &t_fog);
		t_hgt[1] = t_shore[1] = t_flow[0] = t_flow[1] = 0;
		for (int l = 0; l < m.levels; l++) {
			const Land& d = m.land[l];
			t_hgt[l] = map_texture(GL_R32F, d.w, d.h, GL_LINEAR), t_shore[l] = map_texture(GL_R32F, d.sw, d.sh, GL_LINEAR);
			glTextureSubImage2D(t_hgt[l], 0, 0, 0, d.w, d.h, GL_RED, GL_FLOAT, d.z.data());
			glTextureSubImage2D(t_shore[l], 0, 0, 0, d.sw, d.sh, GL_RED, GL_FLOAT, d.shore.data());
			if (!d.flow.empty()) t_flow[l] = map_texture(GL_RG8_SNORM, d.sw, d.sh, GL_LINEAR), glTextureSubImage2D(t_flow[l], 0, 0, 0, d.sw, d.sh, GL_RG, GL_BYTE, d.flow.data());
		}
		t_cell = map_texture(GL_RGBA16UI, m.w, m.h * m.levels, GL_NEAREST);
		glTextureSubImage2D(t_cell, 0, 0, 0, m.w, m.h * m.levels, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, m.cell.data());
		t_tiles = map_array(GL_RGBA8, 32, 32, std::max(m.n, 1), GL_NEAREST);
		if (m.n) glTextureSubImage3D(t_tiles, 0, 0, 0, 0, 32, 32, m.n, GL_RGBA, GL_UNSIGNED_BYTE, m.px.data());
		s_tile_col.assign(m.n + 1, m.avg ? m.avg : 0xff404040);
		if (!m.paint.empty()) {
			if (!t_paint) t_paint = map_texture(GL_RGBA8, PAINT_W, PAINT_H, GL_LINEAR);
			glTextureSubImage2D(t_paint, 0, 0, 0, PAINT_W, PAINT_H, GL_RGBA, GL_UNSIGNED_BYTE, m.paint.data());
		}
		for (int i = 0; i < m.n; i++) {
			uint32_t c[3] = {};
			for (int k = 0; k < 1024; k++) for (int j = 0; j < 3; j++) c[j] += m.px[(size_t)i * 1024 + k] >> (8 * j) & 255;
			s_tile_col[i + 1] = c[0] / 1024 | (c[1] / 1024) << 8 | (c[2] / 1024) << 16 | 0xff000000u;
		}
		t_fog = map_texture(GL_RG8, m.w, m.h, GL_LINEAR, 1, GL_CLAMP_TO_BORDER);
	}
	if (f.z != s_level) s_level = f.z, fresh = true;
	s_fog_to.resize(f.fog.size());
	for (size_t i = 0; i < f.fog.size(); i++) { const float v = f.fog[i] / 255.f; if (v != s_fog_to[i]) s_fog_to[i] = v, s_fog_moves = true; }
	if (fresh) s_fog = s_fog_to, s_fog_moves = true, s_comp.key = 0, s_hist_valid = s_prev_valid = s_focus_valid = false;
}

static int art_tags(const World& w) // the filter for this picture, once it has seen everything in it
{
	const int f = w.town ? 0 : w.battle ? cfg.battle_filter : cfg.map_filter;
	static bool bad;
	if (!art_tagged(f)) return f;
	if (bad) return 0;
	static int layers; // (as many as the pictures need: a 32-bit game seldom has 192 MB in one piece)
	int need = 1;
	for (const Spr& s : w.spr) need = std::max(need, s.layer + 1);
	if (need > layers) {
		glDeleteTextures(1, &t_tags), s_tagged.clear();
		t_tags = map_array(GL_RGBA8, ATLAS, ATLAS, layers = need, GL_NEAREST);
		if (!gl_has(t_tags)) { logf("no memory for the art filter"), bad = true; return 0; }
	}
	for (const Spr& s : w.spr) if (int& had = s_tagged[pic_key(s.u, s.v, s.layer)]; had != f) {
		if (!art_filter(f, t_atlas, s.layer, s.u - 1, s.v - 1, s.w + 2, s.h + 2, t_tags)) { bad = true; return 0; }
		had = f;
	}
	return f;
}

struct Relief { int on; float depth, light, shadow, hollows, bumps, own; };
static Relief relief_of(const World& f) // the player's values: the map's or the battlefields'
{
	const Config& c = cfg;
	return f.battle ? Relief{ c.field_3d, c.field_depth, c.field_light, c.field_shadow, c.field_hollows, c.field_bumps, c.field_own }
		: Relief{ c.ground_3d, c.ground_depth, c.ground_light, c.ground_shadow, c.ground_hollows, c.ground_bumps, c.ground_own };
}
static void drop_relief() // (the names go to 0: the driver hands them out again, and a second delete would take somebody else's)
{
	glDeleteFramebuffers(1, &s_comp.high_fbo), glDeleteTextures(1, &s_comp.high), s_comp.high_fbo = s_comp.high = 0;
}
static void raise(const World& f) // the ground's relief, from its picture
{
	const Relief r = relief_of(f);
	const int up = cfg.ground_quality > 0 && s_comp.w * s_comp.h < 3000000 ? 2 : 1;
	if (!r.on || (s_comp.raised && s_comp.bumps == r.bumps && s_comp.own == r.own && s_comp.want == up)) return;
	if (s_comp.want != up) drop_relief();
	s_comp.raised = true, s_comp.bumps = r.bumps, s_comp.own = r.own, s_comp.want = up;
	if (!s_comp.high) for (s_comp.up = up; s_comp.up; s_comp.up--) { // (0: no room for it)
		s_comp.high = map_texture(GL_R16, s_comp.w * s_comp.up, s_comp.h * s_comp.up, GL_LINEAR, 7);
		if (gl_has(s_comp.high)) { glTextureParameterf(s_comp.high, GL_TEXTURE_MAX_ANISOTROPY, 1.f), glCreateFramebuffers(1, &s_comp.high_fbo), glNamedFramebufferTexture(s_comp.high_fbo, GL_COLOR_ATTACHMENT0, s_comp.high, 0); break; }
		glDeleteTextures(1, &s_comp.high), s_comp.high = 0;
	}
	if (!s_comp.high) return;
	glBindFramebuffer(GL_FRAMEBUFFER, s_comp.high_fbo);
	glViewport(0, 0, s_comp.w * s_comp.up, s_comp.h * s_comp.up);
	glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND);
	glUseProgram(p_height);
	glUniform4i(L(p_height, "u_org"), s_comp.x, s_comp.y, s_mapw, s_maph), glUniform1i(L(p_height, "u_level"), f.z);
	glUniform1i(L(p_height, "u_kind"), f.map->paint.empty() ? -1 : std::clamp((int)f.map->ground, 0, 11));
	glUniform4f(L(p_height, "u_make"), (float)s_comp.up, r.bumps, r.own, 0);
	glBindTextureUnit(0, t_cell), glBindTextureUnit(1, t_tiles), glBindTextureUnit(2, s_comp.tex[0]);
	fs_pass();
	glGenerateTextureMipmap(s_comp.high);
}

static void compose(const World& f, int filter) // the ground's picture, a texel per pixel of the game's
{
	const uint32_t key = (uint32_t)(f.wx + 64) | (uint32_t)(f.wy + 64) << 9 | (uint32_t)f.z << 18 | 1u << 31;
	const int w = f.wn * 32, h = f.wm * 32;
	if (w <= 0 || h <= 0 || (key == s_comp.key && filter == s_comp.filter && s_comp.stone == cfg.cave_rock && w <= s_comp.w && h <= s_comp.h)) return;
	s_comp.key = key, s_comp.filter = filter, s_comp.stone = cfg.cave_rock, s_comp.x = f.wx * 32, s_comp.y = f.wy * 32, s_comp.raised = false;
	if (w > s_comp.w || h > s_comp.h) {
		s_comp.w = std::max(w, s_comp.w), s_comp.h = std::max(h, s_comp.h);
		glDeleteTextures(2, s_comp.tex), glDeleteTextures(1, &s_comp.tags), s_comp.tags = 0;
		drop_relief();
		const GLenum bufs[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
		for (int i = 0; i < 2; i++) {
			s_comp.tex[i] = map_texture(GL_RGBA8, s_comp.w, s_comp.h, GL_LINEAR, 7);
			glTextureParameterf(s_comp.tex[i], GL_TEXTURE_MAX_ANISOTROPY, 8.f);
			glNamedFramebufferTexture(s_comp.fbo, bufs[i], s_comp.tex[i], 0);
		}
		glNamedFramebufferDrawBuffers(s_comp.fbo, 2, bufs);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, s_comp.fbo);
	glViewport(0, 0, s_comp.w, s_comp.h);
	glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND);
	if (const MapData& m = *f.map; !m.paint.empty()) {
		glUseProgram(p_battle);
		glUniform4f(L(p_battle, "u_arena"), (float)m.ox, (float)m.oy, (float)m.ground, (float)((m.siege > 0) + (m.deck ? 2 : 0) + (m.deck == 2 ? 4 : 0))), glUniform1i(L(p_battle, "u_special"), m.special), glUniform1f(L(p_battle, "u_top"), (float)m.top);
		glBindTextureUnit(0, t_paint);
	} else {
	glUseProgram(p_compose);
	glUniform4i(L(p_compose, "u_org"), s_comp.x, s_comp.y, s_mapw, s_maph), glUniform1i(L(p_compose, "u_level"), f.z), glUniform1f(L(p_compose, "u_stone"), cfg.cave_rock);
	glBindTextureUnit(0, t_cell), glBindTextureUnit(1, t_tiles);
	}
	fs_pass();
	for (GLuint t : s_comp.tex) glGenerateTextureMipmap(t);
	if (!art_tagged(filter)) return;
	if (!s_comp.tags) s_comp.tags = map_texture(GL_RGBA8, s_comp.w, s_comp.h, GL_NEAREST);
	constexpr int PART = 1024, PAD = 8; // (in parts: less memory in between)
	for (int y = -PAD; y < s_comp.h; y += PART - 2 * PAD) for (int x = -PAD; x < s_comp.w; x += PART - 2 * PAD) art_filter(filter, s_comp.tex[0], -1, x, y, PART, PART, s_comp.tags, PAD);
}

static void match(const World& a, const World& b) // the heroes' sprites of b in a
{
	if (s_match_no == b.no) return;
	s_match_no = b.no;
	s_match.assign(b.spr.size(), -1);
	if (&a == &b) return;
	std::unordered_map<uint32_t, int> at;
	for (size_t i = 0; i < a.spr.size(); i++) if (a.spr[i].uid) at[a.spr[i].uid] = (int)i;
	for (size_t i = 0; i < b.spr.size(); i++)
		if (b.spr[i].uid) if (auto it = at.find(b.spr[i].uid); it != at.end()) s_match[i] = it->second;
}

// ---------------------------------------------------------------- uniforms
static float s_sea_level = -4;
static void scene_uniforms(GLuint p, int w, int h, float jx, float jy, float time)
{
	glUseProgram(p);
	glUniform4f(L(p, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, time);
	glUniform4f(L(p, "u_cam"), s_eye.s, s_eye.c, s_eye.f, s_eye.y);
	glUniform4f(L(p, "u_view"), (float)w, (float)h, jx, jy);
	glUniform4f(L(p, "u_peye"), s_prev.e.x, s_prev.e.y, s_prev.e.z, 0);
	glUniform4f(L(p, "u_pcam"), s_prev.s, s_prev.c, s_prev.f, s_prev.y);
	glUniform1f(L(p, "u_level"), s_sea_level);
	glUniform4f(L(p, "u_win"), (float)s_comp.x, (float)s_comp.y, 1.f / s_comp.w, 1.f / s_comp.h);
	glUniform4f(L(p, "u_lev"), (float)s_mapw, (float)s_maph, (float)s_level, cfg.detail);
	glUniform1f(L(p, "u_tall"), thing_height());
	glUniform1f(L(p, "u_crisp"), cfg.sharpen * 1.6f);
	glBindTextureUnit(0, t_hgt[s_level]), glBindTextureUnit(1, s_comp.tex[0]), glBindTextureUnit(2, s_comp.tex[1]), glBindTextureUnit(3, t_cell), glBindTextureUnit(6, t_shore[s_level]), glBindTextureUnit(7, t_flow[s_level]);
}
static void set_common(GLuint p, int vw, int vh, int tw, int th)
{
	glUseProgram(p);
	glUniform4f(L(p, "u_proj"), vw / 2.f - .5f, vh / 2.f - .5f, s_eye.f, s_eye.f);
	glUniform4f(L(p, "u_game"), (float)vw, (float)vh, (float)tw, (float)th);
}
static void reprojection(GLuint p, float jx, float jy)
{
	glUniform2f(L(p, "u_jit"), jx * .5f, jy * .5f);
	glUniform4f(L(p, "u_peye"), s_prev.e.x, s_prev.e.y, s_prev.e.z, 0), glUniform4f(L(p, "u_pcam"), s_prev.s, s_prev.c, s_prev.f, s_prev.y);
	glUniform4f(L(p, "u_eye2"), s_eye.e.x, s_eye.e.y, s_eye.e.z, 0), glUniform4f(L(p, "u_cam2"), s_eye.s, s_eye.c, s_eye.f, s_eye.y);
}
static void tex(GLuint p, int unit, const char* name, GLuint t) { glBindTextureUnit(unit, t); glUniform1i(L(p, name), unit); }

static float halton(int i, int b)
{
	float f = 1, r = 0;
	for (; i > 0; i /= b) f /= b, r += f * (i % b);
	return r;
}

// H3HD_BENCH=2: ms per pass (serialised by glFinish), in the stats
static struct Prof { std::vector<std::pair<const char*, double>> v; double last = 0; int n = 0; } s_prof;
static void prof(const char* what)
{
	static const bool on = getenv("H3HD_BENCH") && atoi(getenv("H3HD_BENCH")) == 2;
	if (!on) return;
	glFinish();
	LARGE_INTEGER q, hz;
	QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
	const double t = q.QuadPart * 1000.0 / hz.QuadPart;
	if (what) {
		auto it = std::find_if(s_prof.v.begin(), s_prof.v.end(), [&](auto& x) { return !strcmp(x.first, what); });
		if (it == s_prof.v.end()) it = s_prof.v.insert(it, { what, t - s_prof.last });
		it->second += (t - s_prof.last - it->second) * .05;
	}
	s_prof.last = t;
}

// The 3D resolution the graphics card manages in the time dynamic_fps leaves it: at most the player's, at least half the window.
// A new size makes new textures, and ray tracing pauses a moment for them: so it goes to the right one at once, and back up only after 3 calm seconds.
static float dynamic_scale(float limit, double now)
{
	static float scale, was;
	static int fps, calm;
	static double since;
	if (limit != was || fps != cfg.dynamic_fps) scale = was = limit, fps = cfg.dynamic_fps, since = now, calm = 0;
	if (!fps || limit <= .5f || now - since < 1) return scale;
	const float load = now - since < 3 ? world_gpu_ms() * fps / 1000 : 0; // (longer: no 3D picture for a while)
	since = now, calm = load > 0 && load < .7f ? calm + 1 : 0;
	if (load > 1.05f || calm == 3) scale = std::clamp(floorf(scale * sqrtf(.87f / load) * 20 + .01f) / 20, .5f, limit), world_gpu_ms(true), calm = 0;
	return scale;
}

// ---------------------------------------------------------------- the picture
void hd_prof(const char* what) { prof(what); }
static int s_w3, s_h3;
void hd_size(int& w, int& h) { w = s_w3, h = s_h3; }
GLuint hd_render(const World& a, const World& b, float t, int ow, int oh, double now)
{
	const auto& h = cfg;
	static const float DLSS[6] = { 1, 1, .6667f, .58f, .5f, .3333f };
	const int dlss = h.dlss > 0 && !h.debug ? rt_dlss(h.upscaler) : 0; // 1 DLSS, 2 FSR
	const float scale = dlss ? DLSS[std::clamp(h.dlss, 1, 5)] : h.debug ? h.render_scale : dynamic_scale(h.render_scale, now);
	const int sw = std::max(64, (int)(ow * scale + .5f)), sh = std::max(64, (int)(oh * scale + .5f));
	s_w3 = sw, s_h3 = sh;
	const float time = (float)fmod(now, 3600.0);
	static double before;
	const float dt = (float)std::clamp(now - before, 0.0, .1);
	before = now;
	const Land& land = b.map->land[b.z];
	const Battle* fight = b.battle.get();
	const Town* town = b.town.get();
	const bool jump = fabsf(a.cx - b.cx) > 96 || fabsf(a.cy - b.cy) > 96;
	const float cx = jump ? b.cx : a.cx + (b.cx - a.cx) * t, cy = jump ? b.cy : a.cy + (b.cy - a.cy) * t;
	static float gr;
	const float g1 = land_height(land, cx, cy);
	gr = s_prev_valid && !jump ? gr + (g1 - gr) * (1 - expf(-dt * 4)) : g1;
	s_cam = town ? town_camera(b, now) : fight ? battle_camera(b) : camera_for(cx, cy, gr, b.rw, b.rh);
	s_sea_level = b.map->deck ? -70.f : -4.f;
	s_eye.s = sinf(s_cam.pitch), s_eye.c = cosf(s_cam.pitch), s_eye.f = sh / 2.f / tanf(s_cam.fov / 2);
	s_eye.y = s_cam.yaw, s_eye.ys = sinf(s_cam.yaw), s_eye.yc = cosf(s_cam.yaw);
	s_eye.e = V3{ s_cam.tx, s_cam.ty, s_cam.tz } + unturn({ 0, s_cam.dist * s_eye.c, s_cam.dist * s_eye.s });
	if (!s_prev_valid || fabsf(s_prev.e.x - s_eye.e.x) > 400 || fabsf(s_prev.e.y - s_eye.e.y) > 400 || s_prev.f != s_eye.f) s_prev = s_eye, s_hist_valid = false, s_drawn.clear();
	const bool reproj_ok = s_prev_valid && s_hist_valid;

	prof("rest");
	upload_fog(dt, h.map_border != 0);
	const int fno = ++s_fno;
	const int phases = dlss ? (int)(8 / (scale * scale) + .5f) : 8;
	const float jpx = h.taa || dlss ? halton(fno % phases + 1, 2) - .5f : 0, jpy = h.taa || dlss ? halton(fno % phases + 1, 3) - .5f : 0;
	const float jx = jpx * 2 / sw, jy = jpy * 2 / sh;

	// the sun: over the week from the morning in the east to a low golden evening in the south; below, a faint light from above
	const bool under = b.z == 1 || (fight && b.map->ground == T_CAVE);
	const float day = h.week ? std::clamp((float)b.day, 1.f, 7.f) : 4.f;
	s_day = s_day < 0 ? day : s_day + (day - s_day) * (1 - expf(-dt * 1.2f));
	const bool manual = town && !under && town->type != 11 && h.town_light != 0;
	const float d4 = manual ? (h.town_light == 2 ? 1.f : 0.f) : (s_day - 4) / 3; // -1 .. 1
	static const struct { float az, el, power; } SUN[12] = { { 226, 44, 1 }, { 214, 54, 1 }, { 214, 40, 1 }, { 338, 17, .75f }, { 222, 52, .8f }, { 200, 62, .40f }, { 218, 42, 1 }, { 214, 58, 1 }, { 222, 44, 1 }, { 352, 16, 1 }, { 138, 46, 1 }, { 24, 40, .8f } }; // where each town's painter had it
	const float dusk = town && !under && town->type != 11 ? (h.town_light == 2 ? 1.f : h.town_light == 1 ? 0.f : h.town_dusk * (h.week ? std::clamp((s_day - 5) / 2, 0.f, 1.f) : 0.f)) : 0.f;
	const auto& own = SUN[town ? town->type : 0];
	const float below = std::max(powf(.45f, h.underground) - .0304f * h.underground, 0.f), sunlight = under ? std::min(h.sun, std::max(h.sun, 1.f) * below) : h.sun; // the depth takes light away, but it never gets darker than a day that is dark already (3: none is left)
	const float az = (town ? own.az + h.town_sun + d4 * 14 : h.sun_azimuth + d4 * 26) / 57.29578f, el = (under ? 76.f : town ? std::clamp(own.el - 9 * d4 * d4, 8.f, 80.f) : std::clamp(h.sun_elevation + 6 - 16 * d4 * d4, 5.f, 89.f)) / 57.29578f;
	const V3 sunw = { sinf(az) * cosf(el), -cosf(az) * cosf(el), sinf(el) }, sun = dir_view(sunw);
	const float power = sunlight * (1 - .62f * dusk) * (town ? own.power : 1.f), warm = std::max(d4, 0.f), cool = std::max(-d4, 0.f);
	const float day_ = std::min(sunlight * (1 - .62f * dusk), 1.f), sky = (town ? std::max(h.sky, 0.f) * .5f + .5f : std::max(h.sky, 0.f)) * (.32f + .68f * day_), share = std::max(.62f, h.shadow_strength), all = sky * (1 - share) + day_ * share, night = std::max(std::clamp(1 - all * 1.4f, 0.f, 1.f), .8f * dusk);
	const V3 sunc = under ? V3{ 1.f, 1.f, 1.f } : V3{ 1.f, .95f - .17f * warm - .05f * cool, .86f - .36f * warm - .04f * cool };
	V3 ambient = under ? V3{ 1.f, 1.f, 1.f } : V3{ 1.f + .05f * warm, 1.f - .04f * warm - .02f * cool, 1.f - .14f * warm + .03f * cool };
	if (under) ambient = ambient * (1 - .23f * (1 - day_)); // as dark as there, but no moon
	else ambient = { ambient.x * (1 - .42f * (1 - day_)), ambient.y * (1 - .22f * (1 - day_)), ambient.z * (1 + .2f * (1 - day_)) }; // the moon's

	// the sprites at this moment
	match(a, b);
	std::vector<Inst> in(b.spr.size());
	std::unordered_map<uint32_t, Drawn> drawn;
	drawn.reserve(b.spr.size());
	s_lights.clear();
	struct Cloud { V3 p; float d, k; const Vent* v; };
	std::vector<Cloud> clouds; // out of the volcanoes
	const int nd = b.flats, nc = b.stands, np = (int)b.spr.size() - nd - nc;
	// Smooth local emitters in world space before view transforms and light merging.
	struct GlowHistory { V3 position, color; float radius; double last; };
	static std::unordered_map<uint32_t, GlowHistory> glowHistory;
	static uint32_t glowMap;
	static int glowLevel;
	if (fight || town || glowMap != b.map->id || glowLevel != b.z || h.lights <= 0) glowHistory.clear();
	glowMap = b.map->id, glowLevel = b.z;
	auto light = [&](V3 p, float r, V3 c) {
		Light l = { to_view(p), r, c };
		if (l.p.z <= 0) return;
		for (Light& o : s_lights)
			if (V3 d = o.p - l.p; dot(d, d) < .06f * (o.r + l.r) * (o.r + l.r)) { o.c = o.c + l.c * .35f, o.r = std::max({ o.r, l.r, std::min(o.r * 1.03f, l.r * 1.4f) }); return; } // (no endless growth, where there are many)
		s_lights.push_back(l);
	};
	Light torch = {}; // the hero's
	for (size_t i = 0; i < b.spr.size(); i++) {
		const Spr& s = b.spr[i];
		float X = s.x, Y = s.y, AX = s.ax, AY = s.ay;
		float mx = 0, my = 0, fresh = 0;
		if (int j = s_match[i]; j >= 0) {
			const float dx = fight ? a.spr[j].ax - AX : a.spr[j].x - X, dy = fight ? a.spr[j].ay - AY : a.spr[j].y - Y; // (its feet, not its picture)
			if (fabsf(dx) + fabsf(dy) < 90) X += dx * (1 - t), Y += dy * (1 - t), AX += dx * (1 - t), AY += dy * (1 - t);
		}
		const float px = fight ? AX : X, py = fight ? AY : Y;
		if (s.uid) {
			const uint32_t pic = pic_key(s.u, s.v, s.layer);
			if (auto it = s_drawn.find(s.uid); it != s_drawn.end()) {
				mx = px - it->second.x, my = py - it->second.y, fresh = (fight || (!town && s.adventure && s.type == 54)) && pic != it->second.pic;
				if (fabsf(mx) + fabsf(my) > 80) mx = my = 0, fresh = 1;
			}
			drawn[s.uid] = { px, py, pic };
		}
		const bool shaped = s.shape < MAX_SHAPES;
		const float W = shaped ? s_shapes[s.shape].w : 32, H = shaped ? s_shapes[s.shape].h : 32;
		in[i] = { { X, Y, (float)s.ox, (float)s.oy }, { (float)s.w, (float)s.h, W, H }, { (float)s.u, (float)s.v, (float)s.layer, shaped ? (float)s.shape : -1.f }, { mx, my, (float)(s.fx | s.under << 8), fresh },
			{ AX, AY, s.scale ? s.scale : 1.f, s.turn }, { (s.line & 255) / 255.f, (s.line >> 8 & 255) / 255.f, (s.line >> 16 & 255) / 255.f, (s.line >> 24) / 255.f } };
		if (s.baseLayer) {
            auto& base = in[i].base;
            base[0] = s.baseU; base[1] = s.baseV; base[2] = s.baseLayer-1; base[3] = 1;
        }
		if (!fight && !town && s.uid && shaped && h.lights > 0 && (s.fx & (FX_GLOW | FX_LAMP))) {
			const bool fire = (s.fx & FX_GLOW) != 0;
			const float amp = .88f * std::min(sqrtf(s.emit) / 14.f, 1.5f);
			const float weight = std::clamp((s.emit - 2.f) / 9.f, 0.f, 1.f);
			const V3 tint = fire ? V3{ (s.glow & 255) / 255.f, (s.glow >> 8 & 255) / 255.f, (s.glow >> 16 & 255) / 255.f } : V3{ 1.f, .66f, .30f } * night;
			auto it = glowHistory.find(s.uid);
			if (it != glowHistory.end() || (weight > 0 && (fire || night > .01f))) {
				GlowHistory& g = glowHistory[s.uid];
				const float k = now <= g.last || now - g.last > .35 ? 1.f : 1.f - expf(-dt * 5.f);
				if (weight > 0) {
					const V3 pos = ((int)i < nd ? V3{ X + s.ex, Y - s.ey, land_height(land, X + s.ex, Y - s.ey) } : from_view(card_point(land, in[i], s.ex, s.ey, 0))) + V3{ 0, 10, 6 };
					g.position = g.position + (pos - g.position) * k;
					g.radius += (80 + 130 * amp - g.radius) * k;
				}
				g.color = g.color + (tint * (2.1f * amp * weight) - g.color) * k;
				g.last = now;
				if (dot(g.color, g.color) > .0001f) light(g.position, g.radius, g.color * (1 + .09f * sinf(time * 11 + s.uid % 64) + .045f * sinf(time * 23 + s.uid % 64 * 3)));
			}
		} else if ((s.fx & FX_GLOW || (s.fx & FX_LAMP && night > .1f)) && s.emit > 6 && shaped && h.lights > 0) {
			const float amp = std::min(sqrtf(s.emit) / 14.f, 1.5f) * (.88f + .08f * sinf(time * 11 + i) + .04f * sinf(time * 23 + i * 3)) * (fight && !(s.fx & FX_SOFT) ? .55f : 1.f);
			V3 c = { (s.glow & 255) / 255.f, (s.glow >> 8 & 255) / 255.f, (s.glow >> 16 & 255) / 255.f };
			if (!(s.fx & FX_GLOW)) c = V3{ 1.f, .66f, .30f } * night;
			light(((int)i < nd ? V3{ X + s.ex, Y - s.ey, land_height(land, X + s.ex, Y - s.ey) } : from_view(card_point(land, in[i], s.ex, s.ey, 0))) + V3{ 0, 10, 6 }, 80 + 130 * amp, c * (2.1f * amp));
		}
		if (s.vent && shaped && (int)i >= nd) {
			const Vent& v = VENTS[s.vent - 1];
			const V3 q = card_point(land, in[i], v.x, H - v.y, 0);
			clouds.push_back({ from_view(q * (1 - (v.r0 + 4) / std::max(q.z, 100.f))), q.z, (float)(s.uid * 37 % 101) * .173f, &v }); // (just before the picture)
			if (h.lights > 0 && h.volcano_glow > 0) light(from_view(q) + V3{ 0, 12, 10 }, 60 + v.r0 * 12, V3{ 1.f, .36f, .10f } * (h.volcano_glow * (.9f + .35f * night) * (.9f + .1f * sinf(time * 7 + i))));
		}
		if (s.fx & FX_ACTIVE && s.type == 0x22 && (under || night > .1f) && h.lights > 0 && !(s.uid & 1)) torch = { to_view({ X + 48, Y + 6, land_height(land, X + 48, Y) + 60 }), 330, V3{ 1.f, .74f, .42f } * (under ? 1.5f : 1.5f * night) };
	}
	if (torch.p.z > 0) s_lights.push_back(torch); // (never one with a flame it passes: it would stay behind there)
	// Track emissive clusters by building and local cell. A change in one flame
	// must not reset the phases of all the lights drawn after it.
	struct TownEmitter { GlowHistory glow; bool seen; };
	static std::map<int, TownEmitter> emitters;
	static uint32_t lastTown, lastSet;
	if (!town || h.lights <= 0 || lastTown != town->id || lastSet != town->set)
		emitters.clear();
	if (town && h.lights > 0) { // its fires, its magic, and its windows in the evening
		lastTown = town->id;
		lastSet = town->set;
		const bool initial = emitters.empty();
		for (auto& pair : emitters) pair.second.seen = false;
		const float blend = 1.f - expf(-dt * 7.f);
		const TownView v = town_view(b.rw, b.rh);
		auto shine = [&](const TownGlow& g, float x, float y, float d, bool burns, int id) {
			if (g.lamp ? night < .05f : !burns) return;
			if (!g.lamp) id = (id + 1) * 4096 + int(g.y / 36) * 64 + int(g.x / 36);
			float o[3];
			const V3 c = g.lamp ? V3{ 1.f, .66f, .30f } * (.36f * night) : V3{ (g.col & 255) / 255.f, (g.col >> 8 & 255) / 255.f, (g.col >> 16 & 255) / 255.f } * ((.5f + .7f * night) * (.90f + .04f * sinf(time * 6 + id % 997) + .02f * sinf(time * 11 + id % 503)));
			town_spot(v, x, y, d * .985f, o);
			o[1] += 9 * d;
			const V3 pos = { o[0], o[1], o[2] };
			const V3 color = c * std::min(.6f + g.n / 160, 1.7f);
			if (g.lamp) { light(pos, 95 * d, color); return; }
			const float radius = (70 + 9 * std::min(sqrtf(g.n), 16.f)) * d;
			auto& emitter = emitters[id];
			auto& prev = emitter.glow;
			if (!prev.last) {
				prev.position = pos;
				prev.radius = radius;
				if (initial) prev.color = color;
			}
			prev.position = prev.position + (pos - prev.position) * blend;
			prev.radius += (radius - prev.radius) * blend;
			prev.color = prev.color + (color - prev.color) * blend;
			prev.last = now;
			emitter.seen = true;
		};
		for (const TownPart& p : town->parts) for (const TownGlow& g : p.pic->glow) shine(g, p.x + g.x, p.y + g.y, town_depth((*p.deep)[((size_t)g.y * p.w + (int)g.x) * 4]), p.burns, p.id);
		for (const TownGlow& g : town->land->glow) shine(g, g.x, g.y, town_depth(*town->land, (int)g.x + TOWN_X0, (int)g.y + TOWN_Y0), false, 0);
		for (auto& pair : emitters) {
			auto& prev = pair.second.glow;
			if (!pair.second.seen) prev.color = prev.color * (1.f - blend);
			if (dot(prev.color, prev.color) > .0001f) light(prev.position, prev.radius, prev.color);
		}
		for (const Plant& p : b.map->plants) if (p.kind == M_CRYSTAL) light({ p.x, p.y + 6, p.z + 40 * p.size }, 160, V3{ p.r, p.g, p.b } * (.5f + .4f * night));
		std::vector<float> all_(s_lights.size()); // together they stay a glow, however many there are
		for (size_t i = 0; i < s_lights.size(); i++) for (const Light& o : s_lights) { const V3 d = o.p - s_lights[i].p; const float x = dot(d, d) / (o.r * o.r); if (x < 1) all_[i] += std::max({ o.c.x, o.c.y, o.c.z }) * (1 - x) * (1 - x) / (1 + 3 * x); }
		for (size_t i = 0; i < s_lights.size(); i++) s_lights[i].c = s_lights[i].c * std::min(1.f, .9f / std::max(all_[i], .01f));
	}
	if (fight && h.lights > 0) for (const Plant& p : b.map->plants) if (p.kind == M_CRYSTAL) light({ p.x, p.y + 6, p.z + 40 * p.size }, 230, V3{ p.r, p.g, p.b } * 1.3f);
	if (fight && h.lights > 0 && night > .1f) for (const Plant& p : b.map->plants) if (p.kind == M_TORCH || p.kind == M_LAMP) { // they flicker
		const float k = .92f + .06f * sinf(time * 9 + p.x) + .05f * sinf(time * 21 + p.y * 3);
		light({ p.x, p.y + 8, p.z + (p.kind == M_TORCH ? 68 : 12) }, 460, V3{ 1.f, .66f, .34f } * (2.3f * night * k));
	}
	std::sort(s_lights.begin(), s_lights.end(), [](const Light& x, const Light& y) { return (x.c.x + x.c.y + x.c.z) * x.r / std::max(x.p.z, 1.f) > (y.c.x + y.c.y + y.c.z) * y.r / std::max(y.p.z, 1.f); });
	if (s_lights.size() > 48) s_lights.resize(48);
	if (in.size() * sizeof(Inst) > s_inst_size) glNamedBufferData(s_inst, s_inst_size = in.size() * sizeof(Inst) * 3 / 2, nullptr, GL_STREAM_DRAW);
	const int filter = art_tags(b);
	art_programs(filter);
	if (!town) creature::begin(b.map->id, fight ? h.creature_interp : 0, h.animation_interp, filter, dt);
	if (fight) { // the farthest first
		static std::vector<Inst> o;
		static std::vector<std::pair<float, int>> k;
		o = in, k.clear();
		for (int i = nd; i < nd + nc; i++) k.push_back({ -(in[i].e[0] - s_eye.e.x) * s_eye.ys + (in[i].e[1] - s_eye.e.y) * s_eye.yc, i });
		std::sort(k.begin(), k.end());
		for (size_t i = 0; i < k.size(); i++) {
			const int j = k[i].second;
			o[nd + i] = in[j];
			// Only the raster copy changes. Game picking and the ray tracer use the original pose.
			creature::pose(b.spr[j], o[nd + i], b.t, now, t_atlas);
			if (g_test && o[nd+i].c[2] < -42) LOGONCE("Battle effect interpolated, uid %x", b.spr[j].uid);
			if (g_test && o[nd+i].c[2] < 0 && o[nd+i].c[2] >= -42) LOGONCE("Stack interpolated, uid %x", b.spr[j].uid);
		}
		if (!o.empty()) glNamedBufferSubData(s_inst, 0, o.size() * sizeof(Inst), o.data());
	} else if (!in.empty()) {
		static std::vector<Inst> raster;
		if (!town && h.animation_interp) {
			raster = in;
			// Give roaming stacks first access to the finite pose cache on crowded maps.
			for (int pass = 0; pass < 2; ++pass) for (int i = 0; i < nd + nc; ++i) {
				if ((b.spr[i].type == 54 || b.spr[i].hdStack) != (pass == 0)) continue;
				creature::pose(b.spr[i], raster[i], b.t, now, t_atlas);
				if (g_test && pass == 0 && raster[i].c[2] < 0) LOGONCE("Map creature interpolated, uid %x", b.spr[i].uid);
			}
			if (g_test) for (int i = 0; i < nd + nc; ++i) if (raster[i].c[2] < 0) { LOGONCE("World sprite interpolated, uid %x", b.spr[i].uid); break; }
			glNamedBufferSubData(s_inst, 0, raster.size() * sizeof(Inst), raster.data());
		} else glNamedBufferSubData(s_inst, 0, in.size() * sizeof(Inst), in.data());
	}
	glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s_inst);
	if (!town) { compose(b, filter); raise(b); }

	prof("sprites");
	const TownLight tl = { night, { sunw.x, sunw.y, sunw.z }, all, { ambient.x, ambient.y, ambient.z }, { town ? b.map->sky[1][0] : 0, town ? b.map->sky[1][1] : 0, town ? b.map->sky[1][2] : 0 } };
	// ---- the sun's shadow map: the ground in sight plus what can throw a shadow into it
	const V3 lf = sunw * -1.f, lr = norm(cross(V3{ 0, 0, 1 }, lf)), lu = cross(lf, lr);
	const float gx0 = b.wx * 32.f, gy0 = b.wy * 32.f, step = 8;
	const int gcx = b.wn * 4, gcy = b.wm * 4;
	s_shadow_ok = h.shadows > 0 && h.sun > 0 && h.shadow_strength > 0;
	s_shadow_far = s_cam.dist * (town ? 2.3f : fight ? 2.6f : 2.1f);
	const V3 mid = { s_cam.tx, s_cam.ty, s_cam.tz };
	V3 seen[8]; // the frustum's rays on the lowest and highest ground, from the middle of the view
	float least = -1, most = 1;
	for (int k = 0; k < 8; k++) {
		const float tx = tanf(s_cam.fov / 2) * s_cam.aspect, ty = tanf(s_cam.fov / 2), vx = k & 1 ? tx : -tx, vy = k & 2 ? ty : -ty;
		const V3 d = unturn({ vx, -vy * s_eye.s - s_eye.c, vy * s_eye.c - s_eye.s });
		const float gz = town ? k & 4 ? 260.f : 0.f : s_cam.tz + (k & 4 ? 200.f : -40.f);
		seen[k] = s_eye.e + d * std::clamp(d.z < -1e-3f ? (gz - s_eye.e.z) / d.z : s_shadow_far, 0.f, s_shadow_far) - mid;
		least = std::min(least, dot(seen[k], sunw)), most = std::max(most, dot(seen[k], sunw));
	}
	// What stands is upright on the screen wherever it is. Parallel rays would throw all its shadows toward one point of the
	// picture; these meet in the camera's plane, so shadows fall the same way everywhere. Toward the sun from p, in view space:
	// rays.xyz + rays.w p; in the middle that is the sun's own direction. (A town is a space of its own: parallel.)
	const float meet = town ? 0 : std::clamp(-sun.z / s_cam.dist, .7f / least, .7f / most);
	const float rays[4] = { sun.x, sun.y, sun.z + meet * s_cam.dist, -meet };
	if (s_shadow_ok) {
		float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
		for (const V3& p : seen) {
			const float w = 1 - meet * dot(p, sunw), a = dot(p, lr) / w, b_ = dot(p, lu) / w;
			a0 = std::min(a0, a), a1 = std::max(a1, a), b0 = std::min(b0, b_), b1 = std::max(b1, b_);
		}
		const int size = h.shadows >= 2 ? 4096 : 2048;
		const float ea = (a1 - a0) / size, eb = (b1 - b0) / size, ma = dot(mid, lr), mb = dot(mid, lu); // whole texels, or shadows crawl as the view scrolls
		a0 = floorf((a0 + ma) / ea) * ea - ma, a1 = a0 + ea * size, b0 = floorf((b0 + mb) / eb) * eb - mb, b1 = b0 + eb * size;
		const V3 vr = unturn({ 1, 0, 0 }), vu = unturn({ 0, -s_eye.s, s_eye.c }), vf = unturn({ 0, -s_eye.c, -s_eye.s }); // from view space: w = eye + x r + y u + z f
		const V3 W = sunw * -meet;
		const V3 rows[4] = { lr * (2 / (a1 - a0)) + W * (-(a0 + a1) / (a1 - a0)), lu * (2 / (b1 - b0)) + W * (-(b0 + b1) / (b1 - b0)), lf * (1 / 6000.f) + W * .5f, W };
		const float at[4] = { -(a0 + a1) / (a1 - a0), -(b0 + b1) / (b1 - b0), .5f, 1 }; // in the middle
		for (int i = 0; i < 4; i++) {
			const V3& r = rows[i];
			s_lworld[i] = r.x, s_lworld[4 + i] = r.y, s_lworld[8 + i] = r.z, s_lworld[12 + i] = at[i] - dot(r, mid);
			s_lview[i] = dot(r, vr), s_lview[4 + i] = dot(r, vu), s_lview[8 + i] = dot(r, vf), s_lview[12 + i] = at[i] + dot(r, s_eye.e - mid);
		}

		target(t_shadow, size, size, {}, GL_DEPTH_COMPONENT32F);
		bind_target(t_shadow);
		glDepthMask(GL_TRUE), glEnable(GL_DEPTH_TEST), glDepthFunc(GL_LESS), glDisable(GL_CULL_FACE), glDisable(GL_BLEND);
		float one = 1;
		glClearBufferfv(GL_DEPTH, 0, &one);
		glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(1.5f, 3.f);
		glBindVertexArray(s_vao);
		if (town) for (int what : { TOWN_GROUND_SHADOW, TOWN_PARTS_SHADOW }) {
			const GLuint p = town_program(what);
			scene_uniforms(p, size, size, 0, 0, time);
			glUniformMatrix4fv(L(p, "u_lmat"), 1, GL_FALSE, s_lworld);
			town_draw(b, what, tl, now);
		} else {
		scene_uniforms(p_gshadow, size, size, 0, 0, time);
		glUniformMatrix4fv(L(p_gshadow, "u_lmat"), 1, GL_FALSE, s_lworld);
		glUniform4f(L(p_gshadow, "u_grid"), gx0, gy0, step, 0);
		glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (gcx + 1), gcy);
		scene_uniforms(p_cshadow, size, size, 0, 0, time);
		creature::bind();
		glUniformMatrix4fv(L(p_cshadow, "u_lmat"), 1, GL_FALSE, s_lworld);
		glUniform1i(L(p_cshadow, "u_base"), nd);
		glBindTextureUnit(8, t_atlas), glBindTextureUnit(9, t_shape);
		for (int m = 2; m < 4 && nc > 0; m++) glUniform1i(L(p_cshadow, "u_mode"), m), glDrawArraysInstanced(GL_TRIANGLES, 0, 864, nc);
		}
		if (fight || town) {
			const GLuint p = nature_program(true);
			scene_uniforms(p, size, size, 0, 0, time);
			glUniformMatrix4fv(L(p, "u_lmat"), 1, GL_FALSE, s_lworld);
			nature_draw(*b.map, fight ? fight->siege : Siege(), night);
		}
		glDisable(GL_POLYGON_OFFSET_FILL);
	}

	prof("shadow map");
	// ---- the scene
	if (t_scene.w != sw || t_scene.h != sh) glDeleteFramebuffers(1, &s_nodepth_fbo), glCreateFramebuffers(1, &s_nodepth_fbo); // (it would keep the old textures alive)
	target(t_scene, sw, sh, { GL_RGBA8, GL_RGBA8, GL_RGBA16F, GL_RGBA16F, GL_RG32F, GL_RG16F, GL_R32F }, GL_DEPTH_COMPONENT32F); // (none of 16 bytes: at 4K the game often has no 127 MB left in one piece)
	bind_target(t_scene);
	clear_target(t_scene, 0);
	float zero = 0;
	glClearBufferfv(GL_DEPTH, 0, &zero);
	glDisable(GL_CULL_FACE), glDisable(GL_BLEND), glEnable(GL_DEPTH_TEST), glDepthFunc(GL_GREATER), glDepthMask(GL_TRUE);
	bool sea = false;
	static std::vector<Inst> wet;
	if (town) { // the painting's layers, then its buildings in the game's order over each other, then what stands before it
		fft_waves_update(now, 1.f);
		auto pass = [&](int what) {
			const GLuint p = town_program(what);
			scene_uniforms(p, sw, sh, jx, jy, time);
			glUniform4f(L(p, "u_lev"), 0, 0, 0, h.detail);
			town_draw(b, what, tl, now);
		};
		glBindVertexArray(s_vao);
		glEnable(GL_BLEND), glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		pass(TOWN_SKY), pass(TOWN_GROUND);
		prof("town's ground");
		glDepthFunc(GL_ALWAYS);
		pass(TOWN_PARTS);
		glDepthFunc(GL_GREATER), glDisable(GL_BLEND);
		prof("town's buildings");
		scene_uniforms(nature_program(false), sw, sh, jx, jy, time);
		nature_draw(*b.map, Siege(), night);
		glDisable(GL_DEPTH_TEST);
		target(t_mirror, std::max(1, sw / 2), std::max(1, sh / 2), { GL_RGBA16F });
		clear_target(t_mirror, 0);
		bind_target(t_mirror);
		glBindVertexArray(s_vao);
		if (h.mirror > 0) {
			glEnable(GL_BLEND), glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			pass(TOWN_MIRROR);
			glDisable(GL_BLEND);
		}
		sea = true;
	} else {
	if (fight) { // (first: the ground behind it costs nothing then)
		scene_uniforms(nature_program(false), sw, sh, jx, jy, time);
		nature_draw(*b.map, fight ? fight->siege : Siege(), night);
		glBindVertexArray(s_vao);
	}
	prof("nature");
	glBindVertexArray(s_vao);
	scene_uniforms(p_ground, sw, sh, jx, jy, time);
	glUniform4f(L(p_ground, "u_grid"), gx0, gy0, step, 0);
	glBindTextureUnit(12, s_comp.tags);
	glUniform4fv(L(p_ground, "u_rock"), 1, b.map->rock);
	static const float DOWN[4] = { 8, 16, 32, 64 }, SUNWARD[4] = { 4, 7, 12, 20 };
	const int gq = std::clamp(h.ground_quality, 0, 3);
	const Relief r = relief_of(b);
	auto relief = [&](GLuint p, bool on) {
		glUniform4f(L(p, "u_rel"), r.depth, r.light, r.shadow, r.hollows);
		glUniform4f(L(p, "u_relq"), DOWN[gq], SUNWARD[gq], (float)std::max(s_comp.up, 1), on && r.on && s_comp.high);
		glUniform3f(L(p, "u_sunw"), sunw.x, sunw.y, sunw.z);
		glBindTextureUnit(5, s_comp.high);
	};
	relief(p_ground, true);
	glUniform4f(L(p_ground, "u_fight"), (float)b.map->ox, (float)b.map->oy, h.battle_hexes, !fight ? 0.f : b.map->special == 6 ? 2.f : 1.f);
	if (fight) {
		static float s[187][4];
		for (int i = 0; i < 187; i++) for (int k = 0; k < 4; k++) {
			const int m = fight->hex[i];
			const float far_ = m & 8 ? 1.f : m & 16 ? .4f : 0.f; // of the creature under the mouse; weaker: only if nobody stood in the way
			const float to = k == 3 ? (float)fight->grid : k < 2 ? (float)(m >> k & 1) : m & 4 ? 1.f : m & 32 ? -far_ : far_;
			s[i][k] = s_prev_valid ? s[i][k] + (to - s[i][k]) * (1 - expf(-dt * (to > s[i][k] ? 16 : 9))) : to;
		}
		glTextureSubImage2D(t_hexes, 0, 0, 0, 17, 11, GL_RGBA, GL_FLOAT, s);
		glBindTextureUnit(4, t_hexes);
	}
	glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (gcx + 1), gcy);
	prof("ground");
	if (fight && h.battle_grass > 0) {
		static const float MUCH[12] = { .30f, .03f, 1, 0, .7f, .4f, 0, 0, 0, 0, 1, .12f }; // by T_..
		const int sp = b.map->special;
		const int red = b.map->avg & 255, green = b.map->avg >> 8 & 255, blue = b.map->avg >> 16 & 255;
		const float much = (sp == 5 || sp == 3 ? .8f : sp >= 0 && sp != 6 ? 0.f : MUCH[std::clamp(b.map->ground, 0, 11)]) * (b.map->siege ? .5f : !b.map->back.empty() && green < std::max(red, blue) * 1.03f ? 0.f : 1.f); // (none in a mod's halls)
		if (much > 0) {
			scene_uniforms(p_grass, sw, sh, jx, jy, time);
			glUniform4f(L(p_grass, "u_grid"), b.map->ox - 520.f, b.map->oy - 420.f, 7, 262);
			glUniform4f(L(p_grass, "u_field"), (float)b.map->ox, (float)b.map->oy, h.battle_grass, much);
			glDrawArraysInstanced(GL_TRIANGLES, 0, 9, 262 * 170);
		}
	}

	prof("grass");
	// from here on: over what is there, in order
	for (int i = 0; i < t_scene.n; i++) glNamedFramebufferTexture(s_nodepth_fbo, GL_COLOR_ATTACHMENT0 + i, t_scene.tex[i], 0);
	GLenum bufs[8];
	for (int i = 0; i < 8; i++) bufs[i] = GL_COLOR_ATTACHMENT0 + i;
	glNamedFramebufferDrawBuffers(s_nodepth_fbo, t_scene.n, bufs);
	glNamedFramebufferTexture(s_nodepth_fbo, GL_DEPTH_ATTACHMENT, fight ? t_scene.depth : 0, 0); // (a battle's things can be behind a tree)
	glBindFramebuffer(GL_FRAMEBUFFER, s_nodepth_fbo);
	glDepthMask(GL_FALSE);
	if (!fight) glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND), glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	for (int y = b.wy * 8; y < (b.wy + b.wm) * 8 && y < land.sh && !sea; y += 2)
		for (int x = b.wx * 8; x < (b.wx + b.wn) * 8 && x < land.sw; x += 2) if (land.shore[(size_t)y * land.sw + x] > 0) { sea = true; break; }
	if (sea) {
		const float broad = std::clamp(h.water_scale, .25f, 8.f);
		static double tide; // broader waves roll slower; a clock of its own, or they would jump when the setting changes
		tide += dt / sqrtf(broad);
		fft_waves_update(tide, 1.f);
		scene_uniforms(p_sea, sw, sh, jx, jy, time);
		glUniform4f(L(p_sea, "u_quad"), gx0, gy0, gx0 + gcx * step, gy0 + gcy * step);
		glUniform4f(L(p_sea, "u_sea"), h.wave_height * (under ? .4f : 1.f), h.foam * (under ? .5f : 1.f), h.water_clarity, std::min(power, 1.5f));
		glUniform2f(L(p_sea, "u_tide"), 1 / broad, (float)fmod(tide, 3600.0));
		glUniform3f(L(p_sea, "u_deep"), .020f, .135f, .240f), glUniform3f(L(p_sea, "u_shallow"), .07f, .29f, .36f);
		glUniform3f(L(p_sea, "u_sunw"), sunw.x, sunw.y, sunw.z);
		fft_waves_bind(p_sea, 9);
		glBindVertexArray(s_vao);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
	prof("sea");
	scene_uniforms(p_card, sw, sh, jx, jy, time);
	creature::bind();
	glUniform1f(L(p_card, "u_nearer"), fight ? 10.f : 0.f);
	relief(p_card, !fight && !town);
	glUniform4f(L(p_card, "u_cardp"), night, h.relief, h.contact, h.lights > 0 ? 1.f : 0.f);
	glBindTextureUnit(8, t_atlas), glBindTextureUnit(9, t_shape), glBindTextureUnit(12, t_tags);
	glBindVertexArray(s_vao);
	auto cards = [&](int mode, int base, int n, int verts) {
		glUniform1i(L(p_card, "u_mode"), mode), glUniform1i(L(p_card, "u_base"), base);
		if (n > 0) glDrawArraysInstanced(GL_TRIANGLES, 0, verts, n);
	};
	cards(0, 0, nd, 864);
	if (h.contact > 0) cards(4, nd, nc, 6);
	if (fight && fight->siege.town >= 0) { // who stands behind a wall shows through it
		glDepthFunc(GL_LESS), glDepthMask(GL_FALSE), glUniform1f(L(p_card, "u_nearer"), 30.f);
		cards(5, nd, nc, 864);
		glDepthFunc(GL_GREATER), glDepthMask(GL_TRUE), glUniform1f(L(p_card, "u_nearer"), 10.f);
	}
	cards(1, nd, nc, 864);
	cards(0, nd + nc, np, 864);
	// what stands at the water or on it, upside down: for the lighting of the water
	wet.clear();
	if (sea && h.mirror > 0 && !b.map->deck) for (int i = 0; i < nd + nc; i++) {
		const Inst& s = in[i];
		if (b.spr[i].fx & FX_SOFT || s.c[3] < 0 || (i < nd && b.spr[i].type != 147 && b.spr[i].type != 161)) continue; // (of what lies flat: reefs)
		bool near_ = false;
		for (int k = 0; k < 15 && !near_; k++) {
			const int x = (int)(s.a[0] + s.a[2] + s.b[0] * (k % 3) / 2) / 4, y = (int)(s.e[1] + s.b[1] * (k / 3 - .5f) / 3) / 4;
			near_ = x >= 0 && y >= 0 && x < land.sw && y < land.sh && land.shore[(size_t)y * land.sw + x] > -2;
		}
		if (near_) wet.push_back(s);
	}
	glDisable(GL_DEPTH_TEST);
	target(t_mirror, std::max(1, sw / 2), std::max(1, sh / 2), { GL_RGBA16F });
	clear_target(t_mirror, 0);
	if (!wet.empty()) {
		glNamedBufferData(s_inst_wet, wet.size() * sizeof(Inst), wet.data(), GL_STREAM_DRAW);
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s_inst_wet);
		bind_target(t_mirror);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		cards(6, 0, (int)wet.size(), 864);
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s_inst);
	}
	glDisable(GL_BLEND);
	}
	s_drawn.swap(drawn);

	prof("cards");
	// ---- lighting (as poptb-hd)
	const GLuint depth = t_scene.tex[4], normal = t_scene.tex[2];
	V3 skyh = under ? V3{ .10f, .12f, .17f } : V3{ .62f + .22f * warm, .70f - .08f * warm, .76f - .22f * warm }, skyz = under ? V3{ .05f, .06f, .09f } : V3{ .26f + .10f * warm, .44f - .06f * warm, .66f - .10f * warm };
	const float dim = std::max(all, .05f);
	if (town) memcpy(&skyh, b.map->sky[1], 12), memcpy(&skyz, b.map->sky[0], 12);
	skyh = skyh * dim, skyz = skyz * dim;

	// the helper: depth and motion at the render size, the ray tracer's inputs at its own
	const int fw = std::max(8, (int)(sw * std::clamp(h.rt_scale, .25f, 1.f))), fh = std::max(8, (int)(sh * std::clamp(h.rt_scale, .25f, 1.f)));
	const bool helper = (h.rt || h.dlss) && rt_ready(sw, sh, ow, oh, fw, fh);
	if (helper) {
		target(t_guide, sw, sh, { GL_R32F, GL_RG16F });
		bind_target(t_guide);
		set_common(p_guide, sw, sh, sw, sh);
		tex(p_guide, 0, "u_depth", depth), tex(p_guide, 3, "u_motion", t_scene.tex[5]);
		reprojection(p_guide, jx, jy);
		glUniform4f(L(p_guide, "u_cur"), 0, 0, reproj_ok ? 1.f : 0.f, 0);
		fs_pass();
	}
	prof("guides");
	GLuint traced[3] = {};
	bool rt = helper && h.rt && rt_traces();
	if (rt) {
		target(t_fx, fw, fh, { GL_RGBA32F, GL_RGBA8 });
		bind_target(t_fx);
		set_common(p_fxg, sw, sh, fw, fh);
		tex(p_fxg, 0, "u_normal", normal), tex(p_fxg, 1, "u_albedo", t_scene.tex[1]), tex(p_fxg, 2, "u_depth", depth), tex(p_fxg, 3, "u_more", t_scene.tex[6]);
		fs_pass();
		H3rtTrace tr = {};
		tr.proj[0] = sw / 2.f - .5f, tr.proj[1] = sh / 2.f - .5f, tr.proj[2] = tr.proj[3] = s_eye.f;
		tr.game[0] = tr.render[0] = (float)sw, tr.game[1] = tr.render[1] = (float)sh;
		tr.sun[0] = sun.x, tr.sun[1] = sun.y, tr.sun[2] = sun.z, tr.sun[3] = power, memcpy(tr.rays, rays, sizeof rays);
		tr.sun_color[0] = sunc.x, tr.sun_color[1] = sunc.y, tr.sun_color[2] = sunc.z, tr.sun_color[3] = .02f * std::max(h.shadow_softness, 0.f);
		tr.effects = (h.rt_shadows && h.sun > 0 ? 1 : 0) | (h.rt_ao && h.ao > 0 ? 2 : 0) | (h.rt_gi > 0 ? 4 : 0) | (h.rt_reflections > 0 ? 8 : 0);
		tr.ao_radius = h.rt_ao_radius, tr.gi_reach = 260, tr.refl_length = 1200;
		tr.shadow_rays = 1, tr.ao_rays = tr.gi_rays = std::clamp(h.rt_rays, 1, 8);
		tr.temporal = .12f;
		const V3 upv = dir_view({ 0, 0, 1 });
		tr.up[0] = upv.x, tr.up[1] = upv.y, tr.up[2] = upv.z;
		
		memcpy(tr.sky_horizon, &skyh, 12), memcpy(tr.sky_zenith, &skyz, 12), tr.sky_zenith[3] = std::min(all, 1.f);
	prof("rt inputs");
		town ? build_rt_town(b, tr) : build_rt_scene(b, in, tr);
	prof("rt scene");
		rt = tr.world_tris && rt_trace(t_guide.fbo, t_fx.fbo, tr, !reproj_ok, traced);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	memcpy(s_traced, traced, sizeof traced);

	prof("rt trace");
	const int aw = std::max(1, sw / 2), ah = std::max(1, sh / 2);
	target(t_ao, aw, ah, { GL_R8 }), target(t_ao2, aw, ah, { GL_R8 });
	if (h.ao > 0) {
		bind_target(t_ao);
		set_common(p_ao, sw, sh, aw, ah);
		tex(p_ao, 0, "u_depth", depth), tex(p_ao, 1, "u_normal", normal);
		glUniform4f(L(p_ao, "u_ao"), h.ao_radius, 1.f, (float)(fno % 64), 0);
		fs_pass();
		for (int pass = 0; pass < 2; pass++) {
			bind_target(pass ? t_ao : t_ao2);
			set_common(p_blur, sw, sh, aw, ah);
			tex(p_blur, 0, "u_src", pass ? t_ao2.tex[0] : t_ao.tex[0]), tex(p_blur, 1, "u_depth", depth);
			glUniform2f(L(p_blur, "u_dir"), pass ? 0.f : 1.f / aw, pass ? 1.f / ah : 0.f);
			fs_pass();
		}
	} else clear_target(t_ao, 1);

	prof("ao");
	// the smoke over what isn't explored
	const int nl = (int)s_lights.size();
	auto lights_to = [&](GLuint p) {
		glUniform1i(L(p, "u_nlights"), nl);
		if (!nl) return;
		float lp[48 * 4], lc[48 * 4];
		for (int i = 0; i < nl; i++) {
			const Light& l = s_lights[i];
			lp[i * 4] = l.p.x, lp[i * 4 + 1] = l.p.y, lp[i * 4 + 2] = l.p.z, lp[i * 4 + 3] = l.r;
			lc[i * 4] = l.c.x, lc[i * 4 + 1] = l.c.y, lc[i * 4 + 2] = l.c.z, lc[i * 4 + 3] = 0;
		}
		glUniform4fv(L(p, "u_lpos"), nl, lp), glUniform4fv(L(p, "u_lcol"), nl, lc);
	};
	static double drift;
	drift = fmod(drift + dt * std::max(h.cloud_speed, 0.f), 36000.);
	const int part = 3, mw = std::max(1, sw / part), mh = std::max(1, sh / part);
	const float shx = h.taa || dlss ? halton(fno % 16 + 1, 2) - .5f : 0, shy = h.taa || dlss ? halton(fno % 16 + 1, 3) - .5f : 0; // (over several pictures, all of its detail)
	target(t_smoke, mw, mh, { GL_RGBA16F });
	bind_target(t_smoke);
	if (town || h.fog_smoke != 1 && clouds.empty() || fight && std::all_of(b.fog.begin(), b.fog.end(), [](uint8_t v) { return !v; })) { float none[4] = { 0, 0, 0, 1 }; glClearNamedFramebufferfv(t_smoke.fbo, GL_COLOR, 0, none); }
	else {
	set_common(p_smoke, sw, sh, mw, mh);
	glUniform3f(L(p_smoke, "u_part"), shx, shy, (float)part);
	tex(p_smoke, 0, "u_depth", depth), tex(p_smoke, 1, "u_fog", t_fogs.tex[0]), tex(p_smoke, 2, "u_noise", t_noise), tex(p_smoke, 3, "u_vol", t_vol);
	glUniform4f(L(p_smoke, "u_cloud"), h.fog_smoke == 1 ? h.cloud_height : h.fog_smoke == 2 && !fight && !town ? -2.f : -1.f, h.cloud_light, (float)drift, (float)(fno % 64));
	glUniform4f(L(p_smoke, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, s_eye.y), glUniform4f(L(p_smoke, "u_pitch"), s_eye.s, s_eye.c, (float)s_mapw, (float)s_maph);
	glUniform4f(L(p_smoke, "u_sunw"), sunw.x, sunw.y, sunw.z, power), glUniform3f(L(p_smoke, "u_sunc"), sunc.x, sunc.y, sunc.z), glUniform3f(L(p_smoke, "u_ambient"), ambient.x, ambient.y, ambient.z);
	glUniform1f(L(p_smoke, "u_all"), all), glUniform1f(L(p_smoke, "u_flat"), thing_height() / s_eye.c), glUniform1f(L(p_smoke, "u_time"), time);
	lights_to(p_smoke);
	static double rise;
	rise = fmod(rise + dt * std::max(h.volcano_speed, 0.f), 36000.);
	std::sort(clouds.begin(), clouds.end(), [](const Cloud& x, const Cloud& y) { return x.d < y.d; });
	if (clouds.size() > MAX_VENTS) clouds.resize(MAX_VENTS);
	float vp[MAX_VENTS * 4], vs[MAX_VENTS * 4];
	for (size_t i = 0; i < clouds.size(); i++) {
		const Cloud& c = clouds[i];
		const float q[] = { c.p.x, c.p.y, c.p.z, c.k }, r[] = { c.v->h * h.volcano_height, c.v->r0, std::max(c.v->r1 * h.volcano_width, c.v->r0), c.v->thick * h.volcano };
		memcpy(vp + i * 4, q, 16), memcpy(vs + i * 4, r, 16);
	}
	glUniform1i(L(p_smoke, "u_nvents"), (int)clouds.size());
	if (!clouds.empty()) glUniform4fv(L(p_smoke, "u_vent"), (int)clouds.size(), vp), glUniform4fv(L(p_smoke, "u_vsize"), (int)clouds.size(), vs);
	glUniform4f(L(p_smoke, "u_puff"), h.volcano_puffs, (float)rise, h.volcano_wind, h.lights > 0 ? h.volcano_glow : 0);
	fs_pass();
	}

	prof("smoke");
	target(t_hdr, sw, sh, { GL_RGBA16F });
	bind_target(t_hdr);
	set_common(p_light, sw, sh, sw, sh);
	tex(p_light, 0, "u_color", t_scene.tex[0]), tex(p_light, 1, "u_albedo", t_scene.tex[1]), tex(p_light, 2, "u_normal", normal);
	tex(p_light, 3, "u_depth", depth), tex(p_light, 4, "u_aotex", t_ao.tex[0]), tex(p_light, 5, "u_shadow", s_shadow_ok ? t_shadow.depth : 0);
	glBindSampler(5, s_shadow_sampler);
	glUniformMatrix4fv(L(p_light, "u_lmat"), 1, GL_FALSE, s_lview), glUniform4fv(L(p_light, "u_rays"), 1, rays);
	glUniform4f(L(p_light, "u_sun"), sun.x, sun.y, sun.z, power), glUniform3f(L(p_light, "u_sunc"), sunc.x, sunc.y, sunc.z), glUniform3f(L(p_light, "u_ambient"), ambient.x, ambient.y, ambient.z);
	glUniform4f(L(p_light, "u_shadowp"), s_shadow_ok ? h.shadow_strength * (!town ? 1.f : dark_town(town->type) ? .36f : .72f) : 0.f, 1.5f * h.shadow_softness, town ? 2100.f : s_shadow_far * .85f, town ? 3300.f : s_shadow_far); // (a town's hills in the distance have their painted ones)
	glUniform1f(L(p_light, "u_smap"), s_shadow_ok);
	tex(p_light, 6, "u_rtsun", traced[0]), tex(p_light, 7, "u_rtgi", traced[1]), tex(p_light, 8, "u_rtrefl", traced[2]), tex(p_light, 9, "u_fog", t_fogs.tex[0]), tex(p_light, 10, "u_noise", t_noise);
	glUniform1f(L(p_light, "u_dusk"), dusk);
	glUniform4f(L(p_light, "u_day"), day_, sky, all, share), tex(p_light, 11, "u_emit", t_scene.tex[3]), tex(p_light, 12, "u_smoke", t_smoke.tex[0]), glUniform3f(L(p_light, "u_part"), shx, shy, (float)part);
	glUniform4f(L(p_light, "u_rt"), rt && h.rt_shadows && h.sun > 0, rt && h.rt_ao && h.ao > 0, rt ? h.rt_gi : 0.f, rt ? h.rt_reflections : 0.f);
	glUniform4f(L(p_light, "u_light"), h.ao, h.lights, (float)(fno % 64), (float)h.debug);
	const float *q0 = b.map->sky[0], *q1 = b.map->sky[1];
	const V3 sk0 = { q0[0], q0[1], q0[2] }, sk1 = { q1[0], q1[1], q1[2] };
	glUniform4f(L(p_light, "u_sky0"), sk0.x, sk0.y, sk0.z, town ? 2.f : fight ? 1.f : 0.f), glUniform4f(L(p_light, "u_sky1"), sk1.x, sk1.y, sk1.z, under ? 1.f : 0.f);
	glUniform4f(L(p_light, "u_sunw"), sunw.x, sunw.y, sunw.z, power);
	glUniform4f(L(p_light, "u_haze"), town ? .16f * h.haze : fight ? .9f : under ? 0.f : h.haze, s_cam.dist * (town ? 1.3f : fight ? 1.25f : 1.05f), 1.f / (town ? 6000.f : fight ? 1500.f : 2200.f), !fight ? (town || under ? 0.f : h.map_mist) : b.map->special == 4 ? 1.f : b.map->special == 9 ? .8f : b.map->special == 2 ? .4f : b.map->ground == T_SWAMP ? .45f : 0.f);
	glUniform4f(L(p_light, "u_water"), 1, under ? .3f : 1.f, 1, wet.empty() && !town ? 0.f : h.mirror), tex(p_light, 13, "u_mirror", t_mirror.tex[0]), tex(p_light, 14, "u_more", t_scene.tex[6]);
	const V3 up = dir_view({ 0, 0, 1 });
	glUniform3f(L(p_light, "u_up"), up.x, up.y, up.z);
	glUniform3f(L(p_light, "u_skyh"), skyh.x, skyh.y, skyh.z), glUniform3f(L(p_light, "u_skyz"), skyz.x, skyz.y, skyz.z), glUniform3f(L(p_light, "u_tint"), .10f, .34f, .42f);
	if (fight || town) glUniform3f(L(p_light, "u_hazecol"), sk1.x, sk1.y, sk1.z);
	else glUniform3f(L(p_light, "u_hazecol"), .60f + .22f * warm, .68f - .04f * warm, .74f - .18f * warm);
	glUniform4f(L(p_light, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, s_eye.y);
	glUniform4f(L(p_light, "u_pitch"), s_eye.s, s_eye.c, (float)s_mapw, (float)s_maph);
	glUniform1i(L(p_light, "u_border"), h.map_border);
	glUniform4f(L(p_light, "u_stars"), h.star_density, h.star_brightness, h.star_twinkle, h.star_motion);
	glUniform4f(L(p_light, "u_cloud"), h.fog_smoke == 1 ? h.cloud_height : h.fog_smoke == 2 && !fight && !town ? -2.f : -1.f, h.cloud_light, time, thing_height() / s_eye.c);
	lights_to(p_light);
	fs_pass();
	glBindSampler(5, 0);

	prof("light");
	if (town && !h.debug) {
		bind_target(t_hdr);
		glBindVertexArray(s_vao);
		glEnable(GL_BLEND), glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		scene_uniforms(town_program(TOWN_AIR), sw, sh, jx, jy, time);
		town_life(b, depth, tl, time);
		glDisable(GL_BLEND);
		prof("air");
	}
	GLuint lit = t_hdr.tex[0];
	if (h.dof > 0 && !h.debug) { // focus on the middle of the view, blur at half resolution, mixed over the sharp picture
		static double last;
		const float dt = (float)std::clamp(now - last, 0.0, .5);
		last = now;
		const int fc = s_focus ^ 1;
		target(t_focus[0], 1, 1, { GL_R32F }), target(t_focus[1], 1, 1, { GL_R32F });
		bind_target(t_focus[fc]);
		set_common(p_focus, sw, sh, 1, 1);
		tex(p_focus, 0, "u_depth", depth), tex(p_focus, 1, "u_emit", t_scene.tex[3]), tex(p_focus, 2, "u_prev", t_focus[s_focus].tex[0]);
		glUniform2f(L(p_focus, "u_ease"), 1 - expf(-dt / .3f), s_focus_valid);
		if (town) { const float z[4] = { 1115 }; glClearBufferfv(GL_COLOR, 0, z); } else fs_pass();
		s_focus = fc, s_focus_valid = true;
		target(t_dofh, aw, ah, { GL_RGBA16F });
		bind_target(t_dofh);
		set_common(p_dof, sw, sh, aw, ah);
		tex(p_dof, 0, "u_src", lit), tex(p_dof, 1, "u_depth", depth), tex(p_dof, 2, "u_emit", t_scene.tex[3]), tex(p_dof, 3, "u_focus", t_focus[fc].tex[0]);
		const float far_ = 6.f * h.dof * ah / 1080.f;
		glUniform4f(L(p_dof, "u_dof"), far_, std::min(3.f * far_, 32.f), std::max(.5f * std::max(1.f, ah / 540.f), std::min(9.f * far_ * far_, 1024.f) / 160), 0); // (at most 80 looks)
		const float field = 285 * cosf(s_cam.pitch); // a battle is sharp all over, the map in the middle
		if (town) glUniform2f(L(p_dof, "u_sharp"), .5f, .85f);
		else if (fight) glUniform2f(L(p_dof, "u_sharp"), field / std::max(s_cam.dist - field, field), field / (s_cam.dist + field));
		else glUniform2f(L(p_dof, "u_sharp"), .13f, .13f);
		fs_pass();
		target(t_dof, sw, sh, { GL_RGBA16F });
		bind_target(t_dof);
		set_common(p_dofmix, sw, sh, sw, sh);
		tex(p_dofmix, 0, "u_src", lit), tex(p_dofmix, 1, "u_blur", t_dofh.tex[0]), tex(p_dofmix, 2, "u_emit", t_scene.tex[3]);
		fs_pass();
		lit = t_dof.tex[0];
	} else s_focus_valid = false;

	prof("dof");
	target(t_shaft, aw, ah, { GL_RGBA16F });
	const bool shafts = h.shafts > 0 && !under && s_shadow_ok && !h.debug;
	if (shafts) {
		bind_target(t_shaft);
		set_common(p_shaft, sw, sh, aw, ah);
		tex(p_shaft, 0, "u_depth", depth), tex(p_shaft, 1, "u_shadow", t_shadow.depth), tex(p_shaft, 2, "u_lit", t_hdr.tex[0]), glUniform1f(L(p_shaft, "u_keep"), h.fog_smoke == 1 || fight || town);
		glBindSampler(1, s_shadow_sampler);
		glUniformMatrix4fv(L(p_shaft, "u_lmat"), 1, GL_FALSE, s_lview);
		glUniform4f(L(p_shaft, "u_sun"), sun.x, sun.y, sun.z, h.shafts);
		glUniform3f(L(p_shaft, "u_down"), s_eye.s, s_eye.c, town ? 0.f : s_eye.e.z), glUniform4f(L(p_shaft, "u_march"), s_shadow_far, (float)(fno % 64), s_cam.dist * .5f, 0);
		fs_pass();
		glBindSampler(1, 0);
		target(t_blur, aw, ah, { GL_RGBA16F });
		for (int pass = 0; pass < 2; pass++) {
			bind_target(pass ? t_shaft : t_blur);
			set_common(p_blur, sw, sh, aw, ah);
			tex(p_blur, 0, "u_src", pass ? t_blur.tex[0] : t_shaft.tex[0]), tex(p_blur, 1, "u_depth", depth);
			glUniform2f(L(p_blur, "u_dir"), pass ? 0.f : 1.f / aw, pass ? 1.f / ah : 0.f);
			fs_pass();
		}
	} else clear_target(t_shaft, 0);

	prof("shafts");
	for (int i = 0, bw = sw, bh = sh; i < 6; i++) bw = std::max(1, bw / 2), bh = std::max(1, bh / 2), target(t_bloom[i], bw, bh, { GL_RGBA16F });
	const bool bloom = h.bloom > 0 && !h.debug;
	if (bloom) {
		for (int i = 0; i < 6; i++) {
			bind_target(t_bloom[i]);
			set_common(p_down, sw, sh, t_bloom[i].w, t_bloom[i].h);
			tex(p_down, 0, "u_src", i ? t_bloom[i - 1].tex[0] : lit), tex(p_down, 1, "u_emit", t_scene.tex[3]);
			glUniform1i(L(p_down, "u_first"), i == 0), glUniform1f(L(p_down, "u_threshold"), .85f);
			glUniform2f(L(p_down, "u_texel"), 1.f / (i ? t_bloom[i - 1].w : sw), 1.f / (i ? t_bloom[i - 1].h : sh));
			fs_pass();
		}
		glEnable(GL_BLEND), glBlendFunc(GL_ONE, GL_ONE);
		for (int i = 5; i > 0; i--) {
			bind_target(t_bloom[i - 1]);
			set_common(p_up, sw, sh, t_bloom[i - 1].w, t_bloom[i - 1].h);
			tex(p_up, 0, "u_src", t_bloom[i].tex[0]);
			glUniform2f(L(p_up, "u_texel"), 1.f / t_bloom[i].w, 1.f / t_bloom[i].h);
			fs_pass();
		}
		glDisable(GL_BLEND);
	} else clear_target(t_bloom[0], 0);

	target(t_ldr, sw, sh, { GL_RGBA16F });
	bind_target(t_ldr);
	set_common(p_tone, sw, sh, sw, sh);
	tex(p_tone, 0, "u_src", lit), tex(p_tone, 1, "u_bloom", t_bloom[0].tex[0]), tex(p_tone, 2, "u_shafts", t_shaft.tex[0]);
	glUniform4f(L(p_tone, "u_tone"), h.exposure, h.contrast, h.saturation, bloom ? h.bloom : 0.f);
	const float sk = shafts ? h.shafts * (town ? .10f : .22f) * day_ : 0.f;
	glUniform4f(L(p_tone, "u_shaftp"), sk, sunc.y * sk, sunc.z * sk, 0);
	glUniform1f(L(p_tone, "u_mid"), .5f * std::clamp(all * 1.3f, .08f, 1.f));
	glUniform1f(L(p_tone, "u_raw"), h.debug ? 1.f : 0.f);
	fs_pass();
	GLuint out = t_ldr.tex[0];

	prof("bloom, tone");
	const float nr[9] = { h.nr_strength, h.nr_colour, h.nr_guard, (float)h.nr_style, (float)h.nr_preset, h.nr_intensity, h.nr_structure, h.nr_tone, (float)h.nr_scale };
	bool aa = false;
	if (dlss && helper) {
		target(t_dlss, ow, oh, { GL_RGBA8 });
		aa = rt_present(t_ldr.fbo, t_guide.fbo, t_dlss.fbo, dlss, jpx, -jpy, !reproj_ok, h.dlss5 && dlss == 1, nr, s_cam.fov, dt * 1000);
	}
	const bool neural = aa && h.dlss5 && strstr(rt_status(), "DLSS 5 running");
	s_aa = aa ? dlss == 2 ? "FSR" : neural ? "DLSS 5" : "DLSS" : h.taa ? "TAA" : "none";
	static int history = 0, lastMode = -1;
	static float lastParams[9];
	const bool stabilize = neural && p_nr && h.nr_stability > 0;
	const bool reuse = reproj_ok && !jump && lastMode == h.dlss && !memcmp(lastParams, nr, sizeof nr)
		&& t_nr[history].w == ow && t_nr[history].h == oh;
	lastMode = stabilize ? h.dlss : -1;
	memcpy(lastParams, nr, sizeof nr);
	prof("dlss");
	auto sharpen = [&](int w, int hh) {
		if (h.sharpen <= 0) return;
		target(t_out, w, hh, { GL_RGBA8 });
		bind_target(t_out);
		set_common(p_sharp, w, hh, w, hh);
		tex(p_sharp, 0, "u_src", out), tex(p_sharp, 1, "u_orig", out), tex(p_sharp, 2, "u_depth", depth);
		glUniform1f(L(p_sharp, "u_amount"), h.sharpen), glUniform1f(L(p_sharp, "u_restore"), 0);
		fs_pass();
		out = t_out.tex[0];
	};
	if (aa) {
		s_hist_valid = true; // (the motion vectors need the last camera, not our history)
		out = t_dlss.tex[0];
		if (stabilize) {
			for (auto& target_ : t_nr) target(target_, ow, oh, { GL_RGBA8 });
			bind_target(t_nr[history ^ 1]);
			set_common(p_nr, sw, sh, ow, oh);
			tex(p_nr, 0, "u_src", out), tex(p_nr, 1, "u_hist", t_nr[history].tex[0]);
			tex(p_nr, 2, "u_depth", depth), tex(p_nr, 3, "u_motion", t_scene.tex[5]), tex(p_nr, 4, "u_base", t_ldr.tex[0]);
			reprojection(p_nr, jx, jy);
			glUniform4f(L(p_nr, "u_cur"), !fight && !town ? 1.f : 0.f, 0, reuse ? 1.f : 0.f, h.nr_stability);
			fs_pass();
			history ^= 1;
			out = t_nr[history].tex[0];
		}
		sharpen(ow, oh);
	} else if (h.taa) {
		target(t_hist[0], sw, sh, { GL_RGBA16F }), target(t_hist[1], sw, sh, { GL_RGBA16F });
		const int cur = s_hist ^ 1;
		bind_target(t_hist[cur]);
		set_common(p_taa, sw, sh, sw, sh);
		tex(p_taa, 0, "u_src", out), tex(p_taa, 1, "u_hist", t_hist[s_hist].tex[0]), tex(p_taa, 2, "u_depth", depth), tex(p_taa, 3, "u_motion", t_scene.tex[5]);
		reprojection(p_taa, jx, jy);
		glUniform4f(L(p_taa, "u_cur"), 0, 0, reproj_ok ? 1.f : 0.f, .1f);
		fs_pass();
		s_hist = cur, s_hist_valid = true;
		out = t_hist[cur].tex[0];
		sharpen(sw, sh);
	} else s_hist_valid = h.debug == 0 && h.rt;
	prof("taa, sharpen");
	s_prev = s_eye, s_prev_valid = true;
	glDepthMask(GL_TRUE);
	sprintf_s(s_stats, "no %u: %d,%d %dx%d tiles, level %d, day %d, %d flat, %d standing, %d path, %d lights, zoom %.2f, ground %.0f, sea %d, %dx%d, rt %d, aa %s (%s)", b.no, b.wx, b.wy, b.wn, b.wm, b.z, b.day, nd, nc, np, nl, g_zoom, gr, sea, sw, sh, rt, s_aa, rt_status());
	if (!s_prof.v.empty()) {
		std::string l;
		for (auto& [n, ms] : s_prof.v) l += (l.empty() ? "" : ", ") + std::string(n) + " " + std::to_string(ms).substr(0, 5);
		strncat(s_stats, (" | " + l).c_str(), sizeof s_stats - strlen(s_stats) - 1);
	}
	return out;
}

const Camera& hd_camera() { return s_cam; }
std::string hd_stats() { return s_stats; }
void hd_layers(void (*save)(GLuint, int, int, const char*, int))
{
	save(t_scene.tex[0], t_scene.w, t_scene.h, "colour", 0), save(t_scene.tex[2], t_scene.w, t_scene.h, "normal", 1);
	save(t_scene.tex[4], t_scene.w, t_scene.h, "depth", 2), save(t_ao.tex[0], t_ao.w, t_ao.h, "ao", 0);
	if (s_traced[0]) save(s_traced[0], t_fx.w, t_fx.h, "rtsun", 3), save(s_traced[1], t_fx.w, t_fx.h, "rtgi", 3), save(s_traced[2], t_fx.w, t_fx.h, "rtrefl", 3);
}
