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
// Peer only (5d): sends the CONTAINER_DELTA take/put INTENT up to the host if
// either side is a container. On the host it is a no-op — the ownership seam
// states the host's own container moves as ITEM_MOVE.
void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id);

// Deferred UI refresh — schedule a RefreshContainerUI call for box_id
// after a few frames (gives the engine time to process spawn/destroy events).
void xrr_schedule_container_refresh(u16 box_id);

// Called every frame from XrrNetManager::update.
void xrr_tick_container_refresh();

// Deferred item property queue — applies the snapshot (condition/ammo/uses/
// addon_state/upgrades) to a newly spawned item once its game_object comes
// online. The snapshot is moved into the queue. container_id (when the spawn
// targets a box/corpse) lets xrr_reconcile_set count the in-flight spawn
// as already present, so back-to-back CONTENTS for the same container don't
// double-spawn its items.
// deadline_ms bounds how long an entry waits for its object to come online. An
// entry whose id is worn by a DIFFERENT section when it finally resolves is
// dropped, not applied — the wait is fingerprinted (see the drain).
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

// ── The unified set statement (Wave 6 stage 6, plan §2.5) ───────────────────
// One id-keyed reconcile for every container-like owner. The kind fixes the
// census scope, the release scope and the owner tail — no boolean parameters:
//
//   kind    census                release scope     owner tail
//   Box     CInventoryBox m_items == census          —
//   Corpse  CInventoryOwner m_all == census          money + death_dropped
//   Npc     CInventoryOwner m_all m_ruck ONLY        money
//
// The Npc release scope is what subsumes every exclusion the old trade and
// NPC-inventory reconciles spelled out by name: the mirror's equipped weapon
// (owned by the mirror-weapon stream), the registry-owned device_torch and the
// outfit/helmet are all SLOTTED, so a ruck-only release scope never touches
// them. A host item that pairs OUTSIDE the release scope is kept untouched
// (the trade reconcile's `slotted` rule, generalized).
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
// Npc only — set by the emitter for ruck-scope (trade STOCK) sends. Selects
// which retired channel's receive semantics apply: stock sets apply
// immediately (cooldown + synced-trader latch + trade-UI pending, the old
// TRADER_STOCK_RESP behavior); non-stock (join full-list) sets ALWAYS go
// through the uid-keyed pending queue (2/frame throttle + the SETTLE window
// the weapon arm waits on, the old ALIFE_NPC_INVENTORY behavior). The
// commit-2 gate proved both halves are load-bearing: an immediate join apply
// skipped the settle window and the weapon arm minted 22 duplicate weapons;
// a join apply latching synced suppressed the first-open stock solicit and
// the peer traded against a silently-restocked trader's stale ids.
constexpr u8 XRR_SNAP_STOCK      = 0x10;

// The unified reconcile — called with the reassembled COMPLETE snapshot set
// (destructive: the surplus pass releases every in-scope id the host did not
// list; it must never run on a partial set). local_id is already resolved to
// a live local object of the matching kind. money is the owner tail for
// Corpse/Npc (ignored for Box).
void xrr_reconcile_set(XrrSnapKind kind, u16 local_id,
                       xr_vector<XrrItemSnapshot>& host_items, u32 money);

// Single-item container take/put intent — called from handle_container_delta.
// action: 0=TAKE, 1=PUT.  kind: 0=inventory box, 1=corpse.
//
// HOST ONLY (5d): applies the sender's intent to the shared entity and lets
// the fact channel tell everyone else — the ownership seam states ITEM_MOVE
// (excluding the sender, who predicted locally), the creation seam states the
// PUT fallback's ITEM_SPAWN, the destroy hook states the TAKE degrade's
// ITEM_REMOVE. The old host→peer relay of this message is retired (proto 67).
//
// `taker_avatar_id` is the avatar of the peer whose intent this is: a TAKE
// transfers the entity into it, a PUT transfers it back out — the same one
// entity, never destroy + re-mint.
// `sender_conn` (0 = none) is excluded from the stated facts and receives the
// corrective contents send when a named id cannot be honoured; the fuzzy
// matcher is reachable only through snap.item_id == 0xFFFF.
void xrr_apply_container_delta(u8 action, u8 kind, u16 local_cont_id,
                               const XrrItemSnapshot& snap,
                               u16 taker_avatar_id = u16(-1),
                               u32 sender_conn = 0);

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

// Peer → host: CONTAINER_OPEN for a box/corpse (kind: 0 = box, 1 = corpse).
// The Npc-kind OPEN is sent by xrr_request_trader_stock (trade_sync).
void xrr_request_container_contents(u16 id, u8 kind = 0);

// Host → peer: serialize one container-like owner into chunked
// CONTAINER_SNAPSHOT messages. `flags` takes XRR_SNAP_SOLICITED /
// XRR_SNAP_CORRECTIVE; FINAL is stamped on the last chunk and the Box
// TREASURE bit is derived here (via the Lua xrr_is_treasure_box predicate) so
// every send path carries it, not just the solicited one.
// npc_full_list (Npc only): list m_all instead of m_ruck — the join sweep's
// scope, where the mirror spawns empty and must receive the equipped weapon +
// outfit too. Trade-stock sends stay ruck-only: slotted items are not stock,
// and listing the trader's equipped weapon would duplicate the one the
// mirror-weapon stream already owns. The reconcile is identical either way —
// the scope is a send-side choice, never a wire field.
void xrr_send_container_snapshot(HSteamNetConnection peer_conn, XrrSnapKind kind,
                                 u16 id, u8 flags = 0, bool npc_full_list = false);

// Host → all ready peers: broadcast one container's snapshot.
void xrr_broadcast_container_snapshot(u16 id, XrrSnapKind kind);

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
