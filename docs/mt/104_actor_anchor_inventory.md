# 104 — Actor-anchor inventory: every actor/camera-gated behavior site

> **2026-07-08 UPDATE — RESOLVED:** the dullness bug this sweep was chasing was a
> **develop-gamma-only regression**, confirmed and fixed in doc-108. (The doc-100 §9.8
> CalculateBones camera-LOD theory cited in the original note below was itself
> RETRACTED as dead code — `OPTIMIZE_CALCULATE_BONES` is never compiled in. The real
> mechanism, found the next session: `XRay::Engine::CalculateBonesThread`,
> EngineThreading.cpp, queries bones only within `fog_distance` of the HOST camera
> with zero peer-awareness — a *different* function than the dead LOD, same class-A
> camera-anchored family. Fixed via `xrr_peer_positions()` + a peer-anchored
> `q_sphere` query, user-verified in-game.) This inventory remains valid as (a) the
> conversion backlog for peer parity and (b) the blast-radius baseline for the
> proxy-actor decision — this bug is itself a textbook class-A (camera-anchored)
> member of this inventory's model, vanilla-common sweeps couldn't find it by
> construction since it's develop-gamma-only.

*2026-07-07. Produced by an 8-slice multi-agent sweep over: engine C++ (src/xrGame,
src/xrSound, src/xrEngine), vanilla Anomaly Lua (C:\tmp\anomaly_unpacked\scripts, 413
files), and the modded-exes script layer (repo gamedata/scripts, 66 files — overrides
vanilla). 67 raw findings → 64 deduped → 36 sent to adversarial verify. 20 machine
verifies completed; 16 died on usage limits and were re-verified manually in the main
session (marked "manual"). Low-relevance findings kept unverified, marked (unv).*

## Why this doc exists

1. **Dullness bug (doc-100):** candidate list for "NPCs near a far-from-host peer are
   dumber/slower/simpler" — think rate, wire, and proxy-specificity all exonerated;
   the remaining mechanisms live in this inventory.
2. **Blast radius for the proxy-ACTOR decision:** if the peer avatar ever becomes a
   CActor instead of CProxyStalker (memory: project_peer_actor_proxy), this is the
   ground truth of what changes automatically, what doesn't, and what can never be
   fixed by an entity-type switch.

## The three-class model (the key insight)

Every actor-anchored site falls into one of three classes with DIFFERENT fix economics:

| Class | Pattern | Proxy-ACTOR fixes it? | Correct fix today |
|---|---|---|---|
| **A. Camera-anchored** | `Device.vCameraPosition`, `device().cam_pos`, frustum, listener | **NEVER** — a second actor is still not the host's camera | min(host-camera, nearest-peer) substitution (pattern of `xrr_nearest_peer_dist_sq`) |
| **B. Actor-singleton** | `Actor()`, `db.actor`, `AC_ID`, `Level().CurrentEntity()`, `alife():actor()` | **NO** — these resolve to the ONE host actor regardless of how many CActors exist | per-site peer-aware substitution (min-distance or any-player predicate) |
| **C. Actor-type check on a specific object** | C++ `smart_cast<CActor*>(enemy/target)`, Lua `clsid.script_actor` on a given object | **YES, automatically** | today: `xrr_is_player_dummy(id)` OR-clause at the site |

Consequence for the architecture decision: **a proxy-actor switch auto-fixes only class
C** — the smallest class in this inventory. The bulk of the asymmetry (A + B) needs
per-site conversion either way. That materially weakens the "switch to actor and
everything just works" argument.

## Already converted (verified working — do not re-fix)

| System | Site | Mechanism |
|---|---|---|
| ALife online/offline switch | alife_dynamic_object.cpp:178/200, alife_group_abstract.cpp:166, alife_online_offline_group.cpp:238/277 | `xrr_nearest_actor_distance()` min-substitution |
| AI think-rate ladder | CCustomMonster::shedule_Scale | `xrr_nearest_peer_dist_sq()` |
| Engine crow set (per-frame UpdateCL) | CustomMonster.cpp AlwaysTheCrow + xrr_crow_set_rebuild | peer view cones |
| combat_ignore actor fast-paths | xr_combat_ignore.script:119/129/245/248 | `xrr_patch_common.script` patch_combat_ignore_proxy_bypass |
| Meet scheme (actor interaction) | xr_meet.script | `xrr_patch_meet.script` full patch |
| Psy phantoms near peer | phantom_manager.script:68 gate | `xrr_patch_client.script` peer-local spawner (~508-561) |
| Aim-target of NPCs aiming at a peer | AI_AIM_TARGET wire | `XRR_AIM_TARGET_SELF` sentinel (7ac762a94) |

## CONFIRMED findings, ranked by relevance to the dullness bug

### A1. Footstep sounds gated at 50 m from the HOST CAMERA — movement-deafness  ★ top candidate
**step_manager.cpp:165** (class A, manual-confirmed). `b_play = dist(Device.vCameraPosition) < 50`
fully gates `m_step_sound.play_next(...)` (the OWNED sound that generates AI hearing
events via Event_Propagade) + `FootStepCallback` + step particles, for every
CStepManager user (stalkers, monsters, the peer's proxy — CStepManager::update runs in
CAI_Stalker::UpdateCL:1271). Beyond 50 m of the host camera, all movement is silent to
AI sound memory. NPCs near a far peer: cannot hear the proxy walk/run up (→ the
observed 10–20 s visual-only aggro delay), cannot hear each other reposition/flank in
combat (→ dumber NPC-vs-NPC fights). Gunshots are NOT affected (weapon sounds don't go
through CStepManager), which matches "combat eventually starts but is simple".
**Fix hint:** `b_play = min(dist_to_camera, sqrt(xrr_nearest_peer_dist_sq(pos))) < 50`
— one line + bridge include, wire-neutral.
**Testable by the staged brain probe:** `snd=` counter should sit near 0 for near-peer
NPCs while others walk around them, and rise when the host approaches.

### A2. Dynamic anomaly-evasion registration gated at 150 m from host camera
**gamedata/scripts/aaaa_script_fixes_mp.script:874** (modded-exes layer, class A,
agent-confirmed high). `pos:distance_to_sqr(device().cam_pos) < (150+radius)^2` filters
which monsters get `force_set_restrictor_type` / `invalidate_restrictions` for dynamic
anomaly evasion. Monsters near a far peer path dumbly around anomalies. Likely related
to the open "monsters take small inconsistent steps" side item (doc-100).
**Fix hint:** extend the filter with nearest-peer distance (Lua-side; needs a
`XrrNearestPeerDist` accessor or iterate XrrPlayers()).

### B1. xr_logic `on_actor_dist_le/ge(_nvis)` scheme switches — scripted encounters dormant
**xr_logic.script:553-565 + 927-933 + see_actor:534** (class B, machine-verified
MAJOR). All config-driven "player nearby" logic-section switches measure only
db.actor distance / `npc:see(db.actor)`. ~137 config uses — ambushes, wake-ups,
scripted attacks (poltergeists, snork jumps, raiders, campers) never trigger around a
peer. Degrades scripted NPCs near the peer; not the global NPC-vs-NPC mechanism.
**Fix hint:** xrr_patch of the evaluator: nearest-player distance + `see(nearest
player)`, keep condlist semantics.

### B2. NPCs never look at the peer (idle head-tracking)
**ai_stalker.cpp:1864 + :1347-1352 (`NPCsLookAtActor`, 3.5 m)** (class B, unv/low from
sweep but promoted: highly visible). Idle NPCs turn head/eyes to the HOST actor at
close range — the single most noticeable "alive" idle behavior — via `Actor()`
singleton. Peer standing in an NPC's face gets zero acknowledgement → reads as "dumb".
**Fix hint:** also test `xrr_nearest_peer_dist_sq` and pass the proxy object to the
`CNPCBeforeLookAtActor` functor path (needs care: Lua functor signature).

### B3. Witness-killer danger escalation is host-kill-only
**xr_danger.script:539** (class B, unv — promoted on read). The escalated danger-stage
reaction when an NPC witnesses a killer fires only for `killer == AC_ID`. NPCs
witnessing the PEER kill someone don't escalate → muted reactions to peer kills.
Related partial gate: **xr_danger.script:111** (manual): scripted sound-danger fires
for `who_id == AC_ID` unconditionally but for others only when `relation >= 2` —
a NEUTRAL peer's gunfire near NPCs triggers no scripted danger (hostile peer OK).

### B4. Disguise/vision-range tuning only near the host
**gamedata/scripts/aaaa_script_fixes_mp.script:614-645** (modded-exes, class B,
agent-confirmed med). Outfit-disguise `set_range()` adjustment of NPC vision range
runs only vs db.actor distance; NPCs near a peer always get default `set_range(80)`
— peer's disguise state invisible to perception tuning.

### B5. Environmental repopulation & sim targeting are host-anchored (area feels static)
- **smart_terrain.script:1250 → 1620** (manual): `dist_to_actor` (host-only) gates
  `try_respawn` — smarts near a far peer never respawn squads; the area around the
  peer slowly empties. Environmental, not per-NPC.
- **simulation_objects.script:257 (+272)** (machine-verified minor): peer is never a
  sim target — squads don't strategically converge on the peer's area. Slow-timescale.
- **sim_squad_scripted.script:229/268** (machine-verified minor): `squad.dist_to_actor`
  host-only; consumers = Survival-mode help-target + task functors only.
- **sim_squad_scripted.script:1093** (unv): squad online-exclusion radius measured from
  host only.

### C1. Dog pack attack style differs vs the peer (works in peer's FAVOR)
**ai/monsters/group_states/group_state_attack_inline.h:113** (class C,
machine-verified minor). `enemy_is_actor` false for the proxy → dogs skip the
stealth-approach ladder and attack directly (more aggressive, not dumber). Genuine
asymmetry, benign direction. Auto-fixed by proxy-actor; today: OR
`xrr_is_player_dummy(enemy->ID())`.

### Minor / situational (confirmed or manually read)
| Site | Class | Effect near far peer |
|---|---|---|
| scanning_ability_inline.h:77 (manual) | B (`CurrentEntity()` singleton) | scanner-monster ability never activates for a peer |
| monster_aura.cpp:56 (manual) | B (`Actor()`) | monster damage auras computed vs host only — peer damage-parity class |
| xrs_kill_wounded.script:69 (unv) | B | wounded NPCs never surrender to an approaching peer |
| rx_ff.script:82 (unv) | B | friendly NPCs hold fire for host in line-of-fire, not for peer |
| axr_stalker_panic.script:166 (unv) | C-Lua (clsid) | surrendering NPCs can't focus the peer |
| axr_beh.script:197/214 (manual) | B | beh-scheme cover/face targets host-only (scripted squads) |
| base_monster.cpp:645 (unv) | B | monster idle-sound "distant" variant chosen by host distance (cosmetic, sounds broadcast to peer) |
| sight_action.cpp:171 (unv) | C | NPC gaze at a CActor uses camera/head bone; at proxy uses center (cosmetic) |
| xr_gather_items.script:210 (manual) | B | loot-etiquette: NPCs will loot items at the peer's feet (inverse polarity, cosmetic) |
| gulag_general.script:1274, axr_companions.script:204/763, sr_crow_spawner:48 (unv) | B | meet-use distance / escort completion / ambient crows — quest/ambience |
| ai_trader.cpp:100 (unv) | B | trader head-tracks host only (cosmetic) |
| aaaa_script_fixes_mp.script:766 (agent) | B | trader restock ≤30 m host — same family as the shipped far-trader fix (0f6823353c) |

### Peer-screen FX parity (different bug class — effectors, not AI)
base_monster_feel.cpp:282, pseudo_gigant.cpp:226: monster-attack camera effectors /
stomp quake apply to the host actor only. Peers hit by monsters get no screen FX.
Needs peer-side application via the existing WORLD_EFFECTOR channel, unrelated to AI.

## Checked and CLEAN (do not re-chase)

- **AI hearing chain for gunshots**: emitters propagate AI events in stSimulating
  (inaudible) states (SoundRender_Emitter_FSM.cpp:299-303); SoundEvent_Register
  queries by sound position; the `//v2v3v4` i_start cancel and FSM render culling
  affect RENDERING only. 2D-sound rebase (IGame_Level.cpp:296) is listener-relative
  by design (UI/actor sounds).
- **smart_terrain `is_on_actor_level` gates** (:148/:465/:590/:634/:815, manual): host
  and peer always share a level in the current session model → inert. BLAST-RADIUS
  NOTE: any future multi-level-peers feature breaks the entire job system here.
- xr_combat_ignore distance ladder (:252): pairwise NPC↔NPC distances, not actor.
- xr_corpse_detection:288: near_actor is an EXCLUSION (courtesy), not a gate.
- CharacterPhysicsSupport.cpp:664 / IKLimbsController.cpp:361 (IK frustum/distance
  gates), ShootingObject.cpp:326 (shell particles): host-render cosmetics; the peer
  renders its own mirrors.
- psy_dog phantoms, CPhantom, controller control_hit (dead code), trans_outfit,
  gameplay_silent_kills: refuted (player-stealth-specific or not actor-gated).
- bind_monster/axr_main (modded-exes): no update throttle or LOD layer exists there.

## Relation to the dullness bug (doc-100 §9.5-9.6)

No single "critical" smoking gun — the evidence supports **dullness as a SUM**:
movement-deafness (A1) + scripted-logic dormancy (B1) + no idle acknowledgement (B2) +
muted kill/danger escalation (B3) + slowly-emptying surroundings (B5), all snapping
back the moment the host (camera + actor singleton) arrives — matching the "instant
liveliness" observation. The staged brain-input probe (doc-100 §9.6) remains the
decisive measurement: A1 predicts `snd≈0` for near-peer NPCs during movement-only
phases; B-class predicts healthy perception but static `act`.

Suggested fix order (all wire-neutral, independently testable):
1. **A1 step_manager 50 m gate** — 1-line, directly testable via `snd=` probe + aggro delay.
2. **B2 NPCsLookAtActor** — high perceived-liveliness value for trivial code.
3. **B1 xr_logic on_actor_dist** — xrr_patch, unlocks scripted encounters near peer.
4. **B3 xr_danger escalations**, then B4/B5 as polish.

**USER TRIAGE (2026-07-07): only A1 accepted as a credible dullness candidate** — user
confirms NPCs near the peer DO still react to gunshots (matches the verified-intact
gunshot hearing chain), so movement-deafness is the fitting gap. B1–B5 remain in this
inventory as conversion/blast-radius items, NOT as dullness suspects. **A1 fix STAGED
(uncommitted): step_manager.cpp — `b_play` extended with
`xrr_nearest_peer_dist_sq < 50²` when the camera check fails; -1 outside a session →
vanilla unchanged.** Ships alongside the doc-100 §9.6 brain probe; same capture
validates both (`snd=` should rise near-peer post-fix, aggro delay should shrink).

## Blast-radius verdict for the proxy-ACTOR switch

The sweep found the actor-anchoring surface is dominated by **class A (camera) and
class B (singleton accessors)** — neither is fixed by making the peer avatar a CActor.
Class C (auto-fixed) contains: dog attack style, panic focus, sight gaze point,
sim-target clsid branch (still needs sim registration), and a handful of cosmetic
sites. Meanwhile a proxy-actor introduces its own risks (engine assumes exactly one
CActor: `Actor()` returns the first, HUD/camera/inventory singletons, `AC_ID == 0`
assumptions — see memory project_peer_actor_proxy). **Net: the actor-anchor problem is
not a strong argument for the switch; per-site conversion using the established
min-distance / any-player patterns covers A+B either way.**
