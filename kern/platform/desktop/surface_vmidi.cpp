// KERN platform, desktop: SurfacePort on the virtual surface's shared memory (ipc/shm.hpp
// VmidiLayout). kern-vsurface writes the bytes the Force panel would send into to_engine[port] and
// reads what KERN sends from to_surface[port], so the Force protocol runs unchanged (05 §3).
//
// Owner: surface agent.
#include "../../ipc/shm.hpp"
#include "../platform.hpp"
#include "../posix/plog.hpp"

namespace kern {

namespace {

class VmidiPort final : public SurfacePort {
public:
    bool open() override {
        if (!v_) v_ = vmidi_create_or_attach();
        if (!v_) plat::plog("surface: no vmidi segment; start kern-vsurface or check /dev/shm");
        return v_ != nullptr;
    }
    int read(int port, uint8_t* buf, int max) override {
        if (!v_ || port < 0 || port >= 3) return -1;
        int n = 0;
        while (n < max && v_->to_engine[port].pop(buf[n])) ++n;
        return n;
    }
    int write(int port, const uint8_t* buf, int n) override {
        if (!v_ || port < 0 || port >= 3) return -1;
        int w = 0;
        while (w < n && v_->to_surface[port].push(buf[w])) ++w;
        return w;
    }
    const char* name() const override { return "vmidi (kern-vsurface)"; }

private:
    VmidiLayout* v_ = nullptr;
};

}  // namespace

SurfacePort* make_surface_port() { return new VmidiPort(); }

}  // namespace kern
