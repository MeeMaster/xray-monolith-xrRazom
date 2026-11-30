# Mod notes — 3DSS: canted sights and magnifiers

`410- 3DSS for GAMMA`, enabled; the local GAMMA install ships 3DSS 5.02. A tester reported that a
weapon's canted-sight state was lost when it changed hands.

## The mechanism

3DSS keeps two per-weapon states in m_data, keyed by the weapon's id:
`scripted_canted_irons` (`scripted_canted_irons.script`) and `magnifier_switch_bone_states`
(`magnifier_switch.script`). m_data is local to each machine, so the state stayed behind when the
weapon moved to another player or across a rejoin.

## Our patch

Two gated lines in `declare_builtins()` (`xrRazom/gamedata/scripts/xrr_item_mdata.script`)
register both keys with the per-item m_data carrier. Each declares only if its module exists. The
carrier aliases the entries to the weapon and prunes them on unregister. The thermal battery uses
`se_save_var` and travels with the item without help.

The tester confirmed the canted-sight half. The magnifier half was not tested separately.

## Magnifier zoom leaking into other weapons

`magnifier_switch` (and `scripted_canted_irons`) turn on the engine's `hud_adjust` mode with the
drawn weapon's `scope_zoom_factor`. Any other weapon whose zoom was rebuilt meanwhile took that
value as its own max magnification. On a peer this hit the K98 kit (`marchf_s`, 5–40) at every join
and transition with the magnifier AUG active: its range became 42.86–40, so scrolling bounced back to
max until an addon change rebuilt it. A host loading a save builds its inventory before Lua's first
update, so it never saw it; single-player can hit it when a weapon comes online while a magnifier
weapon is drawn. Fixed in the engine, not in the mod: the `hud_adjust` entry in
[rendering.md](../../engine/rendering.md#first-person-camera-and-hud); verified on a GAMMA peer. Which peer call rebuilds the K98 after the AUG claims the mode
was not pinned; the engine fix does not depend on it.

## Shader swaps from NPC slot changes

One of GAMMA's 3DSS `actor_on_changed_slot` subscribers swaps shaders on whatever object the callback
passes, NPC weapons included: `z_3dss_shader_switcher`. The canted-T12 and DRS reticle shaders and
`z_3dss_thermal_reflex_passthrough` apply only to `db.actor:active_item()` (on another weapon they only restore
what they changed on it), and the others use the actor's own weapon or filter
(`magnifier_switch`, `z_3dss_fire_mode_bones`). `z_3dss_shader_switcher` `normalize_marker_shaders`
reads and sets shaders with the HUD flag, so the engine's `GetShaders` / `SetShaderTexture` call
`HudItemData()`, which builds a HUD model for an NPC weapon. With `mt_Scheduler` on, an NPC's slot change can reach these
subscribers from a worker thread during `Render()` (NPC `CInventory::Update` → `_G.CActor_OnChangedSlot`
→ `actor_on_changed_slot`).

`actor_on_weapon_zoom_type_changed` was a second path: `z_3d_scopes`, `scope_fov_mcm` and
`z_3dss_shader_switcher` act on whatever weapon it passes. `CWeapon::SetZoomType` no longer raises it for a
teammate's weapon
([local-view landmines](../../engine/actor-and-avatar.md#local-view-landmines-in-cactor-code)).

## Open

- Peer CTD in the 3DSS reticle pass (`CRenderTarget::phase_3DSSReticle`, a freed `ShaderElement`);
  the trigger is not pinned. Candidate mechanisms (a shader swap freeing a `Shader` while
  `g_bRendering`, a shader-registry resurrection race) are in
  [code_issues_to_revalidate.md](../../plans/code_issues_to_revalidate.md) (S1 rows) and
  [known_defects.md](../../mt/upstream/known_defects.md) (U30, U31). Needs a repro.
- Test the magnifier half: flip a magnifier, hand the weapon to the other player, and rejoin.
- Left out on purpose:
  - `z_3dss_hide_bones`: a wrapper over six id tables, not one id-keyed value.
  - `z_3dss_gamma_camo_system`: mixed keys.
  - `z_3dss_reticle_profiles`: keyed by scope section or family, not by item. It is a per-player
    setting, a candidate for `xrr_peer_mdata`.
