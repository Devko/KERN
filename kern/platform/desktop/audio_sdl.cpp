// KERN platform, desktop: AudioDevice on SDL3 audio, stereo float.
//
// SDL asks for "additional_amount" bytes of arbitrary size; the engine renders fixed 64-frame blocks
// (ADR-0005). The callback renders whole blocks until the request is covered and pushes them into
// the SDL stream, whose queue holds the remainder (< one block) for the next request. Timing on the
// desktop is for development only (05 §3, A48).
//
// Input (RESAMPLE's INPUT, SM2): only with KERN_AUDIO_INPUT=1 (a PC's microphone is not opened
// unasked), the default recording device as a second SDL stream, stereo float; each block takes
// what it has queued (short: silence), and a queue past 8 blocks is dropped to keep it close.
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include "platform/platform.hpp"
#include "platform/posix/audio_null.hpp"
#include "platform/posix/plog.hpp"

namespace kern {
namespace {

using plat::plog;

class SdlAudio final : public AudioDevice {
public:
    ~SdlAudio() override {
        stop();
        if (stream_) SDL_DestroyAudioStream(stream_);
        if (rec_) SDL_DestroyAudioStream(rec_);
        if (inited_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    bool open(const AudioConfig& cfg) override {
        cfg_ = cfg;
        if (cfg_.block <= 0 || cfg_.block > kMaxBlock) cfg_.block = 64;
        if (cfg_.out_channels <= 0 || cfg_.out_channels > kMaxChannels) cfg_.out_channels = 2;
        const char* in_env = SDL_getenv("KERN_AUDIO_INPUT");
        const bool want_in = cfg_.in_channels > 0 && in_env && in_env[0] == '1';
        cfg_.in_channels = 0;
        // Device buffer request: the configured period (SDL treats it as a hint).
        char frames[16];
        std::snprintf(frames, sizeof frames, "%d", cfg_.period > 0 ? cfg_.period : 128);
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames);
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            plog("audio: SDL audio init failed: %s", SDL_GetError());
            return false;
        }
        inited_ = true;
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_F32;
        spec.channels = cfg_.out_channels;
        spec.freq = cfg_.rate;
        stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &SdlAudio::feed, this);
        if (!stream_) {
            plog("audio: SDL could not open the default playback device: %s", SDL_GetError());
            return false;
        }
        SDL_AudioSpec dev{};
        int dev_frames = 0;
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream_), &dev, &dev_frames);
        std::snprintf(name_, sizeof name_, "sdl3:%s", SDL_GetCurrentAudioDriver());
        plog("audio: %s, engine %d Hz %d ch block %d; device %d Hz %d ch, %d frames", name_, cfg_.rate,
             cfg_.out_channels, cfg_.block, dev.freq, dev.channels, dev_frames);
        if (want_in) {
            SDL_AudioSpec in{};
            in.format = SDL_AUDIO_F32;
            in.channels = kInChannels;
            in.freq = cfg_.rate;
            rec_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &in, nullptr, nullptr);
            if (rec_) {
                cfg_.in_channels = kInChannels;
                plog("audio: input: the default recording device, %d ch", kInChannels);
            } else {
                plog("audio: no input: %s", SDL_GetError());
            }
        }
        return true;
    }

    bool start(AudioCallback cb, void* user) override {
        if (!stream_) return false;
        cb_ = cb;
        user_ = user;
        running_.store(true, std::memory_order_release);
        if (rec_) SDL_ResumeAudioStreamDevice(rec_);
        return SDL_ResumeAudioStreamDevice(stream_);
    }

    void stop() override {
        if (stream_ && running_.exchange(false)) {
            SDL_PauseAudioStreamDevice(stream_);
            if (rec_) SDL_PauseAudioStreamDevice(rec_);
            // The callback runs under the stream's lock; taking it once guarantees it has returned.
            SDL_LockAudioStream(stream_);
            SDL_UnlockAudioStream(stream_);
        }
    }

    const AudioConfig& config() const override { return cfg_; }
    uint32_t xruns() const override { return 0; }   // SDL does not report underruns
    const char* name() const override { return name_; }

private:
    static constexpr int kMaxBlock = 1024;
    static constexpr int kMaxChannels = 8;
    static constexpr int kInChannels = 2;

    static void SDLCALL feed(void* self, SDL_AudioStream* s, int additional, int) {
        static_cast<SdlAudio*>(self)->fill(s, additional);
    }

    void fill(SDL_AudioStream* s, int additional) {
        if (!first_done_) {
            first_done_ = true;
            sys::set_flush_denormals();
        }
        const int frame_bytes = cfg_.out_channels * static_cast<int>(sizeof(float));
        const int block_bytes = cfg_.block * frame_bytes;
        if (!running_.load(std::memory_order_acquire)) return;
        const int in_bytes = cfg_.block * kInChannels * static_cast<int>(sizeof(float));
        for (int done = 0; done < additional; done += block_bytes) {
            const float* in = nullptr;
            if (rec_) {
                int have = SDL_GetAudioStreamAvailable(rec_);
                while (have > 8 * in_bytes && SDL_GetAudioStreamData(rec_, inbuf_, in_bytes) > 0) have -= in_bytes;
                const int got = have >= in_bytes ? SDL_GetAudioStreamData(rec_, inbuf_, in_bytes) : 0;
                if (got < in_bytes) {
                    const int from = got > 0 ? got / static_cast<int>(sizeof(float)) : 0;
                    for (int i = from; i < cfg_.block * kInChannels; i++) inbuf_[i] = 0.0f;
                }
                in = inbuf_;
            }
            cb_(user_, buf_, cfg_.out_channels, in, in ? kInChannels : 0, cfg_.block);
            SDL_PutAudioStreamData(s, buf_, block_bytes);
        }
    }

    AudioConfig cfg_{};
    SDL_AudioStream* stream_ = nullptr;
    SDL_AudioStream* rec_ = nullptr;   // the input, KERN_AUDIO_INPUT=1 only
    bool inited_ = false;
    bool first_done_ = false;
    AudioCallback cb_ = nullptr;
    void* user_ = nullptr;
    std::atomic<bool> running_{false};
    char name_[64] = "sdl3";
    float buf_[kMaxBlock * kMaxChannels]{};
    float inbuf_[kMaxBlock * kInChannels]{};
};

}  // namespace

AudioDevice* make_audio_device() { return plat::with_null_fallback(new SdlAudio()); }

}  // namespace kern
