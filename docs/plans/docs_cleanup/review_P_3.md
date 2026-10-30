# Review P, part 3: player_sync.md, Wounded and rescue to Log lines

Phase-4 independent review. Scope: "Wounded and rescue" (all subsections), "Decisions that stand",
"Known gaps", "Where the code lives", "Log lines". Continues R1–R7 in `review_P.md`.

**R40 — error (minor).** Wounded and rescue → Entry, first paragraph.
- Doc: "the cause byte (`XRR_WCAUSE_LETHAL_CLAMP` or `XRR_WCAUSE_THRESHOLD`) is news and log flavour
  only."
- Code: nothing on the news path reads it. `news_remote_enter` (`sync/xrr_wounded.cpp`) does
  `(void)cause` and passes only the nick to `xrr_wounded.on_peer_wounded(nick)`; the local
  `on_wounded_enter(cause)` (`xrr_wounded.script`) ignores its argument. Only the `ENTER cause=…` log
  line uses it. (The `xrr_wounded.h` enum comment says the same wrong thing.)
- Fix: "… the cause byte (`XRR_WCAUSE_LETHAL_CLAMP` or `XRR_WCAUSE_THRESHOLD`) only reaches the log."

**R41 — error (minor).** Wounded and rescue → Rescue, second paragraph.
- Doc: "completion is `end_hold` (the remote copy runs out its own deadline, equal to the hold)".
- Code: `begin_hold` sends `PEER_ANIM` with duration `XRR_RESCUE_HOLD_MS / 1000` (3.0 s), but the
  receiver pads the full-body deadline: `m_xrr_full_body_end_ms = now + duration*1000 + 200u`
  (`player/xrr_peer_avatar.cpp`, the `PEER_ANIM` apply path). The remote kneel ends ~200 ms after the
  rescuer's hold.
- Fix: "(the remote copy runs out its own deadline, the hold plus the receiver's 200 ms pad)". The
  same pad applies to "cut at the 3 s hold" in What the rescuer sees and to the "5.77 s kneel clip is
  cut at the 3 s hold" decision; fix all three or none reads "exactly".

**R42 — style.** Wounded and rescue → What the rescuer sees, first paragraph, last sentence.
- Doc: "The wire is unchanged: `PEER_ANIM` carries a different clip, sound and item."
- Narrates a change against an earlier version ("unchanged", "a different clip"); the reader has no
  baseline.
- Fix: "No message of its own: it is an ordinary `PEER_ANIM` with clip, sound and item."

**R43 — loss.** Known gaps → Code (and Decisions → Wounded and rescue, "Accepted cosmetic gaps").
- Doc: Known gaps → Code carries several rows from `closeout_P.md` (e) (two weapon-activation
  channels; and under Behaviour the disguise penalty, `fighting_with_actor_npcs`, blob flush, progress
  stall, `stashes_found`), but none of the three wounded rows.
- Code / source: `closeout_P.md` (e) and the wounded / first-person ledgers §8b list, all confirmed in
  `sync/xrr_wounded.cpp`: (1) `xrr_wounded_handle_msg` forwards `RESCUE_REQUEST` / `RESCUE_RESULT`
  to the netid in the payload, and the owner answers the payload's `rescuer`, not the sending
  connection (low); (2) `volatile bool s_hold_was_valid` (comment blames LTCG) was never root-caused,
  so `volatile` and a forced clean rebuild were applied together (medium: do not drop it without a
  clean-build test); (3) `begin_hold` picks the first-person skin (`rescue_hud_section(medkit)`) at
  arm, but completion sends that frame's `cheapest_medkit()`, so the skin and the spent medkit can
  differ when the inventory changes mid-hold (cosmetic). None is in `plans/code_issues_to_revalidate.md`
  yet; only (2) has a home (memory `project-rescue-first-person-leer`). The loss is the inconsistency:
  five other (e) rows reached the guide, these three reached no doc.
- Fix: if (e) is applied to `code_issues_to_revalidate.md`, no guide change is needed for (1) and (2).
  Otherwise add under Code: "- `RESCUE_REQUEST` / `RESCUE_RESULT` are routed by the payload's netids,
  not the sending connection; a forged request can only revive a downed player." and "- `s_hold_was_valid`
  is `volatile` against a Release-AVX fold that was never root-caused; keep it until a clean build without
  it is tested." Add (3) to "Accepted cosmetic gaps": "the first-person skin is fixed at arm, the medkit
  spent is picked at completion, so they can differ if the inventory changes mid-hold."

**R44 — style (minor omission).** Log lines, the `[xrRazom][wounded]` bullet.
- Doc: lists `ENTER`, `EXIT`, `RESCUE_REQUEST`, `REVIVE`, `RESCUE_RESULT`, `peer … is DOWN|UP`. The
  Rescue section says the rescuer "logs if none is left".
- Code: also `local actor recreated — state re-derived from the loaded HP`
  (`xrr_wounded_on_local_actor_spawn`), `debug gate ON|OFF` (`xrr_wounded_debug_cmd`),
  `![xrRazom][wounded] unknown WOUNDED_STATE sub …` (`xrr_wounded_handle_msg`), and
  `![xrRazom][wounded] on_rescue_granted: no medkit left to consume (…)` (`xrr_wounded.script`). The
  UP line carries `(reason=…)`.
- Fix: append "`peer … is UP (reason=…)`; `local actor recreated — …`: the actor respawn forgot the
  state; `on_rescue_granted: no medkit left to consume` (rescuer): a grant with nothing to spend."

**R45 — style.** Where the code lives, the `sync/xrr_wounded_view.*` row.
- Doc: names `player/xrr_prop.h` for hand props (and What the rescuer sees cites the same header).
- Code: the header only declares `xrr_attach_prop` / `xrr_detach_prop`; the body is
  `player/xrr_avatar_prop.cpp`.
- Fix: "`player/xrr_prop.h` + `xrr_avatar_prop.cpp`" in the table row.

**R46 — cut.** Decisions that stand → Wounded and rescue, two bullets restating mechanism.
- "**The bleed-out cap is in real seconds:** … Torch, night vision and crouch stay usable while
  wounded." The second sentence repeats The downed player, first bullet ("movement, mouse-look, torch,
  night vision and crouch stay live"; matches `BLOCKED` in `xrr_wounded.script`) and gives no reason
  (the wounded ledger §3 has one for crouch: the crawl override hides it).
- "**"Disable rescue" means no wounded state at all;** … With the medkit rule off nothing is spent or
  applied, even if the rescuer carries one." The second sentence repeats The session rules,
  `xrr_rescue_medkit` off bullet (matches `xrr_wounded_frame`'s `""` path).
- Fix: drop both trailing sentences; if "do not block torch/NV/crouch" must stay a decision, make it
  "**Torch, night vision and crouch are deliberately not blocked while wounded;** crouch shows nothing,
  since the crawl overrides the pose." as its own bullet.

**R47 — error (contradiction).** Decisions → Wounded and rescue "Rescue rules" vs Known gaps →
Behaviour "Wounded polish is not built".
- Doc: the decision lists "vanilla NPC targeting of a downed player"; the gap lists "NPC
  deprioritization" as unbuilt polish.
- Code: no targeting change for a downed player (nothing in `sync/xrr_wounded.cpp` or the AI paths
  reads `XRR_MSTATE_WOUNDED` / `s_wounded_netids` for enemy choice), consistent with the decision. A
  standing "keep vanilla" decision makes deprioritization a non-gap; both were copied from the design.
- Fix: drop "NPC deprioritization" from the polish line (the decision wins), unless the user would
  rather drop the decision.

**R48 — style.** Decisions that stand → Avatar, "The "proxy" vocabulary stays".
- Doc: "… which fail silently at runtime if a call site is missed. Only `resolve_proxy_weapon` →
  `resolve_avatar_weapon` was renamed."
- A changelog clause inside a decision; the decision and its reason stand without it
  (`resolve_avatar_weapon` exists in `player/xrr_player_sync.cpp`, so nothing points at the old name).
- Fix: drop the last sentence.

Checked and matching the code (no finding): the constants table (every value); `armed()`;
`enter_wounded` order and the `s_weapons_blocked` guard; the save-load entry check; the exit reasons
and the recreated-actor path; `pick_rescue_target`, the 400 ms grace, `hold_target_in_reach` (3.0 m);
the input lock sites (`CanMove`, `IR_OnKeyboardPress/Hold`, `IR_OnMouseMove/Wheel`, release open);
`owner_handle_rescue_request` (`AlreadyDie`, revive, `ClearWounds`, radiation cap, effects);
`rescuer_handle_result` + `on_rescue_granted` fallback; the four `WOUNDED_STATE` payloads and the
host relay; the first-person layer (effector ids, zoom easing/distance/pitch, HUD sections, `hud_fov`
0.5, detector hide/restore); the HUD models' single motion ref (byte grep of the three OGFs); session
rule bits 13/14, defaults, resolver and cache; the Decisions' `last_alive` / 0.01 floor / `xrr_net_sim`
claims; the Known gaps' weapon-channel, flag, flush and progress claims; all other Log lines strings;
all section links resolve; the Where-the-code-lives files exist (`xrr_loot_gesture.script`,
`mirror/xrr_device_torso.*`, `player/xrr_phased_gesture.*`); the news / hint string ids exist in
`eng/ui_xrrazom.xml`; no code references `xrr_leer_loot_creature`; three injector skins (general, army,
scientific) under `textures/item/heart_of_chernobyl/medkit/`.
