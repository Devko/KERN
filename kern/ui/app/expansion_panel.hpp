// SM32. A temporary program audition belongs to the open browser. The engine
// owns the assignment, preview and pad mix. This panel only keeps a cursor.
#pragma once
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/presets.hpp"
#include "core/machines.hpp"
#include "core/sample_data.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace kern::ui {

class ExpansionPanel {
    Rect body_{};
    bool open_ = false, tail_ = false;
    int track_ = 0, filter_ = 4, page_ = 0, first_ = 0, pick_ = -1, threshold_ = 1;
    int down_ = -1, finger_ = -1, note_ = -1, down_note_ = -1;
    uint32_t gen_ = 0, down_gen_ = 0;
    uint16_t turn_ = 0, push_ = 0;
    int cursor_ = -1, pending_ = -1, drag_start_ = 0, jump_ = -1;
    bool push_pending_ = false, list_down_ = false, scrolling_ = false, rack_ = false;
    int pad_ = -1;
    double lease_ = 0;
    char path_[kSampleEntryLen]{};
    enum Page { Browser, Search, Patterns, Edit, Kits, Replace, Performance } view_ = Browser;
    int slot_ = 1, pattern_ = 0, drag_value_ = 0;
    bool memory_ = false;
    bool overwrite_ = false;
    double confirm_until_ = 0;
    static constexpr const char* patterns[] = {"AUTO", "HOUSE", "BREAKS", "HIP HOP", "CHORDS", "BASS", "MELODY"};
    enum {
        Back = 11,
        Rescan,
        Prev,
        Next,
        Groove,
        Cancel,
        Assign,
        Reset,
        Swap,
        Low,
        High,
        Velocity,
        Done, Find, PackPrev, AllPacks, PackNext, ChoosePattern, EditSound, KitSlots, Replacement, Save, Load,
        PerformKeys, Memory, Jump,
        Minus = 40, Plus = 60, Field = 80, Pattern = 100, Slot = 110, Key = 150,
        Hear = Key + 128,
        Fav = Hear + kSampleListMax,
        Pad = Fav + kSampleListMax
    };

    void clear() {
        pick_ = cursor_ = pending_ = jump_ = -1;
        push_pending_ = false;
        path_[0] = 0;
    }
    void browse(Frame& f, int filter, int page, bool last = false) {
        clear();
        tail_ = last;
        first_ = 0;
        filter_ = filter;
        page_ = page;
        f.act.cmd(Cmd::SampleBrowse, track_, 0, page, filter, int(f.m.ev.sample_gen));
    }
    void cancel(Frame& f) {
        if (rack_) f.act.cmd(Cmd::SampleAudition, track_, 0, 0, 0);
        else f.act.cmd(Cmd::Expansion, track_, 0, kXpCancel);
    }
    bool ready(const EngineView& v) const { return v.xp_filter == filter_ && v.xp_page == page_; }
    int rows(const EngineView& v) const { return ready(v) ? std::min(int(v.sample_count), kSampleListMax) : 0; }
    void hear(Frame& f, int index) {
        const auto& v = f.m.ev;
        if (index < 0 || index >= rows(v) || v.sample_busy) return;
        pending_ = -1;
        push_pending_ = false;
        pick_ = cursor_ = index;
        std::memcpy(path_, v.sample[index].name, sizeof path_);
        path_[sizeof path_ - 1] = 0;
        if (memory_) f.act.cmd(Cmd::SampleBrowse, track_, 0, index, 13, int(v.sample_gen));
        else if (rack_) f.act.cmd(Cmd::SampleAudition, track_, 0, index, 1, int(v.sample_gen));
        else f.act.cmd(Cmd::Expansion, track_, pattern_, kXpHear, index, int(v.sample_gen));
    }
    // Keep an absolute destination while a 128-entry storage page is in flight.
    // Only a push reads audio. Coalesce further turns before requesting another page.
    void jog(Frame& f, int delta, bool push) {
        const auto& v = f.m.ev;
        if (!v.xp_total || v.xp_scanning || v.xp_filter != filter_) return;
        const int base = pending_ >= 0 ? pending_ : page_ * kSampleListMax +
            (cursor_ >= first_ && cursor_ < first_ + 6 ? cursor_ : first_);
        const int dest = std::clamp(base + delta, 0, int(v.xp_total) - 1);
        push = push || (!delta && push_pending_);
        if (!ready(v) || dest / kSampleListMax != page_) {
            if (ready(v)) browse(f, filter_, dest / kSampleListMax);
            pending_ = dest;
            push_pending_ = push;
            return;
        }
        pending_ = -1;
        push_pending_ = false;
        cursor_ = dest % kSampleListMax;
        first_ = std::clamp(first_, std::max(0, cursor_ - 5), cursor_);
        if (push) hear(f, cursor_);
    }
    static int last_start(int total) {
        return std::max(total - 6, (total - 1) / kSampleListMax * kSampleListMax);
    }
    void show_from(Frame& f, int dest) {
        const int page = dest / kSampleListMax;
        if (page != page_) browse(f, filter_, page);
        first_ = dest % kSampleListMax;
        cursor_ = pick_ >= first_ && pick_ < first_ + 6 ? pick_ : -1;
        pending_ = -1;
        push_pending_ = false;
    }
    void scroll(Frame& f, Pointer& p, bool release) {
        const auto& v = f.m.ev;
        if (!v.xp_total || v.xp_filter != filter_) return;
        const float distance = (p.y0 - p.y) * 8 / body_.h;
        if (!scrolling_ && std::fabs(distance) < .5f) return;
        scrolling_ = true;
        // Follow a slow drag row by row. A quick flick travels up to eight screens.
        const double gain = release ? std::clamp(.65 / std::max(.08, f.now - p.t0), 1., 8.) : 1.;
        show_from(f, std::clamp(drag_start_ + int(std::round(distance * gain)), 0, last_start(v.xp_total)));
    }
    Rect cell(float x, float y, float w) const {
        return {body_.x + x * body_.w / 10, body_.y + y * body_.h / 8, w * body_.w / 10, body_.h / 8};
    }

    static bool keys(const EngineView& v) { return !v.xpm_preview && v.xpm_kind == 2; }
    static int target(const EngineView& v) { return keys(v) ? 128 : int(v.xpm_note); }
    static bool writable(const EngineView& v) {
        return !v.xpm_preview && !v.xpm_loading && !v.xp_pending && !v.sample_busy;
    }
    bool occupied(const EngineView& v) const { return (v.xp_slots & (1u << (slot_ - 1))) != 0; }
    static int value(const EngineView& v, int i) { return i < 6 ? v.xpm_mix[i] : v.xpm_shape[i - 6]; }
    void adjust(Frame& f, int i, int delta) {
        if (view_ == Performance) {
            if (delta) f.act.cmd(Cmd::Expansion,track_,i,kXpPerformance,128,delta);
            return;
        }
        if (delta)
            f.act.cmd(Cmd::Expansion, track_, i < 6 ? i : i - 6, i < 6 ? kXpPad : kXpShape, down_note_, delta);
    }
    template<class Button>
    void editor(const EngineView& v, Button button) const {
        char text[64];
        const bool key = keys(v);
        const bool can = writable(v) && (key || (v.xpm_drum && v.xpm_note < 128));
        if (view_ == Performance) {
            constexpr const char* names[] = {"VEL FILTER","VEL AMP","PRESSURE","WHEEL","VOICE","GLIDE","STEAL","BRIGHT","SWELL","SPACE"};
            constexpr const char* routes[] = {"DEFAULT","BRIGHT","SWELL","VIBRATO","REVERB"};
            constexpr const char* modes[] = {"POLY","MONO","LEGATO"};
            constexpr const char* steal[] = {"QUIETEST","OLDEST","NEWEST"};
            button(cell(0,0,8),-1,"KEYGROUP PERFORMANCE");
            for (int i=0;i<10;++i) {
                const int v0=v.xp_perf[i], x=(i%2)*5, y=1+i/2;
                const char* label = (i==2||i==3) ? routes[std::min(v0,4)] :
                    i==4 ? modes[std::min(v0,2)] : i==6 ? steal[std::min(v0,2)] : nullptr;
                if (label) std::snprintf(text,sizeof text,"%s   %s",names[i],label);
                else std::snprintf(text,sizeof text,"%s   %d",names[i],v0);
                button(cell(x,y,.65f),Minus+i,"-",false,can && key);
                button(cell(x+.65f,y,3.7f),Field+i,text,false,can && key);
                button(cell(x+4.35f,y,.65f),Plus+i,"+",false,can && key);
            }
            button(cell(0,6,10),PerformKeys,"SOUND CONTROLS");
            button(cell(0,7,10),-1,"DRAG A VALUE OR TAP - / +");
            return;
        }
        if (key) button(cell(0,6,10),PerformKeys,"PERFORMANCE   /   VOICES, EXPRESSION AND MACROS");
        if (key)
            std::snprintf(text, sizeof text, "KEYGROUP   /   ALL KEYS");
        else
            std::snprintf(text, sizeof text, "DRUM   /   NOTE %d", v.xpm_note);
        button(cell(0, 0, 5), -1, text);
        button(cell(5, 0, 3), Reset, key ? "RESET KEYS" : "RESET PAD", false, can);
        constexpr const char* names[] = {"TUNE", "FINE", "LEVEL", "PAN", "DECAY", "CHOKE", "FILTER", "ATTACK",
            "RELEASE", "SEND B", "START", "LOOP IN", "LOOP OUT", "MODE", "ART.", "EXPRESSION"};
        constexpr const char* modes[] = {"LAYER", "ROUND ROBIN", "RANDOM"};
        constexpr const char* arts[] = {"DEFAULT", "SHORT", "SUSTAIN", "SOFT"};
        for (int i = key ? 6 : 0; i < (key ? 16 : 14); ++i) {
            const int j = key ? i - 6 : i;
            const int cols = key ? 2 : 3;
            const float width = 10.f / cols;
            const float x = (j % cols) * width, y = 1 + j / cols;
            const int n = value(v, i);
            const char* label = i == 13 ? modes[std::clamp(n, 0, 2)] :
                i == 14 ? arts[std::clamp(n, 0, 3)] : i == 12 && !n ? "OFF" : nullptr;
            if (label)
                std::snprintf(text, sizeof text, "%s  %s", names[i], label);
            else
                std::snprintf(text, sizeof text, "%s  %d", names[i], n);
            button(cell(x, y, .65f), Minus + i, "-", false, can);
            button(cell(x + .65f, y, width - 1.3f), Field + i, text, false, can);
            button(cell(x + width - .65f, y, .65f), Plus + i, "+", false, can);
        }
        button(cell(0, 7, 10), -1, "DRAG A VALUE TO CHANGE IT   /   TAP - OR + FOR SMALL STEPS");
    }

    // Shared draw and hit geometry. No invisible hit when a filter is still landing.
    int paint(Frame& f, const Pointer* touch) const {
        Gfx& g = f.g;
        const auto& v = f.m.ev;
        const bool draw = !touch;
        const auto ink = hex(T.text), dim = hex(T.text3);
        int hit = -1;
        auto button = [&](Rect r, int op, const char* text, bool active = false, bool enabled = true) {
            if (!draw) {
                if (enabled && op >= 0 && r.contains(touch->x, touch->y))
                    hit = op;
                return;
            }
            if (active)
                g.reversed(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
            g.hrule(r.x, r.b(), r.w);
            g.vrule(r.x, r.y, r.h, hex(T.rule_faint));
            const auto ink_color = active ? hex(T.bg) : !enabled ? hex(T.faint) : op < 0 ? dim : ink;
            if (g.measure(kSansBold, T.fs22 * T.fit_squeeze, text) > r.w - 12) {
                draw_value_name(g, r.x + 6, r.cy() + T.fs22 * T.cap_h * .5f, r.w - 12, T.fs22, 0, ink_color, text);
            } else {
                g.text_fit(r.cx(), r.cy(), r.w - 12, kSansBold, T.fs22, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                           ink_color, text);
            }
        };
        const int count = rows(v);
        char text[144];
        const bool drum = v.xpm_drum && v.xpm_note < 128;
        const bool wav = pick_ >= 0 && pick_ < count && !(v.sample[pick_].flags & (kSampleEntryKit | kSampleEntryKeys));
        const bool matches = !v.xpm_preview || v.xp_preview_row == pick_ + 1;
        const bool can_swap = matches && wav && drum && !v.xpm_loading && !v.sample_busy && !v.xp_pending;
        if (view_ != Browser)
            button(cell(8, 0, 2), Done, "BACK");
        if (view_ == Search) {
            button(cell(0, 0, 8), -1, "SEARCH EXPANSIONS");
            button(cell(0, 1, 8), -1, *v.sample_query ? v.sample_query : "ENTER A NAME");
            button(cell(8, 1, 2), Key, "CLEAR");
            constexpr const char* keyboard[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_.'"};
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 10; ++j) {
                    const char c = keyboard[i][j];
                    const char label[] = {c, 0};
                    button(cell(j, i + 2, 1), Key + c, label);
                }
            button(cell(0, 6, 8), Key + ' ', "SPACE");
            button(cell(8, 6, 2), Key + 8, "DELETE");
            std::snprintf(text, sizeof text, "%u MATCHES IN THIS FILTER", unsigned(v.xp_total));
            button(cell(0, 7, 7), -1, text);
            button(cell(7, 7, 3), Done, "DONE", true);
            return hit;
        }
        if (view_ == Patterns) {
            button(cell(0, 0, 8), -1, "AUDITION PATTERN");
            for (int i = 0; i < 7; ++i)
                button(cell(0, i + 1, 5), Pattern + i, patterns[i], pattern_ == i);
            button(cell(5, 3, 5), -1, "PLAY GROOVE WHEN STOPPED");
            button(cell(5, 4, 5), -1, "YOUR TRACK PATTERN STAYS INTACT");
            return hit;
        }
        if (view_ == Edit || view_ == Performance) {
            editor(v, button);
            return hit;
        }
        if (view_ == Kits) {
            button(cell(0, 0, 8), -1, "USER KITS");
            for (int i = 0; i < 32; ++i) {
                std::snprintf(text, sizeof text, "%02d %s", i + 1, v.xp_slots & (1u << i) ? "USED" : "-");
                button(cell(1.25f * (i % 8), 1 + i / 8, 1.25f), Slot + i, text, slot_ == i + 1);
            }
            std::snprintf(text, sizeof text, "SLOT %02d   /   %.31s", slot_, occupied(v) ? v.xp_slot_names[slot_-1] : "EMPTY");
            button(cell(0, 5, 10), -1, text);
            button(cell(0, 6, 10), -1, overwrite_ ? "SAVE AGAIN TO REPLACE THIS KIT" :
                v.playing ? "STOP PLAYBACK TO LOAD A KIT" : "SAVES THE TRACK SOUND AND EDITS BY REFERENCE");
            button(cell(0, 7, 5), Load, "LOAD TO TRACK", false, occupied(v) && !v.playing && writable(v));
            button(cell(5, 7, 5), Save, overwrite_ ? "CONFIRM OVERWRITE" : "SAVE TRACK", overwrite_,
                   writable(v) && (v.xpm_drum || keys(v) || v.sample_nzones));
            return hit;
        }
        if (view_ == Replace) {
            button(cell(0, 0, 8), -1, "REPLACE A DRUM SOUND");
            const char* base = std::strrchr(path_, '/');
            button(cell(0, 2, 10), -1, base ? base + 1 : path_);
            button(cell(0, 3, 10), -1, "TO CHANGE THE TARGET, CANCEL PREVIEW AND HIT A PAD");
            button(cell(0, 4, 10), -1, "LOWER VELOCITIES KEEP THE ORIGINAL SOUND");
            button(cell(0, 5, 1), Low, "-");
            std::snprintf(text, sizeof text, "VELOCITY %d+", threshold_);
            const Rect slider = cell(1, 5, 8);
            button(slider, Velocity, text);
            if (draw) {
                g.hrule(slider.x, slider.b() - 6, slider.w, hex(T.rule_faint), 2);
                g.hrule(slider.x, slider.b() - 6, slider.w * threshold_ / 127.f, ink, 3);
            }
            button(cell(9, 5, 1), High, "+");
            std::snprintf(text, sizeof text, "REPLACE NOTE %d AT VELOCITY %d+", v.xpm_note, threshold_);
            button(cell(0, 6, 10), Swap, text, can_swap, can_swap);
            return hit;
        }
        constexpr const char* filters[] = {"DRUMS", "KEYS", "SAMPLES", "FAVORITES", "RECENT"};
        if (rack_) {
            button(cell(0, 0, 2), 6, "WAV SAMPLES", true);
            button(cell(2, 0, 6), -1, "FOR FULL KITS USE SAMPLER > DRUMS");
        } else {
            for (int i = 0; i < 5; ++i)
                button(cell(1.6f * i, 0, 1.6f), 4 + i, filters[i], filter_ == 4 + i);
        }
        button(cell(8, 0, 1), Rescan, v.xp_scanning ? "SCANNING" : "RESCAN", false, !v.xp_scanning);
        button(cell(9, 0, 1), Back, "BACK");

        for (int i = 0; i < 6 && i + first_ < count; ++i) {
            const int index = first_ + i;
            const auto& entry = v.sample[index];
            const Rect r = cell(0, i + 1, 5.25f);
            if (!draw) {
                if (!v.sample_busy && r.contains(touch->x, touch->y))
                    hit = Hear + index;
            } else {
                const char* base = std::strrchr(entry.name, '/');
                const char* pack = std::strstr(entry.name, "/Expansions/");
                pack = pack ? pack + 12 : entry.name;
                const char* sep = std::strchr(pack, '/');
                const int n = sep ? int(sep - pack) : 0;
                const char* kind = entry.flags & kSampleEntryKeys  ? "KEYS"
                                   : entry.flags & kSampleEntryKit ? "DRUMS"
                                                                   : "WAV";
                std::snprintf(text, sizeof text, "%s   %.*s", kind, std::min(n, 76), pack);
                const bool on = index == cursor_;
                if (on)
                    g.reversed(r.x, r.y, r.w, r.h);
                g.hrule(r.x, r.b(), r.w);
                nvgSave(f.vg);
                nvgIntersectScissor(f.vg, r.x, r.y, r.w, r.h);
                g.text_fit(r.x + 14, r.y + r.h * .35f, r.w - 26, kSansBold, T.fs24, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                           on ? hex(T.bg) : ink, base ? base + 1 : entry.name);
                g.text_fit(r.x + 14, r.y + r.h * .76f, r.w - 26, kSansSemi, T.fs_legend,
                           NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, on ? hex(T.bg) : dim, text);
                nvgRestore(f.vg);
            }
            const bool fav = entry.flags & kSampleEntryFav;
            button(cell(5.25f, i + 1, .75f), Fav + index, fav ? "FAV" : "+ FAV", fav);
        }
        if (!count)
            button(cell(0, 3, 6), -1, v.xp_scanning || !ready(v) ? "INDEXING EXPANSIONS" : "NO ENTRIES IN THIS FILTER");
        if (cursor_ >= 0 && cursor_ != pick_)
            std::snprintf(text, sizeof text, memory_ ? "PUSH FOR SIZE" : "PUSH JOG TO PREVIEW");
        else if (rack_)
            std::snprintf(text, sizeof text, "%s", v.sample_audition ? "PREVIEW" : "TAP OR PUSH JOG TO PREVIEW");
        else if (v.xp_pending)
            std::snprintf(text, sizeof text, "QUEUED   /   NEXT BAR");
        else if (memory_) {
            if (pick_ < 0) std::snprintf(text,sizeof text,"PICK A FILE");
            else if (v.xp_estimate_entry != pick_) std::snprintf(text,sizeof text,"PUSH FOR SIZE");
            else if (v.xp_estimate_bytes == UINT64_MAX) std::snprintf(text,sizeof text,"IN MEMORY");
            else if (!v.xp_estimate_bytes) std::snprintf(text,sizeof text,"NO ESTIMATE");
            else if (v.xp_estimate_bytes < 1048576)
                std::snprintf(text,sizeof text,"%u KiB / %.0f MiB FREE",unsigned((v.xp_estimate_bytes+1023)/1024),double(v.xp_free_bytes)/1048576.);
            else std::snprintf(text,sizeof text,"%.1f / %.1f MiB FREE",double(v.xp_estimate_bytes)/1048576.,double(v.xp_free_bytes)/1048576.);
        }
        else if (v.xp_progress)
            std::snprintf(text,sizeof text,"LOADING   %u%%",unsigned(v.xp_progress));
        else if (v.xpm_loading)
            std::snprintf(text, sizeof text, "LOADING");
        else if (!matches)
            std::snprintf(text, sizeof text, "PUSH TO PREVIEW");
        else if (v.xpm_preview)
            std::snprintf(text, sizeof text, "PREVIEW   %+.1f dB", double(v.xpm_trim));
        else
            std::snprintf(text, sizeof text, v.xp_cached ? "CACHED   /   PREVIEW" : "TAP OR PUSH TO PREVIEW");
        button(cell(6, 1, rack_ ? 4 : 2.85f), -1, text);
        if (!rack_) button(cell(8.85f,1,1.15f),Memory,memory_ ? "HEAR" : "SIZE",memory_,writable(v));
        std::snprintf(text, sizeof text, "SEARCH    %s", v.sample_query);
        button(cell(6, 2, 4), Find, text, *v.sample_query);
        button(cell(6, 3, .65f), PackPrev, "<", false, v.sample_pack_count);
        button(cell(6.65f, 3, 2.7f), AllPacks, *v.sample_pack ? v.sample_pack : "ALL PACKS", *v.sample_pack);
        button(cell(9.35f, 3, .65f), PackNext, ">", false, v.sample_pack_count);
        if (rack_) {
            for (int i = 0; i < kRackPads; ++i) {
                std::snprintf(text, sizeof text, "%d", i + 1);
                button(cell(6 + .5f * (i % 8), 4 + i / 8, .5f), Pad + i, text, pad_ == i);
            }
            if (pad_ < 0) std::snprintf(text, sizeof text, "CHOOSE A PAD");
            else if (v.rack_have & (1u << pad_))
                std::snprintf(text, sizeof text, "PAD %d   /   %.7s", pad_ + 1, v.rack_name[pad_]);
            else std::snprintf(text, sizeof text, "PAD %d   /   EMPTY", pad_ + 1);
            button(cell(6, 6, 4), -1, text);
        } else {
            std::snprintf(text, sizeof text, "GROOVE    %s", patterns[pattern_]);
            button(cell(6, 4, 4), ChoosePattern, text);
            button(cell(6, 5, 2), EditSound, keys(v) ? "EDIT KEYS" : "EDIT PAD", false, writable(v) && (drum || keys(v)));
            button(cell(8, 5, 2), KitSlots, "USER KITS", false, writable(v));
            if (v.xpm_drum) {
                std::snprintf(text, sizeof text, wav ? "REPLACE NOTE %d WITH WAV" : "CHOOSE WAV FOR NOTE %d", v.xpm_note);
                button(cell(6, 6, 4), Replacement, drum ? text : "HIT A PAD TO EDIT", false, can_swap && cursor_ == pick_);
            } else
                button(cell(6, 6, 4), -1, "ASSIGN KEEPS THE PATTERN");
        }
        button(cell(0, 7, 1), Prev, "PREV", false, first_ > 0 || page_ > 0);
        const int offset = page_ * kSampleListMax;
        const auto range = cell(1, 7, 2);
        const int last = last_start(v.xp_total);
        if (jump_ >= 0)
            std::snprintf(text, sizeof text, "GO TO %d", jump_ + 1);
        else
            std::snprintf(text, sizeof text, "%d - %d  /  %u", count ? offset + first_ + 1 : 0,
                          count ? offset + std::min(first_ + 6, count) : 0, unsigned(v.xp_total));
        button(range, count && last ? Jump : -1, text);
        if (draw && count && last) {
            const float pos = std::min(1.f, float(jump_ >= 0 ? jump_ : offset + first_) / last);
            g.hrule(range.x, range.b() - 6, range.w, hex(T.rule_faint), 2);
            g.hrule(range.x + pos * (range.w - 12), range.b() - 6, 12, ink, 4);
        }
        button(cell(3, 7, 1), Next, "NEXT", false, first_ + 6 < count || offset + count < int(v.xp_total));
        const bool selected = pick_ >= first_ && pick_ < first_ + 6 && pick_ < count && pick_ == cursor_ && !v.sample_busy;
        if (rack_) {
            button(cell(4, 7, 2), Cancel, "STOP", false, v.sample_audition);
            const bool can_assign = selected && wav && pad_ >= 0;
            const bool replace = pad_ >= 0 && (v.rack_have & (1u << pad_));
            button(cell(6, 7, 4), Assign, replace ? "REPLACE PAD" : "ASSIGN PAD", can_assign, can_assign);
        } else {
            button(cell(4, 7, 2), Groove, "PLAY GROOVE", false, v.xpm_preview && !v.playing);
            button(cell(6, 7, 2), Cancel, "CANCEL", false, v.xpm_preview || v.xpm_loading || v.xp_pending);
            const bool can_assign = selected && matches && !v.xpm_loading && !v.xp_pending;
            button(cell(8, 7, 2), Assign, v.playing ? "ASSIGN NEXT BAR" : "ASSIGN TRACK", can_assign, can_assign);
        }
        return hit;
    }

  public:
    bool open() const { return open_; }
    void begin(Frame& f, int t, Rect r) {
        *this = ExpansionPanel{};
        body_ = r;
        turn_ = f.m.sv.xp_turn;
        push_ = f.m.sv.xp_push;
        track_ = t;
        open_ = true;
        rack_ = f.m.ev.tracks[t].machine == uint8_t(MachineId::Rack);
        browse(f, rack_ ? 6 : 4, 0);
        lease_ = f.now + .4;
    }
    void close(Frame& f) {
        if (!open_)
            return;
        cancel(f);
        browse(f, 3, 0);
        open_ = false;
        finger_ = -1;
    }
    void update(Frame& f, bool visible, int t) {
        if (!open_)
            return;
        if (!visible || t != track_ || rack_ != (f.m.ev.tracks[t].machine == uint8_t(MachineId::Rack))) {
            close(f);
            return;
        }
        const auto& v = f.m.ev;
        if (v.xp_filter == filter_ && v.sample_gen != gen_ && !v.xp_scanning && page_ > 0 &&
            page_ * kSampleListMax >= int(v.xp_total))
            page_ = v.xp_page;
        if (ready(v) && v.sample_gen != gen_) {
            gen_ = v.sample_gen;
            const bool follow = cursor_ == pick_;
            pick_ = -1;
            for (int i = 0; path_[0] && i < rows(v); ++i)
                if (!std::strcmp(path_, v.sample[i].name))
                    pick_ = i;
            if (follow || cursor_ >= rows(v)) cursor_ = pick_;
            first_ = std::clamp(tail_ ? (rows(v) - 1) / 6 * 6 : first_, 0, std::max(0, rows(v) - 1));
            tail_ = false;
        }
        // Consume every surface frame, including blocked gestures. An intentional
        // page crossing carries only its destination into the requested page.
        const auto& sv = f.m.sv;
        const int delta = int16_t(uint16_t(sv.xp_turn - turn_));
        const auto pushes = uint16_t(sv.xp_push - push_);
        turn_ = sv.xp_turn;
        push_ = sv.xp_push;
        const bool current = sv.xp_wheel_gen == v.sample_gen && sv.xp_wheel_track == track_;
        if (view_ != Browser || finger_ >= 0 || v.xp_scanning || v.xp_pending || v.sample_busy) {
            pending_ = -1;
            push_pending_ = false;
        } else if (current && (delta || pushes == 1)) {
            jog(f, delta, pushes == 1 && !v.xpm_loading);
        } else if (pending_ >= 0 && ready(v)) {
            jog(f, 0, false);
        }
        if (overwrite_) {
            if (f.now >= confirm_until_ || !occupied(v))
                overwrite_ = false;
            else
                f.keep_alive();
        }
        if (note_ != v.xpm_note) {
            note_ = v.xpm_note;
            threshold_ = std::max(1, int(v.xpm_swap));
        }
        if (v.xpm_preview || v.xpm_loading) {
            if (f.now >= lease_) {
                f.act.cmd(Cmd::Expansion, track_, 0, kXpKeep);
                lease_ = f.now + .4;
            }
            f.keep_alive();
        }
    }
    void draw(Frame& f) const { paint(f, nullptr); }
    void press(Frame& f, Pointer& p) {
        if (finger_ >= 0)
            return;
        finger_ = p.id;
        down_ = paint(f, &p);
        // Even a short last page can be swiped back from anywhere in the list.
        Rect list = cell(0, 1, 6);
        list.h *= 6;
        list_down_ = view_ == Browser && rows(f.m.ev) && list.contains(p.x, p.y);
        drag_start_ = page_ * kSampleListMax + first_;
        scrolling_ = false;
        down_gen_ = f.m.ev.sample_gen;
        down_note_ = target(f.m.ev);
        drag_value_ = 0;
    }
    void drag(Frame& f, Pointer& p) {
        const auto& v = f.m.ev;
        if (finger_ != p.id)
            return;
        if (down_ == Jump && p.moved) {
            // Scrub thousands of matches without requesting every intervening page.
            const auto bar = cell(1, 7, 2);
            jump_ = int(std::round(std::clamp((p.x - bar.x) / bar.w, 0.f, 1.f) * last_start(v.xp_total)));
            f.keep_alive();
            return;
        }
        if (list_down_) {
            scroll(f, p, false);
            return;
        }
        if (down_note_ != target(v)) return;
        if (down_ == Velocity) {
            const auto slider = cell(1, 5, 8);
            const float fraction = std::clamp((p.x - slider.x) / slider.w, 0.f, 1.f);
            threshold_ = 1 + int(std::round(fraction * 126));
            f.keep_alive();
        } else if (down_ >= Field && down_ < Field + 16 && writable(v)) {
            const int i = down_ - Field;
            const int scale = view_ == Performance ? ((i==2 || i==3 || i==4 || i==6) ? 10 : 127) : i == 13 || i == 14 || i == 5 ? 10 : 127;
            const int delta = int(std::round((p.x - p.x0) * scale / (body_.w * .4f)));
            adjust(f, i, std::clamp(delta - drag_value_, -127, 127));
            drag_value_ = delta;
        }
    }
    void release(Frame& f, Pointer& p) {
        if (finger_ != p.id)
            return;
        finger_ = -1;
        const auto& v = f.m.ev;
        int op = down_;
        if (op == Jump) {
            if (jump_ >= 0 && down_gen_ == v.sample_gen) show_from(f, jump_);
            jump_ = -1;
            return;
        }
        if (list_down_ && (scrolling_ || std::fabs(p.y - p.y0) >= body_.h / 16)) {
            scroll(f, p, true);
            return;
        }
        if (op < 0 || op != paint(f, &p))
            return;
        const int count = rows(v);
        if (op != Save)
            overwrite_ = false;
        if (op == PerformKeys) {
            view_ = view_ == Edit ? Performance : Edit;
            return;
        }
        if (op == Memory) {
            memory_ = !memory_;
            clear();
            return;
        }
        if (op >= Pad && op < Pad + kRackPads) {
            pad_ = op - Pad;
            return;
        }
        if (op == Done || op == Find || op == ChoosePattern || op == EditSound || op == KitSlots || op == Replacement) {
            view_ = op == Find ? Search : op == ChoosePattern ? Patterns : op == EditSound ? Edit :
                    op == KitSlots ? Kits : op == Replacement ? Replace : Browser;
            return;
        }
        if ((op >= Key && op < Hear) || op == PackPrev || op == PackNext || op == AllPacks) {
            if (v.xpm_loading || v.xpm_preview || v.xp_pending || (rack_ && v.sample_audition))
                cancel(f);
            clear();
            page_ = first_ = 0;
            tail_ = false;
            const int param = op >= Key ? op - Key : op == PackPrev ? -1 : op == PackNext ? 1 : 0;
            f.act.cmd(Cmd::SampleBrowse, track_, 0, param, op >= Key ? 11 : 12);
            return;
        }
        if (op >= Pattern && op < Pattern + 7) {
            pattern_ = op - Pattern;
            view_ = Browser;
            return;
        }
        if (op >= Slot && op < Slot + 32) {
            slot_ = 1 + op - Slot;
            return;
        }
        if (op == Load || op == Save) {
            if (op == Save && occupied(v) && !overwrite_) {
                overwrite_ = true;
                confirm_until_ = f.now + 4;
                return;
            }
            overwrite_ = false;
            f.act.cmd(Cmd::Expansion, track_, 0, op == Load ? kXpLoad : kXpSave, slot_);
            return;
        }
        if (op == Back) {
            close(f);
            return;
        }
        if (op == Cancel) {
            if (!rack_) clear();
            cancel(f);
            return;
        }
        if (op >= 4 && op <= 8) {
            if (v.xpm_loading || v.xpm_preview || v.xp_pending || (rack_ && v.sample_audition))
                cancel(f);
            browse(f, op, 0);
            return;
        }
        if (op == Rescan) {
            cancel(f);
            clear();
            page_ = first_ = 0;
            tail_ = false;
            f.act.cmd(Cmd::SampleBrowse, track_, 0, 0, 10);
            return;
        }
        if (down_gen_ != v.sample_gen)
            return;
        if (op == Next) {
            cursor_ = -1;
            if (first_ + 6 < count)
                first_ += 6;
            else if ((page_ + 1) * kSampleListMax < int(v.xp_total))
                browse(f, filter_, page_ + 1);
        } else if (op == Prev) {
            cursor_ = -1;
            if (first_ > 0)
                first_ = std::max(0, first_ - 6);
            else if (page_ > 0)
                browse(f, filter_, page_ - 1, true);
        } else if (op >= Fav)
            f.act.cmd(Cmd::SampleBrowse, track_, 0, op - Fav, 9, int(v.sample_gen));
        else if (op >= Hear)
            hear(f, op - Hear);
        else if (op == Groove)
            f.act.cmd(Cmd::Expansion, track_, pattern_, kXpGroove);
        else if (op == Assign)
            f.act.cmd(Cmd::SampleAssign, track_, !rack_ && v.playing ? 1 : 0, pick_, rack_ ? pad_ : -1, int(v.sample_gen));
        else if (down_note_ == target(v)) {
            if (op == Low || op == High)
                threshold_ = std::clamp(threshold_ + (op == Low ? -1 : 1), 1, 127);
            else if (op == Swap) {
                f.act.cmd(Cmd::Expansion, track_, note_, kXpSwap, pick_, int(v.sample_gen), float(threshold_));
                view_ = Browser;
            } else if (op == Reset)
                f.act.cmd(Cmd::Expansion, track_, 0, kXpReset, down_note_);
            else if (op >= Minus && op < Field)
                adjust(f, op >= Plus ? op - Plus : op - Minus, op >= Plus ? 1 : -1);
        }
    }
};
} // namespace kern::ui
