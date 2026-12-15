# kern.einblick.dev: where KERN's releases live

A **static site on Cloudflare Pages**, like the STRATA card builder at strata.einblick.dev. No Functions, no
database, no accounts, no secrets. One page, `https://kern.einblick.dev/`, shows the release of each line
(STABLE or DEV) with its notes, size and hash, and links the three files; the same files are what a card
downloads:

```
https://kern.einblick.dev/                           home: what KERN is, the three install steps, the notice
https://kern.einblick.dev/install/                   the install guide (INSTALL.md rendered)
https://kern.einblick.dev/install/shell/             the install from a shell (INSTALL-SHELL.md rendered)
https://kern.einblick.dev/releases/                  pick STABLE or DEV (#dev opens DEV): release, first-install zips, update steps
https://kern.einblick.dev/stable/manifest.json       what the newest STABLE release is (small JSON)
https://kern.einblick.dev/stable/manifest.json.sig   KERN's Ed25519 signature over those exact bytes
https://kern.einblick.dev/stable/kern-<seq>.tar      the release archive the manifest names
https://kern.einblick.dev/dev/...                    the same three files for DEV
https://kern.einblick.dev/dev/card.json              the first-install zips (card, starter) and their hashes; card.json.sig signs it
https://kern.einblick.dev/release.pub                the public release key (for checking by hand)
```

A card's base address is `KERN/install/update-url` (shipped from `kern/update/update-url`) and the channel is
appended. `KERN-DATA/update/url` on a card points that one card elsewhere (a test server, a mirror).

**What the site must never hold:** the release key. It stays offline with the release maker (`kern-sign keygen`).
A hacked site, account or DNS can withhold updates and nothing worse: every card checks the signature against the
public key it already has and refuses anything else ([docs/concept/54 §2](../../../docs/concept/54-online-update.md#2-the-trust-model)).

## Files

```
kern/update/site/wrangler.toml       the Pages project (kern-update), output folder public/
kern/update/site/src/                the page sources: page.html (frame), site.css, home.html, releases.html (+ their scripts), notice.html
kern/update/site/build.py            writes public/index.html (home), public/releases/, public/install/ and public/install/shell/ (INSTALL.md and INSTALL-SHELL.md rendered, so the
                                     site and the repository carry one guide); publish.sh runs it first; stdlib Python only
kern/update/site/public/{index.html,releases/,install/}   generated, not in git
kern/update/site/public/_headers     cache rules: manifests never stale, archives immutable
kern/update/site/public/404.html     makes a missing file a real 404 (without it Pages answers 200 with the page)
kern/update/site/public/{stable,dev}/, release.pub   written by publish.sh, not in git
kern/update/server/publish.sh        release.sh's output folder -> site/public, check, deploy
kern/update/server/kern-update-server.py   a local stand-in for the site (tests, a mirror on a LAN)
```

## Publishing a release (the release maker's PC)

```sh
cd kern
make update-tools                                              # build/host/kern-sign, kern-fetch
sh tools/build-mbedtls.sh force && make TARGET=force dist      # the card folder (build/force/card)
# every build goes to DEV first (--seq next: one more than the highest release on any channel in --out)
sh update/release.sh --card build/force/card --key ~/keys/kern-release.key --seq next --version 0.3.0 \
    --channel dev --out build/release --notes "Note shown on the card"   # KERN is in beta: say so in a DEV build's note (e.g. "BETA: ...")
# the first-install downloads for this line: the card zip, the starter zip, a signed card.json (docs/concept/54 §11)
sh update/card-zip.sh --out build/release --channel dev --key ~/keys/kern-release.key
sh update/server/publish.sh --deploy build/release            # DEV is live
# later, a DEV build that was tested becomes STABLE: same archive, a new signed manifest, no rebuild
sh update/release.sh --promote 3 --from dev --channel stable --key ~/keys/kern-release.key --out build/release
sh update/card-zip.sh --out build/release --channel stable --key ~/keys/kern-release.key
sh update/server/publish.sh --deploy build/release            # STABLE is live
```

`publish.sh` copies every channel found in `build/release` (a deploy replaces the whole site), checks each
manifest against `kern/update/release.pub` with the `kern-fetch` a card carries, stops on a file over 25 MiB
(Cloudflare Pages' limit per file; a release is about 5 MB today [A146]) and, with `--deploy`, runs
`npx wrangler pages deploy --branch main` from `kern/update/site/` (without `--branch main`, a checkout on another branch deploys a preview, not the live site). Keep `build/release` between publishes: it is the record of
what each channel holds.

`--seq` rises with every release and is the only thing cards compare. STABLE players see only promoted
releases; DEV players (SETTINGS > UPDATES) see every build. A channel only moves forward. To pull a bad release,
publish a newer one that fixes it (a card that installed it can also go back with SETTINGS > CARD > PREVIOUS):
removing a file does not remove it from cards that already have it.

## Setting it up, once (the owner)

1. Cloudflare dashboard, Workers & Pages, create the Pages project **kern-update** by direct upload (or
   `npx wrangler pages project create kern-update --production-branch main`). Do **not** connect the repository:
   a merge must not deploy anything, as with the STRATA card builder.
2. Custom domain: in the project, Custom domains, add `kern.einblick.dev` (wrangler has no command for it).
   Cloudflare creates the DNS record and the certificate.
3. `npx wrangler login` once on the PC (a browser approval), then the publish commands above.
4. In the Cloudflare dashboard leave Bot Fight Mode and "Always challenge" off for this host, or make a rule that
   skips them for `kern.einblick.dev`: a card's `kern-fetch` is not a browser and cannot solve a challenge.

## TLS

A card checks the server's certificate against `KERN/share/update/roots.pem` and the **host name** in the URL (an
address like `https://203.0.113.5/` is refused). Cloudflare issues from several authorities and may change
between them, so the shipped bundle holds the roots of all that Cloudflare uses: Let's Encrypt (ISRG X1, X2),
Google Trust Services (GTS R1, R3, R4), SSL.com (2022 RSA and ECC) and Sectigo (USERTrust RSA and ECC, Public
Server Authentication E46 and R46), copied from the Mozilla list. TLS 1.2 or 1.3 is required (Mbed TLS 3.6 LTS; nothing older is accepted). The TLS layer hides what a player downloads and stops a captive portal's page passing as a
release; the signature is what makes a release genuine, so a certificate problem stops updates and never makes a
bad release acceptable. A card that fails with `BAD CERT` can be given another root in
`KERN-DATA/update/roots.pem` without a new build.

## Checking a published release from any machine

```sh
curl -fsS https://kern.einblick.dev/stable/manifest.json -o m.json
curl -fsS https://kern.einblick.dev/stable/manifest.json.sig -o m.sig
curl -fsS https://kern.einblick.dev/release.pub -o release.pub
build/host/kern-sign verify release.pub m.json m.sig      # OK
```

(`release.pub` from the same site proves nothing against a hacked site; compare it with the one in the
repository, or the one on your card, `KERN/share/update/release.pub`.)
