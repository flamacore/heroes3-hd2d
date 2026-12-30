// OpenGL helpers and the renderer's thread.
#pragma once
#define GLEW_STATIC
#include "scene.h"
#include "config.h"
#include <GL/glew.h>
#include <GL/wglew.h>
#include <initializer_list>
#include <utility>

struct Target {
	GLuint fbo = 0, tex[8] = {}, depth = 0;
	GLenum fmt[8] = {}, depth_fmt = 0;
	int n = 0, w = 0, h = 0;
	void resize(int w, int h);
};
float world_gpu_ms(bool again = false);  // the 3D picture on the graphics card, smoothed (while something asks: gfx.cpp); again: start over
void hd_size(int& w, int& h);              // its size in pixels
GLuint gl_texture(GLenum kind, GLenum fmt, int w, int h, int n = 1, int levels = 1); // with its room; no gl_has: there was none
bool gl_has(GLuint texture);
GLuint gl_program(const char* name, std::initializer_list<std::pair<GLenum, std::string>> stages);
inline GLint L(GLuint p, const char* n) { return glGetUniformLocation(p, n); }

void gfx_active(bool active);               // the game is in front, or another program
void gfx_start();                          // the game's window is there
// lettering.cpp: the game's texts in a font of Windows, over its own letters
struct ImFont;
void lettering_init();                      // (the game's thread)
void lettering_fonts(ImFont* small_, ImFont* regular, ImFont* bold);
const uint32_t* lettering_prepare(const uint32_t* px, int w, int h); // the game's picture without the letters that lettering_draw will write
void lettering_draw(int w, int h);
bool lettering_visible();
bool lettering_ready();
void gfx_dump(const char* path, int what, bool wait = true); // (any thread) saves the next picture: 0 the screen, 1 + the layers under it
void gfx_record(const char* path, int n, float fps); // (test) a clip, raw; gfx_recording: pictures still to come
int gfx_recording();
double test_clock(double real); // (test; record.cpp) while a clip is recorded, time goes on picture by picture, for the game too
double test_skip(double s); // (test) so many seconds later; what time it is
DWORD WINAPI test_ms();
extern bool g_bare;
extern int g_out_w, g_out_h, g_out_x, g_out_y; // the picture's size, and its place in the window
extern int g_game_w, g_game_h;             // the size of the game's own picture
RECT picture_in(int w, int h);             // (input.cpp) its place in a window of that size

// hd.cpp (renderer's thread)
struct Inst { float a[4], b[4], c[4], d[4], e[4], f[4], base[4]; }; // = CARD_VS
void hd_init();
GLuint hd_render(const World& a, const World& b, float t, int w, int h, double now); // from a toward b, t 0..1
void hd_upload(const World& w);
void hd_layers(void (*save)(GLuint tex, int w, int h, const char* name, int mode));
std::string hd_stats();
const Camera& hd_camera();

// town.cpp
enum { TOWN_SKY, TOWN_GROUND, TOWN_PARTS, TOWN_MIRROR, TOWN_GROUND_SHADOW, TOWN_PARTS_SHADOW, TOWN_AIR };
struct TownLight { float night, sun[3], day = 1, col[3] = { 1, 1, 1 }, air[3] = { .7f, .7f, .7f }; }; // how dark; where the sun is, how much light in all, its colour, the air's
void town_life(const World& w, GLuint depth, const TownLight& l, float time); // what moves in the air, over the lit picture
GLuint town_program(int what);
void town_shaders(int filter); // all of them, with that filter
bool dark_town(int type); // painted by the light of its fires and windows
void town_upload(const World& w, double now);
void town_draw(const World& w, int what, const TownLight& l, double now);

// art.cpp
constexpr int SCALEFX = 2, SUPER_XBR = 6;
inline bool art_tagged(int filter) { return filter == SCALEFX || filter == SUPER_XBR; } // with passes of its own; the other art filters are all in ENLARGE
extern const char* ART_FILTER; // before ENLARGE; needs ART, TAG and FILTER
bool art_filter(int which, GLuint pic, int layer, int x, int y, int w, int h, GLuint tags, int pad = 0); // layer -1: pic isn't an array; pad: its border is looked at, not written

// nature.cpp
GLuint nature_program(bool shadow);
void nature_draw(const MapData& m, const Siege& s, float night);

// waves.cpp
extern const char* FFT_WAVES_GLSL;
bool fft_waves_update(double time, float amp);
void fft_waves_bind(GLuint prog, int unit);
