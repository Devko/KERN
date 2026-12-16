// KERN STEP: samples from the panel (BACKLOG WM8, 15 SP7's panel part; docs/concept/15-sampler.md
// §3a). The browser (SHIFT + LOAD) on a track whose machine plays samples (SAMPLER, LOOP, GRAIN:
// kMachSampleMap) opens on its SAMPLES level, as the screen's sheet does; the pads stay the machine
// browser. On that level:
//
//   jog          the cursor through the folder (folders first, then .wav files): a file under the
//                cursor is heard once where CLICK OUT sends the click (Cmd::SampleAudition), a
//                folder stops what was heard
//   jog push     a folder: open it. A file: it becomes the track's sound (SampleAssign a = -1, one
//                undo step). SHIFT + push on a folder: its files become the zones (SAMPLER only;
//                LOOP and GRAIN play one file, so the folder opens)
//   LEFT         the folder above; at the top of Samples/: back to the presets
//   RIGHT        on the presets: the samples; on a folder: open it
//   LOAD         keeps the sound and closes the browser, as on the presets
//
// OLED 1 names the cursor's entry (FOLDER, or the file and what is heard), OLED 3 the folder and
// the track's zones. The screen's sheet follows the level and the cursor (SurfaceView
// browse_samples, sample_cursor). Surface thread: commands only, no I/O.
#include <cstdio>
#include <cstring>
#include "../../core/machines.hpp"
#include "oled_pages.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {
bool entry_dir(const EngineView& v, int i) {
    return i >= 0 && i < v.sample_count && i < kSampleListMax && (v.sample[i].flags & kSampleEntryDir);
}
}  // namespace

bool StepMap::smp_track() const {
    if (view_.version < 31) return false;   // the sample list and the audition (v25, v31)
    const int sel = selected_ < kMaxTracks ? selected_ : 0;
    const int m = view_.tracks[sel].machine;
    return m >= 0 && m < kMachineCount && (machine_desc(MachineId(m)).flags & kMachSampleMap);
}
bool StepMap::smp_one() const {
    const int sel = selected_ < kMaxTracks ? selected_ : 0;
    const int m = view_.tracks[sel].machine;
    return m >= 0 && m < kMachineCount && (machine_desc(MachineId(m)).flags & kMachOneSample);
}
bool StepMap::samples_level() const { return browse_ && smp_level_ && smp_track(); }
int StepMap::smp_count() const { return view_.sample_count < kSampleListMax ? view_.sample_count : kSampleListMax; }

// The browser opened (here or from the screen), or the track's machine changed under it: a sample
// machine opens on its samples, every other machine on its presets.
void StepMap::smp_open() {
    const int sel = selected_ < kMaxTracks ? selected_ : 0;
    smp_machine_ = view_.tracks[sel].machine;
    smp_level_ = smp_track();
    if (smp_level_) smp_enter();
}

void StepMap::smp_enter() {
    smp_level_ = true;
    send(Cmd::SampleBrowse, 0, 0, 0, 0);   // read the folder again: files copied onto the card since show
    if (smp_cursor_ >= smp_count()) smp_cursor_ = 0;
}

void StepMap::smp_stop() {
    if (view_.version >= 31 && view_.sample_audition != 0) send(Cmd::SampleAudition, 0, 0, 0, 0);
}

// The view moved on: a new folder starts at its top; a machine change re-decides the level.
void StepMap::smp_on_view() {
    if (std::strncmp(smp_dir_, view_.sample_dir, sizeof smp_dir_) != 0) {
        std::memcpy(smp_dir_, view_.sample_dir, sizeof smp_dir_);
        smp_dir_[sizeof smp_dir_ - 1] = 0;
        smp_cursor_ = 0;
    }
    const int n = smp_count();
    if (smp_cursor_ >= n) smp_cursor_ = n > 0 ? n - 1 : 0;
    if (!browse_) return;
    if (view_.xp_filter) smp_level_ = true;   // EXPANSIONS can also open from PRESETS
    const int sel = selected_ < kMaxTracks ? selected_ : 0;
    if (view_.tracks[sel].machine != smp_machine_) smp_open();
}

void StepMap::smp_jog(int detents) {
    // Only the visible expansion panel knows which row a touch selected.
    if (view_.xp_filter) {
        xp_wheel_gen_ = view_.sample_gen;
        xp_wheel_track_ = uint8_t(selected_);
        xp_turn_ = uint16_t(xp_turn_ + uint32_t(detents) * (shift_ ? 8u : 1u));
        return;
    }
    const int n = smp_count();
    if (n == 0) return;
    const int d = detents < -4 ? -4 : detents > 4 ? 4 : detents;
    int c = smp_cursor_ + (shift_ ? d * 8 : d);   // SHIFT: eight entries a detent
    c = c < 0 ? 0 : c >= n ? n - 1 : c;
    if (c == smp_cursor_) return;
    smp_cursor_ = c;
    if (entry_dir(view_, c) || (view_.sample[c].flags & kSampleEntryKit)) smp_stop();
    else send(Cmd::SampleAudition, 0, 0, c, 1, int(view_.sample_gen));
}

void StepMap::smp_push(Control c) {
    if (c == Control::Load) {   // LOAD: keep what is on the track and close, as on the presets
        smp_stop();
        browse_ = false;
        send(Cmd::PresetBrowse, selected_, 0, 0, 0);
        return;
    }
    if (view_.xp_filter) {
        xp_wheel_gen_ = view_.sample_gen;
        xp_wheel_track_ = uint8_t(selected_);
        ++xp_push_;
        return;
    }
    const int i = smp_cursor_;
    if (i < 0 || i >= smp_count() || view_.sample_busy) return;
    if (entry_dir(view_, i) && !(shift_ && !smp_one())) {
        smp_stop();
        send(Cmd::SampleBrowse, 0, 0, i, 1, int(view_.sample_gen));
        return;
    }
    if (entry_dir(view_, i)) smp_stop();
    send(Cmd::SampleAssign, selected_, 0, i, -1, int(view_.sample_gen));   // a file, or SHIFT: the folder as zones
}

void StepMap::smp_back() {
    if (!smp_level_) return;
    smp_stop();
    if (view_.sample_dir[0] == 0) { smp_level_ = false; return; }   // the top: back to the presets
    send(Cmd::SampleBrowse, 0, 0, 0, 2, int(view_.sample_gen));
}

void StepMap::smp_in() {
    if (!smp_level_) { smp_enter(); return; }
    if (entry_dir(view_, smp_cursor_)) {
        smp_stop();
        send(Cmd::SampleBrowse, 0, 0, smp_cursor_, 1, int(view_.sample_gen));
    }
}

// OLED 1: the cursor's entry. OLED 3: the folder and the track's zones.
bool StepMap::render_samples_oled(int k, SurfaceOut& out) {
    if (!samples_level() || (k != 0 && k != 2)) return false;
    Oled o(out, k);
    const EngineView& v = view_;
    OledCard c;
    char tag[24], value[48], foot[48];
    const int n = smp_count();
    c.held = true;
    c.bar = OledBar::None;
    if (v.xp_filter && k != 0) {
        c.name = "EXPANSIONS";
        c.value = "SHIFT + JOG";
        c.foot = "eight at a time";
        draw_card(o, c);
        return true;
    }
    if (k == 0) {
        if (v.xp_filter) {
            const int row = int(v.xp_preview_row) - 1;
            const char* path = row >= 0 && row < n ? v.sample[row].name : nullptr;
            const auto* slash = path ? std::strrchr(path, '/') : nullptr;
            c.name = v.xp_pending ? "NEXT BAR" : v.xpm_loading ? "LOADING" : "EXPANSIONS";
            c.value = path ? (slash ? slash + 1 : path) : "SEE SCREEN";
            c.foot = v.xp_pending ? "queued" : "push: preview";
            draw_card(o, c);
            return true;
        }
        if (v.sample_gen == 0 || n == 0) {
            c.name = "SAMPLES";
            c.value = v.sample_gen == 0 ? "READING" : "EMPTY";
            c.foot = v.sample_gen == 0 ? "the card's Samples/" : "LEFT: the folder above";
            draw_card(o, c);
            return true;
        }
        const int i = smp_cursor_ < n ? smp_cursor_ : n - 1;
        const bool dir = entry_dir(v, i);
        std::snprintf(value, sizeof value, "%.40s", v.sample[i].name);
        const bool kit = (v.sample[i].flags & kSampleEntryKit) != 0;
        c.name = dir ? "FOLDER" : kit ? "KIT" : "FILE";
        c.value = value;
        std::snprintf(tag, sizeof tag, "%d/%d%s", i + 1, n, v.sample_more ? "+" : "");
        c.tag = tag;
        if (dir) c.foot = smp_one() ? "push: open" : "push: open, SHIFT: as zones";
        else if (v.sample_busy) c.foot = "loading into the track";
        else if (kit) c.foot = "push: SAMPLER kit";
        else if (v.sample_audition_entry == i && v.sample_audition == 1) c.foot = "loading to hear";
        else if (v.sample_audition_entry == i && v.sample_audition == 2) c.foot = "heard: push assigns";
        else c.foot = "push: onto the track";
        if (!dir && v.sample_audition_entry == i && v.sample_audition) c.chip = "CUE";
        draw_card(o, c);
        return true;
    }
    // k == 2
    const char* d = v.sample_dir;
    const char* last = std::strrchr(d, '/');
    std::snprintf(value, sizeof value, "%.40s", d[0] == 0 ? "SAMPLES" : last ? last + 1 : d);
    c.name = "FOLDER";
    c.value = value;
    const int z = v.sample_track == selected_ ? v.sample_nzones : 0;
    if (smp_one()) std::snprintf(foot, sizeof foot, "%s", z ? "the track's file is set" : "no file: silent");
    else std::snprintf(foot, sizeof foot, "%d zone%s on the track", z, z == 1 ? "" : "s");
    c.foot = foot;
    c.tag = d[0] == 0 ? "TOP" : "LEFT: UP";
    draw_card(o, c);
    return true;
}

}  // namespace kern::step
