# Wave 5 kickoff prompt (paste into a fresh session)

Work in the repo `D:\Playground\prison\xray-monolith-xrRazom` (check the current branch — do not assume). Read CLAUDE.md first and follow its rules strictly — especially: NEVER run build.ps1 or MSBuild yourself (I build manually; this wave touches C++, so I deploy with `.\build.ps1`), do NOT commit anything (I commit only after in-game testing; if asked to commit, prepare a .ps1 + message file for me to run — NEVER run git write operations from your sandbox), and edit Lua ONLY under `xrRazom\gamedata\scripts` — never `xrRazom\deps\` (reference-only) and never `D:\Games\...\gamedata` directly.

Environment: Windows 11, PowerShell — use Windows-appropriate tools (Read/Edit/Grep/Glob), no Unix-only assumptions, no interactive commands.

USAGE DISCIPLINE — be careful and economical:

* The sandbox shell's mounted view of this repo is UNRELIABLE for anything stateful: .git metadata is served stale/truncated, freshly edited files can read back truncated over the mount (phantom EOF — the on-disk files are fine; verify with native Read), and full-tree walks time out. Use the native Read/Grep/Glob tools for all repo work; bash only for things that cannot be done otherwise, never for git writes, never for whole-tree scans.
* This wave is wide but mechanical (~25 C++ files, a few Lua). Batch independent reads/greps into single tool calls; keep a running validation/change table as you go; for each consolidation, grep ALL call sites before and after — the count must match.

Context documents (read before touching code):

* `docs\codebase_review_2026-07_findings.md` — sections C (DRY) and D/A5 (dead code / comment noise) carry this wave's items.
* `docs\codebase_review_2026-07_plan.md` — you are executing **Wave 5 = Stages 7+8** (DRY consolidation + dead-code/comment cleanup). Waves 1–4 (Stages 1–6) are merged and tested — do not re-validate or re-touch those fixes.
* Decision-log pattern: `docs\codebase_review_2026-07_wave3_questions.md` and `docs\codebase_review_2026-07_wave4_questions.md`.

HARD INVARIANTS for the whole wave:

* **Behaviour-preserving by construction.** No wire-format changes, no protocol bump, no XrrMsgType changes, no semantic changes — every refactor must serialize byte-identically and execute logically identically. If a consolidation would change bytes on the wire or observable behaviour, park it in the questions doc instead.
* Deletions must be provably dead: grep for every symbol (C++ AND Lua — Lua reaches C++ via the accessor bindings in xrr_net_script.cpp) before removing.

OPERATING MODE — I am online. Do NOT make judgment calls on decision items yourself:

* Implement everything that needs no decision without stopping to narrate.
* When a real decision comes up (a "duplicate" pair with a subtle divergence, a deletion you cannot prove dead, a consolidation that would change wire bytes), ask me interactively right away — batched, with options, trade-offs, and your recommendation.
* Record each question + answer in `docs\codebase_review_2026-07_wave5_questions.md` (same format as Wave 3/4).

Your job, in order:

PHASE 1 — VALIDATE (before any edit). For every Stage 7/8 item below, open the cited file (line numbers have drifted — re-locate by symbol) and confirm the finding: for DRY items, diff the duplicate sites and flag ANY divergence (a divergence may be a latent bug — ask, don't silently pick one variant); for deletions, produce the is-it-referenced proof. Validation table per group.

PHASE 2 — IMPLEMENT Stage 7 (DRY consolidation, C++):

* 7.1 Send helpers in `xrr_net_manager_send.cpp`: `route_any_to_any` (~8 sites), `send_up_or_fanout` (~10 sites), `begin_inv_mutate` (~11 sites). (~200 lines removed.)
* 7.2 `xrr_copy_strview<N>` helper in `xrr_buf.h` → replace ~20 hand-rolled truncating copies + 2 local lambdas.
* 7.3 `XrrItemSnapshot::from_item` reuse in `send_inventory_snapshot`; extract shared `write_player_state()` used by the tick sender and send_full — this FIXES the velocity-source divergence between them, the one intended behaviour alignment of the wave (call it out explicitly in the change list).
* 7.4 `xrr_resolve_mirror_obj` helper (5 sites in `xrr_mirror_apply.cpp`); `peer_data_for_conn` (6 sites in `xrr_relation_sync.cpp`); Lua string-list bulk emit/apply pair shared by achievement/route/encyclopedia sync (~120 lines, unifies truncation limits — if the limits currently DIFFER, that is a decision item, ask); join_sync Lua-call scaffold helper (pop-count bookkeeping); world_items wire-read helper; trade tolerance constant + detach unification; container classification return; INTERACT/DOOR_STATE relay via the manager.

PHASE 2b — IMPLEMENT Stage 8 (dead code & comment noise):

* 8.1 Delete `detect_contact_push` + its constants + `m_push_debounce`/`last_local_kick_ms` + the FLAG_SETTLED discard + stale "Phase 2" comments (~200 lines, finding A5).
* 8.2 Delete: peer_proxy filter param + wrapper; pending_restore manual M_SPAWN header lines; `find_free_spawn_pos` lvid; Lua `RETURN_TRUE`; pump-station commented block; stalker_animation_torso debug block. **pda_sync no-op stub `on_lua_spot_removed_all` is open decision 0.5 — ask me: implement remove-all replication, or delete both ends.**
* 8.3 Comment pass: the ~22 fix-memorial comments → delete or compress to invariants; mirror_apply removed-case block → one pointer; duplicated remote_phys comment; narration comments; stale header comments (player_sync.h "50 Hz"/"30s heartbeat", proxy_stalker plan-file ref).
* 8.4 Doc fixes: CLAUDE.md — remove Level_Bullet_Manager from key call sites; fix the `_G.GameManager` claim (decide re-add vs doc fix — ask); HELI_STATE bit2 comment; xrr_msg_type_name rot note.

Rules while implementing:

* One consolidation at a time; after each, grep-verify no remaining old-pattern call sites and no accidental signature drift.
* No new abstractions beyond the listed helpers — this is consolidation, not architecture (Stage 9 items are explicitly out of scope; if you find yourself wanting one, park it).
* Engine files stay bridge-only (Wave-3 include hygiene is settled — do not add includes outside `xrr_engine_bridge.h` plus the 5 documented exceptions).

PHASE 3 — VERIFY + TEST PLAN.

* Run the netproto consistency pass over every touched message writer/reader (the `netproto-reviewer` agent if available, else do the symmetric-read/write audit manually) — Stage 7 must show zero wire diffs.
* Write `docs\codebase_review_2026-07_wave5_testplan.md`: (1) solo smoke — this wave must be invisible; (2) co-op smoke over consolidated paths: inventory mutate/trade/container flows (begin_inv_mutate sites), relation/goodwill (peer_data_for_conn), achievements/routes/encyclopedia bulk (string-list pair), player state tick + full snapshot (write_player_state — note the velocity alignment as the ONE expected observable change), mirror apply paths, INTERACT/DOOR_STATE relay, physics push scenarios proving detect_contact_push removal is inert. Per scenario: steps, expected result, log greps. Host log: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`; canonical peer log: `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log` (the `D:\Games\...Peer` copy is stale — never read it).

Deliverables at the end: (1) validation table, (2) implemented-change list grouped by 7.1–7.4 / 8.1–8.4 with file:line and lines-removed counts, (3) `docs\codebase_review_2026-07_wave5_questions.md` as the decision log, (4) the test plan. Then stop — I will build with `.\build.ps1` and test in-game myself.
