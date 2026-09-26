#pragma once

#include "xrCore/_stl_extensions.h"
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>

struct XrrItemSnapshot;
struct lua_State;
class  CGameObject;

// ITEM_INTENT's container ops: the peer originates (routing seams, senders, the
// frame-coalesced TAKE batch, the in-transfer suppression map) and the host
// applies (id resolve, take/put, detach/unload/disassemble, arrival hooks). The
// snapshot channel is xrr_container_sync.

// Called from move_item_from_to BEFORE engine events are sent.
// If from/to is a container, marks item_id so the OnItemDrop bridge states the
// move as ITEM_INTENT REMOVE alone, without the DROP that would ground it, and
// the host's container arrival hooks skip what the PUT arm already moved.
void xrr_suppress_if_container(u16 from_id, u16 to_id, u16 item_id);

// Returns true if item_id was recently marked by the above (2s window).
bool xrr_is_container_transfer(u16 item_id);

// Expiry drain of the above marks. Called every frame from XrrNetManager::update,
// on both sides.
void xrr_tick_container_suppression();

// Called from move_item_from_to AFTER engine events are sent.
// Peer only: sends the PUT intent up to the host when the destination is a
// container. The TAKE direction never reaches this seam — xrr_route_transfer_item
// takes it BEFORE the local engine events run. On the host it is a no-op — the
// ownership seam states the host's own container moves as ITEM_MOVE.
void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id);

// ── Routing ─────────────────────────────────────────────────────────────────
// Why an id-resolve failed. Contention (the id moved, another intent won) gets
// NO corrective — the winner's fact already reached the loser — only telemetry.
// Everything else means the sender's view diverged from the host's, which a
// reliable ordered fact stream should make impossible: corrective + loud log.
enum class XrrItemResolve : u8
{
    Resolved,
    NoEntity,    // the id names nothing here (divergence)
    Collision,   // the id is a different section here (divergence)
    Contended,   // right item, wrong place — someone else's intent moved it
    Dead,        // resolves but the client object is dying (divergence-ish)
};

// Host: the id resolve behind every container intent, and the trade buy (the
// owner is then the trader). See the definition.
u16 xrr_held_item_by_id(u16 cont_id, u16 item_id, const char* section,
                        const char* channel, bool report_contention = true,
                        XrrItemResolve* out_cause = nullptr);

// The peer-side routing predicate + send, called from the engine seams
// (CScriptGameObject::TransferItem / TakeItem). True = CONSUMED: an intent went
// out (or was deliberately swallowed — duplicate click on an in-flight id, dying
// item) and the engine must NOT run its local events; the answer arrives as a
// dest-self ITEM_MOVE. False = act locally.
bool xrr_route_transfer_item(u16 from_id, u16 to_id, u16 item_id);

// The ground twin, called from game_cl_GameState::SendPickUpEvent. True =
// consumed (TAKE_GROUND intent sent, or swallowed: in-flight duplicate, dying
// object) — the local GE_OWNERSHIP_TAKE must not fire; the vanilla
// feel_touch_deny at the call site covers the RTT, exactly the vanilla-MP
// model. False = local pickup (host, no session, the verb's ground→owner arm,
// a non-actor taker, or a peer-local item class: the actor's own system PDA,
// a registry-owned mirror torch).
bool xrr_route_ground_pickup(u16 who_id, u16 what_id);

// The unload twin, called from CScriptGameObject::UnloadMagazine /
// ForceUnloadMagazine — the seam both the inventory UI and the mods pass
// through. True = consumed; also true for a host-owned weapon with no container
// channel (inside a live NPC), where nothing is sent but the peer still must
// not unload locally. A weapon on the ground routes too (the ground kind): the
// host empties its copy and states the count, spawning nothing.
bool xrr_route_weapon_unload(CGameObject* wpn);

// Flush of the frame-coalesced TAKE intents — a take-all sends ONE message per
// container, id + section per item, not one full snapshot per item. Called
// every frame from XrrNetManager::update.
void xrr_tick_intent_takes();

// HOST: apply a batched TAKE intent. Every resolved id is transferred into the
// taker's avatar — the ownership seam states ITEM_MOVE to EVERYONE, dest-self
// for the taker (its only confirmation: under routing the sender predicted
// NOTHING). A resolve failure REFUSES — nothing is destroyed to match a take
// the sender never performed; contention is counted, and divergent ids earn one
// corrective snapshot per batch.
void xrr_apply_container_take(u8 kind, u16 local_cont_id,
                              const xr_vector<std::pair<u16, xr_string>>& items,
                              u16 taker_avatar_id, u32 sender_conn);

// Single-item container PUT intent, from the ITEM_INTENT reader. kind: 0=box,
// 1=corpse. HOST ONLY: applies the sender's intent to the shared entity and lets
// the fact channel tell everyone else, excluding the sender — PUT stays
// report-style under routing, so it moved its own item locally first.
// `taker_avatar_id` is the avatar the PUT transfers the item out of — the same
// one entity, never destroy + re-mint.
void xrr_apply_container_put(u8 kind, u16 local_cont_id,
                             const XrrItemSnapshot& snap,
                             u16 taker_avatar_id = u16(-1),
                             u32 sender_conn = 0);

// ── Container addon detach (ITEM_INTENT DETACH_ADDON) ───────────────────────
// A peer cannot detach a weapon addon inside a box/corpse locally: the detach
// path needs alife spawns (the scope item, plus the section-swap weapon clone)
// that the client alife-spawn gate blocks for non-actor parents.

// Peer → host: forward the detach intent. typ: 0=scope, 1=sil, 2=gl. The
// container id is mapped local→host the same way xrr_notify_container_move
// does; the weapon travels as a snapshot (container items have no id map).
void xrr_send_container_detach_addon(u16 cont_local_id, u16 wpn_local_id, u8 typ);

// Host: resolve the weapon by id and run the untouched vanilla detach via Lua
// (_G.xrr_host_on_container_detach → utils_item.detach_addon). The result is
// told as facts (ITEM_STATE for an in-place detach, creation seam for the
// addon / swap clone). The peer mutates nothing locally, so a resolve failure
// follows the XrrItemResolve split: contention → nothing (the mover's fact
// converges the peer), divergence → corrective snapshot + loud log.
void xrr_host_container_detach_addon(lua_State* L, HSteamNetConnection sender,
                                     u8 kind, u16 cont_id,
                                     u8 typ, const XrrItemSnapshot& snap);

// ── Container-held field report (ITEM_INTENT CONTAINER_MUTATE) ──────────────
// Peer → host: a field the peer ALREADY wrote on a box/corpse item (remaining
// uses, condition, se_object parts), so the host applies it and fans it out.
// A report, not a request — the peer already ran the body.
// Refuses a live-NPC parent: that inventory is the snapshot channel's.
void xrr_send_container_mutate(u16 cont_id, u16 item_id, u16 mask);

// ── Container weapon unload (ITEM_INTENT UNLOAD) ────────────────────────────
// A peer unloading a weapon inside a box/corpse spawns the ammo locally only
// (CWeapon::SpawnAmmo is a local-server spawn) — the host never hears about it,
// so the weapon stays loaded host-side: ammo dupe.

// Peer → host: forward the unload intent (weapon travels as a snapshot). The
// peer mutates NOTHING locally — the host's authoritative unload puts the ammo
// in the container and the result arrives as ITEM_STATE for the weapon + the
// ammo's creation facts.
void xrr_send_container_unload(u16 cont_local_id, u16 wpn_local_id);

// Host: resolve the weapon by id and unload it with ammo spawn; the result is
// told as facts (xrr_on_weapon_magazine_unloaded). A resolve failure follows
// the XrrItemResolve split: contention → nothing, divergence → corrective + loud.
void xrr_host_container_unload(HSteamNetConnection sender, u8 kind, u16 cont_id,
                               const XrrItemSnapshot& snap);

// ── Container-item disassembly (ITEM_INTENT DISASSEMBLE) ────────────────────
// A peer cannot disassemble a container item locally: the parts spawns need the
// alife the client gate blocks, and loot is the host's to manage. (The parts
// TABLE is not a reason — a peer holds the host's copy of it.) The peer's local
// half is only what it owns: tool validation + the Alt-warning gate + tool wear
// + statistic + animation.

// Peer → host: forward the intent. tool_section rides so the host can resolve
// the tool inside the sender's avatar (its degrade of that copy is collateral
// — the peer's own wear report re-syncs it). Marks the item in-flight; its
// ITEM_REMOVE (the disassembly destroys it) clears the guard.
void xrr_send_container_disassemble(u16 cont_local_id, u16 item_local_id,
                                    pcstr tool_section);

// Host: resolve the item by id (XrrItemResolve split on failure) and run the vanilla
// per-class disassembly via Lua (_G.xrr_host_on_container_disassemble — which
// bypasses func_disassembly's Alt-gate and suppresses the host-side news / fx
// / statistic for the remote run). Parts parent to the CONTAINER (vanilla
// gives them to the item's parent) and ride the creation facts; the item's
// release rides the destroy hook's ITEM_REMOVE.
void xrr_host_container_disassemble(lua_State* L, HSteamNetConnection sender,
                                    u8 kind, u16 cont_id, u16 item_id,
                                    pcstr section, pcstr tool_section,
                                    u16 avatar_id);
