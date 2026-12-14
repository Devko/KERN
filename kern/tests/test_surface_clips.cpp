// Clip launch and follow actions on the panel (LV37, WM17; docs/concept/30-clip-launch.md):
// CLIP, a track's select button held + a pattern pad launches that pattern's clip on that track
// (SHIFT: now) and queues no pattern; the same pad without the button queues the pattern as
// before; a pattern pad held + Q-Link 2 / 3 turns the selected track's clip's FOLLOW action and
// AFTER bars, one value per two detents; the playing pattern's pad, tapped while a track plays
// another row, queues it (it brings the track home); with a track held the pads show its clips.
#include <cstdio>
#include <vector>
#include "personalities/step/step_map.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using kern::step::kMs;

namespace {

struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    SurfaceOut out{};
    SurfaceView sv{};
    uint64_t t = 1000 * kMs;

    Rig() {
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->bpm = 120.f;
        v->playing = 1;
        std::memset(v->clip_pat, kClipOwn, sizeof v->clip_pat);
        std::memset(v->clip_queued, kClipOwn, sizeof v->clip_queued);
        sync();
    }
    ~Rig() { delete v; }
    static bool push(void* u, const Command& c) {
        static_cast<Rig*>(u)->cmds.push_back(c);
        return true;
    }
    void sync() { map.on_view(*v, t); }
    void ev(Control c, EventKind k, int val = 0) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(val);
        map.on_event(e, t);
        t += 30 * kMs;
    }
    void press(Control c) { ev(c, EventKind::Press, 127); }
    void release(Control c) { ev(c, EventKind::Release); }
    void tap(Control c) { press(c); release(c); }
    void turn(int k, int d) { ev(qlink(k), EventKind::Turn, d); }
    void render() { map.render(out, sv, t); }
    int count(Cmd type) const {
        int n = 0;
        for (const auto& c : cmds) n += c.type == type;
        return n;
    }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }

void test_launch_with_a_track_held() {
    Rig r;
    r.tap(Control::Clip);
    r.press(track_sel(2));
    r.cmds.clear();
    r.tap(pad(8));   // column 1 row 2: A2 (pattern 1)
    const Command* c = r.last(Cmd::ClipLaunch);
    CHECK(c != nullptr && c->track == 2 && c->a == 1 && c->b == 0);
    CHECK(r.count(Cmd::QueuePattern) == 0 && r.count(Cmd::SwitchPattern) == 0);
    r.tap(pad(9));   // column 2 row 2: B2 (pattern 9)
    c = r.last(Cmd::ClipLaunch);
    CHECK(c != nullptr && c->a == 9 && r.count(Cmd::ClipLaunch) == 2);
    r.press(Control::Shift);
    r.tap(pad(16));   // A3 now
    r.release(Control::Shift);
    c = r.last(Cmd::ClipLaunch);
    CHECK(c != nullptr && c->a == 2 && c->b == 1 && c->track == 2);
    CHECK(r.count(Cmd::SwitchPattern) == 0);
    r.tap(pad(3));   // columns 3-8 are the performance pads: no clip launch
    CHECK(r.count(Cmd::ClipLaunch) == 3);
    r.release(track_sel(2));
    r.cmds.clear();
    r.tap(pad(8));   // the button let go: the pattern queues as before
    CHECK(r.count(Cmd::ClipLaunch) == 0 && r.count(Cmd::QueuePattern) == 1);
}

// CL9: COPY and DELETE with a track's select button held act on that track's clip, not the pattern.
void test_clip_copy_and_clear() {
    Rig r;
    r.tap(Control::Clip);
    r.press(track_sel(2));
    r.press(Control::Copy);
    r.cmds.clear();
    r.tap(pad(8));    // A2: the source
    CHECK(r.count(Cmd::ClipCopy) == 0 && r.count(Cmd::CopyPattern) == 0);
    r.tap(pad(17));   // B3: the destination
    const Command* c = r.last(Cmd::ClipCopy);
    CHECK(c != nullptr && c->track == 2 && c->param == 2 && c->a == 1 && c->b == 10);
    CHECK(r.count(Cmd::CopyPattern) == 0 && r.count(Cmd::ClipLaunch) == 0);
    r.release(Control::Copy);
    r.cmds.clear();
    r.press(Control::Delete);
    r.tap(pad(9));    // the first press arms
    CHECK(r.count(Cmd::ClipClear) == 0);
    r.tap(pad(9));    // the second clears
    c = r.last(Cmd::ClipClear);
    CHECK(c != nullptr && c->track == 2 && c->a == 9 && r.count(Cmd::ClearPattern) == 0);
    r.release(Control::Delete);
    // Without a track held it is still the whole pattern.
    r.release(track_sel(2));
    r.cmds.clear();
    r.press(Control::Copy);
    r.tap(pad(8));
    r.tap(pad(17));
    CHECK(r.count(Cmd::CopyPattern) == 1 && r.count(Cmd::ClipCopy) == 0);
}

// CL10: a clip pad held past half a second is a gate: letting go sends the track back; a tap does not.
void test_gate() {
    Rig r;
    r.tap(Control::Clip);
    r.press(track_sel(2));
    r.cmds.clear();
    r.tap(pad(8));                                   // a tap: a launch, no return
    CHECK(r.count(Cmd::ClipLaunch) == 1);
    r.press(pad(9));
    r.t += 700 * kMs;
    r.release(pad(9));                               // held: the release is the gate's
    const Command* c = r.last(Cmd::ClipLaunch);
    CHECK(r.count(Cmd::ClipLaunch) == 3 && c != nullptr && c->track == 2 && c->a == -3);
}

void test_playing_pattern_brings_tracks_home() {
    Rig r;
    r.tap(Control::Clip);
    r.v->pattern = 0;
    r.sync();
    r.cmds.clear();
    r.tap(pad(0));   // the playing pattern, nothing queued, no track away: no command (as before)
    CHECK(r.count(Cmd::QueuePattern) == 0);
    r.v->clip_pat[4] = 2;   // track 5 plays A3's clip
    r.sync();
    r.tap(pad(0));
    CHECK(r.count(Cmd::QueuePattern) == 1);
}

void test_follow_turn() {
    Rig r;
    r.tap(Control::Clip);
    r.tap(track_sel(3));   // selects track 4
    r.press(Control::Select);
    r.press(pad(9));       // SELECT + pad: hold B2 (pattern 9) without queueing
    r.release(Control::Select);
    r.cmds.clear();
    r.turn(1, 1);          // half a value: nothing yet
    CHECK(r.count(Cmd::FollowSet) == 0);
    r.turn(1, 1);
    const Command* c = r.last(Cmd::FollowSet);
    CHECK(c != nullptr && c->track == 3 && c->a == 9 && c->param == 0 && c->step == 1 && c->b == 1);
    r.turn(2, -2);
    c = r.last(Cmd::FollowSet);
    CHECK(c != nullptr && c->param == 1 && c->b == -1 && c->a == 9 && r.count(Cmd::FollowSet) == 2);
    CHECK(r.count(Cmd::NudgeParam) == 0 && r.count(Cmd::KitSet) == 0);
    r.release(pad(9));
    r.cmds.clear();
    r.turn(1, 2);          // nothing held: Q-Link 2 is the track's again
    CHECK(r.count(Cmd::FollowSet) == 0);
}

void test_lights_and_cards() {
    Rig r;
    r.tap(Control::Clip);
    r.tap(track_sel(1));
    r.v->clip_used[0] = 0x6;   // the selected track has clips in A2 and A3
    r.v->clip_follow[2] = uint8_t(2 | (1 << 3));   // A3: PREV after 2 bars
    r.v->clip_pat[1] = 2;
    r.sync();
    r.press(track_sel(1));
    r.render();
    r.release(track_sel(1));
    r.press(Control::Select);
    r.press(pad(16));
    r.release(Control::Select);
    r.render();           // the OLED cards for the held pattern: no crash, cards drawn
    r.turn(1, 2);
    r.release(pad(16));
    CHECK(g_fail == 0);
}

}  // namespace

int main() {
    test_launch_with_a_track_held();
    test_clip_copy_and_clear();
    test_gate();
    test_playing_pattern_brings_tracks_home();
    test_follow_turn();
    test_lights_and_cards();
    std::printf("test_surface_clips: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
