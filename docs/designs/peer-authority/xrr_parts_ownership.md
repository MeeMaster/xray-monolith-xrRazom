# Per-item parts state: evaluation follows ownership

Design doc. Status: **implemented**; the kept-item delivery fix (§3, change 1,
second correction) is not yet verified in-game. Companion impl prompt:
`.tasks/impl_parts_ownership.md`.

Trigger: GAMMA peers CTD on hovering a weapon in a corpse (Weapon Parts
Overhaul). Investigation showed the crash is ours, and one instance of a
three-defect cluster around `item_parts` per-part condition tables.

Related docs: `docs/designs/world/xrr_se_object_mutation.md` (the D3 runtime voice this
design extends), `docs/designs/ids/xrr_wave5_creature_adoption.md` §5.3 (the accepted
divergence this design closes), `docs/designs/peer-authority/xrr_wave6_reparent_verb.md` §7.20
(the disassembly forward that stays).

## 1. The defect cluster

Vanilla `item_parts.evaluate_parts` mints a per-item parts table
(`se_object[id].parts` via `se_save_var`) lazily — whoever *looks* at an item
first rolls the dice. It also **re-rolls** on every look when the item's
condition drifted ≥ `diff_con` from the stored anchor, redistributing the delta
randomly. Both writes bypass `set_parts_con`.

`xrr_patch_client.script` (peer) suppresses `evaluate_parts` for any item that
is not actor-parented AND for any item that already has a table. Consequences:

- **D-CTD:** a peer hovering a host-owned container weapon gets
  `get_parts_con == nil`; ~30 GAMMA mods index that result unguarded
  (exemplar: `zzzz_arti_jamming_repairs`' `ui_item.build_desc_header`
  override → `pairs(nil)` → CTD). "Fine if the host touched it first" because
  a host hover mints the table and the container snapshot carries the blob.
- **D1 double-mint:** host and peer could each mint independently for the same
  item (if the peer were allowed to mint) — two different tables.
- **D2 host re-roll drift:** host re-rolls never reach peers — `evaluate_parts`
  writes bypass the hooked `set_parts_con`, and no channel carried them.
- **D3 frozen peer tables:** a peer's own gear never re-rolls (table exists →
  skip), so its outfit's parts stay at mint values while the outfit wears.
  (Weapons are exempt in GAMMA: WPO never drift-re-rolls weapons — part damage
  goes through `arti_jamming` → `set_parts_con`, which syncs.)

A peer-side "mint locally if the table is missing" one-liner fixes only D-CTD
and is a band-aid: it makes the peer improvise state the host owns. Rejected.

## 2. The model

**Evaluation follows ownership. `se_save_var` is the single runtime seam.**

- Whoever owns an item evaluates (mints AND re-rolls) its parts; everyone else
  receives. Host owns world/container/NPC items; each machine owns its own
  actor's inventory.
- The owner's table travels on the channels that already exist:
  - creation/join: the se blob riding `XrrItemSnapshot` (container snapshots,
    world items, PLAYER_INVENTORY, PeerDb, world seed);
  - runtime: `ITEM_STATE` with `INV_F_SE_DATA` (host→peers) and the inventory
    MUTATE with `INV_F_SE_DATA` (peer→host) — both proven (wave 5 gate).
- The host mints a parts-bearing item's table when a peer **looks** at it (the
  solicited snapshot, §3 change 1), and that snapshot delivers the table for
  every item it names — spawned or already held.
- The D3 `se_save_var` wrap stops being host-only and becomes the one trigger
  for *all* roles; C++ classifies each write into the channel that owns the
  entity class. This honors `owned_by_another_channel`: items ride item
  channels, world fixtures ride the seed channel. No new wire, no proto bump.

### Channel routing (from the `se_save_var` wrap)

| Writer's role | Entity at id | Route |
| --- | --- | --- |
| any | apply of REMOTE se data in progress | dropped (echo suppression) |
| host | `CSE_ALifeItem`, actor- or box/corpse-held | `xrr_enqueue_parts_resync` → `ITEM_STATE(SE_DATA)` broadcast |
| host | `CSE_ALifeItem`, live-NPC-held or world-parented | enqueued, dropped by drain (NPC stock converges via restock/snapshots; ground items via world-items) |
| host | parentless fixture, `is_se_mutation_eligible` | `s_se_dirty` → D3 `XRR_SEED_SE_MUTATE` (unchanged) |
| peer | `CSE_ALifeItem`, actor-held | `xrr_enqueue_parts_resync` → MUTATE(SE_DATA) |
| peer | anything else | enqueued, dropped by drain (peers don't voice host state) |

## 3. Changes

1. **Mint-on-look** — `xrr_mint_parts_on_look` (`xrr_item_se_data.cpp`), called
   from the host's SOLICITED container / trade snapshot
   (`xrr_send_container_snapshot`, `XRR_SNAP_SOLICITED`) — the peer's look,
   served on its behalf. If a session is active, `xrr_se_data_ready()`, the id
   resolves to a live `CInventoryItem` not held by a peer avatar, and
   `se_object[id]` has no `"parts"` key, it calls the Lua helper
   `xrr_evaluate_parts_for_capture(id)` → `item_parts.evaluate_parts(obj)`,
   which self-gates on `con_parts_list`. The parts-key check keeps it read-only
   for already-minted items — re-rolls are the owner's UI seam.

   > **Correction (supersedes "mint at capture").** This was first built inside
   > `xrr_capture_item_se_blob`, so every capture minted. Two defects followed,
   > both measured on the GAMMA pair:
   > 1. Capture also serves world fixtures (seed walk, se-mutation flush), and
   >    `evaluate_parts` reads `obj:condition()` *before* it checks
   >    `con_parts_list` — a non-item raises `GetCondition` (~85 error blocks a
   >    session). Fixed by the `CInventoryItem` guard, which the look seam keeps.
   > 2. The unsolicited loot broadcast fires ~185 ms after `xrr_on_host_npc_die`,
   >    while `death_manager` is still writing the loot's condition. WPO's
   >    `weapon_eval_parts` rolls from the live condition and short-circuits every
   >    part to 90-99 above 0.9, and its `evaluate_parts` early-returns for any
   >    weapon that already has data — so the pristine roll is **permanent**.
   >    Freshly killed stalkers dropped undamaged weapons.
   >
   > The rule that survives both: **evaluate only when someone looks.** That is
   > vanilla's own lazy semantics, and the look is the only moment the item's
   > condition is guaranteed settled. A capture is world state going out, not a
   > look.
   >
   > Known residual: an unsolicited content push into a container a peer already
   > has open carries no table for a newly arrived item. Narrow (host edits a
   > container the peer is watching), and deliberately not minted — that is the
   > same broadcast path defect 2 came from.

   > **Correction (delivery).** Minting was right; delivery was not. The live
   > `xrr_reconcile_set` applied a snapshot's `se_data_blob` only to items it
   > *spawned*: an item the peer already held (join sweep, spawn facts) was
   > matched and refreshed by `XrrItemSnapshot::apply_to`, which carries no
   > se_object state, so the minted table was dropped. The offline reconcile and
   > possession always applied it. Corpses only looked fixed because the mint's
   > own `se_save_var` re-broadcast the table as `ITEM_STATE(SE_DATA)` through
   > the drain's container-held arm; a live trader's stock is outside that arm,
   > so a GAMMA peer CTD'd hovering Black Market weapons on a trader the host
   > never touched (`kept=457 spawned=0`, then `spairs(nil)` in WPO's
   > `build_desc_header`).
   >
   > Fix: both kept arms of `xrr_reconcile_set` (id match and section fallback)
   > apply the blob to every matched item, before the pending / slotted /
   > `apply_to` branching. The snapshot is now the delivery channel for every
   > container kind. This is a general gap, not a parts one: m_data riders ride
   > the same blob and were dropped the same way.
2. **Echo suppression** — a module flag in `xrr_item_se_data.cpp` set around
   the `se_save_var` pcall loop of `xrr_read_item_se_data`, queried by the
   classifier. Applying remote state must not re-voice it. Kills every echo
   class at one point: join restore, ITEM_STATE apply, MUTATE apply, snapshot
   blob apply, seed apply.
3. **Classifier** — `xrr_mark_se_object_dirty` (`xrr_world_seed.cpp:160`)
   implements the routing table above. Items → `xrr_enqueue_parts_resync`
   (both roles); parentless eligible fixtures → `s_se_dirty` (host, as today).
4. **Wrap goes both-role** — `xrr_patch_se_store.script`: gate becomes
   `XrrIsHosted() or XrrIsConnected()`.
5. **Drain widening** — `xrr_tick_pending_parts_resync`
   (`xrr_net_manager_send.cpp:1781`): host arm broadcasts for
   `xrr_actor_owned_item(id) || xrr_host_container_held_item(id)` (the exact
   widening the ADDON seams already use, :1652); peer arm unchanged
   (actor-owned → MUTATE).
6. **Redundant seam deleted** — `set_parts_con` routes through `se_save_var`,
   so the wrap in `xrr_patch_workshop.script:60` and the
   `XrrPlayers():ResyncItemParts` binding are deleted. One seam, not two.
7. **Ownership gate on the peer** — `xrr_patch_client.script:426`: evaluate
   runs vanilla only for actor-parented items; otherwise no-op. The
   "skip when table exists" arm dies (that suppression compensated for the
   missing resync; D3-fix makes peer re-rolls correct and synced). The
   `_old_*` captures at :17-19 move inside `apply()` — Momopate's Anti
   Savecum / Loot Stabilizer *replace* `item_parts.evaluate_parts` at file
   scope, so a file-scope capture wraps whichever version loaded first.

The container **disassembly/detach/unload forwards stay** — their reason was
never only the nil table; part spawning needs host alife authority.

## 4. Accepted behaviours / non-goals

- **ITEM_STATE refusals for un-materialized contents.** Host minting on its own
  hover of a corpse no peer has opened broadcasts a state fact peers refuse
  (named `[diag] ItemState … refused` line). Bounded: one mint per item ever.
- **One ITEM_STATE per mint** ~100 ms after a box/corpse snapshot (mint fires
  inside the snapshot capture → wrap → enqueue). The requester already has the
  table from the snapshot; this reaches the other peers holding the contents.
  Live-NPC stock gets none (next bullet). One per item, accepted.
- **ITEM_STATE se apply is additive** (`apply_se_data_to_cse` →
  `xrr_read_item_se_data`), not replace: a host-side key *deletion* does not
  propagate on this channel. Parts are never deleted while an item lives
  (disassembly destroys the item). The replace-semantics channels (peer→host
  MUTATE, D3 queue) keep their semantics.
- **Live-NPC (trader) stock re-rolls don't propagate** (drain drops live-NPC
  parents, same exclusion as the ADDON widening). Every trade open past the
  5 s stock TTL re-solicits, which mints and ships the tables, so this is not
  a CTD path; runtime drift on unsold stock is cosmetic and converges on the
  next open. Revisit only if players notice.
- **No peer-side fallback mint.** A host-owned item without a table stays a
  delivery bug to fix at the channel, not a nil for the peer to fill.
- **Host MCM is authoritative for WPO rolls** (`newdropschance` etc.) — rolls
  happen host-side for host items; MCM sync stays the deferred general seam.
- Solo: wrap gate keeps solo at two predicate calls per `se_save_var`.

## 5. Gates (2-machine, per role pair; vanilla + GAMMA)

1. **The CTD, cold:** GAMMA peer hovers a weapon in a corpse the host never
   touched → no CTD, tooltip shows parts. Host log: mint line + `ItemState …
   mask=0x200`; peer log: `→ applied`.
1b. **The CTD, trader:** GAMMA + Black Market, peer opens a trader the host
   never touched and hovers every weapon → no CTD. Peer log shows the snapshot
   reconcile with `kept>0`; parts read equal on both sides.
2. **Same numbers both sides:** host and peer read one named part % on the
   same corpse weapon — equal.
3. **Take preserves:** peer takes it → same table after transfer (existing
   channels).
4. **D3-fix:** wear a peer outfit past the re-roll threshold, open inventory →
   peer MUTATE `0x200` reaches host (`se-data applied`), part values moved.
5. **Regression (wave-5 class):** host workshop repair of its own weapon still
   broadcasts `0x200` once; peer repair still MUTATEs. Craft still releases
   ingredients (workshop patch minus the deleted hook).
6. **No echo storm:** join a peer, count `mutate rx` / `ItemState 0x200` in
   the first minute — no sustained stream while idle.
7. **Solo smoke:** solo GAMMA session, parts UI works, zero xrRazom lines.

## 6. Open

Merged and verified over four GAMMA runs: the CTD is gone, loot condition is randomised again,
and no drift line across 14 transfers and 6 takes. Success is an absence: no `MUTATE for unknown
pid`. Test it with two or three parts-bearing corpse items more than 5 s apart, because the
detector rate-limits a second hit inside 5 s.

- Gates never run: 1 in full (same numbers both sides), 3 in full (take preserves: check the
  table, not just the move), peer outfit re-roll → host MUTATE, 5 (workshop repair), 7 (solo).
- The proposed echo fix (a host-issued verb move making the peer emit a CONDITION mutate about
  4 s after the container open) looks applied: the peer's condition and container-write seams now
  check `xrr_verb_applying()`. The host's container, companion and NPC-ruck branches do not.
  Unverified in-game.
- Ground items have no look seam: a world-dropped parts-bearing weapon is rolled by nobody. Safe
  in GAMMA today (no pickup UI builds a cell tooltip; DotMarks nil-guards it); it bites only with a
  death-drop mod. Agreed fix, held until a drop mod is in use: let the peer's `evaluate_parts`
  gate accept world-parented items too (an unowned item may be rolled by its looker; the take
  resolves divergence).
- Accepted, benign: about 8 `ItemState mask=0x200 -> refused` at join (the host mints for corpse
  contents the peer has not built yet).
