# Contradictions: package P, cluster 3 (rescue sources)

Doc-says / code-does pairs from the cluster-3 ledgers. Prefix PW. Detail in each source's ledger §5.

## xrr_wounded_rescue.md

- **PW1** save/load re-entry: doc "loading with low HP does NOT re-enter wounded"; code
  `s_entry_check_pending` re-enters at HP ≤ 0.10 on the first armed tick. Settled: code.
- **PW2** rescue payloads: doc REQUEST `target, medkit` / RESULT `target, granted`; code REQUEST
  `rescuer, target, medkit` / RESULT `target, rescuer, granted, medkit` (`sync/xrr_wounded.h`). Settled: code.
- **PW3** replication: doc host wounded-set + Phase-A ENTER join seed + GAME_NEWS; code
  `XRR_MSTATE_WOUNDED` on `PLAYER_STATE`, ENTER/EXIT are local news toasts. Settled: code.
- **PW4** progress ring: doc DDS texture-rect crop; code procedural fan ring (`draw_ring`). Settled: code.
- **PW5** Bar arena: guide Decisions + `quest_task_sync.md` "death is vanilla, no revive"; code has no
  arena exemption in `armed()`. **UNSETTLED** — ask the user.
- **PW6** thresholds (internal): "~20 %" vs code ENTER 0.10 / EXIT 0.20. Settled: code.
- **PW7** clip delivery (internal): §9 "bundled mod, no extraction" vs shipped `xrr_wounded.omf`. Settled: code.
- **PW8** `m_xrr_wounded` on avatars: doc and `Actor.h` comment say avatars carry it; code sets it on the
  local actor only. Settled: code (comment fix in §8a).

## xrr_rescue_animation.md

- **PW9** clip: doc `dinamit_0`/`dinamit_1` by stance, `s_gesture_clip`; code constant
  `xrr_leer_rescue_3rd`, no `dinamit` in the tree. Settled: code.
- **PW10** lock scope: doc "mouse-look stays live, crouch still toggles", `CanMove` only; code also gates
  keyboard press/hold, mouse move, wheel. Settled: code.
- **PW11** prop: doc the spent medkit section; code `xrr_rescue_injector`. Settled: code.
- **PW12** local body (internal): §3.3 "no local-side work" vs §4b. Settled: code.

## xrr_rescue_first_person.md

- **PW13** lock sites: doc four; code five (`IR_OnMouseWheel`). Settled: code (§10 agrees).
- **PW14** easing: doc `t(2−t)`; code smoothstep. Settled: code (§10 agrees).
- **PW15** zoom re-arm: doc `GetCamEffector(7789)`; code module statics. Settled: code (§10 agrees).
- **PW16** medkit latch: doc "latched when the hold arms"; code re-picks `cheapest_medkit()` per frame,
  only the HUD section is fixed at arm. Settled: code; cosmetic divergence noted in §8b.
- **PW17** detector restore: doc "if we hid it"; code also requires the rescuer alive. Settled: code.

## xrr_rescue_options.md

- PW18, PW19: not code contradictions (old function name, stale `CLAUDE.md` count); see the ledger.

## xrr_loot_gesture.md

- **PW20** receiver sketch: doc resets `m_bAnimTorsoPlayed` / use fields; code stops the torso overlay
  and the full-body deadline. Settled: code.
- **PW21** clip set (internal): `_action` listed but not resolved in §4.2; code resolves all five. Settled: code.
- **PW22** EXIT hook: doc `xrr_callbacks.on_actor_menu_mode`; code `xrr_loot_gesture.script` registers its
  own `ActorMenu_on_mode_changed`. Settled: code.

UNSETTLED in cluster 3: **PW5** (Bar arena exemption) only.
