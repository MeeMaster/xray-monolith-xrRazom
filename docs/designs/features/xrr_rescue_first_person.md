# Rescue animation from Leer — integration design

Status: **implemented** — decisions taken 2026-10-29 (below), tested working host +
peer 2026-10-30. Before shipping, D4 (the HoC asset rights) still needs an answer. Where
the code differs from the sketch below, §10 says how.
Builds on [xrr_rescue_animation.md](xrr_rescue_animation.md): the hold, PEER_ANIM and
the §4c movement lock stay. This replaces the `dinamit_*` gesture with Leer's clips,
both in first person (what the rescuer sees during the 3 s hold) and in third person
(the rescuer's avatar on the other machines, and their own F1 body).

Source drops from Leer: `xrr_anim_res.zip` (2026-10-27), superseded by
`xrr_anim_res (1).zip` (2026-10-29), plus `xrr_leer_rescue_3rd.omf` and a note that
`meshes\dynamics\hoc_medical\hoc_medkit\hoc_medkit.ogf` is the world model for the
third-person clip.

## 0. Decisions

| # | Decision | Taken |
| --- | --- | --- |
| D1 | Once a hold is armed, keep it alive by **latched target + distance** instead of the crosshair pick. Looking away no longer cancels a hold (the look is locked anyway); releasing F does. | Yes (§3.2) |
| D3 | Key lock scope: the vanilla talking gate (actor-level keys: fire, reload, crouch, F1, keyboard look) vs Leer's "everything but F" (which also eats Esc, console and pause) | Talking gate (§4.5). Reverses §4c's "crouch still toggles" |
| D4 | The HUD models are Heart of Chernobyl's: confirm with Leer that the models and the three texture sets may be redistributed, and who to credit | **Open** — blocks shipping, not the code |
| D5 | The third-person clip is **5.77 s**, the hold is 3 s, and the arms keep working until ~4.5 s (§5.1) | Cut at the hold, without waiting for a re-cut |
| D6 | Leer sets `hud_fov 0.5` through the console for the clip (§2.5) | Keep 0.5 through the C++ seam (§4.3) |

D2 (fitting the clip to the hold) is closed: Leer's re-cut first-person clips are 91
frames = 3.03 s, so they play at speed 1.

## 1. What Leer shipped, and where each piece lands

| Piece | Role | Fate |
| --- | --- | --- |
| `meshes/anomaly_weapons/hud_hands_animation/xrr_hoc_medkit_hud_hand.omf` | hands clip `xrr_leer_rescue`, 91 frames, left arm | ship; the hands model's wildcard motion ref loads it |
| `meshes/dynamics/hoc_medical/hoc_medkit/hoc_medkit_hud.ogf` + `xrr_hoc_medkit_hud.omf` | injector HUD model (`general` skin) + its clip `xrr_leer_rescue_itm`, 91 frames | ship |
| `meshes/dynamics/hoc_medical/hoc_medkit_army/hoc_medkit_army_hud.ogf`, `…_cientific/hoc_medkit_cientific_hud.ogf` | the same model in the `army` / `scientific` skins; both reuse the `general` model's motion file | ship; picked by the medkit spent (§4.2) |
| `meshes/dynamics/hoc_medical/hoc_medkit/hoc_medkit.ogf` | world injector, rigid (`wpn_body` only), `general` skin | ship; third-person prop (§5.2) |
| `textures/item/heart_of_chernobyl/medkit/*` | three skins, 7.9 MB | ship all three — each HUD model uses one (D4) |
| `sounds/xrr_rescue/xrr_rescue.ogg` | mono, 3.37 s | ship; played on both sides (§4.4) |
| `anims/camera_effects/xrr_leer_rescue_cam.anm` | camera shake | ship; added from C++ (§4.1) |
| `xrr_leer_rescue_3rd.omf` | full-body clip `xrr_leer_rescue_3rd`, 173 frames | ship as `meshes/actors/modded_stalker_animations/xrr_leer_rescue_anims.omf` (§5.1) |
| `configs/mod_system_xrr_rescue_anm.ltx` | three script-anim sections | ship renamed and extended (§6) |
| `scripts/xrr_rescue_anim.script` | drives everything | **not shipped** — §2 |

No GAMMA mod ships any `hoc_medical` path, so nothing is shadowed.

**The three HUD models are patched.** As shipped by Leer, each one listed two motion
files: `dynamics\hoc_medical\hoc_medkit\hoc_medkit_hud` (Heart of Chernobyl's own
injector OMF, not in the drop) and `…\xrr_hoc_medkit_hud`. Loading the model is
fatal for a missing motion file, so the host crashed on its first first-person
rescue. Leer has the HoC file locally, which is why it worked for him. The clip needs
only `xrr_leer_rescue_itm`, so the dangling reference was dropped from each model's
`OGF_S_MOTION_REFS2` chunk; nothing else in the files changed. A re-export from Leer
should reference `xrr_hoc_medkit_hud` alone.

## 2. Why the script does not port as-is

### 2.1 A second owner of "a hold is running"

The script re-detects the hold itself (kUSE + `RescueKeyDown()`, a second call next
to `xrr_wounded.script`'s), runs its own 3200 ms timer, and ends on its own key
release. C++ ends a hold for reasons the script never sees: target lost, medkit gone,
request pending, rescuer downed, session dropped. In each of those the script keeps
the hands clip, the camera, the sound, the HUD FOV and the input block running while
no hold exists. §4c names exactly this failure: "a second owner of 'is a hold
running' is how you get a stuck lock". `s_hold_was_valid` in `xrr_wounded.cpp` stays
the only owner; every layer below hangs off its edges.

### 2.2 Per-frame Lua, and the shared `m_FPCam`

The zoom runs an `actor_on_update` closure that allocates two `vector()`s per frame
and calls `level.set_cam_custom_position_direction`. That writes
`CActor::m_FPCam` — the **First Person Death** camera (`Actor.cpp:971`). A rescuer
killed outright mid-hold has death reuse the script's effector, and the script's
`remove_cam_custom_position_direction` then deletes the death camera. `m_FPCam` also
gates HUD drawing (`OnHUDDraw`, `Actor.cpp:2496`) and, with
`r__actor_shadow_in_demo_record` off, the actor's shadow (`Actor.cpp:2308`). It is
not a resource we can borrow.

### 2.3 The camera move breaks the pick that keeps the hold alive

`CHUDManager::OnFrame` builds the HUD pick from the rendered camera
(`PP.CameraPick()`, `HUDManager.cpp:148`), so it follows every effector. The zoom
pushes the camera up to 1.9 m forward and tilts it 25°. `pick_rescue_target()` can
then miss the body, and the 400 ms grace does not cover a 3 s hold. The hold breaks,
the camera eases back, the pick finds the body again, and the hold re-arms: a loop.
That is why D1 is forced.

### 2.4 The key block is wider than it looks

`level_input.on_key_press` runs before `CLevel::IR_OnKeyboardPress` handles
kQUIT/kCONSOLE/kPAUSE (`Level_input.cpp:188` vs `:267`). Blocking every bind but F
there also blocks Esc, the console and pause for the length of the clip.

### 2.5 The HUD FOV write is a user setting, and only half-applies

`exec_console_cmd("hud_fov 0.5")` writes `psHUD_FOV_def`, the user's saved option.
Anything that saves the config during those 3 s (the engine on quit, any
`cfg_save`) keeps 0.5. And `CActor::cam_Update` (`ActorCameras.cpp:487`) rebuilds
the live `psHUD_FOV` every frame from the active weapon's and detector's own FOV,
using `psHUD_FOV_def` only when neither is on the HUD or a weapon section sets no
`hud_fov`. So the change reaches the hands only with some weapons.

### 2.6 The medkit choice reads the wrong rule

The script picks the HUD section by the first medkit found in the inventory, and reads
`get_console_cmd(1, "xrr_rescue_medkit")` — the **local** console variable. On a peer
the rule that counts is the host's (`xrr_wounded_rule_medkit()`). C++ already knows
which medkit the hold will spend (`cheapest_medkit()`), so the HUD model shows that one.

## 3. Hold lifecycle and validity

### 3.1 One begin, one end

Today `s_hold_was_valid` has four writers: arm, `stop_rescue_gesture`, the completion
branch, and the session-inactive early return in `xrr_wounded_frame`. That early
return clears the flag without any teardown, which was harmless while a hold only
meant a remote gesture. Fold them into two helpers:

```cpp
void begin_hold(u64 target, pcstr medkit, float pick_range);   // latch, PEER_ANIM, fp start
void end_hold();                                               // fp stop, flag clear
```

`stop_rescue_gesture` becomes "send the PEER_ANIM cancel if a hold ran, then
`end_hold()`". The completion branch calls `end_hold()`. The session-drop return
and `xrr_wounded_on_local_actor_spawn` call it without the wire cancel. Nothing else
writes the flag.

### 3.2 Validity after arming (D1)

```text
not armed: target = pick_rescue_target()  (+ the existing 400 ms grace)
armed:     target = s_hold_target if
             the avatar still exists:  dummies().client_id(netid) -> net_Find
             is alive and in s_wounded_netids
             is within XRR_RESCUE_DIST (+0.5 m slack) of the actor's position
```

The rest of the break test (`!s_key_held || !medkit || s_request_pending`) is
unchanged. A downed teammate who crawls out of reach still breaks the hold. The only
lost behaviour is cancelling by looking away.

## 4. First person

Starts in `begin_hold` only when `g_actor->cam_active == eacFirstEye`. In third
person the own-body clip (§5) is the presentation, and the input lock (§4.5)
applies either way. New module `sync/xrr_wounded_view.{h,cpp}` holds §4.1–4.4.

### 4.1 Start and stop

**Start**, in this order:

1. **Wait for free hands.** If `!g_player_hud->allow_script_anim()` (weapon pending:
   reload, switch, bore; or another script anim, e.g. FDDA eating), do not arm. F is
   still held, so the hold arms on the first frame the hands are free. This replaces
   the script's `lam2.stop_all_actions()` reach into FDDA.
2. **Detector.** `ItemFromSlot(DETECTOR_SLOT)` → `CCustomDevice::ForceHide()`, and
   remember that we hid it. This is the C++ behind `force_hide_detector`, the same
   step vanilla `actor_effects` takes around its left-hand anims.
3. **Hands.** `g_player_hud->script_anim_play(1, hud_section, "anm_rescue", false, 1.f)`,
   with `hud_section` from §4.2. Nothing more is needed to keep weapons out:
   `player_hud::allow_activation` already refuses every slot switch and device show
   while `script_anim_part` is set.
4. **Sound.** §4.4.
5. **Shake.** `CAnimatorCamEffector`, type 7788,
   `Start("camera_effects\\xrr_leer_rescue_cam.anm")`.
6. **Zoom.** `CXrrRescueCamEffector`, type 7789, §4.3. It is added after the shake on
   purpose: `UpdateDeffered` push-fronts relative effectors, so the zoom runs first
   and the shake applies on top of it, which is the order Leer's script produced.

**Stop (`end_hold`)**, the same calls for a break and a completed rescue:
`StopScriptAnim()` if `script_anim_part != u8(-1)`; stop the local sound; remove
effector 7788 by type; then `ShowDevice(true)` if we hid it. The order matters:
`allow_activation` refuses the detector while any script anim runs, and the clip's
3.03 s outlives the 3.00 s hold by one frame or two. The zoom eases out by itself.
On actor respawn the old actor's camera list is gone with it, but `g_player_hud`
survives the level, so the script anim is stopped there too.

### 4.2 Which injector the hands hold

| Medkit the hold spends (`cheapest_medkit()`) | HUD section | Model |
| --- | --- | --- |
| `medkit` | `xrr_rescue_hud` | `hoc_medkit_hud` (general) |
| `medkit_army` | `xrr_rescue_hud_army` | `hoc_medkit_army_hud` |
| `medkit_scientic` | `xrr_rescue_hud_scientific` | `hoc_medkit_cientific_hud` |
| `""` (rule `xrr_rescue_medkit` off) | `xrr_rescue_hud` | general |

The medkit is latched when the hold arms, beside `s_gesture_clip`. With the rule off
the clip still shows an injection although nothing is spent. That is a cosmetic gap
we accept.

### 4.3 The zoom effector

`CXrrRescueCamEffector : CEffectorCam` (relative, `bHudAffect` default so the hands
follow, ~40 lines):

- `ProcessCam` reads the hold owner each frame and moves a phase `k` toward 1 over
  1000 ms while it is set, and toward 0 over 500 ms once it is clear, using Leer's
  `t(2−t)` ease.
- It applies `info.p += info.d * dist * k` and pitches `d`/`n` about `info.r` by
  `25° * k`, with `dist = clamp(pick_range - 0.6, 0, 3)` latched at arm. This is
  relative to whatever the camera is, so unlike `m_FPCam` it composes with bobbing,
  hit shakes and the `.anm`.
- `k == 0` with no hold → return FALSE, and the manager erases and `xr_delete`s it
  (`CCameraManager::OnEffectorReleased`). No pointer is ever kept.
- Re-arm during an ease-out: `Cameras().GetCamEffector(7789)` finds the live one, and
  `begin_hold` updates its distance and lets `k` climb from where it is. A new
  effector would replace it by type (`UpdateDeffered`) and snap `k` to 0.
- **D6, if needed:** the same `k` blends the HUD FOV toward the section's `hud_fov`.
  One bridge call at the end of `cam_Update`'s HUD-FOV block
  (`psHUD_FOV = xrr_wounded_rescue_hud_fov(this, psHUD_FOV)`, identity when no hold)
  overrides the live value per frame. The user's `hud_fov` option is never written.

`25°` follows Leer's tuning through `vector.y` of his HPB. Check its sign against his
clip in-game; it is not derived.

### 4.4 Sound

- **Local:** a `ref_sound` created once from `xrr_rescue\xrr_rescue` and played 2D at
  start, stopped in `end_hold`.
- **Remote:** pass the same name as the existing `sound` argument of the PEER_ANIM
  the hold already sends (`xrr_player_send_anim_item`, today `""`). `handle_peer_anim`
  already plays it positionally at the avatar through `OnPlaySound`. Nothing new on
  the wire.
- A broken hold's remote sound plays out (3.4 s); PEER_ANIM's cancel has no sound
  stop. Accepted as is.

### 4.5 Input lock (D3): the talking gate

The bridge predicate `xrr_wounded_rescue_locks_move(actor)` (`actor == g_actor &&
s_hold_was_valid`) is renamed `xrr_wounded_rescue_locks_input` and read at four
sites, all false whenever xrRazom is inactive:

| Site | Edit | Locks |
| --- | --- | --- |
| `CActor::CanMove` | existing | translation (§4c) |
| `CActor::IR_OnKeyboardPress` | `IsTalking() \|\| locks_input(this)` (`ActorInput.cpp:50`) | fire, reload, crouch, F1, every actor key |
| `CActor::IR_OnKeyboardHold` | same, at `ActorInput.cpp:371` | keyboard look (kUP/kDOWN/kLEFT/kRIGHT drive `cam_Active()->Move`), zoom keys |
| `CActor::IR_OnMouseMove` | `if (locks_input(this)) return;` after `Remote()` | mouse look |

`IR_OnKeyboardRelease` stays open, so no key sticks. UI keys (inventory, PDA) and
Esc/console/pause are handled before the actor and stay live, exactly as during a
dialogue. F never reaches the actor: `xrr_wounded.script` swallows it at
`on_before_key_press`, and its release still reaches `RescueKeyUp`.

Rejected: **`CActorInputHandler`** (`mouse_scale_factor() = flt_max` is how the
Controller freezes the look). It is a single slot the Controller owns, and
`set_input_external_handler` zeroes `mstate_wishful`, which would stand a crouched
rescuer up when the hold arms.

## 5. Third person

### 5.1 The clip

`xrr_leer_rescue_3rd` replaces both `dinamit_0` and `dinamit_1`:

- **One clip for every stance.** The pelvis sits a constant 0.30 m under `bip01` for
  all 173 frames: a kneel from frame 0, with no kneel-in or stand-up. So
  `pick_gesture_clip()` and its stance latch go, and `s_gesture_clip` becomes a
  constant.
- **Full body.** `bone_or_part = BI_NONE`, so `play_use_anim` routes it to
  `xrr_full_body_motion()`, and the own-body seam `xrr_wounded_full_body_clip` serves
  it in F1. This is the same path the `dinamit` clips took.
- **No rebake.** `root_stalker` is identity, and the pelvis rotation matches the
  already-fixed `xrr_leer_search_in` (commit 7023c3b45 had to undo a 180° root turn
  in Leer's search export). The root height (`bip01` y = 0.987) matches the search and
  outfit clips.
- **Length (D5).** Summed arm-bone rotation per 0.5 s window peaks at 1.0–2.0 s
  (right hand), stays high to ~4.5 s, and settles by 5.0 s. Cut at the 3 s hold, the
  avatar drops out of the kneel while the arms are still moving. Playing it out after
  a completed rescue instead means the avatar kneels for ~2.8 s after the rescuer is
  free to walk, so it slides. That is why the recommendation is a 3 s cut from Leer.

Ships as `xrr_leer_rescue_anims.omf` beside the other `xrr_leer_*_anims.omf`. The
avatar's OMF set loads `modded_stalker_animations\*.omf` by wildcard
(`SkeletonAnimated.cpp:846`), so nothing else registers it.

### 5.2 The prop

PEER_ANIM's `item` argument today names the spent medkit, so the avatar holds the
vanilla medkit box. It becomes `xrr_rescue_injector`, a cosmetic section whose
`visual` is Leer's `hoc_medkit` world model. `ensure_prop` already reads `visual`,
`attach_bone_name` and `xrr_hand_offset_pos/rot`. There is one world model, so all
three medkit types show the `general` skin in third person.

The right hand carries most of the clip's motion, so the prop rides `bip01_r_hand`
(the `ensure_prop` default), with Leer's offsets (§6).

**The rescuer's own body holds it too.** The attach logic moved out of
`CXrrPeerAvatar::ensure_prop` into `xrr_attach_prop` / `xrr_detach_prop`
(`player/xrr_prop.h`), which take any `CGameObject`. `begin_hold` attaches the prop to
`g_actor` and `end_hold` removes it, so it lives exactly as long as the own-body clip.
A script attachment draws from its owner's `renderable_Render`
(`CGameObject::RenderAttachments`), so in first person it appears only in the body's
shadow and never floats in view.

## 6. Config

`mod_system_xrr_rescue.ltx`:

```ini
[xrr_rescue_hud]
attach_place_idx       = 1
lh_lead_gun            = true
item_visual            = dynamics\hoc_medical\hoc_medkit\hoc_medkit_hud
item_position          = 0,0,0
item_orientation       = 0,0,0
hands_position         = 0,0,0.1
hands_orientation      = 0,0,0
hands_position_16x9    = 0,0,0.1
hands_orientation_16x9 = 0,0,0
anm_rescue             = xrr_leer_rescue, xrr_leer_rescue_itm
;hud_fov               = 0.5          ; only if D6 keeps it

[xrr_rescue_hud_army]:xrr_rescue_hud
item_visual            = dynamics\hoc_medical\hoc_medkit_army\hoc_medkit_army_hud

[xrr_rescue_hud_scientific]:xrr_rescue_hud
item_visual            = dynamics\hoc_medical\hoc_medkit_cientific\hoc_medkit_cientific_hud

[xrr_rescue_injector]
visual                 = dynamics\hoc_medical\hoc_medkit\hoc_medkit
attach_bone_name       = bip01_r_hand
xrr_hand_offset_pos    = 0.05,0,0.03
xrr_hand_offset_rot    = 0,0,45       ; degrees
```

Leer sent the prop offsets as `attach_position_offset = 0.05,0,0.03` and
`attach_angle_offset = 0,0,45`. `ensure_prop` reads `attach_angle_offset` in radians,
as vanilla does, and a round 45 reads as degrees, so they ship under the degree key.
If the injector sits wrong in-game, the radian reading is the first thing to try.

This is Leer's `tch_xrr_rescue_hud_anm*` content renamed into our namespace. His
second drop already fixed the duplicated 16:9 block from the first.

## 7. What does not change

- **Wire:** PEER_ANIM carries a different clip, item and sound string. No new
  `XrrMsgType`, no payload change, no proto bump.
- **Lua:** `xrr_wounded.script` is untouched, and nothing runs per frame.
- **Solo / vanilla:** every new path sits behind `s_hold_was_valid`, which cannot be
  set without an active session (or the `xrr_wounded_debug` gate).

## 8. Change list

| File | Change |
| --- | --- |
| `sync/xrr_wounded.cpp` | `begin_hold` / `end_hold`; post-arm validity (§3.2); `allow_script_anim` arm gate; medkit latch; clip, prop and sound strings on PEER_ANIM; `pick_gesture_clip` removed; predicate rename |
| `sync/xrr_wounded_view.{h,cpp}` (new) | first-person start/stop, zoom effector, local sound (§4) |
| `player/xrr_prop.h` (new), `player/xrr_avatar_prop.cpp` | prop attach as free functions shared by the avatar and the local actor (§5.2) |
| `core/xrr_engine_bridge.h` | `_locks_move` → `_locks_input`; `xrr_wounded_rescue_hud_fov` only with D6 |
| `Actor_Movement.cpp` | follow the rename |
| `ActorInput.cpp` | three one-line gates (§4.5) |
| `ActorCameras.cpp` | one bridge call, only with D6 |
| `xrRazom/gamedata/...` | assets per §1, `mod_system_xrr_rescue.ltx` per §6 |
| `xrr_rescue_animation.md` | note that the clip, the look lock and the distance-kept hold supersede §2, §4 and §4c in part |

## 9. In-game checks (host + 1 peer)

1. First person, standing and crouched, once with each medkit type: hands clip with
   the matching injector skin, sound, shake and zoom; the rescue lands; the camera
   eases back; a detector that was out returns.
2. The downed player's view: the avatar kneels with the injector in hand and the sound
   comes from it.
3. Release F at ~1 s: clip, sound and shake stop at once, the camera eases out, the
   detector returns, and the avatar leaves the kneel.
4. Downed player crawls out of reach mid-hold → break. Holding still → completes,
   even when the zoomed crosshair is off the body.
5. Press F while reloading, and while eating (FDDA): the hold arms when the hands
   free up, without re-pressing.
6. F1 third person: no first-person layer; look and keys locked; the own body kneels.
7. Rescuer downed mid-hold, and rescuer killed outright mid-hold: First Person Death
   still works.
8. Peer disconnects mid-hold: nothing stays locked, hidden or zoomed.
9. Esc, console and inventory work during a hold; F1, fire and weapon slots do not.
10. `xrr_rescue_medkit` off on the host: the peer's hands show the general injector
    and nothing is spent.
11. The injector sits in the hand both on the avatar and on the rescuer's own F1 body,
    with Leer's offsets. A guitar or other avatar prop still shows (the shared attach
    helper).

## 10. As built

- **Easing:** the zoom and the HUD FOV use smoothstep `t²(3−2t)` on a linear phase in
  both directions, not Leer's `t(2−t)`. The phase can turn around mid-ease, and
  `t(2−t)` run backwards ends the ease-out at full speed, a visible snap.
- **Effector state:** the zoom effector keeps its phase, distance and "alive" flag in
  module statics that its destructor clears, so `GetCamEffector`'s blind spot for
  queued effectors never matters. `xrr_wounded_view_forget` clears them on actor
  respawn, because a queued effector is leaked without its destructor
  ([render-physics-anim.md](../../engine/render-physics-anim.md#first-person-camera-and-hud)).
- **Distance slack:** `XRR_RESCUE_HOLD_SLACK = 0.5 m` on top of the 2.5 m pick range,
  measured feet to feet.
- **Mouse wheel:** gated too (`CActor::IR_OnMouseWheel`), since it zooms and switches
  slots outside the actor's key path.
- **Lifecycle:** `begin_hold` / `end_hold` plus `forget_hold` for actor respawn, which
  undoes nothing on the new actor. The F press also goes through `stop_rescue_gesture`
  instead of a bare clear.
- **Detector:** shown again only while the rescuer is alive, so a death mid-hold
  leaves the death flow alone.
