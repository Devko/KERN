// KERN: the shared-memory contract between kern-engine and kern-ui (ADR-0003, 02 §3), and the
// lock-free primitives both sides use. The engine creates /dev/shm/kern-<build id>; the UI maps it
// and refuses a layout hash that differs from its own.
//
// Owner: thread session. Platform agent implements create/map in platform/*/shm_*.cpp.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include "catalog.hpp"
#include "commands.hpp"
#include "controls.hpp"
#include "surface_out.hpp"
#include "views.hpp"

namespace kern {

// Single writer, any number of readers. Readers copy and retry on a torn read.
// All payload accesses are atomic. The first release fence orders the odd sequence before
// payload stores; a reader observing a newer word synchronizes via its acquire fence and cannot
// then accept the old sequence. Acquiring the even sequence orders the completed payload.
// Writer work is exactly ceil(sizeof(T)/4) relaxed stores plus two fences, never a reader wait.
template <class T>
struct Seqlock {
    static_assert(std::is_trivially_copyable_v<T>);
    std::atomic<uint32_t> seq{0};
    static_assert(std::atomic<uint32_t>::is_always_lock_free, "shared snapshots need lock-free ARM words");
    // Atomic representations legalize speculative reads. The final word is padded.
    std::atomic<uint32_t> words[(sizeof(T) + 3) / 4]{};

    void write(const T& v) {
        const uint32_t s = seq.load(std::memory_order_relaxed);
        seq.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        const auto* src = reinterpret_cast<const unsigned char*>(&v);
        for (size_t i = 0; i < (sizeof(T) + 3) / 4; ++i) {
            uint32_t word = 0;
            const size_t n = sizeof(T) - i * 4 < 4 ? sizeof(T) - i * 4 : 4;
            std::memcpy(&word, src + i * 4, n);
            words[i].store(word, std::memory_order_relaxed);
        }
        std::atomic_thread_fence(std::memory_order_release);
        seq.store(s + 2, std::memory_order_release);
    }
    // Returns false if no consistent copy was obtained within `tries`.
    bool read(T& out, int tries = 64) const {
        for (int i = 0; i < tries; ++i) {
            const uint32_t s0 = seq.load(std::memory_order_acquire);
            if (s0 & 1u) continue;
            auto* dst = reinterpret_cast<unsigned char*>(&out);
            for (size_t w = 0; w < (sizeof(T) + 3) / 4; ++w) {
                const uint32_t word = words[w].load(std::memory_order_relaxed);
                const size_t n = sizeof(T) - w * 4 < 4 ? sizeof(T) - w * 4 : 4;
                std::memcpy(dst + w * 4, &word, n);
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq.load(std::memory_order_relaxed) == s0) return true;
        }
        return false;
    }
    uint32_t version() const { return seq.load(std::memory_order_acquire); }
};

// Single producer, single consumer, fixed capacity N (power of two), trivially copyable T.
template <class T, uint32_t N>
struct SpscRing {
    static_assert((N & (N - 1)) == 0);
    static_assert(std::is_trivially_copyable_v<T>);
    alignas(64) std::atomic<uint32_t> head{0};   // written by the producer
    alignas(64) std::atomic<uint32_t> tail{0};   // written by the consumer
    alignas(64) T items[N];

    bool push(const T& v) {
        const uint32_t h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) == N) return false;
        items[h & (N - 1)] = v;
        head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {
        const uint32_t t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        v = items[t & (N - 1)];
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
    uint32_t size() const { return head.load(std::memory_order_acquire) - tail.load(std::memory_order_acquire); }
};

constexpr uint32_t kShmMagic = 0x4B45524Eu;   // "KERN"

// Change any struct above or below -> change this number (cheap stand-in for a computed hash).
constexpr uint32_t kLayoutVersion = 89;  // view 84, FX catalogue expanded to 56
                                         // 88: view 83, expansion wheel and effective pad feedback
                                         // 86: expansion browsing and live sampler controls
                                         // 3: kViewVersion 3 (surface agent appends)
                                         // 4: kViewVersion 4 (workflow agent appends)
                                         // 5: kViewVersion 5 (UI agent appends), Control::ScreenStep
                                         // 6: kViewVersion 6 (engine agent: performance depth)
                                         // 7: kViewVersion 7 (projects agent: project list)
                                         // 8: kViewVersion 8 (recording agent: recording block)
                                         // 9: kViewVersion 9 (CONTROL-MAP: launch quantization),
                                         //    Control::LaunchMode .. Plus
                                         // 10: kViewVersion 10 (recording agent: Record To, length)
                                         // 11: kViewVersion 11 (PERF: master bank 2, scene recall)
                                         // 12: kViewVersion 12 (MVP thread: DELETE armed, fader pickup)
                                         // 13: kViewVersion 13 (MVP thread: queued project, saved
                                         //     values, engine restart, last press)
                                         // 14: kViewVersion 14 (STRATA port: performance mixer,
                                         //     kill EQ, looper)
                                         // 15: kViewVersion 15 (STRATA port: ENERGY, TRANSPOSE)
                                         // 16: kViewVersion 16 (STRATA port: 8 scenes, PERFORM macros)
                                         // 17: kViewVersion 17 (STRATA port: note repeat, beat repeat)
                                         // 18: kViewVersion 18 (preset thread: preset list)
                                         // 19: kViewVersion 19 (STRATA port: JAM REC)
                                         // 20: ShmLayout::catalog (machine registry, 14 MR5)
                                         // 21: kViewVersion 20 (STRATA port: MIDI clock)
                                         // 22: kViewVersion 21 (STRATA port: learn, glide, note repeat)
                                         // 23: kViewVersion 22 (preset thread: browser cursor, LV27)
                                         // 24: kViewVersion 23 (SQ3 / SQ4: 64 steps, 128 patterns,
                                         //     track speed and play mode), Cmd::SetTrackSpeed ..
                                         // 25: kViewVersion 24 (MVP thread: CLICK OUT, LV26)
                                         // 26: kViewVersion 25 (SAMPLER: sample folder, zones),
                                         //     Cmd::SampleBrowse .. SampleClear
                                         // 27: kViewVersion 26 (main: the set list, LV23;
                                         //     Cmd::SetListNext .. Panic) and kViewVersion 27
                                         //     (MVP thread: the live review's
                                         //     LV28 / LV30 / LV31), Cmd::StartInClip ..
                                         // 28: kViewVersion 28 (MVP thread: TEMPO GLIDE, LV29),
                                         //     Cmd::TempoGlide
                                         // 29: kViewVersion 29 (MVP thread: swing per pattern,
                                         //     SQ11), Cmd::SetSwingGrid, SetTrackSwing
                                         // 30: kViewVersion 30 (capture thread: performance
                                         //     capture, LV34), Cmd::ClearLocks .. LaneTouch
                                         // 31: kViewVersion 31 (SAMPLER audition, 15 SP6),
                                         //     Cmd::SampleAudition
                                         // 32: kViewVersion 32 (MUTATE and GEN, 20),
                                         //     Cmd::Mutate .. VarySet
                                         // 33: kViewVersion 33 (machine browser, 14 MR6: FAV,
                                         //     RECENT, full pools), MachineEntry::presets,
                                         //     Cmd::BrowseMachine .. FavPreset, PresetIndex
                                         // 34: kViewVersion 34 (kits and song sections, SQ10 /
                                         //     SQ7), Cmd::KitSet .. SectionClear
                                         // 35: kViewVersion 35 (RESAMPLE, SM2), Cmd::Resample,
                                         //     ResampleSet
                                         // 36: SurfaceOut::rows (the track rows are RGB, UI14)
                                         // 37: kViewVersion 36 (SETTINGS, docs/concept/23),
                                         //     Cmd::Setting, SysInfo
                                         // 38: kViewVersion 37 (perf FX DEPTH / TIME),
                                         //     Cmd::PerfShape
                                         // 39: kViewVersion 38 (track names, 24),
                                         //     Cmd::SetTrackName
                                         // 40: kViewVersion 39 (performing a song, WM3-WM5),
                                         //     Cmd::Song, SectionField::Ramp
                                         // 41: kViewVersion 40 (BARS, WM14), Cmd::SetTrackBars
                                         // 42: kViewVersion 41 (gain reduction, WM15)
                                         // 43: Cmd::SendThrow (WM16)
                                         // 44: kViewVersion 42 (templates, WM12), ProjectNew a = 2
                                         // 45: Cmd::MacroAuto (WM13)
                                         // 46: kViewVersion 43 (PADS: velocity curve, PAD TEST; WM8)
                                         // 47: kViewVersion 44 (project key WM1, FIND WM6),
                                         //     Cmd::KeySet
                                         // 48: kViewVersion 45 (effects FX4: the panel's slots),
                                         //     NudgeSend a = 2 (SEND C), FxSet b = 2 (a turn)
                                         // 49: kViewVersion 46 (the visualizer, UI24)
                                         // 50: kViewVersion 47 (group buses FX11), Cmd::GroupSet
                                         // 51: kViewVersion 48 (clips and follow actions: EngineView
                                         //     clip_*), Cmd::ClipLaunch, FollowSet
                                         // 52: kViewVersion 49 (the input looper, SM19),
                                         //     Cmd::InLooper, InLooperSet
                                         // 53: kViewVersion 50 (sample edit, SM25),
                                         //     Cmd::SampleEdit, SampleEditSet
                                         // 54: kViewVersion 51 (EXPORT, SM26),
                                         //     EngineView ex_*
                                         // 55: kViewVersion 52 (MIDI learn, SM20): EngineView set_midi_chan,
                                         //     learn_*, Cmd::MidiLearn
                                         // 56: kViewVersion 53 (the crossfader between tracks and
                                         //     the cue mix, LV38 / AU9 / LV22), Cmd::XfSide, Cue,
                                         //     SoloCue
                                         // 57: kViewVersion 54 (MIDI timing, SM5, SM12): EngineView
                                         //     set_midi_delay, set_midi_offset
                                         // 58: kViewVersion 55 (RESUME AFTER RESTART, LV32): EngineView set_resume
                                         // 59: kViewVersion 56 (chords on steps, SQ16), Cmd::StepChord,
                                         //     Quantize, Humanize, EngineView step_chord64
                                         // 60: kViewVersion 57 (sequencer extras, docs/concept/41): EngineView
                                         //     live_rnd .. sel_mod, Cmd::Euclid .. ModSet
                                         // 61: kViewVersion 58 (LOCK, SQ9a): EngineView lock_on, Cmd::Lock
                                         // 62: kViewVersion 59 (the screens: song lines, every
                                         //     track's clips, every group's inserts, the sample waveform)
                                         // 63: kViewVersion 60 (the FX budget, fx_cost_tenths), kFxTypesMax 40
                                         //     (FX9's types), SN10 / SN11's master fields (mg_knob, choke_of),
                                         //     FX7's fx_preset_*; Cmd::MasteringSet, ChokeSet, FxPreset
                                         // 64: kViewVersion 61 (the UI coverage audit): SurfaceView seq_held ..
                                         //     copy_nudge, ramp_to_lo .. ramp_bars (in padding)
                                         // 65: kViewVersion 62 (the idle saver, UI35), Control::ScreenTouch
                                         // 66: Cmd::ClipCopy, ClipClear (CL9); no view field
                                         // 67: kViewVersion 63 (time signatures, SQ13), Cmd::SetMeter
                                         // 68: kViewVersion 64 (render workers, AU6): EngineView set_render, run_render
                                         // 69: kViewVersion 65 (GEN SONG, PS3): EngineView gen_*,
                                         //     SurfaceView gen, gen_bank; Cmd::Spine
                                         // 70: kViewVersion 66 (preset audition, SN14b): EngineView set_audition
                                         // 71: kViewVersion 67 (the clip indicator, LV42): EngineView over_*,
                                         //     Cmd::OverClear
                                         // 72: kViewVersion 68 (KEEP INSERTS, FX7b): EngineView set_keep_ins
                                         // 73: kViewVersion 69 (FX4b, insert parameters get track addresses):
                                         //     EngineView fx_saved, rec_motion_fx, rec_motion_fx_erase, fx_user_n, fx_user_gen; Cmd::FxUser
                                         // 74: kViewVersion 70 (the card updater, SE7/SE10): SysInfo upd_*
                                         // 75: kViewVersion 71 (the drum rack): EngineView rack_pad, rack_have
                                         // 79: kViewVersion 74, XY and set list endings
                                         // 78: ScreenHistory, shared touch and panel navigation
                                         // 77: kViewVersion 73 (performance workflows, project history, erase targets)

struct ShmHeader {
    uint32_t magic;
    uint32_t layout_version;
    uint32_t layout_size;        // sizeof(ShmLayout)
    uint32_t engine_pid;
    std::atomic<uint64_t> heartbeat;   // audio thread increments once per block
};

struct ShmLayout {
    ShmHeader header;
    Seqlock<EngineView> engine;
    Seqlock<SurfaceView> surface;
    Seqlock<SurfaceOut> surface_out;   // the panel state, so kern-ui can mirror pads/OLEDs if it wants
    SpscRing<Command, 1024> ui_to_engine;        // kern-ui -> audio thread
    SpscRing<ControlEvent, 1024> ui_controls;    // kern-ui -> surface thread: on-screen presses of
                                                 // hardware-equivalent controls (same path as the panel)
    Seqlock<MachineCatalog> catalog;             // the machines, written once at start (catalog.hpp)
    Seqlock<PresetIndex> preset_index;           // layout 32: every factory preset, for the search (catalog.hpp)
};

// The desktop virtual surface (kern-vsurface) is a separate process. It exchanges raw MIDI bytes
// with kern-engine's desktop SurfacePort through /dev/shm/kern-vmidi-<build id>, so the protocol
// layer (pad SysEx, LED CCs, OLED bitmaps) is exercised exactly as on the Force (05 §3).
struct VmidiLayout {
    uint32_t magic;
    uint32_t layout_version;
    SpscRing<uint8_t, 1u << 16> to_engine[3];    // per port: 0 Public, 1 Private, 2 MIDI Port (DIN)
    SpscRing<uint8_t, 1u << 18> to_surface[3];
};

}  // namespace kern
