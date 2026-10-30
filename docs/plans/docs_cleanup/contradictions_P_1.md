# Contradictions: package P, cluster 1

Doc-says / code-does pairs from the cluster-1 sources. Full context in each source's ledger §5.

## xrr_actor_avatar_pivot.md (all settled: doc stale, code right)

- **PA1** reloads are a raw `SetState(eReload)` puppet / magazine weapons run `OnStateSwitch(eReload)`,
  raw puppet only for `IsTriStateReload` (`CXrrPeerAvatar::apply_weapon_state`).
- **PA2** avatars keep `get_LastFD()` for launchers / launchers call `E->g_fireParams`, which the avatar
  overrides with the `ACTOR_SHOTS` ray.
- **PA3** `SendHitAllowed` needed no new gate / explicit `xrr_is_remote_authored_or_corpse` early-out.
- **PA4** `FLAG_RELOAD` drives the avatar's throw wind-up / missile edges ride `WPN_STATE_EDGE`
  (`XRR_WSE_SUB_MISSILE`); `FLAG_RELOAD` unread on the avatar.
- **PA5** avatars are mirror-registry members for `xrr_is_mirror_npc` / sets retired; class rule in
  `xrr_is_remote_authored`.
- **PA6** `mirror/xrr_mirror_lean.*` exists / removed (0d6008fa4).
- **PA7** hex slot + proto in the status header / slots have no wire values.
- **PA8** guide says `engine/actor-avatar-npc.md` covers third-person render / it does not
  (`CXrrPeerAvatar::cam_Set`).
- **PA9** guide "About 50" `ParentIsLocalActor` sites / ~34 calls in 15 files.

## xrr_literal_zero_player_test.md (all settled: doc stale or incomplete, code right)

- **PA10** peer sets `xr_combat_ignore.is_enemy = RETURN_FALSE` / `xrr_patch_client.script` installs a
  relation-only `is_enemy` and a false `action_process_enemy:enemy_callback`.
- **PA11** danger swap keys on `dependent_object() or object()` / a grenade danger uses `object()` (the
  thrower) first.
- **PA12** `XrrIsPlayerId = id == 0 or IsPlayerDummy(id)` / also gated on `XrrSessionActive`.
- **PA13** Lua-side `xrr_lua_rewrite.script` / not in the tree (rebuilt in `xrr_script_rewrite.cpp`).

## xrr_peer_vitals_via_cse.md (all settled: doc stale, code and session_lifecycle.md right)

- **PA14** join health rides `LOAD_LEVEL` / it rides `WORLD_CREATE` (`xrr_level_send_world_create`,
  read in `handle_world_create`).
- **PA15** seed in `xrr_override_actor_level` / `xrr_seed_join_health`, gated on `take_join_relocated`.
- **PA16** latch `XrrNetManager::m_join_died`, cleared in `end_session`, kill in `update()` /
  `XrrWorldEntry::m_join_died`, cleared in `XrrWorldEntry::reset`, kill in `tick_peer_world_entry`, which
  also waits for `last_alive`.
- **PA17** "`LOAD_LEVEL` gains a `f32`, bump owed at publish" / moot; the field moved.

No contradiction in cluster 1 is UNSETTLED.
