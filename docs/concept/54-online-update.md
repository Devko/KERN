# 54: Updating KERN from the unit (SE7, SE10)

Read after [ADR-0007](adr/0007-boot-integration.md) (what is on the eMMC and what is on the card) and
[23 §7](23-settings.md#7-card-updates). The owner asked on 2026-12-14 whether an online update would make sense:
it lets a player update KERN without a computer, and so **without SSH**, which then stays off for everyone but a
developer. Decision: [ADR-0013](adr/0013-online-update.md). Code paths are relative to `kern/`.

## 1. What a player sees

The Force must be on Wi-Fi joined in MPC; KERN in its own mode then resolves names and reaches the internet through connman [A143]. SETTINGS (MENU pad 3) > CARD, five actions under the BUILD, FREE and UPDATE readings, and UPDATES under SYSTEM. BUILD leads with the version label of a build that came from a release (`v0.01 3f2a9c1d`; `install/RELEASE`, read once at start) and shows the build id and date for a card that did not:

| Row | Does |
|---|---|
| UPDATE (reading) | `NOT CHECKED`, `CHECKING`, `UP TO DATE`, `0.3.0 NEW`, `DOWNLOAD 45 %`, `0.3.0 READY`, `UPDATED 0.3.0`, or why not (`NETWORK`, `SIGNATURE`, `NEW STARTER`, `OLD FIRMWARE`, `SPACE`, `CORRUPT`, `DID NOT START` ...) |
| CHECK | Asks the update server for the newest release of the chosen channel. Changes nothing |
| DOWNLOAD | Fetches it, checks KERN's signature, unpacks it next to the running build as `KERN.new/`. Still changes nothing |
| INSTALL | Transport stopped. The project is autosaved, KERN restarts and starts the new build. The old build stays on the card |
| PREVIOUS | Transport stopped. The same restart onto the build INSTALL replaced; the build left becomes `KERN.new/` again, so it is a switch both ways |
| FROM STICK | The same without a network: a release in `KERN-DATA/Update/` or in `KERN-UPDATE/` on a USB stick |
| UPDATES (SYSTEM) | The channel: STABLE (default) or DEV, §4 |

Every action is push twice, as the other actions are. Nothing runs by itself: **KERN never contacts a server
unless the player pushes CHECK** (no timer, no check at start, no phoning home), so a minor release never nags.
INSTALL and PREVIOUS refuse with the transport running or recording (a toast says so). The reading refreshes every
2 s while the page is open and while a run is going; the section list shows `0.3.0 NEW` or `READY` in the queue
colour on CARD, so a waiting update is visible without opening it.

## 2. The trust model

A release is genuine because **KERN's own release key signed it**. Nothing of Akai's is involved: no firmware,
no update signing, no autorun.

| Piece | What it is |
|---|---|
| Key | Ed25519 ([Monocypher](../../kern/third_party/monocypher/README.md), BSD-2 / CC-0). The private key (`kern-sign keygen`, 32 bytes as hex) lives offline with the owner: never in the repository, never on the server, never on a card. The public key is `KERN/share/update/release.pub` on every card (built from `kern/update/release.pub` in the repository) |
| Manifest | `manifest.json`, one flat JSON object: `format` 1, `product` kern, `channel`, `seq` (the release number), `version`, `date`, `kern_id`, `archive`, `size`, `sha512`, `files`, `starter_abi`, `min_fw`, `notes`, and `promoted_from` for a promoted release. Parsed strictly (`update_common.c`): no nesting, no duplicate keys, nothing after the object |
| Signature | `manifest.json.sig`: 128 hex digits, Ed25519 over `"kern-release-v1\n"` and the manifest's exact bytes. The prefix keeps a KERN signature from being valid for anything else |
| Archive | `kern-<seq>.tar`: the card's `KERN/` folder plus `install/RELEASE` (`seq=`, `version=`). Its SHA-512 and size are in the signed manifest, so the signature covers the archive |

What each check stops:

- **Signature**: a hacked server, a man in the middle, a captive portal. Nobody without the key makes a release a card installs.
- **SHA-512 and size**: a truncated or swapped archive. Checked while downloading; a mismatch deletes the file.
- **`seq` must be larger than the running build's**: replaying an old release (a rollback attack) or sidegrading. A card installs only forward; going back is PREVIOUS, the player's own act.
- **`starter_abi` must equal the installed starter's** (`install/STARTER_ABI`): the starter on the eMMC refuses a card whose ABI differs ([ADR-0007](adr/0007-boot-integration.md)), so such a release is `NEW STARTER`, never installed. That needs the starter install again, by hand, and is the owner's call (it is the one eMMC write).
- **`min_fw`**: a release that needs a newer Akai firmware build than the Force has is `OLD FIRMWARE`.
- **The archive is read before it is unpacked**: only plain files and folders, no absolute or `..` names, no links; the unpacked tree must hold the files a card needs, `sh -n` must accept `kern-launch` and `kern-update`, and `install/RELEASE` must carry the manifest's `seq`.
- **A manifest of another channel** than the folder it came from is refused (`WRONG CHANNEL`), so DEV cannot pass for STABLE.

TLS is on top, for privacy and against a portal's page, not for trust: `kern-fetch` checks the server's
certificate against `KERN/share/update/roots.pem` (Let's Encrypt, Google Trust Services, SSL.com and Sectigo: the authorities Cloudflare issues from) and the host name in the URL; TLS 1.2 or
1.3 (Mbed TLS 3.6 LTS, Apache-2.0, built by `tools/build-mbedtls.sh` from a pinned tarball; nothing older than 1.2); the handshake and a 5 MB download are expected to take seconds and about a minute on the Force [A146]. A lapsed certificate stops updates, it cannot make a bad release acceptable. The
certificate's time is checked against the Force's clock, but never earlier than 2026-12-01 [A144].

**Key rotation** needs no mechanism: a release signed by the old key may carry a new `share/update/release.pub`.
`release.sh` refuses a build whose `release.pub` is not the public half of the key that signs it, because a card that
installed such a release could not verify the next one. **A lost private key** is the one unrecoverable case: the
cards would need a new `release.pub` by hand (a card reader), the same as before there was an updater. Keep two copies.

## 3. Release tooling (the owner's PC)

```sh
cd kern
make update-tools                                      # build/host/kern-sign and kern-fetch
build/host/kern-sign keygen ~/keys/kern-release.key update/release.pub      # once; commit release.pub, never the key
sh tools/build-mbedtls.sh force && make TARGET=force dist
sh update/release.sh --card build/force/card --key ~/keys/kern-release.key \
    --seq next --version 0.3.0-dev1 --channel dev --out build/release --notes "FX fixes"
sh update/card-zip.sh --out build/release --channel dev --key ~/keys/kern-release.key   # the first-install zips (§11)
sh update/server/publish.sh --deploy build/release     # kern.einblick.dev: DEV is live
sh update/release.sh --promote 12 --from dev --channel stable --key ~/keys/kern-release.key --out build/release
sh update/server/publish.sh --deploy build/release     # STABLE is live
```

Without `kern/update/release.pub` the card builds with a warning and no release key: the updater reports `NO KEY`
and every action refuses. The owner creates the key once ([§10](#10-assumptions-and-open-items), UP1).

## 4. Channels

Roland's ask of 2026-12-14: do not bother players with minor updates. The server holds one folder per channel:

| Channel | Gets | For |
|---|---|---|
| `stable` (default) | Only releases that were **promoted**: built as DEV, tested, then moved by `release.sh --promote N --from dev --channel stable` | Players |
| `dev` | Every build the owner publishes | The owner, testers; opt-in with SETTINGS > SYSTEM > UPDATES = DEV |

- **One release number** for both channels, and the only thing cards compare. DEV 12 promoted to STABLE is STABLE 12; a STABLE card on 9 goes to 12 and skips 10 and 11, which never reached it.
- **Promotion does not rebuild.** It copies the DEV archive into `stable/` and writes a new manifest (`channel: stable`, `promoted_from: dev`, the same `sha512`) signed again, so what players get is byte for byte what was tested. A channel only moves forward: promoting a release at or below STABLE's current number is refused.
- A DEV card sits at or above STABLE, so it is `UP TO DATE` on STABLE until STABLE passes it; switching a DEV card back to STABLE never downgrades it (PREVIOUS is for that).
- The setting is the rig's (`session.cfg` `update_channel=`, RESET puts it back to STABLE). The engine hands it to `kern-update` as `KERN_UPD_CHANNEL`; `KERN-DATA/update/channel` does the same over SSH.
- **Quiet by construction**: no automatic check on either channel (§1). An optional check at start, STABLE only, with one toast a day, is UP6 and not built.

## 5. On the card

| File | What |
|---|---|
| `KERN/bin/kern-fetch` | C, one binary (`update/kern-fetch.c`): `get` (http/https, redirects to the same or a better scheme, chunked bodies, size cap, streaming SHA-512, progress), `verify`, `field`, `sha512`. The Force has no `curl` or `wget` [V:S12 "Libraries"]. Needs only libc; Mbed TLS is linked in (`tools/build-mbedtls.sh`, Apache-2.0). Refuses `https` to `http` redirects, compressed bodies, user info in URLs and IP-literal hosts for TLS |
| `KERN/bin/kern-update` | POSIX sh (BusyBox ash, applets as in [A147]), `update/kern-update.sh`: `check`, `stage`, `scan`, `stage-local DIR`, `apply`, `rollback`, `discard`, `status`, and the two `kern-launch` calls `boot` and `confirm` |
| `KERN/share/update/{release.pub,roots.pem}`, `KERN/install/update-url` | The key, the CA roots, the server's base address (`https://kern.einblick.dev`; the channel is appended). A card can override the address with `KERN-DATA/update/url` and add roots in `KERN-DATA/update/roots.pem` |
| `KERN-DATA/update/` | `state` (what the engine reads), `pct`, `apply` / `rollback` / `trial` request files, `dl/` (a download in progress), and `KERN-DATA/logs/update.log` |

The updater changes only the card's own folders: `KERN/` (by renaming), `KERN.new/`, `KERN.old-<id>/`, `KERN.failed/`
and `KERN-DATA/update/`. Never the eMMC, never Akai's files. `KERN.new` is a complete, validated tree or it does not
exist: the unpacking happens in `KERN.new.up/` and a rename names it last.

## 6. The swap and the way back

`INSTALL` runs `kern-update apply`, which only writes `KERN-DATA/update/apply` after validating `KERN.new/` once more.
The engine then ends with **exit status 11** (autosave on the way out, as for the power key). `kern-launch` sees 11,
stops the UI, and starts itself again; at every start in force mode it first runs `kern-update boot`:

1. **A trial that never confirmed** (`update/trial` exists): the build swapped in last time did not run 30 s with the engine and the UI up. `KERN/` becomes `KERN.failed/`, `KERN.old-<id>/` becomes `KERN/`, state `ROLLED_BACK` (`DID NOT START`), and kern-launch starts the old build.
2. **`update/rollback`** (PREVIOUS): `KERN/` becomes `KERN.new/`, and the build the swap recorded in `KERN-DATA/update/prev` (a `KERN.old-<id>` folder) becomes `KERN/`. Without a usable record the newest `KERN.old-*` by modification time is taken (the ids are hashes, so their names say nothing about order). `prev` is cleared after the switch.
3. **`update/apply`** (INSTALL): the older `KERN.old-*` folders are deleted, `KERN/` becomes `KERN.old-<id>/` (the id is the first word of `kern.id`), `KERN.new/` becomes `KERN/`, the old folder's name is written to `update/prev`, and `update/trial` is written. `kern-update boot` exits 10: kern-launch starts the build that is now `KERN/` (the new script, `exec`).

Thirty seconds into a healthy run `kern-launch` calls `kern-update confirm`, which ends the trial (state `APPLIED`).
A build whose engine crash-loops ends kern-launch (status 3), the starter hands the Force back to MPC, and the
next boot with the card in swaps back; a player who powers off within 30 s of INSTALL gets the old build at the next
start, which costs nothing but the wait. One generation of fallback is kept; a second INSTALL deletes the one before.

**The residual risk** is the instant between the two renames of step 3 (milliseconds). A power cut there leaves a
card with no `KERN/`: the starter boots MPC, which is the safe state, and KERN is back when `KERN.old-<id>` is
renamed to `KERN` on a PC [A145]. `INSTALL` should not be pushed while the Force runs on a failing supply; the
project is autosaved either way, and KERN-DATA is never touched.

## 7. The engine and the screens

`core/settings.hpp` has the rows (`kUpdCheck` .. `kUpdLocal`, `kUpdChannel`) and the texts; `Cmd::Setting` carries
the action. `Engine::update_command` (audio thread) only decides whether a push makes sense now (no updater on
this card, a run is going, transport running for INSTALL and PREVIOUS, nothing downloaded) and hands one request to
the storage thread, which starts `kern-update` as a child process (`platform/posix/update_state.cpp`, `posix_spawn`,
nice 19, no terminal, `KERN_DATA` and `KERN_UPD_CHANNEL` in its environment) and reads `KERN-DATA/update/state`
every 2 s into `SysInfo.upd_*` (view 68 / layout 72). When `apply` or `rollback` ends well, the storage thread
tells `main`, which leaves its loop and returns 11. The desktop build has no `kern-update` beside it, so every
row reads `NOT HERE` (set `KERN_UPDATE_SCRIPT` to try it against a fake card).

The panel (`personalities/step/settings_page.cpp`) and the screen (`ui/app/settings.cpp`) treat the five rows as
actions like EXPORT: push twice, the OLED value says what a push does or why not (`NOTHING READY`, `NO OLD BUILD`).
The first run on the Force (2026-12-14) showed that "push twice" did not say what to push: on the screen an action is a
cell to hold, on the panel it is the JOG push. The foot now reads `push JOG twice` (`DEV:` or `STABLE:` before it on CHECK,
since the channel is set in another section), the screen's cell for CHECK names the line (`ASK THE SERVER: DEV LINE`), its
legend reads `HOLD THE CELL, OR PUSH JOG TWICE`, and when a step finishes the cursor moves on (CHECK to DOWNLOAD, DOWNLOAD to
INSTALL) if it is still on the row that ran.

## 8. The server

A static site on Cloudflare Pages at **kern.einblick.dev**, deployed by hand with wrangler from the owner's PC like
the STRATA card builder (strata.einblick.dev); the repository is not connected to Cloudflare
([`kern/update/server/README.md`](../../kern/update/server/README.md)). It has three pages (`site/build.py` makes them from `site/src/`
and INSTALL.md): the home (what KERN is, the three install steps, the no-warranty notice), the **install guides** at `/install/` and `/install/shell/`
(INSTALL.md and INSTALL-SHELL.md rendered, so the site and the repository carry one text), and `/releases/` where a visitor picks STABLE or DEV and
sees that line's release (version, number, notes, size, hash, the three files) and the first-install zips, plus the files a card
downloads: `<channel>/{manifest.json, manifest.json.sig, kern-<seq>.tar}` and `release.pub`. `publish.sh`
assembles the site from `release.sh`'s output, checks every manifest against `release.pub` and deploys. The page
needs no script beyond the one in it and the files need no Function. The site holds nothing secret and a hacked
site, account or DNS can only withhold updates. Cloudflare's certificates come from several authorities, so
`roots.pem` carries the roots of Let's Encrypt, Google Trust Services, SSL.com and Sectigo [A148]. Nothing is
deployed from this repository's work; the owner creates the Pages project and the domain once.

## 9. Developer SSH stays off by default

KERN-mode SSH ([DEV-SSH.md](../guides/DEV-SSH.md)) already starts only when the card
holds `KERN-DATA/ssh/authorized_keys` and a host key, and `make dist` ships neither. What changes is the story told
to a player: the install needs root SSH once (Developer mode, switched off afterwards), and from then on **updates
need no SSH at all**; the "over the network by hand" recipe in [UPDATE.md](../guides/UPDATE.md) becomes the developer's route.

## 10. Assumptions and open items

| # | Open |
|---|---|
| A143 | After Wi-Fi is joined in MPC the Force in KERN mode resolves names and reaches the internet through connman; only the Wi-Fi link and SSH over it are measured [V:S22] |
| A144 | A certificate check at max(clock, 2026-12-01) is right for the Force's clock: synchronised in KERN mode, or not yet and then earlier than this build |
| A145 | Two `mv` renames on the card's exFAT, each followed by `sync`, take well under a second and a power cut between them is the only way to lose `KERN/` |
| A146 | Mbed TLS's client (1.2 or 1.3) completes a handshake with the owner's server on a Cortex-A17 in a few seconds and `kern-fetch` fits the update's 5 MB in about a minute on the Force's Wi-Fi |
| A147 | The Force's BusyBox 1.36.1 has the applets `kern-update` uses (`tar -tf/-tvf/-xof`, `find`, `df -Pk`, `awk`, `sort`, `cut`, `tr`, `head`, `sed`, `ls`, `mv`, `rm`, `kill`); the tests ran under Ubuntu's BusyBox 1.36.1, the same version |
| A148 | Cloudflare Pages serves `kern-fetch` like a browser: no bot challenge, an identity-encoded `.tar`, a certificate from one of the bundled roots over TLS, a release under 25 MiB |
| A149 | A Windows person can do the first install from the two zips alone: Explorer for the card and the `kern-starter` folder on it, Windows' own `ssh.exe` to run the starter from `/media/KERN` while MPC runs; only WSL's and Git Bash's OpenSSH with a `tar` pipe to `/tmp` is known to work with the Force |

Work:

| # | Work | State |
|---|---|---|
| UP1 | The release key: `kern-sign keygen`, commit `kern/update/release.pub` | Done 2026-12-14 (the private key stays offline) |
| UP2 | Hosting: the Pages project `kern-update`, the domain kern.einblick.dev, `wrangler login` and the first deploy ([server README](../../kern/update/server/README.md)) | Done 2026-12-14: kern.einblick.dev serves the page; v0.01 is on DEV, STABLE is empty |
| UP3 | One real run on the Force: CHECK, DOWNLOAD, INSTALL, PREVIOUS, a deliberately bad build (A143-A148) | Done 2026-12-14 on the owner's Force: v0.01 to v0.02 over the air (CHECK, DOWNLOAD, INSTALL, restart, trial confirm). PREVIOUS and a deliberately bad build still to run |
| UP4 | Tests: `update/tests/run.sh` (signatures, manifest parser, HTTP and HTTPS, release.sh, promote, channels, swap, trial rollback, kern-launch end to end, also under BusyBox ash), `test_engine_settings` | Done |
| UP5 | DISCARD (delete `KERN.new`) as a row; `kern-update discard` exists | Open |
| UP6 | A quiet check at start on STABLE only (once a day, one toast), off by default | Open |
| UP7 | Screens: a detail view with the release notes (`notes` is in the state file) | Open |
| UP9 | First-install zips (§11): `card-zip.sh`, `publish.sh`, the page; one run on a Windows PC with only the zips (A149) | Built; run **Owner** |
| UP8 | A signed `starter` update path (the one eMMC write) stays the owner's by hand; the updater only says `NEW STARTER` | By design |

## 11. First-install zips (UP9)

An update needs a card that already runs KERN. For the first card a player has had to build it in WSL ([BUILD.md](../guides/BUILD.md)),
copy it and type the starter commands. The release maker now also publishes the card as a download
([owner's pick, 2026-12-14](../BACKLOG.md): a prebuilt zip, no installer program).

| File (in `<channel>/` on the site) | What it is |
|---|---|
| `kern-card-<version>.zip` | `KERN/` (the release archive's files, so `install/RELEASE` and the release key are in) and `KERN-DATA/` (`kern/content`: the demo project). Extracted into the root of an exFAT card labelled `KERN` |
| `kern-starter-abi<N>-r<seq>.zip` | `kern-starter/`: `spikes/starter` without its `card/` folder, and `autorun.sh` at the zip's top level (`spikes/starter/zip/autorun.sh`). What INSTALL.md step 3 runs on the Force: unzipped onto the card, where Akai's Developer-mode autorun offers `autorun.sh` and it runs `install.sh --autorun` (the owner's YES is the confirmation, the log is `KERN-INSTALL-LOG.txt` on the card, PL30); or sent over SSH to `/tmp` and run by hand. Deleted afterwards |
| `card.json`, `card.json.sig` | One flat JSON object (`product` `kern-card`: names, sizes and SHA-512 of the two zips, `seq`, `version`, `starter_abi`), signed with the release key like `manifest.json` |

`update/card-zip.sh --out build/release --channel dev --key ~/keys/kern-release.key` makes the three files from a
release that `release.sh` already made, so it works for a release made earlier and for a promoted STABLE one (same
archive, same card zip bytes: names and time stamps in the zip are fixed). It refuses an archive that does not match
its manifest's SHA-512, and a starter folder whose `STARTER_ABI` is not the release's (check out the commit the
release was built from). `publish.sh` checks `card.json`'s signature and each zip's size and SHA-512 and copies them;
the page shows them under *First install* for the chosen line. Neither zip holds a private key or an Akai file; each
is under Pages' 25 MiB. The card zip's trust is the site's: it is not verified by a card (there is none yet), only
by the signed `card.json` for whoever checks, and every later update is checked by the card itself (§2).

## 12. Changelog and GitHub releases

Roland, 2026-12-14: there is no changelog, so each version on the DEV line gets a section in the root
[CHANGELOG.md](../../CHANGELOG.md) and a GitHub pre-release on the public repository, made after the public sync that
holds the version's commit (`update/server/github-release.sh`, steps in [PUBLIC-REPO.md](../PUBLIC-REPO.md)). The update
page links each version to its changelog section and, from release 2 on, to the GitHub release; v0.01 has none, because
no public commit matches it. The manifest is not extended: the page builds the links from `version`, and the card shows
the one-line `notes`. The release notes carry no files; the signed downloads stay on the site.

On an exFAT or FAT card the names are not case-sensitive, so the card's `KERN-DATA/Update/` (a release waiting for FROM STICK)
and the updater's own `KERN-DATA/update/` are one folder. Found on the first FROM STICK run (2026-12-15): CHECK had written its
cached copy as `manifest.json` there and replaced the release that was waiting. The updater now keeps its cached manifest as
`last.json` and `last.sig`, and `manifest.json` in that folder is only ever a release a person put there.
