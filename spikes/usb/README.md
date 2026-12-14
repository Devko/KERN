# Spike: USB, storage, sound cards and CV / Gate (read-only probe)

**Question.** What does the Force's USB side offer KERN, in KERN mode: does a stick mount and at what speed (A113,
A114), does a USB audio interface become a sound card that plays steadily (A115, A116), does the device port to a
computer leave a MIDI gadget (A117), what drives the CV / Gate jacks (A118, A119), does a cable on Link bring up
`eth0` (A120)? Design: [38](../../docs/concept/38-usb-and-connections.md).

**Status.** Written 2026-12-14, not yet run. No answer yet.

## What it does not do

It writes no file (not even in `/tmp`), mounts and unmounts nothing, opens no PCM or rawmidi device, sends nothing to
any device and changes no setting. It reads `/proc`, `/sys` and `/dev` listings (USB devices, block devices, sound cards, device node names; no kernel configuration, no USB gadget or controller set-up, no device tree, no driver names, none of MPC's files or memory); the first sector bytes the file
system check uses, from USB sticks only (never the KERN card's reader `09e8:703b`, never a disk off USB); and the names
of the device files that running programs hold open (to see what MPC uses for the CV / Gate jacks). Run it with the Force idle.

## Run

On the PC, in the repository root (Git Bash or WSL), with the Force's address:

```sh
ssh root@<force-ip> sh -s < spikes/usb/usb-probe.sh > usb-2026-12-14-mpc.txt           # MPC running
ssh -p 2222 -i ~/.ssh/kern_force_ed25519 root@<force-ip> sh -s < spikes/usb/usb-probe.sh > usb-2026-12-14-kern.txt   # KERN mode
```

(KERN mode needs the key on the card: [05 §4](../../docs/concept/05-dev-workflow.md#the-owners-force-today).) Each
mode twice if you can: once with **a USB stick, a USB audio interface and a USB MIDI keyboard** on the host ports,
once with the same plus **the cable to a computer on the USB-B port** and the computer on. The MPC run is the one that
shows what MPC holds open for CV / Gate; the KERN-mode run shows what is there without MPC.

Redact serial numbers, MAC and IP addresses and the hostname, then store the outputs under
`docs/concept/probe/` and tell the thread; each section's result moves its assumption to Settled.

## Also: the rear panel photo

A photo of the back of the Force with the jacks and their printed labels readable (straight on, the whole panel in
one picture, or one per half), so the USB-A, CV / Gate and output jacks can be counted. It settles SM18 and part of A119.
