# SM32 · Read-only expansion discovery

Use this only for your own material. This is a probe for the owner, separate from the KERN card build. It never writes a file on the device. It does not open audio, projects, packages or sample references. No network connection is initiated by the script.

## Run without installing anything

Use an existing authorized connection. In PowerShell, from this folder, replace FORCE with your usual SSH host alias. The script runs from standard input. No copy of the script is needed on the device.

```powershell
Get-Content -Raw -Encoding ascii .\probe.sh | ssh FORCE 'sh -s -- discover'
```

Discovery checks only a short list of candidate folder names under /media, /mnt and /data. Output masks volume labels. The candidates are hypotheses. No match does not establish that there are no expansions. If the owner knows another location, the inventory mode also accepts an absolute directory. Use a single pack directory and avoid selecting an entire drive.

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

## What comes next

Run `python3 spikes/sm32/test_probe.py` on a Linux host. The fixtures are handwritten dummy data created in a temporary directory. No hardware run is claimed.

Wait for the redacted structure before mapping real fields. Keep the existing writable KERN sample browser root separate. A future external source must prevent rename, deletion, factory writes and path escape, including through symlinks. Resolve the same external path at project reload and report MISSING when absent. Never embed expansion content.

The current SAMPLER has 16 zones per track and a 95-byte relative path limit. MULTI supports key and velocity ranges. Per-pad tuning, level and pan currently belong to RACK. Before implementing imports, check program size and layer needs against these constraints, handle unsupported kits explicitly and avoid partial assignment. Any change to the saved format requires a separate decision. See `kern/core/sample_data.hpp`, `kern/machines/sampler.cpp`, `kern/engine/storage_samples.cpp` and `kern/engine/samples_engine.cpp`. Projects (.xpj) are outside SM32.
