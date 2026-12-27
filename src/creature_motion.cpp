#include "creature_motion.h"
#include "creature_shader.h"

namespace creature {
constexpr int capacity = stacks;
static Track history[capacity];
static uint32_t arena;
static int mode;
static double frameTime = 1.0 / 60;
static int filter;
static GLuint program, flow, poses, tags; // (tags: the filter's, of the poses)
static bool unavailable;

void reset()
{
	if (mode) for (Track& track : history) track = {};
	mode = 0;
}

void begin(uint32_t map, int setting, int art, float dt)
{
	if (map != arena || setting != mode || art != filter) reset();
	arena = map;
	filter = art;
	mode = setting;
	if (!mode) return;
	if (dt > 0) frameTime += .15 * (dt - frameTime);
	for (Track& track : history) {
		if (!track.seen && track.to.creature_def) track = {};
		track.seen = false;
	}
}

// In battle reserve the first 42 layers for stacks. Adventure maps reuse the entire pool.
static bool init()
{
	if (unavailable) return false;
	if (program) return true;
	program = gl_program("sprite animation", { { GL_COMPUTE_SHADER, CREATURE_CS } });
	auto array = [](GLuint& texture, GLenum format, int w, int h) {
		glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &texture);
		glTextureStorage3D(texture, 1, format, w, h, capacity);
		glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTextureParameteri(texture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTextureParameteri(texture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		GLint allocated = 0;
		glGetTextureLevelParameteriv(texture, 0, GL_TEXTURE_WIDTH, &allocated);
		return allocated == w;
	};
	if (!program || !array(flow, GL_RGBA16F, width / 8, height / 8) || !array(poses, GL_RGBA8, width, height)) {
		logf("Sprite animation interpolation unavailable, keeping original sprites");
		unavailable = true;
		glDeleteTextures(1, &flow), glDeleteTextures(1, &poses);
		flow = poses = 0;
		return false;
	}
	return true;
}

void bind()
{
	if (poses) glBindTextureUnit(11, poses), glBindTextureUnit(13, tags);
}

static void generate(GLuint atlas, int index, const Track& track, const Crop& area, int step)
{
	const Spr& a = track.from;
	const Spr& b = track.to;
	const GLint source[] = { a.u, a.v, a.layer, b.u, b.v, b.layer };
	const GLint crop[] = { left(a) - area.x, top(a) - area.y, a.w, a.h, left(b) - area.x, top(b) - area.y, b.w, b.h };
	glUseProgram(program);
	glUniform3iv(L(program, "src[0]"), 2, source);
	glUniform4iv(L(program, "crop[0]"), 2, crop);
	glUniform2i(L(program, "size"), area.w, area.h);
	glUniform1i(L(program, "layer"), index);
	glUniform1i(L(program, "rim"), 3);
	glBindTextureUnit(8, atlas);
	glBindTextureUnit(10, flow);
	glBindImageTexture(0, flow, 0, GL_FALSE, index, GL_WRITE_ONLY, GL_RGBA16F);
	glBindImageTexture(1, poses, 0, GL_FALSE, index, GL_WRITE_ONLY, GL_RGBA8);
	glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
	if (!track.rendered) {
		glUniform1f(L(program, "phase"), 0);
		glDispatchCompute((area.w + 63) / 64, (area.h + 63) / 64, 1);
		glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
	}
	glUniform1f(L(program, "phase"), (float)step / track.steps);
	glDispatchCompute((area.w + 15) / 8, (area.h + 15) / 8, 1);
	glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
	if (!filter) return;
	if (!tags) {
		glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &tags);
		glTextureStorage3D(tags, 1, GL_RGBA8, width, height, capacity);
	}
	art_filter(filter, poses, index, 0, 0, area.w + 8, area.h + 8, tags);
}

void pose(const Spr& s, Inst& sprite, double stamp, double now, GLuint atlas)
{
	if (!s.uid || !s.creature_def || unavailable) return;
	int index = slot(s);
	if (index < 0 || !mode) return;
	const int setting = mode;
	Track& track = history[index];
	const int step = track.advance(s, setting, stamp, now, frameTime);
	if (step == track.steps) {
		if (track.rendered) sprite.d[3] = 1; // discard TAA history on return to the original
		track.rendered = 0;
		return;
	}
	const Crop area = bounds(track.from, s);
	if (area.w + 8 > width || area.h + 8 > height || !init()) return;
	if (track.rendered != step) {
		generate(atlas, index, track, area, step);
		track.rendered = step;
		if (g_test) LOGONCE("Interpolated battle stack %d", index);
		sprite.d[3] = 1;
	}
	// Expand the textured rectangle around the same foot. Keep the current depth shape and mirroring.
	sprite.a[2] += area.x - left(s);
	sprite.a[3] += top(s) + s.h - area.y - area.h;
	sprite.b[0] = (float)area.w, sprite.b[1] = (float)area.h;
	sprite.c[0] = sprite.c[1] = 4;
	sprite.c[2] = (float)(-1 - index);
}
}
