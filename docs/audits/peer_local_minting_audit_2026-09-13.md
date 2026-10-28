# Peer-local minting audit — 2026-09-13

Every place a **peer** creates an entity it did not receive an identity for — the
adopt-fallback mints, plus the spawn-gate bypasses that let a peer allocate with no host
record at all.

**Audited:** `src/xrGame/xrRazom/` (all C++), the `id_parent`/gate wrappers in
`src/xrGame/alife_simulator_script.cpp` and `src/xrGame/xrServer.h`, and the peer-reachable
creation paths in `xrRazom/gamedata/scripts/`, at `develop` `6b78fd6b0`.
**Method:** static read. Enumerated every `spawn_item` / `create` / `create_ammo` /
`F_entity_Create` call in the subsystem, every `xrr_adopt_host_id` call site, and every
site whose own comments admit a fallback (`identity-less`, `fresh mint`, `fresh spawn`,
`identity lost`). Each site's host/peer reachability was then checked against its
enclosing function's `is_host()` guard rather than assumed from the file it lives in.
**Not verified:** nothing was built or run. No fallback counter was observed firing; the
classifications are from the code, not from a session log.

**No code was changed. This is an inventory.**

This audit exists to serve step (2) of the agreed sequence in
`project-remove-peer-adopt-fallbacks`: land stable peer item ids, then run gates with the
fallback count as a hard zero, then fix each remaining cause class, then flip the contract
to refuse + alarm. It is the list of what "flip the contract" has to touch.

## Verdict

| Bucket | Count |
| --- | ---: |
| `xrr_adopt_host_id` call sites | 14 |
| **Peer-side sites that mint identity-less on refusal** | **11** |
| Sites that already refuse | 6 |
| Dead adopt calls (unreachable arm, misleading comment) | 1 |
| Deliberate peer mints, lease-backed or cosmetic | 5 |
| Gate bypasses that mint with no host record | 4 |

## The mechanism

Every peer-side host-id claim funnels through `xrr_adopt_host_id`
(`sync/xrr_mirror_map.cpp:79`). The fallback *is* its contract:

- returns `u16(-1)` when the id is taken in the local generator,
- logs `![xrRazom][idspace] host_id=N taken locally (…) — minting identity-less`, with two
  arms naming whether an alife occupant or a bare reservation holds the number,
- and the caller spawns anyway, drawing a lease-pool id through `PerformIDgen`.

The only tallies are `s_fallbacks_this_entry` — printed once per world entry by
`xrr_adopt_fallback_new_entry` as `adopt fallbacks last world entry: N`, with a
`WORLD-BUILD DIVERGENT` alarm past 32 — and two site-local counters (§1 #4, #9).

**Two different numbers are both spelled "fallback" in the log.** The idspace line above
covers all 11 sites. `player/xrr_pending_restore.cpp:211`'s `%u id fallback(s)` covers only
the gear bundle. A gate demanding a hard zero must read both.

---

## 1. Peer-side sites that still mint identity-less (11)

| # | Site | Channel | Cost of the mint |
| ---: | --- | --- | --- |
| 1 | `mirror/xrr_mirror_spawn.cpp:153` | mirror / avatar spawn from the NPC bulk | creature at a divergent id — hit relay, AI bulk and the equip arm all key on the number |
| 2 | `mirror/xrr_mirror_spawn.cpp:678` | `PLAYER_GRENADE_THROW` drain, **grenade half only** | flies with no host physics; the bolt half already refuses at `:675` |
| 3 | `sync/xrr_container_sync.cpp:873` | `CONTAINER_SNAPSHOT` → offline-box CSE reconcile | box child the host cannot name; a take of it is unresolvable |
| 4 | `sync/xrr_container_sync.cpp:1096` | same, live-container surplus arm | has its own `adopt_fail` counter at `:1097` |
| 5 | `sync/xrr_world_items.cpp:1518` | `spawn_ground_item` — ITEM_SPAWN and the join world dump | lootable but unnameable; the pickup intent is refused |
| 6 | `sync/xrr_world_items.cpp:1761` | ITEM_SPAWN into an offline box | as #5 |
| 7 | `sync/xrr_world_items.cpp:1790` | ITEM_SPAWN into a live parent | as #5 |
| 8 | `sync/xrr_send_to_peer.cpp:87` | gift into the local actor | the host's copy becomes a phantom — `:97` logs exactly that |
| 9 | `player/xrr_pending_restore.cpp:189` | LOAD_LEVEL gear bundle, at world-create | the peer's own gear at divergent ids; counted separately (see above) |
| 10 | `sync/xrr_heli_sync.cpp:421` | heli mirror mint | `HELI_STATE` never lands on it again |
| 11 | `sync/xrr_world_objects.cpp:207` | `WORLD_OBJECT_SPAWN` props and debris | `PHYS_STATE_BULK` and the destroy never land |

All 11 are reachable only on a peer: `xrr_adopt_host_id` returns `u16(-1)` unconditionally
when `!xrr_is_peer_session()`, so on a host every one of these calls is a no-op and the
fresh mint is the host exercising its own id authority — correct there, and not a finding.
#8 is the one function genuinely shared by both sides (`xrr_spawn_gift_into_actor` serves
the dispatcher whether the target actor is the host's or a peer's).

## 2. Sites that already have the target shape (6)

The precedents to copy when the contract flips. Each refuses and says so.

- `sync/xrr_world_seed.cpp:527` — refuse + `queue_retry()`; the comment states the rule
  outright ("never mint identity-less — a fixture at the wrong id poisons the id-keyed
  syncs the seed exists for").
- `sync/xrr_pda_stash.cpp:137` — refuse; "anchor refused", re-resolved on the next join.
- `mirror/xrr_mirror_spawn.cpp:675` — the bolt half of #2, discriminated by the engine's own
  `II_BOLT` class test.
- `mirror/xrr_mirror_weapon.cpp:237` — never mints an avatar's weapon; the avatar's real
  inventory is the only source.
- `mirror/xrr_mirror_weapon.cpp:245` — never mints an NPC mirror's weapon; a mint would
  land in the active slot, which the Npc reconcile does not release (ruck ids only).
- `sync/xrr_possession.cpp:1360` — `xrr_promote_peer_item_into_avatar`, host side: "Identity
  or nothing". The reference implementation for refuse-and-record.

Worth adding as a seventh precedent even though it is not an adopt site:
`sync/xrr_world_items.cpp:410` **drops** a parented ITEM_SPAWN fact when its TTL expires
rather than minting a parentless stand-in. It is the cleanest existing model for "the fact
was unservable, say so and stop".

## 3. One finding outside the fallback list

**`sync/xrr_container_sync.cpp:1380` — the adopt call cannot succeed.**

`xrr_apply_container_put` returns unless `is_host()` (`:1310`), and `xrr_adopt_host_id`
returns `u16(-1)` immediately when `!xrr_is_peer_session()` (`xrr_mirror_map.cpp:81`). So
the comment — "adopt the id the snapshot names so the sender's copy shares identity" —
describes something that never happens. The item always takes a fresh host id, and
`xrr_promote_leased_id` in the arm above is the only thing that can preserve the peer's
identity; when it fails (`:1371`) the put silently loses it.

`sync/xrr_trade_sync.cpp:497` is the same shape and reachability, but its comment claims
only a baked spawn, so it reads correctly.

## 4. Deliberate peer mints — not fallbacks (5)

Listed so a sweep does not conflate them with §1. Each is either lease-backed (the host
knows the id and can promote it) or cosmetic and excluded from every id-keyed sync.

- `mirror/xrr_mirror_torch.cpp:173` — one torch child per mirror, no adoption attempted.
  Kept out of the syncs by `xrr_is_mirror_torch_item(id)`.
- `mirror/xrr_mirror_weapon.cpp:229` — an avatar's bolt, peer side only. Every stalker mints
  its own in `CInventoryOwner::spawn_supplies`, so it never rides the join facts; latched
  against a double mint on the server entity's child list.
- `sync/xrr_squad_sync.cpp:580` — the squad beacon. Inert forever (never onlines, never
  saved), and not an item.
- `sync/xrr_send_to_peer.cpp:120` `xrr_spawn_section_into_actor` — always a lease mint
  (`item_id == u16(-1)` by construction). Callers: the `alife_create_item` shim for the
  local actor (`xrr_patch_client.script:371`), the arena match loadout (`:416`), the
  sleepbag pack-up give (`xrr_patch_common.script:767`). **This is the designed peer-local
  creation path** — `xrr_promote_peer_item_into_avatar` converts the reservation host-side.
- `xrr_net_client.script:547` `xrr_create_shadow_npc` — a pinned, unsaved shadow so a synced
  task target can anchor a map spot, through the ungated `xrr_create_direct`.

## 5. Gate bypasses — where a peer mints with no host record at all

The peer spawn gate (`mirror/xrr_mirror_registry.cpp:380` + the `xrr_gated_*` wrappers in
`alife_simulator_script.cpp:619-663`) has four documented escapes. None is an adopt site,
and all four are what the far-end "the peer never mints at all" goal has to close.

1. **`id_parent == 0` is exempt** — `alife_simulator_script.cpp:633`, `:639`, `:645`, `:651`.
   Any Lua path that creates into the peer's own actor mints from the lease, silently. This
   is by design (ITEM_INTENT ADD reports it and the host promotes it), but the surface is
   unbounded: every mod that spawns into the actor rides it.
2. **The workshop bypass window** — `xrr_patch_workshop.script:21-25` opens
   `SetClientCreateBypass(true)` around the whole `Craft` / `Repair` / `OnCook` chain,
   `id_parent != 0` included. Anything that chain creates *outside* the actor has no host
   record whatsoever.
3. **`xrr_create_direct`** — the deliberately ungated alias
   (`alife_simulator_script.cpp:702-705`), reached from `xrr_patch_client.script:343` for any
   explicit-`id` spawn and for `level_changer` sections.
4. **Lease starvation** — `core/xrr_id_space.cpp:758-777`. On a dry pool `xrr_lease_draw`
   returns `0xffff` and `PerformIDgen` (`xrServer.h:189`) falls through to the vanilla
   generator, so the id is neither leased nor adopted. Counted as `s_peer_starved_mints`
   and `!`-logged, never refused. The pre-grant window before this world entry's first
   lease does the same by design (`s_last_draw_pregrant`).

`create_ammo` was the fifth until 2026-08-26; it is now gated on the same `id_parent != 0`
rule as `spawn_item2/3` (`alife_simulator_script.cpp:645`).

---

## Suggested conversion order

Cheapest identity-for-presence trade first; the hard one last.

1. **#10, #11** (heli, world objects) — pure mirrors whose entire value is the shared id.
   Refusing costs a missing prop, which is what a divergent one is already worth.
2. **#2's grenade half** — its bolt half is the refusal, three lines up.
3. **§3**, the dead adopt — independent of the sequence; it is a comment and a lost
   identity, not a behaviour change.
4. **#3–#8** (containers, ground items, gifts) — these need the cause classes from step (3)
   of the plan gone first, since refusing a container child means a visibly empty box.
5. **#9** (gear bundle) — refusing here means the peer boots missing its own gear, so it
   wants the boot-hold treatment rather than a per-item skip.
6. **#1** (mirror creatures) — last. A refused mirror is an invisible NPC, the worst
   failure of the set.

## What this audit does NOT cover

Stated so it is not mistaken for full coverage.

- **Host-side identity loss.** The mirror-image defect — a host mint that discards a peer's
  id — lives at `sync/xrr_possession.cpp:754` (promote of an id neither leased nor free),
  `sync/xrr_container_sync.cpp:1371` and `sync/xrr_trade_sync.cpp:487` (promote failed →
  fresh spawn). Named here for orientation only; not enumerated or classified.
- **Release/destroy asymmetry.** Which peer-side releases are gated and which are not is a
  separate question (see [xrr_stable_peer_item_ids.md](../designs/ids/xrr_stable_peer_item_ids.md)
  §7, the host-side `safe_release_manager` item).
- **Whether any of the 11 actually fires.** That is step (2) of the plan and needs a gate
  run, not a read.
- **Mod-specific `xrr_patch_*` files** beyond the three that call the creation paths in §4.
