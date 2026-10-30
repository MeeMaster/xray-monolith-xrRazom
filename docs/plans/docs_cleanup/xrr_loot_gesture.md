# Ledger: docs/plans/xrr_loot_gesture.md

Package P, cluster 3. Main target `docs/guides/player_sync.md` ("Gestures"); clip-end and frame-0 facts →
`docs/engine/render-physics-anim.md` (a new "Full-body gestures" paragraph under "Torso animation", or
its own short section). `PG` = `src/xrGame/xrRazom/player/xrr_phased_gesture.{h,cpp}`; `LG` =
`xrRazom/gamedata/scripts/xrr_loot_gesture.script`.

## 1. Verdict

**FOLD → `guides/player_sync.md` (Gestures) + `engine/render-physics-anim.md`.** Built and committed
(7023c3b45 phased kneel, proto 112 → 113; 36d70cc5e own body + empty hands; 9d0c6d5d0 crouched skip;
91f1f2b53 enter from an unshown mutant loot); header "implemented, tested in-game". The guide's Gestures
section names `0x40` and `XrrPhasedGesture` only. Open items 2–4 (clip speeds, knife prop, Loot
Stabilizer) are unbuilt and small → known gaps, no proposed doc.

## 2. Facts to fold

### Clips (player_sync, one line; engine doc for the root fix)
- `xrRazom/gamedata/meshes/actors/modded_stalker_animations/xrr_leer_search_anims.omf` holds
  `xrr_leer_search_in`, `_idle` (looped), `_action`, `_out`, `_action_out` (checked by byte grep). All
  full-skeleton, played at authored speed; a speed-up goes in the OMF motion def's `spd`, no code.
  **[missing]**.
- **Root fix:** Leer's export rotated `root_stalker` 180° and counter-rotated `bip01_pelvis`; the engine
  blends each bone's local rotation separately, so the avatar spun on every blend. The shipped OMF moves
  the turn into the pelvis keys (`root_stalker` identity, as in every vanilla clip); a re-export must keep
  the armature unrotated or be rebaked (`rebake_root.py`, outside the repo). **[missing-engine]** (the
  per-bone blend fact) + one player_sync line.

### Receiver (`PG`; player_sync)
- **Phases** `NONE / IN / IDLE / OUT`, one pending exit (`eExitOut` / `eExitAction`). `on_edge`: ENTER from
  NONE/OUT resolves `<base>_in/_idle/_out/_action/_action_out` with `ID_Cycle_Safe` (no `_idle` → skipped,
  logged), starts `IN`, or `IDLE` directly when `_in` is missing or the wire word has `mcCrouch`; ENTER in
  `IN` clears a pending exit; ignored in `IDLE`. CONFIRM/EXIT from `IDLE` start `OUT`; from `IN` set the
  pending exit (CONFIRM wins over EXIT). `IN` ending starts the pending exit or `IDLE`; `OUT` ending
  releases. **[missing]** (guide only says "`0x40` an edge of a phased set").
- **Crouched exit** (`start_out`): wire `mcCrouch` → CONFIRM plays `_action` (ends kneeling) then releases
  into the crouch; EXIT releases at once. Standing: CONFIRM → `_action_out`, EXIT → `_out`. **[missing]**.
- **Release rules** (`resolve`): visual changed (MotionIDs belong to the visual), `XRR_MSTATE_WOUNDED`
  (the kneel is taken ahead of the crawl seam and would hide it), movement on the **wire** word once armed
  (armed at the first still frame or at `IN` end; the avatar's own `mstate_real` is cleared by
  `g_cl_ValidateMState` against a wall), `OUT` ended. Also `CXrrPeerAvatar::apply_death` and any
  non-phased `PEER_ANIM` call `m_phased.reset()` (`play_use_anim`). **[missing]**.
- **On a phased edge, `play_use_anim`** routes to `m_phased.on_edge` ahead of the cancel branch (`0x08` on a
  phased set is EXIT), and when active stops the torso overlay and the deadline-driven full-body override.
  `CXrrPeerAvatar::xrr_full_body_motion` returns the phased motion when active. **[missing]**.
- **Wire:** `PEER_ANIM` flags — `0x40` ENTER, `0x40|0x80` CONFIRM, `0x40|0x08` EXIT (`PG`
  `xrr_phased_flags`); `motion` = base name; duration/sound/item unused. Reliable on every leg. A lost EXIT
  degrades to kneeling until the next move, death or gesture — never a lock. **[in-guide]** for `0x40`;
  `0x80` and the EXIT encoding **[missing]**.
- **Local body:** `XrrPlayers():SendPeerGesture(base, edge)` (`net/xrr_net_script.cpp`) sends
  (`xrr_player_send_phased`, `net/xrr_rpc_player_sync.cpp`) and applies the edge to
  `XrrPlayerSyncState::local_gesture` (`xrr_player_local_gesture_edge`, `player/xrr_player_sync.cpp`);
  `CActor::xrr_full_body_motion` reaches it through `xrr_local_full_body_motion`, fed
  `derive_player_mstate`; invalid for other actors, resets outside a session or when dead; a non-phased
  local gesture resets it. **[missing]**.
- **Hands while gesturing:** `CActor::m_xrr_gesture_playing` (set in `g_SetAnimation`, a full-body
  gesture or a running torso overlay) makes `xrr_torso_pitch_active()` false (no aim bend on spine and
  shoulders) and makes `CHudItem::renderable_Render` skip the owner's in-hand world model unless it is a
  strapped weapon (render-only; `SetWeaponHideState` would holster for real). **[missing]** (player_sync)
  — the render skip is also a **[missing-engine]** candidate for "Visuals and attachments".

### Sender (`LG`; player_sync)
- Corpse/stash: `GUI_on_show("UIInventory")` in `loot` mode → ENTER if the target is a box whose
  `position().y` is ≤ 0.6 m above the actor's feet (`MAX_KNEEL_BOX_HEIGHT`) or a dead `IsStalker`
  (a companion's inventory is loot mode too, so it never kneels); `ActorMenu_on_mode_changed(0, 4)` → EXIT.
  **[missing]**.
- Mutant: `monster_on_actor_use_callback` (past `bind_monster`'s knife gate, `who:id() == AC_ID`) →
  ENTER; `GUI_on_show("UIMutantLoot")` → ENTER again (a peer's UI opens after the host round-trip);
  wrap of `ui_mutant_loot.UIMutantLoot.Loot` sends ENTER first if the UI is not shown (Redone
  `auto_loot_all`), compares summed `self.loot` counts before/after (smaller → `looted`), and sends the
  terminal edge if `not self:IsShown()` after the call; `GUI_on_hide("UIMutantLoot")` outside `Loot`
  sends it on cancel. Terminal = CONFIRM if looted, else EXIT. **[missing]**.
- `active` gates only terminal edges; ENTER is deduplicated within one frame (`time_global()`), because a
  no-UI mutant use sends no terminal edge. Session gate `XrrIsHosted() or XrrIsConnected()`. **[missing]**.

### Engine facts (render-physics-anim.md, all **[missing-engine]**, grep-checked)
- **A stop-at-end clip signals its end once:** `CBlend::update_play` calls the legs callback
  (`legs_play_callback`, `ActorAnimation.cpp`), which invalidates `m_current_legs`; the next
  `g_SetAnimation` replays a still-held full-body motion from frame 0. A looped clip wraps without a
  callback and never reads as ended. So a clip family's handoff must run on the rendering machine, keyed
  to that signal, not to a sender's timing or a wall-clock timer.
- **A scripted gesture starts at frame 0:** `g_SetAnimation`'s legs carry-over starts a new legs clip at
  the walk phase (`pos = 0.5` on a move start) and writes `timeCurrent` only on the part-0 blend; xrRazom
  forces `pos = 0.f` when `xrr_full_body_motion()` is valid (`CActor::g_SetAnimation`, b90cace4c).

## 3. Decisions worth keeping

**[missing]** from the guide:
- **The sender sends only edges; the avatar owns every transition**, on the clip-end signal (no
  wall-clock timer — one frame late is a visible frame-0 pop). This is where a sequencer is right: a clip
  family's handoff on the rendering machine (contrast the rescue's single clip).
- **No watch on the after-loot input lock** (`g_bDisableAllInput`): vanilla starts it one update late and
  lam2 toggles it per action, so it would need grace/debounce constants; an edge at UI close gives the
  same picture.
- **No per-mod code:** edges come from vanilla callbacks and one `Loot` wrap, covering vanilla, FDDA and
  Redone.
- **Held item hidden by render only**, not holstered.
- **Settled, not bugs:** eating mid-loot is not possible; slight overlaps with another gesture are
  accepted; `xrr_leer_loot_creature` and the ledge-branch clips are out.
- The loot gesture replaced the old `dinamit_0` mutant-skinning gesture (gone from `xrr_callbacks.script`).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Clip speeds (`_action_out` ×1.3 candidate, `_out`, `_in`) | yes (authored speed) | "decided after the first in-game run" — not recorded | guide known gaps, or drop if the user is happy |
| Knife prop during mutant `_action_out` | yes (not built) | — | known gaps ("only if wanted") or drop |
| Momopate's Loot Stabilizer / Immersive Skinning wrap `UIMutantLoot.Loot`: does `self.loot` still shrink synchronously and is `IsShown()` final on return? | unverified (needs the mods' source under MO2) | — | guide known gaps (GAMMA) |
| Tall box with a floor-level origin still kneels | yes, by design | — | known gaps, one clause |
| Open item 1 (waist-high stash gate) | **closed**: built, `MAX_KNEEL_BOX_HEIGHT` | — | fact (§2) |

## 5. Contradictions (prefix PW)

- **PW20 receiver sketch.** Doc §5: on a phased edge set `m_bAnimTorsoPlayed = FALSE; m_xrr_use_end_ms =
  0; m_xrr_use_motion = MotionID()`. Code (`CXrrPeerAvatar::play_use_anim`): when active,
  `xrr_stop_torso_overlay()` and clears `m_xrr_full_body_end_ms` / `m_xrr_full_body_motion`. Settled: code
  (sketch only).
- **PW21 phase count.** Doc §1/§4.1: five clips, `_action` "only a crouched confirm"; §4.2 resolves
  `_in/_idle/_out/_action_out`. Code resolves all five, `_action` used only by the crouched CONFIRM.
  Internal; settled: code.
- **PW22 hook site.** Doc §2.1/§4.3: EXIT from `xrr_callbacks.on_actor_menu_mode`, "a new
  `xrr_loot_gesture.script`, or rows in `xrr_callbacks`". Code: `LG` registers its own
  `ActorMenu_on_mode_changed` handler. Settled: code.

## 6. In-game test status (verbatim-ish)

- Header: "Status: implemented, tested in-game." Commits after 7023c3b45 add the crouched skip and the
  unshown-mutant ENTER, which implies later runs.
- §6 gates: corpse/stash open-idle-close, walk-in arming, close-and-walk, next-stash kneel kept,
  companion (no kneel), high stash (no kneel), crouched close, crouched mutant confirm, Redone low corpse;
  vanilla mutant confirm/cancel/no-knife/empty/decayed/busy; Redone skin queue + `auto_loot_all`; downed
  while kneeling (crawl wins); weapon drawn (arms not bent, weapon hidden then back, slung stays); F1 own
  body; peer-originated mutant loot.
- Questions for the user:
  1. Which gates ran — specifically "downed while kneeling: the crawl wins" and Redone `auto_loot_all`?
  2. Are the authored clip speeds final, or is the `_action_out` ×1.3 speed-up still wanted?
  3. Knife prop during skinning: wanted, or drop the item?

## 7. Drop list

- §1 timing comparisons against GAMMA Redone / vanilla / FDDA 0.9b; §2 vanilla/FDDA/Redone walk-through
  tables with line numbers (`ui_inventory.script:3707`, `liz_fdda_redone_body_search.script:117-131`, …);
  §4.1 tables (kept as facts in §2); §4.2 "0x20 taken on the unmerged ledge branch", proto bump note;
  §5 code sketch; §6 test list (→ §6 questions); file name `xrr_leer_anims (3).omf`.

## 8. Code findings

(a) Wrong code comments: none found in `PG`, `LG`, the `play_use_anim` phased branch, `HudItem.cpp` or the
`ActorAnimation.cpp` frame-0 comment.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- This plan's §3 links `docs/designs/features/xrr_rescue_animation.md` §2 (deleted in this package; the
  plan itself is deleted too, so nothing to repoint unless another doc cites it — phase 3 grep).
- `docs/guides/player_sync.md` Gestures: flag list lacks `0x80` (CONFIRM) — fold, not stale.
