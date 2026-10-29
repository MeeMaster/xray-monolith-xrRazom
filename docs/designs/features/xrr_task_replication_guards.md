# Peer task replication guards — design

Status: **implemented** (G0 + G1, G2, G3), each verified in-game. G3's temporary PAW opt-out
is moot in sessions: PAW is now switched off there and shared map marks replace it
([xrr_coop_map_marks.md](xrr_coop_map_marks.md) §6). How it works now:
[quest_task_sync.md](../../guides/quest_task_sync.md). Open items: §10. Rev 2 (post
design-review), 2026-08-10.
Trigger: GAMMA co-op peer CTD when the host places a Personal Adjustable Waypoint.
Scope agreed with the user: **G0 + G1 + G2 in**, **G3 explicitly temporary** (proper PAW
support is a separate later job, §7), **E1 rejected** (§5.5).

Rev 2 changed the shape of the fix, not the diagnosis: §1–3 stand as written and were
re-verified against source. Gap A's structural answer is now G0 (replicate the host's
resolved task text) with G1 demoted to a crash floor; G2's predicate moved from seven
Lua call sites to the wire senders; the `CGeneralTask:give_task` sanitiser was cut.

---

## 1. Symptom

Host places a waypoint through the PDA map. The peer CTDs within ~30 ms of receiving
the task, and re-CTDs on every rejoin, until the host removes the waypoint.

Nothing in the crash is PAW-specific. PAW is simply the first mod in the ~577-mod GAMMA
list whose task *text* functor legitimately returns nothing on a machine that did not
create the task.

---

## 2. The mod

`D:\GAMMA\mods\330- Personal Adjustable Waypoint - Catspaw\` — PAW 2.4.3 (rel 20260517).

PAW does not draw a map marker directly. It piggybacks on the **task system** to get a
map spot + HUD arrow for free:

| Step | Code | What it does |
| --- | --- | --- |
| 1 | `register_script_zone()` — `tasks_placeable_waypoints.script:1182` | `alife_create("script_zone", pos, lv, gv)` — a real alife entity, used purely as a marker anchor |
| 2 | `set_current_waypoint(se_obj)` — `:1024` | stores module-local `placed_waypoint = { id, name }` |
| 3 | `func_wp_set()` — `:1526` | `tm:give_task("task_placeable_waypoint")` — a **real Anomaly task** |

The task section `configs/misc/task/tm_placeable_waypoints.ltx` carries **no static text**
at all — only functors:

```ini
[task_placeable_waypoint]
;title = st_paw_placed_waypoint        <- commented out
title_functor = waypoint_task_text_functor
;descr = st_paw_proceed                <- commented out
descr_functor = waypoint_task_text_functor
condlist_0 = {+drx_sl_dummy_info} complete    ; never true — the task never completes
target_functor = waypoint_task_target_functor
```

All three functors read PAW's module-local `placed_waypoint`. The text functor
(`:1064`) opens with:

```lua
if not (paw_enabled and placed_waypoint) then return end   -- returns nil
```

which is correct single-player behaviour and correct *peer* behaviour: the peer never
placed a waypoint, so it has nothing to say.

---

## 3. Root cause

### 3.1 Evidence

Same-build run, 2026-08-10 19:10 (host `D:\Anomaly`, peer `D:\Games\Anomaly GAMMA Peer`;
both `bin\AnomalyDX11AVX.exe` 26,849,280 B @ 18:21).

Host:

```
19:10:10.132  [LSS] Spawning object [script_zone32769][script_zone][32769]
19:10:10.137  [xrRazom][worldseed] delta -> peers: id=32769 sec=script_zone (119 bytes)
19:10:11.757  CRandomTask:give_task() task_id[task_placeable_waypoint]
19:10:11.766  [xrRazom][quest] broadcast_task id=task_placeable_waypoint giver=nil stage=0 target=32769
```

Peer:

```
19:10:11.781  [xrRazom][quest] OnPlayerTask task=task_placeable_waypoint giver=65535 task_mid=32769 anchor=32769 state=0 stage=0
19:10:11.781  CRandomTask:give_task() task_id[task_placeable_waypoint]
19:10:11.783  [xrRazom][quest] task_callback PEER id=task_placeable_waypoint state=1 known=true
19:10:11.783  [xrRazom][quest] give_task PEER id=task_placeable_waypoint SKIP echo (applying remote broadcast)
              <crash: at address 0x00000001400A4306, empty stack trace, no FATAL block>
```

**Control**: at 19:09:43 the host placed a *pin* — `script_zone` 31192, **no task**. The
peer replicated that entity fine and kept running. The entity replication is not the
problem; the task is.

Symbolized against `_build/_game/bin_dbg/AnomalyDX11AVX.pdb` via `dbghelp`
(`SymLoadModuleEx` at base `0x140000000`, `SYMOPT_LOAD_ANYTHING`). The PDB is valid for
this exe: the deployed binary differs from the local build in exactly **11 bytes**, all
of them PE-header / `IMAGE_DEBUG_DIRECTORY` timestamps — the code section is
byte-identical.

```
0x1400A4306  ->  xr_ToUTF8+0x186
    src\xrEngine\x_ray.cpp:362 (+21)
```

### 3.2 The chain

1. Peer materialises the task —
   [`apply_remote_task`](../../../xrRazom/gamedata/scripts/xrr_net_client.script:50), called
   from [`OnPlayerTask`](../../../xrRazom/gamedata/scripts/xrr_net_client.script:204).
2. `CGeneralTask.__init` (`task_objects.script:87`) runs the task's **title and descr
   functors on the peer**. PAW's returns `nil` (§2). → `current_title = nil`,
   `current_descr = nil`.
3. `CGeneralTask:give_task` (`task_objects.script:130`) does
   `t:set_title(self.current_title)` at `:138`, and Lua `nil` arrives as a **NULL
   `pcstr`** — see the boxed note below. [`CGameTask::SetTitle_script`](../../../src/xrGame/GameTask.h:105)
   is `m_Title = _title;`, so `m_Title` becomes a **null `shared_str`** (the same value
   the ctor sets at [GameTask.cpp:31](../../../src/xrGame/GameTask.cpp:31)).

   > **Why `nil` is not a type error.** luabind's `const char*` matcher rejects non-string
   > arguments ([policy.hpp:556](../../src/3rd%20party/luabind/detail/policy.hpp:556)
   > returns `-1` for `nil`), so the obvious expectation is a raised
   > "no match for function call". It is never consulted: `config.hpp` defines
   > `LUABIND_NO_ERROR_CHECKING` for every non-`LUA_DEBUG` build
   > ([config.hpp:29](../../src/3rd%20party/luabind/config.hpp:29)), and both dispatchers
   > then short-circuit a **single-overload** binding straight to `match_index = 0`
   > without matching — [class_rep.cpp:618](../../src/3rd%20party/luabind/luabind/src/class_rep.cpp:618)
   > for methods, [function.cpp:53](../../src/3rd%20party/luabind/luabind/src/function.cpp:53)
   > for free functions. The converter then runs `lua_tostring(L, index)`, which returns
   > `NULL` for `nil`. So in a shipping build **any single-overload `LPCSTR` parameter
   > silently takes a NULL from Lua `nil`** — this crash is one instance of a general
   > class, and it is why the fix keeps the value non-nil at the source rather than
   > trusting the binding layer.
4. `db.actor:give_task(...)` at `:167` →
   [`GiveGameTaskToActor`](../../../src/xrGame/GametaskManager.cpp:94) →
   `SetActiveTask(t)` at `:123` → `ChangeStateCallback()` at `:129` (this is the
   `task_callback PEER` log line — the last thing that survives).
5. Next frame: `UpdateActiveTask()`
   ([GametaskManager.cpp:208](../../../src/xrGame/GametaskManager.cpp:208)) → the peer has
   `discord_status on` in `appdata\user.ltx`, so `psDeviceFlags2.test(rsDiscord)` passes
   → `RPC_UpdateTaskName()`:

   ```cpp
   snprintf(discord_gameinfo.task_name, 128, xr_ToUTF8(*CStringTable().translate(tr->m_Title)));
   ```

   `CStringTable::translate` returns its argument unchanged when the id is not found
   ([string_table.cpp:262](../../../src/xrGame/string_table.cpp:262)), so a null
   `shared_str` passes straight through; `*` on it yields `nullptr`;
   [`xr_ToUTF8`](../../../src/xrEngine/x_ray.cpp:356) does `strlen(input)` at `:362` →
   **access violation**.

### 3.3 Why it is permanent

The task lives in the host's `tm.task_info`, so the join bulk re-gives it on every
rejoin — [`xrr_join_sync.cpp:121`](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:121)
iterates `task_info` and filters only on `HasGameTask`. Peer crashes → restarts →
rejoins → crashes.

PAW's removal path (`cancel_task`, `:997`) only does `tm.task_info[task_id] = nil` and
drops the map spot; it never runs a fail/complete transition, so no `task_callback`
fires and **no `FORCED_TASK` retraction is ever sent**. The host simply stops
*advertising* the task — which is exactly why "remove the waypoint" ends the loop, and
why an already-connected peer would keep its poisoned copy for the rest of the session.

The peer's *own* save is not a second source of the poison: `CGeneralTask:save` writes
`current_title` through `w_stpk("stringZ", …)` and `load` reads it back with
`r_stringZ()`, so a nil laundered through a save-load returns as `""`, which docks
normally. Only the host's re-advertisement brings it back.

---

## 4. Classification

| # | Gap | Class | Owner |
| --- | --- | --- | --- |
| **A** | Task text is never replicated — the peer recomputes host-authored text from its own machine-local state | general xrRazom gap | us — structural (G0), with a floor (G1) |
| **B** | `xr_ToUTF8` dereferences a null input; the same line uses mod-authored text as a `printf` format string | vanilla engine latent crash | recorded, not fixed — §10 |
| **C** | Every host task is broadcast; no notion of a *personal* task | general xrRazom gap | us — structural (G2) |

**Gap A.** `TASK_UPDATE` carries `task_id / giver / stage / target` and
`JOIN_TASK_BULK` carries `task_id / giver / stage / anchor` — verified at
[`rpc_get_task`](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:304) and
[`tasks()`](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:121). Neither carries text.
The peer therefore rebuilds the title and description by running *its own copy* of the
functors. For a task with a static `title = st_…` key that is free and correct. For a
functor-driven title it is structurally broken: any functor reading state only the
creating machine has returns something wrong, or `nil`.

Two existing pieces of xrRazom are symptoms of this same gap, not separate features:

- [`wrap_task_functors`](../../../xrRazom/gamedata/scripts/xrr_patch_task_guards.script:105)
  wraps every `task_functor` entry but guards **only `field == "target"`**
  ([`:116`](../../../xrRazom/gamedata/scripts/xrr_patch_task_guards.script:116)) — the
  target is the one field we *do* replicate, so it is the one field with an
  authoritative value to substitute.
- [`install_top10_text_rebuild`](../../../xrRazom/gamedata/scripts/xrr_patch_task_guards.script:240)
  hand-reconstructs one vanilla task's text on the peer from synced fragments. That is
  what "no replicated text" costs per task, and it is the cost we would keep paying,
  mod by mod, without G0.

The precedent for the fix already exists on the same message: `TASK_UPDATE` ships a
per-task slice of the host's actor-pstor ahead of the give, explicitly "so the task's
name/description functors have their generated parameters on first render"
([xrr_rpc_pda.cpp:16](../../../src/xrGame/xrRazom/net/xrr_rpc_pda.cpp:16)). G0 replicates
the functors' *output* instead of trying to replicate every input they might read.

> **Our target guard suppresses PAW's own recovery.** `waypoint_task_target_functor`
> opens with `if placed_waypoint == nil then … end_waypoint_task(); return default_id end`
> (`tasks_placeable_waypoints.script:1050`) — PAW's own defence for exactly the state a
> peer is in. `wrap_task_functors` short-circuits `field == "target"` on the peer before
> the original runs, so it never fires. This is a general property of that instrument,
> not a PAW quirk: a blanket peer-side functor short-circuit can disable a mod's own
> crash-avoidance path. It is why Gate 6 expects a placeholder-titled zombie task rather
> than a self-cancelling one.

**Gap C.** [`broadcast_task`](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:99)
is called unconditionally from the host branch of the `give_task` wrap
([`:640`](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:640)). A PAW waypoint is a
*personal map annotation* that happens to be implemented as a task. Replicating it is
wrong in kind even without the crash: the peer gets an objective it did not set, cannot
dismiss (PAW's removal UI is driven by `placed_waypoint`, nil there), that never
completes, that points at a host-owned `script_zone`, and whose removal is never
retracted.

---

## 5. Design

### 5.0 G0 — replicate the host's resolved task text (structural)

**Wire change on two existing messages. No new `XrrMsgType` slot.**

The host already holds the correct strings: `tm.task_info[id].current_title` and
`.current_descr` are the raw functor returns (`task_objects.script:87`, refreshed at
`:197`). Send them.

| Message | Writer | Reader | Lua |
| --- | --- | --- | --- |
| `TASK_UPDATE` | [`rpc_get_task`](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:304) — two `w_str` | `handle_task_update` ([xrr_rpc_pda.cpp:69](../../../src/xrGame/xrRazom/net/xrr_rpc_pda.cpp:69)) — two `r_str`, `OnPlayerTask` arity 12 → 14 | `OnPlayerTask` ([xrr_net_client.script:204](../../../xrRazom/gamedata/scripts/xrr_net_client.script:204)) |
| `JOIN_TASK_BULK` | [`tasks()`](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:121) — two `pstor_write_lua_str` per entry | `handle_join_tasks` ([xrr_rpc_join.cpp:735](../../../src/xrGame/xrRazom/net/xrr_rpc_join.cpp:735)) — `OnJoinTask` arity 10 → 12 | `OnJoinTask` |

`XrrAlife():SendGetTask` gains two `pcstr` parameters, and `broadcast_task` passes
`tma.current_title` / `tma.current_descr`.

**Sent unconditionally, not gated on the section declaring a text functor.** A gate was
considered and rejected: `broadcast_task` fires on give, on a `check_task` stage/target
change, and on the drift rebroadcast — never per tick — and the join bulk fires once per
join. A static-text task's `current_title` is the same short id the peer would have
computed, so the gate would buy a handful of bytes at the price of an ini read the C++
join writer cannot do cheaply. Simpler wins.

**Peer application: through the G1 functor wrap, not through a `CGeneralTask` hook.**
`OnPlayerTask` / `OnJoinTask` stash the incoming pair in a module table keyed by
`task_id` **before** calling `apply_remote_task`; the wrap in §5.1 returns it. One
mechanism then serves both the give path (`__init` → `give_task`) and the per-tick
`check_task` recompute, with no second sanitiser and no ordering dependency on when the
task object is constructed.

**Consequences worth stating:**

- `install_top10_text_rebuild` becomes deletable — the peer receives the host's real
  rebuilt text instead of reconstructing it. Removing it is **not** part of this change;
  it is a follow-up once G0 is verified in-game (Gate 5 measures it).
- `check_task` stability is preserved: the functor keeps returning the replicated value,
  so `self.current_title == t_tile` and vanilla's change branch never fires.
- **Locale.** A functor returning a string-table id (the common case) still translates on
  each machine. A functor that calls `game.translate_string` internally and returns
  literal text — PAW's does — sends host-locale text. Accepted limitation;
  `xrr_note_translation` ([string_table.cpp:258](../../../src/xrGame/string_table.cpp:258))
  is the existing rail if this ever needs solving, and is out of scope here.
- **Protocol.** `XRR_PROTOCOL_VERSION` is at 76, pushed to `origin/develop` but **not yet
  shared** with testers, so G0's wire change rides on 76 — **no re-bump**. Read the
  current value at [xrr_net_handshake.cpp:14](../../../src/xrGame/xrRazom/net/xrr_net_handshake.cpp:14)
  before editing, and bump only if 76 has been released by then.

### 5.1 G1 — peer text floor: nothing reaches `SetTitle_script` as NULL

**File:** `xrRazom/gamedata/scripts/xrr_patch_task_guards.script`

Extend the existing universal wrap to the text fields, in the same shape as the target
guard. Precedence: **replicated host text → local functor → placeholder.**

```lua
task_functor[k] = function(task_id, field, p, tsk, ...)
    if not XrrIsHost() then
        if field == "target" then
            ...existing resolver chain...
        elseif field == "title" or field == "descr" then
            local synced = xrr_net_client.xrr_synced_task_text(task_id, field)
            if synced ~= nil then return synced end

            local ok, v = pcall(orig, task_id, field, p, tsk, ...)
            if not ok then
                printf("![xrRazom][quest] %s functor threw for %s: %s",
                    field, tostring(task_id), tostring(v))
            elseif v ~= nil then
                return v
            end

            -- Keep the last known good text so a transient gap doesn't blank the entry.
            if tsk then
                if field == "title" and tsk.current_title ~= nil then return tsk.current_title end
                if field == "descr" and tsk.current_descr ~= nil then return tsk.current_descr end
            end
            return (field == "title") and "st_xrr_task_untitled" or "st_xrr_task_no_descr"
        end
    end
    return orig(task_id, field, p, tsk, ...)
end
```

The last-known-good branch is written as explicit `if`s on purpose: the obvious
`field == "title" and tsk.current_title or tsk.current_descr` returns the **description
as the title** whenever `current_title` is nil — which is precisely the case the branch
exists to handle.

The `pcall` logs rather than swallows. A throwing text functor is a real signal; it just
must not abort the give.

**Substitute on `nil` only — not on `""`.** `nil` is the only value that produces a null
`shared_str` (`str_container::dock` returns 0 only for a NULL pointer; an empty string
docks normally). Treating `""` as missing would change existing behaviour for no safety
gain. Minimal blast radius: every task whose text already works on the peer is unchanged.

Returning a **string-table id** is correct, not a pre-translated string: `set_title`
stores the raw value and the engine translates at use (`SetTextST`, `CStringTable().translate`
in the Discord path), and an unknown id translates to itself rather than failing. Adds
`st_xrr_task_untitled` / `st_xrr_task_no_descr` to
`configs/text/{eng,rus,ukr}/ui_xrrazom.xml`. ⚠ rus/ukr are cp1251 — do not touch them
with the `Edit` tool.

**No `CGeneralTask:give_task` sanitiser.** Rev 1 proposed one as a second net against a
functor registered after `wrap_task_functors` snapshots `task_functor` (the snapshot
happens in `apply()`, from `xrr_callbacks.on_game_start`). Cut: the wrap already stops
`nil` at every functor it holds, and PAW — like every functor observed — registers at
script-load time, long before `on_game_start`. The snapshot hole is a **pre-existing**
property that equally affects the target guard; it is recorded in §10 rather than
papered over with a second mechanism.

`check_task` needs no separate handling: it recomputes text by calling the same wrapped
functors (`task_objects.script:193`, `:201`) before passing the result to
`game.translate_string`, so the wrap covers it.

### 5.2 G2 — `xrr_local_tasks`: a task can opt out of replication (structural instrument)

One registry, consulted **at the wire senders**, not at their callers. **No new message,
no wire-format change of its own** — the host simply does not send.

```lua
-- xrr_patch_quests.script (definition only; the predicate lives in C++)
_G.xrr_local_tasks = _G.xrr_local_tasks or {}
```

Predicate: one free function `bool xrr_task_is_local(pcstr task_id)`, declared alongside
`resolve_task_marker_anchor` in `sync/xrr_join_sync.h` — same header, already consumed
from `xrr_net_manager_send.cpp`, so no new file. It reads `_G.xrr_local_tasks` with a
`lua_getglobal` + `lua_getfield`.

| Egress | Guard site | Covers |
| --- | --- | --- |
| `TASK_UPDATE` (0x23) | [`XrrNetManager::rpc_get_task`](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:304) — early return | in-session give, `check_task` CHANGED rebroadcast, target-drift rebroadcast — every current and future caller of the writer |
| `FORCED_TASK` (0x25) | `XrrNetManager::rpc_forced_task_state` — early return | all **six** call sites: the five in `xrr_patch_quests.script` (`:829`, `:846`, `:976`, `:995`, `:1011`) **and** the host relay of a peer-forced state at [xrr_net_client.script:305](../../../xrRazom/gamedata/scripts/xrr_net_client.script:305) |
| `JOIN_TASK_BULK` (0x0C) | [`tasks()`](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:121) — per-entry, next to the existing `HasGameTask` check at `:175` | join snapshot |
| `QUEST_ACCEPT` — peer → host | the C++ sender behind `XrrAlife():SendQuestAccept` / `SendQuestAcceptFetch` — early return | a peer placing its **own** waypoint. Today this is safe only by accident: the give wrap needs `xrr_pending_npc_lock_host_id() > 0`, which is 0 outside a dialog. "Local" must mean local in both directions, by design rather than by luck. Pseudo-ids (`__barrier_*`, `__companion_*`) are never in the registry and are unaffected. |
| `QUEST_REWARD` | `xrr_pda_send_quest_reward` — early return | the host's own completion of a local task (`task_callback` → `xrr_quest_reward.broadcast`) |

The peer's `task_functor` wrap in `xrr_patch_task_guards.script` (synced target/text over
the local functor) passes local tasks straight through: their functors are the authority.

Guarding the senders rather than their callers is the whole point: rev 1's seven Lua
call sites were the reason §10 had to warn that "leaving an unguarded task egress in the
tree is how G2 rots". At the wire there is nothing to keep in sync. It also disposes of
`XrrPlayerManager::sync_task_with` ([xrr_player_manager.cpp:67](../../../src/xrGame/xrRazom/player/xrr_player_manager.cpp:67),
`TASK_SYNC_WITH` 0x24) — verified to have **no callers**; if it is ever revived it goes
through the same discipline. `TASK_ENEMY_SPOT` (0x9E) is a fourth task-id-keyed egress
and is deliberately left unguarded: it is emitted only from `assault_task_target_functor`,
which no personal-marker task will ever use.

Peer side needs nothing on the receive path: a task it never receives is a task it never
gives.

### 5.3 G3 — PAW declaration (**temporary**)

**New file:** `xrRazom/gamedata/scripts/xrr_patch_paw.script` — one dedicated patch per
mod, per the repo rule.

```lua
function apply()
    if not (tasks_placeable_waypoints and task_functor.waypoint_task_target_functor) then return end
    _G.xrr_local_tasks = _G.xrr_local_tasks or {}
    _G.xrr_local_tasks["task_placeable_waypoint"] = true
end
```

Registered from `xrr_callbacks` alongside the other patches. Apply order does not matter
— the registry is read at send time, not at wrap time — so keeping it with the rest of
the patch block is simplest. Presence-gated, so the patch is inert without PAW installed.

**This is a stopgap, and the doc says so on purpose.** It suppresses the symptom by
declaring the waypoint task private. It does not give co-op players shared waypoints,
which is the thing actually worth having — see §7.

### 5.4 Not doing: E1, an engine null guard in `xr_ToUTF8`

Rev 1 floated `if (!input || !*input) return "";` at the top of
[`xr_ToUTF8`](../../../src/xrEngine/x_ray.cpp:356). **Rejected.** G0 + G1 keep the state from
existing at all, so the guard would be defence in depth against a condition the fix
already removes, in an engine file outside `xrRazom/`. Gap B stays recorded in §10 as a
known-unfixed vanilla latent crash rather than half-fixed here — half being the operative
word: the same call site has a second defect of the same size (`snprintf(dst, 128,
xr_ToUTF8(…))` passes mod-authored text as a **format string**), and patching one of two
adjacent one-line defects is worse than patching neither.

---

## 6. Deliberately not doing

- **No retraction message.** G2 means the peer never receives the task, so PAW's
  "remove waypoint" needing a `FORCED_TASK` it does not send (§3.3) stops being a
  problem instead of needing a new one solved.
- **No per-mod wire case.** G2 changes no message and mints no `XrrMsgType` slot. G0's
  wire change is to two existing messages and is driven by Gap A, not by PAW.
- **No config-declared opt-out.** An `xrr_local = true` key in the task `.ltx` was
  considered, so a future mod needs no code. Rejected on cost, not feasibility: the C++
  predicate reads the Lua registry either way, so a config flag would simply be scanned
  into that same registry at `apply()` time — but that means walking every task section
  in `task_ini` at startup to save writing one line per mod, and xrRazom ships a
  per-mod file (script or DLTX override) in either design. Revisit if the membership
  list grows past a handful.
- **PAW pins.** A pin spawns its `script_zone` with no task; that entity still
  replicates to peers via the world-seed delta (the 31192 line in §3.1). Harmless — the
  peer never renders it — but it is pointless wire traffic. Out of scope; noted so it is
  not rediscovered as a bug.
- **Deleting `install_top10_text_rebuild`.** G0 makes it redundant, but removal is a
  separate follow-up after Gate 5 confirms the replicated text renders.

---

## 7. Follow-up: proper PAW support

G3 is a suppression. What "proper support" means, if it is picked up later:

A shared waypoint is a reasonable co-op feature — but PAW's implementation cannot carry
it as a replicated *task*:

- The peer cannot move or dismiss the marker (every PAW UI action keys off the local
  `placed_waypoint`).
- Host-side removal produces no state transition at all, so there is nothing to relay.
- "Move waypoint" (`func_wp_mov`, `:1530`) re-creates the anchor entity, so the target
  changes identity rather than position — the existing drift rebroadcast does not model
  it.

The honest shape is a **marker/ping sync**, not a task sync: a small
`{owner, position, level, icon, label}` record replicated to all players and rendered
through each machine's *own* PAW instance (PAW already has the concept — `spawn_pingspot`
/ `pings`, `:1225`). That is a deliberate feature with its own design pass, and it should
reuse whatever general map-spot rails exist (`MAP_SPOT_DELTA`) rather than mint a new
per-mod message. When it lands, G3's registry entry is simply removed.

---

## 8. Implementation checklist

Three commits, in this order — G0 and G2 are independent structural changes and must not
be mixed with the per-mod patch.

**Commit 1 — G0 + G1 (task text replication and floor):**

1. `st_xrr_task_untitled` / `st_xrr_task_no_descr` → `configs/text/{eng,rus,ukr}/ui_xrrazom.xml` (rus/ukr cp1251).
2. `rpc_get_task` + `lua_alife_send_get_task` + `XrrAlife():SendGetTask` gain the two strings; `broadcast_task` passes them.
3. `handle_task_update` reads them, `OnPlayerTask` arity 12 → 14.
4. `xrr_join_sync.cpp tasks()` writes them; `handle_join_tasks` reads them, `OnJoinTask` arity 10 → 12.
5. `OnPlayerTask` / `OnJoinTask` stash the pair before `apply_remote_task`; expose `xrr_synced_task_text(task_id, field)`; clear on task removal and on session reset.
6. G1 — text guard in `wrap_task_functors` (`xrr_patch_task_guards.script`).
7. `XRR_PROTOCOL_VERSION` — no bump: 76 is pushed but unshared, so it absorbs this change. Re-check [xrr_net_handshake.cpp:14](../../../src/xrGame/xrRazom/net/xrr_net_handshake.cpp:14) before assuming that still holds.

**Commit 2 — G2 (personal-task instrument):**

8. `_G.xrr_local_tasks` in `xrr_patch_quests.script`; `xrr_task_is_local` in `sync/xrr_join_sync.h/.cpp`.
9. Early returns in `rpc_get_task`, `rpc_forced_task_state`, the `tasks()` loop, and the quest-accept sender.

**Commit 3 — G3 (PAW):**

10. `xrr_patch_paw.script`, registered in `xrr_callbacks`.

**Throughout:** parse-check every edited script (`luajit -e "assert(loadfile(...))"`);
`.\check-cpp.ps1` after every C++ edit.

---

## 9. Test gates

Two machines (host + peer 1), GAMMA, `discord_status on` on the peer — the crash is
gated on it, so do not test with it off. Both installs must be rebuilt from the same
commit: G0 changes two message layouts without a proto bump, so a stale peer mis-parses
instead of rejecting cleanly.

| # | Gate | Expected |
| --- | --- | --- |
| 1 | Host places a waypoint | Peer survives. No `OnPlayerTask task=task_placeable_waypoint` on the peer at all. Host waypoint works exactly as solo. |
| 2 | Host moves the waypoint, then removes it | Peer unaffected throughout; no task-related traffic for it in the peer log. |
| 3 | Peer places its **own** waypoint | Works locally, exactly as solo. Nothing on the wire — no `QUEST_ACCEPT` for `task_placeable_waypoint` in the host log. Host PDA unchanged. |
| 4 | Peer disconnects and rejoins with a host waypoint active | Join completes; the peer's PDA quest list matches the host's **minus** the waypoint. |
| 5 | Regression: peer-side task text with a host-only functor (top-10 board task) | Peer shows the **host's** text, not `st_task_info_awaiting` and not the placeholder — this is what proves G0 works and what makes `install_top10_text_rebuild` deletable. |
| 6 | Regression: an ordinary shared quest (any board task) | Given, tracked, targeted and completed on both machines as before — G0's unconditional send and G1's `nil`-only rule must leave this untouched. |
| 7 | G1 floor in isolation (temporarily drop G3's registry entry **and** blank the host's replicated title) | Peer receives the waypoint task, shows the placeholder title, **does not crash**. Task does not self-cancel — our target wrap suppresses PAW's `end_waypoint_task` (§4). |

Gates 5 and 7 are the important ones: 5 exercises Gap A's fix, 7 exercises the floor
beneath it. Everything else routes around the gap rather than testing it.

---

## 10. Open items

- **Gap B — recorded, not fixed.** `xr_ToUTF8` dereferences a null input
  ([x_ray.cpp:362](../../../src/xrEngine/x_ray.cpp:362)), and
  [GametaskManager.cpp:234](../../../src/xrGame/GametaskManager.cpp:234) passes translated,
  mod-authored text as a `printf` format string. Reachable in solo Anomaly with any mod
  that sets a nil task title and Discord enabled. The same varargs shape appears at
  [string_table.cpp:114–123](../../../src/xrGame/string_table.cpp:114) with literal ids
  (harmless today). If ever fixed, fix both defects on the line together (§5.4).
- **`wrap_task_functors` snapshots `task_functor` at `apply()` time.** Any functor
  registered after `on_game_start` escapes both the target guard and the new text guard.
  Pre-existing; not observed in practice (every functor seen registers at script load).
  If it ever bites, the fix is one mechanism — a `__newindex` metatable on the
  `task_functor` table so late registrations are wrapped too — not a second sanitiser.
  ⚠ `task_functor` is a script-module env table that the script engine already gives a
  metatable; verify before attempting.
- **`XrrPlayerManager::sync_task_with` is unreferenced.** Either delete it or route it
  through `xrr_task_is_local` when revived.
- **PAW's other hook-surface contact is still unreviewed.**
  [INVESTIGATION_RESULTS.md:93](../../gamma/INVESTIGATION_RESULTS.md) already carries a
  REVIEW verdict for this mod naming two hazards beyond the task: its npc/monster death
  callbacks (which fire on mirrors on the peer) and `ui_paw_reticle.script`. This work
  addresses neither.
- **The peer could stop giving tasks from its own dialog.** Today the peer's `give_task`
  wrapper (`xrr_patch_quests.script`) runs vanilla locally and sends `QUEST_ACCEPT`; the
  host's broadcast then finds the task already present. The user's proposal: send the accept
  only and let `TASK_UPDATE` create the task. Check first what the dialog code after
  `npc_give_task` reads from the local give (DRX giver counters, `dialogs.last_task_id`).
- **`HOST_ONLY` entries may now be redundant.** Since a peer runs neither `on_init` nor a
  non-local task's status functor and condlists (`CGeneralTask:give_task` / `check_task`
  wraps), several `HOST_ONLY` entries in `xrr_patch_task_guards.script` may be unreachable on
  a peer. Not pruned: reachability from other callers is unverified.
- **The join and transition rebuild could become deltas.** The host sends the whole task bulk
  on every join and after every level transition, and the peer re-gives each task through
  `give_task` under the silent-restore flag. The vanilla-aligned end state: the peer's task
  state survives `ChangeLevel`, so `give_task` never re-fires, and only deltas are sent after
  the first join. First confirm whether the peer's task state survives a cross-level
  transition today; the same-level reload path definitely wipes it.
- **Other GAMMA mods in the same family** that may also give marker-as-task entries and
  should be surveyed once G2 exists: `477- Tasks Guide Spot - SaloEater`,
  `AlphaLion's Reworked Stash Quest and Map Markers`. Not investigated — named only so
  the survey has a starting point.
