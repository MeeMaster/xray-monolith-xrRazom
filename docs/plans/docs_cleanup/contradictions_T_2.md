# Contradictions: `docs/audits/upstream_delta_2026-08-27.md` vs HEAD (package T, item 2)

Each entry: doc says / code does, with an anchor. All are settled; none needs the user to decide.

1. **Cherry-pick framing.** Doc says "Nothing merged yet … this is a cherry-pick from MT onto develop".
   The tree says every named commit is an ancestor via full release merges up to `91ae14ff9`.
   `docs/mt/decisions.md` records release-by-release merges and no cherry-picks, and `develop` is
   frozen.
2. **Avatar side of the enemy bias.** Doc says it is unverified whether host NPCs classify peer
   avatars on the NPC side. Code: `enemy_manager.cpp` `CEnemyManager::evaluate` tests
   `smart_cast<const CActor*>`, and `CXrrPeerAvatar` is a `CActor`, so it lands on the **actor** side
   (900). The branch comment says so (`8f0b48544`).
3. **Restrictor rework.** Doc says "our vendored `aaaa_script_fixes_mp.script` still carries the slow
   version (`iterate_nearest`)" and "don't cherry-pick verbatim, re-derive". Code: the upstream
   registry version arrived verbatim through the merges (`db_online_monsters`,
   `track_monsters_on_spawn` / `_on_destroy`, `anomaly_restrictor_update`). The id-keyed live-ref
   concern is withdrawn in `known_defects.md` ("Not a defect / withdrawn": unconditional
   `_G.CGameObject_NetDestroy` in `CGameObject::net_Destroy`, per-load VM).
4. **`visible_object()` guard.** Doc says "still unguarded anywhere upstream: `visible_object()`".
   Code: `visual_memory_manager.cpp` `CVisualMemoryManager::visible_object` starts with
   `if (!m_objects) return nullptr;` (upstream `cd26398aa`, arrived through the merges).
5. **`25c89953c` "superseded".** Doc says it is superseded by our broader `46937320f`. Code has both:
   `ai_stalker.cpp` `CAI_Stalker::net_Relcase` clears `m_best_item_to_kill`, and
   `ai_stalker_fire.cpp` `CAI_Stalker::OnItemDrop` clears it too. They complement each other; neither
   replaces the other.
6. **Companion gamedata baseline.** Doc says the repo-root `gamedata/` is byte-identical to the merge
   base, with zero local edits. History says our own commits now touch it, e.g. `3957c0eef`
   (`callbacks_gameobject.script`) and `8f0b48544`, alongside third-party bus-series commits.
7. **Busyhands risk.** Doc says `6992a1bca` is an "unfixed pack risk" and asks whether `release`
   mutates the iterated vector. Code: `alife_trader_abstract.cpp` `add_offline_impl` iterates the
   switch manager's `m_saved_chidren` copy by `const&`. `CALifeSimulatorBase::release` never touches
   that copy and cannot re-enter `remove_online`. The removed `--i; --n;` was what skipped the last
   child. The upstream follow-up `cec3db858` added `remove_non_alife_controlled_predicate`.
   Documented in `docs/engine/alife-objects-ids.md`. Not a defect.
8. **Band-aid `53c875c4c`.** Doc says `48fb2b417` is the structural version of our band-aid (a manual
   `CollisionDamageInfo()->Reinit()` in `UpdateObjectBox`). The tree no longer has the band-aid
   (removed in `2ba460f3a`); the structural `CPHSimpleCharacter::HitCallback` is in. There is no
   duplicate mechanism.
9. **`ddd53796f` collision.** Doc says root-scope `![ammo_base] k_ap = 0.0` "collides head-on with any
   GAMMA ballistics mod declaring the same override". The GAMMA mods dir has no `![ammo_base]`. GBOOBS
   and CQC redefine `[ammo_base]` without `k_ap`, and `WeaponAmmo.cpp` reads `k_ap` with an
   unconditional `r_float`, so the DLTX supplies a missing key. No collision.
10. **Burer nit.** Doc says to write the guard as `selected_object && selected_object == …` while
    taking `fedfc5f89`. Code: `burer_state_attack_tele.h` `CStateBurerAttackTele::remove_links` still
    has the bare `==`. The nit was not applied. Cosmetic; drafted as an optional U30 in the ledger.
11. **"Report upstream".** Doc says to report the `CEnemyManager` merge bug upstream. Project rule: agents never
    contact upstream. Fixed locally in `8f0b48544` (`CEnemyManager::CEnemyManager`).
