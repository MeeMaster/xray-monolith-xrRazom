# NPCs treat a peer as they treat the host

Status: in progress; 1 and 2 built and committed, 3 built and passing its scripted tests in vanilla and
GAMMA †.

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

Per the triage rule, this is two gap fixes (3a, 3b) and one mod patch (3c). Built; scripted tests pass
in vanilla and GAMMA (results in
[GAMMA stealth visibility](../../engine/actor-avatar-npc.md#gamma-stealth-visibility)) †.

**3a. Gap: the identity also answers stance.** `IsMoveState` defaults to `level.actor_moving_state()`,
the host's `mstate_real`, so no identity swap reached any mod's stance test.
- `XrrPlayers():AvatarMoveState(id)` (`net/xrr_net_script.cpp`) returns the avatar's
  `xrr_wire_mstate()`, the peer's `mstate_real` as it last arrived; 0 for a non-avatar.
- `call_with_player_identity` also swaps `level.actor_moving_state` for one preallocated function that
  asks `AvatarMoveState(AC_ID)` when called, so an identity call that never reads stance costs nothing.

This covers every mod that reads stance through `IsMoveState` or `actor_moving_state` under the identity.

**3b. Gap: an avatar fire event.** The engine raises `eOnWeaponFired` on the avatar
(`CWeaponMagazined::OnShot`, `EXTENDED_WEAPON_CALLBACKS`). `CXrrPeerAvatar::net_Spawn` sets that callback
to `xrr_callbacks.xrr_avatar_on_weapon_fired`, which raises `avatar_on_weapon_fired(avatar, wpn,
ammo_elapsed)`. Not from `bind_avatar`: `CGameObject::net_Spawn` runs the script binding before
`reinit()`, which clears every callback, and a Lua binder object would cost a Lua `update` per frame.

**3c. Mod patch: `xrr_patch_stealth.script`.** On the host, `get_visible_value` for an avatar `who`:
- runs under `XrrPlayerIdentityCall`, so the flashlight slots, `who == db.actor`, the carried weight
  and (with 3a) crouch are the peer's;
- swaps the mod's file locals `jacketmult`, `get_camo_k` and `pewpewmult` to that peer's around the
  call (`debug.setupvalue`, slots found by name once at install). The outfit values come from the mod's
  own `slot_in_out`, run under the avatar's identity and cached per outfit id; the shot value copies
  the mod's rule (7 for 0.16 s after an unsilenced shot), fed by `avatar_on_weapon_fired`;
- falls back to the identity alone, with a log line, when a local is missing.

On a peer the old class-only call stays: a mirror's vision decides nothing. `marked` and
`vision_memory` need nothing here: `xrr_gamma_ai.ltx` already keys them by NPC and player.

**Carried weight needs no wire change.** The first draft assumed the avatar holds only its visible
gear. On the host it holds the peer's real, full inventory
([what the avatar carries](../../engine/actor-avatar-npc.md#what-the-avatar-carries)), so under the
identity `get_total_weight()` is the peer's.

**Check.** Vanilla: `tools/xrr_test/tests/avatar_state_identity.lua` (host + peer) checks stance under the
identity and that a peer's shot raises `avatar_on_weapon_fired`. GAMMA, with stealth debug (`debugx`): a
crouching peer's step increment falls, and a standing one's does not change when the host crouches. A
peer's flashlight raises it. A peer's shot raises `shot_mult` only for NPCs judging that peer.

## Measuring before and after

The host-side logging proposed with the investigation, behind one debug console variable:
- in `CEnemyManager::evaluate`, when the candidates include the host's actor and an avatar, each one's
  terms and the pick;
- in `CBulletManager::test_callback`'s actor branch, the target, `ahp × hpf`, the roll and the bone hit;
- in `xrr_relay_npc_hit_to_peer`, the age of the avatar's last `PLAYER_STATE`.

## Order

1 first: smallest, C++ only, and it addresses both complaints. Then 3a and 3b, in their own commit. 3c is
a separate mod-patch commit. 2 comes last, because it needs the hook audit.
