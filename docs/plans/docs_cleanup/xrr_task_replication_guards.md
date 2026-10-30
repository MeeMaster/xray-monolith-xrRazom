# Ledger: docs/designs/features/xrr_task_replication_guards.md

Package Q, target `docs/guides/quest_task_sync.md`, sections "Task text", "Local tasks", "What a
peer never runs", "Known gaps". Lua paths under `xrRazom/gamedata/scripts/`, C++ under
`src/xrGame/xrRazom/`, engine paths relative to `src/`. `PDA` = `net/xrr_rpc_pda.cpp`,
`TG` = `xrr_patch_task_guards.script`, `NC` = `xrr_net_client.script`, `PQ` = `xrr_patch_quests.script`.

## 1. Verdict

**FOLD → `guides/quest_task_sync.md`** (effectively close to ABSORBED). G0 (83f34407f), G1, G2 and
G3 are built and the guide's "Task text" and "Local tasks" sections already describe G0/G1/G2
correctly. G3 was overtaken by a22ee58aa: PAW is switched off in sessions, but
`xrr_patch_paw.script` **still declares** `task_placeable_waypoint` local (for a waypoint task
carried in a save). §5.4 "E1 rejected" still holds (no null guard in `xr_ToUTF8`). §10: three
items closed by the tree (`sync_task_with` removed, family-mod survey done, PAW hook surface
covered by the switch-off), four still open. The guide gains a handful of one-liners (§2 ADD),
a Decisions block (§3) and known gaps (§4). Nothing stays in `designs/`.

## 2. Facts to fold

### Task text (G0 + G1)
- ALREADY IN GUIDE (correct): host title/descr ride `TASK_UPDATE` and every `JOIN_TASK_BULK` entry.
  Writers `xrr_pda_send_task_update` (`PDA:70-91`, two `w_str` after the shadow placement) and
  `XrrJoinSync::tasks` (`sync/xrr_join_sync.cpp:152`, text written `:225-237`); readers
  `handle_task_update` → `OnPlayerTask` 14 args (`PDA:93-116`), `handle_join_tasks` → `OnJoinTask`
  12 args (`net/xrr_rpc_join.cpp:875`). Lua source: `broadcast_task` passes `tma.current_title`,
  `tma.current_descr` to `XrrAlife():SendGetTask` (`PQ:63-80`; binding `lua_alife_send_get_task`,
  `net/xrr_net_script.cpp:843-845`).
- **ADD** (one line): `""` on the wire means "the host had no text"; both writers send `""` for a
  NULL/nil value (`PDA:86-87`, `xrr_join_sync.cpp:227-237`), and the peer's
  `stash_synced_task_text` turns `""` back into nil before stashing, dropping the entry when both are
  empty (`NC:147-156`). So an empty host title never becomes an empty peer title; the peer falls
  through to its own floor.
- ALREADY IN GUIDE (correct): peer order host text → local functor in `pcall` → last known text →
  placeholder (`TG:94-121`). Guide's "false counts as missing" matches the code (`elseif v then`,
  `TG:107`; `if ... tsk.current_title then`, `:114-115`).
- ALREADY IN GUIDE (correct): stash before give (`NC:146` comment, called `NC:198` in
  `OnPlayerTask`, `NC:494` in `OnJoinTask`); getter `xrr_get_synced_task_text` (`NC:403-408`).
- **ADD**: the stash is `_G.xrr_synced_task_text`, seeded in `xrr_core.script:71` and emptied by
  `xrr_session_cleanup` (`xrr_core.script:27`). It is **not** cleared when a task completes, fails
  or is cancelled; the next `TASK_UPDATE` for that id overwrites it before the give (see §5 T3).
- **ADD**: the text/target wrap is skipped for a local task and on the host (`TG:79-80`:
  `not XrrIsHost() and not local_tasks[task_id]`). `XrrIsHost()` is true in solo
  (`xrr_core.script:51-56`), so solo play never enters the wrap's peer branch.
- **ADD**: `wrap_task_functors` snapshots `task_functor` once per VM (`_functors_wrapped`,
  `TG:66-74`), from `xrr_patch_task_guards.apply()`, called from `xrr_callbacks.script:317`. An entry
  assigned after that is unwrapped: `xrr_patch_quest_story_dialogs.script:82-89` replaces
  `yan_ecolog_semenov_task_target_1` on purpose and carries its own `XrrIsHost()` branch.
- ALREADY IN GUIDE (correct): placeholders `st_xrr_task_untitled` / `st_xrr_task_no_descr`, present
  in all three `configs/text/{eng,rus,ukr}/ui_xrrazom.xml`.
- ALREADY IN ENGINE DOC (correct, guide links it): the luabind nil → NULL `pcstr` rule and the
  `SetTitle_script` → Discord `xr_ToUTF8` crash chain (`docs/engine/lua-script-env.md`
  "luabind binding rules"; `src/3rd party/luabind/config.hpp:30-32`). Don't repeat in the guide.

### Local tasks (G2)
- ALREADY IN GUIDE (correct): `_G.xrr_local_tasks` declared in `PQ:53`; C++ predicate
  `XrrJoinSync::xrr_task_is_local` (`sync/xrr_join_sync.h:45`, `.cpp:139-151`, reads the Lua global
  with `lua_getglobal` + `lua_getfield`, false for nil/empty id or no table).
- ALREADY IN GUIDE (correct): five checks, all wire-side: `xrr_pda_send_task_update` (`PDA:74`),
  `xrr_pda_send_forced_task_state` (`PDA:161`), `xrr_pda_send_quest_accept` (`PDA:344`),
  `xrr_pda_send_quest_reward` (`PDA:364`), join bulk filter (`xrr_join_sync.cpp:199`). Plus the pstor
  essentials filter `XrrPstorEssentials::is_local_task_key` (`sync/xrr_pstor_essentials.cpp:131-139`,
  used `xrr_join_sync.cpp:105`).
- ALREADY IN GUIDE (correct): declarers are `xrr_patch_paw.script:45-46` and
  `xrr_patch_weather.script:59-61` (`hide_from_surge`, `hide_from_psi_storm`).
- ALREADY IN GUIDE (correct): a local task keeps its condlists on a peer, never its status functor
  (`PQ:857-869`).
- **ADD**: a local task given on a peer still loses `on_init` and `give_reward` there: the
  `CGeneralTask:give_task` / `give_reward` cuts are keyed on `XrrIsClient()` only, not on the
  local-task table (`PQ:1037-1047`). The two weather tasks have no `on_init`/reward, so this is
  harmless today; the guide sentence "its functors answer locally" should not be read as "the peer
  runs it like solo".
- **ADD** (update the PAW clause): PAW is switched off in a session — `switch_off_in_session`
  runs `unregister_all_callbacks`, drops its `on_option_change` / `on_localization_change`, sets
  `paw_enabled = false` and shows `st_xrr_paw_disabled` (`xrr_patch_paw.script:19-37`), gated on
  `XrrWillHost() or XrrIsConnected()` (`:22`). The local declaration (`:39-48`) stays for a waypoint
  task carried in the host's save; map marks replace PAW (link `coop_ui.md`).
- ALREADY IN GUIDE, wording OK: pseudo-ids are never in the table. The guide lists `__drx_sl`,
  `__barrier_*`, `__dlg:*`; the tree has more families (`__companion_*`, `__companion_dlg:*`,
  `__paid_companion:*`, `__yan_*`, `__arena_*`, `__help_*`, `__irc_recruit_paid:*`). Write "e.g."
  or keep the list short with "and others".
- **ADD**: the peer's accept no longer depends on a dialog lock alone — off-dialog givers with a
  live npc id also send (`PQ:770-778`), which is why "local in both directions" has to be enforced in
  the sender (`PDA:344`), not by luck.

### What a peer never runs (guide's own claims, checked)
- `on_init` cut: `PQ:1044-1047` — correct.
- status functor/condlists cut, local task keeps condlists: `PQ:857-869` — correct.
- `give_reward` returns on a client: `PQ:1037-1040` — correct.
- `on_complete` cleared on `FORCED_TASK` complete (`NC:243`) and on own hand-in (`PQ:1083`) — correct.
- `HOST_ONLY` table: `TG:13-44`, applied by `apply_host_only_guards` (`TG:46-62`) — correct;
  `all_attackers_dead = false` reason matches the comment (`TG:19-21`).
- Target and text functors via `wrap_task_functors` — correct.

### Engine (Gap B, unchanged)
- `xr_ToUTF8` (`xrEngine/x_ray.cpp:368`) still calls `strlen(input)` with no null check (`:374`);
  `CGameTaskManager::RPC_UpdateTaskName` (`xrGame/GametaskManager.cpp:232-237`) still passes the
  translated title as the `snprintf` format string; gated on `psDeviceFlags2.test(rsDiscord)`
  (`:225-226`). `string_table.cpp:114-123` uses the same shape with literal ids whose texts carry
  no `%` (checked `st_hardcore_lives_left`, `st_azazel_lives_possessed`). Line numbers in the
  design (356/362, 234) are stale. The null half is in `engine/lua-script-env.md`; **ADD** the
  format-string half there (see §4), not in the guide.

### Checked, nothing to add
- Host task news: the host's `check_task` runs under `xrr_with_news_broadcast`, but
  `news_manager.send_task` is wrapped in `xrr_without_news_broadcast` (`PQ:1691-1705`), so a local
  task's "updated"/"complete" pops never reach peers. "Local in both directions" holds for news.

## 3. Decisions worth keeping

- **Replicate the functors' output, not their inputs** (G0). The pstor rider on `TASK_UPDATE`
  replicates inputs; text is the output, sent because a functor may read any machine-local state.
- **Text sent unconditionally**, not gated on the section having a text functor: the senders fire
  on give / stage / target / giver change / drift and once per join, never per tick, and the C++
  join writer can't read the task ini cheaply.
- **Peer applies host text through the functor wrap, not a `CGeneralTask` hook**: one mechanism
  covers `__init` and `check_task`, with no ordering dependency. No second `give_task` sanitiser.
- **Floor substitutes on nil/false only, never on `""`**: only a NULL pointer docks as a null
  `shared_str`; `""` is a valid title. (Design said nil only; code also treats false as missing —
  see T2.)
- **Placeholder is a string-table id**, not translated text: the engine translates at use, and an
  unknown id translates to itself.
- **Local tasks guarded at the wire senders, not at their Lua callers**: nothing to keep in sync
  when a new caller appears.
- **Registry in Lua, read from C++; no `.ltx` key** (`xrr_local = true` rejected: would mean
  scanning every task section at startup to save one line per mod). Revisit if the list grows past a
  handful.
- **No retraction message, no per-mod wire case**: a local task never reaches the peer, so PAW's
  untransitioned removal needs nothing.
- **E1 rejected — no null guard in `xr_ToUTF8`**: G0+G1 prevent the state; the same line also has
  the format-string defect, and fixing one of two adjacent defects in an engine file is worse than
  neither. If ever fixed, fix both together.
- **Our target guard can disable a mod's own recovery**: a blanket peer-side short-circuit of the
  target functor skips mod code such as PAW's `end_waypoint_task` on a nil waypoint. Keep in mind
  for any new blanket wrap.
- **Locale of replicated text**: a functor returning a string-table id translates on each machine; a
  functor returning pre-translated text (PAW's does) ships host-locale text. Accepted;
  `xrr_note_translation` (`string_table.cpp:258`) is the rail if it ever matters.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| Gap B: `xr_ToUTF8` null deref + task title as `snprintf` format string (vanilla, SP-reachable with Discord on) | yes (`x_ray.cpp:374`, `GametaskManager.cpp:236`) | — | null-deref half: already in `engine/lua-script-env.md` (luabind rules). Format-string half: **ADD** beside it in that engine doc (vanilla, not a co-op gap), with "fix both together" |
| `wrap_task_functors` snapshot: a functor assigned after `apply()` escapes the target and text guards | yes (`TG:66-74`); one deliberate case (`xrr_patch_quest_story_dialogs.script:82`) | not observed | guide known gaps |
| `HOST_ONLY` entries may be unreachable on a peer since the `check_task` cut | yes, table unchanged | — | ALREADY in guide ("What a peer never runs") |
| Peer still gives the task locally on its own accept (proposal: accept only, let `TASK_UPDATE` create it; check `dialogs.last_task_id`, DRX giver counters first) | yes (`PQ:758` runs vanilla before sending) | — | guide known gaps (**ADD**) |
| Join/transition re-sends the whole bulk and re-gives each task; vanilla-aligned end state = deltas | yes | — | ALREADY in guide known gaps |
| Host-locale text from functors that pre-translate | yes (by design) | — | guide known gaps (**ADD**) |
| `xrr_synced_task_text` entry outlives its task | yes (cleared only by session cleanup) | — | §5 T3; low impact |
| Gate 7 (floor in isolation) and other gates | — | design: "each verified in-game" | ask the user (§9) |
| `XrrPlayerManager::sync_task_with` unreferenced | **closed** — removed with `TASK_SYNC_WITH` (65ed38870) | — | drop |
| PAW's other hook surface (death callbacks, `ui_paw_reticle`) | **closed for sessions** — `unregister_all_callbacks` drops `npc_on_death_callback`/`monster_on_death_callback`; the reticle is only built from PAW's `on_loading_screen_dismissed` (`tasks_placeable_waypoints.script:5355`, `:5374`), also unregistered | — | drop; `INVESTIGATION_RESULTS.md:93` REVIEW row is stale (package G) |
| Survey `477- Tasks Guide Spot`, `AlphaLion's Reworked Stash Quest` | **closed** — both triaged in `gamma/SUPPORT_STATUS.md:205`, `:373`; neither gives tasks | — | drop |
| PAW pins' `script_zone` replicate as pointless traffic | moot: PAW is off in sessions | — | drop |
| Proper shared waypoints (§7) | **closed** — built as co-op map marks | — | drop (`coop_ui.md` owns it) |

## 5. Contradictions (also in `contradictions_Q.md`)

- **T1 top-10 rebuild.** Doc §5.0/§6: `install_top10_text_rebuild` stays until a later follow-up.
  Code: removed in the G0 commit itself (83f34407f deletes it from `TG`). Superseded; drop.
- **T2 floor accepts only nil.** Doc §5.1 code sketch: `elseif v ~= nil then return v` and
  `tsk.current_title ~= nil`. Code: truthiness (`elseif v then`, `TG:107`, `:114-115`), so `false`
  also falls through — vanilla's `db.actor and functor()` yields false. Guide already states the code
  behaviour. Doc stale.
- **T3 stash cleared on task removal.** Doc §8 step 5: "clear on task removal and on session
  reset". Code: cleared only on session cleanup (`xrr_core.script:27`) or by an update carrying two
  empty strings (`NC:153-155`). Harmless (each give is preceded by a fresh stash), but not as
  designed.
- **T4 G2 function and sender names.** Doc §5.2: `rpc_get_task`, `XrrNetManager::rpc_forced_task_state`
  on the manager, `xrr_net_manager_send.cpp`. Code: free functions in `net/xrr_rpc_pda.cpp`
  (`xrr_pda_send_task_update`, `xrr_pda_send_forced_task_state`, `_quest_accept`, `_quest_reward`).
  Naming only; guide uses the right names.
- **T5 G3 registration.** Doc §5.3: `xrr_patch_paw.apply()` registered from `xrr_callbacks`; PAW
  active in sessions with a local waypoint. Code: self-applies from its own `on_game_start`
  (`xrr_patch_paw.script:39`), no `xrr_callbacks` entry, and switches PAW off in sessions
  (a22ee58aa). Superseded.
- **T8 tested status.** `docs/README.md:94`: `implemented †` (untested). Design status line: "each
  verified in-game". Doc-vs-doc; ask the user (§9 Q1).
- **T9 guide links the source.** `quest_task_sync.md:12` design-table row points at this doc, which
  is deleted in phase 3. Drop the row; the guide's "Task text" / "Local tasks" sections must stand
  alone (they already do, plus the §2 ADDs).

No guide-vs-code contradiction was found in "Task text", "Local tasks" or "What a peer never runs";
the guide is only incomplete (PAW switch-off, `""` sentinel, peer `on_init`/reward cut on local
tasks, partial pseudo-id list).
- **T6 Gate 3 / "peer places its own waypoint".** Doc §9: a peer can place a local waypoint. Code:
  PAW is off on a connected peer (`xrr_patch_paw.script:22`), so it cannot. Gate obsolete.
- **T7 engine line numbers.** Doc: `xr_ToUTF8` at `x_ray.cpp:356/362`, Discord call at
  `GametaskManager.cpp:208/234`. Code: `:368/374`, `:225-236`. Line drift only.

## 6. Drop list

- §1 symptom, §3.1 evidence log lines and PDB symbolisation, §3.2 step-by-step chain (the engine doc
  already holds the mechanism), §3.3 rejoin loop narrative.
- §2 PAW internals table and ini excerpt (PAW is off in sessions; its file paths are a mod's).
- §4 classification table (keep only the decisions in §3).
- §5.0 "Protocol" bullet (proto 76 history; current is 145).
- §5.1 code sketch (code differs, T2), §5.2 rev-1 history ("seven Lua call sites"),
  `TASK_ENEMY_SPOT` unguarded note (fine to drop; it carries no task ownership).
- §5.3 G3 code block (T5), §7 PAW proper-support plan (built as map marks), §8 checklist,
  §9 gates as a plan (status question in §9 below).
- §10 closed items (see §4).

## 7. Code comments

- `net/xrr_rpc_pda.cpp:343`, `xrr_pda_send_quest_accept`: "Pseudo-ids (__barrier_*, __companion_*)
  are never in the registry and pass." — correct but the list is partial; harmless. No fix needed.
- `xrr_patch_paw.script:9-11` header: "a waypoint task from the save is declared local, never
  replicated. It stays dormant in a session" — "dormant" is not what happens on the host if the task
  is carried in the save (see §8 D1): its functors run and return nil. Correct the wording once D1 is
  settled.

## 8. Suspected defects

- **D1 PAW waypoint task carried into a hosted session gets a nil title on the host.** Where:
  `xrr_patch_paw.script:28` sets `paw_enabled = false` and unregisters PAW's `load_state`, so
  `placed_waypoint` stays nil. A `task_placeable_waypoint` restored from the host's save still runs
  `check_task` on the host (the host is not wrapped, `TG:80`). PAW's text functor returns nil
  (`tasks_placeable_waypoints.script:1065`), vanilla `check_task` sees `current_title` ("" or the old
  name from the save) differ and calls `t:set_title(game.translate_string(nil))`
  (`task_objects.script:194-198`); `translate_string(NULL)` returns NULL (`level_script.cpp:1378`,
  `string_table.cpp:249-262`), so `m_Title` goes null → host CTD in `RPC_UpdateTaskName` if Discord is
  on and the waypoint is the active task. The target functor returns nil without cancelling (its
  `end_waypoint_task` branch sits behind `if not paw_enabled then return end`), so the task also
  lingers markerless. How sure: medium-low — the chain is read, not run; it needs a solo save with a
  live waypoint, then hosting it, with Discord on. Fix shape (not done): end PAW's task on switch-off,
  or keep the host on the text floor for a local task whose functor yields nil.
- **D2 `xr_ToUTF8` on an empty string** indexes `&converted[0]` of a zero-size vector
  (`x_ray.cpp:374-375`). Vanilla, UB on a debug-checked iterator build only; low confidence it
  matters. Same file/line family as Gap B.

## 9. In-game questions for the user

1. The design says G0+G1, G2 and G3 were each verified in-game. Was Gate 7 (floor in isolation:
   placeholder title, no crash) actually run, or only gates 1–6?
2. Since PAW was switched off in sessions (a22ee58aa): has anyone hosted a save that already had a
   PAW waypoint active, with Discord presence on (D1)?
3. Do the weather local tasks (`hide_from_surge`, `hide_from_psi_storm`) show and complete correctly
   on a peer during an emission? (Code says yes; is it recorded as tested?)
