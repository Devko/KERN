/* The master bus's per-sample loops, as plain C for TI's cl6x (masterloops.ti.c).
 *
 * These four are the fixed per-block tax: they run whether one track sounds or eight (the
 * detector and the interleave on every block, the ramp whenever the glue compressor or the
 * output level is not at unity, the limiter whenever the block can reach the threshold), which
 * is why they are worth cl6x even though each is only a few flops a sample. Everything else on
 * the master -- the DJ filter's two cascades, the delay and the reverb -- is already an Enaga
 * block function and so already goes through cl6x in Enaga's own library.
 *
 * Each function is the body of what was a loop in buses.cpp, moved with its arithmetic
 * untouched: the ramp still steps before the first sample, and the limiter is still unity below
 * the threshold, so a quiet master stays bit-exact. Nothing branches or divides. */
#ifndef KMACH_MASTERLOOPS_H
#define KMACH_MASTERLOOPS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The block's peak across both channels: the glue compressor's detector and the limiter's skip
 * test, which is why it is one pass and not two. */
float kmach_master_peak(const float *left, const float *right, int n);

/* The compressor's gain and the output level as one ramped pass. `gain` steps by `step` BEFORE
 * each sample, as buses.cpp's loop did, so a block whose gain has not moved is still exact. */
void kmach_master_ramp(float *left, float *right, int n, float gain, float step);

/* The soft limiter: unity below `threshold`, the excess above it through enaga_soft_clip scaled
 * by `headroom` (with `inv_headroom` = 1 / headroom from the caller, so nothing divides), sign
 * put back. The ceiling is +-1 whatever comes in. */
void kmach_master_limit(float *left, float *right, int n, float threshold, float headroom,
                         float inv_headroom);

/* The master kill EQ (buses.hpp): two Linkwitz-Riley crossovers per channel, at `low_split` and
 * `high_split`, splitting each sample into LOW, MID and HIGH, LOW passed through the upper
 * crossover's all-pass so the three sum flat. Then
 *
 *     eq  = gain_low * LOW + gain_mid * MID + gain_high * HIGH
 *     out = in + wet * (eq - in)
 *
 * The three gains and `wet` step by their `*_step` BEFORE each sample, as kmach_master_ramp
 * does, so a block is a linear ramp from the last block's values to this one's. `state_l` and
 * `state_r` are KMACH_KILL_EQ_STATES floats each, zeroed for a stage starting from bypass.
 * Branch-free and division-free; 7 SVF steps a channel a sample. */
#define KMACH_KILL_EQ_STATES 14
void kmach_kill_eq(float *left, float *right, int n, float *state_l, float *state_r,
                    const float *low_split, const float *high_split, const float *gains,
                    const float *gain_steps, float wet, float wet_step);

/* The planes into audio()'s interleaved L R L R buffer, and silence in any frames past n. */
void kmach_interleave(float *out, const float *left, const float *right, int n, int frames);

/* dst[i] += src[i] * (1 - depth * duck[i]): a return ducked by the sidechain curve (0 open,
 * 1 fully down), as the reverb's RDK uses it (dsp/buses.cpp). */
void kmach_duck_mix(float *dst, const float *src, const float *duck, float depth, int n);

/* CLP, the master's soft clipper (buses.hpp), first-order antiderivative anti-aliased (ADAA):
 * u = drive * x through enaga_soft_clip's curve, f(u) = u - (4/27) u^3 up to |u| = 1.5 and +-1
 * beyond (unity slope at 0, flat at the ceiling), then times `inv_drive`, so a quiet signal
 * passes at unity and only the peaks are rounded off. ADAA replaces f(u[n]) with
 * (F(u[n]) - F(u[n-1])) / (u[n] - u[n-1]), F the antiderivative, which takes most of the
 * clipper's aliasing away for half a sample of delay; where u barely moves it falls back to f of
 * the midpoint. `prev` holds the last u of each channel (2 floats). Branch-free; the division is
 * enaga_reciprocal's estimate. */
/* WRM (KERN): u = drive * x + bias through enaga_soft_clip's curve f, minus f(bias), times `out`
 * (1 / (drive f'(bias)): unity small-signal gain), then a one-pole DC blocker
 * (y = v - v1 + r y1). Not anti-aliased: CLP's ADAA is a two-point mean, -2.5 dB at 10 kHz on
 * the whole mix, and at WRM's levels (u under ~0.7) the cubic's fold-back is 60 dB down
 * (QUALITY.md). `state` holds 6 floats; per channel [1] and [2] are the blocker's last input and
 * output ([0] is spare). */
void kmach_master_warmth(float *left, float *right, int n, float drive, float bias, float out,
                          float r, float *state);
/* The same while WRM moves (KERN): drive, bias and out each step by their d_ every sample from
 * the value given, so a turn of the knob is a ramp across the block rather than a step of the
 * curve (and of its offset, into the blocker) at its start. */
void kmach_master_warmth_ramp(float *left, float *right, int n, float drive, float d_drive,
                               float bias, float d_bias, float out, float d_out, float r,
                               float *state);

void kmach_master_clip(float *left, float *right, int n, float drive, float inv_drive,
                        float *prev);

/* Mono below a frequency (MNO): the side, (L - R) / 2, through two 12 dB SVF high-passes
 * (`c` is an enaga_svf_coefficients as a1 a2 a3 k), then L = mid + side and R = mid - side.
 * L + R is untouched; the side keeps what is above the corner and loses what is below it at
 * 24 dB an octave. `state` is the two stages' state (4 floats). */
void kmach_master_mono_low(float *left, float *right, int n, const float *c, float *state);

/* The reverb return's rumble stage (buses.hpp, RDR): mono = makeup * soft_clip(drive *
 * (left + right) / 2). The low-pass after it is a filterloops cascade. */
void kmach_return_drive(const float *left, const float *right, float *mono, int n, float drive,
                         float makeup);

/* OTT on the drum bus, its low band: low = a 12 dB SVF low-pass (`c` as a1 a2 a3 k, `state` 2
 * floats) of the middle, (left + right) / 2, written to `low`; the return is the band's energy
 * (sum of squares) over the block, the detector. */
float kmach_low_band(const float *left, const float *right, float *low, int n, const float *c,
                      float *state);

/* And the lift: left += (gain - 1) * low, right the same, `gain` stepping by `step` BEFORE each
 * sample, as kmach_master_ramp does. */
void kmach_low_lift(float *left, float *right, const float *low, int n, float gain, float step);

#ifdef __cplusplus
}
#endif

#endif
