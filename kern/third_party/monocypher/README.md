# Monocypher 4.0.2

Vendored unchanged from https://github.com/LoupVaillant/Monocypher at tag 4.0.2 (`src/monocypher.{c,h}`,
`src/optional/monocypher-ed25519.{c,h}`, `LICENCE.md`). Dual licence: 2-clause BSD or CC-0; KERN uses it under the
BSD licence (MIT-compatible).

KERN uses it for one thing: **Ed25519 signatures and SHA-512** in the card updater (`kern/update/`,
docs/concept/52-online-update.md). It is compiled into `kern-fetch` (on the card) and `kern-sign` (on the
release maker's PC), never into the engine or the UI.

| File | SHA-256 at vendoring |
|---|---|
| monocypher.c | 02174117935699d418443c75a558a287deb06ef8cf7c1adced61d9047d2f323d |
| monocypher.h | fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3 |
| monocypher-ed25519.c | 97d581639dfa72be08a6d57deb7d79b736be001cb416819cab196d22559d242b |
| monocypher-ed25519.h | 3a3035181f991a158d0e1c7567258f0bae8ba0f1f23c5512b4a1db1b3c9730ce |
