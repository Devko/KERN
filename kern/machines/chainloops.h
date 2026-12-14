/* The insert chain's hand-written per-sample loops, as plain C for TI's cl6x (chainloops.ti.c).
 *
 * chain.cpp's own cost comment names exactly these three -- drive, lo-fi and the duck -- as the
 * loops CLAUDE.md's *.ti.c rule bites on: everything else in the chain is already an Enaga block
 * function (Svf::process, Svf::cascade, enaga_ramp_stereo_add, enaga_mix), which cl6x builds as
 * part of Enaga's own DSP library. Eight chains run every block, so these are eight passes each.
 *
 * Each function is the body of what was a loop in chain.cpp, moved with its arithmetic
 * untouched, through the same inline enaga math. State that carries between blocks (the lo-fi
 * sample-and-hold) arrives by pointer. Nothing branches, nothing divides, nothing allocates. */
#ifndef KMACH_CHAINLOOPS_H
#define KMACH_CHAINLOOPS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Drive, in place: an asymmetric soft clip, `negative` driving the negative half less than
 * `positive` drives the positive one, which is where the even harmonics come from -- and then a
 * DC blocker, because an asymmetric clip also shifts the wave off zero: by up to 7% of full
 * scale at middle settings on a sustained note. KERN (2026-12-12): the clip is antiderivative
 * anti-aliased, then `out_gain` takes the level back down and a one-pole low-pass (`lp`, its
 * coefficient) rounds the top. `state` is four floats: the blocker's last input and output, the
 * clip's last input, the low-pass; `pole` is the blocker's coefficient (chain.cpp, kDcPole). */
void kmach_chain_drive(float *mono, int n, float positive, float negative, float pole, float *state,
                       float out_gain, float lp);
/* The same while DRV moves (KERN): positive, negative, out_gain and lp each step by their d_
 * every sample from the value given (two reciprocals a sample more, only while it moves). */
void kmach_chain_drive_ramp(float *mono, int n, float positive, float d_positive, float negative,
                             float d_negative, float pole, float *state, float out_gain,
                             float d_out_gain, float lp, float d_lp);

/* Lo-fi, in place: the sample-and-hold whose clock is a 32-bit phase wrap, then the bit crush,
 * in one pass. `levels` is the number of quantisation steps and `step` its reciprocal (both
 * control rate, so the loop does not divide); `ceiling` bounds the held sample before it goes
 * through an int. *phase and *hold carry on from the last block. */
void kmach_chain_lofi(float *mono, int n, uint32_t increment, float levels, float step,
                       float ceiling, uint32_t *phase, float *hold);

/* The sidechain duck, in place: the mixer's one curve for the whole block, at this track's
 * depth. One multiply-add a sample, which is the point of the mixer rendering the envelope once
 * for all eight tracks. */
void kmach_chain_duck(float *mono, const float *duck, int n, float depth);

/* A choke group's fade (Engine::choke_group), in place over a track's block from where the
 * choke lands: `gain` steps down by `step` BEFORE each sample and stops at 0, so the voices it
 * cut go quiet over 1 / step frames instead of clicking. Returns the gain the next block starts
 * from; 0 means the fade is over. Runs only while a choke is fading. */
float kmach_choke_fade(float *mono, int n, float gain, float step);

/* A stereo track's pan and level (WID, core/width.hpp): enaga_ramp_stereo_add for a PAIR in --
 * `left` into `out_l` at the left gain, `right` into `out_r` at the right -- the gains ramping by
 * their steps before each sample, as Enaga's does. *gain_l and *gain_r carry on. */
void kmach_ramp_pair_add(const float *left, const float *right, float *out_l, float *out_r, int n,
                          float *gain_l, float *gain_r, float step_l, float step_r);

/* A mono track's pan and level with WIDTH (InsertChain::process): `mono` x and `side` s, the
 * delayed highs, into out_l += gain_l (x + w s) and out_r += gain_r (x - w s). All three gains
 * ramp by their steps before each sample; *gain_l, *gain_r and *width carry on. At the middle
 * L + R is exactly the track without the side. */
void kmach_ramp_width_add(const float *mono, const float *side, float *out_l, float *out_r, int n,
                           float *gain_l, float *gain_r, float *width, float step_l, float step_r,
                           float step_w);

/* SLAP's time, a frame at a time: `current` glides towards `target` by `rate` of the gap each
 * frame (a one-pole, so a change bends like tape), and each frame's delay goes into `delay` for
 * DelayLine::read_linear. *current carries on. */
void kmach_slap_glide(float *delay, int n, float *current, float target, float rate);

/* SLAP's mix, in place: `mono` += gain * echo, and `taps` becomes what the line takes next,
 * mono (as it was) + feedback * echo. The gain ramps by `step` before each frame. */
void kmach_slap_mix(float *mono, float *taps, int n, float feedback, float *gain, float step);

/* The pair's middle, in place into `left`: (left + right) / 2. What a stereo track sends and
 * what a bounce of it records: for a voice in the middle, exactly the mono track's block. */
void kmach_pair_mid(float *left, const float *right, int n);

#ifdef __cplusplus
}
#endif

#endif
