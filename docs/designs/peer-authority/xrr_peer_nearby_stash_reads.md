# Peers cannot read nearby stashes — the world stash registry and box-content freshness

Status: **root cause A / Design A approved for implementation** (review
2026-08-25). Root cause B's design was withdrawn from this doc — the contents
question needs its own architecture investigation, seeded in
[xrr_peer_container_content_authority](xrr_peer_container_content_authority.md);
§3 here remains the diagnosis of this symptom's contents half. The diagnosis is
code-read only — no runtime evidence yet; the one cheap confirmation is named in
§11 gate G0.

Trigger: `471- Craft From Stashes - tetrider` works on the host — including for a
peer-deployed stash — and contributes nothing on a peer, so the workbench shows
components as unavailable. Context: [xrr_peer_workshop_release_forwarding](xrr_peer_workshop_release_forwarding.md),
[xrr_peer_use_intent_seam](xrr_peer_use_intent_seam.md) §3.

## 1. How the mod works

The whole mod hangs off one global helper,
`GetStashesInRange(range)` (`zzzzzz_ui_workshop_nearby_stashes.script:28`), which
unions four registries and distance-filters them against `db.actor`:

| line | registry | holds |
| --- | --- | --- |
| :38 | `m_data.player_created_stashes` | backpack stashes, HF furniture stashes |
| :49 | `treasure_manager.caches` | world treasure boxes |
| :62 | `anomalous_stash.anom_stashes` | Utjan's anomalous stash |
| :80 | `m_data.workshop_stashes` | HF workbench boxes |

`IterateStashesInRange` then calls `iterate_inventory_box` on each id that
resolves to a live `inventory_box_s`, and every workshop UI method
(`Reset`, `UpdateItem`, `ListInventory`, `ListSpareParts`, `UpdateToolkits`,
`CollectUpgradekits`) is monkey-patched to union that with
`db.actor:iterate_inventory`. Its sibling scripts do the same for
`item_repair.UIRepair`, `item_cooking.UICook` and `grok_artefacts_melter.UIRepair`.

Consumption is untouched — the vanilla craft chain still just `alife_release_id`s
the ids it collected.

So the mod is a pure **reader**. It needs two things true locally: the *set of
stash ids*, and those boxes' *contents as live objects*. A peer has neither.

## 2. Root cause A — the peer has no world stash registry

`m_data.player_created_stashes` is written only on the host:

- vanilla `item_backpack.script` (`:31`, `:222`) for the host's own stashes;
- [xrr_net_server.script:278](../../../xrRazom/gamedata/scripts/xrr_net_server.script:278)
  for a peer's stash — which is exactly why it works host-side for peer-made
  stashes;
- Hideout Furniture `hf_furniture_types.script:54` `init_stash`, for placed
  furniture stashes.

Nothing writes it on a peer. A peer never saves, so vanilla's `load_state` never
runs for it, and the m_data surrogate excludes the key deliberately —
[xrr_peer_mdata.script:36-40](../../../xrRazom/gamedata/scripts/xrr_peer_mdata.script:36)
classifies the manifest as PER_PLAYER only, with world state (treasure caches,
`se_object`, warfare) excluded by design. `player_created_stashes` is world state,
so it is correctly out of *that* channel — and there is no other channel carrying
it. `grep player_created_stashes src/xrGame/xrRazom/` is empty.

What the peer does get is `MAP_SPOT_DELTA / STASH_ADD`:
[xrr_pda_stash.cpp:205](../../../src/xrGame/xrRazom/sync/xrr_pda_stash.cpp:205) `apply_add`
materializes the box and stamps the marker, tracking it in the C++-side
`s_tracked` map (`:85`). That is why the peer can see and open the stash on the
map. `s_tracked` is never mirrored into the Lua table the mods read.

Result: `GetStashesInRange` returns no player-stash ids on a peer, every patched
method falls back to actor inventory (plus whatever world treasures §1's second
registry contributes locally — `treasure_manager.caches` populates on the peer
too, its `on_game_load` iterating the peer's own sim for invboxes; the peer patch
NOPs only the spawn functions), and the workbench reads empty for stash contents.

**`s_tracked` is not a substitute for the registry.** The stash channel is
map-spot-driven ([xrr_pda_stash.cpp:556](../../../src/xrGame/xrRazom/sync/xrr_pda_stash.cpp:556)
`stash_host_added`), and HF's `init_stash` registers a placed furniture stash with
**no map spot at all**. The registry has members the spot channel structurally
cannot see, so the peer's copy has to be the host's actual table, not an inference
drawn from what the spot channel happened to carry.

Nor can the value be read at spot-add time: every writer calls
`level.map_add_object_spot_ser` **before** assigning
`player_created_stashes[id]` ([xrr_net_server.script:272](../../../xrRazom/gamedata/scripts/xrr_net_server.script:272)
vs `:278`; `item_backpack.script:23` vs `:31`). A seam hanging off the spot add
reads `nil`.

## 3. Root cause B — box contents are pulled on open only

> **Correction 2026-08-25 (runtime-falsified):** as stated this section is too
> broad — `XrrJoinSync::containers` has pushed every *online* non-empty box's
> snapshot at join and at every level-transition re-join since `27a1d6a6a`
> (`xrr_join_sync.cpp:662`). The true stale class is boxes **offline at the
> join edge** that online later (re-onlining never re-announces). Corrected
> diagnosis and the design that closes it:
> [xrr_peer_container_content_authority](xrr_peer_container_content_authority.md).

Even with the ids, `iterate_inventory_box` walks locally-spawned children, and a
peer only receives them after a `CONTAINER_OPEN` → `CONTAINER_SNAPSHOT` round trip
([xrr_container_sync.cpp:1940](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:1940)).
`CONTAINER_SYNC_TTL_MS` (`:1905`) is 5 s and is only a resend debounce — the items
themselves persist locally once spawned. So a box the peer has never physically
opened reads empty, and one it has opened reads as of the last solicit.

This is the deviation from vanilla, where an online box's children are simply
online objects. It has already been worked around by hand three times:

- [xrr_patch_hideout_furniture.script:326](../../../xrRazom/gamedata/scripts/xrr_patch_hideout_furniture.script:326)
  — *"The craft UI reads the box's contents directly, without the container-open
  seam — solicit a snapshot"*, followed by a 0.1 s `CreateTimeEvent` guess before
  opening the UI;
- [xrr_patch_common.script:641](../../../xrRazom/gamedata/scripts/xrr_patch_common.script:641)
  — arena gear box, *"box contents are pulled on demand, not at join"*, plus a 3 s
  retry;
- [xrr_callbacks.script:86](../../../xrRazom/gamedata/scripts/xrr_callbacks.script:86)
  — the Lua box-open path the engine hook misses.

## 4. What is not broken

Consumption. [xrr_patch_workshop.script:25-32](../../../xrRazom/gamedata/scripts/xrr_patch_workshop.script:25)
already wraps `Craft` / `Repair` / `OnCook` in `xrr_set_release_forwarding(true)`,
and [xrr_peer_workshop_release_forwarding](xrr_peer_workshop_release_forwarding.md)
records G2/G3/G5 passed in-game for container-owned ingredients. Once the peer can
*see* the items, deleting them out of a nearby stash should already route to the
host. No work is planned here; the G5 regression re-check moved with the
contents work (§7).

## 5. Classification — general gap, not a mod patch

`player_created_stashes` is read on a peer by ~14 active GAMMA mods, all of them
against an empty table today:

Interaction Dot Marks (452), QoL Bundle (337) and Tasks QoL (463) fetch-item
counters, Xlib (482), Workshop Parts Inventory (390), ZCP `smr_loot` (257),
Ironman Roguelite (208), Mags Redux (207), Voiced Actor Refined (479), Hideout
Furniture (245), Perk-Based Artefacts (52), Better Quick Release System, Craft
From Stashes (471).

Root cause B is a class too — its third instance is the one in this report.

So: one structural change each, no `xrr_patch_craft_from_stashes.script`.

## 6. Design A — a host→peer world m_data mirror

The mirror image of [xrr_peer_mdata.script](../../../xrRazom/gamedata/scripts/xrr_peer_mdata.script),
which already solves the same problem in the other direction: a manifest bounds
what crosses, and adding a mod is one line.

**Lua — `xrRazom/gamedata/scripts/xrr_world_mdata.script`**

```
manifest = { "player_created_stashes" }        -- one entry today; see §8 stage 3

xrr_world_mdata_manifest()          -- flat array, read once by C++
xrr_world_mdata_live_key(key)       -- host: encode m_data[key] (depth 8, CTime tag)
xrr_world_mdata_apply(key, value)   -- peer: m_data[key] = decode(value)
```

`encode_value` / `decode_value` already exist in `xrr_peer_mdata.script` and are
identical here — export them (`_G.xrr_mdata_encode` / `_G.xrr_mdata_decode`)
rather than copying.

**C++ — `sync/xrr_world_mdata.cpp/.h`**

- *Host, steady state:* the same rotation shape as `xrr_peer_mdata_tick`
  ([xrr_peer_pstor.cpp:990](../../../src/xrGame/xrRazom/sync/xrr_peer_pstor.cpp:990)) —
  one manifest key per `REPORT_PERIOD_MS` (5 s), encode via the live-key functor,
  byte-diff against the cache, `send_rpc_all` only on change. No `save_state` fire,
  so nothing scales with the online-NPC count. This is what makes the channel
  writer-agnostic: it covers vanilla, xrRazom and all 14 mods without modelling
  any of them, and it sidesteps the spot-add ordering trap in §2 entirely.
- *Host, join:* push every manifest key to the joining peer in Phase A, chunked
  with `JoinBulkChunker` as the stash bulk already is.
- *Peer:* decode and call `xrr_world_mdata_apply`.

**Wire** — new `XrrMsgType::WORLD_MDATA`, appended at the **enum tail** (explicit
hex values forbid mid-enum insertion — see the `NPC_EDGE_BATCH` comment) with a
comment noting it belongs with the World / environment section; payload
`str key, u32 len, PSTOR_TABLE bytes`, reusing `xrr_pstor_serialize`. It is not a
`PEER_PSTOR` sub-action: that channel is peer-authored, per-peer and host-persisted,
this one is host-authored world state broadcast to everyone. Proto bump 86 → 87.

The mirror is authoritative: a peer that locally nils an entry (e.g. vanilla's
box-emptied cleanup) re-converges on the next rotation, within 5 s.

## 7. Contents — moved to its own investigation

The prefetch-seam design that lived here is withdrawn, and the framing it
argued against has since been runtime-falsified (§3 correction): the join push
already seeds online boxes, so the question reduced to how the one missing
surfacing edge (boxes offline at the join edge) gets covered. Corrected
diagnosis, candidates and plan:
[xrr_peer_container_content_authority](xrr_peer_container_content_authority.md).

## 8. Staging

| stage | content | unblocks |
| --- | --- | --- |
| 1 | Design A: `WORLD_MDATA` + `xrr_world_mdata.script`, manifest = `player_created_stashes` | membership — player-stash ids appear in `GetStashesInRange`; the 13 other registry readers |
| 2 | *moved* — contents freshness, own doc (§7) | contents — the craft/repair/cook UIs read fresh boxes |
| 3 | `workshop_stashes` on the manifest + `xrr_world_mdata_touch()` | retires the per-workbench `se_object` `xrr_ws_stash_id` bridge in the HF patch |

Stage 1 stands alone and is the larger half of the fix: without it the ids do not
exist, and any stash the peer has opened once already has contents.

Stage 3 needed one thing this doc did not anticipate. The rotation reaches a key
every *(key count × 5 s)*, so on a two-key manifest a link the host has just
minted is up to 10 s from the peer — against `request()`'s 12 s deadline, and
worse with every key added later. The `se_object` bridge it replaces rode the
500 ms mutation flush. So the retirement is only safe alongside
`xrr_world_mdata_touch(key)`: a host-side immediate broadcast of one manifest
key, diffed against the same cache (an unchanged key costs no wire) and refused
for a key the manifest does not list. The rotation stays as the safety net for
changes nobody announces. No wire change, so no proto bump.

`workshop_stashes` earns the manifest on the same grounds `player_created_stashes`
did — four enabled GAMMA mods walk the whole table, and the peer's hand-mirror
only ever held workbenches it had personally resolved:

| mod | site | read |
| --- | --- | --- |
| 471 Craft From Stashes | `zzzzzz_ui_workshop_nearby_stashes.script:80` | nearby-stash craft pool |
| 52 Perk-Based Artefacts | `zz_treasure_manager_pba_less_artys.script:80` | `is_workshop_stash` → artifact spawns |
| 463 Tasks QoL Pack | `z_fetch_shows_count.script:63` | fetch-task counter |
| 337 QoL Bundle | `z_fetch_shows_count.script:63` | same reader, lower priority |

The sibling links stay off the manifest, for opposite reasons: `stove_stashes`
(349) has no whole-table reader, so the mirror would buy nothing; and
`harvester_stashes` (470) has one at `bind_artifact_harvester.script:196` that a
peer must never run — which is why that patch passes no `mirror_fn` either.

## 9. What this deletes

- The `KEY = "xrr_ws_stash_id"` `se_object` bridge and its `mirror_fn` in the HF
  patch; `peer_resolve` becomes `xrr_use_intent.mdata_box_resolver`, the sibling
  of `linked_box_resolver` for links a manifest key already carries. (The HF
  pre-open solicit and the arena gear-box retry retire with the contents work —
  see the content-authority doc.)

## 10. Non-goals

- Box-content freshness in any form — that whole axis moved to the
  content-authority doc (§7), including world-treasure readability.
- `anomalous_stash.anom_stashes` (§1's third registry): the mod is not in the
  current GAMMA set — the only reference under `D:\GAMMA\mods\` is 471's own
  nil-guard. Revisit only if it gets installed.
- Any `xrr_patch_*` file for mod 471.

## 11. Verification gates

- **G0 (diagnosis, before any code)** — as a peer, stand at a workbench beside a
  stash and confirm the stash's id is **absent** from `GetStashesInRange(10)`.
  The list itself need not be empty — `treasure_manager.caches` populates
  peer-locally (§2), so nearby world treasure boxes may appear. Also confirm
  the host returns the peer's own stash id, closing the "works on host" half.
- **G1 (stage 1)** — host deploys a backpack stash; within 5 s the peer's
  `m_data.player_created_stashes` holds that id with the host's item section.
  Same for a **peer**-deployed stash, and for an HF furniture stash (no map spot —
  the case `s_tracked` cannot cover).
- **G2 (stage 1)** — a joining peer receives the full registry in Phase A, before
  its first workbench use.
- **G3 (stage 1)** — host empties a stash; the peer's entry disappears within 5 s.
- **G4 / G5** — moved with the contents work to the content-authority doc (both
  gate on a peer reading fresh box contents, which stage 1 does not provide).
- **G6** — host and peer both on the new build; a stale peer is rejected by the
  proto-87 handshake rather than mis-parsing.
- **G7 (stage 3)** — peer opens a workbench neither player has used. It opens at
  roughly the host's own speed, not after a visible wait, and the host log shows
  `'workshop_stashes' -> all (N B, touch)` in the same breath as the verb rather
  than a later `rotation` line. Then a **second** workbench: the touch must not
  re-send an unchanged registry.
- **G8 (stage 3)** — on the peer, a workbench box neither player opened this
  session counts toward `GetStashesInRange` and the fetch counter.

## 12. Risks and open questions

- **Rotation latency.** A stash created host-side is invisible to the peer for up
  to *(key count × 5 s)*. Harmless for crafting. The workbench open turned out to
  be the reader that does need the edge (§8) — a consumer that cannot wait calls
  `xrr_world_mdata_touch` rather than accepting the rotation.
- **Registry size.** `player_created_stashes` on a mature GAMMA save is tens of
  entries, re-encoded once per rotation. Measure with the `dump_timing` pattern
  `xrr_peer_mdata` already has; if a save with hundreds of entries costs more than
  a few hundred µs, switch the channel from whole-key push to id-keyed deltas.
- **Peer-local writes to a mirrored key.** Vanilla's box-emptied cleanup nils the
  entry on the peer and calls an `alife_create_item` the client-create gate blocks.
  Self-heals on the next rotation; worth a log line rather than a guard.
- **If peer saving ever lands**, every `WORLD_MDATA` manifest key must be excluded
  from it — it is host state living in the peer's `m_data` on loan.

## 13. Open

Verified in GAMMA: G1, G3, G8 pass; G6 on GAMMA; G7 on base Anomaly.

- G2 never exercised (nothing script-spawned into, or released out of, an offline box). G4 and G5
  of the content-authority stage
  ([xrr_peer_container_content_authority.md](xrr_peer_container_content_authority.md) §10) not run.
- Parked by the user: hash the `CONTAINER_OPEN` request so the host can reply "unchanged".
  Measured: 41 891 B to re-send an unchanged 1212-item box (34.6 B per item, about 208 KB to open
  a 16-box base); it is bandwidth only — the 362 ms stall beside it is GAMMA's loot UI. Design
  question first: a full-fidelity fingerprint misses on boxes built from server entities
  (remaining uses and launcher rounds lag), and an id-multiset one makes an open repair membership
  only. Possibly moot now that `CONTAINER_READY` carries no items: check before reviving.
- The all-boxes join payload was never measured (only a late join into a settled world pays it).
  The base join measured 16 boxes, 6156 items, 215 KB.
- The container sweep still uses `can_save()` as provenance; narrower than before, but real.
