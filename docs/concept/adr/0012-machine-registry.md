# ADR-0012: Machines are registered descriptors behind an in-tree API

- Status: Accepted (2026-12-12, decided by the project owner: in-tree now, a source SDK later, no binary plugins)
- Details: [14](../14-machines.md)

## Context

KERN has eight machines and plans at least six more (BACKLOG SN12); the owner asked on 2026-12-12 to design
for dozens, including community or third-party machines, and asked whether a machine is an API. The DSP side
already is one (`mach::Machine`, `kern/machines/track.hpp`). Everything else about a machine (name, params,
preset voice, factory list, ENERGY tier, drum and filter tests, special cases in the engine, the UI's name
arrays) is spread over switches on a numeric enum, and projects store that number
([14 §1](../14-machines.md#1-where-it-stands)).

## Decision

1. **One descriptor per machine** (`MachineDesc`, in `kern/core/`): stable key, display and short name,
   category, tags, flags, ENERGY tier, param table, preset voice and factory source, pool size, measured
   cost. Every per-machine fact in `core/`, `engine/` and `ui/` is read from it; a new machine is a
   descriptor, a DSP class and one registration line.
2. **Stable ids.** Numbers 0-7 are frozen; files from v6 on store keys; a machine the build lacks is kept and
   written back, never converted.
3. **Instances from pools** sized by the descriptor and made before audio starts; a full pool refuses with a
   toast; a machine change is refused before it would pass the CPU budget.
4. **The API stays in-tree and statically linked** (stage A of [14 §6](../14-machines.md#6-the-machine-api-and-how-far-to-open-it)).
   A source SDK (stage B) follows once the API has held through four new machines. Binary plugins (stage C)
   are not planned.
5. **One browser** for category, machine and preset, on the pads, the jog and the touch sheet
   ([14 §7](../14-machines.md#7-finding-a-machine-live)).

## Consequences

- Adding FM4, WAVE, SAMPLE, GRAIN touches one folder each, and the UI shows them without a UI edit.
- Projects survive builds with different machine sets; preset folders on cards do not move (keys = today's
  names).
- Memory grows with pool sizes, not with machines x tracks.
- Third parties can write machines only as source contributions, reviewed and measured like KERN's own; a
  machine cannot be dropped onto a card as a binary.
- Some work before the next machine: MR1-MR5 of [14 §8](../14-machines.md#8-work).

## Alternatives considered

- **Keep the enum and the switches.** Cheapest today; each new machine edits about ten files in three
  threads' areas, and the UI's tables drift (SUBWERK already shows as KICK in four places).
- **Binary plugins now** (stage C). Opens KERN to anyone at once, but needs a stable C ABI, cannot check
  real-time safety, and lets one plugin end a set; not worth it before there is a community asking.
- **A scripting or patching language for machines** (a modular graph). Flexible, but every machine KERN has
  is hand-written C++ tuned for the Force's NEON budget ([04](../04-performance.md)); a graph would cost that headroom.
