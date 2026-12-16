# F · Workflow and I · feature coherence

Baseline KERN-dev 15e4297. Paths below start in kern/. Separate source comparison of f5ecd6a (#145) only where stated. No Force, audio, installed packs or card used. Run `python3 docs/reviews/refinement/workflow_probe.py` from Linux or WSL with the host compiler. It archives the audited revision under a temporary directory. A passing witness means the old behavior was reproduced. The four binaries include ordinary checks, so counts are not numbers of defects.

## Walkthrough and coverage

The minute marks are a proposed first-use script, not measured timings. Page inventory from ui/app/app.cpp 59–118 and routing.hpp 51–62. Coverage is a static path review plus the specific command probes below. Keep the untested device gates open.

|Stage and screens|Interaction and handoff to check|Result or gate|
|---|---|---|
|0–1 PROJECTS, SETTINGS, FIND|Start empty, check pending recovery first, choose project or new, inspect sync and search actions|Recovery banner and MENU have different protections (F1–2). Verify banner discovery and keyboard dismissal physically.|
|1–3 SOUND, presets, sample browser, expansions|Pick track, audition, compare, assign, play pads, save kit, undo and return|Preview separates listening and committing on touch. Jog and user kits break that contract (F6, I1).|
|3–5 STEP, pad map, roll, quantize|Program kicks, add pitched bass via NOTE, hold a step and turn, audition gutter, switch track, quantize|Check F4, I3. Confirm pressure, held notes and step locks on unit.|
|5–7 RECORD, STEP, MIXER|Arm track, verify destination, record one pass, overdub, erase a subset, undo, balance, check sends and cue|Explicit arm retargets a pin. Test F5 with a nonempty clip and verify cue 3/4 by ear.|
|7–9 PERFORM, clip matrix, CHAIN|Copy a variation, queue clips, test follow and chain transition, save project|Check queued boundary under touch (F4), constrained memory (I5), and cancellation at boundary on unit.|
|9–10 SET LIST and return to PROJECTS|Order songs, choose ending, advance, restore stage edits, reopen saved project|Ending guard is a useful precedent for F3. Verify fades, tails and successful restore on spare media.|
|Rehearsal and live PERFORM, scenes, XY, macros, FX|Switch banks, move crossfader, recall scene, play pads, mute, recover with STOP|Check I4 and F6 with playback active. Verify physical modifiers, OLED, LEDs, simultaneous gestures, low light and audible discontinuities.|

### Panel comparison

Source S43, [Akai Force User Guide v3.9, top panel pp. 356–358](https://cdn.inmusicbrands.com/Software/15JM26PSBC/Force%20-%20User%20Guide%20-%20v3.9.pdf#page=356). Use the printed rows during rehearsal. Check actual bindings in personalities/step/bindings.cpp 77–84, 172, 450–461 and step_map.cpp 246–260, 430–433, 948–979. These are compatibility observations. Preserve established gestures unless separately agreed.

|Panel gesture|KERN behavior and rehearsal check|
|---|---|
|PLAY, SHIFT + PLAY|Continue versus start from top. Stock muscle memory reverses these. Test away from bar one.|
|REC, SHIFT + REC, SHIFT + LAUNCH 1 in CLIP|Record, settings, arrangement recording. Check F5 before recording over a loop.|
|REC ARM and lower Track Assign|Explicit arm targets the recording track. Ordinary upper Track Select should leave a pinned destination intact.|
|SHIFT + upper Track Select|Launch quantization. Printed alternate lower-row actions are not a safe guide to KERN. Test fallback in mute and arm modes.|
|ASSIGN A/B with upper versus lower track row|KERN crossfader side versus fallback action. See I4.|
|STOP twice, SHIFT + STOP ALL|Rehearse transport stop and emergency silence separately with held notes and effect tails.|

## Workflow findings

**F1 · High · confirmed by command probe.** ui/app/projects.cpp 144–163, 235–241, 279–302, 445–450. Hold DELETE on B and jog to C during the 0.9 s hold. The timer sends C and its current generation. engine/storage.cpp 1288–1305 can accept this and move C to Trash. Dragging away also leaves the hold live. Bind the initial row, generation and pointer. Test release early, drag out, refresh and stationary success.

**F2 · High · confirmed by command probe.** ui/app/projects.cpp 279, 343–349. Slide from RECOVER to DISMISS and release. The result is ProjectRecover with a=0, consumed by engine/storage.cpp 1332–1340. Reverse direction can recover instead. MENU uses deliberate two-press protection (personalities/step/menu.cpp 198–206, 306–309). Require matched press and release on an unchanged offer. Test both directions, refresh and normal taps.

**F3 · High · confirmed by command probe.** ui/app/setlist.cpp 70–81, 101–106, 126–141, 175–199. Hold REMOVE then jog to row index 3, or press GO on index 0 and move the cursor to 4 before lifting. Both commands follow the new selection. The stale check in engine/storage_engine.cpp 812–820, 864–870 sees an already updated target. Apply the ending editor's original-row protection to MOVE, REMOVE and GO. Include duplicate song names, changed generation and drag off.

**F4 · High · source trace.** ui/app/roll_view.cpp 50–67, 121–184, 189–268, 363–372. Hold a gutter note on gated T1, select T2, lift. The note-off uses the current track. engine/engine.cpp 1060, 1525–1533 routes by track, leaving the original note at risk. Similarly an empty-cell tap or nudge can land on the newly selected lane. Capture the sounding track until release and cancel edits on context change. Test multiple pointers, pattern switch and cancellation. Related cases to test separately are QUANTIZE and HUMANIZE (ui/app/quant_sheet.cpp 123–124, 151–163, 184–189, compare CREATE) and a clip landing during touch (clip_matrix.cpp 56–57, 74–77, 286–289, 325–327). Their release-time targets can also change.

**F5 · High · source trace.** SHIFT + REC, choose replace on Q3, start on a populated clip, change Q3 while recording. The record panel shows the next arm preference, while the header shows actual engine mode. Replace can still clear the first cycle and automatically turns to overdub after the cycle or a target change. See personalities/step/step_map.cpp 800–812, 1662, feedback.cpp 190, oled_pages.cpp 1403, ui/app/page_views.cpp 293–307, draw.cpp 125–136, engine/record.cpp 102–109, 465–476. Label next and active states separately. Test both transition directions, automatic change and note erase with multiple held notes (draw.cpp 152–166 truncates the note list).

**F6 · High · hidden assignment confirmed by surface probe.** ui/app/preset_sheet.cpp 240–257, 343 and expansion_panel.hpp 230, 278–280, 451–459 keep separate picks. With a kit preview playing, the wheel's push still sends an immediate assignment of its own row (personalities/step/browse_samples.cpp 79–109). engine/samples_engine.cpp 118–123 queues only step=1. Touch B while wheel still selects A and push during playback. Expect the visible selection and timing policy to apply. Share one explicit selection and test filter changes, loading, cancellation and pending assignment.

## Coherence findings

**I1 · High · confirmed by engine probe.** Save a slot with tune +4, swap threshold 80 and filter 65, reset, recall the same program and undo. Those edits remain. engine/kit_live.cpp 74–95, engine/samples_engine.cpp 539–545 and core/undo.hpp 121, core/undo.cpp 466–468 restore the map without the full override state. Snapshot these together. Exercise redo and a different program too. Retest #145's corresponding load path at kit_live.cpp 112.

**I2 · Medium · #145 only, source trace.** In f5ecd6a create SLICE KIT then SAVE TRACK and LOAD. engine/sample_edit.cpp 109–110 builds a one-zone sampler, ui/app/expansion_panel.hpp 211–212 enables save for populated zones and engine/kit_live.cpp 21–30, 82–87 restores zones as MULTI. A slice performance can change meaning. Disable unsupported saves with an explanation or discuss persistent slice metadata. Test mode and pad-to-slice identity.

**I3 · Medium · source trace.** Choose DRUMS before importing an XPM drum kit. personalities/step/step_map.hpp 174–181 and step_map.cpp 85–93, 252, 1900–1918 use the effective map, but feedback.cpp 203 exports the underlying preference. ui/app/pad_map.cpp 57, 80, 421, 626–644 and hints.cpp 451–459 can describe track-by-velocity behavior. Publish effective and preferred layouts separately. Verify all four banks, unmapped pads, erase, preview exit and restored preference.

**I4 · High risk · panel conflict, source trace.** In arm mode press ASSIGN A, quickly tap lower Track Assign and release A within 400 ms. Stock Force users may expect a crossfader assignment. KERN expects the upper numbered Track Select. The lower action can arm a different track and leave the A release eligible for scene recall. See panel references above and stale commentary in open_map.hpp 17–23, 37. Recommend explicit upper-row help and consuming an unsupported chord without recall. Verify A/B, both rows, long and short releases, mute, solo and arm before changing shortcuts.

**I5 · High · source trace.** Fill pattern memory until a populated copy cannot finish. engine/clips.cpp 185–211 can continue after track_put failure and report success over the pool-full message (engine/engine.cpp 312–317, ui/app/app.cpp 264). COPY TO can also target a populated destination (ui/app/clip_matrix.cpp 253–261, 301). Preflight capacity or roll back. Test preserved steps and follow state, one clear failure message and undo. A destination occupancy indicator is a separate recommendation.
