# Ledger: memory notes for package N

Read-only; memory lives at `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.
Close-out repoints these notes at the guide; their open items move to the guide's known gaps or stay.

## project-coop-companions.md
- "What shipped" (PR 96 `fbf687401`, verb `xrr_comp`, leader swap around `axr_beh` execute,
  `NPC_INFO_PORTION` for `npcx_*`): matches code (`xrr_coop_companions.md` ledger §2). Note: the swap
  wraps `axr_beh.action_beh.execute` and also repoints `story_objects.object_id_by_story_id["actor"]`.
- User decisions (shared roster; per-mod roster patch over mirror squad identity; every player loses
  reputation on a shared companion's death — vanilla `killed_companions` rept −75): → guide Decisions.
- Open items (Idiots `GLOBAL_STATE` display, VA voice on host, Idiots shared loot host-only, unchecked
  BUY from live non-companion NPCs): all also in the design; → guide known gaps; memory keeps a pointer.
- Durable fact 1 "A companion mirror has no squad (`get_object_squad` returns nil) … `tasks_guide`'s two
  checks are patched": **stale** since squad rows (PR 99): a peer holds a squad whenever it holds a
  member (`world_sync_creatures.md` "Squads", `sync/xrr_squad_rows.*`). True only for a parked/dropped
  row. Contradiction N3. The `tasks_guide` patch (`xrr_patch_companions.script` `apply`) exists.
- Durable fact 2 "On a peer a mirror's `npcx_` infos are host-only: `TransferInfo` drops local writes":
  true (`xrr_npc_info_write_blocked`, `sync/xrr_npc_info_sync.cpp`; also avatar ids) → guide.
- Test status: verified host + 1 peer on base and GAMMA (Useful Idiots). Agrees with the design.

## project-perk-based-artefacts-investigation.md (hit parts only)
- PBA live copy is G.A.M.M.A. Artefacts Reinvention (confirmed: enabled, outranks mod 52 in
  `D:\GAMMA\profiles\G.A.M.M.A\modlist.txt`); `grok_bo` stubs PBA's stalker callbacks and dispatches
  `PBA_obh/ohc/odc` itself (confirmed in the CQC copy); `process_artefacts` is the chokepoint
  (`xrr_patch_pba` `route_perk_dispatch`). → PBA mod note (G), linked from the guide.
- Implementation facts (trailer, `DeclareHitScale` / `RelayedHitScale`, `xrr_patch_pba`,
  `xrr_patch_skills`, verbs `pba:corpse` / `pba:bleed`): match code (`xrr_peer_hit_scale.md` ledger).
  Proto now 145 (`xrr_net_handshake.cpp`); "proto 115" is historical — do not carry.
- Test status (first GAMMA run 2026-10-02) agrees with the design status line. Thistle HUD guard and
  zero-amount bleed skip "not deployed or run" — **ask the user** whether run since.
- Open item 1 (host Dragon's Eye explosion waits on Living Fire Fix 3; `MarkPlantedExplosive` call in
  `explode_corpse` must go): **stale** — no `MarkPlantedExplosive` in code, G15 pass recorded in
  `docs/designs/world/xrr_living_fire_fixes.md`. Contradiction N13. Memory item to be closed.
- Open item 2 (use-intent `u16` obj_id wrap): already a known gap in `peer_world_actions.md` and a
  `code_issues_to_revalidate.md` row. Nothing for N.
- Open items 3 (Cell crash, needs dumps) and 4 (Scar re-down vs psy revive floor): not hit-seam; stay
  in memory (gamma/PBA).
- "Things that cost time": the motivator's synthetic hit callback with bone `"from_death_callback"`
  before `npc_on_death_callback` (code: `note_kill_bone` ignores a non-numeric bone) → PBA mod note or
  `engine/lua-script-env.md` callbacks; Thistle holds the victim game object 3.5 s (code:
  `guard_thistle_hud`) → PBA mod note.

## project-living-fire-peer-shot-and-explosions.md (hit-related facts only)
- "stalker invulnerability gate (1b)" passed: code `xrr_handle_peer_npc_hit` lets an invulnerable
  non-enemy **stalker**'s relayed hit through `Hit()` (before-hit listeners run, e.g. living fire's
  `power = 0` + `set_health_ex(1)`), drops a monster's; no echo for a refused hit. Already in
  `engine/actor-avatar-npc.md` "Invulnerability and relayed hits". → guide links there.
- "avatar info forwarding (fix 0)": code `CXrrPeerAvatar::TransferInfo`
  (`player/xrr_peer_avatar.cpp`) forwards to `g_actor`, so a `give_info` under the before-hit identity
  swap lands on the host actor (the hit-seam design's open note "needs the avatar to forward info to the
  local actor" is closed). → package G (Living Fire) / `engine/actor-avatar-npc.md` "Info portions";
  mention in the guide only as a link.
- Everything else (explosives, zones, script anims, news, weather FX, exit crash) is Living Fire's
  package (G); not for N.

## project-wire-shape-refactor-steps-1-2.md
- All its facts (spawn record `flags` ≠ `AI_FLAGS` layout, `eBodyStateCrouch == 0` / `eMentalStateDanger
  == 0` defaults, `xrr_on_object_net_spawn` fires mid-`CGameObject::net_Spawn`, `npc_flags`
  write/read asymmetry, `planner_state` 0 vs 255, `invulnerable` self-heal on `is_new`, "suspect
  063112669 first") describe the **mirror creation / spawn record** → `world_sync_creatures.md`
  (package W2). None belongs to `npc_mirror_sync.md` (live layer). Not re-verified here (W2's job).
