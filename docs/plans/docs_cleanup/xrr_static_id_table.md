# Ledger: docs/designs/ids/xrr_static_id_table.md

Package W1 (group G3), target `docs/guides/world_sync_objects.md` (Decisions; "The peer build" → "Inside
`new_game`"). Paths relative to `src/xrGame/xrRazom/` unless stated.

## 1. Verdict

**SUPERSEDED → `world_sync_objects.md` Decisions** (confirmed). The table (`u16 table[max_spawn_id+1]` at the head of
`WORLD_CREATE`, the peer rebuilding exactly the host's statics from all.spawn at the host's ids) was built and
verified 2026-10-17, then replaced by the connect-spawn cut: the peer now builds no static from all.spawn at all and
registers the host's rows (`xrr_peer_build_rows`). None of its pieces survives: no `xrr_static_build_id`, no table
reader, no `STATIC_LIVE_SET`, no `xrr_apply_static_live_set`, no `create(..., xrr_requested_id)` overload (grep: none).
What survives is (a) the await step on the loading screen, now carrying the cut instead of the table
(`XrrRpcDispatcher::take_boot_cut`, already in the guide), (b) the `[spawn]` / trader supply guards, under a new
reason, and (c) the why-not.

## 2. Facts to fold

`world_sync_objects.md` "Inside `new_game`" — the supply guards that remain:
- **`CSE_ALifeObject::spawn_supplies(LPCSTR)`** (`alife_object.cpp`) returns while `xrr_peer_world_build_active()`:
  a `[spawn]` roll would only add contents the host does not have, since the rows carry them. **[missing]**
- **`CSE_ALifeTrader::spawn_supplies`** (`alife_trader.cpp`) returns under the same flag: it also covers the
  trader-abstract `device_pda`, which `CSE_ALifeTraderAbstract::spawn_supplies` (`alife_trader_abstract.cpp`) creates
  with a direct `spawn_item` and so never reaches the first guard. **[missing]**
- **The actor keeps its PDA.** The guard sits on `CSE_ALifeTrader`, not the abstract: the actor reaches the abstract
  through `CSE_ALifeCreatureActor::spawn_supplies` (`xrServer_Objects_ALife_Monsters.cpp`), so the actor's PDA is the
  one child a peer build still creates, and it draws a leased id (the lease is applied in `xrr_peer_build_begin` →
  `peer_prepare_world_ids` before `spawn_new_spawns`). The actor's `[spawn]` / character supplies are suppressed by
  the first guard. **[missing]**
- **The flag's window:** `s_build_active` (`sync/xrr_alife_send.cpp`) is set at the end of `xrr_peer_build_begin`,
  only when `xrr_is_peer_session()` and `xrr::worldrows::peer_rows_ok()`, and cleared by `xrr_peer_build_end`; so it
  covers `spawn_new_spawns` and `xrr_peer_build_rows`. Solo, host and a cross-level reload never set it. **[missing]**
- **Separately, `CSE_ALifeHumanAbstract::spawn_supplies`** (`alife_human_abstract.cpp`) returns for every stalker
  whenever `xrr_is_peer_session()`, not only during the build: a peer's stalkers are the host's and arrive with
  their inventory as rows. **[missing]** (belongs to W2's creature guide as well; one line here is enough).

## 3. Decisions worth keeping

For a Decisions block in `world_sync_objects.md` (near "The cut" / "The peer build"):
- **A peer cannot rebuild the host's world from all.spawn and trust the ids.** An all.spawn build is not
  deterministic: `CSE_ALifeObject::spawn_supplies` rolls each `[spawn]` item with `randF(1.f) < p` at `p == 1`, and
  `randF` can return 1.0 (engine doc §Create, spawn, register), so about one build in 300 skips a child and shifts
  every later object id by one; `[spawn_loadout]` picks vary the count too. A host save that carries a skip
  misaligns every session on it (field case: a trader one id off, the talk request hit a PDA). So the host's
  registry is sent, not re-rolled. This is the why behind the cut and behind the supply guards.
- **The static id table was the intermediate step**: the host sent only its decisions (which statics exist, at which
  ids) and the peer built them from its own all.spawn. It was replaced by sending the rows themselves. (The cut's
  own reasons are in the connect-spawn ledgers; do not duplicate.)
- **Renumbering after the build is rejected.** An a-life id is held by the registry key, parent links, the story and
  smart-terrain registries and the spawn registry's object index; it has to be right when the object is registered.
  Still true of the cut (rows register at the host's id, `PerformIDgen(id)` in pass 1).
- **The `randF` engine fix is declined.** The guard (`p >= 1.f || randF(1.f) < p`) would change solo behaviour in the
  1/32768 case; the user declined it on 2026-07-27, and a peer build no longer rolls, so co-op does not need it. The
  host's own worlds still carry the vanilla skip (engine doc already states the fact).
- **A peer never waits for the host at the main menu.** The table design rejected three DETACH reworks for that
  reason, and the await step lives on the loading screen. Already a memory working rule and in the guide's await
  step. **[in-guide: The await step]**, no action.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| Host talk gate fires `xrr_on_peer_npc_talk_refused` on an identity miss (target not a `CEntityAlive`), and the refusal has no reason byte | not re-checked by G3; moot for its trigger (ids now always match), the silent refusal may still hold | ask whoever owns `peer_world_actions.md` / dialog; not W1's guide — drop unless the user wants it kept |
| `STATIC_RELEASED` join replay "can be retired" | done: no replay exists | drop |
| Test matrix gates | superseded with the table | drop |

## 5. Contradictions

- **SI8 status.** Doc header and README: "implemented, verified in-game". Code: none of its pieces exists; the cut
  replaced it (`1238a7dce` "delete the join paths the rows made redundant"). Settled: SUPERSEDED.
- **SI9 supply guard reason.** Doc §4: the guard runs only during a table build, because static ids no longer depend
  on allocation order. Code comment (`alife_object.cpp`): "a peer builds its world from the host's rows, contents
  included". Same guard, new reason; code is right. Settled.
- **SI10 `CSE_ALifeHumanAbstract::spawn_supplies` comment.** Code comment says peer stalkers' inventory "is delivered
  via ALIFE_NPC_INVENTORY sync" and the actor is "reconciled from the LOAD_LEVEL bundle". Code: no
  `ALIFE_NPC_INVENTORY` slot exists (`net/xrr_msg_table.h`); stalkers arrive as creature rows with their inventory,
  and the actor's gear rides the `WORLD_CREATE` bundle (`xrr_level_send_world_create`). Wrong comment, listed below.

## Code comments (list only, not edited)

| File | Site | Was | Proposed now |
|---|---|---|---|
| `alife_human_abstract.cpp` | `CSE_ALifeHumanAbstract::spawn_supplies` | "Peer-side stalker NPCs are host mirrors; their inventory is delivered via ALIFE_NPC_INVENTORY sync, not the character profile. Skipping the default PDA + supplies spawn means there is no default loadout to strip/reconcile. The actor takes CSE_ALifeCreatureActor::spawn_supplies (not this), so it keeps its PDA + starting gear (then reconciled from the LOAD_LEVEL bundle)." | "xrRazom: a peer's stalkers are the host's and arrive with their inventory in their rows. The actor takes CSE_ALifeCreatureActor::spawn_supplies instead, so it keeps its PDA; its gear comes from the WORLD_CREATE bundle." |

## Stale links

- `docs/README.md` row 83. No guide links this design.
