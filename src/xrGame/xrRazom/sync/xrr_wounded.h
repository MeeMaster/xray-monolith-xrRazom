#pragma once

// Wounded / rescue-teammate state (docs/plans/xrr_wounded_rescue.md).
//
// Owner-authoritative: each machine owns its OWN actor's wounded state —
// threshold entry, the lethal-hit clamp, damage scaling, self-recovery and
// rescue-grant arbitration all run here; everything remote is a replicated
// presentation (WOUNDED_STATE edges into the netid set below).
//
// Engine seams reach this module only through the xrr_engine_bridge.h free
// functions (xrr_wounded_on_condition_update & co).

#include "../core/xrr_buf.h"      // XrrReader
#include "../net/xrr_net_rpc.h"   // XrrMsgType

class CActor;
class CGameObject;
struct lua_State;

// WOUNDED_STATE leading sub-action byte. ENTER/EXIT are NEWS, not state — the
// wounded flag itself is an absolute bit on the PLAYER_STATE stream
// (XRR_MSTATE_WOUNDED). These two exist only for toast wording the stream
// cannot express, and are safe to lose.
enum XrrWoundedSub : u8
{
    XRR_WND_ENTER          = 0,  // u64 snetid, u8 cause
    XRR_WND_EXIT           = 1,  // u64 snetid, u8 reason, u64 rescuer_snetid (0 = none)
    XRR_WND_RESCUE_REQUEST = 2,  // u64 rescuer_snetid, u64 target_snetid, str medkit_section
    XRR_WND_RESCUE_RESULT  = 3,  // u64 target_snetid, u64 rescuer_snetid, u8 granted, str medkit_section
};

// ENTER cause / EXIT reason bytes (news + log flavour only).
enum XrrWoundedCause  : u8 { XRR_WCAUSE_THRESHOLD = 0, XRR_WCAUSE_LETHAL_CLAMP = 1 };
enum XrrWoundedReason : u8 { XRR_WREASON_RESCUED = 0, XRR_WREASON_SELF = 1,
                             XRR_WREASON_DIED = 2, XRR_WREASON_GATE = 3 };

// ── State queries ────────────────────────────────────────────────────────────

// Local player currently wounded.
bool xrr_wounded_local();

// Any player (self included) currently wounded, by session netid. Backs the
// party-HUD marker and the rescuer's target check.
bool xrr_wounded_is_netid(u64 netid);

// ── Lifecycle (xrRazom-internal callers) ─────────────────────────────────────

// Local-actor death (any cause). Clears wounded state without touching the
// camera/weapon — the death flow owns both. Called from the xrr_on_entity_die
// bridge impl.
void xrr_wounded_notify_death(CGameObject* victim);

// Session teardown / world reload: forget every remote wounded flag and exit
// a local wounded state at current HP (no heal, no death).
void xrr_wounded_session_reset();

// The LOCAL actor was just (re)created — save load, new game, level transition.
// Wounded state lives on the actor instance (slot blocks, camera, crawl flag),
// so it is FORGOTTEN here rather than undone: the object that carried it is
// gone and the fresh one was never touched. Called from xrr_on_object_net_spawn.
void xrr_wounded_on_local_actor_spawn();

// Peer disconnected (release_player_dummy): drop its wounded flag everywhere.
void xrr_wounded_on_peer_left(u64 netid);

// A PLAYER_STATE delta carrying AI_FLAGS just arrived from `netid`: record that
// player's wounded bit. This is the ONLY writer of the remote set — wounded is
// absolute state on the per-tick stream, so there is no seed, no dedupe and no
// relay to get right, and a receiver that misses a tick is correct on the next.
// Own netid is ignored (xrr_wounded_local owns that one).
void xrr_wounded_observe(u64 netid, bool wounded);

// Per-frame tick from XrrNetManager::update — rescuer-side target detection,
// hold-to-rescue progress, request timeout.
void xrr_wounded_frame(lua_State* L);

// ── Wire ─────────────────────────────────────────────────────────────────────

// WOUNDED_STATE dispatch (all four sub-actions). Called from dispatch_one.
void xrr_wounded_handle_msg(XrrReader& rd, u32 sender_conn, const xr_vector<u8>& raw);

// ── Rescuer-side state read by the HUD render (ui/xrr_wounded_render.cpp) ────

// Snapshot of the rescue interaction for drawing the prompt + progress ring.
// valid_target: crosshair is on a wounded teammate in range.
// has_medkit:   the local actor carries any rescue medkit.
// progress:     0..1 hold completion (0 when not holding).
struct XrrRescueHud
{
    bool  valid_target = false;
    bool  has_medkit   = false;
    float progress     = 0.f;
};
XrrRescueHud xrr_wounded_rescue_hud();

// Lua (xrr_wounded.script) kUSE intercept: returns true when the press was
// consumed as a rescue-hold start (caller swallows the key). Release always
// safe to call.
bool xrr_wounded_rescue_key_down();
void xrr_wounded_rescue_key_up();
