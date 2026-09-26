#pragma once

#include "xrCore/_stl_extensions.h"
#include "xrCore/_vector3d.h"
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>

struct XrrReader;
struct XrrItemSnapshot;
struct lua_State;

// Deferred UI refresh — schedule a RefreshContainerUI call for box_id
// after a few frames (gives the engine time to process spawn/destroy events).
// delay_ms overrides the 400 ms default when the content change itself is
// deferred — the disassembly parts spawn on vanilla's 0–3 s timer, so their
// refresh must land after it (single pending slot: the latest schedule wins).
void xrr_schedule_container_refresh(u16 box_id, u32 delay_ms = 400);

// Called every frame from XrrNetManager::update.
void xrr_tick_container_refresh();

// Deferred item property queue — applies the snapshot to a newly spawned item
// once its game_object comes online. container_id lets xrr_reconcile_set count
// the in-flight spawn as already present, so back-to-back sets for one container
// don't double-spawn. An entry whose id is worn by a DIFFERENT section when it
// resolves is dropped, not applied. deadline_ms: the 2 s default suits runtime
// spawns; anything queuing across a load or the join window needs far more (the
// drain runs only once the game is live), so those callers pass 120 s.
void xrr_tick_pending_item_props();
void xrr_defer_item_props(u16 item_id, XrrItemSnapshot snap, u16 container_id = u16(-1),
                          u32 deadline_ms = 2000);

// ── The unified set statement ───────────────────────────────────────────────
// One id-keyed reconcile for every container-like owner. The kind fixes the
// census scope, the release scope and the owner tail at once, so the reconcile
// needs no boolean parameters — the three scopes are tabulated in
// docs/xrr_sync_reference.md, "Container reconcile scopes".
enum class XrrSnapKind : u8
{
    Box    = 0,
    Corpse = 1,
    Npc    = 2,   // live CInventoryOwner (trader stock / join NPC inventory)
};

// CONTAINER_SNAPSHOT wire flag bits (the u8 flags byte, per chunk).
constexpr u8 XRR_SNAP_FINAL      = 0x01;  // last chunk — reconcile runs now
constexpr u8 XRR_SNAP_SOLICITED  = 0x02;  // answer to CONTAINER_OPEN (peer latches synced TTL)
constexpr u8 XRR_SNAP_CORRECTIVE = 0x04;  // bypasses the peer's Npc reconcile cooldown
constexpr u8 XRR_SNAP_TREASURE   = 0x08;  // Box only: fires "Stash found" on first take
// Npc only — set by the emitter for ruck-scope (trade STOCK) sends. Picks the
// receive semantics: stock sets apply immediately; join full-list sets ALWAYS
// queue, for the throttle and the SETTLE window the weapon arm waits on.
constexpr u8 XRR_SNAP_STOCK      = 0x10;

// The unified reconcile — called with the reassembled COMPLETE snapshot set
// (destructive: the surplus pass releases every in-scope id the host did not
// list; it must never run on a partial set). local_id is already resolved to
// a live local object of the matching kind. money is the owner tail for
// Corpse/Npc (ignored for Box).
// out_spawned (optional): local ids of the items the surplus-host pass spawned —
// their client objects are still in flight when this returns; the trade-open
// readiness gate polls them.
void xrr_reconcile_set(XrrSnapKind kind, u16 local_id,
                       xr_vector<XrrItemSnapshot>& host_items, u32 money,
                       xr_vector<u16>* out_spawned = nullptr);

// ── Outbound sends ──────────────────────────────────────────────────────────

// Peer → host: CONTAINER_OPEN for a box/corpse (kind: 0 = box, 1 = corpse).
// The Npc-kind OPEN is sent by xrr_request_trader_stock (trade_sync).
void xrr_request_container_contents(u16 id, u8 kind = 0);

// Host → peer: serialize one container-like owner into chunked
// CONTAINER_SNAPSHOT messages. `flags` takes SOLICITED / CORRECTIVE; FINAL and
// the Box TREASURE bit are stamped here so every send path carries them.
// npc_full_list (Npc only): m_all instead of m_ruck — the join sweep's scope,
// where the mirror spawns empty. Trade-stock stays ruck-only, or the trader's
// equipped weapon would duplicate the mirror-weapon stream's. The reconcile is
// identical either way; the scope is a send-side choice, never a wire field.
void xrr_send_container_snapshot(HSteamNetConnection peer_conn, XrrSnapKind kind,
                                 u16 id, u8 flags = 0, bool npc_full_list = false);

// Host → all ready peers: broadcast one container's snapshot.
void xrr_broadcast_container_snapshot(u16 id, XrrSnapKind kind, bool npc_full_list = false);

// Peer: one inbound CONTAINER_SNAPSHOT chunk — accumulate per (kind, id); on
// the FINAL chunk read the owner tail, resolve the local object per kind and
// run the unified reconcile (Npc kind hands off to xrr_npc_snapshot_arrived,
// which may queue for a mirror that is not online yet).
void xrr_receive_container_snapshot(lua_State* L, XrrReader& rd);

// ── Deferred box send (host-side) ───────────────────────────────────────────
// After try_spawn_treasure, items need one alife update tick to appear in
// box->m_items. Schedule a delayed send so the peer gets the real contents.
// poll=true: send as soon as box->m_items is non-empty (or at a hard deadline) —
// used for treasure boxes so a freshly-generated stash is never serialized empty.
// pending_new: creations made into the box this frame; a poll then waits for
// m_items to grow past its pre-creation size, not merely for non-emptiness.
void xrr_schedule_deferred_box_send(HSteamNetConnection peer_conn, u16 box_id,
                                    bool solicited = false,
                                    u8 kind = 0, bool poll = false,
                                    u32 pending_new = 0);
void xrr_tick_deferred_box_send();

// ── Deferred corpse broadcast (host-side) ───────────────────────────────────
// Schedule a broadcast of corpse contents to all peers after items materialize.
void xrr_schedule_corpse_broadcast(u16 npc_id);
void xrr_tick_deferred_corpse_broadcast();

// ── Deferred runtime-NPC inventory broadcast (host-side) ────────────────────
// EmitJoinSync phase 2 covers only NPCs online at join. Without this a stalker
// mirrored at runtime has no inventory snapshot while alive — its mirror runs
// on the weapon-mint fallback and shows no loot until the corpse snapshot. Queue on
// the NPC's net_Spawn (its item children are not online inside net_Spawn) and
// broadcast the same kind=Npc full-list snapshot the join sweep sends, once
// the items materialize into the inventory or a short deadline passes.
void xrr_schedule_npc_snapshot(u16 npc_id);
void xrr_tick_deferred_npc_snapshots();

// ── Synced-container tracking (peer-side) ───────────────────────────────────

void xrr_mark_container_synced(u16 box_id);
bool xrr_is_container_synced(u16 box_id);
void xrr_clear_synced_containers();
