# STogether Animation & MP Actor Analysis

Investigation of STogether's `mp_actor.ltx` config and `stalker_animation.omf` (14 MB) for insights applicable to xrRazom proxy rendering.

## Source Files

- Config: `C:\Users\riabk\Desktop\prison\Enemy mod\gamedata\configs\mp\mp_actor.ltx`
- OMF: `C:\Users\riabk\Desktop\prison\Enemy mod\gamedata\meshes\actors\stalker_animation.omf` (14,114,282 bytes)

## OMF Override Strategy

STogether ships a **full replacement** of `actors\stalker_animation.omf`. This is the base animation file referenced inside every stalker OGF model. Their 14 MB file contains all ~975 stock animations plus custom additions.

### Engine Extension Mechanism (preferred for xrRazom)

`src/Layers/xrRender/SkeletonAnimated.cpp:839-851` — immediately after loading `stalker_animation.omf`, the engine scans:

```
$game_meshes$\actors\modded_stalker_animations\*.omf
```

Every OMF found there is loaded as an additional motion slot. This means we can ship a **small addon OMF** without overriding the base file and without conflicting with other mods.

Target path: `gamedata\meshes\actors\modded_stalker_animations\xrr_anims.omf`

## Animation Slot Mapping

The stalker animation system constructs names as: `{state}torso_{slot}_{action}_{variant}`

States: `cr_`, `norm_`, `dmg_norm_`

Standard weapon slots (from `stalker_animation_names.cpp`):

| Slot | weapon_names[] entry | Item type |
|------|---------------------|-----------|
| 0 | "0_" | Unarmed/hands |
| 1 | "1_" | Pistol |
| 2 | "2_" | Assault rifle |
| 3 | "3_" | Shotgun/rifle |
| 4 | "4_" | Sniper |
| 5 | "5_" | Knife |
| 6 | "6_" | Bolt (throw) |
| 7 | "7_" | Grenade / Detector / Flashlight (shared!) |
| 8 | "8_" | SMG |
| 9 | "9_" | Heavy/LMG |
| 10 | "10_" | Crossbow/bow |

Non-indexed slots (from Anomaly configs, not in `weapon_names[]`):
- Slot 11 — Artifacts (`items_artefacts.ltx`)
- Slot 13 — PDA, Binoculars (`items_devices.ltx`, `m_binoc.ltx`)

Action indices (from `weapon_action_names[]`):
0=draw, 1=attack, 2=drop, 3=holster, 4=reload, 5=pick, 6=aim, 7=walk, 8=run, 9=idle, 10=prepare, 11=strap, 12=unstrap, 13=look_back_ls, 14=look_back_rs, 15=escape(sprint)

## Custom Detector Animations (STogether)

These use "detector_" as a custom slot name — NOT in the standard `weapon_names[]` array:

```
norm_torso_detector_draw_0
norm_torso_detector_holster_0
norm_torso_detector_idle_0
norm_torso_detector_knife_attack_0
norm_torso_detector_knife_attack_1
norm_torso_detector_knife_draw_0
norm_torso_detector_knife_holster_0
norm_torso_detector_knife_idle_0
norm_torso_detector_pistol_attack_0
norm_torso_detector_pistol_attack_1
norm_torso_detector_pistol_draw_0
norm_torso_detector_pistol_holster_0
norm_torso_detector_pistol_idle_0
norm_torso_detector_pistol_idle_1
```

Also custom PDA and minigun:
```
norm_torso_pda_draw_0
norm_torso_pda_holster_0
norm_torso_pda_idle_0
norm_torso_pda_idle_1
norm_torso_m134_aim_0
norm_torso_m134_attack_0
```

### Key insight: combined weapon+detector

The `detector_knife_*` and `detector_pistol_*` animations support dual-wielding on the torso layer — detector in left hand + weapon in right. This matches first-person gameplay.

### How to play these (bypass CStalkerAnimationManager)

These named animations are NOT accessible through the standard slot-based lookup. To use them:

```cpp
IKinematicsAnimated* K = smart_cast<IKinematicsAnimated*>(proxy->Visual());
MotionID mid = K->ID_Cycle("norm_torso_detector_idle_0");
if (mid.valid())
    K->PlayCycle(mid, ...);  // play on torso part
```

The standard `CStalkerAnimationManager` selects torso animations via `m_data_storage->m_part_animations.A[body_state].m_torso.A[slot].A[action].A[variant]` — only slots 0-10 are indexed. Custom named anims must be looked up by string.

## Item-Use Animations (werasik2aa_ prefix)

STogether creator prefix: **`werasik2aa_`**

```
werasik2aa_bandage
werasik2aa_drink
werasik2aa_drug
werasik2aa_eat
werasik2aa_kurit        (smoking)
werasik2aa_medkit
werasik2aa_pickup
werasik2aa_tablets
```

These are third-person full-body animations for item usage (eating, bandaging, etc.) — useful for proxy rendering when the peer uses consumables.

## Other Non-Standard Animations in STogether OMF — STOCK CONTENT

**Verified via binary diff**: stock Anomaly `stalker_animation.omf` (1075 motions) vs STogether override (1101 motions) — STogether added exactly 26 motions (the detector, PDA, and werasik2aa_ sets). All other "unusual" animations below are **stock Anomaly content**, already available on any stalker skeleton:

| Category | Animations | Source |
|----------|-----------|--------|
| Drinking/bar | `drink_idle_*` (14 variants), `bar_0_stakan_*` | Stock |
| Smoking | `stoya_kurit_*` (standing, in/out transitions), `kurit_1/2/3` | Stock |
| Sitting with weapon | `animpoin_sit_low_weapon_*` (idle, in, out, rnd variants) | Stock |
| Vehicle/steering | `steering_idle_*`, `steering_torso_*`, `steering_legs_idle` | Stock |
| Exercise | `otzhim_*` (push-ups in/out/idle), `turnik_*` (pull-up bar) | Stock |
| Monolith prayer | `monolith_0` through `monolith_5` | Stock |
| Drunk state | `drunk_idle_0`, `drunk_walk_0` | Stock |
| Crouch-lean (cl_) | `cl_idle_1`, `cl_run_fwd/back/ls/rs_0`, `cl_torso_0_aim_0` | Stock |
| Flask | `stoya_flyachka_idle/in/out` | Stock |

These do not need extraction — they're accessible via `ID_Cycle()` out of the box.

## MP Actor Config Highlights

### Bone references (from mp_actor.ltx)

```ini
weapon_bone0 = bip01_r_finger1     ; right hand grip (weapon attachment)
weapon_bone1 = bip01_l_finger1     ; left hand support grip
weapon_bone2 = bip01_r_finger11    ; right ring finger area
```

### Full bone hierarchy (from damage section)

Spine chain: `bip01_pelvis` → `bip01_spine` → `bip01_spine1` → `bip01_spine2` → `bip01_neck` → `bip01_head`

Arms: `bip01_{l,r}_clavicle` → `upperarm` → `forearm` → `hand` → `finger0/1/2`

Legs: `bip01_{l,r}_thigh` → `calf` → `foot` → `toe0`

Head extras: `eye_left`, `eye_right`, `jaw_1`

### Physics boxes

```ini
ph_box0_center = 0.0, 0.9, 0.0    ; ph_box0_size = 0.35, 0.9, 0.35
ph_box1_center = 0.0, 0.6, 0.0    ; ph_box1_size = 0.40, 0.6, 0.40
ph_box2_center = 0.0, 0.3, 0.0    ; ph_box2_size = 0.40, 0.3, 0.40
```

### Script binding

```ini
script_binding = MBindStalker_STOGETHER.actor_init
```

STogether used `S_ACTOR` class (the real MP actor class) for their proxy — the path we discarded in favor of `CAI_Stalker` dummy.

## STogether OnICustomAnimation Usage

Full list of animations played via `GameManager:OnICustomAnimation()` in STogether scripts:

| Animation | Trigger | In custom OMF? | Source |
|-----------|---------|----------------|--------|
| `werasik2aa_pickup` | `actor_on_item_take` | Yes (renamed `xrr_use_pickup`) | Custom OMF |
| `werasik2aa_tablets` | Tablets / generic medical | Yes (renamed `xrr_use_tablets`) | Custom OMF |
| `werasik2aa_drink` | Drink item | Yes (renamed `xrr_use_drink`) | Custom OMF |
| `werasik2aa_eat` | Food item | Yes (renamed `xrr_use_eat`) | Custom OMF |
| `werasik2aa_kurit` | Cigarette | Yes (renamed `xrr_use_smoke`) | Custom OMF |
| `werasik2aa_drug` | Drug item | Yes (renamed `xrr_use_drug`) | Custom OMF |
| `werasik2aa_bandage` | Bandage item | Yes (renamed `xrr_use_bandage`) | Custom OMF |
| `werasik2aa_medkit` | Medkit item | Yes (renamed `xrr_use_medkit`) | Custom OMF |
| `sleep_idle_0` | `actor_on_sleep` | No — stock engine anim | meshes_actors.db0 |
| `dinamit_0` | Mutant interaction | No — stock engine anim | meshes_actors.db0 |
| `waunded_1_idle_0` | Death/wounded pose | No — stock engine anim | meshes_actors.db0 |
| `guitar_0` | Playing guitar | No — stock engine anim | meshes_actors.db0 |
| `harmonica_0` | Playing harmonica | No — stock engine anim | meshes_actors.db0 |
| `knopka_0` | Button press | No — stock engine anim | meshes_actors.db0 |

The 6 stock animations are NOT in STogether's custom OMF — they ship with Anomaly's base `meshes_actors.db0` and are already loadable via `ID_Cycle()` on any stalker skeleton.

## Extracted Animation Pack

**Location**: `C:\Users\riabk\Desktop\prison\xRazom-anims\xrr_anims.omf` (209 KB)

Extracted from STogether's 14 MB OMF using `extract_omf.py`, renamed using `rename_and_rebuild.py`.

26 motions total:

### Detector animations (14) — torso layer, usable as-is
```
norm_torso_detector_draw_0
norm_torso_detector_holster_0
norm_torso_detector_idle_0
norm_torso_detector_knife_attack_0/1
norm_torso_detector_knife_draw_0
norm_torso_detector_knife_holster_0
norm_torso_detector_knife_idle_0
norm_torso_detector_pistol_attack_0/1
norm_torso_detector_pistol_draw_0
norm_torso_detector_pistol_holster_0
norm_torso_detector_pistol_idle_0/1
```

### PDA animations (4) — torso layer, usable as-is
```
norm_torso_pda_draw_0
norm_torso_pda_holster_0
norm_torso_pda_idle_0/1
```

### Item-use animations (8) — full body, need smoothing/timing work
```
xrr_use_bandage     (was werasik2aa_bandage)
xrr_use_drink       (was werasik2aa_drink)
xrr_use_drug        (was werasik2aa_drug)
xrr_use_eat         (was werasik2aa_eat)
xrr_use_smoke       (was werasik2aa_kurit)
xrr_use_medkit      (was werasik2aa_medkit)
xrr_use_pickup      (was werasik2aa_pickup)
xrr_use_tablets     (was werasik2aa_tablets)
```

### Scripts (in xRazom-anims/)
- `extract_omf.py` — standalone OMF subset extractor (no Blender needed)
- `rename_and_rebuild.py` — binary-level motion rename in OMF files

## Item-Use Timing: 1st-Person (Anomaly) vs 3rd-Person (STogether)

Anomaly's `actor_effects.ltx` defines first-person item-use timelines as millisecond-keyed script sequences. The "total duration" is the last `use_weapon(1)` call — when the weapon re-equips and input returns.

STogether's `MPCallbacks_STOGETHER.script` passes an explicit duration (seconds) to `OnICustomAnimation()` for the 3rd-person proxy.

| Action | xrr_use_ anim | 1P Anomaly duration | 3P STogether duration | Anomaly section | Notes |
|--------|---------------|--------------------|-----------------------|-----------------|-------|
| pickup | `xrr_use_pickup` | instant (no FX) | 1.0s | — | Engine action, no 1P timeline |
| tablets | `xrr_use_tablets` | 4.75s | 2.0s | `[glucose_s]` | Stimpacks, glucose, analgesics |
| drink | `xrr_use_drink` | 6.35s | 2.0s | `[water_drink]` | Water, energy drinks, flask |
| eat | `xrr_use_eat` | 9.68s | 2.0s | `[conserva]` | All food, canned goods, meat |
| smoke | `xrr_use_smoke` | 9.68s* | 3.0s | `[cigarettes]:conserva` | *Inherits conserva — clearly wrong for a smoke |
| drug | `xrr_use_drug` | 5.98s | 3.5s | `[drug_coagulant]` | drug_booster is 6.35s |
| bandage | `xrr_use_bandage` | 4.15s | 4.0s | `[bandage]` | Closest 1P↔3P match |
| medkit | `xrr_use_medkit` | 12.8s | 5.0s | `[medkit]` | All medkit tiers (army, scientific) |

### Key observations

1. **STogether used much shorter 3P durations** — the 3P animation is cosmetic and doesn't need to match 1P lockout
2. **Bandage is the only near-1:1 match** (4.15s vs 4.0s) — suggests it was tuned to match
3. **Medkit has the biggest gap** (12.8s vs 5.0s) — 1P includes camera effects, screen fades, helmet removal
4. **Cigarettes inherit food timing in Anomaly** (9.68s from `[conserva]`) which is nonsensical — STogether's 3.0s is more reasonable
5. **Pickup has no 1P effect sequence** — STogether added a 1s animation purely for visual feedback
6. **For xrRazom**: tune `xrr_use_*` durations to something between STogether's 3P times and Anomaly's 1P times. STogether's durations are a proven baseline that players accepted.

### Detailed 1P timelines (from actor_effects.ltx)

- `[bandage]`: 0→use_weapon(0), 1→disable_ui, **4150→use_weapon(1)**
- `[medkit]`: 0→weapon off, 378→helmet off, 550→cam_use_fast, 3020→cam_use_slow, 10301→ui back, **12800→weapon on**
- `[glucose_s]`/`[stimpack]`: 0→weapon off, 840→disable_ui, **4750→weapon on**
- `[water_drink]`: 0→weapon off, 378→helmet off, 550→cam_use, 1040→disable_ui, 4351→ui back, **6350→weapon on**
- `[vodka]`: same as water_drink but +surge cam at 3050 → **6350→weapon on**
- `[conserva]` (food+cigarettes): 0→weapon off, 378→helmet off, 550→cam_use_fast, 1040→disable_ui, 3020→cam_use, 7681→ui back, **9680→weapon on**
- `[drug_coagulant]`: 0→weapon off, 378→helmet off, 550→cam_use, 1040→disable_ui, 3980→ui back, **5980→weapon on**
- `[drug_booster]`/`[vodka]`: same structure, **6350→weapon on**

## Comparison with xrRazom Current Approach

| Aspect | STogether | xrRazom (current) |
|--------|-----------|-------------------|
| Proxy entity | `S_ACTOR` (CActor) | `CAI_Stalker` dummy |
| Detector pose | Dedicated torso animations | Bone callbacks (static rotation) |
| Animation source | Full OMF override (14 MB) | Extracted addon OMF (209 KB) ready |
| Item-use rendering | `werasik2aa_*` animations | Extracted as `xrr_use_*`, needs smoothing |
| Lean/pitch | Unknown | Bone callbacks on spine chain |

## Tooling for OMF Work

1. **Blender 5.1 + io_scene_xray** (github.com/PavelBlend/blender-xray) — import/export OGF+OMF, full keyframe editing. Requires `develop` branch + fcurves patch for 5.x (applied to local install, see `formats/omf/imp.py` and `formats/motions/imp.py`).
2. **Standalone Python scripts** (`extract_omf.py`, `rename_and_rebuild.py`) — binary-level OMF manipulation without Blender.
3. **OMF Editor** (standalone community tool) — list/rename/delete/merge motions.

### Integration workflow

1. Polish `xrr_use_*` animations in Blender (smooth curves, adjust timing)
2. Re-export or re-extract into `xrr_anims.omf`
3. Ship to `gamedata\meshes\actors\modded_stalker_animations\xrr_anims.omf`
4. Engine loads it automatically via `SkeletonAnimated.cpp:839-851`
5. Proxy code: `K->ID_Cycle("norm_torso_detector_idle_0")` to play on torso part
