// The settings: their table, h3hd.ini in the game's folder (ERA: Runtime\Heroes3D).
#include "h3hd.h"
#include "config.h"
#include "version.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

Config cfg;
bool g_polish;
#define I(k, label, help, lo, hi, items) { #k, label, help, lo, hi, &Config::k, nullptr, items }
#define F(k, label, help, lo, hi) { #k, label, help, lo, hi, nullptr, &Config::k, nullptr }
#define H(label) { nullptr, label, nullptr, 0, 0, nullptr, nullptr, nullptr }
const Opt OPTS[] = {
	H("Picture"),
	I(on, "HD picture", "Off: the game's own flat picture (Ctrl+Shift+O switches)", 0, 1, nullptr),
	I(window_mode, "Display mode", "F4 toggles the framed window. Borderless uses the current desktop resolution.", 0, 3, "Follow HD Mod\0Windowed\0Borderless\0Borderless (taskbar visible)\0"),
	I(era_hd, "ERA HD graphics", "Use matching artwork from era_hd.pack. Restart the game to apply changes.", 0, 1, nullptr),
	I(vsync, "V-sync", nullptr, 0, 1, nullptr),
	I(fps_limit, "FPS limit", "0: none. Ctrl+click to type a number", 0, 500, nullptr),
	I(background_fps, "FPS in the background", "While another program is in front; 0: as in front. Minimized the game draws nothing", 0, 120, nullptr),
	I(clear_text, "Clearer text", "Improves bitmap interface scaling, settings text and creature counts.", 0, 1, nullptr),
	I(truetype, "Texts in a Windows font", "The game's texts in Georgia, sharp at any window size. Letters that are part of a picture stay", 0, 1, nullptr),
	F(render_scale, "3D resolution", "Relative to the window", .5f, 2),
	I(dynamic_fps, "Resolution follows FPS", "Lowers the 3D resolution, down to half the window, until the graphics card manages this many FPS; 0: off. Not with DLSS or FSR", 0, 240, nullptr),
	I(dlss, "Upscaling", "NVIDIA DLSS (RTX cards) or AMD FSR; the button above gets their files", 0, 5, "Off\0Native\0Quality\0Balanced\0Performance\0Ultra performance\0"),
	I(upscaler, "Upscaler", "Automatic: DLSS if it can run, else FSR", 0, 2, "Automatic\0NVIDIA DLSS\0AMD FSR\0"),
	F(nr_stability, "Flicker reduction", "Stabilize scrolling and protect moving contours. Zero bypasses the filter.", 0, 1),
	I(dlss5, "DLSS 5 neural rendering", "Unofficial; needs your own copy of NVIDIA's nvngx_dlssnr.dll", 0, 1, nullptr),
	I(taa, "Anti-aliasing (TAA)", "When upscaling is off or missing", 0, 1, nullptr),
	F(sharpen, "Sharpening", nullptr, 0, 1),
	I(map_filter, "Map art filter", "How the adventure map's ground and objects are enlarged", 0, 6, "Default\0" "Hermite\0ScaleFX\0Linear Sharper\0Cubic\0Lanczos\0super-xBR\0"),
	I(smooth, "Smooth motion", "Heroes and scrolling between two of the game's steps", 0, 1, nullptr),
	I(animation_interp, "World animation", "Adventure objects, heroes, town buildings and battle effects. Leaves the game clock unchanged.", 0, 3, "Off\0" "2x\0" "4x\0Adaptive\0"),
	I(perf_overlay, "Show the frame rate", "In the corner, with the 3D resolution and its time on the graphics card", 0, 1, nullptr),
	H("Camera"),
	F(pitch, "Angle", "Degrees down", 28, 75),
	F(fov, "Field of view", "Larger: stronger perspective", 10, 60),
	F(zoom, "Zoom", "The mouse wheel over the map", .6f, 3),
	I(hero_center, "Hero in the middle", "The chosen hero stays in the middle of the screen while walking, also at the edges of the map", 0, 1, nullptr),
	F(edge_room, "Room beyond the map", "How far you can look past its edges. 0: hardly any, 1: until the edge is in the middle of the screen", 0, 1),
	F(tall, "Height of things", "1: as the artists drew them", .6f, 1.4f),
	H("Battles"),
	I(battle, "Battles in 3D", "Off: the game's own picture", 0, 1, nullptr),
	I(battle_aim, "Mouse points at", "Hexes: the one under the cursor, as in the original game. Creatures: their whole body, also where it hides the hexes behind it", 0, 1, "Hexes\0Creatures\0"),
	I(creature_interp, "Creature animation", "Adds poses between creature frames without changing combat speed. Adaptive follows the render frame rate.", 0, 3, "Off\0" "2x\0" "4x\0Adaptive\0"),
	I(mod_fields, "Battlefields of mods", "On: with the background their artists painted. Off: our own land grows around them", 0, 1, nullptr),
	I(battle_filter, "Art filter", "How the creatures, the obstacles and the ground are enlarged", 0, 6, "Default\0" "Hermite\0ScaleFX\0Linear Sharper\0Cubic\0Lanczos\0super-xBR\0"),
	F(battle_pitch, "Camera angle", "Middle mouse button turns the view, twice puts it back; the wheel zooms", 15, 75),
	F(battle_fov, "Field of view", nullptr, 15, 70),
	F(battle_zoom, "Zoom", nullptr, .6f, 3),
	F(battle_tall, "Height of things", "Creatures, heroes, obstacles: 1 as the artists drew them, from every angle", .6f, 1.6f),
	F(battle_hexes, "Hexagons", "How strongly the grid and reachable hexes shine", 0, 2),
	F(battle_grass, "Grass", nullptr, 0, 2),
	I(field_3d, "3D ground", "The battlefield's ground gets a relief: depth when the camera moves, light and shadows on every bump. The map has its own values, under Ground and water", 0, 1, nullptr),
	F(field_depth, "Depth (parallax)", "How far it goes down between the bumps, in the game's pixels. 0: only light and shadow", 0, 60),
	F(field_light, "Relief", "How strongly the sun and the fires shape the bumps", 0, 6),
	F(field_shadow, "Shadows of the bumps", nullptr, 0, 4),
	F(field_hollows, "Dark hollows", "Darker between the bumps, brighter on top", 0, 5),
	F(field_bumps, "Size of the bumps", "Small: sharp and gritty. Large: soft and broad", .25f, 8),
	F(field_own, "Stones, ripples, cracks", "What the artists had no pixels for, by the kind of ground. 0: only what they painted", 0, 4),
	H("Towns"),
	I(town, "Towns in 3D", "Off: the game's own picture. Towns that a mod paints stay as the mod shows them", 0, 1, nullptr),
	F(town_size, "Town size", "Less than 1: the whole town screen smaller, in the middle", .4f, 1),
	F(town_ui, "Window and panel size", "The building windows and the army panel in a town", 1, 2.5f),
	I(town_filter, "Art filter", "How the painting and its buildings are enlarged", 0, 6, "Default\0" "Hermite\0ScaleFX\0Linear Sharper\0Cubic\0Lanczos\0super-xBR\0"),
	F(town_sway, "Slow camera movement", "0: the camera stands still", 0, 2),
	F(town_follow, "Camera follows the mouse", "0: it doesn't", 0, 2),
	I(town_light, "Town lighting", nullptr, 0, 2, "Weekly cycle\0Day\0Evening\0"),
	F(town_dusk, "Evening", "How dark the last two days of the week get, with lit windows; 0: always day", 0, 1),
	F(town_sun, "Sun direction", "Turned from where each town's painter had it, degrees", -180, 180),
	F(town_life, "Birds, snow, embers", nullptr, 0, 2),
	F(town_smoke, "Smoke and mist", nullptr, 0, 2),
	H("Ray tracing"),
	I(rt, "Ray tracing", "Needs a card with DirectX ray tracing", 0, 1, nullptr),
	I(rt_shadows, "Traced sun shadows", nullptr, 0, 1, nullptr),
	I(rt_ao, "Traced ambient occlusion", nullptr, 0, 1, nullptr),
	F(rt_gi, "Bounced light", nullptr, 0, 2),
	F(rt_reflections, "Water reflections", nullptr, 0, 2),
	F(rt_ao_radius, "Occlusion reach", nullptr, 20, 300),
	I(rt_rays, "Rays per pixel", nullptr, 1, 8, nullptr),
	F(rt_scale, "Tracing resolution", nullptr, .25f, 1),
	H("DLSS 5"),
	F(nr_strength, "Strength", nullptr, 0, 2),
	F(nr_colour, "Colour", "How much of the model's colour (0: only its detail)", 0, 2),
	F(nr_guard, "Brightening cap", nullptr, 1, 8),
	I(nr_style, "Style", nullptr, 0, 2, "Default\0Natural\0Cinematic\0"),
	I(nr_preset, "Model preset", nullptr, 0, 3, nullptr),
	F(nr_intensity, "Intensity", nullptr, 0, 3),
	F(nr_structure, "Structure", nullptr, 0, 3),
	F(nr_tone, "Tone", nullptr, 0, 3),
	I(nr_scale, "Model resolution %", nullptr, 33, 100, nullptr),
	H("Light and shadow"),
	F(sun, "Sunlight", "0: night, only fires, magic and lamps give light", 0, 2),
	F(sky, "Sky light", "What the sun doesn't reach: lower for darker shadows, higher for a bright night", 0, 3),
	F(underground, "Underground darkness", "The map's second level and battles in caves, never brighter than the sunlight. 0: as bright as above ground, 1: a dim cave, 3: only fires, magic and lamps give light", 0, 3),
	F(sun_elevation, "Sun height", nullptr, 10, 85),
	F(sun_azimuth, "Sun direction", "Clockwise from the top of the map", 0, 360),
	I(shadows, "Sun shadows", nullptr, 0, 2, "Off\0Medium\0High\0"),
	F(shadow_strength, "Shadow strength", nullptr, 0, 1),
	F(shadow_softness, "Shadow softness", nullptr, .3f, 4),
	F(contact, "Contact shadows", "Where things meet the ground", 0, 1),
	F(ao, "Ambient occlusion", nullptr, 0, 2),
	F(ao_radius, "Occlusion size", nullptr, 10, 200),
	F(lights, "Fire and magic light", nullptr, 0, 3),
	F(relief, "Sprite relief", nullptr, 0, 2),
	H("Ground and water"),
	F(detail, "Ground detail", nullptr, 0, 2),
	I(ground_3d, "3D ground", "The map's ground gets a relief: depth when the camera moves, light and shadows on every bump. Battlefields have their own values, under Battles", 0, 1, nullptr),
	F(ground_depth, "Depth (parallax)", "How far it goes down between the bumps, in the game's pixels. 0: only light and shadow", 0, 60),
	F(ground_light, "Relief", "How strongly the sun and the fires shape the bumps", 0, 6),
	F(ground_shadow, "Shadows of the bumps", nullptr, 0, 4),
	F(ground_hollows, "Dark hollows", "Darker between the bumps, brighter on top", 0, 5),
	F(cave_rock, "Cave rock", "How bright the solid rock between the caves is. 0: black, as in the original game", 0, 3),
	F(ground_bumps, "Size of the bumps", "Small: sharp and gritty. Large: soft and broad", .25f, 8),
	F(ground_own, "Stones, ripples, cracks", "What the artists had no pixels for, by the kind of ground. 0: only what they painted", 0, 4),
	I(ground_quality, "Relief quality", "On the map and in battles; lower is faster", 0, 3, "Low\0Medium\0High\0Ultra\0"),
	F(wave_height, "Waves", nullptr, 0, 2.5f),
	F(water_scale, "Water scale", "Larger: broader waves and a pattern that repeats less often", .4f, 4),
	F(foam, "Foam", nullptr, 0, 2),
	F(water_clarity, "Water clarity", nullptr, .2f, 3),
	F(mirror, "Things in the water", "How clearly the water shows what stands at it and floats on it", 0, 2),
	H("Atmosphere"),
	F(exposure, "Exposure", nullptr, .5f, 2),
	F(contrast, "Contrast", nullptr, .7f, 1.5f),
	F(saturation, "Saturation", nullptr, 0, 2),
	F(bloom, "Bloom", nullptr, 0, 1.5f),
	F(shafts, "Sun shafts", nullptr, 0, 1.5f),
	F(haze, "Haze", nullptr, 0, 1.5f),
	I(fog_smoke, "Fog of war", "What lies over the unexplored (Ctrl+Shift+F: the next one)", 0, 2, "Black\0Clouds\0Starfield\0"),
	I(map_border, "Map border", nullptr, 0, 4, "None\0Stone and gold\0Walnut and brass\0Gilded ornaments\0Marble and silver\0"),
	F(map_mist, "Drifting ground mist", nullptr, 0, 1),
	F(cloud_height, "Cloud height", nullptr, 0, 160),
	F(cloud_light, "Cloud brightness", nullptr, .2f, 2),
	F(cloud_speed, "Cloud movement", nullptr, 0, 4),
	F(star_density, "Star density", "Starfield only. 0 hides all stars, 1 shows all.", 0, 1),
	F(star_brightness, "Star brightness", nullptr, 0, 3),
	F(star_twinkle, "Star twinkle", "Set to 0 for steady light.", 0, 1.75f),
	F(star_motion, "Star movement", "Set to 0 to keep stars in place.", 0, 3),
	F(volcano, "Volcano smoke", "How thick; 0: the painted one", 0, 2),
	F(volcano_height, "Its height", nullptr, .3f, 2.5f),
	F(volcano_width, "Its width", nullptr, .4f, 2.5f),
	F(volcano_puffs, "Its puffs", "0: a smooth column; more: billows like cauliflower", 0, 2),
	F(volcano_speed, "Its speed", nullptr, 0, 4),
	F(volcano_wind, "The wind in it", nullptr, 0, 3),
	F(volcano_glow, "Glow of the craters", nullptr, 0, 3),
	I(week, "The sun follows the week", "Morning on day 1, evening on day 7", 0, 1, nullptr),
	F(dof, "Depth of field", nullptr, 0, 2),
};
const int N_OPTS = sizeof OPTS / sizeof *OPTS;

static float get(const Config& c, const Opt& o) { return o.i ? (float)(c.*o.i) : c.*o.f; }
static bool put(Config& c, const Opt& o, float v)
{
	if (!(v == v)) return false;
	v = std::clamp(v, o.lo, o.hi);
	if (o.i) c.*o.i = (int)v; else c.*o.f = v;
	return true;
}
static const Opt* find(const char* key)
{
	for (const Opt& o : OPTS) if (o.key && !strcmp(o.key, key)) return &o;
	return nullptr;
}
bool config_set(const char* key, float v)
{
	if (!strcmp(key, "debug")) { cfg.debug = (int)v; return true; }
	const Opt* o = find(key);
	return o && put(cfg, *o, v);
}

// ---------------------------------------------------------------- to share
bool config_look(const Opt& o)
{
	static const char* const mine[] = { "on", "window_mode", "era_hd", "vsync", "fps_limit", "background_fps", "clear_text", "truetype", "render_scale", "dynamic_fps",
		"dlss", "upscaler", "dlss5", "nr_scale", "perf_overlay", "battle_aim", "town_size", "town_ui" };
	for (const char* k : mine) if (o.key && !strcmp(o.key, k)) return false;
	return o.key != nullptr;
}
std::string config_text(bool all)
{
	std::string t = all ? "; Heroes3D " V_TEXT ": Ctrl+O opens these settings in the game\n" : "; Heroes3D " V_TEXT ": in the game Ctrl+O, Save and share, Import file\n";
	char line[128];
	for (const Opt& o : OPTS) {
		if (!o.key) sprintf_s(line, "\n; %s\n", o.label);
		else if (all || config_look(o)) sprintf_s(line, "%s = %g\n", o.key, get(cfg, o));
		else continue;
		t += line;
	}
	return t;
}
// The code: "H3D:" and in base64 a 1, how many settings, each one's key (16 bits of a hash, so the table may change) and value
// (from -200 in hundredths, 16 bits), 16 bits of a hash of all that. No padding, and nothing in it that a chat would format.
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static uint16_t hash16(const void* p, size_t n)
{
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t*)p)[i]) * 16777619u;
	return (uint16_t)(h ^ h >> 16);
}
std::string config_code()
{
	std::string b = { 1, 0 };
	auto add = [&b](unsigned v) { b += (char)v, b += (char)(v >> 8); };
	for (const Opt& o : OPTS) if (config_look(o)) add(hash16(o.key, strlen(o.key))), add((unsigned)lround((get(cfg, o) + 200.) * 100)), b[1]++;
	add(hash16(b.data(), b.size()));
	std::string t = "H3D:";
	for (size_t i = 0; i < b.size(); i += 3) {
		const size_t n = std::min<size_t>(b.size() - i, 3);
		uint32_t v = 0;
		for (size_t j = 0; j < 3; j++) v = v << 8 | (j < n ? (uint8_t)b[i + j] : 0);
		for (size_t j = 0; j <= n; j++) t += B64[v >> (18 - 6 * j) & 63];
	}
	return t;
}
typedef std::vector<std::pair<const Opt*, float>> Values;
static bool decode(const char* p, Values& to) // (a chat may have broken the line, and what follows the code isn't ours)
{
	std::string b;
	uint32_t v = 0;
	int bits = 0;
	for (; *p && (b.size() < 2 || b.size() < (uint8_t)b[1] * 4u + 4); p++) {
		const char* d = strchr(B64, *p);
		if (!d) { if (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') continue; break; }
		v = v << 6 | (uint32_t)(d - B64), bits += 6;
		if (bits >= 8) bits -= 8, b += (char)(v >> bits);
	}
	auto u16 = [&b](size_t i) { return (uint16_t)((uint8_t)b[i] | (uint8_t)b[i + 1] << 8); };
	if (b.size() < 4 || b[0] != 1 || b.size() != (uint8_t)b[1] * 4u + 4 || u16(b.size() - 2) != hash16(b.data(), b.size() - 2)) return false;
	for (size_t i = 2; i + 4 < b.size(); i += 4)
		for (const Opt& o : OPTS) if (o.key && hash16(o.key, strlen(o.key)) == u16(i)) to.push_back({ &o, (float)(u16(i + 2) / 100. - 200) });
	return true;
}
int config_read(const std::string& t, bool all)
{
	Values got;
	const size_t code = t.find("H3D:");
	if (code != t.npos) { if (!decode(t.c_str() + code + 4, got)) return -1; }
	else for (size_t i = 0; i < t.size(); i = std::min(t.find('\n', i), t.size()) + 1) {
		char key[64];
		float v;
		const std::string line = t.substr(i, std::min<size_t>(t.find('\n', i) - i, 200));
		if (sscanf(line.c_str(), " %63[a-z0-9_] = %f", key, &v) == 2) if (const Opt* o = find(key)) got.push_back({ o, v });
	}
	Config c = cfg;
	int n = 0;
	// A whole set looks the same for everybody: what an older version didn't write yet is at its default. A few lines somebody typed change only those.
	if (code != t.npos || t.find("Heroes3D") != t.npos) for (const Opt& o : OPTS) if (config_look(o)) put(c, o, get(Config(), o));
	for (const auto& [o, v] : got) if (all || config_look(*o)) n += put(c, *o, v);
	if (n) cfg = c;
	return n;
}

// ---------------------------------------------------------------- the file
static std::string ini() { return g_own + "h3hd.ini"; }
void config_load()
{
	g_polish = GetPrivateProfileIntA("Global Settings", "Language", 0, (g_dir + "HotA_Settings.ini").c_str()) == 2;
	FILE* f = fopen(ini().c_str(), "r");
	if (!f) { // first start: at 4K the upscaler earns its keep, below that the native picture is sharper
		DEVMODEA m = { };
		m.dmSize = sizeof m;
		if (EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &m)) cfg.dlss = m.dmPelsHeight > 1500 ? 2 : 1;
	}
	if (!f) { config_save(); return; }
	char line[256], key[64];
	float v;
	while (fgets(line, sizeof line, f))
		if (sscanf(line, " %63[a-z0-9_] = %f", key, &v) == 2 && !config_set(key, v)) logf("ini: unknown setting %s", key);
	fclose(f);
}
void config_save()
{
	// Menu and window callbacks can both save. Never truncate the active file.
	static std::mutex saves;
	std::lock_guard<std::mutex> lock(saves);
	const std::string path = ini();
	char temp[MAX_PATH];
	if (!GetTempFileNameA(g_own.c_str(), "h3d", 0, temp)) {
		logf("ini: cannot create temporary file (%lu)", GetLastError());
		return;
	}
	FILE* f = fopen(temp, "w");
	if (!f) {
		logf("ini: cannot write %s", temp);
		DeleteFileA(temp);
		return;
	}
	fputs(config_text(true).c_str(), f);
	const bool written = !ferror(f);
	if (fclose(f) != 0 || !written) {
		logf("ini: write failed, keeping %s", path.c_str());
		DeleteFileA(temp);
		return;
	}
	// Keep the previous settings beside the INI. A first save has no backup.
	if (!CopyFileA(path.c_str(), (path + ".bak").c_str(), FALSE) && GetLastError() != ERROR_FILE_NOT_FOUND) {
		logf("ini: backup failed (%lu), keeping %s", GetLastError(), path.c_str());
		DeleteFileA(temp);
		return;
	}
	if (!MoveFileExA(temp, path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		logf("ini: replacement failed (%lu), keeping %s", GetLastError(), path.c_str());
		DeleteFileA(temp);
	}
}

void config_preset(int level)
{
	Config& c = cfg;
	c.on = c.battle = c.town = c.clear_text = level > 0;
	c.smooth = c.taa = level > 1;
	c.creature_interp = c.animation_interp = level > 1 ? 3 : 0;
	c.shadows = level > 1 ? 2 : 0;
	c.rt = c.rt_shadows = c.rt_ao = level > 2;
	c.rt_scale = level > 3 ? 1 : .5f;
	c.rt_rays = level > 3 ? 4 : 2;
	c.town_sway = level < 2 ? 0 : level == 2 ? .35f : 1;
	c.town_life = c.town_smoke = level < 2 ? 0 : level == 2 ? .65f : 1;
	c.bloom = level < 2 ? 0 : level == 2 ? .25f : .5f;
	c.haze = level < 2 ? 0 : level == 2 ? .6f : 1.5f;
	c.dof = level > 2 ? .2f : 0;
	c.ground_3d = c.field_3d = level > 1;
	c.ground_quality = level > 2 ? level - 1 : 0;
}
