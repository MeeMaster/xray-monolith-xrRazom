# NPCs treat a peer as they treat the host

Status: in progress; 1 built and committed, 2 built and passing its scripted test †.

Testers report that NPCs target the host first, and that they shoot peers more accurately. Reading the
host's AI found that both can happen. Each difference comes from a single-player site that asks "the
player" something, gets the host's answer for a peer, or never asks the avatar at all. The mechanism,
code references and measurements are in
[NPCs against players](../../engine/actor-avatar-npc.md#npcs-against-players). This design closes the
differences by making the avatar answer as the player at each site. It does not reimplement the AI
that asks.

Checked and found equal, so out of scope: weapon spread, the actor-only hit roll, difficulty, luminocity
tracing, vision parameters and hit bones. Also out of scope: being hit behind cover. NPCs shoot the
host's copy of the avatar, which trails the peer by the stream delay; fixing that needs lag
compensation, a design of its own.

## 1. The avatar's eye is its first-person camera (C++)

**Problem.** Two sites read the wrong point for an avatar:
- `CActorMemory::camera` reads `cam_Active()`, the third-person camera, 1.1 m behind and 0.5 m right
  of the eye and never clipped against walls. A peer with its back to a wall cannot see the NPC in
  front of it, so `CEnemyManager::evaluate` loses its 900 term and the NPC turns to the host.
- `CSightManager::aim_target` aims at `bip01_head` because the avatar never passes `HUDview()`. The host,
  in first person, is aimed at its eye camera. Measured with a weapon out, the two points differ by
  15–21 cm, 10–19 cm of it across the line of fire. That is about one σ of NPC spread at 10 m. A peer
  is aimed at its head-bone origin; the host at a point 8–11 cm above and 11–16 cm behind it.

**Change.** Vanilla's rule is "a first-person player is seen from, and aimed at, its eye camera". A peer
is a first-person player whose eye camera the avatar already keeps current (`cam_FirstEye()`, updated
by `CActor::cam_Update`, already used for the knife ray). Built, not yet run in-game †:
- `CActorMemory::camera` (`actor_memory.cpp`) reads `*m_actor->cam_FirstEye()` instead of `cam_Active()`
  for `xrr_is_remote_actor(m_actor)`.
- `CSightManager::aim_target` (`sight_manager_target.cpp`) takes `cam_FirstEye()->vPosition` for
  `xrr_is_remote_actor`, after vanilla's `HUDview()` branch and before the head bone.

`xrr_is_remote_actor` is `a != g_actor`, so solo and the host's own actor are untouched and the hot
path does no lookup. The avatar keeps `eacLookAt` as its active camera, so rendering is unchanged.

**Left as is.**
- The avatar's FOV stays the host's `g_fov`: `currentFOV` zooms only when `cam_active == eacFirstEye`.
  The host's view narrows while aiming; the peer's would not. The avatar's weapon carries the zoom
  flag (`xrr_set_zoom_state`), so the zoomed FOV could be computed on the host if this matters.
- The eye does not lean (`cam_Lookout` is local-entity only); lean is a small sideways offset.

**Check.** In-game, host + peer, with the peer's back against a wall facing a hostile NPC: the NPC
should turn to the peer as it does to the host in the same spot. Then a host NPC shooting at a
standing, armed host and peer at 10 m: count head hits per player (instrument the bullet hit, see
below). `aim_point_offset.lua` cannot see `aim_target` and does not check this.

## 2. `is_enemy` runs vanilla's body for an avatar (Lua, structural)

**Problem.** `patch_combat_ignore_proxy_bypass` replaces `xr_combat_ignore.is_enemy` for an avatar with a
relation test, and `ignore_enemy_by_overrides` with false. That drops every player rule vanilla
applies: forgetting after 120 s, the 100 m cap at night and in rain, the surge-job ignore, and the
NPC's logic `combat_ignore_cond`. A hostile NPC keeps a peer as an enemy where it would drop the host.
The bypass predates `XrrPlayerIdentityCall`. Its real cause was `{=check_enemy_name(actor)} false, true`,
the commonest `combat_ignore_cond` (~580 base sections), which matches the enemy's object name, and an
avatar is named `xrr_avatar<id>`. (Its commit blamed `actor_enemy`, which reads the enemy passed in.)

**Built; scripted test passes, not yet seen in live combat †** (`xrr_patch_common.script`,
`xrr_patch_bribe.script`; mechanism and test result in
[the Lua enemy filter](../../engine/actor-avatar-npc.md#the-lua-enemy-filter)):
- For an avatar, `is_enemy` dispatches `on_enemy_eval` under the class swap, then runs the vanilla body
  under `XrrPlayerIdentityCall` with that body's own dispatch skipped.
- `ignore_enemy_by_overrides` runs vanilla only under that avatar's identity.
- `check_enemy_name` gives an avatar the real actor's name under its identity.
- `xr_bribe.at_peace` returns false while `AC_ID ~= 0`.

**Changed from the first draft: `on_enemy_eval` keeps the class-only dispatch.** Of the seven enabled
GAMMA hooks (He is with me, Psy rework, peace zone, PBA, Phantoms, Sin allied, Guards Spawner), the three
that test `enemy:id() == AC_ID` gate the local player's own state: PBA's invisibility perk and medallion,
and Psy rework's death scene. Under the peer's identity the host's perk would hide or expose the peer.
None needs the identity, and the per-peer patches (bribe, peace zone) key on the avatar themselves.

**Still not reached.** The companion stealth branch reads `fighting_with_actor_npcs` (the host's set; a
peer's fights are in `fighting_players`). The memory rule's negative branch tests the literal
`ene_id == 0`. `heli_combat` and `ph_minigun` call `ignore_enemy_by_overrides` outside any identity, so
they still never ignore an avatar.

**Check.** `tools/xrr_test/tests/is_enemy_peer_identity.lua` (host + peer) checks the name rule, the
bribe decline, a single `on_enemy_eval` dispatch and the restored globals, and logs every online stalker
whose verdict on the avatar differs from its verdict on the host. In play: at night beyond 100 m a
hostile NPC drops the peer as it drops the host; a quest NPC with `combat_ignore_cond = true` ignores
both; neither player's ceasefire protects the other.

## 3. Stealth reads the target player's state (GAMMA)

Per the triage rule, this is one gap fix and one mod patch.

**3a. Gap: the identity also answers stance (Lua + one accessor, structural).** `IsMoveState` defaults to
`level.actor_moving_state()`, the host's `mstate_real`, so no identity swap reaches any mod's stance test.
- Add `XrrPlayers():AvatarMoveState(id)`, returning the avatar's `m_xrr_wire_mstate` (the peer's
  `mstate_real` from `PLAYER_STATE`). It must be a free function in `player/` (no manager-private
  state).
- `call_with_player_identity` also swaps `level.actor_moving_state` for one preallocated function that
  returns a module-local value, which the swap sets, and restores it with the other globals. No closure
  per call: `is_enemy` and `get_visible_value` run per NPC per think.

This covers every mod that reads stance through `IsMoveState` or `actor_moving_state` under the identity.

**3b. Gap: an avatar fire event (Lua, structural).** The engine already raises `eOnWeaponFired` on the
avatar (`CWeaponMagazined::OnShot`). `xrr_core.bind_avatar` should set that callback and raise
`avatar_on_weapon_fired(avatar, wpn, ammo_elapsed)` in the `avatar_on_*` family
(`xrr_callbacks.script`). Any mod that reacts to the player's shots can then be patched per avatar.

**3c. Mod patch: `xrr_patch_stealth.script`.**
- Call `get_visible_value` for an avatar `who` under `XrrPlayerIdentityCall` instead of
  `XrrAvatarAwareCall`. That fixes the flashlight (avatar slots, `who == db.actor`) and, with 3a, crouch.
- Keep per-avatar `pewpewmult` (from 3b, as the mod does: 7 for 0.16 s), `jacketmult` and `get_camo_k` (from the
  avatar's worn outfit, `item_in_slot(7)`, with the mod's `jacket_t` and `npc_blindness_koeff`). Swap
  them into the mod's file locals around the call with `debug.setupvalue`. The indices are resolved by
  name once at install (`debug.getupvalue`), not per call. A missing name skips the swap and logs once,
  so a changed mod falls back to today's behaviour.
- Leave `marked`: it already fires for peer hits, and being per NPC is the mod's own design.

**Decision needed: carried weight.** Under the identity, `get_total_weight()` reads the avatar's
inventory, which holds only the gear it shows, so a peer would read far lighter than it is. Options:
- (a) accept the avatar's weight: a peer is stealthier than it should be;
- (b) put the peer's total weight on the wire: a `PLAYER_STATE` payload change and a protocol bump;
- (c) swap `db.actor` but keep the host's weight: today's value.

(b) is the only correct one. It is not worth a protocol bump on its own; fold it into the next
`PLAYER_STATE` change.

**Check.** In GAMMA with stealth debug (`debugx`): a crouching peer's step increment falls and a standing
one's does not change when the host crouches. A peer's flashlight raises it. A peer's shot raises
`shot_mult` for NPCs judging that peer only.

## Measuring before and after

The host-side logging proposed with the investigation, behind one debug console variable:
- in `CEnemyManager::evaluate`, when the candidates include the host's actor and an avatar, each one's
  terms and the pick;
- in `CBulletManager::test_callback`'s actor branch, the target, `ahp × hpf`, the roll and the bone hit;
- in `xrr_relay_npc_hit_to_peer`, the age of the avatar's last `PLAYER_STATE`.

## Order

1 first: smallest, C++ only, and it addresses both complaints. Then 3a and 3b, in their own commit. 3c is
a separate mod-patch commit. 2 comes last, because it needs the hook audit.
