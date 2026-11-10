# 87 — GAMMA co-op profile: host cost by peer position and across a transition (2026-11-10)

Investigation report — **no gameplay code changes**. Scripted with
`tools\optick\gamma_coop_profile.ps1` + `tools\xrr_test\tests\gamma_coop_profile.lua`
on the `ProfiledDX11` exe: GAMMA host on the main PC, peer on the second PC (GAMMA env
`remote`), save `test_place` (Zaton), 40 extra creatures fighting about 40 m ahead of the
host for the whole run. Each measure point: 20 s settle, a 10 s Optick capture
(instrumentation only — the game runs unelevated under MO2, so no sampling), and both roles
timing their own frames from Lua. Captures, per-capture summaries and diffs:
`D:\Playground\OptickCaptures\gamma_coop_<stamp>\`. How to read them: `tools\optick\README.md`.

## 1. Run 1 (`gamma_coop_20261110-131501`)

| Phase | Host frame mean / p95 / max (ms) | Peer mean (ms) | `xrr::*` (ms/frame) | Creatures online |
|---|---|---|---|---|
| P0 solo (separate host-only run) | 33.3 / 65.6 / 101 | — | 0.02 | 46 |
| P1 peer 4 m | 42.6 / 77.4 / 171 | 13.1 | 0.39 | 53 |
| P2 peer 46 m (asked 150) | 41.7 / 78.9 / 127 | 6.1 | 0.38 | 56 |
| P3 peer 65 m (asked 600) | 40.2 / 78.3 / 103 | 6.1 | 0.38 | 55 |
| P4a transition → Jupiter | 9.2 / 19.5 / 346 | 11.3 | 0.14 | 65 |
| P4b transition → Zaton | 30.8 / 47.1 / 1261 | 13.6 | 0.47 | 54 |

Level change to the peer joined: 34.2 s (→ Jupiter), 24.3 s (→ Zaton). With a peer, the
largest `xrr::*` zones are `xrr::broadcast` (0.16–0.24 ms/frame), `xrr::squad` (0.14–0.16)
and `xrr::avatar` (0.06–0.08).

**Defects of run 1, fixed for run 2:** the grid walk (`level.vertex_in_direction`) stops at
the first obstacle, so P2 and P3 never left the host's bubble; P0 came from a separate run
with fewer creatures online (46 against 53–56).

## 2. Findings

1. **xrRazom's own code is about 1 % of the host frame** (0.4–0.5 ms of 30–42 ms). The peer
   is cheap: its mirrors have no AI, and its frame tracks what it renders (6–14 ms).
2. **The host frame is bound by the AI worker** (`Secondary Task 2`, the GameThread task:
   scheduler, stalker `shedule_Update`, memory and vision). The main thread's time outside
   any zone ("CPU Frame" self) is it waiting there: 13.5 ms/frame solo, 19.6 with a peer.
3. **"ms per frame" overstates the co-op increase.** Per 10 s, the worker's work rose 5 %
   (7.56 → 7.94 s) for 15 % more creatures, yet the frame got 28 % longer. Why per-frame
   pacing amplifies it is not established.
4. **`CEnemyManager::useful` (`enemy_manager.cpp`) is the largest worker zone: 8.6 ms/frame
   solo, almost all Lua.** Its C++ before the cache check is a few µs; the self time is
   `m_useful_callback`, i.e. Stealth Overhaul's `xr_combat_ignore.is_enemy` (a-life
   lookups, a table allocated per call) and about 8 `on_enemy_eval` listeners. Called from
   `CMemoryManager::update` once per known object per NPC update (×2 in combat without a
   selected enemy), so calls grow roughly with the square of the creature count. The
   200 ms cache (`g_enemy_manager_useful_cache_time`) rarely survives to the next update of
   an over-budget NPC (about every 365 ms here). † A/B `g_enemy_manager_useful_cache_time 500`.
5. **Every sound start reopens its file and re-parses the Vorbis headers**
   (`CSoundRender_Target::attach`: `FS.r_open` + `ov_open_callbacks`; `dettach` closes them),
   even when the PCM is already in `CSoundRender_Cache`. About 300 µs per start, 3.4–6
   ms/frame on the sound worker. Vanilla. Fix: open lazily on the first cache miss.
6. **Stealth Overhaul's visibility callback** (`visual_memory_manager.get_visible_value`,
   reached from `CVisualMemoryManager::visible`, zone `add_visibles`, about 1.7 ms/frame)
   recomputes per call values that do not change within a frame (MCM config, weather,
   torch, weight). Candidate for a mod patch that caches them per `time_global`.
7. **The 1.26 s frame on returning to Zaton is synchronous asset loading on the AI worker:**
   `UpdateInventoryOwner` (zone `stalker/schedule_update/inventory_owner`, 957 ms self),
   texture loads (975 ms) and file opens (644 ms) while the 40 left-behind creatures switch
   back online. xrRazom's switch gates (`xrr_peer_blocks_online`, `xrr_peer_online_waits`)
   are peer-only, so this is the host's vanilla switch-in. † A solo transition to compare.
8. **The profiled build distorts what it measures.** About 90 M Optick events per 10 s come
   from micro-zones — `xrCDB_ray::_stab` (41 M), `R_constants::GetCBuffer` (31 M),
   `xrSRWLock` (11 M), `R_constant_table::get` (4 M) — roughly 5–10 ms/frame of profiler
   cost, much of it on the AI worker. Removed for run 2.
9. **Lua garbage volume cannot be measured from Lua here.** The engine steps the collector
   explicitly every frame (`CLevel::script_gc`, `CLevel::LuaGC`; `LUA_GCSTEP` minimum 1 KB),
   and LuaJIT's `LUA_GCSTEP` runs whatever `collectgarbage("stop")` set, so a stopped window
   still collects. Measured instead: GC time (`seqLuaGC`, `CLevel::script_gc`) and heap size.

The first scenario launch crashed at startup on an empty `ui\map_spots_16.xml` handed back
by a DXML callback (`COnXmlRead`); the same exe started cleanly at once after. Not explained.

## 3. Run 2 setup and the attempts that did not finish

Fixed for run 2: P0 runs in the same world before the peer is launched (the runner's
`solo(t)` hook), P2/P3 place the peer at the smart terrain nearest the distance, both roles
run `g_god on`, and the eight Optick zones above 1 M events per 10 s are gone
(`xrCDB_ray::_stab`, `R_constants::GetCBuffer`, `R_constants::flush_cache`,
`R_constant_table::get shared_str`, `xrSRWLock::AcquireShared` / `ReleaseShared`,
`RCache.Render_ibvb`, `CBackend::ApplyVertexLayout`).

| Attempt | P0 solo | P1 4 m | P2 | P3 | Ended by |
|---|---|---|---|---|---|
| 2a | 28.2 ms (44 creatures) | 26.0 ms (53) | 33.0 ms, 161 m (55) | 38.3 ms, 600 m (99) | the peer died (no god mode yet) |
| 2b | 22.7 ms (46) | 20.2 ms (48) | — | — | peer crash in the NVIDIA DX11 driver |

Host frame means. Within an attempt a peer beside the host costs nothing measurable; the same
P0 differs by 5 ms between attempts, so only same-run comparisons count. In 2a the peer's own
600 m bubble doubled the creatures the host simulates (99 against 44–55).

The 2b peer crash is an access violation inside `nvwgf2umx.dll` (+0x222109, reading through
`r14 = -1`) on a driver-owned thread with no engine frame on its stack (`cdb` on the peer's
`.mdmp`); 1:14 into the peer process.

## 4. Run 2 (`gamma_coop_20261110-141513`)

| Phase | Host frame mean / p95 / max (ms) | Peer mean / worst (ms) | `xrr::*` (ms/frame) | Creatures |
|---|---|---|---|---|
| P0 solo, same run | 25.9 / 55.2 / 82 | — | 0.02 | 49 |
| P1 4 m | 33.6 / 72.7 / 115 | 12.4 / 25 | 0.39 | 52 |
| P2 160 m (`zat_sim_8`) | 33.7 / 72.4 / 104 | 14.1 / 23 | 0.37 | 55 |
| P3 601 m (`zat_sim_11`) | 33.8 / 75.5 / 130 | 12.4 / 24 | 0.37 | 103 |
| P4a → Jupiter (36.3 s) | 10.1 / 15.9 / 1100 | 11.9 / 324 | 0.16 | 61 |
| P4b → Zaton (24.4 s) | 26.7 / 50.9 / 941 | 13.7 / 292 | 0.46 | 55 |

1. **A connected peer moved the host from 25.9 to 33.6 ms, and distance did not matter** — P1,
   P2 and P3 are within 0.2 ms although P3 simulates twice the creatures (the peer's own bubble).
   Attempts 2a/2b saw no such step for P1.
2. **That step is the scheduler budget, not more work.** The deferred scheduler did the same work
   per 10 s (5.22 s P0, 5.16 s P1) at 13.5 and 17.3 ms per frame; `Secondary Task 2` per 10 s
   rose 1.4 %. `CSheduler` raises its budget on every overrun up to a hard 66 ms, so with
   GAMMA's standing backlog of overdue NPC updates the frame follows where the budget settles
   (`docs/engine/threads-timing.md`, the deferred queue). A peer can tip it by adding due items —
   NPCs near the peer are scheduled at near-player rates (`shedule_Scale`). The lever is an
   upper bound on that budget: there is no console variable for the 66 ms cap.
3. **xrRazom's zones: 0.37–0.46 ms/frame on the host**, 1–1.5 % of the frame (broadcast 0.16–0.24,
   squad 0.14–0.16, avatar 0.05). **The peer holds 12–14 ms with 52 or 97 mirrors.**
4. **Arrival freezes, both levels.** Jupiter (1.1 s): the run-1 pattern — `inventory_owner`
   904 ms, texture loads 524 ms, file opens 527 ms on the AI worker as NPCs switch in. Zaton
   (941 ms): a main-thread destroy wave instead — `CObjectList::Update/destroy_queue` 588 ms self
   and 904 `CScriptBinder::net_Destroy` in one frame, before the creature release; its source
   is not attributed.
5. **Without the micro-zones the AI worker's real costs read cleanly.** In P0, self time per frame:
   `CEnemyManager::useful` 8.3 ms, Particle OnFrame 1.9, `CSoundRender_Emitter::update` 1.7,
   `add_visibles` 1.5, and NPC vision raycasts (`COLLIDER::ray_query`, `_stab` folded in) 1.5 —
   run 1's per-call `_stab` zones had made those raycasts look like 7.4 ms.

## 5. Where the host frame goes (run 2, by category)

`[OptickZones]::Breakdown` (`tools\optick\README.md`). A frame (`CRenderDevice::on_idle`) is the
main thread's serial game step ("Render: Frame Move"), then the AI task (`XRay::Engine::GameThread`:
the deferred scheduler, sound dispatch, `seqFrameMT`) and the other pool tasks (bones, particles,
grass, Lua GC) start, the main thread submits the render, and waits for them all. In P0 the game
step (4.9 ms) plus the AI task (19.8 ms) is 24.7 of the 25.9 ms frame. The render submit (7.0 ms) and
every other pool task end inside the AI task, so none of them sets the frame. `Render: End`, which
holds the Present, is 0.09 ms/frame: the CPU never waits for the GPU here.

**On the frame's path** (game step + AI task), self ms/frame:

| Category | P0 solo | P1 4 m | P3 600 m |
|---|---|---|---|
| Lua: enemy filter (`CEnemyManager::useful`) | 8.33 | 10.34 | 9.57 |
| Lua: object binders (actor 2.5–2.9 on the main thread, NPCs in the AI task) | 3.43 | 3.91 | 4.72 |
| Sound (emitter and core update) | 2.87 | 4.43 | 2.91 |
| Object updates, scheduler, game events | 1.80 | 2.36 | 2.63 |
| AI planner and brain (Lua evaluators inside) | 1.53 | 2.13 | 3.06 |
| Lua: stealth visibility (`add_visibles`) | 1.51 | 1.78 | 2.46 |
| Raycasts and spatial queries | 1.29 | 1.49 | 1.54 |
| File and texture loads (sound starts reopening files) | 0.89 | 1.71 | 1.09 |
| AI perception and memory | 0.65 | 0.85 | 0.86 |
| Lua: hearing callback | 0.52 | 0.59 | 0.58 |
| A-Life | 0.49 | 0.55 | 0.51 |
| UI and HUD (Lua HUD windows inside) | 0.32 | 0.52 | 0.75 |
| Lua: task checks and `level.add_call` | 0.19 | 0.19 | 0.49 |
| xrRazom | 0.02 | 0.37 | 0.35 |
| Physics, movement, bones and render on the main thread, other | 0.81 | 1.13 | 1.13 |
| **Total** | **24.65** | **32.32** | **32.63** |

P1 and P3 per frame include the scheduler-budget stretch (§4, finding 2). Compare categories within
a column, or per 10 s across columns.

- **Lua is 52–57 % of the frame's path** (14.0 ms in P0, 16.8 in P1, 17.8 in P3), not counting the
  Lua evaluators inside the AI planner, which have no zone of their own. Stealth Overhaul's enemy filter
  alone is a third of it (§2, finding 4). The actor binder's 2.5 ms is the main thread's serial
  step: one `CScriptBinder::shedule_Update` per frame, i.e. every GAMMA mod's `actor_on_update`.
- **Sound is the next engine cost, 3.8 ms with its file reopens** (§2, finding 5).
- **Over the run the main thread's step grew 4.9 → 7.3 ms**: HUD windows (`CDialogHolder::OnFrame`
  self, where a script window's Lua `Update` lands) 0.13 → 0.30 → 0.35 → 0.53, `level.add_call`
  callbacks (`CPHCommander::update`) 0.09 → 0.39 in P3, static wallmarks 0.04 → 0.33. Everything here
  grew during a four-minute fight that left corpses, dropped items and bullet holes, so this data
  cannot tell what the peer causes from what piled up. xrRazom's party panel (`xrr_peer_hud`) is a
  `XrrTickWnd` repainted every 500 ms, not a per-frame Lua `Update`. † A zone per window in
  `CDialogHolder::OnFrame` would name the window.

**Off the frame's path** (render submit and pool tasks), self ms/frame P0 / P1 / P3. These run while
the AI task does and reach the frame only once the AI task gets shorter than about 7 ms:

- **Render 5.4 / 5.7 / 5.3.** About 22 render passes per frame (the main view plus shadow
  maps): static geometry capture 0.90 and draw 0.59, dynamic capture 0.32 and draw 0.38, frustum
  queries 0.29, trees 0.26, constant and texture binds about 0.8.
- **Bones and skinning 2.5 / 3.3 / 3.9.** The pool's `CalculateBones` task 1.1–1.5
  (`CKinematics::CalculateBones` 1.12, IK 0.16) and skinned draws 1.3–2.0 (`RM_SKINNING`,
  `SEND_MATRICES`, `CSkeletonX::_Render`). It rose as much with the peer at 600 m as at 4 m, so it
  follows the fight's creatures, not the avatar.
- **NPC vision raycasts on the pool 1.7 / 2.4 / 4.1**, growing with the creatures online.
- **Particles 2.0 / 2.3 / 1.9, Lua GC 1.7 / 1.6 / 1.4.**
- **Grass 0.4** (`MT_CALC details` 0.31 on the pool, `CDetailManager::hw_Render` 0.07).

## 6. What xrRazom costs the host, and what to optimise

**Its own code: 0.35–0.46 ms/frame, all in the main thread's serial step**, so it lengthens the frame
one for one. That is 1–1.5 % of the frame.

| Zone | ms/frame | What it does |
|---|---|---|
| `xrr::broadcast` | 0.15–0.18 | NPC stream: one sweep of the online NPCs per peer each 16 ms tick (`XrrAiBroadcast::on_host_tick`), so every frame below 60 fps |
| `xrr::squad` | 0.15–0.16 | squad registry scan (`XrrSquadSync::update`) |
| `xrr::avatar` | 0.05 | vanilla `CActor::UpdateCL` for the peer's avatar |
| `xrr::crow` | 0.01 | crow set rebuild |
| the 12 others | < 0.01 each | dispatch, polls, nameplates, chat, tags |

**What a peer costs the host without being xrRazom's code:**

1. **The scheduler budget stretch, about 8 ms/frame** (§4, finding 2): the engine's adaptive budget
   settling higher, with the same work per 10 s.
2. **The peer's own online area** (P3: 103 creatures against 55). The AI planner went 0.59 → 0.90 s
   per 10 s, the Stealth visibility callback 0.59 → 0.73 s. That is the world being live around a
   second player: the cost of co-op, not waste.
3. **Rendering the avatar** was not measurable apart from the fight, and it is off the frame's path.

**Optimisation candidates in xrRazom:**

1. **`xrr::squad` walks every a-life object to find the squads, and never idles.**
   - `collect_chunk` covers the whole registry (tens of thousands of entries on GAMMA) in 64 chunks,
     with a `smart_cast` per entry. Squads are a small fraction of those.
   - A pass takes 64 frames. At 30 fps that is longer than `SCAN_INTERVAL_MS` (2 s), so the next pass
     starts the frame the last one ends: 0.15 ms every frame on the serial step.
   - Fix: walk a kept list of squad ids instead of the registry. The scan would drop to about nothing.
   - Small (0.5 % of the frame) but free.
2. **`xrr::broadcast`: nothing to cut found here.** It costs about 3 µs per NPC per tick and is
   already budgeted and relevance-tiered.
3. **Nothing else in xrRazom is above 0.02 ms/frame.**

**The levers that matter for a co-op host are not in xrRazom's code:**
- an upper bound on the scheduler budget;
- the Stealth Overhaul enemy filter;
- the sound file reopens.
