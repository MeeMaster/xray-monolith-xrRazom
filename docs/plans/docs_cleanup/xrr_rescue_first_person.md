# Ledger: docs/designs/features/xrr_rescue_first_person.md

Package P, cluster 3. Main target `docs/guides/player_sync.md` ("Wounded and rescue"); clip / camera
facts → `docs/engine/render-physics-anim.md` ("First-person camera and HUD", plus "Visuals and
attachments" for the prop). `W` = `src/xrGame/xrRazom/sync/xrr_wounded.cpp`; `V` =
`sync/xrr_wounded_view.cpp`; `LTX` = `xrRazom/gamedata/configs/mod_system_xrr_rescue.ltx`.

## 1. Verdict

**FOLD → `guides/player_sync.md` + `engine/render-physics-anim.md`.** Built and committed
(cc88cc3dd "feat(rescue): leer's first-person and kneeling rescue animations"); the user reported it
working host + peer 2026-10-30 (memory note). Every §8 change-list item is in the tree (checked below).
§10 "As built" is the authority where it differs from §3–§6. The only open item is **D4** (HoC asset
rights), a release blocker, not a code item → guide known gaps (and memory).

## 2. Facts to fold

### Hold lifecycle (player_sync)
- **One owner, three writers.** `s_hold_was_valid` (`W`) is written only by `begin_hold`, `end_hold` and
  `forget_hold`; `stop_rescue_gesture` = `PEER_ANIM` cancel + `end_hold`; completion = `end_hold` (the
  remote copy runs out its own deadline, which equals the hold); actor respawn = `forget_hold` (undoes
  nothing on the new actor). The F press also goes through `stop_rescue_gesture`. **[missing]**.
- **Validity after arming (D1):** once armed the target is the latched netid, kept while its avatar
  exists (`dummies().client_id` → `net_Find`), is alive, is still in `s_wounded_netids`, and is within
  `XRR_RESCUE_DIST + XRR_RESCUE_HOLD_SLACK` = 3.0 m feet-to-feet (`hold_target_in_reach`). **[in-guide]**
  ("kept by distance … not by the crosshair"); the 0.5 m slack and why (feet distance runs longer than the
  eye-to-body pick) are **[missing]**.
- **Arming waits for free hands:** in first person, `xrr_wounded_view_can_start()` =
  `g_player_hud->allow_script_anim()`; a busy hand (reload, switch, another script anim such as FDDA
  eating) delays the arm with F still held (`xrr_wounded_frame`). **[missing]**.
- **First person only when `active_cam() == eacFirstEye`** at arm; in F1 the own-body kneel is the
  presentation; the input lock applies either way. **[missing]**.
- **Input lock (D3):** `xrr_wounded_rescue_locks_input(actor)` = `actor == g_actor && s_hold_was_valid`,
  read at five sites: `CActor::CanMove` (`Actor_Movement.cpp`), `CActor::IR_OnKeyboardPress`,
  `IR_OnKeyboardHold` (keyboard look, zoom keys), `IR_OnMouseMove`, `IR_OnMouseWheel` (zoom and slot
  switch outside the key path) (`ActorInput.cpp`). Release stays open, so no key sticks; UI keys,
  Esc/console/pause stay live, as in a dialogue. **[in-guide]** ("movement, look and the actor's keys
  are locked beside `IsTalking()`"); the site list incl. the wheel is **[missing]**. The "Lua key
  callbacks run before Esc" fact is **[in-engine-doc]**.
- **Medkit → HUD section** (`W` `XRR_RESCUE_MEDKITS`, `rescue_hud_section`): `medkit` →
  `xrr_rescue_hud`, `medkit_army` → `xrr_rescue_hud_army`, `medkit_scientic` →
  `xrr_rescue_hud_scientific`, `""` (rule off) → `xrr_rescue_hud`. Chosen at arm. **[in-guide]** ("the skin
  of the medkit being spent"); table **[missing]**.
- **Third person** (`W` `begin_hold`): `xrr_player_send_anim_item(mgr, "xrr_leer_rescue_3rd", 3.0,
  "xrr_rescue\\xrr_rescue", "xrr_rescue_injector")` at arm — the remote avatar plays the full-body kneel
  with the injector prop and plays the sound positionally (`OnPlaySound` from `handle_peer_anim`); the
  rescuer's own body gets the clip from `xrr_wounded_full_body_clip` and the prop from
  `xrr_attach_prop(g_actor, …)`. **[in-guide]** for the gesture (but placed in step 5 after the grant:
  **[guide wrong: "5. Rescuer: … The kneeling gesture … rides PEER_ANIM" reads as after the grant; it
  starts when the hold arms and is cancelled on any break]**). Own-body prop **[missing]**.
- **No wire change:** `PEER_ANIM` carries a different clip/sound/item; no slot, no payload change.
  **[missing]** (one clause).

### First-person layer (`V`; player_sync for what, engine doc for the traps)
- `xrr_wounded_view_start(hud_section, pick_range)` order: hide the detector if shown
  (`CCustomDevice::ForceHide`, remembered); `g_player_hud->script_anim_play(1, hud_section, "anm_rescue",
  false, 1.f)` (left hand); read the section's `hud_fov`; play `ref_sound` `xrr_rescue\xrr_rescue` 2D;
  add `CAnimatorCamEffector` type 7788 with `camera_effects\xrr_leer_rescue_cam.anm` (non-cyclic); add the
  zoom effector `CXrrRescueZoom` type 7789 (after the shake, so the zoom runs first — relative effectors
  are push-fronted), unless one is still alive. **[in-guide]** as a summary ("hands clip, camera shake,
  zoom toward the body, sound, HUD FOV"); the order and types are **[missing]** (player_sync, short).
- `xrr_wounded_view_stop`: stop the script anim and the sound, remove effector 7788, then
  `ShowDevice(true)` only if we hid it **and** the rescuer is alive (a death mid-hold leaves the death
  flow alone); must run after the clip stops (`allow_activation` refuses the device during a script
  anim). The zoom eases out by itself. **[missing]**.
- **Zoom effector:** phase 0→1 over 1.0 s while a hold runs, 1→0 over 0.5 s after, eased with smoothstep
  `t²(3−2t)` (symmetric, so a reversal mid-ease has no snap); moves the camera along its view by
  `clamp(pick_range − 0.6, 0, 3)` and pitches it up 25° about the right axis, relative to the current
  camera (composes with bobbing, hits and the `.anm`); returns FALSE at phase 0 so the manager deletes
  it. **[missing]** (player_sync, one paragraph).
- **Effector state lives in module statics** (`s_zoom_alive`, `s_zoom_dist`, `s_phase`, cleared by the
  destructor) instead of a `GetCamEffector(7789)` lookup, because the lookup misses an effector still in
  the deferred list; `xrr_wounded_view_forget` clears them on actor respawn because a queued effector is
  leaked without its destructor. The two engine traps are **[in-engine-doc: First-person camera and
  HUD]**; the "share state through statics, never look up" rule is **[missing-engine]** (one sentence
  under the effector trap list).
- **HUD FOV (D6):** `xrr_wounded_rescue_hud_fov` is called last in `CActor::cam_Update`'s HUD-FOV block
  (`ActorCameras.cpp`) and blends the live `psHUD_FOV` toward the section's `hud_fov` (`LTX` 0.5) by the
  same eased phase; the user's `hud_fov` is never written. **[in-engine-doc]** (the xrRazom line under
  "the live HUD FOV is rebuilt every frame"); **[in-guide]** ("blends the HUD FOV").
- **Hand clip motion files and the fatal ref:** the three HUD models
  (`meshes/dynamics/hoc_medical/hoc_medkit{,_army,_cientific}/…_hud.ogf`) list only
  `dynamics\hoc_medical\hoc_medkit\xrr_hoc_medkit_hud` in their motion refs (checked by byte grep; the
  dangling HoC `hoc_medkit_hud` ref was removed). The engine rule (a missing `OGF_S_MOTION_REFS2` motion
  file is fatal at `script_anim_play`) is **[in-engine-doc]**; the shipped-model fact is **[missing]**
  (player_sync, one line, with "a re-export must reference `xrr_hoc_medkit_hud` alone").

### Assets and config (player_sync, short table or one paragraph)
- `xrRazom/gamedata/`: `meshes/anomaly_weapons/hud_hands_animation/xrr_hoc_medkit_hud_hand.omf` (hands
  clip `xrr_leer_rescue`), `meshes/dynamics/hoc_medical/hoc_medkit/xrr_hoc_medkit_hud.omf`
  (`xrr_leer_rescue_itm`), the three HUD OGFs, the world model `hoc_medkit.ogf` (third-person prop),
  `textures/item/heart_of_chernobyl/medkit/*` (three skins), `sounds/xrr_rescue/xrr_rescue.ogg`,
  `anims/camera_effects/xrr_leer_rescue_cam.anm`,
  `meshes/actors/modded_stalker_animations/xrr_leer_rescue_anims.omf` (`xrr_leer_rescue_3rd`, 173 frames
  = 5.77 s, cut at the 3 s hold). All present (checked). **[missing]**.
- `LTX`: `[xrr_rescue_hud]` (`attach_place_idx 1`, `lh_lead_gun`, `item_visual`, `anm_rescue =
  xrr_leer_rescue,xrr_leer_rescue_itm`, `hud_fov 0.5`), `[xrr_rescue_hud_army]` /
  `[xrr_rescue_hud_scientific]` inheriting with their `item_visual`, `[xrr_rescue_injector]` (`visual`
  world model, `bip01_r_hand`, `xrr_hand_offset_pos 0.05,0,0.03`, `xrr_hand_offset_rot 0,0,45` degrees).
  **[missing]**.
- **Prop helper:** `xrr_attach_prop` / `xrr_detach_prop` (`player/xrr_prop.h`,
  `player/xrr_avatar_prop.cpp`) take any `CGameObject`; one `script_attachment` slot
  (`xrr_mirror_prop`) per body; offsets from `xrr_hand_offset_pos/rot` (degrees) or
  `attach_position/angle_offset` (radians, converted); `CXrrPeerAvatar::ensure_prop` is now a wrapper. A
  script attachment draws from its owner's `renderable_Render`, so in first person the rescuer's prop
  shows only in the body's shadow. **[missing]** in player_sync; the draw rule is **[missing-engine]**
  ("Visuals and attachments": script attachments render with the owner, `CGameObject::RenderAttachments`).

## 3. Decisions worth keeping

**[missing]** from the guide unless noted:
- **Leer's script was not ported** — it was a second owner of "a hold is running" (own key detect, own
  timer), wrote `m_FPCam` (First Person Death's camera) through `set_cam_custom_position_direction`,
  blocked every bind in Lua (which also eats Esc/console/pause), wrote the user's `hud_fov` through the
  console, and read the *local* `xrr_rescue_medkit` instead of the host's. Each has a C++ replacement
  above. (The engine facts behind them are **[in-engine-doc]**.)
- **D1** hold kept by latched target + distance: the zoom moves the HUD pick off the body, so a
  pick-kept hold broke and re-armed in a loop. **[in-guide]** (fact), why **[missing]**.
- **D3** lock = the talking gate, not Leer's "everything but F". Rejected `CActorInputHandler`: a single
  slot the Controller owns, and `set_input_external_handler` zeroes `mstate_wishful`, which would stand a
  crouched rescuer up.
- **D5** the 5.77 s third-person clip is cut at the 3 s hold (playing it out would leave the avatar
  kneeling ~2.8 s after the rescuer can walk, so it slides). A 3 s re-cut from Leer is still the better
  fix.
- **D6** HUD FOV 0.5 through a `cam_Update` seam, never the console.
- **Accepted cosmetic gaps:** with `xrr_rescue_medkit` off the hands still show an injection (general
  skin) though nothing is spent; one world model, so every medkit shows the general skin in third
  person; a broken hold's remote sound plays out (`PEER_ANIM`'s cancel has no sound stop — checked:
  the `0x08` branch of `play_use_anim` stops prop, overlay and full-body only).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| **D4** confirm with Leer that the HoC models and three texture sets may be redistributed, and the credit | n/a (licence) | — | guide known gaps + memory; blocks shipping |
| 25° pitch sign "not derived; check against his clip in-game" | — | not recorded | §6 question |
| Injector offset angle: degrees under `xrr_hand_offset_rot`; "if it sits wrong, try the radian reading" | — | not recorded | §6 question; else drop |
| §9 checks 1–11 | — | memory: "working great" (user, 2026-10-30); which checks ran is not recorded | §6 question |
| "No GAMMA mod ships any `hoc_medical` path" | not checkable from the repo (needs the MO2 `mods\` tree) | — | drop, or one known-gaps clause if the user wants it kept |
| D2 (clip-to-hold fit) | closed (91-frame re-cut, speed 1) | — | drop |

## 5. Contradictions (prefix PW)

- **PW13 lock site count.** Doc §4.5: four sites (`CanMove`, keyboard press, hold, mouse move). Code:
  five, `IR_OnMouseWheel` too (`ActorInput.cpp`). Doc §10 already says so. Settled: code.
- **PW14 easing.** Doc §4.3: Leer's `t(2−t)`. Code `V` `smooth`: `t²(3−2t)`. Doc §10 says so. Settled: code.
- **PW15 zoom lookup.** Doc §4.3: re-arm finds the live zoom with `Cameras().GetCamEffector(7789)`. Code:
  module statics, no lookup (`s_zoom_alive`). Doc §10 says so. Settled: code.
- **PW16 medkit latch.** Doc §4.2: "The medkit is latched when the hold arms, beside `s_gesture_clip`."
  Code: only the HUD section is chosen at arm; `xrr_wounded_frame` re-picks `cheapest_medkit()` every
  frame and sends that one at completion, and `s_gesture_clip` does not exist. If the inventory changes
  mid-hold, the injector skin and the spent medkit can differ. Settled: code; cosmetic (see §8b).
- **PW17 detector restore.** Doc §4.1: `ShowDevice(true)` "if we hid it". Code: also only while the
  rescuer is alive. Doc §10 says so. Settled: code.

## 6. In-game test status (verbatim-ish)

- Header: "implemented — decisions taken 2026-10-29, tested working host + peer 2026-10-30. Before
  shipping, D4 (the HoC asset rights) still needs an answer."
- Memory: first host test crashed on the dangling HoC motion ref (fixed in the OGFs); second test re-armed
  every frame (Release-AVX LTCG folded `s_hold_was_valid`; `volatile` + clean rebuild); then "working
  great" (user, 2026-10-30).
- Questions for the user:
  1. Which of the §9 checks were run? In particular: (7) rescuer downed / killed outright mid-hold —
     First Person Death still works; (8) peer disconnects mid-hold — nothing stays locked, hidden or
     zoomed; (10) `xrr_rescue_medkit` off on the host — general injector, nothing spent; (5) F pressed
     while reloading / eating arms when the hands free up.
  2. Does the 25° tilt go the right way (camera looks down at the body), and does the injector sit right
     in the avatar's hand with the degree reading?
  3. D4: has Leer answered on the HoC asset rights and credit?

## 7. Drop list

- §0 decisions table as a table (kept as decisions in §3), Leer's zip names and dates.
- §1 "fate" column, §2.x line anchors (`Actor.cpp:971`, `HUDManager.cpp:148`, `Level_input.cpp:188`,
  `ActorCameras.cpp:487`), §3.1 code sketch and "four writers today", §4.5 site table with line
  numbers, §5.1 bone-rotation analysis and the commit-hash note on `xrr_leer_search_in`, §6 config sketch
  (the shipped `LTX` differs: `hud_fov` is live), §7–§8 change list, §9 check list (→ §6 questions).
- Predicate's old name `xrr_wounded_rescue_locks_move`.

## 8. Code findings

(a) Wrong code comments: none found in `V`, `sync/xrr_wounded_view.h`, `player/xrr_prop.h`,
`player/xrr_avatar_prop.cpp` or `LTX`. (`LTX` header "picked in xrr_wounded.cpp" is a code path, allowed.)

(b) Suspected defects:
- **HUD skin vs spent medkit can diverge** (PW16): `W` `xrr_wounded_frame` picks the HUD section at
  `begin_hold` but sends the per-frame `cheapest_medkit()` at completion. Cosmetic only; sure (read).
- **`volatile s_hold_was_valid`** — see the wounded ledger §8b (shared finding, listed once there).

## 9. Stale claims in other docs

- Memory `project-rescue-first-person-leer.md`: "not built, not run, uncommitted" in its description —
  stale (cc88cc3dd, user-verified); rewrite in `memory_P_rescue_notes.md`.
- `docs/guides/player_sync.md` "Wounded and rescue" links this doc — repoint at phase 3.
- This doc's header links `xrr_rescue_animation.md` (folded in the same package).
