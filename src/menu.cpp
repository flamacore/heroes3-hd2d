// The settings menu (Ctrl+O): Dear ImGui over the finished picture, made from the table OPTS. The game's thread feeds it
// the window's messages, the renderer's draws it: one lock around both.
#include "gfx.h"
#include "rt.h"
#include "polish.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include <algorithm>
#include <mutex>

bool g_menu;
static std::mutex s_mx;
static bool s_ready;
static ImFont* s_numbers;
static int s_text, s_type;
static float s_ui = 1;
static POINT s_mouse;

static const char* T(const char* s) { return g_polish ? pl::say(s) : s; } // (the menu speaks English, and Polish)

static ImGuiKey key_of(WPARAM w)
{
	switch (w) {
	case VK_TAB: return ImGuiKey_Tab; case VK_LEFT: return ImGuiKey_LeftArrow; case VK_RIGHT: return ImGuiKey_RightArrow;
	case VK_UP: return ImGuiKey_UpArrow; case VK_DOWN: return ImGuiKey_DownArrow; case VK_RETURN: return ImGuiKey_Enter;
	case VK_BACK: return ImGuiKey_Backspace; case VK_DELETE: return ImGuiKey_Delete; case VK_HOME: return ImGuiKey_Home;
	case VK_END: return ImGuiKey_End; case VK_SPACE: return ImGuiKey_Space;
	}
	return ImGuiKey_None;
}

bool menu_message(UINT m, WPARAM w, LPARAM l) // (the game's thread) true: it was ours
{
	if (!g_menu) return false;
	std::lock_guard<std::mutex> k(s_mx);
	if (!s_ready) return m >= WM_KEYFIRST && m <= WM_MOUSELAST;
	ImGuiIO& io = ImGui::GetIO();
	switch (m) {
	case WM_MOUSEMOVE: s_mouse = { (short)LOWORD(l), (short)HIWORD(l) }; return true;
	case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: s_mouse = { (short)LOWORD(l), (short)HIWORD(l) }; io.AddMousePosEvent((float)s_mouse.x, (float)s_mouse.y); io.AddMouseButtonEvent(0, true); return true;
	case WM_LBUTTONUP: io.AddMouseButtonEvent(0, false); return true;
	case WM_MOUSEWHEEL: io.AddMouseWheelEvent(0, (short)HIWORD(w) / 120.f); return true;
	case WM_KEYDOWN: case WM_KEYUP:
		if (m == WM_KEYDOWN && w == VK_ESCAPE) { menu_open(false); return true; }
		if (w == VK_CONTROL) io.AddKeyEvent(ImGuiMod_Ctrl, m == WM_KEYDOWN);
		if (ImGuiKey i = key_of(w)) io.AddKeyEvent(i, m == WM_KEYDOWN);
		return true;
	case WM_CHAR: { // (in Windows' own code page: names may be Cyrillic)
		const char c = (char)w;
		wchar_t u;
		if (MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, &c, 1, &u, 1) == 1) io.AddInputCharacterUTF16(u);
		return true;
	}
	}
	return m >= WM_KEYFIRST && m <= WM_MOUSELAST;
}

void menu_open(bool on)
{
	if (g_menu && !on) config_save();
	g_menu = on;
}

static void fonts(float scale)
{
	ImGuiIO& io = ImGui::GetIO();
	if (s_ready) {
		ImGui_ImplOpenGL3_DestroyFontsTexture();
		io.Fonts->Clear();
	}
	s_ui = scale;
	s_text = cfg.clear_text, s_type = cfg.truetype;
	char windows[MAX_PATH];
	GetWindowsDirectoryA(windows, MAX_PATH);
	const std::string dir = std::string(windows) + "\\Fonts\\";
	ImFontConfig fc;
	if (s_text) fc.OversampleV = 2, fc.RasterizerMultiply = 1.07f;
	auto load = [&](const char* name, float pixels, const ImWchar* range = nullptr) -> ImFont* {
		const std::string path = dir + name;
		if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
		return io.Fonts->AddFontFromFileTTF(path.c_str(), roundf(pixels * s_ui), &fc, range);
	};
	static const ImWchar latin[] = { 32, 0x17f, 0x400, 0x45f, 0 };
	if (!load("segoeui.ttf", s_text ? 19.f : 18.f, latin)) {
		fc.SizePixels = 13 * s_ui;
		io.Fonts->AddFontDefault(&fc);
	}
	static const ImWchar digits[] = { '0', '9', 0 };
	s_numbers = s_text ? load("seguisb.ttf", 28, digits) : nullptr;
	if (s_type) { // the game's texts (lettering.cpp): Georgia, but its digits hang below the line
		static const ImWchar letters[] = { 32, '/', ':', 0x17f, 0x400, 0x45f, 0x2010, 0x203a, 0 };
		auto face = [&](const char* name, const char* figures, float pixels, float weight) {
			fc.RasterizerMultiply = weight;
			ImFont* f = load(name, pixels, letters);
			if (f) fc.MergeMode = true, load(figures, pixels, digits), fc.MergeMode = false;
			return f;
		};
		ImFont* small_ = face("seguisb.ttf", "seguisb.ttf", 16, 1.26f);
		ImFont* regular = face("georgia.ttf", "pala.ttf", 20, 1.26f);
		lettering_fonts(small_, regular, face("georgiab.ttf", "palab.ttf", 22, 1.14f));
	} else lettering_fonts(nullptr, nullptr, nullptr);
	ImGuiStyle& st = ImGui::GetStyle();
	st = ImGuiStyle();
	ImGui::StyleColorsDark();
	st.WindowRounding = st.FrameRounding = st.GrabRounding = st.TabRounding = 4;
	st.Colors[ImGuiCol_WindowBg].w = .94f;
	st.ScaleAllSizes(s_ui);
	if (s_ready) ImGui_ImplOpenGL3_CreateFontsTexture();
}

static void labels(const World& f, int w, int h)
{
	ImDrawList* d = ImGui::GetBackgroundDrawList();
	const Camera& c = hd_camera();
	for (const Label& l : f.battle->labels) {
		float u, v, far_;
		if (!camera_project(c, l.x, l.y, 0, u, v, far_)) continue;
		const float size = s_text ? roundf(std::clamp(17.f * h / 996 * c.dist / far_, 13.f, 64.f)) : std::clamp(15.f * h / 996 * c.dist / far_, 11.f, 60.f);
		const float X = floorf(u * w), Y = floorf(v * h);
		char t[16];
		sprintf_s(t, "%d", l.n);
		ImFont* font = s_numbers ? s_numbers : ImGui::GetFont();
		const ImVec2 e = font->CalcTextSizeA(size, 1e9f, 0, t);
		const float a = std::max(floorf(e.x / 2 + size * .4f), size * .95f), b = floorf(size * .56f), k = std::max(size / 14, 1.f);
		bool seen = true;
		for (int i = 0; i < 4 && seen; i++) seen = picture_is_map((X + (i & 1 ? a : -a)) / w, (Y + (i & 2 ? b : -b)) / h);
		if (!seen) continue;
		const ImU32 col = (l.col & 0xffffff) | 0xe0000000;
		d->AddRectFilled(ImVec2(X - a - k, Y - b - k), ImVec2(X + a + k, Y + b + 4 * k), IM_COL32(0, 0, 0, 150), 4 * k);
		d->AddRectFilledMultiColor(ImVec2(X - a, Y - b), ImVec2(X + a, Y + b), col, col, (col >> 1 & 0x7f7f7f) | 0xe0000000, (col >> 1 & 0x7f7f7f) | 0xe0000000);
		d->AddRect(ImVec2(X - a, Y - b), ImVec2(X + a, Y + b), IM_COL32(236, 214, 140, 230), 2 * k, 0, k);
		d->AddRectFilled(ImVec2(X - a, Y + b + k), ImVec2(X - a + 2 * a * l.hp, Y + b + 3 * k), l.hp > .5f ? IM_COL32(110, 220, 70, 255) : l.hp > .25f ? IM_COL32(235, 190, 50, 255) : IM_COL32(230, 70, 50, 255));
		d->AddText(font, size, ImVec2(floorf(X - e.x / 2) + k, floorf(Y - e.y / 2) + k), IM_COL32(0, 0, 0, 200), t);
		d->AddText(font, size, ImVec2(floorf(X - e.x / 2), floorf(Y - e.y / 2)), IM_COL32(255, 252, 240, 255), t);
	}
}

// The labels of a mod: as large as the game's picture is, over their things wherever the camera has them, the nearest on top.
// Where two would cover each other the one further away moves up.
static void tags(const World& f, float k)
{
	static std::shared_ptr<const Tags> up;
	static GLuint tex;
	const Tags& t = *f.tags;
	if (up != f.tags) {
		up = f.tags;
		glDeleteTextures(1, &tex), glCreateTextures(GL_TEXTURE_2D, 1, &tex);
		glTextureStorage2D(tex, 1, GL_RGB8, TAGS_W, t.h);
		glTextureSubImage2D(tex, 0, 0, 0, TAGS_W, t.h, GL_BGRA, GL_UNSIGNED_BYTE, t.px.data());
		glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR), glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	}
	const Camera& c = hd_camera();
	const ImVec2 a(f.rx * k, f.ry * k), b((f.rx + f.rw) * k, (f.ry + f.rh) * k);
	struct Box { float x, y, w, h, far_; int pic; };
	std::vector<Box> all;
	for (const Tag& g : t.at) {
		float u, v, far_;
		if (!camera_project(c, g.ax, g.ay, land_height(f.map->land[f.z], g.ax, g.ay), u, v, far_)) continue;
		const float p = .5f / (tanf(c.fov / 2) * far_), W = t.pic[g.pic].w * k, H = t.pic[g.pic].h * k; // (a thing's picture stands there: camera_on_thing)
		u += (g.x - g.ax) * p / c.aspect, v -= (g.ay - g.y) * thing_height() * p;
		all.push_back({ a.x + u * (b.x - a.x) - W / 2, a.y + v * (b.y - a.y) - H / 2, W, H, far_, g.pic });
	}
	std::stable_sort(all.begin(), all.end(), [](const Box& p, const Box& q) { return p.far_ < q.far_; });
	for (size_t i = 1; i < all.size(); i++) {
		Box& o = all[i];
		const float y = o.y;
		for (size_t j = 0; j < i; j++)
			if (const Box& q = all[j]; o.x < q.x + q.w + k && q.x < o.x + o.w + k && o.y < q.y + q.h + k && q.y < o.y + o.h + k) o.y = q.y - o.h - 2 * k, j = (size_t)-1;
		if (y - o.y > 2.2f * o.h) o.y = y; // (too many)
	}
	ImDrawList* d = ImGui::GetBackgroundDrawList();
	d->PushClipRect(a, b);
	for (size_t i = all.size(); i--;) {
		const Box& o = all[i];
		const float x = roundf(o.x), y = roundf(o.y), e = 3 * k;
		if (x >= b.x || y >= b.y || x + o.w <= a.x || y + o.h <= a.y) continue;
		bool seen = true; // (no window over it)
		for (int n = 0; n < 4 && seen; n++) seen = picture_is_map(std::clamp(n & 1 ? x + o.w : x, a.x + 1, b.x - 2) / ImGui::GetIO().DisplaySize.x, std::clamp(n & 2 ? y + o.h : y, a.y + 1, b.y - 2) / ImGui::GetIO().DisplaySize.y);
		if (!seen) continue;
		d->AddRectFilled(ImVec2(x + e, y + o.h), ImVec2(x + o.w + e, y + o.h + e), IM_COL32(0, 0, 0, 110));
		d->AddRectFilled(ImVec2(x + o.w, y + e), ImVec2(x + o.w + e, y + o.h), IM_COL32(0, 0, 0, 110));
		const TagPic& p = t.pic[o.pic];
		d->AddImage((ImTextureID)(intptr_t)tex, ImVec2(x, y), ImVec2(x + o.w, y + o.h), ImVec2(0, (float)p.y / t.h), ImVec2((float)p.w / TAGS_W, (float)(p.y + p.h) / t.h));
	}
	d->PopClipRect();
}

// What the player saved, and the ways to share it (share.cpp)
static Config s_before; // the first change of all settings at once: Undo goes back there
static bool s_undo;
static char s_name[256];
static std::string s_said; // how the last button went
static const std::vector<std::string>& saved() // (looked at once a second: players may put files there)
{
	static std::vector<std::string> list;
	static DWORD at_;
	if (const DWORD now = GetTickCount(); !at_ || now - at_ > 1000 || s_said.empty()) list = share_list(), at_ = now | 1;
	return list;
}
static void name_is(const std::string& n) { strncpy_s(s_name, n.c_str(), _TRUNCATE); }
static void took(int n, const Config& was, const std::string& name) // after config_read
{
	if (n > 0 && !s_undo) s_before = was, s_undo = true;
	s_said = n > 0 ? T("These settings are on now") + (name.empty() ? "" : ": " + name)
		: n == -1 ? T("This code isn't complete. Copy all of it, from H3D: to its end") : n == -2 ? T("That didn't work (see the log)") : T("No Heroes3D settings in there");
	if (n > 0 && !name.empty()) name_is(name);
}
static void load(const std::string& name) { const Config was = cfg; const int n = share_load(name); took(n, was, name); }
static void share_tab()
{
	static std::string sure; // the one to delete
	const std::string name = share_name(s_name);
	const auto& list = saved();
	const bool there = std::any_of(list.begin(), list.end(), [&](const std::string& s) { return !_stricmp(s.c_str(), name.c_str()); });
	ImGui::TextDisabled("%s", T("Your own"));
	bool go = ImGui::InputTextWithHint("##name", T("Give your settings a name"), s_name, sizeof s_name, ImGuiInputTextFlags_EnterReturnsTrue);
	ImGui::SameLine();
	ImGui::BeginDisabled(name.empty());
	go |= ImGui::Button(there ? T("Replace") : T("Save"));
	ImGui::EndDisabled();
	if (go && !name.empty()) {
		const bool ok = share_save(name);
		s_said.clear(), saved();
		s_said = ok ? T("Saved") + (": " + name) : T("That didn't work (see the log)");
	}
	if (!list.empty()) {
		const float line = ImGui::GetFrameHeightWithSpacing();
		ImGui::BeginChild("saved", ImVec2(0, line * std::min<size_t>(list.size(), 8)));
		for (const std::string s : std::vector<std::string>(list)) {
			ImGui::PushID(s.c_str());
			if (ImGui::Button(T("Load"))) load(s), sure.clear();
			ImGui::SameLine();
			if (ImGui::Button(sure == s ? T("Really delete?") : T("Delete"))) {
				if (sure != s) sure = s;
				else { const bool ok = share_delete(s); sure.clear(), s_said.clear(), saved(), s_said = ok ? T("Deleted") + (": " + s) : T("That didn't work (see the log)"); }
			}
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(s.c_str());
			ImGui::PopID();
		}
		ImGui::EndChild();
	}
	ImGui::Separator();
	ImGui::TextDisabled("%s", T("Share with others"));
	ImGui::BeginDisabled(share_window());
	if (ImGui::Button(T("Copy code"))) ImGui::SetClipboardText(config_code().c_str()), s_said = T("Copied. Paste it into a chat, a post or a comment");
	ImGui::SameLine();
	if (ImGui::Button(T("Paste code"))) { const Config was = cfg; const char* c = ImGui::GetClipboardText(); const int n = config_read(c ? c : "", false); took(n, was, ""); }
	ImGui::SameLine();
	if (ImGui::Button(T("Export file..."))) s_said = share_ask(true, name.empty() ? "Heroes3D settings" : name) ? " " : T("That didn't work (see the log)");
	ImGui::SameLine();
	if (ImGui::Button(T("Import file..."))) s_said = share_ask(false, "") ? " " : T("That didn't work (see the log)");
	ImGui::EndDisabled();
	ImGui::TextDisabled("%s", T("Code and file have the look only. Window, frame rate, text and upscaling stay as each player has them"));
	ImGui::TextUnformatted(s_said.empty() ? " " : s_said.c_str());
}

void menu_frame(int w, int h, float fps, const World* on, float k) // (the renderer's thread) into the bound framebuffer
{
	const int oldMode = cfg.window_mode;
	if (rt_dlss5_came()) { // the player said yes to it: on, with what it needs
		cfg.dlss5 = 1;
		if (!cfg.dlss) cfg.dlss = 1;
		if (cfg.upscaler == 2) cfg.upscaler = 0;
		if (!g_menu) config_save();
	}
	const bool fight = on && on->battle && !on->battle->labels.empty(), named = on && !on->battle && on->tags;
	{
		std::string name;
		bool out;
		const Config was = cfg;
		if (const int n = share_answer(name, out); n != -9) {
			if (out && n > 0) s_said = T("Exported");
			else s_said.clear(), saved(), took(n, was, name); // (it is on the list now)
			if (!g_menu) config_save();
		}
	}
	if (!g_menu && !fight && !named && !lettering_visible() && !cfg.perf_overlay) return;
	std::lock_guard<std::mutex> l(s_mx);
	const float scale = std::clamp(h / 1080.f, 1.f, 4.f);
	const bool resize = !s_ready || scale != s_ui || s_text != cfg.clear_text || s_type != cfg.truetype;
	if (!s_ready) {
		ImGui::CreateContext();
		ImGui::GetIO().IniFilename = nullptr;
		if (g_test) { // (the clipboard is the user's)
			static std::string clip;
			ImGui::GetIO().SetClipboardTextFn = [](void*, const char* t) { clip = t; logf("clipboard: %s", t); };
			ImGui::GetIO().GetClipboardTextFn = [](void*) { return clip.c_str(); };
		}
		ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
		fonts(scale);
		ImGui_ImplOpenGL3_Init("#version 460 core");
		s_ready = true;
	} else if (resize) fonts(scale);
	ImGuiIO& io = ImGui::GetIO();
	io.DisplaySize = ImVec2((float)w, (float)h);
	static LARGE_INTEGER last;
	LARGE_INTEGER q, hz;
	QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
	io.DeltaTime = std::clamp(float(q.QuadPart - last.QuadPart) / hz.QuadPart, 1e-4f, .2f);
	last = q;
	if (!g_test && g_hwnd) GetCursorPos(&s_mouse), ScreenToClient(g_hwnd, &s_mouse), s_mouse.x -= g_out_x, s_mouse.y -= g_out_y; // (the game looks at its messages 16 times a second)
	io.AddMousePosEvent((float)s_mouse.x, (float)s_mouse.y);
	ImGui_ImplOpenGL3_NewFrame();
	io.Fonts->ClearTexData(); // (the graphics card has it; a 32-bit game needs the room)
	ImGui::NewFrame();
	lettering_draw(w, h);
	if (fight) labels(*on, w, h);
	if (named) tags(*on, k);
	if (cfg.perf_overlay) {
		char text[128];
		int n = sprintf_s(text, "%.0f fps   %.1f ms   %d x %d", fps, 1000 / std::max(fps, 1.f), w, h), w3, h3;
		if (hd_size(w3, h3); world_gpu_ms() > 0) sprintf_s(text + n, sizeof text - n, "   3D: %d x %d in %.1f ms", w3, h3, world_gpu_ms());
		// A draw list has no hit box and cannot take keyboard focus.
		auto* draw = ImGui::GetBackgroundDrawList();
		const ImVec2 size = ImGui::CalcTextSize(text);
		const float pad = 6 * scale;
		draw->AddRectFilled({pad, pad}, {size.x + 3*pad, size.y + 3*pad}, IM_COL32(0,0,0,190), 3*scale);
		draw->AddText({2*pad, 2*pad}, IM_COL32_WHITE, text);
	}
	if (!g_menu) { ImGui::Render(), ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData()); return; }
	ImGui::SetNextWindowPos(ImVec2(w * .5f, h * .5f), ImGuiCond_Appearing, ImVec2(.5f, .5f));
	bool open = true;
	if (ImGui::Begin("Heroes3D", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextDisabled(T("%.0f fps   Ctrl+O or Esc closes   Ctrl+Shift+O: HD on/off   Ctrl+Shift+F: fog of war   F4: full screen"), fps);
		ImGui::TextDisabled("%s", T(rt_status()));
		ImGui::SetNextItemWidth(220 * s_ui);
		if (ImGui::BeginCombo("##preset", T("Choose a graphics preset"))) {
			const char* names[] = { "Classic", "Classic HD", "Remastered", "Cinematic", "Ultra" };
			for (int i = 0; i < 5; i++) if (ImGui::Selectable(T(names[i]))) { if (!s_undo) s_before = cfg, s_undo = true; config_preset(i); }
			if (!saved().empty()) ImGui::Separator();
			for (const std::string s : std::vector<std::string>(saved())) if (ImGui::Selectable((s + "##own").c_str())) load(s);
			ImGui::EndCombo();
		}
		if (s_undo) {
			ImGui::SameLine();
			if (ImGui::Button(T("Undo"))) s_before.window_mode = cfg.window_mode, cfg = s_before, s_undo = false;
		}
		if (const int which = rt_offer()) {
			if (ImGui::Button(which == 1 ? T("Get NVIDIA DLSS (56 MB)") : T("Get AMD FSR (55 MB)"))) rt_get(which);
			ImGui::SameLine();
			ImGui::TextDisabled(which == 1 ? T("Sharper and faster. Once, from NVIDIA's GitHub page, under NVIDIA's licence") : T("Faster. Once, from AMD's GitHub page, under AMD's licence"));
		}
		auto add_dlss5 = [] {
			if (!rt_no_dlss5()) return;
			if (ImGui::Button(T("Add DLSS 5 file..."))) rt_get(3);
			ImGui::SameLine();
			ImGui::TextDisabled(T("Your own nvngx_dlssnr.dll: NVIDIA offers no download"));
		};
		ImGui::PushItemWidth(320 * s_ui);
		if (ImGui::BeginTabBar("tabs")) {
			bool tab = false;
			for (int i = 0; i < N_OPTS; i++) {
				const Opt o = g_polish ? pl::translate(OPTS[i]) : OPTS[i];
				if (!o.key) {
					if (tab) ImGui::EndTabItem();
					tab = ImGui::BeginTabItem(o.label);
					if (tab && !strcmp(o.label, "DLSS 5")) add_dlss5();
					continue;
				}
				if (!tab) continue;
				ImGui::PushID(i); // (some labels are there twice)
				if (o.items) ImGui::Combo(o.label, &(cfg.*o.i), o.items);
				else if (o.i && o.lo == 0 && o.hi == 1) {
					bool b = cfg.*o.i != 0;
					if (ImGui::Checkbox(o.label, &b)) cfg.*o.i = b;
				} else if (o.i) ImGui::SliderInt(o.label, &(cfg.*o.i), (int)o.lo, (int)o.hi, "%d", ImGuiSliderFlags_AlwaysClamp);
				else ImGui::SliderFloat(o.label, &(cfg.*o.f), o.lo, o.hi, o.hi >= 20 ? "%.0f" : "%.2f", ImGuiSliderFlags_AlwaysClamp);
				if (o.help && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", o.help);
				ImGui::PopID();
				if (o.i == &Config::dlss5) add_dlss5();
				if (o.i == &Config::battle && !battle_ready()) ImGui::TextDisabled(T("Not with this set of mods: one of them changes how battles are drawn (see the log)"));
			}
			if (tab) ImGui::EndTabItem();
			if (ImGui::BeginTabItem(T("Save and share"))) share_tab(), ImGui::EndTabItem();
			ImGui::EndTabBar();
		}
		ImGui::PopItemWidth();
		ImGui::Separator();
		if (ImGui::Button(T("Defaults"))) {
			if (!s_undo) s_before = cfg, s_undo = true;
			cfg = Config();
		}
		ImGui::SameLine();
		if (ImGui::Button(T("Close"))) open = false;
		ImGui::SameLine();
		ImGui::TextDisabled("%s", T("Saved when closed"));
	}
	ImGui::End();
	if (cfg.window_mode != oldMode) request_window_mode();
	if (!open) menu_open(false);
	ImGui::Render();
	ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}
