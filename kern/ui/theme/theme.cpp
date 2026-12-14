#include "ui/theme/theme.hpp"
#include <cstdio>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace kern::ui {

constinit Theme g_theme{};

namespace {

constinit const Theme kDefaults{};

enum class Kind : uint8_t { Col, Num, Spring, Ease, Font };

struct Key {
    const char* key;
    Kind kind;
    std::size_t off;   // offset of the field in Theme
    const char* doc;
    const char* section;
};

#define KERN_SECTION(title) section = title;
#define KERN_COL(f, k, rgb, d) add(k, Kind::Col, offsetof(Theme, f), d, section);
#define KERN_NUM(f, k, v, d) add(k, Kind::Num, offsetof(Theme, f), d, section);
#define KERN_SPRING(f, k, o, z, d) add(k, Kind::Spring, offsetof(Theme, f), d, section);
#define KERN_EASE(f, k, c, d) add(k, Kind::Ease, offsetof(Theme, f), d, section);
#define KERN_FONT(f, k, file, d) add(k, Kind::Font, offsetof(Theme, f), d, section);

struct Table {
    static constexpr int kMaxKeys = 1024;   // tokens.def + 16 track colours; add() refuses past it
    Key keys[kMaxKeys];
    int n = 0;
    char track_keys[16][24];
    void add(const char* k, Kind kind, std::size_t off, const char* doc, const char* section) {
        if (n >= kMaxKeys) {
            std::fprintf(stderr, "theme: more than %d tokens, raise Table::kMaxKeys\n", kMaxKeys);
            std::abort();
        }
        keys[n++] = Key{k, kind, off, doc, section};
    }
    Table() {
        const char* section = "";
#include "ui/theme/tokens.def"
        section = "colour: tracks (screen side of ipc/palette.hpp; the pads keep the palette)";
        for (int i = 0; i < 16; ++i) {
            std::snprintf(track_keys[i], sizeof track_keys[i], "colour.track.%d", i);
            add(track_keys[i], Kind::Col, offsetof(Theme, track) + sizeof(Col) * std::size_t(i),
                kern::palette::kNames[i], section);
        }
    }
};
#undef KERN_SECTION
#undef KERN_COL
#undef KERN_NUM
#undef KERN_SPRING
#undef KERN_EASE
#undef KERN_FONT

const Table& table() {
    static const Table t;
    return t;
}

struct EaseName { const char* name; EaseFn fn; };
constexpr EaseName kEases[] = {
    {"linear", ease::linear}, {"out_cubic", ease::out_cubic}, {"in_out_cubic", ease::in_out_cubic},
    {"out_expo", ease::out_expo}, {"out_back", ease::out_back},
};

template <class V> V& at(Theme& t, std::size_t off) { return *reinterpret_cast<V*>(reinterpret_cast<char*>(&t) + off); }
template <class V> const V& at(const Theme& t, std::size_t off) {
    return *reinterpret_cast<const V*>(reinterpret_cast<const char*>(&t) + off);
}

// Shortest decimal that reads back as the same float, so a dump round-trips bit for bit.
void fmt_float(char* out, std::size_t n, float v) {
    if (v == float(int(v)) && v > -1e6f && v < 1e6f) { std::snprintf(out, n, "%d", int(v)); return; }
    for (int p = 1; p <= 9; ++p) {
        std::snprintf(out, n, "%.*g", p, double(v));
        if (std::strtof(out, nullptr) == v) return;
    }
}

const char* skip_ws(const char* s) { while (*s == ' ' || *s == '\t') ++s; return s; }

// Parses one value at `s` into `t`; returns the end of the value or nullptr on error.
const char* parse_value(const Key& k, const char* s, Theme& t) {
    char* end = nullptr;
    switch (k.kind) {
    case Kind::Col: {
        Col c{};
        const char* p = s;
        if (*p == '#') ++p;
        else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
        else return nullptr;
        errno = 0;
        const unsigned long v = std::strtoul(p, &end, 16);
        if (end - p != 6 || errno) return nullptr;
        c.rgb = uint32_t(v);
        if (*end == '/') {
            const char* q = end + 1;
            c.a = std::strtof(q, &end);
            if (end == q || c.a < 0 || c.a > 1) return nullptr;
        }
        at<Col>(t, k.off) = c;
        return end;
    }
    case Kind::Num: {
        const float v = std::strtof(s, &end);
        if (end == s) return nullptr;
        at<float>(t, k.off) = v;
        return end;
    }
    case Kind::Spring: {
        SpringSpec sp{};
        sp.omega = std::strtof(s, &end);
        if (end == s || sp.omega <= 0) return nullptr;
        const char* q = skip_ws(end);
        if (*q && *q != '#' && *q != '\n' && *q != '\r') {
            char* e2 = nullptr;
            sp.zeta = std::strtof(q, &e2);
            if (e2 == q || sp.zeta <= 0) return nullptr;
            end = e2;
        }
        at<SpringSpec>(t, k.off) = sp;
        return end;
    }
    case Kind::Ease: {
        std::size_t len = 0;
        while (s[len] && !std::isspace(static_cast<unsigned char>(s[len])) && s[len] != '#') ++len;
        for (const EaseName& e : kEases)
            if (std::strlen(e.name) == len && std::strncmp(e.name, s, len) == 0) {
                at<EaseFn>(t, k.off) = e.fn;
                return s + len;
            }
        return nullptr;
    }
    case Kind::Font: {
        std::size_t len = 0;
        while (s[len] && !std::isspace(static_cast<unsigned char>(s[len])) && s[len] != '#') ++len;
        if (len == 0 || len >= sizeof Theme::font_sans) return nullptr;
        char* f = &at<char>(t, k.off);
        std::memcpy(f, s, len);
        f[len] = 0;
        return s + len;
    }
    }
    return nullptr;
}

void note(ThemeLog* log, int line, const char* what, const char* key, std::size_t key_len) {
    if (!log || log->first_error[0]) return;
    std::snprintf(log->first_error, sizeof log->first_error, "line %d: %s '%.*s'", line, what, int(key_len), key);
}

}  // namespace

const Theme& theme_defaults() { return kDefaults; }

void theme_derive(Theme& t) {
    t.main_y = t.header_h;
    t.main_h = kPanelH - t.header_h - t.strip_h;
    t.id = id_colours(t.track, t.id_chroma, t.id_light_min, t.id_light_max);
}

int theme_key_count() { return table().n; }

bool theme_parse(const char* text, Theme& t, ThemeLog* log) {
    const Table& tab = table();
    int line = 0, errors = 0;
    for (const char* s = text; s && *s;) {
        ++line;
        const char* eol = std::strchr(s, '\n');
        const char* next = eol ? eol + 1 : nullptr;
        if (!eol) eol = s + std::strlen(s);
        const char* p = skip_ws(s);
        if (p < eol && *p != '#' && *p != '\r') {
            const char* key = p;
            while (p < eol && *p != '=' && *p != ' ' && *p != '\t') ++p;
            const std::size_t key_len = std::size_t(p - key);
            p = skip_ws(p);
            const Key* k = nullptr;
            for (int i = 0; i < tab.n && !k; ++i)
                if (std::strlen(tab.keys[i].key) == key_len && std::strncmp(tab.keys[i].key, key, key_len) == 0) k = &tab.keys[i];
            if (key_len == 4 && std::strncmp(key, "base", 4) == 0) {
                // `base = other.theme`: applied by theme_load_file before this file.
            } else if (p >= eol || *p != '=') {
                ++errors; if (log) ++log->errors;
                note(log, line, "expected key = value at", key, key_len);
            } else if (!k) {
                if (log) ++log->unknown;
                note(log, line, "unknown key", key, key_len);
            } else {
                const char* v = skip_ws(p + 1);
                Theme tmp = t;
                const char* end = parse_value(*k, v, tmp);
                const char* rest = end ? skip_ws(end) : nullptr;
                if (!end || (rest < eol && *rest != '#' && *rest != '\r')) {
                    ++errors; if (log) ++log->errors;
                    note(log, line, "bad value for", key, key_len);
                } else {
                    t = tmp;
                    if (log) ++log->set;
                }
            }
        }
        s = next;
    }
    theme_derive(t);
    return errors == 0;
}

namespace {

char* slurp_file(const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return nullptr;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0 || n > (1 << 20)) { std::fclose(f); return nullptr; }
    char* buf = static_cast<char*>(std::malloc(std::size_t(n) + 1));
    const std::size_t got = buf ? std::fread(buf, 1, std::size_t(n), f) : 0;
    std::fclose(f);
    if (buf) buf[got] = 0;
    return buf;
}

// The value of a `base = file` line in `text` (a path relative to `path`'s folder) into `out`.
bool base_of(const char* text, const char* path, char* out, std::size_t n) {
    for (const char* s = text; s && *s;) {
        const char* p = skip_ws(s);
        if (std::strncmp(p, "base", 4) == 0 && (p[4] == ' ' || p[4] == '\t' || p[4] == '=')) {
            p = skip_ws(p + 4);
            if (*p != '=') return false;
            p = skip_ws(p + 1);
            std::size_t len = 0;
            while (p[len] && !std::isspace(static_cast<unsigned char>(p[len])) && p[len] != '#') ++len;
            if (!len) return false;
            const char* slash = std::strrchr(path, '/');
            const int dir = p[0] == '/' || !slash ? 0 : int(slash - path + 1);
            std::snprintf(out, n, "%.*s%.*s", dir, path, int(len), p);
            return true;
        }
        const char* eol = std::strchr(s, '\n');
        s = eol ? eol + 1 : nullptr;
    }
    return false;
}

bool load_rec(const char* path, Theme& t, ThemeLog* log, int depth) {
    char* buf = slurp_file(path);
    if (!buf) return false;
    char base[512];
    bool ok = true;
    if (depth < 4 && base_of(buf, path, base, sizeof base)) {
        ThemeLog bl;
        if (!load_rec(base, t, &bl, depth + 1)) {
            ok = false;
            if (log) { ++log->errors; note(log, 0, "cannot read base", base, std::strlen(base)); }
        }
    }
    ok = theme_parse(buf, t, log) && ok;
    std::free(buf);
    return ok;
}

}  // namespace

bool theme_load_file(const char* path, Theme& t, ThemeLog* log) {
    t = kDefaults;
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fclose(f);
    return load_rec(path, t, log, 0);
}

void theme_write(const Theme& t, std::FILE* out) {
    const Table& tab = table();
    const char* section = nullptr;
    std::fprintf(out,
                 "# KERN UI theme (kern/ui/theme/README.md). key = value; '#' starts a comment.\n"
                 "# Colours #RRGGBB or #RRGGBB/alpha, springs \"omega zeta\", sizes in logical px.\n"
                 "# Keys left out keep the built-in default.\n");
    for (int i = 0; i < tab.n; ++i) {
        const Key& k = tab.keys[i];
        if (k.section != section) {
            section = k.section;
            std::fprintf(out, "\n# ---- %s\n", section);
        }
        char v[64];
        switch (k.kind) {
        case Kind::Col: {
            const Col& c = at<Col>(t, k.off);
            if (c.a == 1.f) std::snprintf(v, sizeof v, "#%06X", unsigned(c.rgb));
            else { char a[24]; fmt_float(a, sizeof a, c.a); std::snprintf(v, sizeof v, "#%06X/%s", unsigned(c.rgb), a); }
            break;
        }
        case Kind::Num: fmt_float(v, sizeof v, at<float>(t, k.off)); break;
        case Kind::Spring: {
            const SpringSpec& sp = at<SpringSpec>(t, k.off);
            char o[24], z[24];
            fmt_float(o, sizeof o, sp.omega);
            fmt_float(z, sizeof z, sp.zeta);
            std::snprintf(v, sizeof v, "%s %s", o, z);
            break;
        }
        case Kind::Ease: {
            const char* name = "out_cubic";
            for (const EaseName& e : kEases) if (e.fn == at<EaseFn>(t, k.off)) name = e.name;
            std::snprintf(v, sizeof v, "%s", name);
            break;
        }
        case Kind::Font: std::snprintf(v, sizeof v, "%s", &at<char>(t, k.off)); break;
        }
        std::fprintf(out, "%-32s = %-18s # %s\n", k.key, v, k.doc);
    }
}

}  // namespace kern::ui
