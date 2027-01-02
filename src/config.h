// Settings: h3hd.ini (menu.cpp reads, writes and shows them).
#pragma once
#include <string>
#include <vector>
struct Config {
	int town_light = 0; // weekly, day, evening
	float nr_stability = 0;
	int window_mode = 0;
	int era_hd = 0;
	int on = 1;               // off: the game's own picture
	int vsync = 1;
	int fps_limit = 0, background_fps = 30; // 0: none
	int dynamic_fps = 0;      // the 3D resolution goes down until the graphics card manages this; 0: off
	int perf_overlay = 0;
	int clear_text = 1;
	int truetype = 0;
	float render_scale = 1;   // 3D resolution relative to the window
	float pitch = 67, fov = 57, zoom = 1.06f; // the camera: degrees down, field of view, zoom
	int hero_center = 1;      // the hero in the middle of the screen when chosen or walking, also near the map's edge
	float edge_room = .6f;    // how far the view may go beyond the map: 0 hardly, 1 its edge to the middle of the screen
	float tall = 1.09f;           // things: 1 as they are drawn
	int smooth = 1;           // moving things and scrolling between two of the game's steps
	int animation_interp = 0;
	float underground = 0.08f;    // how dim it is down there: 0 as above ground, 1 a cave
	float sky = 0.79f;            // the light that isn't the sun's; it goes with the sun: at 0, night
	float sun = 1.27f, sun_elevation = 56, sun_azimuth = 177; // azimuth: clockwise from north
	int shadows = 2;          // sun shadow map: 0 off, 1 2048, 2 4096
	float shadow_strength = 0.46f, shadow_softness = 3.33f;
	float ao = 0.42f, ao_radius = 124, contact = 0.8f;
	float lights = 1.39f, bloom = 0.5f, shafts = 1.25f, haze = 1.5f;
	float exposure = 0.94f, contrast = 1.12f, saturation = 1.1f, dof = 0;
	int taa = 1;
	float sharpen = 0.27f;
	float detail = 1.71f;      // fine structure added to the ground
	int ground_3d = 1;        // the ground has a relief (relief.h)
	float cave_rock = .45f;      // how bright the top of a cave's solid rock is; 0: black, as in the game
	float ground_depth = 21, ground_light = 1.32f, ground_shadow = 1.86f, ground_hollows = .34f, ground_bumps = 3.08f, ground_own = .56f;
	int field_3d = 1;         // the same for battlefields, which one sees from lower down
	float field_depth = 6, field_light = .9f, field_shadow = .8f, field_hollows = .8f, field_bumps = 1.2f, field_own = .8f;
	int ground_quality = 2;   // of both
	float water_scale = 1, wave_height = 2.34f, foam = 2, water_clarity = 1.93f, mirror = 1.01f;
	float relief = 1.41f;
	float star_density = .5f, star_brightness = 1, star_twinkle = 1, star_motion = 1;
	int fog_smoke = 1; // over what isn't explored; 0 black, 1 clouds, 2 stars
	float map_mist = 0;
	int map_border = 0;
	float cloud_height = 70, cloud_light = 1, cloud_speed = 1; // over what isn't explored
	float volcano = 1.1f, volcano_height = 1.27f, volcano_width = 0.64f, volcano_puffs = 1.11f, volcano_speed = 0.92f, volcano_wind = 1.52f, volcano_glow = 1.77f; // the clouds out of the craters
	int battle = 1;           // battles in 3D
	int battle_aim = 0;       // the mouse means 0 the hex it is over, 1 the creature whose body it is over
	int mod_fields = 1;       // a mod's battlefield has its own painting around it
	int creature_interp = 0;
	float battle_pitch = 47, battle_fov = 66, battle_zoom = 0.82f, battle_tall = 1, battle_grass = 0.99f, battle_hexes = 2;
	int town = 1;             // towns in 3D
	float town_ui = 1;        // the town's windows and panel: 1 as the game has them, more: larger
	float town_size = 1;      // the town's picture on the screen: 1 all of it, less: smaller, in a black frame
	int map_filter = 0, battle_filter = 0, town_filter = 0; // how the art is enlarged: 0 Default (FSR 1), 1 Hermite, 2 ScaleFX, 3 Linear Sharper, 4 Cubic, 5 Lanczos, 6 super-xBR
	float town_sway = 1, town_follow = 1, town_dusk = .7f, town_sun = 0, town_life = 1, town_smoke = 1; // the camera's own movement, and with the mouse; evening on the last days; degrees; birds, snow, dust ..
	int week = 1;             // the sun moves with the day of the week
	int rt = 1, rt_shadows = 1, rt_ao = 1, rt_rays = 2;
	float rt_scale = 0.5f, rt_gi = 1.4f, rt_reflections = 1.53f, rt_ao_radius = 90;
	int dlss = 1;             // 1 DLAA, 2 quality .. (FSR has the same steps)
	int upscaler = 0;         // 0 DLSS if it's there, else FSR; 1 DLSS, 2 FSR
	int dlss5 = 0;            // the neural rendering model on the result (unofficial; the player brings nvngx_dlssnr.dll)
	float nr_strength = 0.94f, nr_colour = 1.98f, nr_guard = 6.37f, nr_intensity = 2.94f, nr_structure = 2.96f, nr_tone = 0.9f;
	int nr_style = 2, nr_preset = 2, nr_scale = 69;
	int debug = 0;
};
extern Config cfg;

struct Opt { const char *key, *label, *help; float lo, hi; int Config::*i; float Config::*f; const char* items; }; // key null: a heading
extern const Opt OPTS[];
extern const int N_OPTS;
void config_load();
void config_save();
bool config_set(const char* key, float v);
bool config_look(const Opt& o);                    // part of the look, which players share; else it belongs to this computer: window, frame rate, upscaling
std::string config_text(bool all);                 // as in h3hd.ini; all: also what belongs to this computer
std::string config_code();                         // the look in one line for a chat
int config_read(const std::string& t, bool all);   // such a text or code: how many settings it took. 0: none in there, -1: a code that isn't whole

extern bool g_polish; // the menu's language
extern int g_page;    // the code page of the game's texts, 0: not known

// share.cpp: the player's saved ones, by name
std::string share_name(const std::string& typed);
std::vector<std::string> share_list();
bool share_save(const std::string& name);
int share_load(const std::string& name); // config_read's answer
bool share_delete(const std::string& name);
bool share_ask(bool out, const std::string& name); // a window for a file: out of the game or into it
bool share_window();                               // it is open
int share_answer(std::string& name, bool& out);
void config_preset(int level); // 0 the game's own picture .. 4 everything; only what it looks like: camera, window, packs and upscaling stay
