#pragma once
// The surge / psi-storm state a host hands its peers (EMISSION, and the tail of
// EMISSION_SYNC_WITH for a joiner). `inited` is the phase of a running emission;
// `delta` + `last` is the countdown to the next one, shipped even at rest;
// last.y == 0 means the host has no schedule.
// Times cross as components, never as an offset: generate_time() rejects a negative one.
#include "xrr_buf.h"

struct XrrGameTimeAnchor
{
    u32 y{ 0 }, mo{ 0 }, d{ 0 }, h{ 0 }, mi{ 0 }, s{ 0 };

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
    XrrGameTimeAnchor inited;
    u32               delta { 0 };     // game seconds
    XrrGameTimeAnchor last;

    void write(XrrWriter& w) const
    {
        w.w_bool(is_psy);
        w.w_bool(active);
        inited.write(w);
        w.w_u32(delta);
        last.write(w);
    }

    void read(XrrReader& rd)
    {
        is_psy = rd.r_bool();
        active = rd.r_bool();
        inited.read(rd);
        delta = rd.r_u32();
        last.read(rd);
    }
};
