#pragma once

// Possession primitives. An item in the shared world is one host-id entity from
// mint to genuine destruction; possession changes are parent transfers of that
// entity through the vanilla event pipeline, never destroy + re-mint.
// Host-only except xrr_move_item, the peer-side counterpart of xrr_transfer_item.

class CSE_Abstract;
class CInventoryItem;
struct XrrItemSnapshot;
struct PeerPlayerData;
struct PeerInventoryItem;
struct XrrReader;
struct XrrWriter;

// Transfer a live online item between parents through the vanilla events the
// script layer already uses — event table and the world-arm rules in
// docs/xrr_sync_reference.md, "Possession transfer events".
// `refresh` is mandatory out of an avatar and lands before the move is visible.
// Owns flCanSave: destination avatar → FALSE, anything else → TRUE.
// `fact_exclude_conn` excludes a sender that already predicted the move; 0
// broadcasts ITEM_MOVE to all, dest-self-rewritten per recipient so a gift
// confirms to its recipient.
bool xrr_transfer_item(u16 item_id, u16 new_parent, const Fvector* world_pos,
                       const XrrItemSnapshot* refresh,
                       u32 world_lvid = u32(-1), u16 world_gvid = u16(-1),
                       u32 fact_exclude_conn = 0);

// A peer takes item_id into its avatar — from the ground or out of a box /
// corpse. Fires xrr_on_peer_item_take (host Lua) BEFORE the transfer, while
// the item is still the host's, so bookkeeping keyed on the item runs and a
// handler may bake it; whatever the handlers changed goes out as ITEM_STATE
// ahead of the transfer's ITEM_MOVE and into the CSE + PeerDb row through
// the transfer's refresh. Every refusal check belongs to the caller.
bool xrr_peer_take_item(u16 item_id, u16 avatar_id, u32 fact_exclude_conn = 0);

// ── The peer-side move verb ──────────────────────────────────────────────────
// Peer-only, session-gated. Same event vocabulary as xrr_transfer_item and the
// same "parentage from the SERVER entity, never H_Parent()" rule; the refusals
// are peer-specific, hence a second function. Ids are HOST ids, resolved through
// the server entity because the non-alife NPC bolt has no registry row.
// XRR_ITEM_DEST_SELF → THIS peer's own actor: the host's gift rewrite, the only
// sanctioned move of the peer's own items (what `host_stated` relaxes), and the
// one arm leaving flCanSave TRUE. Anything but Applied changes NOTHING, save a
// Refused whose line says the detach already ran.
//
// Each end's state is the server entity's m_bOnline, never whether a CObject
// exists — docs/plans/xrr_peer_item_fact_authority.md §4.
enum class XrrMoveResult : u8
{
    Applied,
    NoOp,      // already true of the server entity
    InFlight,  // online, CObject still in the net queue — ask again next frame
    Refused,   // logged its own reason
};
XrrMoveResult xrr_move_item(u32 host_item_id, u32 dest_host_id,
                            const Fvector* world_pos,
                            u32 world_lvid = u32(-1), u16 world_gvid = u16(-1),
                            bool host_stated = false);

// True while xrr_move_item is detaching `local_id` from THIS peer's own actor
// (a host-stated move — the only kind allowed to). The drop bridge reads it to
// tell that detach apart from a ground drop; without it a gift-away is answered
// with a DROP intent and the host puts the item on the ground.
bool xrr_verb_is_moving_own_item(u16 local_id);

// True while xrr_move_item is dispatching its engine events (any arm). One rule
// for both reader classes — a verb-applied fact is the HOST's, not ours:
// the routing seams let it reach the LOCAL engine instead of re-routing it (the
// ground→owner arm calls SendPickUpEvent, so without this the echo of a routed
// pickup routes itself again, forever), and the inventory mutation seams stay
// silent so the peer does not report the host's own write back to it.
bool xrr_verb_applying();

// ── In-flight intent guard ───────────────────────────────────────────────────
// Peer-side. A routed intent (container TAKE / ground TAKE / trade BUY) marks
// its item id at send; any ITEM_MOVE / ITEM_REMOVE fact naming the id clears it,
// and a 5 s TTL covers a refused intent (a refusal is silent by design —
// contention gets no corrective). The routing seams drop a duplicate intent for
// an id in flight, and the Cond_Move UI veto greys the cell so the player cannot
// re-click an item whose answer has not landed.
void xrr_intent_mark_inflight(u16 item_id);
bool xrr_intent_inflight(u16 item_id);
void xrr_intent_clear_inflight(u16 item_id);
void xrr_intent_clear_all_inflight();

// Promotion: a pool-drawn peer-local item enters the shared world. `id` is
// lease-reserved in the host generator but names no entity — FreeID + re-reserve
// through the requested-id spawn, synchronously so nothing interleaves. An id in
// no lease record is still adopted while the generator says it is free, since
// the peer keys every later ITEM_INTENT by it. A TAKEN id is refused (nullptr)
// — never a fresh mint, which is unreachable for the peer and a second copy for
// everyone else. Both off-lease paths log loudly. parent_id 0xffff =
// free-standing. Snapshot is baked; the caller still runs xrr_defer_item_props.
CSE_Abstract* xrr_promote_leased_id(u16 id, const XrrItemSnapshot& snap,
                                    const Fvector& pos, u32 lvid, u16 gvid,
                                    u16 parent_id = u16(-1));

// Host, before any arm-2 promote (DROP / container PUT / trade SELL): the id
// already names a live entity of that section held by something other than the
// sender's avatar. The sender's copy is a phantom of an entity the host owns
// elsewhere — promoting would mint a second one. Retires the phantom on the
// sender and returns true; false when the id is genuinely unclaimed.
bool xrr_retire_phantom_intent(u16 item_id, pcstr section, u32 sender_conn, pcstr seam);

// Host, ITEM_INTENT ADD: an id the peer named with NO entity here is an item the
// peer made inside its own inventory (detach clone, craft, disassembly, unload
// spill, quest reward). Promote it parented to the avatar, the equip channel's
// only source. Refuses rather than mint a fresh id — the peer keys every later
// ITEM_INTENT by ITS id.
bool xrr_promote_peer_item_into_avatar(u64 netid, u16 avatar_id, u16 item_id,
                                       const XrrItemSnapshot& snap);

// ── Contention telemetry (count, never act) ──────────────────────────────────
// One line + a counter per id-addressed intent that arrives for an entity which
// has already moved. This must NOT grow into arbitration or a claim registry —
// the CSE parent IS the claim.
void xrr_note_possession_contended(const char* channel, u16 item_id, pcstr section,
                                   u16 want_parent, u16 have_parent);

// Log the counters, 0 included.
void xrr_dump_possession_telemetry(const char* tag);

// ── Avatar real inventory ────────────────────────────────────────────────────

// Host: record the peer's reported bootstrap frontier block for THIS session.
// Session-scoped on purpose — it can only be derived from a live peer, and a
// persisted copy is what let an inflated value ratchet the lease window shut
// across sessions.
void xrr_note_peer_frontier(u64 netid, u32 frontier_block);

// The frontier recorded for this peer (0 = none yet). Bounds both the gear
// serve's fresh mints and the LOAD_LEVEL lease so they come out of one window.
u32 xrr_peer_frontier_block(u64 netid);

// Host, at world-create send: serve each PeerDb entry its recorded id when that id
// is marked, free, or still held by this peer's avatar; otherwise re-key it onto
// a fresh mint. Returns the entries served; 0 means no bundle may be written.
u32 xrr_serve_peer_gear_ids(u64 netid, PeerPlayerData& pd);

// Host, at CLIENT_READY before the lease grant: mark any recorded gear id still
// unmarked, so the grant cannot mint it.
u32 xrr_reserve_recorded_gear_ids(u64 netid);

// Host, once the avatar is online: one flCanSave=FALSE entity per PeerDb entry, at
// its recorded id. An id the loaded world owns is skipped and kept in PeerDb.
u32 xrr_materialize_avatar_inventory(u64 netid, u16 avatar_id, PeerPlayerData& pd);

// Any session end (a peer never marks, so a no-op there): free the marks no
// PeerDb entry names. The rest outlive the session, so solo play before the
// next one cannot mint them.
void xrr_drop_all_gear_reservations();

// Session end: drop the deferred-work lists parked between ticks. They hold
// session ids against Device deadlines, so a survivor re-enters the next
// session already expired and pointed at a recycled id.
void xrr_possession_clear_pending();

// First at every alife load, any role: forget the gear marks, never free them —
// they belong to the replaced generator, and vfFreeID does not bounds-check in
// release.
void xrr_forget_gear_reservations();

// Right after an alife load, solo included (a sidecar's departed characters keep
// their ids through single-player play on purpose): re-take every PeerDb
// character's recorded gear ids, connected peers first then newest last_seen,
// until free ids fall under xrr_gear_reserve_floor().
void xrr_reserve_gear_ids_after_load();

// Host, peer disconnect: the same re-take for one peer, once its avatar is
// destroyed and its lease freed, while the nick still resolves.
void xrr_reserve_gear_ids_at_disconnect(u64 netid);

// The free-id floor of the after-load re-take: a lease per connectable peer
// (max_players), plus one of world growth.
u32 xrr_gear_reserve_floor();

// Host: queue the avatar's inventory materialisation. NOT done inline at
// CLIENT_READY: xrr_proxy_spawn's switch_online only QUEUES the avatar's client
// object, so net_Find is still null when handle_client_ready returns. Also arms
// the gear-in-flight window immediately, so the weapon-arm drain doesn't
// fallback-spawn while we wait.
void xrr_queue_avatar_materialize(u64 netid, u16 avatar_id);

// Host: true while an avatar's freshly materialized inventory is still coming
// online. Process_spawn queues the client objects, so they reach m_all a tick or
// more after the materialise returns, while the weapon-arm drain runs later in
// the SAME tick — without this window it sees an empty inventory and
// fallback-spawns a second active weapon on every join. Self-expiring.
bool xrr_avatar_gear_pending(u16 avatar_id);

// Host, ITEM_INTENT REMOVE: destroy the avatar-held copy of `item_id` IF it is
// still parented to `avatar_id`. A channel that already re-homed the entity
// leaves it parented elsewhere, so this is a no-op there — the reason byte is
// telemetry, the parent is the decision.
bool xrr_destroy_avatar_item(u16 avatar_id, u16 item_id, u8 reason);

// HOST: drop `item_id` from the owning peer's PeerDb record, addressed by the
// AVATAR that held it. The peer's own release hook cannot
// report a host-side destroy (Process_event_destroy clears ID_Parent before
// release runs, so its parent-chain walk early-returns), and a record that
// outlives the entity is persisted and re-materialised — the item comes back.
void xrr_forget_avatar_item_by_avatar(u16 avatar_id, u16 item_id);

// Mirrors Lua IsItem("multiuse", sec): an II_FOOD section with use_condition and
// max_uses > 1 — the sections vanilla measures in USES rather than instances
// (utils_item.get_amount mode 1), which is the unit party holding and consume
// have to speak.
bool xrr_section_is_multiuse(pcstr section);

// A mod's use-animation prop: FDDA spawns items_anm_dummy into the actor for one
// eat/drink animation and consumes it from the same script; the section declares
// itself with anim_item, so the rule is the class, not the name. Nothing outside
// that animation may hold one — a copy that outlives it is a phantom no
// animation will consume, and it has no cform, so the first AI that sees it
// kills the process in Feel::Vision::o_new. Vanilla means something narrower by
// the flag (defines.ltx:121); the bolt is where the two readings part company.
bool xrr_section_is_anim_prop(pcstr section);

// The player's bolt. Machine-local everywhere: each stalker mints its own in
// spawn_supplies, CSE_ALifeItemBolt::can_save returns false, and vanilla
// persists the actor's through m_data — so a peer's bolt id names an unrelated
// entity on the host. Both sections, because a new game hands the player either
// "bolt" or "bolt_bullet" and vanilla's own scripts test the pair together.
bool xrr_section_is_bolt(pcstr section);

// HOST: consume `want` units of `section` from the CONNECTED peers' avatars.
// Units are uses for a multiuse section, instances otherwise. Each removal is a
// host-authoritative ITEM_REMOVE(CONSUME) the owner obeys even for an item in
// its own hands. Returns the units actually taken, which can be less than
// `want`: a partially-used instance is never split, and an item the materialise
// skipped has no host entity to destroy. Both shortfalls are logged.
u16 xrr_consume_party_section(pcstr section, u16 want);

// Host: true when `item_id` names a live entity currently parented to
// `avatar_id`. The drop seam uses it to pick its arm. `section`, when given,
// additionally requires the held entity to BE that section: an id alone is only
// trustworthy while identity holds, and a diverged id would let one item's
// refresh snapshot be stamped onto an unrelated entity.
bool xrr_avatar_holds_item(u16 avatar_id, u16 item_id, pcstr section = nullptr);

// Host, ITEM_INTENT MUTATE: apply the peer's field diff to the avatar-held
// entity as well as PeerDb, so the host's copy — what a corpse search shows and
// what a host save serializes — tracks the peer's real item.
void xrr_mutate_avatar_item(u16 avatar_id, u16 item_id, u16 field_mask,
                            const PeerInventoryItem& diff);

// ── InvFieldMask wire codec ──────────────────────────────────────────────────
// ONE definition of the field order, shared by ITEM_INTENT MUTATE (peer → host)
// and ITEM_STATE (host → all) — the same operation in opposite directions.
// SE_DATA is the variable-length blob and is always LAST; GL_GRENADES is read
// after AMMO_TYPE despite its higher bit (no message combines GL + SE_DATA).
bool xrr_read_inv_fields(XrrReader& rd, u16 field_mask, PeerInventoryItem& out);
void xrr_write_inv_fields(XrrWriter& w, u16 field_mask, const XrrItemSnapshot& src);

// Merge the named fields of `diff` onto `snap` (the item's current state).
void xrr_merge_inv_fields(u16 field_mask, const PeerInventoryItem& diff,
                          XrrItemSnapshot& snap);

// The InvFieldMask of every wire field that differs between two snapshots of
// the same item. SLOT / PLACE are not snapshot fields; SE_DATA is compared only
// when both sides captured it.
u16 xrr_inv_fields_diff(const XrrItemSnapshot& before, const XrrItemSnapshot& after);

// State refresh: write `snap` to BOTH representations — the CSE (what a save
// serializes and what a later net_Spawn reads) and the live object.
void xrr_apply_item_refresh(CSE_Abstract* se, CInventoryItem* itm,
                            const XrrItemSnapshot& snap);

// Peer, ITEM_STATE apply: merge the host's field diff onto whatever local entity
// wears `item_id`. Item-class guard, and never the local actor's own items.
// Never re-parents: parentage is xrr_move_item's alone. Returns false when the
// fact was refused — the caller's diagnostic split.
bool xrr_apply_item_state(u16 item_id, u16 field_mask, const PeerInventoryItem& diff);

// Host, death settlement: an item was just rejected from `parent_id`. When the
// parent is a DEAD peer avatar the item may be corpse loot, which must erase its
// PeerDb entry so the peer's rejoin restore doesn't re-mint it (the corpse-dupe
// class). Deferred one frame: the same reject fires for the GE_DESTROY cascade
// that tears an avatar down at rejoin, and there the item does NOT survive and
// its record must be kept.
void xrr_note_avatar_item_reject(u16 item_id, u16 parent_id);
void xrr_tick_possession();
