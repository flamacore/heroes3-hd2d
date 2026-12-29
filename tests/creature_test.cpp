// Standalone x86 test. No Heroes III files needed.
#include "creature_motion.h"
#include "scene_shaders.h"
#include "passes.h"
#include <cassert>
#include <cstdarg>

bool g_test = false;
std::string g_dir, g_own;
GLuint gl_program(const char* name, std::initializer_list<std::pair<GLenum, std::string>> stages)
{
	GLuint p = glCreateProgram();
	char error[4096];
	GLint ok;
	for (const auto& stage : stages) {
		GLuint shader = glCreateShader(stage.first);
		const char* text = stage.second.c_str();
		glShaderSource(shader, 1, &text, nullptr);
		glCompileShader(shader);
		glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
		if (!ok) {
			glGetShaderInfoLog(shader, sizeof error, nullptr, error);
			fprintf(stderr, "%s: %s\n", name, error);
			return 0;
		}
		glAttachShader(p, shader);
		glDeleteShader(shader);
	}
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (ok) return p;
	glGetProgramInfoLog(p, sizeof error, nullptr, error);
	fprintf(stderr, "%s: %s\n", name, error);
	return 0;
}

bool gl_has(GLuint t) { GLint w = 0; glGetTextureLevelParameteriv(t, 0, GL_TEXTURE_WIDTH, &w); return w > 0; }
GLuint gl_texture(GLenum kind, GLenum fmt, int w, int h, int n, int levels)
{
	GLuint t;
	glCreateTextures(kind, 1, &t);
	if (kind == GL_TEXTURE_2D_ARRAY) glTextureStorage3D(t, levels, fmt, w, h, n); else glTextureStorage2D(t, levels, fmt, w, h);
	return t;
}

void logf(const char* fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static Spr sample(int frame)
{
	Spr s{};
	s.uid = 0x30000;
	s.creature_def = 123;
	s.frame_count = 6, s.frame = (uint16_t)frame;
	s.u = (uint16_t)(8 + frame * 48), s.v = 8, s.w = s.h = 32;
	s.ax = 16, s.ay = 28, s.y = 32;
	return s;
}

static void timing()
{
	using namespace creature;
	auto a = sample(0), b = sample(1);
	for (int mode : {1, 2, 3}) for (double interval : {.064, .125, .200}) {
		Track tr;
		auto x = a, y = b;
		x.adventure = y.adventure = true;
		tr.advance(x, mode, 1, 1, .01);
		const double t = 1 + interval;
		assert(tr.advance(y, mode, t, t, .01) == 0);
		for (int i = 1; i <= 100; ++i) {
			int step = tr.advance(y, mode, t, t + interval*i/100, .01);
			assert(std::abs(step - tr.steps*i/100.) <= .50001);
		}
	}
	for (int mode = 0; mode < 4; ++mode) {
		Track tr;
		tr.advance(a, mode, 1, 1, .016);
		tr.advance(a, mode, 1.075, 1.075, .016);
		const int n = mode == 0 ? 1 : mode == 1 ? 2 : mode == 2 ? 4 : 5;
		for (int i = 0; i < n; ++i) {
			double t = 1.08 + i * .08 / n;
			assert(tr.advance(b, mode, i ? t : 1.08, t, .016) == i + 1);
			assert(tr.steps == n);
		}
		assert(tr.advance(b, mode, 1.20, 1.20, .016) == n);
	}
	auto steps = [&](Spr next, double stamp = 1.08, double dt = .016) {
		Track tr;
		tr.advance(a, 3, 1, 1, dt);
		tr.advance(next, 3, stamp, stamp, dt);
		return tr.steps;
	};
	assert(steps(b, 1.08, .1) == 1 && steps(b, 1.08, .004) == 8);
	assert(steps(b, 2) == 1 && steps(sample(3)) == 1);
	assert(steps(sample(5)) == 5); // wrap around
	Spr s = b; s.fx = 128; assert(steps(s) == 1);
	s = b; s.group++; assert(steps(s) == 1);
	s = b; s.creature_def++; assert(steps(s) == 1);
	s = b; s.ax += 100; assert(steps(s) == 1);
	s = b; s.creature_def = 0; assert(slot(s) == -1);
	s = b; s.uid = 0x31000; assert(slot(s) == -1);
	s = b; s.x += 4; s.y -= 2; s.oy = 2;
	assert(bounds(a, s).w == 36 && bounds(a, s).h == 36);
	s.fx = 128;
	assert(left(s) == -20 && top(s) == -32);
	puts("Timing, discontinuities and alignment OK");
}

static void context()
{
	HWND window = CreateWindowA("STATIC", "Test", WS_POPUP, 0, 0, 32, 32, nullptr, nullptr, nullptr, nullptr);
	assert(window);
	HDC dc = GetDC(window);
	PIXELFORMATDESCRIPTOR fmt = { sizeof fmt, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
	assert(SetPixelFormat(dc, ChoosePixelFormat(dc, &fmt), &fmt));
	HGLRC tmp = wglCreateContext(dc);
	assert(tmp && wglMakeCurrent(dc, tmp));
	glewExperimental = GL_TRUE;
	assert(glewInit() == GLEW_OK && wglCreateContextAttribsARB);
	int attrs[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 6,
		WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0 };
	HGLRC ctx = wglCreateContextAttribsARB(dc, nullptr, attrs);
	assert(ctx && wglMakeCurrent(dc, ctx));
	wglDeleteContext(tmp);
	assert(glewInit() == GLEW_OK);
	glGetError();
	printf("OpenGL %s on %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
}

static void gpu()
{
	const std::string sc = SCENE, sh = std::string("#version 460 core\n#define SHADOW\n") + (SCENE + 18);
	assert(gl_program("fog", { { GL_VERTEX_SHADER, FS_VS }, { GL_FRAGMENT_SHADER, std::string(COMMON) + LIGHT_FS } }));
	const std::string card = std::string(CARD_ART) + ENLARGE + CARD_FS;
	assert(gl_program("sprites", { { GL_VERTEX_SHADER, sc + CARD_VS }, { GL_FRAGMENT_SHADER, sc + GBUF + card } }));
	assert(gl_program("shadows", { { GL_VERTEX_SHADER, sc + CARD_VS }, { GL_FRAGMENT_SHADER, sh + card } }));
	GLuint atlas;
	glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &atlas);
	glTextureStorage3D(atlas, 1, GL_RGBA8, ATLAS, ATLAS, 1);
	glTextureParameteri(atlas, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTextureParameteri(atlas, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	for (int i = 0; i < 2; ++i) {
		uint32_t image[32][32] = {};
		for (int y = 6; y < 26; ++y) for (int x = 6; x < 20; ++x)
			image[y][x + 4 * i] = 0xff0000ff | ((x * 11 + y * 33) % 256 << 8);
		glTextureSubImage3D(atlas, 0, sample(i).u, 8, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, image);
	}
	auto draw = [&](int mode, Spr s, double time) {
		creature::begin(1, mode, 0, 0, .016f);
		Inst inst{};
		creature::pose(s, inst, time, time, atlas);
		assert(glGetError() == GL_NO_ERROR);
		return inst;
	};
	for (int mode = 0; mode < 4; ++mode) {
		assert(draw(mode, sample(0), 1).c[2] == 0);
		const int n = mode == 0 ? 1 : mode == 1 ? 2 : mode == 2 ? 4 : 5;
		for (int k = 1; k <= n; ++k) {
			const double time = 1.08 + (k - 1) * .08 / n;
			Inst inst = draw(mode, sample(1), time);
			if (k == n) { assert(inst.c[2] == 0); continue; }
			assert(inst.c[2] == -1 && inst.d[3] == 1);
			assert(draw(mode, sample(1), time).d[3] == 0);
			creature::bind();
			GLint poses;
			glGetIntegeri_v(GL_TEXTURE_BINDING_2D_ARRAY, 11, &poses);
			uint32_t out[32][32];
			glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);
			glGetTextureSubImage(poses, 0, 4, 4, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof out, out);
			assert(glGetError() == GL_NO_ERROR);
			double mass = 0, center = 0;
			for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
				double alpha = (out[y][x] >> 24) / 255.0;
				mass += alpha, center += x * alpha;
			}
			printf("mode %d, step %d/%d, center %.2f, area %.2f\n", mode, k, n, center / mass, mass);
			assert(mass > 230 && mass < 330 && fabs(center / mass - (12.5 + 4.0 * k / n)) < .8);
			if (2 * k == n) {
				// A cross-fade would leave two half-opaque edges here.
				assert((out[16][6] >> 24) < 40 && (out[16][9] >> 24) > 215);
				assert((out[16][20] >> 24) > 215 && (out[16][23] >> 24) < 40);
			}
		}
	}
	creature::reset();
	assert(draw(3, sample(0), 1.16).c[2] == 0);
	// Opposite motion at the first and last stack slots. A missing stack loses its history.
	auto pair = [&](int frame, double stamp, bool second) {
		creature::begin(2, 2, 0, 0, .016f);
		Inst first{}, last{};
		creature::pose(sample(frame), first, stamp, stamp, atlas);
		Spr s = sample(1 - frame);
		s.uid += 41 * 8;
		s.fx = 128;
		if (second) creature::pose(s, last, stamp, stamp, atlas);
		return std::make_pair(first.c[2], last.c[2]);
	};
	assert(pair(0, 2, true) == std::make_pair(0.f, 0.f));
	assert(pair(1, 2.08, true) == std::make_pair(-1.f, -42.f));
	assert(pair(1, 2.09, false).first == -1);
	assert(pair(0, 2.16, true) == std::make_pair(-1.f, 0.f));
	assert(draw(0, sample(1), 2.17).c[2] == 0);
	// Animation switches are independent. Changing a map crop preserves its position on the canvas.
	for (int mode = 0; mode <= 3; ++mode) {
		for (int i = 0; i <= 1; ++i) {
			creature::begin(3, 0, mode, 0, .016f);
			Inst a{}, b{};
			Spr s = sample(i);
			const double stamp = 3 + .08*i;
			creature::pose(s, a, stamp, stamp, atlas);
			assert(a.c[2] == 0);
			s.adventure = true;
			s.ox = 5 + i, s.oy = 2;
			b.a[2] = s.ox;
			creature::pose(s, b, stamp, stamp, atlas);
			if (mode && i) {
				assert(b.c[0] == sample(0).u);
				b.a[2] = s.ox;
				creature::pose(s, b, stamp, stamp + .04, atlas);
			}
			assert(b.c[2] == (mode && i ? -1.f : 0.f));
			if (mode && i) assert(b.a[2] == 5 && b.b[0] == 33);
		}
	}
	// A fixed central pillar must remain identical as nearby pixels move.
	for (int type : { 53, 54 }) for (int i = 0; i < 2; ++i) {
		uint32_t patch[32][32] = {};
		for (int y = 4; y < 28; ++y) {
			for (int x = 5; x < 12; ++x) patch[y][x+3*i] = 0xff00ff00;
			patch[y][15] = 0xff0000ff;
		}
		auto s = sample(i);
		glTextureSubImage3D(atlas, 0, s.u, 8, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, patch);
		s.adventure = true;
		s.type = type;
		creature::begin(99 + type, 0, 2, 0, .016f);
		Inst inst{};
		creature::pose(s, inst, 5 + .18*i, 5 + .18*i, atlas);
		if (!i) continue;
		for (int k = 1; k < 4; ++k) {
			creature::pose(s, inst, 5.18, 5.18 + .045*k, atlas);
			assert(inst.c[2] == -1);
			creature::bind();
			GLint poses;
			glGetIntegeri_v(GL_TEXTURE_BINDING_2D_ARRAY, 11, &poses);
			glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);
			glGetTextureSubImage(poses, 0, 4, 4, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof patch, patch);
			for (int y = 4; y < 28; ++y) assert(patch[y][15] == 0xff0000ff);
		}
	}
	puts("Map static pixel stability OK");
	for (int i = 0; i < 2; ++i) {
		creature::begin(4, 2, 1, 0, .016f);
		Spr s = sample(i);
		Inst stack{}, banner{};
		creature::pose(s, stack, 4+.08*i, 4+.08*i, atlas);
		s.uid = 0x32001;
		creature::pose(s, banner, 4+.08*i, 4+.08*i, atlas);
		if (i) assert(stack.c[2] == -1 && banner.c[2] == -43);
	}
	// An exposed weapon tip has no match in the other pose. A dissolve
	// produces a half-opaque patch that breaks up under outline sharpening.
	for (int mode : { 2, 3 }) {
		creature::reset();
		for (int i = 0; i < 2; ++i) {
			uint32_t patch[32][32] = {};
			for (int y = 6; y < 26; ++y) {
				for (int x = 5; x < 13; ++x) patch[y][x] = 0xff404040;
				if (i) for (int x = 21; x < 25; ++x) patch[y][x] = 0xff00ffff;
			}
			Spr s = sample(i);
			s.adventure = true;
			s.type = 54;
			glTextureSubImage3D(atlas, 0, s.u, 8, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, patch);
			creature::begin(100, 0, mode, 0, .016f);
			Inst inst{};
			double stamp = 6 + .16*i;
			creature::pose(s, inst, stamp, stamp, atlas);
			if (!i) continue;
			for (int k : { 1, 2, 3 }) {
				creature::pose(s, inst, stamp, stamp + .04*k, atlas);
				assert(inst.c[2] == -1);
				creature::bind();
				GLint poses;
				glGetIntegeri_v(GL_TEXTURE_BINDING_2D_ARRAY, 11, &poses);
				glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);
				glGetTextureSubImage(poses, 0, 4, 4, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof patch, patch);
				for (int y = 10; y < 22; ++y) {
					int peak = 0;
					for (int x = 17; x < 31; ++x) peak = std::max(peak, int(patch[y][x] >> 24));
					assert(k == 1 ? peak == 0 : peak >= 250);
					// The core arrives first. The outer contour still advances
					// after the midpoint instead of switching in one step.
					if (k == 2) {
						int edge = patch[y][21] >> 24;
						assert(edge > 128 && edge < 245);
					}
				}
			}
		}
	}
	puts("Unmatched edge coverage OK");
	// Opposing colours on the same moving patch must not dissolve to purple.
	// Keep the green texture as a shared cue for block matching.
	for (bool hd : { false, true }) for (int mode : { 2, 3 }) {
		creature::reset();
		for (int i = 0; i < 2; ++i) {
			uint32_t patch[32][32] = {};
			for (int y = 6; y < 26; ++y) for (int x = 5; x < 21; ++x)
				patch[y][x + i*4] = (i ? 0xffff0000u : 0xff0000ffu) | (((x*11 + y*33) % 256) << 8);
			Spr s = sample(i);
			s.adventure = true;
			s.type = 54;
			s.hdStack = hd;
			glTextureSubImage3D(atlas, 0, s.u, 8, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, patch);
			creature::begin(101, 0, mode, 0, .016f);
			Inst inst{};
			double stamp = 7 + .16*i;
			creature::pose(s, inst, stamp, stamp, atlas);
			if (!i) continue;
			for (int k : { 1, 2, 3 }) {
				creature::pose(s, inst, stamp, stamp + .04*k, atlas);
				assert(inst.c[2] == -1);
				creature::bind();
				GLint poses;
				glGetIntegeri_v(GL_TEXTURE_BINDING_2D_ARRAY, 11, &poses);
				glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);
				glGetTextureSubImage(poses, 0, 4, 4, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof patch, patch);
				{
					// Even the moving boundary must contain only one endpoint.
					for (auto& row : patch) for (auto pixel : row)
						assert(!(pixel & (k == 1 ? 0x00ff0000u : 0x000000ffu)));
				}
				for (int y = 12; y < 20; ++y) for (int x = 12; x < 18; ++x)
					assert((patch[y][x] & 0xffff00ffu) == (k == 1 ? 0xff0000ffu : 0xffff0000u));
			}
		}
	}
	puts("Moving sprite colour separation OK");
	// Compatible colours on a moving surface must advance through the
	// midpoint, not jump from one endpoint to the other.
	for (int mode : { 2, 3 }) {
		creature::reset();
		Spr s{};
		for (int i = 0; i < 2; ++i) {
			uint32_t patch[32][32] = {};
			for (int y = 6; y < 26; ++y) for (int x = 5; x < 21; ++x)
				patch[y][x + 4*i] = 0xff404040u + 80*i;
			s = sample(i);
			s.adventure = true;
			s.type = 54;
			glTextureSubImage3D(atlas, 0, s.u, 8, 0, 32, 32, 1, GL_RGBA, GL_UNSIGNED_BYTE, patch);
			creature::begin(102, 0, mode, 0, .016f);
			Inst inst{};
			creature::pose(s, inst, 8 + .16*i, 8 + .16*i, atlas);
		}
		for (int k = 1; k < 4; ++k) {
			Inst inst{};
			creature::pose(s, inst, 8.16, 8.16 + .04*k, atlas);
			assert(inst.c[2] == -1);
			creature::bind();
			GLint poses;
			glGetIntegeri_v(GL_TEXTURE_BINDING_2D_ARRAY, 11, &poses);
			glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);
			uint32_t center = 0;
			glGetTextureSubImage(poses, 0, 19, 20, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof center, &center);
			assert((center >> 24) == 255 && abs(int(center & 255) - (64 + 20*k)) <= 1);
		}
	}
	puts("Continuous midpoint colour OK");
	assert(glGetError() == GL_NO_ERROR);
	puts("GPU interpolation OK");
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);

	timing();
	context();
	gpu();
}
