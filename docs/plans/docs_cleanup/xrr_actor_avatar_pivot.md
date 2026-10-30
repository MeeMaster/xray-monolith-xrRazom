# Ledger: docs/designs/avatar/xrr_actor_avatar_pivot.md

Package P, cluster 1. Target `docs/guides/player_sync.md`; secondary `docs/engine/actor-avatar-npc.md`
(`ENG`). `AV` = `src/xrGame/xrRazom/player/xrr_peer_avatar.cpp`; `AA` = `src/xrGame/ActorAnimation.cpp`;
bare engine files are in `src/xrGame/`.

## 1. Verdict

**ABSORBED → `player_sync.md` + `ENG` (confirmed).** Everything the doc built is in the tree:
`CXrrPeerAvatar : CActorMP` (`AV`), stock `CSE_ALifeCreatureActor`, clsid `XRRAVATR`, section
`[xrr_avatar]` (`mod_system_xrr_proxy.ltx`), the proxy class and its helpers are gone (no hit for
`CProxyStalker`, `XrrProxyActorAnim`, `CRemotePhysSync`, `is_proxy_player`, `avatar_use_actor_class`,
`proxy_stalker` in `src/`, `xrRazom/gamedata`, `gamedata`). Both target docs already carry the bulk
(the model, the channels, applying state, the guard idioms, the overrides, landmines, weapon replay,
device torso). The residue below is what neither doc has. Several of the doc's mid-stage claims were
later rebuilt differently (§5); only the code's version is folded.

## 2. Facts to fold

### Spawn and render (→ `ENG` "The peer avatar")
- `CXrrPeerAvatar::cam_Set` pins `cam_active = eacLookAt`: `renderable_Render` draws the full
  third-person body only when the camera is not `eacFirstEye`, which `CActorMP::cam_Set` pins (`AV`).
  **[missing-engine]**; and **[guide wrong: "How the avatar meets the class objections (… third-person
  render …) is in the peer avatar"]** — `ENG` "The peer avatar" never mentions the render gate.
- `CXrrPeerAvatar::net_Spawn` removes the two local-player PDA spots `CActor::net_Spawn` adds to every
  actor (`actor_location`, `actor_location_p`), and kicks `g_SetAnimation(mstate_real)` so the body is
  not in bind pose until the first `PLAYER_STATE` (`AV`). **[missing-engine]** (ASPLAYER strip is
  in `alife-objects-ids.md` and `ENG`).
- `[xrr_avatar] script_binding = xrr_core.bind_avatar` is a deliberate no-op (`xrr_core.script`
  `bind_avatar` is empty): an empty `script_binding` makes `CScriptBinder` fail a functor lookup on every
  spawn, and `bind_stalker` would clobber `db.actor`. Reason per the `.ltx` header comment.
  **[missing-engine]** (`ENG` Helicopters says only "empty").
- The class is host-dictated: the avatar's section travels in the spawn row
  (`proxy_section_for_faction` → `xrr_wire_str`, `player/xrr_peer_proxy.cpp`), and
  `proxy_section_for_faction` is the single choke point (returns `AVATAR_SECTION`, ignores its faction
  argument). **[missing]** (one line under The registry or Where the code lives).
- The host's avatar CSE gets `flCanSave = FALSE` (`player/xrr_peer_proxy.cpp`). **[in-engine-doc: What
  the avatar carries]** for its items; for the avatar itself **[missing-engine]** (one clause).

### Animation hooks on `CActor` (→ `ENG` "Animation")
- `CActor::xrr_full_body_motion()` (virtual, `Actor.h`; base invalid outside a session) is consulted at
  the top of `g_SetAnimation` (`AA`): a valid motion presets legs, torso and head to one clip, as vanilla
  does for `all_attack_*` throw states, and the per-part selection is skipped. The avatar returns its
  `PEER_ANIM` full-body clip until `m_xrr_full_body_end_ms` (wire duration + 200 ms, `play_use_anim`).
  **[missing-engine]**; guide Gestures mentions full-body flags only.
- `CActor::xrr_torso_pitch_active()` (virtual, `Actor.h`) gates the spine/shoulder pitch bend
  (`Spin1Callback` / `ShoulderCallback`, `AA`): off while a gesture plays; the avatar also turns it off
  for a strapped weapon and lowered binoculars (`CXrrPeerAvatar::xrr_torso_pitch_active`).
  **[missing-engine]**.
- **The relaxed stance is engine-wide.** `xrr_relaxed` in `CActor::g_SetAnimation` (`AA`): normal
  standing stance and (no active item, or `m_bSafemode`, or the active weapon `strapped_mode()`, or
  binoculars not zoomed) → relaxed legs (`xrr_relaxed_legs_motion`) and lowered-arm torso
  (`xrr_relaxed_torso_motion`, `ID_Cycle_Safe`, falls back to vanilla's ready pose when a clip is
  missing). Not session-gated: it applies to the local player's own third-person body and shadow too,
  in solo. Crouch and climb keep vanilla sets. **[missing]** and **[missing-engine]** — also a Decision
  (§3).
- A slung weapon stays the active item: `apply_player_state` skips `inventory().Activate(active_slot)`
  while `FLAG_STRAPPED` (the sender reports `NO_ACTIVE_SLOT`), `g_SetAnimation` poses empty-handed on
  `strapped_mode()` (only stalkers, mirrors and avatars set it), and `CXrrPeerAvatar::g_WeaponBones`
  returns the weapon's `strap_bone0/1`, cached per weapon id, falling back to the hand bones when the
  avatar's skeleton lacks them. Holster/draw gesture: `apply_strap_transition` /
  `update_strap_transition`, `XRR_STRAP_HOLSTER_MS` 700, `XRR_STRAP_DRAW_MS` 600 (`AV`).
  **[in-guide: Flags]** for "timed gesture then strapped_mode on the strap bones"; the active-item rule,
  the BI_NONE fallback and the timings are **[missing]**.

### Weapons (→ `ENG` "Replaying weapons on the avatar")
- Reload edge (`CXrrPeerAvatar::apply_weapon_state`): a magazine weapon runs its real
  `OnStateSwitch(eReload)` (the safemode tail there is `ParentIsLocalActor`-gated); a tri-state
  (`IsTriStateReload`) weapon gets raw `SetState(eReload)` plus one `CWeaponMagazined::xrr_play_reload_sound`,
  because `CWeaponShotgun::OnStateSwitch` is an ammo machine the avatar cannot feed and fires a no-ammo
  callback per shell. Skipped mid slot switch. **[in-guide: A CActor is not the player]** (tri-state
  puppet, one sentence); the split and the sound are **[missing]**.
- Replayed weapons never misfire: `CWeapon::CheckForMisfire` returns false for
  `xrr_is_remote_authored(H_Parent())` (`Weapon.cpp`); misfire is decided on the owning machine. Resolves
  the doc's open decision. **[missing-engine]**.
- Launchers take the sender's ray too: `CWeaponMagazinedWGrenade::LaunchGrenade`, `CWeaponRG6` and
  `CWeaponRPG7` call `E->g_fireParams`, which the avatar overrides with the `ACTOR_SHOTS` ray.
  **[in-engine-doc: Local-view landmines]** for shots; launchers **[missing-engine]** (one clause).
- `CBolt::Throw` needs its own `xrr_is_remote_authored` early-out (`Bolt.cpp`) although
  `CMissile::Throw` has one (`xrr_is_remote_authored_or_corpse`, `Missile.cpp`): CBolt's body (fake-missile
  respawn, `m_thrown`) runs before it chains to `CMissile::Throw`. **[in-guide: Weapons and throws]**
  for "plays the pose only"; the reason **[missing]** (one clause).
- `CHudItem::ParentIsLocalActor()` (`HudItem.cpp`) = `ParentIsActor()` and the parent is not a player
  dummy (id test), so the local player's path is unchanged. **[in-guide: A CActor is not the player]**
  as an idiom; the definition **[missing]** (one clause). Guide's "About 50 sites" — ~34 call sites in
  15 files (50 counts comments); see PA9.

### Monster abilities (→ `ENG` "Monster abilities on mirrors")
- `MonsterEffectType` (`core/xrr_engine_bridge.h`) has more sub-actions than `ENG` lists ("gravi hit,
  psy start and end, vampire start and end"): also `ME_GRAVI_PREPARE` / `_END`, `ME_STOMP_HIT`,
  `ME_POLTER_FLAME` / `_DEATH` / `_DETECT`, `ME_CONTROL_HIT` (controller psy-shock replayed on the
  victim peer, `CController::control_hit`, params via `xrr_control_hit_effector` / `xrr_control_hit_sound`),
  `ME_CONTROL_POWER_HIT` (param1 = stamina hit), `ME_GRAVI_WAVE`. **[missing-engine]** (list).
- Avatar-aware branches beside the identity re-gates: burer shield via `xrr_dummy_is_reloading_weapon`
  (`burer.cpp`, used in `burer_state_attack_shield_inline.h`), dog `can_use_agressive_jump`
  (`dog.cpp`), poltergeist `Hit` and telekinesis (`poltergeist.cpp`, `poltergeist_telekinesis.cpp`).
  Identity re-gates confirmed in `CController::control_hit`, `burer.cpp`, bloodsucker
  `bloodsucker_vampire_execute_inline.h`, `CPseudoGigant` threaten (`pseudo_gigant.cpp`),
  `xrr_on_weapon_shot` (`ai/xrr_ai_broadcast.cpp`). **[in-guide: guard idioms "Identity"]** for the
  identity half; the dummy OR-branches **[missing-engine]**.

### Checked and already present
- `apply_player_state` pipeline: `process_packet`/`postprocess_packet` protected, `NET_Last = N`,
  `UpdateDeltaUpd`, pinned window, `SetNumCrSteps`, torso yaw `angle_normalize_signed`, hard-place
  without PHYS, seated skip — **[in-guide: Movement and interpolation]**, matches `AV`.
- `UpdateCL` per-frame `make_Interpolation` + `Position()` re-anchor, velocity cap — **[in-engine-doc:
  Local-view landmines]**.
- `FLAG_SAFE` → `m_bSafemode`, `FLAG_AIM` → `CWeapon::xrr_set_zoom_state` — **[in-guide: Flags]**.
- `ActorCameras.cpp` HUD-sway statics (`xrr_is_remote_actor`), `CActor::UpdateCL` tail, `_G.CActor_on_land`
  guard, echo-loop `pA == Actor()` — **[in-guide: guard idioms]**.
- `SendHitAllowed` (`xrr_is_remote_authored_or_corpse`, `ShootingObject.cpp`) — **[in-guide: The
  channels]**.
- `Hit`/`Die` overrides, `net_Export`/`net_Import`/`OnEvent` past `CActorMP`,
  `UpdateArtefactsOnBeltAndOutfit` empty — **[in-engine-doc: The peer avatar]**.
- `xrr_device_torso_motion`, `XrrDeviceTorso` selector, binoculars via weapon channel —
  **[in-engine-doc: Animation]**.

## 3. Decisions worth keeping

- **The relaxed stance is deliberately not session-guarded** (user decision): the lowered-arm, feet-
  together posture for an unarmed, safemode, slung-weapon or lowered-binocular actor applies to the local
  player's third-person body and shadow in solo too. This is a known, accepted exception to the "vanilla
  byte-for-byte when inactive" rule — do not "fix" it with a session gate. **Not in either doc.**
- Accepted stance quirks (user-checked, not issues): crouched relaxed idle is not provided
  (`xrr_relaxed` requires the normal stance); `xrr_relaxed` does not consult the device torso, so PDA-held
  legs stay ready and detector-with-empty-hands legs relax; knife, grenade and artefact keep the ready
  stance under safemode. **Not in either doc** (one bullet).
- **Make the vanilla path run; never port the old proxy's adaptations onto the avatar.** The avatar has
  the engine's remote-actor machinery; a fix arms a gate or corrects a discriminator. Partly implied by
  guide The model ("xrRazom feeds that path; it does not copy it"). **[in-guide: The model]** — enough.
- **No custom server entity**: stock `CSE_ALifeCreatureActor`, paired in the factory like vanilla's actor
  row. **[in-guide: A CActor is not the player]** (factory row).
- **No Lua binder for the avatar** (`bind_avatar` no-op), reason in §2. **[missing-engine]**.
- **The host dictates the class through the spawn row's section**; no LTX switch any more.
  **[missing]** (one line).
- **Monster abilities: local branch by identity (`== Actor()`), forward branch by
  `xrr_is_player_dummy(id)`; never `smart_cast<CActor*>`.** **[in-guide: guard idioms]**.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Two activation channels for the avatar's weapon: `apply_player_state`'s `Activate(active_slot)` and `apply_equipped`'s `MirrorRegistry::ensure_weapon`; transient slot skew mid-switch may flap the weapon | yes, both in `AV` | "converges via the STATE re-assert, reconcile if visible" — never reported | guide known gaps (one line; it is the two-sources smell CLAUDE.md names) |
| Torso aim-snap after several 360° turns, fixed by `angle_normalize_signed` | fix in `AV` | "Awaiting user build + in-game re-repro" | §6 question; drop once confirmed |
| `eThrowStart`'s `OnAnimationEnd` still spawns a fake missile on puppets | not re-checked beyond `Missile.cpp` `spawn_fake_missile` call under `!m_fake_missile` | accepted, unmeasured | drop unless the user wants a gap line (guide already says each machine mints its own bolt) |
| RPG-7/RG-6/SSRS flat aim on avatars | **closed**: launchers call the avatar's `g_fireParams` | — | drop |
| Duplicate "you are here" marker for avatars | **closed**: `net_Spawn` removes both spots | — | drop |
| Conditions tick locally between health re-asserts | **closed**: `CEntityAlive::shedule_Update` returns first for `xrr_is_remote_authored` (`ENG`) | — | drop |
| AFK push "architectural question" | no question stated in the doc | — | drop |

## 5. Contradictions (prefix PA)

All settled from code; doc stale, code (and guide where it speaks) right.
- **PA1 reload puppet.** Doc round 7b: every avatar reload is a raw `SetState(eReload)` +
  `SetReloadState` puppet. Code: `apply_weapon_state` runs the real `OnStateSwitch(eReload)` for magazine
  weapons, raw puppet only for `IsTriStateReload` (`AV`).
- **PA2 launcher aim.** Doc round 7d: avatars keep `get_LastFD()` because `CActor::g_fireParams` is
  unusable. Code: `CXrrPeerAvatar::g_fireParams` returns the `ACTOR_SHOTS` ray, and `LaunchGrenade` /
  RG6 / RPG7 call `E->g_fireParams` for every `E`.
- **PA3 bullet damage gate.** Doc round 7: vanilla `SendHitAllowed` already refuses a non-control
  `CActor`, "without new gates". Code: explicit `xrr_is_remote_authored_or_corpse` early-out first
  (`ShootingObject.cpp`).
- **PA4 throw wind-up.** Doc round 8: `FLAG_RELOAD` edges drive the avatar's `eThrowStart`/`eReady`. Code:
  missile edges ride `WPN_STATE_EDGE` with `XRR_WSE_SUB_MISSILE` (`apply_weapon_edge`); nothing on the
  avatar reads `FLAG_RELOAD` (guide Known gaps is right).
- **PA5 mirror registry membership.** Doc round 7d/8: `register_player_dummy` puts avatars in the mirror
  registry so `xrr_is_mirror_npc` gates hold. Code: the sets are retired (0eb3281ed); avatars match
  `xrr_is_remote_authored` by class (`CLSID_XRR_PEER_AVATAR`, `mirror/xrr_mirror_registry.cpp`).
- **PA6 mirror lean.** Doc Stage 4: `player/xrr_player_lean` moved to `mirror/xrr_mirror_lean.*`. Code:
  removed since (0d6008fa4). Drop.
- **PA7 status header.** "`WPN_STATE_EDGE 0x9A`, proto 38" — slots have no wire values; drop.
- **PA8 guide pointer.** Guide "A CActor is not the player" says third-person render is covered in
  `ENG` "The peer avatar"; it is not (fix by folding the `cam_Set` fact).
- **PA9 guide count.** Guide idiom table: `ParentIsLocalActor` "About 50 sites". Tree: ~34 calls in 15
  files; 50 includes comment mentions. Say "about 30".

## 6. In-game test status (verbatim-ish)

- Header: "SHIPPED. All stages below shipped and user-tested through Stage 4 … plus the post-Stage-4 gap
  sweeps."
- Stage 4: "User confirmed the full checklist verified in-game (join both directions,
  locomotion/aim/fire/reload/GL/grenade/bolt/detector/PDA/use-anims, death+ragdoll, save/load ignores
  avatar, level transition, solo untouched)."
- Torso aim-snap fix: "Awaiting user build + in-game re-repro to confirm the fix."
- Strapped back-sling: "uncommitted — awaiting test"; follow-up after test 1 ported the timed gesture,
  no later result recorded.
- Round 8b (device torso clip selector, use-item prop, use-anim deadline release): "awaiting test"; no
  result recorded (Stage 4's checklist later lists detector/PDA/use-anims as verified).
- Monster/HUD guard fixes (Tiers 1–4): "User-tested in-game, committed as 9 independent `fix(avatar):`
  commits."
- Questions for the user:
  1. Has a peer spinning its camera through several full turns been seen since the normalize fix, with
     no torso snapping on the observer?
  2. Does a holstered weapon show slung on the avatar's back, with the holster and draw gesture playing
     (not a teleport)?
  3. Is the relaxed stance on your own third-person body in solo still wanted (the one deliberate
     vanilla-visible change)?

## 7. Drop list

- Every stage/round narrative (Stage 0–4 notes, debugging rounds 1–8b, test N results), commit lists,
  the spike analysis ("Why" §1–3 line numbers), Stage 0–4 plans, checkpoints, open decisions (all
  resolved), Risks (resolved or obsolete), Guiding constraints except the one kept in §3.
- The flag `[xrrazom] avatar_use_actor_class` / `xrr_avatar_class` (removed).
- Diagnostic logging accounts (`[DIAG-torso]`, arm-timeout instrumentation, `[xrRazom][detector]`).
- The "cosmetic rocket" wrong turn (reverted) — the lesson is CLAUDE.md's two-sources rule.
- Line-number anchors throughout (`Actor_Network.cpp:1276`, `xrr_peer_avatar.cpp:94`, …).
- Dead refs: `xrr_actor_avatar_pivot_handoff.md`, `docs/plans/xrr_premerge_pass_prompt.md`,
  `xrr_weapon_strap_visual_prompt.md`, `xrr_avatar_torch_prompt.md`, `xrr_proxy_unhook_prompt.md`,
  `xrr_proxy_unhook_sweep_findings.md`, `xrr_proxy_behavior_gate_prompt.md`,
  `xrr_peer_dummy_guard_revalidation_prompt.md`, `xrr_peer_dummy_guard_audit_findings.md` — none exists in
  `docs/designs/avatar/` or `docs/plans/`.

## 8. Code findings

(a) Wrong code comments:
- `ActorAnimation.cpp`, `CActor::g_SetAnimation`, above `xrr_relaxed`: "… in and out of session (user
  decision 2026-07-09: not session-guarded) …" (7 lines) — drop the date and the decision wording;
  correct text, ≤3 lines: "Relaxed posture for empty hands, safemode, a slung weapon or lowered
  binoculars, on every actor; normal stance only. Missing clips fall back to the ready pose."
- `ActorAnimation.cpp`, `Spin1Callback` and `ShoulderCallback`: "xrRazom: proxy parity — see
  xrr_torso_pitch_active()." — the proxy is gone; correct text: "xrRazom: see xrr_torso_pitch_active()."
- `Weapon.cpp`, `CWeapon::CheckForMisfire`: "peer proxies (host side) and mirror NPCs (peer side) replay
  their owner's shots verbatim …" — present-tense proxy; correct: "peer avatars and mirror NPCs replay
  their owner's shots; misfire is decided on the owning machine."
- `ActorAnimation.cpp`, above `xrr_strapped` (6 lines, "see CXrrPeerAvatar::g_WeaponBones"): over the
  3-line cap; shorten to "A slung weapon stays the active item but the body poses empty-handed; only
  stalkers, mirrors and avatars set strapped_mode."
- No doc-path citations found in the avatar files checked (`player/*`, `ActorAnimation.cpp`, `Actor.h`,
  `Actor.cpp`, `ActorCameras.cpp`, `HudItem.cpp`, `Bolt.cpp`, `Weapon.cpp`, `WeaponMagazinedWGrenade.cpp`,
  `ShootingObject.cpp`, controller/burer/poltergeist/dog).

(b) Suspected defects:
- `proxy_section_for_faction(pcstr /*faction*/)` (`player/xrr_peer_proxy.cpp`) ignores its argument and
  always returns `AVATAR_SECTION`; callers still compute a faction for it. Dead parameter, not a defect;
  cleanup candidate (sure, read).
- Two weapon-activation channels (§4 row 1). Design smell rather than an observed bug; low.

## 9. Stale claims in other docs

- `docs/archive/perf-legacy/40_broadcast_micro.md`: `strncmp("stalker_xrr_proxy")` in
  `xrr_ai_broadcast.cpp` — removed (817bc7148). Archive; see `memory_P_avatar_notes.md`.
- `docs/guides/player_sync.md` itself links this doc ("avatar pivot design", A CActor is not the player)
  and the isstalker audit twice (A CActor section, Decisions) — the phase-2 writer drops the pivot link;
  the audit link belongs to package E's repoint.
