// KERN platform: SETTINGS' system readings (sysinfo.hpp; docs/concept/23-settings.md). Linux, on
// the Force and the desktop alike; where a source is missing the reading stays unknown.
#include "sysinfo.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

extern char** environ;

namespace kern::sys {

namespace {

size_t read_file(const char* path, char* buf, size_t n) {
    if (n == 0) return 0;
    FILE* f = std::fopen(path, "r");
    if (!f) { buf[0] = 0; return 0; }
    const size_t k = std::fread(buf, 1, n - 1, f);
    std::fclose(f);
    buf[k] = 0;
    return k;
}

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

// The JSON string value after `key` (which ends with the opening quote), unescaped into out:
// \" \\ \/ kept, \uXXXX and control bytes become '?'. False when the key is not in [p, end).
bool json_str(const char* p, const char* end, const char* key, char* out, size_t n) {
    const char* k = std::strstr(p, key);
    if (!k || k >= end || n == 0) return false;
    const char* c = k + std::strlen(key);
    size_t o = 0;
    while (c < end && *c && *c != '"') {
        char ch = *c++;
        if (ch == '\\' && c < end && *c) {
            const char esc = *c++;
            if (esc == 'u') {
                for (int i = 0; i < 4 && c < end && *c; ++i) ++c;
                ch = '?';
            } else {
                ch = esc == '"' || esc == '\\' || esc == '/' ? esc : '?';
            }
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            ch = '?';
        }
        if (o + 1 < n) out[o++] = ch;
    }
    out[o] = 0;
    return true;
}

bool json_int(const char* p, const char* end, const char* key, int& out) {
    const char* k = std::strstr(p, key);
    if (!k || k >= end) return false;
    out = std::atoi(k + std::strlen(key));
    return true;
}

// Runs argv[0] with stdout into buf (at most n - 1 bytes), for up to timeout_ms. False when it did
// not start, or wrote nothing.
bool run_capture(const char* const argv[], char* buf, size_t n, int timeout_ms) {
    int fds[2];
    if (::pipe(fds) != 0) return false;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = -1;
    const int rc = posix_spawn(&pid, argv[0], &fa, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(fds[1]);
    if (rc != 0) {
        ::close(fds[0]);
        return false;
    }
    size_t got = 0;
    timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        timespec t1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const long left = timeout_ms - ((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        if (left <= 0) break;
        pollfd p{fds[0], POLLIN, 0};
        if (::poll(&p, 1, int(left)) <= 0) break;
        if (got + 1 >= n) break;
        const ssize_t k = ::read(fds[0], buf + got, n - 1 - got);
        if (k <= 0) break;
        got += size_t(k);
    }
    ::close(fds[0]);
    buf[got] = 0;
    int status = 0;
    if (::waitpid(pid, &status, WNOHANG) == 0) {   // still running past its time
        ::kill(pid, SIGKILL);
        ::waitpid(pid, &status, 0);
    }
    return got > 0;
}

uint8_t state_of(const char* s) {
    if (!std::strcmp(s, "online")) return kNetOnline;
    if (!std::strcmp(s, "ready")) return kNetConnected;
    if (!std::strcmp(s, "association") || !std::strcmp(s, "configuration")) return kNetConnecting;
    if (!std::strcmp(s, "idle") || !std::strcmp(s, "failure") || !std::strcmp(s, "disconnect")) return kNetNone;
    return kNetUnknown;
}

}  // namespace

bool parse_connman_services(const char* json, SysInfo& s) {
    static constexpr const char* kSvc = "\"/net/connman/service/";
    const char* p = json ? std::strstr(json, kSvc) : nullptr;
    if (!p) return false;
    const char* end = std::strstr(p + 1, kSvc);
    if (!end) end = p + std::strlen(p);
    char v[48] = {};
    s.net_state = json_str(p, end, "\"State\":{\"type\":\"s\",\"data\":\"", v, sizeof v) ? state_of(v) : kNetUnknown;
    s.net_kind = kNetKindNone;
    if (json_str(p, end, "\"Type\":{\"type\":\"s\",\"data\":\"", v, sizeof v))
        s.net_kind = !std::strcmp(v, "wifi") ? kNetKindWifi : !std::strcmp(v, "ethernet") ? kNetKindWired : kNetKindNone;
    int strength = -1;
    s.net_signal = json_int(p, end, "\"Strength\":{\"type\":\"y\",\"data\":", strength) && strength >= 0 && strength <= 100
                       ? uint8_t(strength) : 255;
    s.net_name[0] = 0;
    s.have_name = json_str(p, end, "\"Name\":{\"type\":\"s\",\"data\":\"", s.net_name, sizeof s.net_name) ? 1 : 0;
    // IPv4.Address: the "Address" inside "IPv4":{...} (the Ethernet block before it has the MAC)
    s.net_addr[0] = 0;
    if (const char* ip = std::strstr(p, "\"IPv4\":{"); ip && ip < end) {
        const char* ipend = std::strstr(ip, "\"IPv4.Configuration\"");
        if (!ipend || ipend > end) ipend = end;
        json_str(ip, ipend, "\"Address\":{\"type\":\"s\",\"data\":\"", s.net_addr, sizeof s.net_addr);
    }
    return true;
}

int parse_wireless_quality(const char* text, const char* ifname) {
    if (!text || !ifname) return -1;
    char key[32];
    std::snprintf(key, sizeof key, "%s:", ifname);
    const char* l = std::strstr(text, key);
    if (!l) return -1;
    unsigned status = 0;
    float q = -1.f;
    if (std::sscanf(l + std::strlen(key), "%x %f", &status, &q) != 2 || q < 0.f) return -1;
    const int pct = int(q * 100.f / 70.f + 0.5f);
    return pct > 100 ? 100 : pct;
}

bool parse_tcp_listening(const char* text, int port) {
    if (!text) return false;
    for (const char* l = std::strchr(text, '\n'); l && l[1]; l = std::strchr(l + 1, '\n')) {
        // "  0: 00000000:08AE 00000000:0000 0A ..." (tcp6: a 32-digit address)
        char local[64] = {}, remote[64] = {};
        unsigned st = 0;
        int sl = 0;
        if (std::sscanf(l + 1, " %d: %63s %63s %x", &sl, local, remote, &st) != 4) continue;
        const char* colon = std::strrchr(local, ':');
        if (!colon) continue;
        if (int(std::strtol(colon + 1, nullptr, 16)) == port && st == 0x0A) return true;
    }
    return false;
}

void read_kern_id(char* out, size_t n) {
    if (n == 0) return;
    out[0] = 0;
    char exe[512];
    const ssize_t k = ::readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (k <= 0) return;
    exe[k] = 0;
    char* slash = std::strrchr(exe, '/');
    if (!slash) return;
    *slash = 0;   // .../KERN/bin
    char path[600], line[128] = {};
    std::snprintf(path, sizeof path, "%s/../kern.id", exe);
    if (!read_file(path, line, sizeof line)) return;
    line[std::strcspn(line, "\r\n")] = 0;
    std::snprintf(out, n, "%s", line);
}

void read_release_version(char* out, size_t n) {
    if (n == 0) return;
    out[0] = 0;
    char exe[512];
    const ssize_t k = ::readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (k <= 0) return;
    exe[k] = 0;
    char* slash = std::strrchr(exe, '/');
    if (!slash) return;
    *slash = 0;
    char path[600], text[256] = {};
    std::snprintf(path, sizeof path, "%s/../install/RELEASE", exe);
    if (!read_file(path, text, sizeof text)) return;
    for (const char* p = std::strstr(text, "version="); p; p = nullptr) {
        p += 8;
        size_t i = 0;
        while (p[i] && p[i] != '\n' && p[i] != '\r' && i + 1 < n) { out[i] = p[i]; i++; }
        out[i] = 0;
    }
}

void read_sysinfo(SysInfo& s, const char* data_dir, bool ask_connman) {
    // The address and the link: the first interface that is up with an IPv4 address, not loopback.
    char addr[16] = {}, ifname[IF_NAMESIZE + 1] = {};
    bool wifi_if = false;
    ifaddrs* ifs = nullptr;
    if (::getifaddrs(&ifs) == 0) {
        for (ifaddrs* i = ifs; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
                continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(i->ifa_addr);
            ::inet_ntop(AF_INET, &sin->sin_addr, addr, sizeof addr);
            std::snprintf(ifname, sizeof ifname, "%s", i->ifa_name);
            break;
        }
        ::freeifaddrs(ifs);
    }
    char path[128], buf[4096];
    if (ifname[0]) {
        std::snprintf(path, sizeof path, "/sys/class/net/%s/wireless", ifname);
        wifi_if = exists(path);
    }
    // Wi-Fi switched off: a soft or hard block on the wlan radio (S27: rfkill1 phy0 wlan).
    bool wlan_blocked = false, have_wlan = false;
    for (int r = 0; r < 8; ++r) {
        std::snprintf(path, sizeof path, "/sys/class/rfkill/rfkill%d/type", r);
        if (!read_file(path, buf, 32)) continue;
        if (std::strncmp(buf, "wlan", 4)) continue;
        have_wlan = true;
        std::snprintf(path, sizeof path, "/sys/class/rfkill/rfkill%d/soft", r);
        read_file(path, buf, 8);
        wlan_blocked |= buf[0] == '1';
        std::snprintf(path, sizeof path, "/sys/class/rfkill/rfkill%d/hard", r);
        read_file(path, buf, 8);
        wlan_blocked |= buf[0] == '1';
    }

    const bool addr_changed = std::strcmp(addr, s.net_addr) != 0;
    bool asked = false;
    if (ask_connman && exists("/usr/bin/busctl")) {
        static char json[16384];
        const char* argv[] = {"/usr/bin/busctl", "--system", "--json=short", "call", "net.connman", "/",
                              "net.connman.Manager", "GetServices", nullptr};
        SysInfo t = s;
        if (run_capture(argv, json, sizeof json, 1000)) {
            if (parse_connman_services(json, t)) {
                s.net_state = t.net_state;
                s.net_kind = t.net_kind;
                s.net_signal = t.net_signal;
                std::memcpy(s.net_name, t.net_name, sizeof s.net_name);
                s.have_name = t.have_name;
                asked = true;
            } else if (std::strstr(json, "\"a(oa{sv})\"")) {   // an answer with no service
                s.net_state = wlan_blocked ? kNetOff : kNetNone;
                s.net_name[0] = 0;
                s.have_name = 0;
                s.net_signal = 255;
                asked = true;
            }
        }
    }
    if (!asked) {
        if (addr_changed) {   // another network, or none: the old name no longer holds
            s.net_name[0] = 0;
            s.have_name = 0;
        }
        if (addr[0]) {
            if (!(s.have_name && (s.net_state == kNetOnline || s.net_state == kNetConnected))) s.net_state = kNetConnected;
            s.net_kind = wifi_if ? kNetKindWifi : kNetKindWired;
        } else {
            s.net_state = have_wlan && wlan_blocked ? kNetOff : kNetNone;
            s.net_kind = kNetKindNone;
        }
        s.net_signal = 255;
    }
    std::snprintf(s.net_addr, sizeof s.net_addr, "%s", addr);
    if (wifi_if && read_file("/proc/net/wireless", buf, sizeof buf)) {   // the link, when connman said nothing
        const int q = parse_wireless_quality(buf, ifname);
        if (s.net_signal > 100 && q >= 0) s.net_signal = uint8_t(q);
    }
    if (!addr[0] && s.net_state >= kNetConnected) s.net_state = kNetConnecting;   // connman ahead of DHCP

    // Dev SSH: kern-devssh listens on 2222 (spikes/starter/card/KERN/bin/kern-devssh).
    bool ssh = read_file("/proc/net/tcp", buf, sizeof buf) && parse_tcp_listening(buf, 2222);
    if (!ssh && read_file("/proc/net/tcp6", buf, sizeof buf)) ssh = parse_tcp_listening(buf, 2222);
    s.ssh_on = ssh ? 1 : 0;

    // The clock: local time; systemd-timesyncd marks a synchronized clock with this file.
    const time_t now = std::time(nullptr);
    tm lt{};
    if (::localtime_r(&now, &lt)) std::snprintf(s.clock, sizeof s.clock, "%02d:%02d", lt.tm_hour, lt.tm_min);
    s.clock_synced = exists("/run/systemd/timesync/synchronized") ? 1 : exists("/run/systemd/timesync") ? 0 : 255;

    // The card: KERN-DATA's file system.
    struct statvfs fs;
    if (data_dir && ::statvfs(data_dir, &fs) == 0 && fs.f_blocks) {
        const unsigned long long bs = fs.f_frsize ? fs.f_frsize : fs.f_bsize;
        s.card_total_mb = uint32_t(fs.f_blocks * bs >> 20);
        s.card_free_mb = uint32_t(fs.f_bavail * bs >> 20);
    } else {
        s.card_total_mb = s.card_free_mb = 0;
    }
}

}  // namespace kern::sys
