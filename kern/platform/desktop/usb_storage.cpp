// KERN platform, desktop: USB storage (platform.hpp usb_storage_*). There is nothing to mount on a PC;
// KERN_USB_SIM=<folder> makes that folder appear as Samples/USB/SIM (a symlink), so the browser's USB
// folder can be tried in the simulator.
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <string>
#include "platform/platform.hpp"

namespace kern {

bool usb_storage_start(const char* data_dir) {
    const char* sim = std::getenv("KERN_USB_SIM");
    if (!data_dir || !*data_dir || !sim || !*sim) return false;
    const std::string root = std::string(data_dir) + "/Samples/USB";
    ::mkdir((std::string(data_dir) + "/Samples").c_str(), 0755);
    ::mkdir(root.c_str(), 0755);
    const std::string link = root + "/SIM";
    ::unlink(link.c_str());
    return ::symlink(sim, link.c_str()) == 0;
}

void usb_storage_stop() {}   // the symlink stays in the desktop data folder, harmless

int usb_storage_export(const char*, const char*, const char*) { return -1; }

}  // namespace kern
