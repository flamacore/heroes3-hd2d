#pragma once
// The first dispatch estimates local displacement at the midpoint once per pair.
// The second resamples the two premultiplied images at the requested time.
static const char* CREATURE_CS = R"(#version 460 core
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 8) uniform sampler2DArray u_atlas;
layout(binding = 10) uniform sampler2DArray u_flow;
layout(rgba16f, binding = 0) writeonly uniform image2D flowOut;
layout(rgba8, binding = 1) writeonly uniform image2D poseOut;
uniform ivec3 src[2]; // atlas x,y,layer
uniform ivec4 crop[2]; // top left in common canvas, width and height
uniform ivec2 size;
uniform int layer;
uniform int rim;
uniform bool hdStack, nativeStack;
uniform vec2 hub;
uniform float blade;
uniform float phase; // zero for motion estimation

vec4 pixel(int i, vec2 p) {
	vec2 q = p - vec2(crop[i].xy);
	// Fade the half-texel at each crop edge against transparent black.
	vec2 coverage = clamp(min(q, vec2(crop[i].zw) - q) + 0.5, 0.0, 1.0);
	if (min(coverage.x, coverage.y) <= 0.0) return vec4(0);
	q = clamp(q, vec2(0.5), vec2(crop[i].zw) - 0.5);
	return coverage.x * coverage.y * textureLod(u_atlas, vec3((vec2(src[i].xy) + q) / 4096.0, src[i].z), 0.0);
}
// Match patches about the point halfway along their trajectory. Comparing
// both directions at the same endpoint misses fast objects on empty ground.
vec2 midpointMotion(vec2 p) {
	vec2 best = vec2(0.0);
	float error = 1e5;
	for (int stride = 4; stride > 0; stride /= 2) {
		vec2 center = best;
		int radius = stride == 4 ? 2 : 1;
		for (int y = -radius; y <= radius; ++y) for (int x = -radius; x <= radius; ++x) {
			vec2 d = center + vec2(x,y) * float(stride);
			float cost = 0.0, overlap = 0.0;
			// Integer taps avoid a preference for blurred half-pixel matches.
			vec2 start = p - floor(d * 0.5);
			for (int k = 0; k < 25; ++k) {
				vec2 q = start + vec2(k % 5 - 2, k / 5 - 2) * 2.0;
				vec4 a = pixel(0,q), b = pixel(1,q+d);
				overlap += min(a.a,b.a);
				cost += dot(abs(a-b), vec4(0.3,0.55,0.15,1.0));
			}
			// Empty space cannot establish a match. Normalise by shared
			// coverage so a disappearing tip cannot pull the flow off the sprite.
			if (overlap < 1.0 && any(notEqual(d,vec2(0)))) continue;
			cost = cost / max(overlap, 1.0) + dot(d,d)*0.0025;
			if (cost < error) { error = cost; best = d; }
		}
		if (error < 0.001) break;
	}
	return best;
}
// Find the nearest complete thin stroke on a motion-compensated row.
// Ignore clipped runs and broad regions such as the body behind a weapon.
vec2 stroke(int i, vec2 q) {
	vec2 hit = vec2(6,0);
	int width = 0;
	for (int x = -6; x <= 6; ++x) {
		if (pixel(i,q+vec2(x,0)).a >= 0.5) {
			++width;
		} else if (width > 0) {
			float centre = float(x) - 0.5*float(width+1);
			if (width <= 3 && x-width > -6 && abs(centre) < abs(hit.x))
				hit = vec2(centre,width);
			width = 0;
		}
	}
	return hit;
}

// Track exposed ends along the motion-compensated column. Require
// two covered texels inside the contour and two clear ones outside.
vec2 endOffset(int i, vec2 q) {
	vec2 hit = vec2(9,0);
	int bits = 0;
	for (int y = -9; y <= 9; ++y) {
		bits = ((bits << 1) & 15) | int(pixel(i,q+vec2(0,y)).a >= 0.5);
		float offset = float(y)-1.5;
		if ((bits == 3 || bits == 12) && abs(offset) < abs(hit.x))
			hit = vec2(offset, bits == 3 ? 1 : -1);
	}
	return hit;
}

vec4 posePixel(int i, vec2 q) {
	vec2 f = fract(q - 0.5);
	return pixel(i, q + smoothstep(vec2(0), vec2(1), f) - f);
}
void main() {
	ivec2 id = ivec2(gl_GlobalInvocationID.xy);
	int grid = max(size.x,size.y) <= 96 ? 4 : 8;
	ivec2 tiles = (size + grid-1) / grid;
	if (phase == 0.0) {
		if (any(greaterThanEqual(id, tiles))) return;
		vec2 p = vec2(id * grid) + 0.5*float(grid);
		vec2 delta = midpointMotion(p + 0.5);
		// Limit deformation when a small feature matches distant background.
		delta *= min(1.0, ((hdStack || nativeStack) ? 2.5 : 6.0) / max(length(delta), 0.001));
		imageStore(flowOut, id, vec4(delta, 0.0, 0.0));
		return;
	}
	if (any(greaterThanEqual(id, size + 8))) return;
	vec2 p = vec2(id - 4) + 0.5;
	vec4 c = vec4(0.0);
	if (rim == -2) {
        // Trace both endpoints around the axle. Do not rotate the masonry.
        vec2 r = p-hub;
        float a=phase*0.19634954, b=a-0.19634954;
        vec4 u=pixel(0,hub+mat2(cos(a),sin(a),-sin(a),cos(a))*r);
        vec4 v=pixel(1,hub+mat2(cos(b),sin(b),-sin(b),cos(b))*r);
        vec4 x=pixel(0,p), y=pixel(1,p);
        // Outside the current sail sector use the endpoint whose sail is
        // farther away. This exposes the stationary tower as a blade passes.
        float angle=blade-b;
        vec2 axis=abs(mat2(cos(angle),-sin(angle),sin(angle),cos(angle))*r);
        float edge=min(axis.x,axis.y)-0.20*max(axis.x,axis.y);
        vec2 dx=abs(mat2(cos(blade+0.19634954),-sin(blade+0.19634954),sin(blade+0.19634954),cos(blade+0.19634954))*r);
        vec2 dy=abs(mat2(cos(blade),-sin(blade),sin(blade),cos(blade))*r);
        vec4 back=min(dx.x,dx.y)>min(dy.x,dy.y)?x:y;
        c=mix(mix(u,v,phase),back,smoothstep(0.5,2.5,edge));
        if (min(x.a,y.a)>0.99 && c.a<1.0) c+=(1.0-c.a)*mix(x,y,phase);
    } else if (rim < 0) {
        // Stationary structures change colour in place. Do not advect their edges.
        c = mix(pixel(0,p),pixel(1,p),phase);
    } else if (all(greaterThanEqual(p, vec2(rim))) && all(lessThan(p, vec2(size) - float(rim)))) {
		// Filter adjacent estimates so thin objects move as a unit.
		vec2 d = vec2(0);
		for (int k = 0; k < 4; ++k) {
			vec2 off = (vec2(k%2,k/2)-0.5)*1.3;
			vec2 uv = clamp(p/float(grid)+off,vec2(0.5),vec2(tiles)-0.5);
			d += 0.25*textureLod(u_flow,vec3(uv/vec2(textureSize(u_flow,0).xy),layer),0.0).xy;
		}
		// A nearest-stroke correction can jump between neighbouring limbs.
		// Keep the HD inverse warp continuous. Clamping each flow sample to
		// 2.5 px bounds the gradient below one at half phase on a 4 px grid.
		if (hdStack || nativeStack) {
			int frame = phase < 0.5 ? 0 : 1;
			vec2 offset = (float(frame)-phase)*d;
			vec4 colour = posePixel(frame, p + offset);
			// A subpixel stroke can be split by resampling even a continuous
			// field. Keep the chosen pose's coverage at pixel centres while
			// allowing antialiased edge movement and full interior motion.
			bool solid = pixel(frame,p).a >= .5;
			if (solid ? colour.a < .52 : colour.a > .48)
				colour = posePixel(frame, p + offset*(.46/max(.46,length(offset))));
			if (nativeStack) {
				// Pin unchanged strokes. Only blend similar, fully opaque interiors
				// after alignment, never coverage or competing contours.
				vec4 a = pixel(0,p), b = pixel(1,p);
				if (solid && min(a.a,b.a) < .01) {
					float edge = min(min(pixel(frame,p+vec2(1,0)).a,pixel(frame,p-vec2(1,0)).a),
					                 min(pixel(frame,p+vec2(0,1)).a,pixel(frame,p-vec2(0,1)).a));
					if (edge < .5 && colour.a > .75)
						colour *= min(1.0, (.75+abs(phase-.5))/colour.a);
				} else if (a.a > .99 && all(equal(a,b))) colour = a;
				else if (min(a.a,b.a) > .99 && colour.a > .99) {
					vec4 other = posePixel(1-frame,p+(1.0-float(frame)-phase)*d);
					if (other.a > .99 && distance(other.rgb,colour.rgb) < .35)
						colour = mix(colour,other,abs(float(frame)-phase));
				}
			}
			imageStore(poseOut, id, colour);
			return;
		}
		// Block smoothing can leave two copies of a fast, narrow stroke.
		// Keep vertical motion and align the matched centres horizontally.
		if (max(size.x,size.y) <= 96) {
			vec2 a = stroke(0,p-vec2(0,phase*d.y));
			vec2 b = stroke(1,p+vec2(0,(1.0-phase)*d.y));
			if (min(a.y,b.y)>0.0 && abs(a.y-b.y)<=1.0 && abs(b.x-a.x)<=4.0)
				d.x = b.x-a.x;

			// A moving tip can outrun the averaged flow. Correct only
			// matching edge directions and fade out distant matches.
			vec2 u = endOffset(0,p-phase*d);
			vec2 v = endOffset(1,p+(1.0-phase)*d);
			if (u.y*v.y > 0.0) {
				float trust = 1.0-smoothstep(4.0,8.0,max(abs(u.x),abs(v.x)));
				// Leave the interior alone when both ends pass well outside it.
				trust *= 1.0-smoothstep(1.0,3.0,abs(mix(u.x,v.x,phase)));
				d.y += trust*clamp(v.x-u.x,-6.0,6.0);
			}
		}
		vec4 left = posePixel(0, p - phase*d);
		vec4 right = posePixel(1, p + (1.0-phase)*d);
		// Move the contour through uncovered space instead of replacing a
		// whole limb at once. Interior pixels lead the edge as it appears.
		float weight = phase;
		if (abs(left.a-right.a) > 0.35) {
			bool growing = right.a > left.a;
			int i = growing ? 1 : 0;
			vec2 q = p + (float(i)-phase)*d;
			float inner = min(min(pixel(i,q+vec2(1,0)).a,pixel(i,q-vec2(1,0)).a),
			                  min(pixel(i,q+vec2(0,1)).a,pixel(i,q-vec2(0,1)).a));
			float t = growing ? phase : 1.0-phase;
			// Prefer the incoming contour at the midpoint. Two half-covered
			// outlines would otherwise show a second shaft during a swing.
			float end = growing ? 0.65 : 0.88;
			// Spread the crossing of a fast edge over more than one step.
			// A stationary disocclusion still needs a fully opaque core.
			float travel = smoothstep(0.75, 2.5, length(d));
			float start = mix(0.25, growing ? 0.06 : 0.18, travel);
			end = mix(mix(end,0.5,inner), growing ? 0.72 : 0.94, travel);
			float cover = smoothstep(start,end,t);
			weight = growing ? cover : 1.0-cover;
		} else {
			// Avoid inventing a third hue where saturated colours disagree.
			float conflict = smoothstep(0.95, 1.4, length(left.rgb-right.rgb));
			weight = mix(phase, step(0.5,phase), conflict);
		}
		c = mix(left, right, weight);
		if (rim == 0) {
			// Block motion from a waving flag must not drag the wall underneath.
			vec4 a = pixel(0, p), b = pixel(1, p);
			if (all(equal(a, b)) && a.a > 0.99) c = a;
			else if (min(a.a, b.a) > 0.99 && c.a < 1.0) {
				// Preserve shared coverage even if the flow samples outside the silhouette.
				c += (1.0 - c.a) * mix(a, b, weight);
			}
		}
	}
	imageStore(poseOut, id, c);
}
)";
