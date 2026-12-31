// The game side of h3rt.exe (DLSS, FSR and ray tracing, 64-bit, see helper/h3rt_shared.h): starts it, imports the images
// it shares into OpenGL and runs the request lockstep. Derived from D2GL HD-2D's d2rt bridge.
#include "gfx.h"
#include "rt.h"
#include <algorithm>

static H3rtShared* s_sh;
static HANDLE s_map, s_go, s_ack, s_proc;
static bool s_dead;
static bool retried;
static bool neuralActive, neuralFallback; // session only, leave the saved preference intact
static ULONGLONG retryAt;
static std::string s_status = "Off";
static uint32_t s_frame;
static int s_steady; // requests since it last had something to load: new images, another upscaler, other DLSS 5 settings
static int s_asked; // the last rt_get

enum { OUTPUTS = H3RT_IMAGES - H3RT_INPUTS };
static struct { // the imported images of one generation
	uint32_t gen = 0;
	int w = 0, h = 0, ow = 0, oh = 0, fw = 0, fh = 0; // render, output, effects size
	GLuint mem[H3RT_IMAGES] = {}, buf[H3RT_INPUTS] = {}, tex[OUTPUTS] = {}, sem = 0; // inputs: shared buffers, outputs: shared textures
	GLuint flip = 0, flip_fbo = 0, out_fbo = 0; // DLSS, FSR: the colour turned upright, the result
} s_img;

const char* rt_status()
{
	if (s_sh && !s_dead && s_sh->message[0]) s_status = s_sh->message;
	if (s_sh && !s_dead && s_sh->status && cfg.dlss && cfg.upscaler && !rt_dlss(cfg.upscaler) && s_asked != cfg.upscaler) // the player's choice isn't what runs
		return rt_offer() == 2 ? "AMD FSR can't run yet: its files are missing" : rt_offer() == 1 ? "NVIDIA DLSS can't run yet: its file is missing"
			: cfg.upscaler == 2 ? "AMD FSR can't run here" : "NVIDIA DLSS can't run here: it needs an RTX card";
	if (neuralFallback && !s_dead && cfg.dlss && cfg.dlss5 && rt_dlss(cfg.upscaler) == 1)
		return "Standard DLSS after helper failure (this session)";
	return s_status.c_str();
}
int rt_offer()
{
	if (!s_sh || s_dead || !s_sh->status || s_sh->get) return 0;
	static const bool rtx = strstr((const char*)glGetString(GL_RENDERER), "RTX"), intel = strstr((const char*)glGetString(GL_VENDOR), "Intel"); // (Intel's OpenGL refuses the helper's pictures)
	const int which = cfg.upscaler ? cfg.upscaler : rtx ? 1 : 2;
	return intel || (which == 1 && !rtx) || rt_dlss(which) ? 0 : which;
}
void rt_get(int which)
{
	if (which == 3) AllowSetForegroundWindow(GetProcessId(s_proc)); // (its file window comes to the front)
	s_asked = which, s_sh->get = which;
	SetEvent(s_go);
}
bool rt_no_dlss5() { return s_sh && !s_dead && (s_sh->status & H3RT_NO_DLSS5) && !s_sh->get; }
bool rt_dlss5_came()
{
	if (s_asked != 3 || !s_sh || s_dead || s_sh->get) return false;
	s_asked = 0;
	return !(s_sh->status & H3RT_NO_DLSS5);
}
int rt_dlss(int want)
{
	const uint32_t ok = s_sh && !s_dead ? s_sh->status : 0;
	return want != 2 && (ok & H3RT_OK_DLSS) ? 1 : want != 1 && (ok & H3RT_OK_FSR) ? 2 : 0;
}
bool rt_traces() { return s_sh && !s_dead && (s_sh->status & H3RT_OK_RT); }

static void drop_images()
{
	if (s_img.gen) {
		glDeleteFramebuffers(1, &s_img.flip_fbo);
		glDeleteFramebuffers(1, &s_img.out_fbo);
		glDeleteTextures(1, &s_img.flip);
		glDeleteTextures(OUTPUTS, s_img.tex);
		glDeleteBuffers(H3RT_INPUTS, s_img.buf);
		glDeleteMemoryObjectsEXT(H3RT_IMAGES, s_img.mem);
		glDeleteSemaphoresEXT(1, &s_img.sem);
	}
	s_img = {};
}

static void die(const char* why)
{
	s_dead = true;
	s_status = why;
	logf("h3rt: %s", why);
	if (s_sh) s_sh->quit = 1;
	drop_images();
}

std::string real_path(const std::string& file) // (in a mod of ERA: only the game sees it where it says, Windows and other programs where it really is)
{
	char real[MAX_PATH];
	const HANDLE f = CreateFileA(file.c_str(), 0, 7, nullptr, OPEN_EXISTING, 0, nullptr);
	if (f == INVALID_HANDLE_VALUE) return file;
	const DWORD n = GetFinalPathNameByHandleA(f, real, MAX_PATH, 0);
	CloseHandle(f);
	return n && n < MAX_PATH && !strncmp(real, "\\\\?\\", 4) && real[5] == ':' ? real + 4 : file;
}

static bool start()
{
	if (s_sh) return true;
	if (!GLEW_EXT_memory_object_win32 || !GLEW_EXT_semaphore_win32) {
		die("Unavailable: the OpenGL driver can't share images with D3D12");
		return false;
	}
	const DWORD pid = GetCurrentProcessId();
	char name[64];
	sprintf_s(name, "Local\\H3RT_%lu", pid);
	s_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(H3rtShared), name);
	s_sh = s_map ? (H3rtShared*)MapViewOfFile(s_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(H3rtShared)) : nullptr;
	if (!s_sh) {
		die("Unavailable: no shared memory");
		return false;
	}
	memset(s_sh, 0, offsetof(H3rtShared, geo)); // the mapping starts zeroed; the geometry is written per frame
	s_sh->magic = H3RT_MAGIC, s_sh->version = H3RT_VERSION, s_sh->game_pid = pid;
	GLubyte luid[8] = {};
	glGetUnsignedBytevEXT(GL_DEVICE_LUID_EXT, luid);
	memcpy(&s_sh->luid_low, luid, 4), memcpy(&s_sh->luid_high, luid + 4, 4);
	sprintf_s(name, "Local\\H3RT_%lu_go", pid);
	s_go = CreateEventA(nullptr, FALSE, FALSE, name);
	sprintf_s(name, "Local\\H3RT_%lu_ack", pid);
	s_ack = CreateEventA(nullptr, FALSE, FALSE, name);

	// the helper inherits a handle to us (and only that), to watch us and duplicate its handles into us
	HANDLE self = nullptr;
	DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &self, SYNCHRONIZE | PROCESS_DUP_HANDLE, TRUE, 0);
	SIZE_T attr_size = 0;
	InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
	std::vector<char> attr_buf(attr_size);
	STARTUPINFOEXA si = { { sizeof(si) } };
	si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attr_buf.data();
	InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attr_size);
	UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &self, sizeof(self), nullptr, nullptr);
	const std::string exe = real_path(g_dir + "h3rt.exe");
	char cmd[96];
	sprintf_s(cmd, "h3rt.exe %lu %llu", pid, (unsigned long long)(uintptr_t)self);
	PROCESS_INFORMATION pi = {};
	const BOOL ok = CreateProcessA(exe.c_str(), cmd, nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
		g_dir.c_str(), &si.StartupInfo, &pi);
	DeleteProcThreadAttributeList(si.lpAttributeList);
	CloseHandle(self);
	if (!ok) {
		die("Not installed: h3rt.exe is missing");
		return false;
	}
	CloseHandle(pi.hThread);
	s_proc = pi.hProcess;
	s_status = "Starting...";
	logf("h3rt: started (pid %lu)", pi.dwProcessId);
	return true;
}

static void size_of(int i, int& w, int& h)
{
	w = H3RT_IS_FX[i] ? s_img.fw : i == H3RT_OUT ? s_img.ow : s_img.w;
	h = H3RT_IS_FX[i] ? s_img.fh : i == H3RT_OUT ? s_img.oh : s_img.h;
}

static bool import_images()
{
	drop_images();
	const uint32_t gen = s_sh->ready_gen;
	s_img.w = s_sh->req_w, s_img.h = s_sh->req_h, s_img.ow = s_sh->req_out_w, s_img.oh = s_sh->req_out_h;
	s_img.fw = std::max<int>(s_sh->req_fx_w, 8), s_img.fh = std::max<int>(s_sh->req_fx_h, 8);
	glCreateMemoryObjectsEXT(H3RT_IMAGES, s_img.mem);
	const GLenum out_fmt[OUTPUTS] = { GL_RGBA8, GL_RGBA8, GL_RGBA16F, GL_RGBA16F };
	for (int i = 0; i < 16 && glGetError(); i++); // (older errors aren't ours)
	GLenum refused = 0;
	for (int i = 0; i < H3RT_IMAGES; i++) {
		const HANDLE nt = (HANDLE)(uintptr_t)s_sh->handle[i];
		GLint dedicated = GL_TRUE;
		glMemoryObjectParameterivEXT(s_img.mem[i], GL_DEDICATED_MEMORY_OBJECT_EXT, &dedicated);
		glImportMemoryWin32HandleEXT(s_img.mem[i], s_sh->image_bytes[i], GL_HANDLE_TYPE_D3D12_RESOURCE_EXT, nt);
		// Intel's OpenGL takes no D3D12 images (GL_INVALID_ENUM). The object is empty then, and some of its versions
		// crash when it is used: hands off.
		if ((refused = glGetError())) { logf("h3rt: image %d refused (gl error %x)", i, refused); break; }
		int w, h;
		size_of(i, w, h);
		if (i < H3RT_INPUTS) { // (bind-then-allocate, as D2GL's bridge does it)
			glGenBuffers(1, &s_img.buf[i]);
			glBindBuffer(GL_PIXEL_PACK_BUFFER, s_img.buf[i]);
			glBufferStorageMemEXT(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)H3RT_PITCH(w, H3RT_BPP[i]) * h, s_img.mem[i], 0);
			glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
		} else {
			GLuint& t = s_img.tex[i - H3RT_INPUTS];
			glGenTextures(1, &t);
			glBindTexture(GL_TEXTURE_2D, t);
			glTexStorageMem2DEXT(GL_TEXTURE_2D, 1, out_fmt[i - H3RT_INPUTS], w, h, s_img.mem[i], 0);
			glBindTexture(GL_TEXTURE_2D, 0);
			glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		if (GLenum e = glGetError()) logf("h3rt: import of image %d failed (gl error %x)", i, e);
	}
	if (!refused) {
		glCreateTextures(GL_TEXTURE_2D, 1, &s_img.flip);
		glTextureStorage2D(s_img.flip, 1, GL_RGBA8, s_img.w, s_img.h);
		glGenSemaphoresEXT(1, &s_img.sem);
		glImportSemaphoreWin32HandleEXT(s_img.sem, GL_HANDLE_TYPE_D3D12_FENCE_EXT, (HANDLE)(uintptr_t)s_sh->handle[H3RT_IMAGES]);
	}
	// Importing doesn't take the handles over, but NVIDIA's threaded optimisation may run the imports later on its own
	// thread: closing them right away made it import whatever the handle values meant by then, and the first write
	// into an input faulted the GPU (context lost). Done importing, then close.
	glFinish();
	for (int i = 0; i <= H3RT_IMAGES; i++) CloseHandle((HANDLE)(uintptr_t)s_sh->handle[i]);
	auto fbo = [](GLuint& id, GLuint tex) {
		glCreateFramebuffers(1, &id);
		glNamedFramebufferTexture(id, GL_COLOR_ATTACHMENT0, tex, 0);
		return glCheckNamedFramebufferStatus(id, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	};
	bool ok = !refused && fbo(s_img.flip_fbo, s_img.flip) & fbo(s_img.out_fbo, s_img.tex[0]);
	const GLenum err = refused ? refused : glGetError();
	s_steady = 0;
	if (!refused) s_img.gen = gen; // (else drop_images only forgets them)
	if (!ok || err != GL_NO_ERROR) {
		logf("h3rt: import failed (fbo %d, gl error %x)", ok, err);
		static int retries = 0;
		if (refused == GL_INVALID_ENUM || ++retries > 3) {
			die("Unavailable: OpenGL could not import the helper's images");
			return false;
		}
		drop_images();
		s_sh->req_gen++; // ask for a fresh set
		SetEvent(s_go);
		return false;
	}
	logf("h3rt: images %dx%d, effects %dx%d imported (generation %u)", s_img.w, s_img.h, s_img.fw, s_img.fh, gen);
	return true;
}

static void helper_lost(const char* why)
{
	if (neuralActive) {
		neuralFallback = true;
		neuralActive = false;
		logf("DLSS 5 disabled for this session after helper failure");
	}
	die(why);
	SetEvent(s_go);
	if (!retried) {
		retryAt = GetTickCount64() + 3000;
		s_status = "GPU helper stopped, waiting to retry";
	}
}

bool rt_ready(int w, int h, int ow, int oh, int fw, int fh)
{
	if (retryAt) {
		// The named mapping and events must outlive the old helper and be
		// released before start() creates a fresh fence and request sequence.
		if (GetTickCount64() < retryAt || WaitForSingleObject(s_proc, 0) != WAIT_OBJECT_0) return false;
		retryAt = 0;
		retried = true;
		UnmapViewOfFile(s_sh);
		s_sh = nullptr;
		for (HANDLE hnd : {s_map, s_go, s_ack, s_proc}) CloseHandle(hnd);
		s_map = s_go = s_ack = s_proc = nullptr;
		s_frame = 0;
		s_dead = false;
		CopyFileA((g_own + "h3rt.log").c_str(), (g_own + "h3rt-previous.log").c_str(), FALSE);
		logf("h3rt: restarting helper once after failure");
	}
	if (s_dead || !start()) return false;
	if (s_proc && WaitForSingleObject(s_proc, 0) == WAIT_OBJECT_0) {
		helper_lost("Stopped: the helper exited (see h3rt.log)");
		return false;
	}
	if ((int)s_sh->req_w != w || (int)s_sh->req_h != h || (int)s_sh->req_out_w != ow || (int)s_sh->req_out_h != oh || (int)s_sh->req_fx_w != fw || (int)s_sh->req_fx_h != fh) { // new size: ask
		s_sh->req_w = w, s_sh->req_h = h, s_sh->req_out_w = ow, s_sh->req_out_h = oh, s_sh->req_fx_w = fw, s_sh->req_fx_h = fh;
		s_sh->req_gen++;
		SetEvent(s_go);
		return false;
	}
	if (s_sh->ready_gen != s_sh->req_gen) return false;
	return s_img.gen == s_sh->ready_gen || import_images();
}

H3rtGeometry& rt_geometry() { return s_sh->geo; }

// a picture (attachment att of fbo, upright already) into input buffer i
static void read_into(int i, GLuint fbo, GLenum att, GLenum fmt, GLenum type)
{
	int w, h;
	size_of(i, w, h);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
	glReadBuffer(att);
	glPixelStorei(GL_PACK_ROW_LENGTH, H3RT_PITCH(w, H3RT_BPP[i]) / H3RT_BPP[i]);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glBindBuffer(GL_PIXEL_PACK_BUFFER, s_img.buf[i]);
	glReadPixels(0, 0, w, h, fmt, type, nullptr);
	glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	glPixelStorei(GL_PACK_ROW_LENGTH, 0);
}

// inputs [from, to) are written: the helper may read them once the GPU gets here. Returns the request's slot.
static H3rtFrame& begin(int from, int to)
{
	const uint32_t n = ++s_frame;
	GLuint64 v = 2ull * n - 1;
	glSemaphoreParameterui64vEXT(s_img.sem, GL_D3D12_FENCE_VALUE_EXT, &v);
	glSignalSemaphoreEXT(s_img.sem, to - from, s_img.buf + from, 0, nullptr, nullptr);
	glFlush();
	H3rtFrame& f = s_sh->slot[n % H3RT_SLOTS];
	memset(&f, 0, sizeof f);
	f.frame = n;
	return f;
}

// sends the request and waits for the helper to queue it; then OpenGL waits (on the GPU) for outputs [from, to)
static bool finish(uint32_t n, int from, int to)
{
	s_sh->submitted = n;
	SetEvent(s_go);
	// as long as the helper lives: up to a minute while it may have to compile shaders, create DLSS or load DLSS 5, else 8 seconds
	const DWORD patience = s_steady++ < 60 || s_sh->get ? 60000 : 8000;
	for (DWORD waited = 0; s_sh->acked != n;) // (counted in steps: a computer that was asleep isn't late)
		if (WaitForSingleObject(s_ack, 250) == WAIT_TIMEOUT && ((waited += 250) >= patience || WaitForSingleObject(s_proc, 0) == WAIT_OBJECT_0))
			break;
	if (s_sh->acked != n) {
		helper_lost("Stopped: the helper stopped answering (see h3rt.log)");
		return false;
	}
	GLuint64 v = 2ull * n;
	glSemaphoreParameterui64vEXT(s_img.sem, GL_D3D12_FENCE_VALUE_EXT, &v);
	GLenum lay[OUTPUTS];
	std::fill(lay, lay + OUTPUTS, (GLenum)GL_LAYOUT_GENERAL_EXT);
	glWaitSemaphoreEXT(s_img.sem, 0, nullptr, to - from, s_img.tex + (from - H3RT_INPUTS), lay);
	return true;
}

bool rt_trace(GLuint guide_fbo, GLuint fx_fbo, const H3rtTrace& t, bool reset, GLuint out[3])
{
	if (!rt_traces() || !s_img.gen) return false;
	read_into(H3RT_MOTION, guide_fbo, GL_COLOR_ATTACHMENT1, GL_RG, GL_HALF_FLOAT);
	read_into(H3RT_GEOM, fx_fbo, GL_COLOR_ATTACHMENT0, GL_RGBA, GL_FLOAT);
	read_into(H3RT_ALBEDO, fx_fbo, GL_COLOR_ATTACHMENT1, GL_RGBA, GL_UNSIGNED_BYTE);
	H3rtFrame& f = begin(H3RT_MOTION, H3RT_INPUTS);
	f.kind = H3RT_TRACE, f.width = s_img.fw, f.height = s_img.fh, f.reset = reset;
	f.rt = t;
	if (!finish(f.frame, H3RT_SUN, H3RT_IMAGES)) return false;
	for (int i = 0; i < 3; i++) out[i] = s_img.tex[H3RT_SUN - H3RT_INPUTS + i];
	return true;
}

bool rt_present(GLuint color_fbo, GLuint guide_fbo, GLuint target_fbo, int which, float jx, float jy, bool reset, bool dlss5, const float nr[9], float fov_y, float dt_ms)
{
	if (!s_sh || s_dead || !s_img.gen || rt_dlss(which) != which) return false;
	const int w = s_img.w, h = s_img.h;
	glBindFramebuffer(GL_READ_FRAMEBUFFER, color_fbo);
	glReadBuffer(GL_COLOR_ATTACHMENT0);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_img.flip_fbo);
	glBlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST); // upright
	read_into(H3RT_COLOR, s_img.flip_fbo, GL_COLOR_ATTACHMENT0, GL_RGBA, GL_UNSIGNED_BYTE);
	read_into(H3RT_DEPTH, guide_fbo, GL_COLOR_ATTACHMENT0, GL_RED, GL_FLOAT);
	read_into(H3RT_MOTION, guide_fbo, GL_COLOR_ATTACHMENT1, GL_RG, GL_HALF_FLOAT);
	H3rtFrame& f = begin(H3RT_COLOR, H3RT_GEOM);
	f.kind = H3RT_PRESENT, f.width = w, f.height = h;
	f.jitter[0] = jx, f.jitter[1] = jy;
	f.reset = reset;
	f.dlss = which;
	neuralActive = dlss5 && which == 1 && !neuralFallback;
	f.dlss5 = neuralActive;
	memcpy(f.nr, nr, sizeof f.nr);
	f.fov_y = fov_y, f.dt_ms = dt_ms;
	static H3rtFrame was;
	if (was.dlss != f.dlss || was.dlss5 != f.dlss5 || memcmp(was.nr, f.nr, sizeof f.nr)) was = f, s_steady = 0;
	if (!finish(f.frame, H3RT_OUT, H3RT_OUT + 1) || !s_sh->dlss_done) return false;
	glBindFramebuffer(GL_READ_FRAMEBUFFER, s_img.out_fbo);
	glReadBuffer(GL_COLOR_ATTACHMENT0);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target_fbo);
	glBlitFramebuffer(0, s_img.oh, s_img.ow, 0, 0, 0, s_img.ow, s_img.oh, GL_COLOR_BUFFER_BIT, GL_NEAREST); // back to OpenGL rows
	return true;
}
