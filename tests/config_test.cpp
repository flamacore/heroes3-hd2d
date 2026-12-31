// Settings as players share them: text and code there and back, broken ones refused. No Heroes III files needed.
#include "h3hd.h"
#include "config.h"
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <set>
std::string g_dir, g_own;
void logf(const char*, ...) {}
static int s_bad;
#define OK(x) do { if (!(x)) printf("BAD line %d: %s\n", __LINE__, #x), s_bad++; } while (0)
static float at_(const Config& c, const Opt& o) { return o.i ? (float)(c.*o.i) : c.*o.f; }
static int differ(const Config& a, const Config& b, bool look) // how many settings, of the look or of the rest
{
	int n = 0;
	for (int i = 0; i < N_OPTS; i++) if (OPTS[i].key && config_look(OPTS[i]) == look) n += fabsf(at_(a, OPTS[i]) - at_(b, OPTS[i])) > .0051f;
	return n;
}
int main()
{
	const Config def;
	std::set<std::string> keys;
	int look = 0;
	for (int i = 0; i < N_OPTS; i++) if (const Opt& o = OPTS[i]; o.key) {
		OK(keys.insert(o.key).second);
		if (config_look(o)) { look++; OK(o.lo >= -200 && o.hi <= 455); } // (what a code can hold)
	}
	OK(look > 100 && look < 256 && (int)keys.size() - look == 18); // (every name in the list of this computer's settings is a setting)
	Config odd; // everything somewhere else than at its default
	for (int i = 0; i < N_OPTS; i++) if (const Opt& o = OPTS[i]; o.key) {
		const float v = at_(def, o) == o.hi ? o.lo : o.hi;
		if (o.i) odd.*o.i = (int)v; else odd.*o.f = v;
	}
	OK(differ(odd, def, true) == look && differ(odd, def, false) == 18);

	cfg = odd;
	const std::string code = config_code(), text = config_text(false), all = config_text(true);
	printf("%d settings to share, code of %zu characters, file of %zu\n", look, code.size(), text.size());
	OK(code.size() < 1900 && code.find_first_of("_*~`|<>@#=") == code.npos); // (a Discord message; nothing it would format)
	for (const std::string& t : { code, text, "try mine: " + code + " and tell me", code.substr(0, 300) + "\r\n" + code.substr(300) }) { // the look comes over, the rest stays
		cfg = def;
		OK(config_read(t, false) == look && !differ(cfg, odd, true) && !differ(cfg, def, false));
	}
	cfg = def; OK(config_read(all, false) == look && !differ(cfg, def, false)); // somebody's whole h3hd.ini: only its look
	cfg = def; OK(config_read(all, true) == look + 18 && !differ(cfg, odd, true) && !differ(cfg, odd, false)); // one's own: everything
	for (const std::string& t : { code.substr(0, code.size() - 1), code.substr(0, 100), std::string("H3D:"), std::string("H3D:AAAA"), [&] { std::string c = code; c[50] = c[50] == 'A' ? 'B' : 'A'; return c; }() }) {
		cfg = def; OK(config_read(t, false) == -1 && !differ(cfg, def, true)); // cut off, mistyped
	}
	for (const std::string& t : { std::string(), std::string("hello"), std::string(70000, 'x'), std::string("; Heroes3D 9.9\nnew_thing = 3\n"), std::string("sun = nan"), std::string("fps_limit = 60"), std::string("sun\0= 1", 7) }) {
		cfg = odd; OK(config_read(t, false) == 0 && !differ(cfg, odd, true) && !differ(cfg, odd, false));
	}
	cfg = odd; OK(config_read("sun = 0.5\r\n", false) == 1 && cfg.sun == .5f && differ(cfg, odd, true) == 1); // a line somebody typed
	cfg = odd; OK(config_read("; Heroes3D 0.1\nsun = 0.5\n", false) == 1 && cfg.sun == .5f && differ(cfg, def, true) == 1); // an old version's whole set
	cfg = def; OK(config_read("sun = 1e30\nshadows = -5\nfog_smoke = 99\nsky = inf", false) == 4 && cfg.sun == 2 && cfg.shadows == 0 && cfg.fog_smoke == 2 && cfg.sky == 3); // stays in its limits
	for (int seed = 1; seed < 20000; seed++) { // rubbish in a code
		std::string c = code.substr(0, 4 + seed % 60);
		for (size_t i = 4; i < c.size(); i++) c[i] = (char)(33 + (seed * 7919u + (unsigned)i * 104729u) % 90);
		cfg = def, config_read(c, false);
		for (int i = 0; i < N_OPTS; i++) if (const Opt& o = OPTS[i]; o.key) if (const float v = at_(cfg, o); !(v >= o.lo && v <= o.hi)) { OK(!"out of its limits"); break; }
	}
	puts(s_bad ? "settings BAD" : "settings OK");
	return s_bad != 0;
}
