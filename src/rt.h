// h3rt.exe, the ray tracing, DLSS and FSR helper (helper/h3rt_shared.h), seen from the renderer. rt_bridge.cpp
#pragma once
#include "../helper/h3rt_shared.h"
const char* rt_status();
std::string real_path(const std::string& file); // for other programs
bool rt_traces();
int rt_offer(); // DLSS (1) or FSR (2): it would run here, but its files are missing
void rt_get(int which); // ... get them, from their maker; 3: ask the player for DLSS 5's file
bool rt_no_dlss5(); // DLSS 5 could run here, but its file is missing or doesn't work
bool rt_dlss5_came(); // true once: the player just added it
int rt_dlss(int want); // the upscaler to use: 0 none, 1 DLSS, 2 FSR; want: 0 either, DLSS first
bool rt_ready(int w, int h, int ow, int oh, int fw, int fh); // starts it, asks for images; true: they are there
H3rtGeometry& rt_geometry();
bool rt_trace(GLuint guide_fbo, GLuint fx_fbo, const H3rtTrace& t, bool reset, GLuint out[3]);
bool rt_present(GLuint color_fbo, GLuint guide_fbo, GLuint target_fbo, int which, float jx, float jy, bool reset, bool dlss5, const float nr[9], float fov_y, float dt_ms);
