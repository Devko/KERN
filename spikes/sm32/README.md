# SM32 · Read-only expansion discovery

Use this only for your own material. This is a probe for the owner, separate from the KERN card build. It never writes a file on the device. It does not open audio, projects, packages or sample references. No network connection is initiated by the script.

## Run without installing anything

Use an existing authorized connection. In PowerShell, from this folder, replace FORCE with your usual SSH host alias. The script runs from standard input. No copy of the script is needed on the device.

```powershell
Get-Content -Raw -Encoding ascii .\probe.sh | ssh FORCE 'sh -s -- discover'
```

Discovery checks candidate folder names under /media, /mnt, /data and the existing KERN-DATA/Samples/USB volume mounts. It does not mount drives or change their access mode. Output masks volume labels. The candidates are hypotheses. No match does not establish that there are no expansions. If the owner knows another location, the inventory mode also accepts an absolute directory. Use a single pack directory and avoid selecting an entire drive.

```powershell
Get-Content -Raw -Encoding ascii .\probe.sh | ssh FORCE "sh -s -- inventory '/media/VOLUME/Expansions/PACK'"
```

Inventory counts .xpm and .wav filenames at most six levels deep, on the same filesystem, without following symbolic links. It does not open those files or establish whether they are usable. The examples use placeholders. Use only a trusted literal path without apostrophes, shell escapes or control characters.

**Do not pass signed, encrypted, licence-locked or uncertain material to plain mode.** Mark it as "not supported" and skip it. The probe does not attempt to detect, inspect or interpret protection. Only if you already know one program is ordinary unprotected XML, use its absolute path on the device.

```powershell
Get-Content -Raw -Encoding ascii .\probe.sh | ssh FORCE "sh -s -- plain '/media/VOLUME/Expansions/PACK/PROGRAM.xpm'"
```

Plain mode reads that one regular file, limited to 1 MiB, and prints an allowlisted structural summary. It reports names of recognized fields, nesting, value kinds and counts. Unknown names become question marks. It drops actual values, paths and filenames. Its deliberately small grammar rejects declarations such as DTDs, comments, and unsupported or malformed input. It never follows references. It is not a general XML validator. Use `sh probe.sh unsupported` for the skip note without passing a filename.

Review the output before sharing. Send only the candidate patterns, counts and schema summary. Omit the command line, terminal prompt, SSH diagnostics, owner names, volume labels and pack names. Never attach expansion files, screenshots of paths or raw XML.

## Force observation, 2026-12-16

On the owner's running KERN system the internal drive was already mounted read-only beneath
`/run/kern/card/KERN-DATA/Samples/USB/<volume>`. Its root Expansions directory had 58 immediate
subdirectories. A six-level inventory counted 3,408 XPM and 30,145 WAV filenames. The separate
/media candidate was a different volume. The names alone do not establish format, licence status
or playability. The inventory opened no program or audio file.

Of those WAV paths, 171 exceeded the 95-byte project limit relative to Samples, with a maximum
of 122 bytes. Never truncate a path or substitute a basename. Check for an exact representable
reference before assigning a kit. Discuss any on-disk change before implementation.

## Redacted program check and importer implications

A separate owner-authorized check found a readable XML program on the Force. A BusyBox awk
error in closing tag handling first produced a misleading unsupported result. Reproduced
with handwritten XML on the device and verified the corrected parser there.

- The MPCVObject root contained Version and Program. The program had 128 numbered instruments,
  512 numbered layer slots and 128 numbered pad-to-note entries. A slot count does not tell
  us which layers actually play.
- Volume, pan and coarse/fine tuning occurred at program, instrument and layer levels.
  Layers also carried active status, velocity endpoints, sample offsets, root note and key tracking.
- All 512 SampleFile fields were empty. 53 SampleName fields contained text. No sample values,
  paths, audio or original XML were collected. The check did not establish the playing pad count,
  tuning units or gain curves.

[MPFree's factory reader](https://github.com/jferments/mpfree/blob/0a14a2f98136c4ca8a849bb56a6596d8771ed320/rust/mpfree-factory/src/xpm.rs)
compares direct and note-based mappings for 16 pads and uses the first active sample per instrument.
Its resolver can look for a WAV beside the program by sample name and fall back to a case-insensitive
filename index. [Its keygroup reader](https://github.com/jferments/mpfree/blob/0a14a2f98136c4ca8a849bb56a6596d8771ed320/rust/mpfree-mpc-import/src/xpm.rs)
retains layer ranges. For KERN preserve all active velocity layers, constrain resolution to the same
expansion and report unresolved duplicates instead of guessing. Empty SampleFile alone is insufficient
to mark a sample missing.

## Public writer example

The [mpckitcreator writer](https://github.com/BlackCursive/mpckitcreator/blob/main/templates.py)
illustrates a drum program with numbered instruments and layers, separate tuning controls,
velocity limits and a sample name even when the file field is empty. The handwritten test
checks those field names and redaction. This describes one writer only. Sample lookup and gain conversion still need playback verification.

## Implementation

See [the SM32 workflow](../../docs/concept/sm32-expansions.md) for kit assignment and hardware checks.

Run `python3 spikes/sm32/test_probe.py` on a Linux host. The fixtures are handwritten dummy data created in a temporary directory. The host tests use no owner files.

Keep the existing writable KERN sample browser root separate. An external source must prevent rename, deletion, factory writes and path escape, including through symlinks. Resolve the same external path at project reload and report MISSING when absent. Never embed expansion content.

The current SAMPLER has 16 zones per track and a 95-byte relative path limit. MULTI supports key and velocity ranges. Per-pad tuning, level and pan currently belong to RACK. The importer keeps the kit in one bank slot and stores its program path. Any change to the saved format requires a separate decision. See `kern/core/sample_data.hpp`, `kern/machines/sampler.cpp`, `kern/engine/storage_samples.cpp` and `kern/engine/samples_engine.cpp`. Projects (.xpj) are outside SM32.
