# Contributing

KERN is a standalone groovebox for the Akai Force: C++20 engine and touchscreen UI, run from an SD card.
Read [README.md](README.md) first, then [kern/README.md](kern/README.md) for the code layout and build, and
[docs/concept/HANDOVER.md](docs/concept/HANDOVER.md) for the state of the project and its rules.

## What this project does not do

These are the author's fixed limits. A pull request that touches them will be closed without review.

- No work on Akai's bootloader, kernel, kernel command line, drivers, firmware or update signing, on its
  autorun checks and signed packages, on the authentication between Linux and the surface microcontroller, or
  on MPC's "Load Untrusted OS". Not as research, not as a proposal, not as a workaround.
- The stock Force stays intact. KERN runs from the SD card; the only write to internal storage is the starter
  install ([ADR-0007](docs/concept/adr/0007-boot-integration.md)).
- No Akai binaries, firmware, samples or other factory content in the repository, in test data, in a pull
  request description or in an issue attachment. This includes memory dumps and files copied off a Force.
- No dependency on MockbaMod or any other third-party patch of the Force's system.

## Before you open a pull request

- Open an issue first for anything larger than a fix, so the design can be agreed. The feature backlog is
  [docs/BACKLOG.md](docs/BACKLOG.md); the design documents are in [docs/concept](docs/concept/README.md).
- Facts about the device carry a source tag, `[V:S#]` (source listed in `docs/concept/README.md`) or `[A##]`
  (assumption, listed in `docs/concept/ASSUMPTIONS.md`). Do not state an assumption as a fact.
- After editing docs: `python docs/tools/check_docs.py` must report 0 problems.
- Tests: see [kern/README.md](kern/README.md) (`make test` in `kern/`). Audio code does not allocate, lock or
  block on the audio thread.
- Device output you paste (probe logs, `dmesg`, `journalctl`) must be redacted first: IP and MAC addresses,
  UUIDs, serial numbers, host name, Wi-Fi names and passwords. Use the redaction in `spikes/probe/force-probe.sh`
  as a reference.
- Usability of the Force's own controls comes first: every function goes on the buttons, pads and knobs
  following their printed labels ([08](docs/concept/08-interaction-model.md),
  [ADR-0010](docs/concept/adr/0010-control-grammar.md)).
- Prose is plain and technical, no marketing language.
- No GitHub Actions or other hosted CI runners.

By contributing you agree that your work is licensed under the [MIT licence](LICENSE).

## About the two repositories

Development happens in a private repository and is published here as squashed commits, filtered by
[docs/tools/public-export.txt](docs/tools/public-export.txt). Accepted pull requests are applied to the private
repository and arrive here with the next sync, credited to you in the commit message.
