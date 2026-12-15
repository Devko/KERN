# SSH while KERN runs (development)

**Players do not need this section.** SSH to the Force is needed once, for the install ([step 2](../../INSTALL.md#2-turn-on-developer-mode)), and Developer mode can
be switched off afterwards. In KERN mode the card ships no SSH key, so KERN's own `sshd` stays off, and updates
come through the menu ([UPDATE.md](UPDATE.md), "In KERN"), not through SSH. Everything below is the developer's door.

In KERN mode MPC does not run, and Akai's `sshd` on port 22 refused root there (key only) [V:S21]. KERN starts
its **own** `sshd` on **port 2222**, root, **key login only** (`PasswordAuthentication no`,
`PermitEmptyPasswords no`, `PermitRootLogin prohibit-password`), and only if the card holds keys. It never accepts
a password, so it is not the passwordless root of Developer mode. It runs the root filesystem's `sshd` binary with a
configuration in `/run` (RAM); nothing is written to the eMMC [A55].

KERN ships no key. **Make your own pair**; do not reuse a key from anywhere else, and do not copy someone else's
card folder. On the PC, once:

```sh
ssh-keygen -t ed25519 -f ~/.ssh/kern_force_ed25519 -N ""            # client key
mkdir -p /path/to/card/KERN-DATA/ssh
cp ~/.ssh/kern_force_ed25519.pub /path/to/card/KERN-DATA/ssh/authorized_keys
ssh-keygen -t ed25519 -f /path/to/card/KERN-DATA/ssh/ssh_host_ed25519_key -N ""   # the Force's host key
```

Only the public key goes on the card (`authorized_keys`); the private key stays on your PC. Without both files in
`KERN-DATA/ssh/` the dev `sshd` stays off, which is the default of a fresh card. The card's host key is a secret of
that card: do not hand out a card, or an image of one, that contains these files. To close the door again, delete
`KERN-DATA/ssh/` from the card. Then, with KERN running:

```sh
ssh -i ~/.ssh/kern_force_ed25519 -p 2222 root@<force-ip>
```

The shell is BusyBox `ash`: no `bash`, `python3`, `rsync`, `curl` or `timeout`. The first cold boot showed it
working on boot B of two [V:S22]; `kern-devssh` creates the `sshd` privilege-separation directory it needs.
