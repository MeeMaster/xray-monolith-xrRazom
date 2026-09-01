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
// Peer only (5d): sends the PUT intent up to the host when the destination is
// a container. The TAKE direction never reaches this seam any more — 4b routes
// it in xrr_route_transfer_item BEFORE the local engine events run. On the
// host it is a no-op — the ownership seam states the host's own container
// moves as ITEM_MOVE.
void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id);

// Deferred UI refresh — schedule a RefreshContainerUI call for box_id
// after a few frames (gives the engine time to process spawn/destroy events).
// delay_ms overrides the 400 ms default when the content change itself is
// deferred — the disassembly parts spawn on vanilla's 0–3 s timer, so their
// refresh must land after it (single pending slot: the latest schedule wins).
void xrr_schedule_container_refresh(u16 box_id, u32 delay_ms = 400);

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
// or two). Anything that can queue across a load or the join window needs far
// more — the drain only runs once the game is live, and a join frame can stall
// for seconds (world-create injection and reconcile_set both pass 120 s). An
// expired entry is dropped with a Msg; it costs the client-only fields
// (CEatableItem uses, the live GL round).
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
// through the pending queue (2/frame throttle + the SETTLE window
// the weapon arm waits on, the old ALIFE_NPC_INVENTORY behavior). Both halves
// are load-bearing — see docs/plans/xrr_wave6_reparent_verb.md §7.16 for the
// regressions each one closes.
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

// ── Routing (stage-6 commit 4b, §4) ─────────────────────────────────────────
// Why an id-resolve failed — the §4.4a split. Contention (the id exists but
// has moved: another intent won) gets NO corrective, only the telemetry
// counter; the winner's fact already reached the loser. Everything else means
// the sender's view diverged from the host's, which a reliable ordered fact
// stream should make impossible — that is the detector class: corrective +
// loud log.
enum class XrrItemResolve : u8
{
    Resolved,
    NoEntity,    // the id names nothing here (divergence)
    Collision,   // the id is a different section here (divergence)
    Contended,   // right item, wrong place — someone else's intent moved it
    Dead,        // resolves but the client object is dying (divergence-ish)
};

// The peer-side routing predicate + send, called from the engine seams
// (CScriptGameObject::TransferItem / TakeItem). Returns true when the action
// was CONSUMED — an intent was sent (or deliberately swallowed: duplicate
// click on an in-flight id, dying item) and the engine must NOT run its local
// events; the answer arrives on the fact channel (ITEM_MOVE dest-self).
// Returns false when the action is local: host machine, no session, the verb
// applying a fact, PUT/SELL/DROP directions (own-inventory authority), arena
// gear boxes, NPC↔NPC script transfers.
bool xrr_route_transfer_item(u16 from_id, u16 to_id, u16 item_id);

// The ground twin, called from game_cl_GameState::SendPickUpEvent. True =
// consumed (TAKE_GROUND intent sent, or swallowed: in-flight duplicate, dying
// object) — the local GE_OWNERSHIP_TAKE must not fire; the vanilla
// feel_touch_deny at the call site covers the RTT, exactly the vanilla-MP
// model. False = local pickup (host, no session, the verb's ground→owner arm,
// a non-actor taker, or a peer-local item class: the actor's own system PDA,
// a registry-owned mirror torch).
bool xrr_route_ground_pickup(u16 who_id, u16 what_id);

// Flush of the frame-coalesced TAKE intents (§4.3: a take-all sends ONE
// message per container, id + section per item — not one full snapshot per
// item). Called every frame from XrrNetManager::update.
void xrr_tick_intent_takes();

// HOST: apply a batched TAKE intent. Every resolved id is transferred into the
// taker's avatar — the ownership seam states ITEM_MOVE to EVERYONE, dest-self
// for the taker (its only confirmation: under routing the sender predicted
// NOTHING). A resolve failure REFUSES (the old degrade destroyed the entity to
// match a local take that no longer happens); contention is counted, and
// divergent ids earn one corrective snapshot per batch.
void xrr_apply_container_take(u8 kind, u16 local_cont_id,
                              const xr_vector<std::pair<u16, xr_string>>& items,
                              u16 taker_avatar_id, u32 sender_conn);

// Single-item container PUT intent — called from the ITEM_INTENT reader.
// kind: 0=inventory box, 1=corpse.
//
// HOST ONLY (5d): applies the sender's intent to the shared entity and lets
// the fact channel tell everyone else — the ownership seam states ITEM_MOVE
// (excluding the sender, who moved its own item locally first: PUT stays
// report-style under routing, §4.3), the creation seam states the fallback's
// ITEM_SPAWN.
//
// `taker_avatar_id` is the avatar of the peer whose intent this is: the PUT
// transfers the item out of it — the same one entity, never destroy + re-mint.
void xrr_apply_container_put(u8 kind, u16 local_cont_id,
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

// Host: resolve the weapon by id and run the untouched vanilla detach via Lua
// (_G.xrr_host_on_container_detach → utils_item.detach_addon). The result is
// told as facts (ITEM_STATE for an in-place detach, creation seam for the
// addon / swap clone). The peer mutates nothing locally (5c), so a resolve
// failure follows the §4.4a split: contention → nothing (the mover's fact
// converges the peer), divergence → corrective snapshot + loud log.
void xrr_host_container_detach_addon(lua_State* L, HSteamNetConnection sender,
                                     u8 kind, u16 cont_id,
                                     u8 typ, const XrrItemSnapshot& snap);

// ── Container weapon unload (CONTAINER_DELTA action 3) ──────────────────────
// A peer unloading a weapon inside a box/corpse spawns the ammo locally only
// (CWeapon::SpawnAmmo is a local-server spawn) — the host never hears about it,
// so the weapon stays loaded host-side: ammo dupe.

// Peer → host: forward the unload intent (weapon travels as a snapshot). The
// peer mutates NOTHING locally (4b removed the optimistic magazine clear) —
// the host's authoritative unload puts the ammo in the container and the
// result arrives as ITEM_STATE for the weapon + the ammo's creation facts.
void xrr_send_container_unload(u16 cont_local_id, u16 wpn_local_id);

// Host: resolve the weapon by id and unload it with ammo spawn; the result is
// told as facts (xrr_on_weapon_magazine_unloaded). A resolve failure follows
// the §4.4a split: contention → nothing, divergence → corrective + loud.
void xrr_host_container_unload(HSteamNetConnection sender, u8 kind, u16 cont_id,
                               const XrrItemSnapshot& snap);

// ── Container-item disassembly (ITEM_INTENT op DISASSEMBLE — 4c, §5/B) ──────
// A peer cannot disassemble a container item locally: the parts spawns need the
// alife the client gate blocks, and loot is the host's to manage. (The parts
// TABLE is not a reason — a peer holds the host's copy of it, see
// docs/plans/xrr_parts_ownership.md.) The peer's local half is only what it
// owns: tool validation + the Alt-warning gate + tool wear + statistic +
// animation.

// Peer → host: forward the intent. tool_section rides so the host can resolve
// the tool inside the sender's avatar (its degrade of that copy is collateral
// — the peer's own wear report re-syncs it). Marks the item in-flight; its
// ITEM_REMOVE (the disassembly destroys it) clears the guard.
void xrr_send_container_disassemble(u16 cont_local_id, u16 item_local_id,
                                    pcstr tool_section);

// Host: resolve the item by id (§4.4a split on failure) and run the vanilla
// per-class disassembly via Lua (_G.xrr_host_on_container_disassemble — which
// bypasses func_disassembly's Alt-gate and suppresses the host-side news / fx
// / statistic for the remote run). Parts parent to the CONTAINER (vanilla
// gives them to the item's parent) and ride the creation facts; the item's
// release rides the destroy hook's ITEM_REMOVE.
void xrr_host_container_disassemble(lua_State* L, HSteamNetConnection sender,
                                    u8 kind, u16 cont_id, u16 item_id,
                                    pcstr section, pcstr tool_section,
                                    u16 avatar_id);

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

// ── Deferred runtime-NPC inventory broadcast (host-side) ────────────────────
// EmitJoinSync phase 2 covers only NPCs online at join; a stalker mirrored at
// runtime got no inventory snapshot while alive — its mirror lived on the
// weapon-mint fallback and showed no loot until the corpse snapshot. Queue on
// the NPC's net_Spawn (its item children are not online inside net_Spawn) and
// broadcast the same kind=Npc full-list snapshot the join sweep sends, once
// the items materialize into the inventory or a short deadline passes.
void xrr_schedule_npc_snapshot(u16 npc_id);
void xrr_tick_deferred_npc_snapshots();

// ── Synced-container tracking (peer-side) ───────────────────────────────────

void xrr_mark_container_synced(u16 box_id);
bool xrr_is_container_synced(u16 box_id);
void xrr_clear_synced_containers();
