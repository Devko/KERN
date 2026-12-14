# ADR-0011: A device MVP of KERN STEP, built before M1-M3 close

- Status: Accepted (2026-12-12, decided by the project owner)
- Note 2026-12-14: "other personalities" below are dropped for good (ADR-0008 superseded); the MVP grew into the whole of KERN.
- Amends: the concept-phase rule "no production code" ([HANDOVER §2](../HANDOVER.md#2-the-owners-rules)), for the
  MVP only

## Context

The roadmap reaches a playable personality at M4, after the surface, audio and core milestones
([07](../07-roadmap.md)). On 2026-12-12 the owner asked to start an MVP now, built by a team of agents, with
this order of priority: the UI and a workflow made for ongoing live performance (including animation), then
sound character, then sound quality. Asked whether to build on the desktop first or for the Force directly,
the owner chose the Force directly, in parallel with `spikes/surface`, accepting rework if R1 (audio without
MPC) or R2 (surface without MPC) fail ([06](../06-risks-and-nongoals.md)).

What is known: ADA2 plays with MPC stopped, at 44.1 kHz only [V:S13]. What is not: whether the surface sends
input to a process other than MPC (since settled: it does [V:S18]), whether the device's Mesa drives the T760 (since settled: it does [V:S19]), and the touch ranges
(since measured [V:S19]).

## Decision

1. **Code tree.** MVP code lives in `kern/` with the layout of [05 §1](../05-dev-workflow.md#1-repository-layout-proposal).
   It follows the accepted ADRs (0001, 0003-0006). It is reviewed and tested, not throwaway; spikes stay in
   `spikes/` and are never included by `kern/`.
2. **Scope.** A subset of KERN STEP, defined in [09](../09-mvp-plan.md). Other personalities are out.
3. **Unverified paths behind thin interfaces.** Surface, display and touch each sit behind the platform
   interfaces of [02 §2](../02-architecture.md#2-platform-layer), with a desktop backend that is always
   working. A failed spike changes one backend, not the personality.
4. **How the MVP runs on the Force.** Like a spike ([05 §8](../05-dev-workflow.md#8-spikes)): binaries in
   `/tmp`, started over SSH by a script that stops `acvs`, runs detached, and restarts `acvs` from an `EXIT`
   trap. Each run is invasive and needs the owner's go-ahead. The MVP does **not** need the starter
   (ADR-0007); installing it stays a separate M1 step with its own go-ahead.
5. **Hard rules unchanged.** Userspace only; no eMMC writes; no Akai binaries or content; no MockbaMod
   dependency. Harvested code comes from the owner's own projects (S5-S8) under their licences.

## Consequences

- Visible progress on the owner's first priority (UI and performance workflow) weeks before M4.
- Rework risk: if A07 fails, the surface backend changes (R2's fallback); if A59 fails, `kern-ui` needs a
  bundled Mesa (ADR-0009). The personality, engine and UI kit do not depend on either answer.
- The MVP does not meet M2-M4's exit criteria (latency, soak, usability tests). They still gate a release.
- The repository needs version control before code lands (HANDOVER housekeeping).

## Alternatives considered

- Desktop MVP first, device after M1: less rework, but nothing runs on the Force for weeks.
- Keep the concept phase until M3: the planned order, slowest to anything playable.
