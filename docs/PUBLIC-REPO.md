# The public repository

KERN is developed in a private repository (`Devko/KERN-dev`) and published in a public one (`Devko/KERN`).
The public one has no private history: its first commit is a squash of the private `main` at the time of
publication, and each later sync is one commit with the source commit id in its message.

## What is not published

[docs/tools/public-export.txt](tools/public-export.txt) lists the paths that stay private. Today:

- Raw device dumps in `docs/concept/probe/` (`probe-*`, `surface-*`, `net-*`). They hold Akai's own
  configuration, service lists, kernel logs and raw surface traffic. The documents quote what they need.

[export_public.py](tools/export_public.py) also refuses to export, whatever the list says: executables
(ELF, PE, Mach-O), private keys and files named like one, the release signing key, and any text with a private
IPv4 or a MAC address, an e-mail address or key material that is not on its allow list. It runs `check_docs.py`
on the result.

## Syncing

From a clean checkout of KERN-dev `main`:

    python docs/tools/export_public.py /tmp/kern-public --git --from-clone https://github.com/Devko/KERN.git
    git -C /tmp/kern-public log --stat -1        # read what is going out
    git -C /tmp/kern-public push origin main      # the deliberate step; nothing pushes automatically

The script never pushes. Review the commit, then push. No hosted CI is involved (no GitHub Actions).

Changes arriving as pull requests on the public repository are applied to KERN-dev by hand (`git am` of the
patch) and reach the public repository with the next sync.

## Before each sync

1. KERN-dev `main` is green (host tests) and `check_docs.py` reports 0 problems.
2. Nothing from a Force run was committed unredacted (IPs, MACs, UUIDs, serials, host name, Wi-Fi names).
3. New third-party code has its licence in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
4. The release private key is not in the tree (the script checks file names, not content: look).
