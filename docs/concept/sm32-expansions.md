# SM32 · Read-only expansions

Use ordinary, unprotected programs and WAVs from packs you own. Signed, locked,
encrypted and other unsupported formats are out of scope. The index checks the
header to classify candidates. A listing does not establish licensing or guarantee
that the full program will load. KERN does not import projects (.xpj), effects
chains or proprietary synthesis engines.

## Find and try sounds

1. Select a **SAMPLER** track, press **SHIFT + LOAD** and tap **EXPANSIONS**.
   KERN scans `Samples/USB/<volume>/Expansions/<pack>` on the storage thread.
   This includes the internal drive when mounted there. Use **RESCAN** after
   changing media. The ordinary folder browser remains available.
2. Choose **DRUMS**, **KEYS** or **SAMPLES**. Swipe vertically or use PREV and NEXT.
   **SEARCH** matches part of a filename, ignoring ASCII case. Use the pack
   arrows to narrow results to a single drive and pack. Tap its name to clear
   the pack filter. Search and pack filters also apply to favorites and recents.
3. **+ FAV** saves up to 128 relative paths in `KERN-DATA/ExpansionFavourites.txt`.
   The 32 recent sounds and search index last for this session. Missing favorites
   can reappear when the volume returns and you rescan.
4. Tap a row and play pads. With transport stopped, use **GROOVE** and then
   **PLAY GROOVE** to audition a phrase. AUTO plays a drum pattern or triads.
   HOUSE, BREAKS and HIP HOP use the first four populated drum notes. CHORDS,
   BASS and MELODY follow project harmony and fit keygroup octaves. Inapplicable
   choices fall back to AUTO. Single WAVs play once.
5. With transport running, the current sequence plays through the preview map.
   The displayed preview trim uses approximate RMS matching, limited to −12 to
   +6 dB. It never writes a trim into the project.
6. **ASSIGN TRACK** replaces the sample map while stopped. During playback,
   **ASSIGN NEXT BAR** ends preview and restores the original map until the
   audio block containing the next bar line after loading. Stopping commits
   a ready change. **CANCEL** or leaving the page clears a pending switch.
   Assignment keeps the pattern and track controls. A failed load leaves
   the current map intact.

## Play and edit

- Drum programs use four colored 4×4 banks. A and B occupy the bottom left and
  right, C and D the top left and right. Empty pads stay dark. UP and DOWN
  switch between the two pages when the upper banks have sounds. The pad map
  sets MIDI notes. The fallback begins at 36. Matching velocity layers play
  together as one-shots. A positive mute group chokes other notes in that group.
- Outside preview, play a drum pad and adjust TUNE, FINE, LEVEL, PAN, DECAY or
  CHOKE with the on-screen buttons. CHOKE zero inherits the program group.
  To change a layer, select the pad first, choose a WAV under SAMPLES and drag
  VEL or use the adjacent buttons. **REPLACE NOTE** replaces velocities from
  that threshold through 127. Lower hits keep the original layers. **RESET PAD**
  removes both mix edits and the replacement on that note.
- Keygroups use the existing SAMPLER and a chromatic keys layout in fourths.
  Note ranges and velocity select layers. RootNote is interpreted as 1–128.
  Zero or missing uses the WAV root, then MIDI 60. Key tracking, tuning,
  gated release, WAV loop points and normalized volume ADSR are supported.
  Envelope timing and gain are approximations pending a hardware comparison.
  Bass creation looks for playable octaves in the keygroup. Auditioning and
  assigning alone do not rewrite notes outside a new instrument's range.

## Shape and reuse a sound

- Tap **EDIT PAD** or **EDIT KEYS**. Drag a value horizontally or use + and −.
  Keys share one set of controls across the instrument. FILTER darkens as you
  raise it. ATTACK and RELEASE at zero keep the original settings. SEND B adds
  a pre-insert mono reverb send and is unavailable during frozen playback.
- START, LOOP IN and LOOP OUT use 0–127 positions within the source. LOOP OUT
  zero disables the override. Keep the end after the start. Edits never rewrite
  the WAV. MODE defaults to LAYER. ROUND ROBIN cycles through layers matching
  the velocity. RANDOM chooses one of those layers on each hit.
- For keygroups, ART. offers DEFAULT, SHORT, SUSTAIN and SOFT. EXPRESSION
  increases velocity sensitivity. Use RESET KEYS to return to the program.
- Under **USER KITS**, choose one of 32 slots and **SAVE TRACK**. The name
  comes from the program filename. Confirm a replacement within four seconds.
  Stop transport to **LOAD TO TRACK**. A slot references a drum or keygroup
  XPM and its overrides, including replacement WAV paths. It excludes the
  sequence, mixer and insert effects. The card files in `KERN-DATA/Kits/`
  use a versioned KERNKIT header, sparse records and checksum. Loading a broken
  slot or missing sound leaves the current assignment intact.

## Storage and sound

- [Discovery notes](../../spikes/sm32/README.md) record the folder and field structure
  seen on the Force. No pack material is part of this repository.
- The storage thread reads a bounded drum and keygroup XML subset (2 MiB maximum). It accepts up
  to 128 instruments with four layers per instrument. Program, instrument and layer
  gains multiply, pan offsets add about a centre of 0.5 and tuning adds in semitones
  and cents. These are working interpretations pending on-device comparison.
- A SampleFile reference must be relative. When it is empty, the reader uses
  SampleName with a WAV extension. It prefers a match beside the program, then an
  explicit pack-relative path, then a unique filename within that pack. Letter case
  is ignored for ASCII. Symlinks and traversal are refused. Duplicate fallback names
  and missing samples cancel assignment. Lookup is bounded to 32,768 entries and
  ten directory levels.
- The program uses a single bank slot. Loaded layers share each unique WAV in that
  kit. Each trigger checks at most four layers and uses the existing eight-voice
  SAMPLER budget. The storage thread reclaims the whole kit when its voices finish.
- The sample table stores the program path. An optional `XPAD` chunk per edited
  note stores mix values, velocity threshold and optional relative WAV path.
  Edits with sound shaping use the optional
  `XPS2` record with ten extra control bytes. Note 128 identifies the global
  keygroup controls. Up to 256 overrides share the project's existing sample path budget. Edits
  belong to the assigned program on that kit and track. Save before replacing
  the program if you want to recall those edits later. No expansion audio or
  program XML is embedded. Reopening requires the same volume and files.
  Missing media triggers the usual MISSING message.
- The index visits up to 131,072 directory entries, checks up to 4 KiB of XML
  header and pages results in groups of 128. Direct paths must fit 95 bytes.
  Longer WAV paths inside a program can still resolve.
- Shared memory uses layout 86 and view 81. Build engine, surface and UI together.

## Read-only hardware inventory, 2026-12-16

The running Force reported shared layout 83, before expansion playback. A
filename-only walk counted 57 folders containing programs, 3,408 XPM names and
30,145 WAV names in 6.83 seconds. Eight program and 171 WAV paths exceeded the
direct path limit. These counts establish neither support nor load speed.

A separate warm-cache WSL run with hand-created files at that scale found 3,400
programs and 29,974 WAVs. Median index time was 112 ms across five scans, with
about 3.8 MiB additional resident memory. These are desktop observations only.

## Verification checklist

- [x] Exercise name and pack filters, favorites after restart, slot validation
  and corruption, missing samples, queued cancellation and commit, keygroup
  shaping after save and reopen, layer rotation, sends and loop release.
- [ ] Verify on the integration card that rapid search and rescan leave audio
  stable, live switches land on the downbeat, CANCEL restores the previous sound
  and saved slots and favorites survive a restart.

- [x] Handwritten drum XML, bad fields, inactive layers and invalid documents in
  `test_xpm`. Synthetic note, velocity, tuning, pan and voice tests in `test_sampler_xpm`.
- [x] Touch and wheel selection in `test_ui_browser` and `test_surface_browse_samples`.
  Assignment, failure preservation, capture and read-only checks in `test_engine_samples`.
- [x] In `test_engine_expansion`, save and load a synthetic kit, render non-silent audio,
  remove its pack and reload. Check missing audio, duplicate names, symlinks,
  long member paths, memory retirement and rejection of partial kits.
- [x] Check indexing, keygroup ranges, pad banks, preview cancellation during
  loading, playing-pattern preview, bass generation and pad edit persistence with
  synthetic programs. Confirm unused replacement paths can be reclaimed.
- [ ] Check keygroup note boundaries, pedal sustain, release and loop points on
  real hardware. Compare preview and assigned levels, test pad colors, choke,
  velocity thresholds and rapid kit changes while playing.
- [ ] On the Force after the owner's integration build, compare pad order, velocities,
  gain, pan and tuning against a known plain kit. Time browsing and loading on a large
  drive. Rehearse rapid hits under load and check CPU headroom and audio dropouts.
- [ ] Save to the KERN card and reopen with the pack available, then with the pack
  unavailable using safe media handling. Confirm MISSING, restore the pack, reopen,
  and verify no expansion file changed.
