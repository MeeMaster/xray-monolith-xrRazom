# Threads and timing

Engine behaviour to know before you touch threads or anything that depends on frame time, in vanilla
X-Ray (the multithreaded `develop-mt` engine) and in xrRazom: which thread runs what in a frame, what may
touch the Lua state where, and how long a join's frames really are. Each fact names the file and
function it describes, so you can re-check it against the tree. **Vanilla** marks engine behaviour,
including the upstream MT engine; **xrRazom** marks what this repo adds.

[networking.md](networking.md) covers the network threads, the message pumps and keeping the clock in
step across machines; [alife-objects-ids.md](alife-objects-ids.md) covers the world and its entities,
and [lua-script-env.md](lua-script-env.md) the script layer. `docs/mt/` holds the multithreading track's
audits; a fact here links one when that audit holds the full story. Where files live:
- `device.cpp`, `EngineThreading.cpp` and `xr_object_list.cpp` are in `src/xrEngine/`. Other bare
  engine files are in `src/xrGame/`.
- `core/`, `net/`, `sync/`, `mirror/`, `ai/` and `ui/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua.

## Contents

- [Threads and what runs where](#threads-and-what-runs-where) — the MT frame, the temporal-separation
  rule, the a-life tick and Lua on workers, the destroy queue and physics, the shader Lua state.
- [Frame time during a join](#frame-time-during-a-join) — the frozen load clock, the multi-second
  apply frame, message age.
- [Merging the MT upstream](#merging-the-mt-upstream) — what to diff against, what to keep.

## Threads and what runs where

**Vanilla (MT engine): a frame is main-thread logic, then workers overlapping the render, then one
join.** `CRenderDevice::on_idle` (`device.cpp`) runs a frame in this order:
1. Main thread: the `seqParallelBeforRender` callbacks queued by the previous frame.
2. Main thread: `FrameMove` — input, `Objects.Update` (every object's `UpdateCL`), the `seqFrame`
   callbacks, the scheduler's main-thread part.
3. Worker tasks start on `Device.secondary_tasks`, a PPL task group: `PreRenderThread`,
   `CalculateBonesThread`, and `GameThread` (`EngineThreading.cpp`).
4. `GameThread` runs, in order: the deferred scheduler ticks (`Sheduler.UpdateDeferred`, that is NPC
   `shedule_Update` and the Lua it calls); every `Device.seqParallel` callback; the start of the Lua GC
   task; `seqFrameMT`.
5. Main thread, at the same time: `seqRender` and Present.
6. `secondary_tasks.wait()` joins every worker before the next frame starts.

The full map is [93_mt_merged_core_changes.md §1](../mt/93_mt_merged_core_changes.md).

**Vanilla: correctness across threads is temporal, not locked.** Main-thread `FrameMove` work and the
workers' render-window work never overlap, because step 6 joins them. Almost nothing shared between the
two has a lock: the object list, the scheduler queues, xrRazom's registries. So code is safe on a
worker only while main-thread code that touches the same state stays inside `FrameMove`. Which
xrRazom hooks run on a worker, and what they share, is audited in
[95_worker_side_hook_audit.md](../mt/95_worker_side_hook_audit.md).

**Vanilla: the a-life tick runs on a worker.** With `mt_alife` on (the default in `g_mt_config`,
`console_commands.cpp`), `CALifeUpdateManager::shedule_Update` (`alife_update_manager.cpp`) pushes its
update into `Device.seqParallel`. `GameThread` drains `seqParallel` unconditionally, so
`mt_scheduler 0` does not bring it back to the main thread; only `mt_alife 0` does. The same holds
for every other `seqParallel` consumer (`mt_map`, `mt_level_sounds`, `mt_bullets`, weapon sounds).
What runs there:
- the switch edge, `CALifeSwitchManager::add_online` / `remove_online` (`alife_switch_manager.cpp`),
  and with it xrRazom's `xrr_on_alife_npc_online`, `xrr_on_world_item_offline`,
  `xrr_on_world_object_offline` and `xrr_on_alife_npc_offline`, plus the sends they make
  (`ENTITY_OFFLINE` for a creature);
- the server-side destroy and id re-reservation: `remove_online` calls `Perform_destroy` and then
  `PerformIDgen(object_id)`, which reserves the same id again at once, so the id is kept (see
  [alife-objects-ids.md](alife-objects-ids.md#ids)).

The client side of the same switch does not run on a worker. A server spawn or destroy reaches the
client through `net_Queue`, which `CLevel::ClientReceive` drains on the main thread. So `CGameObject::net_Spawn`,
`net_Destroy` and xrRazom's `xrr_on_object_net_spawn` run on the main thread, one queue drain after the
server-side edge.

**Vanilla: Lua runs on the main thread and on workers, and the VM has no lock.** The main game
`lua_State` is entered from:
- the main thread, inside `FrameMove` (binders' `UpdateCL`, script callbacks, xrRazom's dispatch);
- the `GameThread` worker: deferred NPC scheduler ticks, and the a-life tick, whose scripted server
  entities (`sim_squad_scripted` and the like) route `update()` to Lua through the luabind wrappers in
  `xrServer_script_macroses.h`;
- the Lua GC task (`LuaGC` in `XRay::Engine::GameThread`, gated on `lua_parallel_gc`), which steps the
  collector while `Device.isRendering` is true.

So anything that runs during the render (`CLevel::OnRender` and every `seqRender` registrant) must
never touch the Lua state. Concurrent access tears the VM's tables. The symptom is an unrelated script
failing later with `attempt to call a nil value`, or a hang with no stack. Nothing asserts on a
cross-thread entry: `CScriptEngine` has no owner-thread check. Why Lua cannot be made multicore is in
[70_stage6_lua_wall.md](../mt/70_stage6_lua_wall.md).

**xrRazom: a value the render path needs is pushed into an atomic from main-thread code.** For
example, the nameplate toggle:
1. The console variable changes on the main thread; `xrr_settings_on_flag_changed`
   (`core/xrr_settings.cpp`) calls `xrr_nameplates_set_show`.
2. That stores `s_show_names`, a `std::atomic<bool>` (`ui/xrr_nameplates.cpp`).
3. `xrr_render_nameplates`, called from `CLevel::OnRender`, reads only the atomic.

Do not "fix" a render-path Lua read with a mutex: the worker's Lua work would stall the render instead.

**Vanilla: the object destroy queue runs a frame late, and physics steps on a worker.**
- With `mt_scheduler` on, `CObjectList::Update` (`xr_object_list.cpp`) pushes `ProcessDestroyQueue`
  into `seqParallelBeforRender`, so an object queued for destroy is freed on the main thread at the top
  of the next frame. `net_Destroy` and `net_Relcase` land one frame later than in the single-threaded
  engine ([94_mt_coop_attention_items.md §A3](../mt/94_mt_coop_attention_items.md)).
- With `mt_physics` on (the default device flag), `CPHWorld` registers through
  `CRenderDevice::AddSeqFrame` on `seqFrameMT`, so the physics step runs on the `GameThread` worker.

The destroy and the step are therefore separated by the frame's join. So a use-after-free of a
`ph_ref_object` (the physics shell's back-pointer to its game object) inside the step is a double
teardown, not a thread race. Something released the object twice, or destroyed its shell while the
shell still updates (see [alife-objects-ids.md](alife-objects-ids.md#release-and-destroy)).

**Vanilla: the renderer's shader Lua state is shared with the level loader.** The renderer keeps its
own `lua_State`, `LSVM` (`dx10ResourceManager_Scripting.cpp`), for shader scripts. The MT engine's
parallel level load can create shaders while the main thread does too. `CResourceManager::_lua_HasShader`
and `_lua_Create` therefore take `creationGuard`, as the generic renderer variant does. Diagnosis:
[102_host_saveload_crash_lua_diagnosis.md](../mt/102_host_saveload_crash_lua_diagnosis.md).

The network threads (the link's poll thread and the transport pump) are in
[networking.md](networking.md#network-threads).

## Frame time during a join

**Vanilla: `Device.dwTimeGlobal` is frozen for the whole load.** Only `CRenderDevice::FrameMove`
writes it, from `TimerGlobal`. During a load `on_idle` returns before `FrameMove` (see the
[loading-screen pump](networking.md#the-inbound-queue-and-the-dispatch-pumps)), so `dwTimeGlobal` keeps the value of
the last frame before the load. On the first frame after the load,
`dwTimeDelta = dwTimeGlobal - _old_global` covers the whole load in one step. `fTimeDelta` is smoothed
and clamped to 0.1 s; `dwTimeDelta` is not. Anything that advances by `dwTimeDelta`, including the
[a-life clock](networking.md#the-world-clock), therefore jumps by the load's length.

**Vanilla: `dwTimeGlobal` is the frame's start, not "now".** It is set once per frame. Inside a frame
that lasts long, every read of it is stale by the frame's age. `Device.TimerAsync()` reads the same
timer live.

**xrRazom: on a peer, the frame that applies the join can last seconds.** The first live frame after a
load drains the held actor state and the join bulk. On GAMMA that frame has been measured at about 4 s.
Neither the join-flow drain nor the held replay has a budget, and the bulk handlers are heavy. Two
consequences:
- A handler that compensates a host sample with "now" double-counts. The objects it seeds advance by
  frame delta on their next update, which adds the whole long frame again.
- Objects updated in the same frame sit on either side of the dispatch: some have already updated this
  frame, some have not.

The rule: seed a frame-integrated value (one the object advances by frame delta on each update) from
the clock the object was last advanced to, not from now. The peer's handler computes:
- `local = host_value + (object_clock - arrival_time)`;
- the arrival on the `TimerGlobal` clock as `Device.TimerAsync() - xrr_msg_queue_wait_ms()`.

The torrid-zone phase sync does this: `JOIN_TORRID_ZONES` in `net/xrr_rpc_join.cpp`, anchored on
`CTorridZone::animator_time()`. Its host side, in `sync/xrr_join_sync.cpp`, corrects for the host
animator's own age the same way.

**xrRazom: `xrr_msg_queue_wait_ms()` is the message's age since the transport received it.**
It is `GetTickCount() - recv_ms` for the message `dispatch_one` is running (`net/xrr_net_rpc.cpp`);
0 for a synthesised dispatch. Because `recv_ms` comes from GNS's arrival stamp, the wait includes the
time a message sat in the socket while a load frame pulled nothing, which is often seconds. The value
is meaningful only inside a handler, on the main thread. Handlers also use it to drop stale input
(`sync/xrr_vehicle_sync.cpp`, `sync/xrr_mounted_gun_sync.cpp`).

## Merging the MT upstream

**xrRazom: diff a rewritten engine function against the MT upstream, not against vanilla.** A three-way
merge silently keeps one side's deletion of a guard (no conflict is raised), so a lost guard looks like an upstream
defect. The renderer's `creationGuard` ([shader Lua state](#threads-and-what-runs-where)) was lost
this way. The method is in
[102_host_saveload_crash_lua_diagnosis.md](../mt/102_host_saveload_crash_lua_diagnosis.md), and the
merge sweep in [103_dirty_merge_sweep.md](../mt/103_dirty_merge_sweep.md).

**xrRazom: the DX10 sampler binding is a deliberate superset.** `adopt_dx10sampler`
(`src/Layers/xrRenderDX10/dx10ResourceManager_Scripting.cpp`) binds 18 sampler methods (`clamp`, `wrap`,
`mirror`, the filter and min/mip/mag setters), where upstream keeps only `clamp` active. Keep the
superset when merging.
