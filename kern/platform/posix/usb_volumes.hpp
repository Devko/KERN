// KERN platform: USB storage (BACKLOG SM16, docs/concept/38-usb-and-connections.md §2). A USB stick or
// drive on the Force's host ports is mounted READ-ONLY under KERN's own Samples/ tree, as
// <data>/Samples/USB/<name>, so the sample browser, project samples and every path that already works
// below Samples/ see it with no screen or command of its own. Unmounted again when the device goes.
//
// Header only (like rawmidi_out.hpp) so the host test drives it on a fake sysfs and mount table.
//
// What it will touch, and what never:
//  - Only block devices whose sysfs path runs through a USB host controller. Never the KERN card
//    (the SD slot is a USB card reader, 09e8:703b [V:S12 "USB"]), never the card the data directory
//    lives on, never the eMMC or the internal SD (not USB).
//  - Only a file system it recognises from the first sectors: exFAT, FAT, NTFS (ntfs3), ext2/3/4; all
//    are in the Force's kernel [V:S12 "Kernel config"]. The kernel's own drivers; no fsck, no format.
//  - Mounts read-only, noexec, nosuid, nodev. A write (export_file) remounts read-write for the copy
//    and read-only after it, and writes only below <volume>/KERN/.
//  - A device already mounted by someone else is left alone.
// Userspace only: mount(2) and umount2(2) as root, no kernel module, no driver, no eMMC.
// Untested on the Force (A113, A114).
#pragma once
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "plog.hpp"

namespace kern::plat {

// The system calls and the roots, as a table, so the test can point them at a temp directory.
struct UsbOs {
    std::string sys = "/sys";
    std::string dev = "/dev";
    std::string mountinfo = "/proc/self/mountinfo";
    int (*mount)(const char* src, const char* target, const char* fs, unsigned long flags, const void* data) =
        [](const char* s, const char* t, const char* f, unsigned long fl, const void* d) {
            return ::mount(s, t, f, fl, d);
        };
    int (*umount)(const char* target, int flags) = [](const char* t, int f) { return ::umount2(t, f); };
};

enum class UsbFs : uint8_t { None, ExFat, Fat, Ntfs, Ext };

inline const char* usb_fs_name(UsbFs f) {
    switch (f) {
    case UsbFs::ExFat: return "exfat";
    case UsbFs::Fat: return "vfat";
    case UsbFs::Ntfs: return "ntfs3";
    case UsbFs::Ext: return "ext4";   // ext2 and ext3 mount through the ext4 driver
    default: return "";
    }
}

// The file system from a volume's first sectors. `head` holds bytes 0..2047 (n of them), enough for
// the boot sectors and the ext superblock at 1024.
inline UsbFs usb_sniff_fs(const uint8_t* head, size_t n) {
    if (n >= 11 && std::memcmp(head + 3, "EXFAT   ", 8) == 0) return UsbFs::ExFat;
    if (n >= 11 && std::memcmp(head + 3, "NTFS    ", 8) == 0) return UsbFs::Ntfs;
    if (n >= 90 && std::memcmp(head + 82, "FAT32   ", 8) == 0) return UsbFs::Fat;
    if (n >= 62 && (std::memcmp(head + 54, "FAT16   ", 8) == 0 || std::memcmp(head + 54, "FAT12   ", 8) == 0))
        return UsbFs::Fat;
    if (n >= 1082 && head[1024 + 56] == 0x53 && head[1024 + 57] == 0xEF) return UsbFs::Ext;
    return UsbFs::None;
}

// Mount options by file system: read-only, no execution, no devices, no setuid.
inline const char* usb_fs_data(UsbFs f) {
    switch (f) {
    case UsbFs::Fat: return "iocharset=utf8,shortname=mixed";
    case UsbFs::Ntfs: return "iocharset=utf8";
    case UsbFs::Ext: return "noload";   // a read-only mount cannot replay a journal: do not try
    default: return "";
    }
}

// A volume name that is safe as a directory name: letters, digits and . _ - only.
inline std::string usb_clean_name(const char* s, size_t max = 24) {
    std::string o;
    for (; *s && o.size() < max; ++s) {
        const char c = *s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')
            o += c;
        else if (c == ' ' || c == '/')
            o += '_';
    }
    while (!o.empty() && (o.back() == '_' || o.back() == '.')) o.pop_back();
    while (!o.empty() && (o.front() == '.' || o.front() == '_')) o.erase(o.begin());
    return o.empty() ? "USB" : o;
}

// A relative path that stays inside a folder: no empty parts, no "..", not absolute.
inline bool usb_rel_ok(const char* rel) {
    if (!rel || !*rel || rel[0] == '/' || rel[std::strlen(rel) - 1] == '/') return false;
    const char* p = rel;
    while (*p) {
        const char* e = std::strchr(p, '/');
        const size_t k = e ? size_t(e - p) : std::strlen(p);
        if (k == 0 || (k == 1 && p[0] == '.') || (k == 2 && p[0] == '.' && p[1] == '.')) return false;
        if (!e) break;
        p = e + 1;
    }
    return true;
}

class UsbVolumes {
public:
    // data_dir: KERN's data directory (<card>/KERN-DATA). Volumes mount under <data_dir>/Samples/USB.
    UsbVolumes(const std::string& data_dir, UsbOs os = UsbOs{}) : os_(std::move(os)) {
        root_ = data_dir + "/Samples/USB";
        protect_src_ = source_of_mount_containing(data_dir);
        for (const char* id : kNeverIds) never_.push_back(id);
        if (const char* e = std::getenv("KERN_USB_EXCLUDE"))   // "vid:pid vid:pid", lower case
            for (const char* p = e; *p;) {
                while (*p == ' ' || *p == ',') ++p;
                const char* q = p;
                while (*q && *q != ' ' && *q != ',') ++q;
                if (q > p) never_.emplace_back(p, size_t(q - p));
                p = q;
            }
    }

    // One pass: removes what went away, mounts what is new. The caller runs it every 2 s on a thread of
    // its own (a mount can take a second on a slow stick). Returns true when anything changed.
    bool poll() {
        bool changed = false;
        std::vector<Cand> now = candidates();
        for (size_t i = 0; i < vols_.size();) {   // gone, or another device in the same place
            bool there = false;
            for (const Cand& c : now)
                if (c.id == vols_[i].id) there = true;
            if (there) {
                ++i;
                continue;
            }
            plog("usb storage: %s gone, unmounting %s", vols_[i].name.c_str(), vols_[i].dir.c_str());
            detach(vols_[i].dir);
            vols_.erase(vols_.begin() + long(i));
            changed = true;
        }
        if (changed && vols_.empty()) ::rmdir(root_.c_str());
        for (const Cand& c : now) {
            if (find_id(c.id) >= 0 || failed(c.id)) continue;
            if (mount_one(c)) changed = true;
            else failed_.push_back(c.id);
        }
        for (size_t i = 0; i < failed_.size();) {   // a device that left may be tried again when it returns
            bool there = false;
            for (const Cand& c : now)
                if (c.id == failed_[i]) there = true;
            if (there) ++i;
            else failed_.erase(failed_.begin() + long(i));
        }
        return changed;
    }

    // Unmounts every volume this object mounted, and any left below the root by an earlier run (a
    // crash, a restart): the card must have no mount on it when the starter unmounts the card.
    void release_all() {
        for (const Volume& v : vols_) detach(v.dir);
        vols_.clear();
        for (const std::string& d : mounts_below_root()) detach(d);
        ::rmdir(root_.c_str());   // only if empty: no USB folder in the browser with nothing in it
    }

    int count() const { return int(vols_.size()); }
    const char* name(int i) const { return i >= 0 && i < count() ? vols_[size_t(i)].name.c_str() : ""; }
    const char* dir(int i) const { return i >= 0 && i < count() ? vols_[size_t(i)].dir.c_str() : ""; }
    const std::string& root() const { return root_; }

    enum Export { Ok = 0, BadArg, NoVolume, NoSource, RemountFailed, WriteFailed };
    // Copies the file `src` to <volume>/KERN/<rel> on volume `name`: remount read-write, write a temp
    // name, fsync, rename, fsync the folder, remount read-only (always, also after a failure). Writes
    // nothing outside <volume>/KERN/, and follows no symlink on the stick (copy_into). Blocking, a file's worth of time: call it from the storage thread.
    Export export_file(const char* name, const char* src, const char* rel) {
        if (!name || !src || !usb_rel_ok(rel)) return BadArg;
        const int vi = find_name(name);
        if (vi < 0) return NoVolume;
        const Volume& v = vols_[size_t(vi)];
        const int in = ::open(src, O_RDONLY | O_CLOEXEC);
        if (in < 0) return NoSource;
        Export r = WriteFailed;
        if (!remount(v, false)) {
            ::close(in);
            return RemountFailed;
        }
        r = copy_into(in, v.dir, rel);
        ::close(in);
        if (!remount(v, true)) plog("usb storage: %s did not go back to read-only", v.dir.c_str());
        return r;
    }

private:
    struct Cand {
        std::string id;      // the sysfs name and size: a device change in the same port is new
        std::string node;    // /dev/sdb1
        std::string name;    // the mount directory's name
        UsbFs fs = UsbFs::None;
    };
    struct Volume {
        std::string id, name, dir, node;
        UsbFs fs = UsbFs::None;
    };

    static constexpr const char* kNeverIds[] = {"09e8:703b"};   // the Force's SD slot, the KERN card

    int find_id(const std::string& id) const {
        for (size_t i = 0; i < vols_.size(); ++i)
            if (vols_[i].id == id) return int(i);
        return -1;
    }
    int find_name(const char* n) const {
        for (size_t i = 0; i < vols_.size(); ++i)
            if (vols_[i].name == n) return int(i);
        return -1;
    }
    bool failed(const std::string& id) const {
        for (const std::string& f : failed_)
            if (f == id) return true;
        return false;
    }

    static std::string read_line(const std::string& path) {
        std::string s;
        if (FILE* f = std::fopen(path.c_str(), "r")) {
            char b[160];
            if (std::fgets(b, sizeof b, f)) s = b;
            std::fclose(f);
        }
        while (!s.empty() && (s.back() == '\n' || s.back() == ' ' || s.back() == '\r')) s.pop_back();
        return s;
    }

    // vid:pid of the USB device above a block device's sysfs path ("" when there is none).
    static std::string usb_ids(const std::string& real) {
        std::string p = real;
        while (p.size() > 1) {
            const std::string v = read_line(p + "/idVendor"), d = read_line(p + "/idProduct");
            if (!v.empty() && !d.empty()) return v + ":" + d;
            p.erase(p.rfind('/'));
        }
        return "";
    }

    static bool through_usb(const std::string& real) {
        return real.find("/usb") != std::string::npos;   // /devices/.../usb2/2-1/2-1.4/...
    }

    std::vector<std::string> list_dir(const std::string& path) const {
        std::vector<std::string> v;
        if (DIR* d = ::opendir(path.c_str())) {
            while (dirent* e = ::readdir(d))
                if (e->d_name[0] != '.') v.emplace_back(e->d_name);
            ::closedir(d);
        }
        std::sort(v.begin(), v.end());
        return v;
    }

    // Every partition (or whole disk) on a USB block device that KERN may mount.
    std::vector<Cand> candidates() const {
        std::vector<Cand> out;
        std::vector<std::string> disks = list_dir(os_.sys + "/block");
        for (const std::string& disk : disks) {
            if (disk.compare(0, 2, "sd") != 0) continue;
            char real[PATH_MAX];
            if (!::realpath((os_.sys + "/block/" + disk).c_str(), real)) continue;
            if (!through_usb(real)) continue;
            const std::string ids = usb_ids(real);
            bool never = false;
            for (const std::string& n : never_)
                if (ids == n) never = true;
            if (never) continue;
            if (read_line(os_.sys + "/block/" + disk + "/size") == "0") continue;   // a reader with no card
            std::string model = usb_clean_name(read_line(os_.sys + "/block/" + disk + "/device/model").c_str());
            std::vector<std::string> nodes;
            for (const std::string& e : list_dir(os_.sys + "/block/" + disk))
                if (e.compare(0, disk.size(), disk) == 0 && e.size() > disk.size()) nodes.push_back(e);
            if (nodes.empty()) nodes.push_back(disk);
            const std::string size = read_line(os_.sys + "/block/" + disk + "/size");
            for (const std::string& n : nodes) {
                Cand c;
                c.node = os_.dev + "/" + n;
                c.id = n + ":" + size + ":" + ids;
                c.name = nodes.size() > 1 ? model + "-" + n.substr(disk.size()) : model;
                if (is_protected(c.node) || is_mounted(c.node, find_id(c.id) >= 0)) continue;
                uint8_t head[2048] = {};
                const int fd = ::open(c.node.c_str(), O_RDONLY | O_CLOEXEC);
                if (fd < 0) continue;
                const ssize_t got = ::pread(fd, head, sizeof head, 0);
                ::close(fd);
                c.fs = usb_sniff_fs(head, got > 0 ? size_t(got) : 0);
                if (c.fs == UsbFs::None) {
                    note_once(c.id, "usb storage: %s: no file system KERN mounts (exFAT, FAT, NTFS, ext)", c.node.c_str());
                    continue;
                }
                out.push_back(c);
            }
        }
        for (size_t i = 0; i < out.size(); ++i)   // equal names (two sticks of one model): -2, -3
            for (size_t j = 0; j < i; ++j)
                if (out[i].name == out[j].name) {
                    out[i].name += "-" + std::to_string(i + 1);
                    j = size_t(-1);
                    if (out[i].name.size() > 40) break;
                }
        return out;
    }

    // mountinfo lines: "36 35 98:0 /root /mnt/point opts - fstype source opts". (mount point, source)
    struct Mnt {
        std::string point, source;
    };
    std::vector<Mnt> mounts() const {
        std::vector<Mnt> v;
        if (FILE* f = std::fopen(os_.mountinfo.c_str(), "r")) {
            char line[1024];
            while (std::fgets(line, sizeof line, f)) {
                char* dash = std::strstr(line, " - ");
                if (!dash) continue;
                char point[512] = {}, fst[64] = {}, src[512] = {};
                int a, b;
                char mm[32], root[512];
                if (std::sscanf(line, "%d %d %31s %511s %511s", &a, &b, mm, root, point) != 5) continue;
                if (std::sscanf(dash + 3, "%63s %511s", fst, src) < 1) continue;
                v.push_back({unescape(point), unescape(src)});
            }
            std::fclose(f);
        }
        return v;
    }
    static std::string unescape(const char* s) {   // \040 for a space, \134 for a backslash
        std::string o;
        for (; *s; ++s) {
            if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] && s[3]) {
                o += char(((s[1] - '0') << 6) | ((s[2] - '0') << 3) | (s[3] - '0'));
                s += 3;
            } else {
                o += *s;
            }
        }
        return o;
    }
    std::string source_of_mount_containing(const std::string& path) const {
        char real[PATH_MAX];
        const std::string p = ::realpath(path.c_str(), real) ? std::string(real) : path;
        std::string best, src;
        for (const Mnt& m : mounts()) {
            const bool in = p == m.point || (p.compare(0, m.point.size(), m.point) == 0 &&
                                            (m.point == "/" || p[m.point.size()] == '/'));
            if (in && m.point.size() >= best.size()) {
                best = m.point;
                src = m.source;
            }
        }
        return src;
    }
    bool is_protected(const std::string& node) const { return !protect_src_.empty() && node == protect_src_; }
    // ours: the volume list already holds this device, so its mount below root_ is ours and the device stays
    // a candidate (else the next pass takes it for pulled and unmounts it: a mount/unmount loop).
    bool is_mounted(const std::string& node, bool ours) const {
        for (const Mnt& m : mounts()) {
            if (m.source != node) continue;
            if (ours && m.point.compare(0, root_.size() + 1, root_ + "/") == 0) continue;
            return true;   // Akai's, or ours from before: left alone
        }
        return false;
    }
    std::vector<std::string> mounts_below_root() const {
        std::vector<std::string> v;
        for (const Mnt& m : mounts())
            if (m.point.compare(0, root_.size() + 1, root_ + "/") == 0) v.push_back(m.point);
        return v;
    }

    static bool mkdirs(const std::string& path) {
        for (size_t i = 1; i <= path.size(); ++i)
            if (i == path.size() || path[i] == '/') {
                const std::string p = path.substr(0, i);
                if (::mkdir(p.c_str(), 0755) != 0 && errno != EEXIST) return false;
            }
        return true;
    }

    bool mount_one(const Cand& c) {
        Volume v;
        v.id = c.id;
        v.node = c.node;
        v.fs = c.fs;
        v.name = c.name;
        v.dir = root_ + "/" + c.name;
        if (!mkdirs(v.dir)) {
            plog("usb storage: %s: cannot make %s: %s", c.node.c_str(), v.dir.c_str(), std::strerror(errno));
            return false;
        }
        const unsigned long fl = MS_RDONLY | MS_NOEXEC | MS_NOSUID | MS_NODEV | MS_NOATIME;
        if (os_.mount(c.node.c_str(), v.dir.c_str(), usb_fs_name(c.fs), fl, usb_fs_data(c.fs)) != 0) {
            plog("usb storage: mount %s on %s (%s): %s", c.node.c_str(), v.dir.c_str(), usb_fs_name(c.fs), std::strerror(errno));
            ::rmdir(v.dir.c_str());
            return false;
        }
        plog("usb storage: %s (%s) read-only at %s", c.node.c_str(), usb_fs_name(c.fs), v.dir.c_str());
        vols_.push_back(v);
        return true;
    }

    // Lazy: files the engine still has open stay readable until closed (a stick pulled out).
    void detach(const std::string& dir) {
        if (os_.umount(dir.c_str(), MNT_DETACH) != 0 && errno != EINVAL && errno != ENOENT)
            plog("usb storage: umount %s: %s", dir.c_str(), std::strerror(errno));
        ::rmdir(dir.c_str());
    }

    bool remount(const Volume& v, bool ro) {
        unsigned long fl = MS_REMOUNT | MS_NOEXEC | MS_NOSUID | MS_NODEV | MS_NOATIME;
        if (ro) fl |= MS_RDONLY;
        if (os_.mount(nullptr, v.dir.c_str(), nullptr, fl, usb_fs_data(v.fs)) == 0) return true;
        plog("usb storage: remount %s %s: %s", v.dir.c_str(), ro ? "ro" : "rw", std::strerror(errno));
        return false;
    }

    // One directory below `parent`: opened with O_NOFOLLOW (a symlink planted on the stick is refused, ELOOP),
    // made first when it is not there. -1 on any failure. The caller closes it.
    static int open_subdir(int parent, const char* name, bool create) {
        const int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
        int fd = ::openat(parent, name, flags);
        if (fd < 0 && create && errno == ENOENT) {
            if (::mkdirat(parent, name, 0755) != 0 && errno != EEXIST) return -1;
            fd = ::openat(parent, name, flags);   // after a mkdir race or a symlink at the name: still NOFOLLOW
        }
        return fd;
    }

    // The sticks are untrusted (ext and NTFS keep symlinks, and this runs as root): every component below the
    // volume is opened with openat and O_NOFOLLOW, never by a path string; the file is made new (O_EXCL,
    // O_NOFOLLOW) under a ".part" name and renamed inside the directory descriptor already held.
    static Export copy_into(int in, const std::string& volume_dir, const char* rel) {
        int dir = ::open(volume_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (dir < 0) return WriteFailed;
        std::string path = std::string("KERN/") + rel;   // rel is checked by usb_rel_ok: no "..", no empty part
        std::string leaf;
        for (size_t pos = 0;;) {
            const size_t e = path.find('/', pos);
            if (e == std::string::npos) {
                leaf = path.substr(pos);
                break;
            }
            const int next = open_subdir(dir, path.substr(pos, e - pos).c_str(), true);
            ::close(dir);
            if (next < 0) return WriteFailed;
            dir = next;
            pos = e + 1;
        }
        const std::string tmp = leaf + ".part";
        const int wflags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
        int out = ::openat(dir, tmp.c_str(), wflags, 0644);
        if (out < 0 && errno == EEXIST) {   // a leftover, or something planted: removed (never followed), made new
            if (::unlinkat(dir, tmp.c_str(), 0) == 0) out = ::openat(dir, tmp.c_str(), wflags, 0644);
        }
        if (out < 0) {
            ::close(dir);
            return WriteFailed;
        }
        char buf[1 << 16];
        bool ok = true;
        for (;;) {
            const ssize_t n = ::read(in, buf, sizeof buf);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                ok = n == 0;
                break;
            }
            for (ssize_t w = 0; w < n;) {
                const ssize_t k = ::write(out, buf + w, size_t(n - w));
                if (k < 0 && errno == EINTR) continue;
                if (k <= 0) {
                    ok = false;
                    break;
                }
                w += k;
            }
            if (!ok) break;
        }
        ok = ok && ::fsync(out) == 0;
        ::close(out);
        // rename replaces a symlink at the final name by the file, it never follows it
        if (ok) ok = ::renameat(dir, tmp.c_str(), dir, leaf.c_str()) == 0;
        if (ok) {
            ::fsync(dir);
            ::close(dir);
            return Ok;
        }
        ::unlinkat(dir, tmp.c_str(), 0);
        ::close(dir);
        return WriteFailed;
    }

    template <class... A>
    void note_once(const std::string& id, const char* fmt, A... a) const {
        for (const std::string& n : noted_)
            if (n == id) return;
        noted_.push_back(id);
        plog(fmt, a...);
    }

    UsbOs os_;
    std::string root_, protect_src_;
    std::vector<std::string> never_;
    std::vector<Volume> vols_;
    std::vector<std::string> failed_;
    mutable std::vector<std::string> noted_;
};

}  // namespace kern::plat
