# KERN consolidated review implementation checklist

Source: KERN-CODEX-HANDOFF.md, KERN-musical-review.html and KERN-review.zip supplied by the owner on
2026-12-16. Reviewed source: `2c71bdb6ef25d8779ac8606ef6ec0cd8c6dd5ae7`; implementation baseline:
`d79b5801587a68ef7a8df2e3eb5b9b6adac9b756`, branch `claude/project-thread-i577h9`, initially clean.
The supplied reports and probes are evidence, not authority to change workflows or musical defaults.
Extracted evidence is in ignored `build/review-input/KERN-review/`.

## Constraints and evidence

Preserve project files, backups, user data, bounded audio work, musical defaults and established shortcuts.
No device operations, installation, deployment or release publication. Discuss workflow and persistent
format changes with the owner before implementation. Separate source inspection, reproduced desktop
failures, physical verification and listening judgments. Never label an unrun probe as passing.

## Ordered work

- [x] Read repository guidance: CLAUDE.md, CONTRIBUTING.md, concept HANDOVER, code README and control grammar.
- [x] Read the supplied handoff, technical report and reproduction instructions.
- [x] Review accompanying musical report, all 22 screenshots, measurements, panel script and probe sources.
- [x] Verify every technical finding against this checkout; evidence below distinguishes source/probe results.
- [x] A1: prevent cross-project resume after failed exit autosave; warn and preserve the saved file.
- [x] A2: select the newest valid matching snapshot for resume, recovery offer and engine restart.
- [x] A2: retry failed autosaves without new edits, bound retries, preserve later edits and cancel on switch.
- [x] A3: align pinned/FOLLOW destination, arm feedback and header; owner approved explicit-arm retargeting.
- [x] A4: propagate delayed WAV write/finalization failures, including rollover, takes, mix and stems.
- [x] A5: require uninterrupted engine and UI readiness before trial confirmation; stand-in regressions pass.
- [x] A6: replace racy shared payload access; desktop/sanitizer/ARM-emulated stress and lock-freedom checks pass.
- [x] B1: preserve job-specific missing-sample/memory errors before offline export.
- [x] B2: report actual export destination, duration and cap status, including maximum-length names.
- [x] B3: detect compiled TLS capability; replace fragile transition sleeps with bounded polling.
- [x] B4: reproduce both GCC 14.2 failures; fixed code compiles with strict warnings and pinned SDL.
- [x] C: implement and desktop-test orientation, Capture, locks, prediction, sound comparison and mixer reference.
- [x] D: classify musical findings as listening decisions; preserve musical data and prepare comparison checkpoints.

## Initial implementation verification

| Item | Current evidence | Status |
| --- | --- | --- |
| A1/A2 | Before-fix project regression: 483 checks / 21 failures. Final regression: 602 / 0, including dismissal and explicit recovery lineage. Robustness 3446 / 0; storage 36 / 0. Identity, generation, checksum, saved revision and separate offer ownership; retry acknowledges successful snapshots only. | Desktop fixed; final ARM edge probe 64 / 0 |
| A3 | Before-fix record 297 / 5 failures, header 5 / 3; after fix expanded record 310 / 0, header 5 / 0. Cross-bank, pin/FOLLOW, REPLACE/OVERDUB, mid-take destinations and UNDO. Existing ASSIGN side-row lighting verified without changing it. | Desktop fixed; physical LEDs pending |
| A4/B1/B2 | Writer regression red 31 / 12, export red 11 / 3. Green writer 51 / 0, export expanded 26 / 0; existing export 75 / 0, JAM 35 / 0, resample 40 / 0. | Desktop fixed; real card failure checks pending |
| A5/A6/B3/B4 | Original dead UI confirms erroneously; original snapshot probe reports a TSAN race; both GCC 14.2 errors independently reproduced. Seven launcher cases plus fractional minimum-interval regression, TSAN stress, ARM/QEMU stress and strict GCC 14.2 probes pass. TLS 132 / 0, no TLS 121 / 0. | See [runtime verification](2026-12-16-runtime-repair.md); hardware timing pending |
| C/D | C software improvements tested; D measurements are listening candidates, not established audible defects | Listening and physical evaluation remain open |

## Recovery storage design (owner authorized)

The owner approved improvements without legacy-feature retention on 2026-12-16. No legacy migration or
automatic anonymous recovery will be added; existing saved project files and backups remain intact.

The normal project format version stays unchanged. Add one optional autosave-only chunk to the
existing chunked project encoding, before END. Older readers already skip unknown chunks. The chunk binds
the project name (including untitled), an activation identity, a monotonic snapshot generation, dirty state
and an integrity checksum to the same atomic file commit as the project payload. Do not use a separately
committed sidecar to identify payload bytes.

Session metadata records the active identity. Generate a fresh identity on project activation and successful
manual save/Save As, so snapshots from an earlier activation or saved baseline cannot supersede the current
one. Retain the identity across restart. Explicit recovery acceptance starts a fresh activation and writes
a checkpoint, so newer edits intentionally replaced by an older offered snapshot cannot reappear after
a failed exit save. Shutdown applies any last actual-swap notification before publishing exit state.
Pick generations by scanning durable
snapshots, independently of the session counter and filesystem timestamps; use one validated selection
routine for clean resume, normal crash offer and supervised restart. Publish a successful resume reference
only after snapshot commit. If writing fails, keep previous matching snapshots eligible, otherwise reopen
the saved project (or untitled fallback) with a warning. Keep recovery offers tied to their original bytes.

Independent review found an additional case: a byte-identical explicit save followed by a failed session
commit leaves the baseline checksum unchanged, admitting an older snapshot. Proposed strengthening:
include an optional RVID chunk (random saved-revision token) in each named project save's atomic commit.
Bind autosaves to that token as well as their activation identity. Readers skip the optional chunk; the
musical data and file version stay compatible. Existing files are read without rewriting; each explicit
save receives a new token. This makes even a byte-identical saved revision invalidate prior snapshots.
The owner explicitly approved this refinement. The implementation and failing-then-passing regression
also cover a missing saved file, interrupted rotation backups, a clean exit with an unanswered offer,
and a newer clean snapshot superseding an older dirty one.

Dismissal persists a generation floor for the offered activation; it never invalidates newer current
autosaves. Dismissal with no offer is an idempotent no-op. Generation allocation respects durable files,
the preserved offer, the session high-water mark and that floor, including after rotation-file loss.

No rewrite of saved projects or backups. Anonymous snapshots cannot establish ownership and are ignored
by automatic recovery. The rotation continues to reuse its three slots normally. Downgrading can still
read tagged snapshots as projects, but the old recovery algorithm does not acquire these safety guarantees.

Regression coverage before recovery implementation: cross-project failed exit; legitimate clean resume;
Save As; untitled data; first snapshot before session publication; stale metadata; equal and
backward timestamps; rotation wrap; corrupt latest; interruptions at atomic-save steps; preserved .bak;
retry without edits; failure/success acknowledgments with later edits; switch during retry; no audio allocation.

## Standard workflow improvements

The owner approved mixer references and level-matched preview, then clarified that early beta should favor
better standard behavior over unnecessary optional features. Mixer reference is an explicit capture/recall
operation in the normal mixer. Audition matching starts enabled with immediate RAW comparison; saved preset
levels change only through explicit KEEP TRIM. NOCTURNE, preset files and master dynamics remain unchanged
pending listening evidence. No critical listening or audible-fault claim follows from signal measurements.

- [x] Recording mode/destination before REC; active header and effective arm lights.
- [x] MATRIX/CLIP physical-role labels and manual-map edit warning, preserving all pad gestures.
- [x] PERFORM repeat pass and guarded eventual section prediction; desktop song-view regression 2347 / 0.
- [x] Persistent parameter-lock marks in the piano roll.
- [x] Off-bank editing cue/reveal and touched-parameter enlargement: regression and offscreen visual checks.
- [x] Recent-input Capture window, bar range and destinations: bounded view-time work, meter-aware eight bars.
- [x] Temporary fader reference: scope/kit guards, 50 ms recall and manual takeover; existing non-undoable fader semantics.
- [x] Level-matched audition: default in browser, RAW comparison, explicit KEEP TRIM and exact cancel restoration.
- [x] Final strict desktop suite: all 187 binaries pass with pinned SDL 3.4.22 and default warnings.
- [x] Final ARM engine/UI/fetch build and GLIBC checks; targeted QEMU regressions pass.

Targeted checks: Capture 48 / 0, mixer reference 18 / 0, hints 422 / 0, note roll 116 / 0, pad map 7195 / 0,
preset comparison 28 / 0, sample cancellation 17 / 0 and actual rendered meter 35 / 0. Audio-path allocation
checks report zero; full view construction with 512 recent notes averaged 17.1 us on this desktop. These
host results do not establish the Force deadline. Eleven offscreen screenshots show no clipping/overlap;
the explicit off-bank reveal, reference panel and preset comparison controls were exercised. Preview measurement is a two-pitch,
K-weighted 400 ms heuristic; shared returns/master are excluded, and unavailable measurements show that state.

## Final verification record

The final C++ source copy matches the workspace byte-for-byte; source hashes and logs persist in ignored
`build/review-validation/`. The desktop build uses GCC 13.3, strict default warnings and pinned SDL 3.4.22.
All 187 desktop test binaries pass. Separate GCC 14.2 checks reproduce both original diagnostics and
compile their corrected translation units without relaxed warnings. Documentation and whitespace checks pass.

The ARM build passes the 2.31 GLIBC ceiling (engine 2.30, UI 2.29, fetch 2.28). The broad ARM project suite
passed 558 checks before the final edge cases; the final focused recovery probe passes 64 checks. The final
ARM batch also passes audio writes 51, export regressions 26, recording 310, allocation 6, rendered meter 35,
preview state 28, sample cancellation 17 and mixer reference 18 checks, plus snapshot stress with zero
inconsistent copies. QEMU is software verification, not physical Force testing.

The final launcher regression guarantees the full minimum interval: the old integer timer confirmed after
29,030 ms under a deterministic fractional clock; the corrected timer waits 30,031 ms. All seven readiness
and restart scenarios pass. Updater checks pass both with pinned Mbed TLS 3.6.8 (132) and without TLS (121).

Verified desktop executables and their assets are retained locally under `build/review-verified/desktop/`.
Force access, installation, deployment and release publication remain pending. Missing build and test
dependencies were installed locally in WSL for verification.

## Hardware and listening verification (pending)

Use the official Force v3.9 manual, panel drawing and controls pp. 356–358 when evaluating interactions
([official manual](https://cdn.inmusicbrands.com/Software/15JM26PSBC/Force%20-%20User%20Guide%20-%20v3.9.pdf)).
The UX agent downloaded that exact manual, extracted pp. 356–358 and inspected the rendered panel drawing.
Its REC ARM description and panel rows informed A3 [V:S41]. This is document verification, not physical testing.
Physical panel checks are distinct from desktop binding checks: arm LEDs, both destination modes, banks,
one-handed launches/fills, Capture at downbeat, distant knobs while holding pads, pressure/velocity,
glare, latency/dropouts, cue/click isolation, manual takeover/song return/stop/restart. Run only later with
owner authorization and disposable data. No physical or critical-listening verification has been performed
in this repair session. Preserve original listening material and project defaults until that evaluation.

- [ ] Rehearse heavy live playback while preview measurement, autosave and recording run; check latency/dropouts,
  memory headroom and the 50 ms reference ramp on the real unit. The preview worker uses CPU 0 at background priority.
- [ ] Check real card write/full/removal failures using disposable data; desktop injected failures cannot establish
  the card filesystem's behavior under power loss.
- [ ] Listen to A/B at 0:16.27 and 0:32.54, C with bass, and matched pre/post-master returns at 1:04.37 and 4:21.92.
  Evaluate REESE THROW and sweep return by ear before changing musical defaults.
