// STEP > QUANT > CREATE. Bounded pattern edits, no heap work or new on-disk state.
#include "engine.hpp"
#include "../core/scales.hpp"
#include "../core/song.hpp"
#include <algorithm>
#include <cstring>

namespace kern {
namespace {

// Prefer a major/minor triad's root even when the played voicing is inverted.
// Otherwise use the lowest in-key chord tone. A single chromatic note snaps down.
int bass_note(const Step& s, const Project& p) {
    int notes[kStepChordMax + 1];
    const int n = step_notes(s, notes);
    int root = notes[0], best = -1;
    for (int i = 0; i < n; ++i) {
        const int pitch = notes[i];
        if (key_degree(p.key_root, p.key_scale, pitch).offset) continue;
        int intervals = 0;
        for (int j = 0; j < n; ++j) intervals |= 1 << ((notes[j] - pitch + 132) % 12);
        const int score = ((intervals & (1 << 7)) ? 2 : 0) + ((intervals & ((1 << 3) | (1 << 4))) ? 1 : 0);
        if (score > best) { best = score; root = pitch; }
    }
    root -= key_degree(p.key_root, p.key_scale, root).offset;
    return 32 + (root + 120 - 32) % 12;   // G#1..G2
}

bool has_hits(const TrackPattern& a) {
    for (int i = 0; i < a.length; ++i) if (a.steps[i].trig()) return true;
    return false;
}

void transfer(TrackPattern& dst, const TrackPattern& src, int strength, bool bass, const Project& p) {
    // At different rates sample the last source event on the destination grid.
    // Groove needs coinciding hits. Bass sustains the previous harmony between changes.
    const int ds = speed_ticks(dst.speed), ss = speed_ticks(src.speed);
    for (int i = 0; i < dst.length; ++i) {
        Step& d = dst.steps[i];
        if (!d.trig()) continue;
        int j = i * ds / ss % src.length;
        if (bass) {
            for (int k = 0; k < src.length && !src.steps[j].trig(); ++k) j = (j + src.length - 1) % src.length;
            d.note = uint8_t(bass_note(src.steps[j], p));
            std::memset(d.chord, 0, sizeof d.chord);
        } else if (i * ds % ss == 0 && src.steps[j].trig()) {
            const Step& ref = src.steps[j];
            const int limit = std::min(ds - 1, 23);
            int micro = (d.micro * (100 - strength) + ref.micro * strength);
            d.micro = int8_t(std::clamp((micro + (micro < 0 ? -50 : 50)) / 100, -limit, limit));
            d.velocity = uint8_t((d.velocity * (100 - strength) + ref.velocity * strength + 50) / 100);
        }
    }
}

void vary(TrackPattern& a, int level, uint64_t protect, int bar, uint32_t seed) {
    const int ticks = speed_ticks(a.speed);
    for (int i = 0; i < a.length; ++i) {
        Step& s = a.steps[i];
        if (!s.trig() || (protect >> i & 1u) || i * ticks % (bar * 24) == 0) continue;
        seed = seed * 1664525u + 1013904223u;
        const int amount = level * (3 + int((seed >> 16) % 5));
        const int sign = (s.velocity > 127 - amount ? -1 : s.velocity <= amount ? 1 : (seed >> 31) ? 1 : -1);
        s.velocity = uint8_t(int(s.velocity) + sign * amount);
        const int room = std::min(ticks - 1, 23);
        s.micro = int8_t(std::clamp(int(s.micro) + ((seed & 64) ? -level : level), -room, room));
        if (level >= 2 && s.cond == 0 && !s.retrig && (seed & 3) < unsigned(level - 1))
            s.retrig = uint8_t(level);
    }
}
}  // namespace

void Engine::music_create(const Command& c) {
    Project& p = *live_;
    if (c.param == kMusicCopyGroove) {
        music_groove_ = {};
        if (c.track >= p.track_count) return;
        track_get(p, edit_pat(c.track), c.track, music_groove_);
        if (!has_hits(music_groove_) || music_groove_.mode != kPlayFwd) {
            music_groove_ = {};
            toast("COPY GROOVE: NEED FORWARD TRACK WITH NOTES");
        } else toast("GROOVE COPIED FROM T%d", c.track + 1);
        return;
    }
    if (recording_ || countin_on_ || arr_state_ || vary_mask_ || spine_cand_ || preset_browsing_) {
        toast("CREATE: FINISH TAKE OR PREVIEW FIRST");
        return;
    }
    if (c.param == kMusicBefore || c.param == kMusicAfter) {
        const bool after = c.param == kMusicAfter;
        if (!undo_->take_available(after)) { toast("COMPARE: LAST EDIT MUST BE A TAKE"); return; }
        int touched = -1;
        if (after) undo_->redo(p, touched);
        else undo_->undo(p, touched);
        toast("%s", after ? "B: WITH LATEST TAKE" : "A: BEFORE TAKE / B TO RESTORE");
    } else if (c.param == kMusicPhrase) {
        // Four editable sections share the source. ENERGY thins, restores and fills
        // without touching notes. Never replace a chain or change playback mode.
        const int cycle = pattern_master_length(p, p.pattern);
        const int span = bar16() * 4;
        if (!pattern_used(p, p.pattern) || cycle < 1 || span % cycle || span / cycle > kSectionRepeats) {
            toast("PHRASE: USE A 1, 2 OR 4 BAR LOOP"); return;
        }
        if (p.chain_len > kChainLen - 4) { toast("PHRASE: NEED FOUR FREE SONG SLOTS"); return; }
        ChainState before, after;
        chain_state_get(p, before);
        for (int energy : {-22, 0, -12, 42}) {
            chain_append(p, p.pattern);
            auto& section = p.section[p.chain_len - 1];
            section.repeats = uint8_t(span / cycle);
            section_field_assign(section, SectionField::Energy, energy);
            section.ramp = energy == 42;
        }
        chain_state_get(p, after);
        undo_->begin_group(UndoLabel::Chain);
        undo_->push_chain(before, after);
        toast("16 BARS ADDED: NAVIGATE SLOTS %d-%d", p.chain_len - 3, p.chain_len);
    } else {
        const int t = c.track;
        if (t >= p.track_count) return;
        const int pat = edit_pat(t);
        const auto& slot = p.patterns[pat].tracks[t];
        TrackPattern& dst = tp_scratch_;
        track_get(p, pat, t, dst);
        const TrackPattern before = dst;
        if (c.param == kMusicVary) {
            if (c.step < 1 || c.step > 3 || !(c.f >= 0 && c.f <= 65535)) return;
            if (dst.mode != kPlayFwd) { toast("VARY: USE FORWARD PLAY FOR DOWNBEATS"); return; }
            const uint64_t protect = uint16_t(c.a) | (uint64_t(uint32_t(c.b)) << 16) | (uint64_t(c.f) << 48);
            vary(dst, c.step, protect, bar16(), uint32_t(frame_) + edit_seq_);
        } else if (c.param == kMusicGroove || c.param == kMusicBass) {
            if (c.step > 100 || (!c.step && c.param == kMusicGroove)) return;
            TrackPattern src;
            if (c.a == 255) {
                if (c.param != kMusicGroove) { toast("BASS: CHOOSE A CHORD TRACK"); return; }
                if (!music_groove_.length) { toast("CLIPBOARD EMPTY: COPY GROOVE FIRST"); return; }
                src = music_groove_;
            } else {
                if (c.a < 0 || c.a >= p.track_count || c.a == t) { toast("CHOOSE A DIFFERENT SOURCE"); return; }
                track_get(p, edit_pat(c.a), c.a, src);
            }
            if (!src.length || !has_hits(src)) { toast("SOURCE HAS NO NOTES"); return; }
            if (src.mode != kPlayFwd || dst.mode != kPlayFwd) { toast("USE FORWARD TRACKS FOR TRANSFER"); return; }
            const bool bass = c.param == kMusicBass;
            if (bass && dst.empty()) {
                dst.length = src.length;
                dst.speed = src.speed;
                for (int i = 0; i < src.length; ++i) if (src.steps[i].trig()) {
                    Step& s = dst.steps[i];
                    step_make_trig(p, t, s);
                    s.velocity = src.steps[i].velocity;
                    s.micro = src.steps[i].micro;
                    s.length = src.steps[i].length;
                }
            }
            transfer(dst, src, c.step, bass, p);
            // Keep each harmonic root and find its nearest playable octave. Work on
            // the scratch pattern so a missing key or velocity cancels the entire edit.
            const auto* sound = bass ? xp_sound(t) : nullptr;
            if (sound && sound->kit) {
                if (!sound->kit->keygroup) { toast("BASS: CHOOSE A PITCHED INSTRUMENT"); return; }
                for (int i = 0; i < dst.length; ++i) {
                    Step& s = dst.steps[i];
                    if (!s.trig()) continue;
                    int best = -1;
                    for (int key = s.note % 12; key < 128; key += 12) {
                        const auto& group = sound->kit->notes[key];
                        for (int l = 0; l < group.count; ++l) {
                            const auto& layer = group.layers[l];
                            if (s.velocity < layer.lo || s.velocity > layer.hi || layer.gain <= 0.f) continue;
                            if (best < 0 || std::abs(key - s.note) < std::abs(best - s.note)) best = key;
                        }
                    }
                    if (best < 0) { toast("BASS: NO PLAYABLE OCTAVE"); return; }
                    s.note = uint8_t(best);
                }
            }
        } else return;
        if (!std::memcmp(&before, &dst, sizeof dst)) { toast("CREATE: NO MATCHING NOTES TO CHANGE"); return; }
        int need = 0;
        for (int i = 0; i < kTrackPages; ++i) if (!slot.page[i])
            for (int j = 0; j < kPageSteps; ++j) if (!dst.steps[i * kPageSteps + j].empty()) { ++need; break; }
        if (pool_free_pages(p) < need) { pool_full_toast(); return; }
        track_put(p, pat, t, dst);
        undo_->begin_group(UndoLabel::Mutate);
        undo_->push_track_pattern(pat, t, before, dst);
        toast("%s T%d / UNDO RESTORES", c.param == kMusicBass ? "BASS" : c.param == kMusicGroove ? "GROOVE" : "VARIATION", t + 1);
    }
    used_dirty_ = edited_ = true;
    ++edit_seq_;
}
}  // namespace kern
