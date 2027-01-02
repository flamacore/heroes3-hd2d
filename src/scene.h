// What one drawing of the adventure map looks like, handed from the game's thread to the renderer's.
// The map: X east, Y south, Z up, all in the game's pixels, 32 a tile. The game shows the ground from straight above and
// what stands on it from the front and above: the point X, Y at the height Z is drawn at X, Y - Z.
#pragma once
#include "h3hd.h"
#include <algorithm>
#include <atomic>
#include <memory>

enum { FX_HERO = 1, FX_GLOW = 2, FX_FLAT = 4, FX_ACTIVE = 8, FX_PATH = 16, FX_LAMP = 32, FX_SOFT = 64 }; // (128: mirrored)
struct Spr {
	float x, y;             // the whole picture's left edge, and its lower edge: the south side of its lowest row of tiles
	uint16_t u, v, w, h;    // the pixels it has, in the atlas
	int16_t ox, oy;         // their left and lower edge in the whole picture
	uint8_t layer, fx;
	uint16_t shape;         // Shape: what of it is how deep
	uint16_t type;          // the game's number for this kind of object
	uint32_t uid;           // the same thing in the next drawing; 0: unknown
	float ex, ey, emit;     // the middle of its glowing pixels (whole picture, y up), how many
	uint32_t glow;          // and their colour
	float ax, ay, scale;    // the point of the ground it stands on, how much larger than its picture (0: 1)
	uint32_t line;          // an outline of this colour (ABGR); 0: none
	float turn;             // battles: 1: it turns toward the camera, around its point; more: and stands that much higher
	uint8_t vent;           // 1 + which of VENTS
	// Animation identity only. The renderer never dereferences the game's DEF pointer.
	uint32_t creature_def;
	uint16_t group, frame, frame_count;
	bool adventure;
	bool hdStack;
	bool under;             // lies flat, below the rivers and roads
    bool windmill;
    // Fixed building silhouette, in atlas coordinates. Layer plus one, zero if absent.
    uint16_t baseU, baseV, baseLayer;
};
// the volcanoes: the crater in the whole picture (y down), its radius and that of the cloud above, how high it gets, how thick;
// the rows above cut are painted smoke, which makes room for ours
struct Vent { char name[13]; float x, y, r0, r1, h, thick; int cut; };
inline constexpr Vent VENTS[] = {
	{ "avlvol50.def", 91, 99, 11, 34, 150, 1, 84 }, { "avlvol30.def", 27, 45, 4, 16, 92, .9f, 42 }, { "zwvolc1.def", 85, 34, 4.5f, 17, 96, .9f, 29 }, // (WoG's)
	{ "avlvol10.def", 33, 38, 6, 13, 58, .45f, 0 }, { "avlvol20.def", 40, 17, 4, 11, 54, .45f, 0 }, { "avlvol40.def", 48, 17, 6, 14, 66, .45f, 0 },
};
constexpr int MAX_VENTS = 16; // seen at once
constexpr int SHAPE = 32;   // a picture's depth: SHAPE x SHAPE, row 0 the lowest; front and back of the thing, px north of its lower edge; where this column of it touches the ground
struct Shape { uint8_t d[SHAPE * SHAPE][3]; uint16_t w, h, foot; }; // w, h: the whole picture; foot: the lowest of where it touches
inline float shape_at(const Shape& s, float u, float v, int back) // = the texture's bilinear look
{
	u = std::clamp(u * SHAPE - .5f, 0.f, SHAPE - 1.f), v = std::clamp(v * SHAPE - .5f, 0.f, SHAPE - 1.f);
	const int x = std::min((int)u, SHAPE - 2), y = std::min((int)v, SHAPE - 2);
	const float f = u - x, g = v - y;
	auto q = [&](int i, int j) { return (float)s.d[(y + j) * SHAPE + x + i][back]; };
	return (q(0, 0) * (1 - f) + q(1, 0) * f) * (1 - g) + (q(0, 1) * (1 - f) + q(1, 1) * f) * g;
}
inline uint32_t pic_key(int u, int v, int layer) { return (uint32_t)u | (uint32_t)v << 13 | (uint32_t)layer << 26; } // one picture in the atlas
struct SprUpload { uint16_t u, v, w, h; uint8_t layer; std::vector<uint32_t> px; };

enum { LIQ_NONE = 255, LIQ_WATER = 64, LIQ_LAVA = 96, LIQ_MUD = 128, LIQ_ICE = 160 }; // alpha of the ground's pixels; 0: nothing there
enum { T_DIRT, T_SAND, T_GRASS, T_SNOW, T_SWAMP, T_ROUGH, T_CAVE, T_LAVA, T_WATER, T_ROCK, T_HIGH, T_WASTE };
struct Land {               // one level's surface (terrain.cpp)
	int w = 0, h = 0;       // height: a value every 8 px
	std::vector<float> z;
	int sw = 0, sh = 0;     // px into the water (negative: to the shore), a value every 4 px
	std::vector<float> shore;
	std::vector<int8_t> flow; // which way its rivers run there (x, y; 127: 1); empty: it has none
};
enum { M_OAK, M_PINE = 3, M_ROCK = 6, M_DEAD = 9, M_WILLOW = 11, M_PALM = 13, M_BUSH = 15, M_SPIKE = 17, M_CACTUS = 19, M_CRYSTAL, M_TORCH, M_LAMP, M_COUNT };
struct Plant { float x, y, z, turn, r, g, b, size; int kind; };
struct MapData {
	uint32_t id = 0;
	int w = 0, h = 0, levels = 1; // tiles
	std::vector<uint16_t> cell;   // 4 a tile: land, river, road (index into px + 1, bits 14 and 15: mirrored along x, y), kind of land
	int n = 0;
	std::vector<uint32_t> px;     // 32 x 32 each
	Land land[2];
	// a battlefield: the game's picture of it lies at ox, oy, seen from above but for its top, which is the horizon
	std::vector<uint32_t> paint;  // PAINT_W x PAINT_H, ABGR; empty: this is the adventure map
	int ox = 0, oy = 0, ground = 0, special = -1; // T_.., the game's magic grounds
	int siege = 0;          // 1 + which kind of town
	int deck = 0; // 1: aboard a ship, 2: on two ships side by side
	std::vector<Plant> plants;    // what stands around (nature.cpp)
	float sky[2][3] = {}, rock[4] = {}; // colours: overhead, at the horizon; of the mountains, how much snow is on them
	uint32_t avg = 0;             // the ground's
	int top = 90;                 // the row of the picture where the ground begins
	std::vector<uint32_t> back;   // PAINT_W wide, XRGB: what a mod's battlefield has painted behind that, and more sky; empty: ours grows there
	bool moonlit = false;         // painted at night: its snow isn't white
};
constexpr int PAINT_W = 800, PAINT_H = 556;
constexpr float SHIP_Y = 262; // the middle of a ship along x, 350 to each side
inline float ship_gap(int side, float y) { const float t = std::clamp((230 - y) / 330, 0.f, 1.f); return 396 + side * (13.f + 24 * t * t * (3 - 2 * t)); } // two ships: where each ends
struct Siege { int ship = 0; int town = -1, gate = 3; uint8_t part[18] = {}; uint32_t flag = 0; }; // the walls of a town: which town's, the gate (3 shut, 2 opening, 1 open, 0 broken), its parts (0 destroyed, 1 damaged) in the game's order, whose
struct Label { float x, y, hp; int n; uint32_t col; }; // the number of creatures: at this point of the ground
struct Battle {
	uint8_t hex[17 * 11] = {}; // 1 can be reached, 2 under the mouse, 4 marked by the game; the creature under the mouse: battle.cpp's s_reach
	bool grid = false;
	std::vector<Label> labels;
	Siege siege;
};
// a town (town.cpp): its painting, 800 x 374, taken apart by depth, and its buildings' own pictures. Its world: a unit is a pixel
// of the painting's lowest row; the painting's camera stands at 400, 0
constexpr int TOWN_W = 800, TOWN_H = 374, TOWN_X0 = 240, TOWN_Y0 = 40, TOWN_MW = 1280, TOWN_MH = 680; // our land goes on around it: its corner in the maps, their size
struct TownGlow { float x, y, n; uint32_t col; bool lamp; };
struct TownLamp { uint8_t id, len, who, n; int16_t x, y; }; // a row of a window's pixels, in its building's picture (255: the painting); n: which window
struct TownLand { std::vector<TownLamp> lamps; std::vector<TownGlow> glow; std::vector<uint32_t> paint, sky, paint2; std::vector<uint16_t> deep, deep2; std::vector<uint8_t> flow; float up[3], low[3], ground[3]; }; // ABGR; depth (log2 / 5), sky, water, lamps; 2: what's behind the edges; colours: overhead, at the horizon, of the ground
struct TownPic { std::vector<uint32_t> px; std::vector<TownGlow> glow; }; // premultiplied ABGR, from the top; what shines on it: how many pixels, by itself or a lamp when it's dark
struct TownPart { int id, x, y, w, h, soft; bool over, burns; double since; std::shared_ptr<const TownPic> pic; std::shared_ptr<const std::vector<uint16_t>> deep; }; // soft: 1 some of it is smoke, 2 all see-through; burns: what's bright on it shines; since: just built (0: long ago); deep: depth, lamps, how thick, 0
struct Town { uint32_t id = 0, set = 0; int type = 0; std::shared_ptr<const TownLand> land; std::vector<TownPart> parts; }; // set: another one when buildings came or went
struct TownView { float s, row, sin, cos, eye; }; // window pixels per painting pixel; the painting's row at the window's middle, its camera's pitch and height
void make_land(MapData& m, int level);
float land_height(const Land& l, float x, float y);
bool land_check(); // (tests)

struct Tag { float x, y, ax, ay; int pic; }; // the middle of a mod's label in the game's own picture, the foot of what it names (map px)
struct TagPic { int y, w, h; };
struct Tags { std::vector<Tag> at; std::vector<TagPic> pic; int h = 0; std::vector<uint32_t> px; }; // the labels' pictures, one below the other, TAGS_W wide (XRGB)
constexpr int TAGS_W = 512;

struct World {              // one drawing of the map
	uint32_t no = 0;
	double t = 0;           // seconds
	std::shared_ptr<const MapData> map;
	int z = 0;              // level
	float cx = 0, cy = 0;   // the middle of the game's own view
	int rx = 0, ry = 0, rw = 0, rh = 0; // where that is on the game's screen
	std::vector<Spr> spr;   // in drawing order: what lies on the ground, what stands, the path
	int flats = 0, stands = 0;
	std::vector<uint8_t> fog; // a tile each, 255: not explored
	int day = 1;            // of the week
	int wx = 0, wy = 0, wn = 0, wm = 0; // the tiles gathered
	std::shared_ptr<const Battle> battle; // a battle instead of the map
	std::shared_ptr<const Town> town;     // or a town
	bool hero = false;      // one is selected:
	float hx = 0, hy = 0;
	std::shared_ptr<const Tags> tags; // null: none
};
constexpr uint32_t KEY = 0xff00ff; // in the game's picture: the map goes here (a dialog's shadow over it: darker)
constexpr int ATLAS = 4096, ATLAS_LAYERS = 3, MAX_SHAPES = 2048;

// record.cpp
struct Img { uint16_t u = 0, v = 0, w = 0, h = 0; int16_t ox = 0, oy = 0; uint8_t layer = 0; float ex = 0, ey = 0, emit = 0; uint32_t glow = 0; bool hdStack = false; }; // in the atlas; ox .. glow: as in Spr
Img atlas_add(const uint32_t* px, int w, int h); // premultiplied ABGR, from the top
int shape_add(const Shape& s);             // its number, for shape_live
inline int shape_slot(int n) { return n % 2048; }
bool shape_live(int n);
extern std::atomic<int> g_atlas_layers;    // of ATLAS_LAYERS, as many as there was room for
extern int g_atlas_gen;                    // counts the times the atlas started over
uint32_t scene_no();
double now();
void scene_publish(std::shared_ptr<World> w);
bool tag_blit(const char* pic, int sx, int sy, int w, int h, const void* to, int x, int y);
bool record_init();                        // (the game's thread) hooks, once the other mods have theirs; false: not the game I know
struct PanelMove { int x, y, w, h, dx, dy; };
void record_panel(int x, int y, int w, int h, int dstX, int dstY);
const std::vector<PanelMove>& picture_panels(); // during scene_picture, under the recorder lock
struct WindowAt { int x, y, w, h; };
const std::vector<WindowAt>& picture_windows(); // the game's in that picture, the same way
void record_picture(const uint32_t* px, int w, int h, int pitch); // the game shows a picture
std::shared_ptr<World> scene_latest();     // (any thread)
bool scene_hit(const World& w, const struct Camera& c, float u, float v, float& x, float& y); // (the game's thread) what stands at a point of the view: that pixel's place on the game's flat map
bool picture_is_map(float x, float y);     // (any thread) at a point of the picture (0..1): the map, nothing over it
bool scene_picture(uint32_t& no, int& w, int& h, bool& map, void (*take)(const uint32_t*, int, int)); // (renderer) the newest picture, if it's another than no
void scene_uploads(std::vector<SprUpload>& out, std::vector<std::pair<int, Shape>>& shapes, bool& reset);
extern bool g_map_shown;                   // the last picture has the map in it
extern POINT g_view_shift;                 // while a right click has its window: the view starts this many tiles off

// battle.cpp (the game's thread)
extern bool g_battle_shown;                // the last picture is a battle in 3D
void battle_init();
bool battle_ready();                       // no: some plugin has changed the game's drawing in a way I don't know, all battles stay flat
bool battle_on();                          // one is on the screen, and ours
void battle_picture(std::vector<uint32_t>& px, int w, int h); // rearranges the game's picture: the interface at the edges, the key elsewhere
bool atlas_solid(const Spr& s, int x, int y); // its picture there, from the lower left as we show it (the game's thread)
bool battle_mouse(int& x, int& y);         // a point of our picture: where the game has what's there
bool battle_drag(UINT m, WPARAM w, int x, int y); // the camera's: middle button, wheel

struct Camera;
// town.cpp (the game's thread)
extern bool g_town_panel;                  // its panel is there, no window takes its place
struct TownWin { int x, y, w, h; };         // a window over the town, in the game's pixels
extern TownWin g_town_win[8];
extern int g_town_nwin;
float town_win_scale(int W, int H);        // how large they are shown: what was asked for, as far as they fit
extern bool g_town_shown;                  // the last picture is a town in 3D
extern float g_mouse_u, g_mouse_v;         // where the mouse is in the window (0..1)
bool town_on();
void town_left(); // (frees its pictures)
void town_picture(std::vector<uint32_t>& px, int w, int h); // as battle_picture
bool town_mouse(int& x, int& y);
std::string town_spots();
TownView town_view(int rw, int rh);
void town_spot(const TownView& v, float x, float y, float d, float o[3]); // a point of the painting, that deep: its place
float town_depth(uint16_t v);
inline float town_depth(const TownLand& l, int x, int y) { return town_depth(l.deep[((size_t)std::min(y, TOWN_MH - 1) * TOWN_MW + std::min(x, TOWN_MW - 1)) * 4]); }
uint32_t town_colour(int x, int y); // (the renderer's) of 16 x 16 pixels of the maps
Camera town_camera(const World& w, double now); // (the renderer's)
bool town_check();                         // (tests)

// camera.cpp: shared by the recorder (what is in sight), the renderer and the mouse
struct Camera {
	float tx, ty, tz;       // looks at
	float pitch, fov, dist; // radians, px
	float aspect;
	float yaw;              // radians, clockwise from north
};
struct BattleCam { float yaw, pitch, zoom, x, y; }; // turned by the mouse from the settings': radians, factor, px
extern BattleCam g_bcam, g_bcam_to; // eased
Camera battle_camera(const World& w);
bool camera_project(const Camera& c, float x, float y, float z, float& u, float& v, float& far_); // where a point is in the view (0..1), how far away
bool camera_on_thing(const Camera& c, float x, float y, float z, float u, float v, float& right, float& up, float& far_); // a point of the view on the picture of a thing that stands there: px of the picture from its foot
float thing_height();      // of a pixel of what stands, on the screen
extern float g_zoom;        // eases toward cfg.zoom
Camera camera_for(float cx, float cy, float ground, int rw, int rh);
void camera_edges(Camera& c, int w, int h, float room); // keeps the view from being half beyond a map of w x h tiles; room: 0 hardly any clouds in view, 1 as far as the game goes
float camera_held(float v, float ours, float home, float ours_home, float hero); // one axis of the view with the hero in its middle
bool camera_check();
void camera_window(const Camera& c, int& x0, int& y0, int& x1, int& y1); // tiles
void camera_ray(const Camera& c, float u, float v, float e[3], float d[3]); // from the eye through a point of the view (0..1)
bool camera_pick(const Camera& c, const Land& l, float u, float v, float& x, float& y); // the ground under a point of the view (0..1)

// input.cpp
void full_screen_init();
int* hd_var(const char* name);
void input_init(bool known);
void request_window_mode();
bool window_message(UINT m, WPARAM w, LPARAM l); // ours

// menu.cpp
extern bool g_menu;
void menu_open(bool on);
bool menu_message(UINT m, WPARAM w, LPARAM l);
void menu_frame(int w, int h, float fps, const World* on, float k); // on: with the numbers of its creatures, or its labels; k: window pixels per pixel of the game's picture
