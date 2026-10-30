# Memory notes: package P, cluster 3 (rescue, gestures)

Package P, cluster 3. Memory dir:
`C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`. Proposed rewrites
only; phase 3 applies them.

## project-rescue-first-person-leer.md

**Facts the guide should hold (checked against the tree):**
- `sync/xrr_wounded_view.*` holds the first-person layer; `begin_hold` / `end_hold` / `forget_hold` in
  `sync/xrr_wounded.cpp` — yes. → `xrr_rescue_first_person.md` ledger §2.
- Gates in `ActorInput.cpp` (press, hold, mouse move, wheel), `CActor::CanMove`, `cam_Update` — yes, five
  `xrr_wounded_rescue_locks_input` sites + the HUD-FOV call.
- D1 / D3 / D5 / D6 as described — yes (ledger §3).
- The HUD OGFs reference only `xrr_hoc_medkit_hud` (dangling HoC ref removed) — yes, byte-grep of the three
  `*_hud.ogf`.
- Prop offsets ship as degrees under `xrr_hand_offset_rot` — yes (`mod_system_xrr_rescue.ltx`); the own F1
  body holds the prop through `player/xrr_prop.h` — yes.

**Stale in the note:** description "not built, not run, uncommitted"; body "implemented, uncommitted …
real build and in-game run still owed". Tree: committed cc88cc3dd; the note's own body records the user's
"working great" (2026-10-30). The memory index line already says committed.

**Open items that stay in memory:**
- D4: Leer's confirmation that the Heart of Chernobyl models and textures may be redistributed, and the
  credit. Blocks shipping. (Also a guide known-gaps line.)
- Whether `volatile` or the forced clean rebuild fixed the LTCG fold of `s_hold_was_valid` (unknown;
  also listed for `code_issues_to_revalidate.md`).
- Unconfirmed in-game: the 25° tilt direction and the degree reading of the prop angle (§6 question;
  delete the line once answered).

**Proposed note text:**

```markdown
---
name: project-rescue-first-person-leer
description: "Leer's rescue clips (FP hands + 3rd-person kneel): committed cc88cc3dd, user-verified 2026-10-30; open: D4 HoC asset rights before shipping"
---

Mechanism: `docs/guides/player_sync.md` "Wounded and rescue" (first-person layer, hold lifecycle, assets).

Open:
- D4: confirm with Leer that the Heart of Chernobyl injector models and three texture sets may be
  redistributed, and who to credit. Blocks shipping, not testing.
- `volatile bool s_hold_was_valid` (`sync/xrr_wounded.cpp`): the Release-AVX LTCG build folded its reads
  to false; fixed by `volatile` + a forced full rebuild together, so which one fixed it is unknown. Do
  not drop `volatile` without a clean-build test.
- Not confirmed in-game: the 25° zoom tilt's sign, and the injector's angle read as degrees
  (`xrr_hand_offset_rot 0,0,45`; try radians if it sits wrong).

**How to apply:** a re-export of Leer's HUD models must reference `xrr_hoc_medkit_hud` alone; a missing
motion ref is fatal at model load.
```

## project-outfit-change-gesture.md

**Facts the guide should hold (checked):**
- `xrr_leer_outfit` clip in `modded_stalker_animations/xrr_leer_outfit_anims.omf` — present.
- Sender: `xrr_player_sync_poll_equipped` (`player/xrr_player_sync.cpp`) on `outfit_changed && !resync`,
  alive, not seated, clip valid → `xrr_player_send_anim_torso_item` (`PEER_ANIM` flag `0x10`, duration
  from the clip). The note says `!equipped_force_send`; the code's gate is `!resync` — wording drift,
  same intent (a restore/resync is no dress).
- Local body: `CCustomOutfit::OnMoveToSlot` / `OnMoveToRuck` → `xrr_on_outfit_worn_changed`, solo too;
  skipped while a join restore is pending (`pending_restore().has_pending()`), while seated or dead; it
  resets the local phased gesture and plays `CActor::xrr_play_torso_overlay(m, true, duration)`.
- Overlay in `CActor` (`xrr_play_torso_overlay` / `xrr_stop_torso_overlay`, deadline checked in
  `g_SetAnimation`, stopped in `Actor_Network.cpp` on visual change); `m_xrr_gesture_playing` also covers a
  running overlay (held item hidden, aim bend off).
- **None of this is in `player_sync.md`** (grep for "outfit" finds only gear reconcile and the no-body-rig
  decision); the Gestures flag list has `0x10` but no outfit gesture. **[missing]** — one paragraph under
  Gestures. Not one of this cluster's sources, so the writer should treat it as a memory-sourced fact.

**Open items that stay in memory:** join-restore masking not exercised; re-check eat/use/guitar avatar
overlays after `m_xrr_gesture_playing` widened; watch for a spurious dress on a fresh peer's first join and
the first poll after a level change; declined: gear hooks waking the 4 Hz poll.

**Proposed note text:**

```markdown
---
name: project-outfit-change-gesture
description: Outfit-change gesture (Leer's clip as a torso-only overlay) committed 247dd6de9, verified; open: join-restore masking, eat/use overlay re-check, first-join spurious dress
---

Mechanism: `docs/guides/player_sync.md` "Gestures" (outfit change). Tooling:
[[reference-omf-animation-tooling]] (`rebake_root.py` also flips a keyed `bip01` translation; Leer's
source kept as `xrr_leer_outfit_src.omf` in `D:\Playground\prison\xRazom-anims\`).

Open:
- Peer-join restore masking not exercised (`pending_restore().has_pending()` should mask the re-wear).
- Re-check eat/use/guitar avatar overlays: `m_xrr_gesture_playing` now also covers a torso overlay
  (held item hidden, aim bend off) and their deadline moved.
- Watch for a spurious dress on a fresh peer's first join (no restore) and on the first poll after a
  level change if the outfit slot fills after the baseline seeds.
- Declined for now: gear hooks waking the 4 Hz equipment poll on the next frame.
```
