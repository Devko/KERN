// The mixer: eight insert chains into a stereo bus, two send effects, a master chain, and the
// one interleaved stereo buffer audio() has to fill.
//
// docs/SPEC.md, "Mixer and buses":
//   Send A   a tempo-syncable stereo delay with ping-pong and filtered feedback, which can also
//            feed the reverb. Times arrive in SECONDS: the app owns the tempo (CLAUDE.md), so
//            it converts the division, not this file.
//   Send B   a reverb with a high-pass on its input.
//   Send C   a stereo chorus (StockChorus, stockfx.hpp, since 2026-12-13): two voices a side at
//            7 and 11 ms, swept at RATE and 0.73 RATE, so a mono feed comes back wide. Its return can feed
//            the reverb. Each track's amount is a kit setting (KitTrack::chorus), not a
//            parameter, turned on MIXER's CHO 1-4 / 5-8.
//   Master   a one-knob DJ filter (left of centre low-pass, right high-pass, flat in the
//            middle), a three-band kill EQ (a DJ isolator: LOW, MID and HIGH from kill to
//            +6 dB, flat and bypassed in the middle, each with a kill switch), a glue
//            compressor, a soft limiter and an output level.
//   Duck     one trigger-based duck envelope for the whole mixer (dsp/chain.hpp); which track
//            fires it is the app's business.
//
// How a block is mixed:
//
//     mixer.prepare(sends, master);              // control rate, once per block
//     for each track: mixer.chain(t).prepare(params, mix);
//     mixer.begin_block(frames);                 // clears the buses, renders the duck
//     for each sounding track:
//         float *mono = mixer.scratch();
//         enaga_clear(mono, frames);
//         machine.render_add(mono, frames);      // machines are MONO (dsp/track.hpp)
//         mixer.add_track(t, mono);              // insert chain, dry bus, both sends
//     mixer.finish_block(out, frames);           // sends, master, interleave into audio()'s out
//
// Planes, not interleaved samples, everywhere inside: every Enaga block function works on one
// plane, so the mixer keeps L and R apart and interleaves once, in finish_block. The whole cost
// of that choice is one pass over the output at the very end, and it buys all of
// enaga_ramp_stereo_add, Svf::process, StereoDelay and Reverb working on their natural layout.
//
// The three send buses are MONO (docs/PLAN.md M0.5 lists mono sends as the first cheapening):
// stereo sends would triple a track's bus traffic, the reverb sums its inputs to mono anyway,
// and the delay's ping-pong makes its own stereo out of a mono feed.
//
// Allocation: StockDelay::init, StockChorus::init and Reverb::init take their memory, so Mixer::init()
// belongs in App::init() and nowhere else. Nothing below it allocates.
#pragma once

#include <memory>
#include <cstdint>

#include "kern_abi.h"
#include <enaga/dsp.hpp>

#include "ambient.hpp"
#include "chain.hpp"
#include "freeze.hpp"
#include "fx.hpp"
#include "kitconst.hpp"
#include "stockfx.hpp"
#include "track.hpp"
#include "trackout.hpp"

namespace kern::mach {

// Send A and send B. Physical units; the app maps its FX page onto these at control rate.
struct SendSettings {
    // Send A: the delay.
    float delay_seconds = 0.375f;     // the app converts from the tempo; clamped to kMaxDelay
    float delay_feedback = 0.40f;     // 0 to 0.95
    float delay_tone = 0.5f;          // the feedback's low-pass: 0 dark, 1 bright
    bool delay_ping_pong = true;
    float delay_level = 1.0f;         // the delay's return into the mix
    float delay_to_reverb = 0.0f;     // the delay feeding the reverb
    // Send B: the reverb.
    float reverb_decay_s = 2.0f;      // 0.2 to 30
    float reverb_damping = 0.5f;      // 0 bright, 1 dark
    float reverb_high_pass_hz = 180.0f;   // the high-pass on the reverb's input
    float reverb_level = 1.0f;        // the reverb's return into the mix
    // The ambient modes (dsp/ambient.hpp). Every field below is read only in its mode, so the
    // classic modes, the defaults, render exactly as they did before these existed.
    bool delay_long = false;          // send A: false the classic delay, true the LONG delay
    float delay_multiplier = 2.0f;    // LONG: the division times this, 1 to 8
    float delay_wow = 0.45f;           // LONG: tape wow, 0 to 1
    float delay_diffusion = 0.5f;     // LONG: the feedback's smear, 0 to 1
    float delay_low_cut_hz = 120.0f;  // LONG: the feedback's high-pass, 20 to 1000
    bool reverb_hall = false;         // send B: false the classic reverb, true the HALL
    float reverb_size = 1.2f;         // HALL: line length scale, 0.35 to 1.8
    float reverb_mod = 0.4f;          // HALL: the lines' sweep, 0 to 1
    float reverb_shimmer = 0.0f;      // HALL: the tail fed back an octave up, 0 to 1
    // Send C: the chorus.
    float chorus_rate_hz = 0.6f;      // the sweep, 0.05 to 5 Hz
    float chorus_depth = 0.5f;        // 0 to 1: up to +-5 ms around the 8 ms delay
    float chorus_level = 1.0f;        // the chorus's return into the mix
    float chorus_to_reverb = 0.0f;    // the chorus feeding the reverb
    // The reverb's return ducked by the kit's sidechain duck, 0 (never, as before) to 1: the
    // rumble-techno move, a kick into a long dark reverb that breathes with the kick.
    float reverb_duck = 0.0f;
    // The return's rumble stage (RDR RLP, 2026-11-29): the reverb summed to mono, driven into a
    // soft clip and low-passed at 24 dB before it meets the duck. The techno rumble chain is
    // kick -> reverb -> distortion -> low-pass -> mono -> sidechain; RDK was its last link.
    // Drive 1 (off) to 16, linear; low-pass in Hz, 0 for off. Both off is the return as before.
    float reverb_drive = 1.0f;
    float reverb_low_pass_hz = 0.0f;

    bool operator==(const SendSettings &) const = default;
};

// Which field `Cmd::set_sends` is carrying. Next to the struct on purpose: a field list and the
// indices that name it drift apart the moment they live in different files.
//
// **These numbers reach PROJECT.BIN**, so they are permanent in the same way core/scale's scale
// ids and core/project's MachineId are: new fields go on the END. An index this build does not
// have is refused and counted rather than writing somewhere unintended.
enum class SendField : uint8_t {
    delay_seconds = 0,
    delay_feedback,
    delay_tone,
    delay_ping_pong,
    delay_level,
    delay_to_reverb,
    reverb_decay_s,
    reverb_damping,
    reverb_high_pass_hz,
    reverb_level,
    // The ambient modes, appended (2026-11-22). Written to PROJECT.BIN after the master's bytes,
    // so an older build reading a newer file still finds every byte it knows where it was.
    delay_mode,
    delay_multiplier,
    delay_wow,
    delay_diffusion,
    delay_low_cut_hz,
    reverb_mode,
    reverb_size,
    reverb_mod,
    reverb_shimmer,
    // The chorus, send C, appended (2026-11-27), after the ambient modes' bytes in PROJECT.BIN.
    chorus_rate,
    chorus_depth,
    chorus_level,
    chorus_to_reverb,
    // The reverb return's duck, appended (2026-11-28), after the chorus's bytes in PROJECT.BIN.
    reverb_duck,
    // The return's rumble stage, appended (2026-11-29), at the END of PROJECT.BIN's mixer section.
    reverb_drive,
    reverb_low_pass,
    count
};

// The LONG delay's multipliers, as an encoder byte, shortest first.
constexpr int kDelayMultipliers = 6;
int delay_multiplier_index(uint8_t byte);
uint8_t delay_multiplier_byte(int index);
int delay_multiplier_value(uint8_t byte);   // 1, 2, 3, 4, 6 or 8

// Write one field, clamped to the range its comment above states. False for an index this build
// does not have, so the caller can count the refusal.
bool send_field_set(SendSettings &settings, uint8_t field, float value);

// What it currently holds, for the screen. 0 for an unknown index.
float send_field_get(const SendSettings &settings, uint8_t field);

// Three upper-case characters, for the screen; "---" for an unknown index.
const char *send_field_name(uint8_t field);

// The master chain.
struct MasterSettings {
    float dj = 0.0f;            // -1 full low-pass ... 0 flat (and bypassed) ... +1 full high-pass
    float compressor = 0.3f;    // the glue compressor, 0 off (and bypassed)
    float limit = 0.80f;        // the soft limiter's threshold; the ceiling is always +-1
    float level = 1.0f;         // output level, 0 to 1
    // The kill EQ's three bands, as linear gains: 0 is a kill, 1 flat, 2 is +6 dB. All three
    // at exactly 1 with no kill switch on bypasses the stage, so a master that never touches it
    // pays nothing and stays bit-exact.
    float eq_low = 1.0f;
    float eq_mid = 1.0f;
    float eq_high = 1.0f;
    // The kill switches, bit 0 LOW, bit 1 MID, bit 2 HIGH. A switched band is silent whatever
    // its knob says, and coming back puts it where the knob is.
    uint8_t kills = 0;
    // PSH: gain into the limiter, linear, 1 (0 dB, as before) to 4 (+12 dB). The mastered
    // density commercial techno has (crest about 8 dB where a STRATA mix sits near 12): LVL tops
    // out at unity and the glue compressor has no make-up, so nothing else drives the limiter.
    float push = 1.0f;
    // CLP: the soft clipper after PSH, before the limiter (2026-11-29). Drive 1 (off) to 4
    // (+12 dB) into enaga_soft_clip's curve and back down by the same, so a quiet signal passes
    // at unity and only the peaks are rounded: the crest a limiter alone cannot take off without
    // pumping. Anti-aliased (masterloops.h).
    float clip = 1.0f;
    // MNO: below this the master is mono (the side's low end folded into the middle), 0 off,
    // else 40-200 Hz. A club plays its lows mono; a wide pad or a chorus in the lows phases out.
    float mono_low_hz = 0.0f;
    // The drum bus (2026-11-29): every KICK, SNARE, HAT and PERC track's dry sound summed, then
    // driven, boomed and glued as one instrument before it joins the mix. All three at 0 is no
    // bus at all: the drums go straight to the mix as before.
    //   DRV  an asymmetric soft clip, 0 to +12 dB, with half that back as makeup
    //   BOM  a resonance at the first KICK track's note, added back, 0 to 1
    //   GLU  a glue compressor, 0 off, up to 4:1 from -18 dB (10 ms attack, 120 ms release)
    // With the bus on, a 12 dB high-pass at 27 Hz keeps the sub's rumble out of the clip.
    float drum_drive = 0.0f;
    float drum_boom = 0.0f;
    float drum_glue = 0.0f;
    //   OTT  upward compression of the bus's low band (under 120 Hz), 0 off to 1: a quiet low end
    //        (the kick's tail, its rumble) lifted towards -18 dB, up to +12 dB, a loud one left
    //        alone. The fat, held low end of a layered techno kick.
    float drum_low = 0.0f;
    // WRM (KERN, 2026-12-12): the analogue-style saturation after PSH, before CLP and the
    // limiter, 0 off (bypassed) to 1. A cubic soft curve with a small bias, so it adds a second
    // harmonic as well as a third, driven up to +8 dB and brought back to unity small-signal
    // gain; then a 5 Hz DC blocker that takes away the bias's
    // moving offset. At the default 0.3 a -12 dBFS sine comes out with 0.23 % THD, a -3 dBFS
    // one with 1.0 % (H2 and H3 about equal): density on the loud parts, the quiet ones left
    // alone (QUALITY.md, "Master").
    float warmth = 0.3f;

    bool operator==(const MasterSettings &) const = default;
};

// Which field `Cmd::set_master` is carrying. Permanent, and on disk, for the same reason as
// SendField above: the kill EQ's bands were added at the END.
enum class MasterField : uint8_t {
    dj = 0, compressor, limit, level, eq_low, eq_mid, eq_high, push, clip, mono_low,
    drum_drive, drum_boom, drum_glue, drum_low, warmth, count
};

// The kill EQ's bands, in `MasterSettings::kills` bit order and MasterField order.
constexpr int kKillBands = 3;
constexpr uint8_t kKillAll = 0x7;

// Where the bands split. Fixed, as on a DJ mixer's isolator: a performer reaches for LOW to take
// the kick and bass out, and the knob has to mean the same thing in every project.
constexpr float kKillLowHz = 250.0f;
constexpr float kKillHighHz = 2500.0f;

bool master_field_set(MasterSettings &settings, uint8_t field, float value);
float master_field_get(const MasterSettings &settings, uint8_t field);
const char *master_field_name(uint8_t field);

// --- the encoder domain, and the file's ----------------------------------------------------
//
// Every field above is a BYTE under the encoder and in PROJECT.BIN, and a float only once it
// reaches the mixer. core/project.hpp holds the bytes; this is the only place that knows what
// one means. The asserts are what stop a field being added to one side alone.
static_assert(kSendFields == int(SendField::count),
              "core/project.hpp's send byte count and SendField have diverged");
static_assert(kMasterFields == int(MasterField::count),
              "core/project.hpp's master byte count and MasterField have diverged");

// The delay is TEMPO-SYNCED (docs/SPEC.md), so its byte is a division of the beat and not a
// time: the same project at 128 and at 140 BPM must give a delay that still lands on the grid.
// Seconds arrive in `SendSettings` because dsp/ does not own the tempo (CLAUDE.md).
constexpr int kDelayDivisions = 10;

// Which division a byte names, and the byte an encoder sitting on that division produces.
int delay_division_index(uint8_t byte);
uint8_t delay_division_byte(int index);

// Four characters at most, for the screen: "1/16", "1/8D", "1/1". "----" out of range.
const char *delay_division_name(uint8_t byte);

// The division as a time. `beat_seconds` is 60 / BPM, which only `app/` knows.
float delay_division_seconds(uint8_t byte, float beat_seconds);

// Move a field's byte by `delta` of ITS OWN UNITS, clamped to 0-127. For almost every field a
// unit is one count of the byte; for the delay's time it is one DIVISION, and for the ping-pong
// switch only the sign is read.
//
// A delta rather than a value because the UI must not compute the next byte itself. The byte
// lives in the project, on the audio side, and the audio side applies a command on its next
// block -- so a hand turning the encoder sixteen times in one pass would read the same stale
// byte sixteen times and the last post would win, moving the knob by one click instead of
// sixteen. app/commands.hpp states the rule for every encoder gesture; these are no different.
uint8_t send_byte_step(uint8_t field, uint8_t byte, int delta);
uint8_t master_byte_step(uint8_t field, uint8_t byte, int delta);

// How many of those units one encoder CLICK is worth. Two for a knob, so its whole range is 64
// clicks -- the same feel as a macro -- and one for the two fields whose unit is already a
// click's worth. The UI scales by this; the engine does not, so that any byte can be reached in
// one command and a test can ask for an exact value.
int send_field_click(uint8_t field);
constexpr int kMasterFieldClick = 2;

// One field's physical value from its byte. `beat_seconds` is read for
// `SendField::delay_seconds` and ignored for every other field.
float send_value_from_byte(uint8_t field, uint8_t byte, float beat_seconds);
float master_value_from_byte(uint8_t field, uint8_t byte);

// And the whole struct from the bytes a project holds -- `kSendFields` / `kMasterFields` of
// them. This is how a loaded file, and a fresh project, reach the mixer.
void sends_from_bytes(SendSettings &settings, const uint8_t *bytes, float beat_seconds);

// The echo period the delay actually runs at: the division clamped to 2 s in the classic mode,
// the division times the multiplier clamped to 12 s in LONG.
float effective_delay_seconds(const SendSettings &settings);
void master_from_bytes(MasterSettings &settings, const uint8_t *bytes);

class Mixer {
public:
    static constexpr int kTracks = 64;   // KERN: kMaxTracks (ipc/commands.hpp)
    static constexpr int kMaxFrames = int(KERN_BLOCK_FRAMES);
    // 2 s covers a bar at 120 BPM and every useful division below it; 1 MiB of the 2 MiB
    // docs/SPEC.md budgets for delay and reverb buffers.
    static constexpr float kMaxDelaySeconds = 2.0f;
    // The LONG delay's echo period: four bars of 4/4 down to 80 BPM (dsp/ambient.hpp).
    static constexpr float kMaxLongDelaySeconds = LongDelay::kMaxSeconds;
    // The longest a send keeps running unfed: feedback 0.95 on a 2 s delay needs 272 s to fall
    // 60 dB. Bounded only so a damaged setting cannot make the count overflow.
    static constexpr float kMaxTailSeconds = 300.0f;
    // The kill EQ's filter state per channel: 7 SVFs of two floats (dsp/masterloops.h).
    static constexpr int kKillEqStates = 14;

    Mixer() = default;
    Mixer(const Mixer &) = delete;
    Mixer &operator=(const Mixer &) = delete;

    // App::init() ONLY: this is where the delay and reverb take their buffers from the pool.
    bool init(float sample_rate);

    // Control rate, once per block. Every coefficient, reciprocal and tail length lives here.
    void prepare(const SendSettings &sends, const MasterSettings &master);

    // The sidechain duck. The app fires it from its trigger track; this file does not care which.
    void set_duck(float attack_s, float hold_s, float release_s) { duck_.set(attack_s, hold_s, release_s); }
    void trigger_duck(uint32_t frame = 0) { duck_.trigger(frame); }

    // The drum bus's members, one bit a track (the app's: KICK, SNARE, HAT and PERC tracks), and
    // the frequency its BOM rings at (the first KICK track's note). Control rate, before prepare.
    void set_drum_bus(uint64_t tracks, float boom_hz) {
        drum_tracks_ = tracks;
        boom_hz_ = boom_hz;
    }
    bool drum_bus_on() const { return drum_on_; }
    float drum_glue_gain() const { return drum_glue_gain_; }
    const Duck &duck() const { return duck_; }

    // The delay freeze (dsp/freeze.hpp): held, the echoes now in the delay loop for as long as it
    // is held and nothing new goes in. The loop is one delay time, two with ping-pong.
    // In LONG mode the freeze is the long delay's own, in place (dsp/ambient.hpp); a release
    // goes to whichever took the press, whatever the mode is by then.
    void freeze_delay(bool held);
    // KERN (LV29): every track's way into the buses (its dry sound and its three sends, after its
    // chain) scaled by a gain ramped from `from` at this block's first frame to `to` at its last;
    // 1, 1 is off and costs nothing. A project change fades the tracks with it while the sends'
    // returns, the line input and the master run on, so the delay, reverb and chorus tails ring
    // through the swap. Control rate, before the block's first add_*.
    void set_tracks_fade(float from, float to) {
        fade_from_ = from;
        fade_to_ = to;
        fade_on_ = !(from == 1.0f && to == 1.0f);
    }
    // KERN (LV38, docs/concept/37-crossfader-cue.md): a track's gain at the mix, for the crossfader
    // between tracks: its whole way in (dry and the three sends) scaled by `g`, ramped over the
    // block from where the last block left it; 1 costs nothing. Control rate, before the block.
    void set_track_gain(int track, float g) {
        if (track >= 0 && track < kTracks) track_gain_[track] = g < 0.0f ? 0.0f : g;
    }
    // KERN (AU9, LV22): the tracks on the cue (a bit a track): each one's dry sound after its chain,
    // before its gain, is also summed into the cue bus (cue_left / cue_right), which the engine
    // sends to the cue pair. Set before begin_block, which clears the bus.
    void set_cue_tracks(uint64_t mask) { cue_tracks_ = mask; }
    bool cue_active() const { return cue_tracks_ != 0; }
    const float *cue_left() const { return cue_l_; }
    const float *cue_right() const { return cue_r_; }
    // KERN: the XY pad's throw, 0 none ... 1 the whole dry mix into send A (finish_block).
    void set_throw(float amount) { throw_ = amount < 0.0f ? 0.0f : (amount > 1.0f ? 1.0f : amount); }
    const DelayFreeze &freeze() const { return freeze_; }
    bool delay_frozen() const { return freeze_.held() || long_delay_.held(); }

    InsertChain &chain(int track) { return chains_[track]; }
    const InsertChain &chain(int track) const { return chains_[track]; }
    // KERN (EXPORT, SM26, docs/concept/35-export.md): per-track stems and the mix before the master.
    // `stems` holds kTracks x 2 x kMaxFrames floats (track t's left then right block at
    // stems + t * 2 * kMaxFrames): each block clears it, and a track that was added leaves its own
    // sound as it joins the mix (after its inserts, the duck, the fader and the pan, before the drum bus
    // and the sends' returns; the line input has none). `pre_l` / `pre_r` (kMaxFrames each) get the
    // mix just before the master chain: the dry sum, the drum bus, the returns. Null, both: off, and
    // a render is bit for bit what it was. Control rate; set it before the first block.
    void set_export_taps(float *stems, float *pre_l, float *pre_r) {
        stems_ = stems;
        pre_l_ = pre_l;
        pre_r_ = pre_r;
    }
    // The line input's strip (core/project.hpp, InputField): a ninth chain, prepared by the app
    // like a track's with TON alone, PAN, the sends and the duck.
    InsertChain &input_chain() { return input_chain_; }
    const InsertChain &input_chain() const { return input_chain_; }

    // The effect slots (fx.hpp, docs/concept/25-effects.md FX1). Control rate, once a block, with
    // the stored slot and the beat in seconds; a slot not set stays OFF.
    //   set_insert   a track's INSERT 1 (slot 0) or 2, in its chain after the lo-fi
    //   set_return   RETURN A-D (0-3): what the tracks' SEND A-D feed. On A-C OFF is STOCK, the
    //                mixer's own delay, reverb and chorus as prepare() sets them; bypass there stops
    //                the stock effect's feed. FEED: the wet on into the next return's bus.
    //   set_master_fx MASTER FX 1 or 2: after the kill EQ, before MNO and the glue compressor
    static constexpr int kMasterFx = 2;
    void set_insert(int track, int slot, const FxSlot &s, float beat_seconds) {
        if (track >= 0 && track < kTracks && slot >= 0 && slot < InsertChain::kInserts)
            inserts_[track][slot].set(s, beat_seconds, fx_pool_, false);
    }
    static constexpr int kReturns = 4;
    void set_return(int k, const FxSlot &s, float beat_seconds);
    void set_return_d(const FxSlot &s, float beat_seconds) { set_return(kReturns - 1, s, beat_seconds); }
    void set_master_fx(int slot, const FxSlot &s, float beat_seconds) {
        if (slot >= 0 && slot < kMasterFx) master_fx_[slot].set(s, beat_seconds, fx_pool_, false);
    }
    // GROUP BUSES (25-effects.md §10, FX11). `of_track`: kTracks bytes, 0 = the mix, 1..kGroups = that
    // group's bus. A grouped track's dry sound (after its chain: strip, inserts, fader, pan) goes to the
    // bus instead of the mix, or the drum bus: a drum track in a group leaves the drum bus. Its sends stay
    // its own. set_group: the bus's gain (fader, 0 when muted), its two insert slots (MIX dry / wet).
    // The bus runs its inserts on the sum, then the gain, and adds to the mix before the drum bus and the
    // returns. Control rate, once a block. A track that changes group is cross-faded over one block.
    static constexpr int kGroups = 4;
    void set_track_groups(const uint8_t *of_track);
    void set_group(int g, float gain, const FxSlot *fx2, float beat_seconds);
    const FxUnit &group_fx(int g, int slot) const { return group_fx_[g][slot]; }
    bool group_active() const { return group_any_; }
    const FxUnit &insert(int track, int slot) const { return inserts_[track][slot]; }
    const FxUnit &return_slot(int k) const { return returns_[k]; }
    const FxUnit &return_d() const { return returns_[kReturns - 1]; }
    const FxUnit &master_fx(int slot) const { return master_fx_[slot]; }
    const FxPool &fx_pool() const { return fx_pool_; }
    // Called between render blocks with all workers idle.
    void listen_to(int slot, int track, int group, float rate) {
        clear_listen();
        if (slot < 0 || slot >= 10) return;
        if (slot < 2) {
            if (track < 0 || track >= kTracks) return;
            listening_ = &inserts_[track][slot];
        } else if (slot < 6) listen_return_ = slot - 2;
        else if (slot < 8) listening_ = &master_fx_[slot - 6];
        else {
            if (group < 1 || group > kGroups) return;
            listening_ = &group_fx_[group - 1][slot - 8];
        }
        listen_.start(rate);
        if (listening_) listening_->listen(&listen_);
    }
    void clear_listen() {
        if (listening_) listening_->listen(nullptr);
        listening_ = nullptr;
        listen_return_ = -1;
        listen_.release();
    }
    FxListen& listen_meter() { return listen_; }
    // Once a block: the project's key, for the effects that follow it (TUNE, HARMONY).
    void set_key(uint8_t root, uint8_t scale) { fx_pool_.set_key(root, scale); }
    void set_fx_clock(FxClock clock) { fx_pool_.set_clock(clock); }
    // Any slot whose type found its pool spent this block (a toast's cue, 25 §4).
    bool fx_refused() const;

    // A mono scratch block for a machine to render into, big enough for kMaxFrames. The caller
    // clears it, the machine adds into it, add_track() consumes it in place.
    float *scratch() { return scratch_; }
    // And the right side's, for a stereo track (WID): the machine renders into scratch() and
    // scratch_right(), add_pair() consumes both.
    float *scratch_right() { return scratch_r_; }

    // Clears the dry bus and the three sends and renders this block's duck curve.
    void begin_block(int frames);
    // One track's mono block through its insert chain and into the buses. Consumes `mono`.
    void add_track(int track, float *mono);
    // The same, also copying the track's own sound into `tap` (ChainOut::tap): `frames` floats,
    // before the duck, the fader, the pan and the sends. A silent track writes nothing there, so
    // the caller clears it first.
    // KERN (RESAMPLE, SM2): with `tap_r` too, the tap is stereo: a mono track's block on both.
    void add_track_tapped(int track, float *mono, float *tap, float *tap_r = nullptr);
    // A stereo track's pair (InsertChain::process_pair); `tap` as add_track_tapped's, or nullptr.
    // KERN: with `tap_r`, the pair's sides each into its own tap, not their middle into `tap`.
    void add_pair(int track, float *left, float *right, float *tap, float *tap_r = nullptr);
    // A track whose machine is idle but whose chain still rings (InsertChain::tail, SLAP's
    // echoes): `silence`, a cleared mono block, through the chain's process_tail.
    void add_tail(int track, float *silence);
    // The audio input's interleaved L R L R block (audio()'s `in`) through the input chain and
    // into the buses, as a stereo track's pair. Uses both scratch blocks, so call it between
    // tracks, never with a track's block still in them.
    void add_input(const float *interleaved, int frames);
    // AU6: add_track_tapped / add_pair / add_tail in two halves, so a track's chain can run off the audio
    // thread. process_track clears `out`, runs the track's chain into it and applies the project fade,
    // the crossfader's gain, the stem copy and the finite check; it touches only that track's chain and
    // `lane`, so tracks may run at once on different threads (after begin_block, before accumulate_*).
    // accumulate_track, on the audio thread and in track order, puts `out` into the buses: the tails it
    // feeds, the cue, the group bus, the drum bus and the sends. add_track_tapped & co. are these two
    // in a row, so a render is the same whichever thread runs the first half.
    void process_track(int track, float *mono, float *right, float *tap, float *tap_r, bool tail,
                       TrackOut &out, MixLane &lane, bool pre_bounced = false,
                       const ChainBounceBlend* blend = nullptr, const float* pad_send = nullptr, float pad_gain = 0.f);
    void accumulate_track(int track, TrackOut &out);
    // AU6: the group buses' inserts as jobs, after every track was accumulated and before finish_block.
    // group_jobs lists (ascending) the groups whose inserts run this block and returns how many;
    // group_process(g) runs one group's inserts on its sum, touching only that bus. finish_block then
    // does the rest (its fader, the sum into the mix) and skips what was done, so the result is the same
    // whether the inserts ran here, on a helper or not before.
    int group_jobs(uint8_t *list) const;
    void group_process(int g);
    // The three sends, the master chain, and the interleaved L R L R result for audio().
    void finish_block(float *out, int frames);

    // The panic (KERN: STOP twice, engine/panic.cpp).
    //   1. Fade, kPanicFadeFrames: every send's return (the classic and LONG delay, the delay
    //      freeze, the chorus, the classic and HALL reverb) goes out along a straight line against
    //      the dry mix, and the master's output with it, so nothing ends with a click.
    //   2. At the master's silence: the master's and the drum bus's filter state (the subsonic
    //      high-pass, the warmth's DC blocker, the boom; without this a runaway tail's sub left
    //      them ringing for 100 ms), every insert chain's (InsertChain::clear_ring) and the glue
    //      compressor's gain are reset; the freeze and the LONG hold let go. The master fades back
    //      in over kPanicFadeFrames: a dip of 11.6 ms in all, while every voice is being cut anyway.
    //   3. Clear: the returns stay muted, unfed and not run, while the lines that ran since their
    //      last clear are zeroed, at most kPanicClearFloats a block; then their filters are reset
    //      and the returns open again on empty lines.
    // A panic while one runs changes nothing. KERN's sends (the classic delay, reverb and chorus)
    // hold about 1.1 MiB: 5 blocks of clear; all five modes, 5.7 MiB: 23 blocks (measured in
    // tests/test_engine_panic.cpp).
    static constexpr int kPanicFadeFrames = 256;          // 5.8 ms at 44.1 kHz
    static constexpr uint32_t kPanicClearFloats = 65536;  // 256 KiB zeroed a block, at most
    void panic();
    bool panicking() const { return panic_ != Panic::off; }
    bool returns_muted() const { return panic_ == Panic::clearing; }
    // The last panic: the most bytes one block zeroed, the bytes in all, the blocks it took.
    uint32_t panic_peak_bytes() const { return panic_peak_bytes_; }
    uint32_t panic_bytes() const { return panic_bytes_; }

    // NaN recovery (review AU-1b). A NaN or inf in the mixer's output marks the next block for a
    // check: each chain's output, then the drum bus, each send and the master in turn; the first
    // stage that turns clean input into a non-finite block has its state cleared (and so has any
    // stage after it that the NaN reached), and the buses are zeroed for that block. In between
    // the check costs one pass over the output. The engine checks the machines' blocks itself
    // while diagnosing() and reports what was reset with take_reset().
    bool diagnosing() const { return bad_; }
    // The first module reset in the block just finished ("T3 chain", "delay", "master", ...),
    // or nullptr; `count` how many. Clears the report.
    const char *take_reset(int &count) {
        count = resets_;
        resets_ = 0;
        return count > 0 ? reset_what_ : nullptr;
    }

    // Introspection for the UI and the tests.
    float compressor_gain() const { return compressor_gain_; }
    float peak() const { return peak_; }
    // RING measures the outgoing project before master, click and looper. Monitor
    // audio remains in the normal mix, never in the release detector.
    void ring_meter(bool on, bool shared_sends) {
        ring_meter_ = on;
        ring_shared_ = shared_sends;
        ring_input_ = false;
    }
    float ring_peak() const { return ring_peak_; }
    bool delay_running() const { return delay_tail_ > 0 || long_tail_ > 0; }
    bool reverb_running() const { return reverb_tail_ > 0 || hall_tail_ > 0; }
    bool chorus_running() const { return chorus_tail_ > 0; }
    // Each mode's own, for the tests: a mode switched away from rings out its tail unfed.
    bool classic_delay_running() const { return delay_tail_ > 0; }
    bool long_delay_running() const { return long_tail_ > 0; }
    bool classic_reverb_running() const { return reverb_tail_ > 0; }
    bool hall_running() const { return hall_tail_ > 0; }
    const LongDelay &long_delay() const { return long_delay_; }
    // Is the kill EQ running this block, and how far in it is faded (0 bypassed ... 1 in)?
    bool kill_eq_running() const { return eq_wet_ > 0.0f; }
    // WM15: the peak reduction CLP and the soft limiter made in the last block, in dB (0: none).
    float gain_reduction_db() const { return gr_db_; }
    // LV42: each group bus's peak after its inserts and fader, this block.
    float group_peak(int g) const { return g >= 0 && g < kGroups ? group_peak_[g] : 0.0f; }
    float kill_eq_wet() const { return eq_wet_; }

private:
    // add_track_tapped and add_pair: `right` nullptr for a mono track.
    void add_any(int track, float *mono, float *right, float *tap, float *tap_r, bool tail = false);
    void scale_ramp(TrackOut &o, int n, float from, float step);

    // Settings to coefficients, only when the settings have actually changed.
    void resolve_sends(const SendSettings &sends);
    void resolve_master(const MasterSettings &master_settings);

    // The master chain, in place on mix_l_ / mix_r_: DJ filter, peak, glue compressor and
    // output level as one ramp, then the soft limiter.
    void master(int frames);

    // AU-1b: one stage's check while diagnosing; false (and its heal run, the buses zeroed) when
    // the stage left a non-finite sample on the mix or the sends.
    bool stage_ok(const char *what, void (Mixer::*heal)(), bool lines_finite = true);
    void note_reset(const char *what, int track = -1);
    void heal_drum_bus();
    void heal_delay();
    void heal_long_delay();
    void heal_chorus();
    void heal_reverb();
    void heal_master();
    void heal_returns() {
        for (FxUnit &u : returns_)
            if (!u.finite()) u.heal();
    }
    void return_c(int n, bool muted, bool diag, float feed_c);
    void slot_return(int k, const float *bus, float *next, float feed, int n);
    void keep_b();

    // The kill EQ, in place on mix_l_ / mix_r_, after the DJ filter. Per block it moves each
    // band's gain halfway to its target and fades the stage in or out; it runs only while a
    // band is off flat or a fade is still going.
    void kill_eq(int frames);

    float rate_ = 44100.0f;
    int frames_ = 0;

    InsertChain chains_[kTracks];
    InsertChain input_chain_;
    Duck duck_;
    bool duck_active_ = false;

    StockDelay delay_;     // KERN's own since 2026-12-13 (stockfx.hpp)
    DelayFreeze freeze_;
    int delay_loop_frames_ = 2;   // one echo period, for a freeze pressed now
    std::unique_ptr<float[]> reverb_buffer_;
    enaga::dsp::Reverb reverb_;
    LongDelay long_delay_;
    HallReverb hall_;
    StockChorus chorus_;   // KERN's own since 2026-12-13 (stockfx.hpp)
    float chorus_level_ = 1.0f, chorus_to_reverb_ = 0.0f;
    bool long_mode_ = false, hall_mode_ = false;
    bool freeze_on_long_ = false;    // which delay took the freeze press
    enaga::dsp::Biquad reverb_high_pass_;
    enaga::dsp::BiquadCoefficients reverb_high_pass_coefficients_{};

    // The master's DJ filter: a cascade per channel, so 24 dB for about the price of 12.
    enaga::dsp::Svf dj_l_a_{}, dj_l_b_{}, dj_r_a_{}, dj_r_b_{};
    enaga::dsp::SvfCoefficients dj_coefficients_{};
    bool dj_on_ = false;
    enaga::dsp::Svf::Output dj_output_ = enaga::dsp::Svf::low_pass;
    // KERN: the filter fades in and out of its bypass (master(), "the DJ filter"). What runs is
    // the mode and coefficients the fade started with; a new mode waits for the fade to reach 0.
    float dj_wet_ = 0.0f;
    enaga::dsp::Svf::Output dj_run_output_ = enaga::dsp::Svf::low_pass;
    enaga::dsp::SvfCoefficients dj_run_coefficients_{};

    // Settings resolved at control rate, and the inputs they were resolved from: nothing below
    // is recomputed while a knob is still. Reverb::set alone is eight exp2 calls.
    SendSettings last_sends_{};
    MasterSettings last_master_{};
    bool resolved_ = false;
    float delay_level_ = 1.0f, delay_to_reverb_ = 0.0f, reverb_level_ = 1.0f;
    bool compressor_on_ = false;
    float compressor_slope_ = 0.0f, compressor_inv_threshold_ = 2.0f;
    // KERN (2026-12-12): the glue's threshold (dB), knee, make-up, and its detector's high-pass,
    // so the kick's sub does not pump the whole mix (buses.cpp, "the glue compressor").
    float compressor_threshold_db_ = -6.0f, compressor_makeup_ = 1.0f;
    enaga::dsp::SvfCoefficients compressor_sc_coefficients_{};
    enaga::dsp::Svf compressor_sc_{};
    float compressor_attack_ = 0.5f, compressor_release_ = 0.05f;
    float limit_threshold_ = 0.8f, limit_inv_headroom_ = 5.0f, limit_headroom_ = 0.2f;
    float gr_db_ = 0.0f;   // gain_reduction_db()
    float group_peak_[kGroups] = {};        // group_peak()
    float out_level_ = 1.0f;

    // The kill EQ. Two Linkwitz-Riley crossovers (24 dB, two Butterworth SVF stages a side),
    // so LOW + MID + HIGH at unity is an all-pass rather than a comb, and the LOW band through
    // the upper crossover's all-pass so the three stay in phase. 7 SVFs a channel; see
    // dsp/masterloops.h for the loop.
    enaga::dsp::SvfCoefficients eq_low_split_{}, eq_high_split_{};
    float eq_state_l_[kKillEqStates] = {};
    float eq_state_r_[kKillEqStates] = {};
    float eq_target_[kKillBands] = {1.0f, 1.0f, 1.0f};   // after the kill switches
    float eq_gain_[kKillBands] = {1.0f, 1.0f, 1.0f};     // where the smoothed gains are
    float eq_wet_ = 0.0f;                                  // 0 bypassed ... 1 fully in

    // Running state.
    float compressor_gain_ = 1.0f;   // smoothed, one update per block
    float master_gain_ = 1.0f;       // where the master's gain ramp is now
    float peak_ = 0.0f;              // this block's peak, after the DJ filter
    int delay_tail_ = 0, reverb_tail_ = 0;     // blocks of tail left to render once unfed
    int delay_tail_blocks_ = 1, reverb_tail_blocks_ = 1;
    int long_tail_ = 0, hall_tail_ = 0;
    int long_tail_blocks_ = 1, hall_tail_blocks_ = 1;
    // The chorus holds at most 13 ms, so once unfed it runs on for kChorusTailBlocks and stops.
    int chorus_tail_ = 0;
    // The stock chorus's feed fades in and out (about 20 ms) when a type takes RETURN C or the stock
    // return is bypassed and let in again: its 13 ms lines would otherwise start or end on a step.
    float chorus_feed_now_ = 1.0f;
    float chorus_feed_[kMaxFrames] = {};

    // 1 / frames, cached: the master's gain ramp needs it and nothing may divide in a loop.
    int ramp_frames_ = 0;
    float inv_frames_ = 1.0f;

    bool ring_meter_ = false, ring_shared_ = false, ring_input_ = false;
    float ring_peak_ = 0.f;
    float ring_l_[kMaxFrames] = {}, ring_r_[kMaxFrames] = {};
    float mix_l_[kMaxFrames] = {};
    float mix_r_[kMaxFrames] = {};
    float send_a_[kMaxFrames] = {};
    float send_a_right_[kMaxFrames] = {};
    float send_b_[kMaxFrames] = {};
    float send_c_[kMaxFrames] = {};
    float send_d_[kMaxFrames] = {};   // SEND D, into RETURN D (FX1)
    TrackOut serial_out_{};           // add_any's: process_track then accumulate_track on this thread
    MixLane serial_lane_{};
    // The effect slots (fx.hpp): the pool, two inserts a track, RETURN A-D, two master slots. While
    // the panic clears lines (Panic::clearing) none of them runs.
    FxPool fx_pool_;
    FxUnit* listening_ = nullptr;
    FxListen listen_{};
    int listen_return_ = -1;
    FxUnit inserts_[kTracks][InsertChain::kInserts];
    FxUnit returns_[kReturns];             // A-C: only while a type replaces the stock effect
    bool custom_[kReturns - 1] = {};        // A-C hold a type (not STOCK)
    bool stock_cut_[kReturns - 1] = {};     // A-C STOCK and bypassed: the stock effect's feed stops
    float feed_[kReturns - 1] = {};         // FEED A-C, 0..1
    FxUnit master_fx_[kMasterFx];
    // FX11: the group buses. group_of_ is what was set; grp_prev_ the group each track went to the last
    // block it was added (a change cross-fades).
    FxUnit group_fx_[kGroups][2];
    float group_l_[kGroups][kMaxFrames] = {};
    float group_r_[kGroups][kMaxFrames] = {};
    float group_target_[kGroups] = {1.0f, 1.0f, 1.0f, 1.0f};
    float group_now_[kGroups] = {1.0f, 1.0f, 1.0f, 1.0f};
    uint8_t group_of_[kTracks] = {};
    uint8_t grp_prev_[kTracks] = {};
    bool group_done_[kGroups] = {};   // group_process ran this group's inserts for this block
    bool group_any_ = false, group_prev_any_ = false, group_run_ = false;
    void groups_bus(int frames);
    void heal_groups();
    bool fx_held_ = false;
    template <typename F> void each_fx(F f) {
        for (auto &t : inserts_)
            for (auto &u : t) f(u);
        for (auto &g : group_fx_)
            for (auto &u : g) f(u);
        for (auto &u : returns_) f(u);
        for (auto &u : master_fx_) f(u);
    }
    float wet_l_[kMaxFrames] = {};
    float wet_r_[kMaxFrames] = {};
    float duck_curve_[kMaxFrames] = {};
    float reverb_duck_ = 0.0f;   // SendSettings::reverb_duck, clamped
    float push_ = 1.0f;          // MasterSettings::push, clamped
    // RDR RLP: the return's rumble stage. Off (drive 1, no low-pass), the return adds as before.
    bool return_shaped_ = false;
    float return_drive_ = 1.0f, return_makeup_ = 1.0f;
    bool return_lp_on_ = false;
    enaga::dsp::Svf return_lp_a_{}, return_lp_b_{};
    enaga::dsp::SvfCoefficients return_lp_coefficients_{};
    // The drum bus.
    void drum_bus(int frames);
    void delay_process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float mix);
    float inv_frames_for(int frames);   // 1 / frames, cached in inv_frames_
    float throw_ = 0.0f;
    // KERN: the throw and the delay feedback glide (review AU-2): a step in either is recorded by
    // the delay and clicks again in every echo. throw_now_ ramps within the block.
    float throw_now_ = 0.0f;
    float delay_fb_ = 0.0f, delay_fb_now_ = 0.0f, delay_seconds_ = 0.25f, delay_tone_ = 1.0f;
    bool delay_ping_pong_ = false;
    uint64_t drum_tracks_ = 0;   // KERN: a bit per track, 64 tracks
    float boom_hz_ = 55.0f, boom_hz_made_ = 0.0f;
    bool drum_on_ = false, drum_drive_on_ = false, drum_boom_on_ = false, drum_glue_on_ = false;
    float drum_drive_pos_ = 1.0f, drum_drive_neg_ = 1.0f, drum_makeup_ = 1.0f;
    float drum_dc_l_[4] = {}, drum_dc_r_[4] = {};   // kmach_chain_drive's state
    float drum_boom_ = 0.0f;
    enaga::dsp::Svf drum_boom_svf_{};
    enaga::dsp::SvfCoefficients drum_boom_coefficients_{};
    enaga::dsp::Svf drum_hp_l_{}, drum_hp_r_{};
    enaga::dsp::SvfCoefficients drum_hp_coefficients_{};
    float drum_glue_slope_ = 0.0f, drum_glue_gain_ = 1.0f, drum_gain_ = 1.0f;
    float drum_glue_attack_ = 0.5f, drum_glue_release_ = 0.05f;
    bool drum_low_on_ = false;
    float drum_low_amount_ = 0.0f, drum_low_gain_ = 1.0f;
    float drum_low_rise_ = 0.05f, drum_low_fall_ = 0.5f, drum_low_detect_ = 0.04f;
    float drum_low_env_ = 0.0f;   // the band's smoothed mean square
    float drum_low_state_[2] = {0.0f, 0.0f};
    enaga::dsp::SvfCoefficients drum_low_coefficients_{};
    float drum_low_[kMaxFrames] = {};
    // KERN: each track's share of the drum bus, gliding (review AU-3). A track that changes between
    // a melodic and a drum machine moved its sounding tail (and its chain's ringing) between the
    // mix and the drum bus (high-pass, drive, glue) in one block: +37 dB on a held bass. While a
    // share moves, the track's block is split between the two (accumulate_track).
    float route_now_[kTracks] = {};
    uint64_t routed_ = 0, routed_prev_ = 0;   // tracks added this block, and the block before
    float drum_l_[kMaxFrames] = {};
    float drum_r_[kMaxFrames] = {};
    // CLP and MNO.
    bool clip_on_ = false;
    float clip_drive_ = 1.0f, clip_inv_drive_ = 1.0f;
    float clip_prev_[2] = {0.0f, 0.0f};
    // WRM (KERN) and the master's subsonic filter (KERN: a 12 dB high-pass at kSubsonicHz,
    // always on, before the detector: the kick's pitch-drop tail and a VA pulse's offset carry
    // energy under 20 Hz that only eats the limiter's headroom).
    bool warm_on_ = false;
    float warm_drive_ = 1.0f, warm_bias_ = 0.0f, warm_out_ = 1.0f, warm_dc_r_ = 0.999f;
    // KERN: where the stage runs now (gliding to the three above, by kWarmGlide a block, ramped
    // inside the block) and how far in it is faded (0 bypassed ... 1 in, kWarmFadeStep a block):
    // a step of the curve, or the blocker switched in or out under a loud bass, clicked.
    float warm_wet_ = 0.0f;
    float warm_drive_now_ = 1.0f, warm_bias_now_ = 0.0f, warm_out_now_ = 1.0f;
    // And the master's static gain (compressor make-up, LVL, PSH) gliding the same way.
    float static_gain_ = 1.0f;
    float warm_state_[6] = {};   // per channel: the last input, the blocker's last in and out
    enaga::dsp::SvfCoefficients subsonic_coefficients_{};
    enaga::dsp::Svf subsonic_l_{}, subsonic_r_{};
    bool mono_low_on_ = false;
    enaga::dsp::SvfCoefficients mono_low_coefficients_{};
    float mono_low_state_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float scratch_[kMaxFrames] = {};
    float scratch_r_[kMaxFrames] = {};
    // The panic (panic() above).
    enum class Panic : uint8_t { off, fading, clearing };
    void panic_fade(int frames);     // the returns against panic_dry_*, by panic_gain_
    void panic_master(int frames);   // the master's output: down by panic_gain_, or back up
    void panic_bottom();             // the fade's end: state reset, the lines listed
    void panic_clear_step();         // one block's share of the lines; the state at the end
    Panic panic_ = Panic::off;
    int panic_frames_ = 0;           // frames of the fade done
    int master_in_ = kPanicFadeFrames;   // frames of the master's fade back in done
    // Which sends have run since their lines were last cleared: only those are cleared.
    static constexpr uint8_t kDirtyDelay = 1, kDirtyReverb = 2, kDirtyChorus = 4, kDirtyLong = 8,
                             kDirtyHall = 16;
    uint8_t dirty_ = 0;
    static constexpr int kPanicSpans = 24 + 16 * FxPool::kEngines;   // the sends', then the slots' engines
    RingSpan panic_span_[kPanicSpans] = {};
    int panic_spans_ = 0, panic_at_ = 0;
    std::size_t panic_off_ = 0;      // floats of panic_span_[panic_at_] done
    uint32_t panic_peak_bytes_ = 0, panic_bytes_ = 0;
    float panic_dry_l_[kMaxFrames] = {};
    float panic_dry_r_[kMaxFrames] = {};
    float panic_gain_[kMaxFrames] = {};
    // AU-1b: diagnosing this block, what was reset, and a chain's output set aside to check it.
    bool bad_ = false;
    int resets_ = 0;
    char reset_what_[24] = {};
    float diag_[6][kMaxFrames] = {};
    float *stems_ = nullptr, *pre_l_ = nullptr, *pre_r_ = nullptr;   // set_export_taps
    // LV29: the tracks' fade (set_tracks_fade); a track's output goes through diag_ while it runs.
    bool fade_on_ = false;
    float fade_from_ = 1.0f, fade_to_ = 1.0f;
    // LV38: each track's gain at the mix, where it is and where it goes this block (set_track_gain).
    float track_gain_[kTracks] = {};
    float track_gain_now_[kTracks] = {};
    // AU9 / LV22: the cue bus (set_cue_tracks), planar L and R.
    uint64_t cue_tracks_ = 0;
    float cue_l_[kMaxFrames] = {};
    float cue_r_[kMaxFrames] = {};
};

}  // namespace kern::mach
