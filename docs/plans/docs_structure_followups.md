# Docs structure follow-ups

Doc fixes and additions the 2026-10 docs cleanup handed on to the structure step, each checked against
its target doc when written, plus decisions that wait on the user. Suspected code defects live separately
in [code_issues_to_revalidate.md](code_issues_to_revalidate.md); a bullet here only points at its row.

### guides/item_sync.md

- **The lease** is missing the grant mechanics. A grant is reserved in the local generator on receipt and a
  taken id is dropped (`peer_apply_lease_grant`, `core/xrr_id_space.cpp`). The first lease rides the
  `WORLD_CREATE` head (`net/xrr_net_send_level.cpp`); `ID_LEASE_GRANT` carries refills and the
  `CLIENT_READY` fallback. A refill is one in flight, wanted = `LEASE_INITIAL` minus the pool, clamped by the
  host, and trusts the sending connection. A mint before the first grant logs nothing.
- **"The runtime voice of se data", step 2:** "goes to the fixture channel" should link
  `world_sync_objects.md#fixture-se-data-se_mutate`.
- **Deferred props, how a peer applies host moves.** `xrr_defer_child_props` (`sync/xrr_container_sync.cpp`):
  a holder with a queued online (`MirrorRegistry::awaiting_online`) defers 120 s
  (`HOLDER_ONLINE_PROPS_DEADLINE_MS`); a live holder takes the default defer; otherwise the props are baked
  into the item's offline CSE and any older pending entry is dropped. Why bake: a 120 s defer for every child
  of a distance-offline holder would expire en masse. Also `xrr_defer_item_props` keeps one entry per item
  with the later deadline; `xrr_tick_pending_item_props` drops an entry whose server entity is gone
  silently, and one whose id now wears another section with `DROPPED ... recycled id`.
- **Runtime explosives (no guide home), in "Which items ride the channels" plus a replay subsection.** All
  built. Membership is by origin (`xrr_item_rides_world_channel`, `m_tSpawnID == -1`): a saveable mint
  becomes a creation row, an unsaved one an `ITEM_SPAWN` at the online edge (`xrr_on_world_item_online`), so a
  player-dropped runtime explosive (`explo_metalcan_powder`) rides too. A peer's script `explode` is refused
  (`CScriptGameObject::explode` + `xrr_is_explosive_item`). `EXPLOSIVE_EXPLODE` waits for the item
  (`xrr_handle_explosive_explode` -> `PendingExplosion`, `xrr_tick_pending_explosions` via
  `xrr_drain_deferred`, 600 frames) and replays through `GE_GRENADE_EXPLODE` (`xrr_force_explode_object`,
  `replay_explosion`, `s_peer_explosion_in_progress`). Once written, link it from `gamma/mods/new_tasks_itheon.md`
  ("The explosions ride the general runtime-explosive path", currently no link).

### guides/world_sync_objects.md

- **"The claim":** "withdrawn from the pool" is only half. `xrr::idspace::peer_pool_withdraw` erases the id
  and `FreeID`s it only when the pool belongs to this world (`s_pool_world_gen == s_world_gen`); otherwise it
  forgets it, because the unload frees every pool id.
- **Known gaps:** host-named occupants of an id (world statics, items parented to a mirror or avatar) are
  evicted by `xrr_release_squatter` (`sync/xrr_entity_release.cpp`) silently, not reported as an id-space
  break.
- **Known gaps / logs:** runtime `ZONE_STATE` is silent (`xrr_on_zone_state_switch` and the runtime
  `apply_state`, `sync/xrr_zone_state_sync.cpp`, log nothing). The creation-row skip table's "an unsaved top
  or root" row lacks the zone exemption (`sync/xrr_creation_rows.cpp` exempts `CSE_ALifeCustomZone`).

### guides/world_sync_overview.md

- **Decisions, "The peer world-init mutes stay":** replace "Three first-run mods are not muted yet:
  `TB_Remove_Bugged_Stashes`, Fair Fast Travel (`fft_restrictors_spawned`) and the release half of ZCP's
  `item_removal_done`." by: "Three first-run mods are not muted: `TB_Remove_Bugged_Stashes` (empty in the
  G.A.M.M.A. profile), Fair Fast Travel (`fft_restrictors_spawned`) and the release half of ZCP's
  `item_removal_done`; ZCP's `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` run unmuted on
  every peer world entry. GAMMA Snipers Remover's `actor_on_update` sweep is also unmuted (B4 refuses its
  releases)."

### guides/world_sync_creatures.md

- **"Lua, peer-only":** names `register_npc` but not the peer's `se_smart_terrain:update` replacement, which
  skips `actor_on_interaction("smarts")`, `smart_terrain_on_update` and the campfire sweep
  (`xrr_patch_client.script`, `apply`). Code-issue row: the `actor_on_interaction("smarts")` one.
- **Known gaps:** `PhantomManager` / `PsyAntenna` are unverified on a peer.
- **Known gaps:** `CSE_ALifeMonsterBase::on_spawn` (`alife_monster_base.cpp`) is ungated on the peer; whether
  a runtime path calls it is untraced. The `mirror weapon arm timeout` burst after a load stall is unexplained.
  (The "no attach tail" gap is already there.)
- **"The engine facts squads rest on"** are vanilla facts; by the docs rule they belong in
  `engine/alife-objects-ids.md`. Move them and leave a link.

### guides/npc_mirror_sync.md

- **NPC torch mechanism (missing).** `AI_TORCH` is level-triggered: sent on an edge and on every heartbeat
  entry (`xrr_ai_broadcast.cpp`). `MirrorRegistry::apply_npc_torch` (`mirror/xrr_mirror_torch.cpp`) switches
  the light only on the mirror's own `device_torch`, caching and re-checking it. The attach is `ITEM_STATE`
  `INV_F_ATTACHED`; `on_mirror_died` -> `put_out_npc_torch`. Known gap: a corpse already dead at join may show
  a lit torch (untested). Mirror-AI peer-only drops are not swept.
- **Mirror weapons:** an NPC mirror's weapon is never minted locally; only an avatar's machine-local bolt is.
  The mirror logs "mirror weapon NOT minted ... empty-handed until the host's item lands"
  (`mirror/xrr_mirror_weapon.cpp`, `MirrorRegistry::spawn_weapon_entity`).
- **Known gaps (still open, no home elsewhere):** aura-params sync (`set_monster_aura_params`); melee-strike
  mirroring; the `dynamic_items_by_level` fallback; the peer's corpse weapon under
  `npc_dont_drop_weapons_on_death`; SSRS `ReloadMagazine` / `AddCartridge` never call `xrr_on_weapon_reload`
  (only `WeaponMagazined.cpp` does).
- **Known gaps:** `momo_multihit_fix`'s hit-id dedupe may collide with relayed hits (low, unconfirmed); the
  PBA `on_enemy_eval` moh-invisibility protects only `enemy:id() == AC_ID`, so the peer side is host-only.

### guides/peer_world_actions.md

- **Known gaps, INTERACT / campfire:** "Use matches" from the inventory never uses up the match (host and
  solo), and a peer's `SendInteract` carries the match's id so the host's `get_campfire()` is nil and nothing
  lights (`xrr_patch_activatables.script` `apply`; `xrr_net_client.script` `OnPlayerInteracted`). Code-issue
  row "Use matches".

### guides/quest_task_sync.md

- **"Turn-in"** lacks the why and the open rows. Why: it over-consumes rather than splits, because a split
  needs a host state fact on the peer's hands, which `xrr_apply_item_state` refuses. Known gaps:
  `CONSUME_WINDOW_MS` is 2000 wide; PeerDb-only items are unreachable (`SHORT`); the peer gets no "item
  removed" news; dialog `relocate_item_*` and `xr_effects.remove_item` callers were never audited.
- **Reward relay known gap:** `REWARD_CAPTURE` ignores the original's target and branch (`give_item` /
  `give_items` land on the peer's actor; `give_letter` relays when vanilla returned early); the guide
  describes the mechanism only. Code-issue row "Reward captures".
- **Optional link:** `check_task`'s 50 m drift re-broadcast skips squad targets (`XrrAlife():HostIdIsSquad`);
  link `world_sync_creatures.md`'s registry section.

### guides/player_sync.md

- **Known gaps:** PeerDb can drift from the peer's real inventory. `store_inventory` replaces the record
  while `on_item_add` / `on_item_remove` patch it silently (`player/xrr_peer_db.*`), and a save bakes the
  drift in. Not proven to lose items; to settle it, log section and id on add/remove and the id-level diff in
  `store_inventory`.
- **Avatar torch restore:** `xrr_restore_head_torch` is documented; add that night vision is not restored and
  the detector-slot devices stay cosmetic.
- **Known gaps:** the avatar dies silently (no `xrr_avatar\die*` sounds, `CActor::Load`). Code-issue row on
  the die sounds; the user wants the actor's.
- **"Movement and interpolation"** (`M_CL_UPDATE` / `OnClient()`): optional pointer to
  `../engine/networking.md#the-game-type-stays-single`.

### guides/session_lifecycle.md

- **Pstor caps:** "an over-cap key keeps its previous baseline instead of reading as a delete" holds only for
  the 4 KB value cap. A key past the 256-key or 64 B name cap reads as a delete (`sync/xrr_peer_pstor.cpp`
  `snapshot_capturable`, `report`). Code-issue row on the caps.
- **Decisions that stand:** "`PEER_LIVE` is not gated on `JOIN_PRE_COMPLETE` (`send_peer_live_if_settled`);
  the host handles it after it sent `JOIN_PRE_COMPLETE`, so the order is harmless." The user judged it not a
  problem, but two code-issue rows trace a replayed `LOAD_LEVEL` that gets an early `PEER_LIVE`; settle which
  holds before writing it.

### guides/coop_ui.md

- **"Squad and stash marks", render policy.** `render` runs every 500 ms: no spot while the commander carries
  a role spot (`XrrPdaSync::role_spot_on_srv`); warfare squads go to `warfare_visible` (the viewer's warfare
  display options); otherwise Lua `xrr_squad_pda_shows` per faction once per pass if defined; otherwise the
  vanilla `show()` tiers from the PDA slot (tier 2 same community, tier 3 not enemy), same level only. Hint =
  translated faction; spots are not serialized. The "(squad, actor) order" sentence holds for
  `warfare_visible`, not for the PDA-3 path (code-issue row on PDA-3 relations).
- **Known gaps:** `map_remove_all_object_spots` is unhooked (stated only in `lua_api.md`).

### guides/xrr_sync_reference.md

- **"ITEM_INTENT wire layout"** shows one per-item report layout (`u32 item_id`), peer to host only. That
  layout is ops 0-2 (`ADD`, `REMOVE`, `MUTATE`). The verbs have their own bodies, and `GIVE` also flows host
  to recipient (`XrrItemIntentOp` in `net/xrr_net_rpc.h`).

### gamma/mods/hideout_furniture.md

- **Section 4 still describes the retired two-channel model.** Rewrite the coverage table against world rows:
  which of I1 (entity), I2 (full CSE state), I3 (`se_object` mdata) a world row carries for each furniture
  class (lamp `CSE_ALifeObjectHangingLamp`, prop `CSE_ALifeObjectPhysic`, crate `CSE_ALifeInventoryBox`), at
  join and at runtime, and whether S2 / S3 still hold.

### gamma/nito_pack_triage_2026-09-21.md

- "15 uses of `xrr_script_event.send`": the tree holds 2 files with a send (`xrr_net_server.script`,
  `xrr_patch_warfare.script`). The 15 probably counts a NITO patch set that is not in the tree. Low
  confidence.

### journeys/xrr_mirror_story_identity.md

- A stale surge warning (the identity audit flagged it; not re-checked): the text says a mirror's `group_id`
  is 65535 and the surge sweep skips it for that reason, which no longer holds now that mirrors have squad
  rows.

### engine/alife-objects-ids.md

- **Release and destroy:** `CObjectList::net_Unregister` (`xrEngine/xr_object_list.cpp`) clears
  `map_NETID[id]` only if the slot still holds the object, so an id re-issued while the old object's destroy
  is still queued is not hidden from `net_Find`. A no-op in vanilla.
- **Ids / spawning:** `CLevel::PostponedSpawn` (`Level.cpp`) searches only `prefetch_events` and
  `spawn_events->queue`, so it misses the batch `CLevel::ProcessPrefetchEvents` has swapped out
  (`saved_prefetch_events.swap`) and M_SPAWNs still in `game_events`. It cannot answer "is this id's spawn
  pending". (See the code follow-up on `xrr_client_slots_clear`.)
- **Squad engine facts:** receive the move from `world_sync_creatures.md` (see there).

### engine/actor-avatar-npc.md

- **"Info portions":** add the two rejected shapes for the avatar's info. Binding the avatar's registry to id
  0 leaves `OnReceiveInfo` on the avatar, so host `actor_on_info_callback` listeners miss a swapped give.
  Redirecting `TransferInfo` alone leaves `has_info` under the swap reading the avatar.

### engine/networking.md

- **Orphan-frame paragraph** (after "with no session, `XrrIsHost()` is true"): add "C++ peer gates keyed on
  `xrr_is_peer_session()` (`mirror/xrr_mirror_registry.cpp`) go solo in those frames; creature-class gates
  use `xrr_peer_world()`, which holds until the level objects are removed."

### engine/render-physics-anim.md

- Draw-list items hold raw `ShaderElement*` from capture to draw. `model_Delete` is deferred while
  `g_bRendering`; a shader swap (`SetShaderTexture` / `ResetShaderTexture`, from Lua `set_shader` /
  `reset_shader` and the pool) is not. Upstream rows U31 / U32 already exist in `mt/upstream/known_defects.md`.

### engine/threads-timing.md

- **"Threading console variables":** "No xrRazom code reads or writes `g_mt_config`, `psDeviceFlags` or an
  `mt_*` variable" is false for `psDeviceFlags`: `xrr_probe_frame` (`net/xrr_perf_probe.cpp`) reads it and
  `xrr_force_always_active` / `xrr_restore_always_active` (`net/xrr_net_manager.cpp`) write `psDeviceFlags2`,
  none of them a threading bit. Proposed: "...`g_mt_config`, an `mt_*` variable or a threading bit of
  `psDeviceFlags` (`mtSound`, `mtPhysics`, `mtNetwork`, `mtParticles`)", as `mt/decisions.md` now says.
- **Deferred queue:** name the chain that runs on the worker during `Render()`: NPC `CInventory::Update` ->
  `_G.CActor_OnChangedSlot` -> `actor_on_changed_slot`. The actor itself is RT (already stated).

### Level music (no home)

- `sync/xrr_level_music_sync.cpp` is documented in no guide. It needs a section, and its silent early returns
  have a code-issue row.

### Code follow-ups (not doc edits)

- Rename the parameter `with_seed` to `with_cut` (it now means "with the cut"): `net/xrr_net_level_change.h`
  and `.cpp`, `net/xrr_net_send_level.cpp`, the call in `net/xrr_net_script.cpp`.
- Remove three dead peer NOP lines in `xrr_patch_client.script`: `xr_logic.create_items`,
  `bind_anomaly_field.load_state`, `pda.npc_on_net_spawn`. Re-verify each is dead before removing.
- Check `xrr_client_slots_clear` (`sync/xrr_entity_release.cpp`), used by `world_sync_objects.md` claim step 4:
  it tests `Level().PostponedSpawn(id)`, which cannot see the swapped-out prefetch batch or queued M_SPAWNs
  (see `engine/alife-objects-ids.md` above).

### CLAUDE.md (needs the user)

- **"Message protocol -> Adding a message", step 3:** it names `dispatch_one` as the reader; the reader is a
  case in the `dispatch_typed` chain (pre-gates, six `xrr_dispatch_*_msg`, the residual switch) in
  `net/xrr_net_rpc.cpp` or the domain's `net/xrr_rpc_*.cpp`. Proposed: "`net/xrr_net_rpc.cpp` or the domain's
  `net/xrr_rpc_*.cpp` - reader (a case in the `dispatch_typed` chain: pre-gates, six `xrr_dispatch_*_msg`,
  the residual switch; [code_architecture.md](docs/guides/code_architecture.md#inbound-dispatch))".
- **"xrRazom C++ layout", core/ anchor:** "`xrr_engine_bridge.h` (the only header engine files include)" has
  one exception: `xrEngine/x_ray.cpp` includes `net/xrr_net_init.h` (declaration-only
  `xrr_net_global_init` / `_shutdown`). Proposed: "(the only xrRazom header engine files include, bar
  `net/xrr_net_init.h` in `x_ray.cpp`)", or leave as is.
- **"xrRazom C++ layout":** one line linking the new guide: "Why the code is cut this way, and what
  `XrrNetManager` still owns: `docs/guides/code_architecture.md`."
- **"Logs":** the text implies separate installs per peer are the only route. `-overlaypath <dir>` re-roots
  `$logs$` and `$app_data_root$` after FS init (`CLocatorAPI`, `src/xrCore/LocatorAPI.cpp`); `-fsltx <file>`
  picks the fsgame ltx (`x_ray.cpp`). Never tried in co-op: at most a one-line note, no recommendation.

### Open questions

- **`docs/archive/`: delete or keep?** Default is delete (git keeps the text); the user has not decided. It
  holds 4 docs (`xrr_dyn_anomaly_ownership.md`, `xrr_nearest_player_actor_gates.md`,
  `xrr_step2_netmanager_shrink.md`, `xrr_step4_msg_table.md`) and `perf-legacy/`. If kept: `perf-legacy/40_broadcast_micro.md`
  cites a removed `strncmp("stalker_xrr_proxy")` in `xrr_ai_broadcast.cpp`.
- **Strays left for the structure step:**
  - `perf/84_pr27_review_findings.md` and `perf/85_pr27_review_round2.md` (PR 27 review rounds, audit-shaped).
  - `handoffs/xrr_issue62_wire_shapes_handoff.md` (one review follow-up still open).
  - `journeys/xrr_wounded_rescue_impl_results.md`: a polish backlog, not a post-mortem, with stale claims.
    It says hysteresis "exit 0.30 > enter 0.20" (code: ENTER 0.10, EXIT 0.20), "a wounded player that rides a
    save load arrives fresh" (a save keeps you down), and "no special rescuer anim shipped" (Leer's kneel and
    first-person clips shipped).
