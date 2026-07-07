# Handoff prompt — peer NPC think-rate bug (crowdbg `think` vs `calc`)

Paste the block below into a fresh session. It is self-contained; it points at the
canonical write-up instead of re-deriving it.

---

## TASK

A new host+peer log has been captured with the `[xrr-crowdbg]` instrument that measures
the **actual** NPC think interval. Analyze it and localize the open bug: **the peer AI
think-rate bubble under-performs — NPC think rate is host-distance-dominated even when a
peer is standing right next to them.** Do NOT re-open settled questions (list below). Do
NOT propose a fix until the `think` vs `calc` numbers are read. Never invent gameplay
geometry to make a theory work — ask the user.

## READ FIRST (canonical context — don't re-derive)

- `docs/plans/multithreading/100_peer_bubble_starvation_diagnosis.md` — full journey.
  **§9.1 is the current state.** §6–§9 are prior (partly superseded) stages; §9's
  "bubble works" was FALSIFIED in §9.1.
- Memory: `.claude/memory/bug_peer_ai_dull_is_perception_not_scheduler.md`.
- CLAUDE.md — engine-injection rules, log locations, "user triggers builds".

## LOGS

- Host (crowdbg runs host-side): `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer (Sandbox, canonical): `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- Grep `[xrr-crowdbg]` in the HOST log. Also grep `[xrr-stats]` (`sched=` = sched_bubble_hits/10s).

## THE INSTRUMENT (`xrr_mirror_registry.cpp` `xrr_crow_set_rebuild`, toggle `XRR_CROW_DEBUG`)

Per NPC within 30 m of a peer, every ~2 s:
`[xrr-crowdbg] id=… peer_d=… host_d=… think=Xms(YHz) calc=Zms in_set=0/1 ucl=… <name>`

- `peer_d` / `host_d` — NPC distance to nearest peer proxy / to host camera.
- `think` — **MEASURED** ms between real `CCustomMonster::shedule_Update` calls
  (`m_xrr_dbg_think_ms`). The ground truth think rate.
- `calc` — what the `min(host,peer)` distance ladder PREDICTS
  (`shedule_Scale` + xrSheduler; `CCustomMonster` t_min=100 → range [100,625] ms = [10,1.6] Hz).
- `ucl` — `client_update_delta` (crow/UpdateCL cadence; ≈5 ms = per-frame, confirmed fine).
- `in_set` — membership in the host crow set.

## DECISIVE INTERPRETATION

Focus on NPCs with small `peer_d` (<25 m) while `host_d` is large:
- **`think ≫ calc`** (e.g. peer_d=20 → calc≈152 ms but think≈600 ms) → the peer bubble is
  **not reaching this NPC** — the bug. Then when the host TPs in (host_d shrinks), `think`
  should drop, confirming host-dominated. Localize among: `xrr_nearest_peer_dist_sq`
  (mirror_registry.cpp:587) worker-thread read; `sched_peer_views` freshness/visibility on
  the worker thread vs main; which NPCs `sched_bubble_hits` actually covers vs the watched set.
- **`think ≈ calc`** and it tracks `min(peer_d,host_d)` → the ladder really is symmetric;
  the earlier "co-located host raised think rate" must be a **non-`shedule_Update`** path —
  look there, and ask the user to re-confirm geometry.

## SETTLED — DO NOT RE-CHASE (each killed by hard evidence)

- Scheduler saturation — SchedulerLog: 0/20624 backlogged, Target floored 3 ms, ~95 % idle.
- Crow / UpdateCL / MT crow plumbing — crowdbg `ucl≈5 ms` = per-frame; git-verified unchanged.
- Bubble-not-applied-at-all — `sched_bubble_hits ≈ 120/s`.
- Network/broadcast latency — user: the AI actions themselves are late, not presentation.
- Vision-blind — NPCs detect the peer, just respond late.
- Perception/target-designation — engaged NPCs do track the peer.
- `monster_stuck_fix` async path race — monsters-only + not distance-gated (stalkers stutter too).

## KEY FACTS (verified in code)

- Think (vision `Exec_Visibility`, `memory().update`, GOAP) runs in `shedule_Update`
  (CustomMonster.cpp:377); aim smoothing per-frame in UpdateCL but tracks a think-rate
  memorized position. So "think rate" = `shedule_Update` frequency.
- `shedule_Scale` (CustomMonster.cpp ~347): `nearest_sq = min(host camera_sq, peer_sq)`;
  `peer_sq` from `xrr_nearest_peer_dist_sq` → symmetric by code.
- Scheduler dwUpdate = `dwMin + (dwMax-dwMin)·scale`, dwMin=100, dwMax=625 (t_min=100/t_max=250).
- Scheduler + peer-views: `refresh_sched_peer_views` then `xrr_crow_set_rebuild` run main-thread
  (xrr_net_manager.cpp:770); the batch scheduler (shedule_Scale) runs worker-thread (GameThread,
  device.cpp:484), joined at wait() (535).

## OPEN SIDE-ITEMS (low priority)

- Dog id=25455 last run: `in_set=1` but `frames_since_ucl≈9000` — a crowed mutant never
  getting UpdateCL. Separate oddity.
- `monster_stuck_fix 1` A/B for inconsistent monster path "small steps".

## CONSTRAINTS

- User triggers builds; never run build.ps1. Instrument edits are uncommitted and require a
  build before the next log will contain the new fields.
- Don't commit before in-game test. No gameplay-geometry assumptions — ask.

---

*(If no new log exists yet: the instrument is staged but unbuilt. Ask the user to build,
then run — peer walks <25 m among an NPC squad with host far, ~20 s, then TP host to the
peer — and capture host+peer logs.)*
