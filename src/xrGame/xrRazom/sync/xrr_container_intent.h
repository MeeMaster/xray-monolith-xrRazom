#pragma once

#include "xrCore/_stl_extensions.h"
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>

struct XrrItemSnapshot;
struct lua_State;
class  CGameObject;

// ITEM_INTENT's container ops: the peer routes and sends them (TAKE batched per
// frame), the host resolves each by id and applies it. Container snapshots are
// xrr_container_sync's.

// From move_item_from_to BEFORE its engine events: marks item_id when either side
// is a container, so the drop bridge sends no DROP and the arrival hooks skip it.
void xrr_suppress_if_container(u16 from_id, u16 to_id, u16 item_id);

// True while item_id carries a mark from the above (2 s).
bool xrr_is_container_transfer(u16 item_id);

// Both sides, every frame.
void xrr_tick_container_suppression();

// From move_item_from_to AFTER its engine events. Peer only: sends the PUT intent
// when the destination is a container; TAKE routed earlier, in xrr_route_transfer_item.
void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id);

// ── Routing ─────────────────────────────────────────────────────────────────
// Why an id resolve failed. Contended earns no corrective (the winner's fact
// already reached the loser); the others are divergence: corrective + loud log.
enum class XrrItemResolve : u8
{
    Resolved,
    NoEntity,    // the id names nothing here (divergence)
    Collision,   // the id is a different section here (divergence)
    Contended,   // right item, wrong place — someone else's intent moved it
    Dead,        // resolves but the client object is dying (divergence-ish)
};

// Host: item_id if it is held by cont_id (a container, or a trader for the buy)
// and alive; u16(-1) otherwise, with the reason in out_cause.
u16 xrr_held_item_by_id(u16 cont_id, u16 item_id, const char* section,
                        const char* channel, bool report_contention = true,
                        XrrItemResolve* out_cause = nullptr);

// Peer, from CScriptGameObject::TransferItem / TakeItem. True = consumed (an
// intent went out, or the click was swallowed): the engine must not run its local
// events; the answer arrives as ITEM_MOVE.
bool xrr_route_transfer_item(u16 from_id, u16 to_id, u16 item_id);

// Peer, from game_cl_GameState::SendPickUpEvent. True = consumed: the local
// GE_OWNERSHIP_TAKE must not fire. False = a local pickup, which includes the
// peer-local classes (the actor's own system PDA, a mirror torch).
bool xrr_route_ground_pickup(u16 who_id, u16 what_id);

// Peer, from CScriptGameObject::UnloadMagazine / ForceUnloadMagazine. True = do
// not unload locally — also for a live NPC's weapon, for which nothing is sent.
bool xrr_route_weapon_unload(CGameObject* wpn);

// Peer, every frame: sends the queued TAKEs, one message per container.
void xrr_tick_intent_takes();

// Host: moves each resolved id into the taker's avatar, whose only confirmation
// is the resulting ITEM_MOVE. A resolve failure refuses; nothing is destroyed.
void xrr_apply_container_take(u8 kind, u16 local_cont_id,
                              const xr_vector<std::pair<u16, xr_string>>& items,
                              u16 taker_avatar_id, u32 sender_conn);

// Host: moves the item out of taker_avatar_id into the container (kind: 0=box,
// 1=corpse). The sender already moved its own copy, so the facts exclude it.
void xrr_apply_container_put(u8 kind, u16 local_cont_id,
                             const XrrItemSnapshot& snap,
                             u16 taker_avatar_id = u16(-1),
                             u32 sender_conn = 0);

// ── Container addon detach (ITEM_INTENT DETACH_ADDON) ───────────────────────
// Not local on a peer: the addon and swap-clone spawns need the alife it lacks.

// Peer → host. typ: 0=scope, 1=sil, 2=gl.
void xrr_send_container_detach_addon(u16 cont_local_id, u16 wpn_local_id, u8 typ);

// Host: runs vanilla's detach through _G.xrr_host_on_container_detach; the result
// goes out as facts. A resolve failure follows the XrrItemResolve split.
void xrr_host_container_detach_addon(lua_State* L, HSteamNetConnection sender,
                                     u8 kind, u16 cont_id,
                                     u8 typ, const XrrItemSnapshot& snap);

// ── Container-held field report (ITEM_INTENT CONTAINER_MUTATE) ──────────────
// Peer → host: report fields the peer already wrote on a box/corpse item. Does
// nothing for a live NPC's item — that inventory is the snapshot channel's.
void xrr_send_container_mutate(u16 cont_id, u16 item_id, u16 mask);

// ── Container weapon unload (ITEM_INTENT UNLOAD) ────────────────────────────
// Not local on a peer: CWeapon::SpawnAmmo would spawn rounds the host never has.

// Peer → host. Nothing changes locally until the result arrives as facts.
void xrr_send_container_unload(u16 cont_local_id, u16 wpn_local_id);

// Host: unloads into the container (or, kind GROUND, discards) and states the
// result. A resolve failure follows the XrrItemResolve split.
void xrr_host_container_unload(HSteamNetConnection sender, u8 kind, u16 cont_id,
                               const XrrItemSnapshot& snap);

// ── Container-item disassembly (ITEM_INTENT DISASSEMBLE) ────────────────────
// Not local on a peer: the parts spawns need the alife it lacks.

// Peer → host. tool_section names the tool to find in the sender's avatar. The
// item stays in flight until its ITEM_REMOVE.
void xrr_send_container_disassemble(u16 cont_local_id, u16 item_local_id,
                                    pcstr tool_section);

// Host: runs vanilla's per-class disassembly through
// _G.xrr_host_on_container_disassemble; the parts go into the container.
// A resolve failure follows the XrrItemResolve split.
void xrr_host_container_disassemble(lua_State* L, HSteamNetConnection sender,
                                    u8 kind, u16 cont_id, u16 item_id,
                                    pcstr section, pcstr tool_section,
                                    u16 avatar_id);
