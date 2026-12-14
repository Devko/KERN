// KERN platform: the system readings SETTINGS shows (docs/concept/23-settings.md §2, §5): the
// network, dev SSH, the clock, the card. Read-only, everywhere: KERN shows the network and never
// changes it (the owner, 2026-12-13). connman is asked only with its query GetServices, through
// busctl (MPC OS 3.10.1 has no connmanctl; S27). Storage thread only: these block for up to 1 s.
#pragma once
#include <cstddef>
#include "../../ipc/views.hpp"

namespace kern::sys {

// Fills s from the system: the address and link (getifaddrs, /sys/class/net, /proc/net/wireless,
// rfkill), dev SSH (/proc/net/tcp*), the local time and timesyncd's flag, the card's space
// (statvfs on data_dir). ask_connman: also the network's name, state and strength from connman
// (one `busctl --json=short call net.connman / net.connman.Manager GetServices`). Without it, the
// name from the last ask stays while the address does. s.seq and s.kern_id are the caller's.
void read_sysinfo(SysInfo& s, const char* data_dir, bool ask_connman);
// The card's kern.id first line (next to bin/: <exe dir>/../kern.id), "" when there is none.
void read_kern_id(char* out, size_t n);
// The running build's release version label (KERN/install/RELEASE, "version="), "" for a card that was not installed from a release.
void read_release_version(char* out, size_t n);

// Parsers, pure, for the tests.
// connman's GetServices in busctl's --json=short form: the first service (connman lists the
// connected one first) into net_state, net_kind, net_signal (Strength), net_name, net_addr
// (IPv4.Address). False when the text names no service (s untouched).
bool parse_connman_services(const char* json, SysInfo& s);
// /proc/net/wireless: the interface's link quality as 0..100 (of the conventional 70), -1 none.
int parse_wireless_quality(const char* text, const char* ifname);
// /proc/net/tcp or tcp6: whether some socket listens on the port.
bool parse_tcp_listening(const char* text, int port);

}  // namespace kern::sys
