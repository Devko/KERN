// SPECTRAL. A 512-point STFT at 75% overlap. Analyse on one block,
// resynthesise on the next. The oscillator for each bin advances by the
// measured phase difference even after the modulator falls silent.
#include <new>
#include "fxdsp.hpp"
#include "fft.hpp"

#include <algorithm>
#include <cmath>

namespace kern::mach {
namespace {
namespace ed = enaga::dsp;

class Spectral final : public FxEngine {
    static constexpr int N = 512, H = N / 4, B = N / 2;
    static constexpr float tau = 6.28318530718f;
    float rate_ = 44100;
    uint16_t rev_[N]{};
    float win_[N]{}, cosine_[B]{}, sine_[B]{}, inverse_[B]{};
    float re_[N]{}, im_[N]{};
    // One span for both overlap buffers, the history and the oscillators.
    fxdsp::Arena arena_;
    float *in_, *left_, *right_, *mag_, *last_re_, *last_im_, *phase_re_, *phase_im_, *rot_re_, *rot_im_;
    int pos_ = 0, tail_ = 1;
    float blur_ = 0, smear_ = 0, dark_ = 0, width_ = 1;
    bool freeze_ = false, captured_ = false;
    ed::Random rng_{913};

    void analyse() {
        if (freeze_ && captured_) return;
        for (int i = 0; i < N; ++i) {
            re_[i] = win_[i] * in_[(pos_ + i) & (N - 1)];
            im_[i] = 0;
        }
        fft<N>(re_, im_, rev_, cosine_, sine_);
        for (int k = 1; k < B; ++k) {
            const float a = re_[k], b = im_[k];
            const float m = std::sqrt(a * a + b * b);
            // Fast attack and exponential persistence. Never estimate a
            // new pitch from silence. At the first frame use bin centre.
            if (m > 1e-5f && m >= 0.1f * mag_[k]) {
                const float x = a / m, y = b / m;
                if (last_re_[k] == 0 && last_im_[k] == 0) {
                    constexpr float quarter[] = {1, 0, -1, 0};
                    rot_re_[k] = quarter[k & 3];
                    rot_im_[k] = quarter[(k + 3) & 3];
                } else {
                    rot_re_[k] = x * last_re_[k] + y * last_im_[k];
                    rot_im_[k] = y * last_re_[k] - x * last_im_[k];
                }
                // Follow the incident phase on attack, with one hop of
                // rotation subtracted (synthesis advances before writing).
                phase_re_[k] = x * rot_re_[k] + y * rot_im_[k];
                phase_im_[k] = y * rot_re_[k] - x * rot_im_[k];
                last_re_[k] = x;
                last_im_[k] = y;
            }
            mag_[k] = std::max(m, mag_[k] * blur_);
        }
        // A preset loaded frozen can arm before any audio reaches it.
        captured_ = *std::max_element(mag_ + 1, mag_ + B) > 1e-4f;
    }
    void synthesise() {
        re_[0] = im_[0] = re_[B] = im_[B] = 0;
        for (int k = 1; k < B; ++k) {
            const float x = phase_re_[k], y = phase_im_[k];
            float a = x * rot_re_[k] - y * rot_im_[k];
            float b = y * rot_re_[k] + x * rot_im_[k];
            // Diffuse the phases and bleed power into adjacent bins.
            const float jitter = smear_ * rng_.bipolar() * 0.75f;
            const float norm = 1 / std::sqrt(std::max(1e-12f, (a*a + b*b) * (1 + jitter*jitter)));
            phase_re_[k] = (a - jitter * b) * norm;
            phase_im_[k] = (b + jitter * a) * norm;
            const float neighbours = 0.5f * (mag_[k-1] + mag_[std::min(B-1, k+1)]);
            const float amp = (mag_[k] + smear_ * (neighbours - mag_[k])) / (1 + dark_ * k);
            a = amp * phase_re_[k];
            b = amp * phase_im_[k];
            // Pack two Hermitian spectra as L + iR. Mid stays fixed as
            // independent high-bin phase offsets open the stereo image.
            const float side = width_ * 0.43f * sine_[(k * 73) & (B-1)] * ((k & 1) ? 1 : -1);
            const float lr = a - side*b, li = b + side*a;
            const float rr = a + side*b, ri = b - side*a;
            re_[k] = lr - ri;
            im_[k] = li + rr;
            re_[N-k] = lr + ri;
            im_[N-k] = -li + rr;
        }
        fft<N>(re_, im_, rev_, cosine_, inverse_);
        for (int j = 0; j < N; ++j) {
            const int i = (pos_ + j) & (N - 1);
            const float w = win_[j] * (2.0f / (3 * N));   // sum of four squared Hann windows = 3/2
            left_[i] += re_[j] * w;
            right_[i] += im_[j] * w;
        }
    }

public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(3 * N + 7 * B)) return false;
        in_ = arena_.take(N);
        left_ = arena_.take(N);
        right_ = arena_.take(N);
        mag_ = arena_.take(B);
        last_re_ = arena_.take(B);
        last_im_ = arena_.take(B);
        phase_re_ = arena_.take(B);
        phase_im_ = arena_.take(B);
        rot_re_ = arena_.take(B);
        rot_im_ = arena_.take(B);
        for (int i = 0; i < N; ++i) {
            win_[i] = 0.5f - 0.5f * std::cos(tau * i / N);
            if (i < B) {
                cosine_[i] = std::cos(tau * i / N);
                inverse_[i] = std::sin(tau * i / N);
                sine_[i] = -inverse_[i];
            }
            unsigned r = 0;
            for (int bit = 1; bit < N; bit <<= 1) r = (r << 1) | ((i & bit) != 0);
            rev_[i] = uint16_t(r);
        }
        clear();
        return true;
    }
    void set(const uint8_t *bytes, float beat, bool) override {
        const auto param = [&](int i) { return fx_param_value(fx_desc(type).field[i], bytes[i], beat); };
        const float decay = 0.015f + 3 * param(0) * param(0);
        blur_ = std::exp(-H / (rate_ * decay));
        smear_ = param(1);
        dark_ = 0.14f * param(2) * param(2);
        width_ = param(3);
        freeze_ = param(4) > 0;
        tail_ = int((7 * rate_ * decay + 2 * N) / KERN_BLOCK_FRAMES) + 1;
    }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            ol[i] += level * left_[pos_];
            orr[i] += level * right_[pos_];
            left_[pos_] = right_[pos_] = 0;
            in_[pos_] = freeze_ && captured_ ? 0 : (l[i] + r[i]) * 0.5f;
            pos_ = (pos_ + 1) & (N - 1);
            if (pos_ % H == 0) analyse();
            if (pos_ % H == H / 2) synthesise();
        }
    }
    bool holds() const override { return freeze_ && captured_; }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    bool finite() const override { return arena_.finite(); }
    void reset_state() override {
        pos_ = 0;
        captured_ = false;
        rng_ = ed::Random{913};
    }
    void clear() override { arena_.zero(); reset_state(); }
};

}  // namespace

FxEngine *make_spectral_fx() { return new (std::nothrow) Spectral; }
}  // namespace kern::mach
