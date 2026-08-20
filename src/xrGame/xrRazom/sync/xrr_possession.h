#pragma once

// Possession primitives.
//
// An item that exists in the shared world is one host-id entity from mint to
// genuine destruction; possession changes are parent transfers of that entity
// via the vanilla event pipeline, never destroy + re-mint.
//
// Everything here is HOST-ONLY (Track B Wave 2 Stage 0 —
// xrr_track_b_possession.md) with ONE exception: xrr_move_item, the peer-side
// counterpart of xrr_transfer_item, added by Wave 6 stage 0
// (xrr_wave6_reparent_verb.md §1).

class CSE_Abstract;
class CInventoryItem;
struct XrrItemSnapshot;
struct PeerPlayerData;
struct PeerInventoryItem;
struct XrrReader;
struct XrrWriter;

// Transfer a live online item between parents through the vanilla events the
// script layer already uses (§1.2):
//   ground → owner   Game().SendPickUpEvent            (GE_OWNERSHIP_TAKE)
//   owner  → owner   GE_TRADE_SELL + GE_TRADE_BUY      (transfer_item)
//   owner  → world   GE_OWNERSHIP_REJECT + GE_CHANGE_POS (drop_item_and_teleport)
//
// new_parent == 0xffff → world; world_pos is then mandatory, and world_lvid /
// world_gvid place the item in the alife graph (0xffffffff / 0xffff = keep
// whatever the engine's detach left there — see the CSE-placement note in the
// implementation; nothing else in single-player will ever correct it).
// `refresh` (mandatory on any transfer OUT of an avatar per §4.5) is applied
// to the CSE + live object BEFORE the move becomes visible.
// Owns the flCanSave discipline (§1.2/§4.6): destination avatar → FALSE, any
// other destination → TRUE; logs a pre-state mismatch (missed toggle
// elsewhere) and never returns with the flag off-policy.
// `fact_exclude_conn` controls who the ownership seam tells about an
// owner→owner transfer: 0 (the default) lets the seam broadcast ITEM_MOVE to
// EVERYONE — broadcast_item_move does the per-recipient dest-self rewrite
// itself since stage-6 commit 4a, which is how a gift confirms to its
// recipient — while a peer connection makes the seam broadcast to all except
// that peer (container / trade intents: the intent's sender predicted locally
// and is told nothing, exactly the ground-pickup model; this exclusion dies
// with the prediction, op by op, in commit 4b).
bool xrr_transfer_item(u16 item_id, u16 new_parent, const Fvector* world_pos,
                       const XrrItemSnapshot* refresh,
                       u32 world_lvid = u32(-1), u16 world_gvid = u16(-1),
                       u32 fact_exclude_conn = 0);

// ── The peer-side move verb (Wave 6 §1) ──────────────────────────────────────
//
// Peer-side counterpart of xrr_transfer_item. Session-gated, peer-only. Shares
// its event vocabulary (REJECT + CHANGE_POS to the world, SELL + BUY
// owner→owner, the CSE placement writes, "parentage from the SERVER entity,
// never H_Parent()") because the peer runs its own in-process xrServer, and
// NOTHING else: seven duties differ per machine, so this is a second function
// rather than a de-gated shared one.
//
// host_item_id and dest_host_id are HOST ids — which, since Wave 4, are this
// peer's ids too. Resolution is internal (xrr_server_entity → section
// cross-check); it goes through the SERVER entity rather than the alife
// registry because the engine's non-alife NPC bolt has no registry row.
// dest_host_id == 0xffff → the world, and world_pos is then mandatory;
// world_lvid / world_gvid place the item in the alife graph (0xffffffff / 0xffff
// = keep whatever the engine's detach left there).
// dest_host_id == XRR_ITEM_DEST_SELF (0xFFFE) → THIS peer's own actor: the
// host's per-recipient rewrite of a gift destination (stage 5b), the one
// sanctioned duty-7 exception. That arm sets flCanSave TRUE (own inventory is
// peer-authoritative) and lets OnItemTake report ITEM_INTENT ADD at the
// shared id.
//
// Returns false and changes NOTHING on failure, so every failure stays a
// measurable fallback rather than a silent divergence. Refusals it owns:
//   • the source is not a live, class-checked item, or its CSE and CObject
//     disagree on section (an unmapped id resolved to two different things)
//   • either end is not ONLINE locally — Process_event_ownership gates the
//     parent write behind is_object_valid_on_svclient for BOTH ids, and mirror
//     NPCs are unpinned and go offline by distance
//   • the destination would refuse the take (CanTakeItem, checked up-front —
//     the engine's own refusal arrives a frame later and is destructive on a
//     peer, so it cannot be handled after the fact)
//   • the item belongs to THIS peer's actor, or the destination resolves to it
//     (duty 7: is_player_dummy(0) is TRUE on a peer AND 0 is our own actor id)
//   • the item is a registry-owned mirror torch
//
// On success it also: exempts the move from s_pending_peer_destroys (duty 2 —
// without it the verb undoes itself one frame later), forces flCanSave = FALSE
// (duty 3; the host's policy is the INVERSE), drops any tracked-weapon binding
// on the moved entity (duty 4), queues the physics fixup on the world arm
// (duty 5). Duty 6 (the N→N mirror_map row) died with the map in Wave 4.
// `host_stated` = this call is APPLYING a fact the host sent (ITEM_MOVE /
// ITEM_SPAWN), not acting on a local decision. It relaxes exactly one refusal:
// an item held by THIS peer's own actor may leave it. The peer still may not
// move its own items on its own initiative — that is what duty 7 protects, and
// predicting a possession change locally is the defect this flag exists to
// avoid re-introducing (see the gift seam: the giver used to DESTROY its copy
// before the host had said anything, and the fact channel then had to skip it).
// Obeying the authority is not prediction; every other refusal still applies.
bool xrr_move_item(u32 host_item_id, u32 dest_host_id,
                   const Fvector* world_pos,
                   u32 world_lvid = u32(-1), u16 world_gvid = u16(-1),
                   bool host_stated = false);

// True while xrr_move_item is detaching `local_id` from THIS peer's own actor
// (a host-stated move — the only kind allowed to). The drop bridge reads it to
// tell that detach apart from a ground drop; without it the bridge answers a
// gift-away with PLAYER_ITEM_DROP and asks the host to put the item on the
// ground. Live only for the duration of one synchronous event dispatch.
bool xrr_verb_is_moving_own_item(u16 local_id);

// True while xrr_move_item is dispatching its engine events (any arm). Two
// reader classes, one rule — a verb-applied fact is the HOST's, not ours:
//   • the routing seams (TransferItem / TakeItem / SendPickUpEvent) let it
//     reach the LOCAL engine instead of re-routing it to the host — the verb's
//     ground→owner arm literally calls SendPickUpEvent, and without this flag
//     the echo of a routed pickup would route itself again, forever;
//   • the inventory mutation seams stay silent through it, so the peer does not
//     report the condition / slot the host just wrote back to the host that
//     wrote it (xrr_own_item_to_voice).
// Live only for one synchronous event dispatch.
bool xrr_verb_applying();

// ── In-flight intent guard (stage-6 commit 4b, §4.4) ─────────────────────────
// Peer-side. A routed intent (container TAKE / ground TAKE / trade BUY) marks
// its item id here at send; any ITEM_MOVE / ITEM_REMOVE fact naming the id
// clears it, and a 5 s TTL covers a refused intent (a refusal is silent by
// design — contention gets no corrective). Readers: the routing seams drop a
// duplicate intent for an id already in flight, and the Cond_Move UI veto
// (Lua, via XrrWorld) greys the cell so the player cannot re-click an item
// whose answer has not landed. This is NOT s_pending_release resurrected —
// commit 0 deleted that map writer-less; this one has exactly one writer role
// and dies if routing ever does.
void xrr_intent_mark_inflight(u16 item_id);
bool xrr_intent_inflight(u16 item_id);
void xrr_intent_clear_inflight(u16 item_id);
void xrr_intent_clear_all_inflight();

// Promotion (§1.4): a pool-drawn peer-local item enters the shared world.
// `id` is reserved in the host generator via some peer's lease but names no
// entity — FreeID + immediately re-reserve it through the requested-id spawn
// (synchronous on the host main tick; nothing can interleave), and consume it
// from the lease record. An id in NO lease record is still adopted as long as
// the generator says it is free (the peer already holds the item under that id
// and keys every later ITEM_INTENT by it, so identity is worth keeping); only a
// TAKEN id forces a fresh mint. Both off-lease paths log loudly.
// Spawns the item at `pos` under `parent_id` (0xffff = a free-standing world
// item, the drop case; a container / avatar id for the Stage 3 channels);
// snapshot baked; caller still runs xrr_defer_item_props for the post-online
// fields.
CSE_Abstract* xrr_promote_leased_id(u16 id, const XrrItemSnapshot& snap,
                                    const Fvector& pos, u32 lvid, u16 gvid,
                                    u16 parent_id = u16(-1));

// Host, ITEM_INTENT ADD: an id the peer named that has NO entity here is an item
// the peer created inside its own inventory (a `menu_scope` detach clones the
// weapon at a new id, crafting, disassembly, an unload spill, a quest reward).
// Promote it into a real entity parented to the avatar, so the avatar's real
// inventory — since Stage 5b the only source the equip channel arms from — stays
// complete. The Stage 5c creation seam broadcasts the resulting ITEM_SPAWN to
// every other peer; the owner is excluded there, not suppressed here.
// Refuses (and counts) rather than mint a fresh id: the peer keys every later
// ITEM_INTENT by ITS id, so an entity at a different one is unreachable.
// Callers check "the avatar already holds it" first — that is the common case.
// Writes the possession record itself: the spawn only QUEUES the client object,
// so xrr_record_avatar_item's held-guard would drop the entry for a tick.
bool xrr_promote_peer_item_into_avatar(u64 netid, u16 avatar_id, u16 item_id,
                                       const XrrItemSnapshot& snap,
                                       const PeerInventoryItem& item);

// ── Stage 6 carry-forward: contention telemetry (count, never act) ───────────
// Every id-addressed possession intent that arrives for an entity which has
// already moved emits one line here and bumps a counter. Stage 6's gate is
// meant to be driven by measured frequency rather than a synthetic
// double-intent, so this must NOT grow into arbitration or a claim registry —
// the CSE parent IS the claim.
void xrr_note_possession_contended(const char* channel, u16 item_id, pcstr section,
                                   u16 want_parent, u16 have_parent);

// Log the counters (0 included — "reported even if zero" is a gate item).
void xrr_dump_possession_telemetry(const char* tag);

// ── Stage 1: avatar real inventory + join-gear direction flip (§4.4) ─────────

// Host: record the peer's reported bootstrap frontier block for THIS session.
// Session-scoped on purpose — it can only be derived from a live peer, and a
// persisted copy is what let an inflated value (a pre-fix peer counted its
// adopted gear as its own allocation) ratchet the lease window shut across
// sessions. Read back by the gear mint, which runs before this join's lease.
void xrr_note_peer_frontier(u64 netid, u32 frontier_block);

// The frontier recorded for this peer (0 = none yet). Bounds both the gear mint
// and the LOAD_LEVEL lease so they come out of one window.
u32 xrr_peer_frontier_block(u64 netid);

// Host, at LOAD_LEVEL send time: re-key `pd.inventory` onto freshly minted
// shared ids and hold them as bare generator reservations until the peer's
// avatar exists. Bounded above the peer's reported bootstrap frontier so the
// peer's adopt probe succeeds even before its dead-statics reconcile runs.
// Supersedes (and frees) any un-materialized reservations from a previous
// LOAD_LEVEL to the same peer. Returns the number of entries re-keyed.
u32 xrr_mint_peer_gear_ids(u64 netid, PeerPlayerData& pd);

// Host, at CLIENT_READY and BEFORE the lease grant: re-reserve the ids the live
// possession record holds for this peer's gear. Needed on a cross-level
// transition, where nothing was minted this join (the peer kept its inventory
// AND its ids) but the host's generator was rebuilt by its own level load and
// no longer holds them. Without this the lease grant that follows mints those
// very ids into the peer's pool — the peer drops them (it still holds the
// items) and the host then finds them taken when it materialises, losing
// identity on both sides. No-op when this join already minted a bundle.
u32 xrr_reserve_recorded_gear_ids(u64 netid);

// Host, at CLIENT_READY once the avatar is online: give the avatar its real
// inventory — one entity per PeerDb entry, spawned INTO the avatar at the id
// PeerDb records, flCanSave=FALSE by construction (§4.6).
// Two id provenances, both handled here:
//   • reservation from xrr_mint_peer_gear_ids  → FreeID + requested re-reserve
//     (the promotion dance; synchronous, nothing can interleave)
//   • no reservation (cross-level transition — the peer kept its inventory and
//     its ids, so nothing may be re-minted) → the recorded id is probed for
//     freedom and requested as-is; a taken id falls back to a fresh mint + a
//     loud log (identity lost for that item, telemetry).
// Returns the number of entities created.
u32 xrr_materialize_avatar_inventory(u64 netid, u16 avatar_id, PeerPlayerData& pd);

// Host: release any gear reservations this peer never materialized (disconnect
// before CLIENT_READY, session end). Safe to call for an unknown netid.
void xrr_drop_gear_reservations(u64 netid);
void xrr_drop_all_gear_reservations();

// Session end: drop the deferred-work lists parked between ticks. They hold
// session ids against Device deadlines, so a survivor re-enters the next
// session already expired and pointed at a recycled id.
void xrr_possession_clear_pending();

// Host: forget the generator RESERVATIONS without freeing them — the generator
// was just rebuilt from a save, so they no longer exist in it. Freeing them
// anyway pushes unallocated ids into the block free lists, and vfFreeID's
// bounds VERIFY compiles out in release: past tBlockSize the write runs off the
// end of the block's id array and corrupts the heap. Exactly the hazard
// host_reserve_lease_records_after_load() avoids on the Wave 1 lease side, from
// the same seam (xrr_on_alife_load) — that one folds this forget-without-freeing
// and the re-take below (xrr_reserve_gear_ids_at_alife_load) into one pass over
// the lease records.
// The id↔item records are KEPT: they are what the transition-continuity rule
// re-reserves from on the next CLIENT_READY.
void xrr_forget_gear_reservations();

// Host: re-take every recorded gear id at the alife-load seam — the instant the
// rebuilt generator exists and before anything else can mint from it. This is
// where the transition-continuity rule is actually enforced;
// xrr_reserve_recorded_gear_ids at CLIENT_READY is only a second chance and
// no-ops after this. Measured: 0 of 5278 ids taken here vs 69 taken by
// CLIENT_READY, i.e. the whole avoidable class of identity loss.
void xrr_reserve_gear_ids_at_alife_load();

// Host: queue the avatar's inventory materialisation. NOT done inline at
// CLIENT_READY: spawn_peer_proxy's switch_online only QUEUES the avatar's
// client object on the game-event queue, so net_Find is still null when
// handle_client_ready returns. The drain (xrr_tick_possession) waits for the
// live object, then calls xrr_materialize_avatar_inventory. Also arms the
// gear-in-flight window immediately, so the weapon-arm drain doesn't
// fallback-spawn while we wait.
void xrr_queue_avatar_materialize(u64 netid, u16 avatar_id);

// Host: true while an avatar's freshly materialized inventory is still coming
// online. Process_spawn queues the client objects as game events, so they reach
// the avatar's m_all a tick or more after xrr_materialize_avatar_inventory
// returns — and the weapon-arm drain runs LATER IN THE SAME TICK as the
// CLIENT_READY that materialized them. Without this window the drain would see
// an empty inventory and fallback-spawn a second copy of the active weapon on
// every single join. Mirrors the existing npc_inventory_pending gate the drain
// uses for snapshot-fed NPC mirrors. Self-expiring.
bool xrr_avatar_gear_pending(u16 avatar_id);

// Host, ITEM_INTENT REMOVE: destroy the avatar-held copy of `item_id` IF it is
// still parented to `avatar_id`. A channel that already re-homed the entity
// (Stage 2-4 transfers) leaves it parented elsewhere, so this is a no-op there
// — the reason byte is telemetry, the parent is the decision. Returns true when
// an entity was destroyed.
bool xrr_destroy_avatar_item(u16 avatar_id, u16 item_id, u8 reason);

// HOST: drop `item_id` from the owning peer's possession record AND PeerDb,
// addressed by the AVATAR that held it. Needed wherever the host destroys an
// avatar-held item itself: the peer's own release hook cannot report it
// (Process_event_destroy clears ID_Parent before CALifeSimulatorBase::release
// runs, so the hook's parent-chain walk early-returns), and a record that
// outlives the entity is persisted to the sidecar and re-materialised on the
// next load — the item comes back.
void xrr_forget_avatar_item_by_avatar(u16 avatar_id, u16 item_id);

// Mirrors Lua IsItem("multiuse", sec): an II_FOOD section with use_condition and
// max_uses > 1 — exactly the sections vanilla measures in USES rather than
// instances (utils_item.get_amount mode 1), which is the unit every party
// holding count and consume has to speak.
bool xrr_section_is_multiuse(pcstr section);

// A mod's use-animation prop: FDDA spawns items_anm_dummy into the actor for the
// length of one eat/drink animation and consumes it from the same script. The
// section declares itself with anim_item, so the rule is the class, not the name.
//
// Nothing outside that animation may hold one. The prop's only lifecycle is the
// script that made it, so a copy that outlives the animation — recorded in the
// possession map or the sidecar, then re-materialised on the next join — is a
// phantom no animation will ever consume. It also has no cform, so once one
// reaches the world the first AI that sees it kills the process in
// Feel::Vision::o_new, which is unguarded for a null CFORM().
//
// The flag is vanilla's, though, and it means something narrower there — "an
// NPC's prop, keep it off corpses" (defines.ltx:121). The bolt is the one
// section where the two readings part company; see the definition.
bool xrr_section_is_anim_prop(pcstr section);

// The player's bolt. Machine-local on every machine: each stalker mints its own
// in CInventoryOwner::spawn_supplies, the engine refuses to serialize one at all
// (CSE_ALifeItemBolt::can_save returns false), and vanilla persists the actor's
// through m_data rather than alife. So a peer's bolt id names an unrelated
// entity on the host and can only collide if pushed into the avatar, which mints
// its own cosmetic copy instead (xrr_mirror_weapon). Both sections: the engine
// hardcodes "bolt", but a new game hands the player either that or
// "bolt_bullet", and vanilla's own scripts test the pair together (itms_manager,
// ui_mm_faction_select, the azazel / warfare loadouts).
bool xrr_section_is_bolt(pcstr section);

// HOST, Wave 6 stage 8b: consume `want` units of `section` from the CONNECTED
// peers' avatars. Units are uses for a multiuse section, instances otherwise.
// Each removal is a host-authoritative ITEM_REMOVE(CONSUME) the owner obeys even
// for an item in its own hands (see xrr_arm_quest_consume_window). Returns the
// units actually taken, which
// can be less than `want`: a partially-used instance is never split, and an item
// the materialise skipped has no host entity to destroy. Both shortfalls are
// logged, never silent.
u16 xrr_consume_party_section(pcstr section, u16 want);

// Host, ITEM_INTENT ADD / REMOVE: keep the live possession record in step with
// what the avatar actually holds.
//
// The record — NOT PeerDb — is what re-materialises the avatar across a level
// transition (PeerDb's keys get rewritten by the peer's own post-restore
// PLAYER_INVENTORY, which is why Stage 1 made the record the id authority). So
// an item that entered the avatar through a Stage-2 pickup transfer has to be
// written here, or it dies with the old avatar and the equip channel
// fallback-spawns a duplicate. `xrr_record_avatar_item` records only what the
// avatar physically holds, so container/trade/gift ADDs — which still create no
// entity until Stage 3 — are correctly ignored.
void xrr_record_avatar_item(u64 netid, u16 avatar_id, u16 item_id,
                            const PeerInventoryItem& item);
void xrr_forget_avatar_item(u64 netid, u16 item_id);

// Host: true when `item_id` names a live entity currently parented to
// `avatar_id`. The drop seam (Stage 2) uses it to pick its arm — an item the
// avatar holds is transferred out, anything else is a peer-local id that has to
// be promoted into an entity first. `section`, when given, additionally requires
// the held entity to BE that section: an id alone is only trustworthy while
// identity holds, and a diverged id would otherwise let one item's refresh
// snapshot be stamped onto an unrelated entity (the pickup seam cross-checks the
// section for the same reason).
bool xrr_avatar_holds_item(u16 avatar_id, u16 item_id, pcstr section = nullptr);

// Host, ITEM_INTENT MUTATE (§4.5 first half): apply the peer's field diff to the
// avatar-held entity as well as PeerDb, so the host's copy — what a corpse
// search shows and what a host save serializes — tracks the peer's real item.
// No-op when the id names nothing parented to `avatar_id`.
void xrr_mutate_avatar_item(u16 avatar_id, u16 item_id, u16 field_mask,
                            const PeerInventoryItem& diff);

// ── InvFieldMask wire codec (Wave 6 stage 5c) ───────────────────────────────
// ONE definition of the field order, shared by the two messages that carry an
// InvFieldMask payload: ITEM_INTENT MUTATE (peer → host) and ITEM_STATE
// (host → all). §2.2 calls them the same operation in opposite directions, so
// they must not have two hand-kept copies of the ascending-bit order.
// SE_DATA is the variable-length blob and is always LAST; GL_GRENADES is read
// after AMMO_TYPE despite its higher bit (no message combines GL + SE_DATA).
bool xrr_read_inv_fields(XrrReader& rd, u16 field_mask, PeerInventoryItem& out);
void xrr_write_inv_fields(XrrWriter& w, u16 field_mask, const XrrItemSnapshot& src);

// Merge the named fields of `diff` onto `snap` (the item's current state).
void xrr_merge_inv_fields(u16 field_mask, const PeerInventoryItem& diff,
                          XrrItemSnapshot& snap);

// §4.5 state refresh: write `snap` to BOTH representations — the CSE (what a
// save serializes and what a later net_Spawn reads) and the live object.
void xrr_apply_item_refresh(CSE_Abstract* se, CInventoryItem* itm,
                            const XrrItemSnapshot& snap);

// Peer, ITEM_STATE apply: merge the host's field diff onto whatever local
// entity wears `item_id`. Item-class guard + duty 7 (never the local actor's
// own items — the peer owns its own inventory and reports it via ITEM_INTENT).
// Never re-parents: parentage is xrr_move_item's alone.
// Returns false when the fact was refused (no entity, wrong class, our own
// item, or an empty mask) — the caller's diagnostic split.
bool xrr_apply_item_state(u16 item_id, u16 field_mask, const PeerInventoryItem& diff);

// Host, §4.1 death settlement: an item was just rejected from `parent_id`.
// When the parent is a DEAD peer avatar the item may be corpse loot, which must
// erase its PeerDb entry so the peer's rejoin restore doesn't re-mint it (the
// corpse-dupe class). The decision is deferred one frame: the same reject fires
// for the GE_DESTROY cascade that tears an avatar down at rejoin, and there the
// item does NOT survive and its record must be kept. Called from
// xrr_on_world_item_reject; drained by xrr_tick_possession.
void xrr_note_avatar_item_reject(u16 item_id, u16 parent_id);
void xrr_tick_possession();
