// One serial, cancellable background renderer. No live sample bank or audio-thread work is borrowed.
#include "storage.hpp"
#include "engine.hpp"
#include "machine_bank.hpp"
#include "render_memory.hpp"
#include "sample_browser.hpp"
#include "../core/sample_zones.hpp"
#include "../core/machines.hpp"
#include "../machines/buses.hpp"
#include "../platform/platform.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <new>
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>

namespace kern {
struct Storage::PreviewWorker {
    pthread_t thread{};
    bool thread_running=false;
    std::atomic<bool> stop{false}, done{true};
    Engine* owner = nullptr;
    std::unique_ptr<Engine> renderer;
    std::unique_ptr<Project> project;
    std::unique_ptr<float[]> stems;
    std::unique_ptr<double[]> window;
    PreviewRequest request{};
    PreviewResult result{};
    bool result_pending=false;
    uint64_t next_memory_check = 0;
    char root[512]{};
};
namespace {
constexpr uint64_t kSampleBudget = render_memory::kPreviewSamples;
constexpr int kRate = 44100, kWindow = 17640;
struct Biquad {
    double b0=1,b1=0,b2=0,a1=0,a2=0,z1=0,z2=0;
    double run(double x) { const double y=b0*x+z1; z1=b1*x-a1*y+z2; z2=b2*x-a2*y; return y; }
};
void weighting(Biquad& shelf, Biquad& hp) {
    double k=std::tan(3.141592653589793*1681.974450955533/kRate), q=.7071752369554196;
    const double vh=std::pow(10.,3.999843853973347/20.),vb=std::pow(vh,.4996667741545416);
    double a=1+k/q+k*k;
    shelf={(vh+vb*k/q+k*k)/a,2*(k*k-vh)/a,(vh-vb*k/q+k*k)/a,2*(k*k-1)/a,(1-k/q+k*k)/a};
    k=std::tan(3.141592653589793*38.13547087602444/kRate);q=.5003270373238773;a=1+k/q+k*k;
    hp={1,-2,1,2*(k*k-1)/a,(1-k/q+k*k)/a};
}
bool current(const Storage::PreviewWorker& j) {
    return !j.stop.load(std::memory_order_relaxed) &&
           j.owner->preview_wanted_token.load(std::memory_order_acquire)==j.request.token;
}
Command note(Cmd kind,int pitch) { Command c{};c.type=kind;c.a=int16_t(pitch);c.b=100;return c; }
// Keep publication out of allocation-failure control flow (GCC object-size analysis otherwise
// mistakes a nested ring's payload for its atomic head under strict stringop-overflow checks).
[[gnu::noinline]] bool publish_result(Engine& e,const PreviewResult& result) { return e.from_preview.push(result); }
// WAV decoders can expand 8-bit PCM to float by 4x. Admit that upper bound before allocation.
int acquire(Engine& e,const char* root,const char* path,uint64_t& admitted) {
    if (!sample_name_ok(path)) return -1;
    auto& bank=e.machine_bank().samples();
    if (const int s=bank.find(path);s>=0) return s;
    char full[768];
    if (std::snprintf(full,sizeof full,"%s/%s",root,path)>=int(sizeof full)) return -1;
    struct stat st{};
    if (::stat(full,&st)||!S_ISREG(st.st_mode)||st.st_size<=0||
        uint64_t(st.st_size)>kSampleBudget/4||admitted+4*uint64_t(st.st_size)>kSampleBudget||
        bank.bytes()+5*uint64_t(st.st_size)>kSampleBudget) return -1;
    admitted+=4*uint64_t(st.st_size);
    SampleLoad why;
    const int s=bank.acquire(root,path,why);
    return s>=0 && bank.bytes()<=kSampleBudget ? s : -1;
}
bool prepare(Engine& e,Project& p,const PreviewSound& sound,const char* root,
             uint64_t& admitted,const Preset* preset,bool factory) {
    project_init(p);p.track_count=1;p.tracks[0]=sound.track;
    Track& t=p.tracks[0];t.mute=t.solo=0;t.params[kPDelay]=t.params[kPReverb]=t.params[kPChorus]=0;
    if (t.machine==uint8_t(MachineId::Midi)) return false;
    if (!machine_has(MachineId(t.machine),kMachSampleMap)) {t.smap={};return true;}
    if (t.smap.nzones>kSampleZones) return false;
    const char* wanted=preset?preset_sample_wanted(*preset,factory,t.smap.nzones>0):"";
    const SampleMap previous=t.smap;
    if (wanted[0]) {
        if (!sample_name_ok(wanted)) return false;
        char path[768];
        if (std::snprintf(path,sizeof path,"%s/%s",root,wanted)>=int(sizeof path)) return false;
        struct stat st{};
        if (::stat(path,&st)) return false;
        t.smap={};
        if (S_ISDIR(st.st_mode)) {
            char names[kSampleZones+1][kSamplePathLen]{};
            const int n=sample_folder_wavs(root,wanted,names,kSampleZones+1);
            if (n<1||n>kSampleZones) return false;
            ZoneFile files[kSampleZones]{};
            for (int z=0;z<n;++z) {
                if (std::snprintf(p.sample_path[z],kSamplePathLen,"%s/%s",wanted,names[z])>=kSamplePathLen) return false;
                const int slot=acquire(e,root,p.sample_path[z],admitted);
                if (slot<0) return false;
                const auto* data=e.machine_bank().samples().table().get(slot);
                files[z]={uint8_t(z),data?data->root:-1,names[z]};
                p.sample_slot[z]=uint8_t(slot);p.sample_serial[z]=e.machine_bank().samples().serial(slot);
            }
            if (sample_zones_from_files(files,n,t.smap)||!t.smap.nzones) return false;
        } else {
            t.smap.nzones=1;t.smap.zones[0]=kZoneDefault;t.smap.zones[0].slot=0;t.smap.zones[0].root=kZoneFileRoot;
            std::snprintf(p.sample_path[0],kSamplePathLen,"%s",wanted);
            const int slot=acquire(e,root,wanted,admitted);
            if (slot<0) return false;
            p.sample_slot[0]=uint8_t(slot);p.sample_serial[0]=e.machine_bank().samples().serial(slot);
        }
        if (MachineId(t.machine)==MachineId::Rack) for(int z=0;z<t.smap.nzones;++z){
            auto& zone=t.smap.zones[z];
            if(t.smap.nzones==1)zone.root=kRackFirstNote;
            zone.key_lo=zone.key_hi=zone.root;zone.vel_lo=1;zone.vel_hi=127;
            const int pad=int(zone.root)-kRackFirstNote;
            if(preset&&pad>=0&&pad<kRackPads&&((preset->pad_has>>pad)&1u))zone.pad=preset->pad[pad];
            else for(int old=0;old<previous.nzones&&old<kSampleZones;++old)
                if(previous.zones[old].root==zone.root){zone.pad=previous.zones[old].pad;break;}
        }
    } else for (int z=0;z<t.smap.nzones&&z<kSampleZones;++z) {
        const char* path=sound.sample_path[z];
        const int slot=path[0]?acquire(e,root,path,admitted):-1;
        if (slot<0) return false;
        t.smap.zones[z].slot=uint8_t(z);
        std::snprintf(p.sample_path[z],kSamplePathLen,"%s",path);
        p.sample_slot[z]=uint8_t(slot);p.sample_serial[z]=e.machine_bank().samples().serial(slot);
    }
    return true;
}
double measure(Storage::PreviewWorker& j,const PreviewSound& sound,const Preset* preset,bool factory,uint64_t& admitted) {
    Project* p=j.project.get();
    Engine& e=*j.renderer;
    if (!prepare(e,*p,sound,j.root,admitted,preset,factory)) return -1;
    float* stems=j.stems.get();
    double* window=j.window.get();
    double best=0;
    const MachineId machine=MachineId(p->tracks[0].machine);
    const int base=param_index(param_def(machine,kPNote),p->tracks[0].params[kPNote]);
    for (int pass=0;pass<2;++pass) {
        if (!current(j)) return -1;
        e.set_project(*p);
        // Clear prior-job insert state and settle gain ramps before the comparison attack.
        // Otherwise a nominally silent candidate can inherit a few milliseconds of the reference.
        Command clear{};clear.type=Cmd::Panic;e.command(clear);
        float settling[2*Engine::kBlock];
        for(int i=0;i<1024;++i){
            if(!current(j))return -1;
            e.render(settling,Engine::kBlock);
            if(i>=95&&!e.panicking())break;
        }
        if(e.panicking())return -1; // unavailable if bounded buffer clearing could not finish
        e.set_export_taps(stems,nullptr,nullptr);
        const int pitch=std::min(127,base+12*pass);
        e.command(note(Cmd::NoteOn,pitch));
        Biquad shelf[2],hp[2];for(int c=0;c<2;++c)weighting(shelf[c],hp[c]);
        std::fill(window,window+kWindow,0.);double energy=0;int pos=0,seen=0;
        float output[2*Engine::kBlock];bool off=false;
        for (int frame=0;frame<kRate;frame+=Engine::kBlock) {
            if (!current(j)) {e.set_export_taps(nullptr,nullptr,nullptr);return -1;}
            if(!off&&frame>=int(.6*kRate)){e.command(note(Cmd::NoteOff,pitch));off=true;}
            e.render(output,Engine::kBlock);
            for(int i=0;i<Engine::kBlock;++i){
                const double l=hp[0].run(shelf[0].run(stems[i]));
                const double r=hp[1].run(shelf[1].run(stems[mach::Mixer::kMaxFrames+i]));
                const double v=l*l+r*r;
                if(!std::isfinite(v)){e.set_export_taps(nullptr,nullptr,nullptr);return -1;}
                energy+=v-window[pos];window[pos]=v;pos=(pos+1)%kWindow;
                if(++seen>=kWindow)best=std::max(best,energy/kWindow);
            }
        }
        e.set_export_taps(nullptr,nullptr,nullptr);
    }
    return best>1e-12?best:-1;
}
void preview_run(Storage::PreviewWorker& j) {
    sys::set_thread_background("kern-preview");
    j.result={j.request.token,j.request.candidate_seq,j.request.track,false,0};
#if defined(KERN_TARGET_FORCE)
    // Keep this optional renderer away from both the main audio core and render helpers.
    cpu_set_t cores;
    CPU_ZERO(&cores);
    CPU_SET(0,&cores);
    if(pthread_setaffinity_np(pthread_self(),sizeof cores,&cores)!=0){
        std::fprintf(stderr,"kern-engine: preset comparison unavailable: CPU 0 affinity failed\n");
        j.done.store(true,std::memory_order_release);return;
    }
#endif
    if (!j.renderer) {
        j.renderer.reset(new(std::nothrow) Engine);
        if(!j.renderer||!j.renderer->init(float(kRate), Engine::Role::Offline)){j.renderer.reset();j.done.store(true,std::memory_order_release);return;}
        j.renderer->set_werk_tables(j.owner->werk_tables());
        j.renderer->machine_bank().samples().set_decode_limit(kSampleBudget);
    }
    if(!j.project)j.project.reset(new(std::nothrow) Project);
    if(!j.stems)j.stems.reset(new(std::nothrow) float[mach::Mixer::kTracks*2*mach::Mixer::kMaxFrames]);
    if(!j.window)j.window.reset(new(std::nothrow) double[kWindow]);
    if(!j.project||!j.stems||!j.window){j.done.store(true,std::memory_order_release);return;}
    // Drop previous job voices and samples before admitting another bounded sample set.
    project_init(*j.project);j.project->track_count=1;
    j.renderer->set_project(*j.project);
    auto& samples=j.renderer->machine_bank().samples();
    for(int s=0;s<kSampleSlots;++s)samples.retire(s);
    float scratch[2*Engine::kBlock];for(int i=0;i<4;++i)j.renderer->render(scratch,Engine::kBlock);
    samples.collect();
    uint64_t admitted=0;
    const double a=current(j)?measure(j,j.request.reference,nullptr,false,admitted):-1;
    const double b=a>0&&current(j)?measure(j,j.request.candidate,&j.request.candidate_preset,j.request.candidate_factory,admitted):-1;
    if (a>0&&b>0&&current(j)) {j.result.ok=true;j.result.trim_db=float(std::clamp(10*std::log10(a/b),-18.,0.));}
    j.done.store(true,std::memory_order_release);
}
void release_preview_buffers(Storage::PreviewWorker& j) {
    j.renderer.reset();
    j.project.reset();
    j.stems.reset();
    j.window.reset();
}
} // namespace

bool Storage::reserve_export(uint64_t& sample_limit) {
    auto* j = preview_worker_;
    const bool running = j && !j->done.load(std::memory_order_acquire);
    if (render_memory::export_fits(render_memory::available(), running, sample_limit)) return true;
    if (!j || running || !j->renderer) return false;
    release_preview_buffers(*j);
    return render_memory::export_fits(render_memory::available(), false, sample_limit);
}

bool Storage::preview_poll(Engine& e) {
    if(preview_worker_&&!preview_worker_->done.load(std::memory_order_acquire))return false;
    if(preview_worker_&&preview_worker_->thread_running){
        pthread_join(preview_worker_->thread,nullptr);
        preview_worker_->thread_running=false;
        preview_worker_->result_pending=true;
    }
    if (preview_worker_ && preview_worker_->renderer) {
        const auto now = sys::now_ns();
        if (now >= preview_worker_->next_memory_check) {
            preview_worker_->next_memory_check = now + 1000000000ull;
            if (!render_memory::preview_fits(render_memory::available(), true))
                release_preview_buffers(*preview_worker_);
        }
    }
    if(preview_worker_&&preview_worker_->result_pending){
        if(preview_worker_->result.token==e.preview_wanted_token.load(std::memory_order_acquire)&&
           !publish_result(e,preview_worker_->result))return false;
        preview_worker_->result_pending=false;
    }
    PreviewRequest request,last;bool have=false;
    while(e.to_preview.pop(request))if(request.token==e.preview_wanted_token.load(std::memory_order_acquire)){last=request;have=true;}
    if(!have)return false;
    if(!preview_worker_)preview_worker_=new(std::nothrow) PreviewWorker;
    if(!preview_worker_){publish_result(e,PreviewResult{last.token,last.candidate_seq,last.track,false,0});return true;}
    auto& j=*preview_worker_;
    if (!render_memory::preview_fits(render_memory::available(), bool(j.renderer))) {
        release_preview_buffers(j);
        j.result={last.token,last.candidate_seq,last.track,false,0};
        j.result_pending=true;
        return true;
    }
    j.owner=&e;j.request=last;j.stop=false;j.done=false;
    std::snprintf(j.root,sizeof j.root,"%s/Samples",dir_);
    const int error=pthread_create(&j.thread,nullptr,[](void* arg)->void*{
        preview_run(*static_cast<PreviewWorker*>(arg));return nullptr;
    },&j);
    j.thread_running=error==0;
    if(error){j.done=true;j.result={last.token,last.candidate_seq,last.track,false,0};j.result_pending=true;}
    return true;
}
void Storage::preview_shutdown() {
    if(!preview_worker_)return;
    preview_worker_->stop.store(true,std::memory_order_relaxed);
    if(preview_worker_->thread_running)pthread_join(preview_worker_->thread,nullptr);
    delete preview_worker_;preview_worker_=nullptr;
}
} // namespace kern
