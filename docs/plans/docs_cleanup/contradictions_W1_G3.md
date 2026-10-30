# Contradictions: package W1, group G3 (ids and restrictors)

| Id | Ledger | Doc says | Code does | Status |
|---|---|---|---|---|
| SI1 | xrr_shared_id_space.md | Lease shipped at 2048, refill at 25 % / 50 % | `LEASE_INITIAL = 512`, `REFILL_AT = LEASE_INITIAL / 2` (`core/xrr_id_space.*`) | settled (item_sync already says 512) |
| SI2 | xrr_shared_id_space.md | The lease rides `LOAD_LEVEL` (earlier `CLIENT_READY`) | First lease in the `WORLD_CREATE` head (`host_mint_lease_inline`); `ID_LEASE_GRANT` for refills and the `CLIENT_READY` fallback | settled; two code texts still say LOAD_LEVEL (comment rows) |
| SI3 | xrr_shared_id_space.md | `CLIENT_READY` reports a virgin frontier; host mints above it with a bounded `tfGetID` | No frontier field, no bounded overload; plain `PerformIDgen(u16(-1))` in `host_mint_into_lease` | settled |
| SI4 | xrr_shared_id_space.md | Statics match because both build all.spawn; `STATIC_LIVE_SET`, `[spawn]` sweep, `WORLD-BUILD DIVERGENT` guard it | Peer builds only creature spawn points (`xrr_peer_build_begin`), registers the host's rows; the three guards are gone; HELLO spawn fingerprint survives | settled |
| SI5 | xrr_shared_id_space.md | §6 mint-site table (world_items, heli, mirror weapon / npc inventory / torch mints) | Files or mints gone; all host-object spawns claim (`xrr_claim_host_id`) | settled |
| SI6 | xrr_shared_id_space.md | Drop lease records at `xrr_on_alife_load` | Re-taken in the rebuilt generator (`host_reserve_lease_records_after_load`) | settled |
| SI7 | xrr_shared_id_space.md | Creatures keep the sync-uid | Creatures adopt host ids; no uid maps | settled |
| SI8 | xrr_static_id_table.md | Implemented and verified (header, README) | No table code remains; replaced by the cut (`1238a7dce`) | settled: SUPERSEDED |
| SI9 | xrr_static_id_table.md | Supply guard exists because static ids no longer depend on order | Same guard, reason now "the rows carry the contents" (`alife_object.cpp`) | settled |
| SI10 | xrr_static_id_table.md | (code comment) peer stalker inventory "via ALIFE_NPC_INVENTORY", actor "reconciled from the LOAD_LEVEL bundle" (`CSE_ALifeHumanAbstract::spawn_supplies`) | No such slot; rows carry inventory; gear rides `WORLD_CREATE` | settled; wrong comment listed |
| SI11 | peer_local_minting_audit_2026-09-13.md | `xrr_adopt_host_id` logs `minting identity-less` and its callers spawn anyway (11 sites) | Silent `u16(-1)`; only gear restore still mints identity-less; 6 sites refuse via the claim, 4 are gone | settled |
| SI12 | peer_local_minting_audit_2026-09-13.md | Host promote failures fall back to a fresh spawn | `xrr_promote_leased_id` adopts a free id or refuses; put / sell do nothing on refusal | settled |
| SI13 | xrr_host_authoritative_restrictors.md | (guide) "Restrictor logic runs only on the host" | Local restrictors run on every machine; a peer runs the replicated section's scheme `update` | settled: guide wrong |
| SI14 | xrr_host_authoritative_restrictors.md | `create_squad` suppression flag deleted in Phase 1 | Still present, restored by `42dff447d` for physics-object logic (Phase 3 unbuilt) | settled |
| SI15 | xrr_host_authoritative_restrictors.md | Keep the `self.loaded = false` forcing in `xrr_patch_client` | No such forcing; RL classifies in `initialize` for loaded restrictors | settled |
| SI16 | xrr_host_authoritative_restrictors.md | Restrictor ids match via all.spawn; mod-spawned restrictors unsupported | Restrictors are host rows / creation rows at host ids | settled |
| SI17 | xrr_host_authoritative_restrictors.md | Restrictor sections join through `JOIN_INTERACTABLES` | That bulk carries campfires only; sections come from the row's `client_data` | settled |
| SI18 | xrr_host_authoritative_restrictors.md | Local = no `%` block (§4.2) | Local = every effect machine-only or a local info (`block_is_shared`), incl. `sr_teleport` | settled (§10 already corrected it) |
| SI19 | xrr_host_authoritative_restrictors.md | A mod's `FX` row is kept whether or not the mod is installed | `stop_cam_effector` row only when `utils_slht.script` exists | settled as intent; low-risk code_issues row K3 |
| SI20 | xrr_host_authoritative_restrictors.md | Arena loadout create goes through `xrr_create_direct` on a peer | Goes through the gated `create` (actor parent exempt); `xrr_create_direct` only for `level_changer` | settled |
| SI21 | xrr_host_authoritative_restrictors.md | (scope §6 Q row) news scope keyed on `relayed_restrictor()`? | Doc never names it; `patch_pick_news` keys on `storage_of(npc).xrr_local == false` | settled: no contradiction |
| SI22 | memory_W1_restrictors.md | Three follow-ups "never built or run" | On develop-mt, so built with every later build | "built": settled; "run": OPEN-ask-user |
| SI24 | xrr_shared_id_space.md | (guide) "The claim" caller table lists eight callers | The squad row (`xrr::squadrows` `create`, `sync/xrr_squad_rows.cpp`) also claims via `xrr_host_row_claim_id`, Wait → park | settled: guide incomplete |
| SI23 | xrr_host_authoritative_restrictors.md | §8: a peer avatar walking into a level changer "probably" pops the host's prompt; unverified | `CLevelChanger::feel_touch_contact` / `feel_touch_new` accept any alive `CActor`, avatars included; no guard | OPEN-ask-user (has it been seen? silent-mode changers would send `M_CHANGE_LEVEL` for the host) |

## Proposed code_issues rows (Found by = W1)

| Issue | Where | Status | Found by |
|---|---|---|---|
| K1: a peer avatar touching a level changer on the host may trigger the host's transition (silent mode: `M_CHANGE_LEVEL`; otherwise the travel prompt every 5 s) — the changer accepts any alive `CActor` | `level_changer.cpp` `CLevelChanger::feel_touch_contact`, `feel_touch_new`, `update_actor_invitation` | suspected, static read only; flagged unverified by the restrictor design §8 | W1 |
| K2: a peer `alife_create` of a `level_changer` section goes through the ungated `xrr_create_direct`: a peer-local object at a lease id no channel announces, and a duplicate if the host's copy arrives as a creation row | `xrRazom/gamedata/scripts/xrr_patch_client.script`, `_G.alife_create` shim | suspected, low: no base-game caller found, mod callers unknown | W1 |
| K3: `stop_cam_effector` joins the sorted `FX` table only when `utils_slht.script` exists, so a host and peer that disagree on New Storylines number every later `RESTRICTOR_EFFECT` code differently | `xrRazom/gamedata/scripts/xrr_patch_new_storylines.script` (file scope) + `xrr_patch_restrictor_logic.script` `apply` | low: the config fingerprint likely rejects such a pair | W1 |
