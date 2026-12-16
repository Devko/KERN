// KERN: the INPUT LOOPER (BACKLOG SM19, docs/concept/31-input-looper.md): the audio input recorded
// into a loop, one layer at a time. The Force's looper does the same job [V:S14 p.199]; this is
// KERN's own, on the engine's own buffers.
//
// What it is: a first pass records inputs 1/2 (from a bar line, at once, or when the level comes);
// the pass ends and the loop plays. A press during the loop overdubs a new layer on top (a layer
// is a whole stereo buffer of the loop's length, so the loop's layers stay separate and an UNDO
// takes exactly the last one off); a press ends the layer. REDO brings the last undone layer back.
// A loop recorded from a bar line is on the bar grid: it follows the transport (silent while
// stopped, put back in time at every bar line), a loop recorded from NOW or LEVEL, or one a STOP
// cut short, runs free.
//
// This file is the DSP only. No Engine, no file, no allocation after init(): the pool is one
// block of floats, carved into layers when the first pass ends (a layer is the loop's length, so
// a short loop holds up to kMaxLayers layers and a long one fewer). The engine (input_looper_engine.cpp,
// Cmd::InLooper) owns the settings, the transport context and the export.
//
// Layers are not zeroed (a zeroing pass of a 35 s buffer would not fit a block): a layer knows
// which arc of the loop it holds, from the place it was punched in for as many frames as it was
// written, and reads silence outside it. Punching in and out ramps the input over kRamp frames;
// the loop's wrap is joined with the first pass's tail (kSeam frames recorded past its end), so
// neither makes a click.
#pragma once
#include <cstddef>
#include <cstdint>

namespace kern {

class InputLooper {
public:
    enum class State : uint8_t { Idle, Armed, Recording, Playing, Overdub };
    // What starts an armed pass.
    enum class Start : uint8_t { Bar, Now, Level };
    // What is heard of the input while looping.
    enum class Monitor : uint8_t { Off, Rec, Always };

    static constexpr int kMaxLayers = 8;
    static constexpr uint32_t kSeam = 256;    // 5.8 ms
    static constexpr uint32_t kRamp = 96;     // punch in / out, 2.2 ms
    static constexpr uint32_t kJump = 128;    // a resync's crossfade
    static constexpr uint32_t kLost = 480;    // a read further off than this at a bar line is moved
    static constexpr uint32_t kMinFrames = 2 * kSeam;   // a shorter first pass is dropped
    static constexpr float kStartLevel = 0.0158f;       // -36 dBFS, RESAMPLE's

    // What the engine knows about the clock in this block.
    struct Ctx {
        bool playing = false;      // the transport runs
        int bar_frame = -1;        // the frame a bar line falls on (>= 0), or -1
        int32_t bar = 0;           // its bar number (from PLAY's first bar = 0)
        float bar_frames = 0.0f;   // frames in a bar at the tempo now
        float bpm = 120.0f;
    };

    InputLooper() = default;
    ~InputLooper();
    InputLooper(const InputLooper&) = delete;
    InputLooper& operator=(const InputLooper&) = delete;

    // Allocates and touches `pool_frames` stereo frames. A loop can be at most half of it.
    bool init(uint32_t pool_frames, uint32_t rate);

    // --- the settings (any time; the rig's) ---
    void set_start(Start s) { start_ = s; }
    void set_bars(int bars) { want_bars_ = bars < 0 ? 0 : bars; }   // 0: free (ended by a press)
    void set_monitor(Monitor m) { monitor_ = m; monitor_paused_ = false; }
    void pause_monitor() { monitor_paused_ = true; }
    bool monitor_paused() const { return monitor_paused_; }
    bool monitoring() const;
    void set_level(float g) { level_ = g < 0.0f ? 0.0f : g; }
    void set_muted(bool m) { muted_ = m; }
    bool muted() const { return muted_; }

    // --- gestures (between blocks); false = refused, `why` says (a static text) ---
    // The one pad: idle arms a pass; armed cancels; recording ends it (on the grid: at the next
    // bar line, a second press now); playing punches a layer in; overdubbing punches it out.
    bool press(const char** why);
    bool undo();    // takes the last layer off (the one being recorded included)
    bool redo();    // puts the last undone layer back
    void clear();   // everything, the undone layers too
    // The panic: the layer ends, the loop is muted (it plays on silently in time).
    void panic();

    // --- the audio ---
    // One block: `in` is the interleaved input or null (silence). `raw` and `heard` (interleaved
    // stereo, 2 * frames each) are overwritten: raw is the loop's layers at unity (for the export),
    // heard is what goes to the mix: the loop at its level, and the input's monitor.
    void process(const float* in, int frames, const Ctx& c, float* raw, float* heard);
    // The frame of this block where the loop read its first frame (it wrapped, or was put back to
    // its start), or -1. Valid after process().
    int wrap_frame() const { return wrap_frame_; }
    bool dropped_short() const { return dropped_short_; }   // this block: the first pass was under kMinFrames

    // --- what the screen and the panel show ---
    State state() const { return state_; }
    bool has_loop() const { return top_ > 0 && (state_ == State::Playing || state_ == State::Overdub); }
    uint32_t length() const { return len_; }
    uint32_t position() const { return pos_; }
    int layers() const { return top_; }               // heard
    bool can_redo() const { return top_ < n_layers_; }
    bool grid() const { return grid_; }               // on the bar grid
    bool ends_at_bar() const { return end_pending_; }   // recording: a press asked for the end at the next bar line
    bool waiting() const { return grid_ && has_loop() && need_sync_; }   // for its bar line
    int bars() const { return bars_; }                // the grid loop's bars, else 0
    float bpm() const { return rec_bpm_; }            // the tempo it was recorded at
    uint32_t recorded() const { return rec_frames_; } // the first pass so far
    int max_layers() const { return max_layers_; }
    uint32_t capacity() const { return cap_; }        // the longest first pass, frames
    // 0 / 1 / 2: nothing heard, the loop, the input's monitor: for the peak meter, none here.
    bool initialised() const { return pool_ != nullptr; }

private:
    struct Layer {
        uint32_t start = 0;     // the loop frame it was punched in at
        uint32_t covered = 0;   // frames written, saturating at the loop's length
        uint32_t written = 0;   // frames written in all (past the loop's length it adds)
    };
    float* data(int k) { return pool_ + size_t(k) * len_ * 2u; }
    const float* data(int k) const { return pool_ + size_t(k) * len_ * 2u; }
    void read(uint32_t p, float& l, float& r) const;   // the layers at loop frame p, the seam joined
    void begin_record(const Ctx& c, int32_t bar);
    void finish_first(bool grid_ok);
    void end_layer_now();
    void punch_in();
    uint32_t want_pos(int32_t bar) const;

    float* pool_ = nullptr;
    uint32_t pool_frames_ = 0, cap_ = 0, rate_ = 44100;
    float tail_[kSeam * 2] = {};
    Layer layer_[kMaxLayers];
    float w_[kMaxLayers] = {};     // each layer's weight: ramps 0 / 1 on undo, redo, a new layer
    int cur_ = -1;                 // the layer being recorded (its ramp out runs after the punch out)
    bool trim_ = false;            // layers past top_ are dropped once they have faded out
    bool dropped_short_ = false;   // this block: a first pass too short was dropped
    int max_layers_ = 0;
    int n_layers_ = 0;     // layers that exist (the redo ones past top_)
    int top_ = 0;          // layers heard
    State state_ = State::Idle;

    // settings
    Start start_ = Start::Bar;
    Monitor monitor_ = Monitor::Off;
    bool monitor_paused_ = false;
    int want_bars_ = 0;
    float level_ = 1.0f;
    bool muted_ = false;

    // the first pass
    uint32_t rec_frames_ = 0;
    bool grid_rec_ = false;        // began on a bar line
    int32_t origin_ = 0;           // that bar
    int bars_seen_ = 0;
    int target_bars_ = 0;          // 0 free
    uint32_t target_frames_ = 0;   // non-grid, fixed length
    float rec_bpm_ = 0.0f;
    bool end_pending_ = false;     // a press asked to end at the next bar line
    bool finish_now_ = false;      // ... or now (taken at the next frame)

    // the loop
    uint32_t len_ = 0;
    uint32_t pos_ = 0;
    bool grid_ = false;
    int bars_ = 0;
    bool need_sync_ = false;       // waits for the bar line that is its start
    bool first_cycle_ = false;     // the tail is still being recorded
    bool was_playing_ = false;
    uint32_t jump_from_ = 0, jump_left_ = 0;
    float gain_ = 0.0f;            // smoothed level
    float rec_gain_ = 0.0f;        // the overdub's input ramp
    int wrap_frame_ = -1;
};

}  // namespace kern
