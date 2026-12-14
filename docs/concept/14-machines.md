# 14: Many machines

Read after [12](12-werk-synths.md) and [13](13-presets.md). On 2026-12-12 the owner asked what happens when KERN
grows from a handful of machines to many, possibly dozens, including community or third-party machines, and
whether a machine is "something like an API". This document covers both sides: how a machine is defined and
registered (§2-§6), and how a performer finds and picks one live (§7). The decision is
[ADR-0012](adr/0012-machine-registry.md). Paths without a folder are relative to `kern/`.

## 1. Where it stands

On PC `main` at `e9ba80b` KERN has eight machines: KICK, SNARE, HAT, PERC, VA, VA POLY, POLYWERK, SUBWERK.
FM4, WAVE, SAMPLE, GRAIN, STRING and MID are planned from STRATA (BACKLOG SN12). SAMPLER ([15](15-sampler.md)), MIDI (doc [16](16-midi-machine.md), external gear, no sound) and LOOP ([17](17-loop.md), a sample loop that follows the tempo) came through the registry on 2026-12-12, GRAIN ([18](18-grain.md), granular playback of a sample) on 2026-12-13, and the same day FM4, WAVE MONO and WAVE POLY ([19](19-fm4-wave.md)). A machine is two things:

- **A DSP class** behind `mach::Machine` (`machines/track.hpp`): `init`, `prepare` once a block, `trigger`,
  `release`, `render_add`, `active`. This part is already an interface, and a clean one: the engine never
  needs to know which machine it calls.
- **Facts about the machine, spread over the tree** and keyed by the `MachineId` enum (`core/params.hpp`):
  the name and param tables (`core/params.cpp`), which bytes a preset's voice holds and their defaults
  (`core/presets.cpp`, 3 switches), the factory list (`core/presets_factory.cpp`), the ENERGY tier
  (`core/energy.cpp`), drum / VA / own-filter tests (inline in `params.hpp`), and special cases in
  `engine/engine.cpp` (`apply_machine`'s switch, HAT's choke group, KICK's sidechain duck, VA POLY's chord
  and voice budget, VA's sustain follow). `kern-ui` cannot link `core/`, so it has its own name arrays in
  four files (`ui/app/mixer.cpp`, `perform.cpp`, `sound.cpp`, `step.cpp`), seven entries each and indexed
  `% 7`: a SUBWERK track shows as KICK there until the design thread's single name table lands.

Three more limits show up only at scale:

- **Every machine on every track.** `TrackRt` (`engine/track_rt.hpp`) holds one instance of each machine per
  track so a machine change is a pointer swap: 15 KiB a track, 0.96 MiB for 64 tracks (x86-64 `sizeof`,
  2026-12-12; armhf similar, unmeasured). It grows with the sum of all machines' sizes, and a machine with
  buffers (SAMPLE, GRAIN, a reverb-heavy synth) would pay them 64 times. POLYWERK and SUBWERK already
  avoid this with pools ([12 §3](12-werk-synths.md#3-the-seam-to-kerns-engine)).
- **Ids are positions.** A project stores a track's machine as the enum's number (`TRCK` chunk). A number
  this build does not know is read as KICK and its params reset to KICK's defaults (`core/projfile.cpp`), so
  a project from a newer build, or one that used a machine since removed, loses that track's sound for good
  at the next save.
- **The picker is a 2 x 4 grid** (`ui/app/sound.cpp`, BACKLOG SN3): seven machines and a free tile.

## 2. Goals

1. A new machine is one registration: a descriptor and its DSP class, and nothing else to edit in `core/`,
   `engine/` or `ui/`.
2. Ids are stable for ever: a project or preset written by any build opens in any later one, and a machine
   this build lacks is kept, not converted.
3. The real-time rules of `machines/track.hpp` hold for every machine, and the CPU budget is known before a
   machine is placed, not discovered as an xrun on stage.
4. Fifty machines and a few thousand presets stay quick to reach live: any machine in two gestures, no
   menu deeper than [08's](08-interaction-model.md) two steps, the music never stops.

## 3. The machine descriptor

One constant struct per machine, in `core/` (no DSP, so the model, files and tests still build alone):

```cpp
struct MachineDesc {
    MachineId id;              // the runtime number; 0-7 frozen (files v1-v5 store it)
    const char* key;           // stable file and folder id: "KICK", "VA POLY"; frozen once released
    const char* name;          // display, <= 10 characters; may change between releases
    const char* short_name;    // 4 characters for an OLED or a pad label: "KICK", "VAPL"
    MachineCategory category;  // DRUM, BASS, SYNTH, POLY, TEXTURE, SAMPLE
    uint32_t tags;             // browse and search: ANALOG, FM, WAVETABLE, 808, ACID ...
    uint16_t flags;            // DRUM, OWN_FILTER, CHORD, CHOKE_GROUP, DUCKS, PRESET_KNOB ...
    EnergyTier energy;         // where ENERGY thins or fills it (core/energy.hpp)
    const ParamDef* params;    // the 16 SOUND and FILTER params; FX and TRIG are KERN's own
    VoiceSpec voice;           // preset voice bytes and their defaults (13 §1)
    PresetSource presets;      // factory count, name, category, build
    uint8_t pool;              // instances the engine makes (0: one per track)
    uint16_t cost;             // per-instance block cost, tenths of a percent, measured (0: unknown)
};
```

The engine side adds what `core/` must not see: a factory that makes instances for the pool. Each machine's
folder (`machines/<name>/`) holds its class, its descriptor and its factory, and one line in a list file
registers it. The checks that are special cases today become flags or hooks of the descriptor: KICK's duck
(`DUCKS`), HAT's choke (`CHOKE_GROUP` and the param that picks the group), VA POLY's chord (`CHORD`), VA's
sustain follow (inside VA's own `prepare`), voice budgets (`Machine::budget_voices`, already virtual).

Categories are few on purpose: at most 8 together with FAV and RECENT (§7), so they fit one row of pads, the
8 Q-Link OLEDs or one row of tabs. Tags are many and only filter.

## 4. Stable ids and old files

- **Keys, not numbers, in files.** Files v1-v5 store numbers; 0-7 are frozen to today's eight. File v6 adds a
  `MKEY` chunk listing the keys of the machines the project uses; a reader maps the file's numbers through
  it, so a build whose numbers differ (third-party machines are numbered at registration) still finds the
  right machine.
- **Built-in keys are today's names** (`KICK`, `VA POLY`, `POLYWERK`): preset folders and `.kpre` files
  ([13 §3](13-presets.md#3-user-presets-on-the-card)) already use them, so nothing on a card moves. A display
  name may change later; the key never does. Third-party keys carry a vendor: `VENDOR.NAME`, upper case,
  exFAT-safe, at most 23 characters.
- **A missing machine is kept.** A track whose key this build lacks keeps its key, params, voice and steps,
  plays silence, shows `MISSING <key>`, and is written back unchanged. Replaces the KICK fallback of §1.
  Until MR3 gives the engine a silent slot, file v6 opens such a track muted, as a KICK at its defaults, steps and
  mix kept, and says so in a toast (MR2).
- **A machine's layout is versioned.** Params are stored by index; a descriptor that reorders its params
  raises its layout number and supplies a migration (as `projfile.cpp` already does once for KICK). Presets
  are stored by param name and need none.

## 5. Instances, CPU and memory

- **Pools for all.** Each descriptor names its pool size; the engine makes the instances at start-up, before
  audio starts, and a track takes one when it takes the machine and returns it when it leaves (after the
  fade of `Engine::cut`). This is the POLYWERK and SUBWERK model ([12 §3](12-werk-synths.md#3-the-seam-to-kerns-engine))
  for everyone; `TrackRt` keeps a pointer and no machine members. Small machines keep a pool of 64, so a
  machine change on stage still never allocates and never fails.
- **A full pool says so.** As POLYWERK does today: the track stays silent and a toast names the machine and
  its limit. The browser greys a machine whose pool is empty.
- **Cost is known in advance.** `cost` is measured by the device bench per machine (one instance, a busy
  patch, p99 of a 64-frame block, 04's method) and checked by a host test that fails when a descriptor has
  none. The engine sums the cost of the machines on sounding tracks; a machine change that would pass the
  budget is refused with a toast before it happens, not discovered as an xrun. Whether one machine's cost
  measured alone predicts its cost in a full mix is [A72].

## 6. The machine API and how far to open it

Yes: a machine is an API, internal so far. The question is who may write against it. Three stages:

| | A. In-tree registry | B. Source SDK | C. Binary plugins |
|---|---|---|---|
| What | Descriptor + class in `kern/machines/`, statically linked | A documented, versioned header set, a template machine and a test harness; community machines contributed as source, reviewed, built into the card | `.so` files on the card, loaded at start-up through a C ABI |
| ABI | None: one compiler, one build | Source API, versioned; no binary promise | A stable C ABI (no C++ vtables, no STL across the line), versioned, compiler-independent |
| Real-time safety | Reviewed; `test_engine_noalloc` and goldens | The same, run by the harness on every contribution | Cannot be checked: a plugin can allocate, lock or spin, and the set pays |
| CPU budget | Measured per machine (§5) | Measured by the harness, required to merge | Declared by the plugin, measured at load; a plugin over budget must be killed mid-set |
| A crash | A KERN bug | The same, after review | Takes `kern-engine` and the set down; isolating plugins in a process (ADR-0003) costs a block of latency and a copy per track |
| Licence | The owner's code and harvested libraries | The contributor's licence must allow static linking with KERN's | Any |
| Cost to build | Phase 1-2 below | Docs, template, harness, a contribution path | A loader, the C ABI and its adapters, a version and trust story |

Recommendation: **A now, B once the API has held still through the next four machines (FM4, WAVE, SAMPLE,
GRAIN), C not planned.** On a live instrument a machine that glitches costs a set; B keeps every machine
reviewed and measured, and still lets anyone write one. C stays possible later because B's API is the
same in shape; it would be a wrapper, not a rewrite. None of the stages touches the hard rules (userspace,
no Akai binaries). B needs a licence decision for KERN itself first.

## 7. Finding a machine live

Most changes on stage are presets, not machines; a machine change is mostly made while preparing a set, and
on stage it replaces a sound outright [A73]. So machine and preset are one browser with three levels,
**category, machine, preset**, built on 13's preset browser rather than beside it.

| Level | Holds | On the pads (browser open) | Jog | Touch sheet |
|---|---|---|---|---|
| Category | FAV, RECENT, then up to 6 categories | Row 1: 8 pads, the open one lit | SHIFT + turn | Tabs |
| Machine | The category's machines (FAV: starred machines and presets; RECENT: the last 16 used, any project) | Rows 2-8: up to 56 machines, in the category's colour, the track's machine white, a full pool dark | Push moves to the preset level | Column 1 |
| Preset | The machine's factory and user presets (13) | — (the pads stay on machines) | Turn loads each preset it lands on | Column 2 |

- **Opening and leaving.** SHIFT + LOAD opens the browser on the selected track, at its own machine and
  preset (13 §5); jog push or LOAD keeps; any mode button cancels to as-was. `-` / `+` stay "previous / next
  preset of this machine" with the browser closed, because that is the move made most on stage.
- **Audition.** Tapping a machine pad loads that machine with the preset it last had in this project (else
  its first) and, while stopped, plays it once at the track's note. While playing, the track's own pattern
  is the audition. A machine change fades (`Engine::cut`) and the whole browse is one undo step (13 §4).
- **Two gestures to any machine:** a category pad, then a machine pad. A preset is a third: the jog.
- **Favourites.** SHIFT + tap stars a machine pad; SHIFT + jog push stars the preset under the cursor.
  Stored once per card (`KERN-DATA/Favourites.txt`, keys and preset names), not per project.
- **Search** only on the touch sheet: a field with the on-screen keyboard over names, tags and preset names
  ("acid", "808", "pad"), results grouped by machine. Spelling with the jog is too slow to be worth a
  control.
- **What the screen says.** SOUND's machine chip shows `MACHINE · PRESET`; the OLED over the jog shows the
  level and the name under the cursor.
- **Kits and set lists** (BACKLOG SN13) are presets of a whole project's tracks; they are where a set's
  machines get chosen ahead of time and are out of this document.

The touch sheet is the design thread's (13 P6), the pad and jog map the MVP thread's (13 P5); both read the
machine catalogue of §8's MR5.

## 8. Work

| # | What | Owner | State |
|---|---|---|---|
| MR1 | `core/machines.{hpp,cpp}`: descriptors for the eight machines; `params.cpp` (names, tables, drum / VA / own-filter tests), `presets.cpp` (voice, masks, factory source) and `energy.cpp` read them; no behaviour change, goldens bit-exact (`tests/test_machines_registry.cpp`). Left for MR3: `engine.cpp`'s instance switch and the HAT choke, KICK duck and VA POLY chord calls, which reach machine members | *registry* | Done |
| MR2 | File v6: `MKEY` chunk; numbers read through keys; a missing machine opens muted as KICK at its defaults (steps and mix kept) with `ProjectReadNotes` for a toast (`tests/test_projfile_keys.cpp`). Kept whole and written back: with MR3, which gives the engine a silent slot | *registry*, in *MVP*'s files with its OK | Done; the toast `MISSING <key>: n tracks muted` at start-up and on a load |
| MR3 | Pools for every machine; `TrackRt` holds a pointer only; one engine factory list (§5) | *registry*, with *MVP*'s OK | `engine/machine_bank.{hpp,cpp}` **Done**: every instance and the Werk pools in one bank, `TrackRt` a pointer, one switch (`MachineBank::instance`); pool-0 machines keep track *t*'s instance, so goldens are bit-exact. Next with the first machine that needs it (SAMPLE, GRAIN): a shared pool of N for pool > 0, hooks for HAT's choke and VA POLY's chord, the missing-machine slot |
| MR4 | `cost` per machine from the device bench; budget check on a machine change [A72] | *registry*, bench *MVP* | Planned |
| MR5 | Machine catalogue for `kern-ui`, published once by the engine (names, short names, categories, tags, flags); the UI's name arrays go | *registry* (`ipc/catalog.hpp`, `ShmLayout::catalog`, `machine_catalog`) + *design* (`ui/app/machines.hpp` reads it) | Done: engine side; UI side `d864b26d` (`ui/data/link.cpp` reads it after attach and on change, `machine_label` / `machine_short` and SOUND's picker use it, the compiled names only as the fallback while none is published; the picker showed the first 8 until MR6's browser, now done on screen) |
| MR6 | Browser levels category and machine on the pads, jog and touch sheet; FAV and RECENT; search (§7) | *design* (sheet), *MVP* (pads, jog), with 13 P5-P6 | Done 2026-12-13 (*machines*, EngineView v33, ShmLayout v33). Screen side 2026-12-12 (`ui/app/preset_sheet.cpp`, `ui/app/browser.hpp`). Engine: `Cmd::BrowseMachine` takes the machine inside the browse as one undo step (the sound another track plays on it, else its first factory preset with that preset's sample, else defaults; back on the machine the browse opened on, its sound as it was; CANCEL goes back to that machine), plays once while stopped; `Cmd::FavMachine` / `FavPreset` and RECENT (16) in `KERN-DATA/Favourites.txt` (`core/favourites.*`, keys and preset names, lines of unknown machines kept); the pools' FULL bits; the catalogue's factory preset counts and a `PresetIndex` of every factory preset (written once) for search. Panel: while browsing, pad row 1 is FAV, RECENT and the 6 categories, rows 2-8 the machines (tap takes, SHIFT + tap stars; `personalities/step/browse.cpp`), SHIFT + jog push stars the preset, OLED 2 the machine. Sheet: FAV, RECENT and SEARCH tabs, stars on machines and presets, search over machine names, tags, categories, every factory preset and the listed machine's user presets. Open: SHIFT + jog turn for the category (pads and tabs do it); "the preset it last had in this project" is approximated by another track's sound; other machines' user presets are not searched (the engine lists one machine at a time) |
| MR7 | First machine added through the registry alone, as the proof of goal 1: the SAMPLER (BACKLOG SM6), then LOOP (SM7) and GRAIN, in the owner's order of 2026-12-12; samples loaded into RAM [A24]; its pool and cost bring MR3's shared pools and MR4 | *registry* | Doing: SAMPLER's engine side (15 SP1-SP4) done 2026-12-12 with no machine switch outside the registry, `MachineBank` and `wide_of`; LOOP's (17) the same night, the engine's SAMPLER tests now the flag `kMachSampleMap`; GRAIN's (18) on 2026-12-13, the third on that flag |
| MR8 | Source SDK (stage B): API reference, template machine, test harness (no-alloc, golden, cost) | *machines* | Done 2026-12-14 ([52](52-machine-sdk.md)): `machines/sdk/machine_api.hpp`, `template_machine.*`, `tests/machine_contract.hpp` run on every machine; a stored golden hash per machine and the cost from the bench (MR4) are not in it. First three machines on it: PLUCK, SUPER, NOISE ([53](53-pluck-super-noise.md)) |
