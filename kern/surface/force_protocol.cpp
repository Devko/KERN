// KERN: Force surface protocol (see force_protocol.hpp). Message numbers: force_map.hpp.
#include "force_protocol.hpp"
#include <cstdlib>
#include <cstring>
#include "force_map.hpp"

namespace kern {

// ---------------------------------------------------------------- MidiParser

static int data_bytes(uint8_t st) {
    switch (st & 0xF0) {
    case 0xC0: case 0xD0: return 1;
    case 0xF0: return st == 0xF1 || st == 0xF3 ? 1 : st == 0xF2 ? 2 : 0;
    default: return 2;
    }
}

MidiParser::Result MidiParser::feed(uint8_t b) {
    if (b >= 0xF8) return Result::None;                 // real time: transparent
    if (in_sx_) {
        if (b == 0xF7) {
            in_sx_ = false;
            if (sx_over_) { ++dropped_; return Result::None; }
            sx_[sxn_++] = b;
            return Result::Sysex;
        }
        if (b < 0x80) {
            if (sxn_ < kSysexMax - 1) sx_[sxn_++] = b;
            else sx_over_ = true;
            return Result::None;
        }
        in_sx_ = false;                                 // another status ends it unterminated
        ++dropped_;
    }
    if (b == 0xF0) {
        in_sx_ = true; sx_over_ = false; sxn_ = 0; sx_[sxn_++] = b;
        run_ = 0; cur_ = 0;
        return Result::None;
    }
    if (b & 0x80) {
        if (b == 0xF7) { ++dropped_; return Result::None; }   // stray end of SysEx
        cur_ = b; n_ = 0; need_ = uint8_t(data_bytes(b));
        run_ = b < 0xF0 ? b : 0;                         // system common cancels running status
        if (need_ == 0) {                                // F6 tune request; F4/F5 undefined
            cur_ = 0;
            if (b == 0xF6) { msg_[0] = b; msg_[1] = msg_[2] = 0; return Result::Message; }
        }
        return Result::None;
    }
    if (cur_ == 0) {                                     // running status
        if (!run_) { ++dropped_; return Result::None; }
        cur_ = run_; n_ = 0; need_ = uint8_t(data_bytes(run_));
    }
    msg_[1 + n_++] = b;
    if (n_ < need_) return Result::None;
    msg_[0] = cur_;
    if (need_ < 2) msg_[2] = 0;
    cur_ = 0;
    return Result::Message;
}

// ---------------------------------------------------------------- helpers

uint8_t pad7(uint8_t v8) { return uint8_t(v8 >> 1); }

int akai_sysex(uint8_t* out, int cap, uint8_t cmd, const uint8_t* data, int n) {
    const int len = n + 8;
    if (len > cap || n > 0x3FFF) return 0;
    int i = 0;
    out[i++] = 0xF0; out[i++] = fmap::kSxManufacturer; out[i++] = fmap::kSxDevice; out[i++] = fmap::kSxProduct;
    out[i++] = cmd; out[i++] = uint8_t((n >> 7) & 0x7F); out[i++] = uint8_t(n & 0x7F);
    std::memcpy(out + i, data, size_t(n));
    i += n;
    out[i++] = 0xF7;
    return i;
}

int force_button_note(Control c) {
    for (const auto& t : fmap::kTransport)
        if (t.control == c) return t.cc_public;
    for (const auto& b : fmap::kButtons)
        if (b.control == c) return b.note == fmap::kNone ? -1 : b.note;
    return -1;
}

bool force_reachable(Control c) {
    if (is_pad(c)) return true;
    const int q = index_in_group(c, Control::Qlink1);
    if (q >= 0 && q < 8) return true;                                 // Q-Links 2-8 turn CCs: A11
    if (c == Control::Jog || c == Control::Crossfader) return true;   // [V:S18]
    return force_button_note(c) >= 0;
}

static void fill_button_lookup(Control* t) {
    for (int i = 0; i < 128; ++i) t[i] = Control::kControlCount;
    for (const auto& b : fmap::kButtons)
        if (b.note != fmap::kNone) t[b.note] = b.control;
}

static const fmap::TransportButton* transport_of(Control c) {
    for (const auto& t : fmap::kTransport)
        if (t.control == c) return &t;
    return nullptr;
}

// ---------------------------------------------------------------- input decoder

ForceInputDecoder::ForceInputDecoder() {
    fill_button_lookup(button_);
    for (auto& q : qref_) q = 0xFF;
}

void ForceInputDecoder::reset_references() {
    for (auto& q : qref_) q = 0xFF;
    for (auto& t : qlast_ns_) t = 0;
    for (auto& p : qpending_) p = false;
    for (auto& p : parsers_) p.reset();
}

int ForceInputDecoder::qlink_recentre(uint64_t now, uint8_t* out, int cap) {
    if (!recentre_on_) return 0;
    int o = 0;
    for (int q = 0; q < 8 && o + 3 <= cap; ++q) {
        if (qref_[q] != 0xFF && std::abs(int(qref_[q]) - fmap::kQlinkCentre) <= fmap::kQlinkMaxPlausible) continue;
        if (qref_[q] != 0xFF && now - qlast_ns_[q] < fmap::kQlinkRecentreNs) continue;   // still turning
        if (qpending_[q]) continue;   // the last set not answered by a turn yet
        out[o++] = uint8_t(0xB0 | fmap::kButtonChannel);
        out[o++] = uint8_t(fmap::kQlinkCcBase + q);
        out[o++] = fmap::kQlinkCentre;
        qpre_[q] = qref_[q];
        qpending_[q] = true;
        qref_[q] = fmap::kQlinkCentre;
    }
    return o;
}

bool ForceInputDecoder::translate(int port, const MidiParser& p, uint64_t t_ns, ControlEvent& ev) {
    const uint8_t st = p.status(), hi = st & 0xF0, ch = st & 0x0F, d1 = p.d1(), d2 = p.d2();
    ev = ControlEvent{};
    ev.time_ns = t_ns;
    const bool on = hi == 0x90 && d2 > 0, off = hi == 0x80 || (hi == 0x90 && d2 == 0);
    if (ch == fmap::kPadChannel && (on || off || hi == 0xA0)) {
        const int n = int(d1) - fmap::kPadNoteBase;
        if (n < 0 || n >= 64) { ++unknown_; return false; }
        ev.control = Control(uint16_t(Control::Pad0) + n);
        ev.kind = hi == 0xA0 ? EventKind::Pressure : on ? EventKind::Press : EventKind::Release;
        ev.value = hi == 0xA0 ? d2 : on ? d2 : 0;
        return true;
    }
    if (ch == fmap::kButtonChannel && (on || off)) {
        if (port == fmap::kPortPrivate)
            for (const auto& t : fmap::kTransport)
                if (t.note_private == d1) { ++duplicates_; return false; }   // the Public CC carries it
        const int q = int(d1) - fmap::kQlinkTouchBase;
        if (q >= 0 && q < 8) {
            ev.control = qlink(q);
            ev.kind = on ? EventKind::Touch : EventKind::Untouch;
            return true;
        }
        const Control c = button_[d1 & 0x7F];
        if (c == Control::kControlCount) { ++unknown_; return false; }
        ev.control = c;
        ev.kind = on ? EventKind::Press : EventKind::Release;
        ev.value = on ? 127 : 0;
        return true;
    }
    if (ch == fmap::kButtonChannel && hi == 0xB0) {
        const int q = int(d1) - fmap::kQlinkCcBase;
        if (q >= 0 && q < 8) {
            const uint8_t last = qref_[q];
            qref_[q] = d2;
            qlast_ns_[q] = t_ns;
            int d;
            if (qpending_[q]) {
                // The first value after a set: from the centre if the panel took it, else from the value
                // before (the panel ignored the set, or this value was sent before the set arrived).
                qpending_[q] = false;
                const int dc = fmap::qlink_delta(fmap::kQlinkCentre, d2);
                const int dp = qpre_[q] == 0xFF ? 1000 : fmap::qlink_delta(qpre_[q], d2);
                const bool took = std::abs(dc) <= fmap::kQlinkMaxPlausible && std::abs(dc) <= std::abs(dp);
                if (took) {
                    ++sets_taken_;
                    ignored_streak_ = 0;
                    d = dc;
                } else {
                    ++sets_ignored_;
                    if (++ignored_streak_ >= 2 && sets_taken_ == 0) recentre_on_ = false;   // the panel does not take it
                    if (std::abs(dp) > fmap::kQlinkMaxPlausible) return false;           // unknown: the reference only
                    d = dp;
                }
            } else {
                if (last == 0xFF) return false;             // first value: the reference only
                d = fmap::qlink_delta(last, d2);
                if (d > fmap::kQlinkMaxPlausible || d < -fmap::kQlinkMaxPlausible) return false;   // a set landing late
            }
            ev.control = qlink(q); ev.kind = EventKind::Turn; ev.value = int16_t(d);
            return d != 0;
        }
        if (d1 == fmap::kJogCc) {
            const int16_t delta = int16_t(d2 < 64 ? d2 : int(d2) - 128);
            ev.control = Control::Jog; ev.kind = EventKind::Turn; ev.value = delta;
            return delta != 0;
        }
        if (d1 == fmap::kCrossfaderCc) { ev.control = Control::Crossfader; ev.kind = EventKind::Position; ev.value = d2; return true; }
        for (const auto& t : fmap::kTransport)
            if (t.cc_public == d1) {
                ev.control = t.control;
                ev.kind = d2 ? EventKind::Press : EventKind::Release;
                ev.value = d2 ? 127 : 0;
                return true;
            }
    }
    ++unknown_;
    return false;
}

void ForceInputDecoder::on_sysex(const uint8_t* b, int n) {
    // Identity reply: F0 7E <dev> 06 02 47 <fam lo> <fam hi> <model lo> ... Only noted, never stored or
    // printed (the tail may hold a serial number).
    if (n >= 6 && b[1] == 0x7E && b[3] == 0x06 && b[4] == 0x02 && b[5] == fmap::kSxManufacturer) {
        identity_seen_ = true;
        ++id_replies_;
        if (n >= 9 && b[6] == fmap::kIdentityFamily && b[8] == fmap::kIdentityModel) identity_force_ = true;
    } else {
        ++unknown_;
    }
}

// ---------------------------------------------------------------- input encoder (virtual surface)

ForceInputEncoder::ForceInputEncoder() {
    for (auto& q : qval_) q = 64;
}

int ForceInputEncoder::encode(const ControlEvent& ev, int port, uint8_t* out, int cap) {
    if (cap < 3) return 0;
    const Control c = ev.control;
    const uint8_t ch = fmap::kButtonChannel;
    if (const auto* t = transport_of(c)) {
        if (ev.kind != EventKind::Press && ev.kind != EventKind::Release) return 0;
        const bool on = ev.kind == EventKind::Press;
        if (port == fmap::kPortPublic) { out[0] = uint8_t(0xB0 | ch); out[1] = t->cc_public; out[2] = on ? 127 : 0; return 3; }
        if (port == fmap::kPortPrivate) { out[0] = uint8_t(0x90 | ch); out[1] = t->note_private; out[2] = on ? 127 : 0; return 3; }
        return 0;
    }
    if (port != fmap::kPortPublic) return 0;    // everything else arrives on Public only [V:S18]
    if (is_pad(c)) {
        const int n = index_in_group(c, Control::Pad0);
        const uint8_t pch = fmap::kPadChannel;
        int v = ev.value < 1 ? 1 : ev.value > 127 ? 127 : ev.value;
        switch (ev.kind) {
        case EventKind::Press: out[0] = uint8_t(0x90 | pch); out[1] = fmap::pad_note(n); out[2] = uint8_t(v); return 3;
        case EventKind::Release: out[0] = uint8_t(0x80 | pch); out[1] = fmap::pad_note(n); out[2] = 0; return 3;   // 89 nn 00
        case EventKind::Pressure:
            out[0] = uint8_t(0xA0 | pch); out[1] = fmap::pad_note(n);
            out[2] = uint8_t(ev.value < 0 ? 0 : ev.value > 127 ? 127 : ev.value);
            return 3;
        default: return 0;
        }
    }
    const int q = index_in_group(c, Control::Qlink1);
    if (q >= 0 && q < 8) {
        if (ev.kind == EventKind::Turn) {
            const uint8_t cc = uint8_t(fmap::kQlinkCcBase + q);
            int o = 0;
            out[o++] = uint8_t(0xB0 | ch); out[o++] = cc; out[o++] = qval_[q];   // reference
            int d = ev.value;
            while (d != 0 && o + 3 <= cap) {
                const int s = d > fmap::kQlinkMaxStep ? fmap::kQlinkMaxStep : d < -fmap::kQlinkMaxStep ? -fmap::kQlinkMaxStep : d;
                qval_[q] = uint8_t((qval_[q] + s) & 0x7F);
                out[o++] = uint8_t(0xB0 | ch); out[o++] = cc; out[o++] = qval_[q];
                d -= s;
            }
            return o;
        }
        if (ev.kind == EventKind::Touch || ev.kind == EventKind::Untouch) {
            const bool on = ev.kind == EventKind::Touch;   // release is Note Off 80 nn 00 [V:S18]
            out[0] = uint8_t((on ? 0x90 : 0x80) | ch); out[1] = uint8_t(fmap::kQlinkTouchBase + q); out[2] = on ? 127 : 0;
            return 3;
        }
        return 0;
    }
    if (c == Control::Jog && ev.kind == EventKind::Turn) {
        int o = 0;
        for (int d = ev.value; d != 0 && o + 3 <= cap; d += d > 0 ? -1 : 1) {
            out[o++] = uint8_t(0xB0 | ch); out[o++] = fmap::kJogCc; out[o++] = d > 0 ? 0x01 : 0x7F;
        }
        return o;
    }
    if (c == Control::Crossfader && ev.kind == EventKind::Position) {
        out[0] = uint8_t(0xB0 | ch); out[1] = fmap::kCrossfaderCc;
        out[2] = uint8_t(ev.value < 0 ? 0 : ev.value > 127 ? 127 : ev.value);
        return 3;
    }
    const int note = force_button_note(c);
    if (note < 0) return 0;
    // Buttons release with Note On velocity 0, not Note Off [V:S18].
    if (ev.kind == EventKind::Press) { out[0] = uint8_t(0x90 | ch); out[1] = uint8_t(note); out[2] = 127; return 3; }
    if (ev.kind == EventKind::Release) { out[0] = uint8_t(0x90 | ch); out[1] = uint8_t(note); out[2] = 0; return 3; }
    return 0;
}

static ForceInputEncoder& shared_input_encoder() {
    static ForceInputEncoder enc;
    return enc;
}

int encode_input(const ControlEvent& ev, uint8_t* out, int cap) {
    return shared_input_encoder().encode(ev, fmap::kPortPublic, out, cap);
}

void encode_input_panel_output(const uint8_t* b, int n) {
    static ForceOutputDecoder dec;
    static SurfaceOut scratch;
    dec.feed(b, n, scratch);
    for (int q = 0; q < 8; ++q)
        if (const int v = dec.take_qlink_set(q); v >= 0) shared_input_encoder().set_qlink(q, uint8_t(v));
}

// ---------------------------------------------------------------- output encoder

static uint8_t led_value(Led l) { return l == Led::On ? fmap::kLedOn : l == Led::Dim ? fmap::kLedDim : fmap::kLedOff; }

ForceOutputEncoder::ForceOutputEncoder() {
    std::memset(&sent_, 0, sizeof sent_);
    invalidate();
}

void ForceOutputEncoder::invalidate() {
    for (auto& f : pad_full_) f = true;
    for (auto& f : row_full_) f = true;
    for (const auto& b : fmap::kButtons)
        if (b.note != fmap::kNone) led_full_[b.note] = true;
    for (const auto& t : fmap::kTransport) led_full_[t.led_cc] = true;
    for (auto& f : oled_from_) f = 0;
}

void ForceOutputEncoder::tick(uint64_t now_ns) {
    if (oled_limit_ <= 0) return;
    if (oled_tick_ns_ != 0 && now_ns > oled_tick_ns_) {
        oled_tokens_ += float(double(now_ns - oled_tick_ns_) * 1e-9 * oled_limit_);
        if (oled_tokens_ > 1.0f) oled_tokens_ = 1.0f;
    }
    oled_tick_ns_ = now_ns;
}

bool ForceOutputEncoder::pending() const {
    for (bool f : pad_full_) if (f) return true;
    for (bool f : row_full_) if (f) return true;
    for (bool f : led_full_) if (f) return true;
    for (uint8_t f : oled_from_) if (f < kOledH) return true;
    return false;
}

static bool same7(Rgb a, Rgb b) { return pad7(a.r) == pad7(b.r) && pad7(a.g) == pad7(b.g) && pad7(a.b) == pad7(b.b); }

int ForceOutputEncoder::encode(const SurfaceOut& cur, uint8_t* out, int cap) {
    int o = 0;
    // Pads: every changed pad in ONE 0x65 message of (pad, r, g, b) entries: a full repaint is 264 bytes
    // and about 1.1 ms on the wire, with pad input still flowing [V:S18 run 3]. 0x64 lights nothing.
    {
        // The RGB track rows ride in the same message as pads 64-79 (fmap::row_colour_index).
        uint8_t d[80 * 4];
        int n = 0, idx[80], cnt = 0;
        for (int i = 0; i < 80; ++i) {
            const bool row = i >= 64;
            const Rgb b = row ? cur.rows[i - 64] : cur.pads[i];
            if (!(row ? row_full_[i - 64] : pad_full_[i]) && same7(row ? sent_.rows[i - 64] : sent_.pads[i], b)) continue;
            d[n++] = row ? fmap::row_colour_index(i - 64) : fmap::pad_colour_index(i);
            d[n++] = pad7(b.r); d[n++] = pad7(b.g); d[n++] = pad7(b.b);
            idx[cnt++] = i;
        }
        if (cnt) {
            const int w = akai_sysex(out + o, cap - o, fmap::kSxPadOne, d, n);
            if (w) {
                o += w;
                for (int k = 0; k < cnt; ++k) {
                    const int i = idx[k];
                    if (i >= 64) { sent_.rows[i - 64] = cur.rows[i - 64]; row_full_[i - 64] = false; }
                    else { sent_.pads[i] = cur.pads[i]; pad_full_[i] = false; }
                }
            }
        }
    }
    // LEDs.
    auto led = [&](Control ctl, uint8_t cc) {
        const uint16_t c = uint16_t(ctl);
        if (!led_full_[cc] && led_value(sent_.leds[c]) == led_value(cur.leds[c])) return;
        if (o + 3 > cap) return;
        out[o++] = uint8_t(0xB0 | fmap::kButtonChannel); out[o++] = cc; out[o++] = led_value(cur.leds[c]);
        sent_.leds[c] = cur.leds[c];
        led_full_[cc] = false;
    };
    for (const auto& b : fmap::kButtons) {   // not the track rows: RGB, lit through the 0x65 message above
        if (b.note == fmap::kNone) continue;
        if (surface_row(b.control) >= 0) led_full_[b.note] = false;   // never owed as a CC
        else led(b.control, b.note);
    }
    for (const auto& t : fmap::kTransport) led(t.control, t.led_cc);
    // OLEDs: any change resends that whole display as one full-area frame (fmap: never partial).
    auto owed = [&](int n) {
        return oled_from_[n] < kOledH || std::memcmp(sent_.oled[n], cur.oled[n], sizeof cur.oled[n]) != 0;
    };
    // 1 sent, 0 out of budget or room (stop for this call)
    auto send_oled = [&](int n) {
        if (oled_limit_ > 0 && oled_tokens_ < 1.0f) return 0;   // A47 budget
        uint8_t data[5 + fmap::kOledPacked];
        data[0] = uint8_t(n); data[1] = 0; data[2] = uint8_t(kOledH - 1); data[3] = 0; data[4] = uint8_t(kOledW - 1);
        fmap::oled_stream_encode(cur.oled[n], data + 5);
        const int w = akai_sysex(out + o, cap - o, fmap::kSxOled, data, int(sizeof data));
        if (!w) return 0;
        o += w;
        if (oled_limit_ > 0) oled_tokens_ -= 1.0f;
        std::memcpy(sent_.oled[n], cur.oled[n], sizeof cur.oled[n]);
        oled_from_[n] = kOledH;
        oled_last_ = n;
        return 1;
    };
    bool stop = false;
    // The displays the hands are on first (11 §4 item 4); not twice in a row while another is owed.
    if (oled_prefer_) {
        bool other_owed = false;
        for (int n = 0; n < kOledCount; ++n)
            if (owed(n) && !((oled_prefer_ >> n) & 1u)) other_owed = true;
        for (int n = 0; n < kOledCount && !stop; ++n) {
            if (!((oled_prefer_ >> n) & 1u) || !owed(n)) continue;
            if (n == oled_last_ && other_owed) continue;
            stop = !send_oled(n);
        }
    }
    for (int k = 0; k < kOledCount && !stop; ++k) {
        const int n = (oled_next_ + k) % kOledCount;
        if (!owed(n)) continue;
        if (!send_oled(n)) { oled_next_ = uint8_t(n); break; }   // this display goes first next call
    }
    bytes_total_ += uint32_t(o);
    return o;
}

// ---------------------------------------------------------------- output decoder (virtual surface)

ForceOutputDecoder::ForceOutputDecoder() {
    for (auto& c : led_of_) c = Control::kControlCount;
    for (const auto& b : fmap::kButtons)
        if (b.note != fmap::kNone) led_of_[b.note] = b.control;
    for (const auto& t : fmap::kTransport) led_of_[t.led_cc] = t.control;
}

static uint8_t pad8(uint8_t v7) { v7 &= 0x7F; return uint8_t((v7 << 1) | (v7 >> 6)); }

void ForceOutputDecoder::feed(const uint8_t* b, int n, SurfaceOut& s) {
    for (int i = 0; i < n; ++i) {
        const auto r = parser_.feed(b[i]);
        if (r == MidiParser::Result::Sysex) { on_sysex(parser_.sysex(), parser_.sysex_length(), s); continue; }
        if (r != MidiParser::Result::Message) continue;
        const uint8_t st = parser_.status();
        if ((st & 0xF0) == 0xB0 && (st & 0x0F) == fmap::kButtonChannel) {
            const int q = int(parser_.d1()) - fmap::kQlinkCcBase;
            if (q >= 0 && q < 8) { qset_[q] = parser_.d2(); continue; }   // Q-Link counter set (PL22)
            const Control c = led_of_[parser_.d1() & 0x7F];
            if (c == Control::kControlCount) { ++unknown_; continue; }
            const uint8_t v = parser_.d2();
            s.leds[uint16_t(c)] = v == fmap::kLedOff ? Led::Off : v == fmap::kLedDim ? Led::Dim : Led::On;
        } else {
            ++unknown_;
        }
    }
}

void ForceOutputDecoder::on_sysex(const uint8_t* b, int n, SurfaceOut& s) {
    if (n >= 6 && b[1] == 0x7E && b[3] == 0x06 && b[4] == 0x01) { ++idreq_; return; }
    if (n < 8 || b[1] != fmap::kSxManufacturer || b[3] != fmap::kSxProduct) { ++unknown_; return; }
    const uint8_t cmd = b[4];
    const int len = (b[5] << 7) | b[6];
    const uint8_t* d = b + 7;
    if (len != n - 8) { ++unknown_; return; }
    if (cmd == fmap::kSxPadOne && len >= 4 && len % 4 == 0) {
        for (int e = 0; e < len; e += 4) {
            const Rgb c{pad8(d[e + 1]), pad8(d[e + 2]), pad8(d[e + 3])};
            for (int i = 0; i < 64; ++i)
                if (fmap::pad_colour_index(i) == d[e]) s.pads[i] = c;
            for (int k = 0; k < 16; ++k)
                if (fmap::row_colour_index(k) == d[e]) s.rows[k] = c;
        }
    } else if (cmd == fmap::kSxPadAll) {
        ++batch_;   // lit nothing on the panel [V:S18, A10]: the virtual surface does the same
    } else if (cmd == fmap::kSxOled && len == 5 + fmap::kOledPacked) {
        const int id = d[0];
        if (id >= kOledCount || d[1] != 0 || d[2] != kOledH - 1 || d[3] != 0 || d[4] != kOledW - 1) {
            ++unknown_;   // KERN sends full-area frames only
            return;
        }
        fmap::oled_stream_decode(d + 5, s.oled[id]);
        s.oled_dirty |= 1u << id;
    } else {
        ++unknown_;
    }
}

}  // namespace kern
