// MASTERING, SIDECHAIN and CHOKE (SN10 / SN11, core/mastering.hpp): the commands, and the two Q-Link banks
// as the view names and values them. The bytes are the project's (Project::mastering, ::sidechain,
// ::choke_group); master_prepare (engine.cpp) turns them into the master and the duck, trigger_machine
// into the duck's firing and the choke.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../core/mastering.hpp"
#include "../ipc/fx_panel.hpp"
#include "../machines/buses.hpp"
#include "engine.hpp"

namespace kern {

namespace {

struct Knob {
    const char* name;   // nullptr: no knob here
};
constexpr const char* kMgNames[8] = {"PSH", "CLP", "MNO", "DRUM DRV", "DRUM BOOM", "DRUM GLUE", "DRUM OTT", nullptr};
constexpr const char* kScNames[8] = {"SOURCE", "ATTACK", "HOLD", "RELEASE", "SYNC", "REV DUCK", nullptr, nullptr};

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// A bank's knob as text and a 0..1 position.
void knob_text(int bank, int k, const Project& p, char* out, int n, float& value) {
    const uint8_t* b = bank == kMgBankMastering ? p.mastering : p.sidechain;
    value = float(b[k]) * (1.0f / 127.0f);
    if (bank == kMgBankMastering) {
        switch (k) {
            case kMgPush: case kMgClip: std::snprintf(out, size_t(n), "+%.1fdB", double(12.0f * float(b[k]) / 127.0f)); return;
            case kMgMono:
                if (b[k] == 0) std::snprintf(out, size_t(n), "OFF");
                else std::snprintf(out, size_t(n), "%.0fHz", double(mach::master_value_from_byte(uint8_t(mach::MasterField::mono_low), b[k])));
                return;
            default: std::snprintf(out, size_t(n), "%d%%", int(float(b[k]) * 100.0f / 127.0f + 0.5f)); return;
        }
    }
    switch (k) {
        case kScSource:
            value = float(b[0]) / float(kMaxTracks);
            if (b[0] == 0) std::snprintf(out, size_t(n), "KICKS");
            else std::snprintf(out, size_t(n), "T%d", int(b[0]));
            return;
        case kScAttack: std::snprintf(out, size_t(n), "%.1fms", double(sc_attack_s(b[kScByteAttack])) * 1000.0); return;
        case kScHold: std::snprintf(out, size_t(n), "%dms", int(b[kScByteHold]) * 2); return;
        case kScRelease:
            if (b[kScByteSync]) {
                value = float(mach::delay_division_index(b[kScByteReleaseDiv])) / float(mach::kDelayDivisions - 1);
                std::snprintf(out, size_t(n), "%s", mach::delay_division_name(b[kScByteReleaseDiv]));
            } else {
                std::snprintf(out, size_t(n), "%dms", int(b[kScByteRelease]) * 5);
            }
            return;
        case kScSync: value = b[kScByteSync] ? 1.0f : 0.0f; std::snprintf(out, size_t(n), "%s", b[kScByteSync] ? "NOTE" : "MS"); return;
        case kScRevDuck: std::snprintf(out, size_t(n), "%d%%", int(sc_rev_duck(b[kScByteRevDuck]) * 100.0f + 0.5f)); return;
        default: out[0] = 0; return;
    }
}

}  // namespace

void Engine::mastering_command(const Command& c) {
    Project& p = *live_;
    const int bank = c.param, k = c.step;
    if ((bank != kMgBankMastering && bank != kMgBankSidechain) || k < 0 || k >= 8) return;
    const char* const* names = bank == kMgBankMastering ? kMgNames : kScNames;
    if (names[k] == nullptr) return;
    uint8_t* b = bank == kMgBankMastering ? p.mastering : p.sidechain;
    // The byte each knob turns: SYNC on, RELEASE's note value is the byte it reaches.
    int idx = k;
    if (bank == kMgBankSidechain) {
        static constexpr int kByte[6] = {kScByteSource, kScByteAttack, kScByteHold, kScByteRelease, kScByteSync, kScByteRevDuck};
        idx = k < 6 ? kByte[k] : k;
        if (k == kScRelease && b[kScByteSync]) idx = kScByteReleaseDiv;
    }
    const int travel = bank == kMgBankSidechain && k == kScSource ? kMaxTracks : 127;
    int d = c.a;
    if (c.b == 2) {   // a Q-Link's turn: the detents' direction, |f| of the travel (at least a count)
        d = (c.a < 0 ? -1 : 1) * int(std::fabs(c.f) * float(travel) + 0.5f);
        if (d == 0) d = c.a < 0 ? -1 : 1;
    }
    int v;
    if (c.b == 0) v = c.a;
    else if (bank == kMgBankSidechain && (k == kScSync)) v = c.a > 0 ? 1 : 0;   // a switch: right on, left off
    else if (idx == kScByteReleaseDiv) {   // a note value a click
        const int di = mach::delay_division_index(b[idx]) + (c.a < 0 ? -1 : (c.a > 0 ? 1 : 0));
        v = mach::delay_division_byte(clampi(di, 0, mach::kDelayDivisions - 1));
    } else v = int(b[idx]) + d;
    const int hi = (bank == kMgBankSidechain && k == kScSource) ? kMaxTracks : (bank == kMgBankSidechain && k == kScSync ? 1 : 127);
    const int lo = (bank == kMgBankSidechain && (k == kScAttack || (k == kScRelease && !b[kScByteSync]))) ? 1 : 0;
    b[idx] = uint8_t(clampi(v, lo, hi));
    char text[16];
    float value;
    knob_text(bank, k, p, text, int(sizeof text), value);
    toast("%s %s", names[k], text);
}

void Engine::choke_command(const Command& c) {
    Project& p = *live_;
    if (c.track >= p.track_count) return;
    const int now = p.choke_group[c.track];
    const int want = c.b == 1 ? now + (c.a < 0 ? -1 : 1) : int(c.a);
    p.choke_group[c.track] = uint8_t(clampi(want, 0, kChokeGroups));
}

void Engine::build_view_mastering(EngineView& v) {
    const Project& p = *live_;
    for (int bank = 0; bank < 2; bank++) {
        const char* const* names = bank == kMgBankMastering ? kMgNames : kScNames;
        for (int k = 0; k < 8; k++) {
            ParamView& pv = v.mg_knob[bank][k];
            std::memset(&pv, 0, sizeof pv);
            if (names[k] == nullptr) continue;
            std::snprintf(pv.name, sizeof pv.name, "%s", names[k]);
            float value = 0.0f;
            knob_text(bank, k, p, pv.text, int(sizeof pv.text), value);
            pv.value = pv.base = value;
        }
    }
    for (int t = 0; t < kMaxTracks; t++) v.choke_of[t] = t < p.track_count ? p.choke_group[t] : 0;
}

}  // namespace kern
