// KERN: the engine's machine instances (engine/machine_bank.hpp).
#include "machine_bank.hpp"
#include <new>

namespace kern {

MachineBank::~MachineBank() {
    delete[] per_track_;
    delete werk_pool_;
    delete sub_pool_;
    delete audition_;
    delete samples_;
}

bool MachineBank::init(float rate, int tracks, mach::MidiSink* midi) {
    per_track_ = new (std::nothrow) TrackMachines[tracks];
    samples_ = new (std::nothrow) SampleStore;
    audition_ = new (std::nothrow) mach::Sampler;
    werk_pool_ = new (std::nothrow) mach::PolyWerkPool;
    sub_pool_ = new (std::nothrow) mach::SubWerkPool;
    if (!per_track_ || !samples_ || !audition_ || !werk_pool_ || !sub_pool_) return false;
    tracks_ = tracks;
    for (int t = 0; t < tracks; t++) {
        TrackMachines& r = per_track_[t];
        r.kick.init(rate);
        r.snare.init(rate);
        r.hat.init(rate);
        r.perc.init(rate);
        r.va.init(rate);
        r.poly.init(rate);
        r.poly.set_width(40);   // voices fanned across the field: chords come out wide
        r.werk.init(rate);
        r.sub.init(rate);
        r.sub.set_unit(uint32_t(t + 1));   // each track its own analog unit (Patch::unit)
        r.sampler.init(rate);
        r.sampler.set_table(&samples_->table());
        r.midi.init(rate);
        r.midi.set_sink(midi);
        r.loop.init(rate);
        r.loop.set_table(&samples_->table());
        r.grain.init(rate);
        r.grain.set_table(&samples_->table());
        r.grain.seed(0x9E3779B9u * uint32_t(t + 1));   // each track its own cloud
        r.wave.set_wave(true);   // before init(): the WAVE pair's mapping (VaSettings::make_wave)
        r.wave.init(rate);
        r.wpoly.set_wave(true);
        r.wpoly.init(rate);
        r.wpoly.set_width(40);   // as VA POLY: chords come out wide
        r.fm4.init(rate);
        r.fm4.set_width(40);
        r.epiano.init(rate);
        r.organ.init(rate);
        r.strings.init(rate);
        r.acid.init(rate);
        r.pluck.init(rate);
        r.pluck.set_width(40);   // as VA POLY: chords come out wide
        r.super.init(rate);
        r.super.set_width(40);
        r.noise.init(rate);
        r.rack.set_rack(true);   // before init(): its defaults are prepared as a rack's
        r.rack.init(rate);
        r.rack.set_table(&samples_->table());
    }
    audition_->init(rate);
    audition_->set_table(&samples_->table());
    {
        mach::TrackParams tp{};   // the SAMPLER's knob defaults (core/params.cpp kSampler)
        for (int i = 0; i < kTrackParams; i++) {
            const ParamDef& d = param_def(MachineId::Sampler, i);
            if (d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, d.def);
        }
        audition_->prepare(tp);
    }
    return werk_pool_->init(rate) && sub_pool_->init(rate);
}

mach::Machine* MachineBank::instance(MachineId m, int t) {
    TrackMachines& r = per_track_[t];
    switch (m) {
        case MachineId::Kick: return &r.kick;
        case MachineId::Snare: return &r.snare;
        case MachineId::Hat: return &r.hat;
        case MachineId::Perc: return &r.perc;
        case MachineId::Va: return &r.va;
        case MachineId::VaPoly: return &r.poly;
        case MachineId::PolyWerk: return &r.werk;
        case MachineId::SubWerk: return &r.sub;
        case MachineId::Sampler: return &r.sampler;
        case MachineId::Midi: return &r.midi;
        case MachineId::Loop: return &r.loop;
        case MachineId::Grain: return &r.grain;
        case MachineId::Wave: return &r.wave;
        case MachineId::WavePoly: return &r.wpoly;
        case MachineId::Fm4: return &r.fm4;
        case MachineId::Epiano: return &r.epiano;
        case MachineId::Organ: return &r.organ;
        case MachineId::Strings: return &r.strings;
        case MachineId::Acid: return &r.acid;
        case MachineId::Pluck: return &r.pluck;
        case MachineId::Super: return &r.super;
        case MachineId::Noise: return &r.noise;
        case MachineId::Rack: return &r.rack;
        default: return &r.kick;
    }
}

mach::PolyMachine* MachineBank::budget_poly(MachineId m, int t) {
    TrackMachines& r = per_track_[t];
    switch (m) {
        case MachineId::VaPoly: return &r.poly;
        case MachineId::WavePoly: return &r.wpoly;
        case MachineId::Fm4: return &r.fm4;
        case MachineId::Epiano: return &r.epiano;
        case MachineId::Organ: return &r.organ;
        case MachineId::Strings: return &r.strings;
        case MachineId::Pluck: return &r.pluck;
        case MachineId::Super: return &r.super;
        default: return nullptr;
    }
}

void MachineBank::set_sample_map(MachineId m, int t, const SampleMap& map) {
    if (m == MachineId::Sampler) per_track_[t].sampler.set_map(map);
    else if (m == MachineId::Loop) per_track_[t].loop.set_map(map);
    else if (m == MachineId::Grain) per_track_[t].grain.set_map(map);
    else if (m == MachineId::Rack) per_track_[t].rack.set_map(map);
}

void MachineBank::publish_sample_use(int tracks) {
    SampleUse use;
    const int n = tracks < tracks_ ? tracks : tracks_;
    for (int t = 0; t < n; t++) {
        if (per_track_[t].sampler.active()) per_track_[t].sampler.add_use(use);
        if (per_track_[t].loop.active()) per_track_[t].loop.add_use(use);
        if (per_track_[t].grain.active()) per_track_[t].grain.add_use(use);
        if (per_track_[t].rack.active()) per_track_[t].rack.add_use(use);
    }
    if (audition_->active()) audition_->add_use(use);
    samples_->publish_use(use);
}

void MachineBank::audition_play(uint8_t slot, uint32_t serial, uint32_t first, uint32_t end) {
    SampleMap m{};
    m.nzones = 1;
    m.zones[0] = kZoneDefault;   // over every key, root C3: note 60 plays the file at its pitch
    m.zones[0].slot = slot;
    m.zones[0].serial = serial;
    audition_->set_map(m);
    mach::Trig t;
    t.note = 60;
    t.velocity = 127;
    audition_->audition_region(t, first, end);
}

void MachineBank::audition_stop() {
    for (int i = 0; i < mach::Sampler::kSlots; i++) audition_->choke(i);
}

bool MachineBank::audition_active() const { return audition_->active(); }

void MachineBank::audition_render(float* out, int frames, float gain) {
    if (!audition_->active()) return;
    if (frames > kAuditionFrames) frames = kAuditionFrames;
    for (int i = 0; i < frames; i++) aud_l_[i] = aud_r_[i] = 0.0f;
    audition_->render_add_stereo(aud_l_, aud_r_, frames);
    for (int i = 0; i < frames; i++) {
        out[2 * i] += gain * aud_l_[i];
        out[2 * i + 1] += gain * aud_r_[i];
    }
}

}  // namespace kern
