// The game's pictures enlarged by Anime4K or ScaleFX. A filter looks at a picture once, when it comes, and leaves a texel
// for each of its pixels: what to add to its 2 x 2 parts, or whose colours its 3 x 3 parts take. The scene's shaders put
// the enlarged pixels together from that (ART_FILTER), and ENLARGE, FSR 1, does the rest of the way to the screen.
#include "gfx.h"
#include "art_shaders.h"
#include <algorithm>

const char* ART_FILTER = R"(
vec4 bigArt(ivec2 p) // = ART, 2 or 3 times as large; TAG(ivec2): the filter's texel
{
	const int n = FILTER + 1;
	ivec2 q = (p + 64 * n) / n - 64, s = p - q * n; // (whole numbers: 3.0 / 3.0 may be less than 1; p: a little below 0 at an edge)
	vec4 k = TAG(q);
#if FILTER == 2
	{ // corners and middles of the sides: 0 its own, 1 2 left, 3 4 right, 5 6 above, 7 8 below
		vec4 crn = floor(mod(k * 80.0 + 0.5, 9.0)), mid = floor(mod(k * 8.888888 + 0.055555, 9.0));
		int w = int(s.y == 0 ? s.x == 0 ? crn.x : s.x == 1 ? mid.x : crn.y : s.y == 1 ? s.x == 0 ? mid.w : s.x == 1 ? 0.0 : mid.y : s.x == 0 ? crn.w : s.x == 1 ? mid.z : crn.z);
		int far_ = 2 - (w & 1);
		return ART(q + (w == 0 ? ivec2(0) : w < 3 ? ivec2(-far_, 0) : w < 5 ? ivec2(far_, 0) : w < 7 ? ivec2(0, -far_) : ivec2(0, far_)));
	}
#else
	ivec2 d = s * 2 - 1;
	vec4 c = 0.5625 * ART(q) + 0.1875 * (ART(q + ivec2(d.x, 0)) + ART(q + ivec2(0, d.y))) + 0.0625 * ART(q + d);
	return vec4(clamp(c.rgb + (k[s.y * 2 + s.x] - 128.0 / 255.0) * c.a, 0.0, c.a), c.a);
#endif
}
#define PIC bigArt
#define UP float(FILTER + 1)
)";

static const char* PASS_CS = R"(
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 0) uniform sampler2D u_prev;
layout(binding = 1) uniform sampler2D u_prev2;
layout(binding = 2) uniform sampler2D u_pic;
layout(binding = 3) uniform sampler2DArray u_pics;
layout(binding = 0) writeonly uniform image2D o;
uniform ivec4 u_rect; // the picture's place
uniform int u_layer;  // below 0: in u_pic
uniform ivec2 u_to;
uniform int u_pad;
vec4 prev(ivec2 p) { return texelFetch(u_prev, clamp(p, ivec2(0), u_rect.zw - 1), 0); }
vec4 prev2(ivec2 p) { return texelFetch(u_prev2, clamp(p, ivec2(0), u_rect.zw - 1), 0); }
vec4 pic(ivec2 p) { p = u_rect.xy + clamp(p, ivec2(0), u_rect.zw - 1); return u_layer < 0 ? texelFetch(u_pic, clamp(p, ivec2(0), textureSize(u_pic, 0) - 1), 0) : texelFetch(u_pics, ivec3(p, u_layer), 0); }
vec3 keyed(ivec2 p) { vec4 c = pic(p); return c.rgb + (1.0 - c.a) * vec3(0.0, 1.0, 1.0); } // where there is nothing: a colour unlike the art's
vec3 colour(ivec2 p) // ... or its neighbours' colour, or the net draws a line along the outline
{
	vec4 c = pic(p);
	if (c.a < 0.004) for (int k = 0; k < 9; k++) c += pic(p + ivec2(k % 3 - 1, k / 3 - 1));
	return c.rgb / max(c.a, 0.004);
}
vec4 pass(ivec2 p);
void main() { ivec2 p = ivec2(gl_GlobalInvocationID.xy); if (all(greaterThanEqual(p, ivec2(u_pad))) && all(lessThan(p, u_rect.zw - u_pad))) imageStore(o, u_to + p, pass(p)); }
)";

bool art_filter(int which, GLuint pic, int layer, int x, int y, int w, int h, GLuint tags, int pad) // (tags: RGBA8, the size of pic)
{
	static GLuint prog[2][4], mid[3];
	static int mw, mh;
	static bool bad[2];
	const int f = which - 1, n = which == 1 ? 3 : 4;
	if (bad[f]) return false;
	if (!prog[f][0]) for (int i = 0; i < n; i++) {
		prog[f][i] = gl_program("art filter", { { GL_COMPUTE_SHADER, std::string("#version 460 core\n") + PASS_CS + (which == 1 ? ANIME4K_CS : SCALEFX_CS)[i] } });
		if (!prog[f][i]) { bad[f] = true; return false; }
	}
	if (w > mw || h > mh) {
		mw = std::max(w, mw), mh = std::max(h, mh);
		glDeleteTextures(3, mid);
		glCreateTextures(GL_TEXTURE_2D, 3, mid);
		for (GLuint t : mid) glTextureStorage2D(t, 1, GL_RGBA16F, mw, mh), glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	}
	for (int i = 0; i < n; i++) {
		const GLuint p = prog[f][i];
		const bool last = i == n - 1;
		glUseProgram(p);
		glUniform4i(L(p, "u_rect"), x, y, w, h), glUniform1i(L(p, "u_layer"), layer), glUniform2i(L(p, "u_to"), last ? x : 0, last ? y : 0), glUniform1i(L(p, "u_pad"), last ? pad : 0);
		glBindTextureUnit(0, i > 0 ? mid[i - 1] : 0), glBindTextureUnit(1, i > 1 ? mid[i - 2] : 0);
		glBindTextureUnit(layer < 0 ? 2 : 3, pic);
		glBindImageTexture(0, last ? tags : mid[i], 0, GL_FALSE, last ? std::max(layer, 0) : 0, GL_WRITE_ONLY, last ? GL_RGBA8 : GL_RGBA16F);
		glDispatchCompute((w + 7) / 8, (h + 7) / 8, 1);
		glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
	}
	return true;
}
