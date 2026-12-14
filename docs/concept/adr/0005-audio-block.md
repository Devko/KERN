# ADR-0005: 64-frame engine block; ALSA period from measurements

- Status: Accepted (2026-12-12, decided by the project owner). The ALSA period and buffer count stay open
  until M2's soak; the round trips are measured [V:S23].

## Context

STRATA's DSP and timing were built around 64-frame blocks at 48 kHz [V:S6 abi.h:31-32]: control rate,
modulation smoothing and step scheduling assume it. MPC on the Force renders 128-frame blocks at 44.1 kHz
[V:S7 DrumForce/docs/PROBE.md:157], and 128 frames is also its ALSA period, with 2 periods per buffer for capture
and 3 for playback [V:S12 "ALSA"]. The device accepts no other rate: 44.1 kHz is the only one, for playback
and capture [V:S13]. Which shorter periods the Force's audio device sustains without xruns is
unmeasured [A04].

## Decision

- The engine always renders **64-frame blocks**. Control-rate work (modulation, parameter smoothing, voice
  allocation) runs once per block.
- The **ALSA period** is 64 or 128 frames with 2-3 periods per buffer, chosen in M2 from xrun and latency
  measurements. With a 128-frame period the audio thread renders two engine blocks per period.
- **Sample rate**: 48 kHz if the device supports it, otherwise the device's rate. Every DSP module takes the
  rate as a parameter; nothing is compiled for one rate. ADA2 supports only 44.1 kHz [V:S13], so the engine
  runs at 44.1 kHz.
- **Target**: under 5 ms analog round trip; 8 ms is the ceiling for a release ([02 §5](../02-architecture.md#5-audio-io)).

## Consequences

- Timing granularity and control rate do not change with the buffer setting.
- A 64-frame block is 1.45 ms at 44.1 kHz: the fork-join between render workers happens about 690 times a second,
  so synchronization cost per block matters ([04 §6](../04-performance.md#6-spreading-work-across-four-cores)).
- Harvested STRATA modules keep their 64-frame assumptions; only the rate constant changes. STRATA's sample
  code hardcodes 48000 ([00](../00-current-state.md)); 48 kHz sample files are converted to 44.1 kHz when loaded.
- Measured at 44.1 kHz through a cable ([02 §5](../02-architecture.md#5-audio-io), [V:S23]): 3.83 ms round
  trip with 64 x 2, 5.28 ms with 64 x 3, 6.73 ms with 128 x 2 and 9.64 ms with 128 x 3; the converters add
  0.92-0.95 ms. 64 x 2 meets the 5 ms target and 128 x 2 the 8 ms ceiling; 128 x 3, MPC's setting, exceeds
  it. The choice between them waits for the hour-long soak under load [A04]. With 2 periods, the work between
  reading a period and writing its answer must finish in about 0.8 ms (55% of a 64-frame period) [V:S26];
  3 periods add one period of margin.

## Alternatives considered

- Engine block = ALSA period: simplest I/O, but control rate and timing move with the setting.
- 128-frame engine block: more headroom per callback, coarser modulation, about twice the latency.
