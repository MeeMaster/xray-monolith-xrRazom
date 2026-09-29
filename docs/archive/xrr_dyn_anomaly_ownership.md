# Dynamic anomalies: should the world seed own them?

Design note, 2026-08-09. Not a plan — nothing is decided or scheduled here.
Context: `xrr_runtime_world_seed.md` (committed `f94be47df`) narrowed the world-object channel and
gave the seed a runtime voice. The question that came out of it: dyn anomalies are excluded from the
seed by id — should they be?

Every claim below is cited. Where something is inferred rather than read, it says so.

---

## 1. Correction to an earlier claim

I previously argued against seeding dyn anomalies partly on the grounds that they are "re-rolled per
emission", reasoning as if entities churn. **That is wrong**, and it was the load-bearing half of the
argument.

`dyn_anomalies_suffle()` (`bind_anomaly_field.script:207-219`) only flips a boolean per id:

```lua
dyn_anomalies[lvl][id] = true    -- or false
```

`dyn_anomalies_update()` (`:221-250`) then acts on that boolean with `obj:enable_anomaly()` /
`obj:disable_anomaly()`. The entities themselves are created **once**, guarded by an info portion
(`:254-261`):

```lua
if (not has_alife_info("dynamic_anomalies_spawned")) and is_empty(dyn_anomalies) then
    give_info("dynamic_anomalies_spawned")
    dyn_anomalies_spawn()
    dyn_anomalies_suffle()
elseif force then
    dyn_anomalies_suffle()          -- post-emission: booleans only
end
```

So dyn anomalies are **permanent runtime-minted world entities with a per-id on/off boolean** — not
churning content. That is squarely the seed's domain.

**The winning GAMMA copy is identical to vanilla here.** Four enabled/disabled mods ship
`bind_anomaly_field.script`; of the two enabled, `190- Screen Space Shaders 23 - Ascii1457`
(modlist line 179) outranks `G.A.M.M.A. ZCP 1.4 Balanced Spawns` (line 281) — lower line = higher
priority, confirmed by the Hideout Furniture patch at 214 overriding its base at 574. Diffed
`dyn_anomalies_spawn` / `_suffle` / `_update` / `_refresh` against
`D:\Playground\anomaly_unpacked\scripts\bind_anomaly_field.script`: **all four identical.**

## 2. Grounded facts

| Fact | Evidence |
| --- | --- |
| Created via `alife_create(section, pos, lvid, gvid)` | `bind_anomaly_field.script:176` |
| Spawned once per playthrough, gated on `dynamic_anomalies_spawned` | `:254-261` |
| Re-roll = boolean flip only | `:207-219` |
| Boolean persists in **mdata**, not `se_object[id]` | `:494` `m_data.dyn_anomalies = dyn_anomalies`; `:501` on load |
| Host-side they pass `xrr_is_static_world_seed_se` | runtime mint ⇒ `m_tSpawnID == -1`; `alife_create` leaves `flCanSave` true; not item/creature/heli/group/sleepbag/debris |
| Excluded from the seed **by id at the send site**, not by the predicate | `xrr_world_seed.cpp` — `collect_dyn_anomaly_ids` → `excluded` set |
| Exclusion is all-level; the anomaly channel is current-level | exclusion count 1828 vs `xrr_patch_anomalies.script:44` `dyn_table[current_level]` |
| Anomaly channel carries `{id, section, x, y, z, lvid, gvid, enabled}` per anomaly | `xrr_patch_anomalies.script:50-63` |
| Peer spawns from section + transform at the adopted host id, `flCanSave=FALSE` | `:307` `XrrWorld():SpawnDynAnomaly(...)`; comment at `:266-268` |
| Peer then **hardcodes** the zone shape | `:318-326`: `shtype=0, offset=(0,0,0), center=(0,0,0), radius=3` |

That last row is the sharp one. The peer does not replay the host's zone; it reconstructs a
fixed 3 m sphere. Any host-side zone whose shape or radius differs — and shape customization is
exactly what ZCP-class mods do — is wrong on the peer, silently.

## 3. Current ownership

```
existence + identity + CSE state   ANOMALY_ZONES_SYNC   section + transform, shape hardcoded
on/off boolean                     ANOMALY_ZONES_SYNC   1 bit, current level  ← efficient, correct
destroy voice                      STATIC_RELEASED      already firing (§5)
```

`ANOMALY_ZONES_SYNC`'s spawn path is the **same lossy shape** as the `WORLD_OBJECT_SPAWN` path that
`xrr_runtime_world_seed.md` was written to replace: identity + section + transform, engine state
reconstructed locally rather than carried.

## 4. The split worth considering

Not "move dyn anomalies to the seed" — that would be two owners for one concept, the smell the
previous batch removed. Two *different* concepts, cleanly separated:

- **Existence, identity, CSE state → world seed.** Permanent runtime fixtures with correct host ids
  and a real `Spawn_Write` + `UPDATE_Write` packet, which carries the actual zone shape instead of a
  hardcoded sphere. Replaces `SpawnDynAnomaly` + the `utils_stpk` shape patch entirely.
- **On/off boolean → `ANOMALY_ZONES_SYNC`, unchanged.** One bit per anomaly, current level. Nothing
  cheaper exists, and it is already correct.

The D3 `se_object` mutation seam is **not** the vehicle for the boolean: that state lives in
`m_data.dyn_anomalies`, a module table keyed by level, not in `se_object[id]` (`:494`). The mutation
seam would never see it, and should not be stretched to.

### Costs

- Join burst: +1828 entries. At the observed ~190 B/entry for `inventory_box` that is ~350 KB on top
  of the current ~248 KB. Against the 4 MB `SendBufferSize` this is fine — but note the original
  seed's run 1 died at 597 KB against the then-512 KB buffer, so this is the exact axis that has
  bitten once.
- Peer copies would become `flCanSave=TRUE` seed entities instead of `flCanSave=FALSE` mirrors,
  changing their teardown story. The comment at `:266-268` depends on the current behaviour ("none
  survive into the next world and the join bulk re-delivers the whole set") — that assumption would
  have to be revisited, not just the flag.

## 5. Latent issue, independent of any of the above

Because the exclusion is applied at the seed's **send site** and not in the predicate, dyn anomalies
still satisfy `xrr_is_static_world_seed_se`. `xrr_on_alife_entity_release` gates on exactly that
predicate:

```cpp
if (se->m_tSpawnID != ALife::_SPAWN_ID(-1) || xrr_is_static_world_seed_se(se))
    xrr_broadcast_static_released(...)
```

So **a released dyn anomaly already broadcasts `STATIC_RELEASED` today**, redundantly with the
anomaly channel that owns it. Dormant in practice — they are spawned once and not released in normal
play — but it is a live double-voice the moment anything does release one, and it is not what the
by-id exclusion was meant to express. Worth deciding whether the exclusion belongs in the predicate
rather than the walk.

## 6. Not verified

1. Whether host-side dyn anomaly zone shapes actually differ from the hardcoded `radius = 3` in the
   current GAMMA set. If they never differ, the fidelity argument in §2 collapses to nothing and
   only the double-voice in §5 remains worth acting on. **Check this first** — it is cheap
   (`utils_stpk.get_anom_zone_data` on a host zone) and it decides whether any of this matters.
2. Per-level dyn anomaly counts (only the all-level total, 1828, is observed).
3. Whether seeding them would confuse `on_dyn_anomaly`'s identity probe at
   `xrr_patch_anomalies.script:271-278`, which currently expects to create the zone itself.
4. `m_tSpawnID == -1` for these is inferred from "created by `alife_create` at runtime", consistent
   with the seed filter admitting them (which the 1828-id exclusion implies), but not directly read
   off a live zone.
