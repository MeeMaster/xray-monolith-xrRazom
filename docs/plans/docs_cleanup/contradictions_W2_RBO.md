# Contradictions: W2, xrr_mirror_register_before_online.md

Detail and anchors in `xrr_mirror_register_before_online.md` (this folder). All settled by the code;
the current `world_sync_creatures.md` is not wrong on any of them.

| # | Source | Doc says | Code does (anchor) | Settled? |
|---|---|---|---|---|
| RBO1 | design §5.3 | First onlines wait for `JOIN_BULK_COMPLETE` (`m_never_onlined`) | No such hold or set; `MirrorRegistry::drain_pending_mirror_spawns` (`mirror/xrr_mirror_spawn.cpp`) gates on precache, claim, slots, budget only | yes (superseded by rows) |
| RBO2 | design §5.1a/§5.3 | Drain skips onlining an id that is `xrr_release_in_flight` | `slots_ready` → `xrr_client_slots_clear` (`sync/xrr_entity_release.cpp`), 5 s escape | yes |
| RBO3 | design §5.3 | Registered corpse: only `can_switch_online(true)`, a-life onlines it | Corpses go through `reonline_mirror` (direct `switch_online`) with slot wait and budget | yes |
| RBO4 | design §5.6, memory | Join kind=Npc sets land on the offline CSE, id-matched (`reconcile_cse_items`) | No join sets exist; `refresh_from_rows` reconciles children by id on re-online | yes |
| RBO5 | design §5.1a (rev 6) | `xrr_live_object` = net_Find minus destroyed, in-flight, section mismatch | net_Find minus `getDestroy()` minus `xrr_server_entity_lost` (`sync/xrr_entity_release.cpp`) | yes |
| RBO6 | design §5.3, §8 | `MirrorSpawn: host → client` = first online, `MirrorReOnline` = re-online | `MirrorSpawn: host=…` avatar-only; every creature online logs `MirrorOnline` | yes |
| RBO7 | design §5.1a, §8 | `mirror claims last world entry`, `ADOPT-OVER-RELEASED` logs | Neither string exists in `src/` | yes |
| RBO8 | design §5.6 | The 120 s defer keeps join sets' `attached` state | `attached` before the client object rides a row flag (`xrr_queue_client_flags`, `sync/xrr_item_facts_peer.cpp`); 120 s defer only for `ITEM_SPAWN` into an awaiting holder (`xrr_defer_child_props`, `sync/xrr_container_sync.cpp`) | yes |
| RBO9 | memory note | Open: item adopts still mint; dead-before-online set parks; duplicate join sets (#92) | All three gone: `spawn_copy` claims or creates nothing; no join sets exist | yes |
