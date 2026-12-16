#pragma once
#include "../ipc/commands.hpp"

namespace kern {

// Cache decisions for commands reaching Engine::handle. A new edit invalidates both
// until its effect on track resolution and the frozen recording is known.
struct CommandEffects {
    bool invalidate_resolve;
    bool keep_freeze;
};

constexpr CommandEffects command_effects(const Command& c, int frozen_track, int clock_mode) {
    switch (c.type) {
    case Cmd::Nop: case Cmd::SetTrackName: case Cmd::Resample: case Cmd::ResampleSet:
    case Cmd::TrackFreeze: case Cmd::PerfFx: case Cmd::PerfLooper: case Cmd::KillEq:
    case Cmd::BeatRepeat: case Cmd::OverClear: case Cmd::XyFx: case Cmd::ClickOut:
        return {false, true};
    case Cmd::MidiClockIn:
        return {false, !(clock_mode & kClockFollow)};
    case Cmd::NoteOn: case Cmd::NoteOff:
        return {false, c.track != frozen_track};
    case Cmd::Crossfader: case Cmd::PerfGlide: case Cmd::PerfShape: case Cmd::SendThrow:
    case Cmd::NoteRepeat: case Cmd::RepeatRate: case Cmd::StartInClip: case Cmd::TempoGlide:
    case Cmd::SampleAudition: case Cmd::FavMachine: case Cmd::FavPreset:
    case Cmd::SampleEdit: case Cmd::SampleEditSet: case Cmd::SampleDelete: case Cmd::SampleRename:
    case Cmd::Song: case Cmd::ClipLaunch: case Cmd::FollowSet:
        return {false, false};  // song and sample edit results dirty their own inputs

    case Cmd::SelectTrack: case Cmd::ProjectName: case Cmd::ProjectSave:
    case Cmd::ProjectSaveAs: case Cmd::Save: case Cmd::ProjectRescan:
    case Cmd::InputMonitor: case Cmd::JamRec: case Cmd::Metronome:
    case Cmd::SetLevel: case Cmd::SetPan: case Cmd::SetSend:
    case Cmd::NudgeLevel: case Cmd::NudgePan: case Cmd::NudgeSend:
    case Cmd::SetMute: case Cmd::SetSolo: case Cmd::QueueMute: case Cmd::QueueSolo:
    case Cmd::ClearMutes: case Cmd::MixReference:
    case Cmd::QueuePattern: case Cmd::ProjectLoad: case Cmd::ProjectEarlierOpen:
        return {true, true};  // a pending switch leaves the current recording in use
    case Cmd::FxSet:
        return {true, c.param == kFxTgtSendD};
    case Cmd::PadPressure:
        return {true, c.a == 1 || c.track != frozen_track};
    case Cmd::SetPressureAmount: case Cmd::SetMachine: case Cmd::SetTrackLength: case Cmd::ClearTrack:
    case Cmd::ToggleStep: case Cmd::SetStep: case Cmd::ClearStep: case Cmd::CopyStep:
    case Cmd::SetStepNote: case Cmd::SetStepField: case Cmd::NudgeStepField:
    case Cmd::NudgeParam: case Cmd::SetParam: case Cmd::ResetParam: case Cmd::RestoreParam:
    case Cmd::NudgeLock: case Cmd::ClearLock: case Cmd::ClipStop:
        return {true, c.track != frozen_track};
    default:
        return {true, false};
    }
}

}  // namespace kern
