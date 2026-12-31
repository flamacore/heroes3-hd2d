#include <thread>
#include <chrono>
#include "gfx.h"
#include "scene_shaders.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <deque>
#include <functional>
#include <future>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

int g_out_w = 1920, g_out_h = 1080, g_out_x, g_out_y;
static std::atomic<bool> s_active{ true };
void gfx_active(bool active) { s_active = active; }

static HDC s_dc;
static HGLRC s_ctx;
static GLuint s_vao, s_present, s_ui;
static int s_uiw, s_uih;
static Target s_final, s_small, s_mid;
struct Dump {
	std::string path;
	int what;
	std::shared_ptr<std::promise<void>> done;
};
static std::mutex s_dump_mx;
static std::deque<Dump> s_dumps;
// Render thread only. Bound the total size of readbacks waiting for compression.
struct PendingPng { size_t bytes; std::function<void()> write; };
static std::deque<PendingPng> s_pngs;
static size_t s_pendingBytes;

bool gl_has(GLuint t) { GLint w = 0; glGetTextureLevelParameteriv(t, 0, GL_TEXTURE_WIDTH, &w); return w > 0; }
// The driver wants a texture's whole size in one free piece of the game's 2 GB for a moment. With many mods there may be none that
// large, though much is free, and what has no room is black wherever it is drawn. A sparse one comes without: it is made in pages.
GLuint gl_texture(GLenum kind, GLenum fmt, int w, int h, int n, int levels)
{
	const bool array = kind == GL_TEXTURE_2D_ARRAY;
	GLuint t;
	auto make = [&] { if (array) glTextureStorage3D(t, levels, fmt, w, h, n); else glTextureStorage2D(t, levels, fmt, w, h); };
	glCreateTextures(kind, 1, &t), make();
	static const bool never = g_test && getenv("H3HD_NOSPARSE"); // (test: as on graphics cards that can't)
	if (gl_has(t) || w < 1 || h < 1) return t;
	if (!GLEW_ARB_sparse_texture || never) { logf("no room for a texture of %d x %d x %d (%04x)", w, h, n, fmt); return t; }
	glDeleteTextures(1, &t), glCreateTextures(kind, 1, &t);
	glTextureParameteri(t, GL_TEXTURE_SPARSE_ARB, GL_TRUE), make();
	const bool ok = gl_has(t);
	if (ok) {
		GLint was = 0;
		glGetIntegerv(array ? GL_TEXTURE_BINDING_2D_ARRAY : GL_TEXTURE_BINDING_2D, &was);
		glBindTexture(kind, t);
		for (int l = 0; l < levels; l++) glTexPageCommitmentARB(kind, l, 0, 0, 0, std::max(w >> l, 1), std::max(h >> l, 1), n, GL_TRUE);
		glBindTexture(kind, was);
	}
	logf("no room in one piece for a texture of %d x %d x %d (%04x): %s", w, h, n, fmt, ok ? "made in pages" : "refused");
	return t;
}

void Target::resize(int nw, int nh)
{
	if (nw == w && nh == h && fbo) return;
	w = nw, h = nh;
	if (!fbo) glCreateFramebuffers(1, &fbo);
	else glDeleteTextures(n, tex), glDeleteTextures(1, &depth), glFinish(); // all of the old ones first, really gone: the game has little room
	auto make = [&](GLuint& t, GLenum f, GLenum filter, GLenum at) {
		t = gl_texture(GL_TEXTURE_2D, f, w, h);
		glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, filter), glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
		glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glNamedFramebufferTexture(fbo, at, t, 0);
	};
	GLenum bufs[8];
	for (int i = 0; i < n; i++) make(tex[i], fmt[i], GL_LINEAR, GL_COLOR_ATTACHMENT0 + i), bufs[i] = GL_COLOR_ATTACHMENT0 + i;
	if (depth_fmt) make(depth, depth_fmt, GL_NEAREST, GL_DEPTH_ATTACHMENT);
	glNamedFramebufferDrawBuffers(fbo, n, bufs);
	GLenum st = glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
	if (st != GL_FRAMEBUFFER_COMPLETE) logf("framebuffer incomplete %04x (%dx%d)", st, w, h);
}

GLuint gl_program(const char* name, std::initializer_list<std::pair<GLenum, std::string>> stages)
{
	GLuint p = glCreateProgram();
	std::vector<GLuint> sh;
	char log[4096];
	GLint ok;
	for (auto& st : stages) {
		GLuint s = glCreateShader(st.first);
		const char* src = st.second.c_str();
		glShaderSource(s, 1, &src, nullptr);
		glCompileShader(s);
		glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
		if (!ok) glGetShaderInfoLog(s, sizeof log, nullptr, log), logf("shader %s (stage %x) failed:\n%s", name, st.first, log);
		glAttachShader(p, s);
		sh.push_back(s);
	}
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		glGetProgramInfoLog(p, sizeof log, nullptr, log);
		logf("program %s link failed:\n%s", name, log);
		glDeleteProgram(p);
		p = 0;
	}
	for (GLuint s : sh) glDeleteShader(s);
	return p;
}

static void APIENTRY gl_debug(GLenum, GLenum type, GLuint, GLenum sev, GLsizei, const GLchar* msg, const void*)
{
	static int n;
	if (sev != GL_DEBUG_SEVERITY_NOTIFICATION && type != GL_DEBUG_TYPE_PERFORMANCE && n++ < 40) logf("GL: %s", msg);
}

// Without this the window just stays white. (A laptop's second graphics card is the usual case: Windows gives an old game the slow one.)
static bool too_old(const char* have, const char* card)
{
	logf("OpenGL 4.6 is not available: %s on %s", have, card);
	char exe[MAX_PATH] = "", text[1024];
	GetModuleFileNameA(nullptr, exe, MAX_PATH);
	const char* name = strrchr(exe, '\\');
	sprintf_s(text, "Heroes3D can't start: it needs OpenGL 4.6, and the graphics card in use has %s (%s).\n\n"
		"Two graphics cards (most laptops): open Windows Settings > System > Display > Graphics, add %s and choose \"High performance\". In the NVIDIA Control Panel it is under \"Manage 3D settings\".\n\n"
		"One graphics card: a newer driver may help. If not, this card is too old for Heroes3D, and the game needs it removed to show its own picture again.", have, card, name ? name + 1 : "the game");
	MessageBoxA(nullptr, text, "Heroes3D", MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
	return false;
}
static bool create_context()
{
	PIXELFORMATDESCRIPTOR pfd = { sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
	s_dc = GetDC(g_hwnd);
	if (!SetPixelFormat(s_dc, ChoosePixelFormat(s_dc, &pfd), &pfd)) logf("SetPixelFormat failed (%lu)", GetLastError());
	HGLRC tmp = wglCreateContext(s_dc);
	wglMakeCurrent(s_dc, tmp);
	auto told = [](GLenum what) { const char* s = (const char*)glGetString(what); return std::string(s ? s : "none"); };
	const std::string have = told(GL_VERSION), card = told(GL_RENDERER);
	glewExperimental = GL_TRUE;
	if (glewInit() != GLEW_OK) return too_old(have.c_str(), card.c_str());
	const bool dbg = getenv("H3HD_GLDEBUG") != nullptr;
	int attr[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 6, WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
		WGL_CONTEXT_FLAGS_ARB, dbg ? WGL_CONTEXT_DEBUG_BIT_ARB : 0, 0 };
	s_ctx = wglCreateContextAttribsARB && !(g_test && getenv("H3HD_OLDGL")) ? wglCreateContextAttribsARB(s_dc, nullptr, attr) : nullptr;
	wglMakeCurrent(nullptr, nullptr);
	wglDeleteContext(tmp);
	if (!s_ctx) return too_old(have.c_str(), card.c_str());
	wglMakeCurrent(s_dc, s_ctx);
	glewInit();
	glGetError();
	logf("OpenGL %s on %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
	if (dbg) glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS), glDebugMessageCallback(gl_debug, nullptr);
	if (wglSwapIntervalEXT) wglSwapIntervalEXT(g_test ? 0 : cfg.vsync);
	return true;
}

// the game's picture, over the 3D map where the key colour is
static const char* PRESENT_VS = R"(#version 460 core
out vec2 v_uv;
void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }
)";
static const char* PRESENT_UI = R"(#version 460 core
in vec2 v_uv;
uniform bool u_text;
layout(binding = 0) uniform sampler2D u_ui;
layout(binding = 2) uniform sampler2D u_world;
uniform vec4 u_p;    // interface size, has the map, bare
uniform vec4 u_hole[9]; // parts of the interface left out (game pixels, from the top)
uniform int u_holes;
uniform vec4 u_rect; // the map's place in the window (uv, from the top): offset, scale
out vec4 o;
vec4 texel(ivec2 p) // premultiplied
{
	vec3 c = texelFetch(u_ui, clamp(p, ivec2(0), ivec2(u_p.xy) - 1), 0).rgb;
	if (u_p.z > 0.5 && c.g == 0.0 && c.r == c.b && c.r > 0.0) return vec4(0.0, 0.0, 0.0, 1.0 - c.r); // the key; darker: a shadow over it
	return vec4(c, 1.0);
}
#define ART(p) texel(p)
)";
static const char* PRESENT_FS = R"(
void main()
{
	vec2 uv = vec2(v_uv.x, 1.0 - v_uv.y), m = (uv - u_rect.xy) / u_rect.zw;
	vec3 w = vec3(0.0);
	if (u_p.z > 0.5 && all(greaterThanEqual(m, vec2(0.0))) && all(lessThan(m, vec2(1.0)))) w = texture(u_world, vec2(m.x, 1.0 - m.y)).rgb;
	if (u_p.w > 0.5) { o = vec4(w, 1.0); return; }
	// sharp bilinear: texels keep their shape, their edges are one window pixel wide
	vec2 q = uv * u_p.xy - 0.5, f = fract(q);
	vec2 s = max(1.0 / max(fwidth(q), vec2(1e-4)), 1.0);
	f = clamp((f - 0.5) * s + 0.5, 0.0, 1.0);
	ivec2 b = ivec2(floor(q));
	vec4 c = mix(mix(texel(b), texel(b + ivec2(1, 0)), f.x), mix(texel(b + ivec2(0, 1)), texel(b + ivec2(1, 1)), f.x), f.y);
	// Game text is already baked into the interface. Reconstruct diagonals only on opaque UI,
	// retaining the original key colour coverage along the 3D viewport and dialog shadows.
	if (u_text && c.a > 0.999 && min(s.x, s.y) > 1.01) {
		vec4 detail = enlarge(q + 0.5);
		if (detail.a > 0.999) c.rgb = mix(c.rgb, detail.rgb, 0.8);
	}
	for (int i = 0; i < u_holes; i++) if (all(greaterThanEqual(uv * u_p.xy, u_hole[i].xy)) && all(lessThan(uv * u_p.xy, u_hole[i].zw))) c = vec4(0.0);
	o = vec4(w * (1.0 - c.a) + c.rgb, 1.0);
}
)";
static void take_picture(const uint32_t* px, int w, int h) // (the recorder's lock is held)
{
	if (w != s_uiw || h != s_uih) {
		glDeleteTextures(1, &s_ui);
		s_ui = gl_texture(GL_TEXTURE_2D, GL_RGBA8, s_uiw = w, s_uih = h);
	}
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTextureSubImage2D(s_ui, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, lettering_prepare(px, w, h));
}

static void save_png(GLuint tex, int w, int h, const char* path, int mode, bool async = false) // 0 colour (rows bottom up), 1 normal, 2 depth, 3 upright
{
	std::vector<float> px((size_t)w * 4);
	std::vector<uint8_t> out((size_t)w * h * 3);
	if (mode == 0 || mode == 3) { // in one go
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glGetTextureSubImage(tex, 0, 0, 0, 0, w, h, 1, GL_RGB, GL_UNSIGNED_BYTE, (GLsizei)out.size(), out.data());
		if (!mode) for (int y = 0; y < h / 2; y++) std::swap_ranges(&out[(size_t)y * w * 3], &out[(size_t)y * w * 3] + w * 3, &out[(size_t)(h - 1 - y) * w * 3]);
	} else for (int y = 0; y < h; y++) {
		glGetTextureSubImage(tex, 0, 0, mode == 3 ? y : h - 1 - y, 0, w, 1, 1, GL_RGBA, GL_FLOAT, (GLsizei)(px.size() * 4), px.data());
		for (int x = 0; x < w; x++) {
			float v[3] = { px[x * 4], px[x * 4 + 1], px[x * 4 + 2] };
			if (mode == 1) for (float& c : v) c = c * 0.5f + 0.5f;
			if (mode == 2) v[0] = v[1] = v[0] > 0 ? fmodf(v[0] / 500.f, 1.f) : 0, v[2] = px[x * 4 + 1] / 9.f;
			for (int k = 0; k < 3; k++) out[((size_t)y * w + x) * 3 + k] = (uint8_t)std::clamp(v[k] * 255.f + 0.5f, 0.f, 255.f);
		}
	}
	if (strstr(path, ".bmp")) { stbi_write_bmp(path, w, h, 3, out.data()); return; } // (tests: at once)
	const size_t bufferSize = out.size();
	auto write = [w, h, p = std::string(path), out = std::move(out), async] {
		int bytes = 0;
		auto png = stbi_write_png_to_mem(out.data(), w * 3, w, h, 3, &bytes);
		FILE* file = png ? fopen(p.c_str(), async ? "wbx" : "wb") : nullptr;
		bool ok = file && fwrite(png, 1, bytes, file) == (size_t)bytes;
		if (file && fclose(file)) ok = false;
		STBIW_FREE(png);
		logf(ok ? "Saved %s" : "Failed to write %s", p.c_str());
	};
	if (async) {
		s_pendingBytes += bufferSize;
		s_pngs.push_back({ bufferSize, std::move(write) });
	}
	else write();
}

void gfx_dump(const char* path, int what, bool wait)
{
	auto done = wait ? std::make_shared<std::promise<void>>() : nullptr;
	{
		std::lock_guard<std::mutex> l(s_dump_mx);
		if (s_dumps.size() >= 32) { logf("Screenshot queue full: %s", path); return; }
		s_dumps.push_back({ path, what, done });
	}
	if (done && done->get_future().wait_for(std::chrono::seconds(20)) != std::future_status::ready)
		logf("dump timed out: %s", path);
}
bool g_bare; // (test) the map without the interface
static FILE* s_rec;
static int s_rec_left;
static double s_rec_step;
static std::atomic<double> s_rec_at{ 0 }, s_rec_off{ 0 }; // while it records, time goes on by one picture's length at each picture, for the game too
double test_clock(double real) { const double a = s_rec_at; return a ? a : real + s_rec_off; }
double test_skip(double s) { s_rec_off = s_rec_off + s; return now(); }
DWORD WINAPI test_ms() { return (DWORD)(uint64_t)(now() * 1000); }
void gfx_record(const char* path, int n, float fps) // (test) the next n pictures, fps of them a second: w, h, then ms and RGB rows (bottom up) each
{
	std::lock_guard<std::mutex> l(s_dump_mx);
	if (s_rec || !(s_rec = fopen(path, "wb"))) return;
	s_rec_left = -n, s_rec_step = 1 / std::max(fps, 1.f), s_rec_at = now();
}
int gfx_recording() { std::lock_guard<std::mutex> l(s_dump_mx); return s_rec ? abs(s_rec_left) : 0; }
static void record_frame(int w, int h, double now) // (s_final is bound)
{
	std::lock_guard<std::mutex> l(s_dump_mx);
	if (!s_rec) return;
	static std::vector<uint8_t> px;
	if (s_rec_left < 0) { int32_t d[2] = { w, h }; fwrite(d, 4, 2, s_rec); s_rec_left = -s_rec_left; }
	px.resize((size_t)w * h * 3);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
	const uint32_t ms = (uint32_t)(uint64_t)(now * 1000);
	fwrite(&ms, 4, 1, s_rec), fwrite(px.data(), 1, px.size(), s_rec);
	const double next = s_rec_at + s_rec_step;
	if (--s_rec_left > 0) { s_rec_at = next; return; }
	fclose(s_rec), s_rec = nullptr;
	s_rec_at = 0, s_rec_off = 0, s_rec_off = next - ::now();
}
static float gpuMs;
float world_gpu_ms(bool again) { const float ms = gpuMs; if (again) gpuMs = 0; return ms; }

static std::string s_dump_base;
static void save_layer(GLuint tex, int w, int h, const char* name, int mode)
{
	std::string p = s_dump_base;
	p.insert(p.size() - 4, std::string("_") + name);
	save_png(tex, w, h, p.c_str(), mode);
}

// The FPS limits: the player's, a lower one while another program is in front, and minimized nothing is drawn.
// It counts from one start to the next, so drawing and V-sync are part of it. (Its own clock: a recording's runs differently.)
static void pace_frame()
{
	static HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS); // (Windows 10 1803)
	static double next;
	for (;;) {
		if (IsIconic(g_hwnd)) { Sleep(50); continue; }
		const int back = s_active ? 0 : cfg.background_fps, limit = back && cfg.fps_limit ? std::min(back, cfg.fps_limit) : back + cfg.fps_limit;
		if (!limit) return;
		const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), period = 1. / limit, wait = next - t;
		if (wait <= 0 || wait > period) { next = (fabs(wait) > period ? t : next) + period; return; }
		LARGE_INTEGER due;
		due.QuadPart = -1 - (LONGLONG)(std::min(wait, .02) * 1e7); // (in short steps: back in front it goes on at once)
		if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, INFINITE);
		else Sleep(1);
	}
}

void hd_prof(const char*);
static DWORD WINAPI render_thread(void*)
{
	SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // the window's real pixels
	if (!create_context()) return 0;
	glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
	glCreateVertexArrays(1, &s_vao);
	s_present = gl_program("present", { { GL_VERTEX_SHADER, PRESENT_VS }, { GL_FRAGMENT_SHADER, std::string(PRESENT_UI) + ENLARGE + PRESENT_FS } });
	if (g_test) g_tests->memory();
	hd_init();
	int fixed_w = 0, fixed_h = 0;
	if (const char* e = getenv("H3HD_SIZE")) sscanf(e, "%dx%d", &fixed_w, &fixed_h);
	std::shared_ptr<World> a, b; // the last two drawings of the map
	double t0 = 0, span = 0.05;
	stbi_write_png_compression_level = 4, stbi_write_force_png_filter = 1;
	std::future<void> writer;
	int frames = 0;
	double since = 0;
	uint32_t pic = 0;
	bool map = false;
	for (;;) {
		pace_frame(); // (before the newest picture is taken)
		int pw, ph;
		static int textMode = -1;
		const int mode = g_bare || !lettering_ready() ? 0 : cfg.truetype;
		if (mode != textMode) pic = 0, textMode = mode;
		const bool fresh = scene_picture(pic, pw, ph, map, take_picture);
		if (!s_ui) { Sleep(5); continue; }
		const double now = ::now();
		if (auto f = scene_latest(); f && f != b) {
			a = b ? b : f, b = f;
			if (a->map != b->map || a->z != b->z) a = b;
			span = std::clamp(b->t - a->t, 0.005, 0.25);
			t0 = now;
			hd_upload(*b);
		}
		hd_prof("new scene");
		RECT r;
		if (fixed_w) g_out_w = fixed_w, g_out_h = fixed_h;
		else if (GetClientRect(g_hwnd, &r) && r.right > 0 && r.bottom > 0) r = picture_in(r.right, r.bottom), g_out_x = r.left, g_out_y = r.top, g_out_w = r.right - r.left, g_out_h = r.bottom - r.top;
		const int w = g_out_w, h = g_out_h;
		static double last = now;
		static float fps;
		const float dt = (float)std::clamp(now - last, 1e-4, .5);
		last = now, fps += (1 / dt - fps) * std::min(1.f, dt * 2);
		g_zoom += (cfg.zoom - g_zoom) * (1 - expf(-dt * 12));
		if (fabsf(g_zoom - cfg.zoom) < .001f) g_zoom = cfg.zoom;
		for (float BattleCam::*p : { &BattleCam::yaw, &BattleCam::pitch, &BattleCam::zoom, &BattleCam::x, &BattleCam::y }) g_bcam.*p += (g_bcam_to.*p - g_bcam.*p) * (1 - expf(-dt * 4.5f));
		static int vsync = cfg.vsync;
		if (!g_test && vsync != cfg.vsync && wglSwapIntervalEXT) wglSwapIntervalEXT(vsync = cfg.vsync);
		const bool show = map && b;
		if (!show && !fresh && !g_menu) Sleep(4); // (nothing moves)
		GLuint world = 0;
		const float t = cfg.smooth ? (float)std::clamp((now - t0) / span, 0.0, 1.0) : 1.f;
		// Never wait for a GPU timestamp. Skip samples until the last one is ready.
		static GLuint timer;
		static bool pending;
		const bool measure = show && (cfg.perf_overlay || cfg.dynamic_fps);
		if (!measure) gpuMs = 0;
		if (measure && pending) {
			GLint ready;
			glGetQueryObjectiv(timer, GL_QUERY_RESULT_AVAILABLE, &ready);
			if (ready) {
				GLuint64 ns;
				glGetQueryObjectui64v(timer, GL_QUERY_RESULT, &ns);
				if (ns && ns < 1000000000) gpuMs += (float(ns) * 1e-6f - gpuMs) * (gpuMs ? .1f : 1.f);
				pending = false;
			}
		}
		if (measure && !pending) {
			if (!timer) glGenQueries(1, &timer);
			glBeginQuery(GL_TIME_ELAPSED, timer);
		}
		if (show) world = hd_render(*a, *b, t, b->rw * w / s_uiw, b->rh * h / s_uih, now);
		if (measure && !pending) {
			glEndQuery(GL_TIME_ELAPSED);
			pending = true;
		}
		if (!s_final.n) s_final.fmt[s_final.n++] = GL_RGBA8;
		s_final.resize(w, h);
		glBindFramebuffer(GL_FRAMEBUFFER, s_final.fbo);
		glViewport(0, 0, w, h);
		glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND);
		glUseProgram(s_present);
		glUniform1i(L(s_present, "u_text"), cfg.clear_text);
		glUniform1f(L(s_present, "u_crisp"), 0.45f);
		glUniform4f(L(s_present, "u_p"), s_uiw, s_uih, show, show && g_bare);
		if (show) glUniform4f(L(s_present, "u_rect"), (float)b->rx / s_uiw, (float)b->ry / s_uih, (float)b->rw / s_uiw, (float)b->rh / s_uih);
		glBindTextureUnit(0, s_ui), glBindTextureUnit(2, world);
		glBindVertexArray(s_vao);
		glUniform1i(L(s_present, "u_holes"), 0);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		hd_prof("over it");
		const float k = std::clamp(cfg.town_size, .4f, 1.f), u = show && b->town ? town_win_scale(s_uiw, s_uih) : 1.f;
		if (show && b->town && (k < 1 || cfg.town_ui > 1)) {
			for (Target* t_ : { &s_small, &s_mid }) { if (!t_->n) t_->fmt[t_->n++] = GL_RGBA8; t_->resize(w, h); }
			glBlitNamedFramebuffer(s_final.fbo, s_small.fbo, 0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST); // all of it: the windows are cut out of this
			const int n = g_town_nwin, PW = std::min(800, s_uiw), PH = std::min(226, s_uih);
			float holes[9][4];
			int m = 0;
			for (int i = 0; i < n; i++, m++) { const TownWin r = g_town_win[i]; holes[m][0] = (float)r.x, holes[m][1] = (float)r.y, holes[m][2] = (float)(r.x + r.w + 9), holes[m][3] = (float)(r.y + r.h + 9); }
			if (g_town_panel) holes[m][0] = (s_uiw - PW) / 2.f, holes[m][1] = (float)(s_uih - PH), holes[m][2] = (s_uiw + PW) / 2.f, holes[m][3] = (float)s_uih, m++;
			if (m) glUniform4fv(L(s_present, "u_hole"), m, holes[0]);
			glUniform1i(L(s_present, "u_holes"), m);
			glDrawArrays(GL_TRIANGLES, 0, 3); // the town without them
			const int tw = std::max(1, (int)(w * k + .5f)), th = std::max(1, (int)(h * k + .5f)), tx = (w - tw) / 2, ty = (h - th) / 2;
			glBlitNamedFramebuffer(s_final.fbo, s_mid.fbo, 0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			float black[4] = { 0, 0, 0, 1 };
			glClearNamedFramebufferfv(s_final.fbo, GL_COLOR, 0, black);
			glBlitNamedFramebuffer(s_mid.fbo, s_final.fbo, 0, 0, w, h, tx, ty, tx + tw, ty + th, GL_COLOR_BUFFER_BIT, GL_LINEAR);
			const float sx = (float)w / s_uiw, sy = (float)h / s_uih;
			if (g_town_panel) { // at the lower edge of the small town
				const float up = std::min(u, (float)s_uiw / PW);
				glBlitNamedFramebuffer(s_small.fbo, s_final.fbo, (int)((w - PW * sx) / 2), 0, (int)((w + PW * sx) / 2), (int)(PH * sy), (int)((w - PW * sx * up) / 2), ty, (int)((w + PW * sx * up) / 2), ty + (int)(PH * sy * up), GL_COLOR_BUFFER_BIT, GL_LINEAR);
			}
			for (int i = 0; i < n; i++) { // the windows, about the middle
				const TownWin r = g_town_win[i];
				const float x0 = r.x * sx, x1 = (r.x + r.w) * sx, y0 = h - (r.y + r.h) * sy, y1 = h - r.y * sy, cx = w / 2.f, cy = h / 2.f;
				glBlitNamedFramebuffer(s_small.fbo, s_final.fbo, (int)x0, (int)y0, (int)x1, (int)y1, (int)(cx + (x0 - cx) * u), (int)(cy + (y0 - cy) * u), (int)(cx + (x1 - cx) * u), (int)(cy + (y1 - cy) * u), GL_COLOR_BUFFER_BIT, GL_LINEAR);
			}
			glBindFramebuffer(GL_FRAMEBUFFER, s_final.fbo);
		}
		menu_frame(w, h, fps, show && !g_bare && (b->battle || b->tags) ? b.get() : nullptr, (float)w / s_uiw);
		// Capture bursts on successive frames, even if the encoder is still busy.
		// Above the memory budget defer readback, not the whole render loop.
		Dump dump{};
		if (s_pngs.empty() || s_pendingBytes + (size_t)w*h*3 <= (64u << 20)) {
			std::lock_guard<std::mutex> l(s_dump_mx);
			static int late;
			if (!s_dumps.empty() && (!s_dumps.front().done || t >= 1 || !show || ++late > 40)) {
				dump = std::move(s_dumps.front());
				s_dumps.pop_front();
				late = 0;
			}
		}
		if (!dump.path.empty()) {
			s_dump_base = dump.path;
			save_png(s_final.tex[0], w, h, dump.path.c_str(), 0, !dump.done);
			if (dump.what && show) hd_layers(save_layer);
			if (dump.done) dump.done->set_value();
		}
		if (!s_pngs.empty() && (!writer.valid() || writer.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
			auto& png = s_pngs.front();
			writer = std::async(std::launch::async, std::move(png.write));
			s_pendingBytes -= png.bytes;
			s_pngs.pop_front();
		}
		hd_prof("menu");
		if (g_test) record_frame(w, h, now);
		static const bool bench = getenv("H3HD_BENCH") != nullptr;
		if (g_test) { glFinish(); if (!bench) Sleep(4); }
		else {
			if (g_out_x || g_out_y) { float black[4] = {}; glClearNamedFramebufferfv(0, GL_COLOR, 0, black); }
			glBlitNamedFramebuffer(s_final.fbo, 0, 0, 0, w, h, g_out_x, g_out_y, g_out_x + w, g_out_y + h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			SwapBuffers(s_dc);
		}
		frames++;
		if (now - since > (g_test ? 3 : 10)) {
			if (g_test || g_own == g_dir) logf("%.0f frames/s", frames / (now - since));
			else LOGONCE("%.0f frames/s", frames / (now - since)); // (ERA's log is everybody's)
			frames = 0, since = now;
		}
	}
}

void gfx_start()
{
	CloseHandle(CreateThread(nullptr, 16 << 20, render_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
}
