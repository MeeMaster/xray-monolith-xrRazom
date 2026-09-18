#pragma once
// A section name plus where in the world it sits — everything a peer needs to
// place or shadow-spawn the thing the section names.
//
// Two domains speak it, and they speak the same bytes for the same reason, not
// by coincidence: the task shadow meta (TASK_UPDATE, TASK_ENEMY_SPOT,
// JOIN_TASKS) says "the target you cannot mirror is this section, here", and the
// stash spot (MAP_SPOT_DELTA/STASH_ADD, JOIN_STASH_SPOTS) says "the stash is
// this section, here". Each message keeps its own routing and tail — the stash's
// srv_id + spot prefix and its localised hint, the task's title/descr — and only
// this middle is shared.
//
// Empty section + zeros means different things to the two: for a task it is the
// ordinary "no shadow possible" sentinel that task_shadow_of returns for an
// unresolvable target, and peers expect it; for a stash it is an error the host
// rejects outright (xrr_net_server.script, "empty section, ignoring"), because
// both stash senders fill it from a live CSE.
//
// section is BORROWED, never owned: a resolved CSE's name when sending, the
// message buffer when receiving. Both outlive the write that consumes it, and
// nothing keeps one of these past its handler.
#include "xrr_buf.h"

struct XrrSectionPlacement
{
    XrrStrView section{ "", 0 };
    Fvector    pos    { 0.f, 0.f, 0.f };
    u32        lvid   { 0 };
    u16        gvid   { 0 };

    void write(XrrWriter& w) const
    {
        w.w_str(section);
        w.w_vec3(pos);
        w.w_u32(lvid);
        w.w_u16(gvid);
    }

    bool read(XrrReader& rd)
    {
        section = rd.r_str();
        pos     = rd.r_vec3();
        lvid    = rd.r_u32();
        gvid    = rd.r_u16();
        return rd.good();
    }
};
