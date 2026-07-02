# Wave 3 kickoff prompt (paste into a fresh session)

Work in the repo D:\Playground\prison\xray-monolith-xrRazom (check the current branch — do not assume). Read CLAUDE.md first and follow its rules strictly — especially: NEVER run build.ps1 or MSBuild yourself (I build manually), do NOT commit anything (I commit only after in-game testing; if asked to commit, prepare a .ps1 + message file for me to run — NEVER run git write operations from your sandbox), edit Lua only under xrRazom\gamedata\scripts\, and keep every engine-file edit guarded per the xrr_engine_bridge.h discipline.

Environment: Windows 11, PowerShell — use Windows-appropriate tools (Read/Edit/Grep/Glob), no Unix-only assumptions, no interactive commands.

USAGE DISCIPLINE — be careful and economical:
- The sandbox shell's mounted view of this repo is UNRELIABLE for anything stateful: .git metadata is served stale/truncated (a past session corrupted the index this way), and full-tree walks (git status, find, recursive grep via bash) time out. Use the native Read/Grep/Glob tools for all repo work; bash only for things that cannot be done otherwise, never for git writes, never for whole-tree scans.
- This wave touches ~40 engine files. Do NOT read whole files when a symbol-anchored Grep with context suffices; read only the regions you will edit. Batch independent reads/greps into single tool calls. No re-reading files you just edited.
- Work file-group by file-group (see Phase 2 order) and keep a running validation/change table as you go instead of a giant final sweep.

Context documents (read before touching code):
- docs\codebase_review_2026-07_findings.md — raw findings (A4, B7/B17, J sections carry this wave's items)
- docs\codebase_review_2026-07_plan.md — staged plan; you are executing Wave 3 = Stage 5 (engine guard discipline — behaviour-neutral by construction, NO protocol bump, NO wire changes)
Waves 1+2 (Stages 1-4) are merged and tested — do not re-validate or re-touch those fixes. Wave-2 decision history: docs\codebase_review_2026-07_wave2_questions.md (pattern to follow for this wave's questions doc).

OPERATING MODE — I am online. Do NOT make judgment calls on decision items yourself:
- Implement everything that needs no decision without stopping to narrate.
- When a real decision comes up (design fork, ambiguous finding, a call-site whose guard you cannot prove equivalent), ask me interactively right away — one focused question at a time, with options, trade-offs, and your recommendation. Batch related micro-questions into one ask; don't drip-feed trivia.
- Also record each question + my answer in docs\codebase_review_2026-07_wave3_questions.md as the decision log (same format as the Wave-2 one).

Your job, in order:

PHASE 1 — VALIDATE (before any edit)
For every Stage 5 item below, open the cited file:line (line numbers have drifted — re-locate by symbol/include) and confirm the finding. Produce a validation table (item — CONFIRMED/REJECTED — actual file:line) before proceeding. The A4 + J include lists are large; validate per file-group as you reach it in Phase 2 rather than all upfront.

PHASE 2 — IMPLEMENT Stage 5 (behaviour-neutral engine hygiene)
Hard invariant for EVERY edit in this wave: the compiled behaviour of every touched engine file must be byte-for-byte equivalent when xrRazom is inactive, and logically identical when active. When you cannot prove equivalence for a call site, park it in the questions doc instead of guessing.

5.1 Bridge declarations (A4): promote to xrr_engine_bridge.h and drop the non-bridge includes:
    - artifact/detector sextet (xrr_artifact_register/unregister, xrr_on_artifact_revealed, xrr_reveal_keepalive, xrr_on_detector_beep, xrr_is_remote_reveal) — Artefact.cpp, AdvancedDetector.cpp, EliteDetector.cpp, SimpleDetector.cpp
    - xrr_is_peer_kinematic_prop (PHCollisionDamageReceiver.cpp), xrr_is_peer_explosion (Explosive.cpp — currently drags steam headers into a gameplay file)
    - xrr_net_unpause_for_multiplayer (MainMenu.cpp ad-hoc extern → bridge declaration)
    - object_factory_register.cpp: forward-decl or a bridge registration helper for the one CProxyStalker ADD() line
5.2 Self-gating hit-forward: make xrr_send_peer_destroyable_hit return bool "handled"; replace the inline `is_session_active() && !is_host()` blocks at HangingLamp.cpp, BreakableObject.cpp, DestroyablePhysicsObject.cpp, ExplosiveItem.cpp. Decision 0.2 is settled: DestroyablePhysicsObject's guard-after-side-effects ordering is INTENTIONAL (peer collides locally, host corrects) — preserve the ordering exactly and add the documenting comment at the guard.
5.3 De-include sweep (J-MED, ~30 files): migrate engine files off xrr_net_manager.h / sync headers onto bridge free functions, group by group: (a) Actor.cpp/Actor_Network.cpp/Level_start.cpp/GamePersistent.cpp/MainMenu.cpp + alife managers — includes a new `xrr_tick(lua_State*)` bridge fn for Actor.cpp's dispatch pump; (b) script_game_object2/3.cpp, script_engine_export.cpp, stalker_animation_script.cpp; (c) monster files (monster_enemy_memory, psy_dog, controller_psy_hit, burer, pseudo_gigant, poltergeist_ability/flame_thrower, bloodsucker_vampire_execute_inline.h); (d) UI files (UIGameSP.cpp — whole first-trade stock-request flow becomes ONE bridge call, removing 3 sync includes; UITalkWnd, UIActorMenuTrade, UIActorMenuDeadBodySearch); (e) level_script.cpp, script_game_object_inventory_owner.cpp, stalker_animation_manager.h (XrrDeviceTorso member — if removing the header from this widely-included header is invasive, park the approach in the questions doc); (f) xrEngine/device.cpp + x_ray.cpp (xrr_steam.h/xrr_net_init.h — xrGame-tree reach-in; propose, don't force, if the fix needs project-file surgery).
    Move the 35-line xrr_override_actor_level() body from Level_start.cpp into xrr_net_level_change.cpp behind one bridge call.
5.4 Solo side-effect gates (J-MED): add is_session_active()/has_active_peers() to the four is_host()-only senders (send_npc_script_anim ×2 call sites, xrr_on_npc_prop_attach, send_monster_control_edge) killing solo uid-map growth; move sound_player.cpp compute_sound_point behind the session check. Also fix xrr_send_grenade_throw's `!mgr`-only gate (H note) to match.
5.5 Verify the 10 include-confirmed-but-callsites-unread files while de-including them: monster_enemy_manager, monster_enemy_memory, poltergeist*, psy_dog, pseudo_gigant, UITalkWnd, UIActorMenuTrade, UIActorMenuDeadBodySearch — confirm every xrRazom call site is properly guarded; park anything suspicious.
5.6 `// xrRazom` marker pass on the unmarked engine call sites (B17 list: Artefact.cpp:102/108/555/632, AdvancedDetector.cpp:66/101, EliteDetector.cpp:63, SimpleDetector.cpp:58/85, object_factory_register.cpp include, HangingLamp.cpp include, ShootingObject.cpp:440, Weapon.cpp:1176).
5.7 PHElement::setMass per settled decision 0.1: KEEP the propagation, REWRITE the comment as a vanilla-consistency fix (currently inert; drop the stale xrRazom heavy-proxy attribution).

Build-time proof obligation: after the sweep, produce the grep evidence that engine files (outside src/xrGame/xrRazom/) include ONLY xrr_engine_bridge.h from the xrRazom tree — list any deliberate exceptions with justification in the questions doc.

PHASE 3 — TEST PLAN
Write docs\codebase_review_2026-07_wave3_testplan.md. This wave is behaviour-neutral, so the matrix is: (1) SOLO smoke — the whole point of the wave: new game + load save, detectors/artifacts, break a lamp/barrel, scripted NPC anims, campfire props, monster fights (burer/controller/poltergeist paths were touched), trade UI, dead-body search, level transition, save/load — expect byte-identical vanilla behaviour and ZERO solo uid-map growth (add a log/grep hook if cheap); (2) co-op smoke — join, trade stock request, destroyable/lamp hits from peer, detector beep, monster abilities, disconnect; (3) grep proof of include hygiene. Per scenario: steps, expected result, log greps. Host log: D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log; canonical peer log: C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log (the D:\Games\...Peer copy is stale — never read it).

Rules while implementing:
- Match surrounding code style; comments only for non-obvious constraints; every engine-file edit marked // xrRazom.
- NO wire changes, NO protocol bump, NO XrrMsgType changes in this wave. If an item turns out to need one, park it — do not implement.
- Keep each fix minimal; no drive-by refactors (DRY consolidation is Wave 5); no behaviour "improvements" — hygiene only.
- Big-diff discipline: one logical group per file where possible, so the review diff reads as mechanical include/guard moves.

Deliverables at the end: (1) validation table, (2) implemented-change list grouped by 5.1-5.7 with file:line, (3) docs\codebase_review_2026-07_wave3_questions.md as the decision log, (4) the test plan, (5) the include-hygiene grep proof. Then stop — I will build with .\build.ps1 and test in-game myself.
