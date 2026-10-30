# Contradictions — package G, check group 1 (DAO, Living Fire)

Ledgers: `xrr_dao_coop_support.md`, `xrr_living_fire_fixes.md`. All settled by code unless marked OPEN.

| # | Source | Doc says | Code does | Settled? |
|---|---|---|---|---|
| G1-D1 | DAO §0 | DAO zones are world-seed cargo (join walk, runtime delta) | seed retired; zones ride the cut and creation rows (`build_cut`, `xrr_rows_carry_root`) | by code (W1) |
| G1-D2 | DAO §3 | no xrRazom gate on `destroy_object` | `CScriptGameObject::DestroyObject` → `xrr_peer_release_blocked` | by code |
| G1-D3 | DAO §5a | srm ownership check in the queue callback (drain) | in `safe_release_manager.release` (queue entry), `xrr_patch_client.script` `apply` | by code |
| G1-D4 | DAO §5a | parentless arm: seed ∥ mirror npc ∥ player dummy | `host_owns` adds `xrr_world_rows_peer_owns`, `xrr_is_host_squad_se`; creature test is `xrr_is_host_creature_se` | by code |
| G1-D5 | DAO §5b | host fires vanilla `npc_on_item_take`; every mod benefits free | host fires `xrr_on_peer_item_take` (Lua, before the transfer); each consumer patches in | by code; why in package I's take-seam ledger |
| G1-D6 | DAO §6.2 | nil-draftsman global dedupe fallback | none; DAO only dispatches with a draftsman | by code (no defect) |
| G1-D7 | DAO §7 | MCM parity deferred, no code | `xrr_mcm_authority.script` declares `drx_da` host, 3 keys local | by code |
| G1-D8 | DAO §5a | `_G.alife_release` refuses every host-owned id on a peer | forwards non-creature, non-squad ids as `RequestEntityDespawn` inside `PeerChainWindow()` | by code |
| G1-D9 | DAO §10, `SUPPORT_STATUS.md` | wire values `0xB2`, `0xB3` | rows carry no wire value | by code (cite names) |
| G1-D10 | `SUPPORT_STATUS.md` DAO row | lifecycle host-only "via ZONE_STATE"; "user-verified per baseline #5" | lifecycle host-only via the patch NOPs + ownership gate; DAO flicker gate never run per the design | wording by code; **OPEN** — what "baseline #5" verified (ask user) |
| G1-L1 | Living Fire header, README | proposed | merged, PR 88, proto 116 | by history |
| G1-L2 | LF §2.5 | skipped Prometheus hit returns untouched | zeroed and healed (`power = 0`, `set_health_ex(1)`) | by code |
| G1-L3 | LF §3.3 | zones ride the seed; `s_host_seeded` records saveable only | no seed; cut + creation rows keep unsaved zones; `s_host_seeded` gone | by code |
| G1-L4 | LF §3.3 item 2 | `xrr_world_seed_forget` in the non-creature branch | called before the creature test; clears SE-mutation state only | by code |
| G1-L5 | LF §3.3 | stale release tombstones replayed to joiners; follow-up owed | no released-static replay exists | by code (moot) |
| G1-L6 | LF §4.2(a) | runtime explosive rides `ITEM_SPAWN` at net spawn; `JOIN_EXPLOSIVES_AUTH` skips runtime mints | saveable → creation row, unsaved → `ITEM_SPAWN` at online edge; `JOIN_EXPLOSIVES_AUTH` gone | by code |
| G1-L7 | LF Mod | modlist lines 460 / 139 | 462 / 141 | by file |
| G1-L8 | memory note | "non-saved zones on the seed (2)" | no seed | by code |
| G1-L9 | LF §2.5 vs §7 | D1 for the peer "reopened" (§2.5) / "confirmed" (§7) | code: real death for both | **OPEN** — ask user to confirm D1 stands |
