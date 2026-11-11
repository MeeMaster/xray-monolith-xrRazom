# xAGNA — STALKER Anomaly GAMMA NPC Animations Overhaul 1.05

Third-party mod by **Chemzs**: the xrMPE-derived third-person actor + NPC
animation set for Anomaly / GAMMA. It replaces
`../xrMPE Animations (Anomaly-GAMMA VOL1.2)`, the same author's older package,
and ships in every release bundle (`$XrrMods` key `xrmpe`, Slim).

- **Source:** https://www.moddb.com/mods/stalker-anomaly/addons/xagna
- **Package:** `xAGNA_1.05.zip`, a single-option FOMOD. `gamedata/` here is its
  `xAGNA\gamedata`, `fomod/` beside it.
- **Licensing:** the xrMPE team permitted xrRazom to use their animations; this
  is the Anomaly-targeted redistributable of that work.

## Payload is not tracked in git

The ~136 MB payload is gitignored, like FDDA; only this README is tracked. To
restore it, unzip the package and copy `xAGNA\gamedata` and `fomod` here, or
run `tools\fetch_mods.ps1 -From <folder>` on the folder holding the zip. The
payload is used **unmodified**.

## GAMMA overlay (`gamma/`, tracked)

`gamma/gamedata/configs/mod_system_zzzzzzzzzzzzzzzzzz_gfy_v2_world_position_fixes.ltx`
is a community fix shared in the xAGNA Discord ("GFY v2"): third-person hold
and strap offsets tuned for xAGNA's clips on GAMMA's weapon models, for 420
weapon sections. It is not part of `xAGNA_1.05.zip`, so it is tracked here.

It must never reach a vanilla install: 173 of its sections are base Anomaly
weapons that `_base_anomaly_wpn_pos.ltx` already tunes for vanilla models, and
its name sorts after that file, so it would win. It also outranks GAMMA's own
`*_gamma_world_position_fixes.ltx` (3DSS, Frosty's NPC Weapons Reposition),
which is the point. A mod's `gamma/gamedata` is staged only for GAMMA: the
release FOMOD installs it when the player answers G.A.M.M.A., and
`build_gamma.ps1` overlays it on the mod's MO2 entry. It changes the config
fingerprint, so every player in a session must give the installer the same
answer.

## What changed from VOL1.2

1.05 is no longer only animation data.

- **Scripts** (`xagna_*.script`, `zzz_xagna_overrides.script`): a GOAP scheme
  in which idle NPCs pull out a PDA, a `state_mgr.set_state` wrap that turns
  greetings (`talk_default` / `choose`) into beckon/PDA variants, a stand-up
  exit from `xr_wounded.eat_medkit`, and MCM sliders for those chances. All of
  this lives in NPC logic, which never runs on a peer's mirrors (the
  `CScriptBinder::shedule_Update` cut); the host plays it, and the PDA prop
  reaches the peer through the existing attach sync. The `on_game_start` table
  edits run on both machines and do nothing on the peer.
  `npc_relaxed_idle_mode 0` is our engine's default already.
- **Configs:** `_m_stalker.ltx` (NPC step/speed), `_base_anomaly_wpn_pos.ltx`
  (third-person hold for 245 base weapons, `wpn_rpg7` included),
  `_items_pos.ltx` (the PDA prop). VOL1.2's `_actor.ltx` (player movement) is
  gone. All of them reach the config fingerprint, and the three VOL1.2 configs
  are deleted on deploy (`$XrrLegacyLoose`), since they would outrank these.
- **Banks:** `stalker_animation.omf` is now byte-identical to
  `stalker_animation_new.omf`, and so are the two `tolstyak` banks. New:
  `barman`, `tolstyak`, `ucheniy`. A PDA model and texture.
  The bone partitions are the same as VOL1.2's and our proxy OMF's (only the
  listing order differs). The partition table comes from the first-loaded bank,
  so our `modded_stalker_animations/*.omf` still blend correctly.

## Our earlier fixes against VOL1.2

- **RPG-7 held at chest height** (VOL1.2: 58 slot-4 torso clips grafted back
  to vanilla by `xRazom-anims/patch_xrmpe_rpg_slot4.py`). **Not re-applied.**
  1.05 keeps the reworked clips (35 as in VOL1.2, 23 re-authored) and now
  tunes `![wpn_rpg7]` position/orientation for them, so a vanilla-clip graft
  would fight the author's offset. The script would also refuse to run: it
  asserts byte-equal partitions. Whether the hold now looks right is an
  in-game check.
- **Bolt hold** (`norm_torso_6_aim_*`), **binoculars** (`norm_torso_13_aim_*`)
  and the **wounded crawl** (`xrr_wounded.omf`): these live in our own OMFs
  under `modded_stalker_animations/`, which load after every bank and shadow
  it. Nothing reads the bundled bank for them at runtime, so they carry over.
