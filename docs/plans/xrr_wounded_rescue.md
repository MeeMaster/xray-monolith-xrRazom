# Wounded / Rescue Teammate — design & implementation plan

Status: **APPROVED 2026-07-11 — all §7 questions answered (decisions inlined
below), ready for Stage 0.**
Branch: TBD (off `develop`; at approval time proto 40, next free XrrMsgType
slot 0x9B now TAKEN by TRANSITION_PENDING — use the next free slot and re-verify both at the source before starting).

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

**Anim delivery is a drop-in OMF.** The engine globs
`actors\modded_stalker_animations\*.omf` into every visual referencing
`stalker_animation.omf` (`SkeletonAnimated.cpp:838-851`) — actor hero body and
all stalkers included. A new curated OMF beside `xrr_proxy_player.omf` reaches
the local actor body **and** all avatars with zero code.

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
- `ENTER_T = 0.20` — wounded entry threshold.
- `FLOOR = 0.10` — HP set by the lethal-hit clamp (`last_chance_health`).
- `EXIT_T = 0.30` — self-recovery threshold (hysteresis vs. ENTER_T so regen
  ticking at 0.201 doesn't flap).
- `REVIVE_HP = 0.35` — HP after being rescued (plus the consumed medkit's
  booster profile applied to the woundee).
- `DMG_SCALE = 0.12` — wounded incoming health-damage multiplier (≈ 88% reduction).
- `HOLD_MS = 3000`, `RESCUE_DIST = 2.5 m`.

Entry detection details:
- **Falling edge only** — evaluated where health deltas are applied
  (owner's `CActorCondition::UpdateCondition` seam): previous tick > ENTER_T,
  now ≤ ENTER_T. Spawning / loading / level-transitioning with low HP does
  NOT re-enter wounded (peer transition = fresh join with persisted low HP —
  must not strand the player in a loop).
- **Lethal clamp** — while session-active and NOT wounded, set
  `m_fKillHitTreshold = ENTER_T`, `m_fLastChanceHealth = FLOOR`,
  `invulnerable_time` small (~1 s, absorbs the same volley). While wounded (or
  session inactive) all three revert to 0 ⇒ real death possible. Rule 2 falls
  out of the vanilla branch with zero new logic in the hot path.
- Direct `SetHealth(0)` / scripted kills bypass the hit pipeline entirely and
  still kill — intentional (emissions, scripted deaths).

Damage reduction: scale the per-hit health-delta increment by `DMG_SCALE` in
the owner's `CActorCondition::ConditionHit` path (staging sites
`EntityCondition.cpp:444+`; measure delta before/after and scale the
increment, NOT `m_fHealthHitPart`, which is config-shared). Bleeding
(`EntityCondition.cpp:639-641`) is scaled by the same factor while wounded —
it becomes the natural soft bleed-out clock instead of an artificial timer
(see Q1).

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

Consistency note: `project_bar_arena_coop.md` locked "death = vanilla, no
revive" for the bar arena. If this ships, decide whether the arena keeps that
exception (recommend: yes, arena stays vanilla — it's a scripted minigame).

## 8. Stages

### Stage 0 — Animation assets
- Source confirmed on disk (2026-07-11): `3rd party mods\xrMPE Animations
  (Anomaly-GAMMA VOL1.2)\gamedata\meshes\actors\stalker_animation_new.omf`
  holds all five crawl clips — `wounded_idle`, `wounded_walk_fwd/back/l/r`
  (plus `@`-prefixed variants; identical set also in `soldier_animation.omf`).
  `stalker_animation_new.omf` is referenced by NOTHING in-game, so these clips
  are inert until grafted.
- Note: `idle_to_wounded_*` / `wounded_to_idle_0` transitions live in
  `stalker_scripts_animation.omf` — that is the **vanilla scripted-NPC wounded
  set** (lying pose), likely NOT pose-compatible with the xrMPE crawl; verify
  visually before using them as Stage-4 enter/exit transitions.
- Graft into a new curated `xrRazom\gamedata\meshes\actors\modded_stalker_animations\xrr_wounded.omf`
  using the `D:\Playground\prison\xRazom-anims\` tooling, **renamed with an
  `xrr_` prefix** (`xrr_wounded_idle`, …) so nothing collides with vanilla
  motion names (collision silently re-animates NPCs + player).
- ✅ Checkpoint: clips play on a stalker/avatar and on the actor body via a
  debug Lua one-shot; no NPC animation regressions.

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
- ✅ Checkpoint (solo, debug gate): enter at 20%, crawl anims in 3rd person for
  all 4 directions + idle, inputs blocked, damage visibly reduced, pre-applied
  booster self-revives, debug exit restores everything cleanly, vanilla
  behaviour untouched with the gate off.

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
