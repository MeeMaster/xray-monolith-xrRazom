# Ledger: docs/designs/world/xrr_squad_rows.md

Package W2, target `docs/guides/world_sync_creatures.md` §Squads. `SR` = `src/xrGame/xrRazom/sync/xrr_squad_rows.cpp`;
`OOG` = `src/xrGame/alife_online_offline_group.cpp`; `MON` = `src/xrServerEntities/xrServer_Objects_ALife_Monsters.cpp`;
`PC` = `xrRazom/gamedata/scripts/xrr_patch_client.script`. Also checked: memory note
`project-peer-real-squads-feasibility.md`, `tools/xrr_test/tests/squad_rows.lua`.

## 1. Verdict

**TRIM → `guides/world_sync_creatures.md` §Squads** (confirmed). Scope A is built exactly as designed apart from
three small differences (§5). The guide's §Squads is already a faithful condensed scope A; what it lacks is the
engine facts it currently *links this design for*, a few peer-side mechanics, the teardown note, three warning
lines and the Decisions. Scope B and the "Open after scope A" list stay as a short proposed doc (content in §9).

Engine facts (§2b) are engine/vanilla behaviour, not xrRazom's: home is `docs/engine/alife-objects-ids.md` (a
"Squads" subsection; package E owns that file — hand them over, or W2 writes them if E is not running), with
the guide keeping a one-line pointer. The guide's link "The design, with the engine facts it rests on, is
xrr_squad_rows.md" must be replaced by that pointer.

## 2a. Facts to fold — xrRazom mechanism

Host:
- Seam `xrr_on_alife_squad_changed` (`SR`; declared `core/xrr_engine_bridge.h`): five calls in `OOG` —
  `switch_online`, `switch_offline`, both exits of `register_member`, end of `unregister_member`. Marks dirty under
  `s_lock`; returns unless host + session + `has_active_peers()`. **[in-guide: Squads]**
- Why the seam only marks: it runs on the a-life thread (switching) and the main thread (Lua `register_member` /
  `remove_npc`); sending from it would send a squad once per member during a host load's unregister pass.
  **[missing]** (the "why"; one sentence)
- `xrr::squadrows::host_flush` from `XrrNetManager::run_frame_polls`; skips with no a-life or a squad gone from
  `groups()`; online → record in `s_sent_online`; offline and never sent online → nothing. Recorded "whether or
  not a peer is ready: a superset is harmless". **[in-guide: Squads]** (superset note **[missing]**, optional)
- Entry `XRR_ONLINE_SQUAD` (2) = `xrr_write_row_entry` + `u8 m_bOnline` (`write_entry`, `SR`; kind in
  `mirror/xrr_mirror_registry.h`); peer reads it in `read_online_entry` (`net/xrr_rpc_alife.cpp`). **[in-guide]**
- Join bulk: `host_add_join_bulk` from `xrr_proxy_emit_join_sync_to` after the creatures; every `m_bOnline`
  squad, recorded sent-online and held. **[in-guide]**
- `STATIC_RELEASED` for a squad only if `host_held` (`xrr_on_alife_entity_release`, `sync/xrr_alife_send.cpp`);
  squads are excluded from the `offline_root` voice. `host_forget` on any squad release. **[in-guide]**
- `clear()` from `xrr_world_seed_clear` (host save load ×2 in `net/xrr_net_level_change.cpp`, session end in
  `xrr_net_manager.cpp`) and `xrr_peer_world_begin` (`mirror/xrr_mirror_registry.cpp`). **[in-guide]**

Peer:
- `xrr_is_host_squad_se` (`mirror/xrr_mirror_registry.cpp`) = peer world + `CSE_ALifeOnlineOfflineGroup` − task
  shadows; `host_owns` (`sync/xrr_entity_release.cpp`) counts it. **[in-guide]**
- `apply` (`SR`) drops a row when there is no a-life, level or level registry (`graph().level_exists()`),
  logging `squad row id=… arrived with no level — dropped`: with no level registry `graph().add` would park the
  squad in `m_temp` and from there into the level registry. **[missing]**
- Create (`create`, `SR`): pin → `xrr_host_row_claim_id` → link (`xrr_peer_link_members`) → none linked:
  discard silently → `xrr_host_row_register` → `follow_commander` → `m_bOnline = online` → `set_wanted`. Claim
  before link because releasing a squatter runs Lua. Wait → park raw entry (newest per id), `peer_tick`
  retries, `PARK_ESCAPE_MS` 5000 then drop. **[in-guide]**, but **[guide-wrong: lists pin after link; code pins
  first]** (harmless; fix the order or drop it).
- `follow_commander` copies `o_Position`, `m_tNodeID`, `m_tGraphID` from `commander_id()` without
  `graph().update`, so the squad stays out of graph and level registries. **[in-guide]** (the "why" **[missing]**)
- Refresh (`refresh`, `SR`): unlink first (STATE_Read re-inserts null pointers and the insert overwrites linked
  ones), read in place, link, re-pin, follow commander, write `m_bOnline`. `xrr_host_row_read_in_place` refuses a
  different section/id/parent → `apply` builds a fresh record, logs `squad row id=… sec=…: the squad here is … —
  released`, `xrr_release_entity`s the held one, creates. An unreadable row leaves the held squad unlinked and
  drops its wanted list (`unreadable — dropped`). **[missing]** (section-change path + both lines)
- `xrr_peer_link_members` / `xrr_peer_unlink_members` (`OOG`, declared under `XRGAME_EXPORTS` in
  `xrServer_Objects_ALife_Monsters.h`): keeps listed ids that are `xrr_is_host_creature_se` (alive or dead),
  erases a kept member from the other squad naming it, sets `m_group_id`; resets `m_group_id` of dropped
  members; swaps. Invariant: no null member outside create/refresh; a member's `m_group_id` names exactly the
  squad listing it. **[in-guide]** (invariant sentence **[missing]**, worth one line)
- Late members: `peer_member_registered` from `apply_creature_rows` (after `register_row`) and the hand-built
  path (`register_mirror`, `mirror/xrr_mirror_spawn.cpp`); `s_owner` gives each member id one owning squad.
  **[in-guide]**
- Release: `xrr_release_entity` never sends `GE_DESTROY` for a squad (`sync/xrr_entity_release.cpp`, the
  `CSE_ALifeOnlineOfflineGroup` exclusion); `peer_forget` from `xrr_on_alife_entity_release` (peer world),
  `xrr_handle_static_released` and `xrr_teardown_mirror` (`net/xrr_rpc_alife.cpp`, "a listed member this peer
  never held"). **[in-guide]**
- Engine gates (`OOG`, all `xrr_peer_world()`): `register_member`, `switch_online`, `switch_offline`,
  `force_change_position` return; `unregister_member` skips `graph.update` + `scheduled().add`. Teleport:
  `xrr_alife_teleport_routed` (`sync/xrr_alife_teleport.cpp`) refuses a host-owned non-fixture id. **[in-guide]**
- `try_switch_online` keeps `xrr_peer_blocks_online` (a squad id is never a host creature, so it blocks); never
  reached anyway since the squad is out of the level registry. **[missing]** (optional)
- **Teardown runs vanilla:** `xrr_peer_world()` ends in `CLevel::remove_objects` (`Level_network.cpp`) →
  `xrr_on_level_objects_removed` → `XrrNetManager::on_level_objects_removed` (`net/xrr_net_level_change.cpp`) →
  `xrr_peer_world_end`, before the a-life is deleted, so E2 and the Lua gates are off; `unregister_member`'s
  re-adds of already-registered members are dropped by `CSSafeMapIterator::add` in Release (a `THROW2` in Debug); `sim_squad_scripted:on_unregister`
  runs as on the host. **[missing]**
- Lua predicate `xrr_is_host_owned(id)` = `xrr_is_host_owned_entity` (`sync/xrr_entity_release.cpp`, bound in
  `net/xrr_net_script.cpp`), i.e. `host_owns`. Used by every gate below.
- Lua (`PC`): `update` → `cse_alife_online_offline_group.update(self)` only while `self.online` (luabind
  virtual: replaces the C++ body; online the body only follows the commander, `bfActive` false); `remove_npc`,
  `on_npc_death`, `set_squad_position`, `set_squad_relation`, `assign_smart` no-op on `xrr_is_host_owned`;
  `on_register` / `on_unregister` call only the C++ base for a host-owned squad, `on_unregister` repeating the
  register's choice via the `xrr_host_owned` field (a shadow is forgotten before its unregister). **[in-guide]**
  (the luabind/`bfActive` why and the field reason **[missing]**)
- `_G.alife_release` (`xrr_core.script`): the host-owned test is hoisted above both branches; a host-owned
  squad is refused, never forwarded even inside `PeerChainWindow`, because the host's `OnEntityDespawnRequest`
  (`xrr_net_server.script`) would `alife_release` it → `remove_squad`. **[missing]** (guide only says "refused")
- L4: `xrr_patch_companions.script` wraps `utils_obj.execute_script_on_squad` so a tagged forwarder runs once
  with the original npc (else N members × host re-expansion = N×N, toggles flip). **[missing]** — belongs in
  `npc_mirror_sync.md` (companions, package N) rather than here; one-line cross-ref.
- L5: `SPECIAL_DIALOGS` rows for `set_esc_2_12_stalker_fanat_as_companion` and `rescue_hostage`;
  `__paid_companion:<days>` forward; `xrr_patch_individually_recruitable_companions.script` (host clones,
  recruits with the peer as leader, skips the reopen). **[missing]** — package N (companions); cross-ref.
- Retired: `XrrAlife():SquadOfMember` (gone from code and scripts); callers read `group_id`
  (`xrr_patch_quests.script` hand-in, `xrr_patch_quest_drx.script`). `IsTrackedSquad` stays only in
  `xr_conditions.task_giver_alive` (`xrr_patch_quests.script`). **[in-guide]**
- Fixed natively by scope A (no patch): Skills Expansion `get_real_community` on trade start; trader faction,
  `rescue_hostage` giver, `is_squad_commander`, squad count, PDA companions leader icon, Catspaw marks.
  **[missing]** (a short "what it gives mods" line is useful to modders; census row ids D4… drop)

Logs (`SR`): `squad sent`, `squad created`, `squad refreshed`, `late member` **[in-guide]**; `arrived with no
level — dropped`, `unreadable — dropped`, `the squad here is … — released` **[missing]**.

## 2b. Engine facts (→ `engine/alife-objects-ids.md` "Squads"; guide links there) — all verified

- `register_member` switches: offline member of an online squad → `object->switch_online()`; online member of an
  offline squad → `switch_online()` of the whole squad (`OOG`, `register_member`). It dereferences the member
  with no null check (VERIFYs only).
- `STATE_Read` inserts every listed member with a null pointer (`MON`, `CSE_ALifeOnlineOfflineGroup::STATE_Read`);
  the destructor loops `unregister_member`, which dereferences `(*I).second` unchecked (`MON` dtor; `OOG`
  `unregister_member`).
- `m_group_id` is set only in the ctor and by `register_member`/`unregister_member`; never serialized
  (`MON`, `CSE_ALifeMonsterAbstract` ctor); Lua `group_id` is `def_readonly`
  (`xrServer_Objects_ALife_Monsters_script4.cpp`).
- A member's `on_unregister` calls `groups().object(m_group_id).unregister_member(ID)`
  (`alife_monster_abstract.cpp`); same in `se:kill()` (`MON`, `CSE_ALifeMonsterAbstract::kill`). A dangling
  `m_group_id` dereferences `end()`.
- `on_before_register` sets `m_tGraphID = -1` and clears `flUsedAI_Locations` (`OOG`); `graph().add` with an
  invalid vertex and a live level registry adds nothing (`alife_graph_registry.cpp`, `add`); with `m_level`
  null it goes to `m_temp` and enters the level registry at `setup_current_level`. Only `register_member`'s
  first member puts a squad into the graph.
- `register_object` schedules every object (`alife_simulator_base2.cpp`). Squad `update()` copies the
  commander's position while `m_bOnline`; the brain and member-position copy run only when
  `bfActive() = !m_bOnline && !empty` (`OOG`). `update` is a luabind virtual, so a Lua override replaces it.
- Death: only `GE_DIE` → `CALifeSimulatorBase::on_death` → `notify_on_member_death` → `unregister_member`
  (`alife_simulator_base2.cpp`). xrRazom's `NPC_DIED` calls `Die()` directly (`net/xrr_rpc_alife.cpp`, inside
  `XrrHostDeathScope`) — engine-doc side note.
- A squad never goes through `add_online`: `switch_online` onlines each member via `alife().add_online(member)`.
- Offline release: `unregister_object` → `graph().remove(update=true)` → `level().remove(obj, no_assert =
  other level)`; for an object not in the level registry this hits the Debug-only `THROW2` in
  `CSSafeMapIterator::remove` (`safe_map_iterator_inline.h`). Silent in Release.
- `xrr_peer_world()` ends at `CLevel::remove_objects` (via `on_level_objects_removed`, see §2a teardown) before
  the server deletes the a-life. **[in-guide: MirrorRegistry, "cleared in `on_level_objects_removed`"]** — no
  new text needed beyond the teardown bullet.

## 3. Decisions worth keeping

1. **Squads are host rows, not an xrRazom squad model.** The registry member index, `SquadOfMember` and
   per-mod nil-squad patches grew one patch per mod; the engine already has the object mods ask for. **[missing]**
2. **`m_bOnline` mirrors the host's flag** (Lua reads `squad.online`; L6 follows the commander only while set).
   Cost: synchronous release, the teleport refusal, `switch_online/offline` gates. Rejected: always false
   (`squad.online` lies, position never moves). **[missing]**
3. **Squad story ids stay unregistered** in scope A (registering wakes story effects; needs the census
   story-effect gates). **[guide states the fact in Known gaps, not the why]**
4. **`SIMBOARD.squads` stays empty on the peer** — the peer runs no simulation. **[same as 3]**
5. **Link, never `register_member`** on the peer: it switches members and enters registries. **[in-guide]**
6. **Release synchronously** — a squad has no client object to answer `GE_DESTROY`. **[in-guide]**
7. **L1 refuses, never forwards** a host squad release (host would run `remove_squad`). **[missing]**
8. **L4: do not move the companion-order expansion to the host per NPC**: the peer's loop skips members without
   `db.storage`. → package N.
9. **Host does not re-check the companion cap**: story recruit dialogs omit it and the peer's
   `CompanionKnownCount` already counts the host's offline companions. → package N (memory: "removed: story
   dialogs like lazarus_join_companion omit the cap").
10. **Peer squad never in the level registry** — that is what makes `redundant()` never release it and keeps the
    switch pass off the mirrors (E4/E5 reasons). **[partly in-guide]**

## 4. Open items (all re-checked in code: still open)

| Item | Still open in code? | Home |
|---|---|---|
| Peer cap counts task companions: `XrrNpcInfoSync::companion_known_count` (`sync/xrr_npc_info_sync.cpp`) counts every `npcx_is_companion` holder; `add_special_task_npc_to_actor_squad` flags them without `non_task_companions` | yes | TRIM remainder + `npc_mirror_sync.md` known gaps (companions, pkg N) |
| No host cap re-check → two simultaneous peer recruits can exceed it | yes (no check in `xrr_patch_companions.script` host handlers) | TRIM remainder / N known gaps |
| Vanilla `non_task_companions` leak (released without dismiss/death) | vanilla, unchanged | N known gaps |
| G_FLAT recruit-one: reopen on the clone skipped on the peer | yes (`xrr_patch_individually_recruitable_companions.script` header) | N / gamma mod note |
| Debug-only `THROW2` releasing an offline peer squad | yes (§2b last-but-one) | guide Known gaps |
| Not run in-game: paid escort, fanat/`rescue_hostage` delegates, L4 one-order-per-click, post-recruit command menu, Useful Idiots split, Tasks QoL teleport refusal | no record of runs | memory open item (test gates), not docs |
| Memory only: vanilla info registry keeps released NPCs' npcx infos on recycled ids (join snapshot filters to live NPCs) | not checked deeply; `companion_known_count` filters by `xrr_live_host_creature_at` | N known gaps |
| "Verify before coding" list — `db.actor` at join-bulk `init_squad`; a mod spot anchored on a squad id (Milspec, warfare `show()`) now finds a real record at a frozen offline position → possible stale spot | no evidence either way | the stale-spot one → guide Known gaps as unverified; the rest drop (moot: L2/L6 make them harmless) |
| Scope B | not built (`filter_root` in `sync/xrr_world_rows.cpp` still drops squads) | TRIM remainder |

## 5. Contradictions

| # | Doc says | Code does | Settled? |
|---|---|---|---|
| SR1 | Header: "built (scope A), untested in-game"; README `implemented †` | Memory: harness tests + two in-game recruits verified; design body itself says "every squad create and refresh in the test runs linked all its listed members" | test status → user (§6) |
| SR2 | Create step 4 pins after the link | `create` pins first, then claims | code; harmless |
| SR3 | "Rows apply after the peer's actor is registered, so `m_level` is always set. The code asserts it." | No assert: `apply` logs `arrived with no level — dropped` and returns | code |
| SR4 | "A different section → release, create" | Done, but via a failed `read_in_place` inside `refresh`; an *unreadable* fresh row leaves the held squad empty with its wanted list dropped (not stated) | code |
| SR5 | Guide Known gaps: "Squads that `SQUAD_REGISTRY` skips are never indexed … members past 255 are dropped" | The peer keeps no member index any more: `apply_upsert` ignores `members` (`sync/xrr_squad_sync.cpp`). Skipped squads only lack map spots and `IsTrackedSquad` | code; guide wrong |
| SR8 | Guide links this design for the engine facts | Must point to the engine doc after fold | phase 2 |

SR6 (guide: spot anchored on the commander's mirror, omits the beacon) and SR7 (guide's create order) are in
`contradictions_W2_SQ.md`; SR6 is detailed in the registry ledger.

## 6. Test status

- Design header + README: untested in-game (†).
- Design "Open after scope A": six flows "Not run in-game" (listed §4).
- Memory `project-peer-real-squads-feasibility.md`: "Verified: harness tests squad_rows (vanilla + GAMMA),
  squad_task_giver, irc_preconditions (GAMMA), smoke, mirror_lifecycle; in-game Lazarus peer recruit and G_FLAT
  individual recruit from the peer." The five tests exist under `tools/xrr_test/tests/`.
- Disagreement: header/README † vs memory "verified". Question for the user: does the harness run (scripted
  in-game, host + peer) count as in-game verified for §Squads? If yes, no † on §Squads; the six untested flows
  stay a memory open item.
- `tools/xrr_test/tests/squad_rows.lua` header links this design → repoint to
  `docs/guides/world_sync_creatures.md#squads` (scope A is what it tests).

## 7. Suspected code defects

- None blocking. Leftover (deliberate per design, "scope B drops it"): `SQUAD_REGISTRY` UPSERT still carries the
  member list, and a member-crc change still forces an UPSERT, though no peer reads it. Bandwidth only.
  Confidence high that it is unused. → `code_issues_to_revalidate.md` as low priority, or leave to scope B.

## 8. Wrong code comments

- `CSE_ALifeOnlineOfflineGroup::try_switch_online` (`OOG`): "never let the peer's own native squads bring members
  online … A group id is never a mirror/proxy, so the predicate reduces to 'this is a peer'." The peer has no
  native squads now (every squad but a task shadow is the host's); the gate blocks every squad. Suggest: "a peer
  squad never onlines its members: the host's edges do."

## 9. TRIM remainder (proposed content, rewritten in place as `designs/world/xrr_squad_rows.md`)

```
# Squads as host rows: scope B

Status: proposed. Scope A (the peer holds a squad while it holds one of its members) is built:
guides/world_sync_creatures.md#squads.

## Scope B: every squad
B changes inputs, not mechanism:
- The cut carries squads: drop them from `filter_root` (`sync/xrr_world_rows.cpp`); the peer build registers
  them through the scope-A create path, and a squad with no member held is kept.
- Members link as they arrive (`xrr::squadrows::peer_member_registered`, built).
- The host sends offline changes too: the flush drops its "online or sent online" filter.
- The squad record replaces the beacon: a `SQUAD_REGISTRY` MOVE writes the record's position; offline
  members follow it through a peer branch in `update` that copies the squad's position onto them and returns
  before the brain. Beacons and `IsTrackedSquad` retire; the registry shrinks to a position feed and drops
  the member list from UPSERT.
- Story ids and `SIMBOARD.squads` are revisited: with every squad real, `squad_exist` / `get_story_squad`
  can answer, and the story-effect gates (`kill_squad`, `teleport_squad*`, `heal_squad`,
  `set_squads_enemies`) become necessary.

Open cost: an empty or partial squad's `commander_id()` is the lowest linked id, which differs from the
host's commander whenever that commander is not held.

## Open after scope A
- The peer's companion cap (`CompanionKnownCount`) counts task companions (escort, hostage, guide), so a
  recruit dialog can be hidden on the peer while the host would accept. Needs a host signal that tells task
  companions apart.
- The host does not re-check the cap: two peers recruiting at once can exceed it.
- Vanilla never removes a companion released without a dismiss or a squad death from
  `non_task_companions`; a long save can carry phantom companions against the cap, on the host as in solo.
- The vanilla info registry keeps a released NPC's npcx infos on a recycled id (the join snapshot filters to
  live NPCs).
- G_FLAT Individually Recruitable Companions: recruit-one closes the peer's dialog with the released
  original; the mod's reopen on the clone is skipped.
- Releasing an offline peer squad hits a Debug-only `THROW2` in `CSSafeMapIterator::remove`; Release is
  silent.
- A mod spot anchored on a squad id (Milspec, warfare `show()`) now finds a real record at a frozen offline
  position: a stale spot is possible, unverified.
- Not run in-game: the paid escort contract, the fanat and `rescue_hostage` delegates, one host order per
  companion click, the command menu after a peer recruit, a Useful Idiots squad split, a Tasks QoL squad
  teleport refused on the peer.
```
Default: the whole open list stays here, as the user's memory note points at this list ("leave them until
someone notices"). Option: move the companion rows to `npc_mirror_sync.md` known gaps, the `THROW2` and the
stale-spot row to `world_sync_creatures.md` known gaps, the not-run row to memory — then only scope B and the
two cap rows stay. User/governing-session choice.
