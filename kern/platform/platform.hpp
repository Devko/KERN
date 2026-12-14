// KERN: the thin platform layer (02 §2). Engine, surface and personality code see only these
// interfaces; each has a Force backend and a desktop backend. Paths still unverified on the Force
// (surface input A07, GPU A59, touch A31) live behind them, so a failed spike changes a backend only.
//
// Owner: platform agent (audio, shm, system); surface agent (SurfacePort and MidiOutPort backends).
#pragma once
#include <atomic>
#include <cstdint>

namespace kern {

// Called once per 64-frame engine block (ADR-0005) on the backend's real-time thread.
// Buffers are interleaved float, -1..1. `in` may be null when there is no input.
using AudioCallback = void (*)(void* user, float* out, int out_channels, const float* in,
                               int in_channels, int frames);

struct AudioConfig {
    int rate = 44100;          // ADA2 accepts only 44.1 kHz [V:S13]
    int block = 64;            // engine block, frames
    int period = 128;          // ALSA period, frames; 64 or 128 decided in M2 [A04]
    int periods = 3;
    int out_channels = 2;      // Force: 4 (main + mix outs); desktop: 2
    // Inputs asked for (RESAMPLE's INPUT, SM2): 0 none, 2 inputs 1/2. What was granted comes back
    // in config(); 0 when there is no input. KERN_AUDIO_INPUT=0 refuses it, =1 asks the desktop
    // backend for it (the Force opens it unless told 0; the desktop only when told 1).
    int in_channels = 0;
};

class AudioDevice {
public:
    virtual ~AudioDevice() = default;
    virtual bool open(const AudioConfig& cfg) = 0;     // false: log why, engine runs silent (02 §11)
    virtual bool start(AudioCallback cb, void* user) = 0;
    virtual void stop() = 0;
    virtual const AudioConfig& config() const = 0;     // what was granted
    virtual uint32_t xruns() const = 0;
    virtual const char* name() const = 0;
};
AudioDevice* make_audio_device();   // the backend this build was made for

// Raw MIDI byte streams to and from the surface MCU's three ports (Public, Private, MIDI Port).
// Non-blocking. The Force protocol (surface/force_protocol.*) sits on top and is shared by both
// backends.
class SurfacePort {
public:
    virtual ~SurfacePort() = default;
    virtual bool open() = 0;
    virtual void close() {}                                    // after an error; open() may follow
    virtual int read(int port, uint8_t* buf, int max) = 0;    // bytes read, 0 if none, <0 error
    virtual int write(int port, const uint8_t* buf, int n) = 0;
    virtual int poll_fd() const { return -1; }                // for poll(); -1: caller sleeps 1 ms
    virtual const char* name() const = 0;
};
SurfacePort* make_surface_port();

// MIDI out (and in, SM14) to devices other than the panel: class-compliant USB MIDI devices on the Force's USB
// host ports, which appear as ALSA rawmidi devices /dev/snd/midiC<card>D<dev> on cards other than
// the panel's (untested on the Force). Up to kSlots devices at once, one in each slot. The surface
// thread owns it; nothing here blocks. The caller keeps whatever a write did not take
// (surface/midi_out_queue.hpp).
class MidiOutPort {
public:
    static constexpr int kSlots = 4;
    virtual ~MidiOutPort() = default;
    // Opens devices that appeared and closes those that went away. The caller runs it every 2 s.
    virtual void scan() = 0;
    // 0: the slot is empty. Otherwise a number that changes each time the slot opens a device, so
    // the caller knows its queue for the slot belongs to a device that is gone.
    virtual uint32_t serial(int slot) const = 0;
    virtual int write(int slot, const uint8_t* buf, int n) = 0;   // bytes taken, 0 if none now, <0 error
    // MIDI in (SM14): the bytes a device sent, 0 if none now, <0 error (then close(slot)). A device
    // that has no input port, or a backend with no input, reads 0.
    virtual int read(int /*slot*/, uint8_t* /*buf*/, int /*max*/) { return 0; }
    virtual void close(int slot) = 0;                              // after an error; a later scan may reopen
    virtual const char* name(int slot) const = 0;
};
MidiOutPort* make_usb_midi_out();

// USB storage (BACKLOG SM16, docs/concept/38-usb-and-connections.md §2). A stick or drive on a USB host
// port is mounted read-only below <data_dir>/Samples/USB/<name>, so the sample browser sees it; unmounted
// when it is pulled and at stop. Force: a thread of its own polls every 2 s (platform/posix/usb_volumes.hpp).
// Desktop: with KERN_USB_SIM=<folder> that folder shows up as Samples/USB/SIM, otherwise nothing.
// usb_storage_stop() unmounts everything (the starter cannot unmount the card with a mount on it).
bool usb_storage_start(const char* data_dir);
void usb_storage_stop();
// Copies the file `src` to <volume>/KERN/<rel> on the mounted volume `name` (read-write only for the copy).
// Blocking; call from the storage thread. 0 ok, else a UsbVolumes::Export code; -1 where there is no USB
// storage (desktop). Nothing calls it yet: the command and the screen are SM16's next step.
int usb_storage_export(const char* name, const char* src, const char* rel);

// Real-time setup (02 §4). Every call is optional, logs what it did, and never fails the program.
namespace sys {
void set_thread_realtime(const char* name, int fifo_priority, int core);   // core -1: any
// EXPORT (SM26): a worker that must never get in the audio thread's way: ordinary scheduling at
// nice 15, the Force off the audio core (3). Names the thread.
void set_thread_background(const char* name);
void lock_memory();                                                       // mlockall on the Force
void set_flush_denormals();
uint64_t now_ns();                                                        // CLOCK_MONOTONIC
// "Switch to Akai MPC" (ADR-0007): stops KERN through `systemctl --no-block stop kern`, started
// detached; the engine autosaves, and the starter's unit then runs /data/kern/kern-exit.sh, which
// starts MPC. Available: that script is there.
bool mpc_switch_available();
bool switch_to_mpc();
// kern-engine only. Force: watches every input device with KEY_POWER; a 1.5 s hold sets `poweroff`, then
// `quit` (main exits with status 10 after the autosave, kern-launch powers off). Desktop: nothing.
void watch_power_key(std::atomic<bool>& quit, std::atomic<bool>& poweroff);
// SETTINGS' BRIGHTNESS (docs/concept/23-settings.md): the touchscreen's backlight in percent, 10-100.
// Force: /sys/class/backlight/*/brightness, scaled to its max_brightness (a sysfs file: nothing
// reaches the eMMC). Desktop: nothing. False when there is no backlight to set.
bool set_backlight(int percent);
// The audio DMA's interrupts (docs/concept/02 "Interrupt threads", A30): on a KERN boot they land on
// core 0, under kern-surface's FIFO 70, so a busy panel can delay the period interrupt and the DMA
// plays stale samples without ALSA ever reporting an xrun (clicks only while sound plays, 2026-12-13).
// Force: moves every IRQ whose /proc/interrupts line names the I2S DMA controller to `core` and raises
// its threads to SCHED_FIFO `fifo_priority`, logging each step; restore_audio_irqs() puts back what
// was there. Runtime only, /proc and sched_setscheduler: nothing persists past a power cycle.
// KERN_AUDIO_IRQS=0 skips it. Desktop: nothing.
void tune_audio_irqs(int core, int fifo_priority);
void restore_audio_irqs();
}

// Shared memory: the engine creates, the UI attaches. Returns nullptr on failure.
struct ShmLayout;
ShmLayout* shm_create();
ShmLayout* shm_attach(int timeout_ms);
// D7: the last EngineView a crashed engine published, read from the segment it left behind (a
// clean exit removes it). False when there is none, its layout differs, or its engine still runs.
// Call before shm_create(), which replaces the segment.
struct EngineView;
bool shm_read_previous(EngineView& out);
struct VmidiLayout;
VmidiLayout* vmidi_create_or_attach();   // desktop only

}  // namespace kern
