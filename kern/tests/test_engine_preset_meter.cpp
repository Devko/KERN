// Background matching measures rendered sound; failed/obsolete jobs never publish a trim.
#include "engine_check.hpp"
#include "engine/storage.hpp"
#include "engine/preset_preview_data.hpp"
#include <unistd.h>
#include <fcntl.h>
using namespace kern;
using namespace kern::test;
namespace {
bool wait_result(Storage& st, Engine& e, PreviewResult& result) {
    for (int i = 0; i < 10000; ++i) {
        st.preview_poll(e);
        if (e.from_preview.pop(result)) return true;
        usleep(1000);
    }
    return false;
}
}
int main() {
    char dir[] = "/tmp/kern-preview-meter-XXXXXX";
    CHECK(mkdtemp(dir));
    auto* e = make_engine(false);
    auto* st = new Storage;
    CHECK(st->init(dir));
    auto* request = new PreviewRequest;
    request->token = 1;
    request->candidate_seq = 7;
    track_init(request->reference.track, MachineId::Kick, 0);
    request->candidate.track = request->reference.track;
    request->reference.track.params[kPVolume] = 0.4f;
    request->candidate.track.params[kPVolume] = 0.8f;
    e->preview_wanted_token = request->token;
    CHECK(e->to_preview.push(*request));
    PreviewResult result;
    CHECK(wait_result(*st, *e, result));
    CHECK(result.ok && result.token == 1 && result.candidate_seq == 7);
    CHECK(result.trim_db < -5.0f && result.trim_db >= -18.0f);
    request->token = 2;
    request->candidate.track = request->reference.track;
    request->candidate.track.params[kPVolume] = 0.2f;
    e->preview_wanted_token = 2;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st, *e, result));
    CHECK(result.ok && result.trim_db == 0.0f); // never boost the quiet candidate
    request->token = 3;
    track_init(request->candidate.track, MachineId::Midi, 0);
    e->preview_wanted_token = 3;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st, *e, result));
    CHECK(!result.ok);
    request->token = 4;
    track_init(request->candidate.track, MachineId::Sampler, 0);
    request->candidate.track.smap.nzones=1;
    request->candidate.track.smap.zones[0]=kZoneDefault;
    request->candidate.track.smap.zones[0].slot=0;
    std::snprintf(request->candidate.sample_path[0],kSamplePathLen,"big.wav");
    char path[128];std::snprintf(path,sizeof path,"%s/Samples/big.wav",dir);
    const int fd=::open(path,O_WRONLY|O_CREAT,0600);
    CHECK(fd>=0);
    if(fd>=0){CHECK(::ftruncate(fd,5<<20)==0);::close(fd);}
    e->preview_wanted_token=4;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st,*e,result));
    CHECK(!result.ok); // oversized file admission fails before attempting a decode
    request->token=5;
    request->candidate=request->reference;
    e->preview_wanted_token=5;
    CHECK(e->to_preview.push(*request));
    st->preview_poll(*e);
    request->token=6;
    track_init(request->candidate.track,MachineId::Midi,0);
    e->preview_wanted_token=6;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st,*e,result));
    CHECK(result.token==6&&!result.ok); // cancel an already-started job, never return its stale trim
    request->token=7;
    request->candidate=request->reference;
    request->candidate.track.params[kPVolume]=0;
    e->preview_wanted_token=7;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st,*e,result));
    CHECK(!result.ok); // silence is unavailable, rather than a divide-by-zero or guessed trim
    request->token=8;
    track_init(request->candidate.track,MachineId::Sampler,0);
    request->candidate.track.smap.nzones=1;
    request->candidate.track.smap.zones[0]=kZoneDefault;
    request->candidate.track.smap.zones[0].slot=0;
    std::snprintf(request->candidate.sample_path[0],kSamplePathLen,"missing.wav");
    e->preview_wanted_token=8;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st,*e,result));
    CHECK(!result.ok);
    request->token=9;
    track_init(request->reference.track,MachineId::Kick,0);
    request->reference.track.params[kPVolume]=0.4f;
    mach::fx_slot_set_type(request->reference.track.fx[0],mach::FxType::long_delay);
    mach::fx_slot_set_type(request->reference.track.fx[1],mach::FxType::hall);
    request->candidate=request->reference;
    request->candidate.track.params[kPVolume]=0.8f;
    e->preview_wanted_token=9;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st,*e,result));
    CHECK(result.ok);
    const float wet_trim=result.trim_db;
    request->token=10;
    e->preview_wanted_token=10;
    CHECK(e->to_preview.push(*request));
    CHECK(wait_result(*st,*e,result));
    CHECK(result.ok&&std::fabs(result.trim_db-wet_trim)<0.1f); // no preceding job's wet tail or gain history
    request->token = 11;
    e->preview_wanted_token = 12; // already obsolete before storage can start it
    CHECK(e->to_preview.push(*request));
    st->preview_poll(*e);
    CHECK(!e->from_preview.pop(result));
    delete st; // cancellation/join must complete while the engine's rings still exist
    delete request;
    delete e;
    return finish("test_engine_preset_meter");
}
