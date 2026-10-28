# Host-authoritative restrictor logic

**Status:** Phase 1 committed on `feat/host-authoritative-restrictors`
(`25c0bcaed`, `2d183e1cf`) and verified in-game on GAMMA. Phase 2 implemented
2026-09-27, uncommitted. Verified in-game on GAMMA 2026-09-28, host + 1 peer:
arena, x16 in full, megaphones (join replay, matching tracks), Yantar airlock
hiss, the x10 countdown starting. Not run: the x10 kill at zero (a 650 s wait
in GAMMA) and the solo regression pass. The Warlab chains are left untested:
the level is cut content and too broken to reach them. Phase 3 not started. Written
2026-09-26. Where the implementation departed from this design, §10 and §11
say how.
**Supersedes:** `xrr_nearest_player_actor_gates.md` (its Stage 1 predicate table is
reused here; its "every machine derives" model is replaced). The join-replay
story-news fix already recorded "sync the host's restrictor active_section" as the
robust variant and deferred it as disproportionate for a cosmetic bug; two
gameplay-breaking reports now justify it.

---

## 1. Problem

A peer walking into a spawn trigger ahead of the host kills the event for everyone.
Reported twice: the Yantar tunnel pseudogiant after X-16, and a GAMMA run where every
X-16 ambush (`yan_zasada_restrictor*`), the controller respawn and the tunnel giant
failed while the peer led.

Mechanism, `yantar/yan_space_restrictor_0005.ltx`:

```
on_actor_inside = {-yan_giant_spawner_01} sr_idle@nil %+yan_giant_spawner_01 =spawn_object(yan_tonnel_gigant:yan_gigant_walk:0)%
```

1. **Host is blind.** `xr_logic.try_switch_to_another_section` tests
   `utils_obj.npc_in_zone(db.actor, zone)` — the host's actor only.
2. **Peer closes the gate.** The peer's copy of the restrictor fires for the peer's
   actor. Effects run in written order: `+yan_giant_spawner_01` syncs to the host,
   then `spawn_object` dies in the peer's `alife_create` stub. The host's
   `{-info}` gate is now false forever.
3. The existing guard (`xrr_suppress_condlist_info_sync`, set inside `create_squad`)
   is order-dependent: it covers `%=create_squad +info%` (34 vanilla sites) and
   leaks `%+info =create_squad%` (20 sites).

Root cause: **restrictors are the one scripted subsystem whose `xr_logic` runs on
both machines.** NPC logic is already host-only (mirror gate,
`ai_stalker.cpp:1389`); heli is host-driven kinematic replication. Restrictors run
twice, each against a different `db.actor`, and a pile of patches reconciles the
two runs after the fact.

## 2. Model

> Restrictors join the NPC model. The host drives every restrictor's section
> transitions against **all players**; the peer follows the host's section and
> never applies a restrictor condlist. The peer sees the results through the syncs
> that already carry them — spawned entities, infos, tasks, news, effectors.

| Machine | Switch evaluation | Condlist effects (`cond[3]`) | Scheme `update` for the local actor |
| --- | --- | --- | --- |
| Host | yes, team predicates | yes, routed by class (§5) | yes |
| Peer | **no** | **no** | yes, on the replicated section |

The third column is why the peer can't simply switch restrictors off: 58 of 317
restrictor files run a presentation scheme whose `update` acts on the local actor
while its section is active — `sr_psy_antenna`, `sr_teleport`, `sr_particle`,
`sr_timer` (HUD), `sr_deimos`, `sr_cutscene`. `sr_idle` (259 files) does nothing in
`update`; it is a pure switch vehicle. A section flipped on by *another* player is
harmless for `sr_psy_antenna` and `sr_teleport`: both self-gate on the local
actor's position (`db.actor_inside_zones[name]`, `object:inside(db.actor:position())`).
`sr_cutscene` does not (its `reset_scheme` teleports and locks the UI); see §7.2.

Answer to the July plan's objection to host derivation ("a peer standing next to it
never triggers `play_sound` locally"): that is a presentation-relay gap (§5, P),
not an authority problem.

## 3. Verified facts this rests on

| Claim | Evidence |
| --- | --- |
| Avatars fire host restrictor `zone_enter`/`zone_exit` | `CScriptZone` feel_touch has no type/alive/`Local()` filter (`script_zone.cpp:60-95`); avatar is `STYPE_COLLIDEABLE` with a cform (`Actor_Network.cpp:527-613`, `xr_object.cpp:143-155`). Vanilla drops it in Lua: `bind_restrictor.on_enter` filters `obj:id() == AC_ID`. |
| Every restrictor on the host's level is online | `CSE_ALifeSpaceRestrictor::can_switch_offline()` is false (`xrServer_Objects_ALife.cpp:834-849`). |
| Restrictors far from the host camera tick at ~1 Hz | `shedule_Scale` = camera distance / 200 → 30–1000 ms (`xrSheduler.cpp:359-363`). |
| One chokepoint for switching | Every `sr_*` scheme's `update` calls `xr_logic.try_switch_to_another_section`; the only direct switch is `sr_timer.script:44`. |
| Restrictor ids match across machines | Both machines load the same `all.spawn`, which gives fixed ids. No base script spawns a `space_restrictor` dynamically, so section replication keys on id — `DOOR_STATE` already relies on static `all.spawn` ids the same way. The rule against id-keyed deferred queues concerns dynamic entities. A mod-spawned restrictor is unsupported: drop its pending entry on level unload. |
| Applying a section runs no effect-bearing `cond[3]` | Checked: across every `sr_*.script` the only condlist picks are `sr_timer.script:44` (`update`) and `sr_cutscene`'s `cam_effector_set` (`update` / `select_effect`, which `reset_scheme` reaches through `zone_enter`). Those cutscene condlists are the `enabled`/`looped` strings in `cam_effector_sets`: info gates, plus one info write (`jup_b219_cam_10`, `%+jup_b219_entering_underpass%`) that every machine applying the section sets identically — idempotent under info sync. No `set_scheme`/`reset_scheme`/`activate` body runs an `=effect`. |
| `avatar:see(npc)` is live on the host | `game_object:see` → `CScriptGameObject::CheckObjectVisibility` (`script_game_object.cpp:336`): for any `CActor` it reads `memory().visual().visible_now(obj)`, gated on `g_Alive()` only. `CActorMemory` is a `vision_client` (`actor_memory.h`) that registers itself with the scheduler in its constructor at a 100 ms cadence (`vision_client.cpp:29-34`) and runs the eye query + `visual().update` from its own `shedule_Update` with no `CurrentEntity`/`Local()` gate; `CActor::reload` enables it for every actor. Its eye is `m_actor->cam_Active()` (`actor_memory.cpp:38`); `CActor::UpdateCL` has no early return before its unconditional `cam_Update` (`Actor.cpp:1137-1192`), `CActorMP` does not override `UpdateCL`, and `CXrrPeerAvatar::UpdateCL` calls `inherited`, so every actor's active camera is positioned each frame (`ActorCameras.cpp:591`). The avatar's active camera is `eacLookAt` (`xrr_peer_avatar.cpp:56`) with yaw/pitch from the replicated torso; `CCameraLook::UpdateDistance` (`cameralook.cpp:103`) ray-picks backward from the head point and clamps the eye to the first hit, so it sits behind and above the avatar, never inside a wall. Targets must be `CEntityAlive` (`CActorMemory::feel_vision_isRelevant`); `should_ignore_object` skips nothing relevant. The vision client already runs for every avatar today; the wrap adds a Lua call, no scheduler entry. Verified by reading, not yet in-game. |
| `on_signal` is emitted by the scheme, locally | `action_cutscene:cutscene_callback` sets `st.signals["cameff_end"]`; `bar_arena_triger` advances on it. A signal only exists on the machine whose scheme ran, so the host must run every signal-emitting scheme (§7.2). |
| Ids of `ph_door` sections already replicate | `DOOR_STATE` (`xrr_rpc_world.cpp:210`) carries `(id, active xr_logic section)`, `JOIN_INTERACTABLES` bulks it, `xrr_patch_activatables.script:11` applies it through `switch_to_section` with a pending table. This is the row §4.3 generalizes. |

## 4. Phase 1 — authority flip (one change set; the halves are not separable)

Host predicates alone leave the peer's latch race; the peer gate alone makes the
host blind to peers — worse than today.

### 4.1 Host: team predicates

Wrap `try_switch_to_another_section` (session-active only; solo stays vanilla):

| Condition | Co-op meaning |
| --- | --- |
| `on_actor_inside`, `on_actor_in_zone` | ANY alive player inside |
| `on_actor_outside`, `on_actor_not_in_zone` | NO alive player inside |
| `on_actor_dist_le_nvis` | ANY player within N |
| `on_actor_dist_ge_nvis` | ALL players beyond N |
| `on_actor_dist_le` | ANY player within N **that `npc:see()`s** (vanilla: `see_actor(npc) and dist <= N`) |
| `on_actor_dist_ge` | `npc` sees some player and ALL players beyond N |

The `see` variants matter for NPC schemes only; a restrictor's `see` is trivial.

- **Zero allocation.** This runs per tick per scheme object. Compute players only
  when `st.logic` holds an `on_actor_*` entry. Add C++ primitives in the
  `NearestPlayerInRangeXZ` shape over `dummies().host_ids()` + the host actor:
  `AnyPlayerInside(zone_id)`, `NearestPlayerDistSqr(pos)` — alive-filtered, no
  `alive_proxies()`.
- `on_actor_in_zone` reads `db.actor_inside_zones` (local actor only, 8+ other
  readers). Leave that table alone; the predicate asks `AnyPlayerInside` by zone
  name instead.
- **Zero allocation, continued.** Cache "has an `on_actor_*` entry" on `st` when the
  logic is parsed, rather than scanning `st.logic` every tick.
- **Condlist functors are the other half of "where is the player".** Switch
  predicates cover `try_switch`; the `{=…}` functors inside `pick_section_from_condlist`
  test the host's `db.actor` too, and today the peer's info sync is the backdoor
  that carries peer-reached state to them (see the War Within fix: `pri_a16_sr_light`
  `on_info = {=actor_near_smart(pri_a25_smart_terrain:50) …} %=give_task(lttz_oa_rogue)%`).
  With the peer gated, that backdoor closes, so the host wraps must be complete.
  Counts across the base `configs/scripts` corpus:

  | Functor | Uses | Team semantics |
  | --- | ---: | --- |
  | `npc_in_zone` | 262 | unchanged (tests an NPC, not the actor) |
  | `dist_to_actor_le` | 191 | ANY player within N |
  | `dist_to_actor_ge` | 115 | ALL players beyond N |
  | `actor_see_npc` | 39 | ANY player sees the NPC |
  | `actor_on_level` | 6 | ANY player on the level |
  | `actor_near_smart` | 1 | ANY player within N |
  | `actor_in_zone`, `actor_inside_zone` | — | already wrapped, `patch_actor_in_zone_team` |

  The host-side `actor_near_smart` team wrap was tried once and reverted because
  the peer's own copy fired first and closed the gate; the §4.2 peer gate is what
  makes it viable now. All position functors get the same primitive. **Scope:**
  the position functors and the `on_actor_*` switch predicates are team-wide
  for every caller (NPC schemes included — the fix for the dormant `on_actor_*`
  actor-anchored sites);
  the inventory functors below are restrictor-scoped. `actor_see_npc` → "ANY
  player sees the NPC" works with `avatar:see(npc)` as is: the avatar's visual
  memory is live on the host (§3). Its eye is the collision-clamped third-person
  look-at camera, so it can peek over cover the first-person eye could not;
  acceptable for a scheme gate. If it ever matters, `CActorMemory::camera` can
  read `cameras[eacFirstEye]` for a player dummy behind a bridge predicate —
  `cam_Update` positions that camera for every actor too (`ActorCameras.cpp:597`).
- **Actor-STATE functors, classified.** Swept the 324 base files with an `[sr_*]`
  section; the corpus-wide counts (`actor_has_item` 107, `actor_has_weapon` 44)
  are mostly NPC/task logic. Inside restrictors they fall into four classes:

  | Class | Files | Rule |
  | --- | --- | --- |
  | `actor_has_item`, `actor_has_item_count` gating world effects (`+info`, `give_task`, `inc_counter`, `spawn_object`) | 15: `kat_gunslinger_cache_room`, `jup_b16_logic_oasis`, `jup_b47_logic`, six `lx8_sr_*` document rooms, `mar_add_quest_on_object`, `pri_a16_sr_light`, `pri_hotel_zone`, `zat_a2_sr_light`, `zat_b103_logic` | **Team wrap, restrictor callers only: ANY player holds it.** `db.actor:object(sec)` plus each alive avatar's `:object(sec)` — avatars carry their full inventory on the host. `actor_has_item_count` iterates the `actor` argument, so pass each player in turn. The wrap gates on `npc` being a restrictor (`db.storage[npc:id()].stype == modules.stype_restrictor`); the 107 corpus uses are mostly task/NPC condlists whose follow-on `remove_item`/reward effects act on the host inventory, and a team-true there would strip an item the host does not hold. Today a peer picking up the documents stalls these quests (the peer's own `give_task` is suppressed and the host never holds the item); the wrap fixes that as a by-product. |
  | Helmet-driven `sr_psy_antenna` section choice, no effects anywhere in the file | 16 psy-zone files (`*_psy_zone_*`, `yantar_psi_radiotion_*`, `bun_psi_radiotion_75`, `pri_a25_psy_effect_restrictor`, `sar_monolith_noise`, `pas_b400_field_general`, `agru_fantoms_zone`) | **Local restrictor** (§4.2): every machine keeps running vanilla, because each player's antenna must follow their own helmet. |
  | `x16_timer_restrictor`: `on_actor_inside = {+switcher_off} nil, {=actor_has_item(good_psy_helmet)} nil, %=kill_actor%` | 1 | Dedicated patch: the positional T rule delivers `kill_actor` to the players inside, and the helmet check must run per target, not once on the host. |
  | `actor_community(actor_monolith)` (`bun_deactivate_radar`, `x10_timer_restrictor`), `actor_in_surge_cover` (`pri_a28_sr_horror`) | 3 | Host's state. A Monolith-host party walks through the field as vanilla would for the host; document, no wrap. |

  `bar_arena_rank_checker` is parked today for the same reason as the last row
  and reads the host's rank under host authority — acceptable, the arena is one
  fight for the party.
- `patch_actor_in_zone_team` (`xrr_patch_common.script:497-521`) **stays**. It
  covers the `{=actor_inside_zone(x)}` checks inside `pick_section_from_condlist`,
  a different call site from `try_switch`. Only its body changes, from
  `alive_proxies()` to the new primitive.
- `patch_arena_start_gate` (`xrr_patch_common.script:540-590`) **stays**. It writes
  `db.actor_inside_zones` for `bar_arena_waiter` / `bar_arena_sr` /
  `bar_arena_waiter_out` with ALL-players semantics so door 1 does not close on
  the first player in. The new `on_actor_in_zone` predicate bypasses that table,
  so the ALL override must feed the primitive instead: a per-zone-name
  `ALL_PLAYERS_ZONES` set consulted by the predicate (`AllPlayersInside(zone_id)`
  beside `AnyPlayerInside`). The patch's `bar_arena_actor_inside` wrap is a
  condlist functor and stays as is.
- **T effects route by position, not by pick (belongs in this phase).** Once
  predicates are team-wide, a peer-fired `%=teleport_actor%` / `%=disable_ui%` /
  `%=run_tutorial%` runs on the **host's** actor. A "triggerer recorded for the
  pick" does not cover it: the corpus fires T effects mostly from non-actor
  conditions — `level_prefix_space_restrictor_0000.ltx` runs `disable_ui` at
  `on_timer 300`, `teleport_actor` at `on_timer 1500`, `enable_ui` at
  `on_timer 4000`; `warlab_decoding.ltx`, `pri_a28_sr_evac.ltx` (on_info →
  disable_ui, on_game_timer → enable_ui) and `bar_arena_triger.ltx` (on_info →
  disable_ui, on_signal → enable_ui) have the same shape, and the arena is
  cross-restrictor (the driver sets the info, the triger fires). The T effects
  also ignore their `actor` argument and hit `db.actor` directly
  (`xr_effects.script:1600,1990,3818`), so the by-name wrap is the only lever.
  Rule: **a T effect fired by a restrictor condlist applies to every alive player
  inside that restrictor at fire time**, host included, host actor via the
  vanilla call. The target set is kept on `st` as the restrictor's *audience*
  until its section returns to `nil`; when a later T effect in the same chain
  finds nobody inside (the Agroprom teleport at 1500 moves everyone out before
  the `enable_ui` at 4000, `save/restore_actor_position` pairs likewise), it
  applies to the audience as recorded, never to "the last player" — two peers
  inside would leave one UI-locked forever. Seed the audience from the inside
  set at the chain's first T effect. Phase 1 ships the host half of this rule
  (run locally only if the host actor is in the audience); Phase 2 adds the
  relay to the peers in it.
  **Scope the wrap to condlist context** (`_G.xrr_in_condlist_effects`, already
  raised around `pick_section_from_condlist` by `xrr_patch_quest_story_effects`):
  `sr_cutscene` calls `xr_effects.teleport_actor` / `disable_ui` / `enable_ui`
  directly from `zone_enter` and `cutscene_callback`, and those must stay
  vanilla so the host's own cutscene teleports and locks it even when the host
  actor is outside the restrictor (§7.2). Condlist T = positional; scheme-internal
  T = everyone, via section replication.
- `CScriptZone::shedule_Scale` override using `xrr_nearest_peer_dist_sq`, same
  shape as `CCustomMonster::shedule_Scale`.
- NPC schemes use the same wrap, which also wakes NPC logic dormant near a lone peer.

### 4.2 Peer: gate

- `try_switch_to_another_section` returns false on a peer when `npc` is a
  restrictor (`clsid.script_restr` / script zone) — **unless the restrictor is
  local**. A restrictor is local when no section of its ini carries a `%…%`
  block. `cfg_get_switch_conditions` parses lazily, one section at a time in
  `set_scheme`, so the active section's `cond[3]` is not enough: scan every
  section's lines for `%` once in `initialize_obj` and store the verdict on `st`. Local restrictors run vanilla on every machine — the peer
  gate, the host team predicates and the host functor wraps all skip them — since
  nothing they do leaves the machine, and the 16 psy zones (§4.1) need each
  player's own helmet and position. The host's `LOGIC_SECTION` writer skips them
  too (same flag, same ini on both machines).
- `sr_timer.script:44` switches directly with an effect-bearing `on_value`
  condlist: gate it the same way.
- `xr_logic.initialize_obj` must still run on the peer: it builds `db.storage[id]`,
  the ini, the scheme bindings and the activation times. Replace only its
  effect-bearing step, `determine_section_to_activate` (the `active =` condlist
  pick, `xr_logic.script:1264`). A peer restrictor gets the replicated section if
  one is pending, else `"nil"`, and switches when the section arrives. Compose with
  the existing wrap in `xrr_patch_logic_heal.script:80`.
- **Keep the `self.loaded = false` forcing** (`xrr_patch_client.script`, restrictor
  and physics binder `update` wraps, from c812e1c0a): the peer's new-game flow
  loads the level twice and the second load leaves `loaded = true` with empty
  state, and `initialize_obj` skips `determine_section_to_activate` entirely when
  `loaded` is true — the replacement above would never run. Fold the restrictor
  half into the new gate wrap; the physics half is untouched until Phase 3.
- Belt: on a peer, a restrictor's section changes only inside the replication
  apply.
- **Not gated:** `bind_restrictor.on_enter/on_exit`. `db.actor_inside_zones` feeds
  `sr_psy_antenna`, `actor_status` and `surge_manager` for the peer's own actor.
- `sr_cutscene.script:142-214` evaluates its own `enabled`/`looped` condlists with
  `npc = nil`. Expected to be pure effector gates — **verify before relying on it**.

### 4.3 Section replication

**No new row.** `DOOR_STATE` already is this message: `(id, active xr_logic
section)`, any→host→others (`send_up_or_fanout`, because a peer opens doors and
the send sits in `use_callback`, never in `switch_to_section`), bulked by
`JOIN_INTERACTABLES`, applied on the peer by
`xrr_patch_activatables.script` through `switch_to_section` with a pending table
for ids whose binder has not bound yet. Minting a "scripted object section" row
beside it would be two sources of truth for one concept. Instead:

- Rename `DOOR_STATE` → `LOGIC_SECTION` (row rename is free; the table
  fingerprint covers it) and add the restrictor writer: the host sends on every
  restrictor `switch_to_section` and after `initialize_obj`. **That writer is
  gated on `XrrIsHost()`**: the peer's apply goes through the same
  `switch_to_section`, and an ungated hook would echo every replicated section
  back up. The door writer (`use_callback`, any machine) is unchanged.
- Move the pending/apply helper out of `xrr_patch_activatables` into a small
  `xrr_patch_logic_section.script` that accepts any `db.storage` entry with an
  `ini` (door check `to.ph_door` becomes "binder initialized"), keeping the
  refusal of a section the local ini lacks. The door apply also refuses `"nil"`
  (a save bakes it as deactivation); for a restrictor a host-side `nil` must
  apply, or the peer's presentation scheme keeps running after the host's
  stopped. Keep the refusal door-only.
- Join: the restrictor bulk rides the same join-flow bulk as doors.
- The apply runs the scheme's activate and never touches `cond[3]` (§3, still to
  confirm per scheme).

### 4.4 Deleted in Phase 1

| Patch | Why it dies |
| --- | --- |
| `STORY_NEWS` suppression (`xrr_patch_quest_story_effects.script:226-243`) | The peer's restrictors no longer replay the story chain on join. |
| `xrr_condlist_proximity` + its `xr_conditions` wraps (`:247-256`) | Existed to tell a peer's real trigger from a replay. |
| `give_task(proximity)` → `SendQuestAccept` forward (`:270-274`) | The host runs `give_task` itself — **only once the `actor_near_smart` team wrap (§4.1) is in**; the forward is what makes War Within work today. |
| `create_squad` suppression flag (`:212-222`) + C++ reader (`xrr_rpc_join.cpp:115-123,198,214`) | The peer no longer latches restrictor infos. Checked the other consumer: outside restrictor files `=create_squad` appears only in task configs (`tm_*.ltx`, 66 `on_init`/`on_complete`/`on_fail` sites). A peer accepting in dialog does run `on_init` first — `xrr_patch_quests.script:680` calls the original `give_task` before it sends `SendQuestAccept` — but none of the 66 lines carries a condition block, so no `{-latch} … =create_squad +latch` gate exists in task context for the peer's early `+info` to close; the host's own `create_squad` on that line is unconditional. The 5 latched infos are read as `-info` only by task `precondition`s (stop re-offering a done task) and one smart `spawn_num`, which the host's own latch flips moments later anyway. Dialog `create_squad` calls go through `dialogs_*.script` functions, not condlists, so the flag was never raised there. Safe to delete. |
| Arena driver parking + `arena_realign_*` + exit watchdog (`xrr_patch_client.script:118-280`, the `ARENA_*` tables and the arena branch of the restrictor `update` wrap) | Replaced by section replication. Re-test the arena. **Not** the `self.loaded = false` forcing in the same wraps (§4.2). |

**Stays:** `SUPPRESS_ON_PEER`'s peer half (dialog/task condlists still run on the
peer), `CRATE_FAMILY`, the fetch double-pay mute, `SetClientCreateGate`.

## 5. Phase 2 — effect routing on the host

Counts are effect calls in the 317 base restrictor files.

| Class | Effects | Channel |
| --- | --- | --- |
| **W** world state | `spawn_object` 302, `create_squad` 104, `remove_npc` 66, `teleport_squad` 45, `give_task` 40, smart-terrain ops | Runs on host; existing world/task/info sync. Nothing to build. |
| **P** presentation | `run_cam_effector`, `run_postprocess`, `play_sound_on_actor` | Already broadcast (`WORLD_EFFECTOR`, `xrr_patch_effects.script`). |
| | news, `send_tip` | `GAME_NEWS`: the host runs a replicated restrictor's condlist pick under a share scope ([`xrr_news_broadcast_policy.md`](../features/xrr_news_broadcast_policy.md) §4). |
| | **World sounds:** `play_sound` / `stop_sound` / `play_sound_looped` / `stop_sound_looped` on the restrictor id, theme `type = 3d` (56 themes) or `looped` (14) | **Gap.** Relay `(id, theme, faction, point)` to every peer; the peer runs the same `xr_sound` call on its copy of the restrictor (shared ids). Distance decides who hears it. |
| | **In-head sounds:** `play_sound` with a `type = actor` theme (8: `agru_snorks`, `psy_blackout`, `bun_monolith_call_1`, `rad_hat_1`, `rad_hat_2`, `esc_nimble_order_ready`, `sar_monolith_call`, `sar2_monolith_call`) | **Gap.** `actor_sound` plays 2D on `db.actor` whatever id it was given, so it is personal: relayed to the audience only, like a T effect. |
| **T** players inside the restrictor | `disable_ui` 18, `enable_ui` 16, `run_tutorial` 10, `stop_tutorial`, `teleport_actor` 5, `kill_actor` 2, `hit_actor`, `save/restore_actor_position`, `bar_arena_teleport`, `bar_arena_teleport_2`, `bar_arena_weapon_slot` | **Gap.** Phase 1 runs these on the host only when the host actor qualifies (§4.1 positional rule); Phase 2 relays them to every peer in the audience, never to everyone. |

The T table is the one hand-maintained list. It lists vanilla `xr_effects` that
act on `db.actor`; it is not per-mod.

### 5.1 The relay

One row, `RESTRICTOR_EFFECT`, host → peer, reliable:

```
u8 effect, u16 restrictor_id, str args      // args = the condlist's p, joined by ':'
```

`play_sound` alone leads its args with the sample index the host's theme
picked.

`effect` is the sub-action: the row index of the `FX` table in
`xrr_patch_restrictor_logic.script`, which both machines ship. The engine
carries it without reading it, so a new effect is a table row. The peer runs
`xr_effects[name](db.actor, <its copy of the restrictor>, p)`. Addressing is
the host's choice and not part of the payload: one send per audience member
for a T effect or an in-head sound, a broadcast for a world sound. A
`RESTRICTOR_EFFECT` arriving at the host is dropped.

It shares the reliable lane with `LOGIC_SECTION`, so an effect lands ahead of
the section switch that follows it in the same condlist.

Not reused, and why: `WORLD_EFFECTOR` is broadcast-only and cosmetic;
`TELEPORT_ALL` applies through the radius sync's own handler and covers one
effect of thirteen; the avatar hit relay downs a peer before it kills it.

| Mode | Effects | Host runs it | Relayed to |
| --- | --- | --- | --- |
| gated | `disable_ui`, `disable_ui_only`, `run_tutorial`, `kill_actor`, `hit_actor`, `save/restore_actor_position`, `teleport_actor` | if in the audience | audience peers |
| always | `enable_ui`, `stop_tutorial`, `bar_arena_*` | always | audience peers |
| world sound | `3d` / `looped` themes, `stop_sound`, `stop_sound_looped` | always | every peer |
| in-head sound | `actor` themes | always, muted outside the audience | audience peers |

- **Sounds relay on the start, not on the call.** `bun_deactivate_radar` and
  `gen_play_sound` call the effect from a section-less `on_info`, every tick;
  `xr_sound`'s own guards swallow the repeats, and the relay follows what they
  let through.
- **Loops and running tracks are state.** Most start while the host loads a
  level, before any peer is ready, so every client-ready replays the active
  ones.
- **`teleport_actor`** is decided inside `xrr_patch_teleport`'s wrapper: a
  replicated restrictor's condlist teleport goes to the audience, whatever
  `xrr_sync_teleport` says; every other teleport keeps the radius rule. A
  scheme's own teleport (`sr_cutscene`) runs locally on each machine that
  applied the section.
- **Kill gate.** The x16 kill is relayed to every peer in the audience and the
  peer tests its own inventory for the helmet. The condlist re-fires every
  tick, so the relay is throttled to one per 500 ms per restrictor.

## 6. Phase 3 — physics-object logic

`ph_door`/`ph_idle`/`ph_button` `xr_logic` also runs on both machines. Same gate,
same `LOGIC_SECTION` row (§4.3), which doors already use — Phase 3 is the peer
gate plus widening the writer to every `ph_*` switch and the `self.loaded`
forcing's physics half.

**The July plan's Noah oscillator is NOT fixed by this doc.** `zat_b18_noah.ltx`
(NPC logic, host-only already) gives `zat_b18_reset_memory` on
`on_actor_dist_ge_nvis = 100` and `zat_b18_noah_door.ltx` clears it on `on_info`.
Under host authority the host still flips it every frame while everyone is
≥100 m away (ALL-beyond-N is permanently true there), bidirectional info sync
ships every edge host→peer, and a replicated door section would ship every flip
too. What this doc removes is only the peer's own re-derivation. Parked: fix it
at the source (`BlockInfoPortion`-style local filter for that one info, or an
edge-coalescing send for infos that flip within one tick) as its own task
before Phase 3 widens the row to doors' switches.

## 7. Decisions needed

1. **Duals** — `outside`/`not_in_zone`/`dist_ge` = NO player inside/near.
   *Recommended.*
2. **Replicated `sr_cutscene` runs for everyone — a constraint, not a preference.**
   The host must run every signal-emitting scheme, or `on_signal` chains
   (`bar_arena_triger` on `cameff_end`) never advance (§3). Replication then
   gives the peers the same cutscene, which matches today (both machines already
   run the triger) and the arena's ALL-players entry gate. Triggerer-only is
   ruled out. This is the deliberate split with §7.3: the cutscene's own
   scheme-internal teleport/UI calls run on every machine that applies the
   section; only condlist-fired T effects are positional.
3. **Condlist T-effects** — positional (§4.1): every alive player inside the
   restrictor at fire time, with a last-satisfier fallback. Triggerer-only and
   broadcast are both rejected: the first misses the timer/info/signal-fired
   majority, the second teleports bystanders.

## 8. Risks

- **Between Phase 1 and Phase 2 the peer loses two things it gets today** from its
  own restrictor copy:
  - `play_sound` on restrictors is silent on the peer.
  - T effects for a peer inside the restrictor (tutorial popups, UI locks,
    teleports) don't reach the peer; the Phase 1 rule only decides whether the
    host actor gets them.
- The `SendQuestAccept` deletion needs the `actor_near_smart` team wrap in the
  same change set. The other half is confirmed: a host-side `give_task` goes
  through `task_manager.CRandomTask:give_task` → `broadcast_task`
  (`xrr_patch_quests.script:675-684`), so peers receive it.
- `actor_community` / `actor_in_surge_cover` (3 files, §4.1) read the host's
  state; the `x16_timer_restrictor` kill needs its dedicated patch before Phase 1
  ships, or the ANY-player helmet wrap spares a helmetless peer walking in while
  the host wears the good helmet.
- The GAMMA report's "controller door didn't open until the controller was
  killed" is **untraced**. `x16_locked_door` opens on
  `+yan_labx16_switcher_primary_off`, and GAMMA's Miracle Machine Remake overrides
  X-16 files. Don't assume it's this class.
- Peer-visible latency: one host tick plus RTT for any restrictor-driven event.
- GAMMA overlays: no mod registers a new restrictor scheme, but mod condlists may
  call mod-defined T effects. Audit the GAMMA restrictor effect set before Phase 2.
- **Level changers** (`level_changer.cpp:121-209`) accept any alive `CActor`: a
  peer avatar walking into one probably pops the host's transition prompt, every
  5 s. Unverified; separate bug, test it.

## 9. In-game gates

Phase 1:
- Peer alone ahead through the X-16 exit tunnel: the giant spawns, and the peer
  log shows no `InfoP send +yan_giant_spawner_01`.
- Peer alone in a psy-antenna zone: the local effect still works.
- A peer dialog `+info` still reaches the host.
- War Within: a peer alone within 50 m of `pri_a25_smart_terrain` gives the party
  `lttz_oa_rogue` (the `actor_near_smart` wrap replaces the deleted forward).
- A peer in a base's sleep zone (`sr_sleep`) gets its own "press Use to sleep"
  prompt and can sleep; the host outside it gets no prompt (local restrictor).
- A peer alone picks up an X8 document room's papers: the host's `lx8_documents`
  counter advances (`actor_has_item` ANY-player wrap).
- A helmeted peer alone in a psy zone gets the helmet section; the helmetless
  host outside it is unaffected (local restrictor).
- An `actor_see_npc`-gated restrictor fires when only the peer has line of
  sight to the NPC (avatar visual memory, verified by reading only).
- The arena works for the host, including door 1 staying open until every player
  is in the waiter zone. The peer's half is a Phase 2 gate (§10).
- Solo session byte-identical.

Phase 2 (host + 1 peer):
- A peer-triggered world `play_sound` restrictor is audible on the peer; a
  distant player does not hear it.
- A peer joining a level with a running restrictor loop hears it.
- A helmetless peer walking into `x16_timer_restrictor` dies; a helmeted one
  does not, including right after a rejoin.
- The x10 radiation timer kills the recorded audience: whoever started the
  countdown, plus the players inside at 5 s and at zero. A player who never
  entered survives, including when the countdown resumes from a save.
- The Warlab projector chain takes the whole party: teleport → `disable_ui` →
  `enable_ui`. Not testable in practice; it stands as the rule for any
  info-fired chain.
- A peer in the arena gets gear deposit, loadout, and exit teleport with its
  own gear back. The ownership filter keeps the host's gear off the peer and
  the peer's off the host.
- A restrictor teleport does not drag a bystander along via the 30 m radius.
- Solo is unchanged.

## 10. Phase 1 as built

Departures from the design above, each because the code disagreed with it.

- **The arena is not covered by section replication** (§4.4, last row). Sections
  replicate; effects do not. `bar_arena_triger` fires `=bar_arena_teleport` and
  `bar_arena_comment_fight_*` fire `=bar_arena_teleport_2`, and a peer that never
  evaluates those condlists gets no gear deposit, no loadout and no exit teleport.
  The arena is a Phase 2 gate. The peer-side loadout capture and the peer
  branches of `patch_arena_gear_ownership` stay in place for that relay to drive.
- **The `x16_timer_restrictor` peer kill is deferred to Phase 2** (§4.1, §8). The
  helmet clause is true only when every player inside holds the helmet, and the
  host's actor is killed per its own helmet. A helmetless peer survives until the
  `kill_actor` relay exists: killing it through the avatar hit relay downs it
  first, and can kill a helmeted peer whose gear has not reached its avatar
  after a rejoin.
- **`actor_has_item` / `actor_has_item_count` were already party-wide** for every
  caller (`xrr_patch_quests`), so no restrictor-scoped wrap was built. The new
  wrap gives local restrictors the host's own inventory back.
- **`actor_on_level` is not wrapped**: every player is on the host's level.
- **Distance functors are team-wide only when `actor` is the host's actor**;
  combat-ignore condlists pass the enemy in that argument.
- **`sr_timer`'s `on_value` pick** runs its effects before any switch can be
  refused, so the peer runs the scheme's `update` with an empty `on_value`.
- **Audience** (§4.1): an arrival predicate (`on_actor_inside`, `on_actor_in_zone`,
  `on_actor_dist_le*`) starts a new audience; every other condition addresses the
  recorded one. With nobody inside and nothing recorded, the audience is every
  player — most T effects fire from `on_info`/`on_timer` with the actor outside
  the restrictor's own shape.
- **"Local" means no effect leaves the machine, not "no `%` block"** (§4.2). An
  effect block is shared unless every entry is an info write the co-op info
  filter keeps local (`IsLocalInfoPortion`) or a UI-only effect with no relay
  (`run_tutorial`, `stop_tutorial`, `disable_ui`, `disable_ui_only`,
  `enable_ui`). In the base game this makes exactly three configs local:
  `sr_sleep.ltx` and `pri_a16_sr_sleep.ltx` — the peer's own "press Use to
  sleep" prompt, which the `%`-only rule took away — and
  `red_bridge_control_logic.ltx`, whose tutorial now follows each player's own
  position.
- **The host always runs `enable_ui`, `stop_tutorial` and the `bar_arena_*`
  effects**, whatever the audience. `sr_cutscene` locks the UI outside any
  condlist and `bar_arena_triger` releases it with a condlist `enable_ui`; a
  positional miss there would leave the host locked. The arena's entry gate
  already requires every player. Phase 2 still relays all of them to peers.
- **The host draws every replicated `sr_timer` countdown**, including the x10 and
  x16 ones while only a peer is in the field.
- **`on_actor_in_zone`** tests the player's position against the zone; vanilla
  reads the touch contact, which fires on the bounding sphere slightly earlier.
- **T-effect wraps install from `on_game_load`**, to sit above
  `xrr_patch_teleport`'s wrapper, which never calls the original. A host in the
  audience still teleports everyone within that wrapper's radius. *Both undone
  in Phase 2, §11.*
- **`WORLD_HUD_TIMER` is deleted**: the peer runs the replicated `sr_timer`
  section, which draws the countdown itself.
- **The host refuses a peer-sent restrictor section in C++**, before the relay.
- **The Agroprom chain in §4.1 and §9 is dead content**
  (`level_prefix_space_restrictor_0000` starts in `sr_idle@nil`); the warlab
  projector chain is the live example.

## 11. Phase 2 as built

Decisions taken at the design step, and departures from §5.

- **Info-fired chains take the whole party.** `mon_monolith_proektor_restr`
  fires on `+warlab_door_opened`, which a door sets, and
  `warlab_deactivate_generators` on `+end_final_peace`, which the tutorial's
  `function_on_stop` sets. Neither carries a position, so "players near the
  trigger" would need an invented anchor and radius. Known wart:
  `end_final_peace` arrives when the first player's video ends or is skipped,
  so the others are teleported mid-video.
- **Effectors stay broadcast** (`WORLD_EFFECTOR`). In the base game every
  restrictor that pairs `run_postprocess` / `run_cam_effector` with a T effect
  is info- or timer-fired, so its audience is everyone and the two coincide.
  GAMMA breaks that: New Storylines' hidden-threat restrictors fade to black
  from `on_actor_inside` (§11.1).
- **`kill_actor` uses the recorded audience**, like every other T effect. A
  player who entered the x10 field and left still dies at zero, as in vanilla.
- **The whole-party fallback is for story restrictors only.** A restrictor
  whose ini has an arrival condition anywhere (`on_actor_inside`,
  `on_actor_in_zone`, `on_actor_dist_le*`) is positional: its audience is the
  recorded one plus whoever is inside, and may be empty. The verdict comes
  from the ini, so it survives a load; the recorded audience does not
  (`db.storage` is rebuilt), and without this rule an x10 countdown resumed
  after a load killed every player.
- **An arrival seeds the audience** with the players inside, in the same table
  emptied in place. The x10 audience no longer depends on `rad_hat_1` having
  started, and the x16 arrival, which re-fires every tick, allocates nothing.
- **In-head sounds always play on the host, muted when it is outside the
  audience.** Decided as "play only when a signal waits"; built as muted
  because the section-less condlists call `play_sound` every tick and only
  `xr_sound`'s own state, which playing keeps, tells a start from a repeat.
  `sound_end` therefore always advances the chain (`bun_deactivate_radar`,
  `sar2_space_restrictor`). The host still gets the subtitle.
- **The sub-action's codes live in Lua**, not in a C++ enum: the engine never
  branches on the effect.
- **T-effect wraps install in `apply()`.** The one-shot `on_game_load` install
  of §10 existed only to sit above `xrr_patch_teleport`'s wrapper, which now
  asks `deliver()` itself.
- **A relayed `play_sound` overrides the peer's own sound guards.** The host's
  guards already passed the start; the peer's cooldown and busy flags are
  rolled independently and would drop it. The relay carries the host's sample
  index ahead of the args, and the peer offers its theme that one sample, so
  every shuffle mode plays the host's line. GAMMA's megaphone themes are
  `rnd`; leaving those to each machine gave host and peer different tracks.
- **A track still playing is replayed at client-ready** (`resume_sound`, world
  sounds only), beside the loops. The peer starts it from the beginning, so it
  runs offset from the host until the next track, and it never cuts a track
  already playing on that peer. Without it a peer heard nothing for up to a
  whole megaphone track after every level load.
- **A relayed effect stays on the peer even before its restrictor is
  classified**: `deliver()` answers "run it here" for the whole replay, so a
  relayed teleport can never fall through to `PEER_TELEPORT_REQUEST`.
- **An audience teleport lands every player on the same point**: the peer runs
  vanilla `teleport_actor`, without the radius sync's ±0.5 m spread.
- **A `dist_le` arrival seeds by the restrictor's shape**, not by the distance,
  so a player who triggered it from outside is not recorded. No base
  restrictor with a T effect or an in-head sound arrives that way.
- **Arena loadout arrives once.** Vanilla `bar_arena_teleport` creates it with
  `alife_create(…, AC_ID)`, which on a peer goes through `xrr_create_direct`
  before the capture wrap in `xrr_patch_client` spawns each section again.
  The in-game gate showed one copy of each item, so the first create yields
  nothing a player keeps.
- **An audience id with no connected peer is dropped at the send.** A dead
  peer still in a recorded audience is relayed to; a respawned peer's new
  avatar is not in an audience recorded before it.

### 11.1 GAMMA audit

24 restrictor files from 8 enabled mods. No mod overrides `x16_timer_restrictor`,
the Warlab chains or the arena restrictors. `x10_timer_restrictor` resolves to
"G.A.M.M.A. X10 spawn rebalance" (one timer, `start_value = 650000`), which
fits as is.

| Effect | Mod | Acts on `db.actor` | Verdict |
| --- | --- | --- | --- |
| `ht_ds_domik_st_prestart_cut_scene` | 197- New Storylines | teleport, plus a spirit spawn | `xrr_patch_new_storylines`, moves |
| `ht_pri_b35_teleport_actor` | 197- New Storylines | teleport, position stashed in a Lua local | `xrr_patch_new_storylines`, gated |
| `ht_pri_a17_play_sound` | 197- New Storylines | in-head sound through `xr_sound` directly | `xrr_patch_new_storylines`, gated |
| `ht_run_postprocess`, `ht_run_cam_effector_global` | 197- New Storylines | screen effectors, never mirrored | `xrr_patch_new_storylines`, gated |
| `ht_stop_postprocess` | 197- New Storylines | removes one | `xrr_patch_new_storylines`, always |
| `ht_add_mine` | 197- New Storylines | reads the actor's position for a world spawn | `xrr_patch_new_storylines`, one mine per player inside |
| `enable_imput` | base game, used by New Storylines | input + weapon slot | base T list, always |

Everything else in those files is world state or already relayed.

### 11.2 Mod effects

A mod's actor effects join the relay through the mod's own patch, which calls
`register_effect(name, mode)` at file scope. `apply()` sorts the rows by name
before numbering them, so a sub-action code does not depend on which patch
registered first, and a row is kept whether or not the mod is installed.

- **moves** is for an effect that teleports the actor and does world work in
  the same call. The host always runs it, for the world work; it records where
  it landed, steps back unless it is in the audience, and sends the audience's
  peers that point (`move_actor`). Nothing of the mod's body is copied.
- **`stop_cam_effector` is relayed to the audience as well as broadcast.** The
  broadcast removes an effector under its relayed id; a peer that ran
  `ht_run_cam_effector_global` holds it under the id the condlist names.
- **Built 2026-09-28, not run in-game**: no save reaches the quest yet. An
  offline harness over stubs covers the host, peer and solo paths.

### 11.3 Scenes

A restrictor fires on the first tick a player is inside it, so a teammate two
metres behind was left out of the cutscene, could walk into it, and then got
only its tail: the exit teleport and `enable_ui`.

A restrictor is a **scene** when it waits for a player to arrive and some
condlist of it takes the player out of play (`disable_ui`, `disable_ui_only`,
`teleport_actor`, any `moves` effect). Both are read from its ini.

- **The arrival gathers the nearby players**: whoever is inside, plus whoever
  stands within `xrr_teleport_radius` (30 m, 0 = the whole level) of a player
  inside. Distance is measured from the players that walked in, not from one
  another, so it does not chain across the map.
- **The audience is then fixed** until the restrictor returns to `nil`. A
  latecomer gets none of the scene.
- **This narrows rule 6 of the Phase 2 brief**: a scene's teleport does take a
  teammate within the radius. Every other restrictor teleport still goes to
  the players inside only.
- **One base-game restrictor is a scene**: `zat_b5_check_for_start_stalker_quest`
  (`on_actor_inside` → `disable_ui`, then `sr_cutscene@cam1`). Its cutscene is
  scheme-internal and already runs on every machine, so the wider audience
  changes only who gets the condlist's `disable_ui`. The kill fields have
  neither effect and stay strictly inside.
- **A restrictor whose only effects are UI ones is still local** (§10) and
  never reaches this rule: each machine evaluates it for its own actor.
- **Not covered:** the quest's NPC logic and task functors, which still act on
  the host's actor (`ht_npc_set_visual` copies the host's look), and the
  vanilla effectors in these chains, which stay broadcast to every peer.
