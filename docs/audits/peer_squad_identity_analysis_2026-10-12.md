# Peer squad identity: analysis and verdict

Analysis only, no code changed. Question: should the peer carry real squads — a
`CSE_ALifeOnlineOfflineGroup` under the host's squad id, mirrors registered into it —
and would that replace the squad map sync (`sync/xrr_squad_sync.cpp`)? This settles
`gamma/SUPPORT_STATUS.md` follow-up #11 and the "squad pass" deferred by
`journeys/xrr_mirror_story_identity.md` §4.

**Verdict: not now.** No tier replaces the squad registry, the full tiers fight the
engine, and the minimal tier enables a handful of narrow features while unmasking
dangerous nil branches across mods. Fix the narrow symptoms individually when a tester
hits them.

Citations marked ✓ were re-read against the tree for this doc; the rest come from the
subagent sweep and are file:line-precise but not individually re-verified.

## 1. What exists today

- **Squad map marks — shipped.** The host scan-diffs its a-life squads every 2 s
  (`xrr_squad_sync.cpp:45`, chunked walk `:266-287`; `classify_squad` `:199-235` skips
  empty, monster and zombied squads) into UPSERT / MOVE / REMOVE deltas (`:373-456`).
  The wire entry is `{squad, commander, faction, gvid, pos, warfare flag}` (`:300-318`):
  **no member list, no squad section.** Each peer keeps a POD `PeerSquad` (`:469-483`)
  and re-implements vanilla `show()` in `render()` (`:691-781`), anchoring the spot to the
  commander's mirror (`:547-552`) or else to an inert `xrr_squad_beacon`
  (`:566-578`). Task markers on squads ride the same anchor via `anchor_for_host_id`
  (`:953-985`).
- **Mirror squad identity — absent.** Mirrors spawn with `group_id == 0xFFFF`; no squad
  CSE exists on the peer; `get_object_squad(mirror)` is nil.
- **Story-identity prerequisite — shipped.** `story_objects.unregister(se.id)` on task
  shadows (`xrRazom/gamedata/scripts/xrr_net_client.script:458` ✓).

## 2. A squad CSE does not replace the map sync

Vanilla `sim_squad_scripted:show()` anchors the spot to the **commander's** se-object,
not the squad's (`sim_squad_scripted.script:1198-1246`), and is only reached through
`refresh()` from `update()` / `remove_npc()` — `update()` is a no-op on the peer
(`xrr_patch_client.script:463`). An off-bubble commander has no CSE on the peer, so a
squad CSE alone gives `CMapLocation` nothing new to draw; a memberless squad CSE is as
inert as a beacon. Retiring beacons needs an offline CSE per member, which still needs
the host's MOVE stream for positions. The registry stays under every tier.

## 3. Tiers

| Tier | What | Enables | Verdict |
|---|---|---|---|
| **A** | Squad CSE at the host's id, holding the mirrors present on the peer | §4 list. Map marks: nothing | Feasible with §5 prerequisites; not worth it now |
| **B** | A + offline CSEs for every member | Full squad and commander identity; retires beacons and the last peer-local mint class (`designs/ids/xrr_wave5_creature_adoption.md:48`) | Thousands of CSEs, the squad's own `update()` overwrites member positions against the host feed; high cost |
| **C** | B + `sim_squad_scripted` logic running on the peer | — | Reject: contradicts e945c7d69 (peer runs none of the host's world simulation) |

A squad cannot hold member ids absent from peer a-life:
`CSE_ALifeOnlineOfflineGroup::register_member` dereferences `object->m_bOnline` with
no null check (`alife_online_offline_group.cpp:103-112` ✓; the VERIFYs are no-ops in
Release). So Tier A's squads list only mirrored members, and `commander_id()` — the
lowest member id (`xrServer_Objects_ALife_Monsters.h:551`) — diverges from the host's
commander whenever that commander is not mirrored.

## 4. What Tier A would enable

Squad identity alone fixes:

- **DoctorX task-giver key mismatch.** The peer increments `drx_sl_task_giver_<mirror_id>`
  but decrements `<squad_id>`, so the key never clears and the task dialog stays hidden
  (`dialogs.script:83-97`, `npc_*give*` `:518-596`, `xr_effects.drx_sl_unregister_task_giver`
  `:1186-1199`).
- **Sim-task turn-in to a squad giver** (`xrr_patch_quests.script:1053-1061`,
  `axr_task_manager.get_first_finished_task`) and `task_giver_alive`
  (`xrr_patch_quests.script:1207-1217`).
- **Hostage-task giver keys** (`dialogs_axr_companion.is_hostage_task_giver:357`) and
  trader faction via `squad.player_id` (`dialogs.script:100-125`).
- **HUD marks on squad targets**: `ui_hud_dotmarks.script:685-690`/`:1638`,
  `utils_catspaw_hudmarks:368`, `tasks_placeable_waypoints:4449`, squad-id task-target
  functors (`task_functor.get_squad_id_by_task_var:323`).

Surfaces but does **not** fix — each still needs a host-authority handler (cap
re-check, refund, contract registration):

- vanilla `axr_companions` recruit dialog (`dialogs_axr_companion.is_non_story` /
  `is_actor_friend`); `is_room_in_actor_squad` reads the peer's empty companion table and
  always passes, and the host's `__companion_add` does not re-check the cap;
- G_FLAT Individually Recruitable Companions (§5.6);
- Tronex paid companions (§5.6);
- Scrunkly guide jobs — harmless today because the peer never generates them
  (`xrr_patch_client:370`).

## 5. Risks of Tier A

1. **`alife_release` bypasses the ownership gate — the worst row.** In our override
   (`xrr_core.script:161-167` ✓) a stalker with a resolvable squad takes
   `squad:remove_npc(id, true)` and returns before the host-owned check further down.
   Every peer-side mod `alife_release(mirror)` (the B4 sweep class) would then release the
   mirror locally, skip `xrr_release_entity`, and on the last member run the squad's
   `death_condlist` (148 `on_death` lines in `squad_descr`; `+info` syncs both ways). Fix:
   hoist the host-owned check above the squad branch. Harmless today only because mirrors
   have no squad.
2. **Online/offline unit mismatch.** Vanilla switches whole squads; the host streams
   per-member edges (`xrr_rpc_alife.cpp:92`).
   - Registering an online mirror into an offline squad calls `switch_online()`
     (`alife_online_offline_group.cpp:128-131` ✓), which `add_online`s every other member
     (`:290-296` ✓), bypassing the mirror's `can_switch_online(false)` pin.
   - `try_switch_offline` has no peer gate (`:249-283` ✓) — the peer would offline its own
     mirrors by distance. (`try_switch_online` is gated by `xrr_peer_blocks_online`, `:207-214` ✓.)
   - An offline squad is scheduled and its update rewrites member positions.
   All three need peer gates.
3. **Dead mirrors stay listed.** `NPC_DIED` calls `ea->Die()` directly
   (`xrr_rpc_alife.cpp:211-213` ✓); only `KillEntity` raises `GE_DIE` (`Entity.cpp:306` ✓).
   So vanilla's `se_stalker:on_death` → `squad:on_npc_death` chain does not run for
   host-driven deaths (safe), but the squad keeps the corpse as a member — possibly as
   commander. The design must `unregister_member` on `NPC_DIED`.
4. **`group_id` must never be written directly.** A mirror whose `group_id` names a
   squad that does not list it crashes on release: `on_unregister` → `unregister_member`
   dereferences `end()`. Only `register_member` may set it. Squads must be
   `flCanSave = FALSE`: `on_after_game_load` re-registers saved ids through the same
   asserting path.
5. **Unguarded `k.object` callers** (`dialogs.rescue_hostage:622`,
   `axr_companions.add_special_squad:505`, `dialogs_escape:42`,
   `axr_companions.squad_on_first_update`) are safe only if membership is exactly the
   present mirrors, maintained on spawn, release and death.
6. **Nil branches that become live** (none gated by an xrr patch today):
   - G_FLAT `not_a_one_man_squad` → recruit dialog → `stalker_cloning_utility.clone_stalker`;
     the create gate refuses the squad spawn and `create_one_npc` indexes nil: script error.
   - `txr_paid_companions.take_guard_money_1/2` (`:127-153`): the peer pays locally; a host
     refusal loses the money.
   - `dialogs_escape.set_esc_2_12_stalker_fanat_as_companion` (`:36-48`): peer-local
     companion flags and `setup_companion_logic` on a mirror.
   - If the squad CSE claims its section's `story_id` (it is the rightful owner, not a
     collision): `dialogs_agr_u.remove_agr_u_bandit_boss` → `release_special_squad`,
     `xr_effects.lttz_set_squad_enemy_to_actor` → `force_set_goodwill`,
     `xr_effects.remove_special_companion_squad` — release / relation changes on the peer.
   - On any peer-side `KillEntity` (a scripted `npc:kill`): `smr_civil_war.script:179-201`
     reputation change with an unguarded `killer.id`, squad `death_condlist`,
     `tasks_defense:475` (`create_squad` returns nil: script error).
7. **Registration side effects.** `sim_squad_scripted.__init` runs `init_squad`
   (relationship condlist, `set_squad_sympathy`); `on_register` fires
   `server_entity_on_register` and writes `sim_board.squads[id]`
   (`sim_squad_scripted.script:1006-1011`).

Not risks:

- **Surge / psi-storm kill sweeps are already held on the peer**
  (`xrr_patch_weather.script:433-447` ✓, `hold_npc_sweep` while connected). The
  journey's §4 warning predates that gate. Without it the risk would have been larger than
  stated there: `surge_manager.script:1258-1275` ✓ kills any squadded stalker out of cover
  whose squad has no surge-safe smart, and peer squads never have a `smart_id`.
- **Online agent machinery.** `CGroupHierarchyHolder` / `CAgentManager` key on the u8
  `s_team/s_squad/s_group` (`Entity.cpp:201-203`), not `m_group_id`; mirrors already
  register there, and Tier A changes nothing on that path. The MT engine's a-life-switch /
  squad-pointer race (the a-life tick on the `GameThread` worker) is not newly exercised.

## 6. If it is ever picked up

- **Cheapest partial:** a peer-side `get_object_squad` answering from the registry
  instead of a squad CSE. `group_id` stays 65535, so raw `sim:object(se.group_id)` paths
  keep their safe nil branch while `get_object_squad` callers resolve. Needs the wire to
  carry the squad section (for `player_id` / `get_squad_community`) and the member ids — a
  payload change, so a protocol bump.
- **Prerequisites for any tier:** §5.1 release-gate hoist; host-authority handlers for
  the recruit-family dialogs before they become reachable; a caller audit pass over the
  §5.6 rows.
- **Open questions:** whether the squad registry and the Lua mirror bulk share one
  in-order channel at join (`xrr_player_manager.cpp:117` vs
  `xrr_net_server.script:78`); whether peer squad CSEs survive a level transition or a
  host save/load.

## 7. Stale docs noticed

- `designs/features/xrr_squad_registry_sync.md:3` still says "design, not implemented".
- `journeys/xrr_mirror_story_identity.md` §4 lists the surge sweep as a squad-identity
  risk; it has since been held on the peer (§5, "Not risks").
