# Ledger: docs/designs/ids/xrr_lease_survives_host_reload.md

Package I, target `docs/guides/item_sync.md` (§Identity, the lease). `IDS` =
`src/xrGame/xrRazom/core/xrr_id_space.cpp`; `MR` = `src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp`.

## 1. Verdict

**ABSORBED → `guides/item_sync.md` §Identity** (changed from FOLD). §1 (the seam) and §2 (the loud loss
line, the audit) are built; §3 (revoke) is deliberately not built; §6 (mirror-torch re-seat) was built
differently, by the anim-props model, and belongs to `npc_mirror_sync.md` / the anim-props ledger, not
here. The guide already names `host_reserve_lease_records_after_load`, and `engine/alife-objects-ids.md`
§Ids already names `xrr_on_alife_ids_restored` and its two callers. What the guide lacks is *when* the
seam runs and why that makes a transition loss impossible — two or three sentences, shared with the
stable-ids ledger's seam paragraph (write it once).

## 2. Facts to fold

- **The re-take runs at the generator-rebuild seam**, `xrr_on_alife_ids_restored` (`MR`): from
  `CALifeStorageManager::load` right after every saved entity's id is re-taken and before
  `registry().load` and the `on_register()` pass; from `CALifeUpdateManager::new_game` after
  `spawn_new_objects()` and before its `on_register()` loop (`alife_update_manager.cpp`). At that instant
  the generator holds exactly the saved entities; no fresh mint has run. **[in-guide: Identity]** names the
  function only; timing **[missing]**; engine side **[in engine/alife-objects-ids.md §Ids]**.
- `R_ASSERT2(… Level().Server == &ai().alife().server() …)` in the seam: the alife restores into the same
  `xrServer` the lease lives in. **[missing]** (minor, maybe omit).
- **Why a transition cannot lose a leased id:** the transition's lease is minted inline from the world
  being left (`host_mint_lease_inline`, from the level send, `net/xrr_net_send_level.cpp`); the transition
  save is written while those ids are reserved, so no saved entity can sit on one; at the seam only saved
  entities hold ids; after it, fresh mints cannot take a reserved id. **[missing]**.
- **A save-load loss is harmless:** the lease is freed and re-minted from the new generator by the
  save-load notify's `WORLD_CREATE` (`xrr_level_flush_save_load_notify` → level send →
  `host_mint_lease_inline`); the peer's old pool dies with its own world unload. **[missing]**.
- **CLIENT_READY skips the grant when an inline lease exists** (`host_has_lease`, CLIENT_READY handler,
  `net/xrr_rpc_join.cpp`): `already holds its LOAD_LEVEL lease — CLIENT_READY grant skipped`; a re-grant
  would free ids the peer holds. **[guide-wrong: Identity lists `host_grant_lease` "at CLIENT_READY" and
  `host_mint_lease_inline` as two hand-out paths without saying the first is skipped when the second ran]**.
- **A lost id is loud:** `host_reserve_lease_records_after_load` (`IDS`) logs up to 8 `lease id N of peer …
  already taken AT ALIFE LOAD — occupant …` lines, drops the id from the record, and sums up `re-reserved N
  leased id(s) after alife load (M lost to the loaded world)`. On a transition M must be 0. **[missing]**
  (§Logs).
- **The audit** `host_audit_lease_records("alife load")` (`IDS`, called from `xrr_on_alife_load`, `MR`,
  host in session): silent while every leased id is still reserved; otherwise `lease id … is NOT reserved`
  and a total. **[missing]** (§Logs).
- No revoke exists: `ID_LEASE_GRANT` carries `u16 count` + ids, no sub-action byte (`host_mint_into_lease`,
  `IDS`); the peer is never told of a lost id. **[missing]** (Decisions).

## 3. Decisions worth keeping

- **Re-reserve where the generator is rebuilt, not where the world is live.** The old hook ran after every
  `on_register()` and mod Lua callback, and any fresh mint in that window took the lowest free ids — which,
  on a dense generator, were the lease. The fix does not depend on which script mints.
- **Gear before lease at the seam**: a lost lease id is cheap, a lost gear id re-keys an item.
- **`new_game` calls the seam after `spawn_new_objects`, not after `PerformIDgen(0x0000)`**: the all.spawn
  statics are minted (or, on a peer, registered at the host's ids) first, and nothing may be reserved
  ahead of them. The doc's frontier-alignment reason is gone with `host_static_frontier_block` (§5 ID6).
- **Revoke deferred**: after the seam fix no path loses leased ids that matter. If the loss line ever fires on
  a transition, the shape is a leading sub-action byte on `ID_LEASE_GRANT` (0 grant/refill, 1 revoke), sent
  from CLIENT_READY ahead of the drain; proto bump.

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| The audit was meant to be temporary ("comes out once the GAMMA transition chain verifies clean") | yes: `host_audit_lease_records` is still called | not recorded | ask user: keep as a permanent check (then the guide documents it) or remove |
| Stale gear records sitting on saved entities (a constant occupant in `already taken AT ALIFE LOAD` lines) — "a cleanup of its own" | yes: nothing removes such records; the after-load re-take logs and skips them | seen in the 2026-09-26 tester session | guide known gaps (overlaps the stable-ids residual "up to 8 already-owned lines per load") |
| Revoke | not built, by design | — | Decisions (above) |

## 5. Contradictions

- **ID5 status.** Doc: "implemented on `fix/lease-survives-host-reload`, not yet tested in-game. Target:
  `develop` (cherry-pick to `develop-mt`)". Code: on `develop-mt`; `develop` is frozen. README: implemented †.
  Settled by code; test status open (§6).
- **ID6 `new_game` seam reason.** Doc: the seam goes after `spawn_new_objects` because the peer-static
  alignment (`host_static_frontier_block`) relies on both worlds minting the statics in the same order. Code
  comment at the call (`alife_update_manager.cpp`): "after every object is in the registry. A peer build
  registered the host's rows at the host's ids; anywhere else they are this build's own mints." Same
  position, different reason (the peer now builds from host rows); `host_static_frontier_block` no longer
  exists anywhere in `src/`. Fold the code's reason. Settled by code.
- **ID7 §6 torch fix.** Doc: resolve the torch through `m_all` and clear `m_torches` on release, keep
  `strict_placement` out. Code (`mirror/xrr_mirror_torch.cpp`): `head_torch` scans `m_all` by section, the
  state is `m_npc_torches` re-checked by `H_Parent`, and the attach is owned by `INV_F_ATTACHED`
  ("The light only"). Built differently (anim-props model); not this guide's. Settled by code.

## 6. In-game test status

- README row: `implemented †`.
- Doc: "not yet tested in-game"; the test plan (reproduce with a scratch minting script, then `0 lost` on
  every transition) is not recorded as run.
- Memory: no note records a run of this fix (the stable-ids note covers a different change).
- Questions for the user: has a GAMMA transition chain run since the seam moved, with `re-reserved … (0 lost
  to the loaded world)` on every transition and no `IN LEASE POOL` / `releasing the local squatter` on the
  peer? If not, the guide's sentence on the seam carries `†`. And: keep or remove the lease audit?

## 7. Drop list

- Status header, evidence log excerpts and the 2026-09-26 session paths, every line-number anchor, the
  mechanism walk-through of the old late hook, open items A/B (resolved), the test plan.
- §6 torch fix (see ID7; the anim-props ledger owns the torch).

## 8. Code findings

(a) Wrong code comments: none found.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- None beyond the guide's CLIENT_READY wording (§2).
