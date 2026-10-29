# Wounded / Rescue Teammate — design & implementation plan

Status: **APPROVED 2026-07-11. Stages 1–3 IMPLEMENTED 2026-08-01
(`WOUNDED_STATE = 0xAA`, proto 68, core in `sync/xrr_wounded.{h,cpp}` +
`ui/xrr_wounded_render.cpp` + `xrr_wounded.script`). First host+peer run
2026-08-01 PASSED: wounded enter/exit both sides, healing, 3rd-person +
input blocks, medkit consumption, PDA news, damage reduction + slow,
one-shot protection. FAILED: crawl animations (both machines kept standing)
→ fixed by shipping the curated `xrr_wounded.omf` (see §2/Stage 0);
animation re-test + the remaining §8 details (late-join marker, two-rescuer
race, hold-break resets) still pending.**
Branch: `feature/wounded-rescue` (off `develop`). Slot/proto are canonical only
at the source (`xrr_net_rpc.h` / `xrr_net_handshake.cpp`) — re-verify when
Stage 2 starts. Line anchors in §9 predate the shared-id-space refactor; the
2026-08-01 drift check (all mechanisms intact) is recorded at the end of §9.

## 1. Feature summary (requirements)

1. Player HP reaching ~20% ⇒ enters **wounded** state.
2. A hit that would be lethal from HP > 20% ⇒ death is avoided, player enters
   wounded at a low-HP floor instead. (Implicit converse: lethal damage while
   *already* ≤ 20% / wounded ⇒ real death.)
3. While wounded: forced 3rd-person camera (see own body crawling), 85–90%
   damage reduction, crawl-slow movement using the xrMPE clips
   `wounded_idle`, `wounded_walk_fwd/back/l/r` (all five confirmed in the
   local pack payload — see Stage 0 for exact source OMF).
4. Wounded player cannot open inventory / use items / switch weapons.
5. Rescue restores 1st person and removes all blocks.
6. Self-recovery possible via pre-applied healing boosters or armor/helmet
   `health_restore_speed` upgrades.
7. Party HUD (`xrr_peer_hud` peer list) marks a teammate who needs rescue
   next to their health bar (icon or bar recolor).
8. Rescuer: no special animation. Aiming at a wounded teammate in range shows
   "Hold X to rescue" (à la *Press F to talk*); holding fills a circle
   indicator around the crosshair **bottom-to-top** (not a radial sweep).
   Default hold time 3 s (tunable).
9. Rescue consumes one medkit from the rescuer (any type, cheapest first).

## 2. Architecture decisions (from research)

**Authority: the wounded state is owned by the wounded player's own machine.**
Each player's local `CActor` is the sole health authority — avatars swallow
hits and relay them to the owner (`CXrrPeerAvatar::Hit`,
`xrr_peer_avatar.cpp:961-966`; peer applies at `xrr_rpc_npc_hit.cpp:292-322`);
avatar health is clamped > 0 and avatar death arrives only via `PLAYER_DIED`.
So: threshold detection, lethal-hit clamp, damage reduction, self-recovery,
and rescue-grant arbitration all run **on the owner**; everything else is a
replicated *presentation* of that state.

**The engine already has the "avoid death" mechanic.**
`CEntityCondition::UpdateCondition` (`EntityCondition.cpp:314-324`) implements
a last-chance clamp: if `curr_health > m_fKillHitTreshold` and the staged
delta would kill, health is set to `m_fLastChanceHealth` instead. The config
keys (`killing_hit_treshold` / `last_chance_health` / `invulnerable_time`) are
all `0.0` in Anomaly's `actor.ltx` (mechanism present, disabled). We drive
these fields at runtime while the co-op session is active — align-with-vanilla,
and byte-identical behaviour when xrRazom is inactive. Damage is *staged*
(`m_fDeltaHealth`) on hit and *applied* on the condition tick, with death
polled only afterwards (`entity_alive.cpp:236-248`) — so this one seam sees
the lethal delta before it commits.

**Healing keeps working while damage is gated.**
`CEntityCondition::ChangeHealth` applies positive deltas even when
`CanBeHarmed()` is false (`EntityCondition.cpp:181-185`), and booster regen /
outfit-helmet `health_restore_speed` flow through `m_fV_HealthRestore`
(`EntityCondition.cpp:642`, `Actor.cpp:2641-2643`). Self-recovery therefore
needs **no plumbing**: any pre-applied heal-over-time raises HP normally; the
exit rule is simply "HP climbed back above the exit threshold".

**Local actor and avatar share the animation path.**
`CXrrPeerAvatar : CActorMP` runs the same `CActor::g_SetAnimation` on the
streamed `mstate`. One wounded-anim override seam in `g_SetAnimation` serves
both the local player's 3rd-person body and every avatar. The
`xrr_full_body_motion()` virtual (`Actor.h:316`, consulted at
`ActorAnimation.cpp:447-449`) already presets legs+torso+head to one clip —
exactly what a full-body crawl needs.

**Anim delivery = curated `xrr_wounded.omf` (settled by testing 2026-08-01).**
The bundle-only plan (use the xrMPE clips in place, unprefixed) FAILED its
first in-game run: actor and avatar kept standing on both machines. The
bundle's copies live only in `soldier_animation.omf` (military visuals) and
`stalker_animation_new.omf` (referenced by nothing), so `ID_Cycle_Safe`
never resolves them on the actor/avatar visuals. Delivery is therefore the
plan's original drop-in OMF: `build_xrr_wounded_omf.py` (xRazom-anims
tooling) extracts the five crawl clips from the bundled
`stalker_animation_new.omf` into
`xrRazom\gamedata\meshes\actors\modded_stalker_animations\xrr_wounded.omf`,
renamed `xrr_wounded_*` (no vanilla-name collisions). The engine globs that
folder into every `stalker_animation`-referencing visual — actor hero body
and all avatars — with zero code. Bonus: no runtime dependency on the xrMPE
bundle.

**Replication template = `WPN_STATE_EDGE`.** Reliable, any-originator,
host-relays-to-others (`xrr_net_manager_send.cpp:57-71,124-130`;
`xrr_rpc_player_sync.cpp:993-999`), with join-seed absolutes. One new message
`WOUNDED_STATE` (slot: next free, 0x9B taken) with a leading sub-action byte covers
enter/exit/rescue-request/rescue-result.

**Rescue arbitration = owner grants, first request wins.** Simpler than the
NPC_LOCK claim model: the rescuer completes the 3 s hold, sends
`RESCUE_REQUEST` (medkit **not yet consumed**), the wounded player's machine
grants the first request and denies the rest, and the rescuer consumes the
medkit only on `RESCUE_RESULT(granted)`. No lock state to leak on disconnect,
no double medkit burn, one extra RTT that the user never perceives.

## 3. State machine (owner-side)

```
NORMAL ──(health falls to ≤ ENTER_T via damage/drain, falling edge only)──► WOUNDED
NORMAL ──(staged delta lethal && curr > ENTER_T → engine last-chance clamp)─► WOUNDED (HP = FLOOR)
WOUNDED ─(RESCUE_REQUEST granted: HP := REVIVE_HP, medkit boost)───────────► NORMAL
WOUNDED ─(HP rises to ≥ EXIT_T via boosters/armor regen)───────────────────► NORMAL
WOUNDED ─(HP hits 0: reduced damage / bleed still accumulates)─────────────► DEAD (vanilla path, PLAYER_DIED)
WOUNDED ─(session drops below 2 connected players)─────────────────────────► NORMAL (exit at current HP)
```

No "give up" action — there is no respawn mechanic, so a voluntary death has
no upside; revisit if/when respawns are added (user decision 2026-07-11).
Failure clock = the wounded-scaled bleeding only.

Tunables (single constants block first, MCM sliders later):
- `ENTER_T = 0.10` — wounded entry threshold.
- `FLOOR = 0.10` — HP set by the lethal-hit clamp (`last_chance_health`), i.e.
  the clamp lands exactly on the entry threshold.
- `EXIT_T = 0.20` — self-recovery threshold (hysteresis vs. ENTER_T so regen
  ticking at 0.101 doesn't flap).
- `REVIVE_HP = 0.30` — HP after being rescued, wounds cleared (plus the consumed
  medkit's booster profile applied to the woundee).
- `REVIVE_RAD = 0.30` — radiation ceiling after a rescue. Radiation does not
  decay on its own and rad-damage reworks scale health loss steeply off it, so
  an uncapped dose re-downs the rescued player immediately.
- `DMG_SCALE = 0.12` — wounded incoming health-damage multiplier (≈ 88% reduction).
- `INVUL_S = 2.0` — invulnerability window armed on every wounded entry, not only
  the clamp path (`CEntityCondition::xrr_arm_invulnerable`). The engine skips the
  whole health application inside it, so it absorbs bleeding too.
- `BLEED_OUT_S = 60` — floor on the real seconds a full downed budget survives
  bleeding. `DMG_SCALE` alone is proportional, so a maxed bleed still burned
  `FLOOR` in ~9 s; the drain is now additionally capped at
  `FLOOR / BLEED_OUT_S` per real second. Real, not game, seconds — the window is
  a teammate's run across the map, so it must not shrink with `time_factor`.
- `HOLD_MS = 3000`, `RESCUE_DIST = 2.5 m`.

Entry detection details:
- **Falling edge only** — evaluated where health deltas are applied
  (owner's `CActorCondition::UpdateCondition` seam): previous tick > ENTER_T,
  now ≤ ENTER_T. Spawning / loading / level-transitioning with low HP does
  NOT re-enter wounded (peer transition = fresh join with persisted low HP —
  must not strand the player in a loop).
- **Lethal clamp** — while session-active and NOT wounded, set
  `m_fKillHitTreshold = ENTER_T`, `m_fLastChanceHealth = FLOOR`,
  `invulnerable_time = INVUL_S`. While wounded (or session inactive) all three
  revert to 0 ⇒ real death possible. Rule 2 falls out of the vanilla branch with
  zero new logic in the hot path.
- A scripted kill through `db.actor:kill(db.actor)` still kills — intentional
  (emissions, psy, thirst). A script *health write* at or below ENTER_T
  (`set_health_ex(0)`) does not: the external-health seam downs the player
  instead ([actor-avatar-npc.md](../../engine/actor-avatar-npc.md#scripted-health-writes-and-death)).
- **Downed while seated** — entry ejects the player from any holder (a car seat
  or a mounted gun) with `use_HolderEx(nullptr, true)`, as `CActor::Die` does, so
  `eDetachVehicle` and the seat vacancy fire as for an F exit and the avatar
  crawls on every screen. The exit skips the capsule fit test, which tests the
  spot the player got in from. `attach_Vehicle` refuses a downed player, scripted
  attach included. The eject runs before the weapon block, so the block holsters
  the weapon the exit restores and leaving wounded draws it again.

Damage reduction: scale the per-hit health-delta increment by `DMG_SCALE` in
the owner's `CActorCondition::ConditionHit` path (staging sites
`EntityCondition.cpp:444+`; measure delta before/after and scale the
increment, NOT `m_fHealthHitPart`, which is config-shared). Bleeding
(`CEntityCondition::UpdateHealth`) is scaled by the same factor while wounded
and then rate-capped to `BLEED_OUT_S` — it becomes the natural soft bleed-out
clock instead of an artificial timer (see Q1). `m_bIsBleeding` is computed
before the seam, so the indicator still reads true.

## 4. Presentation (wounded player, local)

| Concern | Mechanism |
|---|---|
| 3rd person | `Actor()->cam_Set(eacLookAt)` (`ActorCameras.cpp:39-45`, unconditional); full body renders because `renderable_Render` only culls the body in `eacFirstEye` (`Actor.cpp:2166-2194`). Restore `eacFirstEye` on exit. Block kCAM_1/2/3 while wounded. |
| Anims | New `m_xrr_wounded` flag on `CActor`; checked at the top of `g_SetAnimation` (near `ActorAnimation.cpp:447`): full-body preset `xrr_wounded_idle` when stationary, `xrr_wounded_walk_fwd/back/l/r` from the `mcFwd/mcBack/mcLStrafe/mcRStrafe` leg flags (mirror of `:455-468`), resolved via `ID_Cycle_Safe` with vanilla fallback. Same code fires for avatars. Enter/exit transitions (`to_wounded_0`/`wounded_to_idle_0`) are Stage-4 polish. |
| Weapon | `db.actor:hide_weapon()` / `restore_weapon()` (`SetWeaponHideState(INV_STATE_BLOCK_ALL)`, `script_game_object_inventory_owner.cpp:1478-1494`). |
| Input blocks | Script-side `on_key_press`/`on_key_hold` swallow list while wounded: `kINVENTORY, kWPN_1..6, kARTEFACT, kNEXT_SLOT, kPREV_SLOT, kUSE, kDROP, kQUICK_USE_1..4, kACTIVE_JOBS, kCAM_1..3` (Lua sees keys before the actor, `Level_input.cpp:187-192`; the MCM-style callback path). Movement + mouse-look untouched. Close open UIs (actor menu/PDA) on entry. |
| Movement | Engine-side while wounded: strip `mcSprint|mcJump` from mstate and apply a crawl factor in the accel-scale block (`Actor_Movement.cpp:284-314`, alongside `m_fCrouchFactor` at `:298`); also gate `CanSprint`/`CanAccelerate`. Factor tuned so `wounded_walk_*` doesn't foot-slide (~0.3–0.4 of walk, tune in-game). |
| Own-screen hint | "You are wounded — a teammate can rescue you" text (+ Stage-4: vignette/heartbeat polish, rescuer-progress echo). |

All engine edits guarded through `xrr_engine_bridge.h` predicates /
`m_xrr_wounded == false` early-outs — baseline path byte-identical solo.

## 5. Wire protocol

`WOUNDED_STATE` (slot: next free, 0x9B taken) (reliable), leading `u8 sub`:

| sub | dir | payload | effect |
|---|---|---|---|
| 0 ENTER | owner → host → all | `u64 snetid`, `u8 cause` (threshold/lethal-clamp) | set avatar wounded flag; GAME_NEWS "X is down!" |
| 1 EXIT | owner → host → all | `u64 snetid`, `u8 reason` (rescued/self/died-cleanup), `u64 rescuer_snetid` (0 if none) | clear avatar flag; news "X was rescued by Y" |
| 2 RESCUE_REQUEST | rescuer → host → owner | `u64 target_snetid`, `char[] medkit_section` | owner grants first, denies rest |
| 3 RESCUE_RESULT | owner → host → rescuer | `u64 target_snetid`, `u8 granted` | rescuer consumes medkit on granted |

- Four symmetric changes per CLAUDE.md (enum / writer / reader / Lua handler
  if needed). Bump `XRR_PROTOCOL_VERSION` (canonical in
  `xrr_net_handshake.cpp`).
- **Join-seed:** host maintains a wounded-set keyed by netid (beside
  `XrrPlayerDummyRegistry`); a joining peer receives ENTER edges for currently
  wounded players during Phase A (same absolute-seed pattern as
  `WPN_STATE_EDGE`).
- Avatar apply: wounded flag + shared `g_SetAnimation` override; streamed
  `mstate` already carries crawl direction; while wounded the full-body preset
  naturally suppresses torso-aim overlays.
- The AI_FLAGS byte is full and `PLAYER_STATE` needs no change — wounded is a
  low-frequency edge, not per-tick state.

## 6. Rescue interaction (rescuer-side)

Per-frame check (C++ `xrr_wounded.cpp` tick or thin Lua):
`level.get_target_obj()` → `is_player_dummy_local(id)` → netid via dummy
registry → in local wounded-set → `get_target_dist() ≤ RESCUE_DIST`.

- **Prompt:** DLL-direct HUD draw `xrr_render_rescue()` hooked beside
  `xrr_render_tags()` in `CHUDManager::RenderUI` (`HUDManager.cpp:285`), same
  pattern as chat/tags/nameplates. Text from `ui_xrrazom.xml`:
  "Hold [%s] to rescue" / "Rescue requires a medkit" when the rescuer has none.
- **Key:** intercept **kUSE (F)** in `on_key_press`/`on_key_hold` only while a
  valid rescue target is under the crosshair (swallow so `ActorUse()` doesn't
  fire) — matches the "Press F to talk" UX with no new bind (decided, §7.5;
  a dedicated `kXRR_RESCUE` bind via the `kXRR_TAG` precedent remains the
  fallback if the intercept proves fragile).
- **Hold:** accumulate while key held AND target valid (aim + range + still
  wounded); break resets progress. `HOLD_MS = 3000`.
- **Progress circle, bottom-to-top:** no clipper API exists on `CUIStatic`;
  use the `CUIStaticItem::SetTextureRect` crop trick from `xrr_tag_render.cpp`:
  draw the empty-ring texture full, then the filled variant with texture rect
  `[0, (1-p)·H, W, H]` at a matching screen offset — grows upward. Needs one
  small DDS asset (ring + filled ring).
- **Complete:** pick cheapest medkit (`medkit`/`medkit_army`/`medkit_scientic`
  present in inventory, min `cost` from ini — consume precedent:
  `xrr_patch_wounded.script:93-100` `consume_own`), send RESCUE_REQUEST,
  consume on granted RESULT. Owner on grant: `HP := max(HP, REVIVE_HP)`,
  apply the medkit section's booster profile, EXIT edge, restore camera/
  input/weapon.

## 7. Decisions (user, 2026-07-11)

1. **Bleed-out / failure clock:** no artificial timer and **no "give up"
   action** — pointless without a respawn mechanic; revisit if/when respawns
   are added. Wounded-scaled bleeding is the only failure clock.
2. **No one-shot deaths:** confirmed intended — any lethal hit from > 20% HP
   wounds instead of killing; no damage-cap exception.
3. **Gate:** feature arms only with ≥ 2 connected players; not applied solo or
   before peers join. Session drops below 2 while wounded → exit wounded at
   current HP (no free heal, no death).
4. **Enemy behaviour:** vanilla targeting kept for v1 — the damage reduction
   already serves the survival purpose. NPC deprioritization of downed players
   stays an optional Stage-4 item.
5. **Rescue key:** held **F** (kUSE intercept while aiming at a downed
   teammate). No new bind.
6. **Revive HP:** flat `REVIVE_HP` + consumed medkit's booster profile; no
   per-medkit-tier scaling.
7. **While wounded:** fully disarmed — the pack has no pistol-case wounded
   clips and none are planned. Torch/NV not explicitly restricted (leave
   working unless testing shows otherwise).
8. **PvP/friendly fire:** no special rules — FF damage wounds like any other
   damage.

Consistency note: the bar arena ([quest_task_sync.md](../../guides/quest_task_sync.md#the-bar-arena)) locked "death = vanilla, no
revive" for the bar arena. If this ships, decide whether the arena keeps that
exception (recommend: yes, arena stays vanilla — it's a scripted minigame).

## 8. Stages

### Stage 0 — Animation assets: curated OMF (DONE 2026-08-01)
- First attempted as NO WORK (use the bundled xrMPE clips in place,
  unprefixed) — **failed the first host+peer run**: both machines kept the
  standing pose, because the clips only exist in OMFs no actor/avatar visual
  references (`soldier_animation.omf` = military visuals only;
  `stalker_animation_new.omf` = referenced by nothing).
- Shipped fix: `D:\Playground\prison\xRazom-anims\build_xrr_wounded_omf.py`
  extracts the five crawl clips from the bundled `stalker_animation_new.omf`
  into `xrRazom\gamedata\meshes\actors\modded_stalker_animations\xrr_wounded.omf`
  (5 motions, ~129 KB), renamed `xrr_wounded_*` in both the chunk-15 param
  blob and the chunk-14 keyframe header. `xrr_wounded_crawl_clip` returns the
  prefixed names.
- Note: `idle_to_wounded_*` / `wounded_to_idle_0` transitions live in
  `stalker_scripts_animation.omf` — that is the **vanilla scripted-NPC wounded
  set** (lying pose), likely NOT pose-compatible with the xrMPE crawl; verify
  visually before using them as Stage-4 enter/exit transitions.
- ✅ Checkpoint: crawl clips resolve + play on the actor body and avatars
  (re-verify in the next run; everything else in Stage 1–3 already passed the
  2026-08-01 host+peer session — see Status).

### Stage 1 — Local wounded state (single-machine, debug-gated)
New `src/xrGame/xrRazom/sync/xrr_wounded.{h,cpp}` (state owner, tick, config
constants) + minimal guarded engine seams:
- Falling-edge threshold entry + runtime last-chance fields (lethal clamp).
- `DMG_SCALE` on staged health deltas + scaled bleeding while wounded.
- `m_xrr_wounded` anim override in `g_SetAnimation`; camera force + restore;
  movement clamp (`Actor_Movement.cpp` block + sprint/jump strip).
- Lua side (`xrr_wounded.script`): input swallow list, hide/restore weapon,
  close open UIs, own-screen hint; debug enter/exit command for solo testing.
- Self-recovery exit at `EXIT_T`.
- ✅ Checkpoint (solo, debug gate): `wounded_*` clips resolve on the actor body
  (`ID_Cycle_Safe` non-null — confirms the xrMPE-bundle delivery, see Stage 0);
  enter at 20%, crawl anims in 3rd person for all 4 directions + idle, inputs
  blocked, damage visibly reduced, pre-applied booster self-revives, debug exit
  restores everything cleanly, vanilla behaviour untouched with the gate off.

### Stage 2 — Replication
- `WOUNDED_STATE` (next-free slot) ENTER/EXIT (writer/reader/Lua handler), proto bump.
- Avatar wounded flag + crawl anims driven by streamed mstate; host
  wounded-set + join-seed; cleanup at `release_player_dummy`
  (`xrr_net_manager.cpp:1070-1087`) and level-transition rejoin.
- GAME_NEWS "X is down!" / "X was rescued".
- **Party HUD indicator:** expose the wounded flag to Lua on the `XrrPlayers()`
  facade (e.g. `IsPeerWoundedAt(idx)` beside `GetPeerHealthAt`,
  `xrr_net_script.cpp`); `xrr_peer_hud.script` shows a "needs rescue" marker
  next to the health bar (icon static from `ui_xrrazom_hud.xml`, or bar
  recolor as fallback).
- Session gating per §7.3 (≥ 2 connected players; auto-exit when dropping
  below); runtime-only (not persisted in PeerDb — disguise precedent).
- ✅ Checkpoint (host+peer): either side goes down → other side sees crawl in
  all directions AND the rescue marker in the party HUD (cleared on exit);
  late-join sees an already-wounded player crawling; disconnect of the wounded
  peer clears state everywhere.
- Run `netproto-reviewer` on the new message.

### Stage 3 — Rescue interaction
- Target detection, prompt + bottom-to-top ring (`xrr_render_rescue` DLL draw,
  DDS asset, `ui_xrrazom.xml` strings incl. rus).
- Hold logic on intercepted kUSE (§7.5), medkit pick/consume,
  RESCUE_REQUEST/RESULT arbitration, revive application (§7.6).
- ✅ Checkpoint: full loop both directions (peer rescues host, host rescues
  peer); no-medkit prompt variant; hold broken by looking away/walking out of
  range resets; two rescuers → one medkit consumed, one denied.

### Stage 4 — Polish (each item optional, user-prioritized)
- Enter/exit transition clips (verify pose compatibility — see Stage 0 note);
  heartbeat/vignette on the wounded screen; PLAYER_TAG world marker over
  downed players; MCM sliders (threshold, hold time, damage scale, revive HP);
  NPC target-deprioritization (optional per §7.4).
- ~~Decouple from the xrMPE bundle~~ — DONE early: the curated
  `xrr_wounded.omf` became the primary delivery when the bundle-only approach
  failed in-game (see Stage 0). No bundle dependency remains.

## 9. Key anchors (for implementation)

| Concern | Anchor |
|---|---|
| Lethal clamp seam | `EntityCondition.cpp:314-324`; fields `EntityCondition.h:279-282`; actor.ltx keys all 0.0 |
| Delta staging / reduction | `EntityCondition.cpp:444+` (ConditionHit), apply `EntityCondition.cpp:277-323`, death poll `entity_alive.cpp:236-248` |
| Bleeding / regen | `EntityCondition.cpp:639-645`; boosters `ActorCondition.cpp:780-783,1030`; outfit regen `Actor.cpp:2641-2643` |
| Camera | `ActorCameras.cpp:39-45` (`cam_Set`), render gate `Actor.cpp:2166-2194`; avatar precedent `xrr_peer_avatar.h:162-166` |
| Anim seam | `ActorAnimation.cpp:447-449` (`xrr_full_body_motion`), leg-flag switch `:455-468`, name-builder precedent `:41-51`; avatar full-body arm `xrr_peer_avatar.cpp:862-959` |
| OMF glob | `SkeletonAnimated.cpp:838-851`; README in `3rd party mods\xrMPE Animations…` |
| Movement | `Actor_Movement.cpp:284-314` |
| Input swallow | `Level_input.cpp:187-192` (+ `:577,:610`); action enum `xr_level_controller.h:22-121` |
| Holster | `script_game_object_inventory_owner.cpp:1478-1494` |
| Edge msg template | `xrr_net_manager_send.cpp:57-71,124-130`; recv `xrr_rpc_player_sync.cpp:993-999`; enum tail `xrr_net_rpc.h:752` |
| Object→player resolve | `xrr_net_manager.h:429-431`; `xrr_rpc_player_sync.cpp:64-94`; target pick `level_script.cpp:1951-1978` |
| Dummy lifecycle cleanup | `xrr_net_manager.cpp:1045-1087` |
| Ring-draw precedent | `src/xrGame/xrRazom/ui/xrr_tag_render.cpp` (`CUIStaticItem::SetTextureRect` + project + draw), hook `HUDManager.cpp:285` |
| Medkit consume | `xrr_patch_wounded.script:27,93-100`; `db.actor:eat` `script_game_object_script2.cpp:328` |
| News broadcast | `rpc_game_news` `xrr_net_manager_send.cpp:1420-1433` |

### Anchor drift check (2026-08-01, post shared-id-space refactor)

Every mechanism above still exists; drifted line numbers re-verified at:

- Lethal clamp: `EntityCondition.cpp:317-319` (fields zeroed at `:92-93`, read
  at `:131-132`/`:139-140`)
- `xrr_full_body_motion`: declared `Actor.h:316`, consulted
  `ActorAnimation.cpp:454`
- `WPN_STATE_EDGE` template: writer `xrr_net_manager_send.cpp:79`
  (`send_up_or_fanout`), reader `xrr_rpc_player_sync.cpp:1194-1280`
- Avatar hit swallow+relay: `CXrrPeerAvatar::Hit` `xrr_peer_avatar.cpp:1036-1039`
- `release_player_dummy`: `xrr_net_manager.cpp:1225`
- Movement crawl-factor block: `Actor_Movement.cpp:298` (`m_fCrouchFactor`)
- HUD hook: `xrr_render_tags()` at `HUDManager.cpp:285`; ring precedent
  `src/xrGame/xrRazom/ui/xrr_tag_render.cpp` present
- OMF glob: `SkeletonAnimated.cpp:842,884`
- Clip delivery verified by chunk-15 scan: `soldier_animation.omf` (466
  motions) and `stalker_animation_new.omf` (1278 motions) both hold the five
  crawl clips; the xrMPE `stalker_animation.omf` replacement does not. The
  `12_xrmpe_anims_gamedata.db0` bundle is present in both test installs.
  Delivery = bundled mod, no extraction (user decision 2026-08-01).
- No `xrr_wounded.{h,cpp}` exists yet; `xrr_patch_wounded.script` (medkit
  consume precedent) exists.
- At check time: next free `XrrMsgType` slot `0xAA` (tail = `CONTAINER_OPEN`
  `0xA9`), proto 67 — re-verify at the source when Stage 2 mints the slot.
