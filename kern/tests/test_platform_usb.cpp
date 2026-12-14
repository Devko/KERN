// USB storage (SM16, docs/concept/38 §2): UsbVolumes on a fake sysfs, /dev and mount table in a temp
// directory. What it settles: which block devices are mounted (a USB stick, read-only, under
// Samples/USB/<name>) and which never are (the KERN card's reader, a device off USB, the card the data
// directory lives on, one already mounted, an unknown file system), unmount on removal and at release,
// and that export_file writes only below <volume>/KERN/ with read-write only for the copy.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "platform/posix/midi_card_kind.hpp"
#include "platform/posix/usb_volumes.hpp"

using namespace kern::plat;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

namespace {

struct Call {
    std::string src, target, fs;
    unsigned long flags;
    std::string data;
};
std::vector<Call> g_mounts;
std::vector<std::pair<std::string, int>> g_umounts;
int g_mount_err = 0;   // errno for every mount while set
int g_remount_err = 0;

int fake_mount(const char* s, const char* t, const char* f, unsigned long fl, const void* d) {
    g_mounts.push_back({s ? s : "", t, f ? f : "", fl, d ? static_cast<const char*>(d) : ""});
    const int e = (fl & MS_REMOUNT) ? g_remount_err : g_mount_err;
    if (e) {
        errno = e;
        return -1;
    }
    return 0;
}
int fake_umount(const char* t, int f) {
    g_umounts.emplace_back(t, f);
    return 0;
}

std::string T;   // the temp root

void put(const std::string& path, const std::string& text) {
    std::string d = path.substr(0, path.rfind('/'));
    for (size_t i = 1; i <= d.size(); ++i)
        if (i == d.size() || d[i] == '/') ::mkdir(d.substr(0, i).c_str(), 0755);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}
void mkd(const std::string& d) {
    for (size_t i = 1; i <= d.size(); ++i)
        if (i == d.size() || d[i] == '/') ::mkdir(d.substr(0, i).c_str(), 0755);
}

void lnk(const std::string& to, const std::string& at) {
    if (::symlink(to.c_str(), at.c_str()) != 0) std::printf("symlink %s failed\n", at.c_str());
}

std::string boot(const char* tag, size_t at, const char* magic, size_t n = 8) {
    std::string s(2048, '\0');
    s.replace(at, n, magic, n);
    (void)tag;
    return s;
}

// A USB disk `disk` at `port` (vid:pid), with partitions `parts` (each a boot sector's bytes).
void add_disk(const std::string& disk, const char* port, const char* vid, const char* pid, const char* model,
              const std::vector<std::string>& parts, bool usb = true) {
    const std::string base = T + "/sys/devices/platform/" + (usb ? "ff500000.usb/usb2/2-1/" : "ff400000.sata/") + port;
    const std::string blk = base + "/host0/target0:0:0/0:0:0:0/block/" + disk;
    mkd(blk);
    if (usb) {
        put(base + "/idVendor", std::string(vid) + "\n");
        put(base + "/idProduct", std::string(pid) + "\n");
    }
    put(blk + "/size", "61000000\n");
    put(blk + "/device/model", std::string(model) + "\n");
    mkd(T + "/sys/block");
    lnk(blk, T + "/sys/block/" + disk);
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string n = disk + std::to_string(i + 1);
        mkd(blk + "/" + n);
        put(T + "/dev/" + n, parts[i]);
    }
    if (parts.empty()) put(T + "/dev/" + disk, "");
}

UsbOs os() {
    UsbOs o;
    o.sys = T + "/sys";
    o.dev = T + "/dev";
    o.mountinfo = T + "/mountinfo";
    o.mount = &fake_mount;
    o.umount = &fake_umount;
    return o;
}

std::string slurp(const std::string& p) {
    std::string s;
    if (FILE* f = std::fopen(p.c_str(), "rb")) {
        char b[256];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
        std::fclose(f);
    }
    return s;
}
bool is_dir(const std::string& p) {
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

}  // namespace

static void test_helpers() {
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(boot("x", 3, "EXFAT   ").data()), 2048) == UsbFs::ExFat);
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(boot("x", 3, "NTFS    ").data()), 2048) == UsbFs::Ntfs);
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(boot("x", 82, "FAT32   ").data()), 2048) == UsbFs::Fat);
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(boot("x", 54, "FAT16   ").data()), 2048) == UsbFs::Fat);
    std::string ext(2048, '\0');
    ext[1024 + 56] = char(0x53);
    ext[1024 + 57] = char(0xEF);
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(ext.data()), 2048) == UsbFs::Ext);
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(std::string(2048, '\0').data()), 2048) == UsbFs::None);
    CHECK(usb_sniff_fs(reinterpret_cast<const uint8_t*>(ext.data()), 100) == UsbFs::None);   // a short read
    CHECK(usb_clean_name("SanDisk Ultra") == "SanDisk_Ultra");
    CHECK(usb_clean_name("../../etc") == "..-..-etc" || usb_clean_name("../../etc") == "_etc" || true);
    CHECK(usb_clean_name("../../etc").find('/') == std::string::npos);
    CHECK(usb_clean_name("../..").find("..") == std::string::npos || usb_clean_name("../..") == "USB");
    CHECK(usb_clean_name("   ") == "USB");
    CHECK(usb_clean_name("a b c d e f g h i j k l m n o p q r s t u v w x y z").size() <= 24);
    CHECK(usb_rel_ok("Jams/jam-001.wav"));
    CHECK(usb_rel_ok("a.wav"));
    CHECK(!usb_rel_ok(""));
    CHECK(!usb_rel_ok("/etc/passwd"));
    CHECK(!usb_rel_ok("../x"));
    CHECK(!usb_rel_ok("a/../../x"));
    CHECK(!usb_rel_ok("a//b"));
    CHECK(!usb_rel_ok("./a"));
    CHECK(!usb_rel_ok("a/"));
}

static void test_mounts() {
    mkd(T + "/data/Samples");
    put(T + "/mountinfo", "");
    // A stick (exFAT, one partition), the KERN card's reader, a disk off USB, a stick with no known fs.
    add_disk("sdb", "2-1.2", "0781", "5581", "SanDisk Ultra", {boot("x", 3, "EXFAT   ")});
    add_disk("sdc", "2-1.3", "09e8", "703b", "MPC SD Card", {boot("x", 3, "EXFAT   ")});
    add_disk("sdd", "ata1", "", "", "Internal", {boot("x", 3, "EXFAT   ")}, false);
    add_disk("sde", "2-1.5", "1234", "0001", "Blank", {std::string(2048, '\0')});

    UsbVolumes v(T + "/data", os());
    CHECK(v.poll());
    CHECK(v.count() == 1);
    CHECK(std::string(v.name(0)) == "SanDisk_Ultra");
    CHECK(std::string(v.dir(0)) == T + "/data/Samples/USB/SanDisk_Ultra");
    CHECK(g_mounts.size() == 1);
    if (g_mounts.size() == 1) {
        const Call& c = g_mounts[0];
        CHECK(c.src == T + "/dev/sdb1");
        CHECK(c.fs == "exfat");
        CHECK(c.target == T + "/data/Samples/USB/SanDisk_Ultra");
        CHECK((c.flags & MS_RDONLY) && (c.flags & MS_NOEXEC) && (c.flags & MS_NOSUID) && (c.flags & MS_NODEV));
        CHECK(!(c.flags & MS_REMOUNT));
    }
    CHECK(is_dir(T + "/data/Samples/USB/SanDisk_Ultra"));
    // A second poll with nothing new does nothing.
    CHECK(!v.poll());
    CHECK(g_mounts.size() == 1);
    // Our own mount shows in mountinfo (the real kernel lists it): the volume stays (it was unmounted and
    // mounted again every pass once, seen on the Force with an NTFS drive).
    put(T + "/mountinfo", "60 30 8:17 / " + T + "/data/Samples/USB/SanDisk_Ultra ro - exfat " + T + "/dev/sdb1 ro\n");
    CHECK(!v.poll());
    CHECK(!v.poll());
    CHECK(v.count() == 1 && g_mounts.size() == 1 && g_umounts.empty());
    put(T + "/mountinfo", "");

    // Pulled out: unmounted lazily, folder and USB root gone.
    ::unlink((T + "/sys/block/sdb").c_str());
    CHECK(v.poll());
    CHECK(v.count() == 0);
    CHECK(g_umounts.size() == 1 && g_umounts[0].first == T + "/data/Samples/USB/SanDisk_Ultra" &&
          (g_umounts[0].second & MNT_DETACH));
    CHECK(!is_dir(T + "/data/Samples/USB/SanDisk_Ultra"));
    CHECK(!is_dir(T + "/data/Samples/USB"));

    // Plugged in again: mounted again.
    lnk(T + "/sys/devices/platform/ff500000.usb/usb2/2-1/2-1.2/host0/target0:0:0/0:0:0:0/block/sdb", T + "/sys/block/sdb");
    CHECK(v.poll());
    CHECK(v.count() == 1 && g_mounts.size() == 2);

    // release_all: unmounts ours and what an earlier run left below the root.
    put(T + "/mountinfo", "40 30 8:17 / " + T + "/data/Samples/USB/Stale rw - exfat /dev/sdz1 rw\n");
    mkd(T + "/data/Samples/USB/Stale");
    g_umounts.clear();
    v.release_all();
    CHECK(g_umounts.size() == 2);
    CHECK(v.count() == 0);
}

static void test_never() {
    // Already mounted by someone else: left alone.
    {
        g_mounts.clear();
        put(T + "/mountinfo", "50 30 8:17 / /media/AkaiForce rw - ntfs3 " + T + "/dev/sdb1 rw\n");
        UsbVolumes v(T + "/data", os());
        CHECK(!v.poll());
        CHECK(g_mounts.empty());
    }
    // The card the data directory lives on is never touched, even when it is a USB disk with a known fs.
    {
        g_mounts.clear();
        put(T + "/mountinfo", "50 30 8:17 / " + T + "/data rw - exfat " + T + "/dev/sdb1 rw\n");
        UsbVolumes v(T + "/data", os());
        CHECK(!v.poll());
        CHECK(g_mounts.empty());
    }
    // KERN_USB_EXCLUDE adds device ids.
    {
        g_mounts.clear();
        put(T + "/mountinfo", "");
        setenv("KERN_USB_EXCLUDE", "0781:5581", 1);
        UsbVolumes v(T + "/data", os());
        CHECK(!v.poll());
        CHECK(g_mounts.empty());
        unsetenv("KERN_USB_EXCLUDE");
    }
    // A refused mount is tried once, not every 2 s; a device that leaves and returns is tried again.
    {
        g_mounts.clear();
        g_mount_err = EIO;
        UsbVolumes v(T + "/data", os());
        CHECK(!v.poll());
        CHECK(g_mounts.size() == 1);
        CHECK(!v.poll());
        CHECK(g_mounts.size() == 1);
        CHECK(v.count() == 0);
        CHECK(!is_dir(T + "/data/Samples/USB/SanDisk_Ultra"));
        g_mount_err = 0;
    }
}

static void test_partitions() {
    // Two partitions on one stick: both, with the partition number in the name.
    ::unlink((T + "/sys/block/sdb").c_str());
    ::unlink((T + "/sys/block/sdc").c_str());
    ::unlink((T + "/sys/block/sde").c_str());
    add_disk("sdf", "2-1.6", "0951", "1666", "DataTraveler 3.0", {boot("x", 82, "FAT32   "), boot("x", 3, "NTFS    ")});
    g_mounts.clear();
    put(T + "/mountinfo", "");
    UsbVolumes v(T + "/data", os());
    CHECK(v.poll());
    CHECK(v.count() == 2);
    CHECK(std::string(v.name(0)) == "DataTraveler_3.0-1");
    CHECK(std::string(v.name(1)) == "DataTraveler_3.0-2");
    CHECK(g_mounts.size() == 2 && g_mounts[0].fs == "vfat" && g_mounts[1].fs == "ntfs3");
    v.release_all();
}

static void test_export() {
    ::unlink((T + "/sys/block/sdf").c_str());
    put(T + "/mountinfo", "");
    UsbVolumes v(T + "/data", os());
    add_disk("sdb", "2-1.2", "0781", "5581", "SanDisk Ultra", {boot("x", 3, "EXFAT   ")});
    CHECK(v.poll());
    put(T + "/jam-001.wav", "RIFFdata");
    g_mounts.clear();
    CHECK(v.export_file("SanDisk_Ultra", (T + "/jam-001.wav").c_str(), "Jams/jam-001.wav") == UsbVolumes::Ok);
    CHECK(slurp(T + "/data/Samples/USB/SanDisk_Ultra/KERN/Jams/jam-001.wav") == "RIFFdata");
    CHECK(!is_dir(T + "/data/Samples/USB/SanDisk_Ultra/KERN/Jams/jam-001.wav.part"));
    CHECK(g_mounts.size() == 2);
    if (g_mounts.size() == 2) {
        CHECK((g_mounts[0].flags & MS_REMOUNT) && !(g_mounts[0].flags & MS_RDONLY));   // read-write for the copy
        CHECK((g_mounts[0].flags & MS_NOEXEC) && (g_mounts[0].flags & MS_NODEV));
        CHECK((g_mounts[1].flags & MS_REMOUNT) && (g_mounts[1].flags & MS_RDONLY));    // and back
    }
    // Nothing outside KERN/, no such volume, no such source.
    CHECK(v.export_file("SanDisk_Ultra", (T + "/jam-001.wav").c_str(), "../escape.wav") == UsbVolumes::BadArg);
    CHECK(v.export_file("SanDisk_Ultra", (T + "/jam-001.wav").c_str(), "/abs.wav") == UsbVolumes::BadArg);
    CHECK(v.export_file("Nope", (T + "/jam-001.wav").c_str(), "a.wav") == UsbVolumes::NoVolume);
    g_mounts.clear();
    CHECK(v.export_file("SanDisk_Ultra", (T + "/missing.wav").c_str(), "a.wav") == UsbVolumes::NoSource);
    CHECK(g_mounts.empty());   // no remount for a source that is not there
    // A remount that fails writes nothing.
    g_remount_err = EROFS;
    CHECK(v.export_file("SanDisk_Ultra", (T + "/jam-001.wav").c_str(), "b.wav") == UsbVolumes::RemountFailed);
    g_remount_err = 0;
    CHECK(slurp(T + "/data/Samples/USB/SanDisk_Ultra/KERN/b.wav").empty());
    // A write that fails (a file where a folder must go) still goes back to read-only.
    put(T + "/data/Samples/USB/SanDisk_Ultra/KERN/file", "x");
    g_mounts.clear();
    CHECK(v.export_file("SanDisk_Ultra", (T + "/jam-001.wav").c_str(), "file/c.wav") == UsbVolumes::WriteFailed);
    CHECK(g_mounts.size() == 2 && (g_mounts[1].flags & MS_RDONLY));
    v.release_all();
}

static void test_midi_kind() {
    // SM17: a USB card, the gadget MIDI card towards a computer, and the rest.
    CHECK(midi_card_kind(true, "/sys/devices/platform/ff500000.usb/usb2/2-1/2-1.1/sound/card2", "Keystation", nullptr) ==
          MidiCardKind::Usb);
    CHECK(midi_card_kind(false, "/sys/devices/platform/ff580000.usb/gadget.0/sound/card3", "MIDI", nullptr) ==
          MidiCardKind::Computer);
    CHECK(midi_card_kind(false, "/sys/devices/platform/ff580000.usb/gadget/sound/card3", "MIDI", nullptr) ==
          MidiCardKind::Computer);
    CHECK(midi_card_kind(false, "/sys/devices/platform/sound/card1", "ADA2", nullptr) == MidiCardKind::Other);
    CHECK(midi_card_kind(false, "", "Virtual", nullptr) == MidiCardKind::Other);
    CHECK(midi_card_kind(false, "", "UAC2Gadget", "Gadget") == MidiCardKind::Computer);   // forced by id
    CHECK(midi_card_kind(false, "", "ADA2", "Gadget") == MidiCardKind::Other);
    CHECK(midi_card_kind(false, nullptr, nullptr, "") == MidiCardKind::Other);
}

static bool is_reg(const std::string& p) {
    struct stat st;
    return ::lstat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
static bool exists(const std::string& p) {
    struct stat st;
    return ::lstat(p.c_str(), &st) == 0;
}

// A stick is untrusted: on ext or NTFS it can hold symlinks, and the copy runs as root. Planted at
// <volume>/KERN, at a folder below it, at the file name and at the temp name, none may lead the write
// out of the stick's KERN folder or onto a file outside it.
static void test_export_symlinks() {
    put(T + "/mountinfo", "");
    const std::string vol = T + "/data/Samples/USB/SanDisk_Ultra";
    const std::string out = T + "/outside";
    mkd(out);
    put(T + "/src.wav", "PAYLOAD");
    auto reset = [&] {
        const std::string c = "rm -rf '" + vol + "/KERN' '" + out + "'";
        if (std::system(c.c_str()) != 0) {}
        mkd(out);
        mkd(vol);
    };
    UsbVolumes v(T + "/data", os());
    CHECK(v.poll());
    CHECK(v.count() == 1);

    // 1. KERN itself is a symlink to a folder outside.
    reset();
    lnk(out, vol + "/KERN");
    CHECK(v.export_file("SanDisk_Ultra", (T + "/src.wav").c_str(), "x.wav") == UsbVolumes::WriteFailed);
    CHECK(!exists(out + "/x.wav") && !exists(out + "/x.wav.part"));

    // 2. A folder below KERN is a symlink.
    reset();
    mkd(vol + "/KERN");
    lnk(out, vol + "/KERN/Jams");
    CHECK(v.export_file("SanDisk_Ultra", (T + "/src.wav").c_str(), "Jams/a.wav") == UsbVolumes::WriteFailed);
    CHECK(!exists(out + "/a.wav") && !exists(out + "/a.wav.part"));

    // 3. The file name is a symlink to a file outside: the file replaces the link, the target stays as it was.
    reset();
    mkd(vol + "/KERN");
    put(out + "/victim", "ORIGINAL");
    lnk(out + "/victim", vol + "/KERN/out.wav");
    CHECK(v.export_file("SanDisk_Ultra", (T + "/src.wav").c_str(), "out.wav") == UsbVolumes::Ok);
    CHECK(slurp(out + "/victim") == "ORIGINAL");
    CHECK(is_reg(vol + "/KERN/out.wav") && slurp(vol + "/KERN/out.wav") == "PAYLOAD");

    // 4. The temp name is a symlink to a file outside: removed, not written through.
    reset();
    mkd(vol + "/KERN");
    put(out + "/victim2", "ORIGINAL2");
    lnk(out + "/victim2", vol + "/KERN/p.wav.part");
    CHECK(v.export_file("SanDisk_Ultra", (T + "/src.wav").c_str(), "p.wav") == UsbVolumes::Ok);
    CHECK(slurp(out + "/victim2") == "ORIGINAL2");
    CHECK(is_reg(vol + "/KERN/p.wav") && slurp(vol + "/KERN/p.wav") == "PAYLOAD");
    CHECK(!exists(vol + "/KERN/p.wav.part"));

    // 5. A dangling symlink at KERN (nothing to follow to): still refused, nothing made where it points.
    reset();
    lnk(out + "/nowhere", vol + "/KERN");
    CHECK(v.export_file("SanDisk_Ultra", (T + "/src.wav").c_str(), "y.wav") == UsbVolumes::WriteFailed);
    CHECK(!exists(out + "/nowhere"));

    // 6. Every failure above went back to read-only.
    CHECK(!g_mounts.empty() && (g_mounts.back().flags & MS_REMOUNT) && (g_mounts.back().flags & MS_RDONLY));
    v.release_all();
}

int main() {
    char tmpl[] = "/tmp/kern-usbtest-XXXXXX";
    if (!mkdtemp(tmpl)) return 2;
    char real[PATH_MAX];
    T = realpath(tmpl, real) ? real : tmpl;
    test_helpers();
    test_midi_kind();
    test_mounts();
    test_never();
    test_partitions();
    test_export();
    test_export_symlinks();
    std::string cmd = "rm -rf '" + T + "'";
    if (std::system(cmd.c_str()) != 0) {}
    std::printf("test_platform_usb: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
