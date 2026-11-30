# NPCs against players

Engine behaviour to know before you touch how host NPCs pick, see, aim at and shoot a player, in vanilla
X-Ray and in xrRazom: the enemy score, how long a target holds, the avatar's vision camera, the Lua
enemy filter, the aim point, weapon spread, the actor-only hit roll, hit bones and GAMMA stealth
visibility. Each fact names the file and function it describes, so you can re-check it against the tree.
**Vanilla** marks engine, base-script or GAMMA-mod behaviour; **xrRazom** marks what this repo adds.

Terms used throughout:
- The **actor** is the local player's own `CActor`, id 0 on every machine.
- The **peer avatar** (or **avatar**) is another player's body on this machine: a `CXrrPeerAvatar`
  (`CActorMP` → `CActor`), spawned without `M_SPAWN_OBJECT_ASPLAYER`, so it is never the actor.
- A **mirror** is a peer's copy of one of the host's online creatures (`CCustomMonster` or `CAI_Crow`).
  On a peer every creature of those classes is the host's.

[alife-objects-ids.md](alife-objects-ids.md) covers ids, spawning, death as a queued event and
invulnerability; [networking.md](networking.md) covers the NPC stream and its send rates;
[lua-script-env.md](lua-script-env.md) covers the script layer;
[world_sync_creatures.md](../guides/world_sync_creatures.md) covers how mirrors are created and kept
passive. [actor-and-avatar.md](actor-and-avatar.md) covers the actor, the peer avatar and hits;
[mirror-npcs.md](mirror-npcs.md) covers what a mirror NPC still runs and how often an NPC's state
advances. Where files live:
- A bare engine file is in `src/xrGame/`. `xr_object.*` and `xrSheduler.cpp` are in `src/xrEngine/`;
  `PHSimpleCharacter.cpp` is in `src/xrPhysics/`.
- `core/`, `net/`, `sync/`, `mirror/`, `player/` and `ai/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua. Repo-root `gamedata/scripts/` is the engine's companion
  Lua. Any other bare `*.script` is vanilla (base archive).
- A GAMMA mod's script is under `<Mo2>\mods\<mod>\gamedata\scripts\` (the `Mo2` root is in
  `build.local.ps1`).

## Contents

- [NPCs against players](#npcs-against-players) — the enemy score, how long a target holds and what a
  hit changes, the avatar's vision camera, the Lua
  enemy filter, the aim point (measured), weapon spread, the actor-only hit roll, hit bones, GAMMA
  stealth visibility.

## NPCs against players

How a host NPC picks, sees, aims at and shoots a player, and where the host's actor and a peer's
avatar are treated differently. Everything here runs on the host; a mirror never targets anyone
([What a mirror still runs](mirror-npcs.md#what-a-mirror-still-runs)). NPCs shoot the host's copy of the avatar,
which trails the peer by the stream delay, so a peer can be hit just behind cover; closing that needs
lag compensation.

### Choosing an enemy

**Vanilla: the lowest `CEnemyManager::evaluate` score wins** (`enemy_manager.cpp`). A non-wounded target
scores `10000 + d²/100`, minus:
- 1000 when this NPC sees the target (`memory().visual().visible_now`);
- for a `CActor` target, 900 when the target sees this NPC (`actor->memory().visual().visible_now`,
  `m_visible_enemy_bias_actor`); for a creature target, 300 (`m_visible_enemy_bias_npc`);
- for the last hitter, 5 under 30 m and 100 beyond, or the `set_hit_redirect` bonus when one is set.

`d²/100` is 9 at 30 m and 100 at 100 m, so the two visibility terms decide the pick and distance only
breaks ties. A wounded stalker target scores `d²` alone, or 0 when the squad assigned it to this stalker. Lua can change the biases
(`set_visible_enemy_bias`, `set_hit_redirect`); in GAMMA only Xlib's `xcombat.script` wraps them, and
nothing calls the wrappers.

**Vanilla: switching to a player is immediate, away from one takes 6 s.** `enemy_inertia` uses
`ai_enemy_inertia_time_to_actor` (0 ms) when the selected enemy is a `CActor`,
`ai_enemy_inertia_time_from_actor` (6000 ms) when only the previous one was, and 3000 ms otherwise. A switch from
one player to another is therefore immediate too.

**xrRazom: the avatar scores as an actor.** `CXrrPeerAvatar` is a `CActor`, so every `smart_cast<CActor*>`
in `evaluate` and `enemy_inertia` matches it (the extra `xrr_is_player_dummy` test in `enemy_inertia`
is redundant). The 900 term therefore reads the avatar's own vision, built on the host
([below](#what-the-avatar-sees)). `useful` refuses an avatar to a monster during the Bar arena walk-in
(`xrr_arena_walkin_ignores`).

### Holding and switching targets

**Vanilla: a stalker re-picks on a fresh hit, but the hit barely counts.** `CEnemyManager::need_update`
re-runs the pick when a hit from a hostile entity is newer than the last target change. In
`evaluate` that hitter gains only 5 (under 30 m) or 100 points against the 1000 + 900 of mutual sight,
and `on_enemy_change` reverts a switch from a player to a non-player within `ai_enemy_inertia_time_from_actor`
(6 s) of the last change. `process_wounded` drops wounded *stalkers* from the pick while any other
enemy remains; a downed player is a `CActor`, so it stays a full target.

**xrRazom: a player blocking a stalker's path is any player.** Vanilla's
`CStalkerPropertyEvaluatorPlayerOnThePath` (`stalker_property_evaluators.cpp`) asks about `Actor()` alone before the
stalker stops to shoot; on the host it asks every live player through `xrr_pick_player_target` instead.

**Vanilla: a stalker forgets an unseen player after 90 s in GAMMA** (Useful Idiots'
`mod_xr_combat_ignore_z_idiots.ltx`: `memory_time = 90000`, `memory_distance = 160`; base Anomaly 120 s
in `is_enemy`). The rule tests the player literally; `xrr_useful_idiots.ltx` makes it reach a peer.

**Vanilla: a monster attacks the nearest enemy it remembers, and a hit changes nothing.**
`CMonsterEnemyMemory::find_best_enemy` takes the highest `danger = (1 + rel³) / (1 + distance to the
last known position)`, preferring enemies inside its home. `rel` comes from the `species` table
(`[monster_relations]`); `[xrr_avatar]` inherits `species = actor`, so host and peer rate the same and
the pick is pure distance. A hit only records the hitter (`HitSignal` → `HitMemory`, kept 50 s) and,
within 1 s and `feel_enemy_who_just_hit_max_distance` (350 m for most species), adds it to enemy
memory, where it competes on distance like any other. Enemy memory forgets after 20 s unseen
(`EnemyMemory.init_external(this, 20000)`; 40 s for a bloodsucker, `CAI_Bloodsucker::Load`).

**Vanilla: the "nearest" is to a remembered position, and home comes first.** `danger` measures to the
enemy's last known position, which only moves while the monster sees, hears or feels it, and
`find_best_enemy` only considers enemies outside the monster's home (40 m around its home point or
patrol path by default) when none is inside it.

**Vanilla: a controller's psy tube picks its own target.** `CControllerPsyHit::check_start_conditions`
(`controller_psy_hit.cpp`) takes the player whenever they are alive, visible to it and at least
`tube_condition_min_distance` (3.5 m) away, at most every `tube_condition_min_delay` (2 s, the same in
GAMMA). In co-op it asks about every player, the controller's own enemy first
([monster abilities](mirror-npcs.md#monster-abilities-on-mirrors)). Its melee and `control_hit` use the current enemy.

**xrRazom: both picks skip a downed player while any other enemy is known.** `xrr_is_player_downed`
(`sync/xrr_wounded.cpp`) reads `m_xrr_wounded` for `g_actor` and `XRR_MSTATE_WOUNDED` in an avatar's
`xrr_wire_mstate()`. `CEnemyManager` applies it wherever it tests a wounded stalker: `process_wounded`,
`remove_wounded`, `need_update`, and `change_from_wounded`, so leaving a downed player skips the 6 s hold.
`CMonsterEnemyMemory::find_best_enemy` skips downed players in both passes when any other enemy is
remembered. A lone downed player is still attacked, and `evaluate`'s wounded branch (the stalkers'
kill-wounded action) is not used for players. Without this, a monster standing over a downed player kept
it as the nearest enemy while others shot it. †

### What the avatar sees

**Vanilla: an actor's vision comes from its active camera.** `CActorMemory::camera` (`actor_memory.cpp`)
reads `cam_Active()`: position, direction, `f_fov` and `f_aspect` (1.0 for every camera,
`CCameraBase`). `vision_client` (`vision_client.cpp`) runs every 100 ms, alternating the frustum query
and the asynchronous ray trace ([NPC perception](mirror-npcs.md#npc-perception)). `CActor::cam_Update` gives the
active camera `currentFOV()`: `g_fov`, or the zoomed FOV while the actor aims in first person.

**xrRazom: the avatar sees from its first-person camera, not its active one.**
`CXrrPeerAvatar::cam_Set` pins `cam_active = eacLookAt` so the body renders. `CCameraLook2::Update`
(`CameraLook.cpp`) places that camera at the eye point plus `[actor_look_cam_psp] offset = 0.5,0.2,-1.1`
(0.5 m right, 0.2 m up, 1.1 m back, in the yaw frame; GAMMA keeps the value) and never clips it against
walls (`UpdateDistance` is not called). Seen from there, a peer with its back to a wall would see nothing
and lose the 900 term. So `CActorMemory::camera` reads `cam_FirstEye()` for `xrr_is_remote_actor`. †
Still different from the host:
- The FOV is always the host's `g_fov`: `currentFOV` zooms only when `cam_active == eacFirstEye`.
  The host's own view narrows while aiming; the peer's never does.
- `CCameraLook2::Update` polls the host's `kCAM_AUTOAIM` key and reads the host `Actor()`'s memory;
  it only moves the third-person camera.

**xrRazom: the avatar's first-person camera is kept current.** `apply_player_state` writes the
synced torso yaw and pitch into `cam_FirstEye()`, and `CActor::cam_Update` (`ActorCameras.cpp`, from
`UpdateCL`) updates `cameras[eacFirstEye]` whenever it is not the active camera. Its point is
`XFORM().c + (0, CameraHeight(), 0)` in the torso-yaw frame. `CameraHeight` follows the movement box, and
the remote branch of `CActor::shedule_Update` sets the box from `NET_Last.mstate` (`set_state_box`),
so a crouching peer's eye drops. `cam_Lookout` (the lean offset) runs only for
`Level().CurrentControlEntity()`, so the avatar's eye does not lean; roll still tilts it through
`r_torso.roll`. Vision, NPC aim and the knife ray in `CXrrPeerAvatar::g_fireParams` read this camera.

### The Lua enemy filter

**Vanilla: `xr_combat_ignore.is_enemy` has player-only rules.** Keyed on `ene_id == AC_ID`, the actor:
- is forgotten after 120 s out of memory (others after 60 s), for a stalker;
- is ignored by a bribed community (`xr_bribe.at_peace`);
- is ignored beyond 100 m at night (before 4:00, after 19:00) or in rain ≥ 0.4;
- is ignored beyond 100 m from a surge job's position during a surge;
- passes through `ignore_enemy_by_overrides`: the NPC's logic `combat_ignore_cond` and job overrides
  (GAMMA's Stealth Overhaul copy adds the enemy's own `enemy_ignore_cond`).

**Vanilla (GAMMA): the live `is_enemy` is Useful Idiots'.** Its `illish/patches/xr_combat_ignore.lua`
overwrites `xr_combat_ignore.is_enemy` when `z_idiots_patches` requires it, on top of Stealth Overhaul's
file copy; `patch_combat_ignore_proxy_bypass` wraps the result. Its rules are configured in
`ai_tweaks\xr_combat_ignore.ltx` (memory time and distance, ranges scaled by night, rain and surge), and
it names the player with literal `enemy:id() == 0`. Notably, a player this NPC has never perceived counts
as stale and is not an enemy. `xrr_useful_idiots.ltx` rewrites the four player tests to `XrrIsPlayerId`
(bribe, stale timeout, keep_when_attacked, the NPC-only safe-zone branch). Without that, a peer was an
enemy to NPCs that had never seen it while the host was not
([gamma/mods/useful_idiots.md](../gamma/mods/useful_idiots.md)).

**Vanilla: logic condlists name the player "actor".** The commonest `combat_ignore_cond` in the base
configs is `{=check_enemy_name(actor)} false, true` (~580 sections): ignore every enemy whose object
name does not contain `actor`. `check_enemy_name` reads `enemy:name()`; others in use read the passed
enemy (`dist_to_actor_ge`, `fighting_dist_ge`), `AC_ID` (`is_enemy_actor`), `db.actor`
(`actor_in_zone`) or `alife():actor().id` (`check_enemy_smart`).

**xrRazom: an avatar gets the player rules under its own identity.** `patch_combat_ignore_proxy_bypass`
(`xrr_patch_common.script`), for an avatar enemy:
1. dispatches `on_enemy_eval` under the `IsStalker` class swap only, and returns an override. The
   class-only dispatch is deliberate: the GAMMA hooks that test `enemy:id() == AC_ID` gate the local
   player's own state (PBA's invisibility and medallion, Psy rework's death scene), so under the
   peer's identity the host's perk would hide or expose the peer;
2. otherwise runs the vanilla body through `XrrPlayerIdentityCall`, with `_G.SendScriptCallback`
   swapped for a preallocated function that drops `on_enemy_eval` (already dispatched), nesting by
   depth. On an error it logs and falls back to `relation >= 2`.

The pieces that make the identity answer correctly:
- `ignore_enemy_by_overrides` runs vanilla only under that avatar's identity (`enemy:id() == AC_ID`).
  For its other callers (`heli_combat`, `ph_minigun`), whose condlists would read the host's state, the
  avatar stays unignored.
- `xr_conditions.check_enemy_name` matches an avatar under its identity against the real actor's name
  (`level.object_by_id(0):name()`, `actor`; the actor CSE's `name()` is empty), since an avatar is named
  `xrr_avatar<id>`. This name rule, not `actor_enemy`, is why the old bypass existed.
- `xrr_patch_bribe.script` makes `xr_bribe.at_peace` return false while `AC_ID ~= 0`: under the
  identity it would read the host's ceasefires and break them when the peer came close. The peer's own
  ceasefire is applied through `on_enemy_eval`
  ([player_sync.md](../guides/player_sync.md#ceasefire-bribe)).

Not reached: the companion stealth branch reads `fighting_with_actor_npcs`, the host's set; the memory
rule's negative branch tests the literal `ene_id == 0`; `check_enemy_smart` compares with
`alife():actor().id`.

Checked by `tools/xrr_test/tests/is_enemy_peer_identity.lua` (vanilla save `29`, Bar, host + peer). With
all 28 online stalkers forced hostile to both players for one sweep (11 with a `combat_ignore_cond`),
21 counted the host as an enemy and 17 the peer. The 4 that differ stood 98–100 m from the host and
100–102 m from the peer: the 100 m night/rain cap, now applied to both. Not yet seen in live combat. †

Cost, `tools/xrr_test/tests/is_enemy_cost.lua` (same save, both clients on one machine at ~33 fps):
- per call over 28 hostile stalkers: host as enemy 11.3 µs and 1150 B of garbage, avatar 10.4 µs and
  1224 B, the old relation-only avatar path 2.2 µs and 344 B;
- 25 s of live fighting with 4 hostile stalkers: 13.6 calls/s for the host (29.8 µs each, 0.41 ms/s)
  and 12.9 for the avatar (56.5 µs each, 0.73 ms/s), i.e. ~0.02 ms per frame per peer.
- GAMMA (`-Gamma -Save test_place`, 5 online stalkers): host 201 µs and 18.6 KB per call, avatar
  154 µs and 19.7 KB, old path 63 µs and 11.1 KB. GAMMA's own `on_enemy_eval` hooks and Stealth
  Overhaul's body cost this for every player; the avatar now pays what the host always did. No live
  numbers: the fixture's stalkers were too far to engage. †

### Where an NPC aims

**Vanilla: a first-person player is aimed at its eye camera, anyone else at the head bone.**
`CSightManager::aim_target` (`sight_manager_target.cpp`), after the NPC's own `aim_bone_id` (unset in
GAMMA):
- a live `CActor` with `HUDview()` (focused, first-person camera): `cam_Active()->vPosition`;
- any other live actor or stalker: the world position of `bip01_head`.

The "20cm shift" comment further down shifts the shooting NPC's own `Center()`, on the branch for other
targets; it is not about the player model.

**xrRazom: the avatar is aimed at its first-person camera.** `HUDview()` needs `IsFocused()`, which an
avatar never is, so `aim_target` takes `cam_FirstEye()->vPosition` for `xrr_is_remote_actor` before the
head-bone branch. † A host in third person still gets the head bone.

**Measured: the head bone was up to ~20 cm off the eye camera once a weapon is out.** The numbers
below are why the avatar no longer takes the head-bone branch. `aim_point_offset.lua`
(`tools/xrr_test/tests/`, vanilla save `29`, host + one peer). It averages 20 frames per pose of the eye
camera (`device().cam_pos`), `bip01_head` and `eye_right`, relative to the body origin in the body frame
(fwd, right, up, in metres). Peer rows: the peer's own eye camera against its avatar's head bone on the
host.

| Pose | Eye camera | Avatar `bip01_head` | Avatar `eye_right` | Eye − head, 3D |
|---|---|---|---|---|
| stand, no weapon | 0, 0, 1.656 | −0.005, −0.002, 1.649 | 0.067, 0.038, 1.730 | 0.009 |
| stand, weapon drawn | 0, 0, 1.656 | 0.112, 0.058, 1.574 | 0.202, 0.109, 1.624 | 0.150 |
| aiming | 0, 0, 1.656 | 0.162, 0.067, 1.550 | 0.248, 0.136, 1.584 | 0.205 |

- The eye camera stays on the body's vertical axis; holding a weapon pushes the model's head 11–16 cm
  forward, 6–7 cm right and 8–11 cm down. The real eyes (`eye_right`) are another 9 cm forward.
- Seen by a shooter in front, the part of the offset across the line of fire is 10–13 cm (right and up);
  from the side, 14–19 cm (forward and up). The host's aim point is 8–11 cm above and 11–16 cm behind
  its `bip01_head` origin and ~20–30 cm behind `eye_right`; whether it lies inside the head's hit shape
  was not measured.
- Against NPC spread ([below](#npc-weapon-spread)), σ ≈ 0.5–1° is 9–17 cm at 10 m and 26–52 cm at
  30 m: the offset is about one σ at close range and small past 30 m.
- The host's own head bone matched the same poses within 2 cm, and the avatar's head bone matched
  the peer's own within 0.7 cm, so standing poses replicate exactly.
- Crouch rows are left out: the test's synthetic crouch (`level.hold_action`) lowered the camera to
  1.44 m while `actor_moving_state()` read 0, and the local bodies' heads stayed at 1.50–1.52 m against the
  avatar's 1.31–1.35 m. Re-measure with a real key press. †
- `device().cam_pos` includes camera effectors; standing still they were below 1 mm (eye fwd and right
  read 0.000).

### NPC weapon spread

**Vanilla: spread is the weapon's plus the shooter's, and nothing depends on the target.**
`CWeapon::GetFireDispersion` (`WeaponDispersion.cpp`) adds:
- the weapon's: `fire_dispersion_base` × silencer factor × the cartridge's `k_disp` × the condition factor;
- the owner's `GetWeaponAccuracy`. For a stalker (`CAI_Stalker::GetWeaponAccuracy`,
  `ai/stalker/ai_stalker_fire.cpp`): `1° × m_fRankDisperison × (disp_<move>_<body> × g_dispersion_factor +
  g_dispersion_base)`. The rank factor runs from `dispersion_novice_k` (1.0) to
  `dispersion_experienced_k` (0.8, `[ranks_properties]`); GAMMA's stalker sections (`m_stalker.ltx`, Dux's
  `spawn_sections_general.ltx`) set `disp_stand_stand` 0.75–2, `disp_walk_stand` 2.5–5.1 and
  `disp_run_stand` 3.1–6.3. The Lua hook
  `CAI_Stalker__GetWeaponAccuracy` is not defined in GAMMA.

`random_dir` (`WeaponFire.cpp`) draws the deflection from a normal distribution with σ = spread/3,
clamped to the full spread. A standing GAMMA stalker's own term is 1.4–3°.

### The actor-only hit roll

**Vanilla: a bullet entering an actor's bounding sphere may be turned into a miss.**
`CBulletManager::test_callback` (`Level_bullet_manager_firetrace.cpp`) rolls
`Random > ahp × hpf` for any `CActor`, host and avatar alike; a stalker target gets the geometry test only.
`hpf` is the shooting stalker's `hit_probability_factor` (1.0 unless a profile sets it). `ahp` blends 1.0
into the weapon's `hit_probability()` over `hit_probability_max_dist` (3 m). `CWeapon::hit_probability`
always returns the novice value, `hit_probability_gd_novice`, which is 1.0 in all but two of vanilla's
weapon configs (0.80 and 0.55); GAMMA's weapon packs were not tallied. In practice the roll almost never
misses, and it treats both players the same.

### Hits on the avatar

**xrRazom: a head hit on the avatar is a head hit on the peer.** `CXrrPeerAvatar::Hit` relays the `SHit`
(`xrr_relay_npc_hit_to_peer`) with the raw `boneID` (`XrrHitWire::from`). The avatar wears the visual the
peer's actor reports (`cNameVisual()` in `xrr_player_sync.cpp`, applied in `apply_equipped`), so the bone
indices are the same model's. During one round trip after an outfit change the avatar still has the old
model; a hit then carries its indices, which matters only for a model with a different bone order.

### GAMMA stealth visibility

**Vanilla (GAMMA): the winning `visual_memory_manager.get_visible_value` reads the host's state for
every target.** The live copy is Hippobot's "Atmospherics Shaders Weathers and Reshade Latest" (above
both Stealth mods in `modlist.txt`). The engine calls it for every NPC-target pair, NPC against NPC
included.

| Input | Source | For an avatar target |
|---|---|---|
| brightness, speed | `who:get_luminocity()`, the engine's `velocity` | the avatar's own (`CActor::net_Spawn` forces `TRACE_ALL` for every actor) |
| flashlight | `db.actor` slots 9–10, only when `who:id() == db.actor:id()` | the peer's, under the identity |
| carried weight | `db.actor:get_total_weight()` | the peer's real inventory, under the identity |
| crouch | `IsMoveState` → `level.actor_moving_state()` (`g_actor->mstate_real`) | the peer's, under the identity |
| outfit, camo | file locals `jacketmult`, `get_camo_k`, set from the host's `actor_item_to_slot` | swapped to the peer's |
| recent shot | file local `pewpewmult`, set by `actor_on_weapon_fired` | swapped to the peer's |
| NPC already shot at (+50000) | file local `marked`, set by `npc_on_before_hit` when `draftsman == db.actor` | keyed by NPC and shooter (`xrr_gamma_ai.ltx`) |

The right column is with `xrr_patch_stealth.script`, on the host. For an avatar `who` it runs the
function under `XrrPlayerIdentityCall`, and swaps the three file locals to that peer's around the call
(`debug.setupvalue`, slots found by name at install). The outfit values come from the mod's own
`slot_in_out`, run under the avatar's identity and cached per outfit id. The shot value copies the mod's
rule (7 for 0.16 s after an unsilenced shot) from `avatar_on_weapon_fired`. On a peer it keeps the
class-only call.

Checked by `tools/xrr_test/tests/gamma_stealth_per_player.lua` (GAMMA, host + peer, one NPC at 320 m,
fixed engine inputs): the host's crouch moved its own value 0.458 → 0.184 and left the peer's at 0.458;
the peer's crouch moved the peer's to 0.185; a silenced burst (4 shot events) left it unchanged; the
outfit locals held the host's values afterwards. Not exercised: an unsilenced shot (the fixture peer
carries only silenced guns) and the outfit term (at 320 m the mod's distance factor floors it to 1). †

`marked` and `vision_memory` were keyed by the observing NPC alone. `xrr_gamma_ai.ltx` rewrites them to
key by NPC and player while peers are present, so an NPC one player shot lights up only that player.
A peer's hit sets its own mark because the before-hit dispatch runs under the peer's identity
([the identity swap](actor-and-avatar.md#the-identity-swap)).
