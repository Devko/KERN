# ADR-0013: KERN updates itself over the network from signed releases

- Status: Accepted (2026-12-14, decided by the project owner: an online update, a static site at kern.einblick.dev on Cloudflare Pages, one page to pick a STABLE or a DEV line)
- Details: [54](../54-online-update.md)

## Context

Updating the card needed SSH to the Force (the recipe now in [UPDATE.md](../../guides/UPDATE.md)). The owner wants players to update without SSH, so that
KERN-mode SSH can stay off for them, and does not want players bothered by minor builds
([BACKLOG SE10](../../BACKLOG.md)).

## Decision

1. **KERN fetches its own releases**: `kern-fetch` (HTTP and HTTPS, Mbed TLS) asks a manifest URL on a server
   of the owner's, over the network the Force is already on. Nothing about Wi-Fi changes (Wi-Fi stays
   status-only, [23](../23-settings.md)); nothing touches the eMMC.
2. **Trust is KERN's own release key** (Ed25519, Monocypher). The public key ships on the card; the private
   key stays offline with the owner. A release is a manifest plus a tar of the card's `KERN/` folder, signed
   over the manifest bytes; the manifest holds the archive's SHA-512. TLS protects the transport and is not the
   trust anchor. No Akai key, signature or update path is involved.
3. **Two channels**, STABLE (default) and DEV (opt-in in SETTINGS). STABLE only gets promoted DEV builds
   (same archive, re-signed manifest). There is no automatic check: the player presses CHECK.
4. **Staged, then swapped on confirm**: `KERN.new` is complete before anything moves; the swap happens at a
   restart the player asked for, with the transport stopped; the old build stays as `KERN.old-<id>`; a new
   build that does not confirm within 30 s of running is swapped back at the next start.
5. **The card only.** The updater replaces `KERN/` and `KERN-DATA` bookkeeping. A release that needs a newer
   starter or firmware is refused with a short reason; the starter install stays the owner's manual eMMC write
   (ADR-0007).
6. **SSH is off by default for players**; dev SSH stays an opt-in with the player's own key.

## Consequences

- Two small C tools and one sh script join the card; Monocypher and Mbed TLS join the third-party list (both
  permissive).
- The owner must create and guard the release key, and host the service ([54 §10](../54-online-update.md#10-assumptions-and-open-items)).
- A power cut in the millisecond between the two renames of a swap is the one way to lose a running `KERN/`
  (A145); the card can be rebuilt from INSTALL.
