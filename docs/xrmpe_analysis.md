# XRMPE (X-Ray Multiplayer Extension) Analysis

Analysis of the CoP multiplayer mod for xrRazom reference. Unpacked resources at `c:\tmp\xrmpe_unpacked\`.

## Player Proxy Class

XRMPE uses the **vanilla CoP engine class `CActorMP`** (`clsid S_ACT_MP`), not a custom rig. It inherits from `CActor` and ships with the xray-monolith engine source.

Engine files:
- `actor_mp_client.h/.cpp` — CActorMP (inherits CActor), handles booster use, camera, death
- `actor_mp_server.h/.cpp` — CSE_ActorMP (inherits CSE_ALifeCreatureActor)
- `actor_mp_client_export.cpp` — `fill_state()` packs position, physics, inventory_active_slot, body_state_flags, health, radiation
- `actor_mp_client_import.cpp` — `net_Import()` applies state, handles physics interpolation
- `game_sv_deathmatch.cpp` — `SetSkin()`, `LoadSkinsForTeam()`
- `CustomOutfit.cpp:299` — `ApplySkinModel()` team-aware visual swap

Lua registration: `cs_register(object_factory, "CActorMP", "se_actor_mp.se_actor_mp", "S_ACT_MP", "script_actor_mp")`

## Visual Compositing (Three Layers)

### Layer 1 — Base Body Skin
- Server `game_sv_Deathmatch::SetSkin()` reads `[mp_skins_path] skin_path = actors\stalker_mp\`
- Appends skin name from team's `skins` list (e.g. `stalker_neutral_1`)
- Calls `pV->set_visual("actors\stalker_mp\stalker_neutral_1.ogf")`

### Layer 2 — Outfit Visual (REPLACES entire body)
- `CCustomOutfit::ApplySkinModel()` fires on outfit equip
- Reads team-specific mapping: `pSettings->r_string(TeamSection, *cNameSect())`
  - e.g. `mp_exo_outfit = stalker_dm_white_armor_exo`
- Concatenates: `skin_path + mapping + ".ogf"` → full-body replacement mesh
- Calls `pActor->ChangeVisual(NewVisual)`
- When undressed, reverts to `GetDefaultVisualOutfit()`

**Key: the outfit does NOT overlay — it REPLACES the entire body visual.** Each armor variant is a complete body mesh with armor baked in. Each team×outfit combination is a separate full-body OGF.

### Layer 3 — Helmets (Bone Attachments)
- `attachable_items` in mp_actor config lists helmets
- Each helmet has `attach_bone_name = bip01_head` + angle/position offsets
- Separate OGF mesh attached to the head bone via engine's attachment system
- This is the only layer that uses true attachment (not replacement)

Helmet examples from `outfit.ltx`:
```
[helm_respirator]
attach_bone_name = bip01_head
attach_angle_offset = 0, 0, 0
attach_position_offset = 0, 0, 0
```

## Game Modes

- **Deathmatch** (`deathmatch_game.ltx`): 2 teams, skins like `stalker_dm_white_1`, per-team armor mappings
- **Cooperative** (`cooperative_game.ltx`): max 4 players
- **Open World** (`openworld_game.ltx`): 9 faction teams (army, bandit, csky, dolg, ecolog, freedom, killer, monolith, stalker), each with per-team armor visual mappings

## 3rd-Person Animations

Source: `stalker_animation_new.omf` — 1116 motions, params version 4.

### Item Use Animations (torso overlay, weapon-agnostic)
| Animation | Description |
|-----------|-------------|
| `norm_torso_item_medkit` | Applying medkit |
| `norm_torso_item_bandage` | Wrapping bandage |
| `norm_torso_item_drink_staker` | Drinking (vodka/water/energy) |
| `norm_torso_item_antirad` | Taking antirad pills |

No dedicated tablet/pill animation — `antirad` is the closest (popping pills from blister pack).

Extracted to: `C:\Users\riabk\Desktop\prison\xRazom-anims\xrmpe_item_anims.omf` (4 motions, 181 KB)

### Torso Overlay System
The `norm_torso_N_*` naming convention where N = weapon slot:
- `0` = unarmed
- `knife` = knife
- `pistol` = pistol slot
- `2` = rifle (AK-class)
- `3` = rifle (alternate)
- `4` = shotgun
- `5` = sniper
- `6` = heavy (RPG/PKM)

Actions per slot: `walk`, `run`, `idle`, `attack_N`, `aim_N`, `draw`, `holster`, `reload`, `escape`

### Detector Combo Animations
XRMPE has `weapon+detector` combo animations for simultaneous weapon+detector use:
- `norm_torso_pistol+detector_*` — pistol in one hand, detector in other
- `norm_torso_knife+detector_*`
- `norm_torso_6+detector_*` — heavy weapon + detector
- `norm_torso_0+detector_*` — unarmed + detector

### XRMPE-Specific Cutscenes
- `xrmpe_coop_x16_intro_prizrak` / `xrmpe_coop_x16_intro_vasilyev` — co-op story cutscenes
- `xrmpe_coop_victim` / `xrmpe_coop_victim_death` / `xrmpe_coop_victim_survived`
- `xrmpe_coop_idle` / `xrmpe_coop_attacker`

### Script Animations (`stalker_scripts_animation.omf`)
587 motions — NPC scripted behavior, not proxy-relevant:
- `bar_*` — sitting at bar
- `sit_*` / `sleep_*` — sitting/sleeping poses
- `guitar_*` / `harmonica_*` — camp instrument playing
- `raciya_*` / `cr_raciya_*` — radio usage (standing/crouching)
- `wounded_*` — wounded poses
- `binoculars_*` — binocular use
- `idle_*` / `cr_idle_*` — standing/crouching idles (per-faction N=0..10)
- `item_N_*` — generic item manipulation (draw/holster/attack/aim)
- `psy_*` — psi-affected animations

### Other OMF Files
- `stalker_animation.omf` — base vanilla animation set
- `exoskeleton_animation.omf` — exoskeleton-specific movement set
- `stalker_smart_cover_animation.omf` — smart cover system

## Relevance for xrRazom

### Useful for Player Proxy
1. **Item use anims** — `norm_torso_item_*` set gives us 3rd-person medkit/bandage/drink/antirad without custom animation work
2. **Torso overlay approach** — `norm_torso_N_*` per-weapon-slot pattern is the same system we're already using for proxy weapon animations

### Not Directly Useful
1. **Visual compositing** — full-body replacement per armor is too content-heavy (need a separate OGF per armor×faction). Our proxy uses a single stalker visual.
2. **Helmet attachments** — could work but requires separate helmet OGF meshes we don't have
3. **CActorMP class** — we already ruled this out (bind_stalker issues, IsGameTypeSingle always true in Anomaly). Our CAI_Stalker dummy proxy is the right call.
4. **Script animations** — NPC-oriented, already exist in vanilla Anomaly
