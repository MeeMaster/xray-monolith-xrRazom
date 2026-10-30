# Ledger: docs/designs/world/xrr_host_authoritative_restrictors.md

Package W1 (group G3), target `docs/guides/world_sync_objects.md` "Classes with their own rules" (doors,
restrictors). `RL` = `xrRazom/gamedata/scripts/xrr_patch_restrictor_logic.script`, `LS` =
`xrRazom/gamedata/scripts/xrr_patch_logic_section.script`, `RW` = `src/xrGame/xrRazom/net/xrr_rpc_world.cpp`.

## 1. Verdict

**TRIM → `world_sync_objects.md`** (was FOLD). Phases 1 and 2 are built (PR 83, merged 2026-09-28, plus later fixes
`f71fcd546`, `17fa5c1f9`, `70fb22fc1`, `2b70b4af3`, `3f52ee5fb`). **Phase 3 is not built**: `ph_door` / `ph_idle` /
`ph_button` `xr_logic` still runs on both machines, which is why the `create_squad` self-latch suppression
(`xrr_suppress_condlist_info_sync`) still exists. The Noah oscillator (§6) is parked with it. Those two stay as a
short proposed doc (or one memory open item, if the user prefers). The guide today has two sentences on restrictors,
one of them too strong; the whole as-built model is missing.

## 2. Facts to fold

The model:
- **Each restrictor is classified once, from its whole ini** (`classify` / `scan`, RL), in `determine_section` and in
  the `initialize` wrap (a loaded restrictor skips `determine_section_to_activate`), only in a session or when about
  to host. Verdicts on `db.storage[id]`: `xrr_local`, `xrr_positional`, `xrr_scene`, `xrr_kill_gate`. **[missing]**
- **Local vs replicated.** A restrictor is *replicated* (`xrr_local == false`) when some `%…%` effect block leaves the
  machine; it is *local* when every effect is an info write the co-op info filter keeps local
  (`XrrPda():IsLocalInfoPortion`) or a machine-only effect (`MACHINE_EFFECTS`: `run_tutorial`, `stop_tutorial`,
  `disable_ui`, `disable_ui_only`, `enable_ui`, `sr_teleport`) (`block_is_shared`, RL). A local restrictor runs
  vanilla on every machine and is never replicated (`LS` `try_apply_logic_section` returns for it). **[missing]**;
  **[guide wrong]**: the guide says "Restrictor logic runs only on the host".
- **Host: team predicates.** `try_switch` (RL) replaces `xr_logic.try_switch_to_another_section`; on a host with peers
  and a replicated restrictor whose `st.logic` holds an `on_actor_*` condition (`has_actor_conds`, cached per
  `st.logic` identity), `team_try_switch` reads `on_actor_inside` / `in_zone` as ANY alive player, `outside` /
  `not_in_zone` as none, `dist_le_nvis` as the nearest player, `dist_ge_nvis` as every player beyond, `dist_le` as a
  player the NPC sees within N, `dist_ge` as all beyond and one seen. Primitives in C++:
  `xrr_players_any_inside`, `xrr_players_all_inside`, `xrr_players_nearest_dist_sq`
  (`player/xrr_player_manager.cpp`, alive players only), exposed as `XrrPlayers():AnyPlayerInside` /
  `AllPlayersInside` / `NearestPlayerDistSqr`. `ALL_PLAYERS_ZONES` (`xrr_patch_common.script`: the three arena zones)
  switch an `in_zone` test to ALL players. **[missing]**
- **Host: condlist functors** (`patch_functors`, RL): `dist_to_actor_le/ge` team-wide only when `actor` is the host's
  own actor (`team_actor`: combat-ignore condlists pass the enemy there); `actor_see_npc` also asks every avatar
  (`avatar:see(npc)`); `actor_near_smart` by the nearest player; `actor_has_item` returns the host's own inventory for
  a local restrictor and, for a kill gate, "every player inside holds it" (`all_inside_hold`). All skip local
  restrictors. **[missing]**
- **Peer: never evaluates a replicated restrictor.** `try_switch` returns false; `determine_section` returns the
  pending replicated section (`LS` `take_pending`) if the ini has it, else `"nil"`; `switch_to_section` refuses
  outside the replication apply (`_G.xrr_applying_logic_section`); `sr_timer`'s `on_value` is emptied around
  `update` on a peer (`patch_sr_timer_peer_gate`). The peer still runs the active scheme's `update` for its own actor
  (presentation schemes: `sr_psy_antenna`, `sr_particle`, the `sr_timer` HUD, `sr_cutscene`). **[missing]**
- **Section replication is `LOGIC_SECTION`** (World): the host writes it from the `switch_to_section` wrap and after
  `initialize_obj` (RL), only with peers; `xrr_world_send_logic_section` (RW) sends World from the host, to the host
  from a peer (doors). `handle_logic_section` (RW) refuses on the host a section for a `CSpaceRestrictor` (neither
  applied nor relayed); a door section is applied and relayed World. The peer applies through `OnLogicSection` →
  `_G.xrr_apply_logic_section` (`LS`), which parks it until the binder binds, refuses an unknown section, refuses
  `"nil"` for a door only (a save bakes it as deactivation), and skips a local restrictor. A joiner gets the current
  section from the row's `client_data`; `JOIN_INTERACTABLES` now carries only campfires
  (`xrr_collect_interactable_states`, `xrr_patch_activatables.script`). **[in-guide]** for the row and `LOGIC_SECTION`
  (World); the rest **[missing]**.
- **Effects: `RESTRICTOR_EFFECT`** (host → peer, `u8 effect, u16 restrictor_id, str args`; `xrr_world_send_restrictor_effect`
  / `_to`, RW). The sub-action is the row index of RL's `FX` table after `apply()` sorts it by name, so a mod's
  registration order does not matter; a peer runs `OnRestrictorEffect` → `REPLAY[name]` or `xr_effects[name](db.actor,
  its copy, p)` under `replaying`. One arriving at the host is dropped (`handle_restrictor_effect`). **[missing]**
- **Modes** (`FX`, RL): `GATED` (runs on the host only if the host is in the audience; relayed to audience peers),
  `ALWAYS` (always on the host too: `enable_ui`, `enable_imput`, `stop_tutorial`, the three `bar_arena_*`), `MOVES`
  (`wrap_moving`: the host runs it for the world work, steps back unless in the audience, sends the audience
  `move_actor` to where it landed), `ROUTED` (`teleport_actor`, decided by `xrr_patch_teleport` through `deliver`),
  `SOUND`, `PEER` (`resume_sound`, `move_actor`). `deliver(name, npc, p)` is the decision point. **[missing]**
- **Audience** (`audience`, `restart_audience`, RL): an arrival condition that switches restarts it from the players
  it matched (`st.xrr_arrival`); it grows with whoever is inside at later effects; a non-positional restrictor with
  nobody inside and nothing recorded takes the whole party (story triggers); cleared when the section returns to
  `nil`. A **scene** (`xrr_scene`: positional and some effect in `GATHERS` — `disable_ui`, `disable_ui_only`,
  `teleport_actor`, any `MOVES`) gathers players within `xrr_teleport_radius` (30 m, 0 = level) of those inside at
  arrival, then freezes the audience. **[missing]**
- **Kill gate:** `KILL_GATES` (`x16_timer_restrictor` → `good_psy_helmet`): the relay is throttled to one per 500 ms
  per restrictor (`KILL_RELAY_MS`), and each peer tests its own inventory in `OnRestrictorEffect`. **[missing]**
- **Sounds** (`patch_sounds`, RL): relayed on the start `xr_sound`'s own guards let through, never per call; the
  host's sample index leads the args and the peer plays exactly that sample (`replay_play_sound` overrides its own
  cooldown); an `actor_sound` theme goes to the audience and plays muted on a host outside it (so `sound_end` still
  advances the chain); loops and still-playing world tracks are replayed per joiner (`replay_sounds` from
  `OnClientReady`, `xrr_net_server.script`, via `SendRestrictorEffectTo`). **[missing]**
- **News:** `patch_pick_news` (RL) runs a replicated restrictor's condlist pick under `xrr_with_news_broadcast` on a
  host with peers, keyed on `storage_of(npc).xrr_local == false` (not `relayed_restrictor()`, which cannot hold
  there: the wrap sits outside the one that sets `xrr_in_condlist_effects`). **[in-guide: quest_task_sync.md share
  scopes]** — point there, do not restate.
- **Mod effects:** `register_effect(name, mode)` at file scope, refused after `apply()` (RL); worked example
  `xrr_patch_new_storylines.script`. **[in-guide: modding_guide.md §4.9]** — point there.
- **Tick rate near a peer:** `CScriptZone::shedule_Scale` (`script_zone.cpp`) uses the nearer of the host camera and
  the nearest peer (`xrr_nearest_peer_dist_sq`), so a restrictor beside a lone peer does not drop to ~1 Hz.
  **[missing]**
- **Doors:** a door section is written by any machine from `use_callback` (`SendLogicSection`,
  `xrr_patch_activatables.script`) and relayed by the host. **[in-guide]** ("Live changes ride `LOGIC_SECTION`").

## 3. Decisions worth keeping

- **Restrictors join the NPC model**: the host decides, peers follow the section. Running `xr_logic` on both machines
  against two different `db.actor`s let a peer close a host gate (`{-info}` latches) before the host's spawn ran.
- **The peer cannot simply switch restrictors off**: presentation schemes act on the local actor while their section
  is active, so the peer runs the replicated section's `update`.
- **A local restrictor stays per machine** when nothing it does leaves the machine (psy zones by each player's own
  helmet, the sleep prompt, `sr_teleport`'s own transition prompt).
- **Condlist T effects are positional** (the audience), never triggerer-only (misses the timer/info/signal-fired
  majority) and never broadcast (teleports bystanders). Scheme-internal T (`sr_cutscene`) runs on every machine that
  applied the section: the host must run every signal-emitting scheme or `on_signal` chains never advance.
- **No new row for sections:** `LOGIC_SECTION` is the old door row widened; a second "scripted section" row would be
  two sources of truth.
- **`RESTRICTOR_EFFECT` is a new row, not a reuse:** `WORLD_EFFECTOR` is broadcast-only, `TELEPORT_ALL` covers one
  effect, the avatar hit relay downs before it kills.
- **The sub-action codes live in Lua**: the engine never branches on the effect.
- **Effectors stay broadcast** (`WORLD_EFFECTOR`): in the base game every pairing with a T effect is info/timer
  fired. New Storylines needed its own gated effects.
- **The `create_squad` suppression stays while physics-object logic runs on the peer** (Phase 3 not built).

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Phase 3: `ph_*` logic gate + writer widening | yes: `LS` classifies only doors and restrictors; `xrr_suppress_condlist_info_sync` still set in `xr_effects.create_squad` (`xrr_patch_quest_story_effects.script`) | — | stays in `designs/` as a short proposed doc |
| Noah oscillator (`zat_b18_reset_memory` flips every frame while all are ≥100 m) | not re-checked; parked by design | — | same proposed doc |
| A peer avatar in a level changer on the host (`CLevelChanger::feel_touch_contact` accepts any alive `CActor`) | yes: no xrRazom guard in `level_changer.cpp` | "unverified" | ask user; proposed code_issues row K1 |
| x10 kill at zero, solo regression, Warlab chains | — | not run (design status) | ask user |
| New Storylines effects (§11.2) "not run in-game" | later commits (`2b70b4af3`, `70fb22fc1`) touched them | unclear | ask user |
| Arena all-players gate + X-16/X-10 audiences after the review follow-ups | code present | memory: never run | ask user (see `memory_W1_restrictors.md`) |
| `end_final_peace` teleports the others mid-video (known wart, §11) | by design | — | guide known gaps |
| A respawned peer's new avatar is not in an audience recorded before it; a dead peer still in one is relayed to | by design (§11) | — | guide known gaps |
| Quest NPC logic and task functors still act on the host's actor (`ht_npc_set_visual`) | §11.3 "not covered" | — | guide known gaps (or `gamma/mods/` for New Storylines) |

## 5. Contradictions

- **SI13 guide scope.** Guide: "Restrictor logic runs only on the host, which replicates the section". Code: local
  restrictors run vanilla on every machine; a peer runs the replicated section's scheme `update`. Guide wrong.
- **SI14 `create_squad` suppression.** Doc §4.4: deleted in Phase 1, with its C++ reader. Code: still present
  (`xrr_patch_quest_story_effects.script` sets it; `xrr_rpc_join.cpp` reads it), restored by `42dff447d` for physics-
  object logic. Settled by code.
- **SI15 `self.loaded = false` forcing.** Doc §4.2: keep it, fold its restrictor half into the gate. Code: no such
  forcing in `xrr_patch_client.script`; only `xrr_patch_logic_heal.script` re-derives a saved `"nil"`; RL classifies in
  `initialize` for loaded restrictors. Settled by code (the double level load it fought is gone with the cut).
- **SI16 id matching.** Doc §3: restrictor ids match because both load all.spawn; a mod-spawned restrictor is
  unsupported. Code: the peer's restrictors are the host's rows at the host's ids, and a runtime one arrives as a
  creation row. Settled by code; the "unsupported" caveat is gone.
- **SI17 join replay.** Doc §4.3: the restrictor bulk rides `JOIN_INTERACTABLES` with doors. Code:
  `xrr_collect_interactable_states` returns campfires only; sections come from the row's `client_data`. Settled.
- **SI18 locality rule.** Doc §4.2: local = no `%` block. Doc §10 already corrected it; code adds `sr_teleport` to the
  machine-only effects (`17fa5c1f9`). Settled by code.
- **SI19 mod rows.** Doc §11.2: "a row is kept whether or not the mod is installed". Code: `stop_cam_effector` is
  registered only when `utils_slht.script` exists (`xrr_patch_new_storylines.script`, `3f52ee5fb`), so the sorted `FX`
  numbering differs between installs with and without New Storylines. Settled by code as intent; the risk is a
  host/peer pair that disagrees on that script, which the config fingerprint probably rejects (New Storylines ships
  ltx). Proposed code_issues row K3, low.
- **SI20 arena loadout.** Doc §11: `bar_arena_teleport`'s `alife_create(…, AC_ID)` goes through `xrr_create_direct`
  on a peer. Code: the `_G.alife_create` shim sends only `level_changer` sections to `xrr_create_direct`; an id goes
  to the gated `alife():create`, exempt for the actor parent. Settled by code; outcome (one copy) unchanged.
- **SI21 (Q) row.** The scope table asks whether the doc keys the news scope on `relayed_restrictor()`. Doc §5 says
  only "under a share scope". Code: `patch_pick_news` keys on `storage_of(npc).xrr_local == false`, with a comment on
  why `relayed_restrictor()` cannot. No contradiction; `quest_task_sync.md` already states it correctly.

## Code comments

None wrong found in RL / `LS` / RW.

## Stale links

- `docs/guides/quest_task_sync.md` (doc table row and the restrictor paragraph), `docs/archive/xrr_nearest_player_actor_gates.md`
  header, `docs/README.md` row 103 → repoint to `world_sync_objects.md#classes-with-their-own-rules` (or its new
  restrictor subsection).
