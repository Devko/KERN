# KERN: rules for Claude

Read [docs/concept/HANDOVER.md](docs/concept/HANDOVER.md) first: where the project stands, the owner's rules in
full (§2), what is next. The short version:

- **Never** research, propose or touch Akai's bootloader, kernel, kernel command line, drivers, firmware or update
  signing, autorun checks, signed packages, the Linux-to-surface-MCU authentication, or MPC's "Load Untrusted OS".
- The stock Force stays intact; KERN runs from the SD card. The only eMMC write is the starter install
  (ADR-0007). Never redistribute Akai binaries or content. Do not depend on MockbaMod.
- The project is **KERN**. STRATA is the older project whose code is harvested; never call KERN STRATA.
- KERN is in **beta** and says so wherever it presents itself (README, INSTALL.md, the update site, release notes). It is built code, not a concept: the device MVP has run on a Force since 2026-12-12 ([ADR-0011](docs/concept/adr/0011-device-mvp.md)),
  cards are built from `kern/`, and the unit updates itself from signed releases ([ADR-0013](docs/concept/adr/0013-online-update.md)).
  Production code lives in `kern/`. A spike still answers one question, in `spikes/<name>/` with a README.
- Tag statements about the world `[V:S#]` (source in docs/concept/README.md) or `[A##]` (docs/concept/ASSUMPTIONS.md).
- **Ask the owner** before any decision that is expensive to reverse, and before anything invasive on the Force:
  stopping MPC, writing to the eMMC, installing the starter. Invasive spikes follow
  [05 §8](docs/concept/05-dev-workflow.md#8-spikes).
- Device access: [05 §4](docs/concept/05-dev-workflow.md#the-owners-force-today). Redact device output before
  storing it.
- Tight technical prose, no marketing language. Usability of the Force's controls matters most to the owner.
- After editing docs: `python docs/tools/check_docs.py` must report 0 problems.
