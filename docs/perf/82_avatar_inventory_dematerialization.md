# 82 — Avatar inventory de-materialization (W3): dependency map + candidate design

**Status: REFUSED (2026-08-18).** The rung was motivated as align-with-vanilla;
the premise correction below showed the materialized avatar already IS the
vanilla model, and the owner declined the anti-vanilla optimization given the
break surface in §2. This file is kept as the archived dependency
investigation — if the rung is ever reopened (e.g. a dense-loadout capture
shows the cost is large), the design starts here instead of from scratch.

**Premise correction (carried from ladder 81):** vanilla spawns EVERY
inventory child online when a holder goes online — `add_online_impl`
(`alife_trader_abstract.cpp:162-219`) — and the actor routes through the same
code. The materialized avatar IS vanilla-aligned; this rung is a **deliberate
anti-vanilla optimization**. There is currently no code path anywhere in the
engine that creates a server-only child of an online parent; W3 would mint
the first one.

---

## 1. The chokepoint

`avatar_held_item()` — `xrr_possession.cpp:1029-1040` (file-static). Parent
test is already CSE-based (W3-safe); the `net_Find` tail is the break. Every
caller reads `nullptr` as "the avatar does not hold this", which silently
reroutes flows into the wrong arm — not a degrade. Callers:
`xrr_record_avatar_item:1399`, `xrr_avatar_holds_item:1562`,
`xrr_destroy_avatar_item:1576`, `xrr_mutate_avatar_item:1777`,
`xrr_consume_party_section:1676`.

**First design move regardless of anything else:** split into
`avatar_holds_se()` (CSE-only ownership test) + `avatar_held_live_item()`
(today's behaviour). That one split fixes the ADD-record, REMOVE, MUTATE,
and quest-consume categories' *routing*; the work each then does still needs
the per-flow treatment below.

## 2. What breaks, by severity

| Area | Verdict | Mechanism |
|---|---|---|
| `xrr_transfer_item` (drop, container-put, trade-sell, gift out of avatar) | **BREAKS at engine level** | `Process_event_ownership` (`xrServer_process_event_ownership.cpp:43,51`) gates BOTH ids on `is_object_valid_on_svclient` (= online CObject). `xrr_transfer_item:81-87` also hard-requires the live item. Peer twin `xrr_move_item:383-395` documents the same constraint. |
| ITEM_INTENT REMOVE / MUTATE / ADD-record (`xrr_rpc_player_sync.cpp:870-1063`) | **BREAKS silently** | `avatar_held_item` nullptr → REMOVE no-ops (phantom children accumulate), MUTATE no-ops (host copy frozen at join state), ADD mis-routes into the promote seam which bails at `xrr_server_entity` → possession record never updated → item drops out of the next materialize (record, not PeerDb, is the id authority across transitions — `xrr_possession.h:303-313`). |
| Container-put / trade-sell arm 2 | **Duplicates items** | held-test false → `xrr_promote_leased_id` → id taken → fresh mint in box/trader + phantom in avatar. Most damaging single regression. |
| Corpse loot of a dead avatar | **BREAKS** | dead avatar classifies as a Corpse container (`classify_container:47-55`); snapshot (`:2112-2122`) and host loot UI (`UIActorMenuDeadBodySearch.cpp:62-64/128-130`) both read the client `CInventory` — empty/weapon-only corpse. |
| `xrr_consume_party_section:1631-1766` (quest consume) | **BREAKS** | every ruck candidate reads `unreachable`, consume reports short. |
| Active weapon / outfit / helmet equip channel (`xrr_mirror_weapon.cpp`) | **Must stay online** | `reconcile_active_weapon`/`ensure_weapon` are `CInventory::Slot`/`Activate`/`SetAddonsState` — client-side, no CSE equivalent. `spawn_weapon_entity:232-241` refuses to mint for avatars, so a server-only active weapon = permanent empty hands + arm-timeout loop. |
| `remaining_uses` + loaded GL round | **Degrades** | CSE bake (`xrr_spawn_item_with_snapshot:650-691`) covers condition/upgrades/ammo/addons but explicitly NOT these two; the live-object `apply_to` never runs for server-only items. Matters for corpse loot and `consume_units_of` (`:1620-1629`). |
| Peer-side avatar mirrors | **Unchanged unless also filtered** | `build_player_item_facts` (`xrr_world_items.cpp:1486-1522`) walks CSE children and announces everything; peers spawn the lot ONLINE into their mirrors (`spawn_item_into_parent:1870-1940`). Without a matching filter, the win is host-only. |

## 3. What survives unchanged (verified)

- Materialize / promote / lease-id plumbing — once `xrr_spawn_item_with_snapshot`
  gains a server-only-child mode (its `:693-705` offline branch is the exact
  shape; it needs to accept a live `parent_id`, and `CSE_ALifeDynamicObject::attach`
  maintains `children`).
- `xrr_promote_peer_item_into_avatar` — its "Process_spawn only queues"
  workaround becomes the permanent rule; no other change.
- `flCanSave` exclusion (CSE flag; three set-sites; identical for server-only).
- Death settlement (`xrr_note_avatar_item_reject` / `xrr_tick_possession` —
  CSE-based), teardown cascade (`GE_DESTROY` recursion handles offline
  children), all world-item fact seams, `tick_pending_death_drops`
  (NPC-only, avatars excluded at `xrr_on_entity_die:875`).
- PeerDb / id-space / reservations — pure records, zero `net_Find`.
- Belt/artefact actor paths — materialize places nothing on the belt.
- The W3 win itself: `CInventory::UpdateDropTasks` (`Inventory.cpp:894-921`,
  all items per schedule-update) + 80–200 `Level().Objects` registrations +
  scheduler slots per peer.

## 4. Candidate architecture (if the gate justifies it)

**Server-only ruck + online carve-out + promote-on-interaction.**

1. Carve-out stays online forever: active weapon, outfit, helmet (equip
   channel requirement). Everything else spawns server-only
   (`xrr_spawn_item_with_snapshot` offline branch with parent).
2. Split `avatar_held_item` per §1 — routing correctness independent of mode.
3. Every mutating interaction with a ruck item **promotes it online first**
   ("materialize-for-the-verb"): drop, container-put, trade-sell, gift,
   equip-into-slot. One helper (`ensure_avatar_item_online(item_id)` →
   Process_spawn of the existing CSE), then the existing verb runs untouched.
   This preserves `Process_event_ownership` and every downstream fact channel
   — the alternative (CSE-level detach/attach bypassing the engine) forks the
   possession model and is rejected.
4. REMOVE/MUTATE work CSE-side: REMOVE destroys the server entity directly
   (release path already handles offline children); MUTATE merges into the
   CSE blob + possession record (needs the `remaining_uses`/GL bake gap from
   §2 closed — extend the CSE bake or store in the record).
5. Corpse loot: on avatar death, materialize the whole inventory once (death
   is rare; the constant per-frame win is the point). Simplest correct
   answer to both the snapshot and the host loot UI.
6. Peer mirrors: filter `build_player_item_facts` to the carve-out so peers
   also skip mirror-spawning the ruck (win applies to every machine).
7. Cvar-gated staging: `xrr_avatar_ruck_offline`, default OFF; ON = new
   joins materialize carve-out-only.
8. Guard the engine hazard: nothing may ever re-run `switch_online` on an
   avatar (`add_online_impl` would force-spawn the whole ruck; avatars are
   pinned today — assert it stays true).

## 5. Verification plan (when built)

Full possession regression with the cvar ON: join/leave/rejoin, drop,
ground pickup, container put/take, trade buy/sell, gift both directions,
quest consume, peer death + corpse loot by host and by another peer,
equip/unequip cycles incl. addon detach (the `menu_scope` back-to-back pair),
level transition with full inventory, save/load. A/B the W3 gate number.
