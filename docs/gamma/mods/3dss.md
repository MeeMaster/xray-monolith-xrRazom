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

## Open

- Test the magnifier half: flip a magnifier, hand the weapon to the other player, and rejoin.
- Left out on purpose:
  - `z_3dss_hide_bones`: a wrapper over six id tables, not one id-keyed value.
  - `z_3dss_gamma_camo_system`: mixed keys.
  - `z_3dss_reticle_profiles`: keyed by scope section or family, not by item. It is a per-player
    setting, a candidate for `xrr_peer_mdata`.
