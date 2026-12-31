// The full-screen passes, from poptb-hd (lighting, ambient occlusion, bloom, shafts, depth of field, TAA, guides for the
// ray tracer and DLSS). View space: x right, y up, z forward, in map pixels.
#pragma once
// ---------------------------------------------------------------- shaders
static const char* FS_VS = R"(#version 460 core
out vec2 v_uv;
void main()
{
	vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
	v_uv = p;
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// shared by the full-screen passes: view space from a screen point and its depth, and back
static const char* COMMON = R"(#version 460 core
in vec2 v_uv;
uniform vec4 u_proj; // cx, cy, fx, fy (game px)
uniform vec4 u_game; // game w, h, target w, h
float depthAt(sampler2D d, ivec2 p) // a crack between two surfaces takes its neighbour's
{
	float z = texelFetch(d, p, 0).r;
	for (int i = 0; i < 4 && z <= 0.0; i++) z = texelFetch(d, p + ivec2(i < 2 ? i * 4 - 2 : 0, i < 2 ? 0 : i * 4 - 10), 0).r;
	return z;
}
vec3 viewPos(vec2 uv, float z)
{
	vec2 g = vec2(uv.x * u_game.x, (1.0 - uv.y) * u_game.y) - 0.5;
	return vec3((g.x - u_proj.x) * z / u_proj.z, (u_proj.y - g.y) * z / u_proj.w, z);
}
vec2 toUV(vec3 p)
{
	vec2 g = vec2(u_proj.x + u_proj.z * p.x / p.z, u_proj.y - u_proj.w * p.y / p.z);
	return vec2((g.x + 0.5) / u_game.x, 1.0 - (g.y + 0.5) / u_game.y);
}
float ign(vec2 px) { return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715)))); }
vec3 turn(vec3 d, float a) { float c = cos(a), s = sin(a); return vec3(d.x * c + d.y * s, d.y * c - d.x * s, d.z); }
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
)";

// scalable ambient obscurance (McGuire et al.) on the view depth, half resolution
static const char* AO_FS = R"(
uniform sampler2D u_depth;
uniform sampler2D u_normal;
uniform vec4 u_ao; // radius (game units), strength, frame noise
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	if (z <= 0.0) { o = vec4(1.0); return; }
	vec3 p = viewPos(v_uv, z);
	vec3 n = texture(u_normal, v_uv).xyz;
	float r = u_ao.x;
	float r_uv = r * u_proj.z / z / u_game.x; // the radius on screen
	if (r_uv < 0.0015) { o = vec4(1.0); return; }
	float aspect = u_game.x / u_game.y * u_proj.w / u_proj.z;
	float a0 = ign(gl_FragCoord.xy) * 6.2831853;
	float sum = 0.0;
	const int N = 12;
	for (int i = 0; i < N; i++) {
		float t = (float(i) + 0.5) / float(N);
		float a = a0 + float(i) * 2.3999632; // golden angle spiral
		vec2 uv = v_uv + vec2(cos(a), sin(a) * aspect) * r_uv * t;
		float zs = texture(u_depth, uv).r;
		if (zs <= 0.0) continue;
		vec3 v = (viewPos(uv, zs) - p) / r; // in units of the radius
		float vv = dot(v, v);
		float vn = dot(v, n);
		float f = max(1.0 - vv, 0.0);
		sum += f * f * f * max((vn - 0.03) / (vv + 0.05), 0.0);
	}
	float ao = max(0.0, 1.0 - sum * 2.5 / float(N) * u_ao.y);
	o = vec4(ao);
}
)";

// depth-aware blur, one direction per pass
static const char* BLUR_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_depth;
uniform vec2 u_dir; // texel step
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	vec4 sum = vec4(0.0);
	float wsum = 0.0;
	for (int i = -4; i <= 4; i++) {
		vec2 uv = v_uv + u_dir * float(i);
		float zs = texture(u_depth, uv).r;
		float w = exp(-float(i * i) / 8.0) * exp(-abs(zs - z) / max(z * 0.02, 1.0));
		sum += texture(u_src, uv) * w;
		wsum += w;
	}
	o = sum / max(wsum, 1e-5);
}
)";

// lighting: the game's image shaped by the sun (shadows, relief), ambient occlusion, point lights, haze
static const char* LIGHT_FS = R"(
uniform sampler2D u_color;
uniform sampler2D u_albedo;
uniform sampler2D u_normal;
uniform sampler2D u_depth;
uniform sampler2D u_aotex;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lmat;
uniform vec4 u_sun;     // xyz view direction toward the sun, w strength
uniform vec4 u_rays;    // toward the sun from p, for shadows: xyz + w p
uniform vec4 u_shadowp; // x strength, y softness (shadow texels), z fade start (view depth), w fade end
uniform vec4 u_light;   // x ao strength, y point light strength, z frame noise, w debug view
uniform sampler2D u_more; // relief + 4 x gloss, or the way past itself
uniform vec4 u_haze;    // x strength, y start depth, z depth scale, w mist
uniform vec3 u_hazecol;
uniform float u_dusk;
uniform int u_nlights;
uniform vec4 u_lpos[48]; // view xyz, radius
uniform vec4 u_lcol[48]; // rgb
uniform float u_smap;    // 1: the shadow map is there
uniform sampler2D u_rtsun, u_rtgi, u_rtrefl; // traced (upright rows): sun visibility; bounce + AO; reflection + hit
uniform vec4 u_rt;       // x traced sun shadows, y traced AO, z bounce strength, w reflection strength
uniform vec4 u_water;    // x the new sea (terrain.cpp) is drawn, y sun glints, z light through the crests, w how clearly things show in it
uniform sampler2D u_mirror; // them, upside down (CARD_VS)
uniform vec3 u_up;       // world up, view space
uniform vec3 u_skyh, u_skyz; // the level's sky: horizon, zenith
uniform vec3 u_tint;     // the sea's colour
uniform sampler2D u_fog;   // FOG_FS
uniform sampler2D u_noise; // 256 x 256, tileable
uniform vec4 u_stars; // density, brightness, twinkle, motion
uniform vec4 u_cloud;      // the clouds over it: height (below 0: none, it's black), brightness, time, how tall a pixel of an object is
uniform vec4 u_eye;        // world position of the eye, yaw
uniform vec4 u_sky0, u_sky1; // a battle (w 1): its sky overhead and at the horizon (w 1: a cave)
uniform vec4 u_sunw;
uniform vec4 u_pitch;      // sin, cos, map size (tiles)
uniform vec3 u_ambient;    // 1 at noon under the open sky
uniform vec3 u_sunc;       // the sun's colour
uniform vec4 u_day;        // the sun, the sky, both together (1, 1, 1 by day), the sun's share
uniform sampler2D u_emit;  // what shines by itself
uniform sampler2D u_smoke; // SMOKE_FS
uniform vec3 u_part;      // how far its pixels are shifted this time (0..1 of one), how many of ours one of them is wide
out vec4 o;
const vec2 POISSON[12] = vec2[](vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
	vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893), vec2(0.507, 0.064),
	vec2(0.896, 0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));
float sunShadow(vec3 p, vec3 n, float tag, float z)
{
	if (u_smap < 0.5) return 1.0;
	// normal offset against acne; people (cards facing the camera) step toward the sun past their own card
	float texel = 1.0 / float(textureSize(u_shadow, 0).x);
	vec3 q = p + n * (z * 0.0025) + (tag > 1.5 && tag < 3.5 ? normalize(u_rays.xyz + u_rays.w * p) * texture(u_more, v_uv).r : vec3(0.0));
	vec4 lc = u_lmat * vec4(q, 1.0);
	lc /= lc.w;
	vec3 s = vec3(lc.xy * 0.5 + 0.5, lc.z);
	if (any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))) || s.z > 1.0) return 1.0;
	float a = ign(gl_FragCoord.xy) * 6.2831853;
	mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
	float lit = 0.0;
	for (int i = 0; i < 12; i++)
		lit += texture(u_shadow, vec3(s.xy + rot * POISSON[i] * u_shadowp.y * texel, s.z - texel * 0.5));
	lit /= 12.0;
	return mix(lit, 1.0, smoothstep(u_shadowp.z, u_shadowp.w, z));
}
// The unexplored land lies under smoke (SMOKE_FS); under it, a point is hidden by this much.
vec2 fogAt(vec2 p) { return textureLod(u_fog, (p / 32.0 + 2.0) / (u_pitch.zw + 4.0), 0.0).rg; }
float cloudNoise(vec2 p, float t) { return textureLod(u_noise, p / 1700.0 + t * vec2(0.0016, 0.0007), 0.0).r * 0.7 + textureLod(u_noise, p / 610.0 - t * vec2(0.0024, -0.0019), 0.0).g * 0.3; }
vec3 skyAt(vec3 d)
{
	vec3 c = mix(u_sky1.rgb, u_sky0.rgb, sqrt(clamp(d.z * 1.8, 0.0, 1.0)));
	if (u_sky1.w > 0.5) return c * mix(0.5, 0.12, clamp(d.z * 3.0, 0.0, 1.0));
	vec2 q = d.xy / (max(d.z, 0.0) + 0.16), t = vec2(u_cloud.z * 0.0011, u_cloud.z * 0.0004);
	float n = texture(u_noise, q * 0.11 + t).r * 0.6 + texture(u_noise, q * 0.27 + t * 2.1).g * 0.28 + texture(u_noise, q * 0.71 + t * 3.0).r * 0.12;
	float m = texture(u_noise, (q + u_sunw.xy * 0.35) * 0.11 + t).r, k = smoothstep(0.44, 0.74, n) * smoothstep(0.0, 0.05, d.z);
	vec3 white = mix(vec3(0.60, 0.65, 0.74), vec3(1.02, 1.0, 0.96) * u_sunc, clamp(0.75 + (n - m) * 2.2, 0.0, 1.0));
	c = mix(c, white, k * 0.78);
	float mu = max(dot(d, u_sunw.xyz), 0.0);
	return c + u_sunc * (0.28 * pow(mu, 8.0) + 0.9 * pow(mu, 300.0)) * min(u_sun.w, 1.0);
}
uniform int u_border;
// A stone surround in map coordinates, outside the playable rectangle.
vec3 mapSurround(vec2 p, float d, float px) { // px: how much of the map a pixel covers here
	vec2 uv = p / 192.;
	float grain = textureLod(u_noise, uv*3., 0.).g;
	float vein = textureLod(u_noise, uv, 0.).r + .08*grain;
	float line = 1.-smoothstep(.0,.035,abs(vein-.52));
	vec3 stone = vec3(.016,.015,.014) + vec3(.06,.046,.032)*(line*.8 + grain*.4);
	vec3 gold = vec3(1.35,.96,.4), dark = vec3(.018,.012,.008);
	if (u_border != 1) {
		vec2 side = max(-p, p - 32.*u_pitch.zw);
		float along = side.x > side.y ? p.y : p.x;
		float y = d - 10.;
		float x = mod(along+16.,32.)-16.;
		float mask = 1.-smoothstep(.2,.8,abs(abs(y)-8.8));
		if (u_border == 4) {
            vec3 silver = vec3(.79,.88,1.0);
            float ridge = .56+.24*cos(y*.68)+.17*grain;
            vec3 marble = mix(vec3(.13,.17,.22),vec3(.46,.51,.61),vein);
            marble *= 1.-.36*line;
            vec3 rail = mix(marble*ridge,silver,mask);
            float cut = abs(abs(x)+abs(y)-5.);
            rail = mix(rail,silver,1.-smoothstep(.2,1.,cut));
            rail = mix(rail,vec3(.04,.18,.38),1.-smoothstep(3.,4.,abs(x)+abs(y)));
            return mix(rail,marble*.14,smoothstep(9.7,10.4,abs(y)));
        }
        if (u_border == 2) {
			// Long grain, recessed moulding and a domed brass pin at each joint.
			float w = p.y + 2.4*sin(.036*p.x+.012*p.y) + 1.3*vein;
			vec2 fine = 1.-smoothstep(vec2(.7),vec2(1.8),px*vec2(1.6,3.4)); // (finer than a pixel they'd make rings)
			float fibers = .52 + .23*sin(w*1.6)*fine.x + .13*sin(w*3.4)*fine.y + .12*grain;
			vec3 wood = vec3(.19,.064,.021)*fibers;
			float profile = .6+.35*cos(y*.74) + .25*sin(y*1.57);
			vec3 rail = vec3(.44,.153,.042)*profile*(.64+.36*fibers);
			rail = mix(rail,gold*.76,mask);
			vec2 bolt = vec2(mod(along+32.,64.)-32.,y);
			rail = mix(rail,dark,1.-smoothstep(2.4,3.,length(bolt)));
			rail = mix(rail,gold*(.38+.58*exp(-dot(bolt+.65,bolt+.65))),1.-smoothstep(1.6,2.2,length(bolt)));
			return mix(rail,wood,smoothstep(9.7,10.4,abs(y)));
		}
		// Paired gold vines surround a repeating gemstone on an enamel band.
		vec3 enamel = vec3(.058,.021,.108)*(.78+.36*grain);
		float vine = abs(abs(y)-5.8*cos(.09817477*x));
		float leaf = abs(length(vec2(abs(x)-9.,abs(y)-1.4))-2.3);
		float wire = 1.-smoothstep(.24,.91,min(vine,leaf));
		float gem = abs(x)*.84+abs(y);
		vec3 band = mix(enamel,gold*(.68+.26*cos(y)),max(wire,mask));
		band = mix(band,gold,1.-smoothstep(4.,4.7,gem));
		band = mix(band,vec3(.32,.048,.67)*(.9-.12*y)+vec3(.85)*exp(-dot(vec2(x,y)+1.,vec2(x,y)+1.)),1.-smoothstep(2.7,3.4,gem));
		return mix(band,stone*vec3(1.,.79,1.42),smoothstep(9.7,10.4,abs(y)));
	}
	float aa = .55;
	vec3 c = mix(vec3(.32,.255,.18),vec3(.17,.135,.102),d/18.)*(.76+.48*grain);
	c = mix(c,dark,smoothstep(3.9-aa,3.9+aa,abs(d-7.5)));
	c = mix(c,gold,1.-smoothstep(.42-aa,.42+aa,abs(abs(d-7.5)-5.25)));
	c = mix(c,stone,smoothstep(14.-aa,14.+aa,d));
	return mix(c,vec3(.10,.077,.055),1.-smoothstep(.38-aa,.38+aa,abs(d-16.)));
}
)" R"( // (a literal has a limit of 16 kB)
float starHash(vec2 p) {
 vec3 q = fract(p.xyx * vec3(.1031,.1030,.0973));
 q += dot(q,q.yzx+33.33);
 return fract((q.x+q.y)*q.z);
}
vec3 starField(vec2 p) {
 vec3 c = vec3(.004,.007,.026);
 for(int k=0;k<2;k++){
  vec2 q=p/(k==0?6.0:17.0), cell=floor(q);
  float h=starHash(cell);
  // Whole cycles per hour keep the animation continuous when the clock wraps.
  float phase=6.2831853*starHash(cell+83.);
  float t=u_cloud.z*(6.2831853/3600.)*floor(480.+860.*starHash(cell+53.));
  float glow=1.+u_stars.z*(.38*sin(t+phase)+.17*sin(2.*t+3.*phase));
  vec2 d=(fract(q)-.15-.7*vec2(starHash(cell+7.),starHash(cell-31.)))*(k==0?6.:17.);
  d-=.21*u_stars.w*vec2(sin(t+phase),cos(t+phase*2.));
  float r=dot(d,d);
  c+=mix(vec3(.31,.52,1.),vec3(1.,.92,.8),starHash(cell+19.))*step(1.-u_stars.x, starHash(cell+117.))*u_stars.y*glow*pow(h,4.)*
    (k==0?1.1*exp(-2.2*r):3.1*exp(-1.15*r)+.14*exp(-.15*r));
 }
 return c;
}
float cloud(vec2 p) // how thick (0..1)
{
	float f = fogAt(p).r;
	return f < 0.12 ? 0.0 : smoothstep(0.40, 0.72, f + (cloudNoise(p, u_cloud.x < 0.0 ? 0.0 : u_cloud.z) - 0.5) * 0.45);
}
void main()
{
	vec4 base = texture(u_color, v_uv);
	vec2 dz = texture(u_depth, v_uv).rg;
	base.rgb *= u_ambient;
	float z = dz.r;
	bool nothing = z <= 0.0;
	if (nothing) z = 9000.0;
	vec3 p = viewPos(v_uv, z);
	vec3 n = normalize(texture(u_normal, v_uv).xyz);
	vec3 alb = texture(u_albedo, v_uv).rgb;
	vec2 ruv = vec2(v_uv.x, 1.0 - v_uv.y);
	vec4 gi = u_rt.y > 0.5 || u_rt.z > 0.0 ? texture(u_rtgi, ruv) : vec4(0.0, 0.0, 0.0, 1.0);
	float ao = mix(1.0, min(texture(u_aotex, v_uv).r, u_rt.y > 0.5 ? gi.a : 1.0), u_light.x);
	vec3 c;
	float lit, ndl;
	vec3 add = vec3(0.0);
	vec4 rf = vec4(0.0);
	float painted = u_sky0.w > 1.5 ? smoothstep(u_shadowp.z, u_shadowp.w, z) : 0.0; // a town's far hills: no shadows but the painter's
	// point lights (wrapped so people, cards facing the camera, catch them too)
	for (int i = 0; i < u_nlights; i++) {
		vec3 l = u_lpos[i].xyz - p;
		float d = length(l);
		float r = u_lpos[i].w;
		if (d >= r) continue;
		float x = d / r;
		float att = (1.0 - x * x) * (1.0 - x * x) / (1.0 + 16.0 * x * x);
		float wrap = dot(n, l / max(d, 1e-3)); // (what stands is a flat picture of something round)
		wrap = u_sky0.w > 0.5 && dz.g > 1.5 && dz.g < 3.5 ? 0.62 + 0.38 * wrap : clamp(wrap * 0.7 + 0.3, 0.0, 1.0);
		add += u_lcol[i].rgb * att * wrap;
	}
	if (u_water.x > 0.5 && abs(dz.g - 4.0) < 0.5) {
		// the sea (its colour is the light that came up through it: the bed, absorbed, and the water's own)
		lit = sunShadow(p, u_up, dz.g, z);
		if (u_rt.x > 0.5) lit = min(lit, max(texture(u_rtsun, ruv).r, painted));
		lit = mix(1.0, lit, u_shadowp.x * (u_sky0.w > 1.5 ? 0.4 : 1.0));
		vec3 V = -normalize(p), N = n, L = u_sun.xyz;
		float ndv = dot(N, V);
		if (ndv < 0.03) N = normalize(N + V * (0.03 - ndv)), ndv = 0.03;
		ndl = dot(N, L);
		// reflection: the sky by the reflected direction, or what the rays hit
		vec3 R = reflect(-V, N);
		float el = dot(R, u_up);
		vec3 refl = el > 0.0 ? mix(u_skyh, u_skyz, sqrt(clamp(el, 0.0, 1.0))) : u_skyh * 0.75;
		if (u_rt.w > 0.0) {
			rf = texture(u_rtrefl, ruv);
			refl = mix(refl, rf.rgb, clamp(rf.a * 1.2, 0.0, 1.0) * clamp(u_rt.w * 1.5, 0.0, 1.0));
		}
		float F = 0.02 + 0.98 * pow(1.0 - ndv, 5.0);
		// the sun's glints (GGX, glassy)
		vec3 H = normalize(V + L);
		float ndh = max(dot(N, H), 0.0), a2 = 0.0049 + 0.5 * alb.b * alb.b; // + 2 x the unresolved slope variance
		float dd = ndh * ndh * (a2 - 1.0) + 1.0;
		float Fh = 0.02 + 0.98 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
		float spec = a2 / (3.14159 * dd * dd) * Fh / (4.0 * max(ndv, 0.1)) * step(0.0, ndl);
		vec3 sunc = u_sunc * u_sun.w;
		float high = max(dot(u_up, L), 0.0);
		vec3 body = base.rgb * u_day.z * mix(0.55, 1.0, lit) * (0.8 + 0.3 * u_sun.w * high);
		// light through the crests, most when looking toward the sun
		float sss = alb.g * (0.3 + 2.0 * pow(max(dot(-V, L), 0.0), 4.0)) * lit * u_sun.w * u_water.z;
		vec3 hue = u_tint / max(max(u_tint.r, max(u_tint.g, u_tint.b)), 1e-3); // the level's sea colour
		body += hue * sss * 0.25;
		body += base.rgb * add * u_light.y * 1.6;
		if (u_water.w > 0.0) { // (more than from this high up there would be)
			vec2 way = (n - u_up).xy * vec2(9.0, 15.0) * u_proj.z / z / u_game.xy;
			vec4 m = texture(u_mirror, v_uv + way) * 0.5 + texture(u_mirror, v_uv + way * 1.7 + vec2(0.0, 1.5 / u_game.y)) * 0.25 + texture(u_mirror, v_uv + way * 0.4 - vec2(0.0, 1.5 / u_game.y)) * 0.25;
			m *= clamp(0.72 * u_water.w, 0.0, 1.0) * (1.0 - 0.8 * texture(u_more, v_uv).r); // (mud hardly mirrors)
			vec3 own = min(m.rgb, vec3(m.a)); // the rest shines
			body = body * (1.0 - m.a) + own * vec3(0.92, 0.98, 1.06) * (u_ambient * u_day.z * mix(0.8, 1.0, lit) + add * u_light.y * 2.0) + (m.rgb - own) * 0.45;
		}
		c = mix(body, refl, F) + sunc * spec * lit * u_water.y;
		// foam: white, lit like a rough surface
		vec3 fc = vec3(0.92, 0.95, 0.97) * u_day.z * (0.5 + 0.5 * lit * clamp(ndl * 0.6 + 0.4, 0.0, 1.0)) * (0.75 + 0.3 * u_sun.w);
		c = mix(c, fc, clamp(alb.r, 0.0, 1.0));
	} else {

	// sun: shadows only where it would shine; relief: a little brighter facing it, darker turned away
	ndl = dot(n, u_sun.xyz);
	lit = sunShadow(p, n, dz.g, z);
	if (u_rt.x > 0.5) lit = min(lit, max(texture(u_rtsun, ruv).r, painted)); // the map: crisp near; the rays: all the way out
	float shade = u_day.z - u_day.x * u_shadowp.x * (1.0 - lit) * smoothstep(-0.05, 0.25, ndl);
	shade *= 1.0 + 0.18 * (clamp(ndl, -1.0, 1.0) - 0.45);
	// relief (as d2-hd's): bumps turned toward the sun brighter, away darker, flat ground unchanged; a third of it in
	// the shade, where the sky still lights them
	float rb = dz.g < 1.5 ? texture(u_more, v_uv).r : 0.0, gloss = floor((rb + 2.0) / 4.0); // relief + 4 x gloss (render.cpp)
	rb -= 4.0 * gloss, gloss /= 63.0;
	shade *= clamp(1.0 + 3.0 * rb * mix(0.35, 1.0, lit), 0.08, 4.0);
	// up to 1 the sun shapes the game's own lighting; past it, it shines harder on what it reaches, by how squarely
	float s1 = min(u_sun.w, 1.0), s2 = max(u_sun.w - 1.0, 0.0) * 0.5; // at 3: twice as bright in full sun
	float direct = lit * smoothstep(0.0, 0.3, ndl) * (0.35 + 0.65 * clamp(ndl, 0.0, 1.0));
	c = base.rgb * mix(u_day.z, shade, s1) * (1.0 + s2 * direct * u_sunc) * ao;
	// glossy ground (wet sand, snow): the sun's highlight (GGX, rougher as it dries)
	if (gloss > 0.0) {
		vec3 V = -normalize(p), H = normalize(V + u_sun.xyz);
		float ndh = max(dot(n, H), 0.0), a2 = mix(0.09, 0.0025, gloss), dd = ndh * ndh * (a2 - 1.0) + 1.0;
		float F = 0.02 + 0.98 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
		float spec = min(a2 / (3.14159 * dd * dd) * F / (4.0 * max(dot(n, V), 0.1)), 40.0) * step(0.0, ndl);
		c += u_sunc * u_sun.w * spec * lit * gloss;
	}

	c += alb * add * u_light.y * ao;
	vec3 self = texture(u_emit, v_uv).rgb; // fire doesn't get dark
	c += alb * clamp(max(self.r, max(self.g, self.b)) * 1.2, 0.0, 1.0) * (1.0 - min(u_day.z, 1.0));
	c += alb * gi.rgb * u_rt.z; // sunlight bounced off what's around

	// reflections on the game's own sea: the sky by Fresnel (strong toward the horizon), what's on the shore a little more
	if (u_rt.w > 0.0 && abs(dz.g - 4.0) < 0.5) {
		rf = texture(u_rtrefl, ruv);
		float fres = 0.04 + 0.96 * pow(1.0 - clamp(dot(n, -normalize(p)), 0.0, 1.0), 5.0);
		c = mix(c, rf.rgb, clamp(u_rt.w * mix(fres, 0.25 + 0.75 * fres, rf.a), 0.0, 1.0));
	}
	}

	// distance haze toward the air colour
	float h = 1.0 - exp(-max(z - u_haze.y, 0.0) * u_haze.z);
	if (dz.g < 4.5) c = mix(c, u_hazecol * u_day.z, clamp(h * u_haze.x, 0.0, 0.85));

	// the unexplored: hidden where the game hides it (its picture: a point at a height shows farther north)
	vec3 rel = turn(vec3(p.x, -p.y * u_pitch.x - p.z * u_pitch.y, p.y * u_pitch.y - p.z * u_pitch.x), -u_eye.w), wp = u_eye.xyz + rel;
	if (u_sky0.w > 1.5) { // a town; its sky is a picture
		float far_ = dz.g > 4.5 ? 1.0 : dz.g < 1.5 ? clamp((dz.g - 1.0) * 2.5, 0.0, 1.0) : 0.0; // how much of the sky is in it
		if (far_ > 0.0) {
			vec3 d = normalize(rel), ground = c;
			float l = luma(base.rgb), night = 1.0 - clamp(u_day.z * 1.35, 0.0, 1.0);
			c = base.rgb * mix(0.30 + 0.70 * u_day.z, 1.0, 0.25 * u_day.z) * mix(vec3(1.0), vec3(0.62, 0.74, 1.12), night);
			c = c * mix(vec3(1.0), vec3(1.02, 0.80, 0.74), u_dusk) + vec3(1.0, 0.42, 0.15) * u_dusk * (0.06 + 0.42 * l) * (1.0 - smoothstep(-0.06, 0.34, d.z)); // the evening
			// Cool upper sky, warm band above the horizon.
			float high = smoothstep(0.02, 0.46, d.z);
			c *= mix(vec3(1.), mix(vec3(1.08,.96,.89), vec3(.46,.61,.97), high), u_dusk);
			vec2 q = d.xz * 210.0, i = floor(q), f = fract(q) - 0.5; // stars between the clouds
			float s = fract(sin(dot(i, vec2(127.1, 311.7))) * 43758.5453), star = smoothstep(0.965, 1.0, s) * (1.0 - smoothstep(0.0, 0.32, length(f - (vec2(fract(s * 91.7), fract(s * 37.3)) - 0.5) * 0.5))) * (0.75 + 0.25 * sin(u_cloud.z * (1.0 + 4.0 * fract(s * 13.0)) + s * 80.0));
			c += vec3(0.80, 0.88, 1.0) * star * night * (1.0 - smoothstep(0.15, 0.55, l)) * smoothstep(0.0, 0.2, d.z + 0.55);
			float mu = max(dot(d, u_sunw.xyz), 0.0);
			c += u_sunc * (0.10 * pow(mu, 12.0) + 0.25 * pow(mu, 200.0)) * min(u_sun.w, 1.0);
			c = mix(ground, c, far_);
		}
		if (nothing) c = u_sky1.rgb * u_day.z;
		o = vec4(c, nothing ? 0.3 : mix(1.0, 0.3, far_));
		if (u_light.w < 0.5) return;
	}
	vec3 rim = vec3(0.);
	float over = 1.; // what stands at the edge reaches over the border, as far as it's explored
	if (u_border > 0 && u_sky0.w < .5 && rel.z < -1. && u_light.w < .5) {
		vec2 plane = u_eye.xy + rel.xy * (u_eye.z / -rel.z);
		vec2 outside = max(-plane, plane - 32.*u_pitch.zw);
		float edge = max(outside.x, outside.y), px = max(length(dFdx(plane)), length(dFdy(plane)));
		if (edge >= 0.) {
			rim = mapSurround(plane, edge*.78, px);
			over = !nothing && dz.g > 1.5 && dz.g < 3.5 ? 1. - cloud(vec2(wp.x, wp.y - max(wp.z, 0.) / u_cloud.w)) : 0.;
			if (over <= 0.) { o = vec4(rim, 0.); return; }
		}
	}
	if (nothing) wp = u_eye.xyz + rel * (u_eye.z / max(-rel.z, 1.0)), c = vec3(0.0);
	vec2 flat_ = vec2(wp.x, wp.y - (dz.g > 1.5 && dz.g < 3.5 ? max(wp.z, 0.0) / u_cloud.w : 0.0));
	// Surface map only. Anchor wisps to terrain and fade above low objects.
	if (u_sky0.w < .5 && !nothing && u_haze.w > 0. && u_light.w < .5) {
		float low = 1. - smoothstep(0., 46., wp.z);
		float fog = cloudNoise(wp.xy * 3. + vec2(u_cloud.z * 9., 0.), u_cloud.z);
		c = mix(c, u_hazecol * u_day.z, .34 * u_haze.w * low * smoothstep(.32,.77,fog));
	}
	float hidden = nothing ? 1.0 : u_cloud.x < 0.0 ? min(cloud(flat_), cloud(u_eye.xy + rel.xy * (u_eye.z / max(-rel.z, 1.0)))) : max(cloud(flat_), cloud(wp.xy)); // (black: no dark shapes over the land)
	float there = nothing ? 0.0 : 1.0; // how much of the land is still in a battle's haze
	if (u_sky0.w > 0.5) {
		hidden = 0.0;
		vec3 air = skyAt(normalize(rel)) * u_day.z;
		if (nothing) c = air;
		else if (u_haze.w > 0.0) { // mist over the ground
			vec3 d = normalize(rel);
			float way = max(38.0 - wp.z, 0.0) / max(-d.z, 0.15), k = cloudNoise((wp.xy - d.xy * way * 0.5) * 5.0 + vec2(u_cloud.z * 26.0, 0.0), u_cloud.z);
			c = mix(c, u_hazecol * u_day.z * 1.15, clamp((1.0 - exp(-way * 0.016 * u_haze.w)) * smoothstep(0.30, 0.72, k) * 1.25, 0.0, 0.8));
		}
		if (!nothing) { // the land ends in haze: 640 px of it, to the south, where the camera stands, 160, behind the mountains 250
			vec2 in_ = min(wp.xy, 32.0 * u_pitch.zw - wp.xy) / vec2(640.0, wp.y > 16.0 * u_pitch.w ? 160.0 : 250.0);
			there = smoothstep(0.1, 1.0, min(in_.x, in_.y) + (cloudNoise(wp.xy * 2.0 + vec2(u_cloud.z * 9.0, 0.0), u_cloud.z) - 0.5) * 0.5 * clamp(min(in_.x, in_.y) * 5.0, 0.0, 1.0));
			c = mix(air, c, there);
		}
	}
	c = mix(c, u_cloud.x < -1.5 ? starField(u_eye.xy + rel.xy * (u_eye.z / max(-rel.z, 1.0))) : u_cloud.x < 0.0 ? vec3(0.0) : mix(vec3(0.045, 0.056, 0.088), vec3(0.150, 0.162, 0.205), smoothstep(6.0, 40.0, wp.z)) * u_cloud.y * u_day.z, hidden);
	vec4 smoke = vec4(0.0); // it's drawn smaller; of the neighbours as far away as this
	vec2 hp = gl_FragCoord.xy / u_part.z - 0.5 - u_part.xy, hf = fract(hp);
	float hw = 0.0, zs = depthAt(u_depth, ivec2(gl_FragCoord.xy));
	for (int i = 0; i < 4; i++) {
		ivec2 k = ivec2(i & 1, i >> 1), q = clamp(ivec2(floor(hp)) + k, ivec2(0), textureSize(u_smoke, 0) - 1);
		float zn = texelFetch(u_depth, ivec2((vec2(q) + 0.5 + u_part.xy) * u_part.z), 0).r;
		float w = (k.x == 0 ? 1.0 - hf.x : hf.x) * (k.y == 0 ? 1.0 - hf.y : hf.y) * (0.002 + (1.0 - smoothstep(12.0, 48.0, abs(zn - zs)))) + 1e-5;
		smoke += texelFetch(u_smoke, q, 0) * w, hw += w;
	}
	smoke /= hw;
	c = c * smoke.a + smoke.rgb;
	hidden = max(hidden, 1.0 - smoke.a);

	int dbg = int(u_light.w + 0.5);
	if (u_sky0.w > 0.5) hidden = max(hidden, 0.75 - 0.75 * there);
	if (nothing && dbg > 0) { o = vec4(0.0, 0.0, 0.0, 1.0); return; }
	if (dbg == 1) c = n * 0.5 + 0.5;
	else if (dbg == 2) c = vec3(fract(z / 1000.0), z / 20000.0, dz.g / 9.0);
	else if (dbg == 3) c = vec3(ao);
	else if (dbg == 4) c = vec3(lit) * (ndl > 0.0 ? 1.0 : 0.5);
	else if (dbg == 5) c = add * u_light.y + vec3(0.05);
	else if (dbg == 6) c = vec3(texture(u_rtsun, ruv).r);
	else if (dbg == 7) c = vec3(gi.a);
	else if (dbg == 8) c = gi.rgb * 3.0;
	else if (dbg == 9) c = rf.rgb;
	else if (dbg == 10) c = texture(u_mirror, v_uv).rgb;
	o = mix(vec4(rim, 0.), vec4(c, 1.0 - hidden), over); // a: how much may glow
}
)";

// What isn't explored (r; g: the same, spread wide), smooth between the tiles: 4 x 4 texels each, and 2 tiles more around the map.
// Drawn when it changes: the smoke asks for it at every step.
static const char* FOG_FS = R"(
uniform sampler2D u_fog; // a tile a texel, 1 outside the map
out vec2 o;
void main()
{
	vec2 sz = vec2(textureSize(u_fog, 0)), t = gl_FragCoord.xy / 4.0 - 2.0, i = floor(t - 0.5) + 0.5, f = t - i;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3;
	vec2 a = (i - 1.0 + w1 / g0) / sz, b = (i + 1.0 + w3 / g1) / sz;
	o = (textureLod(u_fog, a, 0.0).rg * g0.x + textureLod(u_fog, vec2(b.x, a.y), 0.0).rg * g1.x) * g0.y + (textureLod(u_fog, vec2(a.x, b.y), 0.0).rg * g0.x + textureLod(u_fog, b, 0.0).rg * g1.x) * g1.y;
}
)";

// The smoke over what isn't explored: a volume, marched at a lower resolution (u_part). Its billows drift, roll over themselves and
// change shape; the sun shines into it, fires near its edge light it from inside. rgb: its light, a: what shows through.
static const char* SMOKE_FS = R"(
uniform sampler2D u_depth, u_fog, u_noise;
uniform sampler3D u_vol;   // 64^3, tileable: billows, finer ones
uniform vec4 u_cloud;      // height (below 0: none), brightness, time (its own: by the speed set), frame noise
uniform vec4 u_eye, u_pitch; // position; sin, cos, map size (tiles)
uniform vec4 u_sunw;       // toward the sun (world), strength
uniform vec3 u_sunc, u_ambient;
uniform float u_all;       // day: 1, night: 0
uniform float u_flat, u_time; // how much height a picture shows as a step north; the light pass's clock
uniform vec3 u_part;       // how far its pixels are shifted this time (0..1 of one), how many of the picture's one is wide
uniform int u_nlights;
uniform vec4 u_lpos[48], u_lcol[48];
out vec4 o;
vec2 fogAt(vec2 p) { return textureLod(u_fog, (p / 32.0 + 2.0) / (u_pitch.zw + 4.0), 0.0).rg; }
float cloudNoise_(vec2 p) { return textureLod(u_noise, p / 1700.0 + u_time * vec2(0.0016, 0.0007), 0.0).r * 0.7 + textureLod(u_noise, p / 610.0 - u_time * vec2(0.0024, -0.0019), 0.0).g * 0.3; } // (as in LIGHT_FS)
// The smoke's body at a point that has drifted there (w: along with the wind, z: over the ground); top: how high it goes there
float body(vec3 w, vec2 f, out float top)
{
	float n = textureLod(u_vol, vec3(w.xy / 460.0, w.z / 330.0 - u_cloud.z * 0.021), 0.0).r;
	top = 8.0 + u_cloud.x * 1.75 * smoothstep(0.05, 0.95, f.g) * (0.18 + 1.05 * n);
	return w.z > top ? 0.0 : smoothstep(0.30, 0.72, f.r + (n - 0.5) * 0.7) * smoothstep(top, top * 0.45, w.z);
}

// The clouds out of the volcanoes: balls that leave the crater, rise, slow down and grow, with billows on them which grow along
uniform int u_nvents;
uniform vec4 u_vent[16], u_vsize[16]; // the crater, a number of its own; how high it gets, radius below, above, how thick
uniform vec4 u_puff;                  // puffs, time, wind, glow
vec2 axis(int i, float h)
{
	vec4 s = u_vsize[i];
	float t = u_puff.y * 0.4, k = u_vent[i].w;
	return vec2(0.30, 0.13) * u_puff.z * s.x * h * h + vec2(sin(t * 0.9 - h * 4.0 + k), cos(t * 0.7 - h * 3.1 + k * 1.7)) * s.z * 0.28 * h;
}
const float PUFFS = 7.0; // one above the other
float g_fold;            // 1: on top of a billow, 0: between them
float ventAt(vec3 q, int i, bool fine)
{
	vec4 s = u_vsize[i];
	vec3 p = q - u_vent[i].xyz;
	float h = p.z / s.x;
	if (h < -0.02 || h > 1.25) return 0.0;
	float hc = max(h, 0.0), R = mix(s.y, s.z, pow(hc, 0.62)), k = u_vent[i].w;
	vec2 d = p.xy - axis(i, hc);
	if (dot(d, d) > R * R * 3.2) return 0.0;
	float t = u_puff.y * 0.36 + k * 7.0, u = pow(hc, 0.72) * PUFFS - t, c0 = floor(u), f = -1.0; // u: goes along with the smoke
	for (int j = -1; j <= 1; j++) {
		float id = c0 + float(j), a = id * 2.4 + k, n = fract(sin(id * 12.9898 + k) * 43758.5453), hb = pow(max(id + 0.5 + t, 0.0) / PUFFS, 1.0 / 0.72), rb = mix(s.y, s.z, pow(hb, 0.62));
		vec3 b = vec3(axis(i, hb), hb * s.x), side = vec3(cos(a), sin(a), 0.0);
		f = max(f, 1.0 - length(p - b - side * rb * 0.42) / (rb * (0.72 + 0.25 * n)));
		f = max(f, 1.0 - length(p - b + side * rb * (0.42 + 0.2 * n) - vec3(0.0, 0.0, rb * 0.60)) / (rb * (0.84 - 0.25 * n)));
	}
	f = mix(1.0 - length(d) / (R * 0.95), f, min(u_puff.x * 1.5, 1.0)); // (without puffs: a column)
	vec3 w = vec3(d / R * 0.20, u * 0.17) + k;
	float b0 = textureLod(u_vol, w, 0.0).r;
	float rough = 0.35 + 0.65 * u_puff.x;
	f += (b0 - 0.50) * 1.25 * rough;
	if (f <= 0.0) return 0.0;
	if (fine) {
		float b1 = textureLod(u_vol, w * 1.9 + 0.31, 0.0).g;
		f -= ((1.0 - b1) * 0.30 + (1.0 - textureLod(u_vol, w.yxz * 4.3, 0.0).g) * 0.16) * rough;
		g_fold = mix(1.0, smoothstep(0.15, 0.75, b0 * 0.6 + b1 * 0.4), min(u_puff.x, 1.0));
	}
	return smoothstep(0.0, 0.16, f) * smoothstep(1.22, 0.45, h) * smoothstep(-0.02, 0.03, h) * s.w;
}
vec2 box(vec3 e, vec3 inv, int i) // where a line goes in and out of the space it can fill
{
	vec4 s = u_vsize[i];
	vec2 w = vec2(0.30, 0.13) * u_puff.z * s.x * 1.5;
	vec3 a = (u_vent[i].xyz - vec3(s.zz * 2.1, 2.0) - e) * inv, b = (u_vent[i].xyz + vec3(s.zz * 2.1 + w, s.x * 1.25) - e) * inv, lo = min(a, b), hi = max(a, b);
	return vec2(max(max(lo.x, lo.y), max(lo.z, 0.0)), min(hi.x, min(hi.y, hi.z)));
}
void vents(vec3 dir, bool ground)
{
	if (ground) { // their shade on what lies below
		vec3 g = u_eye.xyz + dir + vec3(0.0, 0.0, 1.0);
		float od = 0.0;
		for (int i = 0; i < u_nvents; i++) {
			vec2 c = box(g, 1.0 / u_sunw.xyz, i);
			if (c.y > c.x) for (int k = 0; k < 7; k++) od += ventAt(g + u_sunw.xyz * mix(c.x, c.y, (float(k) + 0.5) / 7.0), i, false) * (c.y - c.x) / 7.0;
		}
		o *= 1.0 - 0.5 * (1.0 - exp(-od * 0.035)) * min(u_sunw.w, 1.0);
	}
	float far_ = length(dir), T = 1.0, j = ign(gl_FragCoord.xy + u_cloud.w * 5.588238 + 17.0);
	vec3 n = dir / far_, S = vec3(0.0);
	float mu = max(dot(n, u_sunw.xyz), 0.0), phase = 0.85 + 0.9 * mu * mu * mu * mu;
	if (!ground) far_ = 1e6;
	for (int i = 0; i < u_nvents && T > 0.02; i++) { // (the nearest first)
		vec2 c = box(u_eye.xyz, 1.0 / n, i);
		c.y = min(c.y, far_);
		if (c.y <= c.x) continue;
		vec4 s = u_vsize[i];
		const int N = 52;
		float st = (c.y - c.x) / float(N);
		for (int k = 0; k < N && T > 0.02; k++) {
			vec3 q = u_eye.xyz + n * (c.x + (float(k) + j) * st);
			float d = ventAt(q, i, true);
			if (d < 0.004) continue;
			float h = clamp((q.z - u_vent[i].z) / s.x, 0.0, 1.0), R = mix(s.y, s.z, pow(h, 0.62));
			float od = (ventAt(q + u_sunw.xyz * R * 0.16, i, false) * 0.24 + ventAt(q + u_sunw.xyz * R * 0.45, i, false) * 0.36 + ventAt(q + u_sunw.xyz * R * 0.95, i, false) * 0.6 + ventAt(q + u_sunw.xyz * R * 1.7, i, false) * 0.9) * R;
			float fold = g_fold, lit = (0.82 * exp(-od * 0.080) + 0.18 * exp(-od * 0.02)) * (0.55 + 0.45 * fold), up = (0.5 + 0.5 * clamp((q.z - u_vent[i].z) / (R * 2.0), 0.0, 1.0)) * (0.45 + 0.75 * fold);
			vec3 ash = mix(vec3(0.44, 0.40, 0.39), vec3(0.74, 0.73, 0.74), smoothstep(0.02, 0.55, h));
			vec3 col = ash * (mix(u_ambient, vec3(0.86), 0.5) * vec3(0.25, 0.27, 0.31) * up + mix(u_sunc, vec3(0.88), 0.4) * 1.30 * lit * phase * min(u_sunw.w, 1.4)) * u_all;
			float r = length(q - u_vent[i].xyz) / s.y; // the fire below, from inside
			col += vec3(1.9, 0.46, 0.09) * u_puff.w * (0.8 + 0.2 * sin(u_puff.y * 9.0 + u_vent[i].w)) * (0.22 + 2.4 * (1.0 - fold) * (1.0 - fold)) * (exp(-r * 1.25) * 2.4 + 0.12 * exp(-r * 0.42)); // (it shines out of the folds)
			float a = 1.0 - exp(-d * st * 6.5 / max(R, 3.0));
			S += T * a * col, T *= 1.0 - a;
		}
	}
	T = smoothstep(0.02, 1.0, T);
	o = vec4(S + T * o.rgb, o.a * T);
}
void fog(float z, vec3 dir)
{
	float high = u_cloud.x * 1.75 * 1.2 + 8.0;
	if (dir.z > -1.0) return;
	float t0 = clamp((high - u_eye.z) / dir.z, 0.0, 1.0), t1 = z > 0.0 ? 1.0 : 1e9;
	float low = (-6.0 - u_eye.z) / dir.z;
	if (z > 0.0 && t1 < low) { // what the light pass hides is all smoke: no seam where the map ends, no black treetops and mountains
		vec3 g = u_eye.xyz + dir;
		vec2 dz = texelFetch(u_depth, ivec2((gl_FragCoord.xy + u_part.xy) * u_part.z), 0).rg, flat_ = vec2(g.x, g.y - (dz.g > 1.5 && dz.g < 3.5 ? max(g.z, 0.0) / u_flat : 0.0));
		t1 = dz.r <= 0.0 ? low : mix(t1, low, smoothstep(0.40, 0.72, max(fogAt(flat_).r, fogAt(g.xy).r) + (cloudNoise_(flat_) - 0.5) * 0.45));
	}
	t1 = min(t1, low);
	if (t1 <= t0) return;
	vec3 a = u_eye.xyz + dir * t0, b = u_eye.xyz + dir * t1;
	float near_ = 0.0;
	for (int i = 0; i < 4; i++) near_ += fogAt(mix(a.xy, b.xy, float(i) / 3.0)).g;
	if (near_ < 0.03) return;
	const int N = 30;
	float len = distance(a, b), st = max(len / 24.0, 5.0), s = st * ign(gl_FragCoord.xy + u_cloud.w * 5.588238), T = 1.0, t = u_cloud.z, lit = 0.0;
	vec3 n = dir / length(dir), S = vec3(0.0), mid = vec3(0.0);
	float mw = 0.0, phase = 0.75 + 0.9 * pow(max(dot(n, u_sunw.xyz), 0.0), 4.0);
	// The wind: the layers lean to and fro, so it rolls over. They must never slide apart for good, or every puff ends as a streak.
	const vec2 WIND = vec2(11.0, 5.0);
	vec2 lean = WIND * 0.011 * (4.0 * sin(t * 0.11) + 2.5 * sin(t * 0.047));
	vec3 sun = vec3(u_sunw.xy + lean * u_sunw.z, u_sunw.z);
	for (int i = 0; i < N && s < len && T > 0.02; i++) {
		vec3 q = a + n * s;
		vec2 f = fogAt(q.xy);
		if (f.g < 0.03) { s += st * 2.0; continue; }
		vec2 sw = textureLod(u_noise, q.xy / 1500.0 + t * vec2(0.0021, -0.0013), 0.0).rg - 0.5; // slow eddies
		vec3 w = vec3(q.xy + sw * 210.0 + WIND * t * 1.1 + lean * q.z, q.z);
		float top, d = body(w, f, top);
		if (d <= 0.0) { s += max(st, (q.z - top) * 0.5 / -n.z); continue; } // the air above it
		// its edges fray (behind enough smoke nobody sees how)
		float e = textureLod(u_vol, vec3((w.xy + sw.yx * 60.0) / 150.0 - t * vec2(0.018, 0.0), q.z / 120.0 - t * 0.055), 0.0).g;
		float g = T > 0.35 ? textureLod(u_vol, vec3((w.yx + sw * 90.0) / 61.0, q.z / 55.0 - t * 0.09), 0.0).g : 0.45;
		d = max(d - (e * 0.65 + g * 0.35) * 0.62 * (1.25 - d), 0.0) * 1.5;
		if (d >= 0.004) {
			if (T > 0.3 || lit == 0.0) { float x; lit = exp(-(body(w + sun * 14.0, f, x) * 30.0 + body(w + sun * 50.0, f, x) * 50.0) * 0.034); }
			float up = clamp(q.z / max(u_cloud.x * 1.25, 1.0), 0.0, 1.0), k = 1.0 - exp(-d * st * 0.075);
			vec3 c = mix(vec3(0.030, 0.040, 0.068), vec3(0.175, 0.205, 0.270), up * up * 0.75 + 0.25 * up) + u_sunc * 0.46 * lit * (1.0 - 0.55 * exp(-d * 5.0)) * phase * (0.18 + 0.82 * up) * min(u_sunw.w, 1.2);
			S += T * k * c, mid += T * k * q, mw += T * k, T *= 1.0 - k;
			st *= 1.1;
		}
		s += st;
	}
	S *= u_cloud.y * mix(u_ambient, vec3(1.0), 0.25) * u_all;
	if (mw > 0.01) { // fires
		mid /= mw;
		vec3 r = turn(mid - u_eye.xyz, u_eye.w), v = vec3(r.x, -r.y * u_pitch.x + r.z * u_pitch.y, -r.y * u_pitch.y - r.z * u_pitch.x);
		for (int i = 0; i < u_nlights; i++) {
			float x = distance(u_lpos[i].xyz, v) / (u_lpos[i].w * 1.25);
			if (x < 1.0) S += u_lcol[i].rgb * (1.0 - x * x) * (1.0 - x * x) / (1.0 + 10.0 * x * x) * 0.16 * mw;
		}
	}
	T = smoothstep(0.015, 1.0, T);
	o = vec4(S, T);
}
void main()
{
	o = vec4(0.0, 0.0, 0.0, 1.0);
	float z = depthAt(u_depth, ivec2((gl_FragCoord.xy + u_part.xy) * u_part.z));
	vec3 p = viewPos(v_uv + u_part.xy / u_game.zw, z > 0.0 ? z : 9000.0);
	vec3 dir = turn(vec3(p.x, -p.y * u_pitch.x - p.z * u_pitch.y, p.y * u_pitch.y - p.z * u_pitch.x), -u_eye.w);
	if (u_cloud.x >= 0.0) fog(z, dir);
	if (u_nvents > 0) vents(dir, z > 0.0);
}
)";

// volumetric sunlight: march the view ray through the shadow map (half resolution, noise averaged by TAA)
static const char* SHAFT_FS = R"(
uniform sampler2D u_depth;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lmat;
uniform vec4 u_sun;   // view direction toward the sun, w strength
uniform vec4 u_march; // x max distance, y frame noise, z near start
uniform vec3 u_down;  // sin, cos of the camera's pitch, its height; 0: a sky, no ground outside the map
uniform sampler2D u_lit; // LIGHT_FS; a: 0 where the unexplored is
uniform float u_keep; // 0: that stays black
out vec4 o;
void main()
{
	float z = texelFetch(u_depth, ivec2(v_uv * vec2(textureSize(u_depth, 0))), 0).r; // (not mixed with the nothing beside it)
	vec3 dir = normalize(viewPos(v_uv, 1.0));
	float tmax = z > 0.0 ? length(viewPos(v_uv, z)) : u_down.z > 0.0 ? u_down.z / max(dir.z * u_down.x - dir.y * u_down.y, 0.01) : u_march.x;
	tmax = min(tmax, u_march.x);
	float t0 = u_march.z;
	const int N = 24;
	float j = ign(gl_FragCoord.xy);
	float lit = 0.0;
	for (int i = 0; i < N; i++) {
		float t = mix(t0, tmax, (float(i) + j) / float(N));
		vec4 lc = u_lmat * vec4(dir * t, 1.0);
		lc /= lc.w;
		vec3 s = vec3(lc.xy * 0.5 + 0.5, lc.z);
		float v = (any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))) || s.z > 1.0) ? 1.0 : texture(u_shadow, s);
		lit += v;
	}
	lit /= float(N);
	// forward scattering: brighter looking toward the sun
	float mu = dot(dir, u_sun.xyz);
	float phase = 0.35 + 0.65 * pow(max(mu, 0.0), 6.0);
	float amount = clamp((tmax - t0) / u_march.x, 0.0, 1.0);
	o = vec4(vec3(lit * phase * amount * max(u_keep, texelFetch(u_lit, ivec2(v_uv * vec2(textureSize(u_lit, 0))), 0).a)), amount);
}
)";

// bloom: bright pass + 13-tap downsample, tent upsample (Jimenez, CoD AW)
static const char* DOWN_FS = R"(
uniform sampler2D u_src;
uniform vec2 u_texel; // source texel
uniform int u_first;  // 1: bright pass from the lit image + glow
uniform sampler2D u_emit;
uniform float u_threshold;
out vec4 o;
vec3 tap(vec2 uv)
{
	vec3 c = texture(u_src, uv).rgb;
	if (u_first != 0) c = max(c - u_threshold, 0.0) + texture(u_emit, uv).rgb * texture(u_src, uv).a * 0.6;
	return c;
}
void main()
{
	vec2 t = u_texel;
	vec3 a = tap(v_uv + t * vec2(-2, 2)), b = tap(v_uv + t * vec2(0, 2)), c = tap(v_uv + t * vec2(2, 2));
	vec3 d = tap(v_uv + t * vec2(-2, 0)), e = tap(v_uv), f = tap(v_uv + t * vec2(2, 0));
	vec3 g = tap(v_uv + t * vec2(-2, -2)), h = tap(v_uv + t * vec2(0, -2)), i = tap(v_uv + t * vec2(2, -2));
	vec3 j = tap(v_uv + t * vec2(-1, 1)), k = tap(v_uv + t * vec2(1, 1)), l = tap(v_uv + t * vec2(-1, -1)), m = tap(v_uv + t * vec2(1, -1));
	vec3 r = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
	o = vec4(r, 1.0);
}
)";

static const char* UP_FS = R"(
uniform sampler2D u_src;  // the smaller level
uniform vec2 u_texel;
out vec4 o;
void main()
{
	vec2 t = u_texel;
	vec3 r = texture(u_src, v_uv).rgb * 4.0;
	r += (texture(u_src, v_uv + vec2(t.x, 0)).rgb + texture(u_src, v_uv - vec2(t.x, 0)).rgb + texture(u_src, v_uv + vec2(0, t.y)).rgb + texture(u_src, v_uv - vec2(0, t.y)).rgb) * 2.0;
	r += texture(u_src, v_uv + t).rgb + texture(u_src, v_uv - t).rgb + texture(u_src, v_uv + vec2(t.x, -t.y)).rgb + texture(u_src, v_uv + vec2(-t.x, t.y)).rgb;
	o = vec4(r / 16.0, 1.0);
}
)";

// tone mapping and grading -> display image (before the anti-aliasing)
static const char* TONE_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_bloom;
uniform sampler2D u_shafts;
uniform vec4 u_tone;    // exposure, contrast, saturation, bloom
uniform vec4 u_shaftp;  // rgb sun colour * strength
uniform float u_raw;    // 1: debug view, no grading
uniform float u_mid;    // contrast turns around this
out vec4 o;
vec3 shoulder(vec3 c)
{
	// identity below the knee, a long roll-off above: snow in the sun and next to a fire keeps its shading
	const float k = 0.55;
	vec3 x = max(c - k, 0.0);
	return min(c, vec3(k)) + (1.0 - k) * x / (x + 1.0 - k);
}
void main()
{
	vec3 c = texture(u_src, v_uv).rgb;
	if (u_raw > 0.5) { o = vec4(c, 1.0); return; }
	c += texture(u_bloom, v_uv).rgb * u_tone.w;
	vec4 sh = texture(u_shafts, v_uv);
	c += u_shaftp.rgb * sh.rgb;
	c *= u_tone.x;
	c = shoulder(c);
	float l = luma(c);
	c = mix(vec3(l), c, u_tone.z);
	c = clamp(mix(u_mid + (c - u_mid) * u_tone.y, u_mid * pow(max(c, vec3(1e-5)) / u_mid, vec3(u_tone.y)), step(c, vec3(u_mid))), 0.0, 1.0); // (the darks get darker, not black)
	o = vec4(c, 1.0);
}
)";

// temporal anti-aliasing: reproject through the game's camera, clip history to the neighbourhood (YCoCg)
static const char* TAA_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_hist;
uniform sampler2D u_depth;
out vec4 o;
vec3 ycocg(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }
vec3 rgb(vec3 y) { return vec3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z); }
void main()
{
	vec2 texel = 1.0 / u_game.zw;
	vec3 c = texture(u_src, v_uv).rgb;
	vec2 dz0 = texture(u_depth, v_uv).rg;
	if (u_cur.z < 0.5 || (dz0.r <= 0.0 && abs(dz0.g - 6.0) > 0.5)) { o = vec4(c, 1.0); return; } // interface: as is
	// nearest depth of the 3x3 (edges keep the foreground's motion)
	float z = texture(u_depth, v_uv).r;
	vec3 m1 = vec3(0.0), m2 = vec3(0.0);
	for (int y = -1; y <= 1; y++)
		for (int x = -1; x <= 1; x++) {
			vec2 uv = v_uv + vec2(x, y) * texel;
			vec3 s = ycocg(texture(u_src, uv).rgb);
			m1 += s, m2 += s * s;
			float zs = texture(u_depth, uv).r;
			if (zs > 0.0 && (z <= 0.0 || zs < z)) z = zs;
		}
	vec2 puv = prevUV(v_uv - u_jit, z);
	if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))) { o = vec4(c, 1.0); return; }
	vec3 h = ycocg(texture(u_hist, puv).rgb);
	vec3 mu = m1 / 9.0, sigma = sqrt(max(m2 / 9.0 - mu * mu, 0.0));
	vec3 hi = mu + sigma * 1.25;
	// clip toward the centre of the box (less flicker than clamping)
	vec3 d = h - mu;
	vec3 ext = max(hi - mu, vec3(1e-4));
	float k = max(max(abs(d.x) / ext.x, abs(d.y) / ext.y), abs(d.z) / ext.z);
	if (k > 1.0) h = mu + d / k;
	vec3 r = rgb(mix(h, ycocg(c), u_cur.w));
	o = vec4(max(r, 0.0), 1.0);
}
)";

// NR may change its interpretation of an unchanged surface on every frame.
// Compare the pre-NR scene (history alpha), not the neural result, to detect real changes.
static const char* NR_FS = R"(
uniform sampler2D u_src, u_base, u_hist, u_depth;
out vec4 o;
void main() {
	vec2 p = v_uv + u_jit;
	vec2 d = 0.65 / vec2(textureSize(u_base, 0));
	vec2 e = vec2(d.x,-d.y);
	vec3 a = texture(u_base,p+d).rgb, b = texture(u_base,p-d).rgb;
	vec3 f = texture(u_base,p+e).rgb, g = texture(u_base,p-e).rgb;
	vec3 base = .25 * (a+b+f+g);
	vec3 center = texture(u_base,p).rgb;
	float lum = dot(base, vec3(.25,.5,.25));
	vec3 c = texture(u_src, v_uv).rgb;
	float k = u_cur.w;
	// Restore source contours selectively where reconstruction disagrees.
	vec3 span = max(max(a,b),max(f,g)) - min(min(a,b),min(f,g));
	float edge = smoothstep(.10,.45,max(length(span),length(center-base)));
	float mismatch = smoothstep(.08,.38,length(c-center));
	c = mix(c, clamp(c, base - .42, base + .42), k);
	c = mix(c, center, .55*k*edge*mismatch);
	o = vec4(c,lum);
	if (u_cur.z < .5) return;
	vec2 mv;
	vec2 prev = prevUV(v_uv, texture(u_depth,p).r, mv);
	if (any(lessThan(prev,vec2(0))) || any(greaterThan(prev,vec2(1)))) return;
	vec2 sizePx = vec2(textureSize(u_base,0));
	// Reject changed poses (sentinel vectors) and fast independent movement.
	float speed = length(mv*sizePx);
	if (speed >= 4.) return;
	float pan = length((prev-v_uv-mv)*sizePx);
	vec4 old = texture(u_hist,prev);
	float moving = smoothstep(.05,1.,max(speed,pan));
	float keep = (1.-smoothstep(.05,4.,speed)) * (1.-smoothstep(4.,20.,pan));
	float delta = abs(lum-old.a);
	keep *= 1.-smoothstep(.035,.14,delta*(1.+moving));
	if (keep <= 0.) return;
	if (moving > 0.) {
		// Clip reprojected colours at newly exposed edges, including equal-luma changes.
		vec2 px = 1./vec2(textureSize(u_src,0));
		vec3 l = texture(u_src,v_uv-vec2(px.x,0)).rgb, r = texture(u_src,v_uv+vec2(px.x,0)).rgb;
		vec3 t = texture(u_src,v_uv-vec2(0,px.y)).rgb, h = texture(u_src,v_uv+vec2(0,px.y)).rgb;
		vec3 lo = min(c,min(min(l,r),min(t,h))), hi = max(c,max(max(l,r),max(t,h)));
		keep *= 1.-moving*mix(.24,1.,smoothstep(.10,.36,length(old.rgb-c)));
		old.rgb = mix(old.rgb,clamp(old.rgb,lo-.025,hi+.025),moving);
	}
	o.rgb = mix(c,old.rgb,min(k,.94)*keep);
}
)";

// for poprt (upright rows, as D3D has them): depth 0..1 and motion vectors (render px to last frame, y down)
static const char* GUIDE_FS = R"(
uniform sampler2D u_depth;
layout(location = 0) out vec4 o_depth;
layout(location = 1) out vec4 o_motion;
void main()
{
	vec2 uv = vec2(v_uv.x, 1.0 - v_uv.y);
	ivec2 sz = textureSize(u_depth, 0);
	vec2 dz = texelFetch(u_depth, min(ivec2(uv * vec2(sz)), sz - 1), 0).rg;
	float z = dz.r;
	o_depth = vec4(z > 0.0 ? 1.0 - 32.0 / max(z, 32.0) : 1.0);
	vec2 mv = vec2(0.0);
	if (u_cur.z > 0.5 && (z > 0.0 || abs(dz.g - 6.0) < 0.5)) { // the world and the sky; the interface stays put
		vec2 c = uv - u_jit;
		vec2 p = prevUV(c, z);
		if (p.x >= 0.0) mv = (p - c) * u_game.zw * vec2(1.0, -1.0);
	}
	o_motion = vec4(mv, 0.0, 0.0);
}
)";

// for the ray tracer, at its resolution (upright, nearest: depths never mixed across edges): view normal + depth, albedo + class
static const char* FXG_FS = R"(
uniform sampler2D u_normal;
uniform sampler2D u_albedo;
uniform sampler2D u_depth, u_more;
layout(location = 0) out vec4 o_geom;
layout(location = 1) out vec4 o_alb;
void main()
{
	ivec2 sz = textureSize(u_depth, 0);
	ivec2 p = min(ivec2(vec2(v_uv.x, 1.0 - v_uv.y) * vec2(sz)), sz - 1);
	vec2 dz = texelFetch(u_depth, p, 0).rg;
	vec3 n = texelFetch(u_normal, p, 0).xyz;
	vec3 d = vec3(dz, texelFetch(u_more, p, 0).r);
	o_geom = vec4((dot(n, n) > 1e-8 ? normalize(n) : vec3(0.0, 0.0, -1.0)) * (d.g > 1.5 && d.g < 3.5 ? 1.0 + d.b : 1.0), dz.r);
	o_alb = vec4(texelFetch(u_albedo, p, 0).rgb, dz.g / 9.0);
}
)";

// contrast-adaptive sharpening (after TAA / DLSS); after DLSS it also puts the interface back as it was
static const char* SHARP_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_orig;
uniform sampler2D u_depth;
uniform float u_amount;
uniform float u_restore;
out vec4 o;
void main()
{
	vec2 t = 1.0 / u_game.zw;
	if (u_restore > 0.5) {
		vec2 dz = texture(u_depth, v_uv).rg;
		if (dz.r <= 0.0 && abs(dz.g - 6.0) > 0.5) { o = vec4(texture(u_orig, v_uv).rgb, 1.0); return; }
	}
	vec3 c = texture(u_src, v_uv).rgb;
	vec3 n = texture(u_src, v_uv + vec2(0, t.y)).rgb, s = texture(u_src, v_uv - vec2(0, t.y)).rgb;
	vec3 e = texture(u_src, v_uv + vec2(t.x, 0)).rgb, w = texture(u_src, v_uv - vec2(t.x, 0)).rgb;
	vec3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
	vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
	vec3 wgt = -amp * mix(0.125, 0.2, u_amount);
	vec3 r = (c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt);
	o = vec4(mix(c, clamp(r, 0.0, 1.0), clamp(u_amount * 2.0, 0.0, 1.0)), 1.0);
}
)";

// Depth of field: a thin lens, its blur circle B |1 - focus / z| (B: the blur far away). It focuses by itself on the
// middle of the screen, as a camera does: the median depth of a 5 x 5 grid there (the sky and the interface don't
// count), eased over time.
static const char* FOCUS_FS = R"(
uniform sampler2D u_depth;
uniform sampler2D u_emit; // a: the interface's cover
uniform sampler2D u_prev; // last frame's focus (1 x 1)
uniform vec2 u_ease;      // how far toward the new focus this frame, 1: the last one is there
out vec4 o;
void main()
{
	ivec2 sz = textureSize(u_depth, 0);
	float d[25];
	int n = 0;
	for (int y = 0; y < 5; y++)
		for (int x = 0; x < 5; x++) {
			ivec2 p = ivec2((vec2(0.38) + vec2(x, y) * 0.06) * vec2(sz));
			float z = texelFetch(u_depth, p, 0).r;
			if (z > 0.0 && texelFetch(u_emit, p, 0).a < 0.5) d[n++] = z;
		}
	for (int i = 1; i < n; i++) {
		float v = d[i];
		int j = i - 1;
		for (; j >= 0 && d[j] > v; j--) d[j + 1] = d[j];
		d[j + 1] = v;
	}
	float prev = texelFetch(u_prev, ivec2(0), 0).r, f = prev;
	if (n > 0) f = u_ease.y > 0.5 ? exp(mix(log(prev), log(d[n / 2]), u_ease.x)) : d[n / 2];
	else if (u_ease.y < 0.5) f = 1e6;
	o = vec4(f);
}
)";

// The blur at half resolution, in one pass (D. Gustafsson's "bokeh depth of field in a single pass"): a golden-angle
// spiral out to the largest blur; a point adds in where its own blur circle reaches the centre, one behind the centre
// no wider than twice the centre's (a sharp front keeps its edge, a blurred front spreads over what's behind it).
// Alpha: how much of the blurred picture to take (the point's own blur, or a nearer one's over it).
static const char* DOF_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_depth;
uniform sampler2D u_emit;
uniform sampler2D u_focus;
uniform vec4 u_dof; // blur far away (this target's px), the largest, the spiral's step
out vec4 o;
ivec2 full(vec2 uv) { ivec2 s = textureSize(u_depth, 0); return clamp(ivec2(uv * vec2(s)), ivec2(0), s - 1); }
float zAt(vec2 uv) { float z = texelFetch(u_depth, full(uv), 0).r; return z > 0.0 ? z : 1e7; } // the sky: far away
uniform vec2 u_sharp; // how much nearer, farther than the focus nothing blurs
float coc(float z, float zf) { float d = zf / z - 1.0; return min(u_dof.x * max(d - u_sharp.x, max(-d - u_sharp.y, 0.0)), u_dof.y); }
void main()
{
	float zf = texelFetch(u_focus, ivec2(0), 0).r;
	vec2 px = 1.0 / u_game.zw;
	float zc = zAt(v_uv), rc = coc(zc, zf);
	vec3 sum = texture(u_src, v_uv).rgb;
	if (rc < 0.25) { // sharp, and nothing blurred near it: done
		float any = 0.0;
		for (int i = 0; i < 8; i++) { float a = float(i) * 0.7853982; any = max(any, coc(zAt(v_uv + vec2(cos(a), sin(a)) * px * u_dof.y * ((i & 1) == 0 ? 0.95 : 0.45)), zf)); }
		if (any < 0.5) { o = vec4(sum, 0.0); return; }
	}
	float tot = 1.0, near = 0.0, r = u_dof.z;
	for (float a = 0.0; r < u_dof.y; a += 2.39996323) {
		vec2 uv = v_uv + vec2(cos(a), sin(a)) * px * r;
		float z = zAt(uv), rs = coc(z, zf);
		if (z > zc) rs = min(rs, rc * 2.0);
		float m = smoothstep(r - 0.5, r + 0.5, rs) * (1.0 - min(texelFetch(u_emit, full(uv), 0).a, 1.0)); // not the interface
		sum += mix(sum / tot, texture(u_src, uv).rgb, m);
		tot += 1.0;
		if (z < zc) near = max(near, rs * m);
		r += u_dof.z / r;
	}
	o = vec4(sum / tot, smoothstep(0.25, 1.0, max(rc, near)));
}
)";

// over the sharp picture at full resolution; the interface stays sharp
static const char* DOFMIX_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_blur;
uniform sampler2D u_emit;
out vec4 o;
void main()
{
	vec4 c = texture(u_src, v_uv), b = texture(u_blur, v_uv);
	o = vec4(mix(c.rgb, b.rgb, b.a * (1.0 - min(texture(u_emit, v_uv).a, 1.0))), c.a);
}
)";

