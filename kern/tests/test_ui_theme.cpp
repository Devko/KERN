// UI theme layer (ui/theme): the .theme parser and writer, default.theme == the built-in tokens,
// the example themes load cleanly, and the token lint: no literal colours, type sizes, radii,
// strokes, glows, springs or decays in ui/app (and no literal colours in ui/kit), so every visual
// decision stays in ui/theme/tokens.def.
#include <dirent.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "tests/ui_check.hpp"
#include "ui/theme/theme.hpp"

using namespace kern::ui;

namespace {

std::string kern_root() {
    std::string f = __FILE__;   // .../kern/tests/test_ui_theme.cpp
    for (int i = 0; i < 2; ++i) f = f.substr(0, f.rfind('/'));
    return f;
}

std::string slurp(const std::string& p) {
    std::string s;
    if (std::FILE* f = std::fopen(p.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}

std::string dump(const Theme& t) {
    std::FILE* f = std::tmpfile();
    theme_write(t, f);
    std::fflush(f);
    std::rewind(f);
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
    return s;
}

// ---------------------------------------------------------------- lint

// Source with comments and string / char literals blanked (same length, newlines kept).
std::string code_only(const std::string& s) {
    std::string o = s;
    for (size_t i = 0; i < o.size(); ++i) {
        if (o[i] == '/' && i + 1 < o.size() && o[i + 1] == '/') {
            while (i < o.size() && o[i] != '\n') o[i++] = ' ';
        } else if (o[i] == '/' && i + 1 < o.size() && o[i + 1] == '*') {
            while (i + 1 < o.size() && !(o[i] == '*' && o[i + 1] == '/')) { if (o[i] != '\n') o[i] = ' '; ++i; }
            if (i + 1 < o.size()) o[i] = o[i + 1] = ' ';
        } else if (o[i] == '"' || o[i] == '\'') {
            const char q = o[i];
            o[i] = ' ';
            for (++i; i < o.size() && o[i] != q; ++i) {
                if (o[i] == '\\') o[i++] = ' ';
                if (i < o.size() && o[i] != '\n') o[i] = ' ';
            }
            if (i < o.size()) o[i] = ' ';
        }
    }
    return o;
}

bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// A bare numeric literal: 12, 1.5f, .5f, 3.f.
bool numeric(const std::string& a) {
    if (a.empty()) return false;
    size_t i = a[0] == '-' ? 1 : 0;
    bool digit = false;
    for (; i < a.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(a[i]))) digit = true;
        else if (a[i] == '.') continue;
        else if ((a[i] == 'f' || a[i] == 'F') && i + 1 == a.size()) continue;
        else return false;
    }
    return digit;
}
bool zero(const std::string& a) { return numeric(a) && std::strtod(a.c_str(), nullptr) == 0.0; }

// Arguments of the call whose '(' or '{' is at `open`.
std::vector<std::string> args_at(const std::string& s, size_t open) {
    std::vector<std::string> out;
    int depth = 0;
    size_t st = open + 1;
    for (size_t j = open; j < s.size(); ++j) {
        const char c = s[j];
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') {
            if (--depth == 0) { out.push_back(trim(s.substr(st, j - st))); return out; }
        } else if (c == ',' && depth == 1) { out.push_back(trim(s.substr(st, j - st))); st = j + 1; }
    }
    return out;
}

int line_of(const std::string& s, size_t pos) { return 1 + int(std::count(s.begin(), s.begin() + long(pos), '\n')); }

struct Rule { const char* fn; int arg; const char* what; };
// Positions that take a style value (type size, radius, stroke, glow, tracking).
constexpr Rule kRules[] = {
    {"text", 3, "type size"}, {"textf", 3, "type size"}, {"text_fit", 4, "type size"}, {"measure", 1, "type size"},
    {"fit_size", 2, "type size"}, {"fit_size", 5, "type size"}, {"nvgFontSize", 1, "type size"},
    {"rrect", 4, "radius"}, {"rrect_stroke", 4, "radius"}, {"glow_rect", 4, "radius"}, {"nvgRoundedRect", 5, "radius"},
    {"rrect_stroke", 5, "stroke"}, {"line", 4, "stroke"}, {"nvgStrokeWidth", 1, "stroke"}, {"ring", 3, "stroke"},
    {"draw_ring", 4, "stroke"}, {"arc", 6, "stroke"},
    {"glow_rect", 5, "glow"}, {"glow_circle", 3, "glow"},
    {"nvgTextLetterSpacing", 1, "tracking"}, {"decay", 1, "decay time"},
};

int lint_file(const std::string& path, const std::string& name, bool app) {
    const std::string src = code_only(slurp(path));
    int bad = 0;
    auto report = [&](size_t pos, const char* what, const std::string& v) {
        std::fprintf(stderr, "%s:%d: literal %s '%s': use a theme token (ui/theme/tokens.def)\n", name.c_str(),
                     line_of(src, pos), what, v.c_str());
        ++bad;
    };
    // Colours: 0xRRGGBB (six digits; longer constants are masks) and nvgRGB*.
    for (size_t i = 0; i + 8 <= src.size(); ++i) {
        if (src[i] == '0' && (src[i + 1] == 'x' || src[i + 1] == 'X') && (i == 0 || !ident(src[i - 1]))) {
            size_t j = i + 2;
            while (j < src.size() && std::isxdigit(static_cast<unsigned char>(src[j]))) ++j;
            if (j - i - 2 == 6 && (j >= src.size() || !ident(src[j]))) report(i, "colour", src.substr(i, 8));
        }
    }
    if (!app) return bad;   // the kit's colour helpers build NVGcolors themselves
    for (size_t p = src.find("nvgRGB"); p != std::string::npos; p = src.find("nvgRGB", p + 1)) report(p, "colour", "nvgRGB");
    for (const Rule& r : kRules) {
        const size_t n = std::strlen(r.fn);
        for (size_t p = src.find(r.fn); p != std::string::npos; p = src.find(r.fn, p + 1)) {
            if (p > 0 && ident(src[p - 1])) continue;
            size_t q = p + n;
            if (q < src.size() && ident(src[q])) continue;
            while (q < src.size() && src[q] == ' ') ++q;
            if (q >= src.size() || src[q] != '(') continue;
            const auto a = args_at(src, q);
            if (!std::strcmp(r.fn, "measure") && a.size() < 3) continue;
            if (int(a.size()) > r.arg && numeric(a[size_t(r.arg)]) && !zero(a[size_t(r.arg)])) report(p, r.what, a[size_t(r.arg)]);
        }
    }
    // Springs: in a statement that names Spring, no (value, <number>...) initialiser.
    size_t st = 0;
    while (st < src.size()) {
        size_t end = src.find(';', st);
        if (end == std::string::npos) end = src.size();
        const std::string stmt = src.substr(st, end - st);
        const size_t sp = stmt.find("Spring");
        if (sp != std::string::npos) {
            for (size_t k = sp; k < stmt.size(); ++k) {
                if (stmt[k] != '(' && stmt[k] != '{') continue;
                const auto a = args_at(stmt, k);
                if (a.size() >= 2 && numeric(a[1])) report(st + k, "spring", a[1]);
            }
        }
        st = end + 1;
    }
    return bad;
}

std::vector<std::string> list(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() > 4 && (n.compare(n.size() - 4, 4, ".cpp") == 0 || n.compare(n.size() - 4, 4, ".hpp") == 0))
                out.push_back(n);
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

int main() {
    const std::string root = kern_root();

    // Built-in theme: constant-initialised from tokens.def and the pads' palette.
    {
        UCHECK(T.text.rgb == 0xECE6D8u && T.text.a == 1.f);   // the instrument panel's ink (graphite-light.theme: 0xEEF0F3)
        UCHECK(T.look_panel == 1 && T.glow_k == 0 && T.bg.rgb == 0x12110Fu && T.queue.rgb != T.rec.rgb);
        UCHECK(T.r12 == 0 && T.sheen == 0 && T.shadow_a == 0 && T.float_a == 0);
        UCHECK(T.id[0].rgb == 0xCF966Eu);                    // track 0 printed at half chroma; the pads keep theirs
        UCHECK(T.header_h == 56 && T.strip_h == 112 && T.main_y == 56 && T.main_h == 632);
        UCHECK(T.track[0].rgb == (uint32_t(kern::palette::kTrack[0].r) << 16 | uint32_t(kern::palette::kTrack[0].g) << 8 |
                                  kern::palette::kTrack[0].b));
        UCHECK(T.sp_land.omega == 26 && T.sp_land.zeta == 0.55f);
        UCHECK(std::strcmp(T.font_sans_bold, "BarlowCondensedTF-Bold.ttf") == 0);
        UCHECK(std::strcmp(T.font_mono, "B612Mono-Regular.ttf") == 0);
        UCHECK(T.mute_ease == ease::out_cubic);
        UCHECK(dump(T) == dump(theme_defaults()));
        UCHECK(theme_key_count() > 200);
    }
    // default.theme is the built-in theme, key for key (regenerate with kern-ui --theme-dump).
    {
        Theme t;
        ThemeLog log;
        UCHECK(theme_load_file((root + "/ui/theme/default.theme").c_str(), t, &log));
        UCHECK(log.unknown == 0 && log.errors == 0);
        UCHECK(log.set == theme_key_count());
        UCHECK(dump(t) == dump(theme_defaults()));
        UCHECK(slurp(root + "/ui/theme/default.theme") == dump(theme_defaults()));
    }
    // Every example theme loads without unknown keys or bad values (classic and stage on their base).
    for (const char* name : {"stage.theme", "classic.theme", "graphite.theme"}) {
        Theme t;
        ThemeLog log;
        UCHECK(theme_load_file((root + "/ui/theme/" + name).c_str(), t, &log));
        if (log.unknown || log.errors) std::fprintf(stderr, "%s: %s\n", name, log.first_error);
        UCHECK(log.unknown == 0 && log.errors == 0 && log.set > 0);
    }
    // The live Graphite treatment keeps the panel's full control layout.
    {
        Theme t;
        UCHECK(theme_load_file((root + "/ui/theme/graphite.theme").c_str(), t));
        UCHECK(t.look_panel == 1 && t.glow_k == 0 && t.strip_band_h == T.strip_band_h);
    }
    // graphite-light.theme is complete (every key) and is Graphite & Light; classic.theme sits on it.
    {
        Theme t;
        ThemeLog log;
        UCHECK(theme_load_file((root + "/ui/theme/graphite-light.theme").c_str(), t, &log));
        UCHECK(log.set == theme_key_count());
        UCHECK(t.look_panel == 0 && t.text.rgb == 0xEEF0F3u && t.glow_k == 1 && t.id_chroma == 1);
        UCHECK(std::strcmp(t.font_sans_bold, "Inter-Bold.ttf") == 0 && std::strcmp(t.font_mono, "JetBrainsMono-Medium.ttf") == 0);
        UCHECK(t.id[5].rgb == t.track[5].rgb);   // no cap: the pads' colours
        Theme c;
        UCHECK(theme_load_file((root + "/ui/theme/classic.theme").c_str(), c));
        UCHECK(c.text.rgb == 0xE8EAEDu && c.look_panel == 0 && c.glow_k == 1 && c.r12 > 0);
        UCHECK(std::strcmp(c.font_sans, "Inter-Medium.ttf") == 0);
    }
    // base = file: applied first, relative to the file's folder; a missing base is an error.
    {
        const std::string d = "/tmp";
        if (std::FILE* f = std::fopen((d + "/kern-tb-a.theme").c_str(), "w")) { std::fputs("colour.text = #010101\ncolour.text2 = #020202\n", f); std::fclose(f); }
        if (std::FILE* f = std::fopen((d + "/kern-tb-b.theme").c_str(), "w")) { std::fputs("# on a\nbase = kern-tb-a.theme\ncolour.text2 = #030303\n", f); std::fclose(f); }
        if (std::FILE* f = std::fopen((d + "/kern-tb-c.theme").c_str(), "w")) { std::fputs("base = kern-tb-missing.theme\ncolour.text = #040404\n", f); std::fclose(f); }
        Theme t;
        ThemeLog log;
        UCHECK(theme_load_file((d + "/kern-tb-b.theme").c_str(), t, &log));
        UCHECK(t.text.rgb == 0x010101 && t.text2.rgb == 0x030303 && log.unknown == 0 && log.errors == 0 && log.set == 1);
        Theme u;
        ThemeLog ul;
        UCHECK(!theme_load_file((d + "/kern-tb-c.theme").c_str(), u, &ul));
        UCHECK(ul.errors == 1 && u.text.rgb == 0x040404);
        for (const char* n : {"/kern-tb-a.theme", "/kern-tb-b.theme", "/kern-tb-c.theme"}) std::remove((d + n).c_str());
    }
    // Screen ID colours: the pads' hue, chroma and lightness capped (colour.id.*); no cap = the pads'.
    {
        UCHECK(id_colour(Col{0xFF7A1A, 1.f}, 0.5f, 0.62f, 0.76f).rgb == 0xCF966Eu);   // orange (README: #CF966E)
        UCHECK(id_colour(Col{0x3A9BFF, 1.f}, 0.5f, 0.62f, 0.76f).rgb == 0x6E9DCFu);   // sky (README #6E9ECF: CSS rounds the hue)
        UCHECK(id_colour(Col{0x123456, 1.f}, 1.f, 0.f, 1.f).rgb == 0x123456u);
        Theme t = theme_defaults();
        UCHECK(theme_parse("colour.id.chroma = 0.5\ncolour.id.light_min = 0.62\ncolour.id.light_max = 0.76\ncolour.track.0 = #FF7A1A\n", t));
        UCHECK(t.id[0].rgb == 0xCF966Eu && t.track[0].rgb == 0xFF7A1Au);
    }
    // Parser: values, comments, partial files, errors with their line.
    {
        Theme t = theme_defaults();
        ThemeLog log;
        const char* txt =
            "# comment\n"
            "colour.text = #102030          # trailing comment\n"
            "  colour.light=#FFFFFF/0.5\n"
            "\n"
            "type.size.13 = 14.5\n"
            "motion.spring.ui = 18\n"
            "motion.spring.land = 20 0.4\n"
            "motion.mute_ease = linear\n"
            "font.mono = Other.ttf\n"
            "layout.header_h = 72\n"
            "colour.track.3 = 0x00FF00\r\n";
        UCHECK(theme_parse(txt, t, &log));
        UCHECK(log.set == 9 && log.unknown == 0 && log.errors == 0);
        UCHECK(t.text.rgb == 0x102030 && t.text.a == 1.f);
        UCHECK(t.light.rgb == 0xFFFFFF && t.light.a == 0.5f);
        UCHECK(t.fs13 == 14.5f);
        UCHECK(t.sp_ui.omega == 18 && t.sp_ui.zeta == 1);
        UCHECK(t.sp_land.omega == 20 && t.sp_land.zeta == 0.4f);
        UCHECK(t.mute_ease == ease::linear);
        UCHECK(std::strcmp(t.font_mono, "Other.ttf") == 0);
        UCHECK(t.main_y == 72 && t.main_h == 800 - 72 - 112);
        UCHECK(t.track[3].rgb == 0x00FF00);
        UCHECK(t.text2.rgb == theme_defaults().text2.rgb);   // untouched keys keep their value
        // Round trip: write, parse into defaults, same theme.
        Theme u = theme_defaults();
        UCHECK(theme_parse(dump(t).c_str(), u));
        UCHECK(dump(u) == dump(t));

        Theme e = theme_defaults();
        ThemeLog el;
        UCHECK(!theme_parse("colour.text = #12345\nno.such.key = 1\ncolour.bg = #000000 junk\nmotion.spring.ui = -3\nlayout.pad 5\n"
                            "colour.text2 = #010203\n",
                            e, &el));
        UCHECK(el.errors == 4 && el.unknown == 1 && el.set == 1);
        UCHECK(std::strstr(el.first_error, "line 1") != nullptr);
        UCHECK(e.text.rgb == theme_defaults().text.rgb && e.bg.rgb == theme_defaults().bg.rgb);
        UCHECK(e.text2.rgb == 0x010203);
        Theme m;
        UCHECK(!theme_load_file("/nonexistent/x.theme", m));
        UCHECK(dump(m) == dump(theme_defaults()));
    }
    // LP19: anything carrying a live decision reads at about 70 cm in low light on the 7-inch panel
    // (1280 x 800 on a 7-inch diagonal: 8.49 px/mm). Floors: type.live_min, the cap height of the
    // decision itself (NEXT's name, the countdown, a waiting STOP ALL), at least 3.5 mm (17 arcmin
    // at 70 cm); type.live_min_text, the words with it (when it lands, the countdown's unit, the
    // strip band's prompt) and the live-state row, at least 1.9 mm (9 arcmin). The sizes that set
    // them stay at or above the floors, in the built-in theme and in every example theme.
    {
        const float px_mm = std::sqrt(1280.f * 1280.f + 800.f * 800.f) / (7.f * 25.4f);
        auto live_ok = [&](const Theme& t, const char* name) {
            // The smallest idle labels must remain readable on both the base and raised panels.
            auto luminance = [](unsigned rgb) {
                auto linear = [](unsigned n) {
                    const double v = (n & 255) / 255.0;
                    return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
                };
                return .2126 * linear(rgb >> 16) + .7152 * linear(rgb >> 8) + .0722 * linear(rgb);
            };
            for (auto bg : {t.bg, t.panel})
                for (auto fg : {t.text2, t.text3})
                    UCHECK((luminance(fg.rgb) + .05) / (luminance(bg.rgb) + .05) >= 4.5);
            if (!std::strcmp(name, "graphite.theme"))
                UCHECK((luminance(t.faint.rgb) + .05) / (luminance(t.bg.rgb) + .05) >= 4.5);
            const float cap = t.cap_h;
            const bool ok = t.live_min / px_mm >= 3.5f && t.live_min_text / px_mm >= 1.85f &&
                            t.fs_next * cap >= t.live_min && t.fs96 * cap >= t.live_min &&
                            t.fs_live * cap >= t.live_min_text && t.fs_live_row * cap >= t.live_min_text &&
                            t.live_squeeze >= 0.75f && t.live_squeeze <= 1.f;
            if (!ok) std::fprintf(stderr, "%s: a live decision's type is under its floor (LP19)\n", name);
            return ok;
        };
        UCHECK(live_ok(theme_defaults(), "built-in"));
        // The panel's band holds the prompt at its size with half a unit of air above and below it.
        UCHECK(T.strip_band_h >= T.fs_live * T.cap_h + T.grid_unit);
        for (const char* name : {"default.theme", "stage.theme", "classic.theme", "graphite.theme"}) {
            Theme t;
            UCHECK(theme_load_file((root + "/ui/theme/" + name).c_str(), t));
            UCHECK(live_ok(t, name));
        }
    }
    // Lint: every style value of the pages comes from the theme.
    {
        // ui/theme/lint-allow.txt: files not yet on tokens (one name per line, '#' comments).
        std::vector<std::string> allow;
        {
            const std::string a = slurp(root + "/ui/theme/lint-allow.txt");
            size_t i = 0;
            while (i < a.size()) {
                size_t e = a.find('\n', i);
                if (e == std::string::npos) e = a.size();
                std::string ln = a.substr(i, e - i);
                if (const size_t h = ln.find('#'); h != std::string::npos) ln = ln.substr(0, h);
                ln = trim(ln);
                if (!ln.empty()) allow.push_back(ln);
                i = e + 1;
            }
        }
        int bad = 0, files = 0;
        for (const std::string& f : list(root + "/ui/app")) {
            if (std::find(allow.begin(), allow.end(), f) != allow.end()) {
                std::printf("lint: ui/app/%s exempt (ui/theme/lint-allow.txt)\n", f.c_str());
                continue;
            }
            bad += lint_file(root + "/ui/app/" + f, "ui/app/" + f, true);
            ++files;
        }
        for (const std::string& f : list(root + "/ui/kit")) {
            bad += lint_file(root + "/ui/kit/" + f, "ui/kit/" + f, false);
            ++files;
        }
        UCHECK(files > 20);
        UCHECK(bad == 0);
        // The lint itself catches what it should.
        const std::string probe = "/tmp/kern-theme-lint-probe.cpp";
        if (std::FILE* f = std::fopen(probe.c_str(), "w")) {
            std::fputs("// 0x123456 in a comment is fine\n"
                       "void f() { g.rrect(0, 0, 1, 1, 6, hex(0xABCDEF)); g.text(0, 0, kSans, 13, 0, c, \"0x123456\");\n"
                       "  g.rrect(0, 0, 1, 1, 0, c); Spring s_{0, 30, 1.f}; uint32_t m = 0xFFFFFFFFu; decay(a, 0.2f); }\n",
                       f);
            std::fclose(f);
            UCHECK(lint_file(probe, "probe", true) == 5);   // radius, colour, size, spring, decay
            std::remove(probe.c_str());
        }
    }
    return uitest_result("test_ui_theme");
}
