# Ledger: docs/designs/architecture/xrr_remote_authored_predicates.md

Package W2, target `docs/guides/world_sync_creatures.md` §MirrorRegistry; secondary
`docs/engine/actor-avatar-npc.md` (per-site engine gates). Also checked: memory note
`project-retire-mirror-set.md`. `MR` = `src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp`;
`BR` = `src/xrGame/xrRazom/core/xrr_engine_bridge.h`. Engine paths relative to `src/xrGame/`.

## 1. Verdict

**FOLD → `guides/world_sync_creatures.md` §MirrorRegistry (+ engine-site facts → `engine/actor-avatar-npc.md`). No TRIM remainder.**
Changed from the scope's TRIM. Every stage (1a, 1b, 2, 3) and every §7 fix is in the tree (PR 98,
merge `ff958d579`): the grenade-provenance latch, the host-only NPC grenade relay, the `CAI_Stalker::Die`
ammo skip, the peer corpse logic-switch refusal, the `ai_trader.cpp` site removal, and the comment
sweep (two stale comments survive, §8). The source's own header ("the §7 fixes are open") and both
`docs/README.md` rows contradict its §7 body and the code. Most of the §3 model is already in the
guide's §MirrorRegistry; the fold is the residual mechanism + decisions + engine-site list, not a
rewrite. Nothing is left to keep as a proposed doc.

## 2. Facts to fold

Model (guide §MirrorRegistry):
- **No membership sets remain.** `MirrorRegistry` has no `m_client_ids` / `m_corpse_ids` /
  `m_never_onlined`, no `move_to_dead`, no `client_ids()`; avatars are not added to it
  (`XrrNetManager::register_player_dummy`). **[in-guide: MirrorRegistry]**
- **Peer-world flag** `xrr_peer_world()` (`MR`, file-static): set by `xrr_peer_world_begin` from
  `xrr_on_alife_load` when `xrr_is_peer_session()` (`MR`; called from `alife_update_manager.cpp`), cleared by
  `xrr_peer_world_end` from `XrrNetManager::on_level_objects_removed` (`net/xrr_net_level_change.cpp`), which
  also clears the shadow set. Begin also clears the squad-rows state (`xrr::squadrows::clear`).
  **[in-guide]** set/clear; shadow-set clear with the flag **[missing]**.
- **Why the flag, not `xrr_is_peer_session()`**: the session goes false at disconnect, before the
  level's objects are destroyed; an un-gated mirror in that window runs AI with no driver. Also: under
  the class rule an object waiting for its `GE_DESTROY` after a release stays gated until destroyed.
  **[in-guide]** first half ("outlives the session"); destroy-window half **[missing]**.
- **`xrr_peer_world_live(e)`** = flag && `g_Alive()` && `e->ID()` not the host-death id (`MR`). Creature-class
  gates use it where a corpse must still run (binder tick, auras, sound callback, anim). **[missing]** from
  the guide; **[engine-doc: What a mirror still runs]** names it.
- **`xrr_is_npc_mirror(o)`** = flag && (`CLS_ID == CLSID_AI_CROW` || `cast_custom_monster()`), alive or dead
  (`MR`); comment in `BR` ties it to `xrr_creature_is_mirrored`. **[in-guide]**
- **`xrr_is_host_creature_se(se)`** = flag && `xrr_creature_is_mirrored(se)` (`sync/xrr_online_bulk.cpp`:
  parentless creature abstract, not `CSE_ALifeCreatureActor`, not `CSE_ALifeCreaturePhantom`) && not a task
  shadow. The avatar is excluded by the actor term: its CSE is `CSE_ALifeCreatureActor`
  (`object_factory_register.cpp`, `ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor, CLSID_XRR_PEER_AVATAR, …)`).
  `xrr_creature_rides_rows` is `xrr_creature_is_mirrored` minus crows and spec-object monsters — the one
  shared classifier the design asked for. **[in-guide]**; avatar-CSE fact **[missing]** (minor).
- **Wire-id forms** (`MR`, declared in `mirror/xrr_mirror_registry.h`): `xrr_host_creature_at(id)` (record at the
  id, alive or dead) and `xrr_live_host_creature_at(id)` (object's `xrr_peer_world_live` when online, else the
  record's `g_Alive()` — the record's health can trail the object's). These are what most xrRazom id sites
  call (`xrr_rpc_alife.cpp`, `xrr_mirror_spawn.cpp`, `xrr_mutant_loot_sync.cpp`, `xrr_pda_role.cpp`, …).
  **[missing]** (guide says only "g_Alive() on the object, else the record's health").
- **Remote-authored family** (`MR`):
  - `xrr_is_remote_authored(o)` = avatar class (`CLS_ID == CLSID_XRR_PEER_AVATAR`) || (npc mirror && live). No
    server-entity form.
  - `xrr_is_remote_authored_or_corpse(o)` = avatar class || npc mirror; `_se(se)` = avatar `m_tClassID` ||
    `xrr_is_host_creature_se`; `_at(id)` = object when `net_Find` resolves, else the server entity.
  - `xrr_script_health_write_refused(id)` uses `_or_corpse` on the object. `MirrorRegistry::resolve_obj` is
    `_or_corpse` on `net_Find`.
  **[guide-wrong: lists RA users as Bolt/Weapon/entity_alive/GameObject/InventoryOwner and `_or_corpse` users as
  Missile/ShootingObject/Explosive — incomplete, see §5 C4]**
- **Avatar term = class, not `PlayerDummyRegistry`**: `end_session` clears the registry while avatar objects live
  on; the class also needs no `g_actor` and holds between `release_player_dummy` and `GE_DESTROY`.
  **[in-guide]** first reason only; the other two **[missing]** (optional).
- **Task-shadow set** (`MR`): `xrr_create_task_shadow` (bound as `XrrAlife():CreateShadow`, `net/xrr_net_script.cpp`
  `lua_alife_create_shadow`) arms a file-static RAII flag around `CALifeSimulator::spawn_item`;
  `xrr_task_shadow_on_added` (called by `xrr_on_alife_object_added`, `sync/xrr_creation_rows.cpp`, from
  `CALifeSimulatorBase::register_object` right after `objects().add`, `alife_simulator_base2.cpp`) takes the
  first record, pins it (`can_switch_online(false)`, `flCanSave` off) and adds it to the set; `spawn_item`
  registers the shadow before its supplies. Any class can be a shadow (item, box, zone). Forgotten by
  `xrr_task_shadow_forget` from `xrr_on_alife_entity_release` (`sync/xrr_alife_send.cpp`, called from
  `alife_simulator_base.cpp`) on any release path. The RAII disarm matters: left armed, the next host
  creature would be taken for a shadow. Lua caller: `xrr_net_client.xrr_create_shadow_npc`.
  **[in-guide]** summary; arm-scope + any-class + why-RAII **[missing]**.
- **Why the shadow set exists**: shadows carry the same pins as an adopted host row, so without it they
  would read as host-owned and the peer's own release of them would be refused (`host_owns`,
  `sync/xrr_entity_release.cpp`; also `xrr_is_host_squad_se` excludes shadows). **[missing]**
- **Host-death guard** `XrrHostDeathScope` / `xrr_host_death_in_flight(id)` (`mirror/xrr_mirror_registry.h`,
  `MR`): one file-static `u16`, saved/restored by the scope. Wraps every host-driven `Die()`: `NPC_DIED`
  (`net/xrr_rpc_alife.cpp`, `CEntityAlive` and crow branches) and the setup drain's two dead-on-join sites
  (`MirrorRegistry::drain_pending_mirror_setups`, `mirror/xrr_mirror_spawn.cpp`). `xrr_on_entity_die` /
  `xrr_on_crow_die` (`sync/xrr_alife_send.cpp`) send `PEER_NPC_KILLED` only for an npc mirror outside the
  scope. **[in-guide]** basic; why-a-`u16`-not-a-bool **[missing]** (Decisions).
- **`PEER_NPC_KILLED` stays for real local deaths**: a peer Lua `kill()` and a peer-shot crow (`CAI_Crow::Hit`
  not relayed; `xrr_on_crow_die` also runs `on_mirror_died`). Host handler (`dispatch_one`, `PEER_NPC_KILLED`
  case, `net/xrr_rpc_alife.cpp`) refuses a non-resolving (offline), dead or invulnerable victim and kills it
  with the sender's avatar as killer. **[missing]** (guide / npc_mirror_sync — writer picks).
- **`on_mirror_died(id)`** (`MR`) clears torch light, `m_weapons`, `m_script_anims`, `m_last_flags`, monster-ability
  state; no membership. Callers: `NPC_DIED` before its `Die()`, both setup-drain dead sites,
  `refresh_from_rows` on a dead row, the crow's local death. Runs before `Die()` (not inside
  `xrr_on_entity_die`, which runs after `inherited::Die` and the Lua `eDeath`). **[in-guide]** existence +
  "first"; field list **[missing]** (optional).
- **Liveness through a host-driven `Die()`**: every live check reads dead inside the scope, so
  `CAI_Stalker::Die` and the `InventoryOwner` callbacks fired from `SetSlotsUseful(false)` see a corpse
  before `CEntity::Die` sets health. **[in-guide]** (short form).
- **Class rule is a contract; failure mode = frozen local creature** (a mod's `level.spawn_item` of a monster
  section on a peer). **[in-guide]**
- **Avatar state lives in the player module** (stage 1b): detector, use-anim prop, local bolt mint and the
  setup drain's avatar step are `CXrrPeerAvatar` members/methods (`ensure_detector`, `ensure_prop`,
  `mint_local_bolt`, `on_mirror_setup`, `player/xrr_peer_avatar.h`); `DeferredPlayerEquipped` is in
  `PlayerDummyRegistry` (`player/xrr_player_dummy_registry.h`). **[missing]** (belongs in player_sync if
  anywhere; low value).

§7 fixes (all built):
- **Grenade provenance latch**: `CExplosive::SetInitiator` sets `m_xrr_remote_initiator` when
  `xrr_is_remote_authored_or_corpse_at(id)` while the initiator still resolves; `CExplosive::xrr_remote_initiator()`
  = latch || live lookup. Read by the frag `SendHits` gate (`CExplosive::Explode`) and the blast-to-actor gate.
  Needed because `CExplosive::net_Relcase` resets the initiator to the explosive once the thrower's object is
  destroyed. Callers covering every launcher round: `Grenade.cpp`, `WeaponRG6.cpp`, `WeaponRPG7.cpp`,
  `WeaponMagazinedWGrenade.cpp`, and the grenade replay drain (`mirror/xrr_mirror_spawn.cpp`
  `explosive->SetInitiator(e.initiator_id)`); `HelicopterWeapon.cpp` marks directly via
  `xrr_mark_remote_initiator`. Host-side consequence: a peer that disconnects during its grenade's fuse leaves
  the host's copy inert. **[missing]** everywhere (writer picks guide vs player_sync vs engine doc).
- **`xrr_send_grenade_throw`** (`sync/xrr_grenade_send.cpp`) returns unless host. **[missing]** (minor).
- **`CAI_Stalker::Die`** (`ai/stalker/ai_stalker.cpp`) returns after `SetSlotsUseful(false)` in a peer world: the
  host destroys a corpse's ammo and peers get `ITEM_REMOVE`; the mirror's own pass would follow its active
  slot and send `GE_DESTROY` straight to the local server. **[missing]** (engine-doc candidate).
- **Peer corpse logic refusal**: `xr_logic.try_switch_to_another_section` wrap (`xrr_patch_client.script`)
  returns false while `XrrIsConnected()` when `db.storage[id].stype` is stalker or mobile; traders
  (`stype_trader`) keep theirs. **[in-guide: What keeps a mirror passive]**
- **`ai_trader.cpp`** carries no xrRazom gate (the trader is a `CSE_ALifeTrader`, never a creature). Nothing to fold.

Engine sites (→ `engine/actor-avatar-npc.md`; tag per site):
- Creature-class `xrr_peer_world()` (corpses included): `CAI_Stalker::Hit` / `CBaseMonster::Hit` relay
  (**[engine-doc: Before-hit callbacks]**), `CAI_Stalker::shedule_Update` AI cut (**[engine-doc]**),
  `OnItemTake/OnItemDrop` planner skip (`ai_stalker_fire.cpp`) **[missing]**, `CCustomMonster::invulnerable`
  setter refused (`CustomMonster_inline.h`) **[missing]**, `CObjectHandler::weapon_bones` trusts synced
  `strapped_mode` (`object_handler.cpp`) **[missing]**, poltergeist `update_schedule` skip, zombie fake death
  refused, psy-dog phantom `net_Spawn`/`Hit` **[missing]** (monster-abilities section may own them).
- Creature-class `xrr_peer_world_live(this)` (live only): `CCustomMonster::shedule_Update` return + NET queue
  handling (**[engine-doc]**), `CBaseMonster::UpdateCL` mirror anim pair, `CBaseMonster::shedule_Update`
  auras-only, `GetCurrentEnemy` (`base_monster_script.cpp`), poltergeist `m_pp_factor`, monster sound callback
  (`base_monster_feel.cpp`), stalker animation manager sites **[missing]** each, except CustomMonster.
- Generic RA (live): `CGameObject::shedule_Update` binder (**[engine-doc]**), `CEntityAlive::shedule_Update`
  (**[engine-doc]**), `CInventoryOwner` five Lua item callbacks **[missing]**, `CBolt::Throw` **[missing]**,
  `CWeapon::CheckForMisfire` (**[engine-doc]**), `WeaponRG6` / `WeaponMagazinedWGrenade` `firer_is_mirror`
  (**[engine-doc]** RG6 only).
- Generic `_or_corpse`: `CEntityAlive::Die` relation `KILL` skip, `CMissile::spawn_fake_missile` and
  `CMissile::Throw`, `CShootingObject::SendHitAllowed`, `CExplosive` (above), `alife_trader_abstract.cpp`
  keeps a `!can_save` child for `_or_corpse_se` **[missing]** each; `xrr_script_health_write_refused`
  **[engine-doc: Scripted health writes]**.
- `CWeaponSSRS::UpdateCL` skips `SyncRockets` for `xrr_is_npc_mirror(H_Parent())` (not from this design;
  SSRS work). **[missing]** (optional).
- Engine doc has no single place naming the predicate family / when to use which; its "What a mirror still
  runs" one-liner is the only statement. **[missing]** — a short table belongs there (or the guide), not both.

Lua (§3, built):
- `IsMirror` / `IsMirrorOrCorpse` bindings gone (no hit in `xrr_net_script.cpp`, any `*.script`, tools).
  Replacements in place: `xrr_patch_client` binder `net_spawn` wrap uses `XrrIsConnected()`; the psy-phantom
  loop uses clsid tests + skips `db.actor`; `OnPlaySound` anchors to `level.object_by_id(np_id)` unless it is
  `db.actor`; `resolve_live_target` uses `xrr_is_host_owned` (= `host_owns`, `xrr_is_host_owned_entity`,
  `sync/xrr_entity_release.cpp`) then a local-item fallback. **[engine-doc: Sounds]** for `OnPlaySound`; rest
  **[in-guide]** / not needed.

## 3. Decisions worth keeping

- A flag + class rule instead of a list: on a peer every `CCustomMonster`/`CAI_Crow` is the host's; peer-local
  creatures are only its actor, task shadows (never objects), psy-field phantoms (`CPhantom`, not
  `CCustomMonster`) and traders (not creatures). **in guide.**
- The flag's lifetime is the level's objects, not the session. **in guide.**
- Avatar term from the class, not `PlayerDummyRegistry`. **in guide** (one reason).
- Host-death guard is one `u16`, not a bool: a kill a `Die()` triggers (Lua `eDeath` calling `kill()`) goes
  through async `GE_DIE` and lands outside the scope, correctly a local kill. **missing.**
- `on_mirror_died` runs where `move_to_dead` ran, before `Die()`, not in `xrr_on_entity_die` (after
  `inherited::Die` and Lua `eDeath`). **missing.**
- Shadow release hooked on the a-life release, not on Lua `release_shadow`, so every path reaches it; clearing
  with the flag bounds a leak to one level. **missing.**
- Corpse = still the host's: ownership/authorship gates cover corpses; only what needs a live body asks
  liveness. **in guide.**
- `GameObject.cpp` binder gate and `CustomMonster.cpp` shedule gate move together (both live-only): cutting
  either on a corpse breaks peer mutant looting (`bind_monster` dead branch installs the `use_object` loot
  callback). **in engine-doc** (half: "A corpse's binder ticks"); the pairing **missing**.
- `entity_alive.cpp` condition skip relies on the above-zero health floor (hit echo parks at `EPS`, bulk never
  streams a dead creature, scripted health writes refused). **missing**; engine-doc's Hit-and-death-order
  covers the echo floor only.
- No Lua compatibility alias for `IsMirror`: nothing out of tree called it. **missing** (could go in lua_api
  history-free as "not provided").

## 4. Open items

| Item | Still open in code? | Home |
|---|---|---|
| Local-kill window: a Lua-killed or peer-shot mirror reads dead from its own health a round trip before `NPC_DIED`; peer corpse drag (`xrr_corpse_sync.cpp`, `!xrr_peer_world_live` test) sends `CORPSE_DRAG` for an NPC still alive on the host, and `ENTITY_OFFLINE` is refused for it (`xrr_offline_mirror`). If the host refuses the kill, the peer keeps a corpse of a live NPC | yes (no code addresses it) | guide Known gaps |
| Possession spike move walks every `xrr_is_remote_authored` object near the actor, avatars included (`xrr_possession.cpp`); design asked "check whether that is wanted" | yes, unresolved | ask user / code_issues_to_revalidate (low) |
| `level.spawn_item` stays ungated: a peer-spawned creature of a mirrored class freezes | yes, by design | guide (already as the contract) |
| A new a-life boot path must pass `xrr_on_alife_load` or mirrors run un-gated | standing constraint | guide Decisions |

## 5. Contradictions

- **C1 Status.** Source header + `docs/README.md` (both rows): "§7 fixes are open". Source §7 body + code: all
  built (see §2). Settled by code.
- **C2 Stale comments "fixed".** §7: stale comments fixed. Code: two remain (§8). Settled by code.
- **C3 `on_mirror_died` clears a lean override.** Design §3. Code: no lean-override state exists anywhere in
  `src/xrGame` (grep). Settled: the state is gone; nothing to clear.
- **C4 Guide predicate lists incomplete.** Guide §MirrorRegistry: RA = Bolt/Weapon/entity_alive/GameObject/
  InventoryOwner; `_or_corpse` = Missile/ShootingObject/Explosive. Code: RA also `WeaponRG6.cpp`,
  `WeaponMagazinedWGrenade.cpp` (and `xrr_possession.cpp`); `entity_alive.cpp` uses both (`shedule_Update` RA,
  `Die` `_or_corpse`); `alife_trader_abstract.cpp` uses `_or_corpse_se`. Explosive entry omits the latch. Settled by code.
- **C5 `xrr_is_remote_authored` server-entity form.** Design §3: RA has an object form "or the server-entity form
  when no object exists". Code: plain RA is object-only; only `_or_corpse_se` / `_or_corpse_at` have one. Settled by code.
- **C6 §5.1 `CustomMonster.cpp` NET-queue sites "PW".** Code: `xrr_peer_world_live(this)`. Settled by code.
- **C7 §5.4 bulk accept "RA: resolve_obj, else HC(se)".** Code (`xrr_mirror_apply.cpp`): object-first,
  `xrr_is_npc_mirror(obj)` + `CCustomMonster` cast; `xrr_host_creature_at` only for the offline position write.
  Avatars are not accepted there (they go by `PLAYER_STATE`). Built differently (commit "npc bulk classifies an
  online entry by its object"). Settled by code.
- **C8 §2 avatar CSE "inferred".** Code: `CSE_ALifeCreatureActor` (`object_factory_register.cpp`). Settled.
- **C9 Stale outside W2.** `docs/gamma/HOOK_SURFACE.md` and `docs/gamma/nito_pack_triage_2026-09-21.md` still
  name `xrr_is_mirror_npc` (gone). For package G. Settled by code.

## 6. Test status

- Source header: "stages 1–3 implemented". README: "Stages 1–3 in the tree and tested in-game".
- Memory `project-retire-mirror-set`: "All 7 harness tests pass, host + peer, on the final build." Never tested:
  looting a corpse through the UI; psy phantoms; a corpse forced offline and back online; the corpse-logic
  refusal on a story NPC with real `[logic]` (harness corpse is a sim stalker); GAMMA.
- §9 rows vs records (harness headers in `tools/xrr_test/tests/`):
  - covered by harness: host kills NPC (`mirror_lifecycle`, `corpse_gates`), peer kills NPC + Lua kill + crow
    (`mirror_lifecycle`, expects 2 `PEER_NPC_K`), join next to corpses (`corpse_join`), task shadow
    (`mirror_lifecycle`, `task_shadow`), disconnect + transition (`session_end`, `level_transition`), companion
    roster drop (`corpse_gates`).
  - explicitly never tested (memory): mutant/corpse loot UI, psy phantoms, corpse offline/online edge.
  - **in neither record**: host avatar throws grenade/bolt and fires at an NPC (stage 1 row); thrower killed
    during its grenade fuse (stage 3 row); same-level reload. Ask the user.
- Disagreement: the memory's never-tested list is narrower than §9's untested rows (the three above). "Tested
  in-game" in README means the scripted harness runs; no manual playthrough is recorded.
- Memory facts checked: PR 98 = `ff958d579` (2026-10-25) ✓; no protocol change ✓ (`xrr_msg_table.h` and
  `xrr_net_handshake.cpp` unchanged by the merge); follow-ups landed (object-first bulk accept, phantom loop
  actor skip, comment cut) ✓ as PR commits. "7 harness tests" is a count at the time (14 test files now).
  "use `xrr_peer_world()` / `xrr_is_npc_mirror` / `xrr_is_remote_authored`; no list of mirrors" ✓.

## 7. Suspected code defects

- Possession spike-move candidate walk includes avatars (`xrr_possession.cpp`, RA over every level object).
  Possibly unwanted; design left it as a question. Confidence low.
- None other.

## 8. Wrong code comments

- `entity_alive.cpp`, `CEntityAlive::Die`: "NPC_DIED moves the mirror to the corpse set before Die()" — no corpse
  set exists; the gate is `_or_corpse` because a host-driven `Die()` reads dead inside `XrrHostDeathScope`.
- `sync/xrr_corpse_sync.cpp`, `mirror_corpse_at`: "resolve_obj also covers the corpse set a dead mirror moves into"
  — no corpse set; `resolve_obj` is `_or_corpse`.
- `alife_simulator_base.cpp`, above the `xrr_on_alife_entity_release` call: "(Stage C)" dev label and "no-op on
  peer" — on a peer it forgets task shadows, world rows and squad rows.
- Low confidence: `xrr_peer_blocks_online` (`MR`) comment "a corpse the peer offlined by distance" — mirrors are
  pinned `can_switch_offline(false)` at online (`reonline_mirror`), so the peer's a-life does not offline them by
  distance. And `xrr_offline_mirror` (`net/xrr_rpc_alife.cpp`) "forcing one offline lets redundant() release a
  body" — `CSE_ALifeMonsterAbstract::redundant` returns false in a peer session; could still be true after the
  session ends. Verify before editing.

## 9. Stale claims in other docs (§8 of the source)

- `docs/guides/lua_api.md`: updated (no `IsMirror` rows; `XrrMirrors()` points at `IsPlayerDummy`). Not stale.
- `docs/guides/modding_guide.md` rule 3: matches the source's rewrite verbatim. Not stale.
- `CLAUDE.md` §Engine injection pattern + intro: lists `xrr_peer_world`, `xrr_peer_world_live`,
  `xrr_is_npc_mirror`, `xrr_is_host_creature_se`, `xrr_is_remote_authored`; Local/Remote rule rewritten. Not stale.
- `docs/README.md` both rows: stale (C1).
- `docs/gamma/HOOK_SURFACE.md`, `docs/gamma/nito_pack_triage_2026-09-21.md`: stale (C9).
- `docs/designs/world/xrr_squad_rows.md` links this source; repoint at close-out.
