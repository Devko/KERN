// The performance mixer's slots. core/perffx.hpp has the design.
#include "perffx.hpp"

namespace kern {
namespace {

constexpr float kInvAmount = 1.0f / float(kPerfAmountMax);

uint8_t byte_of(float x) {
    const float scaled = x * 127.0f + 0.5f;
    return uint8_t(scaled < 0.0f ? 0.0f : (scaled > 127.0f ? 127.0f : scaled));
}

}  // namespace

const char *perf_fx_name(PerfFx fx) {
    switch (fx) {
        case PerfFx::lp_sweep:    return "LP SWEEP";
        case PerfFx::hp_sweep:    return "HP SWEEP";
        case PerfFx::hp_riser:    return "HP RISER";
        case PerfFx::echo_riser:  return "ECHO RISER";
        case PerfFx::echo_freeze: return "ECHO FREEZE";
        case PerfFx::reverb_wash: return "REVERB WASH";
        case PerfFx::mute_bus:    return "MUTE BUS";
        case PerfFx::tape_stop:   return "TAPE STOP";
        case PerfFx::bass_kill:   return "BASS KILL";
        case PerfFx::pump:        return "PUMP";
        case PerfFx::crush:       return "CRUSH";
        case PerfFx::noise_riser: return "NOISE RISER";
        case PerfFx::morph:       return "MORPH";
        case PerfFx::gate:        return "GATE";
        case PerfFx::build:       return "BUILD";
        case PerfFx::looper:      return "LOOPER";
        default:                  return "OFF";
    }
}

const char *perf_fx_short(PerfFx fx) {
    switch (fx) {
        case PerfFx::lp_sweep:    return "LP";
        case PerfFx::hp_sweep:    return "HP";
        case PerfFx::hp_riser:    return "HPRIS";
        case PerfFx::echo_riser:  return "ECHO";
        case PerfFx::echo_freeze: return "FREEZ";
        case PerfFx::reverb_wash: return "WASH";
        case PerfFx::mute_bus:    return "MUTE";
        case PerfFx::tape_stop:   return "TAPE";
        case PerfFx::bass_kill:   return "BASS";
        case PerfFx::pump:        return "PUMP";
        case PerfFx::crush:       return "CRUSH";
        case PerfFx::noise_riser: return "NOISE";
        case PerfFx::morph:       return "MORPH";
        case PerfFx::gate:        return "GATE";
        case PerfFx::build:       return "BUILD";
        case PerfFx::looper:      return "LOOP";
        default:                  return "OFF";
    }
}

bool perf_fx_panic_off(PerfFx fx) {
    const PerfPlan p = perf_plan(fx, kPerfAmountMax);
    return p.send_delay > 0 || p.send_reverb > 0 || p.delay_feedback > 0.0f || p.reverb_decay_s > 0.0f ||
           p.delay_freeze || p.tape_stop || p.noise > 0.0f;
}

PerfPlan perf_plan(PerfFx fx, uint8_t amount) {
    PerfPlan plan;
    if (amount == 0) return plan;                 // at rest it lets go
    const uint8_t clamped = amount > kPerfAmountMax ? kPerfAmountMax : amount;
    const float a = float(clamped) * kInvAmount;
    switch (fx) {
        case PerfFx::lp_sweep:
            plan.dj_on = true;
            plan.dj = -a;
            break;
        case PerfFx::hp_sweep:
            plan.dj_on = true;
            plan.dj = a;
            break;
        case PerfFx::hp_riser:
            // The DJ filter's resonance already climbs with its amount (dsp/buses.cpp), so this
            // is the HP side stopping short of the top, where the riser is still audible, with
            // the whole mix going into the reverb behind it.
            plan.dj_on = true;
            plan.dj = 0.85f * a;
            plan.send_reverb = byte_of(a);
            plan.reverb_decay_s = 2.0f + 4.0f * a;
            break;
        // The echo riser, the echo freeze and the reverb wash used to push every track's send to 127 into a
        // delay at feedback up to 0.9 (or a 10 s reverb) with the dry mix untouched: +3.4 dB and +5.6 dB over
        // NOCTURNE's PEAK at full ("louder than the song", Roland on the Force, 2026-12-14). The first fix
        // (half send, dry mix to half) overshot to -3 dB ("too silent", 2026-12-15). Now the send tops out at
        // 0.7 (reverb 0.5) and the dry mix dips by a third at most, so the whole sits level with the song at full,
        // within about +-1 dB (tools/showcase `nocturne OUT --perf-fx`, the table in tools/showcase/README.md).
        case PerfFx::echo_riser:
            plan.send_delay = byte_of(0.7f * a);
            plan.delay_feedback = 0.35f + 0.45f * a;
            plan.tracks = 1.0f - 0.3f * a;
            break;
        case PerfFx::echo_freeze:
            plan.send_delay = byte_of(0.7f * a);
            plan.delay_feedback = 0.35f + 0.35f * a;
            plan.tracks = 1.0f - 0.2f * a;
            plan.delay_freeze = clamped >= kPerfFreezeThreshold;
            break;
        case PerfFx::reverb_wash:
            plan.send_reverb = byte_of(0.5f * a);
            plan.reverb_decay_s = 2.0f + 8.0f * a;
            plan.tracks = 1.0f - 0.35f * a;
            break;
        case PerfFx::mute_bus:
            // Squared, so the fade sounds even rather than all at the bottom of the knob, and
            // 127 is silence exactly.
            plan.tracks = (1.0f - a) * (1.0f - a);
            break;
        case PerfFx::tape_stop:
            plan.tape_stop = clamped >= kPerfHoldThreshold;
            break;
        case PerfFx::bass_kill:
            plan.eq_low = 1.0f - a;
            break;
        case PerfFx::pump:
            plan.pump = a;
            break;
        case PerfFx::crush:
            plan.crush = a;
            break;
        case PerfFx::noise_riser:
            plan.noise = a;
            break;
        case PerfFx::gate:
            plan.gate = a;
            break;
        case PerfFx::build:
            plan.dj_on = true;
            plan.dj = 0.7f * a;
            plan.send_delay = byte_of(a);
            plan.delay_feedback = 0.35f + 0.4f * a;
            plan.noise = 0.8f * a;
            break;
        default:
            break;
    }
    return plan;
}

}  // namespace kern

namespace kern {

const char *perf_glide_name(PerfGlide glide) {
    switch (glide) {
        case PerfGlide::off:       return "OFF";
        case PerfGlide::sixteenth: return "1/16";
        case PerfGlide::beat:      return "1 BEAT";
        case PerfGlide::bar:       return "1 BAR";
        default:                   return "?";
    }
}

uint32_t perf_glide_ms(PerfGlide glide, float bpm, float bar_beats) {
    const float tempo = bpm < 20.0f ? 20.0f : (bpm > 300.0f ? 300.0f : bpm);
    float beats = 0.0f;
    switch (glide) {
        case PerfGlide::sixteenth: beats = 0.25f; break;
        case PerfGlide::beat:      beats = 1.0f; break;
        case PerfGlide::bar:       beats = bar_beats; break;
        default:                   return 0;
    }
    // Control rate, once per button press: the one divide is fine here.
    return uint32_t(60000.0f * beats / tempo + 0.5f);
}

uint32_t perf_release_ms(PerfGlide glide, float bpm, float bar_beats) {
    const uint32_t full = perf_glide_ms(glide, bpm, bar_beats);
    const uint32_t sixteenth = perf_glide_ms(PerfGlide::sixteenth, bpm);
    return full < sixteenth ? full : sixteenth;
}

const char *perf_time_name(PerfTime time) {
    switch (time) {
        case PerfTime::automatic: return "AUTO";
        case PerfTime::off:       return "OFF";
        case PerfTime::sixteenth: return "1/16";
        case PerfTime::eighth:    return "1/8";
        case PerfTime::beat:      return "1 BEAT";
        case PerfTime::two_beats: return "2 BEATS";
        case PerfTime::bar:       return "1 BAR";
        case PerfTime::two_bars:  return "2 BARS";
        case PerfTime::four_bars: return "4 BARS";
        default:                  return "?";
    }
}

float perf_time_beats(PerfTime time, float bar_beats) {
    switch (time) {
        case PerfTime::off:       return 0.0f;
        case PerfTime::sixteenth: return 0.25f;
        case PerfTime::eighth:    return 0.5f;
        case PerfTime::beat:      return 1.0f;
        case PerfTime::two_beats: return 2.0f;
        case PerfTime::bar:       return bar_beats;
        case PerfTime::two_bars:  return 2.0f * bar_beats;
        case PerfTime::four_bars: return 4.0f * bar_beats;
        default:                  return -1.0f;
    }
}

uint32_t perf_ride_ms(PerfFx fx, PerfTime time, PerfGlide glide, float bpm, bool to_rest, float bar_beats) {
    const float beats = fx == PerfFx::tape_stop ? -1.0f : perf_time_beats(time, bar_beats);
    if (beats < 0.0f) return to_rest ? perf_release_ms(glide, bpm, bar_beats) : perf_glide_ms(glide, bpm, bar_beats);
    const float tempo = bpm < 20.0f ? 20.0f : (bpm > 300.0f ? 300.0f : bpm);
    const uint32_t ms = uint32_t(60000.0f * beats / tempo + 0.5f);
    if (!to_rest) return ms;
    const uint32_t sixteenth = perf_glide_ms(PerfGlide::sixteenth, bpm);
    return ms < sixteenth ? ms : sixteenth;
}

float perf_tape_stop_beats(PerfTime time, float bar_beats) {
    const float beats = perf_time_beats(time, bar_beats);
    return beats < 0.0f ? 2.0f : beats;
}

namespace {

uint8_t lerp_amount(uint8_t from, uint8_t to, uint32_t at, uint32_t length) {
    const int span = int(to) - int(from);
    return uint8_t(int(from) + span * int(at) / int(length));
}

}  // namespace

void perf_ride_at(const PerfRide &ride, uint32_t elapsed_ms, PerfFx &fx, uint8_t &amount) {
    const uint32_t length = ride.length_ms;
    if (elapsed_ms >= length) {
        fx = ride.to_fx;
        amount = ride.to_amount;
        return;
    }
    if (ride.to_amount == 0 || ride.to_fx == PerfFx::none) {
        fx = ride.from_fx;
        amount = lerp_amount(ride.from_amount, 0, elapsed_ms, length);
        return;
    }
    if (ride.from_amount == 0 || ride.from_fx == PerfFx::none || ride.from_fx == ride.to_fx) {
        fx = ride.to_fx;
        const uint8_t from = ride.from_fx == ride.to_fx ? ride.from_amount : 0;
        amount = lerp_amount(from, ride.to_amount, elapsed_ms, length);
        return;
    }
    const uint32_t half = length / 2u;
    if (elapsed_ms < half) {
        fx = ride.from_fx;
        amount = lerp_amount(ride.from_amount, 0, elapsed_ms, half);
    } else {
        fx = ride.to_fx;
        amount = lerp_amount(0, ride.to_amount, elapsed_ms - half, length - half);
    }
}

}  // namespace kern
