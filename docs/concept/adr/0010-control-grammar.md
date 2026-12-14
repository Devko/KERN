# ADR-0010: One control grammar; printed labels honoured; the screen is optional for performance

- Status: Accepted (2026-12-12, decided by the project owner with the MVP plan, ADR-0011)
- Note 2026-12-14: the personalities were dropped (ADR-0008 superseded). Read "personality" below as "mode of the one KERN" (STEP, NOTE, CLIP, MASTER ...); the grammar and the printed-label rule are unchanged.
- Amended: 2026-12-12, rule 2 strengthened by the project owner: the Force manual is the reference
  ([below](#amendment-2026-12-12-the-force-manual-is-the-reference))

## Context

The Force has 64 RGB pads, 8 launch buttons, two rows of track buttons, 8 touch-sensitive Q-Links with
OLEDs, about 25 labelled function buttons, a jog wheel, a crossfader and a touchscreen
([08 §2](../08-interaction-model.md#2-the-control-inventory)). KERN has six personalities. Without a shared
grammar, each personality would invent its own gestures, and a player switching from STEP to CLIP would
relearn the instrument.

## Proposed decision

1. **One grammar** (G1-G10 in [08 §3](../08-interaction-model.md#3-the-control-grammar)) holds in every
   personality: hold a target and turn a Q-Link to edit it; tap to latch a mode, hold to peek; SHIFT for
   secondary functions with an on-screen overlay; DELETE, COPY, SELECT as hold-modifiers on a target.
2. **Printed labels are honoured; the Force manual is the reference.** A labelled control does what its
   label says, in every personality ([08 §4](../08-interaction-model.md#4-global-assignments)). This includes
   the secondary labels printed for SHIFT, such as the launch quantization values under the track select
   buttons [A63]. What a printed function does is read in Akai's *Force User Guide* [V:S14]; where the guide
   gives a combination a function that the panel does not print, KERN follows the guide as well. A deviation
   needs a written reason in [08](../08-interaction-model.md) or in the personality's section of
   [03](../03-personalities.md). Where a printed label is known from the guide but not yet from the owner's
   panel (A61-A63), the assignment follows that assumption and is marked with its tag until M1's photo
   settles it. Personalities differ in what the pads, launch column, track rows and Q-Links address.
3. **Performance never needs the screen.** Every action marked "performance" has a hardware binding; the
   build checks this from the control-map tables ([08 §9](../08-interaction-model.md#9-control-maps-as-data)).

## Consequences

- Some labels constrain design: CLIP, NOTE and STEP SEQ must mean something sensible in each personality
  (for example CLIP shows patterns in STEP, the clip matrix in CLIP, parts in GEN).
- Control maps become data, testable in CI and shared by the hardware, the screen and the desktop's virtual
  surface.
- When a printed function collides with an earlier KERN assignment, the printed function wins and the KERN
  function moves. First case: SHIFT + track select sets launch quantization; track settings moved to hold
  EDIT + track select ([08 §4](../08-interaction-model.md#4-global-assignments)).
- The guide read so far is v1.0 [V:S14]; that its workflows hold on MPC OS 3.10.1 is [A64]. The v3.9 guide is
  the reference once it can be read.
- Usability is tested with task tests per personality, screen covered, from M3 on the desktop and at M4 on
  the device ([08 §10](../08-interaction-model.md#10-testing-usability)).

## Alternatives considered

- Free mapping per personality: maximal fit per personality, inconsistent across them.
- Labels ignored, everything defined by on-screen legends: flexible, but fights the printed panel and the
  player's muscle memory.

## Amendment 2026-12-12: the Force manual is the reference

The Force workflow study ([10](../10-force-workflow-study.md)) found that 08 §4 gave SHIFT + track select to
"track settings on the screen", while the Force prints launch quantization values as those buttons' SHIFT
labels [V:S14 p.9] [A63]. The owner wrote (2026-12-12, verbatim): "try to follow the akai force manual,
as we can reuse what is printed on the buttons?"

Decision: rule 2 above is strengthened as written there. SHIFT + track select sets the project's launch
quantization per the printed values (none, 8, 4, 2, 1 bars, 1/4, 1/8, 1/16), and track settings move to hold
EDIT + track select, as the Force edits a track with EDIT held and a track select pressed [V:S14 p.9]. The
other printed and guide-defined functions that doc 10 lists are applied in
[08 §2-§4](../08-interaction-model.md#4-global-assignments) by the same rule; those that rest on an open
assumption (A61-A63) carry its tag there. The M1 surface run measured which controls exist [V:S18]: the Force has
no XYFX, METRONOME or OVERDUB button, so 08 §4 puts XYFX on SHIFT + NAVIGATE as the guide does, the click in
the tempo page and overdub in the record settings.

Alternative rejected: keep KERN's own SHIFT layer where it differs from the panel. It would contradict the
printed panel on the most visible secondary labels and cost Force users the habits ADR-0010 wants to reuse.
