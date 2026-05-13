# Proxy Bone Overrides & Item Visual Sync

Research notes on driving proxy NPC bone poses from C++ and attaching item meshes
to proxy skeletons. Covers the established pattern, coordinate system, known bone
axes, and the options available for animating between states.

---

## Bone callback system

`CBoneInstance::set_callback` lets us modify any bone's local transform after the
animation system computes it. This is the mechanism behind `xrr_player_lean` (spine
roll/pitch) and the detector arm pose.

### Minimal pattern

```cpp
// One static function per bone — signature is fixed by the engine.
static void _BCL MyBoneCb(CBoneInstance* B)
{
    Fmatrix spin;
    spin.setXYZ(X, Y, Z);          // additive Euler, bone-local frame, radians
    Fvector c = B->mTransform.c;   // save origin — mulA_43 corrupts it
    B->mTransform.mulA_43(spin);   // pre-multiply: our rotation applied FIRST
    B->mTransform.c = c;           // restore origin
}

// Install
IKinematics* K = smart_cast<IKinematics*>(proxy->Visual());
u16 bone = K->LL_BoneID("bip01_l_upperarm");
K->LL_GetBoneInstance(bone).set_callback(bctCustom, MyBoneCb, param);

// Uninstall — returns bone to pure animation control
K->LL_GetBoneInstance(bone).reset_callback();
```

`callback_param()` can hold any pointer. The lean callbacks store a `CCustomMonster*`
to read `NET_Last.o_torso`; fixed-pose callbacks pass `nullptr` and use static consts.

### Idempotent install pattern

Always guard the install with a pointer check so retries are cheap:

```cpp
if (K->LL_GetBoneInstance(bone).callback() == MyBoneCb) return;
```

### IKinematics rebuild trap

`CScriptGameObject::set_visual_name` (triggered by outfit swaps) rebuilds the
`IKinematics` object, silently clearing every bone callback. Callbacks must be
re-installed after every visual change.

**Strategy**: call install from a site that fires on every relevant state update, not
just at first setup.

- Lean: retried on every `PLAYER_STATE` packet in `xrr_rpc_player_sync.cpp`.
- Detector arm: retried inside `ensure_mirror_detector`, which is called on every
  `PLAYER_EQUIPPED` — including visual-only changes — so the arm pose self-heals
  without a separate retry site.

---

## Coordinate system

`setXYZ(x, y, z)` applies Euler rotations around bone-local X, Y, Z axes (in that
order), additively on top of the animation's own transform.

`mulA_43` = **pre-multiply**: our spin is applied before the animation transform,
so the rotation is in bone-local space regardless of the bone's world orientation.

### Spine bones (`bip01_spine`, `spine1`, `spine2`) — stalker upright T-pose

| Axis | Effect |
|------|--------|
| +X | pitches torso forward (lean forward) |
| −X | pitches torso backward |
| +Z | rolls torso right (Q/E lean) |
| −Z | rolls torso left |
| Y | yaws torso — rarely used |

### `bip01_l_upperarm` — arm extends left in T-pose

| Axis | Effect |
|------|--------|
| +X | pitches arm forward (reaches toward player's front) |
| −X | pitches arm backward |
| +Y | raises arm toward ceiling |
| −Y | lowers arm toward floor |
| Z | rolls arm around its length (twists elbow in/out) |

### `bip01_l_forearm` — follows upperarm

| Axis | Effect |
|------|--------|
| +X | bends elbow (palm approaches shoulder) |
| +Y | supinates forearm (palm faces up / outward) |
| −Y | pronates forearm (palm faces down / inward) |
| Z | lateral forearm twist |

> **Note**: these are approximations derived from observation. The exact axes depend
> on the rest-pose orientation baked into the `.ogf`. Tune by changing one constant,
> rebuilding, rejoining, observing — one axis at a time.

---

## Tuning workflow

1. Change a constant in `xrr_player_lean.cpp` (static consts at the top of each
   override block).
2. Rebuild the xrRazom DLL (`build.ps1`, ~30 s).
3. Rejoin a session — the next `PLAYER_EQUIPPED` triggers `ensure_mirror_detector`
   → `xrr_install_detector_arm` reinstalls with the new values.
4. Repeat.

For mesh attachment offsets, edit the LTX section directly (no rebuild needed):

```ini
[detector_simple]
xrr_hand_offset_pos = 0.0, 0.05, 0.0   ; bone-space translation, metres (x y z)
xrr_hand_offset_rot = 0.0, 1.57, 0.0   ; heading/pitch/bank, radians
```

---

## Current bone overrides

### 1. Lean / aim pitch — `xrr_player_lean.cpp`

| Property | Value |
|----------|-------|
| Bones | `bip01_spine`, `bip01_spine1`, `bip01_spine2` |
| Data source | `M->NET_Last.o_torso.roll` / `.pitch` (live from proxy) |
| Install | `xrr_install_player_lean(proxy)` |
| Retry site | every `PLAYER_STATE` receive |
| Uninstall | never — lean is always active on player dummies |

Factors (multiply the raw torso value before applying):

```cpp
static const float r_spin0_factor    = 0.3f;   // roll on spine0
static const float r_spin1_factor    = 0.3f;   // roll on spine1
static const float r_shoulder_factor = 0.2f;   // roll on spine2
static const float p_spin1_factor    = 0.2f;   // pitch on spine1 (danger only)
static const float p_shoulder_factor = 0.7f;   // pitch on spine2 (danger only)
```

### 2. Detector arm raise — `xrr_player_lean.cpp`

| Property | Value |
|----------|-------|
| Bones | `bip01_l_upperarm`, `bip01_l_forearm` |
| Data source | static constants (fixed pose) |
| Install | `xrr_install_detector_arm(proxy)` |
| Retry site | every `ensure_mirror_detector` call (fires on section change OR visual swap) |
| Uninstall | `xrr_uninstall_detector_arm(proxy)` — on detector deactivated or proxy released |
| Status | **implemented, rendering disabled** — see toggle below |

Tunable constants:

```cpp
static const float DET_ARM_X  =  0.6f;  // forward pitch  — tune this first
static const float DET_ARM_Y  =  0.3f;  // height raise
static const float DET_FORE_Y = -0.8f;  // forearm twist (palm orientation)
static const float DET_FORE_X =  0.0f;  // elbow bend
```

---

## Detector visual sync — full wire state

**Message**: `PLAYER_EQUIPPED` (0x23), appended field at the end:

```
u64  sender_netid
str  visual
str  armor_section
str  weapon_section
u8   active_slot
u8   addon_state
str  detector_sec      ← "" = no detector active
```

**Sender** (`xrr_player_sync.cpp`):
- `xrr_player_sync_poll_equipped` — reads `DETECTOR_SLOT` each tick, sends on change
- `xrr_player_sync_send_equipped` — writes the field; also called from `send_full`

**Receiver** (`xrr_rpc_player_sync.cpp`):
- Reads `detector_sv`, constructs `xr_string detector`
- Calls `mgr->ensure_mirror_detector(client_id, detector.c_str())`

**State tracking** (`m_mirror_detector_sections` map in `XrrNetManager`):
- Always updated regardless of render flag
- Cleared in `clear_mirror_map` (end-session, level transition)
- Erased per-client in `release_mirror_detector` (peer disconnect)

### Render toggle

In `xrr_mirror_registry.cpp`, near the top of `ensure_mirror_detector`:

```cpp
static constexpr bool XRR_DETECTOR_RENDER = false;  // ← set true to re-enable
```

When `false`: section tracking runs, arm callbacks run (for future blending work),
mesh attachment is skipped. When `true`: full pipeline active. No structural changes
needed to re-enable.

---

## Animation options (future work)

### Option A: Interpolated bone callbacks (lowest effort)

Extend the current fixed-value callback to blend over time using `Device.dwTimeDelta`.
No new infrastructure — just a per-proxy float tracking blend progress.

```cpp
// Sketch — blend state would need to live somewhere accessible per proxy.
static float blend = 0.f;
blend = std::min(1.f, blend + Device.dwTimeDelta * 0.001f * BLEND_SPEED);
spin.setXYZ(blend * DET_ARM_X, blend * DET_ARM_Y, 0.f);
```

Challenge: `callback_param()` carries one pointer per bone instance. A small
`struct DetectorBlend { float t; }` heap-allocated per proxy and stored as param
would work. Needs a cleanup path (free on uninstall).

### Option B: `PlayMotion` on a child `script_attachment`

`script_attachment::PlayMotion(name)` animates the attachment's own skeleton. Useful
for an animated prop (glowing detector screen, etc.) attached to the proxy — not for
driving the NPC's own arm bones.

### Option C: Spoof `StalkerAnimationManager` (medium effort)

`CAI_Stalker::animation().torso()` selects torso motion IDs. The existing
`FLAG_FIRING` + `AI_WEAPON_STATE` relay already overrides torso animations for fire
and reload. The same approach — setting a specific `MotionID` on the torso pair and
marking it actual — could drive a "free arm raised" torso blend if such a motion
existed in the stalker `.omf`.

No such motion exists in vanilla, so this option requires either adding new motion
data or repurposing an existing one (e.g., a wave or gesture animation).

### Option D: New motion track in the stalker skeleton (ideal, high effort)

Add a "detector held" animation to the stalker `.omf` using the SDK. Would give
proper IK blending, transition curves, and animator-authored poses. Pure content work,
no C++ changes needed beyond wiring the motion ID selection.

### Adding a new bone override for another game state

Follow the detector-arm pattern:

1. Write `static void _BCL MyStateCb(CBoneInstance* B)` with tunable static consts.
2. Write `xrr_install_mystate_arm(CObject*)` / `xrr_uninstall_mystate_arm(CObject*)` in `xrr_player_lean.cpp`.
3. Declare both in `xrr_player_lean.h`.
4. Call install from the relevant `ensure_mirror_*` function; call uninstall when state ends and in the corresponding `release_mirror_*` cleanup.
5. Handle the visual-swap case: ensure install is called on every PLAYER_EQUIPPED, not just on state change.
