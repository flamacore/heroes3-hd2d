#include "creature_motion.h"
#include "creature_shader.h"

namespace creature {
constexpr int capacity = 64;
static Track history[capacity];
static uint32_t arena;
static int mode, world;
static double frameTime = 1.0 / 60;
static int filter;
static GLuint program, flow, poses, tags; // (tags: the filter's, of the poses)
static bool unavailable;

void reset()
{
	if (mode || world) for (Track& track : history) track = {};
	mode = world = 0;
}

void begin(uint32_t map, int setting, int others, int art, float dt)
{
	if (map != arena || setting != mode || others != world || art != filter) reset();
	arena = map;
	filter = art;
	mode = setting, world = others;
	if (!mode && !world) return;
	if (dt > 0 && dt < .25f) frameTime += .15 * (std::min<double>(dt, frameTime * 2) - frameTime); // (a stall isn't the card's pace)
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
		texture = gl_texture(GL_TEXTURE_2D_ARRAY, format, w, h, capacity);
		glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTextureParameteri(texture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTextureParameteri(texture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		return gl_has(texture);
	};
	if (!program || !array(flow, GL_RGBA16F, width / 4, height / 4) || !array(poses, GL_RGBA8, width, height)) {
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
	glUniform1i(L(program,"hdStack"), b.hdStack);
	glUniform1i(L(program,"nativeStack"), !b.hdStack && b.adventure && b.type == 54);
	glUniform3iv(L(program, "src[0]"), 2, source);
	glUniform4iv(L(program, "crop[0]"), 2, crop);
	glUniform2i(L(program, "size"), area.w, area.h);
	glUniform1i(L(program, "layer"), index);
	// Hub is measured in DEF space, relative to the union crop.
    glUniform2f(L(program,"hub"),110.f-area.x,-50.f-area.y);
    glUniform1f(L(program,"blade"),-0.045f-b.frame*0.19634954f);
    glUniform1i(L(program, "rim"), b.windmill ? -2 : b.baseLayer && a.baseLayer ? -1 : b.adventure ? 0 : 3);
	glBindTextureUnit(8, atlas);
	glBindTextureUnit(10, flow);
	glBindImageTexture(0, flow, 0, GL_FALSE, index, GL_WRITE_ONLY, GL_RGBA16F);
	glBindImageTexture(1, poses, 0, GL_FALSE, index, GL_WRITE_ONLY, GL_RGBA8);
	glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
	if (!track.rendered && !b.windmill) {
		glUniform1f(L(program, "phase"), 0);
		// Small sprites need separate motion samples for adjacent limbs.
		const int span = std::max(area.w, area.h) <= 96 ? 32 : 64;
		glDispatchCompute((area.w + span-1) / span, (area.h + span-1) / span, 1);
		glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
	}
	glUniform1f(L(program, "phase"), (float)step / track.steps);
	glDispatchCompute((area.w + 15) / 8, (area.h + 15) / 8, 1);
	glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
	if (!art_tagged(filter)) return;
	if (!tags) tags = gl_texture(GL_TEXTURE_2D_ARRAY, GL_RGBA8, width, height, capacity);
	art_filter(filter, poses, index, 0, 0, area.w + 8, area.h + 8, tags);
}

void pose(const Spr& s, Inst& sprite, double stamp, double now, GLuint atlas)
{
	if (!s.uid || !s.creature_def || unavailable) return;
	int index = slot(s);
	const int setting = index < 0 ? world : mode;
	if (!setting) return;
	if (index < 0) {
		int freeSlot = -1;
		for (int i = s.adventure ? 0 : stacks; i < capacity; ++i) {
			const Spr& last = history[i].to;
			if (last.uid == s.uid && last.creature_def == s.creature_def) { index = i; break; }
			if (!last.uid && freeSlot < 0) freeSlot = i;
		}
		if (index < 0) index = freeSlot;
		if (index < 0) return;
	}
	Track& track = history[index];
	const int step = track.advance(s, setting, stamp, now, frameTime);
	if (!step) {
		// Keep the current world position and the previous image until the first midpoint.
		const Spr& a = track.from;
		sprite.a[2] = a.ox, sprite.a[3] = a.oy;
		sprite.b[0] = a.w, sprite.b[1] = a.h;
		sprite.c[0] = a.u, sprite.c[1] = a.v, sprite.c[2] = a.layer;
		return;
	}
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
