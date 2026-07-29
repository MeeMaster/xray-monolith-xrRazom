#pragma once

#include "xrCore/_stl_extensions.h"
#include "xrCore/_vector3d.h"
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>

struct XrrReader;
struct XrrItemSnapshot;
struct lua_State;
class  CSE_Abstract;
class  CALifeSimulator;

// Called from move_item_from_to BEFORE engine events are sent.
// If from/to is a container, marks item_id so that the OnItemDrop / OnItemTake
// engine callbacks suppress PLAYER_ITEM_DROP / PLAYER_ITEM_PICKUP broadcasts.
void xrr_suppress_if_container(u16 from_id, u16 to_id, u16 item_id);

// Returns true if item_id was recently marked by the above (2s window).
bool xrr_is_container_transfer(u16 item_id);

// Called from move_item_from_to AFTER engine events are sent.
// Sends CONTAINER_DELTA to peers if either side is a container.
void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id);

// Deferred UI refresh — schedule a RefreshContainerUI call for box_id
// after a few frames (gives the engine time to process spawn/destroy events).
void xrr_schedule_container_refresh(u16 box_id);

// Called every frame from XrrNetManager::update.
void xrr_tick_container_refresh();

// Deferred item property queue — applies the snapshot (condition/ammo/uses/
// addon_state/upgrades) to a newly spawned item once its game_object comes
// online. The snapshot is moved into the queue. container_id (when the spawn
// targets a box/corpse) lets xrr_reconcile_container count the in-flight spawn
// as already present, so back-to-back CONTENTS for the same container don't
// double-spawn its items.
// deadline_ms bounds how long an entry waits for its object to come online.
// The 2 s default suits runtime spawns (the object materialises within a frame
// or two). The world-create gear injection needs far more: it queues before the
// level is built, and the drain only runs once the game is live — i.e. after the
// whole load + precache. An expired entry is dropped silently, which would cost
// the client-only fields (CEatableItem uses, the live GL round).
void xrr_tick_pending_item_props();
void xrr_defer_item_props(u16 item_id, XrrItemSnapshot snap, u16 container_id = u16(-1),
                          u32 deadline_ms = 2000);

// Spawn an item with its snapshot state (condition / ammo / addon_state / GL /
// upgrades) baked into the spawn packet, so the online object materialises
// fully-formed — before any OnItemTake→from_item capture reads it. Online parent
// → Process_spawn; no/offline parent → fields set on the CSE for a later
// net_Spawn. Returns the server entity, or nullptr on failure. The deferred
// apply_to (via xrr_defer_item_props) still runs on top as the post-online
// safety net; its writes become no-ops once the baked values already match.
// xrr_requested_id != 0xffff reserves exactly that id (shared ID space —
// caller must probe/guarantee it is free; a taken id asserts in the
// generator). Default keeps every existing call site byte-identical.
CSE_Abstract* xrr_spawn_item_with_snapshot(CALifeSimulator* alife,
                                           const XrrItemSnapshot& snap,
                                           const Fvector& pos, u32 lvid, u16 gvid,
                                           u16 parent_id,
                                           u16 xrr_requested_id = u16(-1));

// CONTAINER_CONTENTS chunk reassembly — called from handle_container_contents
// once per inbound chunk. Parses item_count snapshots into the per-container
// pending buffer; on the final chunk (wire_kind bit 0x08) reads the corpse
// money tail, runs xrr_reconcile_container over the accumulated set and
// returns the total item count. Returns -1 while more chunks are pending.
s32 xrr_container_contents_chunk(u16 host_id, bool is_corpse, bool last_chunk,
                                 u16 item_count, XrrReader& rd);

// Container reconciliation — called from xrr_container_contents_chunk on the
// final chunk. is_corpse=true iterates CInventoryOwner::inventory() and syncs
// money + death_dropped flag; is_corpse=false iterates CInventoryBox::m_items.
void xrr_reconcile_container(u16 host_id, xr_vector<XrrItemSnapshot>& host_items,
                             bool is_corpse, u32 money);

// Single-item container delta — called from handle_container_delta.
// action: 0=TAKE, 1=PUT.  kind: 0=inventory box, 1=corpse.
//
// Wave 2 Stage 3: `taker_avatar_id` is the avatar of the peer whose intent this
// is, and is set ONLY when the HOST applies (u16(-1) on a peer relaying another
// player's move). With it, a TAKE transfers the entity into that avatar and a
// PUT transfers it back out — the same one entity, never destroy + re-mint. A
// peer relay keeps the old release/spawn semantics: the item belongs to another
// machine's player and the local copy is a mirror.
// `sender_conn` (0 = none) receives the corrective contents send when a named
// id cannot be honoured; the fuzzy matcher is reachable only through
// snap.item_id == 0xFFFF.
// host_cont_id: the container's HOST id (0 = unknown). Stage 5b uses it to
// verb-move an avatar-mirror-held copy into the container instead of minting
// a duplicate (the verb resolves destinations from host ids).
void xrr_apply_container_delta(u8 action, u8 kind, u16 local_cont_id,
                               const XrrItemSnapshot& snap,
                               u16 taker_avatar_id = u16(-1),
                               u32 sender_conn = 0,
                               u32 host_cont_id = 0);

// ── Container addon detach (CONTAINER_DELTA action 2) ───────────────────────
// A peer cannot detach a weapon addon inside a box/corpse locally: the detach
// path needs alife spawns (the scope item, plus the section-swap weapon clone)
// that the client alife-spawn gate blocks for non-actor parents.

// Peer → host: forward the detach intent. typ: 0=scope, 1=sil, 2=gl. The
// container id is mapped local→host the same way xrr_notify_container_move
// does; the weapon travels as a snapshot (container items have no id map).
void xrr_send_container_detach_addon(u16 cont_local_id, u16 wpn_local_id, u8 typ);

// Host: find the matching weapon (same section+condition matcher as TAKE) and
// run the untouched vanilla detach via Lua (_G.xrr_host_on_container_detach →
// utils_item.detach_addon). The resulting spawns land in the container, so the
// box dirty-push rebroadcasts boxes automatically (fast-tracked past the
// loot-quiet deferral); corpses get an explicit deferred broadcast. On any
// failure the requesting peer gets a corrective contents send — it released
// its weapon copy optimistically and must be restored.
void xrr_host_container_detach_addon(lua_State* L, HSteamNetConnection sender,
                                     u8 kind, u16 cont_id,
                                     u8 typ, const XrrItemSnapshot& snap);

// ── Container weapon unload (CONTAINER_DELTA action 3) ──────────────────────
// A peer unloading a weapon inside a box/corpse spawns the ammo locally only
// (CWeapon::SpawnAmmo is a local-server spawn) — the host never hears about it,
// so the weapon stays loaded host-side: ammo dupe.

// Peer → host: forward the unload intent (weapon travels as a snapshot), then
// optimistically clear the local magazine WITHOUT spawning ammo — the host's
// authoritative unload puts the ammo in the container and the content push
// delivers it back.
void xrr_send_container_unload(u16 cont_local_id, u16 wpn_local_id);

// Host: find the matching weapon (same matcher as TAKE/detach) and unload it
// with ammo spawn. Boxes rebroadcast via the ammo-add dirty push; corpses may
// merge the rounds into an existing part-filled ammo box (no add event), so
// they get an explicit deferred broadcast. On no-match the requesting peer
// gets a corrective contents send (it cleared its magazine optimistically).
void xrr_host_container_unload(HSteamNetConnection sender, u8 kind, u16 cont_id,
                               const XrrItemSnapshot& snap);

// Force-destroy a game_object via GE_DESTROY when its alife entity is gone.
void xrr_force_destroy_object(u16 id);

// ── Outbound sends ──────────────────────────────────────────────────────────

// Peer → host: request full container contents (kind: 0 = box, 1 = corpse).
void xrr_request_container_contents(u16 id, u8 kind = 0);

// Host → peer: serialize container and send to one peer.
// The treasure wire bit (peer fires the host-authoritative "Stash found" on
// first take) is derived here from treasure_manager.caches via the Lua
// xrr_is_treasure_box predicate — every send path (solicited response, join
// sweep, content push) carries it, not just the solicited one.
// solicited: set when this is a response to a CONTAINER_REQUEST (peer marks
// the container as synced and won't re-request on open).
void xrr_send_container_contents(HSteamNetConnection peer_conn, u16 id, u8 kind = 0,
                                 bool solicited = false);

// Host → all peers: broadcast container contents.
void xrr_broadcast_container_contents(u16 id, u8 kind = 0);

// ── Deferred box send (host-side) ───────────────────────────────────────────
// After try_spawn_treasure, items need one alife update tick to appear in
// box->m_items. Schedule a delayed send so the peer gets the real contents.
// poll=true: send as soon as box->m_items is non-empty (or at a hard deadline) —
// used for treasure boxes so a freshly-generated stash is never serialized empty.
void xrr_schedule_deferred_box_send(HSteamNetConnection peer_conn, u16 box_id,
                                    bool solicited = false,
                                    u8 kind = 0, bool poll = false);
void xrr_tick_deferred_box_send();

// ── Eager box loot (host-side) ──────────────────────────────────────────────
// Queue a treasure box for loot generation when it comes online; drained on the
// next tick (never spawn children inside net_Spawn). Generates via the idempotent
// Lua xrr_ensure_box_loot so contents exist before any peer requests them.
void xrr_mark_box_pending_loot(u16 box_id);
void xrr_tick_pending_box_loot();

// ── Deferred corpse broadcast (host-side) ───────────────────────────────────
// Schedule a broadcast of corpse contents to all peers after items materialize.
void xrr_schedule_corpse_broadcast(u16 npc_id);
void xrr_tick_deferred_corpse_broadcast();

// ── Synced-container tracking (peer-side) ───────────────────────────────────

void xrr_mark_container_synced(u16 box_id);
bool xrr_is_container_synced(u16 box_id);
void xrr_clear_synced_containers();

// ── Delta-redundancy census (stage 5c) ──────────────────────────────────────
// Called from the peer-side apply arms of CONTAINER_DELTA / TRADER_DELTA:
// `acted` = the relay did real work, `noop` = the fact channel had already done
// it. The report is 5d's merge condition — see xrr_container_sync.cpp.
void xrr_note_delta_redundancy(bool trader, bool acted);
void xrr_report_delta_redundancy_census(const char* reason);
