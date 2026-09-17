#pragma once
// The surge / psi-storm state a host hands its peers. EMISSION broadcasts it
// live; EMISSION_SYNC_WITH is a netid and then exactly this, for a joiner.
//
// Two independent halves. `inited` is the phase of a *running* emission, so a
// mid-surge joiner resumes where the host already is. `delta` + `last` is the
// countdown to the next one and ships even at rest — last.y == 0 means the host
// has no schedule and the peer skips that apply.
//
// Times cross as Y/M/D/h/mi/s components, never as an offset: generate_time()
// rejects a negative one, and the two clocks only agree after time_sync.
#include "xrr_buf.h"

// A game-time instant, components only. Emission is its only speaker today —
// it says one twice per message — so it lives here rather than in a header of
// its own.
struct XrrGameTimeAnchor
{
    u32 y{ 0 }, mo{ 0 }, d{ 0 }, h{ 0 }, mi{ 0 }, s{ 0 };

    static constexpr size_t WIRE_BYTES = 7;   // u16 year + five u8

    void write(XrrWriter& w) const
    {
        w.w_u16(static_cast<u16>(y));
        w.w_u8 (static_cast<u8> (mo));
        w.w_u8 (static_cast<u8> (d));
        w.w_u8 (static_cast<u8> (h));
        w.w_u8 (static_cast<u8> (mi));
        w.w_u8 (static_cast<u8> (s));
    }

    void read(XrrReader& rd)
    {
        y = rd.r_u16(); mo = rd.r_u8(); d = rd.r_u8();
        h = rd.r_u8();  mi = rd.r_u8(); s = rd.r_u8();
    }
};

struct XrrEmissionWire
{
    bool              is_psy{ false };
    bool              active{ false };
    XrrGameTimeAnchor inited;          // when the running emission started
    u32               delta { 0 };     // game seconds from `last` to the next one
    XrrGameTimeAnchor last;            // what that countdown is measured from

    void write(XrrWriter& w) const
    {
        w.w_bool(is_psy);
        w.w_bool(active);
        inited.write(w);
        w.w_u32(delta);
        last.write(w);
    }

    // The two length guards are vestigial, not a live contract: the anchor
    // arrived in protocol 23 and the schedule in 88, and the handshake has
    // rejected a peer at any other protocol since long before either. They stay
    // because dropping them would change what a truncated message does, which
    // is a hardening question and not this one. Nothing here can fail, so the
    // read returns nothing: a missing tail just leaves zeros, the same "no
    // phase" / "no schedule" the receiving side already handles.
    void read(XrrReader& rd)
    {
        is_psy = rd.r_bool();
        active = rd.r_bool();
        if (rd.remaining() >= XrrGameTimeAnchor::WIRE_BYTES)
            inited.read(rd);
        if (rd.remaining() >= 4 + XrrGameTimeAnchor::WIRE_BYTES)
        {
            delta = rd.r_u32();
            last.read(rd);
        }
    }
};
