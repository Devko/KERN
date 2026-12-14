// KERN platform, Force: USB storage (platform.hpp usb_storage_*; docs/concept/38 §2). A thread of its own
// runs UsbVolumes::poll() every 2 s: a mount of a dirty or slow stick can take seconds and must never
// hold the storage thread. At start it also releases mounts an earlier run left below Samples/USB.
//
// Owner: platform agent.
#include <pthread.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include "platform/platform.hpp"
#include "platform/posix/plog.hpp"
#include "platform/posix/usb_volumes.hpp"

namespace kern {
namespace {
std::mutex g_mu;
std::condition_variable g_cv;
std::unique_ptr<plat::UsbVolumes> g_vols;
std::thread g_thread;
bool g_stop = false;
}  // namespace

bool usb_storage_start(const char* data_dir) {
    if (g_thread.joinable() || !data_dir || !*data_dir) return false;
    const char* off = std::getenv("KERN_USB_STORAGE");   // =0 turns it off
    if (off && off[0] == '0') {
        plat::plog("usb storage: off (KERN_USB_STORAGE=0)");
        return false;
    }
    g_vols.reset(new plat::UsbVolumes(data_dir));
    g_stop = false;
    g_thread = std::thread([] {
        pthread_setname_np(pthread_self(), "kern-usb");   // ordinary priority, any core
        std::unique_lock<std::mutex> lk(g_mu);
        g_vols->release_all();   // stale mounts of a crashed run
        while (!g_stop) {
            g_vols->poll();
            g_cv.wait_for(lk, std::chrono::seconds(2), [] { return g_stop; });
        }
        g_vols->release_all();
    });
    return true;
}

void usb_storage_stop() {
    if (!g_thread.joinable()) return;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_stop = true;
    }
    g_cv.notify_all();
    g_thread.join();
    g_vols.reset();
}

int usb_storage_export(const char* name, const char* src, const char* rel) {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_vols ? int(g_vols->export_file(name, src, rel)) : -1;
}

}  // namespace kern
