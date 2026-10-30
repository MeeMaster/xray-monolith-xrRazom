# Contradictions: W2, xrr_remote_authored_predicates.md

| # | Source | Doc says | Code does (anchor) | Settled? |
|---|---|---|---|---|
| RA1 | source header; `docs/README.md` (both rows) | "§7 fixes are open" | all built: `CExplosive::SetInitiator` latch, `xrr_send_grenade_throw` host-only, `CAI_Stalker::Die` peer-world return, `xr_logic.try_switch_to_another_section` wrap (`xrr_patch_client.script`), no gate in `ai_trader.cpp` | yes, by code; source's own §7 body agrees with code |
| RA2 | source §7 | stale comments fixed | two remain: `CEntityAlive::Die` (`entity_alive.cpp`) and `mirror_corpse_at` (`sync/xrr_corpse_sync.cpp`) still name "the corpse set" | yes, by code |
| RA3 | source §3 | `on_mirror_died` clears the lean override | no lean-override state exists in `src/xrGame` (`MirrorRegistry::on_mirror_died`) | yes, by code |
| RA4 | `guides/world_sync_creatures.md` §MirrorRegistry | RA users: Bolt, Weapon, entity_alive, GameObject, InventoryOwner; `_or_corpse` users: Missile, ShootingObject, Explosive | RA also in `WeaponRG6.cpp`, `WeaponMagazinedWGrenade.cpp`, `xrr_possession.cpp`; `CEntityAlive::Die` uses `_or_corpse`; `alife_trader_abstract.cpp` uses `_or_corpse_se`; Explosive also latches `m_xrr_remote_initiator` | yes, by code (guide incomplete) |
| RA5 | source §3 predicates table | `xrr_is_remote_authored` has a server-entity form | object-only (`xrr_is_remote_authored`, `MR`); only `xrr_is_remote_authored_or_corpse_se` / `_at` have one | yes, by code |
| RA6 | source §5.1 | `CustomMonster.cpp` NET-queue sites: PW | `xrr_peer_world_live(this)` (`CCustomMonster::UpdateCL`) | yes, by code |
| RA7 | source §5.4 | bulk accept: RA via `resolve_obj`, else HC(se) | object-first `xrr_is_npc_mirror(obj)` + `CCustomMonster` cast; `xrr_host_creature_at` only for the offline position write (`xrr_mirror_apply.cpp`) | yes, built differently |
| RA8 | source §2 | avatar server entity is actor-class "(inferred)" | `CSE_ALifeCreatureActor` (`object_factory_register.cpp`) | yes, by code |
| RA9 | `docs/gamma/HOOK_SURFACE.md`, `docs/gamma/nito_pack_triage_2026-09-21.md` | name `xrr_is_mirror_npc` | function gone; `xrr_is_npc_mirror` / `xrr_peer_world` | yes, by code (package G) |
| RA10 | memory `project-retire-mirror-set` vs source §9 | never-tested: loot UI, psy phantoms, corpse offline/online, story-NPC logic refusal, GAMMA | §9 rows "host avatar throw/bolt/fire", "thrower killed mid-fuse", "same-level reload" appear in neither the memory nor a harness test header | no — ask user |
