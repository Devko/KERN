# ADR-0008: Personalities: one binary pair per personality, chosen at boot

- Status: **Superseded 2026-12-14** (project owner, on PS4): KERN has no personality switch and no further
  personalities. KERN stays one instrument (STEP's data and pages); what CLIP and GEN added is ordinary features of it
  (launch matrix, clip copy and clear, follow actions, GEN on a track). DRUM, LOOP and DRONE are dropped, not
  deferred; their sketches in [03 §6](../03-personalities.md#6-sketches) remain as ideas only. The text below is the
  original decision (accepted 2026-12-12 with the MVP plan, ADR-0011), kept for the record.
- Why dropped: KERN already does everything in one place, so a personality mostly adds a mode switch. A profile-in-one-binary
  variant was built for DRUM (PR 74) and closed unmerged.

## Context

The brief asks for personalities composed at build time on one shared engine. With two processes
(ADR-0003), a personality has an engine side (surface mapping, mode logic, engine configuration) and a UI side
(screen pages). Switching personality at runtime inside one binary needs every personality's state machine,
memory pools and pages resident and re-initializable.

## Proposed decision

- `make PERSONALITY=step` builds `kern-engine-step` and `kern-ui-step`: the shared core plus that
  personality's modules, selected by a build-time list. `make PERSONALITY=all` builds a development pair
  with every personality and a runtime switch, for the desktop only.
- `kern-launch`'s pad boot chooser (ADR-0007) picks the pair; switching personality on the device means
  saving and restarting both processes (estimated under 2 s, A23, since withdrawn).
- Projects carry a personality id plus the core sections every personality understands (tracks, kits,
  patterns or clips, mixer); a personality-specific section is optional on read. A STEP project opens in
  DRUM; a CLIP project's clips open in STEP as patterns where the shapes match.

## Consequences

- Each binary contains only what its personality uses: smaller locked memory, smaller test surface.
- A personality cannot break another's build at runtime; the core's interfaces are the contract, tested once.
- No live switching between personalities during a set (a restart is needed). Acceptable for the first
  personalities; revisit if a performer needs it.

## Alternatives considered

- One binary with all personalities, switched at runtime: live switching, but all pools resident and a
  larger, more coupled state machine.
- One binary per personality without a shared project core: simpler formats, but no moving work between
  personalities.
