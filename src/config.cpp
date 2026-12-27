// The settings: their table, h3hd.ini in the game's folder (ERA: Runtime\Heroes3D).
#include "h3hd.h"
#include "config.h"
#include <algorithm>

Config cfg;
#define I(k, label, help, lo, hi, items) { #k, label, help, lo, hi, &Config::k, nullptr, items }
#define F(k, label, help, lo, hi) { #k, label, help, lo, hi, nullptr, &Config::k, nullptr }
#define H(label) { nullptr, label, nullptr, 0, 0, nullptr, nullptr, nullptr }
const Opt OPTS[] = {
	H("Picture"),
	I(on, "HD picture", "Off: the game's own flat picture (Ctrl+Shift+O switches)", 0, 1, nullptr),
	I(window_mode, "Display mode", "F4 toggles the framed window. Borderless uses the current desktop resolution.", 0, 3, "Follow HD Mod\0Windowed\0Borderless\0Borderless (taskbar visible)\0"),
	I(era_hd, "ERA HD graphics", "Use matching artwork from era_hd.pack. Restart the game to apply changes.", 0, 1, nullptr),
	I(vsync, "V-sync", nullptr, 0, 1, nullptr),
	I(ui_text, "Clearer text", "Improves bitmap interface scaling, settings text and creature counts.", 0, 1, nullptr),
	F(render_scale, "3D resolution", "Relative to the window", .5f, 2),
	I(dlss, "Upscaling", "NVIDIA DLSS (RTX cards) or AMD FSR; the button above gets their files", 0, 5, "Off\0Native\0Quality\0Balanced\0Performance\0Ultra performance\0"),
	I(upscaler, "Upscaler", "Automatic: DLSS if it can run, else FSR", 0, 2, "Automatic\0NVIDIA DLSS\0AMD FSR\0"),
	I(dlss5, "DLSS 5 neural rendering", "Unofficial; needs your own copy of NVIDIA's nvngx_dlssnr.dll", 0, 1, nullptr),
	I(taa, "Anti-aliasing (TAA)", "When upscaling is off or missing", 0, 1, nullptr),
	F(sharpen, "Sharpening", nullptr, 0, 1),
	I(map_filter, "Map art filter", "How the adventure map's ground and objects are enlarged", 0, 2, "Default\0" "Anime4K\0ScaleFX\0"),
	I(smooth, "Smooth motion", "Heroes and scrolling between two of the game's steps", 0, 1, nullptr),
	H("Camera"),
	F(pitch, "Angle", "Degrees down", 28, 75),
	F(fov, "Field of view", "Larger: stronger perspective", 10, 60),
	F(zoom, "Zoom", "The mouse wheel over the map", .6f, 3),
	F(tall, "Height of things", "1: as the artists drew them", .6f, 1.4f),
	H("Battles"),
	I(battle, "Battles in 3D", "Off: the game's own picture", 0, 1, nullptr),
	I(creature_interp, "Creature animation", "Adds poses between creature frames without changing combat speed. Adaptive follows the render frame rate.", 0, 3, "Off\0" "2x\0" "4x\0Adaptive\0"),
	I(mod_fields, "Battlefields of mods", "On: with the background their artists painted. Off: our own land grows around them", 0, 1, nullptr),
	I(battle_filter, "Art filter", "How the creatures, the obstacles and the ground are enlarged", 0, 2, "Default\0" "Anime4K\0ScaleFX\0"),
	F(battle_pitch, "Camera angle", "Middle mouse button turns the view, twice puts it back; the wheel zooms", 15, 75),
	F(battle_fov, "Field of view", nullptr, 15, 70),
	F(battle_zoom, "Zoom", nullptr, .6f, 3),
	F(battle_tall, "Height of things", "Creatures, heroes, obstacles: 1 as the artists drew them, from every angle", .6f, 1.6f),
	F(battle_hexes, "Hexagons", "How strongly the grid and reachable hexes shine", 0, 2),
	F(battle_grass, "Grass", nullptr, 0, 2),
	H("Towns"),
	I(town, "Towns in 3D", "Off: the game's own picture. Towns that a mod paints stay as the mod shows them", 0, 1, nullptr),
	I(town_filter, "Art filter", "How the painting and its buildings are enlarged", 0, 2, "Default\0" "Anime4K\0ScaleFX\0"),
	F(town_sway, "Slow camera movement", "0: the camera stands still", 0, 2),
	F(town_follow, "Camera follows the mouse", "0: it doesn't", 0, 2),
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
	F(wave_height, "Waves", nullptr, 0, 2.5f),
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

static float get(const Opt& o) { return o.i ? (float)(cfg.*o.i) : cfg.*o.f; }
bool config_set(const char* key, float v)
{
	if (!strcmp(key, "debug")) { cfg.debug = (int)v; return true; }
	for (const Opt& o : OPTS)
		if (o.key && !strcmp(o.key, key)) {
			if (!(v == v)) return false;
			v = std::clamp(v, o.lo, o.hi);
			if (o.i) cfg.*o.i = (int)v; else cfg.*o.f = v;
			return true;
		}
	return false;
}
static std::string ini() { return g_own + "h3hd.ini"; }
void config_load()
{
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
	FILE* f = fopen(ini().c_str(), "w");
	if (!f) { logf("can't write %s", ini().c_str()); return; }
	fprintf(f, "; Heroes3D: Ctrl+O opens these settings in the game\n");
	for (const Opt& o : OPTS)
		if (!o.key) fprintf(f, "\n; %s\n", o.label);
		else fprintf(f, "%s = %g\n", o.key, get(o));
	fclose(f);
}
